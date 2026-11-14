#include "fb.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <fcntl.h>
#include <unistd.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <errno.h>
#include <linux/fb.h>

fb_t g_fb;
int g_clip[4];   /* x0,y0,x1,y1 */

void fb_clip_set(int x, int y, int w, int h) {
    g_clip[0] = x < 0 ? 0 : x;
    g_clip[1] = y < 0 ? 0 : y;
    g_clip[2] = x + w > g_fb.w ? g_fb.w : x + w;
    g_clip[3] = y + h > g_fb.h ? g_fb.h : y + h;
    if (g_clip[2] < g_clip[0]) g_clip[2] = g_clip[0];
    if (g_clip[3] < g_clip[1]) g_clip[3] = g_clip[1];
}
void fb_clip_reset(void) { fb_clip_set(0, 0, g_fb.w, g_fb.h); }

/* Linux framebuffer (simpledrm / efifb / vesafb) instead of a multiboot tag. */
static int g_fb_fd = -1;
static struct fb_var_screeninfo g_vi;
static int hw_rpos = 16, hw_gpos = 8, hw_bpos = 0;
int fb_init(void *unused) {
    (void)unused;
    int fd = open("/dev/fb0", O_RDWR);
    if (fd < 0) { fprintf(stderr, "fb: open /dev/fb0: %s\n", strerror(errno)); return -1; }
    struct fb_var_screeninfo vi;
    struct fb_fix_screeninfo fi;
    if (ioctl(fd, FBIOGET_VSCREENINFO, &vi) < 0) { fprintf(stderr, "fb: vinfo: %s\n", strerror(errno)); close(fd); return -1; }
    if (ioctl(fd, FBIOGET_FSCREENINFO, &fi) < 0) { fprintf(stderr, "fb: finfo: %s\n", strerror(errno)); close(fd); return -1; }
    if (vi.bits_per_pixel != 32 && vi.bits_per_pixel != 24 &&
        vi.bits_per_pixel != 16) {
        fprintf(stderr, "fb: %dx%d bpp=%d unsupported\n", vi.xres, vi.yres, vi.bits_per_pixel);
        close(fd); return -1;
    }

    g_fb.w = vi.xres;
    g_fb.h = vi.yres;
    g_fb.pitch = fi.line_length;
    g_fb.bpp = vi.bits_per_pixel;
    g_vi = vi;
    /* the drawing buffer is always 00RRGGBB; the hardware layout is only
       consulted when blitting, so vesafb's 16/24 bpp modes work too */
    hw_rpos = vi.red.offset;
    hw_gpos = vi.green.offset;
    hw_bpos = vi.blue.offset;
    g_fb.rpos = 16;
    g_fb.gpos = 8;
    g_fb.bpos = 0;

    size_t sz = (size_t)fi.line_length * (size_t)vi.yres_virtual;
    void *p = mmap(NULL, sz, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    if (p == MAP_FAILED) { close(fd); return -1; }
    g_fb.hw = (u32 *)p;
    g_fb.buf = (u32 *)calloc((size_t)g_fb.w * (size_t)g_fb.h, 4);
    if (!g_fb.buf) { munmap(p, sz); close(fd); return -1; }

    g_fb_fd = fd;
    g_fb.ready = 1;
    fb_clip_reset();
    return 0;
}

/* vesafb can hand us 32, 24 or 16 bpp depending on which mode the BIOS
   actually set (QEMU's 0x118 is 24 bpp, not 32).  Copy through a single
   converter so the rest of the code never cares. */
static void blit_rows(int y0, int rows) {
    u8 *dst = (u8 *)g_fb.hw;
    u32 *src = g_fb.buf;
    int w = g_fb.w, pitch = g_fb.pitch;
    if (g_fb.bpp == 32 && hw_rpos == 16 && hw_gpos == 8 && hw_bpos == 0) {
        for (int r = 0; r < rows; r++)
            memcpy(dst + (off_t)(y0 + r) * pitch, src + (off_t)(y0 + r) * w, (size_t)w * 4);
        return;
    }
    for (int r = 0; r < rows; r++) {
        u8 *d = dst + (off_t)(y0 + r) * pitch;
        u32 *s = src + (off_t)(y0 + r) * w;
        for (int x = 0; x < w; x++) {
            u32 c = s[x];
            int rr = (int)((c >> 16) & 0xFF);
            int gg = (int)((c >> 8) & 0xFF);
            int bb = (int)(c & 0xFF);
            if (g_fb.bpp == 32) {
                ((u32 *)d)[x] = (u32)rr << hw_rpos | (u32)gg << hw_gpos | (u32)bb << hw_bpos;
            } else if (g_fb.bpp == 24) {
                u32 out = (u32)(rr >> (8 - 8)) << hw_rpos | (u32)gg << hw_gpos | (u32)bb << hw_bpos;
                d[x * 3 + 0] = (u8)out;
                d[x * 3 + 1] = (u8)(out >> 8);
                d[x * 3 + 2] = (u8)(out >> 16);
            } else {
                u32 out = (u32)(rr >> 3) << hw_rpos | (u32)(gg >> 2) << hw_gpos | (u32)(bb >> 3) << hw_bpos;
                ((u16 *)d)[x] = (u16)out;
            }
        }
    }
}

void fb_flush(void) {
    if (!g_fb.ready) return;
    blit_rows(0, g_fb.h);

    /* simpledrm hands out a shadow buffer: the stores above only reach it.
       A pan request is what makes the fbdev damage helper blit the shadow
       to the real scanout, so every flush ends with one. */
    struct fb_var_screeninfo v = g_vi;
    v.xoffset = 0;
    v.yoffset = 0;
    ioctl(g_fb_fd, FBIOPAN_DISPLAY, &v);
}

void fb_flush_rect(int x, int y, int w, int h) {
    if (!g_fb.ready) return;
    if (x < 0) { w += x; x = 0; }
    if (y < 0) { h += y; y = 0; }
    if (x + w > g_fb.w) w = g_fb.w - x;
    if (y + h > g_fb.h) h = g_fb.h - y;
    if (w <= 0 || h <= 0) return;
    (void)w; (void)x;
    blit_rows(y, h);
    struct fb_var_screeninfo v = g_vi;
    v.xoffset = 0;
    v.yoffset = 0;
    ioctl(g_fb_fd, FBIOPAN_DISPLAY, &v);
}

void fb_clear(u32 c) {
    for (int i = 0; i < g_fb.w * g_fb.h; i++) g_fb.buf[i] = c;
}

void blend_px(int x, int y, u32 c, int a) {
    if ((unsigned)x >= (unsigned)g_fb.w || (unsigned)y >= (unsigned)g_fb.h) return;
    if (x < g_clip[0] || x >= g_clip[2] || y < g_clip[1] || y >= g_clip[3]) return;
    u32 d = g_fb.buf[y * g_fb.w + x];
    int dr = (d >> g_fb.rpos) & 0xFF, dg = (d >> g_fb.gpos) & 0xFF, db = (d >> g_fb.bpos) & 0xFF;
    int sr = (c >> g_fb.rpos) & 0xFF, sg = (c >> g_fb.gpos) & 0xFF, sb = (c >> g_fb.bpos) & 0xFF;
    int r = (sr * a + dr * (255 - a)) / 255;
    int g = (sg * a + dg * (255 - a)) / 255;
    int b = (sb * a + db * (255 - a)) / 255;
    g_fb.buf[y * g_fb.w + x] = rgb(r, g, b);
}

void fill_rect(int x, int y, int w, int h, u32 c) {
    if (g_clip[2] <= g_clip[0] || g_clip[3] <= g_clip[1]) return;
    if (x < g_clip[0]) { w -= g_clip[0] - x; x = g_clip[0]; }
    if (y < g_clip[1]) { h -= g_clip[1] - y; y = g_clip[1]; }
    if (x + w > g_clip[2]) w = g_clip[2] - x;
    if (y + h > g_clip[3]) h = g_clip[3] - y;
    if (x < 0) { w += x; x = 0; }
    if (y < 0) { h += y; y = 0; }
    if (x + w > g_fb.w) w = g_fb.w - x;
    if (y + h > g_fb.h) h = g_fb.h - y;
    if (w <= 0 || h <= 0) return;
    for (int r = 0; r < h; r++) {
        u32 *p = g_fb.buf + (y + r) * g_fb.w + x;
        for (int i = 0; i < w; i++) p[i] = c;
    }
}
void blend_rect(int x, int y, int w, int h, u32 c, int a) {
    for (int j = 0; j < h; j++)
        for (int i = 0; i < w; i++)
            blend_px(x + i, y + j, c, a);
}
/* ---- anti-aliased shapes ------------------------------------------
   Corners are sampled 4x4 per pixel in 1/8 pixel units, so a 12px radius
   costs ~9k integer ops and stops looking like a staircase.  Straight
   edges stay pixel-aligned and are filled with plain rects. */
static int cov_disc(int dx, int dy, int r) {
    int rr = r * 8, hits = 0;
    for (int sy = 1; sy < 8; sy += 2)
        for (int sx = 1; sx < 8; sx += 2) {
            int X = dx + sx, Y = dy + sy;
            if (X * X + Y * Y <= rr * rr) hits++;
        }
    return hits * 255 / 16;
}

static int cov_annulus(int dx, int dy, int r) {
    int ro = r * 8 + 4, ri = r * 8 - 4;
    if (ri < 0) ri = 0;
    int hits = 0;
    for (int sy = 1; sy < 8; sy += 2)
        for (int sx = 1; sx < 8; sx += 2) {
            int X = dx + sx, Y = dy + sy;
            int d2 = X * X + Y * Y;
            if (d2 <= ro * ro && d2 >= ri * ri) hits++;
        }
    return hits * 255 / 16;
}

static void shape_px(int x, int y, u32 c, int cov, int alpha) {
    if (cov <= 0) return;
    int a = cov * alpha / 255;
    if (a <= 0) return;
    if (a >= 255) px(x, y, c); else blend_px(x, y, c, a);
}

/* Fill everything except the four corner squares - those are painted by
   the coverage loop.  Filling them here would leave square corners, because
   a coverage of zero cannot erase what is already there. */
static void rrect_body(int x, int y, int w, int h, int r, u32 c, int alpha) {
    if (alpha >= 255) {
        fill_rect(x, y + r, w, h - 2 * r, c);
        fill_rect(x + r, y, w - 2 * r, r, c);
        fill_rect(x + r, y + h - r, w - 2 * r, r, c);
    } else {
        blend_rect(x, y + r, w, h - 2 * r, c, alpha);
        blend_rect(x + r, y, w - 2 * r, r, c, alpha);
        blend_rect(x + r, y + h - r, w - 2 * r, r, c, alpha);
    }
}

void fill_round(int x, int y, int w, int h, int r, u32 c) {
    if (w <= 0 || h <= 0) return;
    if (r * 2 > w) r = w / 2;
    if (r * 2 > h) r = h / 2;
    if (r <= 1) { fill_rect(x, y, w, h, c); return; }
    rrect_body(x, y, w, h, r, c, 255);
    for (int j = 0; j < r; j++) {
        for (int i = 0; i < r; i++) {
            int dx = i * 8 - r * 8, dy = j * 8 - r * 8;
            int cov = cov_disc(dx, dy, r);
            if (!cov) continue;
            shape_px(x + i, y + j, c, cov, 255);
            shape_px(x + w - 1 - i, y + j, c, cov, 255);
            shape_px(x + i, y + h - 1 - j, c, cov, 255);
            shape_px(x + w - 1 - i, y + h - 1 - j, c, cov, 255);
        }
    }
}

void fill_round_alpha(int x, int y, int w, int h, int r, u32 c, int a) {
    if (w <= 0 || h <= 0 || a <= 0) return;
    if (r * 2 > w) r = w / 2;
    if (r * 2 > h) r = h / 2;
    if (r <= 1) { blend_rect(x, y, w, h, c, a); return; }
    rrect_body(x, y, w, h, r, c, a);
    for (int j = 0; j < r; j++) {
        for (int i = 0; i < r; i++) {
            int dx = i * 8 - r * 8, dy = j * 8 - r * 8;
            int cov = cov_disc(dx, dy, r);
            if (!cov) continue;
            shape_px(x + i, y + j, c, cov, a);
            shape_px(x + w - 1 - i, y + j, c, cov, a);
            shape_px(x + i, y + h - 1 - j, c, cov, a);
            shape_px(x + w - 1 - i, y + h - 1 - j, c, cov, a);
        }
    }
}

void stroke_round(int x, int y, int w, int h, int r, u32 c, int a) {
    if (w <= 0 || h <= 0) return;
    if (r * 2 > w) r = w / 2;
    if (r * 2 > h) r = h / 2;
    if (r <= 1) { blend_rect(x, y, w, 1, c, a); blend_rect(x, y + h - 1, w, 1, c, a);
                  blend_rect(x, y, 1, h, c, a); blend_rect(x + w - 1, y, 1, h, c, a); return; }
    blend_rect(x, y + r, 1, h - 2 * r, c, a);
    blend_rect(x + w - 1, y + r, 1, h - 2 * r, c, a);
    blend_rect(x + r, y, w - 2 * r, 1, c, a);
    blend_rect(x + r, y + h - 1, w - 2 * r, 1, c, a);
    for (int j = 0; j < r; j++) {
        for (int i = 0; i < r; i++) {
            int dx = i * 8 - r * 8, dy = j * 8 - r * 8;
            int cov = cov_annulus(dx, dy, r);
            if (!cov) continue;
            shape_px(x + i, y + j, c, cov, a);
            shape_px(x + w - 1 - i, y + j, c, cov, a);
            shape_px(x + i, y + h - 1 - j, c, cov, a);
            shape_px(x + w - 1 - i, y + h - 1 - j, c, cov, a);
        }
    }
}

void fill_circle(int cx, int cy, int r, u32 c) {
    for (int j = -r; j <= r; j++) {
        for (int i = -r; i <= r; i++) {
            int cov = cov_disc(i * 8 - 4, j * 8 - 4, r);
            if (cov) shape_px(cx + i, cy + j, c, cov, 255);
        }
    }
}

void fill_circle_alpha(int cx, int cy, int r, u32 c, int a) {
    for (int j = -r; j <= r; j++) {
        for (int i = -r; i <= r; i++) {
            int cov = cov_disc(i * 8 - 4, j * 8 - 4, r);
            if (cov) shape_px(cx + i, cy + j, c, cov, a);
        }
    }
}

void vgrad(int x, int y, int w, int h, u32 top, u32 bot) {
    for (int j = 0; j < h; j++) {
        int t = h > 1 ? j * 255 / (h - 1) : 0;
        int r = (((top >> g_fb.rpos) & 0xFF) * (255 - t) + ((bot >> g_fb.rpos) & 0xFF) * t) / 255;
        int g = (((top >> g_fb.gpos) & 0xFF) * (255 - t) + ((bot >> g_fb.gpos) & 0xFF) * t) / 255;
        int b = (((top >> g_fb.bpos) & 0xFF) * (255 - t) + ((bot >> g_fb.bpos) & 0xFF) * t) / 255;
        fill_rect(x, y + j, w, 1, rgb(r, g, b));
    }
}
void hline(int x, int y, int w, u32 c) { fill_rect(x, y, w, 1, c); }
void vline(int x, int y, int h, u32 c) { fill_rect(x, y, 1, h, c); }
void draw_line(int x0, int y0, int x1, int y1, u32 c) {
    int dx = x1 > x0 ? x1 - x0 : x0 - x1;
    int dy = y1 > y0 ? y1 - y0 : y0 - y1;
    int sx = x0 < x1 ? 1 : -1, sy = y0 < y1 ? 1 : -1;
    int err = dx - dy;
    for (;;) {
        px(x0, y0, c);
        if (x0 == x1 && y0 == y1) break;
        int e2 = err * 2;
        if (e2 > -dy) { err -= dy; x0 += sx; }
        if (e2 < dx) { err += dx; y0 += sy; }
    }
}
void draw_circle(int cx, int cy, int r, u32 c) {
    int x = r, y = 0, err = 1 - r;
    while (x >= y) {
        px(cx + x, cy + y, c); px(cx + y, cy + x, c);
        px(cx - y, cy + x, c); px(cx - x, cy + y, c);
        px(cx - x, cy - y, c); px(cx - y, cy - x, c);
        px(cx + y, cy - x, c); px(cx + x, cy - y, c);
        y++;
        if (err < 0) err += 2 * y + 1;
        else { x--; err += 2 * (y - x) + 1; }
    }
}
void copy_rect(int dx, int dy, int sx, int sy, int w, int h) {
    if (dy < sy) {
        for (int r = 0; r < h; r++) memmove(g_fb.buf + (dy + r) * g_fb.w + dx,
                                            g_fb.buf + (sy + r) * g_fb.w + sx, w * 4);
    } else {
        for (int r = h - 1; r >= 0; r--) memmove(g_fb.buf + (dy + r) * g_fb.w + dx,
                                                 g_fb.buf + (sy + r) * g_fb.w + sx, w * 4);
    }
}
void scroll_rect(int x, int y, int w, int h, int dy) {
    copy_rect(x, y, x, y + dy, w, h - dy);
}
