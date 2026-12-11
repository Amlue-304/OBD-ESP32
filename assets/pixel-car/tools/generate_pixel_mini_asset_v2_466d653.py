#!/usr/bin/env python3
"""Encode the approved transparent pixel car as a flash-resident LVGL sprite."""

from pathlib import Path

from PIL import Image


ROOT = Path(__file__).resolve().parents[1]
SOURCE = ROOT / "firmware/mini-gauge/assets/pixel-mini-car-source.png"
OUTPUT = ROOT / "firmware/mini-gauge/main/pixel_mini_car.c"
SOURCE_SIZE = (2172, 724)
# Compress only the door/window band; both wheel arches and the full rear stay intact.
MIDDLE_START = 760
MIDDLE_END = 1350
MIDDLE_SCALE = 0.90
HEIGHT = 138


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

    colors = bytearray()
    alpha = bytearray()
    for red, green, blue, opacity in sprite.getdata():
        value = ((red >> 3) << 11) | ((green >> 2) << 5) | (blue >> 3)
        colors.extend((value & 255, value >> 8))
        alpha.append(255 if opacity >= 128 else 0)
    data = colors + alpha
    rows = [", ".join(f"0x{byte:02x}" for byte in data[i : i + 16])
            for i in range(0, len(data), 16)]
    OUTPUT.write_text(
        '#include "pixel_mini_car.h"\n\n'
        'static const uint8_t car_pixels[] __attribute__((aligned(4))) = {\n'
        + "".join(f"    {row},\n" for row in rows)
        + "};\n\n"
        + "const lv_image_dsc_t pixel_mini_car = {\n"
        + "    .header = {.magic = LV_IMAGE_HEADER_MAGIC, .cf = LV_COLOR_FORMAT_RGB565A8,\n"
        + f"               .w = {width}, .h = {HEIGHT}, .stride = {width * 2}}},\n"
        + "    .data_size = sizeof(car_pixels), .data = car_pixels,\n"
        + "};\n"
    )
    print(f"{width}x{HEIGHT}, {len(data)} bytes RGB565A8")


if __name__ == "__main__":
    main()
