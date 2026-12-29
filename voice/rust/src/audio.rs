// SPDX-License-Identifier: GPL-3.0-only
//! One 20 ms frame per tick. Device handles live on their own threads.
//! Microphone samples and speaker queues never cross the process boundary.
use std::{
    ffi::{c_char, c_int, c_void, CString},
    ptr,
    sync::{
        atomic::{AtomicBool, Ordering},
        mpsc::{sync_channel, Receiver, SyncSender},
        Arc,
    },
    thread,
};
pub type Frame = [i16; 960];
#[repr(C)]
struct SampleSpec {
    format: c_int,
    rate: u32,
    channels: u8,
}
#[repr(C)]
struct Attr {
    max: u32,
    target: u32,
    pre: u32,
    min: u32,
    frag: u32,
}
#[link(name = "libpulse-simple.so.0", kind = "dylib", modifiers = "+verbatim")]
extern "C" {
    fn pa_simple_new(
        server: *const c_char,
        app: *const c_char,
        dir: c_int,
        device: *const c_char,
        name: *const c_char,
        spec: *const SampleSpec,
        map: *const c_void,
        attr: *const Attr,
        err: *mut c_int,
    ) -> *mut c_void;
    fn pa_simple_free(p: *mut c_void);
    fn pa_simple_write(p: *mut c_void, data: *const c_void, n: usize, err: *mut c_int) -> c_int;
    fn pa_simple_read(p: *mut c_void, data: *mut c_void, n: usize, err: *mut c_int) -> c_int;
}
#[link(name = "libopus.so.0", kind = "dylib", modifiers = "+verbatim")]
extern "C" {
    fn opus_encoder_create(
        rate: c_int,
        ch: c_int,
        application: c_int,
        err: *mut c_int,
    ) -> *mut c_void;
    fn opus_decoder_create(rate: c_int, ch: c_int, err: *mut c_int) -> *mut c_void;
    fn opus_encoder_destroy(p: *mut c_void);
    fn opus_decoder_destroy(p: *mut c_void);
    fn opus_encode(p: *mut c_void, pcm: *const i16, n: c_int, buf: *mut u8, len: c_int) -> c_int;
    fn opus_decode(
        p: *mut c_void,
        buf: *const u8,
        len: c_int,
        pcm: *mut i16,
        n: c_int,
        fec: c_int,
    ) -> c_int;
}
pub struct Encoder(*mut c_void, [u8; 1275]);
pub struct Decoder(*mut c_void);
impl Encoder {
    pub fn new() -> Result<Self, &'static str> {
        let p = unsafe { opus_encoder_create(48000, 2, 2048, ptr::null_mut()) };
        if p.is_null() {
            Err("codec")
        } else {
            Ok(Self(p, [0; 1275]))
        }
    }
    pub fn encode(&mut self, input: &Frame) -> Option<&[u8]> {
        let mut stereo = [0i16; 1920];
        for (v, p) in input.iter().zip(stereo.chunks_exact_mut(2)) {
            p.fill(*v);
        }
        let n = unsafe { opus_encode(self.0, stereo.as_ptr(), 960, self.1.as_mut_ptr(), 1275) };
        (n > 0).then(|| &self.1[..n as usize])
    }
}
impl Decoder {
    pub fn new() -> Result<Self, &'static str> {
        let p = unsafe { opus_decoder_create(48000, 1, ptr::null_mut()) };
        if p.is_null() {
            Err("codec")
        } else {
            Ok(Self(p))
        }
    }
    pub fn decode(&mut self, data: &[u8]) -> Option<Frame> {
        if data.len() > 1275 {
            return None;
        }
        let mut out = [0i16; 960];
        let b = if data.is_empty() {
            ptr::null()
        } else {
            data.as_ptr()
        };
        let n = unsafe { opus_decode(self.0, b, data.len() as i32, out.as_mut_ptr(), 960, 0) };
        (n > 0).then_some(out)
    }
}
impl Drop for Encoder {
    fn drop(&mut self) {
        unsafe { opus_encoder_destroy(self.0) }
    }
}
impl Drop for Decoder {
    fn drop(&mut self) {
        unsafe { opus_decoder_destroy(self.0) }
    }
}

pub fn valid_name(name: &str) -> bool {
    name.len() <= 512 && !name.contains('\0')
}
pub fn peak(frame: &Frame) -> u16 {
    frame.iter().map(|x| x.unsigned_abs()).max().unwrap_or(0)
}
// A separate meter process has no voice connection or allocation. Discard
// the samples immediately and publish only a peak percentage every 100 ms.
pub fn meter(name: &str) -> Result<(), &'static str> {
    let mut mic = Device::open(true, name).ok_or("microphone")?;
    let mut frame = [0; 960];
    for _ in 0..100 {
        let mut high = 0;
        for _ in 0..5 {
            if !mic.read(&mut frame) {
                return Err("microphone");
            }
            high = high.max(peak(&frame));
        }
        println!("level {}", (u32::from(high) * 100 + 16384) / 32768);
    }
    Ok(())
}

