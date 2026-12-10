// HarissaDC - Dreamcast emulator for the Xbox 360
// Copyright (C) 2026 Mohamed Aymen
// SPDX-License-Identifier: GPL-2.0-only
#include "naomi.h"
#include "naomi_dimm.h"
#include "mie_jvs.h"
#include "naomi_5881.h"
#include "naomi_m1m4.h"
#include "naomi_rom.h"

#include <stdlib.h>
#include <string.h>

#include "../core/log.h"
#include "../core/state.h"
#include "../mem/mem.h"

static int s_sramDirty;
static char s_game[NAOMI_SET_NAME_MAX];

static u8 *s_cart;
static u32 s_cartSize;
static int s_cartBoard;
static u32 s_fields;
static NaomiCartReader s_cartReader;
static void *s_cartUser;
#define CART_PAGE_BITS 16
#define CART_PAGES 64
static u8 *s_cartPages;
static u16 *s_cartPageSlot;
static u32 s_cartSlotPage[CART_PAGES], s_cartNextSlot;

struct CartRegs
{
    u32 romOffset;
    u32 dmaOffset;
    u32 dmaCount;
    u32 pioAddr, dmaAddr;
    u32 pioReady, dmaReady;
    u32 pioStream, dmaStream;
    u32 cfi;
};
enum { CART_STREAM_ROM = 0, CART_STREAM_M1 = 1, CART_STREAM_M4 = 2 };
static CartRegs s_cartRegs;
static u32 s_cartLogs;
#define CART_RAM_SIZE 0x10000u
static u32 s_cartKey, s_cartId;
static u8 s_cartRam[CART_RAM_SIZE];
static u16 crypt_source(u32 addr);

enum { XS_STOP, XS_RESET_ANSWER, XS_COMMAND, XS_PASSWORD, XS_ACK, XS_READ, XS_WRITE };
struct CartEeprom
{
    u8 answer[4], writePw[8], readPw[8], data[112];
    u8 buf[8];
    u8 cs, rst, scl, sdaIn, sdaOut, state, shift, bit, byteIdx, command, pwOk, pad;
};
static CartEeprom s_ee;
static int s_eeDirty;

void naomi_cart_eeprom_set(const u8 *contents)
{
    memcpy(s_ee.answer, contents, 4);
    memcpy(s_ee.writePw, contents + 4, 8);
    memcpy(s_ee.readPw, contents + 12, 8);
    memcpy(s_ee.data, contents + 20, 112);
    s_eeDirty = 0;
}

void naomi_cart_eeprom_default(void)
{
    u8 c[132];
    static const u8 head[22] = {0x19, 0x00, 0xAA, 0x55, 0, 0, 0, 0, 0, 0, 0, 0, 'i', 'y', 'h', 'k', 't', 'm', 'h', 'm', 0xA1, 0x09};
    memcpy(c, head, sizeof(head));
    memset(c + 22, ' ', 132 - 16 - 22);
    memset(c + 132 - 16, '0', 16);
    naomi_cart_eeprom_set(c);
}

void naomi_cart_eeprom_export(u8 *out)
{
    memcpy(out, s_ee.answer, 4);
    memcpy(out + 4, s_ee.writePw, 8);
    memcpy(out + 12, s_ee.readPw, 8);
    memcpy(out + 20, s_ee.data, 112);
}

int naomi_cart_eeprom_take_dirty(void)
{
    int d = s_eeDirty;
    s_eeDirty = 0;
    return d;
}

static int ee_offset(void)
{
    u32 off = ((s_ee.command >> 1) & 15) * 8u + s_ee.byteIdx;
    return off < sizeof(s_ee.data) ? (int)off : -1;
}

