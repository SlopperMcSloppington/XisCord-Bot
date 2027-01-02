# SPDX-License-Identifier: GPL-3.0-only
CXX ?= c++
CXXFLAGS ?= -O2
# The release build uses link-time optimisation. Normal development builds
# keep fast incremental linking. No build-machine-specific CPU instructions.
ifeq ($(RELEASE),1)
CXXFLAGS += -flto=3 -fvisibility=hidden -fvisibility-inlines-hidden -ffunction-sections -fdata-sections
LDFLAGS += -flto=3 -Wl,--gc-sections
endif
PREFIX ?= /usr/local
PKGS = Qt5Widgets Qt5Network libcrypto gio-2.0 libpulse
QT_CFLAGS ?= $(shell pkg-config --cflags $(PKGS))
QT_LIBS ?= $(shell pkg-config --libs $(PKGS))
CPPFLAGS += -I. -DQT_NO_DEBUG $(QT_CFLAGS)
# libsecret is optional at runtime, including on minimal Void desktops.
build/native/keyring.o: CPPFLAGS += $(shell pkg-config --cflags libsecret-1)
FLAGS = -std=c++17 -fPIC -pthread -Wall -Wextra -Wpedantic
LDLIBS += $(QT_LIBS) -pthread
SOUP_LIBS ?= $(shell pkg-config --libs libsoup-3.0 2>/dev/null)
SOUP_CFLAGS ?= $(shell pkg-config --cflags libsoup-3.0)
ifneq ($(strip $(SOUP_LIBS)),)
CPPFLAGS += -DXC_SOUP $(SOUP_CFLAGS)
LDLIBS += $(SOUP_LIBS)
UI_TEST_LINK = -Wl,--wrap=soup_session_websocket_connect_async,--wrap=soup_session_websocket_connect_finish
else ifneq ($(MAKECMDGOALS),check-native)
$(error XisCord Bot needs libsoup 3 development files)
endif
CORE = native/upload.cpp native/emoji.cpp native/protocol.cpp native/activity.cpp native/media.cpp
SOURCES = state.cpp native/botstore.cpp native/keyring.cpp diagnostics.cpp voice/controller.cpp voice/verification.cpp voice/rooms.cpp voice/view.cpp icons.cpp voice/devices.cpp voice/controls.cpp $(CORE) client.cpp demo.cpp widgets.cpp media.cpp desktop.cpp activity.cpp direct.cpp chat.cpp messages.cpp timeline.cpp window.cpp gateway.cpp preferences.cpp viewport.cpp formatting.cpp clips.cpp compose.cpp extras.cpp system.cpp cache.cpp compact.cpp originals.cpp
OBJECTS = $(SOURCES:%.cpp=build/%.o)
DOCS = README.md CREDITS.md LICENSE THIRD-PARTY.txt
DATA = assets sounds theme.qss xiscord.svg check.svg emoji.txt demo.json

.PHONY: all bot clean test check check-bot check-audio check-native
CARGO ?= cargo
RUSTDIR = voice/rust
RUSTBIN = $(RUSTDIR)/target/release/xiscord_audio
all: bot
bot: build/bot/xiscord-bot build/bot/xiscord-bot-audio
	@cp -r $(DATA) packaging/start-bot build/bot/
	@cp packaging/start-bot build/bot/start
build/bot/xiscord-bot-audio: $(wildcard $(RUSTDIR)/src/*.rs) $(RUSTDIR)/Cargo.toml $(RUSTDIR)/Cargo.lock
	cd $(RUSTDIR) && $(CARGO) build --release --locked
	install -Dm755 $(RUSTBIN) $@
	@test "$$($@ --check)" = xiscord-3-guild-audio-v4
build/bot/xiscord-bot: $(OBJECTS) build/main.o
	@mkdir -p $(@D)
	$(CXX) $(LDFLAGS) $^ $(LDLIBS) -o $@
build/%.o: %.cpp
	@mkdir -p $(dir $@)
	$(CXX) $(CPPFLAGS) $(CXXFLAGS) $(FLAGS) -MMD -MP -c $< -o $@
build/bot_test: $(OBJECTS) build/tests/bot_test.o
	$(CXX) $(LDFLAGS) $(UI_TEST_LINK) $^ $(LDLIBS) -o $@
build/native_test: tests/native_test.cpp native/media.cpp native/upload.cpp native/upload.hpp native/emoji.cpp native/emoji_names.inc native/protocol.cpp native/activity.cpp native/backend.hpp
	@mkdir -p $(@D)
	$(CXX) $(CXXFLAGS) $(FLAGS) -I. $(filter %.cpp,$^) -o $@
check-native: build/native_test
	./build/native_test
test check: check-bot check-native
	cd $(RUSTDIR) && $(CARGO) test --release --locked
check-bot: bot build/bot_test
	@cp -r $(DATA) build/bot/xiscord-bot-audio build/
	./build/bot/start-bot --check
	QT_QPA_PLATFORM=offscreen ./build/bot_test
check-audio: bot
	./tests/virtual-call.sh
clean:
	rm -rf build $(RUSTDIR)/target
-include $(OBJECTS:.o=.d) build/main.d build/tests/bot_test.d

build/store_test: build/native/botstore.o build/native/keyring.o build/tests/store_test.o
	$(CXX) $(LDFLAGS) $^ $(LDLIBS) -o $@
-include build/tests/store_test.d
.PHONY: check-store
check-store: build/store_test
	./build/store_test
test check: check-store

.PHONY: benchmark
build/performance: $(OBJECTS) build/tests/performance.o
	$(CXX) $(LDFLAGS) $^ $(LDLIBS) -o $@
benchmark: build/performance
	@cp -r $(DATA) build/
	QT_QPA_PLATFORM=offscreen ./build/performance
-include build/tests/performance.d
