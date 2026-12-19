// HarissaDC - Dreamcast emulator for the Xbox 360
// Copyright (C) 2026 Mohamed Aymen
// SPDX-License-Identifier: GPL-2.0-only
#include <xtl.h>
#include <xinput2.h>
#include <xaudio2.h>
#include <xhv2.h>
#include <xmic.h>
#include <NuiAudio.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../../core/log.h"
#include "../../hw/maple.h"
#include "../../hw/mic.h"
#include "mic/xb_mic_module.h"
#include "xb_mic.h"

#define MIC_THREAD 5

#define RING 8192u
static s16 s_ring[RING];
static volatile u32 s_wr, s_rd;
static volatile u32 s_blocks, s_dropped;
static volatile int s_feed;

static void ring_push(const s16 *p, u32 n)
{
    u32 wr = s_wr, i;
    if (n > RING - (wr - s_rd))
    {
        s_dropped += n - (RING - (wr - s_rd));
        n = RING - (wr - s_rd);
    }
    for (i = 0; i < n; i++) s_ring[(wr + i) & (RING - 1)] = p[i];
    MemoryBarrier();
    s_wr = wr + n;
    s_blocks++;
}

static int s_wanted, s_source, s_on, s_state, s_device, s_port = -1, s_pollIn, s_retry;
static int s_logged = -1, s_loggedDevice = -1;
static int s_peak;

static const XbMicApi *s_api;
static int s_moduleTried, s_moduleState;

static int module_file(const char *path, const void *data, u32 size)
{
    FILE *f = fopen(path, "rb");
    int ok = 0;
    if (f)
    {
        u8 *b = (u8 *)malloc(size + 1);
        ok = b && fread(b, 1, size + 1, f) == size && !memcmp(b, data, size);
        free(b);
        fclose(f);
    }
    if (ok) return 0;
    f = fopen(path, "wb");
    if (!f) return -1;
    ok = fwrite(data, 1, size, f) == size;
    if (fclose(f)) ok = 0;
    if (!ok) remove(path);
    return ok ? 0 : -1;
}

static int module_load(void)
{
    static const char *const places[2] = { "game:\\harissadc_mic.xex", "cache:\\harissadc_mic.xex" };
    const char *path;
    void *data = NULL;
    ULONG size = 0;
    HMODULE h;
    DWORD error = 0;
    if (s_moduleTried) return s_api != NULL;
    s_moduleTried = 1;
    s_moduleState = XB_MIC_ERROR;
    if (!XGetModuleSection(GetModuleHandle(NULL), "hdcmic", &data, &size) || !data || !size)
    {
        LOG_WARN("[mic] no microphone module in this build");
        return 0;
    }
    path = module_file(places[0], data, size) == 0 ? places[0] : module_file(places[1], data, size) == 0 ? places[1] : NULL;
    if (!path)
    {
        LOG_WARN("[mic] cannot write %s (%lu bytes)", places[0], size);
        return 0;
    }
    h = LoadLibrary(path);
    if (h)
    {
        XbMicModuleApi get = (XbMicModuleApi)GetProcAddress(h, (LPCSTR)XB_MIC_MODULE_ORDINAL);
        const XbMicApi *a = get ? get() : NULL;
        if (a && a->size == sizeof(*a) && a->version == XB_MIC_MODULE_VERSION) s_api = a;
        else error = ERROR_BAD_FORMAT;
    }
    else
        error = GetLastError();
    if (s_api) LOG_INFO("[mic] module %s loaded", path);
    else
    {
        s_moduleState = XB_MIC_UNSUPPORTED;
        LOG_WARN("[mic] module %s refused by this system (error %lu): no microphone", path, error);
    }
    return s_api != NULL;
}

static NUIAUDIO_HANDLE s_nui;
static volatile LONG s_nuiError;

static void nui_data(NUIAUDIO_RESULTS *r)
{
    if (r && r->pOutputMic && s_feed == XB_MIC_DEV_KINECT) ring_push(r->pOutputMic, r->Duration);
}

static void nui_error(HRESULT hr) { s_nuiError = hr ? hr : E_FAIL; }

static int nui_start(void)
{
    UINT32 used = 0;
    HRESULT hr;
    s_nuiError = 0;
    hr = s_api->create(MIC_THREAD, nui_error, NUIAUDIO_CHAT_PIPELINE, s_nui, &used);
    if (FAILED(hr))
    {
        LOG_WARN("[mic] NuiAudioCreate failed: %08lX", (unsigned long)hr);
        return -1;
    }
    s_feed = XB_MIC_DEV_KINECT;
    s_api->registerCallbacks(s_nui, NUIAUDIO_CHAT_PIPELINE, nui_data);
    LOG_INFO("[mic] the Kinect captures, hardware thread %u", used);
    return 0;
}

