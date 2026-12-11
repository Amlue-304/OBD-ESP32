#!/usr/bin/env python3
"""Encode the approved transparent pixel car as a flash-resident LVGL sprite.

The source picture keeps its body; the wheels are replaced by the owner's
bronze ADVAN Racing TC-4 wheels with red calipers, drawn at screen resolution
in WHEEL_FRAMES turning steps. The header gives wheel positions relative to
the car sprite.

    python3 tools/generate_pixel_mini_asset.py [--preview DIR]
"""

import argparse
from collections import Counter
from pathlib import Path
from math import cos, radians, sin

from PIL import Image, ImageDraw


ROOT = Path(__file__).resolve().parents[1]
SOURCE = ROOT / "firmware/mini-gauge/assets/pixel-mini-car-source.png"
OUTPUT = ROOT / "firmware/mini-gauge/main/pixel_mini_car.c"
OUTPUT_H = ROOT / "firmware/mini-gauge/main/pixel_mini_car.h"
SOURCE_SIZE = (2172, 724)
# Compress only the door/window band; both wheel arches and the full rear stay intact.
MIDDLE_START = 760
MIDDLE_END = 1350
MIDDLE_SCALE = 0.90
HEIGHT = 156                 # the home shows only the car now
WHEEL_SIZE = 54
WHEEL_FRAMES = 4
WHEEL_STEP_DEG = 18          # 4 x 18 deg = one 72 deg step of a five-spoke wheel
# Wheels in the source picture: centre (x, y) and outer radius of the light rim, source pixels.
SOURCE_WHEELS = {"front": (592.0, 587.5), "rear": (1575.5, 587.5)}
SOURCE_RIM_RADIUS = 108.0

# ADVAN Racing TC-4, Umber Bronze, drawn in screen pixels.
TC4 = {
    "spokes": 5,
    "spoke_profile": [(0.26, 0.34), (0.55, 0.23), (0.86, 0.19), (1.0, 0.26)],  # (radius, width) of rim
    "hub_radius": 0.30,
    "caliper": {"front": (138, 222), "rear": (-42, 42)},   # degrees, clockwise from +x
    "supersample": 8,
}
COLOURS = {
    "outline": (8, 8, 10), "lip": (120, 84, 38), "lip_hi": (190, 146, 84),
    "barrel": (22, 20, 20), "disc_edge": (112, 114, 118), "disc": (86, 88, 92),
    "disc_dark": (50, 52, 56), "caliper_dark": (120, 12, 14), "caliper": (220, 30, 26),
    "caliper_hi": (255, 104, 90), "bronze_hi": (196, 150, 86), "bronze": (146, 102, 48),
    "bronze_dark": (84, 56, 24), "cap": (190, 146, 84),
}


