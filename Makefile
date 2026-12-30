# TSTO Vita - plain Makefile for VitaSDK (arm-vita-eabi).
#   make                 -> tsto-vita.vpk
#   make VITASDK=/path   (default /usr/local/vitasdk)
# The bench (32-bit ARM Linux under qemu) is built and run by tests/run_bench.sh instead.

TITLE_ID   = TSTO00001
APP_NAME   = tsto-vita
APP_SHORT  = TSTO Vita
APP_TITLE  = TSTO Vita (test build)
APP_VER    = 00.56
VITASDK   ?= /usr/local/vitasdk
PREFIX     = $(VITASDK)/bin/arm-vita-eabi
CC         = $(PREFIX)-gcc
CXX        = $(PREFIX)-g++
BIN        = $(VITASDK)/bin

SRCS = $(wildcard src/core/*.c) $(wildcard src/loader/*.c) $(wildcard src/android/*.c) $(wildcard src/jni/*.c) \
       $(wildcard src/game/*.c) $(wildcard src/gfx/*.c) $(wildcard src/audio/*.c) \
       $(wildcard src/setup/*.c) $(wildcard src/server/*.c) $(wildcard src/content/*.c) $(wildcard src/ui/*.c) $(wildcard src/platform/vita/*.c)
ASMS = src/loader/trampoline.S src/android/setjmp.S src/game/patches.S
# libdeflate (libs/libdeflate, MIT): only what unpacks
DEFLATE = build/libdeflate/deflate_decompress.c.o build/libdeflate/utils.c.o
OBJS = $(patsubst src/%,build/%.o,$(SRCS) $(ASMS)) $(DEFLATE)

CFLAGS  = -O2 -g -Wall -Wextra -Wno-format-truncation -Wno-unused-parameter -ffunction-sections -fdata-sections \
          -mcpu=cortex-a9 -mfpu=neon -mfloat-abi=hard -std=gnu11
# make OWNER=1: Cheats > Missions is there from the first start on (pause_owner() in src/ui/pause.h). Not for a build that others get
ifdef OWNER
CFLAGS += -DOWNER_BUILD
endif
# -u: nothing in the program refers to this setting, so --gc-sections would drop it (as in 0.2.4 and earlier, which ran on
# the 256 KB stack a Vita app gets by default). The rule for the .elf checks that it is there.
# __sce_headroom: room behind the code for the module's information. Without it the build stops at "Cannot allocate ...
# at end of segment 0" when the code happens to end right before the data.
LDFLAGS = -Wl,-q -Wl,--gc-sections -Wl,-u,sceUserMainThreadStackSize -Wl,--no-warn-execstack -Wl,-z,nocopyreloc \
          -Wl,--defsym,__sce_headroom=0x2000
LIBS    = -lvitashark -lSceShaccCgExt -lmathneon -ltaihen_stub -lSceShaccCg_stub -lSceKernelDmacMgr_stub \
          $(OPENAL) -lkubridge_stub -lSceGxm_stub -lSceDisplay_stub -lSceCtrl_stub -lSceTouch_stub -lSceAudio_stub \
          -lSceAudioIn_stub -lSceAppMgr_stub -lSceLiveArea_stub -lSceAppUtil_stub -lScePower_stub -lSceRtc_stub -lSceSysmodule_stub \
          -lSceCommonDialog_stub -lSceIme_stub -lSceLibKernel_stub -lScePhotoExport_stub -lstdc++ -lz -lpthread -lm -lc

# OpenAL Soft from the VitaSDK, but its memory comes from src/audio/sound_memory.c
OPENAL    = build/libopenal.a
SOUND_MEMORY = malloc calloc realloc free strdup aligned_alloc

# vitaGL (libs/vitaGL, LGPL-3, our changes in libs/vitaGL/TSTO-CHANGES.md): built from source with its checks on, so that
# a failed shader or a wrong call is a line in log.txt instead of a crash
VGL       = libs/vitaGL/source
VGL_SRCS  = $(wildcard $(VGL)/*.c $(VGL)/utils/*.c $(VGL)/utils/*.cpp $(VGL)/utils/preprocessor/*.cpp)
VGL_OBJS  = $(patsubst $(VGL)/%,build/vitagl/%.o,$(VGL_SRCS))
VGL_FLAGS = -g -O3 -ffunction-sections -fdata-sections -ffast-math -mtune=cortex-a9 -mfpu=neon -mfp16-format=ieee -w -Wno-incompatible-pointer-types -I$(VGL) -DVGL_GIT_HASH='"tsto"' \
            -DSKIP_SPLASHSCREEN -DLOG_ERRORS -DVGL_LOG_FUNCTION=vitagl_log

all: $(APP_NAME).vpk

build/%.c.o: src/%.c
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) -c $< -o $@

build/libdeflate/%.c.o: libs/libdeflate/lib/%.c
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) -O3 -c $< -o $@

build/%.S.o: src/%.S
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) -c $< -o $@

$(patsubst src/%,build/%.o,$(wildcard src/gfx/*.c src/platform/vita/*.c)): CFLAGS += -I$(VGL)

build/vitagl/%.c.o: $(VGL)/%.c
	@mkdir -p $(dir $@)
	$(CC) $(VGL_FLAGS) -c $< -o $@

build/vitagl/%.cpp.o: $(VGL)/%.cpp
	@mkdir -p $(dir $@)
	$(CXX) $(filter-out -Wno-incompatible-pointer-types,$(VGL_FLAGS)) -fexceptions -std=gnu++11 -c $< -o $@

$(OPENAL): $(VITASDK)/arm-vita-eabi/lib/libopenal.a Makefile
	@mkdir -p $(dir $@)
	$(PREFIX)-objcopy $(foreach f,$(SOUND_MEMORY),--redefine-sym $(f)=sound_$(f)) $< $@

build/$(APP_NAME).elf: $(OBJS) $(VGL_OBJS) $(OPENAL) Makefile
	$(CC) $(CFLAGS) $(LDFLAGS) $(OBJS) $(VGL_OBJS) $(LIBS) -o $@
	@$(PREFIX)-nm $@ | grep -q ' sceUserMainThreadStackSize$$' || { rm -f $@; echo "the main thread's stack size got lost in the link"; exit 1; }

build/$(APP_NAME).velf: build/$(APP_NAME).elf
	$(BIN)/vita-elf-create $< $@

build/eboot.bin: build/$(APP_NAME).velf
	$(BIN)/vita-make-fself -s -c $< $@

build/param.sfo: Makefile
	@mkdir -p build
	$(BIN)/vita-mksfoex -s TITLE_ID=$(TITLE_ID) -s APP_VER=$(APP_VER) -s STITLE="$(APP_SHORT)" -d ATTRIBUTE2=12 "$(APP_TITLE)" $@

$(APP_NAME).vpk: build/eboot.bin build/param.sfo $(wildcard ui/*.bin)
	$(BIN)/vita-pack-vpk -s build/param.sfo -b build/eboot.bin \
		-a sce_sys/icon0.png=sce_sys/icon0.png \
		-a sce_sys/livearea/contents/bg.png=sce_sys/livearea/contents/bg.png \
		-a sce_sys/livearea/contents/startup.png=sce_sys/livearea/contents/startup.png \
		$(foreach f,$(wildcard ui/*.bin),-a $(f)=$(f)) \
		-a sce_sys/livearea/contents/template.xml=sce_sys/livearea/contents/template.xml \
		$@

clean:
	rm -rf build $(APP_NAME).vpk

.PHONY: all clean
.DELETE_ON_ERROR:          # a step that fails leaves no half-made file for the next make
