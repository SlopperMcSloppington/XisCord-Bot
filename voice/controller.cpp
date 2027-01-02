// SPDX-License-Identifier: GPL-3.0-only
#include "voice/controller.hpp"
#include "chat.hpp"
#include "diagnostics.hpp"
#include <QtCore/qcryptographichash.h>
#include <unistd.h>
#include <time.h>
namespace {
using E=diagnostics::Event;
// Never write worker text to the log. The same pipe also carries user IDs.
E failureStage(const QByteArray &s){
    if(s=="dns")return E::VoiceDnsError;
    if(s=="connect")return E::VoiceConnectError;
    if(s=="endpoint-missing")return E::VoiceEndpointMissing;
    if(s=="endpoint-syntax")return E::VoiceEndpointSyntax;
    if(s=="endpoint-scheme")return E::VoiceEndpointScheme;
    if(s=="endpoint-path")return E::VoiceEndpointPath;
    if(s=="endpoint-query")return E::VoiceEndpointQuery;
    if(s=="endpoint-host")return E::VoiceEndpointHost;
    if(s=="endpoint-domain")return E::VoiceEndpointDomain;
    if(s=="endpoint-port")return E::VoiceEndpointPort;
    if(s=="endpoint-address")return E::VoiceEndpointAddress;
    if(s=="tls")return E::VoiceTlsError;
    if(s=="upgrade")return E::VoiceUpgradeError;
    if(s.startsWith("endpoint"))return E::VoiceEndpointError;
    if(s=="timeout")return E::VoiceTransportTimeout;
    if(s=="connection")return E::VoiceNetworkError;
    if(s=="udp")return E::VoiceUdpError;
    if(s=="discovery")return E::VoiceDiscoveryError;
    if(s=="protocol")return E::VoiceProtocolError;
    if(s=="transition")return E::VoiceTransitionError;
    if(s=="group-timeout")return E::VoiceGroupTimeout;
    if(s=="group-limit")return E::VoiceGroupLimit;
    if(s=="proposals")return E::VoiceProposalError;
    if(s=="encryption")return E::VoiceEncryptionError;
    if(s=="removed")return E::VoiceRemoved;
    if(s=="codec")return E::VoiceCodecError;
    if(s=="speakers")return E::VoiceOutput;
    if(s=="microphone")return E::VoiceMic;
    if(s=="capacity")return E::VoiceCapacity;
    if(s=="peer")return E::VoicePeerError;
    if(s=="setup")return E::VoiceSetupError;
    return E::VoiceFailed;
}
qint64 bootMs(){
    timespec ts{};
    clock_gettime(CLOCK_BOOTTIME,&ts);
    return qint64(ts.tv_sec)*1000+ts.tv_nsec/1000000;
}
}
#include <utility>

