# RocketStore for PS4. Build: . ../toolchain/env.sh && make
TITLE       := RocketStore
APP_VERSION := 0.7.7
# the catalog RocketStore reads: catalog/dist of the GitHub repo
GITHUB_REPO ?= Gizooyx/RocketStore
CATALOG_URL := https://raw.githubusercontent.com/$(GITHUB_REPO)/main/catalog/dist
# param.sfo form of the version: 0.5.9 -> 00.59
VERSION     := $(shell echo $(APP_VERSION) | awk -F. '{printf "%02d.%d%d", $$1, $$2, $$3}')
TITLE_ID    := RCKT00001
CONTENT_ID  := IV0000-RCKT00001_00-ROCKETSTORE00000

LIBS := -lc -lkernel -lSceUserService -lSceVideoOut -lSceAudioOut -lScePad -lSceSysmodule -lSceFreeType \
        -lSceSystemService -lSceRtc -lSceImeDialog -lSceCommonDialog -lSceNet -lSceSsl -lSceHttp -lSceAppInstUtil -lSceBgft -lSDL2 -lSDL2_image -lm

TOOLCHAIN := $(OO_PS4_TOOLCHAIN)
INTDIR    := build
CFILES    := $(wildcard src/*.c)
OBJS      := $(patsubst src/%.c, $(INTDIR)/%.o, $(CFILES))
POLAR     := ../toolchain/ports/oosdk_libraries/polarssl-1.3.9
POBJS     := $(patsubst $(POLAR)/library/%.c, $(INTDIR)/polar/%.o, $(wildcard $(POLAR)/library/*.c))
ASSETS    := $(wildcard assets/fonts/*) $(wildcard assets/audio/*)
LIBMODULES := $(wildcard sce_module/*)

CFLAGS  := --target=x86_64-pc-freebsd12-elf -fPIC -funwind-tables -O2 -std=gnu11 -Wall -Wno-unused-function \
           -isysroot $(TOOLCHAIN) -isystem $(TOOLCHAIN)/include -I$(POLAR)/include -DPOLARSSL_NO_PLATFORM_ENTROPY -D_FILE_OFFSET_BITS=64 \
           -DOS_VERSION='"$(APP_VERSION)"' -DOS_TITLE_ID='"$(TITLE_ID)"' -DOS_SFO_VERSION='"$(VERSION)"' -DOS_CATALOG_URL='"$(CATALOG_URL)"' -c
LDFLAGS := -m elf_x86_64 -pie --script $(TOOLCHAIN)/link.x --eh-frame-hdr -L$(TOOLCHAIN)/lib $(LIBS) $(TOOLCHAIN)/lib/crt1.o
BIN := $(TOOLCHAIN)/bin/linux

_unused := $(shell mkdir -p $(INTDIR)/polar)

all: $(CONTENT_ID).pkg

$(CONTENT_ID).pkg: pkg.gp4
	$(BIN)/PkgTool.Core pkg_build $< .

pkg.gp4: eboot.bin sce_sys/about/right.sprx sce_sys/param.sfo sce_sys/icon0.png $(LIBMODULES) $(ASSETS)
	$(BIN)/create-gp4 -out $@ --content-id=$(CONTENT_ID) --files "$^"

sce_sys/param.sfo: Makefile
	$(BIN)/PkgTool.Core sfo_new $@
	$(BIN)/PkgTool.Core sfo_setentry $@ APP_TYPE --type Integer --maxsize 4 --value 1
	$(BIN)/PkgTool.Core sfo_setentry $@ APP_VER --type Utf8 --maxsize 8 --value '$(VERSION)'
	$(BIN)/PkgTool.Core sfo_setentry $@ ATTRIBUTE --type Integer --maxsize 4 --value 34
	$(BIN)/PkgTool.Core sfo_setentry $@ CATEGORY --type Utf8 --maxsize 4 --value 'gd'
	$(BIN)/PkgTool.Core sfo_setentry $@ CONTENT_ID --type Utf8 --maxsize 48 --value '$(CONTENT_ID)'
	$(BIN)/PkgTool.Core sfo_setentry $@ DOWNLOAD_DATA_SIZE --type Integer --maxsize 4 --value 0
	$(BIN)/PkgTool.Core sfo_setentry $@ SYSTEM_VER --type Integer --maxsize 4 --value 0
	$(BIN)/PkgTool.Core sfo_setentry $@ TITLE --type Utf8 --maxsize 128 --value '$(TITLE)'
	$(BIN)/PkgTool.Core sfo_setentry $@ TITLE_ID --type Utf8 --maxsize 12 --value '$(TITLE_ID)'
	$(BIN)/PkgTool.Core sfo_setentry $@ VERSION --type Utf8 --maxsize 8 --value '$(VERSION)'

eboot.bin: $(OBJS) $(POBJS)
	ld.lld $(OBJS) $(POBJS) -o $(INTDIR)/rocketstore.elf $(LDFLAGS)
	$(BIN)/create-fself -in=$(INTDIR)/rocketstore.elf -out=$(INTDIR)/rocketstore.oelf --eboot "eboot.bin" --paid 0x3800000000000011

$(INTDIR)/%.o: src/%.c src/common.h src/ui.inc Makefile
	clang $(CFLAGS) -o $@ $<

$(INTDIR)/polar/%.o: $(POLAR)/library/%.c
	clang $(CFLAGS) -w -o $@ $<

clean:
	rm -rf $(CONTENT_ID).pkg pkg.gp4 sce_sys/param.sfo eboot.bin $(INTDIR)
