/* lyra-wm.c - the desk, as an X11 client.
 *
 * There is no new toolkit in here.  This links the same fb.c / font.c /
 * icons.c that draw the boot page and the login page, and points g_fb.buf
 * at an XImage instead of /dev/fb0.  Every pixel is still ours; X carries
 * them to the screen and hands back the events.
 *
 * What it does: reparents every top-level window into a Lyra frame with a
 * title bar, keeps a dock at the bottom of the root window, and launches
 * clients when a dock icon is clicked.
 */
#include <X11/Xlib.h>
#include <X11/Xutil.h>
#include <X11/Xatom.h>
#include <X11/cursorfont.h>
#include <X11/keysym.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <signal.h>
#include <time.h>

#include "../src/fb.h"
/* Xlib owns the name Font (an XID).  Our glyph atlas is a different
   animal, so it travels under another name inside this file only. */
#define Font LyraFont
#include "../src/font.h"
#undef Font
#include "../src/icons.h"

#define C_BGC    0x080a12u
#define C_BG2C   0x111626u
#define C_TEXTC  0xe8eefau
#define C_DIMC   0x7a8aacu
#define C_LINEC  0x2a344eu
#define C_ACC    0x589cf0u
#define C_FIELDC 0x121828u
#define C_TITLE  0x111626u

#define TITLE_H  30
#define BORDER   1

typedef struct {
    u32 *px;
    XImage *img;
    int w, h;
} Canvas;

typedef struct {
    Window frame, title, client;
    int x, y, w, h;
    char name[128];
} Win;

static Display *dpy;
static int scr, sw, sh, depth;
static Window root;
static GC gc;
static Cursor cur;
static Canvas desk, bar;
static Win wins[64];
static int nwins;
static Window focused;
static Atom wm_delete, wm_protocols, wm_state;
static int dock_dx, dock_dy, dock_dw, dock_dh;

/* ---------------------------------------------------------------- */
/* canvas: the framebuffer, redirected                             */
/* ---------------------------------------------------------------- */

static void canvas_alloc(Canvas *c, int w, int h) {
    c->w = w; c->h = h;
    c->px = calloc((size_t)w * h, 4);
    c->img = XCreateImage(dpy, DefaultVisual(dpy, scr), (unsigned)depth,
                          ZPixmap, 0, (char *)c->px, (unsigned)w, (unsigned)h,
                          32, 0);
}

static void canvas_begin(Canvas *c) {
    g_fb.buf = c->px;
    g_fb.w = c->w;
    g_fb.h = c->h;
    g_fb.pitch = c->w * 4;
    g_fb.bpp = 32;
    g_fb.rpos = 16; g_fb.gpos = 8; g_fb.bpos = 0;
    g_fb.ready = 1;
    fb_clip_reset();
}

/* ---------------------------------------------------------------- */
/* drawing                                                          */
/* ---------------------------------------------------------------- */

