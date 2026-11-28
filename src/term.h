#ifndef LWEIOS_TERM_H
#define LWEIOS_TERM_H

#include "types.h"

#define TERM_MAX_ROWS 48
#define TERM_MAX_COLS 140

/* One cell is one code point.  A double-width glyph (a hanzi) occupies two
   cells: the glyph in the first, CONT in the second. */
#define TERM_CONT 0xFFFFFFFFu

typedef struct {
    int cols, rows;
    int cx, cy;
    u32 ch[TERM_MAX_ROWS][TERM_MAX_COLS];
    int dirty;
    int master;          /* pty master fd, -1 before the shell starts */
    int pid;
    int esc;             /* 0 = text, 1 = saw ESC, 2 = inside CSI */
    char csi[24];
    int csilen;
    u32 u_acc;           /* UTF-8 decoder state */
    int u_need;
} Term;

void term_init(Term *t, int cols, int rows);
int  term_start_shell(Term *t);
void term_feed(Term *t, const char *buf, int n);
void term_key(Term *t, int keycode, int shift, int ctrl);
int  term_pump(Term *t);
void term_draw(Term *t, int x, int y, int cellw, int cellh, int show_cursor);

#endif