struct Device(*mut c_void);
impl Device {
    fn open(input: bool, name: &str) -> Option<Self> {
        if !valid_name(name) {
            return None;
        }
        let device = CString::new(name).ok()?;
        let spec = SampleSpec {
            format: if cfg!(target_endian = "little") { 3 } else { 4 },
            rate: 48000,
            channels: 1,
        };
        let attr = Attr {
            max: 19200,
            target: 5760,
            pre: u32::MAX,
            min: u32::MAX,
            frag: 1920,
        };
        let p = unsafe {
            pa_simple_new(
                ptr::null(),
                c"XisCord".as_ptr(),
                if input { 2 } else { 1 },
                if name.is_empty() {
                    ptr::null()
                } else {
                    device.as_ptr()
                },
                c"Voice call".as_ptr(),
                &spec,
                ptr::null(),
                &attr,
                ptr::null_mut(),
            )
        };
        (!p.is_null()).then(|| Self(p))
    }
    fn read(&mut self, f: &mut Frame) -> bool {
        unsafe {
            pa_simple_read(
                self.0,
                f.as_mut_ptr().cast(),
                std::mem::size_of_val(f),
                ptr::null_mut(),
            ) == 0
        }
    }
    fn write(&mut self, f: &Frame) -> bool {
        unsafe {
            pa_simple_write(
                self.0,
                f.as_ptr().cast(),
                std::mem::size_of_val(f),
                ptr::null_mut(),
            ) == 0
        }
    }
}
impl Drop for Device {
    fn drop(&mut self) {
        unsafe { pa_simple_free(self.0) }
    }
}
struct Worker<T> {
    ch: T,
    stop: Arc<AtomicBool>,
    task: thread::JoinHandle<()>,
}
impl<T> Drop for Worker<T> {
    fn drop(&mut self) {
        self.stop.store(true, Ordering::Release);
    }
}
#[derive(Default)]
pub struct Devices {
    source: String,
    sink: String,
    input: Option<Worker<Receiver<Frame>>>,
    output: Option<Worker<SyncSender<Frame>>>,
}
impl Devices {
    pub fn select(&mut self, input: String, output: String) {
        if self.source != input {
            self.input = None;
            self.source = input;
        }
        if self.sink != output {
            self.output = None;
            self.sink = output;
        }
    }
    pub fn close(&mut self) {
        self.input = None;
        self.output = None;
    }
    pub fn set(&mut self, record: bool, play: bool) -> Result<(), &'static str> {
        if !record || !play {
            self.input = None;
        } else if self.input.is_none() {
            let (tx, rx) = sync_channel(3);
            let stop = Arc::new(AtomicBool::new(false));
            let flag = stop.clone();
            let source = self.source.clone();
            let task = thread::spawn(move || {
                let Some(mut device) = Device::open(true, &source) else {
                    return;
                };
                let mut frame = [0; 960];
                while !flag.load(Ordering::Acquire) && device.read(&mut frame) {
                    if flag.load(Ordering::Acquire) {
                        break;
                    }
                    let _ = tx.try_send(frame);
                }
            });
            self.input = Some(Worker { ch: rx, stop, task });
        }
        if !play {
            self.output = None;
        } else if self.output.is_none() {
            let (tx, rx) = sync_channel::<Frame>(4);
            let stop = Arc::new(AtomicBool::new(false));
            let flag = stop.clone();
            let sink = self.sink.clone();
            let task = thread::spawn(move || {
                let Some(mut device) = Device::open(false, &sink) else {
                    return;
                };
                while let Ok(frame) = rx.recv() {
                    if flag.load(Ordering::Acquire) || !device.write(&frame) {
                        break;
                    }
                }
            });
            self.output = Some(Worker { ch: tx, stop, task });
        }
        if self.output.as_ref().is_some_and(|w| w.task.is_finished()) {
            return Err("speakers");
        }
        if self.input.as_ref().is_some_and(|w| w.task.is_finished()) {
            self.input = None;
            return Err("microphone");
        }
        Ok(())
    }
    pub fn capture(&self) -> Option<Frame> {
        self.input.as_ref()?.ch.try_recv().ok()
    }
    pub fn play(&self, frame: Frame) {
        if let Some(w) = &self.output {
            let _ = w.ch.try_send(frame);
        }
    }
}