static void draw_desk(void) {
    canvas_begin(&desk);

    vgrad(0, 0, sw, sh, C_BGC, C_BG2C);

    /* the mark is gone from the wallpaper: a wordmark is enough */
    draw_text(86, 78, "Lyra", C_TEXTC, &g_font_brand);
    draw_text(88, 146, "X11 会话 · 点击下方图标启动 · F2 新终端", C_DIMC, &g_font_body);

    time_t now = time(NULL);
    struct tm *tm = localtime(&now);
    char clock[16];
    strftime(clock, sizeof clock, "%H:%M", tm);
    int tw = text_width(clock, &g_font_body);
    draw_text(sw - 34 - tw, 82, clock, C_DIMC, &g_font_body);

    char st[64];
    snprintf(st, sizeof st, "%d 个窗口", nwins);
    int swd = text_width(st, &g_font_body);
    draw_text(sw - 34 - swd, 104, st, C_DIMC, &g_font_body);

    /* dock */
    dock_dw = 356; dock_dh = 62;
    dock_dx = (sw - dock_dw) / 2;
    dock_dy = sh - 108;
    fill_round_alpha(dock_dx + 2, dock_dy + 6, dock_dw, dock_dh, 20, 0x000000, 70);
    fill_round(dock_dx, dock_dy, dock_dw, dock_dh, 20, 0x111625);
    stroke_round(dock_dx, dock_dy, dock_dw, dock_dh, 20, 0x262f46, 255);

    u32 cols[5] = { 0x3a78dc, 0x3ab48c, 0x8c6edc, 0xdc9646, 0x5a647d };
    static const int glyph[5] = { ICON_GLOBE, ICON_TERM, ICON_FOLDER,
                                  ICON_WIFI, ICON_GEAR };
    for (int i = 0; i < 5; i++) {
        int ix = dock_dx + 22 + i * 64;
        fill_round_alpha(ix + 1, dock_dy + 13, 40, 40, 12, 0x000000, 90);
        fill_round(ix, dock_dy + 11, 40, 40, 12, cols[i]);
        fill_round_alpha(ix, dock_dy + 11, 40, 40, 12, 0xffffff, 16);
        icon_draw_center(glyph[i], 28, ix + 20, dock_dy + 31, 0xffffff, 255);
    }
}

static void draw_title(Win *w, int active) {
    canvas_begin(&bar);
    fill_rect(0, 0, w->w, TITLE_H, C_TITLE);
    fill_rect(0, TITLE_H - 1, w->w, 1, C_LINEC);

    if (active) fill_rect(0, 0, w->w, 2, C_ACC);
    fill_circle(14, TITLE_H / 2, 3, active ? C_ACC : 0x4a5674);

    draw_text_clip(26, (TITLE_H - g_font_small.h) / 2, w->name, C_TEXTC,
                   &g_font_small, 26, w->w - 46);

    int cx = w->w - 22, cy = TITLE_H / 2;
    for (int i = -4; i <= 4; i++) {
        int a = active ? 210 : 130;
        blend_px(cx + i, cy + i, 0xd6dff0, a);
        blend_px(cx + i + 1, cy + i, 0xd6dff0, a / 2);
        blend_px(cx + i, cy - i, 0xd6dff0, a);
        blend_px(cx + i + 1, cy - i, 0xd6dff0, a / 2);
    }

    XPutImage(dpy, w->title, gc, bar.img, 0, 0, 0, 0,
              (unsigned)w->w, TITLE_H);
}

static void desk_publish(void) {
    Pixmap pm = XCreatePixmap(dpy, root, (unsigned)sw, (unsigned)sh, (unsigned)depth);
    XPutImage(dpy, pm, gc, desk.img, 0, 0, 0, 0, (unsigned)sw, (unsigned)sh);
    XSetWindowBackgroundPixmap(dpy, root, pm);
    XClearWindow(dpy, root);
    XFreePixmap(dpy, pm);
}

/* ---------------------------------------------------------------- */
/* windows                                                          */
/* ---------------------------------------------------------------- */

static Win *find(Window c) {
    for (int i = 0; i < nwins; i++)
        if (wins[i].client == c || wins[i].frame == c) return &wins[i];
    return NULL;
}

static void set_name(Win *w) {
    char *n = NULL;
    if (XFetchName(dpy, w->client, &n) && n) {
        snprintf(w->name, sizeof w->name, "%s", n);
        XFree(n);
    } else {
        snprintf(w->name, sizeof w->name, "window");
    }
}

static void focus(Win *w) {
    if (!w) {
        focused = 0;
        for (int i = 0; i < nwins; i++) draw_title(&wins[i], 0);
        return;
    }
    if (focused == w->client) return;
    focused = w->client;
    XSetInputFocus(dpy, w->client, RevertToPointerRoot, CurrentTime);
    for (int i = 0; i < nwins; i++)
        draw_title(&wins[i], wins[i].client == focused);
}

