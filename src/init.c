#define _GNU_SOURCE
#include "types.h"
#include "fb.h"
#include "font.h"
#include "icons.h"

/* installer.c - full-screen installer, returns -1 when cancelled */
int installer_run(int kbd);
#include "term.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <fcntl.h>
#include <errno.h>
#include <time.h>
#include <stdarg.h>
#include <poll.h>
#include <sys/mount.h>
#include <sys/stat.h>
#include <sys/ioctl.h>
#include <sys/wait.h>
#include <sys/syscall.h>
#include <sys/utsname.h>
#include <linux/input.h>
#ifdef RECORD_BUILD
#include <sys/socket.h>
#include <net/if.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <net/route.h>
#endif

/* set by the build: -DVARIANT_BRANCH and -DVARIANT_TAGLINE come from
   variants/<branch>.mk, so one binary per branch, one shared source */
#ifndef VARIANT_BRANCH
#define VARIANT_BRANCH "latest"
#endif
/* the lean font atlas has no 24px face - headings fall back to 16px */
#if defined(FONT_LEAN) || defined(FONT_RECORD)
#define HEAD_FONT (&g_font_body)
#else
#define HEAD_FONT (&g_font_head)
#endif
#ifndef VARIANT_TAGLINE
#define VARIANT_TAGLINE "\xe5\x86\x85\xe6\xa0\xb8\xe4\xb8\x8d\xe6\x98\xaf\xe8\x87\xaa\xe5\xb7\xb1\xe5\x86\x99\xe7\x9a\x84"
#endif

/* ------------------------------------------------------------------ */
/* system facts                                                        */
/* ------------------------------------------------------------------ */
typedef struct {
    char kver[96];
    char kbuild[192];
    char arch[64];
    char cpu[128];
    char mem[48];
    char disp[96];
    char uptime[32];
    char fbname[64];
    char net[96];
    int  ncpu;
} SysInfo;

static SysInfo S;

static void dbg(const char *fmt, ...) {
    int fd = open("/dev/kmsg", O_WRONLY);
    if (fd < 0) return;
    char buf[256];
    int n = snprintf(buf, sizeof buf, "lweios: ");
    va_list ap; va_start(ap, fmt);
    n += vsnprintf(buf + n, sizeof buf - n, fmt, ap);
    va_end(ap);
    if (n > (int)sizeof buf - 1) n = sizeof buf - 1;
    (void)!write(fd, buf, n);
    close(fd);
}

static void read_file(const char *path, char *buf, int cap) {
    buf[0] = 0;
    int fd = open(path, O_RDONLY);
    if (fd < 0) return;
    int n = (int)read(fd, buf, cap - 1);
    if (n < 0) n = 0;
    buf[n] = 0;
    close(fd);
}

/* "7.3.4-arch1-1" -> "7.3.4", "6.18.63-minimal" -> "6.18.63" */
static const char *kver_short(void) {
    static char out[32];
    int i = 0;
    while (S.kver[i] && S.kver[i] != '-' && i < (int)sizeof out - 1) {
        out[i] = S.kver[i];
        i++;
    }
    out[i] = 0;
    return out;
}

