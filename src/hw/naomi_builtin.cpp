// HarissaDC - Dreamcast emulator for the Xbox 360
// Copyright (C) 2026 Mohamed Aymen
// SPDX-License-Identifier: GPL-2.0-only
#include "naomi_builtin.h"

#include <stdlib.h>
#include <string.h>

#include "../third_party/zlib/zlib.h"

#include "naomi_table_data.inc"

static voidpf z_alloc(voidpf, uInt items, uInt size) { return malloc((size_t)items * size); }
static void z_free(voidpf, voidpf p) { free(p); }

u32 naomi_builtin_size(void)
{
    return NAOMI_BUILTIN_SIZE;
}

int naomi_builtin_unpack(u8 *out)
{
    z_stream z;
    int r;
    memset(&z, 0, sizeof(z));
    z.zalloc = z_alloc;
    z.zfree = z_free;
    if (inflateInit2(&z, -15) != Z_OK) return -1;
    z.next_in = (Bytef *)s_tableDeflated;
    z.avail_in = sizeof(s_tableDeflated);
    z.next_out = out;
    z.avail_out = NAOMI_BUILTIN_SIZE;
    r = inflate(&z, Z_FINISH);
    inflateEnd(&z);
    if (r != Z_STREAM_END || z.avail_out != 0) return -1;
    return (u32)crc32(0, out, NAOMI_BUILTIN_SIZE) == NAOMI_BUILTIN_CRC ? 0 : -1;
}
