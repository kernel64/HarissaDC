// HarissaDC - Dreamcast emulator for the Xbox 360
// Copyright (C) 2026 Mohamed Aymen
// SPDX-License-Identifier: GPL-2.0-only
#include "naomi_dump.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "naomi_rom.h"
#include "../third_party/zlib/zlib.h"

static int has_ext(const char *name, const char *ext)
{
    size_t n = strlen(name), e = strlen(ext);
    return n > e && !_stricmp(name + n - e, ext);
}

static const char *skip_space(const char *p, const char *end)
{
    while (p < end && (*p == ' ' || *p == '\t')) p++;
    return p;
}

static int read_number(const char **pp, const char *end, u32 *out)
{
    const char *p = skip_space(*pp, end);
    u32 v = 0;
    int digits = 0, base = 10;
    if (p + 1 < end && p[0] == '0' && (p[1] == 'x' || p[1] == 'X'))
    {
        base = 16;
        p += 2;
    }
    for (; p < end; p++, digits++)
    {
        int c = tolower((unsigned char)*p), d;
        if (c >= '0' && c <= '9') d = c - '0';
        else if (base == 16 && c >= 'a' && c <= 'f') d = c - 'a' + 10;
        else break;
        v = v * base + d;
    }
    *pp = p;
    *out = v;
    return digits > 0;
}

int naomi_lst_parse(const char *text, u32 len, char *title, int titleSize, NaomiLstPart *parts, int max)
{
    const char *p = text, *end = text + len;
    int line = 0, n = 0;
    if (title && titleSize > 0) title[0] = 0;
    while (p < end)
    {
        const char *eol = p, *q;
        while (eol < end && *eol != '\n' && *eol != '\r') eol++;
        if (line++ == 0)
        {
            q = p;
            if (eol - q >= 3 && (u8)q[0] == 0xEF && (u8)q[1] == 0xBB && (u8)q[2] == 0xBF) q += 3;
            if (title && titleSize > 0)
            {
                int k = (int)(eol - q) < titleSize - 1 ? (int)(eol - q) : titleSize - 1;
                memcpy(title, q, k);
                title[k] = 0;
                while (k > 0 && (title[k - 1] == ' ' || title[k - 1] == '\t')) title[--k] = 0;
            }
        }
        else
        {
            q = skip_space(p, eol);
            if (q < eol && *q == '"' && n < max)
            {
                const char *name = ++q;
                while (q < eol && *q != '"') q++;
                if (q < eol)
                {
                    NaomiLstPart *part = &parts[n];
                    int k = (int)(q - name) < (int)sizeof(part->file) - 1 ? (int)(q - name) : (int)sizeof(part->file) - 1;
                    memcpy(part->file, name, k);
                    part->file[k] = 0;
                    q = skip_space(q + 1, eol);
                    if (q < eol && *q == ',') q++;
                    if (read_number(&q, eol, &part->offset))
                    {
                        q = skip_space(q, eol);
                        if (q < eol && *q == ',') q++;
                        if (read_number(&q, eol, &part->size) && part->size) n++;
                    }
                }
            }
        }
        p = eol;
        while (p < end && (*p == '\n' || *p == '\r')) p++;
    }
    return n;
}

int naomi_dump_entry(const Archive7zEntry *e, int n)
{
    static const char *const discs[] = {".gdi", ".cue", ".cdi", ".iso", ".chd", ".mds", ".ccd", ".nrg"};
    int i, k, lst = -1, image = -1, images = 0;
    for (i = 0; i < n; i++)
    {
        if (e[i].isDir) continue;
        for (k = 0; k < (int)(sizeof(discs) / sizeof(discs[0])); k++)
            if (has_ext(e[i].name, discs[k])) return -1;
        if (has_ext(e[i].name, ".lst")) lst = lst < 0 ? i : lst;
        else if ((has_ext(e[i].name, ".bin") || has_ext(e[i].name, ".dat")) && e[i].size >= (1u << 20))
        {
            image = i;
            images++;
        }
    }
    if (lst >= 0) return lst;
    return images == 1 ? image : -1;
}

int naomi_dump_named_as_set(const Archive7zEntry *e, int n, int setIndex)
{
    NaomiSet set;
    u32 c;
    int i;
    if (naomi_dump_entry(e, n) < 0) return 0;
    if (naomi_table_set(setIndex, &set) != 0) return 1;
    for (c = 0; c < set.chipCount; c++)
    {
        NaomiChip chip;
        if (naomi_table_chip(set.firstChip + c, &chip) != 0 || !chip.name[0]) continue;
        for (i = 0; i < n; i++)
        {
            const char *base = strrchr(e[i].name, '/');
            base = base ? base + 1 : e[i].name;
            if (!e[i].isDir && !_stricmp(base, chip.name)) return 0;
        }
    }
    return 1;
}

#define ID_BLOCK 0x1000u

int naomi_dump_identify(NaomiCartReader reader, void *user, u32 size, int *matched, int *total)
{
    const u32 chunk = 1u << 20;
    u32 blocks = size / ID_BLOCK, b, off;
    u32 *prefix;
    u8 *buf;
    uLong crc = 0;
    int best = -1, bestOk = 0, bestTotal = 0, bestClone = 0, i, sets = naomi_table_count();
    if (matched) *matched = 0;
    if (total) *total = 0;
    if (!blocks) return -1;
    prefix = (u32 *)malloc((blocks + 1) * sizeof(u32));
    buf = (u8 *)malloc(chunk);
    if (!prefix || !buf)
    {
        free(prefix);
        free(buf);
        return -1;
    }
    prefix[0] = 0;
    for (off = 0, b = 0; b < blocks; off += chunk)
    {
        u32 n = blocks * ID_BLOCK - off < chunk ? blocks * ID_BLOCK - off : chunk, k;
        if (reader(user, off, buf, n) != 0) break;
        for (k = 0; k < n; k += ID_BLOCK)
        {
            crc = crc32(crc, buf + k, ID_BLOCK);
            prefix[++b] = (u32)crc;
        }
    }
    free(buf);
    if (b < blocks)
    {
        free(prefix);
        return -1;
    }
    for (i = 0; i < sets; i++)
    {
        NaomiSet s;
        NaomiChip c;
        u32 k;
        int ok = 0, all = 0;
        if (naomi_table_set(i, &s) != 0 || s.board == NAOMI_BOARD_GDROM) continue;
        for (k = 0; k < s.chipCount; k++)
        {
            u32 first, last, r;
            if (naomi_table_chip(s.firstChip + k, &c) != 0 || c.type != NAOMI_CHIP_PLAIN) continue;
            if (c.offset % ID_BLOCK || c.size % ID_BLOCK || c.offset >= size || c.size > size - c.offset) continue;
            first = c.offset / ID_BLOCK;
            last = first + c.size / ID_BLOCK;
            if (last > blocks) continue;
            r = (u32)(prefix[last] ^ crc32_combine(prefix[first], 0, (z_off_t)c.size));
            all++;
            if (r == c.crc) ok++;
        }
        if (ok >= 2 && ok * 2 >= all &&
            (ok > bestOk || (ok == bestOk && (all < bestTotal || (all == bestTotal && bestClone && s.parent < 0)))))
        {
            best = i;
            bestClone = s.parent >= 0;
            bestOk = ok;
            bestTotal = all;
        }
    }
    free(prefix);
    if (best >= 0)
    {
        if (matched) *matched = bestOk;
        if (total) *total = bestTotal;
    }
    return best;
}
