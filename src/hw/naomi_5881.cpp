// HarissaDC - Dreamcast emulator for the Xbox 360
// Copyright (C) 2026 Mohamed Aymen
// SPDX-License-Identifier: GPL-2.0-only
#include "naomi_5881.h"

#include <string.h>

#include "../core/state.h"
#include "../../third_party/mame-naomi/sega_315_5881_tables.h"

#define LINE_MAX 512
#define HEADER_COMPRESSED 0x20000u

static u8 s_boxIn[2][4][4][256];
static u8 s_boxOut[2][4][4][64];
static int s_tablesReady;

static void build_tables(void)
{
    int f, r, b, v, k;
    for (f = 0; f < 2; f++)
        for (r = 0; r < 4; r++)
            for (b = 0; b < 4; b++)
            {
                const unsigned char *box = f ? k5881_fn2_sboxes[r][b] : k5881_fn1_sboxes[r][b];
                for (v = 0; v < 256; v++)
                {
                    u8 in = 0;
                    for (k = 0; k < 6; k++)
                        if (box[64 + k] < 8 && ((v >> box[64 + k]) & 1)) in |= (u8)(1 << k);
                    s_boxIn[f][r][b][v] = in;
                }
                for (v = 0; v < 64; v++)
                {
                    u8 bits = (u8)box[v], out = 0;
                    for (k = 0; k < 2; k++)
                        if ((bits >> k) & 1) out |= (u8)(1 << box[70 + k]);
                    s_boxOut[f][r][b][v] = out;
                }
            }
    s_tablesReady = 1;
}

static inline u32 round_fn(int f, int r, u32 in, u32 subkey)
{
    u32 out = 0;
    int b;
    for (b = 0; b < 4; b++, subkey >>= 6)
        out |= s_boxOut[f][r][b][(s_boxIn[f][r][b][in] ^ subkey) & 63];
    return out;
}

static u32 permute16(u32 v, const u8 *order)
{
    u32 out = 0;
    int i;
    for (i = 0; i < 16; i++) out |= ((v >> order[i]) & 1u) << (15 - i);
    return out;
}

static const u8 kCounterOrder[16] = {5, 12, 14, 13, 9, 3, 6, 4, 8, 1, 15, 11, 0, 7, 10, 2};
static const u8 kDataOrder[16] = {14, 3, 8, 12, 13, 7, 15, 4, 6, 2, 9, 5, 11, 0, 1, 10};
static const u8 kResultOrder[16] = {15, 7, 6, 14, 13, 12, 5, 4, 3, 2, 11, 10, 9, 1, 0, 8};

static inline void flip(u32 *subkeys, int n) { subkeys[n / 24] ^= 1u << (n % 24); }

static u32 s_cacheGame = 0, s_cacheSeq = 0;
static int s_cacheValid;
static u32 s_sub1[4], s_sub2[4];

static void schedule(u32 gameKey, u32 seqKey)
{
    int j;
    if (s_cacheValid && s_cacheGame == gameKey && s_cacheSeq == seqKey) return;
    memset(s_sub1, 0, sizeof(s_sub1));
    memset(s_sub2, 0, sizeof(s_sub2));
    for (j = 0; j < 38; j++)
        if ((gameKey >> k5881_fn1_game_key_scheduling[j][0]) & 1) flip(s_sub1, k5881_fn1_game_key_scheduling[j][1]);
    for (j = 0; j < 32; j++)
        if ((gameKey >> k5881_fn2_game_key_scheduling[j][0]) & 1) flip(s_sub2, k5881_fn2_game_key_scheduling[j][1]);
    for (j = 0; j < 20; j++)
        if ((seqKey >> k5881_fn1_sequence_key_scheduling[j][0]) & 1) flip(s_sub1, k5881_fn1_sequence_key_scheduling[j][1]);
    for (j = 0; j < 16; j++)
        if ((seqKey >> j) & 1) flip(s_sub2, k5881_fn2_sequence_key_scheduling[j]);
    s_cacheGame = gameKey;
    s_cacheSeq = seqKey;
    s_cacheValid = 1;
}

static u32 network(int f, u32 v, const u32 *subkeys)
{
    u32 hi = v >> 8, lo = v & 0xFF;
    lo ^= round_fn(f, 0, hi, subkeys[0]);
    hi ^= round_fn(f, 1, lo, subkeys[1]);
    lo ^= round_fn(f, 2, hi, subkeys[2]);
    hi ^= round_fn(f, 3, lo, subkeys[3]);
    return (hi << 8) | lo;
}

u16 crypt5881_block(u32 gameKey, u16 sequenceKey, u16 counter, u16 data)
{
    u32 sub2[4], middle;
    int j;
    if (!s_tablesReady) build_tables();
    schedule(gameKey, sequenceKey);
    middle = network(0, permute16(counter, kCounterOrder), s_sub1);
    memcpy(sub2, s_sub2, sizeof(sub2));
    for (j = 0; j < 16; j++)
        if ((middle >> j) & 1) flip(sub2, k5881_fn2_middle_result_scheduling[j]);
    return (u16)permute16(network(1, permute16(data, kDataOrder), sub2), kResultOrder);
}

