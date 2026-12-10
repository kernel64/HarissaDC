// HarissaDC - Dreamcast emulator for the Xbox 360
// Copyright (C) 2026 Mohamed Aymen
// SPDX-License-Identifier: GPL-2.0-only
#include "naomi_dimm.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../core/log.h"
#include "../core/state.h"
#include "../disc/disc.h"
#include "../mem/mem.h"
#include "holly.h"
#include "naomi.h"
#include "../../third_party/mame-naomi/naomigd_des_tables.h"

static void swap_bits(u32 *a, u32 *b, u32 mask, int shift)
{
    u32 t = ((*a >> shift) ^ *b) & mask;
    *a ^= t << shift;
    *b ^= t;
}

void dimm_des_subkeys(u64 key, u32 *sub)
{
    u32 l = (u32)(key >> 32), r = (u32)key;
    int round;
    swap_bits(&r, &l, 0x0F0F0F0Fu, 4);
    swap_bits(&r, &l, 0x10101010u, 0);
    l = (DES_LEFTSWAP[(l >> 0) & 0xF] << 3) | (DES_LEFTSWAP[(l >> 8) & 0xF] << 2) | (DES_LEFTSWAP[(l >> 16) & 0xF] << 1) |
        (DES_LEFTSWAP[(l >> 24) & 0xF] << 0) | (DES_LEFTSWAP[(l >> 5) & 0xF] << 7) | (DES_LEFTSWAP[(l >> 13) & 0xF] << 6) |
        (DES_LEFTSWAP[(l >> 21) & 0xF] << 5) | (DES_LEFTSWAP[(l >> 29) & 0xF] << 4);
    r = (DES_RIGHTSWAP[(r >> 1) & 0xF] << 3) | (DES_RIGHTSWAP[(r >> 9) & 0xF] << 2) | (DES_RIGHTSWAP[(r >> 17) & 0xF] << 1) |
        (DES_RIGHTSWAP[(r >> 25) & 0xF] << 0) | (DES_RIGHTSWAP[(r >> 4) & 0xF] << 7) | (DES_RIGHTSWAP[(r >> 12) & 0xF] << 6) |
        (DES_RIGHTSWAP[(r >> 20) & 0xF] << 5) | (DES_RIGHTSWAP[(r >> 28) & 0xF] << 4);
    l &= 0x0FFFFFFFu;
    r &= 0x0FFFFFFFu;
    for (round = 0; round < 16; round++)
    {
        const u32 *m = DES_MASK_TABLE;
        int rot = DES_ROTATE_TABLE[round];
        l = ((l << rot) | (l >> (28 - rot))) & 0x0FFFFFFFu;
        r = ((r << rot) | (r >> (28 - rot))) & 0x0FFFFFFFu;
        sub[round * 2] = ((l << 4) & m[0]) | ((l << 28) & m[1]) | ((l << 14) & m[2]) | ((l << 18) & m[3]) | ((l << 6) & m[4]) |
                         ((l << 9) & m[5]) | ((l >> 1) & m[6]) | ((l << 10) & m[7]) | ((l << 2) & m[8]) | ((l >> 10) & m[9]) |
                         ((r >> 13) & m[10]) | ((r >> 4) & m[11]) | ((r << 6) & m[12]) | ((r >> 1) & m[13]) |
                         ((r >> 14) & m[14]) | ((r >> 0) & m[15]) | ((r >> 5) & m[16]) | ((r >> 10) & m[17]) |
                         ((r >> 3) & m[18]) | ((r >> 18) & m[19]) | ((r >> 26) & m[20]) | ((r >> 24) & m[21]);
        sub[round * 2 + 1] = ((l << 15) & m[22]) | ((l << 17) & m[23]) | ((l << 10) & m[24]) | ((l << 22) & m[25]) |
                             ((l >> 2) & m[26]) | ((l << 1) & m[27]) | ((l << 16) & m[28]) | ((l << 11) & m[29]) |
                             ((l << 3) & m[30]) | ((l >> 6) & m[31]) | ((l << 15) & m[32]) | ((l >> 4) & m[33]) |
                             ((r >> 2) & m[34]) | ((r << 8) & m[35]) | ((r >> 14) & m[36]) | ((r >> 9) & m[37]) |
                             ((r >> 0) & m[38]) | ((r << 7) & m[39]) | ((r >> 7) & m[40]) | ((r >> 3) & m[41]) |
                             ((r << 2) & m[42]) | ((r >> 21) & m[43]);
    }
}