static void gather_info(void) {
    char buf[8192];
    read_file("/proc/version", buf, sizeof buf);
    char *p = strstr(buf, "Linux version ");
    char *vend = NULL;
    if (p) {
        p += 14;
        char *e = p;
        while (*e && *e != ' ') e++;
        vend = e;
        int n = (int)(e - p);
        if (n > 90) n = 90;
        memcpy(S.kver, p, n); S.kver[n] = 0;
    } else {
        strcpy(S.kver, "unknown");
    }
    /* "#1 " only matches the first build of a tree; a rebuild says "#2" */
    p = vend ? strchr(vend, '#') : NULL;
    if (p) {
        char *e = strchr(p, '\n');
        int n = e ? (int)(e - p) : (int)strlen(p);
        if (n > 186) n = 186;
        memcpy(S.kbuild, p, n); S.kbuild[n] = 0;
    } else {
        strcpy(S.kbuild, "unknown");
    }
    {
        struct utsname u;
        if (uname(&u) == 0) snprintf(S.arch, sizeof S.arch, "%s", u.machine);
        else strcpy(S.arch, "unknown");
    }

    read_file("/proc/cpuinfo", buf, sizeof buf);
    S.ncpu = 1;
    int seen = 0;
    char *line = buf;
    while (line && *line) {
        char *nl = strchr(line, '\n');
        if (!strncmp(line, "processor", 9)) {
            seen++;
            if (seen > 1) S.ncpu++;
        }
        if (!strncmp(line, "model name", 10)) {
            char *c = strchr(line, ':');
            if (c) {
                c++;
                while (*c == ' ') c++;
                int n = nl ? (int)(nl - c) : (int)strlen(c);
                if (n > 120) n = 120;
                memcpy(S.cpu, c, n); S.cpu[n] = 0;
            }
        }
        line = nl ? nl + 1 : NULL;
    }
    if (!S.cpu[0]) strcpy(S.cpu, "x86_64 processor");

    read_file("/proc/meminfo", buf, sizeof buf);
    p = strstr(buf, "MemTotal:");
    long kb = 0;
    if (p) kb = atol(p + 9);
    snprintf(S.mem, sizeof S.mem, "%ld MB", (kb + 1023) / 1024);

    read_file("/proc/uptime", buf, sizeof buf);
    double up = atof(buf);
    snprintf(S.uptime, sizeof S.uptime, "%.2f s", up);

    /* /proc/fb is "0 VESA VGA"; sysfs is not enabled in this branch */
    read_file("/proc/fb", buf, sizeof buf);
    char *nl = strchr(buf, '\n');
    if (nl) *nl = 0;
    char *sp = strchr(buf, ' ');
    if (sp) {
        sp++;
        strncpy(S.fbname, sp, sizeof S.fbname - 1);
    } else {
        strncpy(S.fbname, buf[0] ? buf : "framebuffer", sizeof S.fbname - 1);
    }
    S.fbname[sizeof S.fbname - 1] = 0;
    /* DRM fbdev devices are named "<driver>drmfb"; the suffix is noise */
    char *drm = strstr(S.fbname, "drmfb");
    if (drm && drm != S.fbname) *drm = 0;
    snprintf(S.disp, sizeof S.disp, "%d×%d · %s", g_fb.w, g_fb.h, S.fbname);
    strcpy(S.net, "未启用");
}

/* ------------------------------------------------------------------ */
/* network: load the stock Arch e1000 module and configure the           */
/* user-mode network QEMU hands us                                       */
/* ------------------------------------------------------------------ */
/* The Arch kernels keep ata_piix (the IDE controller our virtual disk hangs
   off) as a module; without it there is no /dev/sda to install onto.  The
   minimal kernel has it built in, so a missing file is not an error. */
static void load_mod(const char *path) {
    int fd = open(path, O_RDONLY);
    if (fd < 0) return;
    (void)syscall(SYS_finit_module, fd, "", 0);
    close(fd);
}

/* Disk + CD-ROM.  The Arch kernels ship all of this as modules: without
   ata_piix there is no /dev/sda to install onto, and without sr_mod/isofs
   the installer cannot read the files off the disc.  Order matters - sr_mod
   needs cdrom.  The minimal kernel builds them in, so missing files are
   not an error. */
static void disk_setup(void) {
    load_mod("/lib/ata_piix.ko");
    load_mod("/lib/cdrom.ko");
    load_mod("/lib/sr_mod.ko");
    load_mod("/lib/isofs.ko");
    usleep(250000);
}

