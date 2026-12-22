// HarissaDC - Dreamcast emulator for the Xbox 360
// Copyright (C) 2026 Mohamed Aymen
// SPDX-License-Identifier: GPL-2.0-only
#include "xb_pvr.h"
#include "xb_display.h"

#include <xgraphics.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../../core/log.h"
#include "../../core/prof.h"
#include "../../hw/pvr.h"
#include "../../mem/mem.h"
#include "../../render/ta_scene.h"
#include "../../render/texture.h"
#include "xb_fs.h"

#define RT_W 1120
#define RT_H 720
#define EDRAM_RT 720
#define EDRAM_DEPTH 1350
#define RT_WIDE_W 1280
#define EDRAM_WIDE_RT 0
#define EDRAM_WIDE_DEPTH 720

#define BATCH_VERTICES 3000
#define TEX_SLOTS 4096
#define TEX_MAX_COUNT 2500
#define TEX_MAX_BYTES (96u << 20)
#define FRAME_SLOTS 4
#define RETIRE_MAX 8192

struct XVtx
{
    float x, y, z, w;
    D3DCOLOR base, offs;
    float u, v;
    float fogW;
    float plane[3];
};

int g_xb_exact_depth;
static int s_exactDepth;
int g_xb_clip_margins;
static u32 s_clipMarginRenders;
static int s_testMode, s_testMax, s_testW, s_testH;
static u32 *s_testOut;
struct RawVtx { f32 x, y, d; };
static RawVtx s_raw[BATCH_VERTICES];

struct TexEntry
{
    u32 tcw, sizeBits, palGen;
    u32 used;
    IDirect3DTexture9 *tex;
    u32 stamp, vramOff, vramBytes, bytes;
    u32 *pixels;
    u64 content;
};

struct FrameSlot
{
    u32 addr;
    u32 vramOff, vramBytes, stamp;
    int w, h;
    f32 scale;
    f32 viewU0, viewU1;
    int view43;
    int wide;
    u32 lastUse;
    IDirect3DTexture9 *tex;
    int taW, taH;
    f32 xScale, xOff;
    DWORD fence;
};

extern int g_xb_fb_readback;

struct Retired
{
    IDirect3DTexture9 *tex;
    DWORD fence;
    int pool;
};

static IDirect3DDevice9 *s_dev;
static IDirect3DSurface9 *s_rt, *s_depth, *s_back;
static IDirect3DSurface9 *s_rtWide, *s_depthWide;
static IDirect3DVertexDeclaration9 *s_decl;
static IDirect3DVertexShader9 *s_vs;
static int s_volBuilding;
static IDirect3DPixelShader9 *s_ps[2048];
static IDirect3DTexture9 *s_fogTex;
int g_xb_pal_shader;
static IDirect3DTexture9 *s_palTex;
static u32 s_palTexGen = ~0u, s_palTexFormat = ~0u;
static f32 s_palBank = -1.0f;
static int s_palBound;
static u32 s_fogHash;
extern int g_xb_fog, g_xb_trans_depth, g_xb_tex_filter;
static TaScene s_scene;
static XVtx s_batch[BATCH_VERTICES];
static TaVertex s_braw[BATCH_VERTICES];
static int s_batchRaw, s_rawBound;
static IDirect3DVertexDeclaration9 *s_declRaw;
static IDirect3DVertexShader9 *s_vsRaw;
int g_xb_raw_vertices = 1;
static u16 s_idx[BATCH_VERTICES * 3];
static u32 s_idxN;
static u32 s_batchN;
static TexEntry s_tex[TEX_SLOTS];
static u32 s_texCount, s_texBytes;
static FrameSlot s_frames[FRAME_SLOTS];
static u32 s_regionRenders;
#define FRAME_RTT 0x80000000u
static const FrameSlot *s_texRtt;
static f32 s_uMul = 1.0f, s_vMul = 1.0f;
static IDirect3DTexture9 *s_rttRaw;
static int s_rttRawW, s_rttRawH;
static IDirect3DPixelShader9 *s_packPs;
static Retired s_retired[RETIRE_MAX];
static u32 s_retiredCount;
static u32 s_renders;
static u32 *s_decode;
static u32 s_palette[1024];
static float s_depthScale;
static int s_depthHuge;
int g_xb_huge_depth = 1;
static u32 s_hugeFrames;
static f32 s_hugeMax;
static f32 s_hugeLo, s_hugeInv;

static EMU_NOINLINE f32 depth_huge(f32 z)
{
    f32 d;
    if (z < 1e6f)
    {
        d = z * s_depthScale;
        return 0.5f * (d < 1.0f ? d : 1.0f);
    }
    if (z >= 1e37f) return 1.0f;
    d = 0.5f + 0.5f * (logf(z) * 1.44269504f - s_hugeLo) * s_hugeInv;
    return d < 1.0f ? d : 1.0f;
}

static EMU_INLINE f32 depth_of(f32 z)
{
    if (!s_depthHuge) return z * s_depthScale < 1.0f ? z * s_depthScale : 1.0f;
    return depth_huge(z);
}
static int s_rtW, s_rtH;
static f32 s_xScale, s_yScale;
static f32 s_xOff;
static int s_taW;
static IDirect3DQuery9 *s_sideQuery;
static int s_sideQueryBusy, s_sideEmptyRun, s_sideFullRun, s_sideCrop;
static u32 s_sidePixels;
#define SIDE_EMPTY_PCT 2
#define SIDE_CROP_AFTER 20
#define SIDE_FULL_AFTER 180
int g_xb_sides_drawn;
#define SIDE_DRAWN_EMPTY_PCT 30
#define SIDE_DRAWN_FULL_AFTER 10
static f32 s_pullU, s_pullV, s_midU, s_midV;

struct RenderJob
{
    u32 *ta;
    u32 words;
    u32 regs[PVR_REG_WORDS];
    u32 palGen;
    int region[4];
    u32 passSorted;
};
static RenderJob s_job;
int g_xb_pvr_queue2;
static RenderJob s_next;
static volatile LONG s_nextPending;
static CRITICAL_SECTION s_queueLock;
static HANDLE s_jobSem, s_jobDone;
static volatile LONG s_jobBusy;
static int s_async, s_owns = 1;

static u32 jreg(u32 addr)
{
    return s_job.regs[(addr - 0x005F8000u) >> 2];
}

static int frame_size(int *w, int *h, int *outW, int *hscale)
{
    u32 xclip = jreg(0x005F8068), yclip = jreg(0x005F806C), glob = jreg(0x005F813C);
    int tw = (int)((glob & 0x3F) + 1) * 32, th = (int)(((glob >> 16) & 0xF) + 1) * 32;
    *w = (int)((xclip >> 16) & 0x7FF) + 1;
    *h = (int)((yclip >> 16) & 0x3FF) + 1;
    *hscale = (jreg(0x005F80F4) >> 16) & 1;
    if (*w > tw) *w = tw;
    if (*h > th) *h = th;
    if (*hscale) *w *= 2;
    *outW = *hscale ? *w / 2 : *w;
    return !(*outW < 8 || *h < 8 || *outW > 1024 || *h > 1024);
}

static u32 frame_lines(int h)
{
    u32 vs = jreg(0x005F80F4) & 0xFFFF;
    return vs > 0x400 ? (u32)h * 0x400 / vs : (u32)h;
}

static const char s_vsSource[] =
    "struct VIN { float4 pos : POSITION; float4 base : COLOR0; float4 offs : COLOR1; float2 uv : TEXCOORD0; float fw : TEXCOORD1; float3 pl : TEXCOORD2; };\n"
    "struct VOUT { float4 pos : POSITION; float4 base : COLOR0; float4 offs : COLOR1; float2 uv : TEXCOORD0; float fw : TEXCOORD1; float3 pl : TEXCOORD2; };\n"
    "VOUT main(VIN v) { VOUT o; o.pos = v.pos; o.base = v.base; o.offs = v.offs; o.uv = v.uv; o.fw = v.fw; o.pl = v.pl; return o; }\n";

static const char s_vsRawSource[] =
    "float4 k0 : register(c0);\n"
    "float4 k1 : register(c1);\n"
    "struct VIN { float3 pos : POSITION; float2 uv : TEXCOORD0; float4 base : COLOR0; float4 offs : COLOR1; };\n"
    "struct VOUT { float4 pos : POSITION; float4 base : COLOR0; float4 offs : COLOR1; float2 uv : TEXCOORD0; float fw : TEXCOORD1; float3 pl : TEXCOORD2; };\n"
    "VOUT main(VIN v)\n"
    "{\n"
    "  VOUT o;\n"
    "  float z = min(max(v.pos.z, 1e-9), 1e6);\n"
    "  float w = 1.0 / z;\n"
    "  w = w + w * (1.0 - z * w);\n"
    "  o.pos = float4((v.pos.x * k0.x - k0.y) * w, (1.0 - v.pos.y * k0.z) * w, min(v.pos.z * k0.w, 1.0) * w, w);\n"
    "  o.base = v.base; o.offs = v.offs; o.uv = v.uv * k1.xy; o.fw = w; o.pl = float3(0, 0, 0);\n"
    "  return o;\n"
    "}\n";

static const char s_psSource[] =
    "sampler tex : register(s0);\n"
    "sampler fogt : register(s1);\n"
    "sampler palt : register(s2);\n"
    "float4 palBank : register(c4);\n"
    "float4 fogDensity : register(c0);\n"
    "float4 fogColRam : register(c1);\n"
    "float4 fogColVert : register(c2);\n"
    "float4 taMap : register(c3);\n"
    "float fog_lut(float fw)\n"
    "{\n"
    "  float z = clamp(fogDensity.x / fw, 1.0, 255.9999);\n"
    "  float e = floor(log2(z));\n"
    "  float m = z * 16.0 / exp2(e) - 16.0;\n"
    "  float4 t = tex2D(fogt, float2((floor(m) + e * 16.0 + 0.5) / 128.0, 0.5));\n"
    "  return lerp(t.r, t.g, m - floor(m));\n"
    "}\n"
    "struct POUT { float4 c : COLOR;\n"
    "#if EXACT_DEPTH\n"
    "  float d : DEPTH;\n"
    "#endif\n"
    "};\n"
    "POUT main(float4 base : COLOR0, float4 offs : COLOR1, float2 uv : TEXCOORD0, float fw : TEXCOORD1, float3 pl : TEXCOORD2\n"
    "#if EXACT_DEPTH\n"
    "  , float2 vpos : VPOS\n"
    "#endif\n"
    "  )\n"
    "{\n"
    "  POUT o;\n"
    "  float4 c = base;\n"
    "#if !USE_ALPHA\n"
    "  c.a = 1.0;\n"
    "#endif\n"
    "#if FOG == 3\n"
    "  c = float4(fogColRam.rgb, fog_lut(fw));\n"
    "#endif\n"
    "#if TEXTURED\n"
    "#if PALETTE\n"
    "  float4 t = tex2D(palt, float2(tex2D(tex, uv).b * (255.0 / 1024.0) + palBank.x, 0.5));\n"
    "#else\n"
    "  float4 t = tex2D(tex, uv);\n"
    "#endif\n"
    "#if BUMP\n"
    "  float bs = 1.57079633 * t.a, br = 6.28318531 * t.r;\n"
    "  t = float4(1.0, 1.0, 1.0, saturate(offs.a + offs.r * sin(bs) + offs.g * cos(bs) * cos(br - 6.28318531 * offs.b)));\n"
    "#elif IGNORE_TEX_ALPHA\n"
    "  t.a = 1.0;\n"
    "#endif\n"
    "#if SHADING == 0\n"
    "  c = t;\n"
    "#elif SHADING == 1\n"
    "  c = float4(t.rgb * c.rgb, t.a);\n"
    "#elif SHADING == 2\n"
    "  c = float4(lerp(c.rgb, t.rgb, t.a), c.a);\n"
    "#else\n"
    "  c = t * c;\n"
    "#endif\n"
    "#if OFFSET\n"
    "  c.rgb = saturate(c.rgb + offs.rgb);\n"
    "#endif\n"
    "#endif\n"
    "#if FOG == 0\n"
    "  c.rgb = lerp(c.rgb, fogColRam.rgb, fog_lut(fw));\n"
    "#elif FOG == 1 && OFFSET\n"
    "  c.rgb = lerp(c.rgb, fogColVert.rgb, offs.a);\n"
    "#endif\n"
    "  o.c = c;\n"
    "#if EXACT_DEPTH\n"
    "  o.d = saturate(dot(float3(vpos.x * taMap.x + taMap.y, vpos.y * taMap.z + taMap.w, 1.0), pl));\n"
    "#endif\n"
    "  return o;\n"
    "}\n";

static LPD3DXBUFFER compile(const char *src, const char *profile, const D3DXMACRO *defines)
{
    LPD3DXBUFFER code = NULL, err = NULL;
    if (FAILED(D3DXCompileShader(src, (UINT)strlen(src), defines, NULL, "main", profile, 0, &code, &err, NULL)))
    {
        LOG_ERROR("[xenos] %s compile failed: %s", profile, err ? (const char *)err->GetBufferPointer() : "?");
        if (err) err->Release();
        return NULL;
    }
    if (err) err->Release();
    return code;
}

static IDirect3DPixelShader9 *pixel_shader(u32 key)
{
    if (s_exactDepth) key |= 0x100;
    if (!s_ps[key])
    {
        static const char *const digits[] = { "0", "1", "2", "3" };
        D3DXMACRO defs[10];
        LPD3DXBUFFER code;
        defs[0].Name = "TEXTURED"; defs[0].Definition = digits[key & 1];
        defs[1].Name = "SHADING"; defs[1].Definition = digits[(key >> 1) & 3];
        defs[2].Name = "OFFSET"; defs[2].Definition = digits[(key >> 3) & 1];
        defs[3].Name = "IGNORE_TEX_ALPHA"; defs[3].Definition = digits[(key >> 4) & 1];
        defs[4].Name = "USE_ALPHA"; defs[4].Definition = digits[(key >> 5) & 1];
        defs[5].Name = "FOG"; defs[5].Definition = digits[(key >> 6) & 3];
        defs[6].Name = "EXACT_DEPTH"; defs[6].Definition = digits[(key >> 8) & 1];
        defs[7].Name = "BUMP"; defs[7].Definition = digits[(key >> 9) & 1];
        defs[8].Name = "PALETTE"; defs[8].Definition = digits[(key >> 10) & 1];
        defs[9].Name = NULL; defs[9].Definition = NULL;
        code = compile(s_psSource, "ps_3_0", defs);
        if (!code) return NULL;
        s_dev->CreatePixelShader((const DWORD *)code->GetBufferPointer(), &s_ps[key]);
        code->Release();
    }
    return s_ps[key];
}

#define POOL_SIDES 5
#define POOL_MAX 2560
#define POOL_MAX_BYTES (20u << 20)
static IDirect3DTexture9 *s_pool[POOL_SIDES * POOL_SIDES][POOL_MAX];
static u32 s_poolCount[POOL_SIDES * POOL_SIDES], s_poolBytes;
static u32 s_statSame, s_statPooled, s_statCreated;

static int pool_of(u32 w, u32 h)
{
    u32 x = 0, y = 0;
    while ((8u << x) < w) x++;
    while ((8u << y) < h) y++;
    return x < POOL_SIDES && y < POOL_SIDES ? (int)(y * POOL_SIDES + x) : -1;
}

static u32 pool_bytes(int pool)
{
    u32 w = 8u << (pool % POOL_SIDES), h = 8u << (pool / POOL_SIDES);
    return ((w < 32 ? 32 : w) * h * 4 + 4095) & ~4095u;
}

static void retired_free(const Retired *r)
{
    int p = r->pool;
    if (p >= 0 && s_poolCount[p] < POOL_MAX && s_poolBytes + pool_bytes(p) <= POOL_MAX_BYTES)
    {
        s_pool[p][s_poolCount[p]++] = r->tex;
        s_poolBytes += pool_bytes(p);
    }
    else r->tex->Release();
}

static void retire(IDirect3DTexture9 *t, int pool = -1)
{
    if (!t) return;
    if (s_retiredCount == RETIRE_MAX)
    {
        u32 i;
        s_dev->BlockUntilIdle();
        for (i = 0; i < s_retiredCount; i++) retired_free(&s_retired[i]);
        s_retiredCount = 0;
    }
    s_retired[s_retiredCount].tex = t;
    s_retired[s_retiredCount].fence = 0;
    s_retired[s_retiredCount].pool = pool;
    s_retiredCount++;
}

static void retire_poll(void)
{
    u32 i, j = 0;
    for (i = 0; i < s_retiredCount; i++)
    {
        if (s_retired[i].fence && !s_dev->IsFencePending(s_retired[i].fence)) retired_free(&s_retired[i]);
        else s_retired[j++] = s_retired[i];
    }
    s_retiredCount = j;
}

static void retire_fence(void)
{
    DWORD fence = s_dev->InsertFence();
    u32 i;
    for (i = 0; i < s_retiredCount; i++)
        if (!s_retired[i].fence) s_retired[i].fence = fence;
}

static u32 texture_bytes(u32 tcw, u32 w, u32 h, u32 strideWidth)
{
    u32 fmt = (tcw >> 27) & 7, vq = (tcw >> 30) & 1, mip = (tcw >> 31) & 1, bytes;
    if (fmt < 5 && !vq && ((tcw >> 26) & 1) && ((tcw >> 25) & 1)) return (strideWidth ? strideWidth : w) * h * 2 + 64;
    if (vq) bytes = 2048 + w * h / 4;
    else if (fmt == 5) bytes = w * h / 2;
    else if (fmt == 6) bytes = w * h;
    else bytes = w * h * 2;
    if (mip) bytes *= 2;
    return bytes + 64;
}

#define PIX_MIN_TEXELS (256 * 256)
#define PIX_MAX_BYTES (48u << 20)
static u32 s_pixBytes;

static void pixels_free(TexEntry *e)
{
    if (!e->pixels) return;
    free(e->pixels);
    e->pixels = NULL;
    s_pixBytes -= e->bytes;
}

static int entry_pool(const TexEntry *e)
{
    return pool_of(8u << ((e->sizeBits >> 3) & 7), 8u << (e->sizeBits & 7));
}

