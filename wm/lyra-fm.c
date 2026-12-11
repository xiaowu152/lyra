/* SPDX-License-Identifier: MIT */
/*
 * lyra-fm - the file manager.
 *
 * Same trick as lyra-wm: this is an ordinary X client, but it never uses
 * XDrawString or XFillRectangle.  It points g_fb at an XImage and draws
 * with the same fb.c / font.c / icons.c the boot page uses, so the file
 * manager looks like the rest of the system and not like an X program.
 *
 * Keys:  up/down move, enter opens, backspace up, n new dir, d delete,
 *        r rename, c copy, q quit.  The mouse selects and double-clicks.
 */
#include <X11/Xlib.h>
#include <X11/Xutil.h>
#include <X11/keysym.h>
#include <dirent.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <time.h>
#include <unistd.h>

#include "../src/fb.h"
#include "../src/xclient.h"
/* Xlib owns the name Font (an XID); the glyph atlas is a different thing. */
#define Font LyraFont
#include "../src/font.h"
#undef Font
#include "../src/icons.h"

#define MAX_ENT 512
#define ROW_H   30
#define TOP_H   58
#define BOT_H   34
#define SIDE_W  176

typedef struct {
    char name[256];
    int  dir;
    long long size;
    time_t mtime;
} Ent;

static Display *dpy;
static int scr, depth;
static Window win;
static GC gc;
static XImage *img;
static u32 *pxbuf;
static int ww = 840, wh = 560;

static Ent ent[MAX_ENT];
static int nent, sel, top;
static char cwd[1024] = "/";
static char status[256];
static char input[256];
static int input_mode;              /* 0 none, 1 mkdir, 2 rename */
static int preview;                 /* showing the preview overlay */
static char *prev_text;
static char prev_name[256];
static int prev_lines;

/* the places column: the same doors every file manager has, plus the
   disc when one is in the drive */
typedef struct { const char *label; char path[512]; int kind; } Place;
static Place place[8];
static int nplace, side_sel = -1, side_focus;
static char start_sel[256];

static void load_dir(void);

static const u32 C_BG     = 0x0f1420;
static const u32 C_BAR    = 0x151c2c;
static const u32 C_LINE   = 0x232c40;
static const u32 C_TEXT   = 0xe8edf7;
static const u32 C_DIM    = 0x8b95ab;
static const u32 C_SEL    = 0x1d2740;
static const u32 C_ACCENT = 0x3a78dc;
static const u32 C_DIR    = 0xe0b054;
static const u32 C_FILE   = 0x9fb0cc;