static void net_setup(void) {
#ifdef RECORD_BUILD
    /* no busybox, so no `ip` command to shell out to: configure eth0 with
       the same ioctls ifconfig uses.  QEMU's user-mode network hands out
       10.0.2.15/24, gateway 10.0.2.2, DNS 10.0.2.3. */
    {
        char nd[2048];
        read_file("/proc/net/dev", nd, sizeof nd);
        if (!strstr(nd, "eth0:")) {
            strcpy(S.net, "没有找到 eth0");
            return;
        }
    }
    int s = socket(AF_INET, SOCK_DGRAM, 0);
    if (s < 0) { strcpy(S.net, "socket 失败"); return; }
    struct ifreq ifr;
    struct sockaddr_in *sin;

    memset(&ifr, 0, sizeof ifr);
    strcpy(ifr.ifr_name, "eth0");
    sin = (struct sockaddr_in *)&ifr.ifr_addr;
    sin->sin_family = AF_INET;
    inet_pton(AF_INET, "10.0.2.15", &sin->sin_addr);
    (void)ioctl(s, SIOCSIFADDR, &ifr);

    memset(&ifr, 0, sizeof ifr);
    strcpy(ifr.ifr_name, "eth0");
    sin = (struct sockaddr_in *)&ifr.ifr_netmask;
    sin->sin_family = AF_INET;
    inet_pton(AF_INET, "255.255.255.0", &sin->sin_addr);
    (void)ioctl(s, SIOCSIFNETMASK, &ifr);

    memset(&ifr, 0, sizeof ifr);
    strcpy(ifr.ifr_name, "eth0");
    (void)ioctl(s, SIOCGIFFLAGS, &ifr);
    ifr.ifr_flags |= IFF_UP | IFF_RUNNING;
    (void)ioctl(s, SIOCSIFFLAGS, &ifr);

    struct rtentry rt;
    memset(&rt, 0, sizeof rt);
    sin = (struct sockaddr_in *)&rt.rt_gateway;
    sin->sin_family = AF_INET;
    inet_pton(AF_INET, "10.0.2.2", &sin->sin_addr);
    sin = (struct sockaddr_in *)&rt.rt_dst;
    sin->sin_family = AF_INET;
    sin->sin_addr.s_addr = INADDR_ANY;
    sin = (struct sockaddr_in *)&rt.rt_genmask;
    sin->sin_family = AF_INET;
    sin->sin_addr.s_addr = INADDR_ANY;
    rt.rt_flags = RTF_UP | RTF_GATEWAY;
    rt.rt_dev = (char *)"eth0";
    (void)ioctl(s, SIOCADDRT, &rt);
    close(s);

    mkdir("/etc", 0755);
    int rfd = open("/etc/resolv.conf", O_WRONLY | O_CREAT | O_TRUNC, 0644);
    if (rfd >= 0) {
        (void)!write(rfd, "nameserver 10.0.2.3\n", 20);
        close(rfd);
    }
    snprintf(S.net, sizeof S.net, "eth0 · 10.0.2.15 · 网关 10.0.2.2");
    return;
#endif
    int fd = open("/lib/e1000.ko", O_RDONLY);
    if (fd >= 0) {
        int r = (int)syscall(SYS_finit_module, fd, "", 0);
        close(fd);
        if (r < 0) { snprintf(S.net, sizeof S.net, "模块加载失败 (%d)", r); return; }
        usleep(250000);
    }
    /* no module file means the driver is built into the kernel */
    {
        char nd[2048];
        read_file("/proc/net/dev", nd, sizeof nd);
        if (!strstr(nd, "eth0:")) {
            strcpy(S.net, "没有找到 eth0");
            return;
        }
    }
    (void)!system("/bin/busybox ip link set eth0 up 2>/dev/null");
    (void)!system("/bin/busybox ip addr add 10.0.2.15/24 dev eth0 2>/dev/null");
    (void)!system("/bin/busybox ip route add default via 10.0.2.2 2>/dev/null");
    (void)!system("mkdir -p /etc && echo nameserver 10.0.2.3 > /etc/resolv.conf");
    snprintf(S.net, sizeof S.net, "eth0 · 10.0.2.15 · 网关 10.0.2.2");
}

