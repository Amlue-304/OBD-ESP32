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
    # (radius, width) of rim: an even-width spoke that flares into the rim at its foot.
    "spoke_profile": [(0.28, 0.19), (0.66, 0.19), (0.80, 0.205), (0.90, 0.245), (0.96, 0.30), (1.0, 0.345)],
    "hub_radius": 0.29,          # centre disc, of the rim radius
    "pocket_radius": 0.222,      # recessed ring holding the lug nuts, of the rim radius
    "fillet": 3.2,               # screen px over which a spoke root curves into the disc
    "caliper": {"front": (138, 222), "rear": (-42, 42)},   # degrees, clockwise from +x
    "supersample": 8,
}
COLOURS = {
    "outline": (8, 8, 10), "lip": (124, 94, 66), "lip_hi": (196, 162, 122),
    "barrel": (22, 20, 20), "disc_edge": (112, 114, 118), "disc": (86, 88, 92),
    "disc_dark": (50, 52, 56), "caliper_dark": (120, 12, 14), "caliper": (220, 30, 26),
    "caliper_hi": (255, 104, 90), "bronze_hi": (204, 168, 124), "bronze": (150, 114, 78),
    "bronze_dark": (84, 62, 42), "cap": (198, 166, 120), "cap_hi": (242, 226, 196),
    "nut": (40, 40, 44), "nut_hi": (168, 168, 174),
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
    hub = TC4["hub_radius"] * rim

    def dot(x, y, r, name):
        d.ellipse(((x - r) * k, (y - r) * k, (x + r) * k, (y + r) * k), fill=names.index(name) + 1)

    def square(x, y, size, name):                 # whole screen pixels keep tiny parts crisp
        x0, y0 = int(x), int(y)
        d.rectangle((x0 * k, y0 * k, (x0 + size) * k - 1, (y0 + size) * k - 1), fill=names.index(name) + 1)

    # Centre disc outline first: it only stays visible in the gaps between spokes.
    ring(hub + 0.9, "outline")
    spokes = []
    for n in range(TC4["spokes"]):
        ang = radians(phase + n * step)
        ux, uy, nx, ny = cos(ang), sin(ang), -sin(ang), cos(ang)
        # Root fillet: a concave curve widens the spoke smoothly where it meets the disc.
        base = TC4["spoke_profile"][0][1] * rim
        fillet = TC4["fillet"]
        prof = []
        for i in range(13):
            t = i / 12                                          # 0 at the disc edge, 1 where the fillet ends
            prof.append((hub - 0.8 + t * (fillet + 0.8), base + hub * 0.95 * (1 - t) ** 2.2))
        prof += [(r * reach, wd * rim) for r, wd in TC4["spoke_profile"] if r * reach > hub + fillet]
        left = [(cx + ux * r + nx * wd / 2, cy + uy * r + ny * wd / 2) for r, wd in prof]
        right = [(cx + ux * r - nx * wd / 2, cy + uy * r - ny * wd / 2) for r, wd in prof]
        mid = [(cx + ux * r, cy + uy * r) for r, _ in prof]
        lit_left = (nx * cos(light) + ny * sin(light)) > 0
        e = 0.9
        poly([(x + nx * e, y + ny * e) for x, y in left] +
             [(x - nx * e, y - ny * e) for x, y in right[::-1]], "outline")
        spokes.append((left, right, mid, lit_left))
    for left, right, mid, lit_left in spokes:
        poly(left + right[::-1], "bronze")
        poly((left if lit_left else right) + mid[::-1], "bronze_hi")
    # The disc is one piece with the spokes: same bronze, no line between them.
    ring(hub, "bronze")
    ring(hub, "bronze_hi", 200, 290, inner=hub - 1.0)

    # A smaller recessed ring inside the disc holds the five lug nuts and the hub cap.
    pocket = TC4["pocket_radius"] * rim
    ring(pocket + 0.8, "outline")
    ring(pocket, "bronze_dark")
    ring(pocket, "bronze", 20, 110, inner=pocket - 0.9)      # far wall of the recess catches light
    for n in range(TC4["spokes"]):
        ang = radians(phase + n * step)                        # nuts line up with the spokes
        lx, ly = cx + cos(ang) * pocket * 0.62 - 1, cy + sin(ang) * pocket * 0.62 - 1
        square(lx, ly, 2, "nut")
        square(lx, ly, 1, "nut_hi")
    square(cx - 1.5, cy - 1.5, 3, "outline")      # axle bore
    square(cx - 1, cy - 1, 2, "cap")              # brass centre cap
    square(cx - 1, cy - 1, 1, "cap_hi")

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


def encode_soft(image: Image.Image) -> bytes:
    """Like encode, but keeps partial alpha for glows."""
    colors = bytearray()
    alpha = bytearray()
    for red, green, blue, opacity in image.getdata():
        value = ((red >> 3) << 11) | ((green >> 2) << 5) | (blue >> 3)
        colors.extend((value & 255, value >> 8))
        alpha.append(opacity)
    return bytes(colors + alpha)


# Lit lamps, measured on the 156 px car (scaled with HEIGHT). Glows use stepped alpha
# bands so they keep the pixel look.
HEADLAMP = {"centre": (29.5, 79.0), "radius": 12.5, "box": (-34, 58, 50, 100)}
TAILLAMP = {"box": (326, 56, 361 + 10, 96)}
WARM = (255, 236, 176)


def blend(under, over, a):
    return tuple(round(u + (o - u) * a / 255) for u, o in zip(under, over))


def lit_headlamp(sprite: Image.Image):
    k = HEIGHT / 156
    cx, cy, r = HEADLAMP["centre"][0] * k, HEADLAMP["centre"][1] * k, HEADLAMP["radius"] * k
    x0, y0, x1, y1 = (round(v * k) for v in HEADLAMP["box"])
    out = Image.new("RGBA", (x1 - x0, y1 - y0))
    for y in range(y0, y1):
        for x in range(x0, x1):
            under = sprite.getpixel((x, y)) if 0 <= x < sprite.width and 0 <= y < sprite.height else (0, 0, 0, 0)
            d = ((x + 0.5 - cx) ** 2 + (y + 0.5 - cy) ** 2) ** 0.5
            px = None
            if d <= r and under[3]:
                # Brighten the lamp but keep its own pixels, so the ring, lens and
                # projector keep their shapes: dark outline untouched.
                lum = sum(under[:3]) / 3
                if lum > 150:
                    px = (255, 255, 250, 255)              # LED ring
                elif lum > 40:
                    px = (*blend(under[:3], (255, 244, 214), 150), 255)
            else:
                # Beam: a wedge forward of the lamp, fading away from the car.
                beam = None
                front = next((fx for fx in range(sprite.width) if 0 <= y < sprite.height
                              and sprite.getpixel((fx, y))[3]), sprite.width)
                if x < min(cx - r * 0.6, front) and not under[3]:
                    spread = r * 0.55 + (cx - x) * 0.28
                    if abs(y + 0.5 - (cy + (cx - x) * 0.10)) <= spread:
                        reach = (cx - x) / (cx - x0)
                        edge = abs(y + 0.5 - (cy + (cx - x) * 0.10)) / spread
                        beam = (120, 92, 68, 46, 26)[min(4, int(reach * 5))]
                        if edge > 0.7:
                            beam = beam * 2 // 3
                halo = None
                if d <= r + 7 * k:
                    # Starts right at the black outline and fades out in steps.
                    halo = 130 if d <= r + 2 * k else 84 if d <= r + 4 * k else 48 if d <= r + 5.5 * k else 22
                a = max(beam or 0, halo or 0)
                # Glow only in the air around the car: the lamp housing and body keep
                # their outline, so the lamp keeps its shape.
                if a and not under[3]:
                    px = (*WARM, a)
            if px:
                out.putpixel((x - x0, y - y0), px)
    return out, (x0, y0)


def lit_taillamp(sprite: Image.Image, brake: bool):
    from PIL import ImageFilter
    k = HEIGHT / 156
    x0, y0, x1, y1 = (round(v * k) for v in TAILLAMP["box"])
    region = Image.new("RGBA", (x1 - x0, y1 - y0))
    region.paste(sprite.crop((x0, y0, min(x1, sprite.width), y1)), (0, 0))
    lens = Image.new("L", region.size, 0)
    for y in range(region.height):
        for x in range(region.width):
            rr, g, b, a = region.getpixel((x, y))
            if a and rr > 120 and g < 90 and b < 90:
                lens.putpixel((x, y), 255)
    rings = [lens.filter(ImageFilter.MaxFilter(n)) for n in ((3, 5, 7) if not brake else (3, 7, 11))]
    alphas = (120, 64, 28) if not brake else (170, 100, 44)
    glow = (255, 40, 36) if brake else (230, 30, 34)
    out = Image.new("RGBA", region.size)
    for y in range(region.height):
        for x in range(region.width):
            under = region.getpixel((x, y))
            if lens.getpixel((x, y)):
                bright = under[0] > 200
                if brake:
                    px = (255, 120, 104, 255) if bright else (255, 52, 44, 255)
                else:
                    px = (255, 72, 64, 255) if bright else (214, 26, 28, 255)
            else:
                a = next((al for ring, al in zip(rings, alphas) if ring.getpixel((x, y))), 0)
                if not a:
                    continue
                px = (*blend(under[:3], glow, a), 255) if under[3] else (*glow, a)
            out.putpixel((x, y), px)
    return out, (x0, y0)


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

    headlamp, head_at = lit_headlamp(sprite)
    tails = [lit_taillamp(sprite, brake) for brake in (False, True)]
    tail_at = tails[0][1]

    car_data = encode(sprite)
    output = ("/* Generated by tools/generate_pixel_mini_asset.py. Do not edit. */\n"
              '#include "pixel_mini_car.h"\n\n' + array("car_pixels", car_data))
    wheel_names = [[], []]
    for s_i, side in enumerate(SOURCE_WHEELS):
        for frame, image in enumerate(frames[s_i]):
            name = f"{side}_wheel_{frame}_pixels"
            output += array(name, encode(image))
            wheel_names[s_i].append(name)
    output += array("headlamp_pixels", encode_soft(headlamp))
    output += array("taillamp_run_pixels", encode_soft(tails[0][0]))
    output += array("taillamp_brake_pixels", encode_soft(tails[1][0]))
    output += "const lv_image_dsc_t pixel_mini_headlamp = " + \
        descriptor("headlamp_pixels", *headlamp.size) + ";\n"
    output += "const lv_image_dsc_t pixel_mini_taillamp[2] = {\n    " + \
        descriptor("taillamp_run_pixels", *tails[0][0].size) + ",\n    " + \
        descriptor("taillamp_brake_pixels", *tails[1][0].size) + ",\n};\n\n"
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
        f"    PIXEL_MINI_REAR_WHEEL_X = {tops[1][0]}, PIXEL_MINI_REAR_WHEEL_Y = {tops[1][1]},\n"
        f"    PIXEL_MINI_HEADLAMP_X = {head_at[0]}, PIXEL_MINI_HEADLAMP_Y = {head_at[1]},\n"
        f"    PIXEL_MINI_TAILLAMP_X = {tail_at[0]}, PIXEL_MINI_TAILLAMP_Y = {tail_at[1]},\n}};\n"
        "extern const lv_image_dsc_t pixel_mini_wheels[2][PIXEL_MINI_WHEEL_FRAME_COUNT];\n"
        "/* Lit lamps with their glow: headlamp, and tail lamp as running light [0] or brake light [1]. */\n"
        "extern const lv_image_dsc_t pixel_mini_headlamp;\n"
        "extern const lv_image_dsc_t pixel_mini_taillamp[2];\n")
    print(f"{width}x{HEIGHT} car, 2x{WHEEL_FRAMES} TC-4 wheel frames, "
          f"{len(car_data) + 2 * WHEEL_FRAMES * WHEEL_SIZE * WHEEL_SIZE * 3} bytes RGB565A8")
    if args.preview:
        args.preview.mkdir(parents=True, exist_ok=True)
        white = Image.new("RGBA", sprite.size, (255, 255, 255, 255))
        white.alpha_composite(sprite)
        white.resize((width * 3, HEIGHT * 3), Image.Resampling.NEAREST).save(args.preview / "car_x3_white.png")
        night = Image.new("RGBA", (width + 60, HEIGHT + 10), (7, 17, 28, 255))
        night.alpha_composite(sprite, (40, 5))
        night.alpha_composite(headlamp, (40 + head_at[0], 5 + head_at[1]))
        night.alpha_composite(tails[1][0], (40 + tail_at[0], 5 + tail_at[1]))
        night.resize((night.width * 3, night.height * 3), Image.Resampling.NEAREST).save(args.preview / "lamps_x3.png")
        strip = Image.new("RGBA", (WHEEL_SIZE * WHEEL_FRAMES, WHEEL_SIZE * 2), (7, 17, 28, 255))
        for row, side_frames in enumerate(frames):
            for f, image in enumerate(side_frames):
                strip.alpha_composite(image, (f * WHEEL_SIZE, row * WHEEL_SIZE))
        strip.resize((strip.width * 5, strip.height * 5), Image.Resampling.NEAREST).save(
            args.preview / "wheel_frames_x5.png")


if __name__ == "__main__":
    main()
