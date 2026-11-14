#!/usr/bin/env python3
"""Generate 4-bit anti-aliased glyph atlases for weios.

Each pixel stores a 0..15 coverage value, two pixels per byte.  The kernel
blends glyphs against whatever is already in the framebuffer, so text stops
looking like it was punched out of cardboard.
"""
import argparse
import os
import sys
from PIL import Image, ImageDraw, ImageFont

ROOT = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..")
OUT = os.path.join(ROOT, "kernel", "font_data.c")
HDR = os.path.join(ROOT, "kernel", "font_data.h")
PREVIEW = os.path.join(ROOT, "shots", "font_preview.png")

CJK_TTC = "/usr/share/fonts/opentype/noto/NotoSansCJK-Regular.ttc"
CJK_INDEX = 2                      # Noto Sans CJK SC (simplified forms)
SANS = "/usr/share/fonts/truetype/noto/NotoSans-Regular.ttf"
MONO = "/usr/share/fonts/truetype/noto/NotoSansMono-Regular.ttf"

# name, path, index, pixel size, cell w, cell h, baseline, character set
SPECS_FULL = [
    ("g_font_small", SANS, 0, 11, 11, 15, 11, "ascii"),
    ("g_font_body",  CJK_TTC, CJK_INDEX, 16, 17, 21, 16, "gb_full"),
    ("g_font_head",  CJK_TTC, CJK_INDEX, 24, 25, 29, 24, "gb_l1"),
    ("g_font_mono",  MONO, 0, 13, 8, 17, 13, "ascii"),
    ("g_font_brand", SANS, 0, 46, 44, 58, 46, "ascii"),
]

# The lean build drops the 24px heading atlas (about 1.6 MB) and trims the
# body face to GB2312 level 1: 3755 characters instead of 7544.  The UI falls
# back to 16px for headings, which costs a little hierarchy and saves 2.3 MB.
SPECS_LEAN = [
    ("g_font_small", SANS, 0, 11, 11, 15, 11, "ascii"),
    ("g_font_body",  CJK_TTC, CJK_INDEX, 16, 17, 21, 16, "gb_l1"),
    ("g_font_mono",  MONO, 0, 13, 8, 17, 13, "ascii"),
    ("g_font_brand", SANS, 0, 46, 44, 58, 46, "ascii"),
]

# The record build is the size experiment taken to its conclusion: the body
# face contains only the characters the program actually prints (211 of them,
# against 3755 in lean), and the 46px wordmark is cut down to the six letters
# it is used for.  Font data drops from 1.2 MB to about 70 KB.
SPECS_RECORD = [
    ("g_font_small", SANS, 0, 11, 11, 15, 11, "ascii"),
    ("g_font_body",  CJK_TTC, CJK_INDEX, 16, 17, 21, 16, "used"),
    ("g_font_mono",  MONO, 0, 13, 8, 17, 13, "ascii"),
    ("g_font_brand", SANS, 0, 46, 44, 58, 46, "brand"),
]

SPECS = SPECS_FULL
USED = set()          # code points found in the sources, filled by main()

PUNCT = ["\u00b7", "\u2014", "\u2018", "\u2019", "\u201c", "\u201d",
         "\u2026", "\u00a9", "\u00ae", "\u00b0", "\u00d7", "\u00e9",
         "\u00b7", "\u2192", "\u2190", "\u3001", "\u3002"]


def gb_chars(first_hi, last_hi):
    out = []
    for hi in range(first_hi, last_hi + 1):
        for lo in range(0xA1, 0xFF):
            try:
                ch = bytes([hi, lo]).decode("gb2312")
            except Exception:
                continue
            out.append(ch)
    return out


def charset(kind):
    ascii_chars = [chr(c) for c in range(32, 127)]
    if kind == "ascii":
        return ascii_chars + PUNCT
    if kind == "brand":
        return list("Lweios")
    if kind == "used":
        return ascii_chars + PUNCT + sorted(USED)
    if kind == "gb_l1":
        return ascii_chars + PUNCT + gb_chars(0xA1, 0xA9) + gb_chars(0xB0, 0xD7)
    return ascii_chars + PUNCT + gb_chars(0xA1, 0xA9) + gb_chars(0xB0, 0xF7)


