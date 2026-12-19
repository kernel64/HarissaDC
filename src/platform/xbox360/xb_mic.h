// HarissaDC - Dreamcast emulator for the Xbox 360
// Copyright (C) 2026 Mohamed Aymen
// SPDX-License-Identifier: GPL-2.0-only
#ifndef XB_MIC_H
#define XB_MIC_H

#include "../../core/types.h"

enum
{
    XB_MIC_OFF,
    XB_MIC_ABSENT,
    XB_MIC_WAIT,
    XB_MIC_READY,
    XB_MIC_ERROR,
    XB_MIC_UNSUPPORTED
};

enum { XB_MIC_SRC_AUTO, XB_MIC_SRC_OFF, XB_MIC_SRC_KINECT, XB_MIC_SRC_HEADSET, XB_MIC_SRC_USB };
enum { XB_MIC_DEV_NONE, XB_MIC_DEV_KINECT, XB_MIC_DEV_HEADSET, XB_MIC_DEV_USB };

void xb_mic_game(int wanted, int source);
void xb_mic_want(int wanted, int source);
int xb_mic_frame(void);
int xb_mic_device(void);
void xb_mic_stop(void);

#endif