static u64 pixels_hash(const u32 *p, u32 n)
{
    u64 h = 0xCBF29CE484222325ull;
    u32 i;
    for (i = 0; i < n; i += 2)
    {
        h = (h ^ *(const u64 *)(p + i)) * 0x9E3779B97F4A7C15ull;
        h ^= h >> 29;
    }
    return h | 1;
}

static void texture_cache_clear(void)
{
    u32 i;
    for (i = 0; i < TEX_SLOTS; i++)
        if (s_tex[i].used)
        {
            retire(s_tex[i].tex, entry_pool(&s_tex[i]));
            pixels_free(&s_tex[i]);
            s_tex[i].used = 0;
        }
    s_texCount = 0;
    s_texBytes = 0;
}

#define PART_RECTS 2048
static u16 s_partX[PART_RECTS], s_partY[PART_RECTS];
static u32 s_partCount, s_partSide;
static u32 s_statPartial, s_statFull, s_statFullBig, s_statPages, s_statFallback;

static int tex_partial(TexEntry *e, const TexDesc *d)
{
    u32 w = d->width, h = d->height, side = w < h ? w : h, block, tpb2 = tex_texels_per_byte2(d);
    u32 first = (e->vramOff & (VRAM_SIZE - 1)) >> 12, last = ((e->vramOff & (VRAM_SIZE - 1)) + e->vramBytes - 1) >> 12, pg, dirty = 0;
    if (side > 32) side = 32;
    block = side * side;
    s_partCount = 0;
    s_partSide = side;
    if (last >= VRAM_PAGES) last = VRAM_PAGES - 1;
    for (pg = first; pg <= last; pg++) dirty += g_vram_page_gen[pg] > e->stamp;
    if (dirty * 2 > last - first + 1)
    {
        s_statFallback++;
        return -1;
    }
    s_statPages += dirty;
    for (pg = first; pg <= last; pg++)
    {
        u32 b0, b1, t0, t1, b;
        if (g_vram_page_gen[pg] <= e->stamp) continue;
        b0 = pg << 12;
        b1 = b0 + 4096;
        if (b0 < (e->vramOff & (VRAM_SIZE - 1))) b0 = e->vramOff & (VRAM_SIZE - 1);
        b0 -= e->vramOff & (VRAM_SIZE - 1);
        b1 -= e->vramOff & (VRAM_SIZE - 1);
        t0 = b0 * tpb2 / 2;
        t1 = (b1 * tpb2 + 1) / 2;
        if (t1 > w * h) t1 = w * h;
        for (b = t0 / block; b * block < t1; b++)
        {
            u32 x, y;
            tex_untwiddle(b * block, w, h, &x, &y);
            if (tex_decode_rect(d, g_vram, s_palette, e->pixels, x, y, x + side, y + side) != 0) return -1;
            if (s_partCount < PART_RECTS)
            {
                s_partX[s_partCount] = (u16)x;
                s_partY[s_partCount] = (u16)y;
            }
            s_partCount++;
        }
    }
    return 0;
}

static u32 s_bankHash[64], s_bankHashFor = ~0u;

static u32 palette_key(u32 tcw, u32 fmt)
{
    u32 sel = (tcw >> 21) & 63, k, h;
    if (s_bankHashFor != s_job.palGen)
    {
        u32 b;
        for (b = 0; b < 64; b++)
        {
            h = 2166136261u;
            for (k = 0; k < 16; k++) h = (h ^ jreg(0x005F9000 + (b * 16 + k) * 4)) * 16777619u;
            s_bankHash[b] = h;
        }
        s_bankHashFor = s_job.palGen;
    }
    if (fmt == 5) h = s_bankHash[sel];
    else
    {
        h = 2166136261u;
        for (k = 0; k < 16; k++) h = (h ^ s_bankHash[(sel & 0x30) + k]) * 16777619u;
    }
    h ^= (jreg(0x005F8108) & 3) * 0x9E3779B9u;
    return h | 1;
}

static u32 s_texDecodes;
static u64 s_texDecodeTicks, s_texUploadTicks;
static u64 s_rDecode, s_rOpaque, s_rTrans, s_rFrames;
static u64 s_rtT0, s_rtKeys, s_rtSort, s_rtDepth, s_rtTris;
static u64 s_rTexLookup;
static u64 s_rCalls, s_rVerts, s_rIdx;

static volatile f32 s_orient[3];

void xb_pvr_orientation(f32 *across, f32 *down, f32 *up)
{
    *across = s_orient[0];
    *down = s_orient[1];
    *up = s_orient[2];
    s_orient[0] = s_orient[1] = s_orient[2] = 0.0f;
}

void xb_pvr_render_stats(f64 *decodeMs, f64 *opaqueMs, f64 *transMs, u32 *frames)
{
    f64 k = 1000.0 / (f64)prof_tick_rate();
    *decodeMs = s_rDecode * k;
    *opaqueMs = s_rOpaque * k;
    *transMs = s_rTrans * k;
    *frames = (u32)s_rFrames;
    if (s_rFrames)
        LOG_INFO("[xenos] translucent per frame: keys %.2f ms, sort %.2f ms, depth pass %.2f ms, %u triangles", s_rtKeys * k / s_rFrames,
                 s_rtSort * k / s_rFrames, s_rtDepth * k / s_rFrames, (u32)(s_rtTris / s_rFrames));
    if (s_rFrames) LOG_INFO("[xenos] texture lookups per frame: %.2f ms", s_rTexLookup * k / s_rFrames);
    if (s_rFrames)
        LOG_INFO("[xenos] texture decodes per frame: %.1f partial (%.1f pages), %.1f whole (%.1f big, %.1f with too much written)",
                 s_statPartial / (f64)s_rFrames, s_statPages / (f64)s_rFrames, s_statFull / (f64)s_rFrames, s_statFullBig / (f64)s_rFrames,
                 s_statFallback / (f64)s_rFrames);
    if (s_rFrames)
        LOG_INFO("[xenos] textures per frame: %.1f decoded again unchanged, %.1f in a texture kept, %.1f created", s_statSame / (f64)s_rFrames,
                 s_statPooled / (f64)s_rFrames, s_statCreated / (f64)s_rFrames);
    s_statSame = s_statPooled = s_statCreated = 0;
    s_statPartial = s_statFull = s_statFullBig = s_statPages = s_statFallback = 0;
    if (s_rFrames && s_hugeFrames) LOG_INFO("[xenos] %u of %u frames with 1/W beyond 1e6 (up to %g)", s_hugeFrames, (u32)s_rFrames, s_hugeMax);
    s_hugeFrames = 0;
    s_hugeMax = 0;
    if (s_rFrames)
        LOG_INFO("[xenos] draw calls per frame: %u, %u vertices, %u indices", (u32)(s_rCalls / s_rFrames), (u32)(s_rVerts / s_rFrames),
                 (u32)(s_rIdx / s_rFrames));
    s_rCalls = s_rVerts = s_rIdx = 0;
    s_rTexLookup = 0;
    s_rtKeys = s_rtSort = s_rtDepth = s_rtTris = 0;
    s_rDecode = s_rOpaque = s_rTrans = s_rFrames = 0;
}

void xb_pvr_tex_stats(u32 *decodes, f64 *decodeMs, f64 *uploadMs)
{
    f64 k = 1000.0 / (f64)prof_tick_rate();
    *decodes = s_texDecodes;
    *decodeMs = s_texDecodeTicks * k;
    *uploadMs = s_texUploadTicks * k;
    s_texDecodes = 0;
    s_texDecodeTicks = s_texUploadTicks = 0;
}

static EMU_NOINLINE IDirect3DTexture9 *get_texture_inner(u32 tcw, u32 tsp);

static EMU_INLINE IDirect3DTexture9 *texture_hit(u32 tcw, u32 tsp)
{
    u32 sizeBits = tsp & 0x3F, fmt = (tcw >> 27) & 7, palGen, hash, i;
    int indexed = g_xb_pal_shader && fmt >= 5;
    if (indexed) tcw &= fmt == 5 ? ~(63u << 21) : ~(3u << 25);
    palGen = indexed ? 1 : fmt >= 5 ? palette_key(tcw, fmt) : 0;
    hash = (tcw * 2654435761u ^ sizeBits * 40503u) & (TEX_SLOTS - 1);
    for (i = 0; i < TEX_SLOTS; i++)
    {
        const TexEntry *t = &s_tex[(hash + i) & (TEX_SLOTS - 1)];
        if (!t->used) return NULL;
        if (t->tcw == tcw && t->sizeBits == sizeBits && t->palGen == palGen)
            return vram_written_since(t->vramOff, t->vramBytes, t->stamp) ? NULL : t->tex;
    }
    return NULL;
}

static IDirect3DTexture9 *get_texture(u32 tcw, u32 tsp)
{
    u64 t = prof_ticks();
    IDirect3DTexture9 *r;
    u32 i;
    s_texRtt = NULL;
    if (((tcw >> 27) & 7) <= 2 && !((tcw >> 30) & 1))
        for (i = 0; i < FRAME_SLOTS; i++)
        {
            FrameSlot *f = &s_frames[i];
            if (f->tex && (f->addr & FRAME_RTT) && f->vramOff == ((tcw & 0x1FFFFF) << 3) &&
                !vram_written_since(f->vramOff, f->vramBytes, f->stamp))
            {
                f->lastUse = s_renders;
                s_texRtt = f;
                s_rTexLookup += prof_ticks() - t;
                return f->tex;
            }
        }
    r = texture_hit(tcw, tsp);
    if (!r) r = get_texture_inner(tcw, tsp);
    s_rTexLookup += prof_ticks() - t;
    return r;
}

static EMU_NOINLINE IDirect3DTexture9 *get_texture_inner(u32 tcw, u32 tsp)
{
    u64 t0, t1;
    u32 sizeBits = tsp & 0x3F, w = 8u << ((tsp >> 3) & 7), h = 8u << (tsp & 7);
    u32 fmt = (tcw >> 27) & 7, palGen, hash, i, y, stamp;
    int indexed = g_xb_pal_shader && fmt >= 5;
    u32 strideWidth = (jreg(0x005F80E4) & 31) * 32;
    TexEntry *e = NULL;
    TexDesc d;
    D3DLOCKED_RECT lr;
    const int pool = pool_of(w, h);
    u64 content = 0;
    if (indexed) tcw &= fmt == 5 ? ~(63u << 21) : ~(3u << 25);
    palGen = indexed ? 1 : fmt >= 5 ? palette_key(tcw, fmt) : 0;
    hash = (tcw * 2654435761u ^ sizeBits * 40503u) & (TEX_SLOTS - 1);
    for (i = 0; i < TEX_SLOTS; i++)
    {
        TexEntry *t = &s_tex[(hash + i) & (TEX_SLOTS - 1)];
        if (!t->used)
        {
            if (!e) e = t;
            break;
        }
        if (t->tcw == tcw && t->sizeBits == sizeBits && t->palGen == palGen)
        {
            if (!vram_written_since(t->vramOff, t->vramBytes, t->stamp)) return t->tex;
            e = t;
            break;
        }
    }
    if (!e || (!e->used && (s_texCount >= TEX_MAX_COUNT || s_texBytes >= TEX_MAX_BYTES)))
    {
        texture_cache_clear();
        e = &s_tex[hash];
    }
    d.tcw = tcw;
    d.width = w;
    d.height = h;
    d.strideWidth = strideWidth;
    d.palFormat = jreg(0x005F8108) & 3;
    if (indexed)
    {
        d.palFormat = 3;
        for (i = 0; i < 1024; i++) s_palette[i] = 0xFF000000u | (fmt == 5 ? i & 15 : i & 255);
    }
    else if (fmt >= 5)
        for (i = 0; i < 1024; i++) s_palette[i] = jreg(0x005F9000 + i * 4);
    stamp = vram_cache_stamp();
    __lwsync();
    t0 = prof_ticks();
    {
        const u32 *src = NULL;
        if (e->used && e->pixels && e->tcw == tcw && e->sizeBits == sizeBits && e->palGen == palGen && tex_partial(e, &d) == 0)
        {
            src = e->pixels;
            s_statPartial++;
            if (s_partCount <= PART_RECTS)
            {
                u32 k, side = s_partSide;
                t1 = prof_ticks();
                e->tex->BlockUntilNotBusy();
                if (SUCCEEDED(e->tex->LockRect(0, &lr, NULL, 0)))
                {
                    for (k = 0; k < s_partCount; k++)
                        for (y = s_partY[k]; y < (u32)s_partY[k] + side; y++)
                            memcpy((u8 *)lr.pBits + y * lr.Pitch + s_partX[k] * 4, src + y * w + s_partX[k], side * 4);
                    e->tex->UnlockRect(0);
                }
                s_texDecodes++;
                s_texDecodeTicks += t1 - t0;
                s_texUploadTicks += prof_ticks() - t1;
                e->stamp = stamp;
                return e->tex;
            }
        }
        if (!src && pool >= 0 && tex_decode(&d, g_vram, s_palette, s_decode) == 0)
        {
            content = pixels_hash(s_decode, w * h);
            if (e->used && e->content == content)
            {
                e->vramBytes = texture_bytes(tcw, w, h, strideWidth);
                e->stamp = stamp;
                s_statSame++;
                s_texDecodes++;
                s_texDecodeTicks += prof_ticks() - t0;
                return e->tex;
            }
        }
        if (e->used)
        {
            retire(e->tex, entry_pool(e));
            s_texBytes -= e->bytes;
            s_texCount--;
            if (!src) pixels_free(e);
        }
        e->used = 0;
        if (!src)
        {
            if (!content && tex_decode(&d, g_vram, s_palette, s_decode) != 0) return NULL;
            src = s_decode;
            s_statFull++;
            if (w * h >= PIX_MIN_TEXELS) s_statFullBig++;
            if (w * h >= PIX_MIN_TEXELS && tex_rect_ok(&d) && s_pixBytes + w * h * 4 <= PIX_MAX_BYTES)
            {
                e->pixels = (u32 *)malloc(w * h * 4);
                if (e->pixels)
                {
                    memcpy(e->pixels, s_decode, w * h * 4);
                    s_pixBytes += w * h * 4;
                }
            }
        }
        t1 = prof_ticks();
        if (pool >= 0 && s_poolCount[pool])
        {
            e->tex = s_pool[pool][--s_poolCount[pool]];
            s_poolBytes -= pool_bytes(pool);
            s_statPooled++;
        }
        else if (FAILED(s_dev->CreateTexture(w, h, 1, 0, D3DFMT_LIN_A8R8G8B8, D3DPOOL_DEFAULT, &e->tex, NULL)) || !e->tex)
        {
            pixels_free(e);
            return NULL;
        }
        else s_statCreated++;
        if (SUCCEEDED(e->tex->LockRect(0, &lr, NULL, 0)))
        {
            for (y = 0; y < h; y++) memcpy((u8 *)lr.pBits + y * lr.Pitch, src + y * w, w * 4);
            e->tex->UnlockRect(0);
        }
    }
    s_texDecodes++;
    s_texDecodeTicks += t1 - t0;
    s_texUploadTicks += prof_ticks() - t1;
    e->used = 1;
    e->tcw = tcw;
    e->sizeBits = sizeBits;
    e->palGen = palGen;
    e->content = content;
    e->vramOff = (tcw & 0x1FFFFF) << 3;
    e->vramBytes = texture_bytes(tcw, w, h, strideWidth);
    e->stamp = stamp;
    e->bytes = w * h * 4;
    s_texBytes += e->bytes;
    s_texCount++;
    return e->tex;
}

static void set_plane(XVtx *o, const RawVtx *r)
{
    f64 x1 = (f64)r[1].x - r[0].x, y1 = (f64)r[1].y - r[0].y, d1 = (f64)r[1].d - r[0].d;
    f64 x2 = (f64)r[2].x - r[0].x, y2 = (f64)r[2].y - r[0].y, d2 = (f64)r[2].d - r[0].d;
    f64 det = x1 * y2 - x2 * y1, a = 0, b = 0, c;
    u32 k;
    if (det != 0)
    {
        a = (d1 * y2 - d2 * y1) / det;
        b = (x1 * d2 - x2 * d1) / det;
    }
    c = (f64)r[0].d - a * r[0].x - b * r[0].y;
    for (k = 0; k < 3; k++)
    {
        o[k].plane[0] = (f32)a;
        o[k].plane[1] = (f32)b;
        o[k].plane[2] = (f32)c;
    }
}

static RECT s_clipOut[4];
static int s_clipOutN = -1;

static void bind_xvtx(void)
{
    if (!s_rawBound) return;
    s_dev->SetVertexDeclaration(s_decl);
    s_dev->SetVertexShader(s_vs);
    s_rawBound = 0;
}

static void draw_batch(void)
{
    if (s_batchRaw)
    {
        f32 k[8] = { s_xScale, s_xOff, s_yScale, s_depthScale, s_uMul, s_vMul, 0.0f, 0.0f };
        if (!s_rawBound)
        {
            s_dev->SetVertexDeclaration(s_declRaw);
            s_dev->SetVertexShader(s_vsRaw);
            s_rawBound = 1;
        }
        s_dev->SetVertexShaderConstantF(0, k, 2);
        if (s_idxN)
            s_dev->DrawIndexedPrimitiveUP(D3DPT_TRIANGLELIST, 0, s_batchN, s_idxN / 3, s_idx, D3DFMT_INDEX16, s_braw, sizeof(TaVertex));
        else if (s_batchN >= 3)
            s_dev->DrawPrimitiveUP(D3DPT_TRIANGLELIST, s_batchN / 3, s_braw, sizeof(TaVertex));
        return;
    }
    bind_xvtx();
    if (s_idxN)
        s_dev->DrawIndexedPrimitiveUP(D3DPT_TRIANGLELIST, 0, s_batchN, s_idxN / 3, s_idx, D3DFMT_INDEX16, s_batch, sizeof(XVtx));
    else if (s_batchN >= 3)
        s_dev->DrawPrimitiveUP(D3DPT_TRIANGLELIST, s_batchN / 3, s_batch, sizeof(XVtx));
}

static XVtx *s_volVtx;
static u32 s_volN, s_volCap;
static int s_volOk;

static void draw_batch(void);

