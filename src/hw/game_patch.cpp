// HarissaDC - Dreamcast emulator for the Xbox 360
// Copyright (C) 2026 Mohamed Aymen
// SPDX-License-Identifier: GPL-2.0-only
#include "game_patch.h"
#include "../core/log.h"
#include "../mem/mem.h"
#include "../sh4/sh4.h"
#include <string.h>

static const u32 s_garouCode[] = {
    0x2212D23B, 0x6002D03B, 0x21181201, 0xD23A8909, 0xE0206222, 0x8813002C, 0xE01B8906, 0x882C002C,
    0xD0368902, 0x0009402B, 0x6000D035, 0xC801201A, 0x7F088BF7, 0x000B4F26, 0xD0320009, 0xF208F39D,
    0xF02AF230, 0x6212D12A, 0x890C2228, 0xD0295311, 0xD02D6202, 0x320C330C, 0x89043322, 0xCB046030,
    0xAFF92300, 0x7F087301, 0x000B4F26, 0x60630009, 0x8B02C802, 0x432BD325, 0x4F220009, 0x6016D124,
    0x60162F06, 0x60162F06, 0x60162F06, 0xD0212F06, 0x21062106, 0xD0202106, 0xD31C2106, 0x0009430B,
    0x7110D11B, 0x210660F6, 0x210660F6, 0x210660F6, 0x210660F6, 0x000B4F26, 0x4F220009, 0x430BD317,
    0xD1170009, 0xD0176112, 0x600D6001, 0xD20A310C, 0x72706222, 0x53166222, 0x43184218, 0x8B033320,
    0x6010711E, 0x2100CB01, 0x000B4F26, 0x00090009, 0x8C00B148, 0x8C358EF4, 0x8C1B2228, 0x8C12CB72,
    0x8C1B6513, 0x8C32ECE4, 0x8C3394F8, 0x8C018F1C, 0x8C192180, 0x3F800000, 0x3F000000, 0x8C0FA3D0,
    0x8C1B2218, 0x8C1B2208, 0x00000020, 0x00000024, 0x00000028, 0x0000002C, 0x00000022, 0x00000026,
    0x0000002A, 0x0000002E,
};

static const GamePatchPart s_garouParts[] = {
    { 0x12CB2C, 0x12CFB0, 0x12CB30, 0xD22BE341, 0x3AC2A9C2 },
    { 0x12C5A0, 0x12C84C, 0x12C5B0, 0xE4011F31, 0xCA3A995E },
    { 0x117268, 0x117574, 0x117270, 0x210A6130, 0xFF45BDF3 },
    { 0xFA3C4, 0xFA440, 0xFA3D8, 0x60217252, 0x3AF5B988 },
    { 0x18F1C, 0x18FC0, 0x18F1C, 0x2FA6FFCB, 0x099E47DD },
};

static const GamePatchAddress s_garouAddresses[] = {
    { 0x8C358EF4, 0x12C844 }, { 0x8C1B2228, 0x12CBE4 }, { 0x8C1B6513, 0x12CBEC }, { 0x8C32ECE4, 0x12CBFC },
    { 0x8C3394F8, 0x12C834 }, { 0x8C192180, 0x018FBC }, { 0x8C1B2218, 0x0FA3C4 }, { 0x8C1B2208, 0x0FA438 },
    { 0x8C1B21F8, 0x117568 }, { 0x8C184788, 0x12C838 },
};

#define COUNT(a) (sizeof(a) / sizeof((a)[0]))
#define GAROU(product) \
    { product, "sprites shown every other frame are see-through instead", s_garouParts, COUNT(s_garouParts), \
      s_garouAddresses, COUNT(s_garouAddresses), 0xB000, s_garouCode, COUNT(s_garouCode), 2, 9, \
      { 0x12CB48, 0x12CB4C, 0x12CBE8, 0x12CF68, 0x12CFAC, 0x12C838, 0x12C840, 0x117278, 0x117570 }, \
      { 0x8B012118, 0x0009A011, 0x8C1B21F8, 0xF208F39D, 0x8C32ECE4, 0x8C184788, 0x8C018F1C, 0x8B044111, \
        0x8C0FA3D0 }, \
      { 0xD2272118, 0x0009422B, 0x8C00B000, 0x0009402B, 0x8C00B03A, 0x8C00B128, 0x8C00B06E, 0x8B040008, \
        0x8C00B0BA }, \
      { { 0x12CB2C, 0x12CF78 }, { 0x12C5A0, 0x12C832 }, { 0xB000, 0xB150 } } }

