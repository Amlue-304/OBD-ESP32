# Fixed Chinese interface

Copyright 2014–2021 Adobe (http://www.adobe.com/).
Noto is a trademark of Google Inc.

Font license: [SIL Open Font License 1.1](NotoSansCJK-OFL.txt).
Source: <https://github.com/notofonts/noto-cjk/tree/Sans2.004>.
Upstream file: `Sans/OTF/SimplifiedChinese/NotoSansCJKsc-Regular.otf`.
SHA-256: `2c76254f6fc379fddfce0a7e84fb5385bb135d3e399294f6eeb6680d0365b74b`.

`mini_ui_cjk_{12,14,16,18,20,24,26}.c` are 2 bpp bitmap subsets
of Noto Sans CJK SC Regular 2.004. They contain the non-ASCII characters in the firmware's C
string literals, recorded in `ui_characters.txt`. `ui_fonts.c` keeps Montserrat
digits, Latin text and icon symbols, with a Chinese subset matching each size.
These are fixed assets in flash; there is no language selector, runtime font
loading, timer or bitmap canvas. User-supplied Wi-Fi network names use a broader fallback font.

Regenerate after changing Chinese wording (paths shown from the workspace root):

```sh
python3 firmware/mini-gauge/tools/generate_ui_fonts.py \
  --converter /path/to/lv_font_conv/lv_font_conv.js \
  --font build/navigation-research/fonts/NotoSansCJKsc-Regular.otf
```

Use `lv_font_conv` 1.5.3. `tests/ui_fonts_test.c` checks the entire recorded
character set at all seven sizes, rejecting missing/placeholder glyphs.
`python3 firmware/mini-gauge/tools/generate_ui_fonts.py --check` also compares
the recorded set against all Chinese firmware string literals, catching newly
added labels before they can render as missing glyphs.
