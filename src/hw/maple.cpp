// HarissaDC - Dreamcast emulator for the Xbox 360
// Copyright (C) 2026 Mohamed Aymen
// SPDX-License-Identifier: GPL-2.0-only
#include "maple.h"

#include <string.h>

#include "holly.h"
#include "mic.h"
#include "mie_jvs.h"
#include "pvr.h"
#include "../core/log.h"
#include "../core/sched.h"
#include "../core/state.h"
#include "../mem/mem.h"

#define MAPLE_CMD_DEVICE_REQUEST 1
#define MAPLE_CMD_ALL_STATUS     2
#define MAPLE_CMD_RESET          3
#define MAPLE_CMD_SHUTDOWN       4
#define MAPLE_CMD_GET_CONDITION  9
#define MAPLE_CMD_GET_MEDIA_INFO 10
#define MAPLE_CMD_BLOCK_READ     11
#define MAPLE_CMD_BLOCK_WRITE    12
#define MAPLE_CMD_GET_LAST_ERROR 13
#define MAPLE_CMD_SET_CONDITION  14
#define MAPLE_CMD_MIC_CONTROL    15
#define MAPLE_RESP_DEVICE_INFO   5
#define MAPLE_RESP_ALL_STATUS    6
#define MAPLE_RESP_ACK           7
#define MAPLE_RESP_DATA          8
#define MAPLE_RESP_UNKNOWN_CMD   0xFD
#define MAPLE_RESP_FILE_ERROR    0xFB
#define MAPLE_RESP_UNKNOWN_FUNC  0xFE
#define MAPLE_FUNC_CONTROLLER    0x01000000u
#define MAPLE_FUNC_STORAGE       0x02000000u
#define MAPLE_FUNC_LCD           0x04000000u
#define MAPLE_FUNC_CLOCK         0x08000000u
#define MAPLE_FUNC_MICROPHONE    0x10000000u
#define MAPLE_FUNC_VIBRATION     0x00010000u
#define MAPLE_FUNC_LIGHT_GUN     0x80000000u
#define MAPLE_FUNC_KEYBOARD      0x40000000u

#define VMU_BLOCKS     256
#define VMU_ROOT       255
#define VMU_FAT        254
#define VMU_DIR        253
#define VMU_DIR_BLOCKS 13
#define VMU_USER       200
#define FAT_FREE       0xFFFCu
#define FAT_END        0xFFFAu

static MaplePad s_pads[4];
static int s_evDone;
static u32 s_logged;
static u8 s_vmu[VMU_CARDS][VMU_SIZE];
static int s_vmuDirty[VMU_CARDS];
static int s_vmuPlugged[VMU_CARDS] = { 1 };
static u8 s_lcd[VMU_CARDS][VMU_LCD_BYTES];
static volatile int s_lcdShown[VMU_CARDS];
static volatile u32 s_lcdNumber[VMU_CARDS] = { 1, 1, 1, 1 };

static void lcd_new_picture(int card)
{
    s_lcdNumber[card] += 1 + (s_lcdNumber[card] + 1 == 0);
    s_lcdShown[card] = 1;
}
static u8 s_vmuFromState[VMU_SIZE];
static int s_vmuStateLoaded;

struct Rumble
{
    u32 vibset;
    u8 ast;
    int pending;
    float power;
    u32 ms;
};
static Rumble s_rumble[4];
static int s_rumblePlugged = 1;
static int s_micPlugged, s_micGain, s_micSeen;
static int s_kbPort = -1, s_kbSeen;
static u8 s_kbModifiers, s_kbKeys[6];

void maple_set_keyboard_port(int port)
{
    s_kbPort = port >= 0 && port < 4 ? port : -1;
}

int maple_keyboard_port(void)
{
    return s_kbPort;
}

int maple_controller1_port(void)
{
    return s_kbPort == 0 ? 2 : 0;
}

void maple_set_keyboard_keys(u8 modifiers, const u8 keys[6])
{
    s_kbModifiers = modifiers;
    memcpy(s_kbKeys, keys, 6);
}

static unsigned us_key(char ch)
{
    static const char unshifted[] = "1234567890\0\0\0\0\0-=[]\\\0;'`,./", shifted[] = "!@#$%^&*()\0\0\0\0\0_+{}|\0:\"~<>?";
    int i;
    if (ch >= 'a' && ch <= 'z') return 0x04u + (unsigned)(ch - 'a');
    if (ch == ' ') return 0x2Cu;
    for (i = 0; i < (int)sizeof(unshifted) - 1; i++)
    {
        if (unshifted[i] && unshifted[i] == ch) return 0x1Eu + (unsigned)i;
        if (shifted[i] && shifted[i] == ch) return (0x1Eu + (unsigned)i) | 0x100u;
    }
    return 0;
}