static void vol_keep(void)
{
    if (s_volN + s_batchN > s_volCap)
    {
        u32 cap = (s_volN + s_batchN) * 2 + 1024;
        XVtx *p = (XVtx *)realloc(s_volVtx, cap * sizeof(XVtx));
        if (!p)
        {
            draw_batch();
            s_volOk = 0;
            return;
        }
        s_volVtx = p;
        s_volCap = cap;
    }
    memcpy(&s_volVtx[s_volN], s_batch, s_batchN * sizeof(XVtx));
    s_volN += s_batchN;
}

static void vol_draw(u32 from, u32 n)
{
    while (n >= 3)
    {
        u32 c = n > BATCH_VERTICES ? BATCH_VERTICES : n - n % 3;
        bind_xvtx();
        s_dev->DrawPrimitiveUP(D3DPT_TRIANGLELIST, c / 3, &s_volVtx[from], sizeof(XVtx));
        s_rCalls++;
        s_rVerts += c;
        from += c;
        n -= c;
    }
}

static void flush(void)
{
    if (s_exactDepth)
    {
        u32 i;
        if (s_idxN)
            for (i = 0; i + 2 < s_idxN; i += 3)
            {
                RawVtx r[3];
                r[0] = s_raw[s_idx[i]];
                r[1] = s_raw[s_idx[i + 1]];
                r[2] = s_raw[s_idx[i + 2]];
                set_plane(&s_batch[s_idx[i]], r);
            }
        else
            for (i = 0; i + 2 < s_batchN; i += 3) set_plane(&s_batch[i], &s_raw[i]);
    }
    if (s_volBuilding)
    {
        if (s_batchN >= 3) vol_keep();
        s_batchN = 0;
        s_idxN = 0;
        return;
    }
    if (s_batchN >= 3)
    {
        s_rCalls++;
        s_rVerts += s_batchN;
        s_rIdx += s_idxN;
    }
    if (s_clipOutN < 0)
        draw_batch();
    else
    {
        int i;
        for (i = 0; i < s_clipOutN; i++)
        {
            s_dev->SetScissorRect(&s_clipOut[i]);
            draw_batch();
        }
    }
    s_batchN = 0;
    s_idxN = 0;
}

static const DWORD s_zfunc[8] = { D3DCMP_NEVER, D3DCMP_LESS, D3DCMP_EQUAL, D3DCMP_LESSEQUAL,
                                  D3DCMP_GREATER, D3DCMP_NOTEQUAL, D3DCMP_GREATEREQUAL, D3DCMP_ALWAYS };

static DWORD blend_factor(u32 instr, int src)
{
    switch (instr)
    {
    case 0: return D3DBLEND_ZERO;
    case 1: return D3DBLEND_ONE;
    case 2: return src ? D3DBLEND_DESTCOLOR : D3DBLEND_SRCCOLOR;
    case 3: return src ? D3DBLEND_INVDESTCOLOR : D3DBLEND_INVSRCCOLOR;
    case 4: return D3DBLEND_SRCALPHA;
    case 5: return D3DBLEND_INVSRCALPHA;
    case 6: return D3DBLEND_DESTALPHA;
    default: return D3DBLEND_INVDESTALPHA;
    }
}

static DWORD address_mode(int clamp, int flip)
{
    return clamp ? D3DTADDRESS_CLAMP : flip ? D3DTADDRESS_MIRROR : D3DTADDRESS_WRAP;
}

static u32 uv_inside(const TaStrip *s)
{
    u32 k, r = 3;
    const f32 lo = -0.001f, hi = 1.001f;
    if (s->uvIn != TA_UV_UNKNOWN) return s->uvIn;
    for (k = 0; k < s->count && r; k++)
    {
        const TaVertex *v = &s_scene.verts[s->first + k];
        if (v->u < lo || v->u > hi) r &= ~1u;
        if (v->v < lo || v->v > hi) r &= ~2u;
    }
    return r;
}

static int s_modVols;
static int s_transAutosort;
static int s_passSorted;
static u32 s_pass;
static int s_depthPass;

static D3DRENDERSTATETYPE s_rsState[32];
static u64 s_rsValue[32];
static u32 s_rsCount;
static DWORD s_sampCache[8];
static IDirect3DTexture9 *s_texCache;
static IDirect3DPixelShader9 *s_psCache;
static int s_stateValid;

static u32 s_scissor;

static void state_cache_reset(void)
{
    s_scissor = ~0u;
    s_rsCount = 0;
    memset(s_sampCache, 0, sizeof(s_sampCache));
    s_stateValid = 0;
}

static void rs(D3DRENDERSTATETYPE state, DWORD value)
{
    u32 i;
    for (i = 0; i < s_rsCount; i++)
        if (s_rsState[i] == state)
        {
            if (s_rsValue[i] == value) return;
            s_rsValue[i] = value;
            s_dev->SetRenderState(state, value);
            return;
        }
    if (s_rsCount < 32)
    {
        s_rsState[s_rsCount] = state;
        s_rsValue[s_rsCount] = value;
        s_rsCount++;
    }
    s_dev->SetRenderState(state, value);
}

static void ss(u32 slot, D3DSAMPLERSTATETYPE state, DWORD value)
{
    if (s_sampCache[slot] == value + 1) return;
    s_sampCache[slot] = value + 1;
    s_dev->SetSamplerState(0, state, value);
}

static void set_tex_ps(IDirect3DTexture9 *tex, IDirect3DPixelShader9 *ps)
{
    if (!s_stateValid || tex != s_texCache) s_dev->SetTexture(0, tex);
    if (!s_stateValid || ps != s_psCache) s_dev->SetPixelShader(ps);
    s_texCache = tex;
    s_psCache = ps;
    s_stateValid = 1;
}

static void set_clip(u32 clip)
{
    if (TA_CLIP_MODE(clip) != 2 && TA_CLIP_MODE(clip) != 3) clip = 0;
    if (clip == s_scissor) return;
    s_scissor = clip;
    s_clipOutN = -1;
    if (clip)
    {
        RECT r;
        f32 x0 = (f32)(TA_CLIP_X0(clip) * 32), x1 = (f32)(TA_CLIP_X1(clip) * 32 + 32);
        f32 y0 = (f32)(TA_CLIP_Y0(clip) * 32), y1 = (f32)(TA_CLIP_Y1(clip) * 32 + 32);
        r.left = (LONG)((x0 * s_xScale - s_xOff + 1.0f) * 0.5f * s_rtW + 0.5f);
        r.right = (LONG)((x1 * s_xScale - s_xOff + 1.0f) * 0.5f * s_rtW + 0.5f);
        r.top = (LONG)(y0 * s_yScale * 0.5f * s_rtH + 0.5f);
        r.bottom = (LONG)(y1 * s_yScale * 0.5f * s_rtH + 0.5f);
        if (s_xOff < 1.0f)
        {
            if (TA_CLIP_X0(clip) == 0) r.left = 0;
            if (x1 >= (f32)s_taW) r.right = s_rtW;
        }
        if (r.left < 0) r.left = 0;
        if (r.top < 0) r.top = 0;
        if (r.right > s_rtW) r.right = s_rtW;
        if (r.bottom > s_rtH) r.bottom = s_rtH;
        if (r.right < r.left) r.right = r.left;
        if (r.bottom < r.top) r.bottom = r.top;
        if (TA_CLIP_MODE(clip) == 3)
        {
            RECT o[4];
            int i;
            o[0].left = 0; o[0].top = 0; o[0].right = s_rtW; o[0].bottom = r.top;
            o[1].left = 0; o[1].top = r.bottom; o[1].right = s_rtW; o[1].bottom = s_rtH;
            o[2].left = 0; o[2].top = r.top; o[2].right = r.left; o[2].bottom = r.bottom;
            o[3].left = r.right; o[3].top = r.top; o[3].right = s_rtW; o[3].bottom = r.bottom;
            s_clipOutN = 0;
            for (i = 0; i < 4; i++)
                if (o[i].right > o[i].left && o[i].bottom > o[i].top) s_clipOut[s_clipOutN++] = o[i];
        }
        else
            s_dev->SetScissorRect(&r);
    }
    s_dev->SetRenderState(D3DRS_SCISSORTESTENABLE, clip ? TRUE : FALSE);
}

static void palette_bind(u32 tcw)
{
    u32 format = jreg(0x005F8108) & 3, i;
    f32 bank = (f32)(((tcw >> 27) & 7) == 5 ? ((tcw >> 21) & 63) * 16 : ((tcw >> 25) & 3) * 256);
    if (!s_palTex || s_palTexGen != s_job.palGen || s_palTexFormat != format)
    {
        IDirect3DTexture9 *t = NULL;
        D3DLOCKED_RECT lr;
        if (SUCCEEDED(s_dev->CreateTexture(1024, 1, 1, 0, D3DFMT_LIN_A8R8G8B8, D3DPOOL_DEFAULT, &t, NULL)) && t &&
            SUCCEEDED(t->LockRect(0, &lr, NULL, 0)))
        {
            u32 *p = (u32 *)lr.pBits;
            for (i = 0; i < 1024; i++) p[i] = tex_palette_color(jreg(0x005F9000 + i * 4), format);
            t->UnlockRect(0);
            retire(s_palTex);
            s_palTex = t;
            s_palTexGen = s_job.palGen;
            s_palTexFormat = format;
            s_palBank = -1.0f;
        }
        else if (t)
            t->Release();
        s_palBound = 0;
    }
    if (!s_palBound)
    {
        s_palBound = 1;
        s_dev->SetTexture(2, s_palTex);
        s_dev->SetSamplerState(2, D3DSAMP_MINFILTER, D3DTEXF_POINT);
        s_dev->SetSamplerState(2, D3DSAMP_MAGFILTER, D3DTEXF_POINT);
        s_dev->SetSamplerState(2, D3DSAMP_MIPFILTER, D3DTEXF_NONE);
        s_dev->SetSamplerState(2, D3DSAMP_ADDRESSU, D3DTADDRESS_CLAMP);
        s_dev->SetSamplerState(2, D3DSAMP_ADDRESSV, D3DTADDRESS_CLAMP);
    }
    if (bank != s_palBank)
    {
        f32 c[4] = { (bank + 0.5f) / 1024.0f, 0, 0, 0 };
        s_dev->SetPixelShaderConstantF(4, c, 1);
        s_palBank = bank;
    }
}

static void apply_state(const TaStrip *s, u32 inside)
{
    set_clip(s->clip);
    u32 isp = s->isp, tsp = s->tsp, list = s->list, textured = (s->pcw >> 3) & 1, key;
    IDirect3DTexture9 *tex = textured ? get_texture(s->tcw, tsp) : NULL;
    if (!tex) textured = 0;
    s_uMul = s_vMul = 1.0f;
    if (textured && s_texRtt)
    {
        s_uMul = (f32)(8u << ((tsp >> 3) & 7)) / (f32)s_texRtt->w;
        s_vMul = (f32)(8u << (tsp & 7)) / (f32)s_texRtt->h;
    }
    key = textured | (((tsp >> 6) & 3) << 1) | (((s->pcw >> 2) & 1) << 3) | (((tsp >> 19) & 1) << 4) | (((tsp >> 20) & 1) << 5) |
          ((g_xb_fog ? (tsp >> 22) & 3 : 2) << 6);
    if (textured && ((s->tcw >> 27) & 7) == 4) key = (key & ~8u) | 0x200u;
    if (textured && g_xb_pal_shader && ((s->tcw >> 27) & 7) >= 5)
    {
        key |= 0x400u;
        palette_bind(s->tcw);
    }
    set_tex_ps(tex, pixel_shader(key));
    if (tex)
    {
        DWORD filter = g_xb_tex_filter == 1 || (key & 0x400u) ? D3DTEXF_POINT :
                       g_xb_tex_filter == 2 || ((tsp >> 13) & 3) ? D3DTEXF_LINEAR : D3DTEXF_POINT;
        ss(0, D3DSAMP_MINFILTER, filter);
        if (filter == D3DTEXF_POINT)
        {
            s_pullU = 1.0f / (128.0f * (f32)(8u << ((tsp >> 3) & 7)));
            s_pullV = 1.0f / (128.0f * (f32)(8u << (tsp & 7)));
        }
        else
            s_pullU = s_pullV = 0.0f;
        ss(1, D3DSAMP_MAGFILTER, filter);
        ss(2, D3DSAMP_MIPFILTER, D3DTEXF_NONE);
        ss(3, D3DSAMP_ADDRESSU, address_mode(((tsp >> 16) & 1) || (inside & 1), (tsp >> 18) & 1));
        ss(4, D3DSAMP_ADDRESSV, address_mode(((tsp >> 15) & 1) || (inside & 2), (tsp >> 17) & 1));
    }
    else
        s_pullU = s_pullV = 0.0f;
    {
        u32 zmode = isp >> 29;
        if (list == TA_LIST_PUNCH || (list == TA_LIST_TRANS && s_passSorted)) zmode = 6;
        rs(D3DRS_ZFUNC, s_zfunc[zmode]);
    }
    rs(D3DRS_ZWRITEENABLE, !((isp >> 26) & 1) && !(list == TA_LIST_TRANS && s_transAutosort));
    if (list == TA_LIST_TRANS)
    {
        rs(D3DRS_ALPHABLENDENABLE, TRUE);
        rs(D3DRS_SRCBLEND, blend_factor(tsp >> 29, 1));
        rs(D3DRS_DESTBLEND, blend_factor((tsp >> 26) & 7, 0));
    }
    else
        rs(D3DRS_ALPHABLENDENABLE, FALSE);
    if (s_modVols && list != TA_LIST_TRANS) rs(D3DRS_STENCILREF, (s->pcw >> 7) & 1 ? 0x80 : 0);
    if (list == TA_LIST_PUNCH)
    {
        rs(D3DRS_ALPHATESTENABLE, TRUE);
        rs(D3DRS_ALPHAFUNC, D3DCMP_GREATEREQUAL);
        rs(D3DRS_ALPHAREF, jreg(0x005F811C) & 0xFF);
    }
    else
        rs(D3DRS_ALPHATESTENABLE, FALSE);
    if (s_depthPass)
    {
        rs(D3DRS_ALPHABLENDENABLE, FALSE);
        rs(D3DRS_ALPHATESTENABLE, TRUE);
        rs(D3DRS_ALPHAFUNC, D3DCMP_GREATEREQUAL);
        rs(D3DRS_ALPHAREF, 0xFF);
        rs(D3DRS_ZWRITEENABLE, !((isp >> 26) & 1));
    }
}

static EMU_INLINE void put_vertex(XVtx *o, const TaVertex *v, const TaVertex *colors)
{
    f32 z = v->z > 1e-9f ? (v->z < 1e6f ? v->z : 1e6f) : 1e-9f, w = 1.0f / z;
    o->x = (v->x * s_xScale - s_xOff) * w;
    o->y = (1.0f - v->y * s_yScale) * w;
    o->z = depth_of(v->z) * w;
    o->w = w;
    o->base = colors->base;
    o->offs = colors->offset;
    o->u = v->u * s_uMul;
    o->v = v->v * s_vMul;
    if (s_pullU != 0.0f)
    {
        o->u += v->u < s_midU ? s_pullU : v->u > s_midU ? -s_pullU : 0.0f;
        o->v += v->v < s_midV ? s_pullV : v->v > s_midV ? -s_pullV : 0.0f;
    }
    o->fogW = w;
    if (s_exactDepth)
    {
        RawVtx *r = &s_raw[o - s_batch];
        r->x = v->x;
        r->y = v->y;
        r->d = z * s_depthScale;
    }
}

static void put_vertices(XVtx *o, const TaVertex *v, u32 n)
{
    const f32 xs = s_xScale, xo = s_xOff, ys = s_yScale, ds = s_depthScale, um = s_uMul, vm = s_vMul;
    u32 k;
    for (k = 0; k + 1 < n; k += 2)
    {
        const TaVertex *a = &v[k], *b = &v[k + 1];
        XVtx *p = &o[k], *q = &o[k + 1];
        f32 za = a->z > 1e-9f ? (a->z < 1e6f ? a->z : 1e6f) : 1e-9f;
        f32 zb = b->z > 1e-9f ? (b->z < 1e6f ? b->z : 1e6f) : 1e-9f;
        f32 wa = 1.0f / za, wb = 1.0f / zb;
        f32 da = a->z * ds < 1.0f ? a->z * ds : 1.0f, db = b->z * ds < 1.0f ? b->z * ds : 1.0f;
        f32 xa = (a->x * xs - xo) * wa, xb = (b->x * xs - xo) * wb;
        f32 ya = (1.0f - a->y * ys) * wa, yb = (1.0f - b->y * ys) * wb;
        f32 ua = a->u * um, ub = b->u * um, va = a->v * vm, vb = b->v * vm;
        u32 ca = a->base, cb = b->base, fa = a->offset, fb = b->offset;
        p->x = xa;
        q->x = xb;
        p->y = ya;
        q->y = yb;
        p->z = da * wa;
        q->z = db * wb;
        p->w = wa;
        q->w = wb;
        p->base = ca;
        q->base = cb;
        p->offs = fa;
        q->offs = fb;
        p->u = ua;
        q->u = ub;
        p->v = va;
        q->v = vb;
        p->fogW = wa;
        q->fogW = wb;
    }
    if (k < n) put_vertex(&o[k], &v[k], &v[k]);
}

static u32 *s_listIdx[5], s_listN[5], s_listCap;

static u32 *s_shKey;
static u32 s_shCap, s_shMask, s_shCount;
static int s_shareAll;

static void shadow_share_build(void)
{
    u32 k, j, n = 0, cap;
    for (k = 0; k < 5; k++)
        for (j = 0; j < s_listN[k]; j++)
            n += (s_scene.strips[s_listIdx[k][j]].pcw >> 7) & 1;
    s_shCount = n;
    s_shareAll = 0;
    if (!n) return;
    for (cap = 256; cap < 2 * n; cap <<= 1) {}
    if (s_shCap < cap)
    {
        free(s_shKey);
        s_shKey = (u32 *)malloc(cap * sizeof(u32));
        s_shCap = s_shKey ? cap : 0;
        if (!s_shKey)
        {
            s_shareAll = 1;
            return;
        }
    }
    s_shMask = cap - 1;
    memset(s_shKey, 0, cap * sizeof(u32));
    for (k = 0; k < 5; k++)
        for (j = 0; j < s_listN[k]; j++)
        {
            const TaStrip *s = &s_scene.strips[s_listIdx[k][j]];
            u32 h = s->key & s_shMask;
            if (!((s->pcw >> 7) & 1) || !s->key) continue;
            while (s_shKey[h] && s_shKey[h] != s->key) h = (h + 1) & s_shMask;
            s_shKey[h] = s->key;
        }
}

