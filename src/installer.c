/* SPDX-License-Identifier: MIT */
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
#include "keymap.h"
#include "sha256.h"

#ifdef X11_UI
#include "xui.h"
#define ui_flush() xui_flush()
#else
#define ui_flush() fb_flush()
#endif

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
#include <time.h>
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
    int page;                   /* 0 pick 1 mode 2 password 3 confirm 4 install
                                   5 done 6 fail */
    int sel;
    int mode;                   /* 0 typical, 1 portable, 2 pocket */
    int step;                   /* index of the running step */
    int state[6];               /* 0 pending, 1 running, 2 done, 3 failed */
    int pct;                    /* -1 = busy, no number */
    char msg[200];
    char pw[36];                /* the field being typed */
    char pwfirst[36];           /* what was typed the first time */
    int  pwlen;
    int  pwstage;               /* 0 choose, 1 repeat */
} UI;

static Disk g_disks[MAX_DISKS];
static int g_ndisks;
static UI g_ui;
static unsigned long long g_start_sectors;
static char g_dev[32];          /* "/dev/sda" */
static char g_part[40];         /* "/dev/sda1" or "/dev/sda2" on GPT */
static int g_efi;               /* the live system booted through UEFI */
static int g_mok_queued;        /* 0 enrolled, 1 queued, -1 failed */
static unsigned long long g_part_start = PART_LBA;
static char g_pw_hash[65];      /* sha256("lyra:" + password), written to the target */

static const char *STEP_NAME[6] = {
    "写入引导记录", "创建 ext2 文件系统", "复制内核与 initramfs",
    "展开系统文件", "安装组件与账户", "写入启动配置"
};

static int want_count(void);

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

    /* five-step indicator */
    static const char *labels[5] = { "选择磁盘", "安装方式", "设置密码", "确认", "安装" };
    int x = 72;
    for (int i = 0; i < 5; i++) {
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
    if (g_ndisks && g_disks[g_ui.sel].bytes < 512ULL * 1024 * 1024)
        draw_text(cx + 28, cy + 380, "这块磁盘小于 512 MB，放不下系统文件。",
                  C_AMBER, &g_font_body);
    hint("↑ ↓ 选择磁盘    Enter 继续    Esc 返回");
}

