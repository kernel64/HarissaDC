// HarissaDC - Dreamcast emulator for the Xbox 360
// Copyright (C) 2026 Mohamed Aymen
// SPDX-License-Identifier: GPL-2.0-only
#ifndef XB_MIC_MODULE_H
#define XB_MIC_MODULE_H

#define XB_MIC_MODULE_VERSION 3
#define XB_MIC_MODULE_ORDINAL 1

struct XbMicApi
{
    DWORD size, version;
    decltype(&XNuiGetHardwareStatus) hardwareStatus;
    decltype(&NuiAudioCreate) create;
    decltype(&NuiAudioRegisterCallbacks) registerCallbacks;
    decltype(&NuiAudioUnregisterCallbacks) unregisterCallbacks;
    decltype(&NuiAudioRelease) release;
    decltype(&XHV2CreateEngine) xhvCreate;
    decltype(&XAudio2Create) xaudio2Create;
    void *xhvVoiceChat;
    decltype(&XMicGetStatus) micStatus;
    decltype(&XMicGetCapabilities) micCapabilities;
    decltype(&XMicStart) micStart;
    decltype(&XMicStop) micStop;
    decltype(&XMicRequestData) micRequest;
    decltype(&XMicGetGain) micGetGain;
    decltype(&XMicSetGain) micSetGain;
};

typedef const XbMicApi *(*XbMicModuleApi)(void);

#endif
