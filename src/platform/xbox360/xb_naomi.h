// HarissaDC - Dreamcast emulator for the Xbox 360
// Copyright (C) 2026 Mohamed Aymen
// SPDX-License-Identifier: GPL-2.0-only
#ifndef XB_NAOMI_H
#define XB_NAOMI_H

#include "../../core/types.h"
#include "../../hw/naomi_rom.h"

int XbNaomiTable(void);
#define XB_NAOMI_DUMP 0x40000000
int XbNaomiSetOf(const char *path, NaomiSet *set);
int XbNaomiPrepare(int index, const char *zipPath, const char *biosDir, char *image, int imageSize, NaomiProgress progress,
                   void *user, NaomiDefaults *defaults, char *error, int errorSize);
int XbNaomiIsGdDisc(const char *path);
void XbNaomiDumpInfo(u32 *size, int *set);

#endif
