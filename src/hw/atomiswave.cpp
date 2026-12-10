// HarissaDC - Dreamcast emulator for the Xbox 360
// Copyright (C) 2026 Mohamed Aymen
// SPDX-License-Identifier: GPL-2.0-only
#include "atomiswave.h"
#include "naomi.h"
#include "../core/log.h"
#include "../core/sched.h"
#include "../core/state.h"
#include "../mem/mem.h"
#include "../../third_party/mame-naomi/awboard_tables.h"

#include <string.h>

static u16 bits_in_order(u16 in, const u8 *order)
{
    u16 out = 0;
    int i;
    for (i = 0; i < 16; i++) out |= (u16)(((in >> order[i]) & 1) << (15 - i));
    return out;
}

u16 aw_decrypt(u16 word, u32 wordAddress, u8 key)
{
    const u8 *perm = AW_PERMUTATION[key >> 6];
    const AwSboxes *sb = &AW_SBOXES[(key >> 4) & 3];
    u8 order[16];
    u16 x;
    int i;
    for (i = 0; i < 16; i++) order[i] = perm[15 - i];
    x = bits_in_order(word, order) ^ bits_in_order((u16)wordAddress, AW_ADDRESS_ORDER);
    x = (u16)((sb->s3[x >> 13] << 13) | (sb->s2[(x >> 9) & 15] << 9) | (sb->s1[(x >> 5) & 15] << 5) | sb->s0[x & 31]);
    return (u16)(x ^ (u16)AW_XOR[key & 15]);
}

int aw_find_key(const u8 *first16)
{
    static const char board[] = "SYSTEM_X_APP";
    int key, found = -1;
    for (key = 0; key < 256; key++)
    {
        int i;
        if (AW_XOR[key & 15] < 0) continue;
        for (i = 0; i < 6; i++)
        {
            u16 w = aw_decrypt((u16)(first16[i * 2] | (first16[i * 2 + 1] << 8)), (u32)i, (u8)key);
            if ((w & 0xFF) != (u8)board[i * 2] || (w >> 8) != (u8)board[i * 2 + 1]) break;
        }
        if (i < 6) continue;
        if (found >= 0) return -1;
        found = key;
    }
    return found;
}

enum { AW_EPR, AW_MPR_RECORD, AW_MPR_FILE };

typedef struct AwBoard
{
    u32 eprOffset, recordIndex, firstFileIndex, fileOffset, bank;
    u32 dmaOffset, dmaLimit;
} AwBoard;

static AwBoard s_board;
static u8 s_key;
static u32 s_mprOffset;

static u32 rom_size(void)
{
    return naomi_cart_size();
}

static u16 dec(u32 wordAddress)
{
    u32 words = rom_size() / 2;
    if (!words) return 0xFFFF;
    return aw_decrypt(naomi_cart_word(wordAddress % words), wordAddress, s_key);
}

static u32 min_u32(u32 a, u32 b) { return a < b ? a : b; }

static void board_point(int mode)
{
    AwBoard *b = &s_board;
    u32 size = rom_size();
    switch (mode)
    {
    case AW_EPR:
        b->dmaOffset = b->eprOffset * 2;
        b->dmaLimit = s_mprOffset;
        break;
    case AW_MPR_RECORD:
        b->dmaOffset = s_mprOffset + b->recordIndex * 0x40;
        b->dmaLimit = min_u32(0x8000000u, size);
        break;
    default:
    {
        u32 rec = (b->bank * 0x8000000u + s_mprOffset + b->firstFileIndex * 0x40 + 8) / 2;
        u32 file = dec(rec) | ((u32)dec(rec + 1) << 16);
        b->dmaOffset = (s_mprOffset + file + b->fileOffset * 2) & 0x7FFFFFFu;
        b->dmaLimit = min_u32(0x8000000u, size);
        break;
    }
    }
    if (b->dmaOffset >= s_mprOffset)
    {
        b->dmaOffset += b->bank * 0x8000000u;
        b->dmaLimit = min_u32(b->dmaLimit + b->bank * 0x8000000u, size);
    }
}

void aw_cart_start(u8 key)
{
    s_key = key;
    memset(&s_board, 0, sizeof(s_board));
    s_mprOffset = rom_size() >= 0x5C ? dec(0x58 / 2) | ((u32)dec(0x5A / 2) << 16) : 0;
    LOG_INFO("[aw] cartridge key %02X, files at %08X", key, s_mprOffset);
}

