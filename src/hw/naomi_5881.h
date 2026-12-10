// HarissaDC - Dreamcast emulator for the Xbox 360
// Copyright (C) 2026 Mohamed Aymen
// SPDX-License-Identifier: GPL-2.0-only
#ifndef EMU_NAOMI_5881_H
#define EMU_NAOMI_5881_H

#include "../core/types.h"

typedef u16 (*Crypt5881Source)(u32 addr);

void crypt5881_reset(u32 gameKey, Crypt5881Source source);
void crypt5881_set_addr_low(u16 value);
void crypt5881_set_addr_high(u16 value);
void crypt5881_set_subkey(u16 value);
u16 crypt5881_read(void);
u16 crypt5881_block(u32 gameKey, u16 sequenceKey, u16 counter, u16 data);

struct StateIO;
void crypt5881_state(StateIO *io);

#endif
