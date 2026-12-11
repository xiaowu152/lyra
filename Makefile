# Lyra - three branches, one tree.
#
#   make VARIANT=latest  iso     newest upstream kernel
#   make VARIANT=stable  iso     LTS kernel
#   make VARIANT=minimal iso     self-built tiny kernel + lean fonts
#
# A variant only changes a handful of variables (see variants/*.mk): which
# prebuilt kernel goes into the ISO, whether the e1000 driver is a module or
# built in, whether the full font atlas or the lean one is compiled in, and
# whether the X11 layer (WITH_X11) is carried at all.
# Everything else - init, terminal, framebuffer code - is shared, so the
# three branches cannot drift apart.
VERSION := $(shell cat VERSION)
VARIANT ?= minimal
include variants/$(VARIANT).mk

CC      := gcc
CFLAGS  := -O2 -static -Wall -Wextra -Wno-unused-parameter -Isrc
CFLAGS  += -DVARIANT_BRANCH='"$(VARIANT_BRANCH)"' -DLYRA_VERSION='"$(VERSION)"'

ifeq ($(FONT_PROFILE),lean)
CFLAGS  += -DFONT_LEAN=1
FONT_SRC := build/font_lean/font_data.c
build/font_lean/font_data.c: tools/genfont.py
	@mkdir -p build/font_lean
	python3 tools/genfont.py --profile lean --out build/font_lean
else
FONT_SRC := src/font_data.c
endif

SRC     := src/init.c src/boot.c src/installer.c src/store.c src/term.c src/keymap.c \
           src/appgrid.c src/appgrid_fb.c src/fb.c src/mouse.c src/icons.c src/font.c src/sha256.c \
           src/xorgconf.c $(FONT_SRC) src/font_cjk.c src/icons_data.c
HDR     := src/types.h src/fb.h src/font.h src/term.h src/icons.h src/boot.h src/keymap.h \
           src/mouse.h src/sha256.h src/xorgconf.h src/font_cjk.h src/appgrid.h \
           src/xui.h src/xclient.h

# Each branch gets its own build directory, so switching VARIANT can never
# reuse a binary compiled with the other font atlas.
BUILD := build/$(VARIANT)

all: $(BUILD)/init

$(BUILD)/init: $(SRC) $(HDR) variants/$(VARIANT).mk VERSION
	@mkdir -p $(BUILD)
	$(CC) $(CFLAGS) -o $@ $(SRC) -lutil

# busybox's own TLS cannot complete a handshake with current servers, so
# https:// is handled by this mbedTLS client instead (see src/https.c).
$(BUILD)/https: src/https.c
	@mkdir -p $(BUILD)
	$(CC) -Os -static -o $@ src/https.c -lmbedtls -lmbedx509 -lmbedcrypto

# The window manager is the one binary here that is not static.  Its job is
# to speak the X protocol, so it links libX11 and, through it, glibc.  The
# hand-drawn side of the system stays static and libc-free on purpose; only
# the process that has to talk to X pays for a libc.
WM_SRC := wm/lyra-wm.c wm/desk.c wm/widgets.c src/fb.c src/font.c src/icons.c \
          src/icons_data.c src/font_data.c src/font_cjk.c src/appgrid.c

$(BUILD)/lyra-wm: $(WM_SRC) $(HDR)
	@mkdir -p $(BUILD)
	$(CC) -O2 -Wall -Wextra -Wno-unused-parameter -Isrc -o $@ $(WM_SRC) -lX11 -lXext -lm
	strip $@

FM_SRC := wm/lyra-fm.c src/xclient.c src/fb.c src/font.c src/icons.c src/icons_data.c \
          src/font_data.c src/font_cjk.c

$(BUILD)/lyra-fm: $(FM_SRC) $(HDR)
	@mkdir -p $(BUILD)
	$(CC) -O2 -Wall -Wextra -Wno-unused-parameter -Isrc -o $@ $(FM_SRC) -lX11 -lXext -lm
	strip $@

wm: $(BUILD)/lyra-wm

TERM_SRC := wm/lyra-term.c src/term.c src/xclient.c src/fb.c src/font.c src/icons.c \
            src/icons_data.c src/font_data.c src/font_cjk.c src/keymap.c

$(BUILD)/lyra-term: $(TERM_SRC) $(HDR)
	@mkdir -p $(BUILD)
	$(CC) -O2 -Wall -Wextra -Wno-unused-parameter -Isrc -o $@ $(TERM_SRC) -lX11 -lXext -lm -lutil
	strip $@

fm: $(BUILD)/lyra-fm

term: $(BUILD)/lyra-term

# The catalogue and the installer are full-screen pages in init.  These
# two targets compile the same files a second time with an X window
# instead of the framebuffer, so the installed desktop can open them
# without giving up the screen (or the session).
XAPP_SRC := src/xui.c src/xclient.c src/fb.c src/font.c src/icons.c src/icons_data.c \
            src/font_data.c src/font_cjk.c

$(BUILD)/lyra-store: wm/lyra-store.c src/store.c $(XAPP_SRC) $(HDR) VERSION
	@mkdir -p $(BUILD)
	$(CC) -O2 -Wall -Wextra -Wno-unused-parameter -Isrc -DX11_UI \
		-DVARIANT_BRANCH='"$(VARIANT_BRANCH)"' -DLYRA_VERSION='"$(VERSION)"' \
		-o $@ wm/lyra-store.c src/store.c $(XAPP_SRC) -lX11 -lXext -lm
	strip $@

$(BUILD)/lyra-install: wm/lyra-install.c src/installer.c src/keymap.c src/sha256.c \
                       $(XAPP_SRC) $(HDR) VERSION
	@mkdir -p $(BUILD)
	$(CC) -O2 -Wall -Wextra -Wno-unused-parameter -Isrc -DX11_UI \
		-DVARIANT_BRANCH='"$(VARIANT_BRANCH)"' -DLYRA_VERSION='"$(VERSION)"' \
		-o $@ wm/lyra-install.c src/installer.c src/keymap.c src/sha256.c \
		$(XAPP_SRC) -lX11 -lXext -lm
	strip $@

xapps: $(BUILD)/lyra-store $(BUILD)/lyra-install

iso: $(BUILD)/init $(BUILD)/https
	@VARIANT=$(VARIANT) bash tools/build.sh

run: iso
	@VARIANT=$(VARIANT) bash tools/run.sh

# `make print-KERNEL_IMAGE` is how build.sh reads these variables back.
print-%:
	@echo "$($*)"

clean:
	rm -rf build rootfs iso lyra*.iso

distclean: clean
	rm -rf build/font_lean

.PHONY: all iso run wm clean distclean