void aw_cart_title(char out[33])
{
    u32 i;
    for (i = 0; i < 32; i += 2)
    {
        u16 w = dec((0x30 + i) / 2);
        u8 c0 = (u8)w, c1 = (u8)(w >> 8);
        out[i] = (char)(c0 >= 0x20 && c0 < 0x7F ? c0 : ' ');
        out[i + 1] = (char)(c1 >= 0x20 && c1 < 0x7F ? c1 : ' ');
    }
    out[32] = 0;
    for (i = 32; i > 0 && out[i - 1] == ' '; i--) out[i - 1] = 0;
}

u32 aw_board_read(u32 addr, int size)
{
    (void)size;
    if ((addr & 0xFF) == 0x80)
    {
        u32 w = s_board.eprOffset & 0x3FFFFFFu;
        if (w >= s_mprOffset / 2) w += s_board.bank * 0x4000000u;
        return w * 2 < rom_size() ? naomi_cart_word(w) : 0;
    }
    return 0xFFFF;
}

void aw_board_write(u32 addr, u32 value, int size)
{
    AwBoard *b = &s_board;
    (void)size;
    switch (addr & 0xFF)
    {
    case 0x00: b->eprOffset = (b->eprOffset & 0xFFFF0000u) | (value & 0xFFFF); board_point(AW_EPR); return;
    case 0x04: b->eprOffset = (b->eprOffset & 0xFFFFu) | (value << 16); board_point(AW_EPR); return;
    case 0x0C: b->recordIndex = value; board_point(AW_MPR_RECORD); return;
    case 0x10: b->firstFileIndex = value; board_point(AW_MPR_FILE); return;
    case 0x14: b->fileOffset = (b->fileOffset & 0xFFFF0000u) | (value & 0xFFFF); board_point(AW_MPR_FILE); return;
    case 0x18: b->fileOffset = (b->fileOffset & 0xFFFFu) | (value << 16); board_point(AW_MPR_FILE); return;
    case 0x80:
        if (b->eprOffset == 0x7FFFFFu) b->bank = value & 3;
        return;
    }
}

u32 aw_cart_dma(u32 dst, u32 len)
{
    AwBoard *b = &s_board;
    u32 done = 0;
    if (!rom_size()) return 0;
    for (; done + 4 <= len; done += 4)
    {
        u32 v = 0;
        if (b->dmaOffset + 4 <= b->dmaLimit)
        {
            v = dec(b->dmaOffset / 2) | ((u32)dec(b->dmaOffset / 2 + 1) << 16);
            b->dmaOffset += 4;
        }
        mem_write32(dst + done, v);
    }
    return done;
}

#define AW_COIN_PULSE (SH4_CLOCK_HZ / 10)

static u8 s_ramTestSkipped, s_devices, s_output;
static u32 s_coins;
static u64 s_coinSince[4];

void aw_set_coins(u32 mask) { s_coins = mask & 15; }
void aw_set_devices(u8 kinds) { s_devices = kinds; }

u32 aw_io_read(u32 addr, int size)
{
    (void)size;
    switch (addr & 0x7FF)
    {
    case 0x280:
    {
        u32 in = 15;
        u64 now = sched_now_exact();
        int i;
        if (!s_ramTestSkipped)
        {
            s_ramTestSkipped = 1;
            return 0;
        }
        for (i = 0; i < 4; i++)
        {
            if (!(s_coins & (1u << i))) { s_coinSince[i] = 0; continue; }
            if (!s_coinSince[i]) s_coinSince[i] = now + 1;
            if (now + 1 - s_coinSince[i] < AW_COIN_PULSE) in &= ~(1u << i);
        }
        return in;
    }
    case 0x284: return s_devices;
    case 0x288: return 0;
    case 0x28C: return s_output;
    }
    return 0xFF;
}

void aw_io_write(u32 addr, u32 value, int size)
{
    (void)size;
    switch (addr & 0x7FF)
    {
    case 0x284: s_devices = (u8)(value & 0xF0); return;
    case 0x28C: s_output = (u8)value; return;
    }
}

static int s_sramDirty, s_biosDirty;

