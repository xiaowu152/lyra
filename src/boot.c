/* SPDX-License-Identifier: MIT */
/* boot.c - the first second of a Lyra session.
 *
 * Three things happen here, in this order:
 *
 *   1. a logo on a dark screen, drawn before the hardware probes so the
 *      machine never looks dead while it is still looking for a disk;
 *   2. the hand-off: the boot page shrinks toward the left edge and slips
 *      out of view, uncovering the login page that was underneath it all
 *      along;
 *   3. the login page - avatar, password field, Enter.
 *
 * The shrink is a box-filtered blit of one snapshot, so the animation costs
 * a single buffer copy per frame and no redrawing of the page it moves.
 */
#define _GNU_SOURCE
#include "boot.h"
#include "mouse.h"
#include "fb.h"
#include "font.h"
#include "keymap.h"
#include "sha256.h"

#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <linux/input.h>

#define C_BG      rgb(8, 10, 18)
#define C_BG2     rgb(17, 22, 38)
#define C_TEXT    rgb(232, 238, 250)
#define C_DIM     rgb(122, 138, 172)
#define C_LINE    rgb(42, 52, 78)
#define C_ACCENT  rgb(88, 156, 240)
#define C_FIELD   rgb(18, 24, 40)
#define C_WHITE   rgb(255, 255, 255)

/* ------------------------------------------------------------------ */
/* helpers                                                             */
/* ------------------------------------------------------------------ */
static u64 now_ms(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (u64)ts.tv_sec * 1000u + (u64)ts.tv_nsec / 1000000u;
}

static void text_c(int y, const char *s, u32 c, const Font *f) {
    draw_text((g_fb.w - text_width(s, f)) / 2, y, s, c, f);
}

static float ease_in_out(float t) {
    if (t < 0.5f) return 4.0f * t * t * t;
    float f = -2.0f * t + 2.0f;
    return 1.0f - f * f * f / 2.0f;
}

/* ------------------------------------------------------------------ */
/* the mark: a rounded tile with an L cut out of it                    */
/* ------------------------------------------------------------------ */
static void draw_mark(int cx, int cy, int size, int alpha, u32 tint) {
    if (size < 12 || alpha <= 0) return;
    int x = cx - size / 2, y = cy - size / 2;
    int r = size * 26 / 100;
    fill_round_alpha(x, y, size, size, r, tint, alpha);
    /* the top half catches a little more light, like a real tile */
    fill_round_alpha(x + 1, y + 1, size - 2, size / 2, r - 2, C_WHITE, alpha * 12 / 255);

    int bw = size * 14 / 100;
    int bh = size * 47 / 100;
    int bx = cx - size * 18 / 100;
    int by = cy - size * 23 / 100;
    int hw = size * 34 / 100;
    fill_round_alpha(bx, by, bw, bh, bw / 2, C_WHITE, alpha);
    fill_round_alpha(bx, by + bh - bw, hw, bw, bw / 2, C_WHITE, alpha);
}

static void glow(int cx, int cy, int r, u32 c, int strength);

/* ------------------------------------------------------------------ */
/* 1. the boot page                                                    */
/* ------------------------------------------------------------------ */
/* Nothing but the mark.  A progress line, even an honest indeterminate
   one, tells the user "this is taking a while"; a still logo reads as
   "it is already here". */
static void draw_boot(void) {
    int W = g_fb.w, H = g_fb.h;
    vgrad(0, 0, W, H, C_BG, C_BG2);
    int cy = H / 2;
    glow(W / 2, cy, 240, C_ACCENT, 24);
    draw_mark(W / 2, cy, 148, 255, C_ACCENT);
}

void boot_logo(void) {
    if (!g_fb.ready) return;
    draw_boot();
    fb_flush();
}

/* ------------------------------------------------------------------ */
/* 2. the hand-off                                                     */
/* ------------------------------------------------------------------ */
/* Box-filtered blit: every destination pixel averages the source block it
   covers, which is what makes a 1024-wide page still look like a page at
   120 pixels wide.  Corners are clipped against a rounded mask. */
