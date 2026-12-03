// HarissaDC - Dreamcast emulator for the Xbox 360
// Copyright (C) 2026 Mohamed Aymen
// SPDX-License-Identifier: GPL-2.0-only
#include "modem.h"

#include <string.h>

#include "../core/log.h"
#include "../core/sched.h"
#include "../core/state.h"
#include "holly.h"

#define REGS 0x21

enum
{
    PHASE_OFF,
    PHASE_HELD,
    PHASE_CONTROLLER,
    PHASE_DSP,
    PHASE_DSP_DONE,
    PHASE_READY
};

static struct
{
    u32 phase;
    u8 reg[REGS];
} s_m;

static int s_present = 1, s_japan, s_ev = -1;

static const u8 s_writable[REGS] = {
    0xFF, 0xE0, 0xEF, 0xF3, 0x95, 0x3A, 0x7F, 0xEB, 0xFF, 0xFF, 0x08, 0x03, 0x01, 0x00, 0x20, 0x03,
    0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xF7, 0x00, 0xFF, 0xBF, 0x24, 0x1D, 0xFF,
};

static void irq_update(void)
{
    u8 *r = s_m.reg;
    u8 e = (u8)(r[0x1E] & 0x3F), f = (u8)(r[0x1F] & 0x3F);
    if ((e & 0x04) && (e & 0x01)) e |= 0x40;
    if ((e & 0x20) && (e & 0x08)) e |= 0x80;
    if ((f & 0x04) && (f & 0x01)) f |= 0x40;
    if ((f & 0x10) && (f & 0x08)) f |= 0x80;
    r[0x1E] = e;
    r[0x1F] = f;
    holly_ext(HOLLY_EXT_MODEM, ((e | f) & 0xC0) != 0);
}

static void set16(int hi, int lo, u32 v)
{
    s_m.reg[hi] = (u8)(v >> 8);
    s_m.reg[lo] = (u8)v;
}

static void self_test_results(int dsp)
{
    if (!dsp)
    {
        set16(0x1D, 0x1C, 0xEA3C);
        set16(0x1B, 0x1A, 0x5536);
        set16(0x19, 0x18, 0x5F4C);
        set16(0x17, 0x16, 0x3835);
        set16(0x15, 0x14, 0x0801);
        set16(0x13, 0x12, 0x3730);
        set16(0x11, 0x00, 0x4241);
    }
    else
    {
        set16(0x1B, 0x1A, 0xF083);
        set16(0x19, 0x18, 0x46EE);
        set16(0x17, 0x16, 0x00FA);
        set16(0x15, 0x14, 0x0A09);
        set16(0x13, 0x12, 0x3730);
        set16(0x11, 0x00, 0x2041);
    }
    s_m.reg[0x1E] |= 0x08;
    irq_update();
}

static void ready_defaults(void)
{
    memset(s_m.reg, 0, sizeof(s_m.reg));
    s_m.reg[0x02] = 0x80;
    s_m.reg[0x03] = 0x10;
    s_m.reg[0x05] = 0x08;
    s_m.reg[0x07] = 0x80;
    s_m.reg[0x09] = 0x24;
    s_m.reg[0x12] = 0x76;
    s_m.reg[0x13] = 0x90;
    s_m.reg[0x15] = 0x30;
    s_m.reg[0x1E] = 0x08;
    irq_update();
}

#define STEP_CYCLES (SH4_CLOCK_HZ / 20)

static void step(void *, u32)
{
    switch (s_m.phase)
    {
    case PHASE_CONTROLLER:
        s_m.phase = PHASE_DSP;
        sched_after(s_ev, STEP_CYCLES);
        break;
    case PHASE_DSP:
        s_m.phase = PHASE_DSP_DONE;
        self_test_results(1);
        sched_after(s_ev, STEP_CYCLES);
        break;
    case PHASE_DSP_DONE:
        s_m.phase = PHASE_READY;
        ready_defaults();
        break;
    }
}

void modem_init(void)
{
    if (s_ev < 0) s_ev = sched_register("modem", step, NULL);
}

void modem_reset(void)
{
    memset(&s_m, 0, sizeof(s_m));
    s_m.phase = PHASE_OFF;
    if (s_ev >= 0) sched_cancel(s_ev);
    holly_ext(HOLLY_EXT_MODEM, 0);
}

void modem_set_present(int on)
{
    s_present = on != 0;
}

void modem_set_japan(int japan)
{
    s_japan = japan != 0;
}

u32 modem_read(u32 addr, int size)
{
    u32 reg = (addr & 0x7FFu) >> 2;
    (void)size;
    if (!s_present) return 0;
    if (reg < 0x100) return (reg & 1) ? 0x10u : (s_japan ? 1u : 2u);
    reg -= 0x100;
    if (reg >= REGS) return 0;
    switch (s_m.phase)
    {
    case PHASE_READY:
        return s_m.reg[reg];
    case PHASE_CONTROLLER:
    case PHASE_DSP:
    case PHASE_DSP_DONE:
        return reg == 0x10 ? 0 : s_m.reg[reg];
    default:
        return 0;
    }
}

void modem_write(u32 addr, u32 value, int size)
{
    u32 reg = (addr & 0x7FFu) >> 2;
    u8 v = (u8)value;
    (void)size;
    if (!s_present || reg < 0x100) return;
    reg -= 0x100;
    if (reg == 0x20)
    {
        if (!v)
        {
            memset(s_m.reg, 0, sizeof(s_m.reg));
            s_m.phase = PHASE_HELD;
            sched_cancel(s_ev);
            irq_update();
        }
        else if (s_m.phase == PHASE_HELD)
        {
            memset(s_m.reg, 0, sizeof(s_m.reg));
            s_m.phase = PHASE_CONTROLLER;
            self_test_results(0);
            sched_after(s_ev, STEP_CYCLES);
        }
        s_m.reg[0x20] = v;
        return;
    }
    if (reg >= REGS || s_m.phase != PHASE_READY) return;
    if (reg == 0x1F)
    {
        u8 keep = (u8)(s_m.reg[0x1F] & ~s_writable[0x1F]);
        keep &= (u8)~((~v) & 0x09);
        s_m.reg[0x1F] = (u8)(keep | (v & 0x14));
    }
    else
        s_m.reg[reg] = (u8)((s_m.reg[reg] & ~s_writable[reg]) | (v & s_writable[reg]));
    if (reg == 0x10) s_m.reg[0x1E] |= 0x08;
    irq_update();
}

void modem_state(StateIO *io)
{
    state_tag(io, "MODM");
    STATE(io, s_m);
    if (io->loading) irq_update();
}
