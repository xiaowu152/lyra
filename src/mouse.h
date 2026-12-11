/* SPDX-License-Identifier: MIT */
#ifndef WEIOS_MOUSE_H
#define WEIOS_MOUSE_H

/* Opens the first evdev node that looks like a pointer, or -1 if the
   machine has none.  Callers treat -1 as "no pointer", not as an error. */
int  mouse_open(void);

/* Drains every queued event and moves the cursor by the relative motion
   found in them.  Safe to call when nothing is pending. */
void mouse_read(int fd);

/* left button pressed since the last call?  Returns 1 and the pointer
   position at that moment, or 0 when there is nothing pending. */
int  mouse_take_click(int *x, int *y);

#endif
