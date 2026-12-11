/* SPDX-License-Identifier: MIT */
/* store.c - the component catalogue.
 *
 * The base system stays the base system: nothing here is installed until the
 * user asks for it.  The five components we build and test get Chinese copy
 * compiled in (the font atlas has to contain the glyphs); anything else the
 * repository happens to carry is listed by the name and the description in
 * its index, so adding a package to the repository is enough to make it
 * appear here.  Nothing in this file decides what exists.
 *
 * On an installed system Enter installs now and R removes; lyrapkg does the
 * actual work.  On the live disc Enter only writes a line to
 * /var/lib/lyrapkg/want - a task list the installer reads when it lays the
 * system down.  Nothing is unpacked into the live RAM: the disc's / is
 * memory, and "select" and "install" are two different moments.
 */
#include "types.h"
#include "fb.h"
#include "font.h"
#include "icons.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <linux/input.h>

#ifdef X11_UI
#include "xui.h"
#define ui_flush() xui_flush()
#else
#define ui_flush() fb_flush()
#endif

#ifdef FONT_LEAN
#define HEADF (&g_font_body)
#else
#define HEADF (&g_font_head)
#endif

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

typedef struct {
    char name[24];
    char label[48];
    char cat[16];
    char desc[96];
    char ver[24];
    unsigned long bytes;
    int known;              /* the repository lists it */
    int installed;
} Item;

#define MAX_ITEMS 32

/* order matters: the five we ship first, then whatever the index adds */
static const Item SEED[] = {
    { "nano",     "编辑器",  "编辑", "文本编辑器 · 语法高亮 · 快捷键提示", "", 0, 0, 0 },
    { "lua",      "Lua",     "开发", "Lua 5.4 解释器 · 写小工具和配置", "", 0, 0, 0 },
    { "sqlite",   "数据库",  "开发", "SQLite 命令行 · 单文件数据库", "", 0, 0, 0 },
    { "tcc",      "编译器",  "开发", "TCC · 在这台机器上直接编译 C", "", 0, 0, 0 },
    { "dropbear", "远程登录", "网络", "SSH 服务端与客户端 · 免装 openssh", "", 0, 0, 0 },
};

static Item item[MAX_ITEMS];
static int  nitems;

static int  sel, top, status_kind;
static char status[160];



/* ------------------------------------------------------------------ */
static void seed_items(void) {
    nitems = (int)(sizeof SEED / sizeof SEED[0]);
    for (int i = 0; i < nitems; i++) item[i] = SEED[i];
}

static void read_index(void) {
    memset(item, 0, sizeof item);
    seed_items();
    FILE *f = fopen("/var/lib/lyrapkg/index", "r");
    if (!f) return;
    char line[512];
    while (fgets(line, sizeof line, f)) {
        char *nl = strchr(line, '\n');
        if (nl) *nl = 0;
        char *p = line;
        char *fields[6];
        int n = 0;
        while (n < 6) {
            fields[n++] = p;
            char *bar = strchr(p, '|');
            if (!bar) break;
            *bar = 0;
            p = bar + 1;
        }
        if (n < 3) continue;
        int slot = -1;
        for (int i = 0; i < nitems; i++)
            if (!strcmp(item[i].name, fields[0])) { slot = i; break; }
        if (slot < 0) {
            if (nitems >= MAX_ITEMS) continue;   /* a page, not a database */
            slot = nitems++;
            memset(&item[slot], 0, sizeof item[slot]);
            snprintf(item[slot].name, sizeof item[slot].name, "%s", fields[0]);
            snprintf(item[slot].label, sizeof item[slot].label, "%s", fields[0]);
            if (n > 4) snprintf(item[slot].cat, sizeof item[slot].cat, "%s", fields[4]);
            if (n > 5) snprintf(item[slot].desc, sizeof item[slot].desc, "%s", fields[5]);
            if (!item[slot].desc[0])
                snprintf(item[slot].desc, sizeof item[slot].desc, "来自组件仓库");
        }
        item[slot].known = 1;
        snprintf(item[slot].ver, sizeof item[slot].ver, "%s", fields[1]);
        item[slot].bytes = strtoul(fields[2], NULL, 10);
    }
    fclose(f);
}

