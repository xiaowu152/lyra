/* SPDX-License-Identifier: MIT */
/* lyra-install - the installer as an ordinary X window.
 * installer.c does the work; this only supplies a display and key events. */
#include <fcntl.h>
#include <signal.h>
#include <stdio.h>
#include <unistd.h>

#include "../src/types.h"
#include "../src/fb.h"
#include "../src/xui.h"

int installer_run(int kbd);

static void crash(int sig) {
    dprintf(2, "lyra-install: signal %d\n", sig);
    _exit(1);
}

int main(void) {
    /* stdout and stderr go to the serial line: the installer logs its
       steps there, and a crash is the one thing a user cannot report */
    int fd = open("/dev/ttyS0", O_WRONLY | O_NOCTTY);
    if (fd >= 0) { dup2(fd, 1); dup2(fd, 2); if (fd > 2) close(fd); }
    signal(SIGSEGV, crash);
    signal(SIGBUS, crash);
    signal(SIGABRT, crash);

    if (xui_open("安装 Lyra", 960, 680, "lyra-install") != 0) return 1;
    dprintf(1, "lyra-install: window up\n");
    installer_run(-1);
    xui_close();
    return 0;
}
