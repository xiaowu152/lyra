/* SPDX-License-Identifier: MIT */
#define _GNU_SOURCE
#include "types.h"
#include "fb.h"
#include "font.h"
#include "icons.h"
#include "appgrid.h"
#include "boot.h"
#include "mouse.h"
#include "xorgconf.h"

/* installer.c - full-screen installer, returns -1 when cancelled */
int installer_run(int kbd);
/* store.c - component catalogue, returns 0 when the user leaves */
int store_run(int kbd);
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
#include <dirent.h>
#include <sys/mount.h>
#include <sys/stat.h>
#include <sys/ioctl.h>
#include <sys/wait.h>
#include <sys/syscall.h>
#include <linux/input.h>
#include <linux/kd.h>
#include <linux/vt.h>

/* set by the build: -DVARIANT_BRANCH comes from variants/<branch>.mk,
   so one binary per branch, one shared source */
#ifndef VARIANT_BRANCH
#define VARIANT_BRANCH "latest"
#endif
/* the lean font atlas has no 24px face - headings fall back to 16px */
#ifdef FONT_LEAN
#define HEAD_FONT (&g_font_body)
#else
#define HEAD_FONT (&g_font_head)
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

/* Two sinks: /dev/kmsg for dmesg, /dev/ttyS0 for whoever is watching the
   serial line.  The second one matters because the boot is quiet (loglevel=3),
   so printk would swallow everything we say. */
static void dbg(const char *fmt, ...) {
    static int ser = -2;
    char buf[288];
    double up = 0;
    int fd = open("/proc/uptime", O_RDONLY);
    if (fd >= 0) {
        char t[48];
        int r = (int)read(fd, t, sizeof t - 1);
        close(fd);
        if (r > 0) { t[r] = 0; up = atof(t); }
    }
    int n = snprintf(buf, sizeof buf, "lyra[%6.2f]: ", up);
    va_list ap; va_start(ap, fmt);
    n += vsnprintf(buf + n, sizeof buf - n, fmt, ap);
    va_end(ap);
    if (n > (int)sizeof buf - 1) n = sizeof buf - 1;

    fd = open("/dev/kmsg", O_WRONLY);
    if (fd >= 0) { (void)!write(fd, buf, n); close(fd); }
    if (ser == -2) ser = open("/dev/ttyS0", O_WRONLY | O_NOCTTY);
    if (ser >= 0) (void)!write(ser, buf, n);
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
    strcpy(S.arch, "x86_64");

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

    read_file("/sys/class/graphics/fb0/name", buf, sizeof buf);
    char *nl = strchr(buf, '\n');
    if (nl) *nl = 0;
    strncpy(S.fbname, buf[0] ? buf : "framebuffer", sizeof S.fbname - 1);
    S.fbname[sizeof S.fbname - 1] = 0;
    /* DRM fbdev devices are named "<driver>drmfb"; the suffix is noise */
    char *drm = strstr(S.fbname, "drmfb");
    if (drm && drm != S.fbname) *drm = 0;
    snprintf(S.disp, sizeof S.disp, "%d×%d · %s", g_fb.w, g_fb.h, S.fbname);
    strcpy(S.net, "未启用");
}

/* ------------------------------------------------------------------ */
/* drivers: there is no udev here, so ask every bus what it carries     */
/* ------------------------------------------------------------------ */
/* The image ships a broad module set in /lib/modules/<release>/ with
   modules.dep and modules.alias written by busybox depmod at build time.
   Every device the kernel already enumerated has a modalias file; hand it
   to busybox modprobe, which matches the alias and loads the module and
   its dependencies.  A module only loads when hardware for it is present,
   so a QEMU guest does not pay for amdgpu.  Modules with no device to
   announce them (vfat, xfs, ...) are pulled in by the kernel's own
   /sbin/modprobe call at mount time. */
static int try_modprobe(const char *what) {
    pid_t p = fork();
    if (p < 0) return -1;
    if (p == 0) {
        int dn = open("/dev/null", O_RDWR);
        if (dn >= 0) { dup2(dn, 0); dup2(dn, 1); dup2(dn, 2); }
        char *av[] = { "modprobe", "-q", (char *)what, NULL };
        execv("/sbin/modprobe", av);
        _exit(127);
    }
    int st = 0;
    while (waitpid(p, &st, 0) < 0 && errno == EINTR) {}
    return st;
}

