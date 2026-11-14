#!/bin/bash
# Compile the record branch's init.
#
# Preferred path: musl, statically linked for i386.  glibc's static build is
# 1.0 MB because it drags in locale, NSS and iconv; musl's is 218 KB for the
# same program, and gzip takes that to 85 KB - a third of the whole budget.
#
# If musl is not installed the script falls back to glibc so the branch still
# builds, just fatter.  Build musl for i386 with:
#   CC="gcc -m32" CFLAGS=-Os ./configure --prefix=/opt/musl32 && make && make install
set -e
cd "$(dirname "$0")/.."
OUT=${1:-build/record/init}
MUSL=${MUSL:-/opt/musl32}
OBJ=build/record/obj
mkdir -p "$OBJ" "$(dirname "$OUT")"

SRC="src/init.c src/term.c src/fb.c src/icons.c src/font.c src/icons_data.c src/sh.c build/font_record/font_data.c"
DEFS=(-DVARIANT_BRANCH='"record"'
      -DVARIANT_TAGLINE='"一张软盘装得下的完整 Linux"'
      -DFONT_RECORD=1 -DRECORD_BUILD=1
      -DFONT_HEADER='"build/font_record/font_data.h"'
      -Isrc -I. -Os -ffunction-sections -fdata-sections -w)

objs=()
for f in $SRC; do
    o="$OBJ/$(basename "$f" .c).o"
    objs+=("$o")
done

if [ -f "$MUSL/lib/libc.a" ]; then
    echo "== init (musl, i386)"
    i=0
    for f in $SRC; do
        gcc -m32 -nostdinc -isystem "$MUSL/include" -idirafter /usr/include \
            -U_FORTIFY_SOURCE -D_FORTIFY_SOURCE=0 \
            "${DEFS[@]}" -c "$f" -o "${objs[$i]}"
        i=$((i + 1))
    done
    LIBGCC=$(gcc -m32 -print-libgcc-file-name)
    ld -m elf_i386 -static --gc-sections -s -o "$OUT" \
        "$MUSL/lib/crt1.o" "$MUSL/lib/crti.o" \
        "${objs[@]}" "$MUSL/lib/libc.a" "$LIBGCC" "$MUSL/lib/crtn.o"
else
    echo "== init (glibc, i386) - musl not found at $MUSL"
    gcc -m32 -static "${DEFS[@]}" -Wl,--gc-sections -Wl,-s \
        -o "$OUT" $SRC -lutil
fi
strip --strip-all "$OUT" 2>/dev/null || true
echo "init   : $(stat -c%s "$OUT") bytes"
