/* installer.c - graphical installer for Lyra.
 *
 * Runs inside the live initramfs, draws with the same framebuffer and font
 * code as the splash screen, and writes a bootable system onto a disk:
 *
 *   LBA 0        GRUB boot.img (446 B) + our MBR partition table
 *   LBA 1..     GRUB core.img, contiguous, prefix (hd0,msdos1)/boot/grub
 *   LBA 2048..  one ext2 partition with /boot/vmlinuz, initramfs and grub.cfg
 *
 * Everything it needs comes off the CD: /media/boot/{vmlinuz,initramfs.cpio.gz}
 * and /media/boot/grub/{boot.img,core.img}.  No network, no package manager.
 */
#include "types.h"
#include "fb.h"
#include "font.h"
#include "icons.h"

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <linux/fs.h>
#include <linux/input.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/mount.h>
#include <sys/reboot.h>
#include <sys/stat.h>
#include <sys/sysmacros.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>

#define C_BG      rgb(8, 11, 20)
#define C_PANEL   rgb(17, 22, 37)
#define C_PANEL2  rgb(23, 30, 48)
#define C_LINE    rgb(36, 45, 68)
#define C_TEXT    rgb(232, 238, 250)
#define C_DIM     rgb(120, 140, 175)
#define C_ACCENT  rgb(88, 156, 240)
#define C_GREEN   rgb(86, 196, 154)
#define C_AMBER   rgb(222, 174, 96)
#define C_RED     rgb(226, 112, 104)

/* the lean atlas has no 24px face; headings fall back to 16px */
#ifdef FONT_LEAN
#define HEADF (&g_font_body)
#else
#define HEADF (&g_font_head)
#endif

#define MAX_DISKS 8
#define PART_LBA  2048
#define MOUNT_SRC "/media"
#define MOUNT_DST "/mnt"

typedef struct {
    char name[16];              /* "sda" */
    unsigned long long sectors;
    unsigned long long bytes;
} Disk;

typedef struct {
    int page;                   /* 0 pick, 1 mode, 2 confirm, 3 install, 4 done, 5 fail */
    int sel;
    int mode;                   /* 0 typical, 1 portable, 2 pocket */
    int step;                   /* index of the running step */
    int state[6];               /* 0 pending, 1 running, 2 done, 3 failed */
    int pct;                    /* -1 = busy, no number */
    char msg[200];
} UI;

static Disk g_disks[MAX_DISKS];
static int g_ndisks;
static UI g_ui;
static unsigned long long g_start_sectors;
static char g_dev[32];          /* "/dev/sda" */
static char g_part[40];         /* "/dev/sda1" */

static const char *STEP_NAME[6] = {
    "写入引导记录", "创建 ext2 文件系统", "复制内核", "复制 initramfs",
    "安装可选组件", "写入启动配置"
};

static const char *MODE_NAME[3] = { "典型安装", "便携安装", "袖珍安装" };
static const char *MODE_SUB[3]  = { "台式机", "笔记本", "什么都不装" };
static const char *MODE_DESC[3] = {
    "编辑器、Lua、SQLite、编译器、SSH 一次到位，装完就能干活",
    "编辑器、Lua、SSH 三件套，省掉编译器和数据库的体积",
    "只装系统本体，开机后在组件目录里按需添加",
};
static const char *MODE_LIST[3] = {
    "nano lua sqlite tcc dropbear", "nano lua dropbear", ""
};

/* ------------------------------------------------------------------ */
/* small helpers                                                       */
/* ------------------------------------------------------------------ */
static int read_file(const char *path, char *buf, int max) {
    int fd = open(path, O_RDONLY);
    if (fd < 0) return -1;
    int n = (int)read(fd, buf, max - 1);
    close(fd);
    if (n < 0) return -1;
    buf[n] = 0;
    while (n > 0 && (buf[n - 1] == '\n' || buf[n - 1] == '\r' || buf[n - 1] == ' '))
        buf[--n] = 0;
    return n;
}

static void human_size(unsigned long long b, char *out, int n) {
    if (b >= 1000000000ULL)
        snprintf(out, n, "%.1f GB", (double)b / 1000000000.0);
    else if (b >= 1000000ULL)
        snprintf(out, n, "%.0f MB", (double)b / 1000000.0);
    else
        snprintf(out, n, "%.0f KB", (double)b / 1000.0);
}