static void blit_scaled(const u32 *src, int sw, int sh, int dx, int dy,
                        int dw, int dh, int alpha, int rad, int feather) {
    if (dw <= 0 || dh <= 0 || alpha <= 0) return;
    if (dw == sw && dh == sh && rad == 0) {
        /* 1:1 - no sampling, no divisions per pixel; this is the path the
           fade from black takes, and it runs four times as fast */
        int n = sw * sh;
        const u32 *s2 = src;
        for (int i = 0; i < n; i++) {
            u32 c = s2[i], d = g_fb.buf[i];
            int sr = (c >> g_fb.rpos) & 255, sg = (c >> g_fb.gpos) & 255, sb = (c >> g_fb.bpos) & 255;
            int dr = (d >> g_fb.rpos) & 255, dg = (d >> g_fb.gpos) & 255, db = (d >> g_fb.bpos) & 255;
            g_fb.buf[i] = rgb((sr * alpha + dr * (255 - alpha)) / 255,
                              (sg * alpha + dg * (255 - alpha)) / 255,
                              (sb * alpha + db * (255 - alpha)) / 255);
        }
        return;
    }
    for (int j = 0; j < dh; j++) {
        int py = dy + j;
        if ((unsigned)py >= (unsigned)g_fb.h) continue;
        int sy0 = j * sh / dh, sy1 = (j + 1) * sh / dh;
        if (sy1 <= sy0) sy1 = sy0 + 1;
        if (sy1 > sh) sy1 = sh;
        for (int i = 0; i < dw; i++) {
            int pxx = dx + i;
            if ((unsigned)pxx >= (unsigned)g_fb.w) continue;

            int cov = 255;
            if (rad > 0) {
                int qx = 0, qy = 0;
                if (i < rad && j < rad) { qx = rad - i; qy = rad - j; }
                else if (i >= dw - rad && j < rad) { qx = i - (dw - rad) + 1; qy = rad - j; }
                else if (i < rad && j >= dh - rad) { qx = rad - i; qy = j - (dh - rad) + 1; }
                else if (i >= dw - rad && j >= dh - rad) {
                    qx = i - (dw - rad) + 1; qy = j - (dh - rad) + 1;
                }
                if (qx || qy) {
                    if (qx * qx + qy * qy > rad * rad) continue;
                    if ((qx + 1) * (qx + 1) + (qy + 1) * (qy + 1) > rad * rad) cov = 110;
                }
            }

            int sx0 = i * sw / dw, sx1 = (i + 1) * sw / dw;
            if (sx1 <= sx0) sx1 = sx0 + 1;
            if (sx1 > sw) sx1 = sw;
            int rs = 0, gs = 0, bs = 0;
            for (int y = sy0; y < sy1; y++) {
                const u32 *row = src + (size_t)y * sw;
                for (int x = sx0; x < sx1; x++) {
                    u32 c = row[x];
                    rs += (c >> g_fb.rpos) & 255;
                    gs += (c >> g_fb.gpos) & 255;
                    bs += (c >> g_fb.bpos) & 255;
                }
            }
            int n = (sx1 - sx0) * (sy1 - sy0);
            int a = alpha * cov / 255;
            if (feather > 0) {
                /* the page is a picture of a page, not a card: its edge is
                   feathered so the eye follows the mark leaving, not the
                   rectangle it was painted on */
                int ex = i < dw - 1 - i ? i : dw - 1 - i;
                int ey = j < dh - 1 - j ? j : dh - 1 - j;
                int e = ex < ey ? ex : ey;
                if (e < feather) a = a * e * e / (feather * feather);
            }
            u32 d = g_fb.buf[py * g_fb.w + pxx];
            int dr = (d >> g_fb.rpos) & 255, dg = (d >> g_fb.gpos) & 255, db = (d >> g_fb.bpos) & 255;
            int sr = rs / n, sg = gs / n, sb = bs / n;
            g_fb.buf[py * g_fb.w + pxx] =
                rgb((sr * a + dr * (255 - a)) / 255,
                    (sg * a + dg * (255 - a)) / 255,
                    (sb * a + db * (255 - a)) / 255);
        }
    }
}

/* the boot page leaves to the left, and it leaves quickly: half a second of
   scale and fade, no bounce, nothing to wait for */
static void shrink_left(const u32 *snap, const u32 *bg) {
    int W = g_fb.w, H = g_fb.h;
    size_t sz = (size_t)W * H * 4;
    u64 t0 = now_ms();
    for (int frame = 0;; frame++) {
        u64 now = now_ms();
        float t = (float)(now - t0) / 560.0f;
        if (t > 1) t = 1;
        float e = ease_in_out(t);
        float s = 1.0f - 0.88f * e;
        int dw = (int)(W * s), dh = (int)(H * s);
        if (dw < 2) dw = 2;
        if (dh < 2) dh = 2;
        float cx = (float)W * 0.5f + (-0.20f * W - W * 0.5f) * e;
        int dx = (int)cx - dw / 2;
        int dy = (int)((float)H * 0.5f) - dh / 2;
        int alpha = t < 0.62f ? 255 : (int)(255 * (1.0f - (t - 0.62f) / 0.38f));
        /* no corner cut on the first frame: the page is still full-screen
           there and a rounded corner would just flash the page underneath */
        int rad = (int)(26 * s * e);
        if (rad < 3) rad = 3;

        memcpy(g_fb.buf, bg, sz);
        int feather = dw / 7;
        if (feather < 4) feather = 4;
        blit_scaled(snap, W, H, dx, dy, dw, dh, alpha, rad, feather);
        fb_flush();
        if (t >= 1) break;

        u64 next = t0 + (u64)(frame + 1) * 33;
        u64 cur = now_ms();
        if (next > cur) usleep((useconds_t)(next - cur) * 1000);
    }
}

