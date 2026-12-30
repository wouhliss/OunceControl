# SPDX-License-Identifier: MIT
# OunceControl — Switch 2 Multi-Controller Bridge for kaiHEN
#
# Targets:
#   make all       -> builds ounce-control.nso, ounce-control.nro, libounce_control_rumble.so
#   make plugin    -> builds ounce-control.nso          (deploy to sdmc:/kaihen/plugins/ounce-control.nso)
#   make client    -> builds ounce-control.nro          (deploy to sdmc:/switch/ounce-control.nro)
#   make preload   -> builds libounce_control_rumble.so (deploy to sdmc:/kaihen/preload/libounce_control_rumble.so)
#   make stage-sd  -> stages SD layout under dist/
#   make test      -> compiles & runs host C++20 verification suite (no DEVKITPRO required)
#   make clean     -> removes build outputs

BUILD           := build
DIST            := dist

PLUGIN_TARGET   := ounce-control.nso
CLIENT_TARGET   := ounce-control.nro
PRELOAD_TARGET  := libounce_control_rumble.so

PLUGIN_SRCS     := plugin/source/main.cpp
CLIENT_SRCS     := client/source/main.cpp
PRELOAD_SRCS    := preload/source/rumble_preload.cpp
TEST_SRC        := tests/verify_ps5_bridge.cpp

