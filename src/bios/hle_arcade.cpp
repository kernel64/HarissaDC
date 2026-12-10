// HarissaDC - Dreamcast emulator for the Xbox 360
// Copyright (C) 2026 Mohamed Aymen
// SPDX-License-Identifier: GPL-2.0-only
#include "hle_arcade.h"

#include <string.h>

#include "../core/log.h"
#include "../hw/atomiswave.h"
#include "../hw/dreamcast.h"
#include "../hw/mie_jvs.h"
#include "../hw/naomi.h"
#include "../mem/mem.h"
#include "../sh4/sh4.h"
#include "../sh4/sh4_mmu.h"

#define R g_sh4.r

static int s_installed, s_borrowed, s_region = NAOMI_REGION_EXPORT;
static int s_bootTest;
static int s_booted;

static u32 va(u32 a, int access)
{
    return g_mmu_on ? sh4_va(a, access) : a;
}
static u32 rd32(u32 a) { return mem_read32(va(a, MMU_READ)); }
static u8 rd8(u32 a) { return mem_read8(va(a, MMU_READ)); }
static void wr32(u32 a, u32 v) { mem_write32(va(a, MMU_WRITE), v); }
static void wr8(u32 a, u8 v) { mem_write8(va(a, MMU_WRITE), v); }

#define K_VBR        0x0C000000u
#define K_VEC_GEN    0x0C000100u
#define K_TABLE      0x0C0001C0u
#define K_TABLE_N    66
#define K_VARS       0x0C000300u
#define K_MARK       0x0C0003F0u
#define K_MARK_OLD   0x0C000300u
#define K_VEC_TLB    0x0C000400u
#define K_VEC_INT    0x0C000600u
#define K_EVENT      0x0C000618u
#define K_STACK      0xAC0007ECu
#define K_DEFAULT    0x0C001000u
#define K_PARK       0x0C001100u
#define K_RETURN     0x0C001D50u
#define K_CODE       0x0C001000u
#define K_CODE_END   0x0C003800u
#define K_CONTEXT    0x0C004000u
#define MARK_VALUE   0x41454C48u

#define LIB_ROM      0x00060000u
#define LIB_RAM      0x0C018000u
#define LIB_SIZE     0x7000u
#define LIB_SLOTS    26
#define LIB_STUBS    (LIB_RAM + 0x100u)
#define LIB_HOOK_CONT (LIB_RAM + 0x1F0u)
#define LIB_COINTAB  (LIB_RAM + 0x300u)
#define LIB_FLAG     (LIB_RAM + 0x400u)
#define LIB_SERVICE  (LIB_RAM + 0x404u)
#define LIB_HOOK_PR  (LIB_RAM + 0x420u)
#define LIB_HOOK     0xAC018068u

#define D_COIN       0x0C01F000u
#define D_SYSINFO    0x0C01F100u
#define D_SHARED     0x0C01F120u
#define D_RTC        0x0C01F130u
#define D_IDS        0x0C01F200u
#define D_VERSION    0x0C01F240u
#define D_HEADER     0x0C01F400u
#define D_MODE       0x0C01FF00u
#define D_CREDITS    0x0C01FF04u
#define D_DIMM_BASE  0x0C01FC00u
#define D_DIMM_INFO  0x0C01FC04u
#define D_DIMM_BUSY  0x0C01FF08u
#define D_DIMM_FLAGS 0x0C01FF0Cu
#define D_DIMM_DONE  0x0C01FF10u
#define D_DIMM_BEAT  0x0C01FF14u
#define D_DIMM_LAST  0x0C01FF18u
#define D_DIMM_WAIT  0x0C01FF1Cu
#define D_DIMM_PREV  0x0C01FF20u
#define D_DIMM_G1    0x0C01FF24u
#define HEADER_SIZE  0x500u

static const u8 s_coinSettings[28][4] = {
    { 1, 1, 1, 0 }, { 1, 2, 1, 0 }, { 1, 3, 1, 0 }, { 1, 4, 1, 0 }, { 1, 5, 1, 0 }, { 1, 2, 2, 0 }, { 1, 5, 2, 0 },
    { 1, 3, 3, 0 }, { 1, 4, 4, 0 }, { 1, 5, 5, 0 }, { 1, 6, 6, 0 }, { 2, 1, 1, 0 }, { 2, 2, 1, 0 }, { 2, 4, 1, 0 },
    { 1, 1, 1, 2 }, { 1, 2, 1, 2 }, { 3, 1, 1, 0 }, { 4, 1, 1, 0 }, { 1, 1, 1, 4 }, { 1, 4, 1, 4 }, { 5, 1, 1, 0 },
    { 3, 5, 1, 5 }, { 2, 1, 1, 5 }, { 2, 5, 1, 5 }, { 1, 1, 1, 5 }, { 1, 5, 1, 5 }, { 1, 1, 1, 0 }, { 1, 1, 1, 0 },
};
static const u8 s_maxCredits[8] = { 9, 24, 24, 9, 9, 9, 9, 9 };

static const char s_romId1[] = "COPYRIGHT (C)SEGA ENTERPRISES,LTD.";
static const char s_romId2[] = "1998 All rights reserved by SEGA ENTERPRISES,LTD.";
static const char s_romId3[] = "NAOMI BOOT ROM";

static void rom_w32(u32 off, u32 v) { buf_w32(g_bios, off, v); }
static void rom_w16(u32 off, u16 v) { buf_w16(g_bios, off, v); }

static void rom_traps(u32 from, u32 to)
{
    u32 i;
    for (i = from; i < to; i += 2) rom_w16(i, SH4_HLE_TRAP_OPCODE);
}