static int scan_disks(void) {
    DIR *d = opendir("/sys/block");
    if (!d) return 0;
    struct dirent *e;
    g_ndisks = 0;
    while ((e = readdir(d)) && g_ndisks < MAX_DISKS) {
        /* only real disks: sda/sdb, vda/vdb.  sr0 is the CD, loop/ram are noise */
        if (!((e->d_name[0] == 's' || e->d_name[0] == 'v') && e->d_name[1] == 'd'))
            continue;
        char p[128], buf[64];
        snprintf(p, sizeof p, "/sys/block/%s/size", e->d_name);
        if (read_file(p, buf, sizeof buf) <= 0) continue;
        unsigned long long sec = strtoull(buf, NULL, 10);
        if (!sec) continue;
        snprintf(p, sizeof p, "/sys/block/%s/removable", e->d_name);
        if (read_file(p, buf, sizeof buf) > 0 && buf[0] == '1') continue;
        snprintf(g_disks[g_ndisks].name, sizeof g_disks[0].name, "%s", e->d_name);
        g_disks[g_ndisks].sectors = sec;
        g_disks[g_ndisks].bytes = sec * 512ULL;
        g_ndisks++;
    }
    closedir(d);
    return g_ndisks;
}

/* ------------------------------------------------------------------ */
/* drawing                                                             */
/* ------------------------------------------------------------------ */
static void page_bg(int step) {
    fb_clear(C_BG);
    draw_text(72, 34, "安装程序", C_DIM, &g_font_body);
    draw_text(68, 64, "Lyra", C_TEXT, &g_font_brand);
    draw_text(72, 140, "把一个能自己启动的 Lyra 写进硬盘，之后不再需要这张光盘",
              C_DIM, &g_font_body);

    /* four-step indicator */
    static const char *labels[4] = { "选择磁盘", "安装方式", "确认", "安装" };
    int x = 72;
    for (int i = 0; i < 4; i++) {
        int on = (i <= step);
        fill_circle(x + 5, 190, 5, on ? C_ACCENT : C_LINE);
        draw_text(x + 18, 182, labels[i], on ? C_TEXT : C_DIM, &g_font_body);
        x += 18 + text_width(labels[i], &g_font_body) + 30;
    }
}

static void card(int x, int y, int w, int h) {
    fill_round_alpha(x + 2, y + 8, w, h, 16, rgb(0, 0, 0), 90);
    fill_round(x, y, w, h, 16, C_PANEL);
    stroke_round(x, y, w, h, 16, C_LINE, 255);
}

static void hint(const char *s) {
    int w = text_width(s, &g_font_body);
    draw_text((g_fb.w - w) / 2, g_fb.h - 40, s, C_DIM, &g_font_body);
}

static void draw_disk_glyph(int x, int y, u32 c) {
    fill_round(x, y, 26, 20, 4, c);
    fill_round(x + 3, y + 4, 20, 4, 2, rgb(0, 0, 0));
    fill_circle(x + 22, y + 15, 2, rgb(0, 0, 0));
}

static void draw_pick(void) {
    page_bg(0);
    int cx = 72, cy = 228, cw = g_fb.w - 144, ch = 400;
    card(cx, cy, cw, ch);
    draw_text(cx + 28, cy + 18, "选择要安装的磁盘", C_TEXT, HEADF);
    draw_text(cx + 28, cy + 58, "整块磁盘会被重新分区，上面原有的数据会全部消失",
              C_DIM, &g_font_body);

    for (int i = 0; i < g_ndisks && i < 4; i++) {
        int iy = cy + 96 + i * 70;
        int on = (i == g_ui.sel);
        if (on) {
            fill_round(cx + 20, iy, cw - 40, 62, 12, C_PANEL2);
            fill_round(cx + 20, iy + 10, 3, 42, 2, C_ACCENT);
        }
        char dev[64], sz[32];
        snprintf(dev, sizeof dev, "/dev/%.20s", g_disks[i].name);
        human_size(g_disks[i].bytes, sz, sizeof sz);
        draw_disk_glyph(cx + 44, iy + 21, on ? C_ACCENT : C_DIM);
        draw_text(cx + 84, iy + 8, dev, on ? C_TEXT : rgb(200, 210, 228), &g_font_body);
        draw_text(cx + 84, iy + 34, sz, C_DIM, &g_font_small);
        if (on)
            draw_text(cx + cw - 132, iy + 20, "即将擦除", C_AMBER, &g_font_body);
    }
    if (!g_ndisks)
        draw_text(cx + 28, cy + 150, "没有找到硬盘。请在虚拟机里加一块磁盘后重试。",
                  C_AMBER, &g_font_body);
    else if (g_ndisks > 4)
        draw_text(cx + 28, cy + 372, "还有更多磁盘未显示，这个版本只列出前四块。",
                  C_DIM, &g_font_body);
    hint("↑ ↓ 选择磁盘    Enter 继续    Esc 返回");
}

