// HarissaDC - Dreamcast emulator for the Xbox 360
// Copyright (C) 2026 Mohamed Aymen
// SPDX-License-Identifier: GPL-2.0-only
#include "mie_jvs.h"

#include <string.h>

#include "../core/log.h"
#include "../core/state.h"
#include "../mem/mem.h"
#include "maple.h"
#include "naomi_inputs.h"

enum
{
    MIE_FIRMWARE = 0x80,
    MIE_GET_ID = 0x82,
    MIE_SELF_TEST = 0x84,
    MIE_JVS = 0x86,
};
#define MIE_REPLY 0x87u

#define JVS_NODES 1
#define JVS_CHANNELS 32
#define JVS_REPEAT_MAX 64
#define JVS_RECEIVE_MAX 252

struct MieState
{
    u8 repeat[JVS_NODES][JVS_REPEAT_MAX];
    u8 repeatLen[JVS_NODES];
    u8 receive[JVS_CHANNELS][JVS_RECEIVE_MAX];
    u8 receiveLen[JVS_CHANNELS];
    u8 eeprom[MIE_EEPROM_SIZE];
    u16 coins[2];
    u8 coinHeld[2];
    u8 swapped;
    u8 pad;
};

static MieState s_mie;
static JvsInputs s_in;
static int s_board;
static u16 s_coins34[2];
static u8 s_coinHeld34[2];
static int s_eepromDirty;
static u32 s_logged;

static const u32 s_swappedFirmware[] = { 0xA7C50459u, 0xAE841E36u, 0xA6784E26u };
#define HOTD2P_FIRMWARE 0xA6784E26u
static u8 s_firmware[0x10000];

static u32 rotl32(u32 v, int r)
{
    return (v << r) | (v >> (32 - r));
}

static u32 le32(const u8 *p)
{
    return (u32)p[0] | ((u32)p[1] << 8) | ((u32)p[2] << 16) | ((u32)p[3] << 24);
}

u32 mie_firmware_hash(const u8 *p, u32 len)
{
    const u32 P1 = 2654435761u, P2 = 2246822519u, P3 = 3266489917u, P4 = 668265263u, P5 = 374761393u;
    u32 v1 = 0x24234428u, v2 = P2, v3 = 0, v4 = 0x61C8864Fu, h, i;
    for (i = 0; i + 16 <= len; i += 16)
    {
        v1 = rotl32(v1 + le32(p + i) * P2, 13) * P1;
        v2 = rotl32(v2 + le32(p + i + 4) * P2, 13) * P1;
        v3 = rotl32(v3 + le32(p + i + 8) * P2, 13) * P1;
        v4 = rotl32(v4 + le32(p + i + 12) * P2, 13) * P1;
    }
    h = (len >= 16 ? rotl32(v1, 1) + rotl32(v2, 7) + rotl32(v3, 12) + rotl32(v4, 18) : P5) + len;
    for (; i + 4 <= len; i += 4) h = rotl32(h + le32(p + i) * P3, 17) * P4;
    for (; i < len; i++) h = rotl32(h + p[i] * P5, 11) * P1;
    h ^= h >> 15;
    h *= P2;
    h ^= h >> 13;
    h *= P3;
    h ^= h >> 16;
    return h;
}

void mie_firmware_runs(u32 hash)
{
    u32 k;
    s_mie.swapped = 0;
    for (k = 0; k < sizeof(s_swappedFirmware) / sizeof(s_swappedFirmware[0]); k++)
        if (hash == s_swappedFirmware[k]) s_mie.swapped = hash == HOTD2P_FIRMWARE ? 2 : 1;
    memset(s_mie.repeatLen, 0, sizeof(s_mie.repeatLen));
    memset(s_mie.receiveLen, 0, sizeof(s_mie.receiveLen));
    LOG_INFO("[mie] firmware %08X%s", hash, s_mie.swapped ? ": sub-commands 0x13 and 0x17 swapped" : "");
}

static u8 s_out[1024];
static u32 s_outLen;

static void out8(u32 v)
{
    if (s_outLen < sizeof(s_out)) s_out[s_outLen++] = (u8)v;
}