static void build_naomi_rom(void)
{
    u32 i, p;
    memset(g_bios, 0, BIOS_SIZE);
    rom_traps(0, LIB_ROM);
    rom_traps(LIB_ROM + 0x100, LIB_ROM + 0x300);
    rom_traps(LIB_ROM + 0x500, LIB_ROM + LIB_SIZE);
    rom_traps(0x00121300u, 0x001FFD00u);
    for (i = 0; i < LIB_SLOTS; i++)
    {
        if (i != 14 && i != 15) rom_w32(LIB_ROM + i * 4, LIB_STUBS + i * 4);
        rom_w16(LIB_ROM + 0x100 + i * 4, SH4_HLE_TRAP_OPCODE);
        rom_w16(LIB_ROM + 0x102 + i * 4, 0x0009);
    }
    for (i = 0; i < 28; i++)
        for (p = 0; p < 4; p++) buf_w8(g_bios, LIB_ROM + 0x300 + i * 4 + p, s_coinSettings[i][p]);
    p = 0x1FFD00u;
    for (i = 0; i < sizeof(s_romId1); i++) buf_w8(g_bios, p++, (u8)s_romId1[i]);
    for (i = 0; i < sizeof(s_romId2); i++) buf_w8(g_bios, p++, (u8)s_romId2[i]);
    for (i = 0; i < 11; i++) buf_w8(g_bios, p++, 0xFF);
    for (i = 0; i < sizeof(s_romId3); i++) buf_w8(g_bios, p++, (u8)s_romId3[i]);
}

static void build_aw_rom(void)
{
    u32 i;
    rom_traps(0, AW_BIOS_SETTINGS);
    for (i = AW_BIOS_SIZE; i < BIOS_SIZE; i += 4) buf_w32(g_bios, i, 0xFFFFFFFFu);
}

typedef struct RegValue { u32 addr, value; } RegValue;

static const RegValue s_naomiRegs[] = {
    { 0xFF00001Cu, 0x00000808u }, { 0xFF000038u, 0x10 }, { 0xFF00003Cu, 0x10 },
    { 0xFFD80000u, 1 }, { 0xFFD80008u, 0xFFFFFFFFu }, { 0xFFD8000Cu, 0xFFFFFFFFu }, { 0xFFD80010u, 2 },
    { 0xFFA00040u, 0 }, { 0x005F6808u, 0 }, { 0x005F6820u, 0 },
    { 0x005F6910u, 0 }, { 0x005F6914u, 0 }, { 0x005F6918u, 0 }, { 0x005F6920u, 0 }, { 0x005F6924u, 0 },
    { 0x005F6928u, 0 }, { 0x005F6930u, 0 }, { 0x005F6934u, 0 }, { 0x005F6938u, 0 }, { 0x005F6940u, 0 },
    { 0x005F6944u, 0 }, { 0x005F6950u, 0 }, { 0x005F6954u, 0 },
    { 0x005F6C18u, 0 }, { 0x005F7414u, 0 }, { 0x005F7814u, 0 }, { 0x005F7834u, 0 }, { 0x005F7854u, 0 },
    { 0x005F7874u, 0 }, { 0x005F7C14u, 0 },
    { 0x005F6C80u, 0x3A980000u }, { 0x005F6C8Cu, 0x6155407Fu }, { 0x005F74B8u, 0x8843007Fu }, { 0x005F74E4u, 0x001FFFFFu },
    { 0x005F700Cu, 0xC000 },
    { 0x005F7480u, 0x600 }, { 0x005F7484u, 0x600 }, { 0x005F7488u, 0x200 }, { 0x005F748Cu, 0x200 },
    { 0x005F7490u, 0x511 }, { 0x005F7494u, 0x511 }, { 0x005F74A0u, 0x1006 }, { 0x005F74A4u, 0x1006 },
    { 0x005F80A0u, 0x20 }, { 0x005F80A8u, 0x15D1C955u }, { 0x005F8044u, 0x00800005u }, { 0x005F8048u, 9 },
    { 0x005F804Cu, 0xA0 }, { 0x005F8050u, 0x00C00000u }, { 0x005F8054u, 0x00C00500u }, { 0x005F805Cu, 0x00177D3Fu },
    { 0x005F8060u, 0x00800000u }, { 0x005F8064u, 0x00C00000u }, { 0x005F8068u, 0x027F0000u }, { 0x005F806Cu, 0x01DF0000u },
    { 0x005F8110u, 0x00093F39u }, { 0x005F80C8u, 0x03430000u }, { 0x005F80CCu, 0x00150208u }, { 0x005F80D4u, 0x00880343u },
    { 0x005F80D8u, 0x02110353u }, { 0x005F80DCu, 0x00240208u }, { 0x005F80E0u, 0x03F19351u }, { 0x005F80E8u, 0x00160000u },
    { 0x005F80ECu, 0xA5 }, { 0x005F80F0u, 0x00240024u }, { 0x005F80F4u, 0x400 }, { 0x005F80D0u, 0x100 },
    { 0x005F8118u, 0x8040 }, { 0x005F811Cu, 0xFF }, { 0x005F8008u, 1 },
    { 0xFFD80004u, 1 },
};

