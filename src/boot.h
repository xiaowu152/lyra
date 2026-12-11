/* SPDX-License-Identifier: MIT */
#ifndef LWEIOS_BOOT_H
#define LWEIOS_BOOT_H

typedef struct {
    const char *branch;
    const char *kver;
    int live;               /* booted from the disc: no account, no login */
} BootInfo;

/* The logo, drawn as early as the framebuffer allows - before the hardware
   probes that take the better part of a second. */
void boot_logo(void);

/* Hold the logo for a beat, shrink it into the left edge, then run the login
   page until the user presses Enter.  Returns immediately if there is no
   keyboard, so a headless boot still reaches the desktop. */
void boot_intro(int kbd, int mouse, const BootInfo *bi);

/* Fade whatever is already in the back buffer in from black. */
void boot_reveal(void);

#endif
