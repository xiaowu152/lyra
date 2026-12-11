/* SPDX-License-Identifier: MIT */
#define _GNU_SOURCE
#include "term.h"
#include "fb.h"
#include "font.h"
#include "keymap.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <fcntl.h>
#include <errno.h>
#include <pty.h>
#include <sys/ioctl.h>
#include <linux/input-event-codes.h>

/* ------------------------------------------------------------------ */
/* cells                                                               */
/* ------------------------------------------------------------------ */

static void cell_clear(Term *t, int x, int y) {
    t->ch[y][x] = ' ';
    t->attr[y][x] = 0;
}

static void row_clear(Term *t, int y, int from, int to) {
    for (int x = from; x <= to && x < t->cols; x++) cell_clear(t, x, y);
}

static void screen_clear(Term *t) {
    for (int y = 0; y < t->rows; y++)
        for (int x = 0; x < t->cols; x++) cell_clear(t, x, y);
}

static void scroll_up_region(Term *t, int n) {
    if (n < 1) n = 1;
    if (n > t->bot - t->top + 1) n = t->bot - t->top + 1;
    for (int y = t->top; y <= t->bot - n; y++) {
        memmove(t->ch[y], t->ch[y + n], TERM_MAX_COLS * sizeof(u32));
        memmove(t->attr[y], t->attr[y + n], TERM_MAX_COLS);
    }
    for (int y = t->bot - n + 1; y <= t->bot; y++)
        row_clear(t, y, 0, t->cols - 1);
}

static void scroll_down_region(Term *t, int n) {
    if (n < 1) n = 1;
    if (n > t->bot - t->top + 1) n = t->bot - t->top + 1;
    for (int y = t->bot; y >= t->top + n; y--) {
        memmove(t->ch[y], t->ch[y - n], TERM_MAX_COLS * sizeof(u32));
        memmove(t->attr[y], t->attr[y - n], TERM_MAX_COLS);
    }
    for (int y = t->top; y < t->top + n; y++)
        row_clear(t, y, 0, t->cols - 1);
}

static void linefeed(Term *t) {
    if (t->cy == t->bot) scroll_up_region(t, 1);
    else if (t->cy + 1 < t->rows) t->cy++;
}

/* Which code points take two cells.  A compact version of wcwidth: the
   East Asian wide and fullwidth blocks, which is exactly what the GB2312
   repertoire uses. */
static int cp_width(u32 c) {
    if (c < 0x1100) return 1;
    if (c >= 0x1100 && c <= 0x115F) return 2;
    if (c >= 0x2E80 && c <= 0xA4CF) return 2;
    if (c >= 0xAC00 && c <= 0xD7A3) return 2;
    if (c >= 0xF900 && c <= 0xFAFF) return 2;
    if (c >= 0xFE30 && c <= 0xFE4F) return 2;
    if (c >= 0xFF00 && c <= 0xFF60) return 2;
    if (c >= 0xFFE0 && c <= 0xFFE6) return 2;
    return 1;
}

static void put_ch(Term *t, u32 c) {
    if (c == '\n') { t->cx = 0; t->wrap_pending = 0; linefeed(t); return; }
    if (c == '\r') { t->cx = 0; t->wrap_pending = 0; return; }
    if (c == '\b') {
        t->wrap_pending = 0;
        if (t->cx > 0) {
            t->cx--;
            if (t->ch[t->cy][t->cx] == TERM_CONT && t->cx > 0) t->cx--;
        }
        return;
    }
    if (c == '\t') {
        int nx = (t->cx / 8 + 1) * 8;
        while (t->cx < nx && t->cx < t->cols) {
            t->ch[t->cy][t->cx] = ' ';
            t->attr[t->cy][t->cx] = (unsigned char)t->cur_attr;
            t->cx++;
        }
        if (t->cx >= t->cols) { t->cx = t->cols - 1; t->wrap_pending = 1; }
        return;
    }
    if (c < 32 || c == 127) return;

    /* the last column is a soft wrap: write it, move on the next glyph */
    if (t->wrap_pending) {
        t->cx = 0;
        linefeed(t);
        t->wrap_pending = 0;
    }

    int w = cp_width(c);
    if (t->cx + w > t->cols) {
        t->cx = 0;
        linefeed(t);
    }
    t->ch[t->cy][t->cx] = c;
    t->attr[t->cy][t->cx] = (unsigned char)t->cur_attr;
    if (w == 2) {
        t->ch[t->cy][t->cx + 1] = TERM_CONT;
        t->attr[t->cy][t->cx + 1] = (unsigned char)t->cur_attr;
    }
    t->cx += w;
    if (t->cx >= t->cols) {
        t->cx = t->cols - 1;
        t->wrap_pending = 1;
    }
}