static void close_win(Win *w) {
    Atom *proto = NULL;
    int n = 0;
    if (XGetWMProtocols(dpy, w->client, &proto, &n) && proto) {
        for (int i = 0; i < n; i++) {
            if (proto[i] == wm_delete) {
                XEvent ev = {0};
                ev.xclient.type = ClientMessage;
                ev.xclient.window = w->client;
                ev.xclient.message_type = wm_protocols;
                ev.xclient.format = 32;
                ev.xclient.data.l[0] = (long)wm_delete;
                ev.xclient.data.l[1] = CurrentTime;
                XSendEvent(dpy, w->client, False, NoEventMask, &ev);
                XFree(proto);
                return;
            }
        }
        XFree(proto);
    }
    XKillClient(dpy, w->client);
}

static void place(Win *w, int x, int y) {
    w->x = x; w->y = y;
    XMoveWindow(dpy, w->frame, x, y);
}

static void resize(Win *w, int cw, int ch) {
    w->w = cw; w->h = ch;
    XMoveResizeWindow(dpy, w->frame, w->x, w->y,
                      (unsigned)(cw + 2 * BORDER), (unsigned)(ch + TITLE_H + BORDER));
    XMoveResizeWindow(dpy, w->title, BORDER, 0, (unsigned)cw, TITLE_H);
    XMoveResizeWindow(dpy, w->client, BORDER, TITLE_H, (unsigned)cw, (unsigned)ch);
    draw_title(w, w->client == focused);
}

/* Two identical xterms land on top of each other; a desktop should not
   hide a window the moment it opens.  Nudge until the corner is free. */
static void avoid_stack(int *x, int *y) {
    for (int pass = 0; pass < 12; pass++) {
        int clash = 0;
        for (int i = 0; i < nwins; i++) {
            int dx = wins[i].x - *x, dy = wins[i].y - *y;
            if (dx > -40 && dx < 40 && dy > -40 && dy < 40) { clash = 1; break; }
        }
        if (!clash) return;
        *x += 42;
        *y += 34;
    }
}

static Win *manage(Window c, int x, int y, int w, int h) {
    if (nwins >= (int)(sizeof wins / sizeof wins[0])) return NULL;

    Win *n = &wins[nwins++];
    memset(n, 0, sizeof *n);
    n->client = c;
    n->x = x; n->y = y; n->w = w; n->h = h;

    n->frame = XCreateSimpleWindow(dpy, root, x, y,
                                   (unsigned)(w + 2 * BORDER), (unsigned)(h + TITLE_H + BORDER),
                                   0, C_LINEC, C_BGC);
    n->title = XCreateSimpleWindow(dpy, n->frame, BORDER, 0, (unsigned)w, TITLE_H,
                                   0, 0, C_TITLE);

    XSelectInput(dpy, n->title,
                 ButtonPressMask | ButtonReleaseMask | ExposureMask);
    XSelectInput(dpy, n->frame, SubstructureNotifyMask | ExposureMask);
    XSelectInput(dpy, c, PropertyChangeMask | StructureNotifyMask);

    set_name(n);
    XAddToSaveSet(dpy, c);
    XReparentWindow(dpy, c, n->frame, BORDER, TITLE_H);

    XMapWindow(dpy, n->title);
    XMapWindow(dpy, n->frame);
    XMapWindow(dpy, c);

    XSetInputFocus(dpy, c, RevertToPointerRoot, CurrentTime);
    focused = c;

    draw_title(n, 1);
    draw_desk();
    desk_publish();
    return n;
}

static void unmanage(Win *w) {
    int i = (int)(w - wins);
    Window c = w->client;
    if (w->frame) XDestroyWindow(dpy, w->frame);
    if (i < nwins - 1) memmove(&wins[i], &wins[i + 1], (size_t)(nwins - i - 1) * sizeof(Win));
    nwins--;
    if (focused == c) focused = 0;
    draw_desk();
    desk_publish();
}

static void raise_win(Win *w) {
    XRaiseWindow(dpy, w->frame);
    focus(w);
}

