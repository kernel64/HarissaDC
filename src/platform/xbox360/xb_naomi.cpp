// HarissaDC - Dreamcast emulator for the Xbox 360
// Copyright (C) 2026 Mohamed Aymen
// SPDX-License-Identifier: GPL-2.0-only
#include "xb_naomi.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <xtl.h>

#include "../../core/config.h"
#include "../../core/log.h"
#include "../../disc/archive7z.h"
#include "../../disc/archivezip.h"
#include "../../hw/naomi.h"
#include "../../hw/naomi_builtin.h"
#include "../../disc/disc.h"
#include "../../hw/naomi_dimm.h"
#include "../../hw/naomi_dump.h"
#include "xb_fs.h"

static int s_tableState;

static void sync_table_file(const char *path, const u8 *table, u32 size)
{
    FILE *f = fopen(path, "rb");
    int same = 0, had = f != NULL;
    if (f)
    {
        u8 *old = (u8 *)malloc(size + 1);
        same = old && fread(old, 1, size + 1, f) == size && !memcmp(old, table, size);
        free(old);
        fclose(f);
    }
    if (same) return;
    f = fopen(path, "wb");
    if (f && fwrite(table, 1, size, f) == size && fclose(f) == 0)
        LOG_INFO("[naomi] %s %s", path, had ? "replaced by the built-in table" : "written from the built-in table");
    else
    {
        if (f) fclose(f);
        LOG_ERROR("[naomi] could not write %s", path);
    }
}

int XbNaomiTable(void)
{
    char path[CONFIG_PATH_MAX];
    FILE *f;
    long n;
    u8 *data;
    u32 size;
    if (s_tableState) return s_tableState > 0;
    s_tableState = -1;
    xb_fs_data_path(path, sizeof(path), "naomi", "naomi.dat");
    size = naomi_builtin_size();
    data = (u8 *)malloc(size);
    if (data && naomi_builtin_unpack(data) == 0 && naomi_table_load(data, size) == 0)
    {
        s_tableState = 1;
        sync_table_file(path, data, size);
        free(data);
        LOG_INFO("[naomi] %d ROM sets known (built-in table)", naomi_table_count());
        return 1;
    }
    free(data);
    LOG_ERROR("[naomi] built-in table damaged, reading naomi.dat");
    f = fopen(path, "rb");
    if (!f) f = fopen("game:\\naomi\\naomi.dat", "rb");
    if (!f) return 0;
    fseek(f, 0, SEEK_END);
    n = ftell(f);
    fseek(f, 0, SEEK_SET);
    data = n > 0 && n < (4 << 20) ? (u8 *)malloc((size_t)n) : NULL;
    if (data && fread(data, 1, (size_t)n, f) == (size_t)n && naomi_table_load(data, (u32)n) == 0) s_tableState = 1;
    fclose(f);
    free(data);
    if (s_tableState > 0) LOG_INFO("[naomi] %d ROM sets known", naomi_table_count());
    else LOG_ERROR("[naomi] naomi.dat unreadable");
    return s_tableState > 0;
}

static void set_name_of(const char *path, char *out, int size)
{
    const char *base = strrchr(path, '\\'), *dot;
    int n;
    base = base ? base + 1 : path;
    dot = strrchr(base, '.');
    out[0] = 0;
    if (!dot || _stricmp(dot, ".zip")) return;
    n = (int)(dot - base);
    if (n >= size) return;
    memcpy(out, base, n);
    out[n] = 0;
}

#define DUMP_ENTRIES 64
#define DUMP_CACHE 512
static char s_dumpName[NAOMI_SET_NAME_MAX], s_dumpTitle[128];
static u32 s_dumpSize;
static int s_dumpSet = -1;
struct DumpSeen
{
    char file[64];
    u32 size;
    int dump;
};
static DumpSeen *s_seen;
static int s_seenCount, s_seenLoaded;

static const char *base_of(const char *path)
{
    const char *b = strrchr(path, '\\');
    return b ? b + 1 : path;
}

static int ext_is(const char *path, const char *ext)
{
    const char *dot = strrchr(base_of(path), '.');
    return dot && !_stricmp(dot, ext);
}

static int archive_list(const char *path, Archive7zEntry *e, int max)
{
    char err[128];
    if (ext_is(path, ".zip")) return archivezip_list(path, e, max, err, sizeof(err));
    if (ext_is(path, ".7z")) return archive7z_list(path, e, max, err, sizeof(err));
    return -1;
}