static void draw_confirm(void) {
    page_bg(1);
    int cx = 72, cy = 228, cw = g_fb.w - 144, ch = 400;
    card(cx, cy, cw, ch);

    /* amber warning badge */
    fill_circle(cx + 56, cy + 58, 21, rgb(64, 50, 22));
    draw_text(cx + 47, cy + 42, "!", C_AMBER, HEADF);
    draw_text(cx + 92, cy + 24, "确定要安装到这块磁盘吗？", C_TEXT, HEADF);
    draw_text(cx + 92, cy + 64, "这一步无法撤销，磁盘上原有的数据会全部丢失。",
              C_AMBER, &g_font_body);

    char sz[32];
    human_size(g_disks[g_ui.sel].bytes, sz, sizeof sz);
    int ty = cy + 122;
    fill_rect(cx + 28, ty - 12, cw - 56, 1, C_LINE);

    char dev[64];
    snprintf(dev, sizeof dev, "/dev/%.20s", g_disks[g_ui.sel].name);
    static const char *k[6] = { "磁盘", "容量", "安装方式", "分区方案", "引导方式", "预计占用" };
    const char *v[6];
    char vb[3][64];
    static const char *est[3] = {
        "约 10 MB（本体 + 全部组件）", "约 8 MB（本体 + 轻量组件）",
        "约 6 MB（只有本体）"
    };
    v[0] = dev;
    v[1] = sz;
    snprintf(vb[0], sizeof vb[0], "%s · %s", MODE_NAME[g_ui.mode], MODE_SUB[g_ui.mode]);
    v[2] = vb[0];
    v[3] = "MBR · 单分区 ext2 · 1 MiB 对齐";
    v[4] = "GRUB 2（BIOS）";
    v[5] = est[g_ui.mode];
    for (int i = 0; i < 6; i++) {
        draw_text(cx + 28, ty + 6 + i * 34, k[i], C_DIM, &g_font_body);
        draw_text(cx + 150, ty + 6 + i * 34, v[i], C_TEXT, &g_font_body);
    }

    hint("Enter 开始安装    Esc 重新选择");
}

static void draw_seg(int x0, int y0, int x1, int y1, int w, u32 c) {
    int dx = x1 - x0, dy = y1 - y0;
    int n = dx > 0 ? dx : -dx;
    int ay = dy > 0 ? dy : -dy;
    if (ay > n) n = ay;
    if (n == 0) { fill_rect(x0, y0, w, w, c); return; }
    for (int i = 0; i <= n; i++)
        fill_rect(x0 + dx * i / n - w / 2, y0 + dy * i / n - w / 2, w, w, c);
}

static void draw_check(int cx, int cy, u32 c) {
    draw_seg(cx - 12, cy + 1, cx - 3, cy + 10, 4, c);
    draw_seg(cx - 3, cy + 10, cx + 13, cy - 9, 4, c);
}

static void draw_mode(void) {
    page_bg(1);
    int cx = 72, cy = 248, cw = g_fb.w - 144;
    draw_text(cx, cy - 28, "三种方式装的是同一个系统，区别只在于带不带可选组件",
              C_DIM, &g_font_body);

    for (int i = 0; i < 3; i++) {
        int y = cy + 44 + i * 104;
        int on = (i == g_ui.mode);
        fill_round(cx, y, cw, 90, 14, on ? C_PANEL2 : C_PANEL);
        stroke_round(cx, y, cw, 90, 14, on ? C_ACCENT : C_LINE, 255);
        if (on) fill_round(cx, y + 15, 3, 60, 2, C_ACCENT);

        fill_circle(cx + 42, y + 34, 9, on ? C_ACCENT : C_LINE);
        if (on) fill_circle(cx + 42, y + 34, 3, rgb(10, 16, 30));

        draw_text(cx + 68, y + 16, MODE_NAME[i], on ? C_TEXT : rgb(206, 216, 234),
                  &g_font_body);
        draw_text(cx + 68 + text_width(MODE_NAME[i], &g_font_body) + 14, y + 21,
                  MODE_SUB[i], C_DIM, &g_font_small);
        draw_text(cx + 68, y + 46, MODE_DESC[i], C_DIM, &g_font_body);
        if (on) draw_text(cx + cw - 78, y + 21, "已选", C_ACCENT, &g_font_small);
    }
    hint("↑ ↓ 选择    Enter 继续    Esc 返回");
}