static void nui_stop(void)
{
    s_api->unregisterCallbacks(s_nui, nui_data);
    s_api->release(s_nui);
}

static IXHV2Engine *s_xhv;
static IXAudio2 *s_xhvXa;
static IXAudio2MasteringVoice *s_xhvMaster;
static int s_xhvTalker[4], s_xhvRetry;
static volatile int s_xhvPort = -1;

static VOID xhv_raw(DWORD user, PVOID data, DWORD size, PBOOL voice)
{
    if (voice) *voice = FALSE;
    if (s_feed == XB_MIC_DEV_HEADSET && (int)user == s_xhvPort && data) ring_push((const s16 *)data, size / 2);
}

static int xhv_start(void)
{
    XHV_PROCESSING_MODE mode = s_api->xhvVoiceChat;
    XHV_INIT_PARAMS p;
    HANDLE worker = 0;
    HRESULT hr;
    int i;
    hr = s_api->xaudio2Create(&s_xhvXa, 0, XboxThread5);
    if (SUCCEEDED(hr)) hr = s_xhvXa->CreateMasteringVoice(&s_xhvMaster, XAUDIO2_DEFAULT_CHANNELS, XAUDIO2_DEFAULT_SAMPLERATE, 0, 0, NULL);
    if (FAILED(hr))
    {
        LOG_WARN("[mic] headset: XAudio2 %08lX", (unsigned long)hr);
        if (s_xhvXa) s_xhvXa->Release();
        s_xhvXa = NULL;
        return -1;
    }
    memset(&p, 0, sizeof(p));
    p.dwMaxRemoteTalkers = 0;
    p.dwMaxLocalTalkers = XHV_MAX_LOCAL_TALKERS;
    p.localTalkerEnabledModes = &mode;
    p.dwNumLocalTalkerEnabledModes = 1;
    p.bCustomVADProvided = TRUE;
    p.bRelaxPrivileges = TRUE;
    p.pfnMicrophoneRawDataReady = xhv_raw;
    p.pXAudio2 = s_xhvXa;
    hr = s_api->xhvCreate(&p, &worker, &s_xhv);
    if (FAILED(hr))
    {
        p.dwMaxRemoteTalkers = 1;
        p.remoteTalkerEnabledModes = &mode;
        p.dwNumRemoteTalkerEnabledModes = 1;
        worker = 0;
        hr = s_api->xhvCreate(&p, &worker, &s_xhv);
    }
    if (FAILED(hr))
    {
        LOG_WARN("[mic] XHV2CreateEngine failed: %08lX", (unsigned long)hr);
        s_xhv = NULL;
        s_xhvMaster->DestroyVoice();
        s_xhvMaster = NULL;
        s_xhvXa->Release();
        s_xhvXa = NULL;
        return -1;
    }
    if (worker)
    {
        XSetThreadProcessor(worker, MIC_THREAD);
        CloseHandle(worker);
    }
    for (i = 0; i < 4; i++)
    {
        s_xhvTalker[i] = SUCCEEDED(s_xhv->RegisterLocalTalker((DWORD)i));
        if (s_xhvTalker[i]) s_xhv->StartLocalProcessingModes((DWORD)i, &mode, 1);
    }
    LOG_INFO("[mic] headset engine ready (controllers %d%d%d%d)", s_xhvTalker[0], s_xhvTalker[1], s_xhvTalker[2], s_xhvTalker[3]);
    return 0;
}

static void xhv_stop(void)
{
    int i;
    if (!s_xhv) return;
    XHV_PROCESSING_MODE mode = s_api->xhvVoiceChat;
    for (i = 0; i < 4; i++)
        if (s_xhvTalker[i])
        {
            s_xhv->StopLocalProcessingModes((DWORD)i, &mode, 1);
            s_xhv->UnregisterLocalTalker((DWORD)i);
            s_xhvTalker[i] = 0;
        }
    s_xhv->Release();
    s_xhv = NULL;
    s_xhvPort = -1;
    s_xhvMaster->DestroyVoice();
    s_xhvMaster = NULL;
    s_xhvXa->Release();
    s_xhvXa = NULL;
    LOG_INFO("[mic] headset engine stopped");
}