static void seen_load(void)
{
    char path[CONFIG_PATH_MAX], line[160];
    FILE *f;
    s_seenLoaded = 1;
    s_seen = (DumpSeen *)calloc(DUMP_CACHE, sizeof(DumpSeen));
    if (!s_seen) return;
    xb_fs_data_path(path, sizeof(path), "cache\\naomi", "dumps.txt");
    f = fopen(path, "rb");
    if (!f) return;
    while (s_seenCount < DUMP_CACHE && fgets(line, sizeof(line), f))
    {
        DumpSeen *d = &s_seen[s_seenCount];
        char *p = line, *end;
        d->size = (u32)strtoul(p, &end, 10);
        if (end == p || *end != ' ') continue;
        d->dump = end[1] == '1';
        p = end + 3;
        end = p + strlen(p);
        while (end > p && (end[-1] == '\n' || end[-1] == '\r')) *--end = 0;
        _snprintf(d->file, sizeof(d->file) - 1, "%s", p);
        s_seenCount++;
    }
    fclose(f);
}

static void seen_add(const char *file, u32 size, int dump)
{
    char path[CONFIG_PATH_MAX], dir[CONFIG_PATH_MAX];
    FILE *f;
    if (!s_seen || s_seenCount >= DUMP_CACHE || strlen(file) >= sizeof(s_seen[0].file)) return;
    _snprintf(s_seen[s_seenCount].file, sizeof(s_seen[0].file) - 1, "%s", file);
    s_seen[s_seenCount].size = size;
    s_seen[s_seenCount].dump = dump;
    s_seenCount++;
    xb_fs_data_path(dir, sizeof(dir), "cache", "naomi");
    CreateDirectoryA(dir, NULL);
    xb_fs_data_path(path, sizeof(path), "cache\\naomi", "dumps.txt");
    f = fopen(path, "ab");
    if (!f) return;
    fprintf(f, "%u %d %s\r\n", size, dump, file);
    fclose(f);
}

static u32 file_size(const char *path);

static int is_dump(const char *path, int setIndex)
{
    const char *file = base_of(path);
    u32 size = file_size(path);
    Archive7zEntry *e;
    int i, n, r;
    if (!ext_is(path, ".zip") && !ext_is(path, ".7z")) return 0;
    if (!s_seenLoaded) seen_load();
    for (i = 0; i < s_seenCount; i++)
        if (s_seen[i].size == size && !_stricmp(s_seen[i].file, file)) return s_seen[i].dump;
    e = (Archive7zEntry *)malloc(DUMP_ENTRIES * sizeof(Archive7zEntry));
    if (!e) return 0;
    n = archive_list(path, e, DUMP_ENTRIES);
    r = n > 0 && n <= DUMP_ENTRIES && (setIndex >= 0 ? naomi_dump_named_as_set(e, n, setIndex) : naomi_dump_entry(e, n) >= 0);
    free(e);
    if (n >= 0) seen_add(file, size, r);
    return r;
}

static void dump_name_of(const char *path, char *name, int nameSize, char *title, int titleSize)
{
    const char *b = base_of(path), *dot = strrchr(b, '.');
    int n = (int)(dot ? dot - b : strlen(b)), i, k = 0;
    _snprintf(title, titleSize - 1, "%.*s", n, b);
    title[titleSize - 1] = 0;
    for (i = 0; i < n && k < nameSize - 1 && k < 31; i++)
    {
        char c = b[i];
        if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == ' ' || c == '-' || c == '_')) c = '_';
        name[k++] = c;
    }
    while (k > 0 && (name[k - 1] == ' ' || name[k - 1] == '.')) k--;
    name[k] = 0;
}