static void ee_clock_rise(void)
{
    CartEeprom *e = &s_ee;
    switch (e->state)
    {
    case XS_COMMAND:
    case XS_PASSWORD:
    case XS_ACK:
    case XS_WRITE:
        if (e->bit < 8)
        {
            e->shift = (u8)((e->shift << 1) | e->sdaIn);
            e->bit++;
            return;
        }
        e->sdaOut = 0;
        if (e->state == XS_COMMAND)
        {
            e->command = e->shift;
            e->state = XS_PASSWORD;
        }
        else if (e->state == XS_PASSWORD)
        {
            e->buf[e->byteIdx++] = e->shift;
            if (e->byteIdx == 8)
            {
                e->pwOk = !memcmp(e->buf, (e->command & 0xE1) == 0x81 ? e->readPw : e->writePw, 8);
                e->state = XS_ACK;
                e->byteIdx = 0;
            }
        }
        else if (e->state == XS_ACK)
        {
            if (e->shift == 0x55)
            {
                if (!e->pwOk) e->sdaOut = 1;
                else if ((e->command & 0x81) == 0x81) e->state = XS_READ;
                else if ((e->command & 0x81) == 0x80) e->state = XS_WRITE;
            }
        }
        else
        {
            e->buf[e->byteIdx++] = e->shift;
            if (e->byteIdx == 8)
            {
                if (e->command == 0xFC) memcpy(e->writePw, e->buf, 8);
                else if (e->command == 0xFE) memcpy(e->readPw, e->buf, 8);
                else
                    for (e->byteIdx = 0; e->byteIdx < 8; e->byteIdx++)
                    {
                        int off = ee_offset();
                        if (off < 0) break;
                        e->data[off] = e->buf[e->byteIdx];
                    }
                s_eeDirty = 1;
                e->byteIdx = 0;
            }
        }
        e->bit = 0;
        e->shift = 0;
        return;
    case XS_READ:
        if (e->bit < 8)
        {
            if (e->bit == 0)
            {
                int off = ee_offset();
                e->shift = off >= 0 ? e->data[off] : 0;
            }
            e->sdaOut = (u8)(e->shift >> 7);
            e->shift <<= 1;
            e->bit++;
        }
        else
        {
            e->bit = 0;
            e->sdaOut = 0;
            if (!e->sdaIn) e->byteIdx++;
        }
        return;
    }
}

static void ee_write(u32 value)
{
    CartEeprom *e = &s_ee;
    u8 sda = value & 1, scl = (value >> 1) & 1, cs = (value >> 2) & 1, rst = (value >> 3) & 1;
    if (cs != e->cs)
    {
        e->state = XS_STOP;
        if (cs) e->sdaOut = 0;
        e->cs = cs;
    }
    if (!e->rst && rst && !cs)
    {
        e->state = XS_RESET_ANSWER;
        e->bit = e->byteIdx = 0;
    }
    e->rst = rst;
    if (!cs)
    {
        if (e->state == XS_RESET_ANSWER && e->scl && !scl)
        {
            if (!e->bit) e->shift = e->answer[e->byteIdx];
            e->sdaOut = e->shift & 1;
            e->shift >>= 1;
            if (++e->bit == 8)
            {
                e->bit = 0;
                e->byteIdx = (u8)((e->byteIdx + 1) & 3);
            }
        }
        else if (!e->scl && scl)
            ee_clock_rise();
    }
    e->scl = scl;
    if (!cs && e->scl && sda != e->sdaIn)
    {
        if (sda)
        {
            e->state = XS_STOP;
            e->sdaOut = 0;
        }
        else
        {
            if (e->state == XS_STOP) e->state = XS_COMMAND;
            e->bit = e->byteIdx = e->shift = 0;
            e->sdaOut = 0;
        }
    }
    e->sdaIn = sda;
}

static u32 ee_read(void)
{
    return (s_ee.cs ? 1u : s_ee.sdaOut) << 15;
}

void naomi_set_game(const char *setName)
{
    memset(s_game, 0, sizeof(s_game));
    if (setName) strncpy(s_game, setName, sizeof(s_game) - 1);
}

const char *naomi_game(void) { return s_game; }

void naomi_sram_export(u8 *out)
{
    mem_export_bytes(out, g_flash, NAOMI_SRAM_SIZE);
}

int naomi_sram_take_dirty(void)
{
    int d = s_sramDirty;
    s_sramDirty = 0;
    return d;
}

enum { ME_IDLE, ME_COMMAND, ME_READ, ME_WRITE, ME_WRITE_ALL };
struct MainEeprom
{
    u16 words[64];
    u32 shift;
    u8 cs, clk, dout, state, bits, addr, writable, dirty;
};
static MainEeprom s_me;

