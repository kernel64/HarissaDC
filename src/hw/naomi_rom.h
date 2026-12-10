// HarissaDC - Dreamcast emulator for the Xbox 360
// Copyright (C) 2026 Mohamed Aymen
// SPDX-License-Identifier: GPL-2.0-only
#ifndef EMU_NAOMI_ROM_H
#define EMU_NAOMI_ROM_H

#include "../core/types.h"

enum { NAOMI_BOARD_ROM = 0, NAOMI_BOARD_M2 = 1, NAOMI_BOARD_M1 = 2, NAOMI_BOARD_M4 = 3, NAOMI_BOARD_GDROM = 4, NAOMI_BOARD_AW = 5 };
#define NAOMI_SET_KEY 0x01
#define NAOMI_SET_NO_5881 0x02
#define NAOMI_SET_ID 0x04
#define NAOMI_SET_ROTATE(f) (((f) >> 4) & 3)
#define NAOMI_SET_NAOMI2 0x40
#define NAOMI_SET_ATOMISWAVE 0x80
enum { NAOMI_CHIP_PLAIN = 0, NAOMI_CHIP_WORDS = 1, NAOMI_CHIP_RELOAD = 2, NAOMI_CHIP_COPY = 3,
       NAOMI_CHIP_MAIN_EEPROM = 4, NAOMI_CHIP_CART_EEPROM = 5, NAOMI_CHIP_PIC = 6, NAOMI_CHIP_M4_KEY = 7 };

struct NaomiSet
{
    const char *name, *title, *bios, *disk;
    int parent;
    u32 regionSize, key, id;
    int board, flags;
    u32 firstChip, chipCount;
};

struct NaomiChip
{
    const char *name;
    u32 crc, size, offset, type, source;
};

int naomi_table_load(const u8 *data, u32 size);
void naomi_table_free(void);
int naomi_table_count(void);
int naomi_table_find(const char *name);
int naomi_table_set(int index, NaomiSet *out);
int naomi_table_chip(u32 index, NaomiChip *out);

struct NaomiDefaults
{
    int hasMainEeprom, hasCartEeprom, hasM4Key;
    u8 mainEeprom[128], cartEeprom[132];
    u32 m4Key;
};

u8 *naomi_rom_build(int index, const char *const *zips, int zipCount, NaomiDefaults *defaults, char *error, int errorSize);

typedef int (*NaomiProgress)(void *user, u64 done, u64 total);
struct NaomiImageOut
{
    int (*write)(void *user, u32 offset, const u8 *data, u32 size);
    int (*read)(void *user, u32 offset, u8 *data, u32 size);
    NaomiProgress progress;
    void *user;
};
int naomi_rom_build_to(int index, const char *const *zips, int zipCount, NaomiDefaults *defaults, const NaomiImageOut *out,
                       u32 *imageSize, char *error, int errorSize);
void naomi_rom_defaults(int index, const char *const *zips, int zipCount, NaomiDefaults *defaults);
int naomi_rom_install(int index, const char *const *zips, int zipCount, NaomiDefaults *defaults, const char *path,
                      NaomiProgress progress, void *user, u32 *imageSize, char *error, int errorSize);

#define NAOMI_PIC_SIZE 0x4000
int naomi_rom_pic(int index, const char *const *zips, int zipCount, u8 *pic);

#endif