/* ------------------------------------------------------------------ */
/* lifecycle                                                           */
/* ------------------------------------------------------------------ */

void term_init(Term *t, int cols, int rows) {
    memset(t, 0, sizeof *t);
    if (cols > TERM_MAX_COLS) cols = TERM_MAX_COLS;
    if (rows > TERM_MAX_ROWS) rows = TERM_MAX_ROWS;
    t->cols = cols;
    t->rows = rows;
    t->master = -1;
    t->dirty = 1;
    t->cursor_on = 1;
    t->top = 0;
    t->bot = rows - 1;
    t->bg = rgb(12, 15, 26);
    screen_clear(t);
}

static int spawn_pty(Term *t, char *const argv[], const char *ps1) {
    struct winsize ws;
    memset(&ws, 0, sizeof ws);
    ws.ws_col = (unsigned short)t->cols;
    ws.ws_row = (unsigned short)t->rows;
    int master = -1;
    pid_t pid = forkpty(&master, NULL, NULL, &ws);
    if (pid < 0) return -1;
    if (pid == 0) {
        setenv("TERM", "xterm", 1);
        char ls[16], cs[16];
        snprintf(ls, sizeof ls, "%d", t->rows);
        snprintf(cs, sizeof cs, "%d", t->cols);
        setenv("LINES", ls, 1);
        setenv("COLUMNS", cs, 1);
        if (ps1) setenv("PS1", ps1, 1);
        setenv("PATH", "/bin:/sbin:/usr/bin:/usr/sbin", 1);
        setenv("HOME", "/root", 1);
        if (argv) execv(argv[0], argv);
        execl("/bin/busybox", "busybox", "sh", "-l", "-i", NULL);
        _exit(127);
    }
    fcntl(master, F_SETFL, fcntl(master, F_GETFL, 0) | O_NONBLOCK);
    t->master = master;
    t->pid = pid;
    return 0;
}

int term_start_shell(Term *t) {
    return spawn_pty(t, NULL, "lyra:\\w# ");
}

int term_start(Term *t, char *const argv[]) {
    return spawn_pty(t, argv, NULL);
}

/* ------------------------------------------------------------------ */
/* CSI                                                                 */
/* ------------------------------------------------------------------ */

static int param(const char *s, int idx, int def) {
    int n = 0, cur = 0, seen = 0;
    for (const char *p = s; ; p++) {
        if (*p == ';' || *p == 0) {
            if (n == idx) return seen ? cur : def;
            n++;
            cur = 0;
            seen = 0;
            if (!*p) break;
        } else if (*p >= '0' && *p <= '9') {
            cur = cur * 10 + (*p - '0');
            seen = 1;
        }
    }
    return def;
}

static void clear_to(Term *t, int mode) {          /* ED */
    if (mode == 0) {
        row_clear(t, t->cy, t->cx, t->cols - 1);
        for (int y = t->cy + 1; y < t->rows; y++) row_clear(t, y, 0, t->cols - 1);
    } else if (mode == 1) {
        for (int y = 0; y < t->cy; y++) row_clear(t, y, 0, t->cols - 1);
        row_clear(t, t->cy, 0, t->cx);
    } else {
        screen_clear(t);
        t->cx = t->cy = 0;
    }
}

static void clear_line(Term *t, int mode) {        /* EL */
    if (mode == 0) row_clear(t, t->cy, t->cx, t->cols - 1);
    else if (mode == 1) row_clear(t, t->cy, 0, t->cx);
    else row_clear(t, t->cy, 0, t->cols - 1);
}

static void alt_enter(Term *t) {
    if (t->alt_on) return;
    memcpy(t->alt_ch, t->ch, sizeof t->ch);
    memcpy(t->alt_attr, t->attr, sizeof t->attr);
    t->alt_cx = t->cx;
    t->alt_cy = t->cy;
    t->alt_on = 1;
    screen_clear(t);
    t->cx = t->cy = 0;
    t->wrap_pending = 0;
    t->top = 0;
    t->bot = t->rows - 1;
}

