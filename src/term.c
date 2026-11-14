#define _GNU_SOURCE
#include "term.h"
#include "fb.h"
#include "font.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <fcntl.h>
#include <errno.h>
#include <pty.h>
#include <termios.h>
#include <sys/ioctl.h>
#include <linux/input-event-codes.h>

static const unsigned char kmap[128] = {
    [KEY_1] = '1', [KEY_2] = '2', [KEY_3] = '3', [KEY_4] = '4',
    [KEY_5] = '5', [KEY_6] = '6', [KEY_7] = '7', [KEY_8] = '8',
    [KEY_9] = '9', [KEY_0] = '0', [KEY_MINUS] = '-', [KEY_EQUAL] = '=',
    [KEY_Q] = 'q', [KEY_W] = 'w', [KEY_E] = 'e', [KEY_R] = 'r',
    [KEY_T] = 't', [KEY_Y] = 'y', [KEY_U] = 'u', [KEY_I] = 'i',
    [KEY_O] = 'o', [KEY_P] = 'p', [KEY_LEFTBRACE] = '[', [KEY_RIGHTBRACE] = ']',
    [KEY_A] = 'a', [KEY_S] = 's', [KEY_D] = 'd', [KEY_F] = 'f',
    [KEY_G] = 'g', [KEY_H] = 'h', [KEY_J] = 'j', [KEY_K] = 'k',
    [KEY_L] = 'l', [KEY_SEMICOLON] = ';', [KEY_APOSTROPHE] = '\'',
    [KEY_Z] = 'z', [KEY_X] = 'x', [KEY_C] = 'c', [KEY_V] = 'v',
    [KEY_B] = 'b', [KEY_N] = 'n', [KEY_M] = 'm', [KEY_COMMA] = ',',
    [KEY_DOT] = '.', [KEY_SLASH] = '/', [KEY_BACKSLASH] = '\\',
    [KEY_GRAVE] = '`', [KEY_SPACE] = ' ',
};

static const unsigned char smap[128] = {
    [KEY_1] = '!', [KEY_2] = '@', [KEY_3] = '#', [KEY_4] = '$',
    [KEY_5] = '%', [KEY_6] = '^', [KEY_7] = '&', [KEY_8] = '*',
    [KEY_9] = '(', [KEY_0] = ')', [KEY_MINUS] = '_', [KEY_EQUAL] = '+',
    [KEY_Q] = 'Q', [KEY_W] = 'W', [KEY_E] = 'E', [KEY_R] = 'R',
    [KEY_T] = 'T', [KEY_Y] = 'Y', [KEY_U] = 'U', [KEY_I] = 'I',
    [KEY_O] = 'O', [KEY_P] = 'P', [KEY_LEFTBRACE] = '{', [KEY_RIGHTBRACE] = '}',
    [KEY_A] = 'A', [KEY_S] = 'S', [KEY_D] = 'D', [KEY_F] = 'F',
    [KEY_G] = 'G', [KEY_H] = 'H', [KEY_J] = 'J', [KEY_K] = 'K',
    [KEY_L] = 'L', [KEY_SEMICOLON] = ':', [KEY_APOSTROPHE] = '"',
    [KEY_Z] = 'Z', [KEY_X] = 'X', [KEY_C] = 'C', [KEY_V] = 'V',
    [KEY_B] = 'B', [KEY_N] = 'N', [KEY_M] = 'M', [KEY_COMMA] = '<',
    [KEY_DOT] = '>', [KEY_SLASH] = '?', [KEY_BACKSLASH] = '|',
    [KEY_GRAVE] = '~', [KEY_SPACE] = ' ',
};

