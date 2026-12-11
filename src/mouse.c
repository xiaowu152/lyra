/* SPDX-License-Identifier: MIT */
#include "mouse.h"
#include "fb.h"

#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>
#include <sys/ioctl.h>
#include <linux/input.h>

/* Two kinds of pointer arrive on /dev/input/event*: a relative one (PS/2,
   most USB mice) that reports deltas, and an absolute one (a tablet, a
   touchscreen) that reports a position in its own coordinate space.  The
   old code looked for the word "Mouse" in the device name, which finds the
   first and misses every "QEMU USB Tablet" and every touchpad that calls
   itself something else.  Ask for capabilities instead. */
static int g_abs;
static int g_click;
static int g_xmin, g_xmax = 1, g_ymin, g_ymax = 1;

static int bit(const unsigned long *bits, int n) {
    return (bits[n / (int)(8 * sizeof(long))] >> (n % (int)(8 * sizeof(long)))) & 1;
}

static int is_pointer(int fd, int *absolute) {
    unsigned long evb[(EV_MAX + 8 * sizeof(long)) / (8 * sizeof(long)) + 1];
    memset(evb, 0, sizeof evb);
    if (ioctl(fd, EVIOCGBIT(0, sizeof evb), evb) < 0) return 0;

    if (bit(evb, EV_REL)) {
        unsigned long rb[(REL_MAX + 8 * sizeof(long)) / (8 * sizeof(long)) + 1];
        memset(rb, 0, sizeof rb);
        if (ioctl(fd, EVIOCGBIT(EV_REL, sizeof rb), rb) >= 0 &&
            bit(rb, REL_X) && bit(rb, REL_Y)) {
            *absolute = 0;
            return 1;
        }
    }
    if (bit(evb, EV_ABS)) {
        unsigned long ab[(ABS_MAX + 8 * sizeof(long)) / (8 * sizeof(long)) + 1];
        memset(ab, 0, sizeof ab);
        if (ioctl(fd, EVIOCGBIT(EV_ABS, sizeof ab), ab) >= 0 &&
            bit(ab, ABS_X) && bit(ab, ABS_Y)) {
            *absolute = 1;
            return 1;
        }
    }
    return 0;
}

int mouse_open(void) {
    char path[64];
    for (int i = 0; i < 32; i++) {
        snprintf(path, sizeof path, "/dev/input/event%d", i);
        int fd = open(path, O_RDONLY | O_NONBLOCK);
        if (fd < 0) continue;
        int absolute = 0;
        if (!is_pointer(fd, &absolute)) { close(fd); continue; }
        g_abs = absolute;
        if (absolute) {
            struct input_absinfo xi, yi;
            if (ioctl(fd, EVIOCGABS(ABS_X), &xi) == 0) {
                g_xmin = xi.minimum;
                g_xmax = xi.maximum > xi.minimum ? xi.maximum : xi.minimum + 1;
            }
            if (ioctl(fd, EVIOCGABS(ABS_Y), &yi) == 0) {
                g_ymin = yi.minimum;
                g_ymax = yi.maximum > yi.minimum ? yi.maximum : yi.minimum + 1;
            }
        }
        return fd;
    }
    return -1;
}

void mouse_read(int fd) {
    struct input_event ev;
    int dx = 0, dy = 0;
    int ax = 0, ay = 0, have = 0;
    while (read(fd, &ev, sizeof ev) == (ssize_t)sizeof ev) {
        if (ev.type == EV_REL) {
            if (ev.code == REL_X) dx += ev.value;
            else if (ev.code == REL_Y) dy += ev.value;
        } else if (ev.type == EV_ABS && g_abs) {
            if (ev.code == ABS_X) { ax = ev.value; have |= 1; }
            else if (ev.code == ABS_Y) { ay = ev.value; have |= 2; }
            if (have == 3) {
                int x = (int)((long)(ax - g_xmin) * (g_fb.w - 1) / (g_xmax - g_xmin));
                int y = (int)((long)(ay - g_ymin) * (g_fb.h - 1) / (g_ymax - g_ymin));
                fb_cursor_warp(x, y);
                have = 0;
            }
        } else if (ev.type == EV_KEY && ev.code == BTN_LEFT && ev.value == 1) {
            g_click = 1;
        } else if (ev.type == EV_SYN) {
            if (dx || dy) { fb_cursor_move(dx, dy); dx = dy = 0; }
        }
    }
    if (dx || dy) fb_cursor_move(dx, dy);
}

int mouse_take_click(int *x, int *y) {
    if (!g_click) return 0;
    g_click = 0;
    *x = fb_cursor_x();
    *y = fb_cursor_y();
    return 1;
}