VoiceController::~VoiceController(){
    // Chat's children can already be under destruction. Do not access its settings.
    if(meter){meter->disconnect(this);meter->kill();meter->waitForFinished(250);}
    stopWorker();
    delete link;
}
void VoiceController::shutDown(){
    nextRoom={};redrawRooms.stop();
    stopTest();
    if(optionsPanel)optionsPanel->close();
    if(peoplePanel)peoplePanel->close();
    delete watch;watch=nullptr;routes={};
    releaseMic();resetPeople();volumes.clear();chat->media->voiceKiB=0;
    if(!enabled && !worker && !link)return;
    if(requested && online) update(true);
    enabled=online=requested=false;
    deadline.stop();leaveDeadline.stop();clock.stop();
    ++generation;stopWorker();clearAllocation();
    delete link;link=nullptr;
    muted=true;deaf=blocked=serverDeaf=wasActive=joinedRoom=false;duration.invalidate();
    phase=Phase::Idle;awaitingLeave.clear();target={};detail.clear();
}
QString VoiceController::workerPath() const{
    QDir dir(QCoreApplication::applicationDirPath());
    const auto path=dir.filePath("xiscord-bot-audio");
    const QFileInfo info(path);
    return info.isFile() && info.isExecutable() && !info.isSymLink()?path:QString();
}
void VoiceController::startShared(){
    if(chat->session->nativeVoiceAvailable() && chat->session->sharedGateway() && !link && !enabled)setEnabled(true);
}
void VoiceController::setEnabled(bool enable){
    if(enable==enabled || (enable&&(!chat->session->nativeVoiceAvailable()||refused||chat->session->authPaused())))return;
    if(!enable){
        if(joinedRoom)chat->desk.voiceSound(false);
        shutDown();
    }else if(workerPath().isEmpty()){
        rejectVoice("Missing bot audio worker. Extract the complete build.");return;
    }else{
        enabled=true;
        link=openVoiceLink(chat,this);
        if(!link){enabled=false;chat->status("Voice requires a build with libsoup 3.");}
    }
    toggle->setChecked(enabled);draw();
}
void VoiceController::rejectVoice(QString reason){
    if(refused)return;
    diagnostics::event(diagnostics::Event::VoiceDisabled);
    refused=true;
    // The Gateway may be in its own callback during teardown.
    online=false;
    const bool keepChat=chat->session->sharedGateway() && chat->live && !chat->session->authPaused();
    auto shared=keepChat?link:nullptr;
    if(chat->session->authPaused())chat->live=false;
    if(link && !shared)link->deleteLater();
    link=nullptr;
    shutDown();
    link=shared;
    toggle->setChecked(false);
    toggle->setEnabled(false);button->setEnabled(false);
    button->setToolTip("Voice disabled for this session after a rejection.");
    chat->status(reason);
    draw();
}
bool VoiceController::gatewayLost(int code,bool rejected){
    if(!enabled || refused || chat->session->authPaused())return false;
    if(code==4014){
        rejectVoice("Gateway refused an intent (4014). Sign out, then disable Message Content or enable it on your app’s Bot page.");return false;
    }
    if(code==4003 || code==4004){
        rejectVoice(QString("Discord rejected gateway authentication (%1). Voice has been disabled for this sign-in.").arg(code));
        return false;
    }
    // Do not repeatedly Identify after a protocol, policy or rate-limit close.
    if(rejected || code==1008 || code==1009 || code==4001 || code==4002 ||
       code==4005 || code==4008 || (code>=4010 && code<=4015)){
        rejectVoice("Discord rejected the voice connection. Voice has been disabled.");
        return false;
    }
    online=false;nextRoom={};awaitingLeave.clear();leaveDeadline.stop();
    if(enabled&&wasActive&&phase==Phase::Reconnecting&&!requested){
        // Keep the original deadline even if the network keeps flapping.
        if(!deadline.isActive())deadline.start(45000);
    }else if(enabled&&wasActive&&reconnects<2){
        ++generation;++reconnects;releaseMic();stopWorker();clearAllocation();resetPeople();
        requested=false;phase=Phase::Reconnecting;detail.clear();
        chat->media->voiceKiB=0;deadline.start(45000);
    }else if(phase!=Phase::Idle && phase!=Phase::Failed)end("Voice disconnected. Rejoin when the connection returns.");
    if(enabled)chat->status("Voice connection lost. Waiting to reconnect…");
    draw();
    return enabled&&!refused;
}
void VoiceController::dispatch(QString kind,const Obj &e,bool replay){
    if(!enabled || chat->session->authPaused())return;
    if(kind=="READY"){
        if(!online&&phase==Phase::Reconnecting)deadline.start(900);
        online=true;
        if(chat->notice->text().startsWith("Voice connection lost") ||
           chat->notice->text().startsWith("Discord rejected the voice connection"))chat->status();
        draw();return;
    }
    if((!online && !replay) || !validId(e.value("guild_id").toString()))return;
    const auto cid=e["channel_id"].toString(),gid=e["guild_id"].toString();
    if(kind=="CHANNEL_CREATE" || kind=="CHANNEL_UPDATE" || kind=="CHANNEL_DELETE"){
        const QString code=id(e);
        if(!validId(code))return;
        const bool removed=kind=="CHANNEL_DELETE" || (e.contains("type") && e["type"].toInt(-1)!=2);
        if(gid==roomsGuild){
            auto it=std::find_if(rooms.begin(),rooms.end(),[&](const Target &r){return r.channel==code;});
            if(removed){
                if(it!=rooms.end())rooms.erase(it);
            }else if(it!=rooms.end() || (e["type"].toInt(-1)==2 && rooms.size()<256)){
                Target row=it==rooms.end()?Target{gid,code,titleOf(e).left(80)}:*it;
                if(e.contains("name"))row.name=titleOf(e).left(80);
                row.position=e["position"].toInt(row.position);
                row.limit=qBound(0,e["user_limit"].toInt(row.limit),9999);
                if(it==rooms.end())rooms.append(row);else *it=row;
            }
            sortRooms();
        }
        if(removed && nextRoom.guild==gid && nextRoom.channel==code)nextRoom={};
        if(target.guild==gid && target.channel==code){
            if(removed){
                end("Channel removed.");target={};
            }else if(e.contains("name"))target.name=titleOf(e).left(80);
        }
        draw();return;
    }
    if(kind=="VOICE_STATE_UPDATE"){
        rememberState(gid,e);
        if(gid==target.guild)syncRoster();
    }
    // Replay only updates the room catalogue and occupants. A fresh join
    // after RESUMED must obtain its own session ID and voice ticket.
    if(replay)return;
    if(kind=="VOICE_STATE_UPDATE"&&e["user_id"].toString()!=user){
        const auto uid=e["user_id"].toString();
        if(!validId(uid)||target.guild!=gid||!requested||
           (phase!=Phase::Joining&&phase!=Phase::Waiting&&phase!=Phase::Active))return;
        if(cid!=target.channel){removeMember(uid);return;}
        member(uid);
        if(members.contains(uid)){
            if(e["mute"].toBool()||e["self_mute"].toBool()||e["suppress"].toBool())quiet.insert(uid);
            else quiet.remove(uid);
            refreshPeople();
        }
        return;
    }
    if(kind=="VOICE_STATE_UPDATE"&&e["user_id"].toString()==user){
        if(gid==target.guild && peoplePanel)refreshPeople();
        if(e["channel_id"].isNull()){
            if(!awaitingLeave.isEmpty()){
                if(awaitingLeave==gid){
                    diagnostics::event(E::VoiceLeft);
                    awaitingLeave.clear();leaveDeadline.stop();
                    if(phase==Phase::Reconnecting)deadline.start(900);
                    else if(phase==Phase::Idle)finishSwitch();
                    draw();
                }
            }else if(requested && target.guild==gid){
                requested=false;end("Disconnected from voice.");
            }
            return;
        }
        if(!requested||!validId(cid))return;
        if(cid!=target.channel || target.guild!=gid){
            if(!sessionId.isEmpty()){
                requested=false;end("Voice moved to another session.");
            }
            return;
        }
        auto sid=e["session_id"].toString();
        if(sid.isEmpty()||sid.size()>256)return;
        if(!sessionId.isEmpty()&&sid!=sessionId){
            requested=false;end("Another voice session took over.");return;
        }
        if(sessionId.isEmpty())diagnostics::event(E::VoiceState);
        sessionId=sid;
        const bool forced=e["deaf"].toBool();
        const bool locked=e["mute"].toBool()||forced||e["suppress"].toBool();
        if(locked!=blocked || forced!=serverDeaf){
            serverDeaf=forced;blocked=locked;
            if(locked)releaseMic();
            if(forced)deaf=true;
            if(worker)audio();
            draw();
        }
    }else if(kind=="VOICE_SERVER_UPDATE"&&requested){
        if(gid!=target.guild || (!cid.isEmpty()&&cid!=target.channel))return;
        if(e["endpoint"].isNull()){
            diagnostics::event(E::VoiceEndpointMissing);
            networkDrop();return;
        }
        const auto ep=e["endpoint"].toString(),key=e["token"].toString();
        if(ep.isEmpty()||ep.size()>1024){
            diagnostics::event(ep.isEmpty()?E::VoiceEndpointMissing:E::VoiceEndpointSyntax);
            end("Missing or oversized voice address.");return;
        }
        if(key.isEmpty()||key.size()>4096){
            diagnostics::event(E::VoiceSetupError);
            end("Incomplete voice allocation. Rejoin the channel.");return;
        }
        // The gateway can repeat an allocation. Do not restart a working
        // connection or retain another copy of the temporary voice ticket.
        auto allocation=QCryptographicHash::hash(ep.toUtf8()+'\0'+key.toUtf8(),QCryptographicHash::Sha256);
        if(allocationId==allocation)return;
        if(worker){networkDrop();return;}
        diagnostics::event(E::VoiceServer);
        allocationId=allocation;endpoint=ep;ticket=key;
    }else return;
    if(requested && !worker && !sessionId.isEmpty() && !endpoint.isEmpty() && !ticket.isEmpty())launch();
}
void VoiceController::begin(Target t,bool keepMuted,bool keepDeaf){
    if(!enabled || !online || !chat->session->nativeVoiceAvailable() || !awaitingLeave.isEmpty() ||
       !validId(t.guild) || !validId(t.channel) || t.guild!=roomsGuild ||
       (phase!=Phase::Idle && phase!=Phase::Failed))return;
    // Invalidate a menu action prepared before a room was deleted.
    if(std::none_of(rooms.cbegin(),rooms.cend(),
            [&](const Target &r){return r.channel==t.channel;}))return;
    stopTest();volumes.clear();
    target=t;wasActive=false;
    reconnects=0;duration.invalidate();deaf=keepDeaf;detail.clear();clock.start(1000);
    chat->media->checkPressure();
    if(rssKiB()>195*1024){end("Memory is low. Close heavy media before joining.");return;}
    join(true,keepMuted || deaf || !chat->isVisible() || chat->window()->isMinimized());
}
void VoiceController::join(bool manual,bool keepMuted){
    ++generation;
    securityGeneration=0;
    releaseMic();
    // The Gateway receives the intended mute state at join. The worker
    // stays muted until encryption is ready. Reconnects never open the mic.
    muted=!manual || push || joinMuted || keepMuted;
    lastBoot=bootMs();elapsed->setText("00:00");
    resetPeople();member(user,"You");
    const auto group=occupants.constFind(target.guild);
    if(group!=occupants.cend()){
        for(auto who=group->cbegin();who!=group->cend() && members.size()<512;++who){
            if(who->room!=target.channel || who.key()==user)continue;
            member(who.key(),who->name);
            if(who->muted)quiet.insert(who.key());
        }
    }
    serverDeaf=blocked=false;
    refreshPeople();
    diagnostics::event(diagnostics::Event::VoiceJoining);
    phase=Phase::Joining;
    watchRoutes();
    deadline.start(30000);
    requested=update();
    if(!requested){end("Voice connection is not ready.");return;}
    draw();
}
bool VoiceController::update(bool leave){
    if(!link || !online || !validId(target.guild) || !validId(target.channel))return false;
    if(leave)diagnostics::event(E::VoiceLeave);
    return link->updateVoiceState({{"guild_id",target.guild},
        {"channel_id",leave?QJsonValue(QJsonValue::Null):QJsonValue(target.channel)},
        {"self_mute",leave||muted||blocked||deaf},{"self_deaf",!leave&&deaf}});
}
void VoiceController::clearAllocation(){
    ticket.fill(0);ticket.clear();endpoint.clear();sessionId.clear();allocationId.clear();
}
void VoiceController::launch(){
    const auto program=workerPath();
    if(program.isEmpty()){end("Missing audio worker.");return;}
    const auto owner=generation;
    auto p=worker=new QProcess(this);
    p->setStandardErrorFile(QProcess::nullDevice());
    connect(p,&QProcess::readyReadStandardOutput,this,[this,p,owner]{
        if(p!=worker||owner!=generation)return;
        while(p==worker&&p->canReadLine())receiveWorker(p->readLine(1024).trimmed());
    });
    connect(p,&QProcess::errorOccurred,this,[this,p,owner](QProcess::ProcessError err){
        if(p==worker&&owner==generation&&err==QProcess::FailedToStart){
            diagnostics::event(E::VoiceSetupError);end("Could not start the audio worker.");
        }
    });
    connect(p,QOverload<int,QProcess::ExitStatus>::of(&QProcess::finished),this,[this,p,owner](int,QProcess::ExitStatus){
        if(p!=worker||owner!=generation)return;
        while(p==worker&&p->canReadLine())receiveWorker(p->readLine(1024).trimmed());
        if(p==worker){
            diagnostics::event(E::VoiceStopped);end("Audio worker stopped. Check PulseAudio and Opus.");
        }
    });
    Obj allocation{{"input",input},{"output",output},{"channel",target.channel},{"user",user},{"session",sessionId},{"endpoint",endpoint},{"ticket",ticket}};
    allocation["guild"]=target.guild;
    sentRoster=gatewayRoster();
    allocation["roster"]=sentRoster;
    allocation["require_codes"]=requireCodes;
    diagnostics::event(E::VoiceWorker);
    p->start(program,QStringList{});
    if(worker==p){
        QByteArray bytes=QJsonDocument(allocation).toJson(QJsonDocument::Compact)+'\n';
        p->write(bytes);bytes.fill(0);ticket.fill(0);ticket.clear();endpoint.clear();
        for(auto i=volumes.cbegin();i!=volumes.cend();++i)command({{"user",i.key()},{"volume",i.value()}});
        audio();
    }
}
void VoiceController::receiveWorker(QByteArray line){
    if(verificationEvent(line)||handleActivity(line))return;
    if(line=="endpoint-normalized")return diagnostics::event(E::VoiceEndpointNormalized);
    if(line=="endpoint-ok")return diagnostics::event(E::VoiceEndpointOk);
    if(line=="resolved")return diagnostics::event(E::VoiceResolved);
    if(line=="group-reset")return diagnostics::event(E::VoiceGroupReset);
    if(line=="group-retry")return diagnostics::event(E::VoiceGroupRetry);
    if(line=="group-restored")return diagnostics::event(E::VoiceGroupRestored);
    if(line=="voice-ws")return diagnostics::event(E::VoiceWebsocket);
    if(line=="voice-hello")return diagnostics::event(E::VoiceHello);
    if(line=="udp-discovery")return diagnostics::event(E::VoiceDiscovery);
    if(line=="udp-ready")return diagnostics::event(E::VoiceDiscovered);
    if(line=="first-rx")return diagnostics::event(E::VoiceReceived);
    if(line=="first-tx")return diagnostics::event(E::VoiceSent);
    if(line.startsWith("voice-close ")){
        bool valid=false;
        const auto code=line.mid(12).toInt(&valid);
        if(valid && line.size()==16)diagnostics::closed(code,true);
        return;
    }
    // Only accept the kind of readiness requested for this call. In
    // particular an automatic approval cannot satisfy an explicit code check.
    bool readyLine=false;
    quint64 readyGeneration=0;
    QString currentCode;
    const auto expected=requireCodes?QByteArray("verified "):QByteArray("encrypted ");
    if(line.startsWith(expected)){
        const auto fields=line.split(' ');
        if(fields.size()!=3)return;
        currentCode=formatPrivacyCode(fields[2]);
        bool valid=false;
        readyGeneration=fields[1].toULongLong(&valid);
        readyLine=valid && (phase==Phase::Joining || phase==Phase::Waiting) &&
                  readyGeneration!=0 && readyGeneration==securityGeneration+1 &&
                  fields[1]==QByteArray::number(readyGeneration) && !currentCode.isEmpty() &&
                  (!requireCodes || (!challenge.isEmpty() && privacyCode==currentCode));
    }
    // The transport can be connected in an empty room before a peer is
    // available. Keep this latch through rekeys and automatic reconnects.
    if(!joinedRoom && phase==Phase::Joining && (line=="transport" || readyLine)){
        joinedRoom=true;
        chat->desk.voiceSound(true);
    }
    if(line=="transport"){
        if(phase!=Phase::Joining)return;
        diagnostics::event(diagnostics::Event::VoiceTransport);
        phase=Phase::Waiting;
        deadline.stop();
    }else if(readyLine){
        clearCheck();
        privacyCode=currentCode;
        securityGeneration=readyGeneration;
        diagnostics::event(diagnostics::Event::VoiceReady);
        phase=Phase::Active;deadline.stop();wasActive=true;
        if(!duration.isValid())duration.start();
        audio();
    }else if(line=="securing" || line=="waiting"){
        if(phase!=Phase::Waiting && phase!=Phase::Active)return;
        clearCheck();
        // Backstop the worker's 15 s deadline without extending a pending wait.
        if(line=="securing"){
            diagnostics::event(E::VoiceSecuring);
            if(!deadline.isActive())deadline.start(20000);
        }else deadline.stop();
        phase=Phase::Waiting;
        // A participant change pauses capture. Preserve the user's mic
        // choice for this room, but never carry a held key through a rekey.
        if(held){releaseMic();update();}
        speaking.clear();audio();
    }else if(line=="mic-failed"){
        diagnostics::event(E::VoiceMic);
        releaseMic();audio();update();detail="Mic unavailable · Check input";
    }else if(line=="output-failed"){
        diagnostics::event(E::VoiceOutput);
        releaseMic();deaf=true;audio();update();detail="Check output · Deafened";
    }else if(line.startsWith("failed ")){
        const auto cause=line.mid(7);
        if(cause=="unauthorized"){
            diagnostics::event(diagnostics::Event::VoiceAuthRejected);
            rejectVoice("Discord rejected the voice session. Voice disabled for this sign-in.");
            return;
        }
        diagnostics::event(failureStage(cause));
        if((cause=="udp"&&wasActive)||cause=="connection"||cause=="dns"||cause=="connect"||cause=="timeout"){networkDrop();return;}
        if(cause=="speakers")end("Audio output unavailable. Check PulseAudio or PipeWire.");
        else if(cause=="discovery"||cause=="udp")end("Discord voice UDP connection failed.");
        else if(cause=="removed")end("Disconnected by Discord.");
        else if(cause=="roster")end("Voice participants did not match. Rejoin to check again.");
        else if(cause=="capacity")end("Room exceeds the voice participant limit.");
        else if(cause=="protocol")end("Discord voice protocol mismatch.");
        else if(cause=="group-limit"||cause=="group-timeout")end("Voice encryption could not be established or restored. Retry to rejoin.");
        else if(cause=="endpoint-domain")end("Unrecognised voice server domain.");
        else if(cause=="endpoint-port")end("Invalid voice server port.");
        else if(cause=="endpoint-address")end("Voice server resolved to a blocked address.");
        else if(cause.startsWith("endpoint"))end("Unrecognised voice server format. See diagnostics.");
        else if(cause=="tls")end("Voice TLS failed. Check your clock and CA certificates.");
        else if(cause=="upgrade")end("Voice WebSocket upgrade failed.");
        else end("Encrypted voice could not start. Audio stopped.");
        return;
    }
    draw();
}
QByteArray VoiceController::audioMode() const{
    if(deaf)return "deaf\n";
    if(muted||blocked||phase!=Phase::Active)return "muted\n";
    if(push&&!held)return "muted\n";
    return QByteArray(push?"hold ":"talk ")+QByteArray::number(securityGeneration)+'\n';
}
void VoiceController::audio(){
    if(worker)worker->write(audioMode());
}
void VoiceController::minimise(){
    stopTest();
    // The old call is idle during the wait for its leave acknowledgement.
    // Keep the mute even if the window is restored before the reply arrives.
    if(!nextRoom.channel.isEmpty())quietSwitch=true;
    if(!muted && requested){releaseMic();audio();update();draw();}
}
void VoiceController::stopWorker(){
    clearCheck();sentRoster={};
    if(!worker)return;
    auto p=worker;worker=nullptr;
    p->disconnect(this);
    if(p->state()!=QProcess::NotRunning){
        p->write("stop\n");p->closeWriteChannel();
        if(!p->waitForFinished(80)){p->kill();p->waitForFinished(150);}
    }
    p->deleteLater();
}
void VoiceController::end(QString reason){
    ++generation;
    deadline.stop();clock.stop();releaseMic();stopWorker();
    resetPeople();volumes.clear();chat->media->voiceKiB=0;
    if(requested&&update(true)){
        awaitingLeave=target.guild;leaveDeadline.start(4500);
    }
    clearAllocation();
    if(std::exchange(joinedRoom,false))chat->desk.voiceSound(false);
    requested=wasActive=false;muted=true;blocked=serverDeaf=false;
    if(reason.isEmpty())deaf=false; // Retry retains deafen until explicitly cleared.
    phase=reason.isEmpty()?Phase::Idle:Phase::Failed;detail=reason;
    duration.invalidate();if(phase==Phase::Idle)target={};
    watchRoutes();
    if(phase==Phase::Idle && online && awaitingLeave.isEmpty())selected();
    draw();
}
void VoiceController::networkDrop(){
    if(!wasActive||!online||reconnects>=2){end("Voice connection lost.");return;}
    diagnostics::event(E::VoiceReconnecting);
    ++generation;reconnects++;releaseMic();stopWorker();clearAllocation();
    resetPeople();detail.clear();chat->media->voiceKiB=0;
    phase=Phase::Reconnecting;muted=true;
    if(requested&&update(true)){
        awaitingLeave=target.guild;leaveDeadline.start(4500);
        requested=false;deadline.stop();
    }else deadline.start(1000);
    draw();
}
void VoiceController::timeout(){
    if(phase==Phase::Reconnecting&&awaitingLeave.isEmpty()){
        if(online)join(false);else end("Voice offline. Retry once connected.");
        return;
    }
    if(phase==Phase::Waiting){
        diagnostics::event(E::VoiceGroupTimeout);
        end("Voice encryption could not be established or restored. Retry to rejoin.");
        return;
    }
    diagnostics::event(E::VoiceTimeout);
    end("Voice timed out. Check View Channel and Connect permissions.");
}
void VoiceController::tick(){
    if(duration.isValid()){
        auto s=duration.elapsed()/1000;
        elapsed->setText(QString("%1:%2").arg(s/60,2,10,QChar('0')).arg(s%60,2,10,QChar('0')));
    }
    const auto now=bootMs();
    const bool suspended=lastBoot>0&&now-lastBoot>7000;
    lastBoot=now;
    if(suspended&&enabled&&online){networkDrop();return;}
    if(!worker)return;
    auto media=chat->media;
    media->voiceKiB=workerKiB();
    const auto bytes=qint64(media->combinedKiB())*1024;
    if(media->conserving||bytes>=qint64(media->budget)*1024*1024)media->checkPressure();
    if(bytes>238000000)end("Voice stopped to limit memory use.");
}
int VoiceController::workerKiB() const{
    auto child=worker?worker:meter;
    if(!child||child->processId()<=0)return 0;
    QFile mem("/proc/"+QString::number(child->processId())+"/statm");
    if(!mem.open(QIODevice::ReadOnly))return 0;
    const auto pages=mem.readLine(256).split(' ').value(1).toLongLong();
    return int(pages*sysconf(_SC_PAGESIZE)/1024);
}