def draw_tc4(cx: float, cy: float, rim: float, frame: int, side: str) -> Image.Image:
    """One WHEEL_SIZE frame; (cx, cy) is the wheel centre inside it, rim its radius."""
    k = TC4["supersample"]
    names = list(COLOURS)
    img = Image.new("L", (WHEEL_SIZE * k, WHEEL_SIZE * k), 0)
    d = ImageDraw.Draw(img)

    def ring(r, name, start=None, end=None, inner=None):
        bb = ((cx - r) * k, (cy - r) * k, (cx + r) * k, (cy + r) * k)
        if start is None and inner is None:
            d.ellipse(bb, fill=names.index(name) + 1)
            return
        mask = Image.new("1", img.size, 0)
        md = ImageDraw.Draw(mask)
        if start is None:
            md.ellipse(bb, fill=1)
        else:
            md.pieslice(bb, start, end, fill=1)
        if inner:
            md.ellipse(((cx - inner) * k, (cy - inner) * k, (cx + inner) * k, (cy + inner) * k), fill=0)
        img.paste(names.index(name) + 1, mask=mask)

    def poly(points, name):
        d.polygon([(x * k, y * k) for x, y in points], fill=names.index(name) + 1)

    ring(rim + 1.0, "outline")
    ring(rim, "lip")
    ring(rim, "lip_hi", 190, 290, inner=rim - 1.0)            # light on the upper-left lip
    ring(rim - 1.4, "outline")
    ring(rim - 2.2, "barrel")
    ring(rim * 0.84, "disc_edge")
    ring(rim * 0.79, "disc")
    ring(rim * 0.45, "disc_dark")
    a0, a1 = TC4["caliper"][side]
    ring(rim - 2.4, "outline", a0 - 3, a1 + 3, inner=rim * 0.46)
    ring(rim - 3.2, "caliper_dark", a0, a1, inner=rim * 0.52)
    ring(rim - 3.8, "caliper", a0 + 4, a1 - 4, inner=rim * 0.57)
    ring(rim - 4.4, "caliper_hi", a0 + 10, (a0 + a1) / 2, inner=rim - 5.6)
    step = 360 / TC4["spokes"]
    phase = frame * WHEEL_STEP_DEG - 90
    light = radians(-135)
    reach = rim - 1.4
    for n in range(TC4["spokes"]):
        ang = radians(phase + n * step)
        ux, uy, nx, ny = cos(ang), sin(ang), -sin(ang), cos(ang)
        prof = [(r * reach, wd * rim) for r, wd in TC4["spoke_profile"]]
        left = [(cx + ux * r + nx * wd / 2, cy + uy * r + ny * wd / 2) for r, wd in prof]
        right = [(cx + ux * r - nx * wd / 2, cy + uy * r - ny * wd / 2) for r, wd in prof]
        mid = [(cx + ux * r, cy + uy * r) for r, _ in prof]
        lit_left = (nx * cos(light) + ny * sin(light)) > 0
        e = 0.9
        poly([(x + nx * e, y + ny * e) for x, y in left] +
             [(x - nx * e, y - ny * e) for x, y in right[::-1]], "outline")
        poly(left + right[::-1], "bronze")
        poly((left if lit_left else right) + mid[::-1], "bronze_hi")
    hub = TC4["hub_radius"] * rim
    ring(hub + 0.8, "outline")
    ring(hub, "bronze_dark")
    ring(hub - 1.0, "bronze")
    for n in range(TC4["spokes"]):
        ang = radians(phase + (n + 0.5) * step)
        lx, ly = cx + cos(ang) * hub * 0.62, cy + sin(ang) * hub * 0.62
        d.ellipse(((lx - 0.7) * k, (ly - 0.7) * k, (lx + 0.7) * k, (ly + 0.7) * k),
                  fill=names.index("outline") + 1)
    ring(1.4, "cap")

    data, stride = img.tobytes(), img.width
    out = Image.new("RGBA", (WHEEL_SIZE, WHEEL_SIZE))
    for y in range(WHEEL_SIZE):
        for x in range(WHEEL_SIZE):
            votes = Counter()
            for yy in range(y * k, y * k + k):
                votes.update(data[yy * stride + x * k: yy * stride + x * k + k])
            v = votes.most_common(1)[0][0]
            if v:
                out.putpixel((x, y), (*COLOURS[names[v - 1]], 255))
    return out


def encode(image: Image.Image) -> bytes:
    colors = bytearray()
    alpha = bytearray()
    for red, green, blue, opacity in image.getdata():
        value = ((red >> 3) << 11) | ((green >> 2) << 5) | (blue >> 3)
        colors.extend((value & 255, value >> 8))
        alpha.append(255 if opacity >= 128 else 0)
    return bytes(colors + alpha)


def array(name: str, data: bytes) -> str:
    rows = [", ".join(f"0x{byte:02x}" for byte in data[i : i + 16])
            for i in range(0, len(data), 16)]
    return f"static const uint8_t {name}[] __attribute__((aligned(4))) = {{\n" + \
        "".join(f"    {row},\n" for row in rows) + "};\n\n"


