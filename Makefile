# Lweios - four branches, one tree.
#
#   make VARIANT=latest  iso     newest upstream kernel
#   make VARIANT=stable  iso     LTS kernel
#   make VARIANT=minimal iso     self-built tiny kernel + lean fonts
#   make VARIANT=record  iso     32-bit kernel, hand-written loader, one floppy
#                                (default on this branch; also BOOT=grub)
#
# record is archived: frozen on 2026-11-14, tagged archive/record.  It still
# builds and still works, it just does not move with the other three any more.
#
# A variant only changes a handful of variables (see variants/*.mk): which
# prebuilt kernel goes into the ISO, whether the e1000 driver is a module or
# built in, and whether the full font atlas or the lean one is compiled in.
# Everything else - init, terminal, framebuffer code - is shared, so the
# four branches cannot drift apart.
VARIANT ?= record
BOOT    ?= raw
include variants/$(VARIANT).mk

# the font rules below are defined before `all`, so name the default goal
.DEFAULT_GOAL := all

CC      := gcc
CFLAGS  := -O2 -static -Wall -Wextra -Wno-unused-parameter -Isrc
CFLAGS  += -DVARIANT_BRANCH='"$(VARIANT_BRANCH)"'
CFLAGS  += -DVARIANT_TAGLINE='"$(KERNEL_NOTE)"'

SRC_CORE := src/init.c src/term.c src/fb.c src/icons.c src/font.c src/icons_data.c

ifeq ($(FONT_PROFILE),record)
# The record branch: 32-bit kernel, no busybox, no installer, and a font
# atlas cut down to the 233 code points the program actually prints.  -Os and
# section GC are worth about 120 KB here.
CFLAGS  += -DFONT_RECORD=1 -DRECORD_BUILD=1 -Os -m32 \
           -DFONT_HEADER='"build/font_record/font_data.h"' -I. \
           -ffunction-sections -fdata-sections
LDFLAGS := -Wl,--gc-sections -Wl,-s
FONT_SRC := build/font_record/font_data.c
SRC     := $(SRC_CORE) src/sh.c $(FONT_SRC)
build/font_record/font_data.c: tools/genfont.py $(wildcard src/*.c) $(wildcard variants/*.mk)
	@mkdir -p build/font_record
	python3 tools/genfont.py --profile record --chars-from 'src/*.c' \
		--chars-from 'variants/*.mk' --out build/font_record

else ifeq ($(FONT_PROFILE),lean)
CFLAGS  += -DFONT_LEAN=1 -DFONT_HEADER='"build/font_lean/font_data.h"' -I.
FONT_SRC := build/font_lean/font_data.c
SRC     := $(SRC_CORE) src/installer.c $(FONT_SRC)
build/font_lean/font_data.c: tools/genfont.py
	@mkdir -p build/font_lean
	python3 tools/genfont.py --profile lean --out build/font_lean

else
FONT_SRC := src/font_data.c
SRC     := $(SRC_CORE) src/installer.c $(FONT_SRC)
endif
HDR     := src/types.h src/fb.h src/font.h src/term.h src/icons.h

# Each branch gets its own build directory, so switching VARIANT can never
# reuse a binary compiled with the other font atlas.
BUILD := build/$(VARIANT)

all: $(BUILD)/init

$(BUILD)/init: $(SRC) $(HDR) variants/$(VARIANT).mk
	@mkdir -p $(BUILD)
ifeq ($(FONT_PROFILE),record)
	@bash tools/build-init-record.sh $@
else
	$(CC) $(CFLAGS) $(LDFLAGS) -o $@ $(SRC) -lutil
endif

iso: $(BUILD)/init
ifeq ($(FONT_PROFILE),record)
	@VARIANT=$(VARIANT) BOOT=$(BOOT) bash tools/build-record.sh
else
	@VARIANT=$(VARIANT) bash tools/build.sh
endif

run: iso
ifeq ($(FONT_PROFILE),record)
	@VARIANT=$(VARIANT) bash tools/run-record.sh
else
	@VARIANT=$(VARIANT) bash tools/run.sh
endif

# `make print-KERNEL_IMAGE` is how build.sh reads these variables back.
print-%:
	@echo "$($*)"

clean:
	rm -rf build rootfs iso lweios*.iso

distclean: clean
	rm -rf build/font_lean

.PHONY: all iso run clean distclean
