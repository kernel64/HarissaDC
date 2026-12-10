// HarissaDC - Dreamcast emulator for the Xbox 360
// Copyright (C) 2026 Mohamed Aymen
// SPDX-License-Identifier: GPL-2.0-only
#ifndef EMU_NAOMI_H
#define EMU_NAOMI_H

#include "../core/types.h"

#define NAOMI_SRAM_SIZE 0x8000u

void naomi_reset(void);
void naomi_vblank(void);
#define NAOMI_SET_NAME_MAX 32
void naomi_set_game(const char *setName);
const char *naomi_game(void);
u32 naomi_sram_read(u32 addr, int size);
void naomi_sram_export(u8 *out);
int naomi_sram_take_dirty(void);
void naomi_sram_write(u32 addr, u32 value, int size);
void naomi_cart_insert(u8 *image, u32 size, int board);
typedef int (*NaomiCartReader)(void *user, u32 offset, u8 *dst, u32 len);
int naomi_cart_insert_reader(NaomiCartReader reader, void *user, u32 size, int board);
int naomi_cart_present(void);
u32 naomi_cart_size(void);
u16 naomi_cart_word(u32 wordIndex);
void naomi_cart_set_key(u32 key);
void naomi_cart_set_id(u32 id);
typedef struct NaomiHeaderInfo
{
    u8 regions;
    u8 players;
    u8 vertical;
    char title[33];
} NaomiHeaderInfo;
int naomi_cart_header(NaomiHeaderInfo *out);
int naomi_cart_header_copy(u8 *out, u32 len);
void naomi_cart_eeprom_set(const u8 *contents);
void naomi_cart_eeprom_export(u8 *out);
void naomi_cart_eeprom_default(void);
int naomi_cart_eeprom_take_dirty(void);
u32 naomi_cart_dma(u32 dst, u32 len);
u32 naomi_board_read(u32 addr, int size);
void naomi_board_write(u32 addr, u32 value, int size);
u32 naomi_g2ext_read(u32 addr, int size);
void naomi_g2ext_write(u32 addr, u32 value, int size);
void naomi_main_eeprom_set(const u8 *contents);
void naomi_main_eeprom_export(u8 *out);
int naomi_main_eeprom_take_dirty(void);
u16 naomi_pdtra_read(void);
void naomi_pdtra_write(u16 value);

struct StateIO;
void naomi_state(StateIO *io);

#endif