int XbNaomiSetOf(const char *path, NaomiSet *set)
{
    char name[NAOMI_SET_NAME_MAX];
    NaomiSet s;
    int index;
    set_name_of(path, name, sizeof(name));
    if (!XbNaomiTable()) return -1;
    index = name[0] ? naomi_table_find(name) : -1;
    if (is_dump(path, index))
    {
        if (set)
        {
            dump_name_of(path, s_dumpName, sizeof(s_dumpName), s_dumpTitle, sizeof(s_dumpTitle));
            memset(set, 0, sizeof(*set));
            set->name = s_dumpName;
            set->title = s_dumpTitle;
            set->bios = "naomi";
            set->disk = "";
            set->parent = -1;
            set->board = NAOMI_BOARD_ROM;
        }
        return XB_NAOMI_DUMP;
    }
    if (index < 0 || naomi_table_set(index, &s) != 0) return -1;
    if ((s.flags & NAOMI_SET_NAOMI2) || (s.board == NAOMI_BOARD_GDROM ? !s.disk[0] : !s.regionSize))
        return -1;
    if (s.flags & NAOMI_SET_ATOMISWAVE)
    {
        static Archive7zEntry e[64];
        int n = archive_list(path, e, 64), i;
        if (n > 64) n = 64;
        for (i = 0; i < n; i++)
            if (ext_is(e[i].name, ".gdi") || ext_is(e[i].name, ".cdi") || ext_is(e[i].name, ".chd") || ext_is(e[i].name, ".cue"))
                return -1;
    }
    if (set) *set = s;
    return index;
}

static u32 file_size(const char *path)
{
    WIN32_FILE_ATTRIBUTE_DATA a;
    return GetFileAttributesExA(path, GetFileExInfoStandard, &a) ? a.nFileSizeLow : 0;
}

void XbNaomiDumpInfo(u32 *size, int *set)
{
    if (size) *size = s_dumpSize;
    if (set) *set = s_dumpSet;
}

static int image_reader(void *user, u32 offset, u8 *dst, u32 len)
{
    FILE *f = (FILE *)user;
    size_t got = fseek(f, (long)offset, SEEK_SET) == 0 ? fread(dst, 1, len, f) : 0;
    if (got < len) memset(dst + got, 0xFF, len - got);
    return 0;
}

static void remove_files(const char *dir)
{
    WIN32_FIND_DATAA fd;
    char pattern[CONFIG_PATH_MAX], path[CONFIG_PATH_MAX];
    HANDLE h;
    xb_fs_join(pattern, sizeof(pattern), dir, "*");
    h = FindFirstFileA(pattern, &fd);
    if (h == INVALID_HANDLE_VALUE) return;
    do
    {
        if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) continue;
        xb_fs_join(path, sizeof(path), dir, fd.cFileName);
        DeleteFileA(path);
    } while (FindNextFileA(h, &fd));
    FindClose(h);
}

static void bios_defaults(const char *biosDir, NaomiDefaults *defaults)
{
    char zip[CONFIG_PATH_MAX], err[128];
    memset(defaults, 0, sizeof(*defaults));
    xb_fs_join(zip, sizeof(zip), biosDir, "naomi.zip");
    defaults->hasMainEeprom = archivezip_read_file(zip, "main_eeprom.bin", 0, defaults->mainEeprom, 128, err, sizeof(err)) == 0;
    defaults->hasCartEeprom = archivezip_read_file(zip, "x76f100_eeprom.bin", 0, defaults->cartEeprom, 132, err, sizeof(err)) == 0;
}

static void write_stamp(const char *stamp, const char *want, u32 size, int set, const char *image)
{
    NaomiSet s;
    FILE *f = fopen(stamp, "wb");
    if (!f) return;
    fprintf(f, "%s%u %s %s\r\n", want, size, set >= 0 && naomi_table_set(set, &s) == 0 ? s.name : "-", image);
    fclose(f);
}