void naomi_reset(void)
{
    mie_reset();
    memset(&s_cartRegs, 0, sizeof(s_cartRegs));
    memset(s_cartRam, 0, sizeof(s_cartRam));
    crypt5881_reset(s_cartKey, crypt_source);
    s_ee.cs = s_ee.rst = s_ee.scl = s_ee.sdaIn = s_ee.sdaOut = 0;
    s_ee.state = XS_STOP;
    s_me.cs = s_me.clk = s_me.bits = s_me.writable = 0;
    s_me.state = ME_IDLE;
    s_me.dout = 1;
    s_ee.bit = s_ee.byteIdx = s_ee.shift = s_ee.command = s_ee.pwOk = 0;
    dimm_reset();
    s_fields = 0;
}

void naomi_vblank(void)
{
    if (s_cartBoard != NAOMI_BOARD_GDROM || !s_cartSize) return;
    if (++s_fields >= 60)
    {
        s_fields = 0;
        dimm_tick();
    }
}

static void cart_drop(void)
{
    free(s_cart);
    free(s_cartPages);
    free(s_cartPageSlot);
    s_cart = s_cartPages = NULL;
    s_cartPageSlot = NULL;
    s_cartReader = NULL;
    s_cartUser = NULL;
    s_cartSize = 0;
    s_cartKey = 0;
    s_cartId = 0;
}

void naomi_cart_insert(u8 *image, u32 size, int board)
{
    cart_drop();
    s_cart = image;
    s_cartSize = image ? size : 0;
    g_dimm_image_size = s_cartSize;
    s_cartBoard = board;
    memset(&s_cartRegs, 0, sizeof(s_cartRegs));
    memset(&s_ee, 0, sizeof(s_ee));
}

int naomi_cart_insert_reader(NaomiCartReader reader, void *user, u32 size, int board)
{
    u32 pages = (size + (1u << CART_PAGE_BITS) - 1) >> CART_PAGE_BITS, i;
    cart_drop();
    s_cartPages = (u8 *)malloc(CART_PAGES << CART_PAGE_BITS);
    s_cartPageSlot = (u16 *)malloc(pages * sizeof(u16));
    if (!reader || !size || !s_cartPages || !s_cartPageSlot)
    {
        cart_drop();
        return -1;
    }
    for (i = 0; i < pages; i++) s_cartPageSlot[i] = 0xFFFF;
    for (i = 0; i < CART_PAGES; i++) s_cartSlotPage[i] = ~0u;
    s_cartNextSlot = 0;
    s_cartReader = reader;
    s_cartUser = user;
    s_cartSize = size;
    g_dimm_image_size = size;
    s_cartBoard = board;
    memset(&s_cartRegs, 0, sizeof(s_cartRegs));
    memset(&s_ee, 0, sizeof(s_ee));
    return 0;
}

int naomi_cart_present(void) { return s_cartSize != 0; }
u32 naomi_cart_size(void) { return s_cartSize; }

void naomi_cart_set_key(u32 key)
{
    s_cartKey = key;
    crypt5881_reset(key, crypt_source);
    if (s_cartBoard == NAOMI_BOARD_M4) m4_set_key(key);
}

void naomi_cart_set_id(u32 id) { s_cartId = id; }

static inline const u8 *cart_bytes(u32 off)
{
    u32 page = off >> CART_PAGE_BITS, slot;
    if (s_cart) return s_cart + off;
    slot = s_cartPageSlot[page];
    if (slot == 0xFFFF)
    {
        u32 at = page << CART_PAGE_BITS, len = s_cartSize - at;
        slot = s_cartNextSlot;
        s_cartNextSlot = (s_cartNextSlot + 1) % CART_PAGES;
        if (s_cartSlotPage[slot] != ~0u) s_cartPageSlot[s_cartSlotPage[slot]] = 0xFFFF;
        s_cartSlotPage[slot] = page;
        s_cartPageSlot[page] = (u16)slot;
        if (len > (1u << CART_PAGE_BITS)) len = 1u << CART_PAGE_BITS;
        if (s_cartReader(s_cartUser, at, s_cartPages + (slot << CART_PAGE_BITS), len) != 0)
        {
            memset(s_cartPages + (slot << CART_PAGE_BITS), 0xFF, 1u << CART_PAGE_BITS);
            LOG_ERROR("[naomi] cannot read the cartridge image at %08X", at);
        }
    }
    return s_cartPages + (slot << CART_PAGE_BITS) + (off & ((1u << CART_PAGE_BITS) - 1));
}