static void draw_confirm(void) {
    page_bg(3);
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
    static const char *k[8] = { "磁盘", "容量", "安装方式", "分区方案",
                                "引导方式", "登录密码", "组件任务", "预计占用" };
    const char *v[8];
    char vb[3][64];
    static const char *est[3] = {
        "约 130 MB（系统 + 全部组件）", "约 125 MB（系统 + 轻量组件）",
        "约 120 MB（只有系统本体）"
    };
    v[0] = dev;
    v[1] = sz;
    snprintf(vb[0], sizeof vb[0], "%s · %s", MODE_NAME[g_ui.mode], MODE_SUB[g_ui.mode]);
    v[2] = vb[0];
    v[3] = g_efi ? "GPT · ESP 64 MB + ext2 数据区" : "MBR · 单分区 ext2 · 1 MiB 对齐";
    v[4] = g_efi ? "GRUB 2（UEFI · shim 签名链）" : "GRUB 2（BIOS）";
    v[5] = "root · 已设置";
    char wb[64];
    int nq = want_count();
    if (nq) snprintf(wb, sizeof wb, "目录另选 %d 个", nq);
    else snprintf(wb, sizeof wb, "随安装方式");
    v[6] = wb;
    v[7] = est[g_ui.mode];
    for (int i = 0; i < 8; i++) {
        draw_text(cx + 28, ty + 4 + i * 30, k[i], C_DIM, &g_font_body);
        draw_text(cx + 150, ty + 4 + i * 30, v[i],
                  i == 5 ? C_GREEN : (i == 6 && nq ? C_ACCENT : C_TEXT),
                  &g_font_body);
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
    int nq = want_count();
    draw_text(cx, cy - 28, "三种方式装的是同一个系统，区别只在于带不带可选组件",
              C_DIM, &g_font_body);
    if (nq) {
        char q[160];
        snprintf(q, sizeof q, "组件目录里另有 %d 个安装任务，会一起写进硬盘", nq);
        draw_text(cx, cy + 8, q, C_ACCENT, &g_font_body);
    }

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

static void pw_field(int x, int y, int w, const char *s, int active) {
    fill_round(x, y, w, 44, 12, C_PANEL2);
    stroke_round(x, y, w, 44, 12, active ? C_ACCENT : C_LINE, 255);
    int n = (int)strlen(s);
    for (int i = 0; i < n; i++)
        fill_circle(x + 22 + i * 14, y + 22, 3, C_TEXT);
    if (active) fill_rect(x + 20 + n * 14, y + 13, 2, 18, C_ACCENT);
}

static void draw_password(void) {
    page_bg(2);
    int cx = 72, cy = 236, cw = g_fb.w - 144;
    draw_text(cx, cy - 28, "这台机器每次启动都会用它解锁", C_DIM, &g_font_body);

    card(cx, cy, cw, 330);
    draw_text(cx + 28, cy + 18, "设置登录密码", C_TEXT, HEADF);
    draw_text(cx + 28, cy + 58, "至少 4 位，两次输入要一致。安装完成后第一次启动就要输它。",
              C_DIM, &g_font_body);

    draw_text(cx + 28, cy + 112, "密码", C_DIM, &g_font_body);
    pw_field(cx + 120, cy + 96, cw - 180,
             g_ui.pwstage ? g_ui.pwfirst : g_ui.pw, g_ui.pwstage == 0);

    draw_text(cx + 28, cy + 172, "确认", C_DIM, &g_font_body);
    pw_field(cx + 120, cy + 156, cw - 180,
             g_ui.pwstage ? g_ui.pw : "", g_ui.pwstage == 1);

    if (g_ui.msg[0])
        draw_text(cx + 28, cy + 236, g_ui.msg,
                  strstr(g_ui.msg, "不一致") || strstr(g_ui.msg, "太短") ? C_RED : C_DIM,
                  &g_font_body);
    else
        draw_text(cx + 28, cy + 236, g_ui.pwstage ? "再输入一次"
                                                  : "这个密码会写进硬盘，不是 Live 会话的密码",
                  C_DIM, &g_font_body);

    hint("输入后回车 · Backspace 删除 · Esc 返回");
}

static void draw_install_page(void) {
    page_bg(4);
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
    page_bg(4);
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

    if (g_efi) {
        const char *l4 =
            g_mok_queued == 0 ? "Secure Boot：证书已写入固件，重启后可以直接启动。" :
            g_mok_queued == 1 ? "Secure Boot：重启后在蓝色菜单选 Enroll MOK，确认后选 Reboot。" :
                                "Secure Boot：证书未能写入，可在 MOK 界面手动登记 lyra.cer。";
        u32 lc = g_mok_queued < 0 ? C_AMBER : C_ACCENT;
        draw_text(mid - text_width(l4, &g_font_body) / 2, cy + 306, l4, lc,
                  &g_font_body);
    }

    hint("Enter 立即重启    Esc 留在光盘系统");
}

static void draw_fail(void) {
    page_bg(4);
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
static int g_char;              /* printable character of the last press */

static int wait_key(int fd, int *val) {
#ifdef X11_UI
    (void)fd;
    int k = xui_wait_key(val);
    g_char = xui_char();
    return k;
#else
    static int shift;
    struct input_event ev;
    for (;;) {
        ssize_t n = read(fd, &ev, sizeof ev);
        if (n != (ssize_t)sizeof ev || ev.type != EV_KEY) {
            usleep(6000);
            continue;
        }
        if (ev.code == KEY_LEFTSHIFT || ev.code == KEY_RIGHTSHIFT) {
            shift = ev.value != 0;
            continue;
        }
        if (ev.value == 1 || ev.value == 2) {
            *val = ev.value;
            g_char = ev.value == 1 ? key_char(ev.code, shift) : 0;
            return ev.code;
        }
    }
#endif
}

/* ------------------------------------------------------------------ */
/* installation                                                        */
/* ------------------------------------------------------------------ */
static void repaint(void) {
    switch (g_ui.page) {
    case 0: draw_pick(); break;
    case 1: draw_mode(); break;
    case 2: draw_password(); break;
    case 3: draw_confirm(); break;
    case 4: draw_install_page(); break;
    case 5: draw_done(); break;
    default: draw_fail(); break;
    }
    ui_flush();
}

static void set_step(int i, int st, int pct) {
    g_ui.step = i;
    g_ui.state[i] = st;
    g_ui.pct = pct;
    if (st == 2) dprintf(1, "lyra: install step %d done\n", i);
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


/* ------------------------------------------------------------------ */
/* GPT and FAT32, for the UEFI install                                 */
/* ------------------------------------------------------------------ */

/* An EFI install needs two things the BIOS path never did: a GUID
   partition table, and a FAT32 partition the firmware can read.  There is
   no mkfs.vfat in the initramfs and vfat is not compiled into minimal's
   kernel, so both are written here directly.  Every name on the ESP is
   8.3, which keeps the directory writer to a hundred lines. */

#define ESP_START   2048ULL
#define ESP_SECTORS 131072ULL          /* 64 MiB */
#define GPT_ENTS    128
#define GPT_ENT_SZ  128
#define EFI_SRC     "/usr/share/efi"

static void put16(u8 *p, u32 v) { p[0] = (u8)v; p[1] = (u8)(v >> 8); }
static void put32(u8 *p, u32 v) {
    p[0] = (u8)v; p[1] = (u8)(v >> 8); p[2] = (u8)(v >> 16); p[3] = (u8)(v >> 24);
}

static u32 crc32(const void *buf, size_t n) {
    const u8 *p = buf;
    u32 c = 0xFFFFFFFFu;
    for (size_t i = 0; i < n; i++) {
        c ^= p[i];
        for (int k = 0; k < 8; k++)
            c = (c >> 1) ^ (0xEDB88320u & (0u - (c & 1u)));
    }
    return ~c;
}

static void guid_bytes(const char *s, u8 out[16]) {
    unsigned v[11] = {0};
    sscanf(s, "%8x-%4x-%4x-%2x%2x-%2x%2x%2x%2x%2x%2x",
           &v[0], &v[1], &v[2], &v[3], &v[4],
           &v[5], &v[6], &v[7], &v[8], &v[9], &v[10]);
    out[0] = (u8)v[0]; out[1] = (u8)(v[0] >> 8);
    out[2] = (u8)(v[0] >> 16); out[3] = (u8)(v[0] >> 24);
    out[4] = (u8)v[1]; out[5] = (u8)(v[1] >> 8);
    out[6] = (u8)v[2]; out[7] = (u8)(v[2] >> 8);
    out[8] = (u8)v[3]; out[9] = (u8)v[4];
    out[10] = (u8)v[5]; out[11] = (u8)v[6]; out[12] = (u8)v[7];
    out[13] = (u8)v[8]; out[14] = (u8)v[9]; out[15] = (u8)v[10];
}

static void guid_new(u8 g[16]) {
    static unsigned seed;
    if (!seed) seed = (unsigned)time(NULL) ^ (unsigned)getpid();
    for (int i = 0; i < 16; i++) {
        seed = seed * 1103515245u + 12345u;
        g[i] = (u8)(seed >> 16);
    }
    g[7] = (u8)((g[7] & 0x0F) | 0x40);      /* version 4 */
    g[8] = (u8)((g[8] & 0x3F) | 0x80);
}

typedef struct {
    u8  sig[8];
    u32 rev, hsz, crc, rsv;
    u64 cur, backup, first, last;
    u8  disk[16];
    u64 ent_lba;
    u32 ent_num, ent_sz, ent_crc;
} __attribute__((packed)) GptHdr;

typedef struct {
    u8  type[16], guid[16];
    u64 first, last, attr;
    u16 name[36];
} __attribute__((packed)) GptEnt;

/* 1 MiB of ESP at LBA 2048, then one Linux partition filling the rest.
   The backup entries and header sit in the last 33 sectors, which is what
   a firmware repairing a damaged primary table expects to find. */
static int write_gpt(int fd, unsigned long long total) {
    if (total < ESP_START + ESP_SECTORS + 8192) return -1;
    unsigned long long last = total - 1;
    unsigned long long first_usable = 34, last_usable = last - 33;
    unsigned long long esp_last = ESP_START + ESP_SECTORS - 1;
    unsigned long long lin_first = esp_last + 1;
    if (lin_first % 2048) lin_first += 2048 - lin_first % 2048;
    if (last_usable <= lin_first + 2048) return -1;

    GptEnt *ents = calloc(GPT_ENTS, GPT_ENT_SZ);
    if (!ents) return -1;

    guid_bytes("C12A7328-F81F-11D2-BA4B-00A0C93EC93B", ents[0].type);
    guid_new(ents[0].guid);
    ents[0].first = ESP_START;
    ents[0].last = esp_last;
    const char *en = "EFI System";
    for (int i = 0; en[i] && i < 35; i++) ents[0].name[i] = (u16)en[i];

    guid_bytes("0FC63DAF-8483-4772-8E79-3D69D8477DE4", ents[1].type);
    guid_new(ents[1].guid);
    ents[1].first = lin_first;
    ents[1].last = last_usable;
    const char *ln = "Lyra";
    for (int i = 0; ln[i] && i < 35; i++) ents[1].name[i] = (u16)ln[i];

    u32 ecrc = crc32(ents, GPT_ENTS * GPT_ENT_SZ);
    u8 dg[16];
    guid_new(dg);

    GptHdr h;
    memset(&h, 0, sizeof h);
    memcpy(h.sig, "EFI PART", 8);
    h.rev = 0x00010000; h.hsz = 92;
    h.cur = 1; h.backup = last;
    h.first = first_usable; h.last = last_usable;
    memcpy(h.disk, dg, 16);
    h.ent_lba = 2; h.ent_num = GPT_ENTS; h.ent_sz = GPT_ENT_SZ; h.ent_crc = ecrc;
    h.crc = crc32(&h, 92);

    u8 mbr[512];
    memset(mbr, 0, sizeof mbr);
    mbr[450] = 0xEE;                     /* one protective entry, type 0xEE */
    u32 one = 1;
    u32 cnt = (total - 1 > 0xFFFFFFFFULL) ? 0xFFFFFFFFu : (u32)(total - 1);
    memcpy(mbr + 454, &one, 4);
    memcpy(mbr + 458, &cnt, 4);
    mbr[510] = 0x55; mbr[511] = 0xAA;

    int ok = 1;
    ok &= pwrite(fd, mbr, 512, 0) == 512;
    ok &= pwrite(fd, &h, 92, 512) == 92;
    ok &= pwrite(fd, ents, GPT_ENTS * GPT_ENT_SZ, 1024) == GPT_ENTS * GPT_ENT_SZ;

    GptHdr bh = h;
    bh.cur = last; bh.backup = 1; bh.ent_lba = last - 32;
    bh.crc = 0;
    bh.crc = crc32(&bh, 92);
    ok &= pwrite(fd, ents, GPT_ENTS * GPT_ENT_SZ,
                 (off_t)((last - 32) * 512)) == GPT_ENTS * GPT_ENT_SZ;
    ok &= pwrite(fd, &bh, 92, (off_t)(last * 512)) == 92;

    free(ents);
    return ok ? 0 : -1;
}

/* ---- FAT32 ---- */

typedef struct {
    int fd;
    u32 start, sectors;
    u32 reserved, fats, fat_sz, spc;
    u32 clusters, next;
} Fat;

static u64 fat_cluster_off(Fat *f, u32 cl) {
    u64 sec = f->start + f->reserved + (u64)f->fats * f->fat_sz
            + (u64)(cl - 2) * f->spc;
    return sec * 512;
}

static void fat_set(Fat *f, u32 cl, u32 val) {
    u8 b[4] = { (u8)val, (u8)(val >> 8), (u8)(val >> 16), (u8)(val >> 24) };
    u64 o1 = (u64)f->start * 512 + (u64)f->reserved * 512 + (u64)cl * 4;
    u64 o2 = o1 + (u64)f->fat_sz * 512;
    (void)!pwrite(f->fd, b, 4, (off_t)o1);
    (void)!pwrite(f->fd, b, 4, (off_t)o2);
}

static u32 fat_alloc(Fat *f) {
    u32 c = f->next++;
    if (c >= f->clusters + 2) return 0;
    fat_set(f, c, 0x0FFFFFFFu);
    return c;
}

static int fat_format(Fat *f, int fd, u32 start, u32 sectors) {
    f->fd = fd; f->start = start; f->sectors = sectors;
    f->reserved = 32; f->fats = 2; f->spc = 1;
    u32 fat_sz = 1024;
    f->clusters = 0;
    for (int i = 0; i < 6; i++) {
        u32 data = sectors - f->reserved - f->fats * fat_sz;
        u32 cl = data / f->spc;
        u32 need = ((cl + 2) * 4 + 511) / 512;
        if (need <= fat_sz) { f->clusters = cl; break; }
        fat_sz = (need + 7) & ~7u;
    }
    if (!f->clusters) return -1;
    f->fat_sz = fat_sz;
    f->next = 3;

    u8 sec[512];
    memset(sec, 0, sizeof sec);
    sec[0] = 0xEB; sec[1] = 0x58; sec[2] = 0x90;
    memcpy(sec + 3, "LYRA    ", 8);
    put16(sec + 11, 512);
    sec[13] = 1;
    put16(sec + 14, f->reserved);
    sec[16] = (u8)f->fats;
    sec[21] = 0xF8;
    put16(sec + 24, 32);
    put16(sec + 26, 64);
    put32(sec + 28, start);
    put32(sec + 32, sectors);
    put32(sec + 36, fat_sz);
    put32(sec + 44, 2);
    put16(sec + 48, 1);
    put16(sec + 50, 6);
    sec[54] = 0x80;
    sec[56] = 0x29;
    put32(sec + 57, 0x4C595241u);
    memcpy(sec + 71, "LYRAEFI    ", 11);
    memcpy(sec + 82, "FAT32   ", 8);
    sec[510] = 0x55; sec[511] = 0xAA;

    int ok = 1;
    ok &= pwrite(fd, sec, 512, (off_t)start * 512) == 512;
    ok &= pwrite(fd, sec, 512, (off_t)(start + 6) * 512) == 512;

    memset(sec, 0, sizeof sec);
    put32(sec, 0x41615252u);
    put32(sec + 484, 0x61417272u);
    put32(sec + 488, f->clusters);
    put32(sec + 492, 3);
    sec[510] = 0x55; sec[511] = 0xAA;
    ok &= pwrite(fd, sec, 512, (off_t)(start + 1) * 512) == 512;

    u8 fat3[12];
    put32(fat3, 0x0FFFFFF8u);
    put32(fat3 + 4, 0x0FFFFFFFu);
    put32(fat3 + 8, 0x0FFFFFFFu);
    ok &= pwrite(fd, fat3, 12, (off_t)(start + f->reserved) * 512) == 12;
    ok &= pwrite(fd, fat3, 12,
                 (off_t)(start + f->reserved + f->fat_sz) * 512) == 12;

    u8 zero[512];
    memset(zero, 0, sizeof zero);
    ok &= pwrite(fd, zero, 512, (off_t)fat_cluster_off(f, 2)) == 512;
    return ok ? 0 : -1;
}

static void fat_short(const char *name, u8 out[11]) {
    memset(out, ' ', 11);
    const char *dot = strrchr(name, '.');
    int nl = dot ? (int)(dot - name) : (int)strlen(name);
    for (int i = 0; i < nl && i < 8; i++) {
        char c = name[i];
        out[i] = (u8)(c >= 'a' && c <= 'z' ? c - 32 : c);
    }
    if (dot) {
        for (int i = 0; i < 3 && dot[1 + i]; i++) {
            char c = dot[1 + i];
            out[8 + i] = (u8)(c >= 'a' && c <= 'z' ? c - 32 : c);
        }
    }
}

static int fat_dir_put(Fat *f, u32 dir, int idx, const char *name, u8 attr,
                       u32 first, u32 size) {
    u8 e[32];
    memset(e, 0, sizeof e);
    fat_short(name, e);
    e[11] = attr;
    u16 d = (u16)(((2026 - 1980) << 9) | (1 << 5) | 1);
    e[16] = (u8)d; e[17] = (u8)(d >> 8);
    e[18] = (u8)d; e[19] = (u8)(d >> 8);
    e[24] = (u8)d; e[25] = (u8)(d >> 8);
    e[20] = (u8)(first >> 16); e[21] = (u8)(first >> 24);
    e[26] = (u8)first; e[27] = (u8)(first >> 8);
    put32(e + 28, size);
    return pwrite(f->fd, e, 32,
                  (off_t)(fat_cluster_off(f, dir) + (u64)idx * 32)) == 32 ? 0 : -1;
}

static int fat_slot(Fat *f, u32 dir) {
    u8 e[32];
    for (int i = 0; i < 16; i++) {
        if (pread(f->fd, e, 32,
                  (off_t)(fat_cluster_off(f, dir) + (u64)i * 32)) != 32) return i;
        if (e[0] == 0 || e[0] == 0xE5) return i;
    }
    return 16;
}

static u32 fat_mkdir(Fat *f, u32 parent, const char *name) {
    u32 cl = fat_alloc(f);
    if (!cl) return 0;
    u8 zero[512];
    memset(zero, 0, sizeof zero);
    (void)!pwrite(f->fd, zero, 512, (off_t)fat_cluster_off(f, cl));
    fat_dir_put(f, cl, 0, ".", 0x10, cl, 0);
    fat_dir_put(f, cl, 1, "..", 0x10, parent, 0);
    int idx = fat_slot(f, parent);
    if (idx >= 16) return 0;
    fat_dir_put(f, parent, idx, name, 0x10, cl, 0);
    return cl;
}

static int fat_write(Fat *f, u32 dir, const char *name,
                     const void *data, size_t len) {
    u32 first = fat_alloc(f);
    if (!first) return -1;
    u32 cur = first;
    const u8 *p = data;
    size_t left = len;
    do {
        size_t n = left > 512 ? 512 : left;
        if (pwrite(f->fd, p, n, (off_t)fat_cluster_off(f, cur)) != (ssize_t)n)
            return -1;
        p += n;
        left -= n;
        if (left > 0) {
            u32 nx = fat_alloc(f);
            if (!nx) return -1;
            fat_set(f, cur, nx);
            cur = nx;
        } else {
            fat_set(f, cur, 0x0FFFFFFFu);
        }
    } while (left > 0);
    int idx = fat_slot(f, dir);
    if (idx >= 16) return -1;
    return fat_dir_put(f, dir, idx, name, 0x20, first, (u32)len);
}

static u8 *slurp(const char *path, size_t *out) {
    int fd = open(path, O_RDONLY);
    if (fd < 0) return NULL;
    struct stat st;
    if (fstat(fd, &st) != 0 || st.st_size <= 0) { close(fd); return NULL; }
    u8 *p = malloc((size_t)st.st_size);
    if (!p) { close(fd); return NULL; }
    ssize_t n = read(fd, p, (size_t)st.st_size);
    close(fd);
    if (n != st.st_size) { free(p); return NULL; }
    *out = (size_t)n;
    return p;
}

/* shim -> grub -> kernel.  shim loads the grub next to it; Canonical's
   GRUB has /EFI/ubuntu baked in as its prefix, so the config goes there as
   well as next to shim.  The kernel and initramfs stay on the ext2
   partition and are found by looking for /boot/vmlinuz, which also
   survives the disk changing names between the installer and the reboot. */
static int write_esp(int fd, const char *cfg, size_t cfg_len) {
    Fat f;
    if (fat_format(&f, fd, (u32)ESP_START, (u32)ESP_SECTORS) != 0) return -1;

    u8 lab[32];
    memset(lab, ' ', 11);
    memcpy(lab, "LYRAEFI", 7);
    lab[11] = 0x08;
    (void)!pwrite(fd, lab, 32, (off_t)fat_cluster_off(&f, 2));

    u32 efi = fat_mkdir(&f, 2, "EFI");
    u32 boot = efi ? fat_mkdir(&f, efi, "BOOT") : 0;
    u32 ubuntu = efi ? fat_mkdir(&f, efi, "UBUNTU") : 0;
    if (!efi || !boot || !ubuntu) return -1;

    static const struct { const char *src, *name; int ubuntu_too; } files[] = {
        { EFI_SRC "/BOOTX64.EFI", "BOOTX64.EFI", 0 },
        { EFI_SRC "/grubx64.efi", "GRUBX64.EFI", 0 },
        { EFI_SRC "/mmx64.efi",   "MMX64.EFI",   0 },
        { EFI_SRC "/lyra.cer",    "LYRA.CER",    0 },
    };
    for (size_t i = 0; i < ARRAY_LEN(files); i++) {
        size_t n = 0;
        u8 *p = slurp(files[i].src, &n);
        if (!p) {
            snprintf(g_ui.msg, sizeof g_ui.msg, "缺少 %s", files[i].src);
            return -1;
        }
        int r = fat_write(&f, boot, files[i].name, p, n);
        free(p);
        if (r != 0) return -1;
    }
    if (fat_write(&f, ubuntu, "GRUB.CFG", cfg, cfg_len) != 0) return -1;
    if (fat_write(&f, boot, "GRUB.CFG", cfg, cfg_len) != 0) return -1;
    fsync(fd);
    return 0;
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
    return mknod(g_part, S_IFBLK | 0600, makedev(maj, min + (g_efi ? 2 : 1)));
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

/* Everything the chosen mode installs, plus whatever the live session
   already installed: somebody who added five things and then installed the
   system should not have to add them a second time. */
static void list_add(char *out, size_t n, const char *name) {
    if (!name[0] || strstr(out, name)) return;
    size_t l = strlen(out);
    if (l && l + 1 < n) { out[l++] = ' '; out[l] = 0; }
    if (l + strlen(name) < n) strcat(out, name);
}

/* the catalogue on the live disc is a task list: names the user picked,
   waiting for this moment.  Terminal installs are carried too, so both
   roads end with the same set on disk. */
static int want_count(void) {
    FILE *f = fopen("/var/lib/lyrapkg/want", "r");
    if (!f) return 0;
    char b[64];
    int n = 0;
    while (fgets(b, sizeof b, f))
        if (b[0] && b[0] != '\n') n++;
    fclose(f);
    return n;
}

static void component_list(char *out, size_t n) {
    snprintf(out, n, "%s", MODE_LIST[g_ui.mode]);

    FILE *w = fopen("/var/lib/lyrapkg/want", "r");
    if (w) {
        char line[64];
        while (fgets(line, sizeof line, w)) {
            char *nl = strchr(line, '\n');
            if (nl) *nl = 0;
            list_add(out, n, line);
        }
        fclose(w);
    }

    DIR *d = opendir("/var/lib/lyrapkg/installed");
    if (!d) return;
    struct dirent *e;
    while ((e = readdir(d))) {
        if (e->d_name[0] == '.' || strstr(e->d_name, ".files")) continue;
        list_add(out, n, e->d_name);
    }
    closedir(d);
}

/* ------------------------------------------------------------------ */
/* MOK: make the firmware trust the kernel we just installed           */
/* ------------------------------------------------------------------ */
/* The ESP carries lyra.cer, but a certificate in a file is not trust.
   The firmware only believes MokList, and the supported way to add to it
   from an OS is a MokNew request: shim sees the variable before it loads
   GRUB, starts MokManager, and the person at the keyboard says yes once.

   Writing MokList directly would skip that prompt, and it does not work:
   efivarfs creates new variables with NV|BS|RT, shim deletes any MokList
   that carries the runtime bit, and the write comes back EINVAL.

   MokNew is a UEFI signature database: a 28-byte EFI_SIGNATURE_LIST
   header, then one EFI_SIGNATURE_DATA (owner GUID + DER certificate).
   efivarfs prefixes the value with its 4 attribute bytes, which is also
   how the attributes are set.

   MokTimeout=-1 turns off MokManager's "press any key" countdown: on
   some firmware that countdown returns at once and the menu is gone
   before anyone can read it. */

static const u8 SHIM_GUID[16] = {
    0x50, 0xab, 0x5d, 0x60, 0x46, 0xe0, 0x00, 0x43,
    0xab, 0xb6, 0x3d, 0xd8, 0x10, 0xdd, 0x8b, 0x23
};
static const u8 X509_GUID[16] = {
    0xa1, 0x59, 0xc0, 0xa5, 0xe4, 0x94, 0xa7, 0x4a,
    0x87, 0xb5, 0xab, 0x15, 0x5c, 0x2b, 0xf0, 0x72
};

#define MOK_DIR  "/sys/firmware/efi/efivars"
#define MOK_NEW  MOK_DIR "/MokNew-605dab50-e046-4300-abb6-3dd810dd8b23"
#define MOK_LIST MOK_DIR "/MokList-605dab50-e046-4300-abb6-3dd810dd8b23"

static size_t sig_list(u8 *p, const u8 *cert, size_t n) {
    memcpy(p, X509_GUID, 16);            /* EFI_CERT_X509_GUID */
    put32(p + 16, (u32)(28 + 16 + n));   /* SignatureListSize */
    put32(p + 20, 0);                    /* SignatureHeaderSize */
    put32(p + 24, (u32)(16 + n));        /* SignatureSize */
    memcpy(p + 28, SHIM_GUID, 16);       /* owner: shim's own namespace */
    memcpy(p + 44, cert, n);
    return 28 + 16 + n;
}

/* already in the permanent list?  MokList holds the same signature
   database layout, so the DER bytes appear verbatim. */
static int mok_enrolled(const u8 *cert, size_t n) {
    size_t len = 0;
    u8 *p = slurp(MOK_LIST, &len);
    if (!p) return 0;
    int hit = 0;
    for (size_t i = 4; i + n <= len && !hit; i++)
        hit = memcmp(p + i, cert, n) == 0;
    free(p);
    return hit;
}

static int write_var(const char *path, const u8 *v, size_t len) {
    int fd = open(path, O_WRONLY | O_CREAT | O_TRUNC, 0644);
    if (fd < 0) { dprintf(1, "mok: open %s: %s\n", path, strerror(errno)); return -1; }
    ssize_t w = write(fd, v, len);
    if (w != (ssize_t)len) dprintf(1, "mok: write %s: %zd %s\n", path, w, strerror(errno));
    close(fd);
    return w == (ssize_t)len ? 0 : -1;
}

/* returns 0 already trusted, 1 queued for one confirmation, -1 failed */
static int mok_install(const char *cer) {
    size_t n = 0;
    u8 *cert = slurp(cer, &n);
    if (!cert || n < 64 || n > 8192) { free(cert); return -1; }

    if (mount("efivarfs", MOK_DIR, "efivarfs", 0, NULL) != 0 && errno != EBUSY)
        dprintf(1, "mok: mount: %s\n", strerror(errno));
    if (mok_enrolled(cert, n)) { free(cert); return 0; }

    size_t list = 28 + 16 + n;
    u8 *b = calloc(1, 4 + list);
    if (!b) { free(cert); return -1; }
    put32(b, 0x7);                       /* NV | boot service | runtime */
    sig_list(b + 4, cert, n);
    int rc = write_var(MOK_NEW, b, 4 + list);
    free(b);
    free(cert);
    if (rc != 0) return -1;

    /* MokManager's "press any key" countdown reads ConIn, and on machines
       where that returns immediately the menu is gone before anyone sees
       it.  -1 means "no countdown": the menu waits for a decision. */
    u8 t[8] = { 7, 0, 0, 0, 0xff, 0xff, 0xff, 0xff };
    (void)write_var(MOK_DIR "/MokTimeout-605dab50-e046-4300-abb6-3dd810dd8b23",
                    t, sizeof t);
    return 1;
}

static int install(const char *src_dir) {
    snprintf(g_dev, sizeof g_dev, "/dev/%s", g_disks[g_ui.sel].name);
    g_start_sectors = g_disks[g_ui.sel].sectors;

    /* ---- 1. partition table ---- */
    set_step(0, 1, -1);
    int dfd = open(g_dev, O_RDWR);
    if (dfd < 0) {
        snprintf(g_ui.msg, sizeof g_ui.msg, "打不开 %s（%s）", g_dev, strerror(errno));
        return -1;
    }
    if (g_efi) {
        /* GPT: protective MBR, primary table at LBA 1, backup at the end */
        if (write_gpt(dfd, g_start_sectors) != 0) {
            strcpy(g_ui.msg, "写 GPT 失败：磁盘太小或不可写");
            close(dfd);
            return -1;
        }
        g_part_start = ESP_START + ESP_SECTORS;
        if (g_part_start % 2048) g_part_start += 2048 - g_part_start % 2048;
        if (g_part_start + 4096 >= g_start_sectors) {
            strcpy(g_ui.msg, "磁盘太小，放不下 64 MB 的 ESP 和数据分区");
            close(dfd);
            return -1;
        }
        snprintf(g_part, sizeof g_part, "%s2", g_dev);
    } else {
        if (write_boot_area(dfd, src_dir) != 0) {
            snprintf(g_ui.msg, sizeof g_ui.msg, "写入引导记录失败（%s）", strerror(errno));
            close(dfd);
            return -1;
        }
        g_part_start = PART_LBA;
        snprintf(g_part, sizeof g_part, "%s1", g_dev);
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
        snprintf(g_ui.msg, sizeof g_ui.msg, "分区节点 %s 没有出现，磁盘可能不支持", g_part);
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
    snprintf(s, sizeof s, "%s/boot/initramfs.cpio.gz", src_dir);
    snprintf(d, sizeof d, "%s/boot/initramfs.cpio.gz", MOUNT_DST);
    if (copy_file(s, d, 3) != 0) { umount(MOUNT_DST); return -1; }
    set_step(2, 2, 100);

    /* ---- 3. the system tree itself ---- */
    set_step(3, 1, -1);
    {
        char cmd[600];
        snprintf(cmd, sizeof cmd,
            "cd " MOUNT_DST " && /bin/gzip -dc %s/boot/initramfs.cpio.gz "
            "> /tmp/root.cpio && /bin/cpio -idmu < /tmp/root.cpio", src_dir);
        dprintf(1, "extract: %s\n", cmd);
        int rc = system(cmd);
        dprintf(1, "extract rc=%d\n", rc);
        if (rc != 0 || access(MOUNT_DST "/init", X_OK) != 0) {
            snprintf(g_ui.msg, sizeof g_ui.msg, "展开系统文件失败");
            umount(MOUNT_DST);
            return -1;
        }
    }
    set_step(3, 2, 100);

    /* ---- 4. components, catalogue, account ---- */
    set_step(4, 1, -1);
    {
        char list[512];
        component_list(list, sizeof list);
        char cmd[4096];
        snprintf(cmd, sizeof cmd,
            "mkdir -p " MOUNT_DST "/repo/pkgs " MOUNT_DST "/var/lib/lyrapkg/installed "
            MOUNT_DST "/usr/share/app " MOUNT_DST "/etc/lyra && "
            "cp %s/repo/index " MOUNT_DST "/repo/index && "
            "cp %s/repo/index " MOUNT_DST "/var/lib/lyrapkg/index && "
            "cp %s/repo/pkgs/*.lpkg " MOUNT_DST "/repo/pkgs/ 2>/dev/null; "
            "for c in %s; do "
            "  set -- %s/repo/pkgs/$c-*.lpkg; "
            "  [ -f \"$1\" ] || set -- %s/repo/pkgs/$c-*.tar.gz; "
            "  [ -f \"$1\" ] || continue; "
            "  tar xzf \"$1\" -C " MOUNT_DST " || exit 1; "
            "  tar tzf \"$1\" > " MOUNT_DST "/var/lib/lyrapkg/installed/$c.files; "
            "  : > " MOUNT_DST "/var/lib/lyrapkg/installed/$c; "
            "  e=; t=cli; "
            "  if [ -f " MOUNT_DST "/usr/share/lyrapkg/$c.manifest ]; then "
            "    e=$(sed -n 's/^entry=//p' " MOUNT_DST "/usr/share/lyrapkg/$c.manifest); "
            "    t=$(sed -n 's/^type=//p' " MOUNT_DST "/usr/share/lyrapkg/$c.manifest); "
            "    [ -n \"$t\" ] || t=cli; "
            "  else case $c in nano) e=/bin/nano; t=tui;; sqlite) e=/bin/sqlite3; t=tui;; "
            "    lua) e=/bin/lua; t=cli;; tcc) e=/bin/tcc; t=cli;; dropbear) e=/bin/dropbear; t=cli;; "
            "    *) e=; t=cli;; esac; fi; "
            "  [ -n \"$e\" ] && printf '%%s\\n%%s\\ntype=%%s\\n' \"$c\" \"$e\" \"$t\" "
            "> " MOUNT_DST "/usr/share/app/$c.entry; "
            "done; "
            "printf 'lyra:%%s\\n' '%s' > " MOUNT_DST "/etc/lyra/shadow && "
            "chmod 600 " MOUNT_DST "/etc/lyra/shadow && "
            ": > " MOUNT_DST "/etc/lyra/root",
            src_dir, src_dir, src_dir, list, src_dir, src_dir, g_pw_hash);
        if (system(cmd) != 0) {
            snprintf(g_ui.msg, sizeof g_ui.msg, "安装组件或写入账户失败");
            umount(MOUNT_DST);
            return -1;
        }
    }
    set_step(4, 2, 100);

    /* ---- 6. boot config ---- */
    set_step(5, 1, -1);
    /* The skin travels with the disk.  It is 384 KB and makes the installed
       menu look like the disc's; if the copy fails the config below simply
       omits the theme lines and GRUB falls back to its text menu. */
    int have_theme = 0;
    snprintf(s, sizeof s, "%s/boot/grub/themes/lyra", src_dir);
    snprintf(d, sizeof d, "%s/boot/grub/themes/lyra", MOUNT_DST);
    if (access(s, R_OK) == 0 && copy_tree(s, d) == 0) have_theme = 1;

    char cfg[2048];
    if (g_efi) {
        /* shim -> GRUB -> kernel.  root is found by the file it must load,
           not by (hd0,2): the disk that is hd0 while installing may be
           hd1 after the reboot. */
        snprintf(cfg, sizeof cfg,
            "set timeout=2\n"
            "set timeout_style=menu\n"
            "set default=0\n"
            "insmod part_gpt\n"
            "insmod ext2\n"
            "insmod search\n"
            "search --no-floppy --file --set=root /boot/vmlinuz\n"
            "menuentry \"Lyra " LYRA_VERSION "\" {\n"
            "    set gfxpayload=1024x768x32\n"
            "    linux /boot/vmlinuz console=ttyS0,115200 quiet loglevel=3"
            " vt.global_cursor_default=0 lyra.root=auto\n"
            "    initrd /boot/initramfs.cpio.gz\n"
            "}\n");
    } else {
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
        snprintf(cfg, sizeof cfg,
            "set timeout=2\n"
            "set timeout_style=menu\n"
            "set default=0\n"
            "%s"
            "menuentry \"Lyra " LYRA_VERSION "\" {\n"
            "    set gfxpayload=1024x768x32\n"
            "    linux /boot/vmlinuz console=ttyS0,115200 quiet loglevel=3"
            " vt.global_cursor_default=0 lyra.root=auto\n"
            "    initrd /boot/initramfs.cpio.gz\n"
            "}\n",
            theme_cfg);
    }

    snprintf(d, sizeof d, "%s/boot/grub/grub.cfg", MOUNT_DST);
    int fd = open(d, O_WRONLY | O_CREAT | O_TRUNC, 0644);
    if (fd < 0) {
        snprintf(g_ui.msg, sizeof g_ui.msg, "写 grub.cfg 失败（%s）", strerror(errno));
        umount(MOUNT_DST);
        return -1;
    }
    if (write(fd, cfg, strlen(cfg)) != (ssize_t)strlen(cfg)) {
        close(fd);
        snprintf(g_ui.msg, sizeof g_ui.msg, "写 grub.cfg 失败（%s）", strerror(errno));
        umount(MOUNT_DST);
        return -1;
    }
    fsync(fd);
    close(fd);

    sync();
    umount(MOUNT_DST);

    /* The ESP is written last: at this point the component and user
       archives exist, so the config embedded there names real files. */
    if (g_efi) {
        int dev = open(g_dev, O_RDWR);
        if (dev < 0) {
            snprintf(g_ui.msg, sizeof g_ui.msg, "写 ESP 时打不开 %s", g_dev);
            return -1;
        }
        if (write_esp(dev, cfg, strlen(cfg)) != 0) {
            if (!g_ui.msg[0]) strcpy(g_ui.msg, "写 ESP 失败：缺文件或磁盘写保护");
            close(dev);
            return -1;
        }
        fsync(dev);
        close(dev);

        /* The disk is bootable either way; this only decides whether the
           first Secure Boot boot stops at a prompt or at GRUB. */
        g_mok_queued = mok_install(EFI_SRC "/lyra.cer");
    }
    set_step(5, 2, 100);
    dprintf(1, "lyra: install done\n");
    return 0;
}

/* ------------------------------------------------------------------ */
/* entry point                                                         */
/* ------------------------------------------------------------------ */
int installer_run(int kbd) {
    memset(&g_ui, 0, sizeof g_ui);
    g_efi = access("/sys/firmware/efi", F_OK) == 0;
    g_ui.page = 0;
    g_pw_hash[0] = 0;

#ifndef X11_UI
    if (kbd < 0) {
        snprintf(g_ui.msg, sizeof g_ui.msg, "找不到键盘设备，无法操作安装器");
        g_ui.page = 6;
        repaint();
        return -1;
    }
#else
    (void)kbd;
#endif
    if (scan_disks() == 0) {
        snprintf(g_ui.msg, sizeof g_ui.msg, "没有找到可安装的磁盘");
        g_ui.page = 6;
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
            else if (k == KEY_ENTER && press) {
                if (g_disks[g_ui.sel].bytes < 512ULL * 1024 * 1024)
                    continue;          /* the page already says why */
                g_ui.page = 1;
            } else if (k == KEY_ESC && press) {
                if (cd_ok) umount(MOUNT_SRC);
                return -1;
            }
        } else if (g_ui.page == 1) {
            if (k == KEY_UP && press) g_ui.mode = (g_ui.mode + 2) % 3;
            else if (k == KEY_DOWN && press) g_ui.mode = (g_ui.mode + 1) % 3;
            else if (k == KEY_ESC && press) g_ui.page = 0;
            else if (k == KEY_ENTER && press) {
                g_ui.page = 2;
                g_ui.pwlen = 0; g_ui.pw[0] = 0;
                g_ui.pwfirst[0] = 0; g_ui.pwstage = 0; g_ui.msg[0] = 0;
            }
        } else if (g_ui.page == 2) {
            if (k == KEY_ESC && press) {
                g_ui.page = 1;
                g_ui.msg[0] = 0;
            } else if (k == KEY_BACKSPACE && press) {
                if (g_ui.pwlen > 0) g_ui.pw[--g_ui.pwlen] = 0;
            } else if (k == KEY_ENTER && press) {
                if (g_ui.pwstage == 0) {
                    if (g_ui.pwlen < 4) {
                        snprintf(g_ui.msg, sizeof g_ui.msg, "太短了 · 至少 4 位");
                        g_ui.pwlen = 0; g_ui.pw[0] = 0;
                    } else {
                        memcpy(g_ui.pwfirst, g_ui.pw, sizeof g_ui.pwfirst);
                        g_ui.pwlen = 0; g_ui.pw[0] = 0;
                        g_ui.pwstage = 1;
                        snprintf(g_ui.msg, sizeof g_ui.msg, "再输入一次");
                    }
                } else if (strcmp(g_ui.pw, g_ui.pwfirst)) {
                    g_ui.pwstage = 0;
                    g_ui.pwlen = 0; g_ui.pw[0] = 0; g_ui.pwfirst[0] = 0;
                    snprintf(g_ui.msg, sizeof g_ui.msg, "两次不一致 · 重新设置");
                } else {
                    char buf[64];
                    snprintf(buf, sizeof buf, "lyra:%s", g_ui.pw);
                    sha256_hex(buf, g_pw_hash);
                    g_ui.msg[0] = 0;
                    g_ui.page = 3;
                }
            } else if (press && g_char >= 32 && g_char < 127 &&
                       g_ui.pwlen < (int)sizeof g_ui.pw - 1) {
                g_ui.pw[g_ui.pwlen++] = (char)g_char;
                g_ui.pw[g_ui.pwlen] = 0;
            }
        } else if (g_ui.page == 3) {
            if (k == KEY_ESC && press) g_ui.page = 2;
            else if (k == KEY_ENTER && press) {
                if (!cd_ok) {
                    snprintf(g_ui.msg, sizeof g_ui.msg,
                             "挂载不了光盘 /dev/sr0，安装文件读不到");
                    g_ui.page = 6;
                    continue;
                }
                if (!g_pw_hash[0]) {       /* belt and braces */
                    snprintf(g_ui.msg, sizeof g_ui.msg, "密码没有设置");
                    g_ui.page = 2;
                    continue;
                }
                g_ui.page = 4;
                memset(g_ui.state, 0, sizeof g_ui.state);
                g_ui.pct = -1;
                g_ui.msg[0] = 0;
                repaint();
                if (install(MOUNT_SRC) == 0) {
                    g_ui.page = 5;
                } else {
                    for (int i = 0; i < 6; i++)
                        if (g_ui.state[i] == 1) g_ui.state[i] = 3;
                    g_ui.page = 6;
                }
                if (cd_ok) { umount(MOUNT_SRC); cd_ok = 0; }
            }
        } else if (g_ui.page == 5) {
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
