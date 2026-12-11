#!/usr/bin/env python3
"""Draw the pixel home backgrounds (original pixel art) and encode them for LVGL.

Three scenes, each a stack of horizontally tiling layers that pixel_home.c scrolls
at different speeds (parallax): night city, mountain road at dusk, minimal stars.
The sky gradient itself is an LVGL style, so it costs no flash.

    python3 tools/generate_pixel_backgrounds.py [--preview DIR]
"""

from __future__ import annotations

import argparse
import random
from pathlib import Path

from PIL import Image, ImageDraw

ROOT = Path(__file__).resolve().parents[1]
OUTPUT_C = ROOT / "firmware/mini-gauge/main/pixel_backgrounds.c"
OUTPUT_H = ROOT / "firmware/mini-gauge/main/pixel_backgrounds.h"
SCREEN = 466
ROAD_TOP = 294            # screen row where the road surface starts (car wheels sit at ~310)
ROAD_H = SCREEN - ROAD_TOP
PX = 2                    # art pixel size in screen pixels for the scenery


def canvas(w, h):
    return Image.new("RGBA", (w, h), (0, 0, 0, 0))


def block(d, x, y, w, h, colour):
    d.rectangle((x * PX, y * PX, (x + w) * PX - 1, (y + h) * PX - 1), fill=colour)


