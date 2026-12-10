// HarissaDC - Dreamcast emulator for the Xbox 360
// Copyright (C) 2026 Mohamed Aymen
// SPDX-License-Identifier: GPL-2.0-only
#include "hle_font.h"

#include <stdlib.h>
#include <string.h>

#include "../third_party/zlib/zlib.h"

#include "hle_font_data.inc"

static voidpf z_alloc(voidpf, uInt items, uInt size) { return malloc((size_t)items * size); }
static void z_free(voidpf, voidpf p) { free(p); }

u32 hle_font_size(void)
{
    return HLE_FONT_SIZE;
}

int hle_font_unpack(u8 *out)
{
    z_stream z;
    int r;
    memset(&z, 0, sizeof(z));
    z.zalloc = z_alloc;
    z.zfree = z_free;
    if (inflateInit2(&z, -15) != Z_OK) return -1;
    z.next_in = (Bytef *)s_fontDeflated;
    z.avail_in = sizeof(s_fontDeflated);
    z.next_out = out;
    z.avail_out = HLE_FONT_SIZE;
    r = inflate(&z, Z_FINISH);
    inflateEnd(&z);
    if (r != Z_STREAM_END || z.avail_out != 0) return -1;
    return (u32)crc32(0, out, HLE_FONT_SIZE) == HLE_FONT_CRC ? 0 : -1;
}
