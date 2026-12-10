// HarissaDC - Dreamcast emulator for the Xbox 360
// Copyright (C) 2026 Mohamed Aymen
// SPDX-License-Identifier: GPL-2.0-only
#include "naomi_rom.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../disc/archivezip.h"

#define HEAD_SIZE 32
#define SET_SIZE 48
#define CHIP_SIZE 24

static u8 *s_data;
static u32 s_size, s_sets, s_chips, s_strOff, s_strSize, s_setOff, s_chipOff;

static u32 le32(const u8 *p) { return (u32)p[0] | ((u32)p[1] << 8) | ((u32)p[2] << 16) | ((u32)p[3] << 24); }
static u32 le16(const u8 *p) { return (u32)p[0] | ((u32)p[1] << 8); }

static void set_error(char *error, int size, const char *fmt, const char *arg)
{
    if (!error || size <= 0) return;
    _snprintf(error, size, fmt, arg);
    error[size - 1] = 0;
}

static const char *str(u32 off)
{
    return off < s_strSize ? (const char *)s_data + s_strOff + off : "";
}

void naomi_table_free(void)
{
    free(s_data);
    s_data = NULL;
    s_size = s_sets = s_chips = 0;
}

int naomi_table_load(const u8 *data, u32 size)
{
    naomi_table_free();
    if (size < HEAD_SIZE || memcmp(data, "NAOD", 4) || le32(data + 4) != 1) return -1;
    s_sets = le32(data + 8);
    s_chips = le32(data + 12);
    s_strOff = le32(data + 16);
    s_strSize = le32(data + 20);
    s_setOff = le32(data + 24);
    s_chipOff = le32(data + 28);
    if (s_setOff + (u64)s_sets * SET_SIZE > size || s_chipOff + (u64)s_chips * CHIP_SIZE > size ||
        s_strOff + (u64)s_strSize > size || !s_strSize || data[s_strOff + s_strSize - 1] != 0)
        return -1;
    s_data = (u8 *)malloc(size);
    if (!s_data) return -1;
    memcpy(s_data, data, size);
    s_size = size;
    return 0;
}

int naomi_table_count(void) { return (int)s_sets; }

int naomi_table_set(int index, NaomiSet *out)
{
    const u8 *p;
    if (!s_data || index < 0 || (u32)index >= s_sets) return -1;
    p = s_data + s_setOff + (u32)index * SET_SIZE;
    out->name = str(le32(p));
    out->title = str(le32(p + 4));
    out->bios = str(le32(p + 8));
    out->disk = str(le32(p + 12));
    out->parent = le32(p + 16) < s_sets ? (int)le32(p + 16) : -1;
    out->regionSize = le32(p + 20);
    out->key = le32(p + 24);
    out->id = le32(p + 28);
    out->board = (int)le16(p + 32);
    out->flags = (int)le16(p + 34);
    out->firstChip = le32(p + 36);
    out->chipCount = le32(p + 40);
    if (out->firstChip > s_chips || out->chipCount > s_chips - out->firstChip) out->chipCount = 0;
    return 0;
}

int naomi_table_chip(u32 index, NaomiChip *out)
{
    const u8 *p;
    if (!s_data || index >= s_chips) return -1;
    p = s_data + s_chipOff + index * CHIP_SIZE;
    out->name = str(le32(p));
    out->crc = le32(p + 4);
    out->size = le32(p + 8);
    out->offset = le32(p + 12);
    out->type = le32(p + 16);
    out->source = le32(p + 20);
    return 0;
}

int naomi_table_find(const char *name)
{
    u32 i;
    for (i = 0; i < s_sets; i++)
        if (!strcmp(str(le32(s_data + s_setOff + i * SET_SIZE)), name)) return (int)i;
    return -1;
}

static int read_chip(const NaomiChip *c, const char *const *zips, int zipCount, u8 *buf)
{
    char err[128];
    int i;
    for (i = 0; i < zipCount; i++)
        if (zips[i] && archivezip_read_file(zips[i], c->name, c->crc, buf, c->size, err, sizeof(err)) == 0) return 0;
    return -1;
}