static void draw_install_page(void) {
    page_bg(2);
    int cx = 72, cy = 228, cw = g_fb.w - 144, ch = 400;
    card(cx, cy, cw, ch);
    draw_text(cx + 28, cy + 18, "正在安装", C_TEXT, HEADF);

    for (int i = 0; i < 6; i++) {
        int iy = cy + 72 + i * 44;
        int st = g_ui.state[i];
        if (st == 2) {
            fill_circle(cx + 46, iy + 14, 10, rgb(24, 54, 46));
            draw_check(cx + 46, iy + 14, C_GREEN);
        } else if (st == 1) {
            fill_circle(cx + 46, iy + 14, 10, rgb(24, 42, 74));
            fill_circle(cx + 46, iy + 14, 4, C_ACCENT);
        } else if (st == 3) {
            fill_circle(cx + 46, iy + 14, 10, rgb(62, 28, 26));
            draw_text(cx + 41, iy + 3, "x", C_RED, &g_font_body);
        } else {
            stroke_round(cx + 38, iy + 6, 17, 17, 8, C_LINE, 255);
        }
        u32 col = st == 3 ? C_RED : (st == 0 ? C_DIM : C_TEXT);
        draw_text(cx + 76, iy, STEP_NAME[i], col, &g_font_body);

        if (st == 1 && g_ui.pct >= 0) {
            char pb[16];
            snprintf(pb, sizeof pb, "%d%%", g_ui.pct);
            draw_text(cx + cw - 92, iy, pb, C_ACCENT, &g_font_body);
        }
        if (i < 5) fill_rect(cx + 76, iy + 26, cw - 148, 1, rgb(28, 35, 55));
    }

    /* progress bar: each step owns a fifth of the track */
    int bx = cx + 76, by = cy + 344, bw = cw - 176;
    fill_round(bx, by, bw, 8, 4, rgb(28, 35, 55));
    int pct = 0;
    for (int i = 0; i < 6; i++) {
        if (g_ui.state[i] == 2) pct += 100 / 6;
        else if (g_ui.state[i] == 1 && g_ui.pct > 0) pct += g_ui.pct / 6;
    }
    int filled = bw * pct / 100;
    if (filled > bw) filled = bw;
    if (filled > 2) fill_round(bx, by, filled, 8, 4, C_ACCENT);

    if (g_ui.msg[0])
        draw_text(cx + 28, cy + 366, g_ui.msg, C_RED, &g_font_body);
    hint("安装期间请不要断电");
}

static void draw_done(void) {
    page_bg(2);
    int cx = 72, cy = 228, cw = g_fb.w - 144, ch = 400;
    card(cx, cy, cw, ch);
    int mid = cx + cw / 2;

    fill_circle(mid, cy + 92, 40, rgb(24, 54, 46));
    draw_check(mid, cy + 92, C_GREEN);

    const char *t = "安装完成";
    draw_text(mid - text_width(t, HEADF) / 2, cy + 154, t, C_TEXT, HEADF);

    char line[220];
    snprintf(line, sizeof line, "Lyra 已经写入 %s，可以直接从这块磁盘启动。", g_dev);
    draw_text(mid - text_width(line, &g_font_body) / 2, cy + 204, line, C_TEXT, &g_font_body);

    const char *l2 = "在虚拟机里把这块盘设为第一启动项，或者直接拔掉光盘。";
    draw_text(mid - text_width(l2, &g_font_body) / 2, cy + 240, l2, C_DIM, &g_font_body);
    const char *l3 = "原来的光盘仍然可以继续使用，安装没有修改它。";
    draw_text(mid - text_width(l3, &g_font_body) / 2, cy + 266, l3, C_DIM, &g_font_body);

    hint("Enter 立即重启    Esc 留在光盘系统");
}

static void draw_fail(void) {
    page_bg(2);
    int cx = 72, cy = 228, cw = g_fb.w - 144, ch = 400;
    card(cx, cy, cw, ch);
    fill_circle(cx + 56, cy + 56, 21, rgb(62, 28, 26));
    draw_text(cx + 47, cy + 40, "!", C_RED, HEADF);
    draw_text(cx + 92, cy + 22, "安装失败", C_TEXT, HEADF);
    draw_text(cx + 92, cy + 62, g_ui.msg, C_RED, &g_font_body);
    draw_text(cx + 28, cy + 140, "已经写入的内容不会影响光盘系统，可以重新试一次。",
              C_DIM, &g_font_body);
    draw_text(cx + 28, cy + 168, "如果反复失败，检查虚拟机是否真的挂了一块硬盘。",
              C_DIM, &g_font_body);
    hint("Esc 返回    Enter 重新选择磁盘");
}

/* ------------------------------------------------------------------ */
/* keyboard                                                            */
/* ------------------------------------------------------------------ */
static int wait_key(int fd, int *val) {
    struct input_event ev;
    for (;;) {
        ssize_t n = read(fd, &ev, sizeof ev);
        if (n == (ssize_t)sizeof ev && ev.type == EV_KEY &&
            (ev.value == 1 || ev.value == 2)) {
            *val = ev.value;
            return ev.code;
        }
        usleep(6000);
    }
}

/* ------------------------------------------------------------------ */
/* installation                                                        */
/* ------------------------------------------------------------------ */
static void repaint(void) {
    switch (g_ui.page) {
    case 0: draw_pick(); break;
    case 1: draw_mode(); break;
    case 2: draw_confirm(); break;
    case 3: draw_install_page(); break;
    case 4: draw_done(); break;
    default: draw_fail(); break;
    }
    fb_flush();
}

static void set_step(int i, int st, int pct) {
    g_ui.step = i;
    g_ui.state[i] = st;
    g_ui.pct = pct;
    repaint();
}

