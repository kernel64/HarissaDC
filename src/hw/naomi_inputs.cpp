// HarissaDC - Dreamcast emulator for the Xbox 360
// Copyright (C) 2026 Mohamed Aymen
// SPDX-License-Identifier: GPL-2.0-only
#include "naomi_inputs.h"

#include <string.h>

#include "mie_jvs.h"

#define END { NK_COUNT, 0, 0, NULL }

static const NaomiKey k_capcom6[] = {
    { NK_X, 0, JVS_BTN1, "Light punch" }, { NK_Y, 0, JVS_BTN2, "Medium punch" }, { NK_RB, 0, JVS_BTN3, "Heavy punch" },
    { NK_A, 0, JVS_BTN4, "Light kick" },  { NK_B, 0, JVS_BTN5, "Medium kick" },  { NK_RT, 0, JVS_BTN6, "Heavy kick" },
    { NK_LB, 0, JVS_BTN3, NULL },         { NK_LT, 0, JVS_BTN6, NULL },          END
};
static const NaomiKey k_mvsc2[] = {
    { NK_X, 0, JVS_BTN1, "Light punch" }, { NK_Y, 0, JVS_BTN2, "Strong punch" }, { NK_RB, 0, JVS_BTN3, "Assist A" },
    { NK_A, 0, JVS_BTN4, "Light kick" },  { NK_B, 0, JVS_BTN5, "Strong kick" },  { NK_RT, 0, JVS_BTN6, "Assist B" },
    { NK_LB, 0, JVS_BTN3, NULL },         { NK_LT, 0, JVS_BTN6, NULL },          END
};
static const NaomiKey k_capcom4[] = {
    { NK_X, 0, JVS_BTN1, "Light punch" }, { NK_Y, 0, JVS_BTN2, "Heavy punch" }, { NK_A, 0, JVS_BTN4, "Light kick" },
    { NK_B, 0, JVS_BTN5, "Heavy kick" },  { NK_RB, 0, 0, NULL },                { NK_LB, 0, 0, NULL },
    { NK_RT, 0, 0, NULL },                { NK_LT, 0, 0, NULL },                END
};
static const NaomiKey k_18wheelr[] = {
    { NK_A, 0, JVS_BTN1, "Horn" }, { NK_X, 0, JVS_BTN2, "Shift low/high" }, { NK_B, 0, JVS_BTN3, "Shift reverse" },
    { NK_DOWN, 0, JVS_DOWN, "View" }, END
};
static const NaomiKey k_crzytaxi[] = {
    { NK_RB, 0, JVS_UP, "Drive gear" }, { NK_LB, 0, JVS_DOWN, "Reverse gear" }, { NK_UP, 0, JVS_UP, "Drive gear" },
    { NK_DOWN, 0, JVS_DOWN, "Reverse gear" }, END
};
static const NaomiKey k_gun[] = {
    { NK_A, 0, JVS_BTN1, "Trigger" }, { NK_RT, 0, JVS_BTN1, "Trigger" }, { NK_B, 0, JVS_BTN1, "Reload (off the screen)" },
    { NK_X, 0, 0, NULL }, { NK_Y, 0, 0, NULL }, { NK_RB, 0, 0, NULL }, { NK_LB, 0, 0, NULL }, { NK_LT, 0, 0, NULL }, END
};
static const NaomiKey k_awdrive[] = {
    { NK_RB, 0, JVS_UP, "High gear" }, { NK_LB, 0, JVS_DOWN, "Low gear" }, END
};
static const NaomiKey k_jambo[] = {
    { NK_B, 1, JVS_DOWN, "Lever up" }, { NK_A, 1, JVS_UP, "Lever down" }, END
};
static const NaomiKey k_initd[] = {
    { NK_A, 1, JVS_UP, "Gear up" }, { NK_B, 1, JVS_DOWN, "Gear down" }, { NK_DOWN, 0, JVS_DOWN, "View" }, END
};
#define LABELS3(a, b, c) { { NK_A, 0, JVS_BTN1, a }, { NK_B, 0, JVS_BTN2, b }, { NK_X, 0, JVS_BTN3, c }, END }
#define LABELS4(a, b, c, d) { { NK_A, 0, JVS_BTN1, a }, { NK_B, 0, JVS_BTN2, b }, { NK_X, 0, JVS_BTN3, c }, { NK_Y, 0, JVS_BTN4, d }, END }
#define LABELS5(a, b, c, d, e) \
    { { NK_A, 0, JVS_BTN1, a }, { NK_B, 0, JVS_BTN2, b }, { NK_X, 0, JVS_BTN3, c }, { NK_Y, 0, JVS_BTN4, d }, { NK_RB, 0, JVS_BTN5, e }, END }