def render_glyph(ch, font, cw, chh, base):
    """Return a (cw*chh) coverage bytearray, 0..255."""
    img = Image.new("L", (cw, chh), 0)
    d = ImageDraw.Draw(img)
    d.text((0, base), ch, font=font, fill=255, anchor="ls")
    return bytearray(img.tobytes())


GAMMA = 0.82          # slightly heavier stems, FreeType's AA runs light


def quantise(v):
    return int(round(15.0 * (v / 255.0) ** GAMMA))


def pack_nibbles(px, cw, chh):
    """2 pixels per byte, high nibble = left pixel."""
    out = bytearray()
    for y in range(chh):
        row = px[y * cw:(y + 1) * cw]
        for x in range(0, cw, 2):
            hi = quantise(row[x])
            lo = quantise(row[x + 1]) if x + 1 < cw else 0
            out.append((hi << 4) | lo)
    return out


def build(spec):
    name, path, index, size, cw, chh, base, kind = spec
    font = ImageFont.truetype(path, size, index=index)
    glyphs = []
    over = 0
    for ch in charset(kind):
        px = render_glyph(ch, font, cw, chh, base)
        adv = int(round(font.getlength(ch)))
        if adv < 2:
            adv = cw // 2
        if adv > cw:
            adv = cw
            over += 1
        glyphs.append((ord(ch), pack_nibbles(px, cw, chh), adv))
    # dedupe code points, keep first
    seen, uniq = set(), []
    for g in glyphs:
        if g[0] in seen:
            continue
        seen.add(g[0])
        uniq.append(g)
    uniq.sort(key=lambda g: g[0])
    print(f"{name}: {len(uniq)} glyphs {cw}x{chh} "
          f"{sum(len(g[1]) for g in uniq) // 1024} KB (adv clamped: {over})")
    return uniq


def emit(f, name, glyphs, cw, chh, base):
    f.write(f"/* {name}: {len(glyphs)} glyphs, {cw}x{chh}, 4bpp */\n")
    f.write(f"const unsigned char {name}_bits[] = {{\n")
    for _, bits, _ in glyphs:
        f.write(",".join(str(b) for b in bits) + ",\n")
    f.write("};\n")
    f.write(f"const unsigned short {name}_adv[] = {{\n")
    for i in range(0, len(glyphs), 24):
        f.write(",".join(str(g[2]) for g in glyphs[i:i + 24]) + ",\n")
    f.write("};\n")
    f.write(f"const unsigned int {name}_cp[] = {{\n")
    for i in range(0, len(glyphs), 12):
        f.write(",".join(str(g[0]) for g in glyphs[i:i + 12]) + ",\n")
    f.write("};\n")
    f.write(f"const int {name}_count = {len(glyphs)};\n")
    f.write(f"const int {name}_w = {cw}, {name}_h = {chh}, {name}_base = {base};\n\n")


