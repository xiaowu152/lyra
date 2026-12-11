#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Generate the Lyra GRUB theme bitmaps.

The palette is the one src/boot.c draws with: #080a12 -> #111626, accent
#589cf0.  The mark is the same rounded tile with an L cut into it, so the
menu, the boot logo and the login page read as one system.

    tools/gen-grub-theme.py [outdir]

Writes background.png, mark.png and the nine select_*.png slices.  The
slices follow GRUB's styled-box convention: the corner size sets the border.
"""
import math
import os
import sys

import numpy as np
from PIL import Image, ImageDraw, ImageFilter

W, H = 1024, 768
ACCENT = (88, 156, 240)
ACCENT_TOP = (99, 164, 242)
ACCENT_BOT = (72, 130, 216)
BG0 = np.array([8, 10, 18], dtype=np.float32)
BG1 = np.array([17, 22, 38], dtype=np.float32)
LINE = (42, 52, 78)

OUT = sys.argv[1] if len(sys.argv) > 1 else "boot/grub/themes/lyra"
os.makedirs(OUT, exist_ok=True)


def background():
    yy = np.linspace(0.0, 1.0, H, dtype=np.float32)[:, None, None]
    base = BG0 + (BG1 - BG0) * (yy ** 0.85)

    xx = np.arange(W, dtype=np.float32)[None, :]
    cy = 268.0
    d = np.sqrt((xx - W / 2) ** 2 + (yy[:, :, 0] * H - cy) ** 2)
    a = np.clip(1.0 - d / 340.0, 0.0, 1.0) ** 2 * 0.10

    out = base * (1 - a[..., None]) + np.array(ACCENT, dtype=np.float32) * a[..., None]

    # one hairline above the footer, the same C_LINE the UI uses
    out[676, :, :] = out[676, :, :] * 0.45 + np.array(LINE, dtype=np.float32) * 0.55

    # a little dither so the gradient does not band on 8-bit panels
    rng = np.random.default_rng(7)
    out += rng.integers(-1, 2, size=(H, W, 1), dtype=np.int16).astype(np.float32)

    img = Image.fromarray(np.clip(out, 0, 255).astype(np.uint8), "RGB")
    img.save(os.path.join(OUT, "background.png"), optimize=True)
    return img.size


def mark():
    S = 480  # 4x the 120 px the theme draws, so GRUB has room to scale
    img = Image.new("RGBA", (S, S), (0, 0, 0, 0))
    d = ImageDraw.Draw(img)
    r = int(S * 0.26)
    # vertical gradient inside the rounded tile
    grad = Image.new("RGB", (1, S))
    gp = grad.load()
    for y in range(S):
        t = y / (S - 1)
        gp[0, y] = tuple(round(ACCENT_TOP[i] + (ACCENT_BOT[i] - ACCENT_TOP[i]) * t) for i in range(3))
    mask = Image.new("L", (S, S), 0)
    ImageDraw.Draw(mask).rounded_rectangle([0, 0, S - 1, S - 1], radius=r, fill=255)
    img.paste(grad.resize((S, S)), (0, 0), mask)

    # the top half catches light, as in draw_mark()
    hi = Image.new("RGBA", (S, S), (0, 0, 0, 0))
    hd = ImageDraw.Draw(hi)
    hd.rounded_rectangle([2, 2, S - 3, S // 2], radius=r - 2, fill=(255, 255, 255, 26))
    img = Image.alpha_composite(img, hi.filter(ImageFilter.GaussianBlur(6)))

    # the L, white, same proportions as draw_mark()
    d = ImageDraw.Draw(img)
    bw = S * 14 // 100
    bh = S * 47 // 100
    bx = S // 2 - S * 18 // 100
    by = S // 2 - S * 23 // 100
    hw = S * 34 // 100
    d.rounded_rectangle([bx, by, bx + bw - 1, by + bh - 1], radius=bw // 2, fill=(255, 255, 255, 255))
    d.rounded_rectangle([bx, by + bh - bw, bx + hw - 1, by + bh - 1], radius=bw // 2, fill=(255, 255, 255, 255))

    img = img.resize((120, 120), Image.LANCZOS)
    img.save(os.path.join(OUT, "mark.png"), optimize=True)


def slice_name(part):
    return "select_%s.png" % part


def select_slices():
    B = 12        # corner size == border width GRUB uses
    FILL = (88, 156, 240, 26)
    EDGE = (88, 156, 240, 210)
    S = B * 4

    # Draw one 2B x 2B rounded rectangle at 4x, then cut the nine slices out
    # of it.  Every corner is B x B and every edge is B long, so GRUB derives
    # border = B and the four corners meet the edges without a gap.  (Cutting
    # a corner down to B/2 makes GRUB think the border is half as wide, and
    # the frame comes out with broken corners.)
    big = Image.new("RGBA", (B * 2 * 4, B * 2 * 4), (0, 0, 0, 0))
    d = ImageDraw.Draw(big)
    d.rounded_rectangle([0, 0, B * 2 * 4 - 1, B * 2 * 4 - 1],
                        radius=10 * 4, fill=FILL, outline=EDGE, width=4)
    im = big.resize((B * 2, B * 2), Image.LANCZOS)

    im.crop((0, 0, B, B)).save(os.path.join(OUT, slice_name("nw")), optimize=True)
    im.crop((B, 0, B * 2, B)).save(os.path.join(OUT, slice_name("ne")), optimize=True)
    im.crop((0, B, B, B * 2)).save(os.path.join(OUT, slice_name("sw")), optimize=True)
    im.crop((B, B, B * 2, B * 2)).save(os.path.join(OUT, slice_name("se")), optimize=True)
    im.crop((B, 0, B + 1, B)).save(os.path.join(OUT, slice_name("n")), optimize=True)
    im.crop((B, B, B + 1, B * 2)).save(os.path.join(OUT, slice_name("s")), optimize=True)
    im.crop((0, B, B, B + 1)).save(os.path.join(OUT, slice_name("w")), optimize=True)
    im.crop((B, B, B * 2, B + 1)).save(os.path.join(OUT, slice_name("e")), optimize=True)
    im.crop((B, B, B + 1, B + 1)).save(os.path.join(OUT, slice_name("c")), optimize=True)


if __name__ == "__main__":
    print("background", background())
    mark()
    select_slices()
    print("theme bitmaps in", OUT)
