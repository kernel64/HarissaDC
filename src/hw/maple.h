// HarissaDC - Dreamcast emulator for the Xbox 360
// Copyright (C) 2026 Mohamed Aymen
// SPDX-License-Identifier: GPL-2.0-only
#ifndef EMU_MAPLE_H
#define EMU_MAPLE_H

#include "../core/types.h"

#define DC_BTN_C      (1u << 0)
#define DC_BTN_B      (1u << 1)
#define DC_BTN_A      (1u << 2)
#define DC_BTN_START  (1u << 3)
#define DC_BTN_UP     (1u << 4)
#define DC_BTN_DOWN   (1u << 5)
#define DC_BTN_LEFT   (1u << 6)
#define DC_BTN_RIGHT  (1u << 7)
#define DC_BTN_Z      (1u << 8)
#define DC_BTN_Y      (1u << 9)
#define DC_BTN_X      (1u << 10)
#define DC_BTN_D      (1u << 11)
#define AW_BTN_SERVICE (1u << 13)
#define AW_BTN_TEST    (1u << 14)

struct MaplePad
{
    int connected;
    u16 buttons;
    u8 lt, rt;
    u8 jx, jy;
    u8 gun, gunOff;
    u16 gunX, gunY;
    u8 awAnalog;
    u8 aw[4];
};

void maple_init(void);
void maple_reset(void);
void maple_dma_start(void);
void maple_vblank(void);
void maple_set_pad(int port, const MaplePad *pad);

void maple_set_keyboard_port(int port);
int maple_keyboard_port(void);
int maple_controller1_port(void);
#define DC_KB_LCTRL  0x01u
#define DC_KB_LSHIFT 0x02u
#define DC_KB_LALT   0x04u
#define DC_KB_LGUI   0x08u
#define DC_KB_RCTRL  0x10u
#define DC_KB_RSHIFT 0x20u
#define DC_KB_RALT   0x40u
#define DC_KB_RGUI   0x80u
void maple_set_keyboard_keys(u8 modifiers, const u8 keys[6]);
#define MAPLE_KB_QWERTY 0
#define MAPLE_KB_AZERTY 1
void maple_keyboard_from_layout(int layout, u8 *modifiers, u8 keys[6]);

void maple_set_rumble_pack(int plugged);
int maple_take_rumble(int port, float *power, u32 *ms);

void maple_set_microphone(int plugged);
int maple_microphone(void);

#define VMU_SIZE (128u * 1024u)
#define VMU_CARDS 4
void maple_vmu_plug(int card, int plugged);
int maple_vmu_plugged(int card);
u8 *maple_vmu_image_of(int card);
void maple_vmu_load_of(int card, const u8 *data);
int maple_vmu_take_dirty_of(int card);
u8 *maple_vmu_image(void);
void maple_vmu_load(const u8 *data);
int maple_vmu_take_dirty(void);
void maple_vmu_format(u8 *out);
struct StateIO;
void maple_vmu_state(StateIO *io);
const u8 *maple_vmu_take_state_card(void);
struct StateIO;
#define VMU_LCD_W 48
#define VMU_LCD_H 32
#define VMU_LCD_BYTES (VMU_LCD_W * VMU_LCD_H / 8)
u32 maple_vmu_lcd(int card, u8 *out);
void maple_vmu_lcd_set(int card, const u8 *sent);
void maple_vmu_lcd_state(StateIO *io, int present);
int maple_vmu_copy_game_files(const u8 *from, u8 *to, const char *title);

#endif