static const NaomiKey k_pstone[] = LABELS3("Punch", "Kick", "Jump");
static const NaomiKey k_pstone2[] = LABELS3("Punch", "Jump", "Attack");
static const NaomiKey k_doa2[] = LABELS3("Free", "Punch", "Kick");
static const NaomiKey k_radirgy[] = LABELS3("Shoot", "Sword", "Shield");
static const NaomiKey k_illvelo[] = LABELS3("Shot", "Doll", "Special");
static const NaomiKey k_sl2007[] = LABELS3("Push 1", "Push 2", "Push 3");
static const NaomiKey k_gram[] = LABELS4("Attack", "Hold", "Throw", "Move");
static const NaomiKey k_slasho[] = LABELS4("Blade", "Charge", "Jump", "Shift");
static const NaomiKey k_melty[] = LABELS5("Light attack", "Medium attack", "Heavy attack", "Guard", "Quick action");
static const NaomiKey k_ggxx[] = LABELS5("Kick", "Slash", "Heavy slash", "Punch", "Dust attack");
static const NaomiKey k_shot12[] = { { NK_A, 0, JVS_BTN1, "Shot 1" }, { NK_B, 0, JVS_BTN2, "Shot 2" }, END };
static const NaomiKey k_ikaruga[] = { { NK_A, 0, JVS_BTN1, "Shot" }, { NK_B, 0, JVS_BTN2, "Change" }, END };

static const u8 e_crzytaxi[128] = {
    0x5A, 0x3A, 0x10, 0x42, 0x41, 0x43, 0x30, 0x09, 0x10, 0x1A, 0x01, 0x01, 0x01, 0x00, 0x21, 0x11, 0x11, 0x11,
    0x5A, 0x3A, 0x10, 0x42, 0x41, 0x43, 0x30, 0x09, 0x10, 0x1A, 0x01, 0x01, 0x01, 0x00, 0x21, 0x11, 0x11, 0x11 };
static const u8 e_18wheelr[128] = {
    0xD3, 0x69, 0x10, 0x42, 0x42, 0x4B, 0x30, 0x18, 0x10, 0x1A, 0x01, 0x01, 0x01, 0x00, 0x11, 0x11, 0x11, 0x11,
    0xD3, 0x69, 0x10, 0x42, 0x42, 0x4B, 0x30, 0x18, 0x10, 0x1A, 0x01, 0x01, 0x01, 0x00, 0x11, 0x11, 0x11, 0x11 };
static const u8 e_confmiss[128] = {
    0x82, 0x4B, 0x10, 0x42, 0x43, 0x52, 0x30, 0x18, 0x10, 0x1A, 0x01, 0x01, 0x01, 0x00, 0x21, 0x11, 0x11, 0x11,
    0x82, 0x4B, 0x10, 0x42, 0x43, 0x52, 0x30, 0x18, 0x10, 0x1A, 0x01, 0x01, 0x01, 0x00, 0x21, 0x11, 0x11, 0x11 };
static const u8 e_mok[128] = {
    0x7F, 0x8E, 0x10, 0x42, 0x45, 0x50, 0x30, 0x09, 0x10, 0x1A, 0x01, 0x01, 0x01, 0x00, 0x21, 0x11, 0x11, 0x11,
    0x7F, 0x8E, 0x10, 0x42, 0x45, 0x50, 0x30, 0x09, 0x10, 0x1A, 0x01, 0x01, 0x01, 0x00, 0x21, 0x11, 0x11, 0x11 };
static const u8 e_lupinsho[128] = {
    0x56, 0xB5, 0x10, 0x42, 0x45, 0x43, 0x30, 0x09, 0x10, 0x1A, 0x01, 0x01, 0x01, 0x00, 0x11, 0x11, 0x11, 0x11,
    0x56, 0xB5, 0x10, 0x42, 0x45, 0x43, 0x30, 0x09, 0x10, 0x1A, 0x01, 0x01, 0x01, 0x00, 0x11, 0x11, 0x11, 0x11 };
static const u8 e_doa2[128] = {
    0xDF, 0xD1, 0x10, 0x42, 0x41, 0x4C, 0x31, 0x09, 0x10, 0x1A, 0x01, 0x01, 0x01, 0x00, 0x11, 0x11, 0x11, 0x11,
    0xDF, 0xD1, 0x10, 0x42, 0x41, 0x4C, 0x31, 0x09, 0x10, 0x1A, 0x01, 0x01, 0x01, 0x00, 0x11, 0x11, 0x11, 0x11 };