static int write_boot_area(int dfd, const char *src_dir) {
    char *boot = malloc(4096);
    char *core = NULL;
    if (!boot) return -1;
    char p[128];
    snprintf(p, sizeof p, "%s/boot/grub/boot.img", src_dir);
    int bn = read_file(p, boot, 4096);
    if (bn <= 0) { free(boot); return -1; }

    snprintf(p, sizeof p, "%s/boot/grub/core.img", src_dir);
    int cfd = open(p, O_RDONLY);
    if (cfd < 0) { free(boot); return -1; }
    off_t csz = lseek(cfd, 0, SEEK_END);
    lseek(cfd, 0, SEEK_SET);
    if (csz <= 0 || csz > 1024 * 1024) { close(cfd); free(boot); return -1; }
    core = malloc(csz);
    if (!core || read(cfd, core, csz) != csz) { close(cfd); free(boot); free(core); return -1; }
    close(cfd);

    unsigned char sec[512];
    memset(sec, 0, sizeof sec);
    memcpy(sec, boot, bn < 446 ? (size_t)bn : 446);

    unsigned char *e = sec + 446;
    e[0] = 0x80;                         /* bootable */
    e[1] = 0x00; e[2] = 0x21; e[3] = 0x00; /* CHS start: head 32, sector 33, cyl 0 */
    e[4] = 0x83;                         /* Linux */
    e[5] = 0xFE; e[6] = 0xFF; e[7] = 0xFF; /* CHS end: max */
    unsigned int start = PART_LBA;
    unsigned int len = (unsigned int)(g_start_sectors - PART_LBA);
    memcpy(e + 8, &start, 4);
    memcpy(e + 12, &len, 4);
    sec[510] = 0x55;
    sec[511] = 0xAA;

    int ok = 1;
    if (pwrite(dfd, sec, 512, 0) != 512) ok = 0;
    if (ok && pwrite(dfd, core, csz, 512) != csz) ok = 0;

    free(boot);
    free(core);
    return ok ? 0 : -1;
}

static int make_partition_node(void) {
    /* devtmpfs normally creates /dev/sdaN after BLKRRPART, but an initramfs
       without udev can miss it - fall back to mknod with the numbers sysfs
       reports for the parent device. */
    struct stat st;
    if (stat(g_part, &st) == 0) return 0;
    char p[128], buf[64];
    snprintf(p, sizeof p, "/sys/block/%s/dev", g_disks[g_ui.sel].name);
    if (read_file(p, buf, sizeof buf) <= 0) return -1;
    int maj = atoi(buf);
    int min = atoi(strchr(buf, ':') ? strchr(buf, ':') + 1 : "0");
    unlink(g_part);
    return mknod(g_part, S_IFBLK | 0600, makedev(maj, min + 1));
}

static int run_mke2fs(void) {
    /* busybox mke2fs has no -t option - it only knows ext2 */
    pid_t pid = fork();
    if (pid < 0) return -1;
    if (pid == 0) {
        int fd = open("/tmp/mkfs.log", O_WRONLY | O_CREAT | O_TRUNC, 0644);
        if (fd >= 0) { dup2(fd, 1); dup2(fd, 2); close(fd); }
        execl("/bin/busybox", "busybox", "mke2fs", "-F", "-L", "Lyra", g_part, NULL);
        _exit(127);
    }
    int st = 0;
    waitpid(pid, &st, 0);
    if (WIFEXITED(st) && WEXITSTATUS(st) == 0) return 0;
    /* surface the last line of mke2fs' own complaint */
    char buf[400];
    if (read_file("/tmp/mkfs.log", buf, sizeof buf) > 0) {
        char *last = strrchr(buf, '\n');
        snprintf(g_ui.msg, sizeof g_ui.msg, "格式化失败：%s",
                 last && last[1] ? last + 1 : "mke2fs 返回错误");
    }
    return -1;
}

static int copy_file(const char *src, const char *dst, int step) {
    int in = open(src, O_RDONLY);
    if (in < 0) { snprintf(g_ui.msg, sizeof g_ui.msg, "打不开 %s", src); return -1; }
    struct stat st;
    if (fstat(in, &st) != 0) { close(in); return -1; }
    int out = open(dst, O_WRONLY | O_CREAT | O_TRUNC, 0644);
    if (out < 0) { close(in); snprintf(g_ui.msg, sizeof g_ui.msg, "写不了 %s", dst); return -1; }

    char *buf = malloc(1 << 20);
    if (!buf) { close(in); close(out); return -1; }
    long long done = 0;
    int err = 0;
    for (;;) {
        ssize_t n = read(in, buf, 1 << 20);
        if (n < 0) { err = 1; break; }
        if (n == 0) break;
        ssize_t off = 0;
        while (off < n) {
            ssize_t w = write(out, buf + off, n - off);
            if (w <= 0) { err = 1; break; }
            off += w;
        }
        if (err) break;
        done += n;
        if (st.st_size > 0)
            set_step(step, 1, (int)(done * 100 / st.st_size));
    }
    free(buf);
    close(in);
    if (fsync(out) != 0) err = 1;
    close(out);
    return err ? -1 : 0;
}

