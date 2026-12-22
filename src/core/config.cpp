// HarissaDC - Dreamcast emulator for the Xbox 360
// Copyright (C) 2026 Mohamed Aymen
// SPDX-License-Identifier: GPL-2.0-only
#include "config.h"

#include <stdio.h>
#include <string.h>

#include "ini.h"
#include "log.h"

static const char *const s_vmuScreens[5] = { "off", "topleft", "topright", "bottomleft", "bottomright" };

int config_vmu_corner(int player, int v)
{
    int left;
    if (v < 1 || v > 4) return 0;
    left = v == 1 || v == 3;
    return player < 2 ? (left ? 1 : 2) : (left ? 3 : 4);
}

void config_defaults(Config *c)
{
    memset(c, 0, sizeof(*c));
    c->logLevel = LOG_LEVEL_INFO;
    strcpy(c->biosDir, "game:\\bios");
    strcpy(c->gamesDir, "game:\\games");
    c->mountDrives = 1;
    c->showLog = 1;
    c->toneHz = 0;
    c->biosMode = BIOS_HLE;
    c->cheatOn = -1;
    c->useJit = 1;
    c->gpuRender = 1;
    c->soundThread = 1;
    c->audioStretch = 1;
    c->armJit = 1;
    c->fastFpu = 1;
    c->jitSplit = 1;
    c->jitSkips = 1;
    c->jitJoins = 1;
    c->jitNative = 1;
    c->rawVertices = 1;
    {
        int p;
        for (p = 0; p < PAD_PLAYERS; p++)
        {
            config_pad_defaults(c->padMap[p], &c->padStick[p]);
            c->padDead[p] = 24;
            c->padRange[p] = 100;
        }
    }
    c->zoom = 100;
    c->sideFill = 1;
    c->artDownload = 1;
    c->rumble = 1;
    c->vsync = 1;
    c->updateCheck = 1;
    c->hugeDepth = 1;
    c->fastMem = 1;
    c->idleSkip = 1;
    c->sh4Clock = -1;
    c->rotate = -1;
    c->freePlay = 1;
    c->gamePatch = 1;
    c->transSort = 1;
    c->modVols = 1;
    c->transDepth = 1;
    c->fog = 1;
    c->gpuDisplay = 1;
    c->region = -1;
    c->smooth = 1;
}

static const char *const s_padSrcKey[PADSRC_COUNT] = { "none", "a", "b", "x", "y", "lb", "rb", "lt", "rt", "start", "ls", "rs", "dup", "ddown", "dleft", "dright",
                                                       "lsup", "lsdown", "lsleft", "lsright", "rsup", "rsdown", "rsleft", "rsright" };
static const char *const s_padSrcName[PADSRC_COUNT] = { "None", "A", "B", "X", "Y", "LB", "RB", "LT", "RT", "START",
                                                        "Left stick click", "Right stick click", "D-pad up", "D-pad down",
                                                        "D-pad left", "D-pad right", "Left stick up", "Left stick down",
                                                        "Left stick left", "Left stick right", "Right stick up", "Right stick down",
                                                        "Right stick left", "Right stick right" };
static const char *const s_padInKey[PADIN_COUNT] = { "map_a", "map_b", "map_x", "map_y", "map_start", "map_l", "map_r", "map_up", "map_down", "map_left", "map_right" };
static const char *const s_padInName[PADIN_COUNT] = { "A", "B", "X", "Y", "Start", "L trigger", "R trigger", "D-pad up", "D-pad down", "D-pad left", "D-pad right" };

const char *config_pad_source_key(int src) { return src >= 0 && src < PADSRC_COUNT ? s_padSrcKey[src] : "none"; }
const char *config_pad_source_name(int src) { return src >= 0 && src < PADSRC_COUNT ? s_padSrcName[src] : "None"; }
const char *config_pad_input_name(int in) { return in >= 0 && in < PADIN_COUNT ? s_padInName[in] : "?"; }