static long long now_ms(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (long long)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

static void canvas_alloc(int w, int h) {
    if (w < 32) w = 32;
    if (h < 32) h = 32;
    ww = w; wh = h;
    if (img) {
        img->data = NULL;           /* the buffer is ours, not X's */
        XDestroyImage(img);
        img = NULL;
    }
    free(pxbuf);
    pxbuf = calloc((size_t)w * h, 4);
    if (!pxbuf) exit(1);
    img = XCreateImage(dpy, DefaultVisual(dpy, scr), (unsigned)depth,
                       ZPixmap, 0, (char *)pxbuf, (unsigned)w, (unsigned)h, 32, 0);
    if (!img) exit(1);
}

static void begin_draw(void) {
    g_fb.buf = pxbuf;
    g_fb.w = ww;
    g_fb.h = wh;
    g_fb.pitch = ww * 4;
    g_fb.bpp = 32;
    g_fb.rpos = 16; g_fb.gpos = 8; g_fb.bpos = 0;
    g_fb.ready = 1;
    fb_clip_reset();
}

static void flush(void) {
    XPutImage(dpy, win, gc, img, 0, 0, 0, 0, (unsigned)ww, (unsigned)wh);
    XFlush(dpy);
}

/* ---------------------------------------------------------------- */

static void human(long long n, char *out, int len) {
    if (n < 1024) snprintf(out, len, "%lld B", n);
    else if (n < 1024LL * 1024) snprintf(out, len, "%.0f KB", n / 1024.0);
    else if (n < 1024LL * 1024 * 1024) snprintf(out, len, "%.1f MB", n / 1048576.0);
    else snprintf(out, len, "%.2f GB", n / 1073741824.0);
}

static void places_scan(void) {
    nplace = 0;
    place[nplace].label = "主目录"; place[nplace].kind = 0;
    snprintf(place[nplace++].path, 512, "/root");
    place[nplace].label = "桌面"; place[nplace].kind = 0;
    snprintf(place[nplace++].path, 512, "/root/Desktop");
    place[nplace].label = "文件系统"; place[nplace].kind = 0;
    snprintf(place[nplace++].path, 512, "/");
    if (access("/repo", F_OK) == 0) {
        place[nplace].label = "组件仓库"; place[nplace].kind = 0;
        snprintf(place[nplace++].path, 512, "/repo");
    } else if (access("/media/repo", F_OK) == 0) {
        place[nplace].label = "组件仓库"; place[nplace].kind = 0;
        snprintf(place[nplace++].path, 512, "/media/repo");
    }
    if (access("/media/boot", F_OK) == 0) {
        place[nplace].label = "光盘"; place[nplace].kind = 1;
        snprintf(place[nplace++].path, 512, "/media");
    }
}

static void side_sync(void) {
    side_sel = -1;
    for (int i = 0; i < nplace; i++)
        if (!strcmp(cwd, place[i].path)) { side_sel = i; break; }
}

static void go(const char *path) {
    snprintf(cwd, sizeof cwd, "%s", path);
    sel = top = 0;
    status[0] = 0;
    load_dir();
}

static int cmp_ent(const void *a, const void *b) {
    const Ent *x = a, *y = b;
    if (x->dir != y->dir) return y->dir - x->dir;
    return strcasecmp(x->name, y->name);
}

static void load_dir(void) {
    nent = 0;
    DIR *dp = opendir(cwd);
    if (!dp) {
        snprintf(status, sizeof status, "打不开 %s", cwd);
        return;
    }
    struct dirent *de;
    while ((de = readdir(dp)) != NULL && nent < MAX_ENT) {
        if (!strcmp(de->d_name, ".") || !strcmp(de->d_name, "..")) continue;
        char p[1400];
        snprintf(p, sizeof p, "%s/%s", cwd, de->d_name);
        struct stat st;
        if (lstat(p, &st) != 0) continue;
        snprintf(ent[nent].name, sizeof ent[nent].name, "%s", de->d_name);
        ent[nent].dir = S_ISDIR(st.st_mode);
        ent[nent].size = st.st_size;
        ent[nent].mtime = st.st_mtime;
        nent++;
    }
    closedir(dp);
    qsort(ent, (size_t)nent, sizeof ent[0], cmp_ent);
    if (sel >= nent) sel = nent ? nent - 1 : 0;
    if (top > sel) top = sel;
    int vis = (wh - TOP_H - BOT_H) / ROW_H;
    if (sel >= top + vis) top = sel - vis + 1;
    if (top < 0) top = 0;
    int nd = 0;
    for (int i = 0; i < nent; i++) if (ent[i].dir) nd++;
    snprintf(status, sizeof status, "%d 项 · %d 个目录", nent, nd);
}

static int ensure_visible(void) {
    int vis = (wh - TOP_H - BOT_H) / ROW_H;
    if (vis < 1) vis = 1;
    if (sel < top) top = sel;
    if (sel >= top + vis) top = sel - vis + 1;
    if (top < 0) top = 0;
    return 0;
}

/* ---------------------------------------------------------------- */

static void draw_file_glyph(int x, int y, u32 c) {
    /* a sheet with a folded corner, 12x14 */
    fill_round(x, y, 12, 14, 2, c);
    px(x + 8, y + 1, C_BG);
    px(x + 9, y + 1, C_BG);
    px(x + 9, y + 2, C_BG);
    for (int i = 0; i < 3; i++)
        for (int j = 3; j < 10; j++)
            blend_px(x + (i ? 9 : 3), y + 4 + i * 3, C_BG, 150);
}

static void draw(void) {
    begin_draw();
    fb_clear(C_BG);

    /* path bar */
    for (int y = 0; y < TOP_H - 1; y++)
        for (int x = 0; x < ww; x++) px(x, y, C_BAR);
    for (int x = 0; x < ww; x++) px(x, TOP_H - 1, C_LINE);

    icon_draw(ICON_FOLDER, 20, 16, 19, C_DIR, 255);
    draw_text_clip(44, 21, cwd, C_TEXT, &g_font_body, 44, ww - 110);
    draw_text(ww - 96, 23, "↑ 上级", C_DIM, &g_font_small);

    /* rows */
    int vis = (wh - TOP_H - BOT_H) / ROW_H;
    for (int i = 0; i < vis; i++) {
        int idx = top + i;
        if (idx >= nent) break;
        int y = TOP_H + i * ROW_H;
        if (idx == sel) {
            fill_round(SIDE_W + 8, y + 2, ww - SIDE_W - 16, ROW_H - 4, 8, C_SEL);
            fill_round(SIDE_W + 8, y + 7, 3, ROW_H - 14, 2, C_ACCENT);
        }
        u32 tc = ent[idx].name[0] == '.' ? C_DIM : C_TEXT;
        if (ent[idx].dir) {
            icon_draw(ICON_FOLDER, 16, SIDE_W + 20, y + 7, C_DIR, 255);
        } else {
            draw_file_glyph(SIDE_W + 22, y + 8, C_FILE);
        }

        char meta[64];
        if (ent[idx].dir) snprintf(meta, sizeof meta, "—");
        else human(ent[idx].size, meta, sizeof meta);

        char when[32] = "";
        struct tm *tm = localtime(&ent[idx].mtime);
        if (tm) strftime(when, sizeof when, "%Y-%m-%d %H:%M", tm);

        int right = ww - 18;
        int tw = text_width(when, &g_font_small);
        draw_text(right - tw, y + 10, when, C_DIM, &g_font_small);
        int sw = text_width(meta, &g_font_small);
        draw_text(right - tw - 16 - sw, y + 10, meta, C_DIM, &g_font_small);

        int name_max = right - tw - 16 - sw - 16 - (SIDE_W + 44);
        if (name_max < 60) name_max = 60;
        draw_text_max(SIDE_W + 44, y + 7, ent[idx].name, tc, &g_font_body,
                      name_max, NULL);
    }

    if (nent == 0)
        draw_text(SIDE_W + 44, TOP_H + 20, "空目录", C_DIM, &g_font_body);

    /* the places column */
    fb_clip_reset();
    for (int y = TOP_H; y < wh - BOT_H; y++)
        for (int x = 0; x < SIDE_W; x++) px(x, y, C_BAR);
    for (int y = TOP_H; y < wh - BOT_H; y++) px(SIDE_W, y, C_LINE);
    draw_text(16, TOP_H + 12, "位置", C_DIM, &g_font_body);
    for (int i = 0; i < nplace; i++) {
        int iy = TOP_H + 40 + i * 36;
        int on = (i == side_sel);
        if (on) {
            fill_round(8, iy, SIDE_W - 16, 30, 8, C_SEL);
            fill_round(8, iy + 8, 3, 14, 2, C_ACCENT);
        }
        if (place[i].kind == 1) {
            u32 dc = on ? C_ACCENT : 0x9fb0cc;
            fill_circle(24, iy + 15, 8, dc);
            fill_circle(24, iy + 15, 4, C_BAR);
            fill_circle(24, iy + 15, 1, dc);
        } else {
            icon_draw(ICON_FOLDER, 16, 16, iy + 7, on ? C_ACCENT : C_DIR, 255);
        }
        draw_text(44, iy + 5, place[i].label, on ? C_TEXT : C_DIM,
                  &g_font_body);
    }

    /* bottom bar */
    int by = wh - BOT_H;
    fb_clip_reset();
    for (int y = by; y < wh; y++)
        for (int x = 0; x < ww; x++) px(x, y, C_BAR);
    for (int x = 0; x < ww; x++) px(x, by, C_LINE);

    if (input_mode) {
        const char *lbl = input_mode == 1 ? "新建目录：" : "重命名：";
        draw_text(14, by + 9, lbl, C_DIM, &g_font_body);
        int lw = text_width(lbl, &g_font_body);
        char shown[300];
        snprintf(shown, sizeof shown, "%s▌", input);
        draw_text_clip(14 + lw, by + 9, shown, C_TEXT, &g_font_body,
                       14 + lw, ww - 14);
    } else if (status[0]) {
        /* body, not small: the 11px atlas has no CJK glyphs */
        draw_text(14, by + 9, status, C_DIM, &g_font_body);
    }
    int hw = text_width("Enter 打开 · N 新建 · D 删除 · Q 退出", &g_font_body);
    draw_text(ww - hw - 14, by + 9, "Enter 打开 · N 新建 · D 删除 · Q 退出",
              C_DIM, &g_font_body);

    /* preview overlay */
    if (preview && prev_text) {
        int x0 = 36, y0 = 52, x1 = ww - 36, y1 = wh - 48;
        fill_round(x0 - 2, y0 - 2, x1 - x0 + 4, y1 - y0 + 4, 12, 0x000000);
        fill_round(x0, y0, x1 - x0, y1 - y0, 11, 0x0c1220);
        stroke_round(x0, y0, x1 - x0, y1 - y0, 11, C_LINE, 255);
        draw_text_clip(x0 + 16, y0 + 16, prev_name, C_TEXT, &g_font_body,
                       x0 + 16, x1 - 16);
        for (int x = x0 + 16; x < x1 - 16; x++) px(x, y0 + 38, C_LINE);

        int ly = y0 + 52;
        int maxl = (y1 - 52 - ly) / 18;
        char *p = prev_text;
        for (int i = 0; i < prev_lines && i < maxl; i++) {
            draw_text_clip(x0 + 16, ly, p, C_TEXT, &g_font_mono, x0 + 16, x1 - 16);
            char *nl = strchr(p, '\n');
            if (!nl) break;
            p = nl + 1;
            ly += 18;
        }
        draw_text(x0 + 16, y1 - 18, "Enter / Esc 关闭", C_DIM, &g_font_small);
    }

    flush();
}

/* ---------------------------------------------------------------- */

static void open_preview(void) {
    if (!nent) return;
    char p[1400];
    snprintf(p, sizeof p, "%s/%s", cwd, ent[sel].name);
    if (ent[sel].dir) return;
    FILE *f = fopen(p, "rb");
    if (!f) { snprintf(status, sizeof status, "打不开 %s", ent[sel].name); return; }
    size_t cap = 65536;
    char *raw = malloc(cap + 1);
    if (!raw) return;
    size_t n = fread(raw, 1, cap, f);
    fclose(f);
    raw[n] = 0;
    free(prev_text);
    prev_text = malloc(cap + 400);
    if (!prev_text) { free(raw); return; }
    if (memchr(raw, 0, n))
        snprintf(prev_text, cap + 400, "二进制文件 · %lld 字节\n\n%s", ent[sel].size, p);
    else
        memcpy(prev_text, raw, n + 1);
    free(raw);
    snprintf(prev_name, sizeof prev_name, "%s", ent[sel].name);
    prev_lines = 0;
    for (size_t i = 0; i < strlen(prev_text); i++)
        if (prev_text[i] == '\n') prev_lines++;
    if (prev_lines == 0) prev_lines = 1;
    preview = 1;
}

static void enter(void) {
    if (!nent) return;
    char p[1400];
    snprintf(p, sizeof p, "%s/%s", cwd, ent[sel].name);
    if (ent[sel].dir) {
        if (strlen(p) < sizeof cwd) {
            strcpy(cwd, p);
            sel = top = 0;
            status[0] = 0;
            load_dir();
        }
    } else {
        open_preview();
    }
}

static void go_up(void) {
    if (!strcmp(cwd, "/")) return;
    char old[1024];
    snprintf(old, sizeof old, "%s", cwd);
    char *s = strrchr(cwd, '/');
    if (!s || s == cwd) strcpy(cwd, "/");
    else *s = 0;
    sel = top = 0;
    status[0] = 0;
    load_dir();
    /* put the cursor back on the directory we came from */
    const char *leaf = strrchr(old, '/');
    if (leaf && leaf[1]) {
        for (int i = 0; i < nent; i++)
            if (!strcmp(ent[i].name, leaf + 1)) { sel = i; ensure_visible(); break; }
    }
}

static int copy_file(const char *src, const char *dst) {
    int in = open(src, O_RDONLY);
    if (in < 0) return -1;
    int out = open(dst, O_WRONLY | O_CREAT | O_TRUNC, 0644);
    if (out < 0) { close(in); return -1; }
    char buf[65536];
    ssize_t n;
    while ((n = read(in, buf, sizeof buf)) > 0) {
        ssize_t off = 0;
        while (off < n) {
            ssize_t w = write(out, buf + off, (size_t)(n - off));
            if (w <= 0) { close(in); close(out); return -1; }
            off += w;
        }
    }
    close(in);
    close(out);
    return n < 0 ? -1 : 0;
}

static int copy_tree(const char *src, const char *dst) {
    struct stat st;
    if (lstat(src, &st) != 0) return -1;
    if (!S_ISDIR(st.st_mode)) return copy_file(src, dst);
    if (mkdir(dst, 0755) != 0) return -1;
    DIR *dp = opendir(src);
    if (!dp) return -1;
    struct dirent *de;
    int err = 0;
    while ((de = readdir(dp)) != NULL) {
        if (!strcmp(de->d_name, ".") || !strcmp(de->d_name, "..")) continue;
        char s[1400], d[1400];
        snprintf(s, sizeof s, "%s/%s", src, de->d_name);
        snprintf(d, sizeof d, "%s/%s", dst, de->d_name);
        if (copy_tree(s, d) != 0) { err = 1; break; }
    }
    closedir(dp);
    return err ? -1 : 0;
}

static void do_copy(void) {
    if (!nent) return;
    char s[1400], d[1400];
    snprintf(s, sizeof s, "%s/%s", cwd, ent[sel].name);
    snprintf(d, sizeof d, "%s/%s.copy", cwd, ent[sel].name);
    for (int i = 2; access(d, F_OK) == 0 && i < 100; i++)
        snprintf(d, sizeof d, "%s/%s.copy%d", cwd, ent[sel].name, i);
    if (copy_tree(s, d) == 0) snprintf(status, sizeof status, "已复制到 %s", strrchr(d, '/') + 1);
    else snprintf(status, sizeof status, "复制失败");
    load_dir();
}

static void do_delete(void) {
    if (!nent) return;
    char p[1400];
    snprintf(p, sizeof p, "%s/%s", cwd, ent[sel].name);
    int r = ent[sel].dir ? rmdir(p) : unlink(p);
    if (r == 0) snprintf(status, sizeof status, "已删除 %s", ent[sel].name);
    else snprintf(status, sizeof status, "删除失败（目录非空或无权限）");
    load_dir();
}

static void do_mkdir(void) {
    if (!input[0]) return;
    char p[1400];
    snprintf(p, sizeof p, "%s/%s", cwd, input);
    if (mkdir(p, 0755) == 0) snprintf(status, sizeof status, "已新建 %s", input);
    else snprintf(status, sizeof status, "新建失败（同名或权限）");
    load_dir();
}

static void do_rename(void) {
    if (!input[0] || !nent) return;
    char s[1400], d[1400];
    snprintf(s, sizeof s, "%s/%s", cwd, ent[sel].name);
    snprintf(d, sizeof d, "%s/%s", cwd, input);
    if (rename(s, d) == 0) snprintf(status, sizeof status, "已重命名为 %s", input);
    else snprintf(status, sizeof status, "重命名失败");
    load_dir();
}

/* ---------------------------------------------------------------- */

static long long g_pending_del;
static int g_pending_idx = -1;

static void key(XKeyEvent *ev) {
    KeySym ks = XLookupKeysym(ev, 0);
    char buf[8];
    int n = XLookupString(ev, buf, sizeof buf, NULL, NULL);

    if (input_mode) {
        if (ks == XK_Return) {
            int m = input_mode;
            input_mode = 0;
            if (m == 1) do_mkdir(); else do_rename();
        } else if (ks == XK_Escape) {
            input_mode = 0;
            status[0] = 0;
        } else if (ks == XK_BackSpace) {
            size_t l = strlen(input);
            if (l) input[l - 1] = 0;
        } else if (n > 0 && (unsigned char)buf[0] >= 32) {
            size_t l = strlen(input);
            if (l + (size_t)n < sizeof input - 1) {
                memcpy(input + l, buf, (size_t)n);
                input[l + n] = 0;
            }
        }
        draw();
        return;
    }

    if (preview) {
        if (ks == XK_Return || ks == XK_Escape || ks == XK_q) {
            preview = 0;
            free(prev_text);
            prev_text = NULL;
            draw();
        }
        return;
    }

    if (ks == XK_Tab) {
        side_focus = !side_focus;
        if (side_focus && side_sel < 0) side_sel = 0;
        draw();
        return;
    }
    if (side_focus) {
        if (ks == XK_Up && side_sel > 0) side_sel--;
        else if (ks == XK_Down && side_sel + 1 < nplace) side_sel++;
        else if (ks == XK_Escape) side_focus = 0;
        else if (ks == XK_Return && side_sel >= 0 && side_sel < nplace) {
            go(place[side_sel].path);
            side_focus = 0;
        }
        draw();
        return;
    }

    switch (ks) {
    case XK_Up:    if (sel > 0) sel--; ensure_visible(); break;
    case XK_Down:  if (sel + 1 < nent) sel++; ensure_visible(); break;
    case XK_Prior: sel -= (wh - TOP_H - BOT_H) / ROW_H; if (sel < 0) sel = 0; ensure_visible(); break;
    case XK_Next:
        sel += (wh - TOP_H - BOT_H) / ROW_H;
        if (sel >= nent) sel = nent ? nent - 1 : 0;
        ensure_visible();
        break;
    case XK_Home:  sel = 0; ensure_visible(); break;
    case XK_End:   sel = nent ? nent - 1 : 0; ensure_visible(); break;
    case XK_Return: enter(); break;
    case XK_BackSpace: go_up(); break;
    case XK_q: case XK_Escape:
        XCloseDisplay(dpy);
        exit(0);
    case XK_n:
        input_mode = 1; input[0] = 0; status[0] = 0; break;
    case XK_r:
        if (nent) {
            input_mode = 2;
            snprintf(input, sizeof input, "%s", ent[sel].name);
            status[0] = 0;
        }
        break;
    case XK_c: do_copy(); break;
    case XK_d:
        if (nent) {
            long long t = now_ms();
            if (g_pending_idx == sel && t - g_pending_del < 2500) {
                g_pending_idx = -1;
                do_delete();
            } else {
                g_pending_idx = sel;
                g_pending_del = t;
                snprintf(status, sizeof status, "再按 D 确认删除 %s", ent[sel].name);
            }
        }
        break;
    default: return;
    }
    draw();
}

static void click(int x, int y) {
    static long long last_t;
    static int last_i = -1;
    if (input_mode) return;
    if (y < TOP_H || y >= wh - BOT_H) return;
    int i = top + (y - TOP_H) / ROW_H;
    if (i < 0 || i >= nent) return;
    long long t = now_ms();
    if (i == last_i && t - last_t < 400) {
        sel = i;
        enter();
        last_i = -1;
    } else {
        sel = i;
        last_i = i;
        last_t = t;
    }
    draw();
}

int main(int argc, char **argv) {
    if (argc > 1) {
        struct stat st;
        if (stat(argv[1], &st) == 0) {
            if (S_ISDIR(st.st_mode)) {
                snprintf(cwd, sizeof cwd, "%s", argv[1]);
            } else {
                char tmp[1024];
                snprintf(tmp, sizeof tmp, "%s", argv[1]);
                char *slash = strrchr(tmp, '/');
                if (slash) {
                    snprintf(start_sel, sizeof start_sel, "%s", slash + 1);
                    *slash = 0;
                    snprintf(cwd, sizeof cwd, "%s", tmp[0] ? tmp : "/");
                }
            }
        }
    }
    dpy = XOpenDisplay(NULL);
    if (!dpy) {
        fprintf(stderr, "lyra-fm: cannot open display\n");
        return 1;
    }
    scr = DefaultScreen(dpy);
    depth = DefaultDepth(dpy, scr);
    Window root = RootWindow(dpy, scr);

    win = XCreateSimpleWindow(dpy, root, 120, 80, (unsigned)ww, (unsigned)wh,
                              0, 0, 0);
    xclient_announce(dpy, win, "文件管理器", "lyra-fm", "LyraFm", 560, 360);
    XSelectInput(dpy, win, ExposureMask | KeyPressMask | ButtonPressMask |
                           StructureNotifyMask | FocusChangeMask);
    Atom del = XInternAtom(dpy, "WM_DELETE_WINDOW", False);
    gc = XCreateGC(dpy, win, 0, NULL);
    XSetWindowBackground(dpy, win, BlackPixel(dpy, scr));
    XMapWindow(dpy, win);

    canvas_alloc(ww, wh);
    places_scan();
    load_dir();
    if (start_sel[0]) {
        for (int i = 0; i < nent; i++)
            if (!strcmp(ent[i].name, start_sel)) { sel = i; ensure_visible(); break; }
    }
    draw();

    for (;;) {
        XEvent ev;
        XNextEvent(dpy, &ev);
        switch (ev.type) {
        case Expose:
            if (ev.xexpose.count == 0) draw();
            break;
        case ConfigureNotify:
            if (ev.xconfigure.width != ww || ev.xconfigure.height != wh) {
                canvas_alloc(ev.xconfigure.width, ev.xconfigure.height);
                load_dir();
                draw();
            }
            break;
        case KeyPress:
            key(&ev.xkey);
            break;
        case ButtonPress:
            click(ev.xbutton.x, ev.xbutton.y);
            break;
        case ClientMessage:
            if ((Atom)ev.xclient.data.l[0] == del) {
                XCloseDisplay(dpy);
                return 0;
            }
            break;
        }
    }
}
