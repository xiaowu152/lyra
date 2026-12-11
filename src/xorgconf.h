/* SPDX-License-Identifier: MIT */
#ifndef LYRA_XORGCONF_H
#define LYRA_XORGCONF_H

/* Write an xorg.conf describing the input devices present right now.
   Returns the number of devices written (0 = none found). */
int xorg_write_conf(const char *path);

#endif