# Vendored freestanding AArch64 PIE controller DSP library
GAMEPAD_DSP_DIR  ?= third_party/gamepad-dsp-engine
GAMEPAD_DSP_INC  := $(GAMEPAD_DSP_DIR)/include
GAMEPAD_DSP_SRCS := $(wildcard $(GAMEPAD_DSP_DIR)/src/*.cpp)
GAMEPAD_DSP_HDRS := $(wildcard $(GAMEPAD_DSP_INC)/*.hpp $(GAMEPAD_DSP_INC)/*.h $(GAMEPAD_DSP_DIR)/src/*.hpp)
GAMEPAD_DSP_OBJS := $(patsubst $(GAMEPAD_DSP_DIR)/src/%.cpp,$(BUILD)/plugin/dsp/%.o,$(GAMEPAD_DSP_SRCS))

COMMON_HEADERS  := include/ps5_protocol.hpp $(GAMEPAD_DSP_HDRS)
PLUGIN_HEADERS  := $(COMMON_HEADERS) include/sw2_ipc.hpp

# Host C++20 verification toolchain
HOST_CXX        ?= clang++
HOST_CXXFLAGS   := -std=c++20 -O2 -Wall -Wextra -Werror -Iinclude -I$(GAMEPAD_DSP_INC) -I$(GAMEPAD_DSP_DIR)/src
TEST_BIN        := $(BUILD)/tests/verify_ps5_bridge

# Switch 2 ounce-devkit toolchain (validated only for device targets)
DEVKITPRO       ?= /opt/devkitpro
export DEVKITPRO
PREFIX          := $(DEVKITPRO)/devkitA64/bin/aarch64-none-elf-
ELF2NSO         := $(DEVKITPRO)/tools/bin/elf2nso
ELF2NRO         := $(DEVKITPRO)/tools/bin/elf2nro
NACPTOOL        := $(DEVKITPRO)/tools/bin/nacptool

# Optional override for a local libkaihen build directory (with pluginServiceAcceptExit)
KAIHEN_LIB_DIR  ?=
ifneq ($(strip $(KAIHEN_LIB_DIR)),)
ifneq ($(wildcard $(KAIHEN_LIB_DIR)/include/kaihen/plugin.h),)
KAIHEN_INC_FLAG := -isystem $(KAIHEN_LIB_DIR)/include
KAIHEN_LIB_FLAG := -L$(KAIHEN_LIB_DIR)/build
else
KAIHEN_INC_FLAG :=
KAIHEN_LIB_FLAG :=
endif
else
KAIHEN_INC_FLAG :=
KAIHEN_LIB_FLAG :=
endif

ifneq ($(wildcard $(DEVKITPRO)/libounce/switch2_cpu.mk),)
include $(DEVKITPRO)/libounce/switch2_cpu.mk
else
SWITCH2_CPU     := -mcpu=cortex-a78c+crypto
endif

APP_TITLE       := OunceControl
APP_AUTHOR      := OunceControl
APP_VERSION     := 1.0.2-beta.1

ifneq ($(strip $(DEVKITPRO)),)
MTP_FLAG        := $(shell $(PREFIX)g++ -mtp=soft -x c -c /dev/null -o /dev/null 2>/dev/null && echo -mtp=soft)
else
MTP_FLAG        := -mtp=soft
endif

SWITCH_ARCH     := $(SWITCH2_CPU) $(MTP_FLAG) -fPIE
SHARED_ARCH     := $(SWITCH2_CPU) $(MTP_FLAG) -fPIC -ftls-model=initial-exec

SWITCH_COMMON_CXXFLAGS := -std=c++20 -O2 -Wall -Wextra -fno-exceptions -fno-rtti \
	-fno-threadsafe-statics -fno-asynchronous-unwind-tables -fno-unwind-tables \
	-ffunction-sections -fdata-sections \
	-D__SWITCH__ -D__SWITCH2__ \
	-Iinclude \
	-I$(GAMEPAD_DSP_INC) \
	$(KAIHEN_INC_FLAG) \
	-isystem $(DEVKITPRO)/portlibs/switch2/include \
	-isystem $(DEVKITPRO)/libounce/include

PLUGIN_CXXFLAGS  := $(SWITCH_ARCH) $(SWITCH_COMMON_CXXFLAGS)
DSP_CXXFLAGS     := $(PLUGIN_CXXFLAGS) -I$(GAMEPAD_DSP_DIR)/src
CLIENT_CXXFLAGS  := $(SWITCH_ARCH) $(SWITCH_COMMON_CXXFLAGS)
PRELOAD_CXXFLAGS := $(SHARED_ARCH) $(SWITCH_COMMON_CXXFLAGS)

SWITCH_LDFLAGS   := $(SWITCH_ARCH) -specs=$(DEVKITPRO)/libounce/switch.specs -Wl,--gc-sections
PRELOAD_LDFLAGS  := $(SHARED_ARCH) -specs=$(DEVKITPRO)/libounce/switch_shared.specs \
	-shared -Wl,-soname,libounce_control_rumble.so -Wl,--as-needed -Wl,--gc-sections

PLUGIN_LIBS      := $(KAIHEN_LIB_FLAG) -L$(DEVKITPRO)/portlibs/switch2/lib -L$(DEVKITPRO)/libounce/lib \
	-Wl,--start-group -lkaihen_plugin -lounce_core -lc -lsysbase -lm -lgcc -Wl,--end-group
CLIENT_LIBS      := -L$(DEVKITPRO)/portlibs/switch2/lib -L$(DEVKITPRO)/libounce/lib \
	-Wl,--start-group -lounce -lc -lsysbase -lm -lgcc -Wl,--end-group
PRELOAD_LIBS     := -L$(DEVKITPRO)/portlibs/switch2/lib/shared \
	-L$(DEVKITPRO)/portlibs/switch2/lib \
	-L$(DEVKITPRO)/libounce/lib/shared

PLUGIN_OBJS      := $(BUILD)/plugin/main.o $(GAMEPAD_DSP_OBJS)
CLIENT_OBJS      := $(BUILD)/client/main.o
PRELOAD_OBJS     := $(BUILD)/preload/rumble_preload.o

.PHONY: all plugin client preload stage-sd test clean check-devkitpro

all: plugin client preload

plugin: check-devkitpro $(PLUGIN_TARGET)

client: check-devkitpro $(CLIENT_TARGET)

preload: check-devkitpro $(PRELOAD_TARGET)

check-devkitpro:
	@if [ -z "$(strip $(DEVKITPRO))" ]; then \
		echo "Error: Please set DEVKITPRO in your environment (ounce-devkit)." >&2; \
		exit 1; \
	fi
	@if [ ! -d "$(DEVKITPRO)/libounce" ]; then \
		echo "Error: $(DEVKITPRO)/libounce not found. Install ounce-devkit / libounce first." >&2; \
		exit 1; \
	fi

$(BUILD)/plugin $(BUILD)/plugin/dsp $(BUILD)/client $(BUILD)/preload $(BUILD)/tests:
	mkdir -p $@

# ---------------------------------------------------------------------------
# 1. Background Plugin: /kaihen/plugins/ounce-control.nso
# ---------------------------------------------------------------------------
$(BUILD)/plugin/main.o: $(PLUGIN_SRCS) $(PLUGIN_HEADERS) | $(BUILD)/plugin
	$(PREFIX)g++ $(PLUGIN_CXXFLAGS) -c $< -o $@

$(BUILD)/plugin/dsp/%.o: $(GAMEPAD_DSP_DIR)/src/%.cpp $(GAMEPAD_DSP_HDRS) | $(BUILD)/plugin/dsp
	$(PREFIX)g++ $(DSP_CXXFLAGS) -c $< -o $@

$(BUILD)/plugin/ounce-control.elf: $(PLUGIN_OBJS)
	$(PREFIX)g++ $(SWITCH_LDFLAGS) $(PLUGIN_OBJS) $(PLUGIN_LIBS) -o $@

$(PLUGIN_TARGET): $(BUILD)/plugin/ounce-control.elf
	$(ELF2NSO) $< $@

# ---------------------------------------------------------------------------
# 2. Interactive Pairing & Config Client: /switch/ounce-control.nro
# ---------------------------------------------------------------------------
CLIENT_HEADERS   := $(COMMON_HEADERS) client/source/ui_renderer.hpp client/source/font_atlas.h client/source/controller_art.hpp

$(BUILD)/client/main.o: $(CLIENT_SRCS) $(CLIENT_HEADERS) | $(BUILD)/client
	$(PREFIX)g++ $(CLIENT_CXXFLAGS) -c $< -o $@

$(BUILD)/client/ounce-control.elf: $(CLIENT_OBJS)
	$(PREFIX)g++ $(SWITCH_LDFLAGS) $^ $(CLIENT_LIBS) -o $@

$(BUILD)/client/ounce-control.nacp: Makefile | $(BUILD)/client
	$(NACPTOOL) --create "$(APP_TITLE)" "$(APP_AUTHOR)" "$(APP_VERSION)" $@

$(CLIENT_TARGET): $(BUILD)/client/ounce-control.elf $(BUILD)/client/ounce-control.nacp
	$(ELF2NRO) $< $@ --nacp=$(BUILD)/client/ounce-control.nacp

# ---------------------------------------------------------------------------
# 3. Dynamically Linked Homebrew Rumble Preload: /kaihen/preload/libounce_control_rumble.so
# ---------------------------------------------------------------------------
$(BUILD)/preload/rumble_preload.o: $(PRELOAD_SRCS) $(COMMON_HEADERS) | $(BUILD)/preload
	$(PREFIX)g++ $(PRELOAD_CXXFLAGS) -c $< -o $@

$(BUILD)/preload/libounce_control_rumble.elf: $(PRELOAD_OBJS)
	$(PREFIX)g++ $(PRELOAD_LDFLAGS) $^ $(PRELOAD_LIBS) -o $@

$(PRELOAD_TARGET): $(BUILD)/preload/libounce_control_rumble.elf
	$(ELF2NRO) $< $@

# ---------------------------------------------------------------------------
# 4. SD Card Staging Layout
# ---------------------------------------------------------------------------
stage-sd: all
	mkdir -p $(DIST)/kaihen/plugins $(DIST)/switch $(DIST)/kaihen/preload $(DIST)/kaihen/controllers
	cp $(PLUGIN_TARGET) $(DIST)/kaihen/plugins/ounce-control.nso
	cp $(CLIENT_TARGET) $(DIST)/switch/ounce-control.nro
	cp $(PRELOAD_TARGET) $(DIST)/kaihen/preload/libounce_control_rumble.so
	cp README.md $(DIST)/README.md

# ---------------------------------------------------------------------------
# 5. Host C++20 Unit-Test & Verification Suite (no DEVKITPRO required)
# ---------------------------------------------------------------------------
$(TEST_BIN): $(TEST_SRC) $(GAMEPAD_DSP_SRCS) $(CLIENT_HEADERS) | $(BUILD)/tests
	$(HOST_CXX) $(HOST_CXXFLAGS) $(TEST_SRC) $(GAMEPAD_DSP_SRCS) -o $@

test: $(TEST_BIN)
	./$(TEST_BIN)

clean:
	rm -rf $(BUILD) $(DIST) $(PLUGIN_TARGET) $(CLIENT_TARGET) $(PRELOAD_TARGET) \
		ps5-bridge.nso ps5-pair.nro libps5_rumble.so