static const struct { u8 hid; char normal, shift, altgr; } s_azerty[] = {
    { 0x14, 'a', 0, 0 }, { 0x1A, 'z', 0, 0 }, { 0x04, 'q', 0, 0 }, { 0x1D, 'w', 0, 0 }, { 0x33, 'm', 0, 0 },
    { 0x1E, '&', '1', 0 }, { 0x1F, 0, '2', '~' }, { 0x20, '"', '3', '#' }, { 0x21, '\'', '4', '{' },
    { 0x22, '(', '5', '[' }, { 0x23, '-', '6', '|' }, { 0x24, 0, '7', '`' }, { 0x25, '_', '8', '\\' },
    { 0x26, 0, '9', '^' }, { 0x27, 0, '0', '@' }, { 0x2D, ')', 0, ']' }, { 0x2E, '=', '+', '}' },
    { 0x2F, '^', 0, 0 }, { 0x30, '$', 0, 0 }, { 0x31, '*', 0, 0 }, { 0x32, '*', 0, 0 }, { 0x34, 0, '%', 0 },
    { 0x35, 0, 0, 0 }, { 0x10, ',', '?', 0 }, { 0x36, ';', '.', 0 }, { 0x37, ':', '/', 0 }, { 0x38, '!', 0, 0 },
    { 0x64, '<', '>', 0 },
};

void maple_keyboard_from_layout(int layout, u8 *modifiers, u8 keys[6])
{
    u8 in[6], mods = *modifiers;
    int shift = (mods & (DC_KB_LSHIFT | DC_KB_RSHIFT)) != 0, altGr = (mods & DC_KB_RALT) != 0, outShift = -1, i, n = 0;
    if (layout != MAPLE_KB_AZERTY) return;
    memcpy(in, keys, 6);
    memset(keys, 0, 6);
    for (i = 0; i < 6; i++)
    {
        u8 k = in[i];
        unsigned code = k;
        int e;
        if (!k) continue;
        for (e = 0; e < (int)(sizeof(s_azerty) / sizeof(s_azerty[0])); e++)
            if (s_azerty[e].hid == k) break;
        if (e < (int)(sizeof(s_azerty) / sizeof(s_azerty[0])))
        {
            char normal = s_azerty[e].normal;
            if (normal >= 'a' && normal <= 'z')
                code = us_key(normal);
            else
            {
                char ch = altGr ? s_azerty[e].altgr : shift ? s_azerty[e].shift : normal;
                code = ch ? us_key(ch) : 0;
                if (!code) continue;
                outShift = (code & 0x100u) != 0;
            }
        }
        keys[n++] = (u8)code;
    }
    if (altGr) mods &= (u8)~DC_KB_RALT;
    if (outShift >= 0)
        mods = (u8)((mods & ~(DC_KB_LSHIFT | DC_KB_RSHIFT)) | (outShift ? (mods & DC_KB_RSHIFT ? DC_KB_RSHIFT : DC_KB_LSHIFT) : 0));
    *modifiers = mods;
}

void maple_set_pad(int port, const MaplePad *pad)
{
    if (port >= 0 && port < 4) s_pads[port] = *pad;
}

static void write_string(u32 addr, const char *s, u32 len)
{
    u32 i, n = (u32)strlen(s);
    for (i = 0; i < len; i++) mem_write8(addr + i, (u8)(i < n ? s[i] : ' '));
}

static u32 response(u32 recv, u32 code, u32 to, u32 from, u32 words)
{
    mem_write32(recv, code | (to << 8) | (from << 16) | (words << 24));
    return recv + 4;
}

static void controller_info(u32 data)
{
    mem_write32(data + 0, MAPLE_FUNC_CONTROLLER);
    mem_write32(data + 4, 0xFE060F00u);
    mem_write32(data + 8, 0);
    mem_write32(data + 12, 0);
    mem_write8(data + 16, 0xFF);
    mem_write8(data + 17, 0);
    write_string(data + 18, "Dreamcast Controller", 30);
    write_string(data + 48, "Produced By or Under License From SEGA ENTERPRISES,LTD.", 60);
    mem_write16(data + 108, 0x01AE);
    mem_write16(data + 110, 0x01F4);
}

static void gun_info(u32 data)
{
    mem_write32(data + 0, MAPLE_FUNC_LIGHT_GUN | MAPLE_FUNC_CONTROLLER);
    mem_write32(data + 4, 0);
    mem_write32(data + 8, 0xFE000000u);
    mem_write32(data + 12, 0);
    mem_write8(data + 16, 0xFF);
    mem_write8(data + 17, 0);
    write_string(data + 18, "Dreamcast Gun", 30);
    write_string(data + 48, "Produced By or Under License From SEGA ENTERPRISES,LTD.", 60);
    mem_write16(data + 108, 0x0069);
    mem_write16(data + 110, 0x0120);
}

static void put16(u8 *p, u32 v)
{
    p[0] = (u8)v;
    p[1] = (u8)(v >> 8);
}

void maple_vmu_format(u8 *out)
{
    u8 *root = out + VMU_ROOT * 512, *fat = out + VMU_FAT * 512;
    u32 i;
    memset(out, 0, VMU_SIZE);
    memset(root, 0x55, 16);
    root[0x10] = 1;
    root[0x11] = 0xFF; root[0x12] = 0xC0; root[0x13] = 0x80; root[0x14] = 0xFF;
    root[0x30] = 0x20; root[0x31] = 0x00; root[0x32] = 0x01; root[0x33] = 0x01;
    put16(root + 0x46, VMU_FAT);
    put16(root + 0x48, 1);
    put16(root + 0x4A, VMU_DIR);
    put16(root + 0x4C, VMU_DIR_BLOCKS);
    put16(root + 0x4E, 0);
    put16(root + 0x50, VMU_USER);
    for (i = 0; i < VMU_BLOCKS; i++) put16(fat + i * 2, FAT_FREE);
    for (i = VMU_DIR; i > VMU_DIR - VMU_DIR_BLOCKS + 1; i--) put16(fat + i * 2, i - 1);
    put16(fat + (VMU_DIR - VMU_DIR_BLOCKS + 1) * 2, FAT_END);
    put16(fat + VMU_FAT * 2, FAT_END);
    put16(fat + VMU_ROOT * 2, FAT_END);
}

