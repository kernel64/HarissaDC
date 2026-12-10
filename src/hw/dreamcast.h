// HarissaDC - Dreamcast emulator for the Xbox 360
// Copyright (C) 2026 Mohamed Aymen
// SPDX-License-Identifier: GPL-2.0-only
#ifndef EMU_DREAMCAST_H
#define EMU_DREAMCAST_H

#include "../core/types.h"

int dc_init(void);
void dc_shutdown(void);
int dc_set_machine(int machine);

int dc_load_bios(const char *bootPath, const char *flashPath, char *error, int errorSize);
enum { NAOMI_REGION_JAPAN = 0, NAOMI_REGION_USA = 1, NAOMI_REGION_EXPORT = 2 };
int dc_load_naomi_bios(const char *path, int region, const char *sramPath, char *error, int errorSize);
#define DC_AW_NV_SIZE 0x30000u
int dc_load_aw_bios(const char *path, const char *nvPath, char *error, int errorSize);
void dc_aw_nv_export(u8 *out);
int dc_naomi_region_for(int region, int regions);
void dc_set_bios(const u8 *boot, u32 bootSize, const u8 *flash, u32 flashSize);

void dc_use_hle_arcade_bios(int region, const char *nvPath);
void dc_use_hle_bios(int region, int language);
void dc_set_slice(int cycles);
void dc_set_cpu_percent(int percent);
int dc_cpu_percent(void);

int dc_insert_disc(const char *path);

void dc_reset(void);
void dc_request_reset(void);

u32 dc_state_size(void);
int dc_state_save(u8 *buf, u32 size);
u32 dc_state_bytes(const u8 *buf, u32 size);
int dc_state_load(const u8 *buf, u32 size);
int dc_run_frame(void);
extern int (*g_dc_slice_break)(void);

#endif