# ---------------------------------------------------------------- shared --
def stars(w, h, count, seed, bright=(214, 224, 255)):
    img, rnd = canvas(w, h), random.Random(seed)
    d = ImageDraw.Draw(img)
    for _ in range(count):
        x, y = rnd.randrange(w // PX), rnd.randrange(h // PX)
        tone = rnd.choice((0.45, 0.6, 0.8, 1.0))
        c = tuple(round(v * tone) for v in bright) + (255,)
        block(d, x, y, 1, 1, c)
        if tone == 1.0 and rnd.random() < 0.35:          # a few sparkles with a cross
            dim = tuple(round(v * 0.45) for v in bright) + (255,)
            for dx, dy in ((1, 0), (-1, 0), (0, 1), (0, -1)):
                block(d, x + dx, y + dy, 1, 1, dim)
    return img


def lane(line, dash=(18, 10)):
    """One lane line: a thin strip of dashes that scrolls past (cheap to redraw)."""
    on, off = dash
    img = canvas((on + off) * PX * 4, PX)
    d = ImageDraw.Draw(img)
    for x in range(0, img.width // PX, on + off):
        block(d, x, 0, on, 1, line + (255,))
    return img


def road(w, asphalt, speck, kerb=None):
    """Asphalt with a lit kerb edge; it stays still while the lane lines move."""
    img, rnd = canvas(w, ROAD_H), random.Random(w * 7)
    d = ImageDraw.Draw(img)
    d.rectangle((0, 0, w - 1, ROAD_H - 1), fill=asphalt + (255,))
    for _ in range(w * ROAD_H // 90):
        block(d, rnd.randrange(w // PX), rnd.randrange(ROAD_H // PX), 1, 1, speck + (255,))
    if kerb:
        for x in range(0, w // PX, 8):
            block(d, x, 0, 4, 2, kerb[0] + (255,))
            block(d, x + 4, 0, 4, 2, kerb[1] + (255,))
    else:
        block(d, 0, 0, w // PX, 1, tuple(min(255, v + 26) for v in asphalt) + (255,))
    return img


# ------------------------------------------------------------ night city --
def skyline(w=256, h=176, seed=11):
    img, rnd = canvas(w, h), random.Random(seed)
    d = ImageDraw.Draw(img)
    x = 0
    cols = w // PX
    while x < cols:
        bw, bh = rnd.randint(9, 18), rnd.randint(30, h // PX - 2)
        body = rnd.choice(((22, 26, 46), (26, 30, 54), (18, 22, 40)))
        top = h // PX - bh
        block(d, x, top, bw, bh, body + (255,))
        block(d, x, top, bw, 1, (40, 46, 78, 255))                     # roof edge
        if rnd.random() < 0.3:                                          # antenna with a red light
            ax = x + bw // 2
            block(d, ax, top - 4, 1, 4, body + (255,))
            block(d, ax, top - 5, 1, 1, (255, 70, 70, 255))
        for wy in range(top + 3, h // PX - 2, 3):
            for wx in range(x + 2, x + bw - 2, 3):
                if rnd.random() < 0.42:
                    c = rnd.choice(((255, 214, 120), (255, 236, 170), (140, 200, 255)))
                    block(d, wx, wy, 1, 1, c + (255,))
        x += bw + rnd.randint(0, 2)
    # make the tile seamless: the last building is cut where the first one starts
    return img


def streetlight(w=60, h=200):
    img = canvas(w, h)
    d = ImageDraw.Draw(img)
    cols, rows = w // PX, h // PX
    x = cols - 4
    pole = (52, 58, 76, 255)
    block(d, x, 6, 1, rows - 6, pole)
    block(d, x - 6, 6, 7, 1, pole)                                       # arm
    block(d, x - 8, 6, 3, 2, (255, 236, 180, 255))                       # lamp head
    for r, a in ((4, 120), (7, 70), (10, 34)):                           # glow in stepped bands
        for yy in range(-r, r + 1):
            for xx in range(-r, r + 1):
                if xx * xx + yy * yy <= r * r:
                    px, py = x - 7 + xx, 8 + yy
                    if 0 <= px < cols and 0 <= py < rows and img.getpixel((px * PX, py * PX))[3] == 0:
                        block(d, px, py, 1, 1, (255, 214, 140, a))
    return img.crop(img.getbbox())


# ---------------------------------------------------------- mountain dusk --
def mountains(w, h, colour, seed, peaks, rough, snow=None):
    img, rnd = canvas(w, h), random.Random(seed)
    d = ImageDraw.Draw(img)
    cols, rows = w // PX, h // PX
    pts = [(i * cols / peaks, rnd.uniform(0.15, 0.6) * rows) for i in range(peaks)]
    pts.append((cols, pts[0][1]))                                        # seamless tile
    for x in range(cols):
        i = min(int(x / (cols / peaks)), peaks - 1)
        (x0, y0), (x1, y1) = pts[i], pts[i + 1]
        t = (x - x0) / (x1 - x0)
        tri = 1 - abs(2 * t - 1)                                         # peak halfway between points
        top = int(min(y0, y1) + (max(y0, y1) - min(y0, y1)) * (1 - tri) * 0.5 - tri * rows * 0.25
                  + rnd.randint(-rough, rough))
        top = max(1, min(rows - 2, top))
        block(d, x, top, 1, rows - top, colour + (255,))
        block(d, x, top, 1, 1, tuple(min(255, v + 22) for v in colour) + (255,))
        if snow and top < rows * 0.35:
            block(d, x, top, 1, 2, snow + (255,))
    return img


def sun(r=22):
    img = canvas(r * 2 + 24, r * 2 + 24)
    d = ImageDraw.Draw(img)
    c = (r + 12) // PX
    rr = r // PX
    for band, col in ((rr + 5, (255, 170, 110, 40)), (rr + 3, (255, 170, 110, 80)), (rr, (255, 220, 150, 255))):
        for y in range(-band, band + 1):
            for x in range(-band, band + 1):
                if x * x + y * y <= band * band:
                    block(d, c + x, c + y, 1, 1, col)
    for y in (2, 5, 8):                                                  # retro stripes across the lower half
        block(d, c - rr, c + y, rr * 2 + 1, 1, (255, 150, 110, 255))
    return img


def guardrail(w=96, h=26):
    img = canvas(w, h)
    d = ImageDraw.Draw(img)
    cols, rows = w // PX, h // PX
    for x in range(0, cols, 16):
        block(d, x + 2, 3, 2, rows - 3, (70, 62, 76, 255))               # posts
    block(d, 0, 3, cols, 3, (176, 170, 180, 255))                        # rail
    block(d, 0, 3, cols, 1, (226, 220, 228, 255))
    block(d, 0, 6, cols, 1, (96, 88, 104, 255))
    return img


# ----------------------------------------------------------------- export --
def encode(img: Image.Image) -> bytes:
    colours, alpha = bytearray(), bytearray()
    for r, g, b, a in img.getdata():
        v = ((r >> 3) << 11) | ((g >> 2) << 5) | (b >> 3)
        colours.extend((v & 255, v >> 8))
        alpha.append(a)
    return bytes(colours + alpha)


def array(name, data):
    rows = [", ".join(f"0x{b:02x}" for b in data[i:i + 16]) for i in range(0, len(data), 16)]
    return f"static const uint8_t {name}[] __attribute__((aligned(4))) = {{\n" + \
        "".join(f"    {r},\n" for r in rows) + "};\n\n"


def descriptor(name, w, h):
    return ("{.header = {.magic = LV_IMAGE_HEADER_MAGIC, .cf = LV_COLOR_FORMAT_RGB565A8, "
            f".w = {w}, .h = {h}, .stride = {w * 2}}}, .data_size = sizeof({name}), .data = {name}}}")


def scenes():
    """Each layer: name, image, screen y, speed (1/1000 px per ms), period.

    period 0 tiles the image across the screen (and scrolls it when speed > 0);
    a period above 0 places single copies that far apart and moves them, so only
    the small copies redraw; speed 0 with a period is a fixed object, centred.
    Fast layers are kept thin: the redraw per frame stays small on the device."""
    return {
        "CITY": {
            "sky": (0x04060f, 0x231a46),
            "layers": [
                ("stars", stars(240, 150, 46, 3), 10, 0, 0),
                ("skyline", skyline(), ROAD_TOP - 176, 6, 0),
                ("road", road(96, (24, 26, 34), (36, 38, 48)), ROAD_TOP, 0, 0),
                ("lane_far", lane((150, 154, 166)), ROAD_TOP + 8, 190, 0),
                ("lane_near", lane((210, 214, 222)), ROAD_TOP + 68, 190, 0),
                ("light", streetlight(), ROAD_TOP - 200, 190, 240),
            ],
        },
        "DUSK": {
            "sky": (0x2b1a4a, 0xf2915a),
            "layers": [
                ("sun", sun(), 58, 0, 1),
                ("far_hills", mountains(300, 180, (120, 72, 120), 5, 4, 1, snow=(240, 200, 210)), ROAD_TOP - 180, 4, 0),
                ("near_hills", mountains(240, 110, (66, 40, 76), 9, 5, 1), ROAD_TOP - 110, 14, 0),
                ("road", road(96, (40, 34, 46), (54, 46, 60)), ROAD_TOP, 0, 0),
                ("guardrail", guardrail(), ROAD_TOP - 18, 190, 0),
                ("lane_far", lane((210, 168, 70)), ROAD_TOP + 8, 190, 0),
                ("lane_near", lane((250, 200, 80)), ROAD_TOP + 68, 190, 0),
            ],
        },
        "STARS": {
            "sky": (0x010309, 0x0b1630),
            "layers": [
                ("stars", stars(240, 280, 110, 7), 6, 0, 0),
                ("road", road(96, (14, 18, 28), (22, 28, 40)), ROAD_TOP, 0, 0),
                ("lane_far", lane((90, 112, 150), (10, 14)), ROAD_TOP + 8, 190, 0),
                ("lane_near", lane((120, 150, 200), (10, 14)), ROAD_TOP + 68, 190, 0),
            ],
        },
    }


def write(preview: Path | None):
    out = ("/* Generated by tools/generate_pixel_backgrounds.py. Do not edit. */\n"
           '#include "pixel_backgrounds.h"\n\n')
    tables = ""
    total = 0
    names = list(scenes())
    for scene, spec in scenes().items():
        rows = []
        for name, img, y, speed, period in spec["layers"]:
            sym = f"{scene.lower()}_{name}_pixels"
            data = encode(img)
            total += len(data)
            out += array(sym, data)
            rows.append(f"    {{{descriptor(sym, *img.size)}, {y}, {speed}, {period}}},\n")
        tables += (f"static const pixel_background_layer_t {scene.lower()}_layers[] = {{\n" + "".join(rows) + "};\n")
    out += tables + "\nconst pixel_background_t pixel_backgrounds[PIXEL_BACKGROUND_COUNT] = {\n"
    for scene, spec in scenes().items():
        top, bottom = spec["sky"]
        out += (f"    {{0x{top:06x}, 0x{bottom:06x}, {scene.lower()}_layers, "
                f"sizeof({scene.lower()}_layers) / sizeof({scene.lower()}_layers[0])}},\n")
    out += "};\n"
    OUTPUT_C.write_text(out)
    enum = "".join(f"    PIXEL_BACKGROUND_{n},\n" for n in names)
    OUTPUT_H.write_text(
        "#pragma once\n/* Generated by tools/generate_pixel_backgrounds.py. Do not edit. */\n\n"
        '#include "lvgl.h"\n#include <stdint.h>\n\n'
        f"enum {{\n{enum}    PIXEL_BACKGROUND_COUNT\n}};\n"
        f"enum {{ PIXEL_BACKGROUND_ROAD_TOP = {ROAD_TOP} }};\n\n"
        "typedef struct {\n"
        "    lv_image_dsc_t image;   /* tiles horizontally */\n"
        "    int16_t y;              /* screen row of its top edge */\n"
        "    uint16_t speed;         /* scroll speed in 1/1000 px per ms at cruising pace */\n"
        "    uint16_t period;        /* 0: tiles across the screen; else one copy every period px */\n"
        "} pixel_background_layer_t;\n\n"
        "typedef struct {\n"
        "    uint32_t sky_top, sky_bottom;\n"
        "    const pixel_background_layer_t *layers;\n"
        "    unsigned layer_count;\n"
        "} pixel_background_t;\n\n"
        "extern const pixel_background_t pixel_backgrounds[PIXEL_BACKGROUND_COUNT];\n")
    print(f"{len(names)} backgrounds, {total} bytes RGB565A8")
    if preview:
        preview.mkdir(parents=True, exist_ok=True)
        for scene, spec in scenes().items():
            top, bottom = spec["sky"]
            im = Image.new("RGBA", (SCREEN, SCREEN))
            for y in range(SCREEN):
                t = min(1, y / ROAD_TOP)
                c = [round(((top >> s) & 255) * (1 - t) + ((bottom >> s) & 255) * t) for s in (16, 8, 0)]
                ImageDraw.Draw(im).line((0, y, SCREEN, y), fill=tuple(c) + (255,))
            for name, img, y, speed, period in spec["layers"]:
                if period and not speed:
                    xs = [(SCREEN - img.width) // 2]
                else:
                    xs = range(0 if not period else 60, SCREEN, period or img.width)
                for x in xs:
                    im.alpha_composite(img, (x, y))
            im.save(preview / f"background_{scene.lower()}.png")


def main():
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--preview", type=Path)
    write(parser.parse_args().preview)


if __name__ == "__main__":
    main()
