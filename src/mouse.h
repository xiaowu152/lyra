#ifndef WEIOS_MOUSE_H
#define WEIOS_MOUSE_H

/* Opens the first evdev node that looks like a pointer, or -1 if the
   machine has none.  Callers treat -1 as "no pointer", not as an error. */
int  mouse_open(void);

/* Drains every queued event and moves the cursor by the relative motion
   found in them.  Safe to call when nothing is pending. */
void mouse_read(int fd);

#endif