static const RegValue s_awRegs[] = {
    { 0xFF00001Cu, 0x00000808u },
    { 0x005F8008u, 3 }, { 0x005F68A0u, 0x80000000u }, { 0x005F6C80u, 0xC3500000u },
    { 0x005F7480u, 0x400 }, { 0x005F7484u, 0x400 }, { 0x005F7488u, 0x400 }, { 0x005F748Cu, 0x400 },
    { 0x005F7490u, 0xA32 }, { 0x005F7494u, 0xA32 }, { 0x005F74A0u, 0x600A }, { 0x005F74A4u, 0x1001 },
    { 0x005F780Cu, 0 }, { 0x005F7810u, 5 }, { 0x005F782Cu, 0 }, { 0x005F7830u, 5 }, { 0x005F784Cu, 0 }, { 0x005F7850u, 5 },
    { 0x005F786Cu, 0 }, { 0x005F7870u, 5 }, { 0x005F7890u, 0x1B }, { 0x005F7894u, 0x271 }, { 0x005F78BCu, 0x4659007Fu },
    { 0x005F80A8u, 0x15D1C951u }, { 0x005F80A0u, 0x20 }, { 0x005F8030u, 0x101 }, { 0x005F74E4u, 0xA677 },
    { 0x005F8044u, 5 }, { 0x005F805Cu, 0x1413BD3Fu }, { 0x005F80CCu, 0x00150104u }, { 0x005F80D0u, 0x150 },
    { 0x005F80D4u, 0x007E0345u }, { 0x005F80D8u, 0x020C0359u }, { 0x005F80DCu, 0x00240204u }, { 0x005F80E0u, 0x07D6C63Fu },
    { 0x005F80ECu, 0xA4 }, { 0x005F80F0u, 0x00120012u }, { 0x005F80E8u, 0x00160000u }, { 0x005F80C8u, 0x03450000u },
    { 0x005F8068u, 0x027F0000u }, { 0x005F806Cu, 0x01DF0000u }, { 0x005F804Cu, 0xA0 }, { 0x005F8118u, 0x8040 },
    { 0x005F80F4u, 0x401 }, { 0x005F8048u, 9 }, { 0x005F8040u, 0 }, { 0x005F8050u, 0 }, { 0x005F8054u, 0x500 },
    { 0x005F8008u, 0 }, { 0x005F74B8u, 0x8843007Fu }, { 0xFFA00040u, 0x8201 },
};

static void set_regs(const RegValue *list, u32 n)
{
    u32 i;
    for (i = 0; i < n; i++) mem_write32(list[i].addr, list[i].value);
}

static u8 s_header[HEADER_SIZE];

static u32 hdr32(u32 off) { return (u32)s_header[off] | (u32)s_header[off + 1] << 8 | (u32)s_header[off + 2] << 16 | (u32)s_header[off + 3] << 24; }
static u16 hdr16(u32 off) { return (u16)(s_header[off] | s_header[off + 1] << 8); }

static void ram_bytes(u32 addr, const void *src, u32 n)
{
    const u8 *s = (const u8 *)src;
    u32 i;
    for (i = 0; i < n; i++) mem_write8(addr + i, s[i]);
}

static void g1_timings(void)
{
    static const u32 regs[8] = { 0x005F7480u, 0x005F7484u, 0x005F7488u, 0x005F748Cu, 0x005F7490u, 0x005F7494u, 0x005F74A0u, 0x005F74A4u };
    u32 i;
    naomi_board_write(0x005F7000u, 0, 4);
    naomi_board_write(0x005F7004u, 0, 4);
    if (!hdr16(0x13A)) return;
    for (i = 0; i < 8; i++) mem_write32(regs[i], hdr32(0x13C + i * 4));
}

static void kernel_install(void)
{
    u32 i;
    static const char naomi[] = "NAOMI";
    for (i = 0; i < 0x20000u; i += 4) mem_write32(K_VBR + i, 0);
    for (i = K_CODE; i < K_CODE_END; i += 2) mem_write16(i, SH4_HLE_TRAP_OPCODE);
    ram_bytes(K_VARS, naomi, sizeof(naomi));
    mem_write32(K_VARS + 0x74, 1);
    mem_write32(K_VARS + 0x78, 2);
    mem_write32(K_VARS + 0x84, 15);
    mem_write32(K_VARS + 0x88, 1);
    mem_write32(K_VARS + 0x90, 2);
    mem_write16(K_VEC_GEN, SH4_HLE_TRAP_OPCODE);
    mem_write16(K_VEC_TLB, SH4_HLE_TRAP_OPCODE);
    mem_write16(K_VEC_INT, SH4_HLE_TRAP_OPCODE);
    for (i = 0; i < K_TABLE_N; i++) mem_write32(K_TABLE + i * 4, K_DEFAULT);
    mem_write16(K_DEFAULT, 0x000B);
    mem_write16(K_DEFAULT + 2, 0xE001);
    mem_write16(K_PARK, SH4_HLE_TRAP_OPCODE);
    mem_write16(K_RETURN, SH4_HLE_TRAP_OPCODE);
    mem_write32(K_MARK, MARK_VALUE);
    for (i = 0; i < LIB_SIZE; i += 4) mem_write32(LIB_RAM + i, buf_r32(g_bios, LIB_ROM + i));
}

static void coin_settings_install(void)
{
    u8 e[16];
    u32 s[17], i;
    mie_eeprom_settings(e);
    s[0] = s_maxCredits[s_region & 7];
    s[1] = (e[6] >> 4) & 3;
    s[2] = e[6] & 1;
    s[3] = e[7] == 26;
    s[4] = e[7];
    for (i = 0; i < 8; i++) s[5 + i] = (e[12 + i / 2] >> (i & 1 ? 0 : 4)) & 15;
    s[13] = e[9];
    s[14] = e[10];
    s[15] = e[11];
    s[16] = e[8];
    for (i = 0; i < 17; i++) mem_write32(D_COIN + i * 4, s[i]);
}

