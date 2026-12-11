#!/bin/bash
# SPDX-License-Identifier: MIT
# gen-grub-fonts.sh - the three .pf2 fonts the GRUB theme asks for.
#
# They are subsets of Noto Sans / Noto Sans Bold (SIL OFL 1.1), cut to
# printable ASCII because the menu only ever shows English and digits.
# The family names in theme.txt are what grub-mkfont is told here:
#
#   Lyra Small Regular 13    terminal-font
#   Lyra Menu Regular 20     item_font
#   Lyra Display Bold 36     title
#
#   tools/gen-grub-fonts.sh [outdir]
set -e
cd "$(dirname "$0")/.."

OUT=${1:-boot/grub/themes/lyra}
SANS=/usr/share/fonts/truetype/noto/NotoSans-Regular.ttf
BOLD=/usr/share/fonts/truetype/noto/NotoSans-Bold.ttf

[ -f "$SANS" ] && [ -f "$BOLD" ] || {
    echo "need fonts-noto-core: $SANS / $BOLD" >&2
    exit 1
}

mkdir -p "$OUT"
grub-mkfont -s 13 -r 0x20-0x7e -n "Lyra Small Regular"   -o "$OUT/lyra-small.pf2" "$SANS"
grub-mkfont -s 20 -r 0x20-0x7e -n "Lyra Menu Regular"    -o "$OUT/lyra-item.pf2"  "$SANS"
grub-mkfont -s 36 -r 0x20-0x7e -n "Lyra Display Bold"    -o "$OUT/lyra-title.pf2" "$BOLD"

echo "fonts  : $(du -ch "$OUT"/*.pf2 | tail -1 | cut -f1) from Noto Sans (OFL-1.1)"