def preview(tables):
    """Draw a sample page from the packed data, exactly like the kernel does."""
    body = tables["g_font_body"]
    head = tables.get("g_font_head", body)
    small = tables["g_font_small"]
    mono = tables["g_font_mono"]
    brand = tables["g_font_brand"]

    def draw(img, x, y, text, tbl, color):
        name, glyphs, cw, chh = tbl
        idx = {cp: i for i, (cp, _, _) in enumerate(glyphs)}
        for ch in text:
            i = idx.get(ord(ch))
            if i is None:
                continue
            bits, adv = glyphs[i][1], glyphs[i][2]
            for py in range(chh):
                for px_ in range(cw):
                    b = bits[py * ((cw + 1) // 2) + px_ // 2]
                    cov = (b >> 4) if px_ % 2 == 0 else (b & 15)
                    if not cov:
                        continue
                    a = cov * 17
                    d = img.getpixel((x + px_, y + py))
                    img.putpixel((x + px_, y + py),
                                 tuple((c * a + o * (255 - a)) // 255
                                       for c, o in zip(color, d)))
            x += adv

    img = Image.new("RGB", (1024, 470), (255, 255, 255))
    draw(img, 32, 24, "weios 微型操作系统 · TLS 1.3 / AES-128-GCM", body, (42, 52, 68))
    draw(img, 32, 66, "这个浏览器能做什么", head, (18, 26, 42))
    draw(img, 32, 112, "example.com 与 www.qq.com 都能打开，链接蓝色下划线。", body, (42, 52, 68))
    draw(img, 32, 152, "验证服务器证书链，核对主机名与有效期", body, (42, 52, 68))
    draw(img, 32, 200, "Lweios", brand, (228, 234, 248))
    draw(img, 32, 290, "$ uname -a", mono, (205, 214, 235))
    draw(img, 32, 310, "Linux lweios 7.2.14-arch1-1 x86_64 GNU/Linux", mono, (205, 214, 235))
    draw(img, 32, 345, "UTC+8   done · 118 roots", small, (124, 138, 168))
    img.save(PREVIEW)
    print("preview:", PREVIEW)


def collect_used(patterns):
    """Every non-ASCII code point that appears in the given source files.

    The strings in the C sources are UTF-8 literals, so a plain scan finds
    them; the build also passes variants/*.mk because the tagline lives
    there as text rather than as an escape sequence.
    """
    import glob
    got = set()
    for pat in patterns:
        for path in glob.glob(pat):
            try:
                s = open(path, encoding="utf-8").read()
            except (OSError, UnicodeDecodeError):
                continue
            for ch in s:
                if ord(ch) > 0x7E:
                    got.add(ch)
    return got


def main():
    global SPECS, OUT, HDR, USED
    ap = argparse.ArgumentParser()
    ap.add_argument("--profile", default="full",
                    choices=["full", "lean", "record"])
    ap.add_argument("--out", default=None, help="directory for font_data.c/.h")
    ap.add_argument("--chars-from", action="append", default=[],
                    help="glob of sources whose characters form the charset")
    args = ap.parse_args()
    SPECS = {"full": SPECS_FULL, "lean": SPECS_LEAN,
             "record": SPECS_RECORD}[args.profile]
    if args.chars_from:
        USED = collect_used(args.chars_from)
        print(f"charset: {len(USED)} code points from {len(args.chars_from)} glob(s)")
    if args.out:
        os.makedirs(args.out, exist_ok=True)
        OUT = os.path.join(args.out, "font_data.c")
        HDR = os.path.join(args.out, "font_data.h")

    tables = {}
    header = []
    for spec in SPECS:
        glyphs = build(spec)
        tables[spec[0]] = (spec[0], glyphs, spec[4], spec[5])
        header.append((spec[0], len(glyphs), spec[4], spec[5], spec[6]))
    with open(HDR, "w") as h:
        h.write("/* auto-generated by tools/genfont.py - do not edit */\n")
        for name, n, w, hh, base in header:
            up = name.upper()
            h.write(f"#define {up}_COUNT {n}\n#define {up}_W {w}\n"
                    f"#define {up}_H {hh}\n#define {up}_BASE {base}\n")
    with open(OUT, "w") as f:
        f.write("/* auto-generated by tools/genfont.py - do not edit */\n")
        f.write('#include "types.h"\n#include "font_data.h"\n\n')
        for spec in SPECS:
            name, glyphs, cw, chh, base = tables[spec[0]][0], tables[spec[0]][1], spec[4], spec[5], spec[6]
            emit(f, name, glyphs, cw, chh, base)
    print("wrote", OUT, os.path.getsize(OUT) // 1024, "KB")
    if args.profile == "full":
        preview(tables)


if __name__ == "__main__":
    main()