static int prepare_dump(const char *zipPath, const char *biosDir, char *image, int imageSize, NaomiProgress progress, void *user,
                        NaomiDefaults *defaults, char *error, int errorSize)
{
    char name[NAOMI_SET_NAME_MAX], title[128], dir[CONFIG_PATH_MAX], stamp[CONFIG_PATH_MAX], file[NAOMI_SET_NAME_MAX + 8], want[32],
        have[CONFIG_PATH_MAX + 64], out[CONFIG_PATH_MAX], wantOld[32];
    Archive7zEntry *e = NULL;
    NaomiLstPart *parts = NULL;
    FILE *f;
    int n, entry, r = -1, count = 0, i, old;
    u32 size = 0;
    dump_name_of(zipPath, name, sizeof(name), title, sizeof(title));
    xb_fs_data_path(dir, sizeof(dir), "cache\\naomi", name);
    _snprintf(file, sizeof(file), "%s.txt", name);
    file[sizeof(file) - 1] = 0;
    xb_fs_data_path(stamp, sizeof(stamp), "cache\\naomi", file);
    bios_defaults(biosDir, defaults);
    s_dumpSize = 0;
    s_dumpSet = -1;
    _snprintf(want, sizeof(want), "3 %u ", file_size(zipPath));
    want[sizeof(want) - 1] = 0;
    _snprintf(wantOld, sizeof(wantOld), "2 %u ", file_size(zipPath));
    wantOld[sizeof(wantOld) - 1] = 0;
    have[0] = 0;
    f = fopen(stamp, "rb");
    if (f)
    {
        size_t k = fread(have, 1, sizeof(have) - 1, f);
        have[k] = 0;
        fclose(f);
    }
    old = !strncmp(have, wantOld, strlen(wantOld));
    if (old || !strncmp(have, want, strlen(want)))
    {
        char *p = have + strlen(want), *end, *setName;
        u32 sz = (u32)strtoul(p, &end, 10);
        if (*end == ' ')
        {
            setName = end + 1;
            end = strchr(setName, ' ');
        }
        else
            end = NULL;
        if (end)
        {
            char *q = end + 1, *qe = q + strlen(q);
            *end = 0;
            while (qe > q && (qe[-1] == '\n' || qe[-1] == '\r')) *--qe = 0;
            if (xb_fs_exists(q) && file_size(q) >= sz / 2)
            {
                _snprintf(image, imageSize - 1, "%s", q);
                image[imageSize - 1] = 0;
                s_dumpSize = sz;
                if (old)
                {
                    f = fopen(image, "rb");
                    s_dumpSet = f ? naomi_dump_identify(image_reader, f, sz, NULL, NULL) : -1;
                    if (f) fclose(f);
                    write_stamp(stamp, want, sz, s_dumpSet, image);
                    LOG_INFO("[naomi] dump %s: set found again from its image: %d", title, s_dumpSet);
                }
                else
                    s_dumpSet = strcmp(setName, "-") ? naomi_table_find(setName) : -1;
                return 0;
            }
        }
    }
    DeleteFileA(stamp);
    LOG_INFO("[naomi] unpacking the dump %s to %s", zipPath, dir);
    xb_fs_data_path(out, sizeof(out), "cache", "naomi");
    CreateDirectoryA(out, NULL);
    CreateDirectoryA(dir, NULL);
    remove_files(dir);
    if ((ext_is(zipPath, ".zip") ? archivezip_extract(zipPath, dir, progress, user, error, errorSize)
                                 : archive7z_extract(zipPath, dir, progress, user, error, errorSize)) != 0)
    {
        if (strcmp(error, "cancelled")) LOG_ERROR("[naomi] %s: %s", zipPath, error);
        remove_files(dir);
        return !strcmp(error, "cancelled") ? 1 : -1;
    }
    e = (Archive7zEntry *)malloc(DUMP_ENTRIES * sizeof(Archive7zEntry));
    parts = (NaomiLstPart *)malloc(NAOMI_LST_PARTS * sizeof(NaomiLstPart));
    n = e ? archive_list(zipPath, e, DUMP_ENTRIES) : -1;
    entry = n > 0 && n <= DUMP_ENTRIES ? naomi_dump_entry(e, n) : -1;
    if (entry < 0 || !parts)
    {
        _snprintf(error, errorSize, "%s", "no NAOMI cartridge image in the archive");
        goto done;
    }
    archive7z_out_path(dir, e[entry].name, (u32)entry, out, sizeof(out));
    if (ext_is(e[entry].name, ".lst"))
    {
        char text[4096];
        size_t k;
        f = fopen(out, "rb");
        k = f ? fread(text, 1, sizeof(text) - 1, f) : 0;
        if (f) fclose(f);
        text[k] = 0;
        count = naomi_lst_parse(text, (u32)k, NULL, 0, parts, NAOMI_LST_PARTS);
        for (i = 0; i < count; i++)
        {
            int j;
            for (j = 0; j < n; j++)
                if (!e[j].isDir && !_stricmp(base_of(e[j].name), parts[i].file)) break;
            if (j == n)
            {
                for (j = 0; j < n; j++)
                {
                    const char *slash = strrchr(e[j].name, '/');
                    if (!e[j].isDir && !_stricmp(slash ? slash + 1 : e[j].name, parts[i].file)) break;
                }
            }
            if (j == n)
            {
                _snprintf(error, errorSize, "%s is not in the archive", parts[i].file);
                goto done;
            }
            archive7z_out_path(dir, e[j].name, (u32)j, parts[i].file, sizeof(parts[i].file));
            if (parts[i].offset + parts[i].size > size) size = parts[i].offset + parts[i].size;
        }
        if (!count)
        {
            _snprintf(error, errorSize, "%s", "the .lst names no file");
            goto done;
        }
        if (count == 1 && parts[0].offset == 0)
            _snprintf(out, sizeof(out), "%s", parts[0].file);
        else
        {
            static u8 buf[1 << 16];
            FILE *img;
            xb_fs_join(out, sizeof(out), dir, "image.bin");
            img = fopen(out, "wb");
            if (!img)
            {
                _snprintf(error, errorSize, "cannot create %s", out);
                goto done;
            }
            memset(buf, 0xFF, sizeof(buf));
            for (u32 at = 0; at < size; at += sizeof(buf))
                fwrite(buf, 1, size - at < sizeof(buf) ? size - at : sizeof(buf), img);
            for (i = 0; i < count; i++)
            {
                FILE *pf = fopen(parts[i].file, "rb");
                u32 left = parts[i].size;
                fseek(img, (long)parts[i].offset, SEEK_SET);
                while (pf && left)
                {
                    size_t got = fread(buf, 1, left < sizeof(buf) ? left : sizeof(buf), pf);
                    if (!got) break;
                    fwrite(buf, 1, got, img);
                    left -= (u32)got;
                }
                if (pf) fclose(pf);
                DeleteFileA(parts[i].file);
            }
            if (fclose(img) != 0)
            {
                _snprintf(error, errorSize, "cannot write %s", out);
                goto done;
            }
        }
    }
    else
        size = (u32)e[entry].size;
    f = fopen(out, "rb");
    if (!f)
    {
        _snprintf(error, errorSize, "cannot open %s", out);
        goto done;
    }
    if (file_size(out) > size) size = file_size(out);
    s_dumpSet = naomi_dump_identify(image_reader, f, size, NULL, NULL);
    fclose(f);
    s_dumpSize = size;
    _snprintf(image, imageSize - 1, "%s", out);
    image[imageSize - 1] = 0;
    write_stamp(stamp, want, size, s_dumpSet, image);
    LOG_INFO("[naomi] dump %s: %u bytes, set %d", title, size, s_dumpSet);
    r = 0;
done:
    if (r != 0) error[errorSize - 1] = 0;
    free(e);
    free(parts);
    return r;
}

