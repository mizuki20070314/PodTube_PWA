# PodTube for iPhone 3G: builds out/Payload/PodTube3G.app, out/PodTube3G.ipa and
# out/report.txt for armv6 / iOS 4.2. Host: Ubuntu 24.04 with the toolchain from
# tools/build-toolchain.sh and the SDK from tools/fetch-sdk.sh. See docs/BUILD.md.
#
# Everything below can be overridden on the command line, e.g.
#   make SDK=$HOME/pt-cache/sdk/iPhoneOS4.3.sdk TOOLDIR=$HOME/pt-cache/toolchain/bin

APP     := PodTube3G
MIN_IOS := 4.2
OUT     ?= out

SDK     ?= $(HOME)/pt-cache/sdk/iPhoneOS4.3.sdk
TOOLDIR ?= $(HOME)/pt-cache/toolchain/bin
CLANG   ?= clang-18
# Not LD/LDID: make has a built-in LD (= ld), which would silently win over ?=.
PT_LD   ?= $(TOOLDIR)/arm-apple-darwin11-ld
PT_LDID ?= $(TOOLDIR)/ldid
PYTHON  ?= python3

RES    := App/Resources
BIN    := $(OUT)/bin/$(APP)
APPDIR := $(OUT)/Payload/$(APP).app
IPA    := $(OUT)/$(APP).ipa
REPORT := $(OUT)/report.txt

# Every .m/.c under App/, plus BearSSL's C sources once the vendored tree exists.
APP_SRCS     := $(shell find App -type f \( -name '*.m' -o -name '*.c' \) | sort)
BEARSSL_SRCS := $(shell if [ -d ThirdParty/bearssl/src ]; then find ThirdParty/bearssl/src -type f -name '*.c' | sort; fi)
SRCS         := $(APP_SRCS) $(BEARSSL_SRCS)
OBJS         := $(patsubst %,$(OUT)/obj/%.o,$(SRCS))
DEPS         := $(OBJS:.o=.d)

INCLUDES := -I App
ifneq ($(wildcard ThirdParty/bearssl/inc),)
INCLUDES += -I ThirdParty/bearssl/inc -I ThirdParty/bearssl/src
endif

# armv6 only, ARM mode, MRC. -Wno-overriding-option: the triple and
# -miphoneos-version-min say the same thing; keep both as documented.
TARGET_FLAGS := -target armv6-apple-ios$(MIN_IOS) -arch armv6 -isysroot $(SDK) \
                -miphoneos-version-min=$(MIN_IOS) -mno-thumb
CFLAGS_ALL   := $(TARGET_FLAGS) -O2 -g0 -Wall -Wno-overriding-option -MMD -MP -DPT_HAVE_ZLIB=1 $(INCLUDES) $(CFLAGS_EXTRA)
OBJC_FLAGS   := -fno-objc-arc

# Link with cctools-port's ld64 directly (no driver): crt1.3.1.o gives the
# LC_UNIXTHREAD entry that iOS < 6 expects. -lgcc_s.1 provides __udivsi3 & co.
FRAMEWORKS := Foundation CoreFoundation UIKit CoreGraphics QuartzCore MediaPlayer AudioToolbox SystemConfiguration CFNetwork
LDFLAGS_ALL := -arch armv6 -syslibroot $(SDK) -ios_version_min $(MIN_IOS) -headerpad 0x1000 \
               -L$(SDK)/usr/lib -F$(SDK)/System/Library/Frameworks
LIBS        := $(addprefix -framework ,$(FRAMEWORKS)) -lobjc -lSystem -lgcc_s.1 -lz
CRT1        := $(SDK)/usr/lib/crt1.3.1.o

LINKTEST := $(OUT)/linktest/DivTest

.PHONY: all clean linktest
all: linktest $(IPA) $(REPORT)

$(OUT)/obj/%.m.o: %.m
	@mkdir -p $(dir $@)
	$(CLANG) $(CFLAGS_ALL) $(OBJC_FLAGS) -c $< -o $@

$(OUT)/obj/%.c.o: %.c
	@mkdir -p $(dir $@)
	$(CLANG) $(CFLAGS_ALL) -c $< -o $@

$(BIN): $(OBJS)
	@mkdir -p $(dir $@)
	$(PT_LD) $(LDFLAGS_ALL) -o $@ $(CRT1) $(OBJS) $(LIBS)

$(APPDIR)/$(APP): $(BIN)
	@mkdir -p $(APPDIR)
	cp $(BIN) $@
	$(PT_LDID) -S -Hsha1 $@

$(APPDIR)/Info.plist: $(RES)/Info.plist
	@mkdir -p $(APPDIR)
	cp $< $@

$(APPDIR)/Icon.png: $(RES)/Icon.png
	@mkdir -p $(APPDIR)
	cp $< $@

$(APPDIR)/PkgInfo:
	@mkdir -p $(APPDIR)
	printf 'APPL????' > $@

$(IPA): $(APPDIR)/$(APP) $(APPDIR)/Info.plist $(APPDIR)/Icon.png $(APPDIR)/PkgInfo
	rm -f $@
	cd $(OUT) && zip -qrX $(notdir $@) Payload

# Runs the gates in tools/macho_tool.py; exits non-zero (failing make) if any gate fails.
$(REPORT): $(APPDIR)/$(APP)
	$(PYTHON) tools/macho_tool.py report --binary $(APPDIR)/$(APP) --tools $(TOOLDIR) \
		--ld $(PT_LD) --ldid $(PT_LDID) --clang $(CLANG) --out $@

# armv6 has no integer divide: the libgcc helpers must bind to libgcc_s.1.dylib.
linktest: $(LINKTEST)
	@n=$$($(PYTHON) tools/macho_tool.py dump $(LINKTEST) | grep -cE '^  ___u?(div|mod)(si|di)3 +<- /usr/lib/libgcc_s\.1\.dylib$$' || true); \
	if [ "$$n" -eq 8 ]; then echo "linktest: 8 of 8 division helpers bind to libgcc_s.1.dylib"; \
	else echo "linktest: only $$n of 8 division helpers bind to libgcc_s.1.dylib" >&2; exit 1; fi

$(OUT)/linktest/div.c.o: tools/linktest/div.c
	@mkdir -p $(dir $@)
	$(CLANG) $(CFLAGS_ALL) -c $< -o $@

$(LINKTEST): $(OUT)/linktest/div.c.o
	$(PT_LD) $(LDFLAGS_ALL) -o $@ $(CRT1) $< $(LIBS)

clean:
	rm -rf $(OUT)

-include $(DEPS)
