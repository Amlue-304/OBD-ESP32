#!/usr/bin/env python3
"""Encode the approved transparent pixel car as a flash-resident LVGL sprite."""

from pathlib import Path
from math import cos, pi, sin

from PIL import Image, ImageDraw


ROOT = Path(__file__).resolve().parents[1]
SOURCE = ROOT / "firmware/mini-gauge/assets/pixel-mini-car-source.png"
OUTPUT = ROOT / "firmware/mini-gauge/main/pixel_mini_car.c"
SOURCE_SIZE = (2172, 724)
# Compress only the door/window band; both wheel arches and the full rear stay intact.
MIDDLE_START = 760
MIDDLE_END = 1350
MIDDLE_SCALE = 0.90
HEIGHT = 138
WHEEL_SIZE = 48
WHEEL_FRAMES = 4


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

    car_data = encode(sprite)
    output = '#include "pixel_mini_car.h"\n\n' + array("car_pixels", car_data)
    wheel_names = []
    for frame in range(WHEEL_FRAMES):
        motion = Image.new("RGBA", (WHEEL_SIZE, WHEEL_SIZE))
        draw = ImageDraw.Draw(motion)
        draw.ellipse((3, 3, 44, 44), fill=(23, 25, 29, 255),
                     outline=(185, 190, 190, 255), width=2)
        for marker in range(5):
            angle = (marker * 72 + frame * 18) * pi / 180
            x = round(23.5 + 14 * cos(angle))
            y = round(23.5 + 14 * sin(angle))
            draw.rectangle((x - 2, y - 2, x + 1, y + 1), fill=(210, 216, 218, 255))
        draw.ellipse((20, 20, 27, 27), fill=(62, 66, 69, 255))
        draw.rectangle((9, 29, 12, 34), fill=(190, 28, 24, 255))
        name = f"wheel_{frame}_pixels"
        output += array(name, encode(motion))
        wheel_names.append(name)
    output += "const lv_image_dsc_t pixel_mini_car = " + \
        descriptor("car_pixels", width, HEIGHT) + ";\n\n"
    output += "const lv_image_dsc_t pixel_mini_wheels[2][PIXEL_MINI_WHEEL_FRAME_COUNT] = {\n"
    for _ in range(2):
        output += "    {\n" + "".join(
            "        " + descriptor(name, WHEEL_SIZE, WHEEL_SIZE) + ",\n"
            for name in wheel_names) + "    },\n"
    output += "};\n"
    OUTPUT.write_text(output)
    print(f"{width}x{HEIGHT} car, {WHEEL_FRAMES} wheel frames, "
          f"{len(car_data) + WHEEL_FRAMES * WHEEL_SIZE * WHEEL_SIZE * 3} bytes RGB565A8")


if __name__ == "__main__":
    main()
