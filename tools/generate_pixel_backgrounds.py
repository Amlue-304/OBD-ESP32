#!/usr/bin/env python3
"""Draw the pixel home backgrounds (original pixel art) and encode them for LVGL.

Two scenes, each a stack of horizontally tiling layers that pixel_home.c scrolls
at different speeds (parallax): a city highway at night and a snowy country road.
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
ROAD_TOP = 246            # far edge of the road, behind the car body (the tyres touch at ~312)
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


# --------------------------------------------------------- city highway --
def highway(w=96):
    """Highway seen from the side: the car runs in the near lane between a dashed
    lane line and the solid edge line just below its tyres; an embankment below."""
    img, rnd = canvas(w, ROAD_H), random.Random(5)
    d = ImageDraw.Draw(img)
    cols, rows = w // PX, ROAD_H // PX
    block(d, 0, 0, cols, 47, (30, 32, 40, 255))                        # asphalt
    for _ in range(cols * 47 // 10):
        block(d, rnd.randrange(cols), rnd.randrange(47), 1, 1, (40, 42, 52, 255))
    block(d, 0, 0, cols, 2, (64, 66, 76, 255))                         # far shoulder by the barrier
    block(d, 0, 2, cols, 1, (232, 234, 240, 255))                      # far edge line
    block(d, 0, 47, cols, 1, (232, 234, 240, 255))                     # near edge line
    block(d, 0, 48, cols, 3, (64, 66, 76, 255))                        # near shoulder
    block(d, 0, 51, cols, 1, (96, 98, 108, 255))                       # its kerb
    block(d, 0, 52, cols, rows - 52, (16, 30, 30, 255))                # dark grass embankment
    for _ in range(cols * (rows - 52) // 6):
        block(d, rnd.randrange(cols), rnd.randrange(52, rows), 1, 1,
              rnd.choice(((24, 44, 40, 255), (12, 22, 24, 255))))
    return img


def guardrail(w=96, h=16):
    """Steel guardrail on the near embankment; it scrolls past in the foreground."""
    img = canvas(w, h)
    d = ImageDraw.Draw(img)
    cols, rows = w // PX, h // PX
    for x in range(0, cols, 16):
        block(d, x + 2, 2, 2, rows - 2, (84, 88, 100, 255))              # posts
    block(d, 0, 2, cols, 3, (168, 172, 184, 255))                        # rail
    block(d, 0, 2, cols, 1, (220, 224, 232, 255))
    block(d, 0, 5, cols, 1, (96, 100, 112, 255))
    return img


def barrier(w=64, h=22):
    """Concrete median barrier with amber reflectors; it scrolls past."""
    img = canvas(w, h)
    d = ImageDraw.Draw(img)
    cols, rows = w // PX, h // PX
    block(d, 0, 0, cols, rows, (128, 132, 144, 255))
    block(d, 0, 0, cols, 1, (176, 180, 192, 255))                      # lit top edge
    block(d, 0, rows - 2, cols, 2, (88, 92, 104, 255))                 # wider foot
    for x in range(0, cols, 16):
        block(d, x, 0, 1, rows, (100, 104, 116, 255))                  # joints between segments
        block(d, x + 8, 4, 2, 2, (255, 176, 40, 255))                  # reflector
    return img


# ------------------------------------------------------ snowy country road --
def snow_road(w=96):
    """Country road after snowfall: snow banks on both sides, grey wet asphalt with
    slush and a double yellow centre line, a snowfield below."""
    img, rnd = canvas(w, ROAD_H), random.Random(23)
    d = ImageDraw.Draw(img)
    cols, rows = w // PX, ROAD_H // PX
    block(d, 0, 0, cols, rows, (58, 64, 78, 255))                      # asphalt
    for _ in range(cols * 47 // 8):                                    # slush patches
        block(d, rnd.randrange(cols), rnd.randrange(4, 46), rnd.randint(1, 3), 1, (96, 104, 120, 255))
    block(d, 0, 0, cols, 3, (226, 234, 246, 255))                      # far snow bank
    for x in range(cols):
        n = rnd.choice((0, 1, 1, 2))
        if n:
            block(d, x, 3, 1, n, (196, 206, 224, 255))
    block(d, 0, 12, cols, 1, (232, 186, 60, 255))                      # double yellow centre line
    block(d, 0, 14, cols, 1, (232, 186, 60, 255))
    block(d, 0, 47, cols, rows - 47, (172, 186, 212, 255))             # near bank and snowfield, in moonlight
    for x in range(cols):
        block(d, x, 46, 1, rnd.choice((1, 1, 2)), (200, 212, 232, 255))
    for y in range(52, rows, 9):                                       # soft drifts
        for x in range(cols):
            if (x * 3 + y * 7) % 23 < 9:
                block(d, x, y + (x // 6) % 2, 1, 1, (150, 164, 194, 255))
    for _ in range(cols * 3):                                          # sparkle in the snow
        block(d, rnd.randrange(cols), rnd.choice((rnd.randrange(0, 3), rnd.randrange(48, rows))), 1, 1,
              (236, 242, 255, 255))
    return img


def ruts(w=160, colour=(52, 56, 68)):
    """Tyre tracks pressed into the slush, broken into streaks so they show the motion."""
    img, rnd = canvas(w, PX * 2), random.Random(31)
    d = ImageDraw.Draw(img)
    x = 0
    while x < w // PX:
        n = rnd.randint(6, 16)
        block(d, x, rnd.randint(0, 1), n, 1, colour + (255,))
        x += n + rnd.randint(3, 8)
    return img


def pines(w=256, h=150, seed=17):
    """Snow-laden pine forest along the horizon."""
    img, rnd = canvas(w, h), random.Random(seed)
    d = ImageDraw.Draw(img)
    cols, rows = w // PX, h // PX
    x = 0
    while x < cols - 4:
        tall = rnd.randint(rows * 2 // 5, rows - 2)
        half = max(3, tall // 4)
        dark = rnd.choice(((22, 44, 52), (18, 36, 46), (26, 52, 58)))
        for y in range(tall):                                          # stepped triangle
            width = 1 + (y * half) // tall + (y % 5 == 4)
            top = rows - tall + y
            block(d, x + half - width, top, width * 2 + 1, 1, dark + (255,))
            if y % 6 == 5 or y == 0:                                   # snow resting on each tier
                block(d, x + half - width, top, width, 1, (206, 218, 236, 255))
        block(d, x + half, rows - 2, 1, 2, (40, 30, 28, 255))           # trunk
        x += half * 2 + rnd.randint(0, 3)
    return img


def delineator(h=46):
    """Roadside marker post: white with a red reflector band, capped with snow."""
    img = canvas(10, h)
    d = ImageDraw.Draw(img)
    rows = h // PX
    block(d, 1, 2, 3, rows - 2, (236, 238, 244, 255))
    block(d, 1, 5, 3, 3, (220, 40, 40, 255))
    block(d, 0, 1, 5, 2, (250, 252, 255, 255))                           # snow cap
    block(d, 4, 2, 1, rows - 2, (150, 156, 170, 255))                    # shaded side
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
        "HIGHWAY": {
            "sky": (0x04060f, 0x231a46),
            "layers": [
                ("stars", stars(240, 150, 46, 3), 10, 0, 0),
                ("skyline", skyline(), ROAD_TOP - 176, 6, 0),
                ("light", streetlight(), ROAD_TOP - 200, 190, 240),
                ("barrier", barrier(), ROAD_TOP - 22, 190, 0),
                ("road", highway(), ROAD_TOP, 0, 0),
                ("guardrail", guardrail(), ROAD_TOP + 106, 190, 0),
                ("lane", lane((214, 218, 228), (24, 16)), ROAD_TOP + 28, 190, 0),
            ],
        },
        "SNOW": {
            "sky": (0x010309, 0x1a2a48),
            "layers": [
                ("stars", stars(240, 200, 90, 7), 6, 0, 0),
                ("pines", pines(), ROAD_TOP - 150, 10, 0),
                ("road", snow_road(), ROAD_TOP, 0, 0),
                ("post", delineator(30), ROAD_TOP + 82, 190, 200),
                ("ruts", ruts(176, (46, 50, 62)), ROAD_TOP + 76, 190, 0),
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
        "    uint16_t speed;         /* scroll speed in 1/1000 px per ms at 60 km/h */\n"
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