static void scan_installed(void) {
    char p[160];
    for (int i = 0; i < nitems; i++) {
        snprintf(p, sizeof p, "/var/lib/lyrapkg/installed/%s", item[i].name);
        item[i].installed = access(p, F_OK) == 0;
    }
}

/* The live catalogue is a shopping list, not a package manager.  One name
   per line; the installer copies the list into the target and unpacks the
   packages there. */
#define WANT_FILE "/var/lib/lyrapkg/want"

static int want[MAX_ITEMS];

static void want_load(void) {
    memset(want, 0, sizeof want);
    FILE *f = fopen(WANT_FILE, "r");
    if (!f) return;
    char line[64];
    while (fgets(line, sizeof line, f)) {
        char *nl = strchr(line, '\n');
        if (nl) *nl = 0;
        if (!line[0]) continue;
        for (int i = 0; i < nitems; i++)
            if (!strcmp(item[i].name, line)) { want[i] = 1; break; }
    }
    fclose(f);
}

static void want_save(void) {
    mkdir("/var/lib/lyrapkg", 0755);
    FILE *f = fopen(WANT_FILE, "w");
    if (!f) return;
    for (int i = 0; i < nitems; i++)
        if (want[i]) fprintf(f, "%s\n", item[i].name);
    fclose(f);
}

static int want_count(void) {
    int n = 0;
    for (int i = 0; i < nitems; i++) n += want[i];
    return n;
}

static void human(unsigned long b, char *out, int n) {
    if (!b) { snprintf(out, n, "—"); return; }
    if (b >= 1048576) snprintf(out, n, "%.1f MB", (double)b / 1048576.0);
    else if (b >= 1024) snprintf(out, n, "%lu KB", b / 1024);
    else snprintf(out, n, "%lu B", b);
}

static void card(int x, int y, int w, int h, int r) {
    fill_round_alpha(x + 2, y + 8, w, h, r, rgb(0, 0, 0), 90);
    fill_round(x, y, w, h, r, C_PANEL);
    stroke_round(x, y, w, h, r, C_LINE, 255);
}

static void hint(const char *s) {
    int w = text_width(s, &g_font_body);
    draw_text((g_fb.w - w) / 2, g_fb.h - 40, s, C_DIM, &g_font_body);
}

static void dots(int x, int y) {
    fill_round(x, y, 11, 11, 6, rgb(235, 96, 92));
    fill_round(x + 18, y, 11, 11, 6, rgb(232, 178, 74));
    fill_round(x + 36, y, 11, 11, 6, rgb(96, 190, 108));
}

/* A live session is honest about itself: the root is RAM, so anything
   installed here lasts until the power goes off.  On an installed system
   the same page writes to ext2 and says so. */
static int on_disk(void) {
    FILE *f = fopen("/proc/cmdline", "r");
    if (!f) return 0;
    char b[1024];
    int hit = 0;
    if (fgets(b, sizeof b, f)) hit = strstr(b, "lyra.root=") != NULL;
    fclose(f);
    return hit;
}