/* ---------------------------------------------------------------- */
/* launching                                                        */
/* ---------------------------------------------------------------- */

static void spawn(char *const argv[]) {
    pid_t p = fork();
    if (p == 0) {
        setsid();
        execv(argv[0], argv);
        _exit(127);
    }
}

static void dock_click(int x, int y) {
    if (x < dock_dx || x >= dock_dx + dock_dw) return;
    if (y < dock_dy || y >= dock_dy + dock_dh) return;
    int i = (x - dock_dx - 22) / 64;
    int off = (x - dock_dx - 22) % 64;
    if (i < 0 || i > 4 || off >= 40) return;

    static char *term[] = { "/usr/bin/xterm", "-geometry", "84x24+140+120",
                            "-bg", "#0b1220", "-fg", "#e8edf7", "-fn", "fixed", NULL };
    static char *eyes[] = { "/usr/bin/xeyes", "-geometry", "300x200+180+160", NULL };
    static char *ls[]   = { "/usr/bin/xterm", "-geometry", "70x20+200+180",
                            "-bg", "#0b1220", "-fg", "#e8edf7", "-fn", "fixed",
                            "-e", "/bin/ls", "-la", "/", NULL };

    switch (i) {
    case 0: spawn(eyes); break;
    case 1: spawn(term); break;
    case 2: spawn(ls);   break;
    default: break;
    }
}

/* ---------------------------------------------------------------- */
/* main                                                             */
/* ---------------------------------------------------------------- */

static int on_xerror(Display *d, XErrorEvent *e) {
    (void)d;
    if (e->error_code != BadWindow && e->error_code != BadMatch)
        fprintf(stderr, "lyra-wm: X error %d\n", e->error_code);
    return 0;
}