def descriptor(name: str, width: int, height: int) -> str:
    return ("{.header = {.magic = LV_IMAGE_HEADER_MAGIC, "
            ".cf = LV_COLOR_FORMAT_RGB565A8, "
            f".w = {width}, .h = {height}, .stride = {width * 2}}}, "
            f".data_size = sizeof({name}), .data = {name}}}")


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--preview", type=Path, help="write PNG previews to this folder")
    args = parser.parse_args()
    source = Image.open(SOURCE).convert("RGBA")
    if source.size != SOURCE_SIZE:
        raise SystemExit(f"unexpected source size: {source.size}")

    middle_width = MIDDLE_END - MIDDLE_START
    shortened_width = round(middle_width * MIDDLE_SCALE)
    shortened = Image.new("RGBA", (source.width - middle_width + shortened_width,
                                    source.height))
    shortened.paste(source.crop((0, 0, MIDDLE_START, source.height)), (0, 0))
    shortened.paste(source.crop((MIDDLE_START, 0, MIDDLE_END, source.height)).resize(
        (shortened_width, source.height), Image.Resampling.NEAREST),
        (MIDDLE_START, 0))
    shortened.paste(source.crop((MIDDLE_END, 0, source.width, source.height)),
                    (MIDDLE_START + shortened_width, 0))

    solid = shortened.getchannel("A").point(lambda alpha: 255 if alpha >= 16 else 0)
    bounds = solid.getbbox()
    if bounds is None:
        raise SystemExit("car sprite has no visible pixels")
    sprite = shortened.crop(bounds)
    width = round(sprite.width * HEIGHT / sprite.height)
    sprite = sprite.resize((width, HEIGHT), Image.Resampling.NEAREST)

    scale = HEIGHT / (bounds[3] - bounds[1])
    removed = middle_width - shortened_width
    rim = SOURCE_RIM_RADIUS * scale
    frames, tops = [], []
    for side, (sx, sy) in SOURCE_WHEELS.items():
        if sx > MIDDLE_END:
            sx -= removed
        cx, cy = (sx - bounds[0]) * scale, (sy - bounds[1]) * scale
        left, top = int(cx) - WHEEL_SIZE // 2, int(cy) - WHEEL_SIZE // 2
        side_frames = [draw_tc4(cx - left, cy - top, rim, f, side) for f in range(WHEEL_FRAMES)]
        sprite.alpha_composite(side_frames[0], (left, top))
        frames.append(side_frames)
        tops.append((left, top))

    car_data = encode(sprite)
    output = ("/* Generated by tools/generate_pixel_mini_asset.py. Do not edit. */\n"
              '#include "pixel_mini_car.h"\n\n' + array("car_pixels", car_data))
    wheel_names = [[], []]
    for s_i, side in enumerate(SOURCE_WHEELS):
        for frame, image in enumerate(frames[s_i]):
            name = f"{side}_wheel_{frame}_pixels"
            output += array(name, encode(image))
            wheel_names[s_i].append(name)
    output += "const lv_image_dsc_t pixel_mini_car = " + \
        descriptor("car_pixels", width, HEIGHT) + ";\n\n"
    output += "const lv_image_dsc_t pixel_mini_wheels[2][PIXEL_MINI_WHEEL_FRAME_COUNT] = {\n"
    for names in wheel_names:
        output += "    {\n" + "".join(
            "        " + descriptor(name, WHEEL_SIZE, WHEEL_SIZE) + ",\n"
            for name in names) + "    },\n"
    output += "};\n"
    OUTPUT.write_text(output)
    OUTPUT_H.write_text(
        "#pragma once\n/* Generated by tools/generate_pixel_mini_asset.py. Do not edit. */\n\n"
        '#include "lvgl.h"\n\nextern const lv_image_dsc_t pixel_mini_car;\n'
        "/* Wheel positions are relative to the top-left corner of pixel_mini_car. */\n"
        f"enum {{\n    PIXEL_MINI_WHEEL_FRAME_COUNT = {WHEEL_FRAMES},\n"
        f"    PIXEL_MINI_SCALE_PERCENT = {round(HEIGHT * 100 / 138)},   /* car size against the first 138 px sprite */\n"
        f"    PIXEL_MINI_FRONT_WHEEL_X = {tops[0][0]}, PIXEL_MINI_FRONT_WHEEL_Y = {tops[0][1]},\n"
        f"    PIXEL_MINI_REAR_WHEEL_X = {tops[1][0]}, PIXEL_MINI_REAR_WHEEL_Y = {tops[1][1]},\n}};\n"
        "extern const lv_image_dsc_t pixel_mini_wheels[2][PIXEL_MINI_WHEEL_FRAME_COUNT];\n")
    print(f"{width}x{HEIGHT} car, 2x{WHEEL_FRAMES} TC-4 wheel frames, "
          f"{len(car_data) + 2 * WHEEL_FRAMES * WHEEL_SIZE * WHEEL_SIZE * 3} bytes RGB565A8")
    if args.preview:
        args.preview.mkdir(parents=True, exist_ok=True)
        white = Image.new("RGBA", sprite.size, (255, 255, 255, 255))
        white.alpha_composite(sprite)
        white.resize((width * 3, HEIGHT * 3), Image.Resampling.NEAREST).save(args.preview / "car_x3_white.png")
        strip = Image.new("RGBA", (WHEEL_SIZE * WHEEL_FRAMES, WHEEL_SIZE * 2), (7, 17, 28, 255))
        for row, side_frames in enumerate(frames):
            for f, image in enumerate(side_frames):
                strip.alpha_composite(image, (f * WHEEL_SIZE, row * WHEEL_SIZE))
        strip.resize((strip.width * 5, strip.height * 5), Image.Resampling.NEAREST).save(
            args.preview / "wheel_frames_x5.png")


if __name__ == "__main__":
    main()