static void out32(u32 v)
{
    out8(v); out8(v >> 8); out8(v >> 16); out8(v >> 24);
}

static void frame(u32 code, u32 words)
{
    out8(code); out8(0x00); out8(0x20); out8(words);
}

u16 jvs_player_from_pad(const MaplePad *pad)
{
    static const struct { u16 dc, jvs; } map[] = {
        { DC_BTN_START, JVS_START }, { DC_BTN_UP, JVS_UP }, { DC_BTN_DOWN, JVS_DOWN }, { DC_BTN_LEFT, JVS_LEFT },
        { DC_BTN_RIGHT, JVS_RIGHT }, { DC_BTN_A, JVS_BTN1 }, { DC_BTN_B, JVS_BTN2 }, { DC_BTN_X, JVS_BTN3 },
        { DC_BTN_Y, JVS_BTN4 },
    };
    u16 v = 0;
    u32 k;
    if (!pad || !pad->connected) return 0;
    for (k = 0; k < sizeof(map) / sizeof(map[0]); k++)
        if (pad->buttons & map[k].dc) v |= map[k].jvs;
    if (pad->rt >= 128) v |= JVS_BTN5;
    if (pad->lt >= 128) v |= JVS_BTN6;
    return v;
}

void mie_reset(void)
{
    u8 eeprom[MIE_EEPROM_SIZE];
    memcpy(eeprom, s_mie.eeprom, sizeof(eeprom));
    memset(&s_mie, 0, sizeof(s_mie));
    memcpy(s_mie.eeprom, eeprom, sizeof(eeprom));
    memset(s_firmware, 0, sizeof(s_firmware));
    memset(s_coins34, 0, sizeof(s_coins34));
    memset(s_coinHeld34, 0, sizeof(s_coinHeld34));
    s_logged = 0;
}

void mie_set_inputs(const JvsInputs *in)
{
    s_in = *in;
}

u8 *mie_eeprom(void) { return s_mie.eeprom; }

int mie_eeprom_take_dirty(void)
{
    int d = s_eepromDirty;
    s_eepromDirty = 0;
    return d;
}

static u32 settings_shift(u32 n)
{
    int k;
    for (k = 0; k < 8; k++) n = (n & 0x80000000u) ? (n << 1) + 0x10210000u : n << 1;
    return n;
}

u16 mie_settings_check(const u8 *bytes)
{
    u32 n = 0xDEBDEB00u;
    int i;
    for (i = 0; i < 16; i++) n = settings_shift((n & 0xFFFFFF00u) + bytes[i]);
    return (u16)(settings_shift(n) >> 16);
}

#define SETTINGS_COPY 18
#define SETTINGS_COIN 7
#define SETTINGS_FREE_PLAY 26

static int settings_ok(const u8 *copy)
{
    return copy[0] == (u8)mie_settings_check(copy + 2) && copy[1] == (u8)(mie_settings_check(copy + 2) >> 8);
}

static void settings_seal(u8 *copy)
{
    u16 c = mie_settings_check(copy + 2);
    copy[0] = (u8)c;
    copy[1] = (u8)(c >> 8);
}

static int settings_copies(void)
{
    static const u8 defaults[16] = { 0x10, 0x00, 0x00, 0x00, 0x00, 0x09, 0x10, 0x00,
                                     0x01, 0x01, 0x01, 0x00, 0x11, 0x11, 0x11, 0x11 };
    u8 *e = s_mie.eeprom;
    int k, mask = 0;
    for (k = 0; k < 2; k++)
        if (settings_ok(e + k * SETTINGS_COPY)) mask |= 1 << k;
    if (mask) return mask;
    for (k = 0; k < 2; k++) memcpy(e + k * SETTINGS_COPY + 2, defaults, sizeof(defaults));
    return 3;
}

void mie_eeprom_settings(u8 *out)
{
    u8 *e = s_mie.eeprom;
    int k, mask = settings_copies();
    if (mask == 3 && !settings_ok(e) && !settings_ok(e + SETTINGS_COPY))
        for (k = 0; k < 2; k++) settings_seal(e + k * SETTINGS_COPY);
    k = settings_ok(e) ? 0 : 1;
    memcpy(out, e + k * SETTINGS_COPY + 2, 16);
}