static u32 des_f(u32 r, u32 k0, u32 k1)
{
    u32 t = ((r << 1) | (r >> 31)) ^ k0, v;
    v = DES_SBOX8[t & 0x3F] ^ DES_SBOX6[(t >> 8) & 0x3F] ^ DES_SBOX4[(t >> 16) & 0x3F] ^ DES_SBOX2[(t >> 24) & 0x3F];
    t = ((r >> 3) | (r << 29)) ^ k1;
    return v ^ DES_SBOX7[t & 0x3F] ^ DES_SBOX5[(t >> 8) & 0x3F] ^ DES_SBOX3[(t >> 16) & 0x3F] ^ DES_SBOX1[(t >> 24) & 0x3F];
}

static u64 des_run(u64 block, const u32 *sub, int decrypt)
{
    u32 r = (u32)block, l = (u32)(block >> 32);
    int i;
    swap_bits(&l, &r, 0x0F0F0F0Fu, 4);
    swap_bits(&l, &r, 0x0000FFFFu, 16);
    swap_bits(&r, &l, 0x33333333u, 2);
    swap_bits(&r, &l, 0x00FF00FFu, 8);
    swap_bits(&l, &r, 0x55555555u, 1);
    for (i = 0; i < 16; i += 2)
    {
        int k = decrypt ? (15 - i) * 2 : i * 2, k2 = decrypt ? (14 - i) * 2 : (i + 1) * 2;
        l ^= des_f(r, sub[k], sub[k + 1]);
        r ^= des_f(l, sub[k2], sub[k2 + 1]);
    }
    swap_bits(&r, &l, 0x55555555u, 1);
    swap_bits(&l, &r, 0x00FF00FFu, 8);
    swap_bits(&l, &r, 0x33333333u, 2);
    swap_bits(&r, &l, 0x0000FFFFu, 16);
    swap_bits(&r, &l, 0x0F0F0F0Fu, 4);
    return ((u64)r << 32) | l;
}

u64 dimm_des_decrypt(u64 block, const u32 *sub) { return des_run(block, sub, 1); }
u64 dimm_des_encrypt(u64 block, const u32 *sub) { return des_run(block, sub, 0); }

int dimm_pic_parse(const u8 *pic, u32 size, char *name, int nameSize, u64 *key, int *net)
{
    char n[15];
    int i;
    if (size < 0x4000) return -1;
    for (i = 0; i < 7; i++)
    {
        n[i] = (char)pic[0x7C0 + i * 2];
        n[i + 7] = (char)pic[0x7E0 + i * 2];
    }
    n[14] = 0;
    for (i = 13; i >= 0 && (n[i] == ' ' || n[i] == 0); i--) n[i] = 0;
    *key = 0;
    for (i = 0; i < 7; i++) *key |= (u64)pic[0x780 + i * 2] << (56 - i * 8);
    *key |= pic[0x7A0];
    *net = pic[0x6EE] != 0;
    _snprintf(name, nameSize, "%s", n);
    name[nameSize - 1] = 0;
    return n[0] ? 0 : -1;
}

static u32 le32(const u8 *p) { return (u32)p[0] | ((u32)p[1] << 8) | ((u32)p[2] << 16) | ((u32)p[3] << 24); }

static int read_sectors(Disc *d, u32 lba, u32 count, u8 *out)
{
    return disc_read(d, lba + 150, count, out, 2048) == count ? 0 : -1;
}

static int find_file(const u8 *dir, const char *name, u32 *start, u32 *size)
{
    u32 pos = 0, nlen = (u32)strlen(name);
    int any = !strcmp(name, "*.BIN");
    while (pos < 2048 && dir[pos])
    {
        u32 len = dir[pos], fl = dir[pos + 32];
        const char *fn = (const char *)dir + pos + 33;
        int match;
        if (pos + 33 + fl > 2048) break;
        if (any) match = fl >= 4 && !memcmp(fn + fl - 4, ".BIN", 4);
        else match = fl >= nlen && !memcmp(fn, name, nlen) && (fl == nlen || fn[nlen] == ';');
        if (match && !(dir[pos + 25] & 2))
        {
            *start = le32(dir + pos + 2);
            *size = le32(dir + pos + 10);
            return 0;
        }
        pos += len;
    }
    return -1;
}

