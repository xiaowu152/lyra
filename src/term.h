/* SPDX-License-Identifier: MIT */
#ifndef LWEIOS_TERM_H
#define LWEIOS_TERM_H

#include "types.h"

#define TERM_MAX_ROWS 48
#define TERM_MAX_COLS 140

/* One cell is one code point.  A double-width glyph (a hanzi) occupies two
   cells: the glyph in the first, CONT in the second. */
#define TERM_CONT 0xFFFFFFFFu

/* per-cell display attributes */
#define TA_REVERSE 1
#define TA_BOLD    2

typedef struct {
    int cols, rows;
    int cx, cy;
    u32 ch[TERM_MAX_ROWS][TERM_MAX_COLS];
    unsigned char attr[TERM_MAX_ROWS][TERM_MAX_COLS];
    int dirty;
    int master;          /* pty master fd, -1 before the shell starts */
    int pid;
    int esc;             /* 0 = text, 1 = saw ESC, 2 = inside CSI */
    char csi[32];
    int csilen;
    int csi_private;     /* the '?' in ESC[?1049h */
    u32 u_acc;           /* UTF-8 decoder state */
    int u_need;

    int cur_attr;        /* SGR state applied to new cells */
    int wrap_pending;    /* last column written; wrap on the next glyph */
    int cursor_on;
    int top, bot;        /* scroll region, 0-based inclusive */

    /* alternate screen: 1049h saves the main screen here */
    int alt_on;
    u32 alt_ch[TERM_MAX_ROWS][TERM_MAX_COLS];
    unsigned char alt_attr[TERM_MAX_ROWS][TERM_MAX_COLS];
    int alt_cx, alt_cy;

    int saved_cx, saved_cy;
    u32 bg;              /* colour behind the glyphs, for reverse video */
} Term;

void term_init(Term *t, int cols, int rows);
int  term_start_shell(Term *t);
int  term_start(Term *t, char *const argv[]);
void term_feed(Term *t, const char *buf, int n);
void term_key(Term *t, int keycode, int shift, int ctrl);
int  term_pump(Term *t);
void term_draw(Term *t, int x, int y, int cellw, int cellh, int show_cursor);

#endif