static const u8 e_zombrvn[128] = {
    0x94, 0xFC, 0x10, 0x42, 0x41, 0x44, 0x30, 0x09, 0x10, 0x00, 0x01, 0x01, 0x01, 0x00, 0x11, 0x11, 0x11, 0x11,
    0x94, 0xFC, 0x10, 0x42, 0x41, 0x44, 0x30, 0x09, 0x10, 0x00, 0x01, 0x01, 0x01, 0x00, 0x11, 0x11, 0x11, 0x11,
    0x4C, 0x0A, 0x14, 0x14, 0x4C, 0x0A, 0x14, 0x14, 0xD0, 0xBA, 0x00, 0x00, 0x00, 0x03, 0x01, 0x00, 0x00, 0x7F,
    0xFF, 0x00, 0x7F, 0xFF, 0x00, 0x7F, 0xFF, 0x00, 0x7F, 0xFF, 0xD0, 0xBA, 0x00, 0x00, 0x00, 0x03, 0x01, 0x00,
    0x00, 0x7F, 0xFF, 0x00, 0x7F, 0xFF, 0x00, 0x7F, 0xFF, 0x00, 0x7F, 0xFF };
static const u8 e_zombrvne[128] = {
    0xA0, 0x03, 0x10, 0x42, 0x41, 0x44, 0x30, 0x18, 0x10, 0x00, 0x01, 0x01, 0x01, 0x00, 0x11, 0x11, 0x11, 0x11,
    0xA0, 0x03, 0x10, 0x42, 0x41, 0x44, 0x30, 0x18, 0x10, 0x00, 0x01, 0x01, 0x01, 0x00, 0x11, 0x11, 0x11, 0x11,
    0x04, 0x88, 0x14, 0x14, 0x04, 0x88, 0x14, 0x14, 0xD0, 0xBA, 0x00, 0x00, 0x00, 0x03, 0x01, 0x00, 0x00, 0x80,
    0xFF, 0x00, 0x80, 0xFF, 0x00, 0x80, 0xFF, 0x00, 0x80, 0xFF, 0xD0, 0xBA, 0x00, 0x00, 0x00, 0x03, 0x01, 0x00,
    0x00, 0x80, 0xFF, 0x00, 0x80, 0xFF, 0x00, 0x80, 0xFF, 0x00, 0x80, 0xFF };

static const NaomiInputProfile s_profiles[] = {
    { "18wheelr", 0, { NA_LX, NA_RT, NA_LT }, k_18wheelr, e_18wheelr },
    { "crzytaxi", 0, { NA_LX, NA_RT, NA_LT }, k_crzytaxi, e_crzytaxi },
    { "alienfnt", 0, { NA_LX, NA_RT, NA_LT }, NULL, NULL },
    { "jambo", 0, { NA_LX, NA_RT, NA_LT }, k_jambo, NULL },
    { "clubkrt clubkprz clubk2k3 clubkcyc", 0, { NA_LX, NA_RT, NA_LT }, NULL, NULL },
    { "initd initdv2j initdv3j initdexp inidv3cy", 0, { NA_LX, NA_RT, NA_LT }, k_initd, NULL },
    { "ringout", 0, { NA_LX, NA_RT }, NULL, NULL },
    { "wrungp", 0, { NA_LX, NA_RT | NA_INVERT, NA_RX, NA_RY }, NULL, NULL },
    { "alpilot", 0, { NA_LY, NA_LX, NA_RY, NA_RX, NA_LT, NA_RT }, NULL, NULL },
    { "sstrkfgt", 0, { NA_LY, NA_LX, NA_RT, NA_RX }, NULL, NULL },
    { "zombrvn", 0, { NA_LY | NA_INVERT, NA_LX | NA_INVERT, NA_RT, NA_LT }, NULL, e_zombrvn },
    { "zombrvne", 0, { NA_LY | NA_INVERT, NA_LX | NA_INVERT, NA_RT, NA_LT }, NULL, e_zombrvne },
    { "dybbnao dybb99 smlg99 wsbbgd", 0, { NA_LY | NA_INVERT, NA_LX | NA_INVERT, NA_RT | NA_INVERT, NA_LT }, NULL, NULL },
    { "shaktam samba samba2k", 0, { NA_LX, NA_LY, NA_RX, NA_RY }, NULL, NULL },
    { "monkeyba", 0, { NA_LY, NA_LX }, NULL, NULL },
    { "smarinef", 0, { NA_LY, NA_LX, NA_RX, NA_RY, NA_RT }, NULL, NULL },
    { "confmiss", NAOMI_IN_GUN, { 0 }, k_gun, e_confmiss },
    { "mok", NAOMI_IN_GUN, { 0 }, k_gun, e_mok },
    { "lupinsho", NAOMI_IN_GUN, { 0 }, k_gun, e_lupinsho },
    { "deathcox hotd2", NAOMI_IN_GUN, { 0 }, k_gun, NULL },
    { "cvs2 cvs2mf sfz3ugd", 0, { 0 }, k_capcom6, NULL },
    { "mvsc2", 0, { 0 }, k_mvsc2, NULL },
    { "capsnk cvsgd pjustic", 0, { 0 }, k_capcom4, NULL },
    { "doa2", 0, { 0 }, k_doa2, e_doa2 },
    { "pstone", 0, { 0 }, k_pstone, NULL },
    { "pstone2", NAOMI_IN_4P, { 0 }, k_pstone2, NULL },
    { "gram2000 ggram2", 0, { 0 }, k_gram, NULL },
    { "slasho", 0, { 0 }, k_slasho, NULL },
    { "mbaa meltyb meltybld", 0, { 0 }, k_melty, NULL },
    { "ggxx ggxxac ggxxrl ggxxsla", 0, { 0 }, k_ggxx, NULL },
    { "radirgy radirgyn karous", 0, { 0 }, k_radirgy, NULL },
    { "illvelo", 0, { 0 }, k_illvelo, NULL },
    { "sl2007 shikgam2 trizeal", 0, { 0 }, k_sl2007, NULL },
    { "ikaruga", 0, { 0 }, k_ikaruga, NULL },
    { "gwing2 zerogu2 vtennis vtennis2 vtenis2c", 0, { 0 }, k_shot12, NULL },
    { "maxspeed ftspeed", 0, { NA_LX, NA_RT, NA_LT }, k_awdrive, NULL },
    { "blokpong", 0, { NA_LX, NA_LY }, NULL, NULL },
    { "sprtshot claychal rangrmsn xtrmhunt xtrmhnt2", NAOMI_IN_GUN, { 0 }, k_gun, NULL },
};