static void put_ch(Term *t, unsigned char c) {
    if (c == '\n') {
        t->cx = 0;
        if (++t->cy >= t->rows) {
            memmove(t->ch[0], t->ch[1], (size_t)(t->rows - 1) * TERM_MAX_COLS);
            memset(t->ch[t->rows - 1], ' ', TERM_MAX_COLS);
            t->cy = t->rows - 1;
        }
        return;
    }
    if (c == '\r') { t->cx = 0; return; }
    if (c == '\b') { if (t->cx > 0) t->cx--; return; }
    if (c == '\t') {
        int nx = (t->cx / 8 + 1) * 8;
        while (t->cx < nx && t->cx < t->cols) { t->ch[t->cy][t->cx] = ' '; t->cx++; }
        return;
    }
    if (c < 32 || c == 127) return;
    if (c >= 128) c = '?';
    t->ch[t->cy][t->cx] = c;
    if (++t->cx >= t->cols) {
        t->cx = 0;
        if (++t->cy >= t->rows) {
            memmove(t->ch[0], t->ch[1], (size_t)(t->rows - 1) * TERM_MAX_COLS);
            memset(t->ch[t->rows - 1], ' ', TERM_MAX_COLS);
            t->cy = t->rows - 1;
        }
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
    for (int r = 0; r < rows; r++) memset(t->ch[r], ' ', TERM_MAX_COLS);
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
        if (k >= 0) { char b[64]; int n = snprintf(b, sizeof b, "lweios: forkpty failed %d\n", errno); (void)!write(k, b, n); close(k); }
        return -1;
    }
    if (pid == 0) {
        setenv("TERM", "linux", 1);
        setenv("PS1", "lweios:\\w# ", 1);
        setenv("PATH", "/bin:/sbin:/usr/bin:/usr/sbin", 1);
        setenv("HOME", "/root", 1);
#ifdef RECORD_BUILD
        /* no busybox in this branch: the child is the same binary and just
           falls into the built-in shell, with the pty as its stdin/stdout.
           The shell does its own line editing, so the line discipline must
           not echo on top of it - ECHONL would also add a blank line to
           every return. */
        {
            extern int sh_main(int, char **);
            struct termios tio;
            if (tcgetattr(0, &tio) == 0) {
                tio.c_lflag &= ~(ECHO | ECHONL | ECHOE | ECHOK);
                tcsetattr(0, TCSANOW, &tio);
            }
            char *av[] = { (char *)"sh", NULL };
            sh_main(1, av);
            _exit(0);
        }
#endif
        execl("/bin/busybox", "busybox", "sh", "-i", NULL);
        int k = open("/dev/kmsg", 1);
        if (k >= 0) { char b[64]; int n = snprintf(b, sizeof b, "lweios: execl failed %d\n", errno); (void)!write(k, b, n); close(k); }
        _exit(127);
    }
    fcntl(master, F_SETFL, fcntl(master, F_GETFL, 0) | O_NONBLOCK);
    int k = open("/dev/kmsg", 1);
    if (k >= 0) { char b[80]; int n = snprintf(b, sizeof b, "lweios: pty pid=%d fd=%d\n", (int)pid, master); (void)!write(k, b, n); close(k); }
    t->master = master;
    t->pid = pid;
    return 0;
}

void term_feed(Term *t, const char *buf, int n) {
    for (int i = 0; i < n; i++) {
        unsigned char c = (unsigned char)buf[i];
        if (t->esc == 0) {
            if (c == 0x1b) { t->esc = 1; continue; }
            put_ch(t, c);
        } else if (t->esc == 1) {
            if (c == '[') { t->esc = 2; t->csilen = 0; }
            else t->esc = 0;
        } else {
            if (c >= 0x40 && c <= 0x7e) {
                if (c == 'K') {
                    for (int x = t->cx; x < t->cols; x++) t->ch[t->cy][x] = ' ';
                } else if (c == 'J') {
                    for (int y = 0; y < t->rows; y++)
                        memset(t->ch[y], ' ', TERM_MAX_COLS);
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
    if (code < 128) ch = (char)(shift ? smap[code] : kmap[code]);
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
    char line[TERM_MAX_COLS + 1];
    for (int r = 0; r < t->rows; r++) {
        int last = t->cols - 1;
        while (last >= 0 && t->ch[r][last] == ' ') last--;
        if (last < 0) continue;
        for (int i = 0; i <= last; i++)
            line[i] = t->ch[r][i] ? (char)t->ch[r][i] : ' ';
        line[last + 1] = 0;
        draw_text(x, y + r * cellh, line, rgb(205, 214, 235), &g_font_mono);
    }
    if (cursor) {
        fill_rect(x + t->cx * cellw, y + t->cy * cellh + cellh - 2,
                  cellw, 2, rgb(96, 156, 236));
    }
    t->dirty = 0;
}