static void draw_page(void) {
    fb_clear(C_BG);
    dots(24, 19);
    draw_text(90, 13, "Lyra 组件目录", C_TEXT, &g_font_body);
    draw_text(72, 64, "按需安装", C_TEXT, HEADF);
    if (on_disk())
        draw_text(72, 112, "系统本体不包括这些程序 · Enter 立即装到磁盘，R 移除",
                  C_DIM, &g_font_body);
    else
        draw_text(72, 112, "系统本体不包括这些程序 · Enter 加入安装任务，装系统时写进硬盘",
                  C_DIM, &g_font_body);
    if (on_disk())
        draw_text(72, 138, "已安装到硬盘 · 装的组件重启后还在",
                  C_GREEN, &g_font_body);
    else
        draw_text(72, 138, "Live 会话 · 这里只做选择，不会写进内存",
                  C_AMBER, &g_font_body);

    int cx = 72, cy = 164, cw = g_fb.w - 144, ch = g_fb.h - 164 - 84;
    card(cx, cy, cw, ch, 16);

    /* column headers */
    draw_text(cx + 28, cy + 16, "组件", C_DIM, &g_font_small);
    draw_text(cx + 190, cy + 16, "用途", C_DIM, &g_font_small);
    draw_text(cx + cw - 208, cy + 16, "大小", C_DIM, &g_font_small);
    draw_text(cx + cw - 96, cy + 16, "状态", C_DIM, &g_font_small);
    fill_rect(cx + 24, cy + 40, cw - 48, 1, C_LINE);

    const int row = 58;
    int visible = (ch - 60) / row;
    if (visible < 1) visible = 1;
    if (sel < top) top = sel;
    if (sel >= top + visible) top = sel - visible + 1;

    for (int i = 0; i < visible && top + i < nitems; i++) {
        int idx = top + i;
        int y = cy + 48 + i * row;
        int on = (idx == sel);
        if (on) {
            fill_round(cx + 16, y - 6, cw - 32, row - 8, 10, C_PANEL2);
            fill_round(cx + 16, y + 4, 3, row - 28, 2, C_ACCENT);
        }
        u32 namec = on ? C_TEXT : rgb(206, 216, 234);
        draw_text(cx + 32, y, item[idx].label, namec, &g_font_body);
        draw_text(cx + 32, y + 20, item[idx].name, C_DIM, &g_font_small);
        draw_text(cx + 190, y, item[idx].desc, on ? C_TEXT : C_DIM, &g_font_body);

        char sz[32];
        human(item[idx].bytes, sz, sizeof sz);
        draw_text(cx + cw - 208, y, item[idx].known ? sz : "未收录",
                  item[idx].known ? C_TEXT : C_AMBER, &g_font_body);

        const char *st;
        u32 stc;
        if (!item[idx].known) { st = "—"; stc = C_AMBER; }
        else if (on_disk()) {
            st = item[idx].installed ? "已安装" : "未安装";
            stc = item[idx].installed ? C_GREEN : C_DIM;
        } else if (want[idx]) { st = "待安装"; stc = C_ACCENT; }
        else if (item[idx].installed) { st = "内存中"; stc = C_GREEN; }
        else { st = "未选"; stc = C_DIM; }
        draw_text(cx + cw - 96, y, st, stc, &g_font_body);
    }

    if (status[0]) {
        u32 c = status_kind == 1 ? C_GREEN : (status_kind == 2 ? C_RED : C_ACCENT);
        draw_text(cx + 28, cy + ch - 34, status, c, &g_font_body);
    } else if (on_disk()) {
        draw_text(cx + 28, cy + ch - 34, "↑ ↓ 选择    Enter 安装    R 移除    U 刷新    Esc 返回",
                  C_DIM, &g_font_body);
    } else {
        char h[160];
        snprintf(h, sizeof h,
                 "↑ ↓ 选择    Enter 加入/取消任务    U 刷新    Esc 返回    已选 %d 个",
                 want_count());
        draw_text(cx + 28, cy + ch - 34, h, C_DIM, &g_font_body);
    }
    ui_flush();
}

/* ------------------------------------------------------------------ */
static int wait_key(int fd, int *val) {
#ifdef X11_UI
    (void)fd;
    return xui_wait_key(val);
#else
    struct input_event ev;
    for (;;) {
        ssize_t n = read(fd, &ev, sizeof ev);
        if (n == (ssize_t)sizeof ev && ev.type == EV_KEY && (ev.value == 1 || ev.value == 2)) {
            *val = ev.value;
            return ev.code;
        }
        usleep(6000);
    }
#endif
}

