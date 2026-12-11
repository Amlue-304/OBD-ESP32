#!/usr/bin/env python3
"""Encode the approved transparent pixel car as a flash-resident LVGL sprite."""

from pathlib import Path

from PIL import Image


ROOT = Path(__file__).resolve().parents[1]
SOURCE = ROOT / "firmware/mini-gauge/assets/pixel-mini-car-source.png"
OUTPUT = ROOT / "firmware/mini-gauge/main/pixel_mini_car.c"
WIDTH = 344


def main() -> None:
    source = Image.open(SOURCE).convert("RGBA")
    solid = source.getchannel("A").point(lambda alpha: 255 if alpha >= 16 else 0)
    bounds = solid.getbbox()
    if bounds is None:
        raise SystemExit("car sprite has no visible pixels")
    sprite = source.crop(bounds)
    height = round(sprite.height * WIDTH / sprite.width)
    sprite = sprite.resize((WIDTH, height), Image.Resampling.NEAREST)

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
        + f"               .w = {WIDTH}, .h = {height}, .stride = {WIDTH * 2}}},\n"
        + "    .data_size = sizeof(car_pixels), .data = car_pixels,\n"
        + "};\n"
    )
    print(f"{WIDTH}x{height}, {len(data)} bytes RGB565A8")


if __name__ == "__main__":
    main()