struct Stream5881
{
    u32 gameKey;
    u32 addr;
    u32 header;
    u32 blockPos;
    u32 blockLines, blockSize;
    u32 lineSize, linePos;
    u16 subkey, history;
    u16 bitWord;
    u8 bitsLeft;
    u8 ready, linesDone, cur;
    u8 line[2][LINE_MAX + 2];
};
static Stream5881 s_st;
static Crypt5881Source s_source;

void crypt5881_reset(u32 gameKey, Crypt5881Source source)
{
    memset(&s_st, 0, sizeof(s_st));
    s_st.gameKey = gameKey;
    s_st.bitsLeft = 15;
    s_source = source;
}

void crypt5881_set_addr_low(u16 value)
{
    s_st.addr = (s_st.addr & 0xFFFF0000u) | value;
    s_st.ready = 0;
}

void crypt5881_set_addr_high(u16 value)
{
    s_st.addr = (s_st.addr & 0xFFFFu) | ((u32)value << 16);
    s_st.ready = 0;
    s_st.bitsLeft = 0;
}

void crypt5881_set_subkey(u16 value)
{
    s_st.subkey = value;
    s_st.ready = 0;
}

static u16 next_word(void)
{
    u16 in = s_source ? s_source(s_st.addr) : 0xFFFF;
    u16 out = crypt5881_block(s_st.gameKey, s_st.subkey, (u16)s_st.addr, in);
    u16 plain = (u16)((out & 3) | (s_st.history & 0xFFFC));
    s_st.history = out;
    s_st.addr++;
    return plain;
}

static void stream_start(void)
{
    u32 lineLen;
    s_st.blockPos = 0;
    s_st.linesDone = 0;
    if (s_st.bitsLeft >= 2)
        s_st.header = (u32)(s_st.bitWord & 3) << 16;
    else
    {
        s_st.history = 0;
        s_st.header = (u32)next_word() << 16;
    }
    s_st.header |= next_word();
    s_st.blockLines = (s_st.header & 0xFF) + 1;
    lineLen = ((s_st.header >> 8) & 0x1FF) + 1;
    s_st.blockSize = s_st.blockLines * lineLen;
    if (s_st.header & HEADER_COMPRESSED)
    {
        s_st.lineSize = lineLen;
        s_st.linePos = lineLen;
        s_st.bitsLeft = 0;
    }
    s_st.ready = 1;
}

static u32 next_bit(void)
{
    if (!s_st.bitsLeft)
    {
        s_st.bitWord = next_word();
        s_st.bitsLeft = 16;
    }
    s_st.bitsLeft--;
    return (s_st.bitWord >> s_st.bitsLeft) & 1;
}

static void line_make(void)
{
    u8 *prev = s_st.line[s_st.cur];
    u8 *line = s_st.line[s_st.cur ^ 1];
    u32 size = s_st.lineSize, i = 0;
    s_st.cur ^= 1;
    s_st.linePos = 0;
    while (i < size)
    {
        u32 tree = i == 0 ? 0 : i + 7 < size ? 1 : (i & 7) + 1;
        u32 node = 0, count, k;
        while (!(node & 0x80)) node = k5881_trees[tree][next_bit()][node];
        if (node == 0xFF) break;
        count = (node & 7) + 1;
        if (node & 0x40)
        {
            static const int kShift[4] = {0, 1, 0, -1};
            int shift = kShift[(node >> 3) & 3];
            for (k = 0; k < count && i < size; k++, i++)
                line[i ^ 1] = prev[((i + size + shift) % size) ^ 1];
        }
        else
        {
            u32 byte = 0;
            for (k = 0; k < 8; k++) byte = (byte << 1) | next_bit();
            for (k = 0; k < count && i < size; k++, i++) line[i ^ 1] = (u8)byte;
        }
    }
    s_st.blockPos++;
    if (s_st.blockPos == s_st.blockLines) s_st.linesDone = 1;
}

u16 crypt5881_read(void)
{
    u16 v;
    if (!s_st.ready) stream_start();
    if (s_st.header & HEADER_COMPRESSED)
    {
        const u8 *p;
        if (s_st.linePos >= s_st.lineSize)
        {
            if (s_st.linesDone) stream_start();
            line_make();
        }
        p = s_st.line[s_st.cur] + s_st.linePos;
        s_st.linePos += 2;
        return (u16)(p[0] | (p[1] << 8));
    }
    v = next_word();
    s_st.blockPos += 2;
    if (s_st.blockPos == s_st.blockSize) stream_start();
    return v;
}

void crypt5881_state(StateIO *io)
{
    state_tag(io, "5881");
    STATE(io, s_st);
}