/* run lyrapkg, echo its last line back into the page while it works */
static int run_pkg(const char *verb, int idx) {
    char cmd[256];
    snprintf(cmd, sizeof cmd, "lyrapkg %s %s 2>&1", verb, item[idx].name);
    FILE *f = popen(cmd, "r");
    if (!f) {
        snprintf(status, sizeof status, "启动 lyrapkg 失败");
        status_kind = 2;
        return -1;
    }
    char line[200];
    int spin = 0;
    int ok = 0, rc = -1;
    while (fgets(line, sizeof line, f)) {
        char *nl = strchr(line, '\n');
        if (nl) *nl = 0;
        if (!line[0]) continue;
        snprintf(status, sizeof status, "%s", line);
        status_kind = 0;
        draw_page();
        /* a little motion so a slow download does not look frozen */
        int bx = 72 + (g_fb.w - 144) / 2 - 60;
        for (int i = 0; i < 3; i++) {
            int on = ((spin + i) % 3) == 0;
            fill_circle(bx + i * 18, g_fb.h - 96, on ? 4 : 3,
                        on ? C_ACCENT : C_LINE);
        }
        ui_flush();
        spin++;
        if (strstr(line, "已安装") || strstr(line, "已移除")) ok = 1;
    }
    rc = pclose(f);
    if (rc == 0 && ok) { status_kind = 1; return 0; }
    status_kind = 2;
    if (!status[0]) snprintf(status, sizeof status, "lyrapkg 返回 %d", rc);
    return -1;
}

/* ------------------------------------------------------------------ */
int store_run(int kbd) {
#ifndef X11_UI
    if (kbd < 0) return -1;
#else
    (void)kbd;
#endif

    sel = top = 0;
    status[0] = 0;
    status_kind = 0;

    read_index();
    scan_installed();
    want_load();
    if (!item[0].known) {
        snprintf(status, sizeof status, "正在读取组件目录…");
        draw_page();
        (void)!system("lyrapkg update >/dev/null 2>&1");
        read_index();
        scan_installed();
        want_load();
        status[0] = 0;
    }
    draw_page();

    for (;;) {
        int v;
        int k = wait_key(kbd, &v);
        if (v != 1) continue;

        if (k == KEY_ESC) return 0;
        if (k == KEY_UP)   sel = (sel + nitems - 1) % nitems;
        if (k == KEY_DOWN) sel = (sel + 1) % nitems;
        if (k == KEY_U) {
            snprintf(status, sizeof status, "正在刷新组件目录…");
            draw_page();
            (void)!system("lyrapkg update >/dev/null 2>&1");
            read_index();
            want_load();
            status[0] = 0;
        }
        if (k == KEY_ENTER) {
            if (!item[sel].known) {
                snprintf(status, sizeof status, "%s 不在仓库里，先按 U 刷新", item[sel].name);
                status_kind = 2;
            } else if (!on_disk()) {
                /* live: this is a task list, not an install */
                want[sel] = !want[sel];
                want_save();
                if (want[sel]) {
                    snprintf(status, sizeof status,
                             "%s 已加入安装任务 · 装系统时写入硬盘", item[sel].name);
                    status_kind = 0;
                } else {
                    snprintf(status, sizeof status,
                             "%s 已从任务里移除", item[sel].name);
                    status_kind = 1;
                }
            } else if (item[sel].installed) {
                snprintf(status, sizeof status, "%s 已经装好了", item[sel].name);
                status_kind = 1;
            } else {
                run_pkg("install", sel);
                scan_installed();
            }
        }
        if (k == KEY_R) {
            if (!on_disk()) {
                if (want[sel]) {
                    want[sel] = 0;
                    want_save();
                    snprintf(status, sizeof status, "%s 已从任务里移除", item[sel].name);
                    status_kind = 1;
                } else {
                    snprintf(status, sizeof status, "%s 不在任务里", item[sel].name);
                    status_kind = 2;
                }
            } else if (!item[sel].installed) {
                snprintf(status, sizeof status, "%s 本来就没装", item[sel].name);
                status_kind = 2;
            } else {
                run_pkg("remove", sel);
                scan_installed();
            }
        }
        draw_page();
    }
}