/* Loaded whether or not a device is in sysfs right now: a USB stick that
   enumerates a second later has to find usb-storage already attached. */
static const char *const BASE_MODS[] = {
    "nvme", "ata_piix", "ata_generic", "usb-storage", "uas",
    "sr_mod", "cdrom", "isofs", NULL
};

static void mods_probe(void) {
    static char seen[96][160];
    int nseen = 0, n = 0;
    if (access("/sbin/modprobe", X_OK) != 0) return;
    for (int i = 0; BASE_MODS[i]; i++) try_modprobe(BASE_MODS[i]);
    DIR *bus = opendir("/sys/bus");
    if (!bus) return;
    struct dirent *b;
    while ((b = readdir(bus))) {
        if (b->d_name[0] == '.') continue;
        char dir[320];
        snprintf(dir, sizeof dir, "/sys/bus/%s/devices", b->d_name);
        DIR *d = opendir(dir);
        if (!d) continue;
        struct dirent *e;
        while ((e = readdir(d))) {
            if (e->d_name[0] == '.') continue;
            char path[512], alias[160];
            snprintf(path, sizeof path, "%s/%s/modalias", dir, e->d_name);
            read_file(path, alias, sizeof alias);
            char *nl = strchr(alias, '\n');
            if (nl) *nl = 0;
            if (!alias[0] || strlen(alias) >= sizeof seen[0]) continue;
            /* Leave PCI display devices to simpledrm/efifb.  A DRM driver
               that binds takes the firmware framebuffer away; if its probe
               then fails (vmwgfx on QEMU's SVGA2, amdgpu without firmware)
               the machine has no /dev/fb0 and the desktop cannot start.
               The modesetting X driver works on simpledrm too; virtio-gpu
               announces itself on the virtio bus and still loads. */
            if (strstr(alias, "bc03sc")) continue;
            int dup = 0;
            for (int i = 0; i < nseen; i++)
                if (!strcmp(seen[i], alias)) { dup = 1; break; }
            if (dup) continue;
            if (nseen < (int)(sizeof seen / sizeof seen[0]))
                strcpy(seen[nseen++], alias);
            try_modprobe(alias);
            n++;
        }
        closedir(d);
    }
    closedir(bus);
    dbg("mods: %d device aliases probed\n", n);
}

/* Disk and CD-ROM: wait for the nodes instead of sleeping a number that
   is wrong on both a fast and a slow machine. */
static void disk_setup(void) {
    for (int i = 0; i < 25; i++) {
        if (access("/dev/sr0", F_OK) == 0 && access("/dev/sda", F_OK) == 0) break;
        usleep(80000);
    }
    usleep(150000);
}

/* ------------------------------------------------------------------ */
/* installed systems: the initramfs is only the bootstrap              */
/* ------------------------------------------------------------------ */
/* An installed Lyra keeps its real root on the ext2 data partition.
   GRUB passes lyra.root=auto; this stage loads the modules that can see
   the disk, finds the partition carrying /etc/lyra/root, and hands PID 1
   over to the copy of this same binary that lives there.  The live disc
   never carries that parameter, so it never looks at a disk and can
   never wander into somebody's installed system by accident. */

static int cmdline_flag(const char *s) {
    char b[2048];
    read_file("/proc/cmdline", b, sizeof b);
    return strstr(b, s) != NULL;
}

static int mount_root(const char *dev) {
    if (mount(dev, "/sysroot", "ext4", MS_RDONLY, "") != 0) return 0;
    int ok = access("/sysroot/etc/lyra/root", F_OK) == 0 &&
             access("/sysroot/init", X_OK) == 0;
    umount("/sysroot");
    if (!ok) return 0;
    return mount(dev, "/sysroot", "ext4", 0, "") == 0;
}

