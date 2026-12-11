/* SPDX-License-Identifier: MIT */
#ifndef LWEIOS_KEYMAP_H
#define LWEIOS_KEYMAP_H

/* US layout, one byte of ASCII per key code; 0 when the key has no glyph. */
int key_char(int code, int shift);

#endif