/* ------------------------------------------------------------------ */
/* 3. the login page                                                   */
/* ------------------------------------------------------------------ */
/* A soft pool of light behind the mark. */
static void glow(int cx, int cy, int r, u32 c, int strength) {
    /* One blend per pixel with an alpha that falls off with the square of
       the distance.  Stacking translucent discs instead loses a bit of red
       to integer rounding on every layer, which reads as a dark halo. */
    int r2 = r * r;
    for (int y = -r; y <= r; y++) {
        for (int x = -r; x <= r; x++) {
            int d2 = x * x + y * y;
            if (d2 >= r2) continue;
            int a = strength * (r2 - d2) / r2;
            if (a > 0) blend_px(cx + x, cy + y, c, a);
        }
    }
}

static int g_fx, g_fy, g_fw, g_fh = 44;

/* The line under the field.  It is the only part of the page that changes
   without the user typing, so it lives outside draw_login's arguments. */
static char g_msg[96] = "输入密码 · 回车解锁";
static u32  g_msgc;
#define MSG_DIM   rgb(96, 110, 142)
#define MSG_WARN  rgb(226, 132, 120)
#define MSG_OK    rgb(86, 196, 154)

static void field_geom(void) {
    int w = g_fb.w / 3;
    if (w > 340) w = 340;
    if (w < 240) w = 240;
    g_fw = w;
    g_fx = (g_fb.w - w) / 2;
    g_fy = g_fb.h / 2 - 112 + 202;
}

/* only the field is repainted while the user types: the background, the
   glow and the type take 20 ms and never change */
static void draw_field(const char *pwd, int caret) {
    field_geom();
    fill_round(g_fx, g_fy, g_fw, g_fh, 13, C_FIELD);
    stroke_round(g_fx, g_fy, g_fw, g_fh, 13, C_ACCENT, 150);
    int n = (int)strlen(pwd);
    if (n == 0) {
        draw_text(g_fx + 20, g_fy + 12, "输入密码", C_DIM, &g_font_body);
    } else {
        for (int i = 0; i < n; i++)
            fill_circle(g_fx + 26 + i * 15, g_fy + 22, 3, C_TEXT);
        if (caret) fill_rect(g_fx + 22 + n * 15, g_fy + 12, 2, 20, C_ACCENT);
    }
}

static void draw_login(const BootInfo *bi) {
    int W = g_fb.w, H = g_fb.h;
    vgrad(0, 0, W, H, C_BG, C_BG2);

    int cx = W / 2;
    int acy = H / 2 - 112;
    glow(cx, acy, 200, C_ACCENT, 24);
    draw_mark(cx, acy, 96, 255, C_ACCENT);

    text_c(acy + 68, "Lyra", C_TEXT, &g_font_brand);

    char sub[128];
    snprintf(sub, sizeof sub, "%s · Linux %s", bi->branch, bi->kver);
    text_c(acy + 138, sub, C_DIM, &g_font_small);

    field_geom();
    text_c(g_fy + 60, g_msg, g_msgc ? g_msgc : MSG_DIM, &g_font_body);

    char foot[96];
    snprintf(foot, sizeof foot, "Lyra " LYRA_VERSION " · %s", bi->branch);
    draw_text(34, H - 34, foot, C_DIM, &g_font_small);

    time_t now = time(NULL);
    struct tm *tm = localtime(&now);
    char tb[16];
    strftime(tb, sizeof tb, "%H:%M", tm);
    draw_text(W - 34 - text_width(tb, &g_font_small), H - 34, tb, C_DIM, &g_font_small);
}

/* swallow whatever the user's last keystroke left in the queue (usually the
   key release of Enter), so the desktop does not read it as "open a shell" */
static void drain(int kbd) {
    struct input_event ev;
    while (read(kbd, &ev, sizeof ev) == (ssize_t)sizeof ev) { }
}