/* ------------------------------------------------------------------ */
/* palette                                                             */
/* ------------------------------------------------------------------ */
#define C_BG        rgb(10, 13, 24)
#define C_BG2       rgb(21, 27, 45)
#define C_CARD      rgb(16, 21, 36)
#define C_CARD_TOP  rgb(23, 29, 48)
#define C_LINE      rgb(42, 52, 78)
#define C_TEXT      rgb(228, 234, 248)
#define C_DIM       rgb(124, 138, 168)
#define C_ACCENT    rgb(96, 156, 236)
#define C_GREEN     rgb(86, 196, 154)

static void draw_dots(int x, int y) {
    fill_round(x, y, 11, 11, 6, rgb(235, 96, 92));
    fill_round(x + 18, y, 11, 11, 6, rgb(232, 178, 74));
    fill_round(x + 36, y, 11, 11, 6, rgb(96, 190, 108));
}

static void draw_splash(void) {
    fb_clear(C_BG);
    vgrad(0, 0, g_fb.w, g_fb.h, C_BG, C_BG2);

    draw_dots(96, 64);

    time_t now = time(NULL);
    struct tm *tm = localtime(&now);
    char tb[16];
    strftime(tb, sizeof tb, "%H:%M", tm);
    int tw = text_width(tb, &g_font_body);
    draw_text(g_fb.w - 34 - tw, 62, tb, C_DIM, &g_font_body);

    /* branch badge: latest blue, stable green, minimal amber */
    u32 bc = !strcmp(VARIANT_BRANCH, "stable")  ? rgb(86, 196, 154)
           : !strcmp(VARIANT_BRANCH, "minimal") ? rgb(212, 168, 96)
           : rgb(96, 156, 236);
    int bw = text_width(VARIANT_BRANCH, &g_font_small) + 22;
    int bx = g_fb.w - 34 - tw - 16 - bw;
    fill_round(bx, 61, bw, 21, 10, rgb(24, 31, 50));
    stroke_round(bx, 61, bw, 21, 10, bc, 110);
    fill_circle(bx + 11, 71, 3, bc);
    draw_text(bx + 19, 64, VARIANT_BRANCH, bc, &g_font_small);

    draw_text(94, 96, "Lweios", C_TEXT, &g_font_brand);
    draw_text(100, 186, "名义上是 weios，心里是 Linux", C_ACCENT, &g_font_body);
    draw_text(100, 212, VARIANT_TAGLINE, C_DIM, &g_font_body);

    int x = 96, y = 250, w = 832, h = 348;
    fill_round(x, y, w, h, 16, C_CARD);
    fill_round(x, y, w, 46, 16, C_CARD_TOP);
    fill_rect(x, y + 30, w, 16, C_CARD_TOP);
    stroke_round(x, y, w, h, 16, C_LINE, 255);
    draw_text(x + 24, y + 8, "系统信息", C_TEXT, HEAD_FONT);
    draw_text(x + w - 118, y + 22, "PID 1", C_DIM, &g_font_small);

    const char *keys[7] = { "内核", "编译", "架构", "内存", "显示", "网络", "启动" };
    char vals[7][192];
    snprintf(vals[0], sizeof vals[0], "%s", S.kver);
    snprintf(vals[1], sizeof vals[1], "%s", S.kbuild);
    snprintf(vals[2], sizeof vals[2], "%s · %d 核", S.arch, S.ncpu);
    snprintf(vals[3], sizeof vals[3], "%s", S.mem);
    snprintf(vals[4], sizeof vals[4], "%s", S.disp);
    snprintf(vals[5], sizeof vals[5], "%s", S.net);
    snprintf(vals[6], sizeof vals[6], "%s（内核启动）", S.uptime);

    int ry = y + 74;
    for (int i = 0; i < 7; i++) {
        draw_text(x + 40, ry, keys[i], C_DIM, &g_font_body);
        draw_text(x + 132, ry, vals[i], i == 0 ? C_GREEN : C_TEXT, &g_font_body);
        if (i < 6) fill_rect(x + 40, ry + 30, w - 80, 1, rgb(28, 35, 55));
        ry += 36;
    }

    /* dock */
    int dw = 356, dh = 62, dx = (g_fb.w - dw) / 2, dy = g_fb.h - 108;
    fill_round(dx, dy, dw, dh, 20, rgb(17, 22, 37));
    stroke_round(dx, dy, dw, dh, 20, rgb(38, 47, 70), 255);
    u32 cols[5] = { rgb(58, 120, 220), rgb(58, 180, 140), rgb(140, 110, 220),
                    rgb(220, 150, 70), rgb(90, 100, 125) };
    static const int dock_glyph[5] = { ICON_GLOBE, ICON_TERM, ICON_FOLDER,
                                       ICON_WIFI, ICON_GEAR };
    for (int i = 0; i < 5; i++) {
        int ix = dx + 22 + i * 64;
        fill_round_alpha(ix + 1, dy + 13, 40, 40, 12, rgb(0, 0, 0), 90);
        fill_round(ix, dy + 11, 40, 40, 12, cols[i]);
        fill_round_alpha(ix, dy + 11, 40, 40, 12, rgb(255, 255, 255), 16);
        icon_draw_center(dock_glyph[i], 28, ix + 20, dy + 31, rgb(255, 255, 255), 255);
    }

    const char *hint =
#ifdef RECORD_BUILD
        "按任意键进入终端 · 整个系统只有 1.4 MB";
#else
        "按 I 安装到硬盘 · 按其他键进入终端";
#endif
    int hw = text_width(hint, &g_font_body);
    draw_text((g_fb.w - hw) / 2, g_fb.h - 28, hint, C_DIM, &g_font_body);
    fb_flush();
}