static void data_install(void)
{
    static const char ids[] = "0000000000000000";
    static const char version[] = "NAOMI GAME BOOT ROM Ver 2.01";
    u32 i;
    coin_settings_install();
    mem_write32(D_SYSINFO, (u32)s_region);
    mem_write32(D_SYSINFO + 4, 1);
    mem_write32(D_SYSINFO + 8, 0);
    mem_write32(D_SYSINFO + 12, 1);
    ram_bytes(D_SYSINFO + 16, s_header + 0x134, 4);
    mem_write32(D_SHARED, 0);
    ram_bytes(D_IDS, ids, 16);
    ram_bytes(D_IDS + 0x20, ids, 16);
    ram_bytes(D_VERSION, version, sizeof(version));
    mem_write32(0x0C01F280u, 0xFFFFFFFEu);
    mem_write32(0x0C01F284u, 0);
    mem_write32(0x0C01F288u, 1);
    mem_write32(0x0C01F28Cu, 1);
    ram_bytes(D_HEADER, s_header, HEADER_SIZE);
    for (i = 0; i < 0x40; i += 4) mem_write32(D_MODE + i, 0);
}

static u32 load_list(u32 listOff, int *count)
{
    u32 flags = 0x8000u | (hdr16(0x138) ? 0x2000u : 0), end = 0, k;
    *count = 0;
    for (k = 0; k < 8; k++)
    {
        u32 off = hdr32(listOff + k * 12), dst = hdr32(listOff + k * 12 + 4), len = hdr32(listOff + k * 12 + 8), n;
        if (off == 0xFFFFFFFFu) break;
        naomi_board_write(0x005F7004u, off & 0xFFFF, 2);
        naomi_board_write(0x005F7000u, (off >> 16) | flags, 2);
        for (n = 0; n < len / 2; n++) mem_write16(dst + n * 2, (u16)naomi_board_read(0x005F7008u, 2));
        end = dst + (len & ~1u);
        (*count)++;
    }
    return end;
}

static u32 aica_rtc(void)
{
    return (mem_read32(0xA0710000u) << 16) | (mem_read32(0xA0710004u) & 0xFFFF);
}

static void naomi_start(int test)
{
    u32 end, rtc, pc;
    int n;
    set_regs(s_naomiRegs, sizeof(s_naomiRegs) / sizeof(s_naomiRegs[0]));
    for (n = 0; n < 42; n++) mem_write32(K_TABLE + n * 4, K_DEFAULT);
    mem_write32(D_MODE, test ? 2 : 1);
    g1_timings();
    end = load_list(test ? 0x3C0 : 0x360, &n);
    rtc = aica_rtc();
    mem_write32(D_RTC, rtc);
    pc = hdr32(test ? 0x424 : 0x420);
    LOG_INFO("[hle] NAOMI %s: %d parts loaded, start at %08X", test ? "test program" : "game", n, pc);
    sh4_set_sr(0x700000F0u);
    sh4_set_fpscr(0x00040001u);
    memset(R, 0, sizeof(g_sh4.r));
    memset(g_sh4.rbank, 0, sizeof(g_sh4.rbank));
    sh4_set_sr(0x60000000u);
    R[0] = pc;
    R[1] = 0x0C01F820u + (test ? 4 : 0);
    R[2] = 0xA0710004u;
    R[3] = D_RTC;
    R[4] = rtc;
    R[5] = 0xA05F7000u;
    R[6] = 0xA05F7008u;
    R[7] = (u32)(8 - n);
    R[9] = hdr16(0x138) ? 0x2000u : 0;
    R[10] = 0xFFFFFFFFu;
    R[11] = end;
    R[15] = 0x0CC00000u;
    g_sh4.gbr = 0;
    g_sh4.vbr = K_VBR;
    g_sh4.pr = 0xAC01965Eu;
    g_sh4.mach = 0;
    g_sh4.macl = 0x2000;
    g_sh4.fpul = 0x1E0;
    g_sh4.pc = pc;
    sh4_irq_update();
}

static void naomi_boot(void)
{
    if (naomi_cart_header_copy(s_header, HEADER_SIZE) != 0)
    {
        LOG_ERROR("[hle] NAOMI: no cartridge header, nothing to start");
        g_sh4.pc = 0xA0000000u;
        g_sh4.sleeping = 1;
        return;
    }
    kernel_install();
    data_install();
    naomi_start(s_bootTest);
    s_bootTest = 0;
}

static void aw_boot(void)
{
    u8 h[0x100];
    u32 i, off, dst, len, pc;
    set_regs(s_awRegs, sizeof(s_awRegs) / sizeof(s_awRegs[0]));
    aw_board_write(0x005F7000u, 0, 4);
    aw_board_write(0x005F7004u, 0, 4);
    aw_cart_dma(0x0C010000u, 0x100);
    for (i = 0; i < 0x100; i++) h[i] = mem_read8(0x0C010000u + i);
    if (memcmp(h, "SYSTEM_X_APP", 12))
    {
        LOG_ERROR("[hle] Atomiswave: no cartridge header, nothing to start");
        g_sh4.pc = 0xA0000000u;
        g_sh4.sleeping = 1;
        return;
    }
    for (i = 0; i < 0x40 && buf_r8(g_bios, 0x18000u + i) == h[0x10 + i]; i++) {}
    if (i < 0x40)
    {
        LOG_INFO("[hle] Atomiswave: a new game, its backup cleared");
        for (i = AW_BIOS_SETTINGS; i < 0x1A000u; i += 4) buf_w32(g_bios, i, 0xFFFFFFFFu);
        for (i = 0; i < AW_SRAM_SIZE; i += 4) buf_w32(g_flash, i, 0);
        for (i = 0; i < 0x40; i++) buf_w8(g_bios, 0x18000u + i, h[0x10 + i]);
    }
    aw_io_read(0x00600280u, 4);
    off = h[0x60] | h[0x61] << 8 | h[0x62] << 16 | (u32)h[0x63] << 24;
    dst = h[0x64] | h[0x65] << 8 | h[0x66] << 16 | (u32)h[0x67] << 24;
    len = h[0x68] | h[0x69] << 8 | h[0x6A] << 16 | (u32)h[0x6B] << 24;
    pc = h[0x6C] | h[0x6D] << 8 | h[0x6E] << 16 | (u32)h[0x6F] << 24;
    aw_board_write(0x005F7000u, (off / 2) & 0xFFFF, 4);
    aw_board_write(0x005F7004u, (off / 2) >> 16, 4);
    aw_cart_dma(dst & 0x1FFFFFFFu, len);
    pc = (pc & 0x1FFFFFFFu) | 0xA0000000u;
    LOG_INFO("[hle] Atomiswave: %u bytes from %08X to %08X, start at %08X", len, off, dst, pc);
    sh4_set_sr(0x700000F0u);
    sh4_set_fpscr(0x00040001u);
    memset(R, 0, sizeof(g_sh4.r));
    memset(g_sh4.rbank, 0, sizeof(g_sh4.rbank));
    R[0] = pc;
    g_sh4.vbr = 0;
    g_sh4.gbr = 0;
    g_sh4.pc = pc;
    sh4_irq_update();
}