static int on_shadowed(const TaStrip *s)
{
    u32 h = s->key & s_shMask;
    if (!s->key) return 0;
    while (s_shKey[h] && s_shKey[h] != s->key) h = (h + 1) & s_shMask;
    return s_shKey[h] != 0;
}

static int raw_ok(const TaStrip *s)
{
    if (s_modVols && (s_shareAll || (s->pcw >> 7) & 1 || (s_shCount && on_shadowed(s)))) return 0;
    return g_xb_raw_vertices && s_pullU == 0.0f && !s_exactDepth && !s_depthHuge && !s_volBuilding;
}

static EMU_NOINLINE void batch_switch(int raw)
{
    if (s_batchN) flush();
    s_batchRaw = raw;
}

static EMU_INLINE void batch_mode(int raw)
{
    if (raw != s_batchRaw) batch_switch(raw);
}

static EMU_INLINE int tri_huge(const TaVertex *a, const TaVertex *b, const TaVertex *c)
{
    return fabsf(a->x) >= 1e30f || fabsf(a->y) >= 1e30f || fabsf(b->x) >= 1e30f || fabsf(b->y) >= 1e30f ||
           fabsf(c->x) >= 1e30f || fabsf(c->y) >= 1e30f;
}

#define XY_HUGE_BITS 0x7149F2CAu
static EMU_INLINE u32 xy_maybe_huge(const TaVertex *v)
{
    u32 x, y;
    memcpy(&x, &v->x, 4);
    memcpy(&y, &v->y, 4);
    return ((XY_HUGE_BITS - 1 - (x & 0x7FFFFFFFu)) | (XY_HUGE_BITS - 1 - (y & 0x7FFFFFFFu))) >> 31;
}

static EMU_INLINE f32 tri_area(const TaVertex *a, const TaVertex *b, const TaVertex *c)
{
    return (b->x - a->x) * (c->y - a->y) - (c->x - a->x) * (b->y - a->y);
}

static EMU_INLINE int tri_kept(f32 area, u32 cull)
{
    return !(area == 0 || (cull == 2 && area < 0) || (cull == 3 && area > 0));
}

static void put_tri(XVtx *o, const TaVertex *a, const TaVertex *b, const TaVertex *c, const TaVertex *ca,
                    const TaVertex *cb)
{
    const f32 xs = s_xScale, xo = s_xOff, ys = s_yScale, ds = s_depthScale, um = s_uMul, vm = s_vMul;
    f32 za = a->z > 1e-9f ? (a->z < 1e6f ? a->z : 1e6f) : 1e-9f;
    f32 zb = b->z > 1e-9f ? (b->z < 1e6f ? b->z : 1e6f) : 1e-9f;
    f32 zc = c->z > 1e-9f ? (c->z < 1e6f ? c->z : 1e6f) : 1e-9f;
    f32 wa = 1.0f / za, wb = 1.0f / zb, wc = 1.0f / zc;
    f32 da = a->z * ds < 1.0f ? a->z * ds : 1.0f, db = b->z * ds < 1.0f ? b->z * ds : 1.0f,
        dc = c->z * ds < 1.0f ? c->z * ds : 1.0f;
    f32 xa = (a->x * xs - xo) * wa, xb = (b->x * xs - xo) * wb, xc = (c->x * xs - xo) * wc;
    f32 ya = (1.0f - a->y * ys) * wa, yb = (1.0f - b->y * ys) * wb, yc = (1.0f - c->y * ys) * wc;
    o[0].x = xa;
    o[1].x = xb;
    o[2].x = xc;
    o[0].y = ya;
    o[1].y = yb;
    o[2].y = yc;
    o[0].z = da * wa;
    o[1].z = db * wb;
    o[2].z = dc * wc;
    o[0].w = o[0].fogW = wa;
    o[1].w = o[1].fogW = wb;
    o[2].w = o[2].fogW = wc;
    o[0].base = ca->base;
    o[0].offs = ca->offset;
    o[1].base = cb->base;
    o[1].offs = cb->offset;
    o[2].base = c->base;
    o[2].offs = c->offset;
    o[0].u = a->u * um;
    o[1].u = b->u * um;
    o[2].u = c->u * um;
    o[0].v = a->v * vm;
    o[1].v = b->v * vm;
    o[2].v = c->v * vm;
}

static void draw_strip_tri(const TaStrip *s, u32 k)
{
    u32 cull = (s->isp >> 27) & 3, gouraud = (s->pcw >> 1) & 1;
    const TaVertex *v = &s_scene.verts[s->first + k];
    const TaVertex *a = (k & 1) ? &v[1] : &v[0], *b = (k & 1) ? &v[0] : &v[1], *c = &v[2];
    f32 area = tri_area(a, b, c);
    XVtx *o;
    if (!tri_kept(area, cull) || ((xy_maybe_huge(a) | xy_maybe_huge(b) | xy_maybe_huge(c)) && tri_huge(a, b, c)))
        return;
    batch_mode(raw_ok(s) && a->z >= 1e-9f && b->z >= 1e-9f && c->z >= 1e-9f);
    if (s_batchN + 3 > BATCH_VERTICES) flush();
    if (s_batchRaw)
    {
        TaVertex *r = &s_braw[s_batchN];
        r[0] = *a;
        r[1] = *b;
        r[2] = *c;
        if (!gouraud)
        {
            r[0].base = r[1].base = c->base;
            r[0].offset = r[1].offset = c->offset;
        }
        s_idx[s_idxN] = (u16)s_batchN;
        s_idx[s_idxN + 1] = (u16)(s_batchN + 1);
        s_idx[s_idxN + 2] = (u16)(s_batchN + 2);
        s_idxN += 3;
        s_batchN += 3;
        return;
    }
    o = &s_batch[s_batchN];
    if (s_pullU == 0.0f && !s_exactDepth && !s_depthHuge)
    {
        put_tri(o, a, b, c, gouraud ? a : c, gouraud ? b : c);
        s_idx[s_idxN] = (u16)s_batchN;
        s_idx[s_idxN + 1] = (u16)(s_batchN + 1);
        s_idx[s_idxN + 2] = (u16)(s_batchN + 2);
        s_idxN += 3;
        s_batchN += 3;
        return;
    }
    s_midU = (a->u + b->u + c->u) * (1.0f / 3.0f);
    s_midV = (a->v + b->v + c->v) * (1.0f / 3.0f);
    put_vertex(&o[0], a, gouraud ? a : c);
    put_vertex(&o[1], b, gouraud ? b : c);
    put_vertex(&o[2], c, c);
    s_idx[s_idxN] = (u16)s_batchN;
    s_idx[s_idxN + 1] = (u16)(s_batchN + 1);
    s_idx[s_idxN + 2] = (u16)(s_batchN + 2);
    s_idxN += 3;
    s_batchN += 3;
}

static void draw_strip(const TaStrip *s)
{
    u32 k, n = s->count, base, idx0, huge, cull = (s->isp >> 27) & 3;
    const TaVertex *v = &s_scene.verts[s->first];
    int flat = !((s->pcw >> 1) & 1);
    if (flat && n <= BATCH_VERTICES && !s_exactDepth && s_pullU == 0.0f)
    {
        for (k = 1; k < n && v[k].base == v[0].base && v[k].offset == v[0].offset; k++) {}
        flat = k < n;
    }
    if (flat || n > BATCH_VERTICES || s_exactDepth)
    {
        for (k = 0; k + 2 < n; k++) draw_strip_tri(s, k);
        return;
    }
    batch_mode(raw_ok(s));
    if (s_batchN + n > BATCH_VERTICES || s_idxN + 3 * (n - 2) > BATCH_VERTICES * 3) flush();
    base = s_batchN;
    if (s_pullU != 0.0f)
    {
        f32 su = 0.0f, sv = 0.0f;
        for (k = 0; k < n; k++)
        {
            su += v[k].u;
            sv += v[k].v;
        }
        s_midU = su / (f32)n;
        s_midV = sv / (f32)n;
    }
    if (s_batchRaw) memcpy(&s_braw[base], v, n * sizeof(TaVertex));
    else if (s_pullU == 0.0f && !s_exactDepth && !s_depthHuge) put_vertices(&s_batch[base], v, n);
    else
        for (k = 0; k < n; k++) put_vertex(&s_batch[base + k], &v[k], &v[k]);
    s_batchN += n;
    idx0 = s_idxN;
    for (k = 0, huge = 0; k < n; k++) huge |= xy_maybe_huge(&v[k]);
    for (k = 0; k + 3 < n; k += 2)
    {
        const TaVertex *a = &v[k], *b = &v[k + 1], *c = &v[k + 2], *d = &v[k + 3];
        f32 even = tri_area(a, b, c), odd = tri_area(c, b, d);
        if (tri_kept(even, cull) && !(huge && tri_huge(a, b, c)))
        {
            s_idx[s_idxN] = (u16)(base + k);
            s_idx[s_idxN + 1] = (u16)(base + k + 1);
            s_idx[s_idxN + 2] = (u16)(base + k + 2);
            s_idxN += 3;
        }
        if (tri_kept(odd, cull) && !(huge && tri_huge(c, b, d)))
        {
            s_idx[s_idxN] = (u16)(base + k + 2);
            s_idx[s_idxN + 1] = (u16)(base + k + 1);
            s_idx[s_idxN + 2] = (u16)(base + k + 3);
            s_idxN += 3;
        }
    }
    if (k + 2 < n)
    {
        const TaVertex *a = &v[k], *b = &v[k + 1], *c = &v[k + 2];
        if (tri_kept(tri_area(a, b, c), cull) && !(huge && tri_huge(a, b, c)))
        {
            s_idx[s_idxN] = (u16)(base + k);
            s_idx[s_idxN + 1] = (u16)(base + k + 1);
            s_idx[s_idxN + 2] = (u16)(base + k + 2);
            s_idxN += 3;
        }
    }
    if (s_idxN == idx0) s_batchN = base;
}

static int same_state(const TaStrip *a, const TaStrip *b)
{
    if (!(a->list == b->list && (a->isp >> 26) == (b->isp >> 26) && a->tsp == b->tsp &&
          (a->pcw & 0x8C) == (b->pcw & 0x8C) && (!((a->pcw >> 3) & 1) || a->tcw == b->tcw) && a->clip == b->clip))
        return 0;
    if (a->list == TA_LIST_TRANS && s_transAutosort && g_xb_trans_depth)
        return ta_strip_can_cover(&s_scene, a) == ta_strip_can_cover(&s_scene, b);
    return 1;
}

struct TriKey
{
    u32 z;
    u32 seq;
    u32 strip, k;
};

int g_xb_trans_sort = 1;
int g_xb_mod_vols = 1;
int g_xb_trans_depth = 1;
int g_xb_fog = 1;
int g_xb_orient = 1;
int g_xb_widescreen;
int g_xb_tex_filter;
int g_xb_render_1x;

static void sort_tri_keys(TriKey *keys, u32 n)
{
    static TriKey *tmp;
    static u32 tmpCap;
    static u32 count[2048];
    u32 pass, i;
    TriKey *src = keys, *dst;
    if (n < 2) return;
    if (tmpCap < n)
    {
        free(tmp);
        tmpCap = n + 4096;
        tmp = (TriKey *)malloc(tmpCap * sizeof(TriKey));
        if (!tmp)
        {
            tmpCap = 0;
            return;
        }
    }
    dst = tmp;
    for (pass = 0; pass < 3; pass++)
    {
        u32 shift = pass * 11, sum = 0, prev = (src[0].z >> shift) & 0x7FF, run = 0, mixed = 0, pos;
        TriKey *t;
        memset(count, 0, sizeof(count));
        for (i = 0; i < n; i++)
        {
            u32 b = (src[i].z >> shift) & 0x7FF;
            if (b != prev)
            {
                count[prev] += run;
                prev = b;
                run = 0;
                mixed = 1;
            }
            run++;
        }
        if (!mixed) continue;
        count[prev] += run;
        for (i = 0; i < 2048; i++)
        {
            u32 c = count[i];
            count[i] = sum;
            sum += c;
        }
        prev = (src[0].z >> shift) & 0x7FF;
        pos = count[prev];
        for (i = 0; i < n; i++)
        {
            u32 b = (src[i].z >> shift) & 0x7FF;
            if (b != prev)
            {
                count[prev] = pos;
                prev = b;
                pos = count[b];
            }
            dst[pos++] = src[i];
        }
        t = src;
        src = dst;
        dst = t;
    }
    if (src != keys) memcpy(keys, src, n * sizeof(TriKey));
}

static int list_index_build(void)
{
    u32 i, n = s_scene.stripCount;
    if (s_listCap < n)
    {
        u32 k, cap = n + 1024;
        for (k = 0; k < 5; k++)
        {
            free(s_listIdx[k]);
            s_listIdx[k] = (u32 *)malloc(cap * sizeof(u32));
        }
        s_listCap = cap;
        for (k = 0; k < 5; k++)
            if (!s_listIdx[k]) s_listCap = 0;
        if (!s_listCap) return 0;
    }
    memset(s_listN, 0, sizeof(s_listN));
    u32 cur = ~0u, pos = 0;
    for (i = 0; i < n; i++)
    {
        const TaStrip *s = &s_scene.strips[i];
        __dcbt(8 * sizeof(TaStrip), s);
        if (s->pass != s_pass || s->count < 3 || s->list > 4) continue;
        if (s->list != cur)
        {
            if (cur != ~0u) s_listN[cur] = pos;
            cur = s->list;
            pos = s_listN[cur];
        }
        s_listIdx[cur][pos++] = i;
    }
    if (cur != ~0u) s_listN[cur] = pos;
    return 1;
}

static void draw_list_sorted(u32 list)
{
    state_cache_reset();
    s_rtT0 = prof_ticks();
    static TriKey *keys;
    static u32 keyCap;
    static u8 *insideOf;
    static u32 insideCap;
    const TaStrip *prev = NULL;
    u32 i, j, n = 0, prevInside = 0, prevStrip = ~0u, inside = 0;
    if (keyCap < s_scene.vertCount)
    {
        free(keys);
        keyCap = s_scene.vertCount + 4096;
        keys = (TriKey *)malloc(keyCap * sizeof(TriKey));
        if (!keys)
        {
            keyCap = 0;
            return;
        }
    }
    if (insideCap < s_scene.stripCount)
    {
        free(insideOf);
        insideCap = s_scene.stripCount + 1024;
        insideOf = (u8 *)malloc(insideCap);
        if (!insideOf)
        {
            insideCap = 0;
            return;
        }
    }
    for (j = 0; j < s_listN[list]; j++)
    {
        u32 i = s_listIdx[list][j];
        const TaStrip *s = &s_scene.strips[i];
        const TaVertex *v = &s_scene.verts[s->first];
        u32 k;
        insideOf[i] = (u8)((s->pcw >> 3) & 1 ? uv_inside(s) : 0);
        for (k = 0; k + 2 < s->count; k++)
        {
            f32 z = v[k].z;
            union { f32 f; u32 u; } bits;
            if (v[k + 1].z < z) z = v[k + 1].z;
            if (v[k + 2].z < z) z = v[k + 2].z;
            bits.f = z > 0 ? z : 0;
            keys[n].z = g_ta_trans_always_last && (s->isp >> 29) == 7 ? 0xFFFFFFFFu : bits.u;
            keys[n].seq = n;
            keys[n].strip = i;
            keys[n].k = k;
            n++;
        }
    }
    s_rtKeys += prof_ticks() - s_rtT0;
    s_rtT0 = prof_ticks();
    sort_tri_keys(keys, n);
    s_rtSort += prof_ticks() - s_rtT0;
    s_rtT0 = prof_ticks();
    s_rtTris += n;
    s_dev->SetRenderState(D3DRS_COLORWRITEENABLE, 0);
    s_depthPass = 1;
    for (j = 0; g_xb_trans_depth && j < s_listN[list]; j++)
    {
        u32 i = s_listIdx[list][j];
        const TaStrip *s = &s_scene.strips[i];
        if (!ta_strip_can_cover(&s_scene, s)) continue;
        inside = insideOf[i];
        if (!prev || !same_state(prev, s) || inside != prevInside)
        {
            flush();
            apply_state(s, inside);
            prev = s;
            prevInside = inside;
        }
        draw_strip(s);
    }
    flush();
    s_depthPass = 0;
    s_rtDepth += prof_ticks() - s_rtT0;
    s_dev->SetRenderState(D3DRS_COLORWRITEENABLE, D3DCOLORWRITEENABLE_ALL);
    prev = NULL;
    prevStrip = ~0u;
    for (i = 0; i < n; i++)
    {
        const TaStrip *s = &s_scene.strips[keys[i].strip];
        if (keys[i].strip != prevStrip)
        {
            inside = insideOf[keys[i].strip];
            if (!prev || !same_state(prev, s) || inside != prevInside)
            {
                flush();
                apply_state(s, inside);
                prev = s;
                prevInside = inside;
            }
            prevStrip = keys[i].strip;
        }
        draw_strip_tri(s, keys[i].k);
    }
    flush();
    set_clip(0);
}

static void draw_list(u32 list)
{
    state_cache_reset();
    const TaStrip *prev = NULL;
    u32 j, prevInside = 0;
    if (list == TA_LIST_TRANS && s_transAutosort)
    {
        draw_list_sorted(list);
        return;
    }
    for (j = 0; j < s_listN[list]; j++)
    {
        const TaStrip *s = &s_scene.strips[s_listIdx[list][j]];
        u32 inside;
        if (j + 4 < s_listN[list]) __dcbt(0, &s_scene.strips[s_listIdx[list][j + 4]]);
        if (j + 1 < s_listN[list])
        {
            const TaVertex *nv = &s_scene.verts[s_scene.strips[s_listIdx[list][j + 1]].first];
            __dcbt(0, nv);
            __dcbt(128, nv);
        }
        inside = (s->pcw >> 3) & 1 ? uv_inside(s) : 0;
        if (!prev || !same_state(prev, s) || inside != prevInside)
        {
            flush();
            apply_state(s, inside);
            prev = s;
            prevInside = inside;
        }
        draw_strip(s);
    }
    flush();
    set_clip(0);
}