/* ------------------------------------------------------------------ */
/* terminal view                                                       */
/* ------------------------------------------------------------------ */
#define TERM_X 24
#define TERM_Y 66
#define CELL_W 8
#define CELL_H 17

static void draw_term_frame(Term *t) {
    fb_clear(rgb(8, 10, 18));
    fill_rect(0, 0, g_fb.w, 48, rgb(19, 24, 39));
    fill_rect(0, 47, g_fb.w, 1, rgb(36, 45, 68));
    draw_dots(20, 19);
    draw_text(90, 13, "Lweios 终端 — /bin/sh", C_TEXT, &g_font_body);
    char kbuf[128];
    snprintf(kbuf, sizeof kbuf, "Linux %s · %s", kver_short(), S.arch);
    const char *kstr = kbuf;
    int kw = text_width(kstr, &g_font_small);
    draw_text(g_fb.w - kw - 24, 18, kstr, C_DIM, &g_font_small);
    fill_rect(0, 48, g_fb.w, g_fb.h - 48, rgb(8, 10, 18));
    fill_rect(TERM_X - 6, TERM_Y - 6, t->cols * CELL_W + 12,
              t->rows * CELL_H + 12, rgb(12, 15, 26));
    term_draw(t, TERM_X, TERM_Y, CELL_W, CELL_H, 1);
}

/* ------------------------------------------------------------------ */
/* keyboard                                                            */
/* ------------------------------------------------------------------ */
static int find_keyboard(void) {
    char path[64], name[256];
    for (int i = 0; i < 12; i++) {
        snprintf(path, sizeof path, "/dev/input/event%d", i);
        int fd = open(path, O_RDONLY | O_NONBLOCK);
        if (fd < 0) continue;
        name[0] = 0;
        if (ioctl(fd, EVIOCGNAME(sizeof name - 1), name) >= 0 &&
            (strstr(name, "eyboard") || strstr(name, "kbd")))
            return fd;
        close(fd);
    }
    return -1;
}

static void handle_keys(int fd, Term *t, int *shift, int *ctrl, int *any, int active) {
    struct input_event ev;
    while (read(fd, &ev, sizeof ev) == (ssize_t)sizeof ev) {
        if (ev.type != EV_KEY) continue;
        if (ev.code == KEY_LEFTSHIFT || ev.code == KEY_RIGHTSHIFT) {
            *shift = ev.value != 0;
        } else if (ev.code == KEY_LEFTCTRL || ev.code == KEY_RIGHTCTRL) {
            *ctrl = ev.value != 0;
        } else if (ev.value == 1) {
            *any = 1;
            if (active) term_key(t, ev.code, *shift, *ctrl);
        }
    }
}