u16 naomi_cart_word(u32 wordIndex)
{
    const u8 *p;
    if ((u64)wordIndex * 2 + 1 >= s_cartSize) return 0xFFFF;
    p = cart_bytes(wordIndex * 2);
    return (u16)(p[0] | (p[1] << 8));
}

static u32 cart_map(u32 addr)
{
    u32 off;
    if (s_cartBoard == NAOMI_BOARD_M2 && !(s_cartRegs.romOffset & 0x20000000u))
        off = (addr & 0x103FFFFFu) | ((addr & 0x07C00000u) << 1);
    else if (s_cartBoard == NAOMI_BOARD_GDROM)
        off = addr & (dimm_memory_size(s_cartSize) - 1);
    else
        off = addr & 0x1FFFFFFFu;
    return off < s_cartSize ? off : ~0u;
}

static u8 cart_byte(u32 off)
{
    return off < s_cartSize ? *cart_bytes(off) : 0xFF;
}

static u16 crypt_source(u32 addr)
{
    if ((addr & 0xFFFF0000u) == 0x01000000u)
    {
        u32 at = (addr & 0x7FFFu) * 2;
        return (u16)((s_cartRam[at] << 8) | s_cartRam[at + 1]);
    }
    addr &= 0x7FFFFFFFu;
    if (addr * 2 + 1 >= s_cartSize) return 0xFFFF;
    {
        const u8 *p = cart_bytes(addr * 2);
        return (u16)((p[0] << 8) | p[1]);
    }
}

static u8 header_byte(u32 base, int m4, u32 off)
{
    u32 i;
    u16 w = 0;
    if (!m4) return cart_byte(base + off);
    m4_start(0, cart_byte);
    for (i = 0; i <= off / 2; i++)
    {
        w = m4_word();
        m4_advance();
    }
    return (u8)(off & 1 ? w >> 8 : w);
}

static int header_place(u32 *base, int *m4)
{
    char name[7];
    u32 i;
    *base = 0;
    *m4 = 0;
    if (!s_cartSize || s_cartSize < 0x500) return -1;
    if (s_cartBoard == NAOMI_BOARD_M2 && (cart_byte(0x30) == 0 || (cart_byte(0x30) == 0xFF && cart_byte(0x31) == 0xFF)))
        *base = 0x800000;
    for (i = 0; i < 6; i++) name[i] = (char)cart_byte(*base + i);
    name[6] = 0;
    if (memcmp(name, "NAOMI", 5) && memcmp(name, "Naomi2", 6))
    {
        if (s_cartBoard != NAOMI_BOARD_M4) return -1;
        *m4 = 1;
        for (i = 0; i < 6; i++) name[i] = (char)header_byte(0, 1, i);
        if (memcmp(name, "NAOMI", 5) && memcmp(name, "Naomi2", 6)) return -1;
    }
    return 0;
}

int naomi_cart_header_copy(u8 *out, u32 len)
{
    u32 base, i;
    int m4;
    if (header_place(&base, &m4) != 0) return -1;
    if (!m4)
    {
        for (i = 0; i < len; i++) out[i] = cart_byte(base + i);
        return 0;
    }
    m4_start(0, cart_byte);
    for (i = 0; i < len; i += 2)
    {
        u16 w = m4_word();
        m4_advance();
        out[i] = (u8)w;
        if (i + 1 < len) out[i + 1] = (u8)(w >> 8);
    }
    return 0;
}