static void set_err(char *error, int size, const char *text)
{
    if (!error || size <= 0) return;
    _snprintf(error, size, "%s", text);
    error[size - 1] = 0;
}

int dimm_install(Disc *disc, const char *name, u64 key, int net, DimmWrite write, DimmProgress progress, void *user, u32 *size,
                 char *error, int errorSize)
{
    u8 sector[2048], dir[2048];
    char file[64];
    u32 pathTable, dirSector, start = 0, fsize = 0, done, chunk = 64;
    u32 sub[32];
    u8 *buf;
    u64 k = 0;
    int i, r = -1;
    *size = 0;
    if (read_sectors(disc, (net ? 0 : 45000) + 16, 1, sector) != 0 || memcmp(sector + 1, "CD001", 5))
    {
        set_err(error, errorSize, "not a NAOMI GD-ROM (no file system)");
        return -1;
    }
    pathTable = le32(sector + 0x8C);
    if (read_sectors(disc, pathTable, 1, sector) != 0)
    {
        set_err(error, errorSize, "cannot read the GD-ROM's path table");
        return -1;
    }
    _snprintf(file, sizeof(file), "%s", name);
    file[sizeof(file) - 1] = 0;
    if (!net)
    {
        dirSector = le32(sector + 2);
        if (read_sectors(disc, dirSector, 1, dir) == 0 && find_file(dir, file, &start, &fsize) == 0 && fsize == 0x100 &&
            read_sectors(disc, start, 1, sector) == 0)
        {
            memcpy(file, sector + 0xC0, 23);
            file[23] = 0;
            start = fsize = 0;
        }
    }
    else
    {
        u32 pos = 0;
        dirSector = le32(sector + 2);
        while (pos < 2048 && sector[pos])
        {
            if (sector[pos] == 3 && !memcmp(sector + pos + 8, "ROM", 3))
            {
                dirSector = le32(sector + pos + 2);
                strcpy(file, "ROM.BIN");
                break;
            }
            pos += sector[pos] + 8 + (sector[pos] & 1);
        }
    }
    if (read_sectors(disc, dirSector, 1, dir) != 0 ||
        (find_file(dir, file, &start, &fsize) != 0 && find_file(dir, "*.BIN", &start, &fsize) != 0) || !fsize)
    {
        set_err(error, errorSize, "the game's file is not on the GD-ROM");
        return -1;
    }
    LOG_INFO("[dimm] %s: %u bytes from sector %u", file, fsize, start);
    for (i = 0; i < 8; i++) k |= ((key >> (i * 8)) & 0xFF) << (56 - i * 8);
    dimm_des_subkeys(k, sub);
    buf = (u8 *)malloc(chunk * 2048);
    if (!buf)
    {
        set_err(error, errorSize, "out of memory");
        return -1;
    }
    for (done = 0; done < fsize; done += chunk * 2048)
    {
        u32 left = fsize - done, n = left < chunk * 2048 ? (left + 2047) / 2048 : chunk, j;
        if (read_sectors(disc, start + done / 2048, n, buf) != 0)
        {
            set_err(error, errorSize, "cannot read the GD-ROM");
            goto out;
        }
        for (j = 0; j < n * 2048; j += 8)
        {
            u64 v = 0;
            int b;
            for (b = 0; b < 8; b++) v |= (u64)buf[j + b] << (b * 8);
            v = dimm_des_decrypt(v, sub);
            for (b = 0; b < 8; b++) buf[j + b] = (u8)(v >> (b * 8));
        }
        if (write(user, done, buf, n * 2048) != 0)
        {
            set_err(error, errorSize, "cannot write the game's image");
            goto out;
        }
        if (progress && !progress(user, done + n * 2048, fsize))
        {
            set_err(error, errorSize, "cancelled");
            goto out;
        }
    }
    *size = fsize;
    r = 0;
out:
    free(buf);
    return r;
}

struct DimmRegs
{
    u16 command, offsetl, paramL, paramH;
    u32 ticks;
    u8 started, irq;
    u8 pad[2];
};
static DimmRegs s_dimm;
u32 g_dimm_image_size;

void dimm_reset(void)
{
    if (s_dimm.irq) holly_ext(HOLLY_EXT_EXPANSION, 0);
    memset(&s_dimm, 0, sizeof(s_dimm));
}