static void alt_leave(Term *t) {
    if (!t->alt_on) return;
    memcpy(t->ch, t->alt_ch, sizeof t->ch);
    memcpy(t->attr, t->alt_attr, sizeof t->attr);
    t->cx = t->alt_cx;
    t->cy = t->alt_cy;
    t->alt_on = 0;
    t->wrap_pending = 0;
    t->top = 0;
    t->bot = t->rows - 1;
}

static void do_csi(Term *t, char final) {
    t->csi[t->csilen] = 0;
    const char *p = t->csi;
#ifdef TRACE
    fprintf(stderr, "CSI [%s] %c\n", p, final);
#endif
    int priv = t->csi_private;

    switch (final) {
    case 'A': {
        int n = param(p, 0, 1);
        t->cy -= n;
        if (t->cy < t->top) t->cy = t->top;
        t->wrap_pending = 0;
        break;
    }
    case 'B': {
        int n = param(p, 0, 1);
        t->cy += n;
        if (t->cy > t->bot) t->cy = t->bot;
        t->wrap_pending = 0;
        break;
    }
    case 'C': {
        int n = param(p, 0, 1);
        t->cx += n;
        if (t->cx >= t->cols) t->cx = t->cols - 1;
        t->wrap_pending = 0;
        break;
    }
    case 'D': {
        int n = param(p, 0, 1);
        t->cx -= n;
        if (t->cx < 0) t->cx = 0;
        t->wrap_pending = 0;
        break;
    }
    case 'H':
    case 'f': {
        int r = param(p, 0, 1), c = param(p, 1, 1);
        if (r < 1) r = 1;
        if (c < 1) c = 1;
        if (r > t->rows) r = t->rows;
        if (c > t->cols) c = t->cols;
        t->cy = r - 1;
        t->cx = c - 1;
        /* never park the cursor on the second half of a wide glyph */
        if (t->ch[t->cy][t->cx] == TERM_CONT && t->cx > 0) t->cx--;
        t->wrap_pending = 0;
        break;
    }
    case 'G': {
        int c = param(p, 0, 1);
        if (c < 1) c = 1;
        if (c > t->cols) c = t->cols;
        t->cx = c - 1;
        t->wrap_pending = 0;
        break;
    }
    case 'd': {
        int r = param(p, 0, 1);
        if (r < 1) r = 1;
        if (r > t->rows) r = t->rows;
        t->cy = r - 1;
        t->wrap_pending = 0;
        break;
    }
    case 'e': {
        int n = param(p, 0, 1);
        t->cy += n;
        if (t->cy > t->bot) t->cy = t->bot;
        break;
    }
    case 'P': {
        int n = param(p, 0, 1);
        if (n > t->cols - t->cx) n = t->cols - t->cx;
        memmove(&t->ch[t->cy][t->cx], &t->ch[t->cy][t->cx + n],
                (size_t)(t->cols - t->cx - n) * sizeof(u32));
        memmove(&t->attr[t->cy][t->cx], &t->attr[t->cy][t->cx + n],
                (size_t)(t->cols - t->cx - n));
        row_clear(t, t->cy, t->cols - n, t->cols - 1);
        break;
    }
    case '@': {
        int n = param(p, 0, 1);
        if (n > t->cols - t->cx) n = t->cols - t->cx;
        memmove(&t->ch[t->cy][t->cx + n], &t->ch[t->cy][t->cx],
                (size_t)(t->cols - t->cx - n) * sizeof(u32));
        memmove(&t->attr[t->cy][t->cx + n], &t->attr[t->cy][t->cx],
                (size_t)(t->cols - t->cx - n));
        row_clear(t, t->cy, t->cx, t->cx + n - 1);
        break;
    }
    case 'X': {
        int n = param(p, 0, 1);
        if (t->cx + n > t->cols) n = t->cols - t->cx;
        row_clear(t, t->cy, t->cx, t->cx + n - 1);
        break;
    }
    case 'L': {
        int n = param(p, 0, 1);
        int save = t->top;
        t->top = t->cy;
        scroll_down_region(t, n);
        t->top = save;
        break;
    }
    case 'M': {
        int n = param(p, 0, 1);
        int save = t->top;
        t->top = t->cy;
        scroll_up_region(t, n);
        t->top = save;
        break;
    }
    case 'J': clear_to(t, param(p, 0, 0)); break;
    case 'K': clear_line(t, param(p, 0, 0)); break;
    case 'S': scroll_up_region(t, param(p, 0, 1)); break;
    case 'T': scroll_down_region(t, param(p, 0, 1)); break;
    case 'm': {
        int n = 0, cur = 0, seen = 0;
        for (const char *q = p; ; q++) {
            if (*q == ';' || *q == 0) {
                int v = seen ? cur : 0;
                if (v == 0) t->cur_attr = 0;
                else if (v == 1) t->cur_attr |= TA_BOLD;
                else if (v == 7) t->cur_attr |= TA_REVERSE;
                else if (v == 22) t->cur_attr &= ~TA_BOLD;
                else if (v == 27) t->cur_attr &= ~TA_REVERSE;
                n++;
                cur = 0;
                seen = 0;
                if (!*q) break;
            } else if (*q >= '0' && *q <= '9') {
                cur = cur * 10 + (*q - '0');
                seen = 1;
            }
        }
        (void)n;
        break;
    }
    case 'r': {
        int a = param(p, 0, 1), b = param(p, 1, t->rows);
        if (a < 1) a = 1;
        if (b > t->rows) b = t->rows;
        if (b - a < 1) { a = 1; b = t->rows; }
        t->top = a - 1;
        t->bot = b - 1;
        t->cx = t->cy = 0;
        t->wrap_pending = 0;
        break;
    }
    case 's': t->saved_cx = t->cx; t->saved_cy = t->cy; break;
    case 'u': t->cx = t->saved_cx; t->cy = t->saved_cy; break;
    case 'h':
    case 'l': {
        int on = (final == 'h');
        if (!priv) break;
        int n = param(p, 0, 0);
        if (n == 1049) { if (on) alt_enter(t); else alt_leave(t); }
        else if (n == 25) t->cursor_on = on;
        /* 1047/47: alternate screen without cursor save; treat the same */
        else if (n == 1047 || n == 47) { if (on) alt_enter(t); else alt_leave(t); }
        break;
    }
    default: break;
    }
}