int XbNaomiIsGdDisc(const char *path)
{
    const char *name = strrchr(path, '\\'), *dot;
    NaomiSet s;
    int i, n;
    size_t len;
    if (!name) name = path;
    else name++;
    dot = strrchr(name, '.');
    if (!dot || (_stricmp(dot, ".chd") && _stricmp(dot, ".gdi") && _stricmp(dot, ".cue"))) return 0;
    len = (size_t)(dot - name);
    if (!XbNaomiTable()) return 0;
    n = naomi_table_count();
    for (i = 0; i < n; i++)
        if (naomi_table_set(i, &s) == 0 && s.board == NAOMI_BOARD_GDROM && s.disk[0] && strlen(s.disk) == len &&
            !_strnicmp(s.disk, name, len))
            return 1;
    return 0;
}

static int find_gd_disc(const NaomiSet *set, const char *parentName, const char *zipPath, char *out, int outSize)
{
    char dir[CONFIG_PATH_MAX], sub[CONFIG_PATH_MAX], file[NAOMI_SET_NAME_MAX + 8];
    const char *folders[3];
    static const char *const exts[3] = { ".chd", ".gdi", ".cue" };
    char *slash;
    int f, e;
    _snprintf(dir, sizeof(dir), "%s", zipPath);
    dir[sizeof(dir) - 1] = 0;
    slash = strrchr(dir, '\\');
    if (slash) *slash = 0;
    folders[0] = "";
    folders[1] = set->name;
    folders[2] = parentName;
    for (f = 0; f < 3; f++)
    {
        if (!folders[f]) continue;
        if (folders[f][0]) xb_fs_join(sub, sizeof(sub), dir, folders[f]);
        else _snprintf(sub, sizeof(sub), "%s", dir);
        sub[sizeof(sub) - 1] = 0;
        for (e = 0; e < 3; e++)
        {
            _snprintf(file, sizeof(file), "%s%s", set->disk, exts[e]);
            file[sizeof(file) - 1] = 0;
            xb_fs_join(out, outSize, sub, file);
            if (xb_fs_exists(out)) return 0;
        }
    }
    return -1;
}

