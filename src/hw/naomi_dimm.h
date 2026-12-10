// HarissaDC - Dreamcast emulator for the Xbox 360
// Copyright (C) 2026 Mohamed Aymen
// SPDX-License-Identifier: GPL-2.0-only
#ifndef EMU_NAOMI_DIMM_H
#define EMU_NAOMI_DIMM_H

#include "../core/types.h"

struct Disc;

void dimm_des_subkeys(u64 key, u32 *subkeys);
u64 dimm_des_decrypt(u64 block, const u32 *subkeys);
u64 dimm_des_encrypt(u64 block, const u32 *subkeys);

int dimm_pic_parse(const u8 *pic, u32 size, char *name, int nameSize, u64 *key, int *net);

typedef int (*DimmWrite)(void *user, u32 offset, const u8 *data, u32 size);
typedef int (*DimmProgress)(void *user, u64 done, u64 total);
int dimm_install(Disc *disc, const char *name, u64 key, int net, DimmWrite write, DimmProgress progress, void *user,
                 u32 *size, char *error, int errorSize);

void dimm_reset(void);
extern u32 g_dimm_image_size;
u32 dimm_memory_size(u32 imageSize);
int dimm_register_read(u32 addr, u32 *value);
int dimm_register_write(u32 addr, u32 value);
void dimm_tick(void);

struct StateIO;
void dimm_state(StateIO *io);

#endif
