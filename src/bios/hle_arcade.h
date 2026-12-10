// HarissaDC - Dreamcast emulator for the Xbox 360
// Copyright (C) 2026 Mohamed Aymen
// SPDX-License-Identifier: GPL-2.0-only
#ifndef EMU_HLE_ARCADE_H
#define EMU_HLE_ARCADE_H

#include "../core/types.h"

void hle_arcade_install(int region);
void hle_arcade_uninstall(void);
int hle_arcade_installed(void);
void hle_arcade_after_load(void);
void hle_arcade_reset(void);

#endif
