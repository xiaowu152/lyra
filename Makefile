# Lweios - three branches, one tree.
#
#   make VARIANT=latest  iso     newest upstream kernel   (default)
#   make VARIANT=stable  iso     LTS kernel
#   make VARIANT=minimal iso     self-built tiny kernel + lean fonts
#
# A variant only changes a handful of variables (see variants/*.mk): which
# prebuilt kernel goes into the ISO, whether the e1000 driver is a module or
# built in, and whether the full font atlas or the lean one is compiled in.
# Everything else - init, terminal, framebuffer code - is shared, so the
# three branches cannot drift apart.
VARIANT ?= minimal
include variants/$(VARIANT).mk

CC      := gcc
CFLAGS  := -O2 -static -Wall -Wextra -Wno-unused-parameter -Isrc
CFLAGS  += -DVARIANT_BRANCH='"$(VARIANT_BRANCH)"'
CFLAGS  += -DVARIANT_TAGLINE='"$(KERNEL_NOTE)"'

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
           src/fb.c src/icons.c src/font.c $(FONT_SRC) src/icons_data.c
HDR     := src/types.h src/fb.h src/font.h src/term.h src/icons.h src/boot.h src/keymap.h

# Each branch gets its own build directory, so switching VARIANT can never
# reuse a binary compiled with the other font atlas.
BUILD := build/$(VARIANT)

all: $(BUILD)/init

$(BUILD)/init: $(SRC) $(HDR) variants/$(VARIANT).mk
	@mkdir -p $(BUILD)
	$(CC) $(CFLAGS) -o $@ $(SRC) -lutil

# busybox's own TLS cannot complete a handshake with current servers, so
# https:// is handled by this mbedTLS client instead (see src/https.c).
$(BUILD)/https: src/https.c
	@mkdir -p $(BUILD)
	$(CC) -Os -static -o $@ src/https.c -lmbedtls -lmbedx509 -lmbedcrypto

iso: $(BUILD)/init $(BUILD)/https
	@VARIANT=$(VARIANT) bash tools/build.sh

run: iso
	@VARIANT=$(VARIANT) bash tools/run.sh

# `make print-KERNEL_IMAGE` is how build.sh reads these variables back.
print-%:
	@echo "$($*)"

clean:
	rm -rf build rootfs iso lweios*.iso

distclean: clean
	rm -rf build/font_lean

.PHONY: all iso run clean distclean
