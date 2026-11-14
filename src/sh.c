/* sh.c - the record branch's shell.
 *
 * The other three branches ship busybox: 2.1 MB of applets for a system that
 * uses four of them.  Here the shell is a function in init itself, so the
 * child that forkpty() hands a terminal to never exec()s anything.  Two
 * dozen commands, pure ASCII on the wire because the terminal cell is one
 * byte wide, and no external binary to pay for twice.
 */
#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdarg.h>
#include <unistd.h>
#include <fcntl.h>
#include <dirent.h>
#include <errno.h>
#include <time.h>
#include <sys/stat.h>
#include <sys/utsname.h>
#include <sys/reboot.h>
#include <sys/statfs.h>

#define MAXARGS 8

static void out(const char *s) { (void)!write(1, s, strlen(s)); }

static void outf(const char *fmt, ...) {
    char b[512];
    va_list ap;
    va_start(ap, fmt);
    int n = vsnprintf(b, sizeof b, fmt, ap);
    va_end(ap);
    if (n > 0) (void)!write(1, b, (size_t)n);
}

static void cmd_uname(void) {
    struct utsname u;
    if (uname(&u) < 0) { out("uname failed\n"); return; }
    outf("%s %s %s %s\n", u.sysname, u.release, u.machine, u.version);
}

static void cmd_ls(const char *path) {
    DIR *d = opendir(path);
    if (!d) { outf("ls: %s: %s\n", path, strerror(errno)); return; }
    struct dirent *e;
    int n = 0;
    while ((e = readdir(d))) {
        if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..")) continue;
        outf("%-18s", e->d_name);
        if (++n % 4 == 0) out("\n");
    }
    if (n % 4) out("\n");
    if (!n) out("(empty)\n");
    closedir(d);
}

static void cmd_cat(const char *path) {
    int fd = open(path, O_RDONLY);
    if (fd < 0) { outf("cat: %s: %s\n", path, strerror(errno)); return; }
    char b[1024];
    int n;
    while ((n = (int)read(fd, b, sizeof b)) > 0) (void)!write(1, b, (size_t)n);
    out("\n");
    close(fd);
}

static void cmd_free(void) {
    char b[2048];
    int fd = open("/proc/meminfo", O_RDONLY);
    if (fd < 0) { out("free: no /proc\n"); return; }
    int n = (int)read(fd, b, sizeof b - 1);
    close(fd);
    if (n <= 0) return;
    b[n] = 0;
    const char *keys[3] = { "MemTotal:", "MemFree:", "MemAvailable:" };
    for (int i = 0; i < 3; i++) {
        char *p = strstr(b, keys[i]);
        if (!p) continue;
        long kb = atol(p + strlen(keys[i]));
        outf("%-14s %ld kB\n", keys[i], kb);
    }
}

static void cmd_df(void) {
    struct statfs s;
    if (statfs("/", &s) < 0) { out("df failed\n"); return; }
    out("Filesystem  Type     Size   Used\n");
    /* rootfs is initramfs: ramfs has no size limit at all, so statfs
       reports zero blocks.  Printing 0/0 would look like a bug. */
    if (s.f_blocks == 0) {
        outf("%-10s  %-6s  %5s  %5s\n", "/", "ramfs", "-", "-");
        out("note: rootfs is a ramfs - it lives in RAM and cannot fill up\n");
        return;
    }
    outf("%-10s  %-6s  %4ldK  %4ldK\n", "/", "ramfs",
         (long)(s.f_blocks * s.f_bsize / 1024),
         (long)((s.f_blocks - s.f_bfree) * s.f_bsize / 1024));
}

static void cmd_uptime(void) {
    char b[64] = {0};
    int fd = open("/proc/uptime", O_RDONLY);
    if (fd >= 0) { (void)!read(fd, b, sizeof b - 1); close(fd); }
    double up = atof(b);
    outf("up %.1f seconds\n", up);
}

static void cmd_date(void) {
    time_t t = time(NULL);
    struct tm *tm = localtime(&t);
    outf("%04d-%02d-%02d %02d:%02d:%02d\n", tm->tm_year + 1900,
          tm->tm_mon + 1, tm->tm_mday, tm->tm_hour, tm->tm_min, tm->tm_sec);
}