static void clock_text(char *out, int cap) {
    time_t now = time(NULL);
    struct tm *tm = localtime(&now);
    strftime(out, cap, "%H:%M", tm);
}

/* ------------------------------------------------------------------ */
/* the password                                                        */
/* ------------------------------------------------------------------ */
/* One user, one line, one hash.  There is no account database because
   there are no accounts: the shell runs as root and the login page is the
   only door.  The salt is the user name - enough to keep the file from
   being a rainbow-table lookup, and honest about not being a keyring. */
#define SHADOW_FILE "/etc/lyra/shadow"

static void hash_pw(const char *pw, char hex[65]) {
    char buf[64];
    snprintf(buf, sizeof buf, "lyra:%s", pw);
    sha256_hex(buf, hex);
}

static int shadow_read(char hex[65]) {
    FILE *f = fopen(SHADOW_FILE, "r");
    if (!f) return 0;
    char line[160];
    int ok = 0;
    if (fgets(line, sizeof line, f)) {
        char *c = strchr(line, ':');
        if (c && strlen(c + 1) >= 64) {
            int good = 1;
            for (int i = 0; i < 64; i++)
                if (!((c[1 + i] >= '0' && c[1 + i] <= '9') ||
                      (c[1 + i] >= 'a' && c[1 + i] <= 'f'))) good = 0;
            if (good) { memcpy(hex, c + 1, 64); hex[64] = 0; ok = 1; }
        }
    }
    fclose(f);
    return ok;
}

static void shadow_write(const char *hex) {
    mkdir("/etc", 0755);
    mkdir("/etc/lyra", 0700);
    FILE *f = fopen(SHADOW_FILE, "w");
    if (!f) return;
    fprintf(f, "lyra:%s\n", hex);
    fclose(f);
}

/* compare 32 bytes without leaking where they differ */
static int same_hash(const char *a, const char *b) {
    unsigned diff = 0;
    for (int i = 0; i < 64; i++) diff |= (unsigned)(a[i] ^ b[i]);
    return diff == 0;
}

static void message(const char *s, u32 c) {
    snprintf(g_msg, sizeof g_msg, "%s", s);
    g_msgc = c;
}