/* The theme is a directory of small files; copying it is not worth a
   progress step of its own, so these two helpers stay quiet.  A failure
   here is not fatal: the disk simply boots with the text menu. */
static int copy_plain(const char *src, const char *dst) {
    int in = open(src, O_RDONLY);
    if (in < 0) return -1;
    int out = open(dst, O_WRONLY | O_CREAT | O_TRUNC, 0644);
    if (out < 0) { close(in); return -1; }
    char buf[65536];
    int err = 0;
    ssize_t n;
    while ((n = read(in, buf, sizeof buf)) > 0) {
        ssize_t off = 0;
        while (off < n) {
            ssize_t w = write(out, buf + off, n - off);
            if (w <= 0) { err = 1; break; }
            off += w;
        }
        if (err) break;
    }
    if (n < 0) err = 1;
    if (fsync(out) != 0) err = 1;
    close(in);
    close(out);
    return err ? -1 : 0;
}

static int copy_tree(const char *src, const char *dst) {
    if (mkdir(dst, 0755) != 0 && errno != EEXIST) return -1;
    DIR *dp = opendir(src);
    if (!dp) return -1;
    struct dirent *de;
    int err = 0;
    while ((de = readdir(dp)) != NULL) {
        if (!strcmp(de->d_name, ".") || !strcmp(de->d_name, "..")) continue;
        char s[512], d[512];
        snprintf(s, sizeof s, "%s/%s", src, de->d_name);
        snprintf(d, sizeof d, "%s/%s", dst, de->d_name);
        struct stat st;
        if (stat(s, &st) != 0) { err = 1; break; }
        if (S_ISDIR(st.st_mode)) {
            if (copy_tree(s, d) != 0) { err = 1; break; }
        } else if (S_ISREG(st.st_mode)) {
            if (copy_plain(s, d) != 0) { err = 1; break; }
        }
    }
    closedir(dp);
    return err ? -1 : 0;
}

/* Build the second initramfs: the selected components, plus the catalogue
   itself so the installed system can still show the list.  Pocket installs
   carry the catalogue only - nothing is installed, but the page is there. */
static int g_have_comp;

/* The password lives in the live system's /etc, not in the initramfs that
   ships on the disc.  A third (tiny) archive carries it onto the disk, so
   the machine the user just installed asks for the password they just
   chose instead of asking them to choose one again. */
static int g_have_user;

static int build_user(void) {
    g_have_user = 0;
    if (access("/etc/lyra/shadow", F_OK) != 0) return 0;
    char cmd[512];
    snprintf(cmd, sizeof cmd,
        "{ rm -rf /tmp/uroot && mkdir -p /tmp/uroot/etc/lyra && "
        "cp /etc/lyra/shadow /tmp/uroot/etc/lyra/shadow && "
        "chmod 600 /tmp/uroot/etc/lyra/shadow && "
        "(cd /tmp/uroot && find . | cpio -o -H newc | gzip -9) "
        "> " MOUNT_DST "/boot/user.cpio.gz; } 2>/tmp/user.log");
    if (system(cmd) != 0) return -1;
    g_have_user = 1;
    return 0;
}

static int build_components(void) {
    g_have_comp = 0;
    /* a source build may not have repo/ at all: the system still installs,
       it just has nothing optional to offer */
    if (access("/media/repo/index", F_OK) != 0) return 0;
    char cmd[1024];
    int n = snprintf(cmd, sizeof cmd,
        "{ rm -rf /tmp/croot && mkdir -p /tmp/croot/repo && "
        "cp /media/repo/index /tmp/croot/repo/index || exit 1; ");
    if (g_ui.mode != 2 && MODE_LIST[g_ui.mode][0]) {
        n += snprintf(cmd + n, sizeof cmd - n,
            "mkdir -p /tmp/croot/var/lib/lyrapkg/installed; "
            "for c in %s; do tar xzf /media/repo/pkgs/$c-*.tar.gz -C /tmp/croot || exit 1; "
            "tar tzf /media/repo/pkgs/$c-*.tar.gz > /tmp/croot/var/lib/lyrapkg/installed/$c.files; "
            ": > /tmp/croot/var/lib/lyrapkg/installed/$c; done; "
            "mkdir -p /tmp/croot/repo/pkgs && cp /media/repo/pkgs/*.tar.gz /tmp/croot/repo/pkgs/; ",
            MODE_LIST[g_ui.mode]);
    }
    n += snprintf(cmd + n, sizeof cmd - n,
        "(cd /tmp/croot && find . | cpio -o -H newc | gzip -9) "
        "> " MOUNT_DST "/boot/components.cpio.gz; } 2>/tmp/comp.log");
    if (system(cmd) != 0) return -1;
    g_have_comp = 1;
    return 0;
}