int naomi_cart_header(NaomiHeaderInfo *out)
{
    static const u32 COUNTRY = 0x428;
    u32 base, i;
    int m4;
    if (header_place(&base, &m4) != 0) return -1;
    out->regions = header_byte(base, m4, COUNTRY);
    out->players = header_byte(base, m4, COUNTRY + 1);
    out->vertical = header_byte(base, m4, COUNTRY + 3);
    for (i = 0; i < 32; i++)
    {
        u8 c = header_byte(base, m4, 0x30 + i);
        out->title[i] = (char)(c >= 0x20 && c < 0x7F ? c : ' ');
    }
    out->title[32] = 0;
    for (i = 32; i > 0 && out->title[i - 1] == ' '; i--) out->title[i - 1] = 0;
    return 0;
}

static u16 cart_read16(u32 addr)
{
    u32 off;
    if (addr & 0x40000000u)
    {
        if (s_cartBoard == NAOMI_BOARD_M2 && (addr & 0x1FFFFFFFu) == 0x0001FFFEu) return crypt5881_read();
        if (s_cartLogs < 8)
        {
            s_cartLogs++;
            LOG_WARN("[naomi] read from the cartridge's protection device at %08X", addr);
        }
        return 0xFFFF;
    }
    off = cart_map(addr);
    if (off == ~0u || off + 1 >= s_cartSize) return s_cartBoard == NAOMI_BOARD_M4 || s_cartBoard == NAOMI_BOARD_GDROM ? 0 : 0xFFFF;
    {
        const u8 *p = cart_bytes(off & ~1u);
        return (u16)(p[0] | (p[1] << 8));
    }
}

u32 naomi_cart_dma(u32 dst, u32 len)
{
    u32 done = 0;
    CartRegs *r = &s_cartRegs;
    if (!s_cartSize) return 0;
    if (!r->dmaReady)
    {
        r->dmaAddr = r->dmaOffset & 0x7FFFFFFFu;
        r->dmaReady = 1;
        r->dmaStream = CART_STREAM_ROM;
        if (s_cartBoard == NAOMI_BOARD_M1 && !(r->dmaOffset & 0x20000000u))
        {
            m1_start(s_cartKey, r->dmaOffset & 0x1FFFFFFFu, cart_byte);
            r->dmaStream = CART_STREAM_M1;
        }
        else if (s_cartBoard == NAOMI_BOARD_M4 && (r->romOffset & 0x40000000u))
        {
            m4_start(r->dmaOffset & 0x1FFFFFFEu, cart_byte);
            r->dmaStream = CART_STREAM_M4;
        }
    }
    for (; done + 4 <= len; done += 4)
    {
        u32 v;
        if (r->dmaStream == CART_STREAM_M1)
        {
            v = m1_next();
            v |= (u32)m1_next() << 8;
            v |= (u32)m1_next() << 16;
            v |= (u32)m1_next() << 24;
        }
        else if (r->dmaStream == CART_STREAM_M4)
        {
            v = m4_word();
            m4_advance();
            v |= (u32)m4_word() << 16;
            m4_advance();
        }
        else
        {
            v = cart_read16(r->dmaAddr) | ((u32)cart_read16(r->dmaAddr + 2) << 16);
            if (r->dmaOffset & 0x80000000u) r->dmaAddr += 4;
        }
        mem_write32(dst + done, v);
    }
    return done;
}

u32 naomi_sram_read(u32 addr, int size)
{
    u32 off = addr - 0x00200000u;
    if (off >= NAOMI_SRAM_SIZE) return 0;
    if (size == 4) return buf_r32(g_flash, off & ~3u);
    if (size == 2) return buf_r16(g_flash, off & ~1u);
    return buf_r8(g_flash, off);
}

void naomi_sram_write(u32 addr, u32 value, int size)
{
    u32 off = addr - 0x00200000u;
    if (off >= NAOMI_SRAM_SIZE) return;
    if (naomi_sram_read(addr, size) != (size == 4 ? value : size == 2 ? (value & 0xFFFFu) : (value & 0xFFu))) s_sramDirty = 1;
    if (size == 4) buf_w32(g_flash, off & ~3u, value);
    else if (size == 2) buf_w16(g_flash, off & ~1u, (u16)value);
    else buf_w8(g_flash, off, (u8)value);
}

