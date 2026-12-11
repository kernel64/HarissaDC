# NAOMI ROM sets

`naomi_sets.txt` lists the NAOMI ROM sets the emulator knows: each set's name, title, BIOS
set, parent, cartridge board, region size, key and ID, and its chips (name, CRC-32, size,
offset in the cartridge image). The facts come from MAME 0.289: its `-listxml` output and its
`naomi.cpp` driver (LGPL-2.1+, copyright holders Samuele Zannoli, R. Belmont, ElSemi, David
Haywood, Angelo Salese, Olivier Galibert, MetalliC; only facts are taken, no code) (region sizes, keys, IDs, reloads and copies, through
`tools/naomi_layout_from_mame.py` and `tools/naomi_layout.txt`). See CREDITS.md.

Made with:

    python tools/naomi_layout_from_mame.py naomi.cpp > tools/naomi_layout.txt
    python tools/build_naomi_table.py listxml.xml tools/naomi_layout.txt third_party/mame-naomi/naomi_sets.txt

`sega_315_5881_tables.h` holds the Sega 315-5881 protection chip's tables (S-boxes, key
scheduling, decompression trees) as recovered by Andreas Naive, Olivier Galibert and David
Haywood and published in MAME's `315-5881_crypt.cpp` (BSD-3-Clause, notice in the file); only the
values are taken, the decrypter is `src/hw/naomi_5881.cpp`.

`naomigd_des_tables.h` holds the DES tables (key swaps, combined S-box tables, key rotation and
compression masks) of the DIMM board's decryption as published in MAME's `naomigd.cpp` by Olivier
Galibert (BSD-3-Clause, notice in the file); only the values are taken, the cipher is
`src/hw/naomi_dimm.cpp`.

`awboard_tables.h` holds the Atomiswave ROM board's cipher tables (bit permutations, S-boxes,
XOR words, address bit order) as recovered by Olivier Galibert and Andreas Naive and published in
MAME's `awboard.cpp` (BSD-3-Clause, notice in the file); only the values are taken, the decrypter is
`src/hw/atomiswave.cpp`. Each game's 8-bit key is not taken from anywhere: the emulator finds it
from the cartridge's header (the key that decrypts its first bytes to "SYSTEM_X_APP").

The emulator carries the table itself (`src/hw/naomi_table_data.inc`, deflated) and writes it
out as `naomi\naomi.dat` in its data folder when that file is missing or differs. Rebuild it
whenever `naomi_sets.txt` changes:

    python tools/build_naomi_table.py third_party/mame-naomi/naomi_sets.txt src/hw/naomi_table_data.inc

The release zip still carries `naomi\naomi.dat` (same bytes), made with:

    python tools/build_naomi_table.py third_party/mame-naomi/naomi_sets.txt naomi.dat
