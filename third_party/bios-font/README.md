# Fonts of the built-in BIOS's system font

Games draw text with the font in the BIOS ROM (memory card messages, names, some menus). Sega's
font is not included: `tools/build_bios_font.py` builds a table with the same layout from the
bitmap fonts below, into `src/bios/hle_font_data.inc` (deflated; unpacked into the ROM when the
built-in BIOS is used, `src/bios/hle_font.cpp`).

| File | Font | Used for | Notice |
|---|---|---|---|
| `12x24.bdf` | Sony Fixed 12x24, ISO 8859-1 | ASCII, Latin-1 | Copyright 1989 by Sony Corp., `COPYING.sony` |
| `12x24rk.bdf` | Sony Fixed 12x24, JIS X 0201 | yen, overline, half-width katakana | Copyright 1989 by Sony Corp., `COPYING.sony` |
| `8x16.bdf` | Sony Fixed 8x16, ISO 8859-1 | letters inside the drawn symbols | Copyright 1989 by Sony Corp., `COPYING.sony` |
| `jiskan24.bdf` | JIS Fixed 24x24, JIS X 0208-1983 | kana, kanji, symbols, Greek, Cyrillic | "from JIS X 9052-1983, by permission to use", `COPYING.jis` |

The files are unmodified copies from X.Org's `font-sony-misc` 1.0.4 and `font-jis-misc` 1.0.4
(https://www.x.org/releases/individual/font/). `COPYING.jis` is that package's notice (its
wording names the 16-dot standard; the 24-dot font's own notice is in the file's header).

Made by the tool itself, not taken from a font:

- 31 half-width katakana JIS X 0201 does not have (wi, we, small wa, ka and ke, vu and the voiced
  ones): the 24x24 characters with their width halved.
- The 22 Dreamcast symbols at the end of the 24x24 characters (copyright, registered, trademark,
  8 arrows, the pad's buttons, the memory card).

Not provided: the 129 memory card icons of 32x32 that follow in Sega's ROM (left empty), and the
two characters JIS X 0208 gained in 1990 (0x7425, 0x7426).

Rebuild with:

    python tools/build_bios_font.py
