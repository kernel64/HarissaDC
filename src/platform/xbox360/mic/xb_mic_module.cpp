// HarissaDC - Dreamcast emulator for the Xbox 360
// Copyright (C) 2026 Mohamed Aymen
// SPDX-License-Identifier: GPL-2.0-only
#include <xtl.h>
#include <xaudio2.h>
#include <xhv2.h>
#include <xmic.h>
#include <NuiAudio.h>

#include "xb_mic_module.h"

BOOL APIENTRY DllMain(HANDLE, DWORD, LPVOID) { return TRUE; }

extern "C" const XbMicApi *xb_mic_module_api(void)
{
    static XbMicApi a;
    a.size = sizeof(a);
    a.version = XB_MIC_MODULE_VERSION;
    a.hardwareStatus = XNuiGetHardwareStatus;
    a.create = NuiAudioCreate;
    a.registerCallbacks = NuiAudioRegisterCallbacks;
    a.unregisterCallbacks = NuiAudioUnregisterCallbacks;
    a.release = NuiAudioRelease;
    a.xhvCreate = XHV2CreateEngine;
    a.xaudio2Create = XAudio2Create;
    a.xhvVoiceChat = (void *)XHV_VOICECHAT_MODE;
    a.micStatus = XMicGetStatus;
    a.micCapabilities = XMicGetCapabilities;
    a.micStart = XMicStart;
    a.micStop = XMicStop;
    a.micRequest = XMicRequestData;
    a.micGetGain = XMicGetGain;
    a.micSetGain = XMicSetGain;
    return &a;
}
