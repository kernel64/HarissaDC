// HarissaDC - Dreamcast emulator for the Xbox 360
// Copyright (C) 2026 Mohamed Aymen
// SPDX-License-Identifier: GPL-2.0-only
#ifndef EMU_MIE_JVS_H
#define EMU_MIE_JVS_H

#include "../core/types.h"

#define JVS_START   0x8000u
#define JVS_SERVICE 0x4000u
#define JVS_UP      0x2000u
#define JVS_DOWN    0x1000u
#define JVS_LEFT    0x0800u
#define JVS_RIGHT   0x0400u
#define JVS_BTN1    0x0200u
#define JVS_BTN2    0x0100u
#define JVS_BTN3    0x0080u
#define JVS_BTN4    0x0040u
#define JVS_BTN5    0x0020u
#define JVS_BTN6    0x0010u

struct JvsInputs
{
    int test;
    u16 player[4];
    int coin[4];
    u16 analog[8];
};

#define MIE_EEPROM_SIZE 128

struct MaplePad;
u16 jvs_player_from_pad(const MaplePad *pad);

void mie_reset(void);
void mie_set_inputs(const JvsInputs *in);
void mie_set_board(int flags);
int mie_command(u32 frame, u32 dataAddr, u32 recv);
u32 mie_firmware_hash(const u8 *bytes, u32 size);
void mie_firmware_runs(u32 hash);
u8 *mie_eeprom(void);
int mie_eeprom_take_dirty(void);
int mie_eeprom_free_play(void);
#define MIE_COIN_FREE_PLAY 26
int mie_eeprom_set_coin(u8 setting);
void mie_eeprom_settings(u8 *out);
int mie_eeprom_cabinet(int vertical, int players);
u16 mie_settings_check(const u8 *bytes);

struct StateIO;
void mie_state(StateIO *io);

#endif
