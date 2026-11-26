#include "mouse.h"
#include "fb.h"

#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>
#include <sys/ioctl.h>
#include <linux/input.h>

/* A PS/2 mouse reports one count per mickey; on a 1024x768 page that is
   about one pixel, so the raw delta is the cursor delta.  Devices that
   report finer (touchpads) will just feel a little slow, which is the
   better failure than a pointer that overshoots. */
int mouse_open(void) {
    char path[64], name[256];
    for (int i = 0; i < 12; i++) {
        snprintf(path, sizeof path, "/dev/input/event%d", i);
        int fd = open(path, O_RDONLY | O_NONBLOCK);
        if (fd < 0) continue;
        name[0] = 0;
        if (ioctl(fd, EVIOCGNAME(sizeof name - 1), name) >= 0 &&
            (strstr(name, "Mouse") || strstr(name, "mouse") ||
             strstr(name, "Touchpad") || strstr(name, "TouchPad")))
            return fd;
        close(fd);
    }
    return -1;
}

void mouse_read(int fd) {
    struct input_event ev;
    int dx = 0, dy = 0;
    while (read(fd, &ev, sizeof ev) == (ssize_t)sizeof ev) {
        if (ev.type == EV_REL) {
            if (ev.code == REL_X) dx += ev.value;
            else if (ev.code == REL_Y) dy += ev.value;
        } else if (ev.type == EV_SYN && (dx || dy)) {
            fb_cursor_move(dx, dy);
            dx = dy = 0;
        }
    }
    if (dx || dy) fb_cursor_move(dx, dy);
}