/* ------------------------------------------------------------------ */
int main(void) {
    setenv("TZ", "CST-8", 1);
    tzset();
    sethostname("lweios", 6);
    mkdir("/proc", 0555);
    mkdir("/sys", 0555);
    mkdir("/dev", 0755);
    mount("proc", "/proc", "proc", 0, NULL);
    mount("sysfs", "/sys", "sysfs", 0, NULL);
    mount("devtmpfs", "/dev", "devtmpfs", 0, NULL);
    mkdir("/dev/pts", 0755);
    int mpts = mount("devpts", "/dev/pts", "devpts", 0, "newinstance,ptmxmode=0666,mode=0620");
    {
        struct stat st1, st2;
        int r1 = stat("/dev/ptmx", &st1);
        int r2 = stat("/dev/pts", &st2);
        dbg("devpts mount=%d errno=%d ptmx=%d pts=%d\n", mpts, errno, r1, r2);
    }

    dbg("init start, mounting done\n");
    if (fb_init(NULL) < 0) {
        dbg("fb_init failed, falling back to console shell\n");
        /* no framebuffer: fall back to a plain console shell */
        execl("/bin/busybox", "busybox", "sh", "-i", NULL);
        _exit(1);
    }
    dbg("fb ok %dx%d pitch=%d bpp=%d\n", g_fb.w, g_fb.h, g_fb.pitch, g_fb.bpp);
    gather_info();
    net_setup();
    disk_setup();
    dbg("info: %s / %s\n", S.kver, S.disp);
    draw_splash();
    dbg("splash drawn\n");

    int kbd = find_keyboard();
    dbg("keyboard fd=%d\n", kbd);
    int shift = 0, ctrl = 0;
    int splash = 1;
    u64 blink = 0;

    Term term;
    term_init(&term, (g_fb.w - TERM_X * 2) / CELL_W, (g_fb.h - TERM_Y - 24) / CELL_H);

    for (;;) {
        struct pollfd pfd[2];
        int nfd = 0;
        if (kbd >= 0) { pfd[nfd].fd = kbd; pfd[nfd].events = POLLIN; nfd++; }
        if (!splash && term.master >= 0) {
            pfd[nfd].fd = term.master; pfd[nfd].events = POLLIN; nfd++;
        }
        int pr = poll(pfd, nfd, 60);

        int any = 0;
        if (pr > 0 && kbd >= 0 && (pfd[0].revents & POLLIN)) {
            if (splash) {
                /* peek at the actual key: I opens the installer, everything
                   else drops into the shell */
                struct input_event ev;
                int key = -1;
                while (read(kbd, &ev, sizeof ev) == (ssize_t)sizeof ev) {
                    if (ev.type == EV_KEY && ev.value == 1) { key = ev.code; break; }
                }
                if (key == KEY_I) {
#ifndef RECORD_BUILD
                    installer_run(kbd);
                    draw_splash();
                    fb_flush();
                    continue;
#endif
                }
                splash = 0;
                /* the shell prints its own banner; leave it there - pushing a
                   form feed through the pty only got it echoed back as ^L */
                term_start_shell(&term);
                usleep(220000);
                term_pump(&term);
                draw_term_frame(&term);
                fb_flush();
                continue;
            }
            handle_keys(kbd, &term, &shift, &ctrl, &any, 1);
        }
        if (!splash && term.master >= 0) {
            int got = term_pump(&term);
            u64 now = (u64)time(NULL);
            if (got > 0) {
                draw_term_frame(&term);
                fb_flush();
            } else if (now != blink) {
                blink = now;
                /* repaint the text area to blink the cursor */
                fill_rect(TERM_X - 6, TERM_Y - 6, term.cols * CELL_W + 12,
                          term.rows * CELL_H + 12, rgb(12, 15, 26));
                term_draw(&term, TERM_X, TERM_Y, CELL_W, CELL_H, (now % 2) == 0);
                fb_flush();
            }
        }
    }
}
