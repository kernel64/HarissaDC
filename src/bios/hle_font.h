// HarissaDC - Dreamcast emulator for the Xbox 360
// Copyright (C) 2026 Mohamed Aymen
// SPDX-License-Identifier: GPL-2.0-only
#ifndef EMU_HLE_FONT_H
#define EMU_HLE_FONT_H

#include "../core/types.h"

#define HLE_FONT_ROM_OFFSET 0x00100020u

u32 hle_font_size(void);
int hle_font_unpack(u8 *out);

#endif
