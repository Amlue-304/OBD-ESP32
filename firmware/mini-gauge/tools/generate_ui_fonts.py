# coding: utf-8
"""Regenerate the fixed Chinese UI subsets with a local lv_font_conv 1.5.3.

Normal firmware builds use checked-in C assets and need no font tools.
Run from any directory; provide paths to lv_font_conv.js and the upstream OTF.
"""
import argparse
from pathlib import Path
import re
import subprocess

SIZES = (12, 14, 16, 18, 20, 24, 26)
ROOT = Path(__file__).resolve().parents[1]


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--converter", type=Path)
    parser.add_argument("--font", type=Path)
    parser.add_argument("--check", action="store_true", help="verify that every UI string has a recorded glyph")
    args = parser.parse_args()
    characters = set()
    for source in (ROOT / "main").glob("*.c"):
        for literal in re.findall(r'"((?:[^"\\]|\\.)*)"', source.read_text()):
            characters.update(c for c in literal if ord(c) > 127)
    symbols = "".join(sorted(characters))
    if args.check:
        recorded = set((ROOT / "main/fonts/ui_characters.txt").read_text().strip())
        missing = characters - recorded
        if missing:
            raise SystemExit(f"UI font is missing characters: {''.join(sorted(missing))}")
        print(f"UI font source coverage passed: {len(characters)} characters")
        return
    if not args.converter or not args.font:
        parser.error("--converter and --font are required when regenerating fonts")
    (ROOT / "main/fonts/ui_characters.txt").write_text(symbols + "\n")
    for size in SIZES:
        name = f"mini_ui_cjk_{size}"
        subprocess.run([
            "node", str(args.converter.resolve()), "--font", str(args.font.resolve()),
            "--symbols", symbols, "--size", str(size), "--bpp", "2",
            "--format", "lvgl", "--lv-include", "lvgl.h", "--no-compress",
            "--no-kerning", "--lv-font-name", name,
            "--output", str(ROOT / f"main/fonts/{name}.c"),
        ], check=True)
        output = ROOT / f"main/fonts/{name}.c"
        output.write_text(output.read_text().rstrip() + "\n")
    print(f"Generated {len(symbols)} characters at {len(SIZES)} sizes")


if __name__ == "__main__":
    main()
