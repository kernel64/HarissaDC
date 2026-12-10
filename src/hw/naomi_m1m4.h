// HarissaDC - Dreamcast emulator for the Xbox 360
// Copyright (C) 2026 Mohamed Aymen
// SPDX-License-Identifier: GPL-2.0-only
#ifndef EMU_NAOMI_M1M4_H
#define EMU_NAOMI_M1M4_H

#include "../core/types.h"

typedef u8 (*NaomiByteSource)(u32 offset);

void m1_start(u32 key, u32 addr, NaomiByteSource source);
u8 m1_next(void);

void m4_set_key(u32 subkeys);
void m4_start(u32 addr, NaomiByteSource source);
u16 m4_word(void);
void m4_advance(void);
u16 m4_cfi_word(u32 off);

struct StateIO;
void m1m4_state(StateIO *io, NaomiByteSource source);

#endif
