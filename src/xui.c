/* SPDX-License-Identifier: MIT */
/* xui.c - see xui.h.  Not linked into init: only the X clients. */
#include <X11/Xlib.h>
#include <X11/Xutil.h>
#include <X11/keysym.h>
#include <linux/input-event-codes.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "types.h"
#include "fb.h"
#include "xclient.h"

static Display *dpy;
static int scr, depth;
static Window win;
static GC gc;
static XImage *img;
static u32 *pxbuf;
static int ww, wh;
static int last_char;
static Atom wm_delete;

static void setup_fb(void) {
    g_fb.buf = pxbuf;
    g_fb.w = ww;
    g_fb.h = wh;
    g_fb.pitch = ww * 4;
    g_fb.bpp = 32;
    g_fb.rpos = 16;
    g_fb.gpos = 8;
    g_fb.bpos = 0;
    g_fb.ready = 1;
    fb_clip_reset();
}

static void redraw(void) {
    /* the page is still in pxbuf: every one of these apps paints a whole
       screen and never scrolls, so the last frame is the right frame */
    XPutImage(dpy, win, gc, img, 0, 0, 0, 0, (unsigned)ww, (unsigned)wh);
    XFlush(dpy);
}

int xui_open(const char *title, int w, int h, const char *res_name) {
    dpy = XOpenDisplay(NULL);
    if (!dpy) {
        fprintf(stderr, "lyra: cannot open display\n");
        return -1;
    }
    scr = DefaultScreen(dpy);
    depth = DefaultDepth(dpy, scr);
    ww = w;
    wh = h;
    win = XCreateSimpleWindow(dpy, RootWindow(dpy, scr), 32, 32,
                              (unsigned)ww, (unsigned)wh, 0, 0, 0);
    xclient_announce(dpy, win, title, res_name, res_name, 480, 320);
    XSelectInput(dpy, win, ExposureMask | KeyPressMask | StructureNotifyMask);
    wm_delete = XInternAtom(dpy, "WM_DELETE_WINDOW", False);
    gc = XCreateGC(dpy, win, 0, NULL);
    XSetWindowBackground(dpy, win, BlackPixel(dpy, scr));

    pxbuf = calloc((size_t)ww * wh, 4);
    if (!pxbuf) return -1;
    img = XCreateImage(dpy, DefaultVisual(dpy, scr), (unsigned)depth,
                       ZPixmap, 0, (char *)pxbuf, (unsigned)ww, (unsigned)wh,
                       32, 0);
    if (!img) return -1;
    /* XDestroyImage would free pxbuf, which is ours to keep */
    img->data = (char *)pxbuf;

    setup_fb();
    XMapWindow(dpy, win);
    XFlush(dpy);
    return 0;
}

void xui_flush(void) {
    if (!dpy || !img) return;
    redraw();
}

static int key_from_keysym(KeySym ks) {
    switch (ks) {
    case XK_Return: case XK_KP_Enter: return KEY_ENTER;
    case XK_Escape:   return KEY_ESC;
    case XK_BackSpace:return KEY_BACKSPACE;
    case XK_Tab:      return KEY_TAB;
    case XK_Up:       return KEY_UP;
    case XK_Down:     return KEY_DOWN;
    case XK_Left:     return KEY_LEFT;
    case XK_Right:    return KEY_RIGHT;
    case XK_Home:     return KEY_HOME;
    case XK_End:      return KEY_END;
    case XK_Page_Up:  return KEY_PAGEUP;
    case XK_Page_Down:return KEY_PAGEDOWN;
    case XK_Delete:   return KEY_DELETE;
    case XK_F1:       return KEY_F1;
    case XK_F2:       return KEY_F2;
    case XK_F3:       return KEY_F3;
    case XK_F4:       return KEY_F4;
    case XK_F5:       return KEY_F5;
    case XK_F6:       return KEY_F6;
    case XK_space:    return KEY_SPACE;
    default: break;
    }
    if (ks >= XK_a && ks <= XK_z) return KEY_A + (int)(ks - XK_a);
    if (ks >= XK_A && ks <= XK_Z) return KEY_A + (int)(ks - XK_A);
    if (ks >= XK_0 && ks <= XK_9) {
        static const int dig[10] = { KEY_0, KEY_1, KEY_2, KEY_3, KEY_4,
                                     KEY_5, KEY_6, KEY_7, KEY_8, KEY_9 };
        return dig[ks - XK_0];
    }
    if (ks == XK_minus) return KEY_MINUS;
    if (ks == XK_equal) return KEY_EQUAL;
    if (ks == XK_period) return KEY_DOT;
    if (ks == XK_slash) return KEY_SLASH;
    return 0;
}

int xui_wait_key(int *val) {
    for (;;) {
        XEvent ev;
        XNextEvent(dpy, &ev);
        switch (ev.type) {
        case Expose:
            if (ev.xexpose.count == 0) redraw();
            break;
        case KeyPress: {
            char buf[16];
            KeySym ks = 0;
            int n = XLookupString(&ev.xkey, buf, sizeof buf, &ks, NULL);
            last_char = (n > 0 && (unsigned char)buf[0] >= 32 &&
                         (unsigned char)buf[0] < 127) ? (unsigned char)buf[0] : 0;
            int k = key_from_keysym(ks);
            if (k) { *val = 1; return k; }
            break;
        }
        case ClientMessage:
            if ((Atom)ev.xclient.data.l[0] == wm_delete) exit(0);
            break;
        default:
            break;
        }
    }
}

int xui_char(void) {
    int c = last_char;
    last_char = 0;
    return c;
}

void xui_close(void) {
    if (!dpy) return;
    XCloseDisplay(dpy);
    dpy = NULL;
}
