// HarissaDC - Dreamcast emulator for the Xbox 360
// Copyright (C) 2026 Mohamed Aymen
// SPDX-License-Identifier: GPL-2.0-only
#ifndef EMU_ATOMISWAVE_H
#define EMU_ATOMISWAVE_H

#include "../core/types.h"

#define AW_BIOS_SIZE 0x20000u
#define AW_BIOS_SETTINGS 0x10000u
#define AW_SRAM_SIZE 0x20000u

u16 aw_decrypt(u16 word, u32 wordAddress, u8 key);
int aw_find_key(const u8 *first16);

void aw_reset(void);
void aw_cart_start(u8 key);
void aw_cart_title(char out[33]);
u32 aw_board_read(u32 addr, int size);
void aw_board_write(u32 addr, u32 value, int size);
u32 aw_cart_dma(u32 dst, u32 len);
u32 aw_io_read(u32 addr, int size);
void aw_io_write(u32 addr, u32 value, int size);
u32 aw_sram_read(u32 addr, int size);
void aw_sram_write(u32 addr, u32 value, int size);
void aw_bios_write(u32 addr, u32 value, int size);

void aw_set_coins(u32 mask);
void aw_set_devices(u8 kinds);
int aw_bios_take_dirty(void);
int aw_sram_take_dirty(void);

struct StateIO;
void aw_state(StateIO *io);

#endif