u8 *maple_vmu_image_of(int card)
{
    return s_vmu[card];
}

void maple_vmu_load_of(int card, const u8 *data)
{
    if (data) memcpy(s_vmu[card], data, VMU_SIZE);
    else maple_vmu_format(s_vmu[card]);
    s_vmuDirty[card] = 0;
}

u8 *maple_vmu_image(void) { return maple_vmu_image_of(0); }
void maple_vmu_load(const u8 *data) { maple_vmu_load_of(0, data); }

void maple_vmu_plug(int card, int plugged)
{
    if (card < 1 || card >= VMU_CARDS) return;
    s_vmuPlugged[card] = plugged != 0;
    if (!plugged) s_lcdShown[card] = 0;
}

int maple_vmu_plugged(int card)
{
    return card >= 0 && card < VMU_CARDS && s_vmuPlugged[card];
}

static int vmu_card_of_port(int port)
{
    int c1 = maple_controller1_port();
    if (port == c1) return 0;
    if (port >= 1 && port < VMU_CARDS && s_vmuPlugged[port]) return port;
    return -1;
}

void maple_vmu_lcd_set(int card, const u8 *sent)
{
    u32 i;
    for (i = 0; i < VMU_LCD_BYTES; i++)
    {
        u32 b = sent[i];
        b = ((b & 0x0F) << 4) | ((b & 0xF0) >> 4);
        b = ((b & 0x33) << 2) | ((b & 0xCC) >> 2);
        b = ((b & 0x55) << 1) | ((b & 0xAA) >> 1);
        s_lcd[card][VMU_LCD_BYTES - 1 - i] = (u8)b;
    }
    lcd_new_picture(card);
}

u32 maple_vmu_lcd(int card, u8 *out)
{
    if (card < 0 || card >= VMU_CARDS || !s_lcdShown[card]) return 0;
    memcpy(out, s_lcd[card], VMU_LCD_BYTES);
    return s_lcdNumber[card];
}

void maple_vmu_lcd_state(StateIO *io, int present)
{
    int c;
    if (io->loading && !present)
    {
        memset(s_lcd, 0, sizeof(s_lcd));
        for (c = 0; c < VMU_CARDS; c++) s_lcdShown[c] = 0;
        return;
    }
    state_tag(io, "LCD ");
    for (c = 0; c < VMU_CARDS; c++)
    {
        u32 shown = s_lcdShown[c];
        STATE(io, shown);
        state_io(io, s_lcd[c], VMU_LCD_BYTES);
        if (io->loading && !io->error)
        {
            if (shown) lcd_new_picture(c);
            else s_lcdShown[c] = 0;
        }
    }
}

int maple_vmu_take_dirty_of(int card)
{
    int d = s_vmuDirty[card];
    s_vmuDirty[card] = 0;
    return d;
}

int maple_vmu_take_dirty(void) { return maple_vmu_take_dirty_of(0); }

void maple_vmu_state(StateIO *io)
{
    state_tag(io, "VMU ");
    if (!io->loading)
    {
        state_io(io, s_vmu[0], VMU_SIZE);
        return;
    }
    state_io(io, s_vmuFromState, VMU_SIZE);
    s_vmuStateLoaded = !io->error;
}

const u8 *maple_vmu_take_state_card(void)
{
    if (!s_vmuStateLoaded) return NULL;
    s_vmuStateLoaded = 0;
    return s_vmuFromState;
}

static u32 get16(const u8 *p)
{
    return (u32)p[0] | ((u32)p[1] << 8);
}

