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

static void scroll_up(Term *t) {
    memmove(t->ch[0], t->ch[1], (size_t)(t->rows - 1) * TERM_MAX_COLS * sizeof(u32));
    for (int x = 0; x < TERM_MAX_COLS; x++) t->ch[t->rows - 1][x] = ' ';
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
    if (c == '\n') {
        t->cx = 0;
        if (++t->cy >= t->rows) { scroll_up(t); t->cy = t->rows - 1; }
        return;
    }
    if (c == '\r') { t->cx = 0; return; }
    if (c == '\b') {
        if (t->cx > 0) {
            t->cx--;
            /* a wide glyph owns the cell that follows it */
            if (t->ch[t->cy][t->cx] == TERM_CONT && t->cx > 0) t->cx--;
        }
        return;
    }
    if (c == '\t') {
        int nx = (t->cx / 8 + 1) * 8;
        while (t->cx < nx && t->cx < t->cols) { t->ch[t->cy][t->cx] = ' '; t->cx++; }
        return;
    }
    if (c < 32 || c == 127) return;

    int w = cp_width(c);
    if (t->cx + w > t->cols) {
        /* a hanzi that does not fit in the last column moves to the next
           line whole, the way every terminal does it */
        t->cx = 0;
        if (++t->cy >= t->rows) { scroll_up(t); t->cy = t->rows - 1; }
    }
    t->ch[t->cy][t->cx] = c;
    if (w == 2) t->ch[t->cy][t->cx + 1] = TERM_CONT;
    t->cx += w;
    if (t->cx >= t->cols) {
        t->cx = 0;
        if (++t->cy >= t->rows) { scroll_up(t); t->cy = t->rows - 1; }
    }
}

void term_init(Term *t, int cols, int rows) {
    memset(t, 0, sizeof *t);
    if (cols > TERM_MAX_COLS) cols = TERM_MAX_COLS;
    if (rows > TERM_MAX_ROWS) rows = TERM_MAX_ROWS;
    t->cols = cols;
    t->rows = rows;
    t->master = -1;
    t->dirty = 1;
    for (int r = 0; r < rows; r++)
        for (int x = 0; x < TERM_MAX_COLS; x++) t->ch[r][x] = ' ';
}

int term_start_shell(Term *t) {
    struct winsize ws;
    memset(&ws, 0, sizeof ws);
    ws.ws_col = t->cols;
    ws.ws_row = t->rows;
    int master = -1;
    pid_t pid = forkpty(&master, NULL, NULL, &ws);
    if (pid < 0) {
        int k = open("/dev/kmsg", 1);
        if (k >= 0) { char b[64]; int n = snprintf(b, sizeof b, "lyra: forkpty failed %d\n", errno); (void)!write(k, b, n); close(k); }
        return -1;
    }
    if (pid == 0) {
        setenv("TERM", "linux", 1);
        setenv("PS1", "lyra:\\w# ", 1);
        setenv("PATH", "/bin:/sbin:/usr/bin:/usr/sbin", 1);
        setenv("HOME", "/root", 1);
        execl("/bin/busybox", "busybox", "sh", "-l", "-i", NULL);
        int k = open("/dev/kmsg", 1);
        if (k >= 0) { char b[64]; int n = snprintf(b, sizeof b, "lyra: execl failed %d\n", errno); (void)!write(k, b, n); close(k); }
        _exit(127);
    }
    fcntl(master, F_SETFL, fcntl(master, F_GETFL, 0) | O_NONBLOCK);
    int k = open("/dev/kmsg", 1);
    if (k >= 0) { char b[80]; int n = snprintf(b, sizeof b, "lyra: pty pid=%d fd=%d\n", (int)pid, master); (void)!write(k, b, n); close(k); }
    t->master = master;
    t->pid = pid;
    return 0;
}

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
            if (c == '[') { t->esc = 2; t->csilen = 0; }
            else t->esc = 0;
        } else {
            if (c >= 0x40 && c <= 0x7e) {
                if (c == 'K') {
                    for (int x = t->cx; x < t->cols; x++) t->ch[t->cy][x] = ' ';
                } else if (c == 'J') {
                    for (int y = 0; y < t->rows; y++)
                        for (int x = 0; x < TERM_MAX_COLS; x++) t->ch[y][x] = ' ';
                    t->cx = t->cy = 0;
                } else if (c == 'H' || c == 'f') {
                    t->cx = t->cy = 0;
                } else if (c == 'A') { if (t->cy > 0) t->cy--; }
                else if (c == 'B') { if (t->cy + 1 < t->rows) t->cy++; }
                else if (c == 'C') { if (t->cx + 1 < t->cols) t->cx++; }
                else if (c == 'D') { if (t->cx > 0) t->cx--; }
                t->esc = 0;
            } else if (t->csilen < (int)sizeof(t->csi) - 1) {
                t->csi[t->csilen++] = (char)c;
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
        break;
    }
    return total;
}

void term_draw(Term *t, int x, int y, int cellw, int cellh, int cursor) {
    const u32 fg = rgb(205, 214, 235);
    for (int r = 0; r < t->rows; r++) {
        int last = t->cols - 1;
        while (last >= 0 && (t->ch[r][last] == ' ' || t->ch[r][last] == 0 ||
                             t->ch[r][last] == TERM_CONT)) last--;
        for (int i = 0; i <= last; i++) {
            u32 c = t->ch[r][i];
            if (c == ' ' || c == 0 || c == TERM_CONT) continue;
            if (c < 128)
                draw_char(x + i * cellw, y + r * cellh, c, fg, &g_font_mono, 0);
            else
                draw_char(x + i * cellw, y + r * cellh, c, fg, &g_font_term_cjk, 0);
        }
    }
    if (cursor) {
        fill_rect(x + t->cx * cellw, y + t->cy * cellh + cellh - 2,
                  cellw, 2, rgb(96, 156, 236));
    }
    t->dirty = 0;
}