static f32 s_modW, s_modH;
#define MOD_CLIP_MARGIN 256.0

static u32 clip_mod_tri(const TaModTri *t, f64 out[9][3])
{
    f64 a[9][3], b[9][3], lim[4];
    u32 n = 3, i, e;
    lim[0] = -MOD_CLIP_MARGIN;
    lim[1] = s_modW + MOD_CLIP_MARGIN;
    lim[2] = -MOD_CLIP_MARGIN;
    lim[3] = s_modH + MOD_CLIP_MARGIN;
    for (i = 0; i < 3; i++)
    {
        a[i][0] = t->x[i];
        a[i][1] = t->y[i];
        a[i][2] = t->z[i];
    }
    for (e = 0; e < 4 && n; e++)
    {
        u32 axis = e >> 1, m = 0;
        f64 sgn = (e & 1) ? -1.0 : 1.0, l = lim[e];
        for (i = 0; i < n; i++)
        {
            const f64 *p = a[i], *q = a[(i + 1) % n];
            f64 dp = (p[axis] - l) * sgn, dq = (q[axis] - l) * sgn;
            if (dp >= 0 && m < 9)
            {
                b[m][0] = p[0];
                b[m][1] = p[1];
                b[m][2] = p[2];
                m++;
            }
            if (((dp >= 0) != (dq >= 0)) && m < 9)
            {
                f64 f = dp / (dp - dq);
                b[m][0] = p[0] + (q[0] - p[0]) * f;
                b[m][1] = p[1] + (q[1] - p[1]) * f;
                b[m][2] = p[2] + (q[2] - p[2]) * f;
                m++;
            }
        }
        memcpy(a, b, sizeof(f64) * 3 * m);
        n = m;
    }
    memcpy(out, a, sizeof(f64) * 3 * n);
    return n;
}

static int vol_tri(const TaModTri *t)
{
    XVtx *o;
    f32 x0 = t->x[0], x1 = t->x[1], x2 = t->x[2], y0 = t->y[0], y1 = t->y[1], y2 = t->y[2];
    f32 r0 = t->z[0], r1 = t->z[1], r2 = t->z[2];
    f32 xs = s_xScale, xo = s_xOff, ys = s_yScale, ds = s_depthScale;
    f32 z0, z1, z2, w0, w1, w2, d0, d1, d2, p0, p1, p2;
    if (s_volN + 3 > s_volCap)
    {
        u32 cap = s_volN * 2 + 1024;
        XVtx *p = (XVtx *)realloc(s_volVtx, cap * sizeof(XVtx));
        if (!p) return 0;
        s_volVtx = p;
        s_volCap = cap;
    }
    z0 = (f32)__fsel(r0 - 1e-9f, __fsel(1e6f - r0, r0, 1e6f), 1e-9f);
    z1 = (f32)__fsel(r1 - 1e-9f, __fsel(1e6f - r1, r1, 1e6f), 1e-9f);
    z2 = (f32)__fsel(r2 - 1e-9f, __fsel(1e6f - r2, r2, 1e6f), 1e-9f);
    w0 = 1.0f / z0;
    w1 = 1.0f / z1;
    w2 = 1.0f / z2;
    p0 = r0 * ds;
    p1 = r1 * ds;
    p2 = r2 * ds;
    p0 = (f32)__fsel(1.0f - p0, p0, 1.0f);
    p1 = (f32)__fsel(1.0f - p1, p1, 1.0f);
    p2 = (f32)__fsel(1.0f - p2, p2, 1.0f);
    d0 = z0 * ds;
    d1 = z1 * ds;
    d2 = z2 * ds;
    o = &s_volVtx[s_volN];
    o[0].x = (x0 * xs - xo) * w0;
    o[1].x = (x1 * xs - xo) * w1;
    o[2].x = (x2 * xs - xo) * w2;
    o[0].y = (1.0f - y0 * ys) * w0;
    o[1].y = (1.0f - y1 * ys) * w1;
    o[2].y = (1.0f - y2 * ys) * w2;
    o[0].z = p0 * w0;
    o[1].z = p1 * w1;
    o[2].z = p2 * w2;
    o[0].w = o[0].fogW = w0;
    o[1].w = o[1].fogW = w1;
    o[2].w = o[2].fogW = w2;
    o[0].base = o[1].base = o[2].base = 0;
    o[0].offs = o[1].offs = o[2].offs = 0;
    o[0].u = o[1].u = o[2].u = 0.0f;
    o[0].v = o[1].v = o[2].v = 0.0f;
    if (s_exactDepth)
    {
        f64 ex1 = (f64)x1 - x0, ey1 = (f64)y1 - y0, ed1 = (f64)d1 - d0;
        f64 ex2 = (f64)x2 - x0, ey2 = (f64)y2 - y0, ed2 = (f64)d2 - d0;
        f64 det = ex1 * ey2 - ex2 * ey1, a = 0, b = 0, c;
        u32 k;
        if (det != 0)
        {
            a = (ed1 * ey2 - ed2 * ey1) / det;
            b = (ex1 * ed2 - ex2 * ed1) / det;
        }
        c = (f64)d0 - a * x0 - b * y0;
        for (k = 0; k < 3; k++)
        {
            o[k].plane[0] = (f32)a;
            o[k].plane[1] = (f32)b;
            o[k].plane[2] = (f32)c;
        }
    }
    s_volN += 3;
    return 1;
}

static void mod_tris(u32 first, u32 count, u32 cull)
{
    u32 k;
    const f64 limX0 = -MOD_CLIP_MARGIN, limX1 = s_modW + MOD_CLIP_MARGIN, limY0 = -MOD_CLIP_MARGIN, limY1 = s_modH + MOD_CLIP_MARGIN;
    const int direct = s_volBuilding && !s_depthHuge;
    for (k = 0; k < count; k++)
    {
        const TaModTri *t = &s_scene.modTris[first + k];
        f64 area = ((f64)t->x[1] - t->x[0]) * ((f64)t->y[2] - t->y[0]) - ((f64)t->x[2] - t->x[0]) * ((f64)t->y[1] - t->y[0]);
        TaVertex v[3];
        u32 i;
        if (area == 0 || (cull == 2 && area < 0) || (cull == 3 && area > 0)) continue;
        for (i = 0; i < 3; i++)
            if (t->x[i] < limX0 || t->x[i] > limX1 || t->y[i] < limY0 || t->y[i] > limY1) break;
        if (i == 3 && direct)
        {
            if (s_batchN) flush();
            if (vol_tri(t)) continue;
        }
        memset(v, 0, sizeof(v));
        if (i < 3)
        {
            f64 c[9][3];
            u32 n = clip_mod_tri(t, c), j;
            for (j = 1; j + 1 < n; j++)
            {
                const u32 idx[3] = { 0, j, j + 1 };
                batch_mode(0);
                if (s_batchN + 3 > BATCH_VERTICES) flush();
                for (i = 0; i < 3; i++)
                {
                    v[i].x = (f32)c[idx[i]][0];
                    v[i].y = (f32)c[idx[i]][1];
                    v[i].z = (f32)c[idx[i]][2];
                    put_vertex(&s_batch[s_batchN + i], &v[i], &v[i]);
                }
                s_batchN += 3;
            }
            continue;
        }
        batch_mode(0);
        if (s_batchN + 3 > BATCH_VERTICES) flush();
        for (i = 0; i < 3; i++)
        {
            v[i].x = t->x[i];
            v[i].y = t->y[i];
            v[i].z = t->z[i];
            put_vertex(&s_batch[s_batchN + i], &v[i], &v[i]);
        }
        s_batchN += 3;
    }
    flush();
}

static void draw_mod_volumes(int w, int h)
{
    u32 i, base = ~0u, scale = jreg(0x005F8074) & 0xFF, volCull = 0;
    int exactBefore = s_exactDepth;
    TaVertex q[4];
    XVtx *o;
    if (!s_depthHuge) s_exactDepth = 1;
    s_modW = (f32)w;
    s_modH = (f32)h;
    s_dev->SetPixelShader(pixel_shader(0x20 | (2 << 6)));
    s_dev->SetTexture(0, NULL);
    s_dev->SetRenderState(D3DRS_ALPHABLENDENABLE, FALSE);
    s_dev->SetRenderState(D3DRS_ALPHATESTENABLE, FALSE);
    s_dev->SetRenderState(D3DRS_ZWRITEENABLE, FALSE);
    s_dev->SetRenderState(D3DRS_COLORWRITEENABLE, 0);
    for (i = 0; i < s_scene.modVolCount; i++)
    {
        const TaModVol *m = &s_scene.modVols[i];
        u32 mode = m->isp >> 29, cull = (m->isp >> 27) & 3;
        if (m->list != TA_LIST_OPAQUE_MOD || m->pass != s_pass || !m->count) continue;
        if (base == ~0u)
        {
            base = m->first;
            s_volN = 0;
            s_volOk = 1;
            volCull = cull;
        }
        if (cull != volCull) s_volOk = 0;
        s_dev->SetRenderState(D3DRS_ZENABLE, D3DZB_TRUE);
        s_dev->SetRenderState(D3DRS_ZFUNC, D3DCMP_GREATER);
        s_dev->SetRenderState(D3DRS_STENCILWRITEMASK, 2);
        s_dev->SetRenderState(D3DRS_STENCILFUNC, D3DCMP_ALWAYS);
        s_dev->SetRenderState(D3DRS_STENCILZFAIL, D3DSTENCILOP_KEEP);
        s_dev->SetRenderState(D3DRS_STENCILFAIL, D3DSTENCILOP_KEEP);
        if (!m->last && mode)
        {
            s_dev->SetRenderState(D3DRS_STENCILREF, 2);
            s_dev->SetRenderState(D3DRS_STENCILPASS, D3DSTENCILOP_REPLACE);
        }
        else
            s_dev->SetRenderState(D3DRS_STENCILPASS, D3DSTENCILOP_INVERT);
        {
            u32 from = s_volN;
            s_volBuilding = 1;
            mod_tris(m->first, m->count, cull);
            s_volBuilding = 0;
            vol_draw(from, s_volN - from);
        }
        if (mode == 1 || mode == 2)
        {
            s_dev->SetRenderState(D3DRS_ZENABLE, D3DZB_FALSE);
            s_dev->SetRenderState(D3DRS_STENCILWRITEMASK, 3);
            s_dev->SetRenderState(D3DRS_STENCILMASK, 3);
            s_dev->SetRenderState(D3DRS_STENCILFUNC, D3DCMP_LESSEQUAL);
            s_dev->SetRenderState(D3DRS_STENCILREF, 1);
            s_dev->SetRenderState(D3DRS_STENCILPASS, mode == 1 ? D3DSTENCILOP_REPLACE : D3DSTENCILOP_KEEP);
            s_dev->SetRenderState(D3DRS_STENCILFAIL, D3DSTENCILOP_ZERO);
            if (s_volOk) vol_draw(0, s_volN);
            else mod_tris(base, m->first + m->count - base, cull);
            s_dev->SetRenderState(D3DRS_STENCILMASK, 0xFF);
            base = ~0u;
        }
    }
    s_dev->SetRenderState(D3DRS_COLORWRITEENABLE, D3DCOLORWRITEENABLE_ALL);
    s_dev->SetRenderState(D3DRS_ZENABLE, D3DZB_FALSE);
    s_dev->SetRenderState(D3DRS_ALPHABLENDENABLE, TRUE);
    s_dev->SetRenderState(D3DRS_SRCBLEND, D3DBLEND_SRCALPHA);
    s_dev->SetRenderState(D3DRS_DESTBLEND, D3DBLEND_INVSRCALPHA);
    s_dev->SetRenderState(D3DRS_STENCILFUNC, D3DCMP_EQUAL);
    s_dev->SetRenderState(D3DRS_STENCILREF, 0x81);
    s_dev->SetRenderState(D3DRS_STENCILMASK, 0x81);
    s_dev->SetRenderState(D3DRS_STENCILWRITEMASK, 3);
    s_dev->SetRenderState(D3DRS_STENCILPASS, D3DSTENCILOP_ZERO);
    s_dev->SetRenderState(D3DRS_STENCILFAIL, D3DSTENCILOP_ZERO);
    memset(q, 0, sizeof(q));
    (void)w;
    q[0].x = q[2].x = (s_xOff - 1.0f) / s_xScale;
    q[1].x = q[3].x = (s_xOff + 1.0f) / s_xScale;
    q[2].y = q[3].y = (f32)h;
    for (i = 0; i < 4; i++)
    {
        q[i].z = 1.0f;
        q[i].base = (255 - scale) << 24;
    }
    flush();
    batch_mode(0);
    o = &s_batch[0];
    put_vertex(&o[0], &q[0], &q[0]);
    put_vertex(&o[1], &q[1], &q[1]);
    put_vertex(&o[2], &q[2], &q[2]);
    put_vertex(&o[3], &q[2], &q[2]);
    put_vertex(&o[4], &q[1], &q[1]);
    put_vertex(&o[5], &q[3], &q[3]);
    s_batchN = 6;
    flush();
    s_dev->SetRenderState(D3DRS_STENCILMASK, 0xFF);
    s_dev->SetRenderState(D3DRS_STENCILWRITEMASK, 0xFF);
    s_dev->SetRenderState(D3DRS_ZENABLE, D3DZB_TRUE);
    s_exactDepth = exactBefore;
}

static void fog_setup(void)
{
    u32 h = 2166136261u, i, den = jreg(0x005F80B8);
    f32 c[12];
    if (!g_xb_fog) return;
    for (i = 0; i < 128; i++) h = (h ^ (jreg(0x005F8200 + i * 4) & 0xFFFF)) * 16777619u;
    if (!s_fogTex || h != s_fogHash)
    {
        IDirect3DTexture9 *t = NULL;
        D3DLOCKED_RECT lr;
        if (SUCCEEDED(s_dev->CreateTexture(128, 1, 1, 0, D3DFMT_LIN_A8R8G8B8, D3DPOOL_DEFAULT, &t, NULL)) && t &&
            SUCCEEDED(t->LockRect(0, &lr, NULL, 0)))
        {
            u32 *p = (u32 *)lr.pBits;
            for (i = 0; i < 128; i++)
            {
                u32 e = jreg(0x005F8200 + i * 4);
                p[i] = 0xFF000000u | (((e >> 8) & 0xFF) << 16) | ((e & 0xFF) << 8);
            }
            t->UnlockRect(0);
            retire(s_fogTex);
            s_fogTex = t;
            s_fogHash = h;
        }
        else if (t)
            t->Release();
    }
    c[0] = (f32)((den >> 8) & 0xFF) / 128.0f * (f32)ldexp(1.0, (int)(s8)(den & 0xFF));
    c[1] = c[2] = c[3] = 0;
    for (i = 0; i < 2; i++)
    {
        u32 col = jreg(i ? 0x005F80B4 : 0x005F80B0);
        c[4 + i * 4] = ((col >> 16) & 0xFF) / 255.0f;
        c[5 + i * 4] = ((col >> 8) & 0xFF) / 255.0f;
        c[6 + i * 4] = (col & 0xFF) / 255.0f;
        c[7 + i * 4] = 1.0f;
    }
    s_dev->SetPixelShaderConstantF(0, c, 3);
    s_dev->SetTexture(1, s_fogTex);
    s_dev->SetSamplerState(1, D3DSAMP_MINFILTER, D3DTEXF_POINT);
    s_dev->SetSamplerState(1, D3DSAMP_MAGFILTER, D3DTEXF_POINT);
    s_dev->SetSamplerState(1, D3DSAMP_MIPFILTER, D3DTEXF_NONE);
    s_dev->SetSamplerState(1, D3DSAMP_ADDRESSU, D3DTADDRESS_CLAMP);
    s_dev->SetSamplerState(1, D3DSAMP_ADDRESSV, D3DTADDRESS_CLAMP);
}

static void gpu_dump(int w, int h);
static void test_capture(int w, int h);
static void scene_dump_to(const char *path, const u32 *ta, u32 words, const u32 *regs);

static FrameSlot *frame_slot(u32 addr, int w, int h, int *fresh)
{
    FrameSlot *best = &s_frames[0];
    u32 i;
    for (i = 0; i < FRAME_SLOTS; i++)
    {
        if (s_frames[i].tex && s_frames[i].addr == addr)
        {
            best = &s_frames[i];
            break;
        }
        if (s_frames[i].lastUse < best->lastUse) best = &s_frames[i];
    }
    *fresh = !best->tex || best->addr != addr || best->w != w || best->h != h;
    if (!best->tex || best->w != w || best->h != h)
    {
        retire(best->tex);
        best->tex = NULL;
        if (FAILED(s_dev->CreateTexture(w, h, 1, 0, D3DFMT_A8R8G8B8, D3DPOOL_DEFAULT, &best->tex, NULL))) best->tex = NULL;
        best->w = w;
        best->h = h;
    }
    best->addr = addr;
    best->lastUse = s_renders;
    return best;
}

static const char s_packSource[] =
    "sampler raw : register(s0);\n"
    "float4 pack : register(c0);\n"
    "float4 rawSize : register(c1);\n"
    "float4 main(float2 vpos : VPOS) : COLOR\n"
    "{\n"
    "  float4 t = floor(tex2Dlod(raw, float4((floor(vpos) + 0.5) * rawSize.xy, 0, 0)) * 255.0 + 0.5);\n"
    "  float4 o;\n"
    "  if (pack.x == 1)\n"
    "  {\n"
    "    float3 q = floor(t.rgb / float3(8, 4, 8));\n"
    "    o.rgb = (q * float3(8, 4, 8) + floor(q / float3(4, 16, 4))) / 255.0;\n"
    "    o.a = 1;\n"
    "  }\n"
    "  else if (pack.x == 2)\n"
    "    o = floor(t / 16) * 17 / 255.0;\n"
    "  else\n"
    "  {\n"
    "    float3 q = floor(t.rgb / 8);\n"
    "    o.rgb = (q * 8 + floor(q / 4)) / 255.0;\n"
    "    o.a = pack.x == 0 ? pack.z : (t.a >= pack.y ? 1 : 0);\n"
    "  }\n"
    "  return o;\n"
    "}\n";

