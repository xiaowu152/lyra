/* SPDX-License-Identifier: MIT */
/* appgrid_fb.c - the launchpad on the framebuffer desktop.
 *
 * Same page as the wm draws in the graphical session, but here there is no
 * X: a tui program runs inside a Term owned by this file, on this screen,
 * and returns when the child exits.  The desktop never leaves the tube.
 */
#include "appgrid.h"
#include "fb.h"
#include "font.h"
#include "term.h"
#include "mouse.h"

#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <linux/input.h>

#define GRID_BG rgb(8, 10, 18)

static AppEntry apps[APP_MAX];
static int napps;
static int page, sel, hover;
static Term term;

static void draw(void) {
    fb_clip_reset();
    app_draw(napps, apps, page, hover, sel, g_fb.w, g_fb.h, 0);
    fb_flush();
}

static void draw_term(void) {
    fb_clear(rgb(8, 10, 18));
    term.bg = rgb(8, 10, 18);
    term_draw(&term, 8, 8, 8, 17, 1);
    fb_flush();
}

static void run_tui(const AppEntry *a, int kbd) {
    int cols = (g_fb.w - 16) / 8;
    int rows = (g_fb.h - 16) / 17;
    term_init(&term, cols, rows);

    char *argv[2] = { (char *)a->exec, NULL };
    if (term_start(&term, argv) != 0) return;

    int shift = 0, ctrl = 0;
    for (;;) {
        struct pollfd pfd[2];
        int n = 0, ki = -1, mi = -1;
        if (kbd >= 0) { ki = n; pfd[n].fd = kbd; pfd[n].events = POLLIN; n++; }
        if (term.master >= 0) { mi = n; pfd[n].fd = term.master; pfd[n].events = POLLIN; n++; }
        if (n == 0) break;

        int pr = poll(pfd, n, 200);
        if (pr > 0 && ki >= 0 && (pfd[ki].revents & POLLIN)) {
            struct input_event ev;
            while (read(kbd, &ev, sizeof ev) == (ssize_t)sizeof ev) {
                if (ev.type != EV_KEY) continue;
                if (ev.code == KEY_LEFTSHIFT || ev.code == KEY_RIGHTSHIFT) {
                    shift = ev.value != 0; continue;
                }
                if (ev.code == KEY_LEFTCTRL || ev.code == KEY_RIGHTCTRL) {
                    ctrl = ev.value != 0; continue;
                }
                if (ev.value != 1) continue;
                term_key(&term, ev.code, shift, ctrl);
            }
        }
        if (pr > 0 && mi >= 0 &&
            (pfd[mi].revents & (POLLIN | POLLHUP | POLLERR))) {
            term_pump(&term);
            if (term.master < 0) {
                break;
            }
            draw_term();
        } else if (pr == 0) {
            draw_term();
        }
    }
}

int appgrid_run_fb(int kbd, int mouse) {
    napps = app_scan(apps, APP_MAX);
    int keep = 0;
    for (int i = 0; i < napps; i++)
        if (apps[i].type != APP_CLI) apps[keep++] = apps[i];
    napps = keep;
    page = sel = 0;
    hover = -1;
    draw();

    for (;;) {
        struct pollfd pfd[2];
        int n = 0, ki = -1, mi = -1;
        if (kbd >= 0) { ki = n; pfd[n].fd = kbd; pfd[n].events = POLLIN; n++; }
        if (mouse >= 0) { mi = n; pfd[n].fd = mouse; pfd[n].events = POLLIN; n++; }
        if (n == 0) return 0;

        int pr = poll(pfd, n, 60);
        if (pr > 0 && mi >= 0 && (pfd[mi].revents & POLLIN)) {
            int mx, my;
            mouse_read(mouse);
            if (mouse_take_click(&mx, &my)) {
                int h = app_hit(napps, page, mx, my, g_fb.w, g_fb.h);
                if (h >= 0) {
                    sel = h;
                    if (apps[h].type == APP_TUI) run_tui(&apps[h], kbd);
                    draw();
                } else {
                    return 0;
                }
            } else {
                int h = app_hit(napps, page, fb_cursor_x(), fb_cursor_y(),
                                g_fb.w, g_fb.h);
                if (h != hover) { hover = h; draw(); }
            }
        }
        if (pr > 0 && ki >= 0 && (pfd[ki].revents & POLLIN)) {
            struct input_event ev;
            int done = 0;
            while (read(kbd, &ev, sizeof ev) == (ssize_t)sizeof ev) {
                if (ev.type != EV_KEY || ev.value != 1) continue;
                switch (ev.code) {
                case KEY_ESC:
                case KEY_A: done = 1; break;
                case KEY_LEFT:  if (sel > 0) sel--; break;
                case KEY_RIGHT: if (sel + 1 < napps) sel++; break;
                case KEY_UP:    if (sel >= 4) sel -= 4; break;
                case KEY_DOWN:  if (sel + 4 < napps) sel += 4; break;
                case KEY_ENTER:
                    if (sel < napps && apps[sel].type == APP_TUI)
                        run_tui(&apps[sel], kbd);
                    draw();
                    break;
                default: break;
                }
            }
            if (done) return 0;
            page = sel / 12;
            if (sel >= napps) sel = napps ? napps - 1 : 0;
            draw();
        }
    }
}