static int in_list(const char *list, const char *name)
{
    size_t n = strlen(name);
    const char *p = list;
    if (!n) return 0;
    while (*p)
    {
        const char *end = strchr(p, ' ');
        size_t len = end ? (size_t)(end - p) : strlen(p);
        if (len == n && !memcmp(p, name, n)) return 1;
        if (!end) break;
        p = end + 1;
    }
    return 0;
}

const NaomiInputProfile *naomi_input_profile(const char *set, const char *parent)
{
    size_t i;
    for (i = 0; i < sizeof(s_profiles) / sizeof(s_profiles[0]); i++)
        if ((set && in_list(s_profiles[i].sets, set)) || (parent && in_list(s_profiles[i].sets, parent))) return &s_profiles[i];
    return NULL;
}

static int axis_uses(const NaomiInputProfile *p, int source)
{
    int i;
    for (i = 0; p && i < 8 && p->axes[i]; i++)
        if ((p->axes[i] & ~NA_INVERT) == source) return 1;
    return 0;
}

int naomi_input_key(const NaomiInputProfile *p, int key, int *player, u16 *bits, const char **label)
{
    static const u16 usual[NK_COUNT] = { JVS_BTN1, JVS_BTN2, JVS_BTN3, JVS_BTN4, JVS_BTN5, JVS_BTN6, JVS_BTN5, JVS_BTN6,
                                         JVS_UP,   JVS_DOWN, JVS_LEFT, JVS_RIGHT, JVS_START };
    const NaomiKey *k;
    *player = 0;
    *bits = 0;
    if (label) *label = NULL;
    if (key < 0 || key >= NK_COUNT) return 0;
    for (k = p ? p->keys : NULL; k && k->key != NK_COUNT; k++)
        if (k->key == key)
        {
            *player = k->player;
            *bits = k->bits;
            if (label) *label = k->label;
            return k->bits != 0;
        }
    if ((key == NK_RT && axis_uses(p, NA_RT)) || (key == NK_LT && axis_uses(p, NA_LT))) return 0;
    *bits = usual[key];
    return 1;
}

int naomi_input_axes(const NaomiInputProfile *p, int lx, int ly, int rx, int ry, int rt, int lt, u16 *out, int max)
{
    static const u8 usual[] = { NA_LX, NA_LY, NA_RT, NA_LT, 0 };
    const u8 *axes = p && p->axes[0] ? p->axes : usual;
    int i;
    for (i = 0; i < 8 && i < max && axes[i]; i++)
    {
        int v;
        switch (axes[i] & ~NA_INVERT)
        {
        case NA_LX: v = lx; break;
        case NA_LY: v = ly; break;
        case NA_RX: v = rx; break;
        case NA_RY: v = ry; break;
        case NA_RT: v = rt; break;
        case NA_LT: v = lt; break;
        default: v = 128; break;
        }
        if (axes[i] & NA_INVERT) v = 255 - v;
        out[i] = (u16)((v << 8) | v);
    }
    return i;
}
