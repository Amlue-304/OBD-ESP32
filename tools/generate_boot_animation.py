#!/usr/bin/env python3
"""Pack assets/boot-animation.gif (see draw_boot_animation.py) into compressed, palette-indexed LVGL frames."""

from pathlib import Path
import hashlib
import struct
import zlib

from PIL import Image, ImageSequence


ROOT = Path(__file__).resolve().parents[1]
SOURCE = ROOT / "firmware/mini-gauge/assets/boot-animation.gif"
OUTPUT = ROOT / "firmware/mini-gauge/main/boot_animation_frames.bin"
MAX_FRAMES = 32
PLAYBACK_MS = 4000
OUTPUT_SIZE = 466
HEADER_BYTES = 16 + MAX_FRAMES * 2 + MAX_FRAMES * 4
PALETTE_BYTES = 256 * 4


def position_frame(frame: Image.Image) -> Image.Image:
    return frame.convert("RGB").resize((OUTPUT_SIZE, OUTPUT_SIZE), Image.Resampling.BILINEAR)


def main() -> None:
    image = Image.open(SOURCE)
    source_width, source_height = image.size
    if source_width != source_height or source_width > 466:
        raise SystemExit(f"unexpected animation dimensions: {image.size}")
    width = height = OUTPUT_SIZE
    stride = (width + 3) & ~3
    originals = [(position_frame(frame), frame.info.get("duration", 0))
                 for frame in ImageSequence.Iterator(image)]
    if len(originals) * 2 - 1 > MAX_FRAMES:
        raise SystemExit("too many source frames for midpoint interpolation")
    frames = []
    delays = []
    for source_index, (original, source_delay) in enumerate(originals):
        candidates = [(original, source_delay)]
        if source_index + 1 < len(originals):
            midpoint = Image.blend(original, originals[source_index + 1][0], 0.5)
            # Midpoints may exceed 256 colors; only these generated frames are quantized.
            midpoint = midpoint.quantize(colors=256, method=Image.Quantize.MEDIANCUT,
                                         dither=Image.Dither.NONE).convert("RGB")
            first = source_delay // 2
            candidates = [(original, first), (midpoint, source_delay - first)]
        for frame, delay in candidates:
            frames.append(frame)
            delays.append(delay)
    if not 1 <= len(frames) <= MAX_FRAMES or any(not 10 <= delay <= 10000 for delay in delays):
        raise SystemExit(f"unsupported frame count or timing: {delays}")
    # Stretch or shorten only the final hold to the fixed playback time.
    if sum(delays[:-1]) >= PLAYBACK_MS:
        raise SystemExit("action frames exceed the requested playback duration")
    delays[-1] = PLAYBACK_MS - sum(delays[:-1])
    packed = []
    for frame in frames:
        colors = sorted(set(frame.getdata()))
        if len(colors) > 256:
            frame = frame.quantize(colors=256, method=Image.Quantize.MEDIANCUT,
                                   dither=Image.Dither.NONE).convert("RGB")
            colors = sorted(set(frame.getdata()))
        if len(colors) > 256:
            raise SystemExit("source frame exceeds an exact 8-bit palette")
        lookup = {color: index for index, color in enumerate(colors)}
        palette = bytearray(PALETTE_BYTES)
        for index, (red, green, blue) in enumerate(colors):
            palette[index * 4:index * 4 + 4] = bytes((blue, green, red, 255))
        rows = bytearray(stride * height)
        for y in range(height):
            for x in range(width):
                rows[y * stride + x] = lookup[frame.getpixel((x, y))]
        packed.append(bytes(palette + rows))
    compressed = [zlib.compress(frame, 6) for frame in packed]
    header = struct.pack("<4s6H", b"BANI", 2, width, height, stride, len(frames), 0)
    header += struct.pack("<" + "H" * MAX_FRAMES, *(delays + [0] * (MAX_FRAMES - len(delays))))
    header += struct.pack("<" + "I" * MAX_FRAMES,
                          *([len(frame) for frame in compressed] +
                            [0] * (MAX_FRAMES - len(compressed))))
    assert len(header) == HEADER_BYTES
    OUTPUT.write_bytes(header + b"".join(compressed))
    print(f"{len(frames)} frames, {sum(delays)} ms, {OUTPUT.stat().st_size} bytes, "
          f"SHA-256 {hashlib.sha256(OUTPUT.read_bytes()).hexdigest()}")


if __name__ == "__main__":
    main()