int mie_eeprom_set_coin(u8 setting)
{
    u8 before[2 * SETTINGS_COPY], *e = s_mie.eeprom;
    int k, mask;
    memcpy(before, e, sizeof(before));
    mask = settings_copies();
    for (k = 0; k < 2; k++)
    {
        u8 *copy = e + k * SETTINGS_COPY;
        if (!(mask & (1 << k))) continue;
        copy[2 + SETTINGS_COIN] = setting;
        settings_seal(copy);
    }
    return memcmp(before, e, sizeof(before)) != 0;
}

int mie_eeprom_free_play(void)
{
    return mie_eeprom_set_coin(SETTINGS_FREE_PLAY);
}

int mie_eeprom_cabinet(int vertical, int players)
{
    u8 before[2 * SETTINGS_COPY], *e = s_mie.eeprom;
    int k, mask;
    if (vertical != 1 && vertical != 2 && !(players > 0 && players < 0x10)) return 0;
    memcpy(before, e, sizeof(before));
    mask = settings_copies();
    for (k = 0; k < 2; k++)
    {
        u8 *copy = e + k * SETTINGS_COPY + 2;
        if (!(mask & (1 << k))) continue;
        if (vertical == 2) copy[0] |= 1;
        else if (vertical == 1) copy[0] &= ~1;
        if (players > 0 && players < 0x10 && !(players & (1 << ((copy[6] >> 4) & 3))))
        {
            int n = players & 8 ? 3 : players & 4 ? 2 : players & 2 ? 1 : 0;
            copy[6] = (u8)((n << 4) | (copy[6] & 1));
        }
        settings_seal(copy - 2);
    }
    return memcmp(before, e, sizeof(before)) != 0;
}

static const char s_boardId[] = "SEGA ENTERPRISES,LTD.;I/O BD JVS;837-13551 ;Ver1.00;98/10";