static int xhv_seen(void)
{
    DWORD i;
    for (i = 0; i < 4; i++)
    {
        XINPUT_CAPABILITIES c;
        if (XInputGetCapabilities(i, 0, &c) == ERROR_SUCCESS && (c.Flags & XINPUT_CAPS_VOICE_SUPPORTED)) return 1;
    }
    return 0;
}

static int xhv_headset(void)
{
    int i, port = -1;
    DWORD flags;
    if (!s_xhv) return -1;
    for (i = 0; i < 4 && port < 0; i++)
        if (s_xhvTalker[i] && s_xhv->IsHeadsetPresent((DWORD)i) && !s_xhv->IsSharedMicPresent((DWORD)i)) port = i;
    flags = s_xhv->GetDataReadyFlags();
    for (i = 0; i < 4; i++)
        if (flags & (1u << (XHV_VOICECHAT_DATA_READY_OFFSET + i)))
        {
            BYTE buf[XHV_MAX_VOICECHAT_PACKETS * XHV_VOICECHAT_MODE_PACKET_SIZE];
            DWORD size = sizeof(buf), packets = 0;
            s_xhv->GetLocalChatData((DWORD)i, buf, &size, &packets);
        }
    return port;
}

#define XM_BUF 8192
static HANDLE s_xmThread;
static volatile int s_xmQuit;
static volatile DWORD s_xmErr;
static DWORD s_xmDev, s_xmFrames, s_xmFrameLen;
static int s_xmDecim;
static u8 s_xmBuf[2][XM_BUF];
static WORD s_xmLen[2][XMIC_FRAME_MAX];
static XOVERLAPPED s_xmOv[2];
static int s_xmPending[2];

static int xm_find(void)
{
    int i;
    for (i = 0; i < 4; i++)
    {
        DWORD st = s_api->micStatus(XInput2MicDevice((DWORD)i));
        if (st == XMICSTATUS_CONNECTED || st == XMICSTATUS_STARTED) return i;
    }
    return -1;
}

static void xm_issue(int k)
{
    DWORD e;
    memset(&s_xmOv[k], 0, sizeof(s_xmOv[k]));
    memset(s_xmLen[k], 0, sizeof(s_xmLen[k]));
    e = s_api->micRequest(s_xmDev, s_xmFrames, s_xmBuf[k], s_xmLen[k], &s_xmOv[k]);
    s_xmPending[k] = e == ERROR_IO_PENDING || e == ERROR_SUCCESS;
    if (!s_xmPending[k]) s_xmErr = e;
}

static DWORD WINAPI xm_main(LPVOID)
{
    s32 acc = 0, accN = 0, x1 = 0, y1 = 0;
    s16 out[XM_BUF / 4];
    int k;
    xm_issue(0);
    xm_issue(1);
    while (!s_xmQuit && (s_xmPending[0] || s_xmPending[1]))
    {
        for (k = 0; k < 2; k++)
            if (s_xmPending[k] && XHasOverlappedIoCompleted(&s_xmOv[k]))
            {
                u32 f, n = 0;
                s_xmPending[k] = 0;
                for (f = 0; f < s_xmFrames; f++)
                {
                    const s16 *p = (const s16 *)(s_xmBuf[k] + f * s_xmFrameLen);
                    u32 i, cnt = s_xmLen[k][f] / 2;
                    for (i = 0; i < cnt && n < sizeof(out) / sizeof(out[0]); i++)
                    {
                        acc += p[i];
                        if (++accN == s_xmDecim)
                        {
                            s32 x = acc / s_xmDecim, y = x - x1 + (y1 * 255 >> 8);
                            x1 = x;
                            y1 = y;
                            out[n++] = (s16)(y < -32768 ? -32768 : y > 32767 ? 32767 : y);
                            acc = accN = 0;
                        }
                    }
                }
                if (n && s_feed == XB_MIC_DEV_USB) ring_push(out, n);
                if (s_api->micStatus(s_xmDev) == XMICSTATUS_STARTED) xm_issue(k);
            }
        Sleep(2);
    }
    return 0;
}

