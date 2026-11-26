/* store.c - the component catalogue.
 *
 * The base system stays the base system: nothing here is installed until the
 * user asks for it.  What the page shows is a fixed list of things we have
 * built and tested (the names and the Chinese copy live in this file, so the
 * font atlas always has the glyphs), plus the size and version the repository
 * reports for them.
 *
 * Enter installs, R removes, U refreshes.  lyrapkg does the actual work; this
 * is only the face.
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
    const char *name;
    const char *label;
    const char *cat;
    const char *desc;
} Def;

/* order matters: it is the order on screen */
static const Def DEFS[] = {
    { "nano",     "编辑器",  "编辑", "文本编辑器 · 语法高亮 · 快捷键提示" },
    { "lua",      "Lua",     "开发", "Lua 5.4 解释器 · 写小工具和配置" },
    { "sqlite",   "数据库",  "开发", "SQLite 命令行 · 单文件数据库" },
    { "tcc",      "编译器",  "开发", "TCC · 在这台机器上直接编译 C" },
    { "dropbear", "远程登录", "网络", "SSH 服务端与客户端 · 免装 openssh" },
};
#define NDEF ((int)(sizeof DEFS / sizeof DEFS[0]))

typedef struct {
    char ver[24];
    unsigned long bytes;
    int known;              /* the repository lists it */
} Meta;

static Meta meta[NDEF];
static int  installed[NDEF];
static int  sel, top, status_kind;
static char status[160];

/* ------------------------------------------------------------------ */
static void read_index(void) {
    memset(meta, 0, sizeof meta);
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
        for (int i = 0; i < NDEF; i++) {
            if (strcmp(DEFS[i].name, fields[0])) continue;
            snprintf(meta[i].ver, sizeof meta[i].ver, "%s", fields[1]);
            meta[i].bytes = strtoul(fields[2], NULL, 10);
            meta[i].known = 1;
        }
    }
    fclose(f);
}

static void scan_installed(void) {
    char p[160];
    for (int i = 0; i < NDEF; i++) {
        snprintf(p, sizeof p, "/var/lib/lyrapkg/installed/%s", DEFS[i].name);
        installed[i] = access(p, F_OK) == 0;
    }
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

static void draw_page(void) {
    fb_clear(C_BG);
    dots(24, 19);
    draw_text(90, 13, "Lyra 组件目录", C_TEXT, &g_font_body);
    draw_text(72, 64, "按需安装", C_TEXT, HEADF);
    draw_text(72, 112, "系统本体不包括这些程序 · 选中后从仓库下载，随时可以删掉",
              C_DIM, &g_font_body);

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

    for (int i = 0; i < visible && top + i < NDEF; i++) {
        int idx = top + i;
        int y = cy + 48 + i * row;
        int on = (idx == sel);
        if (on) {
            fill_round(cx + 16, y - 6, cw - 32, row - 8, 10, C_PANEL2);
            fill_round(cx + 16, y + 4, 3, row - 28, 2, C_ACCENT);
        }
        u32 namec = on ? C_TEXT : rgb(206, 216, 234);
        draw_text(cx + 32, y, DEFS[idx].label, namec, &g_font_body);
        draw_text(cx + 32, y + 20, DEFS[idx].name, C_DIM, &g_font_small);
        draw_text(cx + 190, y, DEFS[idx].desc, on ? C_TEXT : C_DIM, &g_font_body);

        char sz[32];
        human(meta[idx].bytes, sz, sizeof sz);
        draw_text(cx + cw - 208, y, meta[idx].known ? sz : "未收录",
                  meta[idx].known ? C_TEXT : C_AMBER, &g_font_body);

        const char *st = installed[idx] ? "已安装" : (meta[idx].known ? "未安装" : "—");
        u32 stc = installed[idx] ? C_GREEN : (meta[idx].known ? C_DIM : C_AMBER);
        draw_text(cx + cw - 96, y, st, stc, &g_font_body);
    }

    if (status[0]) {
        u32 c = status_kind == 1 ? C_GREEN : (status_kind == 2 ? C_RED : C_ACCENT);
        draw_text(cx + 28, cy + ch - 34, status, c, &g_font_body);
    } else {
        draw_text(cx + 28, cy + ch - 34, "↑ ↓ 选择    Enter 安装    R 移除    U 刷新    Esc 返回",
                  C_DIM, &g_font_body);
    }
    fb_flush();
}

/* ------------------------------------------------------------------ */
static int wait_key(int fd, int *val) {
    struct input_event ev;
    for (;;) {
        ssize_t n = read(fd, &ev, sizeof ev);
        if (n == (ssize_t)sizeof ev && ev.type == EV_KEY && (ev.value == 1 || ev.value == 2)) {
            *val = ev.value;
            return ev.code;
        }
        usleep(6000);
    }
}

/* run lyrapkg, echo its last line back into the page while it works */
static int run_pkg(const char *verb, int idx) {
    char cmd[256];
    snprintf(cmd, sizeof cmd, "lyrapkg %s %s 2>&1", verb, DEFS[idx].name);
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
        fb_flush();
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
    if (kbd < 0) return -1;

    sel = top = 0;
    status[0] = 0;
    status_kind = 0;

    read_index();
    scan_installed();
    if (!meta[0].known) {
        snprintf(status, sizeof status, "正在读取组件目录…");
        draw_page();
        (void)!system("lyrapkg update >/dev/null 2>&1");
        read_index();
        scan_installed();
        status[0] = 0;
    }
    draw_page();

    for (;;) {
        int v;
        int k = wait_key(kbd, &v);
        if (v != 1) continue;

        if (k == KEY_ESC) return 0;
        if (k == KEY_UP)   sel = (sel + NDEF - 1) % NDEF;
        if (k == KEY_DOWN) sel = (sel + 1) % NDEF;
        if (k == KEY_U) {
            snprintf(status, sizeof status, "正在刷新组件目录…");
            draw_page();
            (void)!system("lyrapkg update >/dev/null 2>&1");
            read_index();
            status[0] = 0;
        }
        if (k == KEY_ENTER) {
            if (!meta[sel].known) {
                snprintf(status, sizeof status, "%s 不在仓库里，先按 U 刷新", DEFS[sel].name);
                status_kind = 2;
            } else if (installed[sel]) {
                snprintf(status, sizeof status, "%s 已经装好了", DEFS[sel].name);
                status_kind = 1;
            } else {
                run_pkg("install", sel);
                scan_installed();
            }
        }
        if (k == KEY_R) {
            if (!installed[sel]) {
                snprintf(status, sizeof status, "%s 本来就没装", DEFS[sel].name);
                status_kind = 2;
            } else {
                run_pkg("remove", sel);
                scan_installed();
            }
        }
        draw_page();
    }
}