int main(void) {
    dpy = XOpenDisplay(NULL);
    if (!dpy) {
        fprintf(stderr, "lyra-wm: cannot open display\n");
        return 1;
    }
    scr = DefaultScreen(dpy);
    root = RootWindow(dpy, scr);
    sw = DisplayWidth(dpy, scr);
    sh = DisplayHeight(dpy, scr);
    depth = DefaultDepth(dpy, scr);
    XSetErrorHandler(on_xerror);

    wm_protocols = XInternAtom(dpy, "WM_PROTOCOLS", False);
    wm_delete = XInternAtom(dpy, "WM_DELETE_WINDOW", False);
    wm_state = XInternAtom(dpy, "WM_STATE", False);

    XSelectInput(dpy, root,
                 SubstructureRedirectMask | SubstructureNotifyMask |
                 ButtonPressMask | StructureNotifyMask);

    gc = XCreateGC(dpy, root, 0, NULL);

    /* F2 is the launcher hotkey: the dock is a rectangle, and so is this. */
    KeyCode f2 = XKeysymToKeycode(dpy, XK_F2);
    XGrabKey(dpy, f2, AnyModifier, root, True, GrabModeAsync, GrabModeAsync);
    cur = XCreateFontCursor(dpy, XC_left_ptr);
    XDefineCursor(dpy, root, cur);

    signal(SIGCHLD, SIG_IGN);

    canvas_alloc(&desk, sw, sh);
    canvas_alloc(&bar, sw, TITLE_H);

    /* adopt anything that was already mapped */
    Window r, parent, *kids = NULL;
    unsigned nkids = 0;
    if (XQueryTree(dpy, root, &r, &parent, &kids, &nkids)) {
        for (unsigned i = 0; i < nkids; i++) {
            XWindowAttributes wa;
            if (!XGetWindowAttributes(dpy, kids[i], &wa)) continue;
            if (wa.override_redirect || wa.map_state != IsViewable) continue;
            manage(kids[i], wa.x, wa.y, wa.width, wa.height);
        }
        if (kids) XFree(kids);
    }

    draw_desk();
    desk_publish();

    for (;;) {
        XEvent ev;
        XNextEvent(dpy, &ev);
        switch (ev.type) {

        case MapRequest: {
            XWindowAttributes wa;
            if (!XGetWindowAttributes(dpy, ev.xmaprequest.window, &wa)) break;
            if (wa.override_redirect) {
                XMapWindow(dpy, ev.xmaprequest.window);
                break;
            }
            Win *w = find(ev.xmaprequest.window);
            if (w) { XMapWindow(dpy, w->frame); break; }
            int x = wa.x, y = wa.y;
            if (x <= 0 || y <= 0) {
                x = 120 + nwins * 28;
                y = 110 + nwins * 28;
            }
            avoid_stack(&x, &y);
            manage(ev.xmaprequest.window, x, y,
                   wa.width > 0 ? wa.width : 640,
                   wa.height > 0 ? wa.height : 400);
            break;
        }

        case ConfigureRequest: {
            XConfigureRequestEvent *e = &ev.xconfigurerequest;
            Win *w = find(e->window);
            if (!w) {
                XWindowChanges ch = { .x = e->x, .y = e->y, .width = e->width,
                                      .height = e->height, .border_width = e->border_width,
                                      .sibling = e->above, .stack_mode = e->detail };
                XConfigureWindow(dpy, e->window, (unsigned)e->value_mask, &ch);
                break;
            }
            XWindowChanges ch = {0};
            unsigned mask = 0;
            if (e->value_mask & CWWidth)  { ch.width = e->width; mask |= CWWidth; }
            if (e->value_mask & CWHeight) { ch.height = e->height; mask |= CWHeight; }
            if (mask) resize(w, ch.width ? ch.width : w->w, ch.height ? ch.height : w->h);
            break;
        }

        case DestroyNotify:
            if (nwins) { Win *w = find(ev.xdestroywindow.window); if (w) unmanage(w); }
            break;

        case UnmapNotify: {
            Win *w = find(ev.xunmap.window);
            if (w && ev.xunmap.window == w->client && ev.xunmap.send_event == False) {
                /* an iconified or withdrawn client: keep the frame, just hide it */
            }
            break;
        }

        case PropertyNotify:
            if (ev.xproperty.atom == XA_WM_NAME) {
                Win *w = find(ev.xproperty.window);
                if (w) { set_name(w); draw_title(w, w->client == focused); }
            }
            break;

        case Expose:
            if (ev.xexpose.count == 0) {
                Win *w = NULL;
                for (int i = 0; i < nwins; i++)
                    if (wins[i].title == ev.xexpose.window) w = &wins[i];
                if (w) draw_title(w, w->client == focused);
            }
            break;

        case ButtonPress: {
            if (ev.xbutton.window == root) {
                focus(NULL);
                dock_click(ev.xbutton.x, ev.xbutton.y);
                break;
            }
            Win *w = find(ev.xbutton.window);
            if (!w) break;
            raise_win(w);
            if (ev.xbutton.window != w->title) break;

            if (ev.xbutton.x >= w->w - 40) { close_win(w); break; }

            /* drag */
            XGrabPointer(dpy, w->title, False,
                         PointerMotionMask | ButtonReleaseMask,
                         GrabModeAsync, GrabModeAsync, None, cur, CurrentTime);
            int ox = ev.xbutton.x_root - w->x;
            int oy = ev.xbutton.y_root - w->y;
            for (;;) {
                XEvent m;
                XMaskEvent(dpy, PointerMotionMask | ButtonReleaseMask, &m);
                if (m.type == MotionNotify) {
                    place(w, m.xmotion.x_root - ox, m.xmotion.y_root - oy);
                } else if (m.type == ButtonRelease) {
                    break;
                }
            }
            XUngrabPointer(dpy, CurrentTime);
            break;
        }

        case KeyPress: {
            if (ev.xkey.keycode == XKeysymToKeycode(dpy, XK_F2))
                dock_click(dock_dx + 22 + 64 + 20, dock_dy + 31);
            break;
        }

        case ButtonRelease:
            break;

        default:
            break;
        }
    }
    return 0;
}