static void context_save(void)
{
    u32 c = K_CONTEXT, i;
    for (i = 0; i < 16; i++) mem_write32(c + i * 4, R[i]);
    for (i = 0; i < 8; i++) mem_write32(c + 0x40 + i * 4, g_sh4.rbank[i]);
    mem_write32(c + 0x60, g_sh4.mach);
    mem_write32(c + 0x64, g_sh4.macl);
    mem_write32(c + 0x68, g_sh4.pr);
    mem_write32(c + 0x6C, g_sh4.gbr);
    mem_write32(c + 0x70, g_sh4.vbr);
    mem_write32(c + 0x74, g_sh4.ssr);
    mem_write32(c + 0x78, g_sh4.spc);
    for (i = 0; i < 16; i++) mem_write32(c + 0x80 + i * 4, g_sh4.fr[i]);
    mem_write32(c + 0xC0, g_sh4.fpul);
    mem_write32(c + 0xC4, g_sh4.fpscr);
    for (i = 0; i < 16; i++) mem_write32(c + 0xC8 + i * 4, g_sh4.xf[i]);
}

static void context_restore_rte(void)
{
    u32 c = K_CONTEXT, i, fpscr = mem_read32(c + 0xC4);
    sh4_set_sr(0x700000F0u);
    for (i = 0; i < 16; i++) R[i] = mem_read32(c + i * 4);
    for (i = 0; i < 8; i++) g_sh4.rbank[i] = mem_read32(c + 0x40 + i * 4);
    g_sh4.mach = mem_read32(c + 0x60);
    g_sh4.macl = mem_read32(c + 0x64);
    g_sh4.pr = mem_read32(c + 0x68);
    g_sh4.gbr = mem_read32(c + 0x6C);
    g_sh4.vbr = mem_read32(c + 0x70);
    g_sh4.ssr = mem_read32(c + 0x74);
    g_sh4.spc = mem_read32(c + 0x78);
    g_sh4.fpul = mem_read32(c + 0xC0);
    g_sh4.fpscr = fpscr & FPSCR_MASK;
    for (i = 0; i < 16; i++) g_sh4.fr[i] = mem_read32(c + 0x80 + i * 4);
    for (i = 0; i < 16; i++) g_sh4.xf[i] = mem_read32(c + 0xC8 + i * 4);
    sh4_set_fpscr(fpscr);
    g_sh4.pc = g_sh4.spc;
    sh4_set_sr(g_sh4.ssr);
    sh4_irq_update();
}

static void exception_enter(u32 vector)
{
    u32 code = mem_read32(vector == K_VEC_INT ? 0xFF000028u : 0xFF000024u) & 0xFFF, handler;
    context_save();
    mem_write32(K_EVENT, code);
    handler = mem_read32(K_TABLE + (code >> 3));
    sh4_set_fpscr((g_sh4.fpscr | 0x00100000u) & ~0x00200000u);
    R[15] = K_STACK;
    R[4] = handler;
    g_sh4.pr = K_RETURN;
    g_sh4.pc = handler;
}

static void restart(int test);

static void exception_leave(void)
{
    static int s_reported;
    if (R[0] != 0)
    {
        u32 code = mem_read32(K_EVENT);
        if (s_reported < 8)
        {
            s_reported++;
            LOG_ERROR("[hle] NAOMI: event %03X not handled by the game (pc %08X, sr %08X): the game starts again", code,
                      mem_read32(K_CONTEXT + 0x78), mem_read32(K_CONTEXT + 0x74));
        }
        restart(0);
        return;
    }
    context_restore_rte();
}

static u32 coin_validate(u32 s);
static void coin_init(u32 s, u32 c, u32 credits, u32 o);
static void coin_status(u32 s, u32 c, u32 o);
static u32 coin_update(u32 s, u32 c, u32 o, u32 inputs, u32 coinInc, u32 b);

static void restart(int test)
{
    s_bootTest = test;
    g_sh4.pc = g_machine == MACHINE_NAOMI ? K_PARK : 0xA0000000u;
    g_sh4.sleeping = 1;
    dc_request_reset();
}