void config_pad_defaults(u32 map[PADIN_COUNT], int *stick)
{
    map[PADIN_A] = 1u << PADSRC_A;
    map[PADIN_B] = 1u << PADSRC_B;
    map[PADIN_X] = 1u << PADSRC_X;
    map[PADIN_Y] = 1u << PADSRC_Y;
    map[PADIN_START] = 1u << PADSRC_START;
    map[PADIN_L] = 1u << PADSRC_LT;
    map[PADIN_R] = 1u << PADSRC_RT;
    map[PADIN_UP] = 1u << PADSRC_DUP;
    map[PADIN_DOWN] = 1u << PADSRC_DDOWN;
    map[PADIN_LEFT] = 1u << PADSRC_DLEFT;
    map[PADIN_RIGHT] = 1u << PADSRC_DRIGHT;
    *stick = PAD_STICK_LEFT;
}

u32 config_stick_dirs(int x, int y)
{
    const s64 t = 13107;
    s64 ax = x < 0 ? -(s64)x : x, ay = y < 0 ? -(s64)y : y;
    u32 d = 0;
    if (ax * ax + ay * ay <= t * t) return 0;
    if (ay * 10000 > ax * 4142) d |= y > 0 ? 1u : 2u;
    if (ax * 10000 > ay * 4142) d |= x < 0 ? 4u : 8u;
    return d;
}

static const int s_dpadIn[4] = { PADIN_UP, PADIN_DOWN, PADIN_LEFT, PADIN_RIGHT };
static const u32 s_stickDirs = 0xFFu << PADSRC_LSUP;

int config_pad_stick_dpad(const u32 map[PADIN_COUNT])
{
    int stick, k;
    u32 any = 0;
    for (k = 0; k < 4; k++) any |= map[s_dpadIn[k]] & s_stickDirs;
    if (!any) return -1;
    for (stick = PAD_STICK_LEFT; stick <= PAD_STICK_RIGHT; stick++)
    {
        int first = stick == PAD_STICK_LEFT ? PADSRC_LSUP : PADSRC_RSUP;
        for (k = 0; k < 4; k++)
            if ((map[s_dpadIn[k]] & s_stickDirs) != 1u << (first + k)) break;
        if (k == 4) return stick;
    }
    return -2;
}

void config_pad_set_stick_dpad(u32 map[PADIN_COUNT], int stick)
{
    int k;
    for (k = 0; k < 4; k++)
    {
        map[s_dpadIn[k]] &= ~s_stickDirs;
        if (stick == PAD_STICK_LEFT || stick == PAD_STICK_RIGHT)
            map[s_dpadIn[k]] |= 1u << ((stick == PAD_STICK_LEFT ? PADSRC_LSUP : PADSRC_RSUP) + k);
    }
}

static u32 pad_sources(const char *v)
{
    u32 mask = 0;
    while (*v)
    {
        char name[16];
        int n = 0, src;
        while (*v == ' ' || *v == '+' || *v == ',') v++;
        while (*v && *v != '+' && *v != ',' && *v != ' ' && n < 15) name[n++] = *v++;
        name[n] = 0;
        for (src = 1; src < PADSRC_COUNT; src++)
            if (n && ini_key_is(name, s_padSrcKey[src])) mask |= 1u << src;
        while (*v && *v != '+' && *v != ',') v++;
    }
    return mask;
}

static int pad_key(Config *c, const char *key, const char *value)
{
    int p = 0, in;
    if ((key[0] == 'p' || key[0] == 'P') && key[1] >= '2' && key[1] <= '0' + PAD_PLAYERS && key[2] == '_')
    {
        p = key[1] - '1';
        key += 3;
    }
    if (ini_key_is(key, "stick"))
    {
        c->padStick[p] = ini_key_is(value, "right") ? PAD_STICK_RIGHT : ini_key_is(value, "none") ? PAD_STICK_NONE : PAD_STICK_LEFT;
        return 1;
    }
    if (ini_key_is(key, "deadzone"))
    {
        int v = ini_int(value, c->padDead[p]);
        c->padDead[p] = v < 0 ? 0 : v > 60 ? 60 : v;
        return 1;
    }
    if (ini_key_is(key, "sensitivity"))
    {
        int v = ini_int(value, c->padRange[p]);
        c->padRange[p] = v < 50 ? 50 : v > 150 ? 150 : v;
        return 1;
    }
    if (ini_key_is(key, "invert"))
    {
        c->padInvert[p] = ini_int(value, c->padInvert[p]) & 3;
        return 1;
    }
    if (ini_key_is(key, "vmuscreen"))
    {
        for (in = 0; in < 5; in++)
            if (ini_key_is(value, s_vmuScreens[in])) c->vmuScreen[p] = config_vmu_corner(p, in);
        return 1;
    }
    for (in = 0; in < PADIN_COUNT; in++)
        if (ini_key_is(key, s_padInKey[in]))
        {
            c->padMap[p][in] = pad_sources(value);
            return 1;
        }
    return 0;
}

