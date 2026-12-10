// HarissaDC - Dreamcast emulator for the Xbox 360
// Copyright (C) 2026 Mohamed Aymen
// SPDX-License-Identifier: GPL-2.0-only
#include "naomi_m1m4.h"

#include <stdlib.h>
#include <string.h>

#include "../core/state.h"

#define M1_DICT 111
#define M1_END_CODE 111

struct M1Stream
{
    u64 bits;
    u32 count;
    u32 addr;
    u32 key;
    u32 made;
    u8 dict[M1_DICT];
    u8 last[2];
    u8 ended, pad;
};
static M1Stream s_m1;
static NaomiByteSource s_m1Source;

static u32 m1_word(void)
{
    u32 a = s_m1Source(s_m1.addr), b = s_m1Source(s_m1.addr + 1);
    u32 c = s_m1Source(s_m1.addr + 2), d = s_m1Source(s_m1.addr + 3);
    s_m1.addr += 4;
    return s_m1.key ^ (((b ^ d) << 24) | ((a ^ c) << 16) | (b << 8) | a);
}

static u32 m1_peek(u32 n)
{
    if (n > s_m1.count)
    {
        s_m1.bits = (s_m1.bits << 32) | m1_word();
        s_m1.count += 32;
    }
    return (u32)(s_m1.bits >> (s_m1.count - n)) & ((1u << n) - 1);
}

static u32 m1_take(u32 n)
{
    u32 v = m1_peek(n);
    s_m1.count -= n;
    return v;
}

void m1_start(u32 key, u32 addr, NaomiByteSource source)
{
    int i;
    memset(&s_m1, 0, sizeof(s_m1));
    s_m1Source = source;
    s_m1.addr = addr;
    s_m1.key = (key >> 24) | ((key >> 8) & 0xFF00u) | ((key << 8) & 0xFF0000u) | (key << 24);
    for (i = 0; i < M1_DICT; i++) s_m1.dict[i] = (u8)m1_take(8);
}

u8 m1_next(void)
{
    u32 code, v;
    if (s_m1.ended) return 0;
    switch (m1_peek(3))
    {
    case 0:
    case 1:
        s_m1.count -= 2;
        code = m1_take(2);
        v = code ? s_m1.dict[code] : m1_take(8);
        break;
    case 2:
        s_m1.count -= 3;
        v = s_m1.dict[4 + m1_take(2)];
        break;
    case 3:
        s_m1.count -= 3;
        v = s_m1.dict[8 + m1_take(3)];
        break;
    case 4:
    case 5:
        s_m1.count -= 2;
        v = s_m1.dict[16 + m1_take(5)];
        break;
    default:
        s_m1.count -= 2;
        code = 48 + m1_take(6);
        if (code == M1_END_CODE)
        {
            s_m1.ended = 1;
            return 0;
        }
        v = s_m1.dict[code];
        break;
    }
    if ((s_m1.dict[0] & 0x40) && s_m1.made >= 2) v = (u8)(s_m1.last[0] - v);
    s_m1.last[0] = s_m1.last[1];
    s_m1.last[1] = (u8)v;
    s_m1.made++;
    return (u8)v;
}

static const u8 kM4Boxes[4][16] = {
    {9, 8, 2, 11, 1, 14, 5, 15, 12, 6, 0, 3, 7, 13, 10, 4},
    {2, 10, 0, 15, 14, 1, 11, 3, 7, 12, 13, 8, 4, 9, 5, 6},
    {4, 11, 3, 8, 7, 2, 15, 13, 1, 5, 14, 9, 6, 12, 0, 10},
    {1, 13, 8, 2, 0, 5, 6, 14, 4, 11, 15, 10, 12, 3, 7, 9},
};

static const u8 kCfi[81] = {
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x51, 0x52, 0x59, 0x02, 0x00, 0x40, 0x00, 0x00, 0x00, 0x00, 0x00, 0x27, 0x36, 0x00, 0x00, 0x07,
    0x07, 0x0A, 0x00, 0x01, 0x05, 0x04, 0x00, 0x1A, 0x02, 0x00, 0x05, 0x00, 0x01, 0xFF, 0x01, 0x00,
    0x02, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x50, 0x52, 0x49, 0x31, 0x33, 0x10, 0x02, 0x01, 0x00, 0x08, 0x00, 0x00, 0x02, 0xB5, 0xC5, 0x04,
    0x01,
};

static u16 m4_round_plain(u32 in)
{
    u32 out = 0, chain = (in >> 12) & 15;
    int n, i;
    for (n = 0; n < 4; n++)
    {
        chain ^= kM4Boxes[n][(in >> (4 * n)) & 15];
        for (i = 0; i < 4; i++)
            if (chain & (1u << i)) out |= 1u << (4 * ((n - i) & 3) + i);
    }
    return (u16)out;
}

struct M4Stream
{
    u32 addr;
    u32 counter;
    u16 iv, nextIv;
    u16 word;
    u16 have;
    u32 subkeys;
};
static M4Stream s_m4;
static NaomiByteSource s_m4Source;
static u16 *s_m4Round;

static inline u16 m4_round(u32 v, u32 key) { return (u16)(s_m4Round[(v ^ key) & 0xFFFF] ^ key); }

void m4_set_key(u32 subkeys)
{
    u32 i;
    if (!s_m4Round)
    {
        s_m4Round = (u16 *)malloc(0x10000 * sizeof(u16));
        if (s_m4Round)
            for (i = 0; i < 0x10000; i++) s_m4Round[i] = m4_round_plain(i);
    }
    s_m4.subkeys = subkeys;
}

void m4_start(u32 addr, NaomiByteSource source)
{
    u32 key = s_m4.subkeys;
    memset(&s_m4, 0, sizeof(s_m4));
    s_m4.subkeys = key;
    s_m4.addr = addr;
    s_m4Source = source;
}

u16 m4_word(void)
{
    if (!s_m4.have)
    {
        u32 in;
        if (!s_m4Round || !s_m4Source) return 0;
        in = s_m4Source(s_m4.addr) | ((u32)s_m4Source(s_m4.addr + 1) << 8);
        s_m4.nextIv = m4_round(in ^ s_m4.iv, s_m4.subkeys >> 16);
        s_m4.word = (u16)(s_m4.iv ^ m4_round(s_m4.nextIv, s_m4.subkeys & 0xFFFF));
        s_m4.have = 1;
    }
    return s_m4.word;
}

void m4_advance(void)
{
    m4_word();
    s_m4.iv = s_m4.nextIv;
    s_m4.addr += 2;
    s_m4.have = 0;
    if (++s_m4.counter == 16)
    {
        s_m4.counter = 0;
        s_m4.iv = 0;
    }
}

u16 m4_cfi_word(u32 off)
{
    u32 lo = (off & 1) ? 0 : (off / 2 < sizeof(kCfi) ? kCfi[off / 2] : 0);
    u32 hi = (off & 1) ? ((off + 1) / 2 < sizeof(kCfi) ? kCfi[(off + 1) / 2] : 0) : 0;
    return (u16)(lo | (hi << 8));
}

void m1m4_state(StateIO *io, NaomiByteSource source)
{
    state_tag(io, "M1M4");
    STATE(io, s_m1);
    STATE(io, s_m4);
    s_m1Source = source;
    s_m4Source = source;
}