static u32 link_receive(u32 lastBlock)
{
    int tries;
    for (tries = 0; tries < 16; tries++)
    {
        u32 h[7], sum = 0, entry, hi, i, n;
        mem_write32(0xA05F7050u, 0xFFD0u);
        for (i = 0; i < 7; i++)
        {
            h[i] = mem_read32(0xA05F7054u);
            if (i < 6) sum += h[i];
        }
        if ((sum & 0xFFFF) != (h[6] & 0xFFFF)) continue;
        mem_read32(0xA05F7054u);
        entry = mem_read32(0xA05F7054u) & 0xFFFF;
        hi = mem_read32(0xA05F7054u) << 16;
        entry |= hi;
        {
            u32 dst = (h[0] & 0xFFFF) | h[1] << 16, len = (h[2] & 0xFFFF) | h[3] << 16, block = h[4] & 0xFFFF, last = h[5] & 0xFFFF;
            if (!hi || !entry || !dst || !len || block == lastBlock) continue;
            lastBlock = block;
            mem_write32(0xA05F7050u, 0);
            for (n = 0; n < len / 2; n++) mem_write16(dst + n * 2, (u16)mem_read32(0xA05F7054u));
            mem_write32(0xA05F705Cu, 4);
            if (last == block) return entry;
            tries = 0;
        }
    }
    LOG_WARN("[hle] NAOMI: the game waits for a program from a link board: none answers");
    return 0;
}

#define DIMM_REG(off) (0xA05F7000u + (off))
#define IML2EXT 0xA05F6914u

static u32 vbr_word(u32 off) { return rd32(g_sh4.vbr + off); }

static u32 dimm_present(u32 busy)
{
    if (busy && mem_read32(0xA05F7418u)) return 0;
    return mem_read16(DIMM_REG(0x3C)) == 0xFFFF ? 0xFFFFFFFFu : 1;
}

static u32 dimm_irq_state(u32 h)
{
    u32 r = (mem_read32(IML2EXT) & 8) ? 0 : 2;
    if ((vbr_word(0x234) & 0x1FFFFFFFu) != (h & 0x1FFFFFFFu)) r |= 1;
    return r;
}

static void dimm_irq_install(u32 flags, u32 h)
{
    if (flags & 2) mem_write32(IML2EXT, mem_read32(IML2EXT) | 8);
    if (flags & 1)
    {
        u32 g = mem_read32(D_DIMM_G1);
        mem_write32(D_DIMM_PREV, vbr_word(0x234));
        wr32(g_sh4.vbr + 0x234, (g_sh4.vbr & 0xE0000000u) | (h & 0x1FFFFFFFu));
        if (g == 0 || g == 0xFFFFFFFFu) g = 0x1109;
        mem_write32(0xA05F74A4u, g);
        mem_write32(0xA05F74A0u, g);
    }
}

static void dimm_irq_remove(void)
{
    mem_write32(IML2EXT, mem_read32(IML2EXT) & ~8u);
    wr32(g_sh4.vbr + 0x234, mem_read32(D_DIMM_PREV));
}

static u32 dimm_handshake(void)
{
    u32 v = mem_read16(DIMM_REG(0x4C)), ok = v & 1;
    v &= (mem_read32(D_DIMM_INFO) & 0x20000000u) ? 0xFEFEu : 0xFFFEu;
    mem_write16(DIMM_REG(0x4C), (u16)v);
    return ok;
}

static void dimm_answer_sent(void)
{
    int i;
    mem_write16(DIMM_REG(0x4C), (u16)(mem_read16(DIMM_REG(0x4C)) | 0x100));
    for (i = 0; i < 5 && (mem_read32(0xA05F6904u) & 8); i++) {}
}

static int dimm_command(void)
{
    u32 big = (mem_read32(D_DIMM_INFO) & 0x20000000u) != 0, cmd, kind, index, low, a, res;
    u32 r9, r10, r11;
    mem_write32(D_DIMM_BEAT, mem_read32(D_DIMM_BEAT) + 1);
    if (!big && mem_read32(0xA05F7418u))
    {
        mem_write32(IML2EXT, mem_read32(IML2EXT) & ~8u);
        mem_write32(D_DIMM_BUSY, 1);
        return 0;
    }
    mem_write32(D_DIMM_BUSY, 0);
    cmd = (u32)(s32)(s16)mem_read16(DIMM_REG(0x3C));
    if (!big && !(cmd & 0x8000))
    {
        int i;
        mem_write16(DIMM_REG(0x4C), (u16)(mem_read16(DIMM_REG(0x4C)) | 0x100));
        for (i = 0; i < 64 && (mem_read32(0xA05F6904u) & 8); i++) {}
        return 0;
    }
    kind = cmd & 0x7E00;
    index = kind >> 9;
    low = cmd & 0x1FF;
    if (index >= 16)
    {
        u32 hook = mem_read32(LIB_HOOK);
        if (hook)
        {
            mem_write32(LIB_HOOK_PR, g_sh4.pr);
            R[4] = cmd;
            R[5] = (u32)(s32)(s16)mem_read16(DIMM_REG(0x40));
            R[6] = (u32)(s32)(s16)mem_read16(DIMM_REG(0x44));
            R[7] = (u32)(s32)(s16)mem_read16(DIMM_REG(0x48));
            g_sh4.pr = LIB_HOOK_CONT;
            g_sh4.pc = hook;
            return 1;
        }
        mem_write32(D_DIMM_DONE, mem_read32(D_DIMM_DONE) + 1);
        dimm_answer_sent();
        return 0;
    }
    a = ((low << 16) | mem_read16(DIMM_REG(0x40))) + mem_read32(D_DIMM_BASE);
    r9 = index;
    r10 = low;
    r11 = cmd;
    res = mem_read32(0x0C01FF00u);
    switch (index)
    {
    case 0: r9 = r10 = r11 = 0; break;
    case 1:
        if (r10) res = 0xFFFFFFFFu;
        else
        {
            r10 = mem_read32(D_CREDITS);
            r9 = 0;
            r11 = r10 >> 16;
        }
        break;
    case 3: mem_write32(D_DIMM_BASE, (u32)mem_read16(DIMM_REG(0x48)) << 16 | mem_read16(DIMM_REG(0x44))); break;
    case 4:
        r10 = rd8(a);
        r9 = r11 = 0;
        break;
    case 5:
        if (a & 1) res = 0;
        else
        {
            r10 = (u32)(s32)(s16)mem_read16(va(a, MMU_READ));
            r9 = r11 = 0;
        }
        break;
    case 6:
        if (a & 3) res = 0;
        else
        {
            r10 = rd32(a);
            r9 = 0;
            r11 = r10 >> 16;
        }
        break;
    case 8: wr8(a, (u8)mem_read16(DIMM_REG(0x44))); break;
    case 9:
        if (a & 1) res = 0;
        else mem_write16(va(a, MMU_WRITE), mem_read16(DIMM_REG(0x44)));
        break;
    case 10:
        if (a & 3) res = 0;
        else wr32(a, (u32)mem_read16(DIMM_REG(0x48)) << 16 | mem_read16(DIMM_REG(0x44)));
        break;
    default: res = 0xFFFFFFFFu; break;
    }
    {
        int i;
        for (i = 0; i < 64 && !(mem_read16(DIMM_REG(0x4C)) & 1); i++) {}
    }
    mem_write16(DIMM_REG(0x3C), (u16)(kind | (res & 0xFF)));
    mem_write16(DIMM_REG(0x40), (u16)r9);
    mem_write16(DIMM_REG(0x44), (u16)r10);
    mem_write16(DIMM_REG(0x48), (u16)r11);
    mem_write32(D_DIMM_DONE, mem_read32(D_DIMM_DONE) + 1);
    dimm_answer_sent();
    mem_write16(DIMM_REG(0x4C), (u16)(mem_read16(DIMM_REG(0x4C)) & (big ? 0xFEFEu : 0xFFFEu)));
    return 0;
}