static int find_root(char *out, size_t n) {
    static const char *const cand[] = {
        "/dev/sda1", "/dev/sda2", "/dev/sda3", "/dev/sda4",
        "/dev/sdb1", "/dev/sdb2", "/dev/sdb3", "/dev/sdb4",
        "/dev/sdc1", "/dev/sdc2",
        "/dev/vda1", "/dev/vda2", "/dev/vda3", "/dev/vda4",
        "/dev/vdb1", "/dev/vdb2",
        "/dev/nvme0n1p1", "/dev/nvme0n1p2", "/dev/nvme0n1p3",
        "/dev/nvme1n1p1", "/dev/nvme1n1p2",
        NULL
    };
    for (int i = 0; cand[i]; i++) {
        if (access(cand[i], F_OK) != 0) continue;
        if (mount_root(cand[i])) { snprintf(out, n, "%s", cand[i]); return 1; }
    }
    return 0;
}

static void boot_from_disk(void) {
    mkdir("/sysroot", 0755);
    /* mods_probe() has already run: the disk controller is live */
    for (int i = 0; i < 30; i++) {
        if (access("/dev/sda", F_OK) == 0 || access("/dev/vda", F_OK) == 0 ||
            access("/dev/nvme0n1", F_OK) == 0) break;
        usleep(80000);
    }
    char root[32];
    if (!find_root(root, sizeof root)) {
        dbg("lyra.root: no installed system found\n");
        return;
    }
    dbg("lyra.root: %s\n", root);

    /* switch_root frees the initramfs, so the kernel interfaces have to
       move into the new root first; the disk init finds them mounted and
       its own mount() calls just return EBUSY, which it ignores */
    (void)!system("mount --move /proc /sysroot/proc 2>/dev/null; "
                  "mount --move /sys /sysroot/sys 2>/dev/null; "
                  "mount --move /dev /sysroot/dev 2>/dev/null");
    char *av[] = { "busybox", "switch_root", "/sysroot", "/init",
                   "--rooted", NULL };
    execv("/bin/busybox", av);
    /* only reached when switch_root itself refused */
    dbg("switch_root failed: %d\n", errno);
}

static void write_text(const char *path, const char *body, int mode) {
    int fd = open(path, O_WRONLY | O_CREAT | O_TRUNC, mode);
    if (fd < 0) return;
    (void)!write(fd, body, strlen(body));
    close(fd);
}

/* The DHCP client is busybox's udhcpc with a ten-line script: the tool
   already exists in the initramfs, and what it lacks is exactly the script
   that turns a lease into an address. */
static void net_configure(const char *ifname) {
    static const char SCRIPT[] =
        "#!/bin/sh\n"
        "case \"$1\" in\n"
        "deconfig) ip link set \"$interface\" up ;;\n"
        "bound|renew)\n"
        "  ip addr flush dev \"$interface\"\n"
        "  ip addr add \"$ip/${mask:-24}\" dev \"$interface\"\n"
        "  if [ -n \"$router\" ]; then\n"
        "    ip route del default 2>/dev/null\n"
        "    ip route add default via \"$router\" dev \"$interface\"\n"
        "  fi\n"
        "  : > /etc/resolv.conf\n"
        "  for d in $dns; do echo \"nameserver $d\" >> /etc/resolv.conf; done\n"
        "  echo \"$ip ${mask:-24} ${router:-} ${dns:-}\" > /tmp/dhcp.lease\n"
        "  ;;\n"
        "esac\n";
    write_text("/tmp/udhcpc.script", SCRIPT, 0755);

    char cmd[256];
    snprintf(cmd, sizeof cmd,
             "/bin/busybox ip link set %s up 2>/dev/null; "
             "/bin/busybox udhcpc -i %s -n -q -t 3 -T 1 -s /tmp/udhcpc.script "
             ">/dev/null 2>&1", ifname, ifname);
    (void)!system(cmd);

    char lease[160] = "";
    read_file("/tmp/dhcp.lease", lease, sizeof lease);
    char ip[48] = "", mask[24] = "", router[48] = "", dns[80] = "";
    if (lease[0]) sscanf(lease, "%47s %23s %47s %79s", ip, mask, router, dns);
    if (ip[0]) {
        snprintf(S.net, sizeof S.net, "%s · %s/%s · DHCP", ifname, ip, mask);
        dbg("dhcp %s %s router %s dns %s\n", ifname, ip, router, dns);
        return;
    }

    /* No answer.  The QEMU user network always lives at 10.0.2.0/24, so the
       old fixed address still gets a live session there; on a real network
       it simply does not route, which is honest. */
    (void)!system("/bin/busybox ip addr add 10.0.2.15/24 dev eth0 2>/dev/null; "
                  "/bin/busybox ip route add default via 10.0.2.2 2>/dev/null");
    snprintf(S.net, sizeof S.net, "%s · 10.0.2.15/24 · 静态（DHCP 无应答）", ifname);
}