struct GdOut
{
    FILE *f;
    NaomiProgress progress;
    void *user;
};

static int gd_write(void *user, u32 offset, const u8 *data, u32 size)
{
    GdOut *o = (GdOut *)user;
    if (fseek(o->f, (long)offset, SEEK_SET) != 0) return -1;
    return fwrite(data, 1, size, o->f) == size ? 0 : -1;
}

static int gd_progress(void *user, u64 done, u64 total)
{
    GdOut *o = (GdOut *)user;
    return o->progress ? o->progress(o->user, done, total) : 1;
}

static int prepare_gd(int index, const NaomiSet *set, const char *const *zips, const char *parentName, char *image,
                      int imageSize, NaomiProgress progress, void *user, NaomiDefaults *defaults, char *error, int errorSize)
{
    static u8 pic[NAOMI_PIC_SIZE];
    char disc[CONFIG_PATH_MAX], stamp[CONFIG_PATH_MAX], part[CONFIG_PATH_MAX], file[NAOMI_SET_NAME_MAX + 8], want[64],
        have[96], name[32];
    u64 key;
    int net, r;
    u32 size = 0;
    GdOut o;
    Disc *d;
    FILE *f;
    naomi_rom_defaults(index, zips, 3, defaults);
    if (naomi_rom_pic(index, zips, 3, pic) != 0 || dimm_pic_parse(pic, sizeof(pic), name, sizeof(name), &key, &net) != 0)
    {
        _snprintf(error, errorSize, "%s.zip: no security PIC (%s)", set->name, set->title);
        error[errorSize - 1] = 0;
        return -1;
    }
    if (find_gd_disc(set, parentName, zips[0], disc, sizeof(disc)) != 0)
    {
        _snprintf(error, errorSize, "GD-ROM %s.chd not found beside %s.zip", set->disk, set->name);
        error[errorSize - 1] = 0;
        return -1;
    }
    _snprintf(file, sizeof(file), "%s.bin", set->name);
    file[sizeof(file) - 1] = 0;
    xb_fs_data_path(image, imageSize, "cache\\naomi", file);
    _snprintf(file, sizeof(file), "%s.txt", set->name);
    file[sizeof(file) - 1] = 0;
    xb_fs_data_path(stamp, sizeof(stamp), "cache\\naomi", file);
    _snprintf(want, sizeof(want), "3 %u %u", file_size(zips[0]), file_size(disc));
    want[sizeof(want) - 1] = 0;
    have[0] = 0;
    f = fopen(stamp, "rb");
    if (f)
    {
        size_t n = fread(have, 1, sizeof(have) - 1, f);
        have[n] = 0;
        fclose(f);
    }
    if (!strncmp(have, want, strlen(want)) && have[strlen(want)] == ' ' && xb_fs_exists(image)) return 0;
    DeleteFileA(stamp);
    d = disc_open(disc);
    if (!d)
    {
        _snprintf(error, errorSize, "cannot open %s", disc);
        error[errorSize - 1] = 0;
        return -1;
    }
    _snprintf(part, sizeof(part), "%s.part", image);
    part[sizeof(part) - 1] = 0;
    o.f = fopen(part, "wb");
    o.progress = progress;
    o.user = user;
    if (!o.f)
    {
        disc_close(d);
        _snprintf(error, errorSize, "cannot write %s", part);
        error[errorSize - 1] = 0;
        return -1;
    }
    LOG_INFO("[naomi] installing %s (%s) from %s: file %s", set->name, set->title, disc, name);
    r = dimm_install(d, name, key, net, gd_write, gd_progress, &o, &size, error, errorSize);
    disc_close(d);
    if (fclose(o.f) != 0 && r == 0)
    {
        _snprintf(error, errorSize, "cannot write %s", part);
        error[errorSize - 1] = 0;
        r = -1;
    }
    if (r != 0)
    {
        DeleteFileA(part);
        if (!strcmp(error, "cancelled")) return 1;
        LOG_ERROR("[naomi] %s: %s", set->name, error);
        return -1;
    }
    DeleteFileA(image);
    if (!MoveFileA(part, image))
    {
        _snprintf(error, errorSize, "cannot write %s", image);
        error[errorSize - 1] = 0;
        return -1;
    }
    f = fopen(stamp, "wb");
    if (f)
    {
        fprintf(f, "%s %u\r\n", want, size);
        fclose(f);
    }
    LOG_INFO("[naomi] %s: %u bytes installed", set->name, size);
    return 0;
}