static int read_default_chip(const NaomiChip *c, const char *const *zips, int zipCount, NaomiDefaults *defaults)
{
    u8 buf[0x800];
    if (c->type == NAOMI_CHIP_MAIN_EEPROM)
    {
        if (defaults && c->size == 128 && read_chip(c, zips, zipCount, buf) == 0)
        {
            memcpy(defaults->mainEeprom, buf, 128);
            defaults->hasMainEeprom = 1;
        }
        return 1;
    }
    if (c->type == NAOMI_CHIP_CART_EEPROM)
    {
        if (defaults && c->size == 132 && read_chip(c, zips, zipCount, buf) == 0)
        {
            memcpy(defaults->cartEeprom, buf, 132);
            defaults->hasCartEeprom = 1;
        }
        return 1;
    }
    if (c->type == NAOMI_CHIP_M4_KEY)
    {
        if (defaults && c->size == sizeof(buf) && read_chip(c, zips, zipCount, buf) == 0)
        {
            defaults->m4Key = ((u32)buf[0x5E2] << 24) | ((u32)buf[0x5E0] << 16) | ((u32)buf[0x5E6] << 8) | buf[0x5E4];
            defaults->hasM4Key = 1;
        }
        return 1;
    }
    return 0;
}

static u32 image_end(const NaomiSet *set)
{
    NaomiChip c;
    u32 i, end = 0, e;
    for (i = 0; i < set->chipCount; i++)
    {
        if (naomi_table_chip(set->firstChip + i, &c) != 0) continue;
        if (c.type == NAOMI_CHIP_PLAIN || c.type == NAOMI_CHIP_RELOAD || c.type == NAOMI_CHIP_COPY) e = c.offset + c.size;
        else if (c.type == NAOMI_CHIP_WORDS) e = (c.offset & ~3u) + c.size * 2;
        else continue;
        if (e > end) end = e;
    }
    return end < set->regionSize ? end : set->regionSize;
}

#define STAGE 0x10000u

struct ChipWriter
{
    const NaomiImageOut *out;
    const NaomiChip *chip;
    u32 pos;
    u8 stage[STAGE];
    u32 staged;
    u8 span[STAGE * 2];
    u64 *done, total;
};

static int words_flush(ChipWriter *w, u32 n)
{
    u32 at = (w->chip->offset & ~3u) + w->pos * 2, k;
    if (w->out->read(w->out->user, at, w->span, n * 2) != 0) return -1;
    for (k = 0; k + 1 < n; k += 2)
    {
        w->span[k * 2 + (w->chip->offset & 3)] = w->stage[k];
        w->span[k * 2 + (w->chip->offset & 3) + 1] = w->stage[k + 1];
    }
    if (w->out->write(w->out->user, at, w->span, n * 2) != 0) return -1;
    w->pos += n;
    return 0;
}

static int chip_data(void *user, const u8 *data, u32 size)
{
    ChipWriter *w = (ChipWriter *)user;
    *w->done += size;
    if (w->out->progress && !w->out->progress(w->out->user, *w->done, w->total)) return -1;
    if (w->chip->type == NAOMI_CHIP_PLAIN)
    {
        if (w->out->write(w->out->user, w->chip->offset + w->pos, data, size) != 0) return -1;
        w->pos += size;
        return 0;
    }
    while (size)
    {
        u32 n = STAGE - w->staged;
        if (n > size) n = size;
        memcpy(w->stage + w->staged, data, n);
        w->staged += n;
        data += n;
        size -= n;
        if (w->staged == STAGE)
        {
            if (words_flush(w, STAGE) != 0) return -1;
            w->staged = 0;
        }
    }
    return 0;
}

static int image_copy(const NaomiImageOut *out, u32 dst, u32 src, u32 size, u8 *buf)
{
    while (size)
    {
        u32 n = size < STAGE ? size : STAGE;
        if (out->read(out->user, src, buf, n) != 0 || out->write(out->user, dst, buf, n) != 0) return -1;
        src += n;
        dst += n;
        size -= n;
    }
    return 0;
}