static void net_setup(void) {
    usleep(200000);

    char ifname[24] = "";
    DIR *d = opendir("/sys/class/net");
    if (d) {
        struct dirent *e;
        while ((e = readdir(d))) {
            if (e->d_name[0] == '.' || !strcmp(e->d_name, "lo")) continue;
            snprintf(ifname, sizeof ifname, "%.*s", (int)sizeof ifname - 1, e->d_name);
            break;
        }
        closedir(d);
    }
    if (!ifname[0]) { strcpy(S.net, "没有找到网卡"); return; }
    net_configure(ifname);
}

/* USB input: usbcore, HID and xHCI are built into the Arch kernels; a
   PS/2 touchpad still needs psmouse.  mods_probe() already matched the
   serio modalias, this is only the settle delay for the input nodes. */
static void input_setup(void) {
    usleep(180000);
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

/* the dock is 420 wide, six 40px icons; only the first one does anything
   on the framebuffer desktop - the rest are the same set the wm shows */
static int splash_dock_hit(int x, int y) {
    int dw = 420, dx = (g_fb.w - dw) / 2, dy = g_fb.h - 108;
    if (y < dy + 11 || y > dy + 51) return -1;
    for (int i = 0; i < 6; i++) {
        int ix = dx + 22 + i * 64;
        if (x >= ix && x < ix + 40) return i;
    }
    return -1;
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

    draw_text(94, 96, "Lyra", C_TEXT, &g_font_brand);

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
    int dw = 420, dh = 62, dx = (g_fb.w - dw) / 2, dy = g_fb.h - 108;
    fill_round(dx, dy, dw, dh, 20, rgb(17, 22, 37));
    stroke_round(dx, dy, dw, dh, 20, rgb(38, 47, 70), 255);
    u32 cols[6] = { rgb(74, 85, 104), rgb(58, 120, 220), rgb(58, 180, 140),
                    rgb(140, 110, 220), rgb(220, 150, 70), rgb(90, 100, 125) };
    static const int dock_glyph[6] = { -1, ICON_GLOBE, ICON_TERM, ICON_FOLDER,
                                       ICON_WIFI, ICON_GEAR };
    for (int i = 0; i < 6; i++) {
        int ix = dx + 22 + i * 64;
        fill_round_alpha(ix + 1, dy + 13, 40, 40, 12, rgb(0, 0, 0), 90);
        fill_round(ix, dy + 11, 40, 40, 12, cols[i]);
        fill_round_alpha(ix, dy + 11, 40, 40, 12, rgb(255, 255, 255), 16);
        if (dock_glyph[i] < 0) {
            for (int a = 0; a < 2; a++)
                for (int b = 0; b < 2; b++)
                    fill_round(ix + 9 + a * 15, dy + 20 + b * 15, 12, 12, 3,
                               rgb(255, 255, 255));
        } else {
            icon_draw_center(dock_glyph[i], 28, ix + 20, dy + 31,
                             rgb(255, 255, 255), 255);
        }
    }

    const char *hint = "I 安装 · P 组件 · X 图形会话 · 其他键进入终端";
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
    draw_text(90, 13, "Lyra 终端 — /bin/sh", C_TEXT, &g_font_body);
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

/* ------------------------------------------------------------------ */
/* the X session                                                       */
/* ------------------------------------------------------------------ */
/* X is a layer, not a foundation.  Everything below still works without
   it, and that is what is left when the server is not on the disc or
   refuses to start.  F1 in the window manager ends the session and drops
   back to the framebuffer desktop. */
static pid_t spawn_console(const char *path, char *const argv[], const char *errlog) {
    pid_t p = fork();
    if (p == 0) {
        setsid();
        /* Xorg wants a tty; give it the one init has been drawing on */
        int fd = open("/dev/tty0", O_RDWR);
        if (fd >= 0) { dup2(fd, 0); dup2(fd, 1); dup2(fd, 2); }
        /* init has never needed DISPLAY; everything X does */
        setenv("DISPLAY", ":0", 1);
        if (errlog) {
            int ef = open(errlog, O_WRONLY | O_CREAT | O_TRUNC, 0644);
            if (ef >= 0) { dup2(ef, 2); if (ef > 2) close(ef); }
        }
        execv(path, argv);
        _exit(127);
    }
    return p;
}

static int x_session(void) {
    if (access("/usr/lib/xorg/Xorg", X_OK) != 0) return 0;
    if (access("/usr/bin/lyra-wm", X_OK) != 0) return 0;

    /* the server wants a socket directory, a place for compiled keymaps
       and a run directory; nothing in this initramfs has ever created one */
    mkdir("/tmp", 0777);
    mkdir("/tmp/.X11-unix", 0777);
    mkdir("/run", 0755);
    mkdir("/var", 0755);
    mkdir("/var/lib", 0755);
    mkdir("/var/lib/xkb", 0755);

    /* X has no udev here, so it cannot find its own keyboard.  Ask the
       devices which nodes are which and hand the server a config that
       names them.  No input devices means no way out of the session, so
       leave the framebuffer desktop in charge instead. */
    int ndev = xorg_write_conf("/tmp/xorg.conf");
    dbg("x11: %d input devices\n", ndev);
    if (ndev == 0) return 0;

    /* The screen belongs to X from here on, so the console stops claiming
       it: back to text mode, and graphics mode again when we return. */
    int tty = open("/dev/tty0", O_RDWR);
    if (tty >= 0) ioctl(tty, KDSETMODE, KD_TEXT);

    char *xargv[] = { "Xorg", ":0", "-nolisten", "tcp", "-keeptty",
                      "-config", "/tmp/xorg.conf",
                      "-logfile", "/tmp/X.log", NULL };
    pid_t x = spawn_console("/usr/lib/xorg/Xorg", xargv, NULL);
    if (x < 0) return 0;

    /* wait for the socket rather than for a number of seconds: a fast
       machine should not stare at a still frame for four of them */
    int up = 0;
    for (int i = 0; i < 400; i++) {          /* 20 s: a cold server is slow */
        if (access("/tmp/.X11-unix/X0", F_OK) == 0) { up = 1; break; }
        int st;
        if (waitpid(x, &st, WNOHANG) == x) {
            dbg("Xorg exited before the socket: %d\n", st);
            (void)!system("tail -n 24 /tmp/X.log > /dev/console 2>&1");
            return 0;
        }
        usleep(50000);
    }
    if (!up) {
        kill(x, SIGTERM);
        waitpid(x, NULL, 0);
        dbg("X did not come up\n");
        (void)!system("tail -n 24 /tmp/X.log > /dev/console 2>&1");
        return 0;
    }
    dbg("X is up\n");

    /* X picks a VT of its own, and it is not the one the console is on.
       Follow it there, or the screen keeps showing our desktop while the
       server draws into a VT nobody is looking at. */
    int vtno = 2;
    FILE *lg = fopen("/tmp/X.log", "r");
    if (lg) {
        char line[256];
        while (fgets(line, sizeof line, lg))
            if (sscanf(line, "(%*[^)]) using VT number %d", &vtno) == 1) break;
        fclose(lg);
    }
    if (tty >= 0 && vtno > 1) {
        ioctl(tty, VT_ACTIVATE, vtno);
        ioctl(tty, VT_WAITACTIVE, vtno);
    }
    dbg("X on VT %d\n", vtno);

    char *wargv[] = { "lyra-wm", NULL };
    pid_t w = spawn_console("/usr/bin/lyra-wm", wargv, "/tmp/wm.log");
    if (w < 0) {
        kill(x, SIGTERM);
        waitpid(x, NULL, 0);
        return 0;
    }

    int st;
    waitpid(w, &st, 0);
    kill(x, SIGTERM);
    waitpid(x, &st, 0);
    dbg("X session over (wm status %d)\n", st);
    int want_install = access("/tmp/wm.install", F_OK) == 0;
    if (want_install) unlink("/tmp/wm.install");

    /* the screen was X's for a while; take the framebuffer back */
    if (tty >= 0) {
        ioctl(tty, VT_ACTIVATE, 1);
        ioctl(tty, VT_WAITACTIVE, 1);
        ioctl(tty, KDSETMODE, KD_GRAPHICS);
        close(tty);
    }
    return want_install ? 2 : 1;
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
int main(int argc, char **argv) {
    int rooted = argc > 1 && !strcmp(argv[1], "--rooted");
    setenv("TZ", "CST-8", 1);
    tzset();
    (void)!sethostname("lyra", 4);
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
    mods_probe();
    /* lyra.root=auto only exists on an installed disk.  Hand the machine
       to the root that lives there before drawing anything: the second
       stage is this same binary, running from / on the data partition. */
    if (!rooted && cmdline_flag("lyra.root="))
        boot_from_disk();
    if (rooted)
        (void)!system("/bin/busybox rm -rf /tmp/* 2>/dev/null");
    if (fb_init(NULL) < 0) {
        dbg("fb_init failed, falling back to console shell\n");
        /* no framebuffer: fall back to a plain console shell */
        execl("/bin/busybox", "busybox", "sh", "-l", "-i", NULL);
        _exit(1);
    }
    dbg("fb ok %dx%d pitch=%d bpp=%d\n", g_fb.w, g_fb.h, g_fb.pitch, g_fb.bpp);
    /* Take the console out of text mode.  Without this, fbcon keeps painting
       whatever printk emits - one stray glyph in a corner is enough to make
       the whole screen look broken. */
    {
        int tty = open("/dev/tty0", O_RDWR);
        if (tty >= 0 && ioctl(tty, KDSETMODE, KD_GRAPHICS) < 0)
            dbg("KDSETMODE failed: %d\n", errno);
    }
    /* the logo goes up before the probes: a black screen while the kernel
       looks for a disk reads as a hang, and this one takes ~600 ms */
    boot_logo();
    gather_info();
    net_setup();
    disk_setup();
    /* keep the disc mounted: the component repository lives on it, so a live
       session can install packages with no network at all */
    mkdir("/media", 0755);
    if (mount("/dev/sr0", "/media", "iso9660", MS_RDONLY, "") != 0)
        (void)mount("/dev/sr0", "/media", "iso9660", MS_RDONLY, "block=2048");
    /* seed the catalogue from the disc so the page opens without waiting on
       a network timeout; lyrapkg will refresh it from the network on demand */
    (void)!system("mkdir -p /var/lib/lyrapkg && "
                  "{ cp /media/repo/index /var/lib/lyrapkg/index 2>/dev/null || "
                  "  cp /repo/index /var/lib/lyrapkg/index 2>/dev/null; }");
    dbg("info: %s / %s\n", S.kver, S.disp);

    input_setup();
    int kbd = find_keyboard();
    dbg("keyboard fd=%d\n", kbd);

    /* Its probe takes a few hundred milliseconds after finit_module
       returns, so ask, wait, ask again instead of sleeping a number that
       will be wrong on slow boots. */
    int mouse = -1;
    for (int i = 0; i < 12 && mouse < 0; i++) {
        mouse = mouse_open();
        if (mouse < 0) usleep(80000);
    }
    dbg("mouse fd=%d\n", mouse);
    {
        FILE *f = fopen("/proc/bus/input/devices", "r");
        if (f) {
            char line[256];
            while (fgets(line, sizeof line, f))
                if (!strncmp(line, "N: Name=", 8)) dbg("input %s", line + 3);
            fclose(f);
        }
    }

    /* logo, the shrink to the left, the login page; returns on Enter */
    /* Live means two things at once: no password has been set, and the
       boot did not come through lyra.root.  An installed system always has
       the shadow file, so this cannot accidentally skip its login. */
    int live = !rooted && access("/etc/lyra/shadow", F_OK) != 0;
    BootInfo bi = { VARIANT_BRANCH, kver_short(), live };
    dbg("logo is up, handing over to the login page\n");
    boot_intro(kbd, mouse, &bi);
    dbg("login done\n");

    draw_splash();
    fb_flush();
    /* a headless-but-pointing machine (no keyboard, so boot_intro returned
       before the login page) still gets a pointer on the desktop */
    if (mouse >= 0 && fb_cursor_x() < 0) fb_cursor_warp(g_fb.w / 2, g_fb.h / 2);
    dbg("splash drawn\n");
    boot_reveal();
    dbg("desktop revealed\n");

    /* the graphical desktop, if this disc carries one; whatever happens,
       the framebuffer desktop below is still there afterwards */
    int xr = x_session();
    if (xr) {
        /* The key that ended the session is still sitting in the input
           queue; without this drain the desktop immediately reads it as
           "open a shell" and the user lands in a terminal they did not
           ask for. */
        struct input_event ev;
        while (read(kbd, &ev, sizeof ev) == (ssize_t)sizeof ev) { }
        draw_splash();
        fb_flush();
        if (mouse >= 0 && fb_cursor_x() < 0) fb_cursor_warp(g_fb.w / 2, g_fb.h / 2);
    }
    if (xr == 2) {
        installer_run(kbd);
        draw_splash();
        fb_flush();
    }

    int shift = 0, ctrl = 0;
    int splash = 1;
    u64 blink = 0;

    Term term;
    term_init(&term, (g_fb.w - TERM_X * 2) / CELL_W, (g_fb.h - TERM_Y - 24) / CELL_H);

    for (;;) {
        struct pollfd pfd[3];
        int ki = -1, mi = -1, nfd = 0;
        if (kbd >= 0) { ki = nfd; pfd[nfd].fd = kbd; pfd[nfd].events = POLLIN; nfd++; }
        if (mouse >= 0) { mi = nfd; pfd[nfd].fd = mouse; pfd[nfd].events = POLLIN; nfd++; }
        if (!splash && term.master >= 0) {
            pfd[nfd].fd = term.master; pfd[nfd].events = POLLIN; nfd++;
        }
        int pr = poll(pfd, nfd, 60);

        if (pr > 0 && mi >= 0 && (pfd[mi].revents & POLLIN)) {
            mouse_read(mouse);
            if (splash) {
                int mx, my;
                if (mouse_take_click(&mx, &my) && splash_dock_hit(mx, my) == 0) {
                    appgrid_run_fb(kbd, mouse);
                    draw_splash();
                    fb_flush();
                }
            }
        }

        int any = 0;
        if (pr > 0 && ki >= 0 && (pfd[ki].revents & POLLIN)) {
            if (splash) {
                /* peek at the actual key: I opens the installer, everything
                   else drops into the shell */
                struct input_event ev;
                int key = -1;
                while (read(kbd, &ev, sizeof ev) == (ssize_t)sizeof ev) {
                    if (ev.type == EV_KEY && ev.value == 1) { key = ev.code; break; }
                }
                if (key == KEY_I) {
                    installer_run(kbd);
                    draw_splash();
                    fb_flush();
                    continue;
                }
                if (key == KEY_P) {
                    store_run(kbd);
                    draw_splash();
                    fb_flush();
                    continue;
                }
                if (key == KEY_A) {
                    appgrid_run_fb(kbd, mouse);
                    draw_splash();
                    fb_flush();
                    continue;
                }
                if (key == KEY_X) {
                    /* a session you cannot get back into is a one-way door;
                       X exits with F1, this is the other side of it */
                    draw_splash();
                    fb_flush();
                    (void)x_session();
                    draw_splash();
                    fb_flush();
                    continue;
                }
                /* a bare key release is not a decision - the Enter that
                   left the login page often arrives as one */
                if (key < 0) continue;
                splash = 0;
                term_start_shell(&term);
                /* let the shell print its banner, then clear it away so the
                   first thing on screen is the Lyra prompt */
                usleep(220000);
                /* ^L clears the banner; the empty line after it makes the
                   shell draw a fresh prompt, otherwise the screen stays
                   blank until the first keystroke */
                if (term.master >= 0) (void)!write(term.master, "\x0c", 1);
                usleep(50000);
                if (term.master >= 0) (void)!write(term.master, "\r", 1);
                usleep(90000);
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
