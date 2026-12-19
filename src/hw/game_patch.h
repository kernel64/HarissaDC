// HarissaDC - Dreamcast emulator for the Xbox 360
// Copyright (C) 2026 Mohamed Aymen
// SPDX-License-Identifier: GPL-2.0-only
#ifndef EMU_GAME_PATCH_H
#define EMU_GAME_PATCH_H

#include "../core/types.h"

#define GAME_PATCH_WORDS 12
#define GAME_PATCH_PARTS 6
#define GAME_PATCH_CODE 96

struct GamePatchPart
{
    u32 from, to, mark, word, sum;
};

struct GamePatchAddress
{
    u32 address, at;
};

struct GamePatch
{
    const char *product;
    const char *what;
    const GamePatchPart *parts;
    u32 partCount;
    const GamePatchAddress *addresses;
    u32 addressCount;
    u32 codeAt;
    const u32 *code;
    u32 codeCount;
    u32 stateCount;
    u32 count;
    u32 at[GAME_PATCH_WORDS], orig[GAME_PATCH_WORDS], value[GAME_PATCH_WORDS];
    u32 busy[3][2];
};

const GamePatch *game_patch_find(const char *product);
void game_patch_set(const GamePatch *p, int on);
int game_patch_apply(void);
const GamePatch *game_patch_placed(void);
u32 game_patch_sum(const GamePatch *p, u32 part, u32 at);

#endif