static void login_loop(int kbd, int mouse, const BootInfo *bi) {
    char pwd[36] = "";
    char first[36] = "";
    char stored[65];
    int have = shadow_read(stored);
    int setup = !have;               /* first boot: choose one */
    int confirm = 0;
    int fails = 0;
    char clock_now[8], clock_shown[8];
    int shift = 0, caret = 1, n = 0;
    u64 last = now_ms();

    if (setup) message("首次启动 · 设置一个密码（至少 4 位）", MSG_DIM);
    else       message("输入密码 · 回车解锁", MSG_DIM);

    clock_text(clock_shown, sizeof clock_shown);
    /* The pointer arrives with the login page, not with the logo: the boot
       screen is a still image and a cursor on it would look like debris.
       It starts below the field rather than at the centre, where it would
       sit on top of the wordmark. */
    if (mouse >= 0) fb_cursor_warp(g_fb.w / 2, g_fb.h * 76 / 100);
    draw_login(bi);
    draw_field(pwd, caret);
    fb_flush();

    for (;;) {
        struct pollfd pfd[2];
        int ki = -1, mi = -1, nfd = 0;
        if (kbd >= 0) { ki = nfd; pfd[nfd].fd = kbd; pfd[nfd].events = POLLIN; nfd++; }
        if (mouse >= 0) { mi = nfd; pfd[nfd].fd = mouse; pfd[nfd].events = POLLIN; nfd++; }
        int pr = poll(pfd, nfd, 460);
        int dirty = 0, full = 0;
        int keyev = pr > 0 && ki >= 0 && (pfd[ki].revents & POLLIN);
        int mev = pr > 0 && mi >= 0 && (pfd[mi].revents & POLLIN);

        if (mev) mouse_read(mouse);

        if (keyev) {
            struct input_event ev;
            while (read(kbd, &ev, sizeof ev) == (ssize_t)sizeof ev) {
                if (ev.type != EV_KEY) continue;
                if (ev.code == KEY_LEFTSHIFT || ev.code == KEY_RIGHTSHIFT) {
                    shift = ev.value != 0;
                    continue;
                }
                if (ev.value != 1) continue;
                if (ev.code == KEY_ENTER || ev.code == KEY_KPENTER) {
                    if (setup) {
                        if (!confirm) {
                            if (n < 4) {
                                message("太短了 · 至少 4 位", MSG_WARN);
                                n = 0; pwd[0] = 0;
                            } else {
                                memcpy(first, pwd, sizeof first);
                                n = 0; pwd[0] = 0;
                                confirm = 1;
                                message("再输入一次 · 两次要一样", MSG_DIM);
                            }
                        } else if (strcmp(first, pwd)) {
                            confirm = 0;
                            n = 0; pwd[0] = 0;
                            message("两次不一致 · 重新设置", MSG_WARN);
                        } else {
                            char h[65];
                            hash_pw(pwd, h);
                            shadow_write(h);
                            message("密码已保存", MSG_OK);
                            draw_login(bi); draw_field(pwd, 0); fb_flush();
                            usleep(260000);
                            drain(kbd);
                            return;
                        }
                    } else {
                        char h[65];
                        hash_pw(pwd, h);
                        if (same_hash(h, stored)) {
                            drain(kbd);
                            return;
                        }
                        fails++;
                        n = 0; pwd[0] = 0;
                        if (fails >= 3) {
                            message("密码错误 · 连续 3 次，等 3 秒", MSG_WARN);
                            draw_login(bi); draw_field(pwd, 0); fb_flush();
                            usleep(3000000);
                            fails = 0;
                            message("再试一次", MSG_DIM);
                        } else {
                            message("密码不对 · 再试一次", MSG_WARN);
                        }
                    }
                    caret = 1; last = now_ms();
                    full = 1; dirty = 0;
                    continue;
                }
                if (ev.code == KEY_BACKSPACE) {
                    if (n > 0) { pwd[--n] = 0; caret = 1; last = now_ms(); dirty = 1; }
                } else if (ev.code == KEY_ESC) {
                    n = 0; pwd[0] = 0; caret = 1; last = now_ms(); dirty = 1;
                } else {
                    int c = key_char(ev.code, shift);
                    if (c >= 32 && c < 127 && n < (int)sizeof pwd - 1) {
                        pwd[n++] = (char)c;
                        pwd[n] = 0;
                        caret = 1;
                        last = now_ms();
                        dirty = 1;
                    }
                }
            }
        } else if (!mev) {
            u64 now = now_ms();
            if (now - last > 460) { caret = !caret; last = now; dirty = 1; }
            /* the clock is part of the page, so a new minute means a repaint */
            clock_text(clock_now, sizeof clock_now);
            if (strcmp(clock_now, clock_shown)) {
                memcpy(clock_shown, clock_now, sizeof clock_shown);
                full = 1; dirty = 0;
            }
        }
        if (full) {
            draw_login(bi);
            draw_field(pwd, caret);
            fb_flush();
        } else if (dirty) {
            draw_field(pwd, caret);
            fb_flush_rect(g_fx - 2, g_fy - 2, g_fw + 4, g_fh + 4);
        }
    }
}

void boot_intro(int kbd, int mouse, const BootInfo *bi) {
    if (!g_fb.ready) return;

    /* the logo is already on screen - it went up before the disk probe -
       so let it sit for one beat and then move on.  Nothing on this page
       animates, so it is painted once and left alone. */
    draw_boot();
    fb_flush();
    usleep(420000);
    if (kbd < 0) return;

    /* A live disc has no account to unlock.  The login page exists to
       protect an installed system's root; on a disc it would only ask the
       user to invent a password that dies with the power. */
    if (bi->live) {
        text_c(g_fb.h / 2 + 112, "Live 会话 · 无需密码", C_DIM, &g_font_small);
        fb_flush();
        usleep(620000);
        return;
    }

    int W = g_fb.w, H = g_fb.h;
    size_t sz = (size_t)W * H * 4;
    u32 *snap = malloc(sz), *bg = malloc(sz);
    if (!snap || !bg) { free(snap); free(bg); login_loop(kbd, mouse, bi); return; }

    memcpy(snap, g_fb.buf, sz);

    /* paint the page that is waiting behind the boot screen */
    u32 *save = g_fb.buf;
    g_fb.buf = bg;
    draw_login(bi);
    draw_field("", 0);
    g_fb.buf = save;

    shrink_left(snap, bg);
    free(snap);
    free(bg);

    login_loop(kbd, mouse, bi);
}

void boot_reveal(void) {
    if (!g_fb.ready) return;
    int W = g_fb.w, H = g_fb.h;
    size_t sz = (size_t)W * H * 4;
    u32 *snap = malloc(sz);
    if (!snap) return;
    memcpy(snap, g_fb.buf, sz);
    for (int i = 0; i <= 6; i++) {
        fb_clear(rgb(0, 0, 0));
        blit_scaled(snap, W, H, 0, 0, W, H, 255 * i / 6, 0, 0);
        fb_flush();
        usleep(13000);
    }
    free(snap);
}