static u32 board_message(const u8 *in, u32 len, u8 *out)
{
    u32 n = 3, i = 0, sum, k;
    u8 c = len ? in[0] : 0;
    if (!len || c == 0xF0) return 0;
    if (c == 0xF1 && (len < 2 || in[1] != 1)) return 0;
    out[0] = 0xE0;
    out[1] = 0x00;
#define PUT(v) do { if (n < JVS_RECEIVE_MAX - 4) out[n++] = (u8)(v); } while (0)
    PUT(1);
    switch (c)
    {
    case 0xF1: PUT(1); break;
    case 0x10:
        PUT(1);
        for (k = 0; s_boardId[k]; k++) PUT(s_boardId[k]);
        PUT(0);
        break;
    case 0x11: PUT(1); PUT(0x11); break;
    case 0x12: PUT(1); PUT(0x20); break;
    case 0x13: PUT(1); PUT(0x10); break;
    case 0x14:
        PUT(1);
        if (s_board & NAOMI_IN_4P)
        {
            PUT(1); PUT(4); PUT(12); PUT(0);
            PUT(2); PUT(4); PUT(0); PUT(0);
        }
        else
        {
            PUT(1); PUT(2); PUT(13); PUT(0);
            PUT(2); PUT(2); PUT(0); PUT(0);
            if (!(s_board & NAOMI_IN_NO_ANALOG))
            {
                PUT(3); PUT(8); PUT(0x10); PUT(0);
            }
        }
        PUT(0x12); PUT(6); PUT(0); PUT(0);
        PUT(0);
        break;
    case 0x15: PUT(1); break;
    default:
        if (!(c >= 0x20 && c <= 0x38))
        {
            PUT(2);
            break;
        }
        while (i < len)
        {
            u8 op = in[i];
            if (op == 0x20 && i + 2 < len)
            {
                u32 p;
                PUT(1);
                PUT(s_in.test ? 0x80 : 0x00);
                for (p = 0; p < in[i + 1]; p++)
                {
                    u16 v = p < 4 ? s_in.player[p] : 0;
                    PUT(v >> 8);
                    if (in[i + 2] >= 2) PUT(v);
                }
                i += 3;
            }
            else if (op == 0x21 && i + 1 < len)
            {
                u32 s;
                PUT(1);
                for (s = 0; s < in[i + 1]; s++)
                {
                    u16 v = s < 2 ? s_mie.coins[s] : s < 4 && (s_board & NAOMI_IN_4P) ? s_coins34[s - 2] : 0;
                    PUT((v >> 8) & 0x3F);
                    PUT(v);
                }
                i += 2;
            }
            else if (op == 0x22 && i + 1 < len)
            {
                u32 a;
                PUT(1);
                for (a = 0; a < in[i + 1]; a++)
                {
                    u16 v = a < 8 ? s_in.analog[a] : 0x8000;
                    if (v > 0xFF7F) v = 0xFF7F;
                    if (v & 0x80) v = (u16)(v + 0x100);
                    PUT(v >> 8);
                    PUT(v);
                }
                i += 2;
            }
            else if (op == 0x30 && i + 3 < len)
            {
                u32 s = in[i + 1];
                u16 dec = (u16)((in[i + 2] << 8) | in[i + 3]);
                if (s >= 1 && s <= 2) s_mie.coins[s - 1] = s_mie.coins[s - 1] > dec ? (u16)(s_mie.coins[s - 1] - dec) : 0;
                if (s >= 3 && s <= 4) s_coins34[s - 3] = s_coins34[s - 3] > dec ? (u16)(s_coins34[s - 3] - dec) : 0;
                PUT(1);
                i += 4;
            }
            else if ((op == 0x32 || op == 0x33) && i + 1 < len)
            {
                PUT(1);
                i += 2 + in[i + 1];
            }
            else
            {
                if (s_logged < 16) { s_logged++; LOG_WARN("[jvs] unknown request %02X", op); }
                PUT(2);
                break;
            }
        }
        break;
    }
#undef PUT
    out[2] = (u8)(n - 2);
    for (sum = 0, k = 1; k < n; k++) sum += out[k];
    out[n++] = (u8)sum;
    return n;
}

static void transmit(u32 channel, u32 node, const u8 *cmd, u32 len, int repeat, int repeatFirst)
{
    u8 msg[JVS_REPEAT_MAX + 256], answer[JVS_RECEIVE_MAX];
    u32 total = 0, size, n, head = s_mie.swapped ? 2 : 3;
    if (node != 1 && node != 0xFF) return;
    if (repeat && repeatFirst && s_mie.repeatLen[0])
    {
        memcpy(msg, s_mie.repeat[0], s_mie.repeatLen[0]);
        total = s_mie.repeatLen[0];
    }
    memcpy(msg + total, cmd, len);
    total += len;
    if (repeat && !repeatFirst && s_mie.repeatLen[0])
    {
        memcpy(msg + total, s_mie.repeat[0], s_mie.repeatLen[0]);
        total += s_mie.repeatLen[0];
    }
    size = board_message(msg, total, answer);
    n = s_mie.receiveLen[channel];
    if (!size || n + size + head > JVS_RECEIVE_MAX) return;
    if (!s_mie.swapped) s_mie.receive[channel][n++] = 1;
    s_mie.receive[channel][n] = 0;
    s_mie.receive[channel][n + 1] = (u8)size;
    memcpy(&s_mie.receive[channel][n + 2], answer, size);
    s_mie.receiveLen[channel] = (u8)(n + 2 + size);
}

static u8 sense(u32 node)
{
    return node == JVS_NODES ? 0x8E : 0x8F;
}

static void receive(u32 channel)
{
    u32 len = s_mie.receiveLen[channel], words = (len + 23 + 3) / 4, k;
    if (!len)
    {
        frame(MIE_REPLY, 5);
        out8(0x32); out8(0xFF); out8(0xFF); out8(0xFF);
        out32(0xFFFFFF00u); out32(0); out32(0); out32(0);
        return;
    }
    frame(MIE_REPLY, words);
    out8(0x16); out8(0xFF); out8(0xFF); out8(0xFF);
    out32(0xFFFFFF00u); out32(0); out32(0);
    out8(0); out8(channel); out8(s_mie.swapped ? 0x8E : sense(s_mie.receive[channel][0]));
    for (k = 0; k < len; k++) out8(s_mie.receive[channel][k]);
    for (k = len + 23; k < words * 4; k++) out8(0);
    s_mie.receiveLen[channel] = 0;
}