static void dimm_hook_done(void)
{
    int i;
    for (i = 0; i < 64 && !(mem_read16(DIMM_REG(0x4C)) & 1); i++) {}
    mem_write32(D_DIMM_DONE, mem_read32(D_DIMM_DONE) + 1);
    dimm_answer_sent();
    R[0] = 0;
    g_sh4.pc = mem_read32(LIB_HOOK_PR);
}

static void dimm_service(void)
{
    u32 h, r;
    if (dimm_present(1) != 1) return;
    h = mem_read32(0xAC018064u);
    r = dimm_irq_state(h);
    if (!(mem_read32(D_DIMM_FLAGS) & 8) && r)
    {
        dimm_irq_install(r, h);
        mem_write32(D_DIMM_WAIT, 0);
    }
    if (!(mem_read32(D_DIMM_FLAGS) & 4) || mem_read32(0x0C01FF00u) != 1) return;
    if (mem_read32(D_DIMM_BEAT) == mem_read32(D_DIMM_LAST))
    {
        u32 n = mem_read32(D_DIMM_WAIT) + 1;
        mem_write32(D_DIMM_WAIT, n);
        if (n >= 1800)
        {
            mem_write32(0xA07F6890u, 0x7611);
            mem_write32(0xA05F6890u, 0x7611);
        }
    }
    else
    {
        mem_write32(D_DIMM_WAIT, 0);
        mem_write32(D_DIMM_LAST, mem_read32(D_DIMM_BEAT));
    }
}

static void naomi_library(u32 slot)
{
    u32 i;
    switch (slot)
    {
    case 0: g_sh4.fr[0] = 0x3F800000u; break;
    case 1:
    {
        static const u32 blocks[3][2] = { { 0xA0080000u, 0x200 }, { 0xA0080200u, 0xA7000u }, { 0xA0127200u, 0x7A000u } };
        u32 n = R[4] < 3 ? R[4] : 0;
        wr32(R[5], blocks[n][0]);
        wr32(R[5] + 4, blocks[n][1]);
        break;
    }
    case 2: R[0] = mem_read32(D_SHARED); break;
    case 3: mem_write32(D_SHARED, R[4]); break;
    case 4: R[0] = coin_validate(R[4]); break;
    case 5: R[0] = LIB_COINTAB + 4 * (R[4] > 28 ? 0 : R[4]); break;
    case 6: coin_init(R[4], R[5], R[6], R[7]); break;
    case 7:
    {
        u32 n = 0;
        for (i = 0; i < 4; i++)
            if (rd32(R[5] + i * 4) > R[4])
            {
                wr32(R[5] + i * 4, R[4]);
                n++;
            }
        R[0] = n;
        break;
    }
    case 8: coin_status(R[4], R[5], R[6]); break;
    case 9:
        dimm_service();
        R[0] = coin_update(R[4], R[5], R[6], R[7], rd32(R[15]), rd32(R[15] + 4));
        break;
    case 10:
        for (i = 0; i < 20; i++) wr8(R[4] + i, mem_read8(D_SYSINFO + i));
        break;
    case 11:
        for (i = 0; i < 68; i++) wr8(R[4] + i, mem_read8(D_COIN + i));
        break;
    case 12: link_receive(R[3]); break;
    case 13: mem_write32(LIB_FLAG, R[4] == 1); break;
    case 16:
        if (naomi_cart_header_copy(s_header, HEADER_SIZE) == 0) naomi_start(0);
        break;
    case 17:
        LOG_INFO("[hle] NAOMI: the game asks for the BIOS's test menu");
        restart(mem_read32(D_MODE) != 2);
        break;
    case 18: restart(1); break;
    case 19:
    {
        u32 entry, rtc;
        set_regs(s_naomiRegs, sizeof(s_naomiRegs) / sizeof(s_naomiRegs[0]));
        for (i = 0; i < 42; i++) mem_write32(K_TABLE + i * 4, K_DEFAULT);
        mem_write32(D_MODE, 1);
        g1_timings();
        entry = link_receive(0);
        if (!entry)
        {
            restart(0);
            break;
        }
        rtc = aica_rtc();
        mem_write32(D_RTC, rtc);
        sh4_set_sr(sh4_get_sr() & 0xEFFFFF0Fu);
        R[0] = mem_read32(entry);
        R[1] = entry;
        g_sh4.pc = entry;
        break;
    }
    case 20: R[0] = dimm_present(R[4]); break;
    case 21: R[0] = dimm_irq_state(R[4]); break;
    case 22: dimm_irq_install(R[4], R[5]); break;
    case 23: dimm_irq_remove(); break;
    case 24: R[0] = dimm_handshake(); break;
    case 25:
        if (!dimm_command()) R[0] = 0;
        break;
    default: R[0] = 0; break;
    }
}