static void cmd_ps(void) {
    DIR *d = opendir("/proc");
    if (!d) { out("ps: no /proc\n"); return; }
    out("  PID CMD\n");
    struct dirent *e;
    while ((e = readdir(d))) {
        if (e->d_name[0] < '0' || e->d_name[0] > '9') continue;
        char path[96], b[256];
        snprintf(path, sizeof path, "/proc/%s/cmdline", e->d_name);
        int fd = open(path, O_RDONLY);
        int n = fd >= 0 ? (int)read(fd, b, sizeof b - 1) : -1;
        if (fd >= 0) close(fd);
        if (n <= 0) continue;
        b[n] = 0;
        for (int i = 0; i < n; i++) if (b[i] == 0) b[i] = ' ';
        outf("%5s %s\n", e->d_name, b);
    }
    closedir(d);
}

static void cmd_help(void) {
    out("  help            this list\n"
        "  uname           kernel name and release\n"
        "  ls [dir]        list a directory (default /)\n"
        "  cat FILE        print a file\n"
        "  free            memory usage\n"
        "  df              root filesystem usage\n"
        "  ps              running processes\n"
        "  uptime          seconds since boot\n"
        "  date            current time\n"
        "  echo TEXT       print TEXT\n"
        "  clear           clear the screen\n"
        "  reboot          restart\n"
        "  poweroff        power off\n"
        "  exit            leave the shell\n");
}

static void cmd_banner(void) {
    out("\n  Lweios - a complete Linux in 1.44 MB\n"
        "  kernel 6.18 / 32-bit / no busybox, no X, no DRM\n"
        "  type 'help' for commands\n\n");
}

int sh_main(int argc, char **argv) {
    (void)argc; (void)argv;
    cmd_banner();
    char line[256];
    for (;;) {
        out("lweios:~# ");
        int n = 0;
        for (;;) {
            char c;
            int r = (int)read(0, &c, 1);
            if (r <= 0) _exit(0);
            if (c == '\r' || c == '\n') { out("\n"); break; }
            if (c == 127 || c == 8) {
                if (n) { n--; out("\b \b"); }
                continue;
            }
            if (c == 3) { out("^C\n"); n = 0; out("lweios:~# "); continue; }
            if (c == 4) { out("exit\n"); _exit(0); }
            if (c >= 32 && c < 127 && n < (int)sizeof line - 1) {
                line[n++] = c;
                (void)!write(1, &c, 1);
            }
        }
        line[n] = 0;
        if (!n) continue;

        char *av[MAXARGS];
        int ac = 0;
        char *p = line;
        while (*p && ac < MAXARGS) {
            while (*p == ' ') p++;
            if (!*p) break;
            av[ac++] = p;
            while (*p && *p != ' ') p++;
            if (*p) *p++ = 0;
        }
        if (!ac) continue;

        if (!strcmp(av[0], "help")) cmd_help();
        else if (!strcmp(av[0], "uname")) cmd_uname();
        else if (!strcmp(av[0], "ls")) cmd_ls(ac > 1 ? av[1] : "/");
        else if (!strcmp(av[0], "cat")) { if (ac > 1) cmd_cat(av[1]); else out("usage: cat FILE\n"); }
        else if (!strcmp(av[0], "free")) cmd_free();
        else if (!strcmp(av[0], "df")) cmd_df();
        else if (!strcmp(av[0], "ps")) cmd_ps();
        else if (!strcmp(av[0], "uptime")) cmd_uptime();
        else if (!strcmp(av[0], "date")) cmd_date();
        else if (!strcmp(av[0], "clear")) out("\033[2J\033[H");
        else if (!strcmp(av[0], "echo")) {
            for (int i = 1; i < ac; i++) { out(av[i]); if (i + 1 < ac) out(" "); }
            out("\n");
        }
        else if (!strcmp(av[0], "reboot")) { out("rebooting\n"); sync(); reboot(RB_AUTOBOOT); }
        else if (!strcmp(av[0], "poweroff")) { out("powering off\n"); sync(); reboot(RB_POWER_OFF); }
        else if (!strcmp(av[0], "exit")) { out("bye\n"); _exit(0); }
        else outf("%s: not found. try 'help'\n", av[0]);
    }
}