static void copy_path(char *dst, const char *src)
{
    strncpy(dst, src, CONFIG_PATH_MAX - 1);
    dst[CONFIG_PATH_MAX - 1] = 0;
}

struct ConfigParse
{
    Config *c;
    int unknown;
};

static int on_key(void *user, const char *section, const char *key, const char *value, int line)
{
    ConfigParse *p = (ConfigParse *)user;
    Config *c = p->c;
    (void)section;
    if (ini_key_is(key, "loglevel")) c->logLevel = ini_int(value, c->logLevel);
    else if (ini_key_is(key, "biosdir")) copy_path(c->biosDir, value);
    else if (ini_key_is(key, "bios"))
        c->biosMode = ini_key_is(value, "real") ? BIOS_REAL : ini_key_is(value, "auto") ? BIOS_AUTO : BIOS_HLE;
    else if (ini_key_is(key, "forceregion"))
        c->region = ini_key_is(value, "jp") ? 0 : ini_key_is(value, "us") ? 1 : ini_key_is(value, "eu") ? 2 : -1;
    else if (ini_key_is(key, "region")) {}
    else if (ini_key_is(key, "gamesdir")) copy_path(c->gamesDir, value);
    else if (ini_key_is(key, "mountdrives")) c->mountDrives = ini_bool(value, c->mountDrives);
    else if (ini_key_is(key, "showlog")) c->showLog = ini_bool(value, c->showLog);
    else if (ini_key_is(key, "diag")) c->diag = ini_int(value, c->diag);
    else if (ini_key_is(key, "exitafter")) c->exitAfter = ini_int(value, c->exitAfter);
    else if (ini_key_is(key, "savestateat")) c->saveStateAt = ini_int(value, c->saveStateAt);
    else if (ini_key_is(key, "loadstate")) c->loadState = ini_int(value, c->loadState);
    else if (ini_key_is(key, "tracefield")) c->traceField = ini_int(value, c->traceField);
    else if (ini_key_is(key, "sampler")) c->sampler = ini_bool(value, c->sampler);
    else if (ini_key_is(key, "gunx")) c->gunX = ini_int(value, c->gunX);
    else if (ini_key_is(key, "guny")) c->gunY = ini_int(value, c->gunY);
    else if (ini_key_is(key, "gunhpos")) c->gunHpos = ini_int(value, c->gunHpos);
    else if (ini_key_is(key, "freeplay")) c->freePlay = ini_bool(value, c->freePlay);
    else if (ini_key_is(key, "machine")) c->machine = ini_key_is(value, "naomi") ? 1 : 0;
    else if (ini_key_is(key, "mmusq")) c->mmuSq = ini_key_is(value, "on") ? 1 : ini_key_is(value, "off") ? 2 : 0;
    else if (ini_key_is(key, "renderwait")) c->renderWait = ini_key_is(value, "late") ? 1 : ini_key_is(value, "wait") ? 2 : 0;
    else if (ini_key_is(key, "gamepatch")) c->gamePatch = ini_bool(value, c->gamePatch);
    else if (ini_key_is(key, "renderoverlap")) c->renderOverlap = ini_key_is(value, "on") ? 1 : ini_key_is(value, "off") ? 2 : 0;
    else if (ini_key_is(key, "fbreadback")) c->fbReadback = ini_key_is(value, "on") ? 1 : ini_key_is(value, "off") ? 2 : 0;
    else if (ini_key_is(key, "cable")) c->cable = ini_key_is(value, "vga") ? 1 : ini_key_is(value, "rgb") ? 2 : 0;
    else if (ini_key_is(key, "taskip")) c->taSkip = ini_bool(value, c->taSkip);
    else if (ini_key_is(key, "audioms")) c->audioMs = ini_int(value, c->audioMs);
    else if (ini_key_is(key, "audiostretch")) c->audioStretch = ini_bool(value, c->audioStretch);
    else if (ini_key_is(key, "slice")) c->slice = ini_int(value, c->slice);
    else if (ini_key_is(key, "fastfpu")) c->fastFpu = ini_bool(value, c->fastFpu);
    else if (ini_key_is(key, "jitsplit")) c->jitSplit = ini_bool(value, c->jitSplit);
    else if (ini_key_is(key, "jitskips")) c->jitSkips = ini_bool(value, c->jitSkips);
    else if (ini_key_is(key, "jitjoins")) c->jitJoins = ini_bool(value, c->jitJoins);
    else if (ini_key_is(key, "jitnative")) c->jitNative = ini_bool(value, c->jitNative);
    else if (ini_key_is(key, "rawvertices")) c->rawVertices = ini_bool(value, c->rawVertices);
    else if (pad_key(c, key, value)) {}
    else if (ini_key_is(key, "fxaa")) c->fxaa = ini_bool(value, c->fxaa);
    else if (ini_key_is(key, "sharpen")) c->sharpen = ini_int(value, c->sharpen) & 3;
    else if (ini_key_is(key, "blur")) c->blur = ini_int(value, c->blur) & 3;
    else if (ini_key_is(key, "screen")) c->screen = ini_int(value, c->screen);
    else if (ini_key_is(key, "brightness")) c->brightness = ini_int(value, c->brightness);
    else if (ini_key_is(key, "zoom")) c->zoom = ini_int(value, c->zoom);
    else if (ini_key_is(key, "posx")) c->posX = ini_int(value, c->posX);
    else if (ini_key_is(key, "posy")) c->posY = ini_int(value, c->posY);
    else if (ini_key_is(key, "fpubench")) c->fpuBench = ini_bool(value, c->fpuBench);
    else if (ini_key_is(key, "lang"))
    {
        strncpy(c->lang, value, sizeof(c->lang) - 1);
        c->lang[sizeof(c->lang) - 1] = 0;
    }
    else if (ini_key_is(key, "uilang"))
    {
        strncpy(c->uiLang, value, sizeof(c->uiLang) - 1);
        c->uiLang[sizeof(c->uiLang) - 1] = 0;
    }
    else if (ini_key_is(key, "xinput"))
    {
        strncpy(c->xinput, value, sizeof(c->xinput) - 1);
        c->xinput[sizeof(c->xinput) - 1] = 0;
    }
    else if (ini_key_is(key, "fastmem")) c->fastMem = ini_bool(value, c->fastMem);
    else if (ini_key_is(key, "sh4clock")) c->sh4Clock = ini_key_is(value, "auto") ? -1 : ini_int(value, c->sh4Clock);
    else if (ini_key_is(key, "idleskip")) c->idleSkip = ini_bool(value, c->idleSkip);
    else if (ini_key_is(key, "transsort")) c->transSort = ini_bool(value, c->transSort);
    else if (ini_key_is(key, "modvols")) c->modVols = ini_bool(value, c->modVols);
    else if (ini_key_is(key, "countdown")) c->countdown = ini_key_is(value, "on") || ini_key_is(value, "1") ? 1 : ini_key_is(value, "off") || ini_key_is(value, "0") ? 2 : 0;
    else if (ini_key_is(key, "kblayout")) c->kbLayout = ini_key_is(value, "qwerty") ? 1 : ini_key_is(value, "azerty") ? 2 : 0;
    else if (ini_key_is(key, "keyboard"))
        c->keyboard = ini_key_is(value, "off") || ini_key_is(value, "0") ? 5 : value[0] >= '1' && value[0] <= '4' && !value[1] ? value[0] - '0' : 0;
    else if (ini_key_is(key, "slowcpu"))
    {
        int pct = ini_int(value, 0);
        c->slowCpu = ini_key_is(value, "on") || ini_key_is(value, "1") ? 1 : ini_key_is(value, "off") || ini_key_is(value, "0") ? 2
                   : pct >= CONFIG_CPU_MIN && pct <= 100 ? pct : 0;
    }
    else if (ini_key_is(key, "palshader")) c->palShader = ini_key_is(value, "on") ? 1 : ini_key_is(value, "off") ? 2 : 0;
    else if (ini_key_is(key, "exactdepth")) c->exactDepth = ini_key_is(value, "on") || ini_key_is(value, "1") ? 1 : ini_key_is(value, "off") || ini_key_is(value, "0") ? 2 : 0;
    else if (ini_key_is(key, "hugedepth")) c->hugeDepth = ini_bool(value, c->hugeDepth);
    else if (ini_key_is(key, "transdepth")) c->transDepth = ini_bool(value, c->transDepth);
    else if (ini_key_is(key, "fog")) c->fog = ini_bool(value, c->fog);
    else if (ini_key_is(key, "aicatrace")) c->aicaTrace = ini_bool(value, c->aicaTrace);
    else if (ini_key_is(key, "soundlag")) c->soundLag = ini_int(value, c->soundLag);
    else if (ini_key_is(key, "scenedump")) c->sceneDump = ini_int(value, c->sceneDump);
    else if (ini_key_is(key, "scenedumpcount")) c->sceneDumpCount = ini_int(value, c->sceneDumpCount);
    else if (ini_key_is(key, "gpudump")) c->gpuDump = ini_int(value, c->gpuDump);
    else if (ini_key_is(key, "gpudumpcount")) c->gpuDumpCount = ini_int(value, c->gpuDumpCount);
    else if (ini_key_is(key, "scenedumpevery")) c->sceneDumpEvery = ini_int(value, c->sceneDumpEvery);
    else if (ini_key_is(key, "selftest")) c->selfTest = ini_bool(value, c->selfTest);
    else if (ini_key_is(key, "soundthread")) c->soundThread = ini_bool(value, c->soundThread);
    else if (ini_key_is(key, "armjit")) c->armJit = ini_bool(value, c->armJit);
    else if (ini_key_is(key, "tonehz")) c->toneHz = ini_int(value, c->toneHz);
    else if (ini_key_is(key, "cpu")) c->useJit = !ini_key_is(value, "interp");
    else if (ini_key_is(key, "renderer")) c->gpuRender = !ini_key_is(value, "soft");
    else if (ini_key_is(key, "gpudisplay")) c->gpuDisplay = ini_int(value, c->gpuDisplay) != 0;
    else if (ini_key_is(key, "showfps")) c->showFps = ini_int(value, c->showFps) & 3;
    else if (ini_key_is(key, "vsync")) c->vsync = ini_int(value, c->vsync) % 3;
    else if (ini_key_is(key, "wavdump")) c->wavDump = ini_int(value, c->wavDump);
    else if (ini_key_is(key, "wavdumpat")) c->wavDumpAt = ini_int(value, c->wavDumpAt);
    else if (ini_key_is(key, "texfilter")) c->texFilter = ini_int(value, c->texFilter) % 3;
    else if (ini_key_is(key, "resolution")) c->renderScale = ini_key_is(value, "1x") || ini_key_is(value, "1") ? 1 : 0;
    else if (ini_key_is(key, "artall")) c->artAll = ini_int(value, c->artAll);
    else if (ini_key_is(key, "updatecheck")) c->updateCheck = ini_int(value, c->updateCheck);
    else if (ini_key_is(key, "rumble")) c->rumble = ini_bool(value, c->rumble);
    else if (ini_key_is(key, "mic")) c->mic = ini_key_is(value, "off") || ini_key_is(value, "0") ? 1 : ini_key_is(value, "kinect") ? 2 : ini_key_is(value, "headset") ? 3 : ini_key_is(value, "usb") ? 4 : 0;
    else if (ini_key_is(key, "vmu")) c->vmuShared = ini_key_is(value, "shared");
    else if (ini_key_is(key, "cdaudio")) c->cdRealtime = ini_key_is(value, "realtime") || ini_bool(value, 0);
    else if (ini_key_is(key, "lightgun")) c->lightGun = ini_bool(value, c->lightGun);
    else if (ini_key_is(key, "rotate")) c->rotate = ini_key_is(value, "auto") ? -1 : ini_int(value, c->rotate);
    else if (ini_key_is(key, "artdownload")) c->artDownload = ini_int(value, c->artDownload);
    else if (ini_key_is(key, "display"))
        c->display = ini_key_is(value, "4:3") ? CONFIG_DISPLAY_43 : ini_key_is(value, "16:9") ? CONFIG_DISPLAY_169 : CONFIG_DISPLAY_AUTO;
    else if (ini_key_is(key, "aspect")) c->aspect = ini_key_is(value, "stretch") ? 1 : 0;
    else if (ini_key_is(key, "widescreen"))
        c->widescreen = ini_key_is(value, "auto") || ini_key_is(value, "1") || ini_key_is(value, "on") ? CONFIG_WIDE_AUTO
                        : ini_key_is(value, "reveal") || ini_key_is(value, "2")                         ? CONFIG_WIDE_REVEAL
                        : ini_key_is(value, "anamorphic") || ini_key_is(value, "3")                     ? CONFIG_WIDE_ANAMORPHIC
                                                                                                         : CONFIG_WIDE_OFF;
    else if (ini_key_is(key, "sides")) c->sideFill = !ini_key_is(value, "black") && !ini_key_is(value, "0");
    else if (ini_key_is(key, "smooth")) c->smooth = ini_bool(value, c->smooth);
    else if (ini_key_is(key, "lastgame")) copy_path(c->lastGame, value);
    else if (ini_key_is(key, "autoboot")) c->autoBoot = ini_bool(value, c->autoBoot);
    else if (ini_key_is(key, "disc")) copy_path(c->disc, value);
    else if (ini_key_is(key, "datadir")) copy_path(c->dataDir, value);
    else if (ini_key_is(key, "exitto")) c->exitToDash = ini_key_is(value, "dashboard");
    else if (ini_key_is(key, "rendertest")) copy_path(c->renderTest, value);
    else if (ini_key_is(key, "cheats"))
    {
        strncpy(c->cheats, value, sizeof(c->cheats) - 1);
        c->cheats[sizeof(c->cheats) - 1] = 0;
    }
    else if (ini_key_is(key, "cheaton")) c->cheatOn = ini_int(value, -1);
    else if (ini_key_is(key, "jittrail")) c->jitTrail = ini_bool(value, 0);
    else if (ini_key_is(key, "xboxach")) c->xboxAch = ini_bool(value, c->xboxAch);
    else if (ini_key_is(key, "achievements")) c->achievements = ini_bool(value, c->achievements);
    else if (ini_key_is(key, "ratest")) c->raTest = ini_int(value, 0);
    else if (ini_key_is(key, "ratoast")) c->raToast = ini_int(value, 0);
    else if (ini_key_is(key, "achat")) c->achAt = ini_int(value, 0);
    else if (ini_key_is(key, "nonet")) c->noNet = ini_int(value, 0);
    else if (ini_key_is(key, "dumpblocks")) copy_path(c->dumpBlocks, value);
    else if (ini_key_is(key, "dumpblocksat")) c->dumpBlocksAt = ini_int(value, c->dumpBlocksAt);
    else if (ini_key_is(key, "jitmap")) c->jitMap = ini_int(value, c->jitMap);
    else
    {
        LOG_WARN("[config] line %d: unknown key '%s'", line, key);
        p->unknown++;
    }
    return 1;
}

