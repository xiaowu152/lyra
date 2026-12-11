/* SPDX-License-Identifier: MIT */
/* xorgconf.c - write the X server a configuration for *this* machine.
 *
 * Lyra has no udev, so X cannot discover its input devices: it would start,
 * draw a desktop and ignore every key.  The old answer was to name
 * /dev/input/event1 and event2 and hope - true on QEMU, wrong on a laptop
 * where the touchpad is event7 and the keyboard is event3.
 *
 * So we ask the devices instead of guessing.  evdev hands out its capability
 * bitsets: a node that can produce KEY_A..KEY_Z is a keyboard, a node with
 * REL_X and REL_Y is a pointer, a node with ABS_X and ABS_Y is a tablet or
 * a touchscreen.  The server gets exactly the nodes that answered.
 */
#include "xorgconf.h"

#include <stdio.h>
#include <string.h>
#include <unistd.h>
#include <fcntl.h>
#include <sys/ioctl.h>
#include <linux/input.h>

#define MAXDEV 12

typedef struct {
    char path[64];
    char name[80];
    int  keys;      /* keyboard-ish */
    int  rel;       /* relative pointer */
    int  abs;       /* absolute pointer */
} Dev;

static int bit(const unsigned long *bits, int n) {
    return (bits[n / (int)(8 * sizeof(long))] >> (n % (int)(8 * sizeof(long)))) & 1;
}

static int probe(const char *path, Dev *d) {
    int fd = open(path, O_RDONLY | O_NONBLOCK);
    if (fd < 0) return 0;

    unsigned long evb[(EV_MAX + 8 * sizeof(long)) / (8 * sizeof(long)) + 1];
    memset(evb, 0, sizeof evb);
    if (ioctl(fd, EVIOCGBIT(0, sizeof evb), evb) < 0) { close(fd); return 0; }

    memset(d, 0, sizeof *d);
    snprintf(d->path, sizeof d->path, "%s", path);
    if (ioctl(fd, EVIOCGNAME(sizeof d->name - 1), d->name) < 0) d->name[0] = 0;

    if (bit(evb, EV_KEY)) {
        unsigned long kb[(KEY_MAX + 8 * sizeof(long)) / (8 * sizeof(long)) + 1];
        memset(kb, 0, sizeof kb);
        if (ioctl(fd, EVIOCGBIT(EV_KEY, sizeof kb), kb) >= 0)
            d->keys = bit(kb, KEY_A) && bit(kb, KEY_Z) && bit(kb, KEY_SPACE);
    }
    if (bit(evb, EV_REL)) {
        unsigned long rb[(REL_MAX + 8 * sizeof(long)) / (8 * sizeof(long)) + 1];
        memset(rb, 0, sizeof rb);
        if (ioctl(fd, EVIOCGBIT(EV_REL, sizeof rb), rb) >= 0)
            d->rel = bit(rb, REL_X) && bit(rb, REL_Y);
    }
    if (bit(evb, EV_ABS)) {
        unsigned long ab[(ABS_MAX + 8 * sizeof(long)) / (8 * sizeof(long)) + 1];
        memset(ab, 0, sizeof ab);
        if (ioctl(fd, EVIOCGBIT(EV_ABS, sizeof ab), ab) >= 0)
            d->abs = bit(ab, ABS_X) && bit(ab, ABS_Y);
    }
    close(fd);
    return d->keys || d->rel || d->abs;
}

int xorg_write_conf(const char *path) {
    Dev dev[MAXDEV];
    int n = 0;

    for (int i = 0; i < 32 && n < MAXDEV; i++) {
        char p[40];
        snprintf(p, sizeof p, "/dev/input/event%d", i);
        if (access(p, F_OK) != 0) continue;
        Dev d;
        if (!probe(p, &d)) continue;
        dev[n++] = d;
    }

    FILE *f = fopen(path, "w");
    if (!f) return 0;

    fprintf(f,
        "# written by init at boot - the devices this machine actually has.\n"
        "# Naming them by number would be a guess; asking them is not.\n"
        "Section \"ServerFlags\"\n"
        "    Option \"AutoAddDevices\" \"false\"\n"
        "    Option \"AutoEnableDevices\" \"false\"\n"
        "EndSection\n"
        "\n"
        "Section \"Device\"\n"
        "    Identifier  \"gpu\"\n"
        "    Driver      \"modesetting\"\n"
        "EndSection\n"
        "\n"
        "Section \"Screen\"\n"
        "    Identifier  \"screen\"\n"
        "    Device      \"gpu\"\n"
        "    DefaultDepth 24\n"
        "    SubSection \"Display\"\n"
        "        Depth   24\n"
        "    EndSubSection\n"
        "EndSection\n");

    int kbd = 0, ptr = 0;
    for (int i = 0; i < n; i++) {
        if (dev[i].keys) {
            fprintf(f, "\nSection \"InputDevice\"\n"
                       "    Identifier  \"kbd%d\"\n"
                       "    Driver      \"evdev\"\n"
                       "    Option      \"Device\" \"%s\"\n"
                       "    Option      \"XkbRules\" \"evdev\"\n"
                       "    Option      \"XkbModel\" \"pc105\"\n"
                       "    Option      \"XkbLayout\" \"us\"\n"
                       "EndSection\n", kbd, dev[i].path);
            kbd++;
        }
    }
    for (int i = 0; i < n; i++) {
        if (!dev[i].rel && !dev[i].abs) continue;
        fprintf(f, "\nSection \"InputDevice\"\n"
                   "    Identifier  \"ptr%d\"\n"
                   "    Driver      \"evdev\"\n"
                   "    Option      \"Device\" \"%s\"\n", ptr, dev[i].path);
        if (dev[i].abs) {
            /* a tablet: absolute, no acceleration, no surprise */
            fprintf(f, "    Option      \"AccelerationProfile\" \"-1\"\n"
                       "    Option      \"AccelerationScheme\" \"none\"\n");
        } else {
            fprintf(f, "    Option      \"AccelerationScheme\" \"none\"\n");
        }
        fprintf(f, "EndSection\n");
        ptr++;
    }

    fprintf(f, "\nSection \"ServerLayout\"\n"
               "    Identifier  \"layout\"\n"
               "    Screen      0 \"screen\"\n");
    for (int i = 0; i < kbd; i++)
        fprintf(f, "    InputDevice \"kbd%d\" %s\n", i,
                i == 0 ? "\"CoreKeyboard\"" : "\"SendCoreEvents\"");
    for (int i = 0; i < ptr; i++)
        fprintf(f, "    InputDevice \"ptr%d\" %s\n", i,
                i == 0 ? "\"CorePointer\"" : "\"SendCoreEvents\"");
    fprintf(f, "EndSection\n");
    fclose(f);
    return kbd + ptr;
}