static int install(const char *src_dir) {
    snprintf(g_dev, sizeof g_dev, "/dev/%s", g_disks[g_ui.sel].name);
    snprintf(g_part, sizeof g_part, "%s1", g_dev);
    g_start_sectors = g_disks[g_ui.sel].sectors;

    /* ---- 1. boot area ---- */
    set_step(0, 1, -1);
    int dfd = open(g_dev, O_RDWR);
    if (dfd < 0) { snprintf(g_ui.msg, sizeof g_ui.msg, "打不开 %s（%s）", g_dev, strerror(errno)); return -1; }
    if (write_boot_area(dfd, src_dir) != 0) {
        snprintf(g_ui.msg, sizeof g_ui.msg, "写入引导记录失败（%s）", strerror(errno));
        close(dfd);
        return -1;
    }
    fsync(dfd);
    ioctl(dfd, BLKRRPART, 0);
    close(dfd);
    set_step(0, 2, 100);

    /* ---- 2. filesystem ---- */
    set_step(1, 1, -1);
    usleep(250000);                       /* give devtmpfs a moment to appear */
    make_partition_node();
    if (access(g_part, F_OK) != 0) {
        strcpy(g_ui.msg, "分区节点 /dev/sda1 没有出现，磁盘可能不支持");
        return -1;
    }
    if (run_mke2fs() != 0) {
        if (!g_ui.msg[0]) strcpy(g_ui.msg, "格式化失败");
        return -1;
    }
    set_step(1, 2, 100);

    /* ---- 3/4. files ---- */
    mkdir(MOUNT_DST, 0755);
    if (mount(g_part, MOUNT_DST, "ext2", 0, "") != 0) {
        snprintf(g_ui.msg, sizeof g_ui.msg, "挂载失败（%s）", strerror(errno));
        return -1;
    }
    mkdir(MOUNT_DST "/boot", 0755);
    mkdir(MOUNT_DST "/boot/grub", 0755);

    char s[160], d[160];
    set_step(2, 1, 0);
    snprintf(s, sizeof s, "%s/boot/vmlinuz", src_dir);
    snprintf(d, sizeof d, "%s/boot/vmlinuz", MOUNT_DST);
    if (copy_file(s, d, 2) != 0) { umount(MOUNT_DST); return -1; }
    set_step(2, 2, 100);

    set_step(3, 1, 0);
    snprintf(s, sizeof s, "%s/boot/initramfs.cpio.gz", src_dir);
    snprintf(d, sizeof d, "%s/boot/initramfs.cpio.gz", MOUNT_DST);
    if (copy_file(s, d, 3) != 0) { umount(MOUNT_DST); return -1; }
    set_step(3, 2, 100);

    if (build_user() != 0) {
        snprintf(g_ui.msg, sizeof g_ui.msg, "写用户配置失败");
        umount(MOUNT_DST);
        return -1;
    }

    /* ---- 5. optional components ---- */
    set_step(4, 1, -1);
    if (build_components() != 0) {
        char log[700];
        if (read_file("/tmp/comp.log", log, sizeof log) > 0 && log[0])
            snprintf(g_ui.msg, sizeof g_ui.msg, "组件打包失败：%.160s", log);
        else
            snprintf(g_ui.msg, sizeof g_ui.msg, "组件打包失败（没有输出）");
        umount(MOUNT_DST);
        return -1;
    }
    set_step(4, 2, 100);

    /* ---- 6. grub.cfg ---- */
    set_step(5, 1, -1);
    /* The skin travels with the disk.  It is 384 KB and makes the installed
       menu look like the disc's; if the copy fails the config below simply
       omits the theme lines and GRUB falls back to its text menu. */
    int have_theme = 0;
    snprintf(s, sizeof s, "%s/boot/grub/themes/lyra", src_dir);
    snprintf(d, sizeof d, "%s/boot/grub/themes/lyra", MOUNT_DST);
    if (access(s, R_OK) == 0 && copy_tree(s, d) == 0) have_theme = 1;

    snprintf(d, sizeof d, "%s/boot/grub/grub.cfg", MOUNT_DST);
    int fd = open(d, O_WRONLY | O_CREAT | O_TRUNC, 0644);
    if (fd < 0) {
        snprintf(g_ui.msg, sizeof g_ui.msg, "写 grub.cfg 失败（%s）", strerror(errno));
        umount(MOUNT_DST);
        return -1;
    }
    const char *theme_cfg = have_theme ?
        "insmod all_video\n"
        "insmod gfxterm\n"
        "insmod gfxmenu\n"
        "insmod png\n"
        "set gfxmode=1024x768x32\n"
        "terminal_output gfxterm\n"
        "loadfont /boot/grub/themes/lyra/lyra-title.pf2\n"
        "loadfont /boot/grub/themes/lyra/lyra-item.pf2\n"
        "loadfont /boot/grub/themes/lyra/lyra-small.pf2\n"
        "set theme=/boot/grub/themes/lyra/theme.txt\n" : "";
    char cfg[1024];
    snprintf(cfg, sizeof cfg,
        "set timeout=2\n"
        "set timeout_style=menu\n"
        "set default=0\n"
        "%s"
        "menuentry \"Lyra 1.0\" {\n"
        "    set gfxpayload=1024x768x32\n"
        "    linux /boot/vmlinuz console=ttyS0,115200 quiet loglevel=3"
        " vt.global_cursor_default=0\n"
        "    initrd /boot/initramfs.cpio.gz%s%s\n"
        "}\n",
        theme_cfg,
        g_have_user ? " /boot/user.cpio.gz" : "",
        g_have_comp ? " /boot/components.cpio.gz" : "");
    if (write(fd, cfg, strlen(cfg)) != (ssize_t)strlen(cfg)) {
        close(fd);
        snprintf(g_ui.msg, sizeof g_ui.msg, "写 grub.cfg 失败（%s）", strerror(errno));
        umount(MOUNT_DST);
        return -1;
    }
    fsync(fd);
    close(fd);
    set_step(5, 2, 100);

    sync();
    umount(MOUNT_DST);
    return 0;
}