static u32 pow2_at_least(u32 v)
{
    u32 p = 8;
    while (p < v && p < 1024) p <<= 1;
    return p;
}

static void rtt_finish(u32 addr, int w, int h, u32 stride)
{
    u32 ctrl = jreg(0x005F8048), mode = ctrl & 7;
    int tw = (int)pow2_at_least((u32)w), th = (int)pow2_at_least((u32)h);
    FrameSlot *slot;
    D3DRECT src;
    D3DVIEWPORT9 vp;
    XVtx q[4];
    f32 c[8];
    int k, fresh;
    if (mode > 3)
    {
        static int warned;
        if (!warned++) LOG_WARN("[xenos] render to texture with packing %u (24 or 32-bit): not drawn as a texture", mode);
        return;
    }
    if (tw > RT_W || th > RT_H)
    {
        tw = w;
        th = h;
    }
    if (!s_packPs)
    {
        LPD3DXBUFFER code = compile(s_packSource, "ps_3_0", NULL);
        if (!code) return;
        s_dev->CreatePixelShader((const DWORD *)code->GetBufferPointer(), &s_packPs);
        code->Release();
        if (!s_packPs) return;
    }
    if (!s_rttRaw || s_rttRawW != w || s_rttRawH != h)
    {
        retire(s_rttRaw);
        s_rttRaw = NULL;
        if (FAILED(s_dev->CreateTexture(w, h, 1, 0, D3DFMT_A8R8G8B8, D3DPOOL_DEFAULT, &s_rttRaw, NULL))) return;
        s_rttRawW = w;
        s_rttRawH = h;
    }
    slot = frame_slot(addr | FRAME_RTT, tw, th, &fresh);
    if (!slot->tex) return;
    src.x1 = 0; src.y1 = 0; src.x2 = w; src.y2 = h;
    s_dev->Resolve(D3DRESOLVE_RENDERTARGET0, &src, s_rttRaw, NULL, 0, 0, NULL, 0.0f, 0, NULL);
    vp.X = 0; vp.Y = 0; vp.Width = (DWORD)tw; vp.Height = (DWORD)th; vp.MinZ = 0.0f; vp.MaxZ = 1.0f;
    s_dev->SetViewport(&vp);
    s_dev->SetRenderState(D3DRS_ZENABLE, D3DZB_FALSE);
    s_dev->SetRenderState(D3DRS_ZWRITEENABLE, FALSE);
    s_dev->SetRenderState(D3DRS_STENCILENABLE, FALSE);
    s_dev->SetRenderState(D3DRS_ALPHABLENDENABLE, FALSE);
    s_dev->SetRenderState(D3DRS_ALPHATESTENABLE, FALSE);
    s_dev->SetRenderState(D3DRS_SCISSORTESTENABLE, FALSE);
    s_dev->SetRenderState(D3DRS_COLORWRITEENABLE, D3DCOLORWRITEENABLE_ALL);
    s_dev->Clear(0, NULL, D3DCLEAR_TARGET, 0, 1.0f, 0);
    s_dev->SetTexture(0, s_rttRaw);
    s_dev->SetSamplerState(0, D3DSAMP_MINFILTER, D3DTEXF_POINT);
    s_dev->SetSamplerState(0, D3DSAMP_MAGFILTER, D3DTEXF_POINT);
    s_dev->SetSamplerState(0, D3DSAMP_MIPFILTER, D3DTEXF_NONE);
    s_dev->SetSamplerState(0, D3DSAMP_ADDRESSU, D3DTADDRESS_CLAMP);
    s_dev->SetSamplerState(0, D3DSAMP_ADDRESSV, D3DTADDRESS_CLAMP);
    s_dev->SetPixelShader(s_packPs);
    c[0] = (f32)mode; c[1] = (f32)((ctrl >> 16) & 0xFF); c[2] = (ctrl & 0x8000u) ? 1.0f : 0.0f; c[3] = 0.0f;
    c[4] = 1.0f / (f32)w; c[5] = 1.0f / (f32)h; c[6] = 0.0f; c[7] = 0.0f;
    s_dev->SetPixelShaderConstantF(0, c, 2);
    memset(q, 0, sizeof(q));
    for (k = 0; k < 4; k++)
    {
        f32 px = (k & 1) ? (f32)w : 0.0f, py = (k & 2) ? (f32)h : 0.0f;
        q[k].x = px / (f32)tw * 2.0f - 1.0f;
        q[k].y = 1.0f - py / (f32)th * 2.0f;
        q[k].z = 0.5f;
        q[k].w = 1.0f;
        q[k].fogW = 1.0f;
    }
    bind_xvtx();
    s_dev->DrawPrimitiveUP(D3DPT_TRIANGLESTRIP, 2, q, sizeof(XVtx));
    src.x1 = 0; src.y1 = 0; src.x2 = tw; src.y2 = th;
    s_dev->Resolve(D3DRESOLVE_RENDERTARGET0, &src, slot->tex, NULL, 0, 0, NULL, 0.0f, 0, NULL);
    s_dev->SetTexture(0, NULL);
    state_cache_reset();
    slot->vramOff = addr;
    slot->vramBytes = (stride ? stride : (u32)w * 2) * (u32)h;
    slot->stamp = vram_cache_stamp();
}

static void side_query(int w, int h, int rtW, int rtH)
{
    XVtx q[12];
    f32 l = (0.0f * s_xScale - s_xOff), r = ((f32)w * s_xScale - s_xOff), z = depth_of(s_scene.bgDepth);
    int k, side;
    (void)h;
    if (l <= -1.0f || r >= 1.0f) return;
    memset(q, 0, sizeof(q));
    for (side = 0; side < 2; side++)
    {
        f32 x0 = side ? r : -1.0f, x1 = side ? 1.0f : l;
        static const int corner[6] = { 0, 1, 2, 2, 1, 3 };
        for (k = 0; k < 6; k++)
        {
            XVtx *v = &q[side * 6 + k];
            v->x = (corner[k] & 1) ? x1 : x0;
            v->y = (corner[k] & 2) ? -1.0f : 1.0f;
            v->z = z;
            v->w = 1.0f;
            v->fogW = 1.0f;
        }
    }
    s_sidePixels = (u32)((f32)rtW * (l + 1.0f) * 0.5f + 0.5f) * (u32)rtH + (u32)((f32)rtW * (1.0f - r) * 0.5f + 0.5f) * (u32)rtH;
    s_dev->SetRenderState(D3DRS_SCISSORTESTENABLE, FALSE);
    s_scissor = ~0u;
    s_dev->SetRenderState(D3DRS_STENCILENABLE, FALSE);
    s_dev->SetRenderState(D3DRS_ALPHATESTENABLE, FALSE);
    s_dev->SetRenderState(D3DRS_ALPHABLENDENABLE, FALSE);
    s_dev->SetRenderState(D3DRS_COLORWRITEENABLE, 0);
    s_dev->SetRenderState(D3DRS_ZENABLE, D3DZB_TRUE);
    s_dev->SetRenderState(D3DRS_ZWRITEENABLE, FALSE);
    s_dev->SetRenderState(D3DRS_ZFUNC, D3DCMP_GREATEREQUAL);
    s_dev->SetTexture(0, NULL);
    s_dev->SetPixelShader(pixel_shader(0x20 | (2 << 6)));
    bind_xvtx();
    s_sideQuery->Issue(D3DISSUE_BEGIN);
    s_dev->DrawPrimitiveUP(D3DPT_TRIANGLELIST, 4, q, sizeof(XVtx));
    s_sideQuery->Issue(D3DISSUE_END);
    s_sideQueryBusy = 1;
    s_dev->SetRenderState(D3DRS_COLORWRITEENABLE, D3DCOLORWRITEENABLE_ALL);
    state_cache_reset();
}

static int movie_frame(f32 w, f32 h)
{
    u32 i;
    for (i = 0; i < s_scene.stripCount; i++)
    {
        const TaStrip *st = &s_scene.strips[i];
        const TaVertex *v = s_scene.verts + st->first;
        f32 x0, x1, y0, y1;
        u32 k;
        if (!((st->pcw >> 3) & 1) || ((st->tcw >> 27) & 7) != 3 || !st->count) continue;
        x0 = x1 = v[0].x;
        y0 = y1 = v[0].y;
        for (k = 1; k < st->count; k++)
        {
            if (v[k].x < x0) x0 = v[k].x;
            if (v[k].x > x1) x1 = v[k].x;
            if (v[k].y < y0) y0 = v[k].y;
            if (v[k].y > y1) y1 = v[k].y;
        }
        if ((x1 - x0) * (y1 - y0) >= 0.6f * w * h) return 1;
    }
    return 0;
}

static void render_frame(void)
{
    u32 words = s_job.words, i, passes;
    const u32 *data = s_job.ta;
    int w, h, outW, rtW, rtH, hscale;
    f32 scale, maxZ, wide, reveal;
    int wideRt, view43 = 0;
    u32 addr = jreg(0x005F8060) & (VRAM_SIZE - 1), stride = (jreg(0x005F804C) & 0x1FF) * 8;
    int rtt = (jreg(0x005F8060) >> 24) & 1;
    u64 t0;
    D3DVIEWPORT9 vp;
    D3DRECT src;
    DWORD halfPixel;
    FrameSlot *slot;
    int fresh, cx0, cy0, cx1, cy1;
    if (!frame_size(&w, &h, &outW, &hscale)) return;
    cx0 = (int)(jreg(0x005F8068) & 0x7FF) * (hscale ? 2 : 1);
    cy0 = (int)(jreg(0x005F806C) & 0x3FF);
    cx1 = w;
    cy1 = h;
    if (!rtt && !s_testMode)
    {
        u32 rsize = jreg(0x005F805C), depth = (jreg(0x005F8044) >> 2) & 3;
        int dispW = (int)(((rsize & 0x3FF) + 1) * 4 / (depth == 2 ? 3 : depth == 3 ? 4 : 2));
        int dispH = (int)(((rsize >> 10) & 0x3FF) + 1) * ((jreg(0x005F80D0) >> 4) & 1 ? 2 : 1);
        for (i = 0; i < FRAME_SLOTS; i++)
            if (s_frames[i].tex && s_frames[i].addr == addr && s_frames[i].vramBytes)
            {
                int oldOutW = hscale ? s_frames[i].taW / 2 : s_frames[i].taW;
                if (h * 3 <= s_frames[i].taH * 2 && dispH * 3 >= s_frames[i].taH * 2) h = s_frames[i].taH;
                if (w * 3 <= s_frames[i].taW * 2 && dispW * 3 >= oldOutW * 2)
                {
                    w = s_frames[i].taW;
                    outW = hscale ? w / 2 : w;
                }
                break;
            }
    }
    t0 = prof_ticks();
    s_palBound = 0;
    s_palBank = -1.0f;
    s_renders++;
    retire_poll();
    ta_scene_decode(&s_scene, data, words, s_job.regs);
    if (g_xb_orient && (s_renders & 3) == 0)
    {
        f32 a, d, u;
        ta_scene_orientation(&s_scene, hscale ? 0.5f : 1.0f, &a, &d, &u);
        s_orient[0] += 4.0f * a;
        s_orient[1] += 4.0f * d;
        s_orient[2] += 4.0f * u;
    }
    s_rDecode += prof_ticks() - t0;
    s_rFrames++;

    wide = g_xb_widescreen ? 4.0f / 3.0f : 1.0f;
    reveal = g_xb_widescreen == WIDE_REVEAL ? wide : 1.0f;
    wideRt = g_xb_widescreen && s_rtWide && !g_xb_render_1x && !s_testMode && !rtt;
    scale = (f32)(wideRt ? RT_WIDE_W : RT_W) / (outW * wide);
    if ((f32)RT_H / h < scale) scale = (f32)RT_H / h;
    if (g_xb_render_1x && scale > 1.0f) scale = 1.0f;
    if (s_testMode || rtt)
    {
        wide = s_testMode && !rtt && g_xb_widescreen == WIDE_REVEAL ? (f32)(outW + 2 * 128) / (f32)outW : 1.0f;
        reveal = wide;
        scale = 1.0f;
    }
    rtW = (int)(outW * wide * scale + 0.5f);
    rtH = (int)(h * scale + 0.5f);
    s_rtW = rtW;
    s_rtH = rtH;
    s_xScale = 2.0f / (w * reveal);
    s_xOff = 1.0f / reveal;
    s_yScale = 2.0f / h;
    s_taW = w;
    if (reveal > 1.0f && !s_testMode && !rtt) ta_scene_widen_full_screen(&s_scene, (f32)w, (f32)h, (s_xOff - 1.0f) / s_xScale, (s_xOff + 1.0f) / s_xScale);
    maxZ = s_scene.zMax > s_scene.bgDepth ? s_scene.zMax : s_scene.bgDepth;
    if (g_xb_mod_vols)
    {
        f32 volMax = 0.0f;
        for (i = 0; i < s_scene.modVolCount; i++)
        {
            const TaModVol *m = &s_scene.modVols[i];
            u32 k, j;
            if (m->list != TA_LIST_OPAQUE_MOD) continue;
            for (k = 0; k < m->count; k++)
                for (j = 0; j < 3; j++)
                {
                    f32 z = s_scene.modTris[m->first + k].z[j];
                    if (z > volMax) volMax = z;
                }
        }
        if (volMax > maxZ) maxZ *= 2.0f;
    }
    {
        f32 maxHuge = s_scene.zHuge;
        s_depthHuge = maxHuge > 0 && g_xb_huge_depth;
        if (maxHuge > 0)
        {
            s_hugeFrames++;
            if (maxHuge > s_hugeMax) s_hugeMax = maxHuge;
        }
        if (s_depthHuge)
        {
            f32 range = logf(maxHuge) * 1.44269504f - 19.9315686f;
            s_hugeLo = 19.9315686f;
            s_hugeInv = range > 1e-3f ? 1.0f / range : 1.0f;
        }
    }
    s_depthScale = maxZ > 0 ? 1.0f / maxZ : 1.0f;
    s_exactDepth = g_xb_exact_depth && !s_depthHuge;
    {
        f32 m[4];
        m[0] = 2.0f / ((f32)rtW * s_xScale);
        m[1] = (1.0f / (f32)rtW - 1.0f + s_xOff) / s_xScale;
        m[2] = 2.0f / ((f32)rtH * s_yScale);
        m[3] = 1.0f / ((f32)rtH * s_yScale);
        s_dev->SetPixelShaderConstantF(3, m, 1);
    }

    s_dev->GetRenderState(D3DRS_HALFPIXELOFFSET, &halfPixel);
    s_dev->SetRenderTarget(0, wideRt ? s_rtWide : s_rt);
    s_dev->SetDepthStencilSurface(wideRt ? s_depthWide : s_depth);
    vp.X = 0; vp.Y = 0; vp.Width = rtW; vp.Height = rtH; vp.MinZ = 0.0f; vp.MaxZ = 1.0f;
    s_dev->SetViewport(&vp);
    s_dev->SetRenderState(D3DRS_HALFPIXELOFFSET, TRUE);
    s_dev->SetRenderState(D3DRS_CULLMODE, D3DCULL_NONE);
    s_dev->SetRenderState(D3DRS_SCISSORTESTENABLE, FALSE);
    s_dev->SetRenderState(D3DRS_ZENABLE, D3DZB_TRUE);
    s_dev->SetRenderState(D3DRS_BLENDOP, D3DBLENDOP_ADD);
    s_dev->SetVertexDeclaration(s_decl);
    s_dev->SetVertexShader(s_vs);
    s_rawBound = 0;
    s_batchRaw = 0;
    fog_setup();
    s_dev->Clear(0, NULL, D3DCLEAR_TARGET | D3DCLEAR_ZBUFFER | D3DCLEAR_STENCIL, g_xb_fog ? s_scene.bgColorFog : s_scene.bgColor, depth_of(s_scene.bgDepth), 0);
    passes = ta_scene_passes(&s_scene);
    for (s_pass = 0; s_pass < passes; s_pass++)
    {
        u64 t1 = prof_ticks();
        s_passSorted = s_pass < 32 ? (s_job.passSorted >> s_pass) & 1 : (s_job.passSorted >> 31) & 1;
        s_transAutosort = g_xb_trans_sort && s_passSorted;
        s_modVols = 0;
        if (g_xb_mod_vols)
            for (i = 0; i < s_scene.modVolCount && !s_modVols; i++)
                s_modVols = s_scene.modVols[i].list == TA_LIST_OPAQUE_MOD && s_scene.modVols[i].pass == s_pass &&
                            s_scene.modVols[i].count;
        if (s_modVols)
        {
            s_dev->SetRenderState(D3DRS_STENCILENABLE, TRUE);
            s_dev->SetRenderState(D3DRS_STENCILWRITEMASK, 0xFF);
            s_dev->SetRenderState(D3DRS_STENCILMASK, 0xFF);
            s_dev->SetRenderState(D3DRS_STENCILFUNC, D3DCMP_ALWAYS);
            s_dev->SetRenderState(D3DRS_STENCILPASS, D3DSTENCILOP_REPLACE);
            s_dev->SetRenderState(D3DRS_STENCILZFAIL, D3DSTENCILOP_KEEP);
            s_dev->SetRenderState(D3DRS_STENCILFAIL, D3DSTENCILOP_KEEP);
        }
        if (!list_index_build()) break;
        if (s_modVols) shadow_share_build();
        draw_list(TA_LIST_OPAQUE);
        draw_list(TA_LIST_PUNCH);
        if (s_modVols) draw_mod_volumes(w, h);
        s_dev->SetRenderState(D3DRS_STENCILENABLE, FALSE);
        s_rOpaque += prof_ticks() - t1;
        t1 = prof_ticks();
        draw_list(TA_LIST_TRANS);
        s_rTrans += prof_ticks() - t1;
    }

    if (reveal > 1.0f && !s_testMode && !rtt)
    {
        DWORD left = 0;
        if (s_sideQueryBusy && s_sideQuery->GetData(&left, sizeof(left), 0) == S_OK)
        {
            s_sideQueryBusy = 0;
            if (s_sidePixels && left * 100u > s_sidePixels * (g_xb_sides_drawn ? SIDE_DRAWN_EMPTY_PCT : SIDE_EMPTY_PCT))
            {
                s_sideFullRun = 0;
                if (++s_sideEmptyRun >= SIDE_CROP_AFTER && !s_sideCrop)
                {
                    s_sideCrop = 1;
                    LOG_INFO("[xenos] 16:9: the sides left empty (%u%% untouched): the middle 4:3 shown", (u32)(left * 100u / s_sidePixels));
                }
            }
            else
            {
                s_sideEmptyRun = 0;
                if (++s_sideFullRun >= (g_xb_sides_drawn ? SIDE_DRAWN_FULL_AFTER : SIDE_FULL_AFTER) && s_sideCrop)
                {
                    s_sideCrop = 0;
                    LOG_INFO("[xenos] 16:9: the sides drawn again: shown");
                }
            }
        }
        if (s_sideQuery && !s_sideQueryBusy) side_query(w, h, rtW, rtH);
        view43 = s_sideCrop;
    }
    else if (g_xb_widescreen == WIDE_ANAMORPHIC && !s_testMode && !rtt)
        view43 = movie_frame((f32)w, (f32)h);
    if (reveal > 1.0f && !s_testMode && !rtt && cx0 > 0)
    {
        D3DRECT side[2];
        f32 l = ((f32)cx0 * s_xScale - s_xOff + 1.0f) * 0.5f * (f32)rtW, r = ((f32)w * s_xScale - s_xOff + 1.0f) * 0.5f * (f32)rtW;
        side[0].x1 = 0; side[0].y1 = 0; side[0].x2 = (LONG)l; side[0].y2 = rtH;
        side[1].x1 = (LONG)(r + 0.5f); side[1].y1 = 0; side[1].x2 = rtW; side[1].y2 = rtH;
        s_dev->SetRenderState(D3DRS_SCISSORTESTENABLE, FALSE);
        s_scissor = ~0u;
        s_dev->Clear(2, side, D3DCLEAR_TARGET, D3DCOLOR_ARGB(255, 0, 0, 0), 1.0f, 0);
    }
    if (g_xb_clip_margins && !s_testMode && !rtt && (cx0 > 0 || cy0 > 0))
    {
        D3DRECT m[2];
        DWORD n = 0;
        if (cy0 > 0)
        {
            m[n].x1 = 0; m[n].y1 = 0; m[n].x2 = rtW;
            m[n].y2 = (LONG)((f32)(cy0 < h ? cy0 : h) * (f32)rtH / (f32)h + 0.5f);
            n++;
        }
        if (cx0 > 0)
        {
            f32 l = ((f32)(cx0 < w ? cx0 : w) * s_xScale - s_xOff + 1.0f) * 0.5f * (f32)rtW;
            m[n].x1 = 0; m[n].y1 = 0; m[n].x2 = (LONG)(l + 0.5f); m[n].y2 = rtH;
            n++;
        }
        s_dev->SetRenderState(D3DRS_SCISSORTESTENABLE, FALSE);
        s_scissor = ~0u;
        s_dev->Clear(n, m, D3DCLEAR_TARGET, D3DCOLOR_ARGB(255, 0, 0, 0), 1.0f, 0);
        if (!s_clipMarginRenders++)
            LOG_INFO("[xenos] clipped margins shown black: %d lines above, %d pixels left", cy0, cx0);
    }
    if (rtt)
        rtt_finish(addr, rtW, rtH, stride);
    else if ((slot = frame_slot(addr, rtW, rtH, &fresh))->tex)
    {
        int rx0 = s_job.region[0], ry0 = s_job.region[1], rx1 = s_job.region[2], ry1 = s_job.region[3];
        if (!s_testMode)
        {
            if (cx0 * 3 >= w && rx0 < cx0) rx0 = cx0;
            if (cy0 * 3 >= h && ry0 < cy0) ry0 = cy0;
            if (cx1 * 3 <= w * 2 && rx1 > cx1) rx1 = cx1;
            if (cy1 * 3 <= h * 2 && ry1 > cy1) ry1 = cy1;
        }
        slot->scale = (f32)rtH / (f32)h;
        src.x1 = 0; src.y1 = 0; src.x2 = rtW; src.y2 = rtH;
        if (rx0 > 0 || ry0 > 0 || rx1 < w || ry1 < h)
        {
            D3DRECT r;
            f32 px0 = ((f32)rx0 * s_xScale - s_xOff + 1.0f) * 0.5f * (f32)rtW;
            f32 px1 = ((f32)rx1 * s_xScale - s_xOff + 1.0f) * 0.5f * (f32)rtW;
            if (rx0 <= 0) px0 = 0.0f;
            if (rx1 >= w) px1 = (f32)rtW;
            r.x1 = ((LONG)(px0 + 4.0f) & ~7);
            r.x2 = ((LONG)(px1 + 4.0f) & ~7);
            r.y1 = ((LONG)((f32)ry0 * (f32)rtH / (f32)h + 4.0f) & ~7);
            r.y2 = ((LONG)((f32)ry1 * (f32)rtH / (f32)h + 4.0f) & ~7);
            if (r.x1 < 0) r.x1 = 0;
            if (r.x2 > rtW) r.x2 = rtW;
            if (r.y2 > rtH) r.y2 = rtH;
            if (r.x2 < r.x1) r.x2 = r.x1;
            if (r.y2 < r.y1) r.y2 = r.y1;
            if (!s_regionRenders++)
                LOG_INFO("[xenos] render of a part of the frame (region array %d,%d-%d,%d of %dx%d): the rest kept", rx0, ry0, rx1, ry1,
                         w, h);
            if (fresh)
            {
                D3DRECT around[4];
                DWORD n = 0;
                if (r.y1 > 0) { around[n].x1 = 0; around[n].y1 = 0; around[n].x2 = rtW; around[n].y2 = r.y1; n++; }
                if (r.y2 < rtH) { around[n].x1 = 0; around[n].y1 = r.y2; around[n].x2 = rtW; around[n].y2 = rtH; n++; }
                if (r.x1 > 0) { around[n].x1 = 0; around[n].y1 = r.y1; around[n].x2 = r.x1; around[n].y2 = r.y2; n++; }
                if (r.x2 < rtW) { around[n].x1 = r.x2; around[n].y1 = r.y1; around[n].x2 = rtW; around[n].y2 = r.y2; n++; }
                s_dev->SetRenderState(D3DRS_SCISSORTESTENABLE, FALSE);
                s_scissor = ~0u;
                if (n && !s_testMode) s_dev->Clear(n, around, D3DCLEAR_TARGET, D3DCOLOR_ARGB(255, 0, 0, 0), 1.0f, 0);
                s_dev->Resolve(D3DRESOLVE_RENDERTARGET0, &src, slot->tex, NULL, 0, 0, NULL, 0.0f, 0, NULL);
            }
            else if (r.x2 > r.x1 && r.y2 > r.y1)
            {
                D3DPOINT at;
                at.x = r.x1;
                at.y = r.y1;
                s_dev->Resolve(D3DRESOLVE_RENDERTARGET0, &r, slot->tex, &at, 0, 0, NULL, 0.0f, 0, NULL);
            }
        }
        else
            s_dev->Resolve(D3DRESOLVE_RENDERTARGET0, &src, slot->tex, NULL, 0, 0, NULL, 0.0f, 0, NULL);
        slot->vramOff = ((addr & 0x3FFFFCu) << 1) | (addr & 0x800000u);
        slot->vramBytes = stride * frame_lines(h) * 2 + 8;
        slot->stamp = vram_cache_stamp();
        slot->taW = w;
        slot->taH = h;
        slot->xScale = s_xScale;
        slot->xOff = s_xOff;
        slot->view43 = view43;
        slot->wide = wide > 1.0f;
        slot->viewU0 = reveal > 1.0f && view43 ? (1.0f - s_xOff) * 0.5f : 0.0f;
        slot->viewU1 = reveal > 1.0f && view43 ? (1.0f + s_xOff) * 0.5f : 1.0f;
        slot->fence = g_xb_fb_readback ? s_dev->InsertFence() : 0;
    }
    gpu_dump(rtW, rtH);
    test_capture(rtW, rtH);
    s_dev->SetTexture(0, NULL);
    s_dev->SetTexture(1, NULL);
    if (s_palBound) s_dev->SetTexture(2, NULL);
    s_dev->SetRenderState(D3DRS_ALPHATESTENABLE, FALSE);
    s_dev->SetRenderState(D3DRS_ALPHABLENDENABLE, FALSE);
    s_dev->SetRenderState(D3DRS_ZENABLE, D3DZB_FALSE);
    s_dev->SetRenderState(D3DRS_ZWRITEENABLE, FALSE);
    s_dev->SetRenderState(D3DRS_HALFPIXELOFFSET, halfPixel);
    s_dev->SetRenderTarget(0, s_back);
    s_dev->SetDepthStencilSurface(NULL);
    retire_fence();
    prof_add(PROF_RENDER, prof_ticks() - t0);
}

