// HarissaDC - Dreamcast emulator for the Xbox 360
// Copyright (C) 2026 Mohamed Aymen
// SPDX-License-Identifier: GPL-2.0-only
#ifndef EMU_ARCHIVEZIP_H
#define EMU_ARCHIVEZIP_H

#include "archive7z.h"

int archivezip_list(const char *path, Archive7zEntry *out, int max, char *error, int errorSize);

int archivezip_extract(const char *path, const char *outDir, Archive7zProgress progress, void *user, char *error,
                       int errorSize);

int archivezip_read_file(const char *path, const char *name, u32 crc, u8 *buf, u32 size, char *error, int errorSize);

typedef int (*ArchiveZipData)(void *user, const u8 *data, u32 size);
int archivezip_read_stream(const char *path, const char *name, u32 crc, u32 size, ArchiveZipData fn, void *user, char *error,
                           int errorSize);

#endif