/* ------------------------------------------------------------------ */
/* entry point                                                         */
/* ------------------------------------------------------------------ */
int installer_run(int kbd) {
    memset(&g_ui, 0, sizeof g_ui);
    g_ui.page = 0;

    if (kbd < 0) {
        snprintf(g_ui.msg, sizeof g_ui.msg, "找不到键盘设备，无法操作安装器");
        g_ui.page = 5;
        repaint();
        return -1;
    }
    if (scan_disks() == 0) {
        snprintf(g_ui.msg, sizeof g_ui.msg, "没有找到可安装的磁盘");
        g_ui.page = 5;
        repaint();
        int v;
        while (wait_key(kbd, &v) != KEY_ESC) { }
        return -1;
    }

    /* the CD is usually already mounted by init, because the component
       catalogue lives on it; only mount again if it is not */
    mkdir(MOUNT_SRC, 0755);
    int cd_ok = 0;
    if (access(MOUNT_SRC "/boot/vmlinuz", F_OK) == 0) cd_ok = 1;
    else if (mount("/dev/sr0", MOUNT_SRC, "iso9660", MS_RDONLY, "") == 0) cd_ok = 1;
    else if (mount("/dev/sr0", MOUNT_SRC, "iso9660", MS_RDONLY, "block=2048") == 0) cd_ok = 1;

    for (;;) {
        repaint();
        int v;
        int k = wait_key(kbd, &v);
        int press = (v == 1);

        if (g_ui.page == 0) {
            if (k == KEY_UP && press) g_ui.sel = (g_ui.sel + g_ndisks - 1) % g_ndisks;
            else if (k == KEY_DOWN && press) g_ui.sel = (g_ui.sel + 1) % g_ndisks;
            else if (k == KEY_ENTER && press) g_ui.page = 1;
            else if (k == KEY_ESC && press) {
                if (cd_ok) umount(MOUNT_SRC);
                return -1;
            }
        } else if (g_ui.page == 1) {
            if (k == KEY_UP && press) g_ui.mode = (g_ui.mode + 2) % 3;
            else if (k == KEY_DOWN && press) g_ui.mode = (g_ui.mode + 1) % 3;
            else if (k == KEY_ESC && press) g_ui.page = 0;
            else if (k == KEY_ENTER && press) g_ui.page = 2;
        } else if (g_ui.page == 2) {
            if (k == KEY_ESC && press) g_ui.page = 1;
            else if (k == KEY_ENTER && press) {
                if (!cd_ok) {
                    snprintf(g_ui.msg, sizeof g_ui.msg,
                             "挂载不了光盘 /dev/sr0，安装文件读不到");
                    g_ui.page = 5;
                    continue;
                }
                g_ui.page = 3;
                memset(g_ui.state, 0, sizeof g_ui.state);
                g_ui.pct = -1;
                g_ui.msg[0] = 0;
                repaint();
                if (install(MOUNT_SRC) == 0) {
                    g_ui.page = 4;
                } else {
                    for (int i = 0; i < 6; i++)
                        if (g_ui.state[i] == 1) g_ui.state[i] = 3;
                    g_ui.page = 5;
                }
                if (cd_ok) { umount(MOUNT_SRC); cd_ok = 0; }
            }
        } else if (g_ui.page == 4) {
            if (k == KEY_ENTER && press) {
                sync();
                reboot(RB_AUTOBOOT);
                /* if reboot fails, drop back to the shell */
                return 0;
            }
            if (k == KEY_ESC && press) return 0;
        } else {
            if (k == KEY_ENTER && press) g_ui.page = 0;
            else if (k == KEY_ESC && press) return -1;
        }
    }
}