static void transmit_ack(u32 code, u32 channel, u32 node)
{
    frame(MIE_REPLY, 1);
    out8(code); out8(channel); out8(sense(node)); out8(0);
}

static void jvs_command(const u8 *in, u32 len)
{
    u32 sub, node = 0, n = 0, channel = 0;
    const u8 *cmd = NULL;
    if (!len)
    {
        frame(MIE_REPLY, 0);
        return;
    }
    sub = in[0];
    if (s_mie.swapped && (sub == 0x13 || sub == 0x17)) sub ^= 0x13 ^ 0x17;
    if (len >= 3)
    {
        if (sub != 0x13 && len >= 8)
        {
            channel = in[5] & 0x1F;
            node = in[6];
            n = in[7];
            cmd = in + 8;
            if (8 + n > len) n = len - 8;
        }
        else
        {
            node = in[1];
            n = in[2];
            cmd = in + 3;
            if (3 + n > len) n = len - 3;
        }
    }
    switch (sub)
    {
    case 0x13:
        if (node == 1 && n > 0 && n <= JVS_REPEAT_MAX)
        {
            memcpy(s_mie.repeat[0], cmd, n);
            s_mie.repeatLen[0] = (u8)n;
        }
        frame(MIE_REPLY, 1);
        out8(in[0] + 1); out8(0); out8(n + 1); out8(0);
        break;
    case 0x15:
        receive(len > 1 ? in[1] & 0x1F : 0);
        if (s_mie.swapped == 2)
        {
            if (cmd) transmit(channel, node, cmd, n, 1, 0);
            transmit_ack(0x18, channel, node);
        }
        break;
    case 0x17:
    case 0x19:
    case 0x21:
        s_mie.receiveLen[channel] = 0;
        if (cmd) transmit(channel, node, cmd, n, sub != 0x17, sub == 0x19);
        transmit_ack(0x18, channel, sub == 0x17 ? JVS_NODES : node);
        break;
    case 0x33:
        receive(channel);
        if (cmd) transmit(channel, node, cmd, n, 1, 0);
        transmit_ack(0x18, channel, node);
        break;
    case 0x35:
        receive(channel);
    case 0x27:
    {
        u32 count = len > 6 ? in[6] : 0, at = 7, k;
        s_mie.receiveLen[channel] = 0;
        for (k = 0; k < count && at + 2 <= len; k++)
        {
            u32 l = in[at + 1];
            node = in[at];
            if (at + 2 + l > len) break;
            transmit(channel, node, in + at + 2, l, 1, 0);
            at += 2 + l;
        }
        transmit_ack(0x26, channel, node);
        break;
    }
    case 0x03:
    {
        u32 a = len > 1 ? in[1] % MIE_EEPROM_SIZE : 0, k;
        frame(MIE_REPLY, MIE_EEPROM_SIZE / 4);
        for (k = 0; k < MIE_EEPROM_SIZE; k++) out8(a + k < MIE_EEPROM_SIZE ? s_mie.eeprom[a + k] : 0);
        break;
    }
    case 0x0B:
    {
        u32 a = len > 1 ? in[1] % MIE_EEPROM_SIZE : 0, size = len > 2 ? in[2] : 0;
        if (size > MIE_EEPROM_SIZE - a) size = MIE_EEPROM_SIZE - a;
        if (4 + size > len) size = len > 4 ? len - 4 : 0;
        if (size && memcmp(s_mie.eeprom + a, in + 4, size))
        {
            memcpy(s_mie.eeprom + a, in + 4, size);
            s_eepromDirty = 1;
        }
        frame(MIE_REPLY, 1);
        out8(s_mie.eeprom[0]); out8(s_mie.eeprom[1]); out8(s_mie.eeprom[2]); out8(s_mie.eeprom[3]);
        break;
    }
    case 0x31:
        frame(MIE_REPLY, 5);
        out8(0x32); out8(0xFF); out8(0xFF); out8(0xFF);
        out8(0x00); out8(0xFF); out8(0xF9); out8(0xFF);
        out32(0); out32(0); out32(0);
        break;
    case 0x01:
        frame(MIE_REPLY, 1);
        out8(0x02); out8(0); out8(0); out8(0);
        break;
    default:
        if (sub >= 0x41 && sub <= 0x4F)
        {
            if (sub == 0x4D)
            {
                frame(MIE_REPLY, 1);
                out8(0); out8(0); out8(0); out8(0xFF);
            }
            break;
        }
        if (s_logged < 16) { s_logged++; LOG_WARN("[mie] unknown JVS sub-command %02X", sub); }
        frame(0xFD, 0);
        break;
    }
}

