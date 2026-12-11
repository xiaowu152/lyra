/* SPDX-License-Identifier: MIT */
/* xclient.c - the etiquette every Lyra X client follows.
 *
 * The pixels are ours: fb.c draws into an XImage and XPutImage carries the
 * result.  But a window still has to identify itself the way X expects -
 * a class for the window manager and taskbars, a UTF-8 title (XStoreName is
 * Latin-1 on many servers), a PID for _NET_WM_PID, a minimum size, and
 * WM_DELETE_WINDOW instead of a killed connection.
 */
#include <X11/Xlib.h>
#include <X11/Xutil.h>
#include <X11/Xatom.h>
#include <string.h>
#include <unistd.h>

#include "xclient.h"

void xclient_announce(Display *dpy, Window w, const char *title,
                      const char *res_name, const char *res_class,
                      int min_w, int min_h) {
    XStoreName(dpy, w, title);

    Atom utf8 = XInternAtom(dpy, "UTF8_STRING", False);
    Atom net_name = XInternAtom(dpy, "_NET_WM_NAME", False);
    XChangeProperty(dpy, w, net_name, utf8, 8, PropModeReplace,
                    (const unsigned char *)title, (int)strlen(title));

    XClassHint ch;
    ch.res_name = (char *)res_name;
    ch.res_class = (char *)res_class;
    XSetClassHint(dpy, w, &ch);

    long pid = (long)getpid();
    Atom net_pid = XInternAtom(dpy, "_NET_WM_PID", False);
    XChangeProperty(dpy, w, net_pid, XA_CARDINAL, 32, PropModeReplace,
                    (unsigned char *)&pid, 1);

    XSizeHints *h = XAllocSizeHints();
    if (h) {
        h->flags = PMinSize;
        h->min_width = min_w;
        h->min_height = min_h;
        XSetWMNormalHints(dpy, w, h);
        XFree(h);
    }

    Atom del = XInternAtom(dpy, "WM_DELETE_WINDOW", False);
    XSetWMProtocols(dpy, w, &del, 1);
}
