// HarissaDC - Dreamcast emulator for the Xbox 360
// Copyright (C) 2026 Mohamed Aymen
// SPDX-License-Identifier: GPL-2.0-only
#ifndef EMU_NAOMI_DUMP_H
#define EMU_NAOMI_DUMP_H

#include "../core/types.h"
#include "../disc/archive7z.h"
#include "naomi.h"

#define NAOMI_LST_PARTS 32

struct NaomiLstPart
{
    char file[ARCHIVE7Z_NAME_MAX];
    u32 offset, size;
};

int naomi_lst_parse(const char *text, u32 len, char *title, int titleSize, NaomiLstPart *parts, int max);

int naomi_dump_entry(const Archive7zEntry *e, int n);

int naomi_dump_named_as_set(const Archive7zEntry *e, int n, int setIndex);

int naomi_dump_identify(NaomiCartReader reader, void *user, u32 size, int *matched, int *total);

#endif