static void vmu_name_key(const u8 *in, u32 n, char *out, u32 outSize)
{
    u32 i, k = 0;
    for (i = 0; i < n && in[i] && k + 1 < outSize; i++)
    {
        u8 c = in[i];
        if (c >= 'a' && c <= 'z') c = (u8)(c - 32);
        if ((c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9')) out[k++] = (char)c;
    }
    out[k] = 0;
}

static int vmu_desc_matches(const u8 *desc, u32 n, const char *titleKey)
{
    char key[48];
    u32 kl, tl = (u32)strlen(titleKey);
    vmu_name_key(desc, n, key, sizeof(key));
    kl = (u32)strlen(key);
    if (tl < 6 || kl < 6) return 0;
    if (strstr(key, titleKey)) return 1;
    return kl >= 8 && strstr(titleKey, key) != NULL;
}

int maple_vmu_copy_game_files(const u8 *from, u8 *to, const char *title)
{
    const u8 *froot = from + VMU_ROOT * 512, *ffat = from + VMU_FAT * 512;
    u8 *tfat = to + VMU_FAT * 512;
    char titleKey[48];
    u32 d, e, copied = 0;
    if (memcmp(froot, "\x55\x55\x55\x55\x55\x55\x55\x55\x55\x55\x55\x55\x55\x55\x55\x55", 16)) return 0;
    if (get16(froot + 0x46) != VMU_FAT || get16(froot + 0x4A) != VMU_DIR || get16(froot + 0x4C) != VMU_DIR_BLOCKS) return 0;
    vmu_name_key((const u8 *)title, 128, titleKey, sizeof(titleKey));
    for (d = 0; d < VMU_DIR_BLOCKS; d++)
        for (e = 0; e < 16; e++)
        {
            const u8 *ent = from + (VMU_DIR - d) * 512 + e * 32;
            u32 chain[VMU_USER], n = 0, b, hdr, i, slot = 0;
            u8 *dst = NULL;
            if (ent[0] != 0x33 && ent[0] != 0xCC) continue;
            for (b = get16(ent + 2); b < VMU_USER && n < VMU_USER; b = get16(ffat + b * 2)) chain[n++] = b;
            if (b != FAT_END || n == 0 || n != get16(ent + 0x18)) continue;
            hdr = get16(ent + 0x1A);
            if (hdr >= n) continue;
            {
                const u8 *h = from + chain[hdr] * 512;
                if (!vmu_desc_matches(h, 16, titleKey) && !vmu_desc_matches(h + 0x10, 32, titleKey) &&
                    !vmu_desc_matches(h + 0x30, 16, titleKey))
                    continue;
            }
            for (i = 0; i < n && get16(tfat + chain[i] * 2) == FAT_FREE; i++) {}
            if (i < n) continue;
            for (slot = 0; slot < VMU_DIR_BLOCKS * 16; slot++)
            {
                dst = to + (VMU_DIR - slot / 16) * 512 + (slot % 16) * 32;
                if (dst[0] != 0x33 && dst[0] != 0xCC) break;
            }
            if (slot == VMU_DIR_BLOCKS * 16) return (int)copied;
            for (i = 0; i < n; i++)
            {
                memcpy(to + chain[i] * 512, from + chain[i] * 512, 512);
                put16(tfat + chain[i] * 2, i + 1 < n ? chain[i + 1] : FAT_END);
            }
            memcpy(dst, ent, 32);
            copied++;
        }
    return (int)copied;
}

static void vmu_info(u32 data)
{
    mem_write32(data + 0, MAPLE_FUNC_STORAGE | MAPLE_FUNC_LCD | MAPLE_FUNC_CLOCK);
    mem_write32(data + 4, 0x403F7E7Eu);
    mem_write32(data + 8, 0x00100500u);
    mem_write32(data + 12, 0x00410F00u);
    mem_write8(data + 16, 0xFF);
    mem_write8(data + 17, 0);
    write_string(data + 18, "Visual Memory", 30);
    write_string(data + 48, "Produced By or Under License From SEGA ENTERPRISES,LTD.", 60);
    mem_write16(data + 108, 0x007C);
    mem_write16(data + 110, 0x0082);
}

static u32 vmu_location(u32 word, u32 *phase)
{
    u32 be = (word >> 24) | ((word >> 8) & 0xFF00u) | ((word << 8) & 0xFF0000u) | (word << 24);
    *phase = (be >> 16) & 0xFF;
    return be & 0xFFFF;
}

static int vmu_command(int port, int card, u32 cmd, u32 from, u32 dataAddr, u32 words, u32 recv)
{
    u32 self = (u32)(port << 6) | 0x01, func = words ? mem_read32(dataAddr) : 0, d, i;
    LOG_DEBUG("[maple] VMU command %u function %08X, %u words, location %08X", cmd, func, words, words > 1 ? mem_read32(dataAddr + 4) : 0);
    switch (cmd)
    {
    case MAPLE_CMD_DEVICE_REQUEST:
    case MAPLE_CMD_ALL_STATUS:
        vmu_info(response(recv, cmd == MAPLE_CMD_DEVICE_REQUEST ? MAPLE_RESP_DEVICE_INFO : MAPLE_RESP_ALL_STATUS, from, self, 28));
        return 1;
    case MAPLE_CMD_RESET:
    case MAPLE_CMD_SHUTDOWN:
    case MAPLE_CMD_SET_CONDITION:
    case MAPLE_CMD_GET_LAST_ERROR:
        response(recv, MAPLE_RESP_ACK, from, self, 0);
        return 1;
    case MAPLE_CMD_GET_MEDIA_INFO:
        if (func == MAPLE_FUNC_LCD)
        {
            d = response(recv, MAPLE_RESP_DATA, from, self, 2);
            mem_write32(d, MAPLE_FUNC_LCD);
            mem_write8(d + 4, 47);
            mem_write8(d + 5, 31);
            mem_write8(d + 6, 0x10);
            mem_write8(d + 7, 2);
            return 1;
        }
        if (func != MAPLE_FUNC_STORAGE) break;
        d = response(recv, MAPLE_RESP_DATA, from, self, 7);
        mem_write32(d, MAPLE_FUNC_STORAGE);
        mem_write16(d + 4, VMU_BLOCKS - 1);
        mem_write16(d + 6, 0);
        mem_write16(d + 8, VMU_ROOT);
        mem_write16(d + 10, VMU_FAT);
        mem_write16(d + 12, 1);
        mem_write16(d + 14, VMU_DIR);
        mem_write16(d + 16, VMU_DIR_BLOCKS);
        mem_write16(d + 18, 0);
        mem_write16(d + 20, VMU_USER);
        mem_write16(d + 22, 31);
        mem_write32(d + 24, 0);
        return 1;
    case MAPLE_CMD_BLOCK_READ:
    {
        u32 phase, block;
        if (func != MAPLE_FUNC_STORAGE || words < 2) break;
        block = vmu_location(mem_read32(dataAddr + 4), &phase);
        if (block >= VMU_BLOCKS)
        {
            response(recv, MAPLE_RESP_FILE_ERROR, from, self, 0);
            return 1;
        }
        d = response(recv, MAPLE_RESP_DATA, from, self, 2 + 128);
        mem_write32(d, MAPLE_FUNC_STORAGE);
        mem_write32(d + 4, mem_read32(dataAddr + 4));
        for (i = 0; i < 512; i += 4)
        {
            const u8 *p = &s_vmu[card][block * 512 + i];
            mem_write32(d + 8 + i, (u32)p[0] | ((u32)p[1] << 8) | ((u32)p[2] << 16) | ((u32)p[3] << 24));
        }
        return 1;
    }
    case MAPLE_CMD_BLOCK_WRITE:
    {
        u32 phase, block, n;
        if (func == MAPLE_FUNC_LCD)
        {
            if (words - 2 == VMU_LCD_BYTES / 4)
            {
                u8 sent[VMU_LCD_BYTES];
                for (i = 0; i < VMU_LCD_BYTES; i++) sent[i] = mem_read8(dataAddr + 8 + i);
                maple_vmu_lcd_set(card, sent);
            }
            response(recv, MAPLE_RESP_ACK, from, self, 0);
            return 1;
        }
        if (func == MAPLE_FUNC_CLOCK)
        {
            response(recv, MAPLE_RESP_ACK, from, self, 0);
            return 1;
        }
        if (func != MAPLE_FUNC_STORAGE || words < 2) break;
        block = vmu_location(mem_read32(dataAddr + 4), &phase);
        n = (words - 2) * 4;
        if (block >= VMU_BLOCKS || phase > 3 || n > 128)
        {
            response(recv, MAPLE_RESP_FILE_ERROR, from, self, 0);
            return 1;
        }
        for (i = 0; i < n; i += 4)
        {
            u32 v = mem_read32(dataAddr + 8 + i);
            u8 *p = &s_vmu[card][block * 512 + phase * 128 + i];
            p[0] = (u8)v; p[1] = (u8)(v >> 8); p[2] = (u8)(v >> 16); p[3] = (u8)(v >> 24);
        }
        s_vmuDirty[card] = 1;
        response(recv, MAPLE_RESP_ACK, from, self, 0);
        return 1;
    }
    }
    if (s_logged < 16)
    {
        s_logged++;
        LOG_WARN("[maple] VMU: unhandled command %u (function %08X)", cmd, func);
    }
    response(recv, MAPLE_RESP_UNKNOWN_CMD, from, self, 0);
    return 1;
}

void maple_set_rumble_pack(int plugged) { s_rumblePlugged = plugged != 0; }

int maple_take_rumble(int port, float *power, u32 *ms)
{
    Rumble *r;
    if (port < 0 || port > 3 || !s_rumble[port].pending) return 0;
    r = &s_rumble[port];
    r->pending = 0;
    *power = r->power;
    *ms = r->ms;
    return 1;
}

static void rumble_info(u32 data)
{
    mem_write32(data + 0, MAPLE_FUNC_VIBRATION);
    mem_write32(data + 4, 0x00000101u);
    mem_write32(data + 8, 0);
    mem_write32(data + 12, 0);
    mem_write8(data + 16, 0xFF);
    mem_write8(data + 17, 0);
    write_string(data + 18, "Puru Puru Pack", 30);
    write_string(data + 48, "Produced By or Under License From SEGA ENTERPRISES,LTD.", 60);
    mem_write16(data + 108, 0x00C8);
    mem_write16(data + 110, 0x0640);
}

static void rumble_set(Rumble *r, u32 v)
{
    u32 up = (v >> 8) & 7, down = (v >> 12) & 7, hz = (v >> 16) & 0xFF, cycles = v >> 24;
    u32 autoStop = ((u32)r->ast + 1) * 250;
    int ramp = (v & 0x0800) || (v & 0x8000), continuous = v & 1;
    r->vibset = v;
    r->power = (float)(up > down ? up : down) / 7.0f;
    if (continuous || !hz)
        r->ms = autoStop;
    else
    {
        u32 ms = 1000 * (ramp && cycles ? cycles : 1) / hz;
        r->ms = ms < autoStop ? ms : autoStop;
    }
    r->pending = 1;
}

static int rumble_command(int port, u32 cmd, u32 from, u32 dataAddr, u32 words, u32 recv)
{
    Rumble *r = &s_rumble[port];
    u32 self = (u32)(port << 6) | 0x02, func = words ? mem_read32(dataAddr) : 0, d;
    switch (cmd)
    {
    case MAPLE_CMD_DEVICE_REQUEST:
    case MAPLE_CMD_ALL_STATUS:
        rumble_info(response(recv, cmd == MAPLE_CMD_DEVICE_REQUEST ? MAPLE_RESP_DEVICE_INFO : MAPLE_RESP_ALL_STATUS, from, self, 28));
        return 1;
    case MAPLE_CMD_RESET:
    case MAPLE_CMD_SHUTDOWN:
        response(recv, MAPLE_RESP_ACK, from, self, 0);
        return 1;
    case MAPLE_CMD_GET_CONDITION:
        if (func != MAPLE_FUNC_VIBRATION) break;
        d = response(recv, MAPLE_RESP_DATA, from, self, 2);
        mem_write32(d, MAPLE_FUNC_VIBRATION);
        mem_write32(d + 4, r->vibset);
        return 1;
    case MAPLE_CMD_GET_MEDIA_INFO:
        if (func != MAPLE_FUNC_VIBRATION) break;
        d = response(recv, MAPLE_RESP_DATA, from, self, 2);
        mem_write32(d, MAPLE_FUNC_VIBRATION);
        mem_write32(d + 4, 0x3B07E010u);
        return 1;
    case MAPLE_CMD_BLOCK_READ:
        if (func != MAPLE_FUNC_VIBRATION) break;
        d = response(recv, MAPLE_RESP_DATA, from, self, 3);
        mem_write32(d, MAPLE_FUNC_VIBRATION);
        mem_write32(d + 4, 0);
        mem_write32(d + 8, 2u | ((u32)r->ast << 16));
        return 1;
    case MAPLE_CMD_BLOCK_WRITE:
        if (func != MAPLE_FUNC_VIBRATION || words < 3) break;
        r->ast = mem_read8(dataAddr + 10);
        response(recv, MAPLE_RESP_ACK, from, self, 0);
        return 1;
    case MAPLE_CMD_SET_CONDITION:
        if (func != MAPLE_FUNC_VIBRATION || words < 2) break;
        rumble_set(r, mem_read32(dataAddr + 4));
        response(recv, MAPLE_RESP_ACK, from, self, 0);
        return 1;
    }
    if (s_logged < 16)
    {
        s_logged++;
        LOG_WARN("[maple] vibration pack: unhandled command %u (function %08X)", cmd, func);
    }
    response(recv, MAPLE_RESP_UNKNOWN_CMD, from, self, 0);
    return 1;
}

void maple_set_microphone(int plugged)
{
    if (s_micPlugged && !plugged) mic_stop();
    s_micPlugged = plugged != 0;
}

int maple_microphone(void) { return s_micPlugged; }

static void mic_info(u32 data)
{
    mem_write32(data + 0, MAPLE_FUNC_MICROPHONE);
    mem_write32(data + 4, 0xF0000000u);
    mem_write32(data + 8, 0);
    mem_write32(data + 12, 0);
    mem_write8(data + 16, 0xFF);
    mem_write8(data + 17, 0);
    write_string(data + 18, "MicDevice for Dreameye", 30);
    write_string(data + 48, "Produced By or Under License From SEGA ENTERPRISES,LTD.", 60);
    mem_write16(data + 108, 0x012C);
    mem_write16(data + 110, 0x012C);
}

static int microphone_command(int port, u32 cmd, u32 from, u32 dataAddr, u32 words, u32 recv)
{
    u32 self = (u32)(port << 6) | 0x02, sub = 0, value = 0, d, i;
    switch (cmd)
    {
    case MAPLE_CMD_DEVICE_REQUEST:
    case MAPLE_CMD_ALL_STATUS:
        mic_info(response(recv, cmd == MAPLE_CMD_DEVICE_REQUEST ? MAPLE_RESP_DEVICE_INFO : MAPLE_RESP_ALL_STATUS, from, self, 28));
        return 1;
    case MAPLE_CMD_RESET:
    case MAPLE_CMD_SHUTDOWN:
        mic_stop();
        s_micGain = 15;
        response(recv, MAPLE_RESP_ACK, from, self, 0);
        return 1;
    case MAPLE_CMD_MIC_CONTROL:
        if (words < 2 || mem_read32(dataAddr) != MAPLE_FUNC_MICROPHONE)
        {
            response(recv, MAPLE_RESP_UNKNOWN_FUNC, from, self, 0);
            return 1;
        }
        sub = mem_read8(dataAddr + 4);
        value = mem_read8(dataAddr + 5);
        switch (sub)
        {
        case 1:
        {
            s16 pcm[MIC_READ_MAX];
            u32 n = mic_read(pcm);
            s_micGain = (int)value;
            d = response(recv, MAPLE_RESP_DATA, from, self, 2 + (mic_ulaw() ? n / 4 : n / 2));
            mem_write32(d, MAPLE_FUNC_MICROPHONE);
            mem_write8(d + 4, (u8)((mic_sampling() ? 4 : 0) | (mic_ulaw() ? 2 : 0) | (mic_rate8k() ? 1 : 0)));
            mem_write8(d + 5, (u8)s_micGain);
            mem_write8(d + 6, 0);
            mem_write8(d + 7, (u8)n);
            for (i = 0; i < n; i++)
            {
                if (mic_ulaw()) mem_write8(d + 8 + i, mic_ulaw_of(pcm[i]));
                else mem_write16(d + 8 + i * 2, (u16)pcm[i]);
            }
            return 1;
        }
        case 2:
        {
            int rate8k = ((value >> 2) & 3) == 1, ulaw = (value & 3) == 1;
            if (!(value & 0x80)) mic_stop();
            else if (!mic_sampling() || rate8k != mic_rate8k() || ulaw != mic_ulaw())
            {
                mic_start(rate8k, ulaw);
                if (!s_micSeen) LOG_INFO("[maple] the game samples the microphone: %s Hz, %s", rate8k ? "8000" : "11025", ulaw ? "u-law" : "16-bit");
                s_micSeen = 1;
            }
            response(recv, MAPLE_RESP_ACK, from, self, 0);
            return 1;
        }
        case 3:
            s_micGain = (int)value;
        case 4:
        case 5:
        case 0xFC:
            response(recv, MAPLE_RESP_ACK, from, self, 0);
            return 1;
        }
        break;
    }
    if (s_logged < 16)
    {
        s_logged++;
        LOG_WARN("[maple] microphone: unhandled command %u (subcommand %u, value %02X)", cmd, sub, value);
    }
    response(recv, cmd == MAPLE_CMD_MIC_CONTROL ? MAPLE_RESP_UNKNOWN_FUNC : MAPLE_RESP_UNKNOWN_CMD, from, self, 0);
    return 1;
}

static void keyboard_info(u32 data)
{
    mem_write32(data + 0, MAPLE_FUNC_KEYBOARD);
    mem_write32(data + 4, 0x80000502u);
    mem_write32(data + 8, 0);
    mem_write32(data + 12, 0);
    mem_write8(data + 16, 0xFF);
    mem_write8(data + 17, 0);
    write_string(data + 18, "Keyboard", 30);
    write_string(data + 48, "Produced By or Under License From SEGA ENTERPRISES,LTD.", 60);
    mem_write16(data + 108, 0x01AE);
    mem_write16(data + 110, 0x01F5);
}

static int keyboard_command(int port, u32 frame, u32 dataAddr, u32 recv)
{
    u32 cmd = frame & 0xFF, to = (frame >> 8) & 0xFF, from = (frame >> 16) & 0xFF;
    u32 self = (u32)(port << 6) | 0x20, d, i;
    if ((to & 0x20) == 0) return 0;
    switch (cmd)
    {
    case MAPLE_CMD_DEVICE_REQUEST:
    case MAPLE_CMD_ALL_STATUS:
        keyboard_info(response(recv, cmd == 1 ? MAPLE_RESP_DEVICE_INFO : MAPLE_RESP_ALL_STATUS, from, self, 28));
        return 1;
    case MAPLE_CMD_RESET:
    case MAPLE_CMD_SHUTDOWN:
    case MAPLE_CMD_SET_CONDITION:
        response(recv, MAPLE_RESP_ACK, from, self, 0);
        return 1;
    case MAPLE_CMD_GET_CONDITION:
        if (mem_read32(dataAddr) != MAPLE_FUNC_KEYBOARD) break;
        if (!s_kbSeen)
        {
            s_kbSeen = 1;
            LOG_INFO("[maple] the game reads the keyboard on port %d", port);
        }
        d = response(recv, MAPLE_RESP_DATA, from, self, 3);
        mem_write32(d, MAPLE_FUNC_KEYBOARD);
        mem_write8(d + 4, s_kbModifiers);
        mem_write8(d + 5, 0);
        for (i = 0; i < 6; i++) mem_write8(d + 6 + i, s_kbKeys[i]);
        return 1;
    default:
        break;
    }
    if (s_logged < 16)
    {
        s_logged++;
        LOG_WARN("[maple] keyboard: unhandled command %u", cmd);
    }
    response(recv, MAPLE_RESP_UNKNOWN_CMD, from, self, 0);
    return 1;
}

static int aw_pad_command(int port, u32 frame, u32 dataAddr, u32 recv)
{
    const MaplePad *pad = &s_pads[port];
    u32 cmd = frame & 0xFF, to = (frame >> 8) & 0xFF, from = (frame >> 16) & 0xFF;
    u32 self = (u32)(port << 6) | 0x20, d;
    if (!pad->connected || (to & 0x20) == 0) return 0;
    switch (cmd)
    {
    case MAPLE_CMD_DEVICE_REQUEST:
    case MAPLE_CMD_ALL_STATUS:
        d = response(recv, cmd == 1 ? MAPLE_RESP_DEVICE_INFO : MAPLE_RESP_ALL_STATUS, from, self, 28);
        if (pad->gun)
        {
            gun_info(d);
            return 1;
        }
        controller_info(d);
        mem_write32(d + 4, 0xFF663F00u);
        return 1;
    case MAPLE_CMD_RESET:
    case MAPLE_CMD_SHUTDOWN:
        response(recv, MAPLE_RESP_ACK, from, self, 0);
        return 1;
    case MAPLE_CMD_GET_CONDITION:
        if (mem_read32(dataAddr) != MAPLE_FUNC_CONTROLLER)
        {
            response(recv, MAPLE_RESP_UNKNOWN_CMD, from, self, 0);
            return 1;
        }
        d = response(recv, MAPLE_RESP_DATA, from, self, 3);
        mem_write32(d, MAPLE_FUNC_CONTROLLER);
        if (pad->gun)
        {
            mem_write32(d + 4, (u32)(u16)~(pad->buttons & DC_BTN_A));
            mem_write32(d + 8, 0x80808080u);
            return 1;
        }
        mem_write32(d + 4, (u32)(u16)~pad->buttons | 0x80800000u);
        if (pad->awAnalog)
            mem_write32(d + 8, (u32)pad->aw[0] | ((u32)pad->aw[1] << 8) | ((u32)pad->aw[2] << 16) | ((u32)pad->aw[3] << 24));
        else
            mem_write32(d + 8, (u32)pad->jx | ((u32)pad->jy << 8) | 0x80800000u);
        return 1;
    }
    response(recv, MAPLE_RESP_UNKNOWN_CMD, from, self, 0);
    return 1;
}

static int device_command(int port, u32 frame, u32 dataAddr, u32 recv)
{
    const MaplePad *pad = &s_pads[port];
    u32 cmd = frame & 0xFF, to = (frame >> 8) & 0xFF, from = (frame >> 16) & 0xFF, words = frame >> 24;
    int mic = s_micPlugged && port == maple_controller1_port();
    u32 self = (u32)(port << 6) | 0x20 | (vmu_card_of_port(port) >= 0 ? 0x01 : 0) | (s_rumblePlugged || mic ? 0x02 : 0);
    if (g_machine == MACHINE_NAOMI) return port == 0 ? mie_command(frame, dataAddr, recv) : 0;
    if (g_machine == MACHINE_ATOMISWAVE) return aw_pad_command(port, frame, dataAddr, recv);
    if (port == s_kbPort) return keyboard_command(port, frame, dataAddr, recv);
    if (!pad->connected) return 0;
    if ((to & 0x20) == 0)
    {
        if ((to & 0x1F) == 0x01 && vmu_card_of_port(port) >= 0) return vmu_command(port, vmu_card_of_port(port), cmd, from, dataAddr, words, recv);
        if (mic && (to & 0x1F) == 0x02) return microphone_command(port, cmd, from, dataAddr, words, recv);
        if (s_rumblePlugged && (to & 0x1F) == 0x02) return rumble_command(port, cmd, from, dataAddr, words, recv);
        return 0;
    }
    switch (cmd)
    {
    case MAPLE_CMD_DEVICE_REQUEST:
    case MAPLE_CMD_ALL_STATUS:
        if (pad->gun)
            gun_info(response(recv, cmd == 1 ? MAPLE_RESP_DEVICE_INFO : MAPLE_RESP_ALL_STATUS, from, self, 28));
        else
            controller_info(response(recv, cmd == 1 ? MAPLE_RESP_DEVICE_INFO : MAPLE_RESP_ALL_STATUS, from, self, 28));
        return 1;
    case MAPLE_CMD_RESET:
    case MAPLE_CMD_SHUTDOWN:
        response(recv, MAPLE_RESP_ACK, from, self, 0);
        return 1;
    case MAPLE_CMD_GET_CONDITION:
    {
        u32 func = mem_read32(dataAddr), d;
        if (func != MAPLE_FUNC_CONTROLLER)
        {
            response(recv, MAPLE_RESP_UNKNOWN_CMD, from, self, 0);
            return 1;
        }
        d = response(recv, MAPLE_RESP_DATA, from, self, 3);
        mem_write32(d, MAPLE_FUNC_CONTROLLER);
        mem_write32(d + 4, (u32)(u16)~pad->buttons | ((u32)pad->rt << 16) | ((u32)pad->lt << 24));
        mem_write32(d + 8, (u32)pad->jx | ((u32)pad->jy << 8) | 0x80800000u);
        return 1;
    }
    default:
        if (s_logged < 16)
        {
            s_logged++;
            LOG_WARN("[maple] port %d: unhandled command %u", port, cmd);
        }
        response(recv, MAPLE_RESP_UNKNOWN_CMD, from, self, 0);
        return 1;
    }
}

void maple_dma_start(void)
{
    u32 addr = holly_reg(SB_MDSTAR) & 0x1FFFFFE0u, guard;
    for (guard = 0; guard < 64; guard++)
    {
        u32 header = mem_read32(addr), recv = mem_read32(addr + 4) & 0x1FFFFFE0u;
        u32 last = header >> 31, port = (header >> 16) & 3, pattern = (header >> 8) & 7, words = header & 0xFF;
        if (pattern == 0)
        {
            u32 frame = mem_read32(addr + 8);
            if (!device_command((int)port, frame, addr + 12, recv)) mem_write32(recv, 0xFFFFFFFFu);
            addr += 12 + words * 4;
        }
        else
        {
            if (pattern == 2 && s_pads[port].connected && s_pads[port].gun && !s_pads[port].gunOff)
                pvr_light_gun(s_pads[port].gunX, s_pads[port].gunY);
            addr += 4;
        }
        if (last) break;
    }
    sched_after(s_evDone, 20000);
}

static void dma_done(void *, u32)
{
    holly_set_reg(SB_MDST, 0);
    holly_raise(HOLLY_MAPLE_DMA_END);
}

void maple_vblank(void)
{
    if ((holly_reg(SB_MDEN) & 1) && (holly_reg(SB_MDTSEL) & 1) && !holly_reg(SB_MDST))
    {
        holly_set_reg(SB_MDST, 1);
        maple_dma_start();
    }
}

void maple_init(void)
{
    s_evDone = sched_register("maple_dma", dma_done, NULL);
    int c;
    for (c = 0; c < VMU_CARDS; c++) maple_vmu_format(s_vmu[c]);
}

void maple_reset(void)
{
    int i;
    for (i = 0; i < 4; i++)
    {
        memset(&s_pads[i], 0, sizeof(s_pads[i]));
        s_pads[i].jx = s_pads[i].jy = 128;
    }
    s_pads[0].connected = 1;
    s_logged = 0;
    s_kbSeen = 0;
    s_micSeen = 0;
    s_micGain = 15;
    mic_reset();
    s_kbModifiers = 0;
    memset(s_kbKeys, 0, sizeof(s_kbKeys));
    memset(s_rumble, 0, sizeof(s_rumble));
    memset(s_lcd, 0, sizeof(s_lcd));
    for (i = 0; i < VMU_CARDS; i++) s_lcdShown[i] = 0;
    for (i = 0; i < 4; i++) s_rumble[i].ast = 19;
}