int config_parse_text(Config *c, const char *text)
{
    ConfigParse p;
    int bad;
    p.c = c;
    p.unknown = 0;
    bad = ini_parse(text, on_key, &p);
    if (bad) LOG_WARN("[config] %d malformed line(s)", bad);
    return bad + p.unknown;
}

int config_write(const Config *c, int withLastGame, char *out, int size)
{
    static const char *const wides[4] = { "off", "auto", "reveal", "anamorphic" };
    int n = _snprintf(out, size, "cpu=%s\r\nrenderer=%s\r\nshowfps=%d\r\naspect=%s\r\nwidescreen=%s\r\nsides=%s\r\nsmooth=%d\r\n",
                      c->useJit ? "jit" : "interp", c->gpuRender ? "gpu" : "soft", c->showFps, c->aspect ? "stretch" : "4:3",
                      wides[c->widescreen >= 0 && c->widescreen <= 3 ? c->widescreen : 0], c->sideFill ? "blur" : "black", c->smooth);
    if (n < 0 || n >= size) n = size - 1;
    {
        int r = _snprintf(out + n, size - n, "fxaa=%d\r\nsharpen=%d\r\nblur=%d\r\nscreen=%d\r\nbrightness=%d\r\nzoom=%d\r\nposx=%d\r\nposy=%d\r\n",
                          c->fxaa, c->sharpen, c->blur, c->screen, c->brightness, c->zoom, c->posX, c->posY);
        if (r > 0 && n + r < size) n += r;
    }
    {
        int p, in, src;
        for (p = 0; p < PAD_PLAYERS; p++)
        {
            char prefix[4] = "";
            int r;
            if (p) _snprintf(prefix, sizeof(prefix), "p%d_", p + 1);
            for (in = 0; in < PADIN_COUNT; in++)
            {
                char list[96];
                int len = 0;
                list[0] = 0;
                for (src = 1; src < PADSRC_COUNT; src++)
                    if (c->padMap[p][in] & (1u << src))
                    {
                        r = _snprintf(list + len, sizeof(list) - len, "%s%s", len ? "+" : "", s_padSrcKey[src]);
                        if (r > 0 && len + r < (int)sizeof(list)) len += r;
                    }
                r = _snprintf(out + n, size - n, "%s%s=%s\r\n", prefix, s_padInKey[in], len ? list : "none");
                if (r > 0 && n + r < size) n += r;
            }
            r = _snprintf(out + n, size - n, "%sstick=%s\r\n%sdeadzone=%d\r\n%ssensitivity=%d\r\n%sinvert=%d\r\n%svmuscreen=%s\r\n", prefix,
                          c->padStick[p] == PAD_STICK_RIGHT ? "right" : c->padStick[p] == PAD_STICK_NONE ? "none" : "left", prefix, c->padDead[p], prefix, c->padRange[p], prefix, c->padInvert[p],
                          prefix, s_vmuScreens[c->vmuScreen[p] >= 0 && c->vmuScreen[p] <= 4 ? c->vmuScreen[p] : 0]);
            if (r > 0 && n + r < size) n += r;
        }
        {
            char rot[8];
            int r;
            if (c->rotate == 0 || c->rotate == 90 || c->rotate == 270) _snprintf(rot, sizeof(rot), "%d", c->rotate);
            else strcpy(rot, "auto");
            r = _snprintf(out + n, size - n, "rumble=%d\r\nvsync=%d\r\ntexfilter=%d\r\nresolution=%s\r\nrotate=%s\r\n", c->rumble, c->vsync, c->texFilter,
                          c->renderScale == 1 ? "1x" : "1.5x", rot);
            if (r > 0 && n + r < size) n += r;
            r = _snprintf(out + n, size - n, "bios=%s\r\naudioms=%d\r\ncdaudio=%s\r\nvmu=%s\r\n",
                          c->biosMode == BIOS_REAL ? "real" : c->biosMode == BIOS_AUTO ? "auto" : "hle", c->audioMs,
                          c->cdRealtime ? "realtime" : "game", c->vmuShared ? "shared" : "game");
            if (r > 0 && n + r < size) n += r;
            char cpu[16];
            if (c->slowCpu >= CONFIG_CPU_MIN) _snprintf(cpu, sizeof(cpu), "%d", c->slowCpu);
            else strcpy(cpu, c->slowCpu == 1 ? "on" : c->slowCpu == 2 ? "off" : "auto");
            r = _snprintf(out + n, size - n, "slowcpu=%s\r\nkblayout=%s\r\nmic=%s\r\n", cpu,
                          c->kbLayout == 1 ? "qwerty" : c->kbLayout == 2 ? "azerty" : "auto", c->mic == 1 ? "off" : c->mic == 2 ? "kinect" : c->mic == 3 ? "headset" : c->mic == 4 ? "usb" : "auto");
            if (r > 0 && n + r < size) n += r;
        }
    }
    if (!withLastGame && c->cheats[0])
    {
        int r = _snprintf(out + n, size - n, "cheats=%s\r\n", c->cheats);
        if (r > 0 && n + r < size) n += r;
    }
    if (withLastGame)
    {
        int r = _snprintf(out + n, size - n, "artdownload=%d\r\nachievements=%d\r\nxboxach=%d\r\n", c->artDownload, c->achievements, c->xboxAch);
        if (r > 0 && n + r < size) n += r;
    }
    if (withLastGame && c->lang[0])
    {
        int r = _snprintf(out + n, size - n, "lang=%s\r\n", c->lang);
        if (r > 0 && n + r < size) n += r;
    }
    if (withLastGame && c->lastGame[0])
    {
        int r = _snprintf(out + n, size - n, "lastgame=%s\r\n", c->lastGame);
        if (r > 0 && n + r < size) n += r;
    }
    out[n] = 0;
    return n;
}