static void wait_job(void)
{
    if (s_jobBusy)
    {
        prof_begin(PROF_RENDER_WAIT);
        while (s_jobBusy) WaitForSingleObject(s_jobDone, INFINITE);
        prof_end(PROF_RENDER_WAIT);
    }
    __lwsync();
}

static void render_submit(void);
static IDirect3DTexture9 *s_testTex;
static int s_testTexW, s_testTexH;

static void test_capture(int w, int h)
{
    D3DRECT src;
    D3DLOCKED_RECT lr;
    int y;
    if (!s_testMode || !s_testOut || w * h > s_testMax) return;
    if (!s_testTex || s_testTexW != w || s_testTexH != h)
    {
        if (s_testTex) s_testTex->Release();
        s_testTex = NULL;
        if (FAILED(s_dev->CreateTexture(w, h, 1, 0, D3DFMT_LIN_A8R8G8B8, D3DPOOL_DEFAULT, &s_testTex, NULL))) return;
        s_testTexW = w;
        s_testTexH = h;
    }
    src.x1 = 0; src.y1 = 0; src.x2 = w; src.y2 = h;
    s_dev->Resolve(D3DRESOLVE_RENDERTARGET0, &src, s_testTex, NULL, 0, 0, NULL, 0.0f, 0, NULL);
    s_dev->BlockUntilIdle();
    if (FAILED(s_testTex->LockRect(0, &lr, NULL, D3DLOCK_READONLY))) return;
    {
        const u32 *base = (const u32 *)lr.pBits;
        UINT aligned = (UINT)lr.Pitch / 4 >= (UINT)w ? (UINT)lr.Pitch / 4 : (UINT)((w + 31) & ~31);
        int x;
        for (y = 0; y < h; y++)
            for (x = 0; x < w; x++) s_testOut[y * w + x] = base[XGAddress2DTiledOffset((UINT)x, (UINT)y, aligned, 4)];
    }
    s_testTex->UnlockRect(0);
    s_testW = w;
    s_testH = h;
}

int xb_pvr_test_render(u32 *out, int maxPixels, int *w, int *h, int keep)
{
    if (!s_dev) return -1;
    xb_pvr_sync();
    if (!keep) xb_pvr_reset();
    s_testOut = out;
    s_testMax = maxPixels;
    s_testW = s_testH = 0;
    s_testMode = 1;
    render_submit();
    xb_pvr_sync();
    s_testMode = 0;
    s_testOut = NULL;
    *w = s_testW;
    *h = s_testH;
    return s_testW > 0 ? 0 : -1;
}

static char s_dumpPath[128];

static volatile LONG s_gpuDumpLeft;
static u32 s_gpuDumpNo;
static IDirect3DTexture9 *s_gpuDumpTex;
static int s_gpuDumpW, s_gpuDumpH;

void xb_pvr_dump_frames(int count)
{
    s_gpuDumpLeft = count;
}

static void gpu_dump(int w, int h)
{
    D3DRECT src;
    D3DLOCKED_RECT lr;
    char path[96], name[32];
    FILE *f;
    int y;
    if (s_gpuDumpLeft <= 0) return;
    if (!s_gpuDumpTex || s_gpuDumpW != w || s_gpuDumpH != h)
    {
        if (s_gpuDumpTex) s_gpuDumpTex->Release();
        s_gpuDumpTex = NULL;
        if (FAILED(s_dev->CreateTexture(w, h, 1, 0, D3DFMT_LIN_A8R8G8B8, D3DPOOL_DEFAULT, &s_gpuDumpTex, NULL))) return;
        s_gpuDumpW = w;
        s_gpuDumpH = h;
    }
    src.x1 = 0; src.y1 = 0; src.x2 = w; src.y2 = h;
    s_dev->Resolve(D3DRESOLVE_RENDERTARGET0, &src, s_gpuDumpTex, NULL, 0, 0, NULL, 0.0f, 0, NULL);
    s_dev->BlockUntilIdle();
    _snprintf(name, sizeof(name), "gpu_%03u.bmp", s_gpuDumpNo++);
    xb_fs_data_path(path, sizeof(path), "saves", name);
    f = fopen(path, "wb");
    if (f && SUCCEEDED(s_gpuDumpTex->LockRect(0, &lr, NULL, D3DLOCK_READONLY)))
    {
        u8 hd[54];
        u32 size = (u32)(w * h * 4), v;
        static u32 row[2048];
        memset(hd, 0, sizeof(hd));
        hd[0] = 'B'; hd[1] = 'M';
        v = 54 + size; memcpy(hd + 2, &v, 4); v = _byteswap_ulong(v); memcpy(hd + 2, &v, 4);
        v = _byteswap_ulong(54u); memcpy(hd + 10, &v, 4);
        v = _byteswap_ulong(40u); memcpy(hd + 14, &v, 4);
        v = _byteswap_ulong((u32)w); memcpy(hd + 18, &v, 4);
        v = _byteswap_ulong((u32)h); memcpy(hd + 22, &v, 4);
        hd[26] = 1; hd[28] = 32;
        fwrite(hd, 1, 54, f);
        for (y = h - 1; y >= 0; y--)
        {
            const u32 *p = (const u32 *)((const u8 *)lr.pBits + y * lr.Pitch);
            int x;
            for (x = 0; x < w && x < 2048; x++) row[x] = _byteswap_ulong(p[x]);
            fwrite(row, 4, (size_t)w, f);
        }
        s_gpuDumpTex->UnlockRect(0);
    }
    if (f) fclose(f);
    {
        _snprintf(name, sizeof(name), "gpu_%03u.scene", s_gpuDumpNo - 1);
        xb_fs_data_path(path, sizeof(path), "saves", name);
        scene_dump_to(path, s_job.ta, s_job.words, s_job.regs);
    }
    InterlockedDecrement(&s_gpuDumpLeft);
}

void xb_pvr_dump_next_scene(const char *path)
{
    strncpy(s_dumpPath, path, sizeof(s_dumpPath) - 1);
    s_dumpPath[sizeof(s_dumpPath) - 1] = 0;
}

static int dump_words(HANDLE h, const u32 *p, u32 n)
{
    static u32 buf[16384];
    while (n)
    {
        u32 k = n > 16384 ? 16384 : n, i;
        DWORD done = 0;
        for (i = 0; i < k; i++) buf[i] = _byteswap_ulong(p[i]);
        if (!WriteFile(h, buf, k * 4, &done, NULL) || done != k * 4) return -1;
        p += k;
        n -= k;
    }
    return 0;
}

static void scene_dump(const u32 *ta, u32 words, const u32 *regs)
{
    scene_dump_to(s_dumpPath, ta, words, regs);
}