int naomi_rom_build_to(int index, const char *const *zips, int zipCount, NaomiDefaults *defaults, const NaomiImageOut *out,
                       u32 *imageSize, char *error, int errorSize)
{
    NaomiSet set;
    NaomiChip c;
    ChipWriter *w;
    u32 i, end, at;
    u64 done = 0, total = 0;
    int r = -1;
    if (defaults) memset(defaults, 0, sizeof(*defaults));
    if (naomi_table_set(index, &set) != 0 || !set.regionSize)
    {
        set_error(error, errorSize, "%s", "not a NAOMI cartridge set");
        return -1;
    }
    w = (ChipWriter *)malloc(sizeof(ChipWriter));
    if (!w)
    {
        set_error(error, errorSize, "%s", "out of memory");
        return -1;
    }
    end = image_end(&set);
    memset(w->span, 0xFF, sizeof(w->span));
    for (at = 0; at < end; at += sizeof(w->span))
        if (out->write(out->user, at, w->span, end - at < sizeof(w->span) ? end - at : sizeof(w->span)) != 0)
        {
            set_error(error, errorSize, "%s", "cannot write the cartridge image");
            goto done;
        }
    for (i = 0; i < set.chipCount; i++)
        if (naomi_table_chip(set.firstChip + i, &c) == 0 && (c.type == NAOMI_CHIP_PLAIN || c.type == NAOMI_CHIP_WORDS)) total += c.size;
    for (i = 0; i < set.chipCount; i++)
    {
        char err[128];
        int z, fits;
        if (naomi_table_chip(set.firstChip + i, &c) != 0) continue;
        if (read_default_chip(&c, zips, zipCount, defaults)) continue;
        if (c.type != NAOMI_CHIP_PLAIN && c.type != NAOMI_CHIP_WORDS) continue;
        fits = c.type == NAOMI_CHIP_PLAIN ? c.offset <= end && c.size <= end - c.offset
                                          : c.offset < end && (u64)c.size * 2 <= end - (c.offset & ~3u) && !(c.size & 1);
        if (!fits)
        {
            set_error(error, errorSize, "chip %s does not fit the cartridge", c.name);
            goto done;
        }
        for (z = 0; z < zipCount; z++)
        {
            u64 before = done;
            w->out = out;
            w->chip = &c;
            w->pos = w->staged = 0;
            w->done = &done;
            w->total = total;
            if (!zips[z]) continue;
            if (archivezip_read_stream(zips[z], c.name, c.crc, c.size, chip_data, w, err, sizeof(err)) == 0 &&
                (!w->staged || words_flush(w, w->staged) == 0))
                break;
            if (out->progress && !out->progress(out->user, done, total))
            {
                set_error(error, errorSize, "%s", "cancelled");
                goto done;
            }
            done = before;
        }
        if (z == zipCount)
        {
            set_error(error, errorSize, "chip %s missing or damaged", c.name);
            goto done;
        }
    }
    for (i = 0; i < set.chipCount; i++)
    {
        if (naomi_table_chip(set.firstChip + i, &c) != 0) continue;
        if (c.type == NAOMI_CHIP_RELOAD)
        {
            NaomiChip first;
            u32 k;
            for (k = 0; k < set.chipCount; k++)
                if (naomi_table_chip(set.firstChip + k, &first) == 0 && first.type == NAOMI_CHIP_PLAIN && first.crc == c.crc)
                    break;
            if (k < set.chipCount && c.offset <= end && c.size <= end - c.offset && c.size <= first.size &&
                image_copy(out, c.offset, first.offset, c.size, w->span) != 0)
                goto write_error;
        }
        else if (c.type == NAOMI_CHIP_COPY)
        {
            if (c.offset <= end && c.source <= end && c.size <= end - c.offset && c.size <= end - c.source &&
                image_copy(out, c.offset, c.source, c.size, w->span) != 0)
                goto write_error;
        }
    }
    if (imageSize) *imageSize = end;
    r = 0;
    goto done;
write_error:
    set_error(error, errorSize, "%s", "cannot write the cartridge image");
done:
    free(w);
    return r;
}

void naomi_rom_defaults(int index, const char *const *zips, int zipCount, NaomiDefaults *defaults)
{
    NaomiSet set;
    NaomiChip c;
    u32 i;
    memset(defaults, 0, sizeof(*defaults));
    if (naomi_table_set(index, &set) != 0) return;
    for (i = 0; i < set.chipCount; i++)
        if (naomi_table_chip(set.firstChip + i, &c) == 0) read_default_chip(&c, zips, zipCount, defaults);
}