u32 aw_sram_read(u32 addr, int size)
{
    u32 off = addr & (AW_SRAM_SIZE - 1);
    if (size == 4) return buf_r32(g_flash, off & ~3u);
    if (size == 2) return buf_r16(g_flash, off & ~1u);
    return buf_r8(g_flash, off);
}

void aw_sram_write(u32 addr, u32 value, int size)
{
    u32 off = addr & (AW_SRAM_SIZE - 1);
    s_sramDirty = 1;
    if (size == 4) buf_w32(g_flash, off & ~3u, value);
    else if (size == 2) buf_w16(g_flash, off & ~1u, (u16)value);
    else buf_w8(g_flash, off, (u8)value);
}

int aw_sram_take_dirty(void) { int d = s_sramDirty; s_sramDirty = 0; return d; }
int aw_bios_take_dirty(void) { int d = s_biosDirty; s_biosDirty = 0; return d; }

enum { BF_READ, BF_UNLOCK1, BF_UNLOCK2, BF_PROGRAM, BF_ERASE, BF_ERASE_UNLOCK1, BF_ERASE_UNLOCK2 };
static u8 s_biosState;

static int is_first(u32 a) { return (a & 0xFFF) == 0x555 || (a & 0xFFF) == 0xAAA; }
static int is_second(u32 a) { return (a & 0xFFFF) == 0x2AA || (a & 0xFFFF) == 0x2AAA || (a & 0xFFF) == 0x555; }
static int protected_at(u32 off) { return off < AW_BIOS_SETTINGS || (off & 0x1E000u) == 0x1A000u; }

static void bios_fill(u32 start, u32 len)
{
    u32 i;
    for (i = 0; i < len; i++) buf_w8(g_bios, start + i, 0xFF);
    s_biosDirty = 1;
}

void aw_bios_write(u32 addr, u32 value, int size)
{
    u32 off = addr & (AW_BIOS_SIZE - 1);
    u8 v = (u8)value;
    if (size != 1) return;
    switch (s_biosState)
    {
    case BF_READ:
        if (v == 0xAA && is_first(off)) s_biosState = BF_UNLOCK1;
        return;
    case BF_UNLOCK1:
        s_biosState = v == 0x55 && is_second(off) ? BF_UNLOCK2 : BF_READ;
        return;
    case BF_UNLOCK2:
        s_biosState = v == 0xA0 ? BF_PROGRAM : v == 0x80 ? BF_ERASE : BF_READ;
        return;
    case BF_PROGRAM:
        if (!protected_at(off))
        {
            buf_w8(g_bios, off, (u8)(buf_r8(g_bios, off) & v));
            s_biosDirty = 1;
        }
        s_biosState = BF_READ;
        return;
    case BF_ERASE:
        s_biosState = v == 0xAA && is_first(off) ? BF_ERASE_UNLOCK1 : BF_READ;
        return;
    case BF_ERASE_UNLOCK1:
        s_biosState = v == 0x55 && is_second(off) ? BF_ERASE_UNLOCK2 : BF_READ;
        return;
    case BF_ERASE_UNLOCK2:
        if (v == 0x10)
        {
            u8 keep[0x2000];
            mem_export_bytes(keep, g_bios + 0x1A000, sizeof(keep));
            bios_fill(AW_BIOS_SETTINGS, AW_BIOS_SIZE - AW_BIOS_SETTINGS);
            mem_import_bytes(g_bios + 0x1A000, keep, sizeof(keep));
        }
        else if (v == 0x30 && !protected_at(off))
        {
            if (off < 0x18000u) bios_fill(0x10000u, 0x8000u);
            else if (off < 0x1A000u) bios_fill(0x18000u, 0x2000u);
            else bios_fill(0x1C000u, 0x4000u);
        }
        s_biosState = BF_READ;
        return;
    }
    s_biosState = BF_READ;
}

void aw_reset(void)
{
    memset(&s_board, 0, sizeof(s_board));
    s_ramTestSkipped = 0;
    s_devices = 0;
    s_output = 0;
    memset(s_coinSince, 0, sizeof(s_coinSince));
    s_biosState = BF_READ;
}

void aw_state(StateIO *io)
{
    state_tag(io, "AWAV");
    STATE(io, s_board);
    STATE(io, s_ramTestSkipped);
    STATE(io, s_devices);
    STATE(io, s_output);
    STATE(io, s_coinSince);
    STATE(io, s_biosState);
}