u32 naomi_board_read(u32 addr, int size)
{
    if (!s_cartSize && (addr == 0x005F7050u || addr == 0x005F7054u)) return 1;
    if (s_cartBoard == NAOMI_BOARD_GDROM && s_cartSize)
    {
        u32 v;
        if (dimm_register_read(addr, &v)) return v;
    }
    if (s_cartSize && (addr & 0xFF) == 0x7C) return ee_read();
    if (s_cartBoard == NAOMI_BOARD_M1 && s_cartSize && (addr & 0xFF) == 0x14) return s_cartId & 0xFFFF;
    if (s_cartBoard == NAOMI_BOARD_M4 && s_cartSize && (addr & 0xFF) == 0x34) return s_cartId & 0xFF80;
    if (s_cartSize && (addr & 0xFF) == 0x08)
    {
        CartRegs *r = &s_cartRegs;
        u16 v;
        if (!r->pioReady)
        {
            r->pioAddr = r->romOffset;
            r->pioReady = 1;
            r->pioStream = CART_STREAM_ROM;
            if (s_cartBoard == NAOMI_BOARD_M4 && (r->romOffset & 0x40000000u))
            {
                m4_start(r->romOffset & 0x1FFFFFFEu, cart_byte);
                r->pioStream = CART_STREAM_M4;
            }
        }
        if (s_cartBoard == NAOMI_BOARD_M4 && r->cfi && ((r->pioAddr >> 26) & 7) < (s_cartId & 0x7F))
            v = m4_cfi_word(r->pioAddr & 0xFFFF);
        else if (r->pioStream == CART_STREAM_M4)
        {
            v = m4_word();
            if (r->romOffset & 0x80000000u) m4_advance();
            return v;
        }
        else
            v = cart_read16(r->pioAddr);
        if (r->romOffset & 0x80000000u) r->pioAddr = (r->pioAddr & 0xF0000000u) | ((r->pioAddr + 2) & 0x0FFFFFFFu);
        return v;
    }
    return size == 1 ? 0xFFu : 0xFFFFu;
}

void naomi_board_write(u32 addr, u32 value, int size)
{
    CartRegs *r = &s_cartRegs;
    (void)size;
    value &= 0xFFFF;
    if (s_cartBoard == NAOMI_BOARD_GDROM && s_cartSize && dimm_register_write(addr, value)) return;
    switch (addr & 0xFF)
    {
    case 0x00: r->romOffset = (r->romOffset & 0xFFFFu) | (value << 16); r->pioReady = 0; return;
    case 0x04: r->romOffset = (r->romOffset & 0xFFFF0000u) | value; r->pioReady = 0; return;
    case 0x0C: r->dmaOffset = (r->dmaOffset & 0xFFFFu) | (value << 16); r->dmaReady = 0; return;
    case 0x10: r->dmaOffset = (r->dmaOffset & 0xFFFF0000u) | value; r->dmaReady = 0; return;
    case 0x14: r->dmaCount = value; return;
    case 0x78: if (s_cartSize) ee_write(value); return;
    case 0x08:
        if (s_cartBoard == NAOMI_BOARD_M2 && (r->romOffset & 0x40000000u))
        {
            u32 at = r->romOffset;
            if (at & 0x00020000u)
            {
                at &= CART_RAM_SIZE - 2;
                s_cartRam[at] = (u8)value;
                s_cartRam[at + 1] = (u8)(value >> 8);
            }
            else if ((at & 0x1FFFFu) == 0x1FFF8u) crypt5881_set_addr_low((u16)value);
            else if ((at & 0x1FFFFu) == 0x1FFFAu) crypt5881_set_addr_high((u16)value);
            else if ((at & 0x1FFFFu) == 0x1FFFCu) crypt5881_set_subkey((u16)value);
            else if (s_cartLogs < 8)
            {
                s_cartLogs++;
                LOG_WARN("[naomi] cartridge write %04X at %08X", value, at);
            }
        }
        else if (s_cartBoard == NAOMI_BOARD_M4)
        {
            if ((r->romOffset & 0xFFFF) == 0x00AA && value == 0x98) r->cfi = 1;
            if ((r->romOffset & 0xFFFF) == 0x0000 && value == 0xF0) r->cfi = 0;
        }
        else if (s_cartLogs < 8)
        {
            s_cartLogs++;
            LOG_WARN("[naomi] cartridge write %04X at %08X", value, r->romOffset);
        }
        if (r->romOffset & 0x80000000u) r->romOffset += 2;
        return;
    }
}