/* ------------------------------------------------------------------ */
/* input                                                               */
/* ------------------------------------------------------------------ */

void term_feed(Term *t, const char *buf, int n) {
    for (int i = 0; i < n; i++) {
        u32 c = (unsigned char)buf[i];
        if (t->esc == 0) {
            if (c == 0x1b) { t->esc = 1; continue; }
            if (c < 0x80) {
                put_ch(t, c);
            } else if (t->u_need) {
                if ((c & 0xC0) == 0x80) {
                    t->u_acc = (t->u_acc << 6) | (c & 0x3F);
                    if (--t->u_need == 0) put_ch(t, t->u_acc);
                } else {
                    t->u_need = 0;
                    put_ch(t, '?');
                }
            } else if ((c & 0xE0) == 0xC0) {
                t->u_acc = c & 0x1F; t->u_need = 1;
            } else if ((c & 0xF0) == 0xE0) {
                t->u_acc = c & 0x0F; t->u_need = 2;
            } else if ((c & 0xF8) == 0xF0) {
                t->u_acc = c & 0x07; t->u_need = 3;
            } else {
                put_ch(t, '?');
            }
        } else if (t->esc == 1) {
            if (c == '[') {
                t->esc = 2; t->csilen = 0; t->csi[0] = 0; t->csi_private = 0;
            } else if (c == '(' || c == ')' || c == '*' || c == '+' ||
                       c == '-' || c == '.' || c == '/' || c == '#' ||
                       c == '%') {
                /* charset / keypad designator: swallow the next byte too,
                   otherwise ESC(B leaves a stray 'B' on screen */
                t->esc = 3;
            } else if (c == '7') {
                t->saved_cx = t->cx; t->saved_cy = t->cy; t->esc = 0;
            } else if (c == '8') {
                t->cx = t->saved_cx; t->cy = t->saved_cy; t->esc = 0;
            } else {
                t->esc = 0;      /* ESC ( B and friends: nothing to do */
            }
        } else if (t->esc == 3) {
            t->esc = 0;
        } else {
            if (c >= 0x40 && c <= 0x7e) {
                do_csi(t, (char)c);
                t->esc = 0;
            } else if (t->csilen < (int)sizeof(t->csi) - 1) {
                if (t->csilen == 0 && c == '?') t->csi_private = 1;
                else t->csi[t->csilen++] = (char)c;
            }
        }
    }
    t->dirty = 1;
}