static void unknown_call(u32 addr)
{
    static u32 s_seen[32];
    static int s_seenCount;
    u32 a = addr & 0x1FFFFFFFu;
    int i, vector = g_machine == MACHINE_ATOMISWAVE && (g_sh4.vbr & 0x1FFFFFFFu) == 0 && (a == 0x100 || a == 0x400 || a == 0x600);
    for (i = 0; i < s_seenCount && s_seen[i] != addr; i++) {}
    if (i == s_seenCount && s_seenCount < 32)
    {
        s_seen[s_seenCount++] = addr;
        if (vector)
            LOG_WARN("[hle] %s BIOS: exception %03X at %08X with the BIOS's vectors: ignored", g_machine == MACHINE_ATOMISWAVE ? "Atomiswave" : "NAOMI",
                     mem_read32(a == 0x600 ? 0xFF000028u : 0xFF000024u) & 0xFFF, g_sh4.spc);
        else
            LOG_WARN("[hle] %s BIOS: call to %08X, no function there (caller %08X): returns 0", g_machine == MACHINE_ATOMISWAVE ? "Atomiswave" : "NAOMI",
                     addr, g_sh4.pr);
    }
    if (vector)
    {
        g_sh4.pc = g_sh4.spc;
        sh4_set_sr(g_sh4.ssr);
        sh4_irq_update();
        return;
    }
    R[0] = 0;
    g_sh4.pc = g_sh4.pr;
}

static void trap(u32 addr)
{
    u32 a = addr & 0x1FFFFFFFu, pc = g_sh4.pc;
    if (a == 0)
    {
        if (s_booted)
        {
            LOG_INFO("[hle] the program jumps to the BIOS's start: the machine restarts");
            restart(0);
            return;
        }
        s_booted = 1;
        if (g_machine == MACHINE_ATOMISWAVE) aw_boot();
        else naomi_boot();
        return;
    }
    if (g_machine != MACHINE_NAOMI)
    {
        unknown_call(addr);
        return;
    }
    if (a == K_VEC_GEN || a == K_VEC_TLB || a == K_VEC_INT)
    {
        exception_enter(a);
        return;
    }
    if (a == K_RETURN)
    {
        exception_leave();
        return;
    }
    if (a == K_PARK)
    {
        g_sh4.pc = K_PARK;
        g_sh4.sleeping = 1;
        return;
    }
    if (a >= LIB_STUBS && a < LIB_STUBS + LIB_SLOTS * 4 && !(a & 3))
    {
        naomi_library((a - LIB_STUBS) / 4);
        if (g_sh4.pc == pc) g_sh4.pc = g_sh4.pr;
        return;
    }
    if (a == LIB_HOOK_CONT)
    {
        dimm_hook_done();
        return;
    }
    if (s_borrowed)
    {
        LOG_INFO("[hle] NAOMI: Sega's BIOS code calls %08X in this HLE's kernel (a state of the HLE): the machine restarts on Sega's BIOS", addr);
        restart(0);
        return;
    }
    if (a >= 0x0C020000u && a < 0x0C120000u)
    {
        LOG_INFO("[hle] NAOMI: Sega's menu program asked by a state of Sega's BIOS (at %08X): the %s starts", addr,
                 a == 0x0C020024u ? "game's test program" : "game");
        restart(a == 0x0C020024u);
        return;
    }
    unknown_call(addr);
}

#include "hle_arcade_coin.inc"

void hle_arcade_install(int region)
{
    s_region = region;
    if (g_machine == MACHINE_ATOMISWAVE) build_aw_rom();
    else build_naomi_rom();
    g_sh4_hle_trap = trap;
    s_installed = 1;
    s_borrowed = 0;
    s_bootTest = 0;
}

void hle_arcade_uninstall(void)
{
    if (g_sh4_hle_trap == trap) g_sh4_hle_trap = NULL;
    s_installed = 0;
    s_borrowed = 0;
    s_bootTest = 0;
}

int hle_arcade_installed(void)
{
    return s_installed;
}

void hle_arcade_reset(void)
{
    s_booted = 0;
    if (s_borrowed)
    {
        if (g_sh4_hle_trap == trap) g_sh4_hle_trap = NULL;
        s_borrowed = 0;
        s_bootTest = 0;
    }
}

void hle_arcade_after_load(void)
{
    int ours = g_machine == MACHINE_NAOMI && (mem_read32(K_MARK) == MARK_VALUE || mem_read32(K_MARK_OLD) == MARK_VALUE);
    s_booted = 1;
    s_bootTest = 0;
    if (s_installed) return;
    if (ours && !s_borrowed)
    {
        LOG_INFO("[hle] save state of the NAOMI HLE BIOS: its kernel and library stay emulated until a reset");
        g_sh4_hle_trap = trap;
        s_borrowed = 1;
    }
    else if (!ours && s_borrowed)
    {
        if (g_sh4_hle_trap == trap) g_sh4_hle_trap = NULL;
        s_borrowed = 0;
    }
}