static const GamePatch s_patches[] = {
    GAROU("T44306N"),
    GAROU("T3108M"),
};

const GamePatch *game_patch_find(const char *product)
{
    u32 i;
    for (i = 0; i < sizeof(s_patches) / sizeof(s_patches[0]); i++)
        if (product && !strcmp(s_patches[i].product, product)) return &s_patches[i];
    return NULL;
}

#define SCAN_FROM  0x010000u
#define SCAN_TO    0x200000u
#define SCAN_BYTES 0x020000u
#define SCAN_PAUSE 60

static const GamePatch *s_patch;
static int s_on, s_in;

static GamePatch s_placed;
static u32 s_placedCode[GAME_PATCH_CODE];
static int s_isPlaced;
static u32 s_scanAt, s_scanPause;
static u32 s_found[GAME_PATCH_PARTS], s_foundCount[GAME_PATCH_PARTS];

static u32 ram32(u32 off) { return mem_read32(0x8C000000u + off); }
static int is_address(u32 word) { return word >> 24 == 0x8C; }

static void scan_restart(void)
{
    s_scanAt = SCAN_FROM;
    s_scanPause = 0;
    memset(s_foundCount, 0, sizeof(s_foundCount));
}

void game_patch_set(const GamePatch *p, int on)
{
    if (p != s_patch)
    {
        s_in = s_isPlaced = 0;
        scan_restart();
    }
    s_patch = p;
    s_on = on;
}

const GamePatch *game_patch_placed(void)
{
    return s_isPlaced ? &s_placed : NULL;
}

u32 game_patch_sum(const GamePatch *p, u32 part, u32 at)
{
    const GamePatchPart *r = &p->parts[part];
    u32 sum = 0x811C9DC5u, off, i;
    for (off = r->from; off < r->to; off += 4)
    {
        u32 w = ram32(at + off - r->from);
        if (is_address(w)) w = 0;
        for (i = 0; i < p->count; i++)
            if (p->at[i] == off) w = 0;
        sum = (sum ^ w) * 0x01000193u;
    }
    return sum;
}

static int part_is_at(const GamePatch *p, u32 part, u32 at)
{
    const GamePatchPart *r = &p->parts[part];
    return ram32(at + r->mark - r->from) == r->word && game_patch_sum(p, part, at) == r->sum;
}

static int place_offset(const GamePatch *p, u32 off, u32 *to)
{
    u32 i;
    if (off >= p->codeAt && off < p->codeAt + (p->codeCount + p->stateCount) * 4)
    {
        *to = off;
        return 1;
    }
    for (i = 0; i < p->partCount; i++)
        if (off >= p->parts[i].from && off < p->parts[i].to)
        {
            *to = off - p->parts[i].from + s_found[i];
            return 1;
        }
    return 0;
}

static int place_word(const GamePatch *p, u32 word, u32 *to)
{
    u32 i, h, off;
    *to = word;
    if (!is_address(word)) return 1;
    if (place_offset(p, word & 0x00FFFFFFu, &off))
    {
        *to = 0x8C000000u + off;
        return 1;
    }
    for (i = 0; i < p->addressCount; i++)
    {
        if (p->addresses[i].address != word) continue;
        if (!place_offset(p, p->addresses[i].at, &off)) return 0;
        *to = ram32(off);
        for (h = 0; h < p->count; h++)
            if (p->at[h] == p->addresses[i].at && *to == p->value[h])
            {
                u32 same = 1, k;
                for (k = 0; k < p->partCount; k++) same &= s_found[k] == p->parts[k].from;
                *to = same ? word : ram32(p->codeAt + (p->codeCount + p->stateCount + h) * 4);
            }
        return is_address(*to);
    }
    return 0;
}

