// HarissaDC - Dreamcast emulator for the Xbox 360
// Copyright (C) 2026 Mohamed Aymen
// SPDX-License-Identifier: GPL-2.0-only
#include "mic.h"

#include <math.h>
#include <string.h>

#include "../core/sched.h"
#include "../core/state.h"

#define RING 8192u
static s16 s_ring[RING];
static u32 s_wr, s_rd;
static int s_primed;

static int s_sampling, s_rate8k, s_ulaw;
static u64 s_start;
static u64 s_given;
static u32 s_read, s_silent;

#define TAPS 24
#define PHASES 64
#define CHUNK 512u
static float s_fir[PHASES][TAPS];
static int s_firRate;
static float s_in[TAPS + CHUNK];
static u32 s_inCount;
static u64 s_pos;

static u32 game_rate(void) { return s_rate8k ? 8000u : 11025u; }

static void flush(void)
{
    s_wr = s_rd = 0;
    s_primed = 0;
    s_inCount = 0;
    s_pos = 0;
}

static void fir_make(u32 rate)
{
    const double pi = 3.14159265358979, cut = 0.45 * rate / MIC_HOST_RATE;
    int p, t;
    for (p = 0; p < PHASES; p++)
    {
        double sum = 0, c[TAPS];
        for (t = 0; t < TAPS; t++)
        {
            double x = t - (TAPS / 2 - 1) - (double)p / PHASES, w = 0.5 + 0.5 * cos(pi * x / (TAPS / 2));
            c[t] = (x == 0 ? 2 * cut : sin(2 * pi * cut * x) / (pi * x)) * w;
            sum += c[t];
        }
        for (t = 0; t < TAPS; t++) s_fir[p][t] = (float)(c[t] / sum);
    }
    s_firRate = (int)rate;
}

void mic_push(const s16 *pcm, u32 count)
{
    u32 rate = game_rate();
    u64 step = ((u64)MIC_HOST_RATE << 32) / rate;
    if (!s_sampling) return;
    if (s_firRate != (int)rate) fir_make(rate);
    while (count)
    {
        u32 n = count < CHUNK ? count : CHUNK, i, used;
        if (n > TAPS + CHUNK - s_inCount) n = TAPS + CHUNK - s_inCount;
        for (i = 0; i < n; i++) s_in[s_inCount + i] = (float)pcm[i];
        s_inCount += n;
        pcm += n;
        count -= n;
        while ((u32)(s_pos >> 32) + TAPS <= s_inCount)
        {
            const float *in = s_in + (u32)(s_pos >> 32), *c = s_fir[((u32)s_pos >> 26) & (PHASES - 1)];
            float v = 0;
            s32 o;
            for (i = 0; i < TAPS; i++) v += in[i] * c[i];
            o = (s32)v;
            if (o > 32767) o = 32767;
            if (o < -32768) o = -32768;
            if (s_wr - s_rd == RING) s_rd++;
            s_ring[s_wr++ & (RING - 1)] = (s16)o;
            s_pos += step;
        }
        used = (u32)(s_pos >> 32);
        if (used > s_inCount) used = s_inCount;
        memmove(s_in, s_in + used, (s_inCount - used) * sizeof(float));
        s_inCount -= used;
        s_pos -= (u64)used << 32;
    }
}

u32 mic_read(s16 *out)
{
    u32 rate = game_rate(), lag = rate / 40, n, waiting, i;
    u64 due;
    if (!s_sampling) return 0;
    due = (sched_now_exact() - s_start) * rate / SH4_CLOCK_HZ - s_given;
    if (due > 3 * MIC_READ_MAX)
    {
        s_given += due - MIC_READ_MAX;
        due = MIC_READ_MAX;
    }
    n = (u32)due < MIC_READ_MAX ? (u32)due : MIC_READ_MAX;
    n &= s_ulaw ? ~3u : ~1u;
    if (!n) return 0;
    s_given += n;
    s_read += n;
    waiting = s_wr - s_rd;
    if (!s_primed && waiting >= n + lag) s_primed = 1;
    if (s_primed && waiting > n + lag * 6)
    {
        s_rd = s_wr - n - lag;
        waiting = n + lag;
    }
    for (i = 0; i < n && s_primed; i++)
    {
        if (i == waiting)
        {
            s_primed = 0;
            break;
        }
        out[i] = s_ring[s_rd++ & (RING - 1)];
    }
    s_silent += n - i;
    for (; i < n; i++) out[i] = 0;
    return n;
}

void mic_start(int rate8k, int ulaw)
{
    s_rate8k = rate8k != 0;
    s_ulaw = ulaw != 0;
    s_sampling = 1;
    s_start = sched_now_exact();
    s_given = 0;
    s_read = s_silent = 0;
    flush();
}

void mic_stop(void) { s_sampling = 0; }
int mic_sampling(void) { return s_sampling; }
int mic_rate8k(void) { return s_rate8k; }
int mic_ulaw(void) { return s_ulaw; }

void mic_counts(u32 *read, u32 *silent)
{
    *read = s_read;
    *silent = s_silent;
}

void mic_reset(void)
{
    s_sampling = s_rate8k = s_ulaw = 0;
    s_start = s_given = 0;
    s_read = s_silent = 0;
    flush();
}

u8 mic_ulaw_of(s16 v)
{
    s32 x = v;
    u32 sign = 0, e = 7, mask = 0x4000;
    if (x < 0)
    {
        x = -x;
        sign = 0x80;
    }
    if (x > 32635) x = 32635;
    x += 132;
    while (e && !((u32)x & mask))
    {
        e--;
        mask >>= 1;
    }
    return (u8)~(sign | (e << 4) | (((u32)x >> (e + 3)) & 15));
}

void mic_state(StateIO *io, int present)
{
    u32 flags = (s_sampling ? 1u : 0) | (s_rate8k ? 2u : 0) | (s_ulaw ? 4u : 0);
    if (io->loading && !present)
    {
        mic_reset();
        return;
    }
    state_tag(io, "MIC ");
    STATE(io, flags);
    STATE(io, s_start);
    STATE(io, s_given);
    if (!io->loading) return;
    if (io->error) flags = 0;
    s_sampling = flags & 1;
    s_rate8k = (flags >> 1) & 1;
    s_ulaw = (flags >> 2) & 1;
    s_read = s_silent = 0;
    flush();
}