static void scene_dump_to(const char *path, const u32 *ta, u32 words, const u32 *regs)
{
    u32 hd[8] = { SCENE_DUMP_MAGIC, 1, PVR_REG_WORDS, words, VRAM_SIZE, 0, 0, 0 };
    HANDLE h = CreateFileA(path, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    int ok;
    if (h == INVALID_HANDLE_VALUE)
    {
        LOG_ERROR("[xenos] cannot write %s", path);
        return;
    }
    ok = dump_words(h, hd, 8) == 0 && dump_words(h, regs, PVR_REG_WORDS) == 0 && dump_words(h, ta, words) == 0 &&
         dump_words(h, (const u32 *)g_vram, VRAM_SIZE / 4) == 0;
    CloseHandle(h);
    if (ok) LOG_INFO("[xenos] scene written to %s (%u TA words)", path, words);
    else LOG_ERROR("[xenos] writing %s failed", path);
}

int g_xb_fb_readback;

#define FB_BANDS 512
#define FB_BAND_LINES 2

struct FbPending
{
    u32 addr, lo, hi;
    u32 ctrl, stride, lines;
    u32 bandLines;
    u32 bands, left;
    u32 done[FB_BANDS / 32];
    int outW, hscale;
};
static FbPending s_fbPend[FRAME_SLOTS];
static u32 s_fbPendN, s_fbReadBacks, s_fbBands;
static u64 s_fbTicks, s_fbWaitTicks;

void xb_pvr_fb_stats(u32 *bands, f64 *ms, f64 *waitMs)
{
    f64 k = 1000.0 / (f64)prof_tick_rate();
    *bands = s_fbBands;
    *ms = (f64)s_fbTicks * k;
    *waitMs = (f64)s_fbWaitTicks * k;
    s_fbBands = 0;
    s_fbTicks = s_fbWaitTicks = 0;
}

static void fb_range_update(void)
{
    u32 i, lo = ~0u, hi = 0;
    for (i = 0; i < s_fbPendN; i++)
    {
        if (s_fbPend[i].lo < lo) lo = s_fbPend[i].lo;
        if (s_fbPend[i].hi > hi) hi = s_fbPend[i].hi;
    }
    if (!s_fbPendN) lo = hi = 0;
    g_pvr_fb_lo = lo;
    g_pvr_fb_hi = hi;
}

static void fb_note(void)
{
    FbPending p;
    int w, h, i;
    u32 sof = jreg(0x005F8060);
    if (!g_xb_fb_readback || ((sof >> 24) & 1) || !frame_size(&w, &h, &p.outW, &p.hscale)) return;
    p.addr = sof & (VRAM_SIZE - 1);
    p.ctrl = jreg(0x005F8048);
    p.stride = (jreg(0x005F804C) & 0x1FF) * 8;
    p.lines = frame_lines(h);
    if (!p.stride || !p.lines) return;
    p.bandLines = (p.lines + FB_BANDS - 1) / FB_BANDS;
    if (p.bandLines < FB_BAND_LINES) p.bandLines = FB_BAND_LINES;
    p.bands = p.left = (p.lines + p.bandLines - 1) / p.bandLines;
    memset(p.done, 0, sizeof(p.done));
    p.lo = p.addr;
    p.hi = p.addr + p.stride * p.lines;
    for (i = (int)s_fbPendN - 1; i >= 0; i--)
        if (s_fbPend[i].lo < p.hi && p.lo < s_fbPend[i].hi) s_fbPend[i] = s_fbPend[--s_fbPendN];
    if (s_fbPendN == FRAME_SLOTS) s_fbPend[0] = s_fbPend[--s_fbPendN];
    s_fbPend[s_fbPendN++] = p;
    fb_range_update();
}

static int fb_read_back(const FbPending *p, u32 y0, u32 y1, u64 t0)
{
    static int s_col[2 * 1024];
    FrameSlot *slot = NULL;
    D3DLOCKED_RECT lr;
    u32 i, y, first, last, page;
    int n = p->hscale ? 2 : 1, cols, x;
    for (i = 0; i < FRAME_SLOTS; i++)
        if (s_frames[i].tex && s_frames[i].addr == p->addr && s_frames[i].vramBytes) slot = &s_frames[i];
    if (!slot) return 0;
    if (slot->fence) s_dev->BlockOnFence(slot->fence);
    else s_dev->BlockUntilIdle();
    s_fbWaitTicks += prof_ticks() - t0;
    if (FAILED(slot->tex->LockRect(0, &lr, NULL, D3DLOCK_READONLY))) return 0;
    {
        const u32 *base = (const u32 *)lr.pBits;
        UINT aligned = (UINT)lr.Pitch / 4 >= (UINT)slot->w ? (UINT)lr.Pitch / 4 : (UINT)((slot->w + 31) & ~31);
        f32 kx = 0.5f * (f32)slot->w, ky = (f32)slot->h / (f32)slot->taH;
        cols = p->outW * n;
        if (cols > (int)(sizeof(s_col) / sizeof(s_col[0]))) cols = (int)(sizeof(s_col) / sizeof(s_col[0]));
        for (x = 0; x < cols; x++)
        {
            f32 tx = (f32)x + 0.5f;
            int rx = (int)((tx * slot->xScale - slot->xOff + 1.0f) * kx);
            if (rx < 0) rx = 0;
            if (rx >= slot->w) rx = slot->w - 1;
            s_col[x] = rx;
        }
        for (y = y0; y < y1; y++)
        {
            f32 ty = ((f32)y + 0.5f) * (f32)slot->taH / (f32)p->lines;
            int ry = (int)(ty * ky);
            if (ry >= slot->h) ry = slot->h - 1;
            for (x = 0; x * n < cols; x++)
            {
                int k;
                u32 c = 0;
                for (k = 0; k < n; k++)
                {
                    u32 t = base[XGAddress2DTiledOffset((UINT)s_col[x * n + k], (UINT)ry, aligned, 4)];
                    c = k ? ((c >> 1) & 0x7F7F7F7Fu) + ((t >> 1) & 0x7F7F7F7Fu) : t;
                }
                pvr_fb_store(p->addr + y * p->stride, (u32)x, c, p->ctrl);
            }
        }
    }
    slot->tex->UnlockRect(0);
    {
        u32 clean = 0, stamp;
        for (i = 0; i < FRAME_SLOTS; i++)
            if (s_frames[i].tex && s_frames[i].vramBytes && !(s_frames[i].addr & FRAME_RTT) &&
                !vram_written_since(s_frames[i].vramOff, s_frames[i].vramBytes, s_frames[i].stamp))
                clean |= 1u << i;
        first = (((p->addr + y0 * p->stride) & 0x3FFFFCu) << 1) | ((p->addr + y0 * p->stride) & 0x800000u);
        last = ((((p->addr + y1 * p->stride) & 0x3FFFFCu) << 1) | ((p->addr + y1 * p->stride) & 0x800000u)) + 7;
        for (page = first & ~0xFFFu; page <= last && page < VRAM_SIZE; page += 0x1000) vram_mark(page);
        stamp = vram_cache_stamp();
        for (i = 0; i < FRAME_SLOTS; i++)
            if (clean & (1u << i)) s_frames[i].stamp = stamp;
    }
    s_fbBands++;
    if (!s_fbReadBacks++) LOG_INFO("[xenos] frame at %06X read back to VRAM (%dx%u, packing %u)", p->addr, p->outW, p->lines, p->ctrl & 7);
    return 1;
}

static void fb_readback_hook(u32 off32)
{
    int i, changed = 0;
    for (i = (int)s_fbPendN - 1; i >= 0; i--)
    {
        FbPending *p = &s_fbPend[i];
        u32 band, y0, y1, bit;
        u64 t0;
        if (off32 - p->lo >= p->hi - p->lo) continue;
        band = (off32 - p->lo) / p->stride / p->bandLines;
        bit = 1u << (band & 31);
        if (p->done[band >> 5] & bit) continue;
        t0 = prof_ticks();
        xb_pvr_sync();
        y0 = band * p->bandLines;
        y1 = y0 + p->bandLines;
        if (y1 > p->lines) y1 = p->lines;
        p->done[band >> 5] |= bit;
        p->left = fb_read_back(p, y0, y1, t0) ? p->left - 1 : 0;
        s_fbTicks += prof_ticks() - t0;
        if (!p->left)
        {
            *p = s_fbPend[--s_fbPendN];
            changed = 1;
        }
    }
    if (changed) fb_range_update();
}

static void fb_read_rest(u32 addr)
{
    int i;
    for (i = (int)s_fbPendN - 1; i >= 0; i--)
    {
        FbPending *p = &s_fbPend[i];
        u32 band;
        u64 t0;
        if (p->addr != addr) continue;
        t0 = prof_ticks();
        xb_pvr_sync();
        for (band = 0; band < p->bands && p->left;)
        {
            u32 end = band, y1;
            if (p->done[band >> 5] & (1u << (band & 31)))
            {
                band++;
                continue;
            }
            while (end < p->bands && !(p->done[end >> 5] & (1u << (end & 31))))
            {
                p->done[end >> 5] |= 1u << (end & 31);
                end++;
            }
            y1 = end * p->bandLines;
            if (y1 > p->lines) y1 = p->lines;
            if (!fb_read_back(p, band * p->bandLines, y1, t0)) break;
            p->left -= end - band;
            band = end;
        }
        s_fbTicks += prof_ticks() - t0;
        *p = s_fbPend[--s_fbPendN];
        fb_range_update();
        return;
    }
}

static void job_fill(RenderJob *j)
{
    u32 words, i;
    const u32 *data = pvr_ta_data(&words);
    memcpy(j->ta, data, words * 4);
    j->words = words;
    pvr_regs_copy(j->regs);
    ta_region_rect(j->regs, &j->region[0], &j->region[1], &j->region[2], &j->region[3]);
    j->passSorted = 0;
    for (i = 0; i < 32; i++)
        if (ta_region_pass_sorted(j->regs, i)) j->passSorted |= 1u << i;
    j->palGen = g_pvr_palette_gen;
}

static void render_submit(void)
{
    if (s_async && g_xb_pvr_queue2 && s_next.ta && !g_xb_fb_readback && !s_dumpPath[0] && !s_testMode)
    {
        int queued = 0;
        EnterCriticalSection(&s_queueLock);
        if (s_jobBusy && !s_nextPending)
        {
            job_fill(&s_next);
            s_nextPending = 1;
            queued = 1;
        }
        LeaveCriticalSection(&s_queueLock);
        if (queued) return;
    }
    if (s_async) wait_job();
    job_fill(&s_job);
    fb_note();
    if (s_dumpPath[0])
    {
        scene_dump(s_job.ta, s_job.words, s_job.regs);
        s_dumpPath[0] = 0;
    }
    if (!s_async)
    {
        render_frame();
        return;
    }
    if (s_owns)
    {
        s_dev->ReleaseThreadOwnership();
        s_owns = 0;
    }
    __lwsync();
    s_jobBusy = 1;
    ReleaseSemaphore(s_jobSem, 1, NULL);
}

static DWORD WINAPI render_thread(LPVOID)
{
    for (;;)
    {
        WaitForSingleObject(s_jobSem, INFINITE);
        s_dev->AcquireThreadOwnership();
        for (;;)
        {
            render_frame();
            EnterCriticalSection(&s_queueLock);
            if (s_nextPending)
            {
                RenderJob t = s_job;
                s_job = s_next;
                s_next = t;
                s_nextPending = 0;
                LeaveCriticalSection(&s_queueLock);
                continue;
            }
            s_dev->ReleaseThreadOwnership();
            __lwsync();
            s_jobBusy = 0;
            LeaveCriticalSection(&s_queueLock);
            break;
        }
        SetEvent(s_jobDone);
    }
}

int g_xb_pvr_late_wait;

static void render_wait(void)
{
    if (s_async && !g_xb_pvr_late_wait) wait_job();
}

int xb_pvr_busy(void)
{
    return s_async && s_jobBusy;
}

void xb_pvr_sync(void)
{
    if (!s_async) return;
    wait_job();
    if (!s_owns)
    {
        s_dev->AcquireThreadOwnership();
        s_owns = 1;
    }
}

static const FrameSlot *s_shown;

IDirect3DTexture9 *xb_pvr_display(void)
{
    u32 addr = pvr_reg(0x005F8050) & (VRAM_SIZE - 1), i;
    if (!s_dev || !(pvr_reg(0x005F8044) & 1)) return NULL;
    xb_pvr_sync();
    for (i = 0; i < FRAME_SLOTS; i++)
    {
        FrameSlot *f = &s_frames[i];
        if (!f->tex || f->addr != addr || !f->vramBytes) continue;
        if (vram_written_since(f->vramOff, f->vramBytes, f->stamp))
        {
            fb_read_rest(addr);
            return NULL;
        }
        f->lastUse = s_renders;
        s_shown = f;
        return f->tex;
    }
    return NULL;
}

int xb_pvr_display_view(IDirect3DTexture9 *tex, f32 *u0, f32 *u1)
{
    *u0 = 0.0f;
    *u1 = 1.0f;
    if (!tex || !s_shown || s_shown->tex != tex) return XB_VIEW_43;
    if (!s_shown->view43) return s_shown->wide ? XB_VIEW_WIDE : XB_VIEW_43;
    *u0 = s_shown->viewU0;
    *u1 = s_shown->viewU1;
    return XB_VIEW_43_PART;
}

int xb_pvr_display_size(IDirect3DTexture9 *tex, int *w, int *h, f32 *scale)
{
    if (!tex || !s_shown || s_shown->tex != tex) return 0;
    *w = s_shown->w;
    *h = s_shown->h;
    *scale = s_shown->scale;
    return 1;
}

void xb_pvr_reset(void)
{
    u32 i;
    if (!s_dev) return;
    xb_pvr_sync();
    texture_cache_clear();
    for (i = 0; i < FRAME_SLOTS; i++)
    {
        retire(s_frames[i].tex);
        memset(&s_frames[i], 0, sizeof(s_frames[i]));
    }
    s_fbPendN = 0;
    s_sideCrop = s_sideEmptyRun = s_sideFullRun = 0;
    fb_range_update();
    retire_fence();
}

int xb_pvr_init(IDirect3DDevice9 *dev)
{
    static const D3DVERTEXELEMENT9 decl[] = {
        { 0, 0, D3DDECLTYPE_FLOAT4, D3DDECLMETHOD_DEFAULT, D3DDECLUSAGE_POSITION, 0 },
        { 0, 16, D3DDECLTYPE_D3DCOLOR, D3DDECLMETHOD_DEFAULT, D3DDECLUSAGE_COLOR, 0 },
        { 0, 20, D3DDECLTYPE_D3DCOLOR, D3DDECLMETHOD_DEFAULT, D3DDECLUSAGE_COLOR, 1 },
        { 0, 24, D3DDECLTYPE_FLOAT2, D3DDECLMETHOD_DEFAULT, D3DDECLUSAGE_TEXCOORD, 0 },
        { 0, 32, D3DDECLTYPE_FLOAT1, D3DDECLMETHOD_DEFAULT, D3DDECLUSAGE_TEXCOORD, 1 },
        { 0, 36, D3DDECLTYPE_FLOAT3, D3DDECLMETHOD_DEFAULT, D3DDECLUSAGE_TEXCOORD, 2 },
        D3DDECL_END()
    };
    D3DSURFACE_PARAMETERS sp;
    LPD3DXBUFFER code;
    if (s_dev) return 0;
    s_decode = (u32 *)XPhysicalAlloc(1024 * 1024 * 4, MAXULONG_PTR, 0, PAGE_READWRITE);
    memset(&sp, 0, sizeof(sp));
    sp.Base = EDRAM_RT;
    sp.HierarchicalZBase = 0xFFFFFFFF;
    dev->CreateRenderTarget(RT_W, RT_H, D3DFMT_A8R8G8B8, D3DMULTISAMPLE_NONE, 0, FALSE, &s_rt, &sp);
    sp.Base = EDRAM_DEPTH;
    sp.HierarchicalZBase = 0;
    if (FAILED(dev->CreateDepthStencilSurface(RT_W, RT_H, D3DFMT_D24FS8, D3DMULTISAMPLE_NONE, 0, FALSE, &s_depth, &sp)))
        dev->CreateDepthStencilSurface(RT_W, RT_H, D3DFMT_D24S8, D3DMULTISAMPLE_NONE, 0, FALSE, &s_depth, &sp);
    sp.Base = EDRAM_WIDE_RT;
    sp.HierarchicalZBase = 0xFFFFFFFF;
    dev->CreateRenderTarget(RT_WIDE_W, RT_H, D3DFMT_A8R8G8B8, D3DMULTISAMPLE_NONE, 0, FALSE, &s_rtWide, &sp);
    sp.Base = EDRAM_WIDE_DEPTH;
    sp.HierarchicalZBase = 0;
    if (FAILED(dev->CreateDepthStencilSurface(RT_WIDE_W, RT_H, D3DFMT_D24FS8, D3DMULTISAMPLE_NONE, 0, FALSE, &s_depthWide, &sp)))
        dev->CreateDepthStencilSurface(RT_WIDE_W, RT_H, D3DFMT_D24S8, D3DMULTISAMPLE_NONE, 0, FALSE, &s_depthWide, &sp);
    if (!s_rtWide || !s_depthWide)
    {
        LOG_WARN("[xenos] no 1280x720 target: 16:9 frames drawn at most 1120 pixels wide");
        if (s_rtWide) s_rtWide->Release();
        if (s_depthWide) s_depthWide->Release();
        s_rtWide = s_depthWide = NULL;
    }
    dev->CreateQuery(D3DQUERYTYPE_OCCLUSION, &s_sideQuery);
    dev->GetBackBuffer(0, 0, D3DBACKBUFFER_TYPE_MONO, &s_back);
    dev->CreateVertexDeclaration(decl, &s_decl);
    code = compile(s_vsSource, "vs_3_0", NULL);
    if (code)
    {
        dev->CreateVertexShader((const DWORD *)code->GetBufferPointer(), &s_vs);
        code->Release();
    }
    {
        static const D3DVERTEXELEMENT9 declRaw[] = {
            { 0, 0, D3DDECLTYPE_FLOAT3, D3DDECLMETHOD_DEFAULT, D3DDECLUSAGE_POSITION, 0 },
            { 0, 12, D3DDECLTYPE_FLOAT2, D3DDECLMETHOD_DEFAULT, D3DDECLUSAGE_TEXCOORD, 0 },
            { 0, 20, D3DDECLTYPE_D3DCOLOR, D3DDECLMETHOD_DEFAULT, D3DDECLUSAGE_COLOR, 0 },
            { 0, 24, D3DDECLTYPE_D3DCOLOR, D3DDECLMETHOD_DEFAULT, D3DDECLUSAGE_COLOR, 1 },
            D3DDECL_END()
        };
        dev->CreateVertexDeclaration(declRaw, &s_declRaw);
        code = compile(s_vsRawSource, "vs_3_0", NULL);
        if (code)
        {
            dev->CreateVertexShader((const DWORD *)code->GetBufferPointer(), &s_vsRaw);
            code->Release();
        }
        if (!s_declRaw || !s_vsRaw) g_xb_raw_vertices = 0;
    }
    s_dev = dev;
    if (!s_rt || !s_depth || !s_back || !s_decl || !s_vs || !s_decode || !pixel_shader(1))
    {
        LOG_ERROR("[xenos] initialisation failed (rt %p depth %p decl %p vs %p)", (void *)s_rt, (void *)s_depth, (void *)s_decl,
                  (void *)s_vs);
        s_dev = NULL;
        return -1;
    }
    ta_scene_init(&s_scene);
    s_job.ta = (u32 *)malloc(4u << 20);
    if (!s_next.ta) s_next.ta = (u32 *)malloc(4u << 20);
    InitializeCriticalSection(&s_queueLock);
    s_jobSem = CreateSemaphore(NULL, 0, 16, NULL);
    s_jobDone = CreateEvent(NULL, FALSE, FALSE, NULL);
    if (s_job.ta && s_jobSem && s_jobDone)
    {
        HANDLE t = CreateThread(NULL, 256 * 1024, render_thread, NULL, CREATE_SUSPENDED, NULL);
        if (t)
        {
            XSetThreadProcessor(t, 4);
            ResumeThread(t);
            CloseHandle(t);
            s_async = 1;
        }
    }
    if (!s_job.ta) return -1;
    g_pvr_render = render_submit;
    g_pvr_render_wait = render_wait;
    g_pvr_fb_readback = fb_readback_hook;
    LOG_INFO("[xenos] renderer ready (target %dx%d), %s", RT_W, RT_H, s_async ? "on hardware thread 4" : "on the emulation thread");
    return 0;
}
