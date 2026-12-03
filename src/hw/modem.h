// HarissaDC - Dreamcast emulator for the Xbox 360
// Copyright (C) 2026 Mohamed Aymen
// SPDX-License-Identifier: GPL-2.0-only
#ifndef EMU_MODEM_H
#define EMU_MODEM_H

#include "../core/types.h"

struct StateIO;

void modem_init(void);
void modem_reset(void);
void modem_set_present(int on);
void modem_set_japan(int japan);
u32 modem_read(u32 addr, int size);
void modem_write(u32 addr, u32 value, int size);
void modem_state(StateIO *io);

#endif