static const char s_mieId[] = "315-6149    COPYRIGHT SEGA ENTERPRISES CO,LTD.  1998";

int mie_command(u32 header, u32 dataAddr, u32 recv)
{
    u32 cmd = header & 0xFF, words = header >> 24, len = words * 4, k;
    u8 in[1024];
    if (len > sizeof(in)) len = sizeof(in);
    for (k = 0; k < len; k++) in[k] = mem_read8(dataAddr + k);
    s_outLen = 0;
    switch (cmd)
    {
    case 0x01: frame(0x05, 0); break;
    case 0x02: frame(0x06, 0); break;
    case 0x03:
    case 0x04: frame(0x07, 0); break;
    case MIE_SELF_TEST: frame(0x85, 1); out32(0); break;
    case MIE_GET_ID:
        frame(0x83, 7);
        for (k = 0; k < 28; k++) out8(s_mieId[k]);
        frame(0x83, 5);
        for (k = 28; k < 48; k++) out8(k < sizeof(s_mieId) - 1 ? s_mieId[k] : 0);
        break;
    case MIE_FIRMWARE:
    {
        u32 sum = 0;
        if (len >= 2 && in[1] == 0xFF)
        {
            mie_firmware_runs(mie_firmware_hash(s_firmware, sizeof(s_firmware)));
            memset(s_firmware, 0, sizeof(s_firmware));
            frame(0x07, 0);
            break;
        }
        if (len >= 4)
        {
            u32 at = ((u32)in[2] << 8) | in[3], size = in[0] == 0xFF ? 0x1C : 0x18;
            for (k = 0; k < size && 4 + k < len && at + k < sizeof(s_firmware); k++) s_firmware[at + k] = in[4 + k];
        }
        for (k = 0; k < 0x1C && k < len; k++) sum += in[k];
        frame(MIE_FIRMWARE, 1);
        out32(sum & 0xFF);
        frame(0x07, 0);
        break;
    }
    case MIE_JVS: jvs_command(in, len); break;
    default:
        if (s_logged < 16) { s_logged++; LOG_WARN("[mie] unknown command %02X", cmd); }
        frame(0xFD, 0);
        break;
    }
    for (k = 0; k < s_outLen; k++) mem_write8(recv + k, s_out[k]);
    for (k = 0; k < 2; k++)
    {
        if (s_in.coin[k] && !s_mie.coinHeld[k] && s_mie.coins[k] < 0x3FFF) s_mie.coins[k]++;
        s_mie.coinHeld[k] = (u8)(s_in.coin[k] != 0);
    }
    for (k = 0; k < 2 && (s_board & NAOMI_IN_4P); k++)
    {
        if (s_in.coin[k + 2] && !s_coinHeld34[k] && s_coins34[k] < 0x3FFF) s_coins34[k]++;
        s_coinHeld34[k] = (u8)(s_in.coin[k + 2] != 0);
    }
    return 1;
}

void mie_set_board(int flags)
{
    s_board = flags;
}

void mie_state(StateIO *io)
{
    state_tag(io, "MIE ");
    STATE(io, s_mie);
}