static int xm_start(int port)
{
    XMICCAPABILITIES caps;
    DWORD e, flag, rate, frameLen = 0;
    float gain = 0;
    s_xmDev = XInput2MicDevice((DWORD)port);
    memset(&caps, 0, sizeof(caps));
    e = s_api->micCapabilities(s_xmDev, &caps);
    if (e != ERROR_SUCCESS)
    {
        LOG_WARN("[mic] USB microphone: XMicGetCapabilities %lu", e);
        return -1;
    }
    flag = (caps.dwSampleRatesSupported & XMICSAMPLERATE_32000) ? XMICSAMPLERATE_32000 : XMICSAMPLERATE_48000;
    rate = flag == XMICSAMPLERATE_32000 ? 32000 : 48000;
    e = s_api->micStart(s_xmDev, flag, &frameLen, NULL);
    if (e != ERROR_SUCCESS || !frameLen)
    {
        LOG_WARN("[mic] USB microphone: XMicStart %lu", e);
        return -1;
    }
    if (s_api->micGetGain(s_xmDev, XMICGAIN_MAX, &gain) == ERROR_SUCCESS) s_api->micSetGain(s_xmDev, gain, NULL);
    s_xmFrameLen = frameLen;
    s_xmFrames = (caps.dwFeatures & XMICFEATURE_WIRELESS) ? 1 : 8;
    while (s_xmFrames > 1 && s_xmFrames * frameLen > XM_BUF) s_xmFrames--;
    s_xmDecim = (int)(rate / MIC_HOST_RATE);
    s_xmQuit = 0;
    s_xmErr = 0;
    s_feed = XB_MIC_DEV_USB;
    s_xmThread = CreateThread(NULL, 64 * 1024, xm_main, NULL, CREATE_SUSPENDED, NULL);
    if (!s_xmThread)
    {
        s_feed = XB_MIC_DEV_NONE;
        s_api->micStop(s_xmDev, NULL);
        return -1;
    }
    XSetThreadProcessor(s_xmThread, MIC_THREAD);
    ResumeThread(s_xmThread);
    LOG_INFO("[mic] the USB microphone captures (%04X:%04X, %lu Hz, gain %d%%), hardware thread %d", caps.wVendorId, caps.wProductId,
             rate, (int)(gain * 100), MIC_THREAD);
    return 0;
}

static void xm_stop(void)
{
    if (!s_xmThread) return;
    s_xmQuit = 1;
    WaitForSingleObject(s_xmThread, 1000);
    CloseHandle(s_xmThread);
    s_xmThread = NULL;
    s_api->micStop(s_xmDev, NULL);
    {
        DWORD t0 = GetTickCount();
        while (((s_xmPending[0] && !XHasOverlappedIoCompleted(&s_xmOv[0])) || (s_xmPending[1] && !XHasOverlappedIoCompleted(&s_xmOv[1]))) &&
               GetTickCount() - t0 < 500)
            Sleep(2);
    }
    s_xmPending[0] = s_xmPending[1] = 0;
    if (s_xmErr) LOG_WARN("[mic] USB microphone: XMicRequestData %lu", s_xmErr);
}

static const char *device_name(int d)
{
    return d == XB_MIC_DEV_KINECT ? "the Kinect" : d == XB_MIC_DEV_HEADSET ? "the headset" : d == XB_MIC_DEV_USB ? "the USB microphone" : "none";
}

static void capture_stop(void)
{
    int was = s_on;
    if (!s_on) return;
    s_feed = XB_MIC_DEV_NONE;
    if (was == XB_MIC_DEV_KINECT) nui_stop();
    else if (was == XB_MIC_DEV_USB) xm_stop();
    else if (was == XB_MIC_DEV_HEADSET) s_xhvPort = -1;
    s_on = 0;
    LOG_INFO("[mic] capture stopped (%s): %u blocks, %u samples lost, peak %d", device_name(was), s_blocks, s_dropped, s_peak);
}

static void capture_start(void)
{
    int r = -1;
    s_rd = s_wr;
    s_blocks = s_dropped = 0;
    s_peak = 0;
    if (s_device == XB_MIC_DEV_KINECT) r = nui_start();
    else if (s_device == XB_MIC_DEV_USB) r = xm_start(s_port);
    else if (s_device == XB_MIC_DEV_HEADSET)
    {
        s_xhvPort = s_port;
        s_feed = XB_MIC_DEV_HEADSET;
        LOG_INFO("[mic] the headset of controller %d captures", s_port + 1);
        r = 0;
    }
    if (r == 0) s_on = s_device;
    else
    {
        s_state = XB_MIC_ERROR;
        s_retry = 5;
    }
}

