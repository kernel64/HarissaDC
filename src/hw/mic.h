// HarissaDC - Dreamcast emulator for the Xbox 360
// Copyright (C) 2026 Mohamed Aymen
// SPDX-License-Identifier: GPL-2.0-only
#ifndef EMU_MIC_H
#define EMU_MIC_H

#include "../core/types.h"

struct StateIO;

#define MIC_HOST_RATE 16000u
#define MIC_READ_MAX 240u

void mic_reset(void);
void mic_start(int rate8k, int ulaw);
void mic_stop(void);
int mic_sampling(void);
int mic_rate8k(void);
int mic_ulaw(void);
u32 mic_read(s16 *out);
void mic_push(const s16 *pcm, u32 count);
u8 mic_ulaw_of(s16 v);
void mic_counts(u32 *read, u32 *silent);
void mic_state(StateIO *io, int present);

#endif