u32 naomi_g2ext_read(u32 addr, int size)
{
    u32 w = ((addr & 0x00FFFFFFu) | 0x01000000u) >> 16;
    if (size == 4) return w | (w << 16);
    if (size == 2) return w;
    return (addr & 1) ? (w >> 8) : (w & 0xFFu);
}

void naomi_g2ext_write(u32 addr, u32 value, int size)
{
    (void)addr;
    (void)value;
    (void)size;
}

void naomi_main_eeprom_set(const u8 *contents)
{
    int i;
    for (i = 0; i < 64; i++) s_me.words[i] = (u16)((contents[i * 2] << 8) | contents[i * 2 + 1]);
}

void naomi_main_eeprom_export(u8 *out)
{
    int i;
    for (i = 0; i < 64; i++)
    {
        out[i * 2] = (u8)(s_me.words[i] >> 8);
        out[i * 2 + 1] = (u8)s_me.words[i];
    }
}

int naomi_main_eeprom_take_dirty(void)
{
    int d = s_me.dirty;
    s_me.dirty = 0;
    return d;
}

static void me_clock(u32 din)
{
    MainEeprom *e = &s_me;
    switch (e->state)
    {
    case ME_IDLE:
        if (!din) return;
        e->state = ME_COMMAND;
        e->shift = 0;
        e->bits = 0;
        return;
    case ME_COMMAND:
    {
        u32 op;
        e->shift = (e->shift << 1) | din;
        if (++e->bits < 8) return;
        op = (e->shift >> 6) & 3;
        e->addr = (u8)(e->shift & 63);
        e->shift = 0;
        e->bits = 0;
        e->state = ME_IDLE;
        if (op == 2)
        {
            e->state = ME_READ;
            e->dout = 0;
        }
        else if (op == 1)
            e->state = ME_WRITE;
        else if (op == 3)
        {
            if (e->writable)
            {
                e->words[e->addr] = 0xFFFF;
                e->dirty = 1;
            }
        }
        else
            switch (e->addr >> 4)
            {
            case 3: e->writable = 1; break;
            case 0: e->writable = 0; break;
            case 2:
                if (e->writable)
                {
                    memset(e->words, 0xFF, sizeof(e->words));
                    e->dirty = 1;
                }
                break;
            case 1: e->state = ME_WRITE_ALL; break;
            }
        return;
    }
    case ME_READ:
        e->dout = (u8)((e->words[e->addr] >> (15 - e->bits)) & 1);
        if (++e->bits == 16)
        {
            e->bits = 0;
            e->addr = (u8)((e->addr + 1) & 63);
        }
        return;
    case ME_WRITE:
    case ME_WRITE_ALL:
        e->shift = (e->shift << 1) | din;
        if (++e->bits < 16) return;
        if (e->writable)
        {
            int i;
            if (e->state == ME_WRITE_ALL)
                for (i = 0; i < 64; i++) e->words[i] = (u16)e->shift;
            else
                e->words[e->addr] = (u16)e->shift;
            e->dirty = 1;
        }
        e->state = ME_IDLE;
        e->dout = 1;
        return;
    }
}

u16 naomi_pdtra_read(void)
{
    return (u16)((s_me.cs ? s_me.dout : 1) << 4);
}

void naomi_pdtra_write(u16 value)
{
    MainEeprom *e = &s_me;
    u8 cs = (value >> 5) & 1, clk = (value >> 2) & 1;
    if (!cs)
    {
        e->state = ME_IDLE;
        e->dout = 1;
    }
    else if (clk && !e->clk)
        me_clock((value >> 3) & 1);
    e->cs = cs;
    e->clk = clk;
}

void naomi_state(StateIO *io)
{
    state_tag(io, "NAOM");
    STATE(io, s_cartRegs);
    STATE(io, s_ee);
    STATE(io, s_me);
    STATE(io, s_cartRam);
    crypt5881_state(io);
    m1m4_state(io, cart_byte);
    mie_state(io);
    if (s_cartBoard == NAOMI_BOARD_GDROM)
    {
        dimm_state(io);
        STATE(io, s_fields);
    }
}