static void send_str(Term *t, const char *s) {
    if (t->master < 0) return;
    (void)!write(t->master, s, strlen(s));
}

void term_key(Term *t, int code, int shift, int ctrl) {
    if (t->master < 0) return;
    char ch = 0;
    switch (code) {
    case KEY_ENTER:      send_str(t, "\r"); return;
    case KEY_BACKSPACE:  send_str(t, "\x7f"); return;
    case KEY_TAB:        send_str(t, "\t"); return;
    case KEY_ESC:        send_str(t, "\x1b"); return;
    case KEY_UP:         send_str(t, "\x1b[A"); return;
    case KEY_DOWN:       send_str(t, "\x1b[B"); return;
    case KEY_RIGHT:      send_str(t, "\x1b[C"); return;
    case KEY_LEFT:       send_str(t, "\x1b[D"); return;
    case KEY_HOME:       send_str(t, "\x1b[H"); return;
    case KEY_END:        send_str(t, "\x1b[F"); return;
    case KEY_PAGEUP:     send_str(t, "\x1b[5~"); return;
    case KEY_PAGEDOWN:   send_str(t, "\x1b[6~"); return;
    case KEY_DELETE:     send_str(t, "\x1b[3~"); return;
    case KEY_F1:         send_str(t, "\x1bOP"); return;
    case KEY_F2:         send_str(t, "\x1bOQ"); return;
    case KEY_F3:         send_str(t, "\x1bOR"); return;
    case KEY_F4:         send_str(t, "\x1bOS"); return;
    case KEY_F5:         send_str(t, "\x1b[15~"); return;
    case KEY_F6:         send_str(t, "\x1b[17~"); return;
    default: break;
    }
    if (code < 128) ch = (char)key_char(code, shift);
    if (!ch) return;
    if (ctrl && ch >= 'a' && ch <= 'z') ch = (char)(ch - 'a' + 1);
    else if (ctrl && ch >= 'A' && ch <= 'Z') ch = (char)(ch - 'A' + 1);
    (void)!write(t->master, &ch, 1);
}

int term_pump(Term *t) {
    if (t->master < 0) return 0;
    char buf[4096];
    int total = 0;
    for (;;) {
        int n = (int)read(t->master, buf, sizeof buf);
        if (n > 0) { term_feed(t, buf, n); total += n; continue; }
        if (n == 0 || (n < 0 && errno == EIO)) {
            close(t->master);
            t->master = -1;
        }
        break;
    }
    return total;
}

/* ------------------------------------------------------------------ */
/* drawing                                                             */
/* ------------------------------------------------------------------ */

void term_draw(Term *t, int x, int y, int cellw, int cellh, int cursor) {
    const u32 fg = rgb(205, 214, 235);
    const u32 bright = rgb(245, 248, 255);
    const u32 bg = t->bg;

    for (int r = 0; r < t->rows; r++) {
        int last = t->cols - 1;
        while (last >= 0 && t->ch[r][last] == ' ' && !(t->attr[r][last] & TA_REVERSE))
            last--;
        for (int i = 0; i <= last; i++) {
            u32 c = t->ch[r][i];
            if (c == TERM_CONT) continue;
            unsigned char a = t->attr[r][i];
            int w = (i + 1 < t->cols && t->ch[r][i + 1] == TERM_CONT) ? 2 : 1;
            u32 colour = (a & TA_BOLD) ? bright : fg;

            if (a & TA_REVERSE) {
                fill_rect(x + i * cellw, y + r * cellh, w * cellw, cellh, colour);
                colour = bg;
            }
            if (c == ' ' || c == 0) continue;
            if (c < 128)
                draw_char(x + i * cellw, y + r * cellh, c, colour, &g_font_mono, 0);
            else
                draw_char(x + i * cellw, y + r * cellh, c, colour, &g_font_term_cjk, 0);
        }
    }
    if (cursor && t->cursor_on) {
        fill_rect(x + t->cx * cellw, y + t->cy * cellh + cellh - 2,
                  cellw, 2, rgb(96, 156, 236));
    }
    t->dirty = 0;
}