int XbNaomiPrepare(int index, const char *zipPath, const char *biosDir, char *image, int imageSize, NaomiProgress progress,
                   void *user, NaomiDefaults *defaults, char *error, int errorSize)
{
    char parentZip[CONFIG_PATH_MAX], biosZip[CONFIG_PATH_MAX], stamp[CONFIG_PATH_MAX], file[NAOMI_SET_NAME_MAX + 8], want[64],
        have[64];
    const char *zips[3];
    NaomiSet set, parent;
    FILE *f;
    u32 used = 0;
    if (index == XB_NAOMI_DUMP) return prepare_dump(zipPath, biosDir, image, imageSize, progress, user, defaults, error, errorSize);
    if (naomi_table_set(index, &set) != 0)
    {
        _snprintf(error, errorSize, "not a NAOMI set");
        error[errorSize - 1] = 0;
        return -1;
    }
    parentZip[0] = 0;
    if (set.parent >= 0 && naomi_table_set(set.parent, &parent) == 0)
    {
        char *slash;
        _snprintf(parentZip, sizeof(parentZip), "%s", zipPath);
        parentZip[sizeof(parentZip) - 1] = 0;
        slash = strrchr(parentZip, '\\');
        if (slash) slash[1] = 0;
        else parentZip[0] = 0;
        strncat(parentZip, parent.name, sizeof(parentZip) - strlen(parentZip) - 5);
        strcat(parentZip, ".zip");
    }
    _snprintf(file, sizeof(file), "%s.zip", set.bios[0] && strcmp(set.bios, "naomigd") ? set.bios : "naomi");
    file[sizeof(file) - 1] = 0;
    xb_fs_join(biosZip, sizeof(biosZip), biosDir, file);
    zips[0] = zipPath;
    zips[1] = parentZip[0] ? parentZip : NULL;
    zips[2] = biosZip;
    if (set.board == NAOMI_BOARD_GDROM)
        return prepare_gd(index, &set, zips, parentZip[0] ? parent.name : NULL, image, imageSize, progress, user, defaults, error,
                          errorSize);
    _snprintf(file, sizeof(file), "%s.bin", set.name);
    file[sizeof(file) - 1] = 0;
    xb_fs_data_path(image, imageSize, "cache\\naomi", file);
    _snprintf(file, sizeof(file), "%s.txt", set.name);
    file[sizeof(file) - 1] = 0;
    xb_fs_data_path(stamp, sizeof(stamp), "cache\\naomi", file);
    _snprintf(want, sizeof(want), "1 %u %u", file_size(zipPath), parentZip[0] ? file_size(parentZip) : 0);
    want[sizeof(want) - 1] = 0;
    have[0] = 0;
    f = fopen(stamp, "rb");
    if (f)
    {
        size_t n = fread(have, 1, sizeof(have) - 1, f);
        have[n] = 0;
        fclose(f);
    }
    if (!strncmp(have, want, strlen(want)) && have[strlen(want)] == ' ' && xb_fs_exists(image))
    {
        naomi_rom_defaults(index, zips, 3, defaults);
        return 0;
    }
    DeleteFileA(stamp);
    LOG_INFO("[naomi] installing %s (%s) to %s", set.name, set.title, image);
    if (naomi_rom_install(index, zips, 3, defaults, image, progress, user, &used, error, errorSize) != 0)
    {
        if (!strcmp(error, "cancelled")) return 1;
        LOG_ERROR("[naomi] %s: %s", set.name, error);
        return -1;
    }
    f = fopen(stamp, "wb");
    if (f)
    {
        fprintf(f, "%s %u\r\n", want, used);
        fclose(f);
    }
    LOG_INFO("[naomi] %s: %u bytes installed", set.name, used);
    return 0;
}