static int place(const GamePatch *p)
{
    u32 i, k, to;
    if (p->codeCount > GAME_PATCH_CODE) return 0;
    s_placed = *p;
    s_placed.code = s_placedCode;
    for (i = 0; i < p->codeCount; i++)
        if (!place_word(p, p->code[i], &s_placedCode[i])) return 0;
    for (i = 0; i < p->count; i++)
        if (!place_offset(p, p->at[i], &s_placed.at[i]) || !place_word(p, p->orig[i], &s_placed.orig[i]) ||
            !place_word(p, p->value[i], &s_placed.value[i])) return 0;
    for (i = 0; i < 3; i++)
    {
        if (p->busy[i][0] == p->busy[i][1]) continue;
        if (!place_offset(p, p->busy[i][0], &to)) return 0;
        for (k = 0; k < 2; k++) s_placed.busy[i][k] = p->busy[i][k] - p->busy[i][0] + to;
    }
    return 1;
}

static int find_parts(const GamePatch *p)
{
    u32 i, off, end;
    for (i = 0; i < p->partCount && part_is_at(p, i, p->parts[i].from); i++) s_found[i] = p->parts[i].from;
    if (i == p->partCount) return 1;
    if (s_scanPause)
    {
        s_scanPause--;
        return 0;
    }
    if (s_scanAt == SCAN_FROM) memset(s_foundCount, 0, sizeof(s_foundCount));
    end = s_scanAt + SCAN_BYTES < SCAN_TO ? s_scanAt + SCAN_BYTES : SCAN_TO;
    for (off = s_scanAt; off < end; off += 4)
    {
        u32 w = ram32(off);
        for (i = 0; i < p->partCount; i++)
        {
            const GamePatchPart *r = &p->parts[i];
            if (w != r->word || off < SCAN_FROM + r->mark - r->from) continue;
            if (!part_is_at(p, i, off - (r->mark - r->from))) continue;
            s_found[i] = off - (r->mark - r->from);
            s_foundCount[i]++;
        }
    }
    s_scanAt = end;
    if (end < SCAN_TO) return 0;
    s_scanAt = SCAN_FROM;
    s_scanPause = SCAN_PAUSE;
    for (i = 0; i < p->partCount; i++)
        if (s_foundCount[i] != 1 || !part_is_at(p, i, s_found[i])) return 0;
    return 1;
}

static int holds(const GamePatch *p, const u32 *values)
{
    u32 i;
    for (i = 0; i < p->count; i++)
        if (ram32(p->at[i]) != values[i]) return 0;
    return 1;
}

static int inside(const GamePatch *p, u32 pc)
{
    u32 i, off = pc & (RAM_SIZE - 1);
    if ((pc & 0x1C000000u) != 0x0C000000u) return 0;
    for (i = 0; i < 3; i++)
        if (off >= p->busy[i][0] && off < p->busy[i][1]) return 1;
    return 0;
}

int game_patch_apply(void)
{
    const GamePatch *p = &s_placed;
    const u32 *to;
    u32 i;
    if (!s_patch) return 0;
    if (!s_isPlaced)
    {
        if (!find_parts(s_patch) || !place(s_patch)) return s_in = 0;
        s_isPlaced = 1;
        LOG_INFO("[patch] %s: the game's routine at %08X", p->product, 0x8C000000u + p->at[0]);
    }
    if (holds(p, s_on ? p->value : p->orig)) return s_in = s_on;
    if (!holds(p, s_on ? p->orig : p->value))
    {
        s_isPlaced = 0;
        scan_restart();
        return s_in = 0;
    }
    if (inside(p, g_sh4.pc) || inside(p, g_sh4.spc) || inside(p, g_sh4.pr)) return s_in;
    if (s_on)
    {
        u32 n = p->codeCount + p->stateCount;
        for (i = 0; i < n; i++) mem_write32(0x8C000000u + p->codeAt + i * 4, i < p->codeCount ? p->code[i] : 0);
        for (i = 0; i < p->count; i++) mem_write32(0x8C000000u + p->codeAt + (n + i) * 4, p->orig[i]);
    }
    to = s_on ? p->value : p->orig;
    for (i = 0; i < p->count; i++) mem_write32(0x8C000000u + p->at[i], to[i]);
    LOG_INFO("[patch] %s: %s: %s", p->product, p->what, s_on ? "on" : "off");
    return s_in = s_on;
}
