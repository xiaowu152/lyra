/* SPDX-License-Identifier: MIT */
/* lyra-term.c - a terminal window for the graphical session.
 *
 * Same term.c the framebuffer shell uses: a pty, an ANSI state machine and
 * our own glyphs.  X only carries the pixels; the character grid is ours.
 */
#define _GNU_SOURCE
#include <X11/Xlib.h>
#include <X11/Xutil.h>
#include <X11/Xatom.h>
#include <X11/keysym.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <fcntl.h>
#include <sys/select.h>
#include <sys/wait.h>
#include <linux/input-event-codes.h>

#include "../src/fb.h"
#include "../src/xclient.h"
#define Font LyraFont
#include "../src/font.h"
#undef Font
#include "../src/term.h"

#define CELL_W 8
#define CELL_H 17
#define BG rgb(11, 14, 24)

static Display *dpy;
static Window win;
static GC gc;
static XImage *img;
static u32 *pxbuf;
static int ww = 1000, wh = 660, depth;
static Term term;
static int child_gone;

static void alloc_canvas(int w, int h) {
    if (w < 32) w = 32;
    if (h < 32) h = 32;
    ww = w; wh = h;
    if (img) { img->data = NULL; XDestroyImage(img); img = NULL; }
    free(pxbuf);
    pxbuf = calloc((size_t)w * h, 4);
    if (!pxbuf) exit(1);
    img = XCreateImage(dpy, DefaultVisual(dpy, DefaultScreen(dpy)), (unsigned)depth,
                       ZPixmap, 0, (char *)pxbuf, (unsigned)w, (unsigned)h, 32, 0);
    if (!img) exit(1);
}

static void begin_draw(void) {
    g_fb.buf = pxbuf;
    g_fb.w = ww;
    g_fb.h = wh;
    g_fb.pitch = ww * 4;
    g_fb.bpp = 32;
    g_fb.rpos = 16; g_fb.gpos = 8; g_fb.bpos = 0;
    g_fb.ready = 1;
    fb_clip_reset();
}

static void draw(void) {
    begin_draw();
    fb_clear(BG);
    term.bg = BG;
    int cols = ww / CELL_W;
    int rows = (wh - 8) / CELL_H;
    if (cols > term.cols) cols = term.cols;
    if (rows > term.rows) rows = term.rows;
    term_draw(&term, 4, 4, CELL_W, CELL_H, 1);
    XPutImage(dpy, win, gc, img, 0, 0, 0, 0, (unsigned)ww, (unsigned)wh);
    XFlush(dpy);
}

static void on_key(XKeyEvent *ev) {
    char buf[16];
    KeySym ks = 0;
    int n = XLookupString(ev, buf, sizeof buf, &ks, NULL);
    int code = 0;
    switch (ks) {
    case XK_Return:    code = KEY_ENTER; break;
    case XK_BackSpace: code = KEY_BACKSPACE; break;
    case XK_Tab:       code = KEY_TAB; break;
    case XK_Escape:    code = KEY_ESC; break;
    case XK_Up:        code = KEY_UP; break;
    case XK_Down:      code = KEY_DOWN; break;
    case XK_Left:      code = KEY_LEFT; break;
    case XK_Right:     code = KEY_RIGHT; break;
    case XK_Home:      code = KEY_HOME; break;
    case XK_End:       code = KEY_END; break;
    case XK_Page_Up:   code = KEY_PAGEUP; break;
    case XK_Page_Down: code = KEY_PAGEDOWN; break;
    case XK_Delete:    code = KEY_DELETE; break;
    case XK_F1:        code = KEY_F1; break;
    case XK_F2:        code = KEY_F2; break;
    case XK_F3:        code = KEY_F3; break;
    case XK_F4:        code = KEY_F4; break;
    case XK_F5:        code = KEY_F5; break;
    case XK_F6:        code = KEY_F6; break;
    default: break;
    }
    if (code) { term_key(&term, code, 0, 0); return; }
    if (n > 0 && term.master >= 0) (void)!write(term.master, buf, n);
}

int main(int argc, char **argv) {
    dpy = XOpenDisplay(NULL);
    if (!dpy) return 1;
    int scr = DefaultScreen(dpy);
    depth = DefaultDepth(dpy, scr);
    Window root = RootWindow(dpy, scr);

    win = XCreateSimpleWindow(dpy, root, 12, 44, (unsigned)ww, (unsigned)wh, 0, 0, 0);
    char title[300] = "终端 — Lyra";
    if (argc > 1) {
        const char *base = strrchr(argv[1], '/');
        snprintf(title, sizeof title, "终端 — %s", base ? base + 1 : argv[1]);
    }
    xclient_announce(dpy, win, title, "lyra-term", "LyraTerm", 320, 200);
    XSelectInput(dpy, win, ExposureMask | KeyPressMask | StructureNotifyMask |
                           FocusChangeMask);
    Atom del = XInternAtom(dpy, "WM_DELETE_WINDOW", False);
    gc = XCreateGC(dpy, win, 0, NULL);
    XSetWindowBackground(dpy, win, BlackPixel(dpy, scr));
    XMapWindow(dpy, win);

    alloc_canvas(ww, wh);
    int cols = ww / CELL_W, rows = (wh - 8) / CELL_H;
    term_init(&term, cols, rows);
    term.bg = BG;

    char *args[64];
    int n = 0;
    for (int i = 1; i < argc && n < 62; i++) args[n++] = argv[i];
    args[n] = NULL;
    if (n == 0) {
        term_start_shell(&term);
    } else {
        term_start(&term, args);
    }
    draw();

    int xfd = ConnectionNumber(dpy);
    int kbd = -1;
    while (!child_gone) {
        fd_set rf;
        FD_ZERO(&rf);
        FD_SET(xfd, &rf);
        int maxfd = xfd;
        if (term.master >= 0) { FD_SET(term.master, &rf); if (term.master > maxfd) maxfd = term.master; }
        if (kbd >= 0) { FD_SET(kbd, &rf); if (kbd > maxfd) maxfd = kbd; }

        struct timeval tv = { 0, 120000 };
        if (select(maxfd + 1, &rf, NULL, NULL, &tv) < 0) break;

        if (term.master >= 0 && FD_ISSET(term.master, &rf)) {
            int before = term.master;
            int got = term_pump(&term);
            if (term.master < 0) { child_gone = 1; break; }
            if (got > 0) draw();
            (void)before;
        }

        while (XPending(dpy)) {
            XEvent ev;
            XNextEvent(dpy, &ev);
            switch (ev.type) {
            case Expose:
                if (ev.xexpose.count == 0) draw();
                break;
            case ConfigureNotify:
                if (ev.xconfigure.width != ww || ev.xconfigure.height != wh) {
                    alloc_canvas(ev.xconfigure.width, ev.xconfigure.height);
                    draw();
                }
                break;
            case KeyPress:
                on_key(&ev.xkey);
                break;
            case ClientMessage:
                if ((Atom)ev.xclient.data.l[0] == del) {
                    XCloseDisplay(dpy);
                    return 0;
                }
                break;
            }
        }
    }

    if (term.pid > 0) {
        int st;
        waitpid(term.pid, &st, WNOHANG);
    }
    XDestroyWindow(dpy, win);
    XCloseDisplay(dpy);
    return 0;
}