u32 dimm_memory_size(u32 imageSize)
{
    u32 s = 4096;
    while (s < imageSize && s < 0x80000000u) s <<= 1;
    return s;
}

static void raise_irq(void)
{
    s_dimm.irq = 1;
    holly_ext(HOLLY_EXT_EXPANSION, 1);
}

static void startup(void)
{
    u32 memSize = dimm_memory_size(g_dimm_image_size), sizeCode = memSize >= (512u << 20) ? 3 : memSize >= (256u << 20) ? 2 : 1;
    u8 ee[132];
    int i;
    mem_write32(0x0C01FC04u, (sizeCode << 16) | 0x60000000u | (memSize >> 20));
    mem_write32(0x0C01FC0Cu, 0x01020000u | 0x264);
    naomi_cart_eeprom_export(ee);
    for (i = 0; i < 4; i++) mem_write32(0x0C01FC40u + i * 4, le32(ee + 20 + 0x20 + i * 4));
    s_dimm.command = 0x8600;
    s_dimm.offsetl = 0;
    s_dimm.paramL = 0;
    s_dimm.paramH = 0x0C00;
    s_dimm.started = 1;
    raise_irq();
}

static void process(void)
{
    int group = (s_dimm.command >> 13) & 3, cmd = (s_dimm.command >> 9) & 0xF;
    if (group == 0 && cmd == 0xF)
    {
        LOG_INFO("[dimm] startup");
        startup();
        return;
    }
    if (group == 0) return;
    LOG_WARN("[dimm] command group %d %X unanswered (network)", group, cmd);
    s_dimm.command = (u16)(((s_dimm.command & 0x7E00) + 0x400) | 0xFF);
    s_dimm.offsetl = 0;
    s_dimm.paramH = s_dimm.paramL = 0xFFFF;
    raise_irq();
}

int dimm_register_read(u32 addr, u32 *value)
{
    switch (addr & 0xFF)
    {
    case 0x3C: *value = s_dimm.command; return 1;
    case 0x40: *value = s_dimm.offsetl; return 1;
    case 0x44: *value = s_dimm.paramL; return 1;
    case 0x48: *value = s_dimm.paramH; return 1;
    case 0x4C: *value = 0x111u & ~(s_dimm.irq ? 0x100u : 0); return 1;
    }
    return 0;
}

int dimm_register_write(u32 addr, u32 value)
{
    switch (addr & 0xFF)
    {
    case 0x3C: s_dimm.command = (u16)value; return 1;
    case 0x40: s_dimm.offsetl = (u16)value; return 1;
    case 0x44: s_dimm.paramL = (u16)value; return 1;
    case 0x48: s_dimm.paramH = (u16)value; return 1;
    case 0x4C:
        if ((value & 0x100) && s_dimm.irq)
        {
            s_dimm.irq = 0;
            holly_ext(HOLLY_EXT_EXPANSION, 0);
        }
        if (!(value & 1)) process();
        return 1;
    }
    return 0;
}

void dimm_tick(void)
{
    u32 req;
    if (!s_dimm.started || s_dimm.irq) return;
    s_dimm.ticks++;
    s_dimm.command = (u16)(((0x0C01FC08u >> 16) & 0x1FF) | (6 << 9) | 0x8000);
    s_dimm.offsetl = 0xFC08;
    s_dimm.paramL = s_dimm.paramH = 0;
    raise_irq();
    req = mem_read32(0x0C01FC08u);
    if (req & 1)
    {
        static const char *const lines[4] = { "CHECKING DIMM BD", "DIMM0 - GOOD", "DIMM1 - GOOD", "--- COMPLETED---" };
        int l, c;
        mem_write32(0x0C01FC08u, req & ~1u);
        for (l = 0; l < 4; l++)
            for (c = 0; c < 16; c++)
            {
                u8 ch = (u8)lines[l][c < (int)strlen(lines[l]) ? c : (int)strlen(lines[l])];
                mem_write8(0x0C01FD00u + l * 16 + c, ch);
            }
        mem_write32(0x0C01FC0Cu, 0x0102A264u);
    }
    else if (req)
    {
        mem_write32(0x0C01FC08u, 0);
        mem_write32(0x0C01FC0Cu, 0x03170100u);
    }
}

void dimm_state(StateIO *io)
{
    state_tag(io, "DIMM");
    STATE(io, s_dimm);
}