int naomi_rom_pic(int index, const char *const *zips, int zipCount, u8 *pic)
{
    NaomiSet set;
    NaomiChip c;
    u32 i;
    if (naomi_table_set(index, &set) != 0) return -1;
    for (i = 0; i < set.chipCount; i++)
        if (naomi_table_chip(set.firstChip + i, &c) == 0 && c.type == NAOMI_CHIP_PIC && c.size == NAOMI_PIC_SIZE &&
            read_chip(&c, zips, zipCount, pic) == 0)
            return 0;
    return -1;
}

struct MemImage
{
    u8 *p;
    u32 size;
};

static int mem_write(void *user, u32 off, const u8 *data, u32 n)
{
    MemImage *m = (MemImage *)user;
    if (off > m->size || n > m->size - off) return -1;
    memcpy(m->p + off, data, n);
    return 0;
}

static int mem_read(void *user, u32 off, u8 *data, u32 n)
{
    MemImage *m = (MemImage *)user;
    if (off > m->size || n > m->size - off) return -1;
    memcpy(data, m->p + off, n);
    return 0;
}

u8 *naomi_rom_build(int index, const char *const *zips, int zipCount, NaomiDefaults *defaults, char *error, int errorSize)
{
    NaomiSet set;
    NaomiImageOut out;
    MemImage m;
    if (naomi_table_set(index, &set) != 0 || !set.regionSize)
    {
        set_error(error, errorSize, "%s", "not a NAOMI cartridge set");
        return NULL;
    }
    m.size = set.regionSize;
    m.p = (u8 *)malloc(m.size);
    if (!m.p)
    {
        set_error(error, errorSize, "%s", "out of memory");
        return NULL;
    }
    memset(m.p, 0xFF, m.size);
    memset(&out, 0, sizeof(out));
    out.write = mem_write;
    out.read = mem_read;
    out.user = &m;
    if (naomi_rom_build_to(index, zips, zipCount, defaults, &out, NULL, error, errorSize) != 0)
    {
        free(m.p);
        return NULL;
    }
    return m.p;
}

struct FileImage
{
    FILE *f;
    NaomiProgress progress;
    void *user;
};

static int file_write(void *user, u32 off, const u8 *data, u32 n)
{
    FileImage *fi = (FileImage *)user;
    return fseek(fi->f, (long)off, SEEK_SET) == 0 && fwrite(data, 1, n, fi->f) == n ? 0 : -1;
}

static int file_read(void *user, u32 off, u8 *data, u32 n)
{
    FileImage *fi = (FileImage *)user;
    return fseek(fi->f, (long)off, SEEK_SET) == 0 && fread(data, 1, n, fi->f) == n ? 0 : -1;
}

static int file_progress(void *user, u64 done, u64 total)
{
    FileImage *fi = (FileImage *)user;
    return fi->progress(fi->user, done, total);
}

int naomi_rom_install(int index, const char *const *zips, int zipCount, NaomiDefaults *defaults, const char *path,
                      NaomiProgress progress, void *user, u32 *imageSize, char *error, int errorSize)
{
    char tmp[512];
    NaomiImageOut out;
    FileImage fi;
    int r;
    _snprintf(tmp, sizeof(tmp) - 1, "%s.part", path);
    tmp[sizeof(tmp) - 1] = 0;
    fi.f = fopen(tmp, "w+b");
    if (!fi.f)
    {
        set_error(error, errorSize, "cannot create %s", tmp);
        return -1;
    }
    fi.progress = progress;
    fi.user = user;
    memset(&out, 0, sizeof(out));
    out.write = file_write;
    out.read = file_read;
    out.progress = progress ? file_progress : NULL;
    out.user = &fi;
    r = naomi_rom_build_to(index, zips, zipCount, defaults, &out, imageSize, error, errorSize);
    if (fclose(fi.f) != 0 && r == 0)
    {
        set_error(error, errorSize, "%s", "cannot write the cartridge image");
        r = -1;
    }
    if (r == 0)
    {
        remove(path);
        if (rename(tmp, path) != 0)
        {
            set_error(error, errorSize, "cannot rename %s", tmp);
            r = -1;
        }
    }
    if (r != 0) remove(tmp);
    return r;
}