static void poll_devices(void)
{
    static const char *const names[] = { "off", "no device", "starting", "ready", "error", "not supported by this system" };
    int device = XB_MIC_DEV_NONE, state = XB_MIC_ABSENT, port = -1;
    if (!module_load())
    {
        s_state = s_moduleState;
        s_device = XB_MIC_DEV_NONE;
    }
    else
    {
        int head = -1, usb = -1;
        DWORD hw = 0;
        if (s_source == XB_MIC_SRC_AUTO || s_source == XB_MIC_SRC_HEADSET)
        {
            if (!xhv_seen())
            {
                if (s_xhv && s_on != XB_MIC_DEV_HEADSET) xhv_stop();
            }
            else if (!s_xhv && s_xhvRetry > 0)
                s_xhvRetry--;
            else if (!s_xhv && xhv_start() != 0)
                s_xhvRetry = 10;
            head = xhv_headset();
        }
        if (s_source == XB_MIC_SRC_AUTO || s_source == XB_MIC_SRC_USB) usb = s_on == XB_MIC_DEV_USB ? s_port : xm_find();
        if (s_source == XB_MIC_SRC_AUTO || s_source == XB_MIC_SRC_KINECT) hw = s_api->hardwareStatus();
        if (head >= 0)
        {
            device = XB_MIC_DEV_HEADSET;
            port = head;
            state = XB_MIC_READY;
        }
        else if (usb >= 0)
        {
            device = XB_MIC_DEV_USB;
            port = usb;
            state = XB_MIC_READY;
        }
        else if (hw & XNUI_HARDWARE_STATUS_CONNECTED)
        {
            device = XB_MIC_DEV_KINECT;
            state = (hw & XNUI_HARDWARE_STATUS_ERROR) ? XB_MIC_ERROR : (hw & XNUI_HARDWARE_STATUS_READY) ? XB_MIC_READY : XB_MIC_WAIT;
        }
        if (s_nuiError)
        {
            LOG_WARN("[mic] NuiAudio stopped: %08lX", (unsigned long)s_nuiError);
            if (s_on == XB_MIC_DEV_KINECT) capture_stop();
            s_nuiError = 0;
            s_retry = 2;
        }
        if (s_on && (s_on != device || s_port != port)) capture_stop();
        if (s_on == XB_MIC_DEV_USB && !s_xmPending[0] && !s_xmPending[1]) capture_stop();
        if (s_retry > 0) s_retry--;
        s_device = device;
        s_port = port;
        s_state = state;
    }
    maple_set_microphone(s_state == XB_MIC_WAIT || s_state == XB_MIC_READY || (s_state == XB_MIC_ERROR && s_device != XB_MIC_DEV_NONE));
    if (s_state != s_logged || s_device != s_loggedDevice)
    {
        s_logged = s_state;
        s_loggedDevice = s_device;
        if (s_device == XB_MIC_DEV_NONE) LOG_INFO("[mic] %s", s_state == XB_MIC_ABSENT ? "no microphone found" : names[s_state]);
        else if (s_port >= 0) LOG_INFO("[mic] %s (controller %d): %s", device_name(s_device), s_port + 1, names[s_state]);
        else LOG_INFO("[mic] %s: %s", device_name(s_device), names[s_state]);
    }
}

void xb_mic_want(int wanted, int source)
{
    if ((!wanted && s_wanted) || (wanted && source != s_source)) xb_mic_stop();
    s_wanted = wanted;
    s_source = source;
}

void xb_mic_game(int wanted, int source)
{
    xb_mic_stop();
    s_wanted = wanted;
    s_source = source;
}

void xb_mic_stop(void)
{
    capture_stop();
    if (s_api) xhv_stop();
    maple_set_microphone(0);
    s_wanted = 0;
    s_state = XB_MIC_OFF;
    s_device = XB_MIC_DEV_NONE;
    s_port = -1;
    s_logged = s_loggedDevice = -1;
    s_pollIn = 0;
    s_retry = s_xhvRetry = 0;
}

int xb_mic_device(void) { return s_device; }

int xb_mic_frame(void)
{
    u32 n;
    if (!s_wanted) return XB_MIC_OFF;
    if (--s_pollIn <= 0)
    {
        s_pollIn = 60;
        poll_devices();
    }
    if (s_state == XB_MIC_READY && !s_on && !s_retry && mic_sampling()) capture_start();
    if (!s_on) return s_state;
    n = s_wr - s_rd;
    MemoryBarrier();
    if (n > RING / 2)
    {
        s_rd += n - 800;
        n = 800;
    }
    while (n)
    {
        s16 pcm[512];
        u32 k = n < 512 ? n : 512, i;
        for (i = 0; i < k; i++)
        {
            int v = pcm[i] = s_ring[(s_rd + i) & (RING - 1)];
            if (v < 0) v = -v;
            if (v > s_peak) s_peak = v;
        }
        s_rd += k;
        n -= k;
        mic_push(pcm, k);
    }
    return s_state;
}
