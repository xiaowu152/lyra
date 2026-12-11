/* SPDX-License-Identifier: MIT */
#ifndef LYRA_XCLIENT_H
#define LYRA_XCLIENT_H

#include <X11/Xlib.h>

/* Say who we are: title, WM_CLASS, _NET_WM_NAME (UTF-8), _NET_WM_PID,
   a minimum size, and WM_DELETE_WINDOW. */
void xclient_announce(Display *dpy, Window w, const char *title,
                      const char *res_name, const char *res_class,
                      int min_w, int min_h);

#endif
