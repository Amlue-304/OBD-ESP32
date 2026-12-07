#!/usr/bin/env python3
"""Draw the original boot animation (a gauge sweep) into assets/boot-animation.gif.

Everything is generated from geometry and Pillow's bundled font, so the GIF
carries no third-party artwork. Run tools/generate_boot_animation.py afterwards
to pack it for the firmware.
"""
from math import cos, radians, sin
from pathlib import Path

from PIL import Image, ImageDraw, ImageFont

ROOT = Path(__file__).resolve().parents[1]
OUTPUT = ROOT / "firmware/mini-gauge/assets/boot-animation.gif"
SIZE = 466
CENTER = SIZE / 2
FRAMES = 16
START, SPAN = 135, 270          # gauge opens at the bottom
BACKGROUND = (6, 8, 12)
TRACK = (34, 40, 52)
ACCENT = (0, 200, 255)
WARN = (255, 80, 60)
TEXT = (235, 240, 245)


def ease(t: float) -> float:
    return 1 - (1 - t) ** 3


def needle_fraction(i: int) -> float:
    # Sweep up to full scale, fall back, settle at idle.
    if i < 8:
        return ease(i / 7)
    if i < 13:
        return 1 - 0.85 * ease((i - 7) / 5)
    return 0.15


def frame(i: int) -> Image.Image:
    img = Image.new("RGB", (SIZE, SIZE), BACKGROUND)
    d = ImageDraw.Draw(img)
    r = 200
    box = (CENTER - r, CENTER - r, CENTER + r, CENTER + r)
    d.arc(box, START, START + SPAN, fill=TRACK, width=18)
    f = needle_fraction(i)
    if f > 0:
        red_from = 0.8
        d.arc(box, START, START + SPAN * min(f, red_from), fill=ACCENT, width=18)
        if f > red_from:
            d.arc(box, START + SPAN * red_from, START + SPAN * f, fill=WARN, width=18)
    for k in range(11):
        a = radians(START + SPAN * k / 10)
        r0, r1 = (160, 182) if k % 5 == 0 else (170, 182)
        d.line((CENTER + r0 * cos(a), CENTER + r0 * sin(a), CENTER + r1 * cos(a), CENTER + r1 * sin(a)),
               fill=TEXT, width=4 if k % 5 == 0 else 2)
    a = radians(START + SPAN * f)
    d.line((CENTER, CENTER, CENTER + 150 * cos(a), CENTER + 150 * sin(a)), fill=WARN, width=6)
    d.ellipse((CENTER - 14, CENTER - 14, CENTER + 14, CENTER + 14), fill=TEXT)
    if i >= 10:
        alpha = min(1.0, (i - 9) / 3)
        color = tuple(int(b + (t - b) * alpha) for b, t in zip(BACKGROUND, TEXT))
        # Dark plate keeps the wordmark readable over the needle.
        d.rounded_rectangle((CENTER - 110, CENTER - 80, CENTER + 110, CENTER + 70), 18, fill=BACKGROUND)
        d.text((CENTER, CENTER - 50), "ESP32", font=ImageFont.load_default(size=40), fill=color, anchor="mm",
               stroke_width=2, stroke_fill=color)
        d.text((CENTER, CENTER + 14), "OBD", font=ImageFont.load_default(size=100), fill=color, anchor="mm",
               stroke_width=3, stroke_fill=color)
    if i >= 13:
        # Close the gauge into a full ring for the final logo hold.
        alpha = (i - 12) / 3
        ring = tuple(int(b + (t - b) * alpha) for b, t in zip(BACKGROUND, ACCENT))
        d.arc((CENTER - 211, CENTER - 211, CENTER + 211, CENTER + 211), 0, 360, fill=ring, width=12)
    return img


def main() -> None:
    frames = [frame(i) for i in range(FRAMES)]
    delays = [170] * FRAMES   # packer halves these with midpoints (85 ms)
    OUTPUT.parent.mkdir(parents=True, exist_ok=True)
    frames[0].save(OUTPUT, save_all=True, append_images=frames[1:], duration=delays, loop=0, optimize=False)
    print(f"{OUTPUT.relative_to(ROOT)}: {FRAMES} frames")


if __name__ == "__main__":
    main()
