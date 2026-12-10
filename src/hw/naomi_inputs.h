// HarissaDC - Dreamcast emulator for the Xbox 360
// Copyright (C) 2026 Mohamed Aymen
// SPDX-License-Identifier: GPL-2.0-only
#ifndef EMU_NAOMI_INPUTS_H
#define EMU_NAOMI_INPUTS_H

#include "../core/types.h"

enum
{
    NK_A, NK_B, NK_X, NK_Y, NK_RB, NK_LB, NK_RT, NK_LT,
    NK_UP, NK_DOWN, NK_LEFT, NK_RIGHT, NK_START,
    NK_COUNT
};

struct NaomiKey
{
    u8 key;
    u8 player;
    u16 bits;
    const char *label;
};

enum { NA_NONE, NA_LX, NA_LY, NA_RX, NA_RY, NA_RT, NA_LT };
#define NA_INVERT 0x80

#define NAOMI_IN_GUN 0x01
#define NAOMI_IN_4P 0x02
#define NAOMI_IN_NO_ANALOG 0x04

struct NaomiInputProfile
{
    const char *sets;
    u8 flags;
    u8 axes[8];
    const NaomiKey *keys;
    const u8 *eeprom;
};

const NaomiInputProfile *naomi_input_profile(const char *set, const char *parent);

int naomi_input_key(const NaomiInputProfile *p, int key, int *player, u16 *bits, const char **label);

int naomi_input_axes(const NaomiInputProfile *p, int lx, int ly, int rx, int ry, int rt, int lt, u16 *out, int max);

#endif
