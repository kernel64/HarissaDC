// HarissaDC - Dreamcast emulator for the Xbox 360
// Copyright (C) 2026 Mohamed Aymen
// SPDX-License-Identifier: GPL-2.0-only
#include "ta_scene.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "../core/log.h"
#include "../hw/pvr.h"
#include "../mem/mem.h"

#define PARA_END_OF_LIST 0
#define PARA_USER_CLIP 1
#define PARA_OBJ_LIST_SET 2
#define PARA_POLYGON 4
#define PARA_SPRITE 5
#define PARA_VERTEX 7

static u32 vram32_read32(u32 off32)
{
    return buf_r32(g_vram, vram_offset64(off32 & (VRAM_SIZE - 4)));
}

static u32 reg_of(const u32 *regs, u32 addr);

void ta_region_rect(const u32 *regs, int *x0, int *y0, int *x1, int *y1)
{
    u32 base = reg_of(regs, 0x005F802C) & (VRAM_SIZE - 4), glob = reg_of(regs, 0x005F813C);
    int type1 = !((reg_of(regs, 0x005F807C) >> 21) & 1), i, n;
    u32 size = type1 ? 20u : 24u, addr = base, t;
    int gw = (int)((glob & 0x3F) + 1) * 32, gh = (int)(((glob >> 16) & 0xF) + 1) * 32;
    int empty = 1;
    for (i = type1 ? 4 : 5; i > 0; i--)
        if (!(vram32_read32(base + (u32)i * 4) & 0x80000000u))
        {
            empty = 0;
            break;
        }
    if (empty) addr += size;
    if (vram32_read32(addr) & 0x20000000u) size = 24;
    *x0 = gw;
    *y0 = gh;
    *x1 = 0;
    *y1 = 0;
    for (n = 0; n < 3000; n++)
    {
        int tx, ty;
        t = vram32_read32(addr);
        tx = (int)((t >> 2) & 0x3F) * 32;
        ty = (int)((t >> 8) & 0x3F) * 32;
        if (tx < *x0) *x0 = tx;
        if (ty < *y0) *y0 = ty;
        if (tx + 32 > *x1) *x1 = tx + 32;
        if (ty + 32 > *y1) *y1 = ty + 32;
        if (t & 0x80000000u) break;
        addr += size;
    }
    if (*x1 > gw) *x1 = gw;
    if (*y1 > gh) *y1 = gh;
    if (*x0 >= *x1 || *y0 >= *y1)
    {
        *x0 = *y0 = 0;
        *x1 = gw;
        *y1 = gh;
    }
}

u32 ta_region_pass_word(const u32 *regs, u32 pass)
{
    u32 base = reg_of(regs, 0x005F802C) & (VRAM_SIZE - 4);
    int type1 = !((reg_of(regs, 0x005F807C) >> 21) & 1), i, empty = 1;
    u32 size = type1 ? 20u : 24u, addr = base;
    for (i = type1 ? 4 : 5; i > 0; i--)
        if (!(vram32_read32(base + (u32)i * 4) & 0x80000000u))
        {
            empty = 0;
            break;
        }
    if (empty) addr += size;
    if (vram32_read32(addr) & 0x20000000u) size = 24;
    return vram32_read32(addr + pass * size);
}

int ta_region_pass_sorted(const u32 *regs, u32 pass)
{
    if ((reg_of(regs, 0x005F807C) >> 21) & 1) return !((ta_region_pass_word(regs, pass) >> 29) & 1);
    return !(reg_of(regs, 0x005F8098) & 1);
}

u32 ta_scene_passes(const TaScene *s)
{
    return s->passes ? s->passes : 1;
}

static f32 fl(u32 bits)
{
    f32 f;
    memcpy(&f, &bits, 4);
    return f;
}

static u32 to_byte(f32 v)
{
    if (!(v > 0.0f)) return 0;
    if (v >= 1.0f) return 255;
    return (u32)(v * 255.0f + 0.5f);
}

static u32 argb_from_floats(f32 a, f32 r, f32 g, f32 b)
{
    return (to_byte(a) << 24) | (to_byte(r) << 16) | (to_byte(g) << 8) | to_byte(b);
}

static EMU_INLINE u32 intensity_fix16(u32 bits)
{
    u32 e = (bits >> 23) & 0xFF, sh = 134u - e;
    u32 frac = ((bits & 0x7FFFFFu) | 0x800000u) >> (sh & 31);
    u32 inRange = 0u - (u32)(sh < 32u);
    u32 notBig = 0u - (u32)(sh - 8u < 127u);
    u32 pos = ((bits >> 31) | (((bits - 1u) & ~bits) >> 31)) - 1u;
    return ((frac & inRange & notBig) | (65536u & ~notBig)) & pos;
}

static EMU_INLINE u32 scale_color(u32 face, u32 intensityBits)
{
    u32 k = intensity_fix16(intensityBits);
    u32 r = (((face >> 16) & 255) * k + 32768) >> 16, g = (((face >> 8) & 255) * k + 32768) >> 16,
        b = ((face & 255) * k + 32768) >> 16;
    return (face & 0xFF000000u) | (r << 16) | (g << 8) | b;
}

u32 ta_scene_widen_full_screen(TaScene *s, f32 w, f32 h, f32 left, f32 right)
{
    u32 i, k, n = 0;
    for (i = 0; i < s->stripCount; i++)
    {
        const TaStrip *st = &s->strips[i];
        TaVertex *v = s->verts + st->first;
        f32 x0, x1, y0, y1;
        if (st->count < 3 || st->count > 6) continue;
        x0 = x1 = v[0].x;
        y0 = y1 = v[0].y;
        for (k = 1; k < st->count; k++)
        {
            if (v[k].z != v[0].z) break;
            if (v[k].x < x0) x0 = v[k].x;
            if (v[k].x > x1) x1 = v[k].x;
            if (v[k].y < y0) y0 = v[k].y;
            if (v[k].y > y1) y1 = v[k].y;
        }
        if (k < st->count || x0 > 0.5f || x1 < w - 0.5f || y0 > 0.5f || y1 < h - 0.5f) continue;
        for (k = 0; k < st->count; k++)
        {
            if (v[k].x <= 0.5f) v[k].x = left;
            else if (v[k].x >= w - 0.5f) v[k].x = right;
        }
        n++;
    }
    return n;
}

void ta_scene_orientation(const TaScene *s, f32 xScale, f32 *across, f32 *down, f32 *up)
{
    u32 k, i;
    f32 a = 0.0f, d = 0.0f, u = 0.0f;
    for (k = 0; k < s->stripCount; k++)
    {
        const TaStrip *st = &s->strips[k];
        if (!(st->pcw & 8) || st->count < 3) continue;
        for (i = st->first; i + 2 < st->first + st->count; i++)
        {
            const TaVertex *p = &s->verts[i], *q = &s->verts[i + 1], *r = &s->verts[i + 2];
            f32 x1 = (q->x - p->x) * xScale, y1 = q->y - p->y, x2 = (r->x - p->x) * xScale, y2 = r->y - p->y;
            f32 det = x1 * y2 - x2 * y1, area, du1, du2, dudx, dudy;
            if (p->z != q->z || p->z != r->z) continue;
            area = det < 0.0f ? -det : det;
            if (area < 4.0f) continue;
            du1 = q->u - p->u;
            du2 = r->u - p->u;
            dudx = (du1 * y2 - du2 * y1) / det;
            dudy = (du2 * x1 - du1 * x2) / det;
            if (dudx < 0.0f) dudx = -dudx;
            if (dudx > 2.0f * (dudy < 0.0f ? -dudy : dudy)) a += 1.0f;
            else if (dudy > 2.0f * dudx) d += 1.0f;
            else if (-dudy > 2.0f * dudx) u += 1.0f;
        }
    }
    *across = a;
    *down = d;
    *up = u;
}

int ta_strip_can_cover(const TaScene *sc, const TaStrip *s)
{
    u32 src = s->tsp >> 29, dst = (s->tsp >> 26) & 7, k;
    if ((s->isp >> 26) & 1) return 0;
    if (!((src == 4 && dst == 5) || (src == 1 && dst == 0))) return 0;
    if ((s->tsp >> 20) & 1)
        for (k = 0; k < s->count; k++)
            if ((sc->verts[s->first + k].base >> 24) != 255) return 0;
    return 1;
}

void ta_scene_init(TaScene *s)
{
    memset(s, 0, sizeof(*s));
}

void ta_scene_free(TaScene *s)
{
    free(s->verts);
    free(s->strips);
    free(s->modTris);
    free(s->modVols);
    memset(s, 0, sizeof(*s));
}

static EMU_NOINLINE int grow_vertices(TaScene *s)
{
    u32 cap = s->vertCap ? s->vertCap * 2 : 4096;
    TaVertex *v = (TaVertex *)realloc(s->verts, cap * sizeof(TaVertex));
    if (!v) return 0;
    s->verts = v;
    s->vertCap = cap;
    return 1;
}

static EMU_INLINE void note_z(TaScene *s, f32 z)
{
    if (z < 1e6f)
    {
        if (z > s->zMax) s->zMax = z;
    }
    else if (z < 1e37f && z > s->zHuge)
        s->zHuge = z;
}

static EMU_INLINE TaVertex *add_vertex(TaScene *s)
{
    if (s->vertCount == s->vertCap && !grow_vertices(s)) return NULL;
    return &s->verts[s->vertCount++];
}

static EMU_INLINE u32 strip_key(const TaVertex *v)
{
    u32 h = *(const u32 *)&v->x * 0x9E3779B1u;
    h = (h ^ (h >> 15) ^ *(const u32 *)&v->y) * 0x85EBCA77u;
    h = (h ^ (h >> 13) ^ *(const u32 *)&v->z) * 0xC2B2AE3Du;
    return (h ^ (h >> 16)) | 1u;
}

static TaStrip *add_strip(TaScene *s)
{
    if (s->stripCount == s->stripCap)
    {
        u32 cap = s->stripCap ? s->stripCap * 2 : 1024;
        TaStrip *t = (TaStrip *)realloc(s->strips, cap * sizeof(TaStrip));
        if (!t) return NULL;
        s->strips = t;
        s->stripCap = cap;
    }
    s->strips[s->stripCount].clip = 0;
    s->strips[s->stripCount].uvIn = TA_UV_UNKNOWN;
    s->strips[s->stripCount].key = 0;
    return &s->strips[s->stripCount++];
}

static TaModTri *add_mod_tri(TaScene *s)
{
    if (s->modTriCount == s->modTriCap)
    {
        u32 cap = s->modTriCap ? s->modTriCap * 2 : 1024;
        TaModTri *t = (TaModTri *)realloc(s->modTris, cap * sizeof(TaModTri));
        if (!t) return NULL;
        s->modTris = t;
        s->modTriCap = cap;
    }
    return &s->modTris[s->modTriCount++];
}

static TaModVol *add_mod_vol(TaScene *s, u32 isp, u32 list, u32 last, u32 pass)
{
    TaModVol *m;
    if (s->modVolCount == s->modVolCap)
    {
        u32 cap = s->modVolCap ? s->modVolCap * 2 : 256;
        TaModVol *t = (TaModVol *)realloc(s->modVols, cap * sizeof(TaModVol));
        if (!t) return NULL;
        s->modVols = t;
        s->modVolCap = cap;
    }
    m = &s->modVols[s->modVolCount++];
    m->isp = isp;
    m->list = list;
    m->last = last;
    m->pass = pass;
    if (pass + 1 > s->passes) s->passes = pass + 1;
    m->first = s->modTriCount;
    m->count = 0;
    return m;
}

struct Header
{
    u32 pcw, isp, tsp, tcw;
    u32 faceColor, faceOffset;
    int sprite;
    u32 spriteBase, spriteOffset;
    u32 list;
    u32 clipRect;
    u32 clip;
    u32 pass;
};

static u32 param_words(u32 pcw, u32 list, u32 vertexWords)
{
    u32 type = pcw >> 29;
    if (type == PARA_VERTEX) return vertexWords;
    if (type == PARA_POLYGON)
    {
        if (list == TA_LIST_OPAQUE_MOD || list == TA_LIST_TRANS_MOD) return 8;
        return (((pcw >> 4) & 3) == 2 && ((((pcw >> 2) & (pcw >> 3)) & 1) || ((pcw >> 6) & 1))) ? 16 : 8;
    }
    return 8;
}

static u32 vertex_words(u32 pcw, u32 list, int sprite)
{
    u32 tex = (pcw >> 3) & 1, col = (pcw >> 4) & 3;
    if (sprite || list == TA_LIST_OPAQUE_MOD || list == TA_LIST_TRANS_MOD) return 16;
    if ((pcw >> 6) & 1) return tex ? 16 : 8;
    return (tex && col == 1) ? 16 : 8;
}

static void put_bits(f32 *dst, u32 bits)
{
    memcpy(dst, &bits, 4);
}

#define UV_HI 0x3F8020C5u
#define UV_LO 0xBA83126Fu
static EMU_INLINE u32 uv_in_range(u32 u, u32 w)
{
    return (u32)(u <= UV_HI || (u >= 0x80000000u && u <= UV_LO) || (u & 0x7FFFFFFFu) > 0x7F800000u) |
           ((u32)(w <= UV_HI || (w >= 0x80000000u && w <= UV_LO) || (w & 0x7FFFFFFFu) > 0x7F800000u) << 1);
}

static u32 decode_vertex(TaVertex *v, const u32 *p, const Header *h)
{
    u32 pcw = h->pcw, tex = (pcw >> 3) & 1, col = (pcw >> 4) & 3, uv16 = pcw & 1, two = (pcw >> 6) & 1;
    memcpy(&v->x, &p[1], 12);
    v->offset = 0;
    if (!tex)
    {
        put_bits(&v->u, 0);
        put_bits(&v->v, 0);
        switch (col)
        {
        case 0: v->base = p[6]; break;
        case 1: v->base = argb_from_floats(fl(p[4]), fl(p[5]), fl(p[6]), fl(p[7])); break;
        default: v->base = scale_color(h->faceColor, p[two ? 4 : 6]); break;
        }
        if (two && col == 0) v->base = p[4];
        return 3;
    }
    u32 ub = uv16 ? p[4] & 0xFFFF0000u : p[4], vb = uv16 ? p[4] << 16 : p[5], in = uv_in_range(ub, vb);
    put_bits(&v->u, ub);
    put_bits(&v->v, vb);
    if (two)
    {
        if (col == 0) { v->base = p[6]; v->offset = p[7]; }
        else { v->base = scale_color(h->faceColor, p[6]); v->offset = scale_color(h->faceOffset, p[7]); }
        return in;
    }
    switch (col)
    {
    case 0:
        v->base = p[6];
        v->offset = p[7];
        break;
    case 1:
        v->base = argb_from_floats(fl(p[8]), fl(p[9]), fl(p[10]), fl(p[11]));
        v->offset = argb_from_floats(fl(p[12]), fl(p[13]), fl(p[14]), fl(p[15]));
        break;
    default:
        v->base = scale_color(h->faceColor, p[6]);
        v->offset = scale_color(h->faceOffset, p[7]);
        break;
    }
    return in;
}

template <u32 TEX, u32 COL, u32 UV16, u32 TWO>
static EMU_INLINE u32 decode_vertex_k(TaVertex *v, const u32 *p, const Header *h)
{
    memcpy(&v->x, &p[1], 12);
    v->offset = 0;
    if (!TEX)
    {
        put_bits(&v->u, 0);
        put_bits(&v->v, 0);
        if (TWO && COL == 0) v->base = p[4];
        else if (COL == 0) v->base = p[6];
        else if (COL == 1) v->base = argb_from_floats(fl(p[4]), fl(p[5]), fl(p[6]), fl(p[7]));
        else v->base = scale_color(h->faceColor, p[TWO ? 4 : 6]);
        return 3;
    }
    u32 ub = UV16 ? p[4] & 0xFFFF0000u : p[4], vb = UV16 ? p[4] << 16 : p[5], in = uv_in_range(ub, vb);
    put_bits(&v->u, ub);
    put_bits(&v->v, vb);
    if (TWO || COL == 0 || COL == 1)
    {
        if (COL == 0)
        {
            v->base = p[6];
            v->offset = p[7];
        }
        else if (COL == 1 && !TWO)
        {
            v->base = argb_from_floats(fl(p[8]), fl(p[9]), fl(p[10]), fl(p[11]));
            v->offset = argb_from_floats(fl(p[12]), fl(p[13]), fl(p[14]), fl(p[15]));
        }
        else
        {
            v->base = scale_color(h->faceColor, p[6]);
            v->offset = scale_color(h->faceOffset, p[7]);
        }
        return in;
    }
    v->base = scale_color(h->faceColor, p[6]);
    v->offset = scale_color(h->faceOffset, p[7]);
    return in;
}

struct DecodeRun
{
    u32 next, uvIn, count;
    int ended, full;
};

template <u32 TEX, u32 COL, u32 UV16, u32 TWO>
static void decode_run(TaScene *s, const u32 *data, u32 words, const Header *h, DecodeRun *o)
{
    u32 next = o->next, uvIn = o->uvIn, count = o->count, n = s->vertCount, cap = s->vertCap;
    TaVertex *verts = s->verts;
    f32 zMax = s->zMax, zHuge = s->zHuge;
    o->ended = o->full = 0;
    while (next + 8 <= words)
    {
        const u32 *q = data + next;
        u32 qpcw = q[0];
        f32 z;
        if ((qpcw >> 29) != PARA_VERTEX) break;
        EMU_PREFETCH(q + 128);
        if (n == cap)
        {
            s->vertCount = n;
            if (!grow_vertices(s))
            {
                o->full = 1;
                break;
            }
            cap = s->vertCap;
            verts = s->verts;
        }
        uvIn &= decode_vertex_k<TEX, COL, UV16, TWO>(&verts[n++], q, h);
        z = ((const f32 *)q)[3];
        if (z < 1e6f)
        {
            if (z > zMax) zMax = z;
        }
        else if (z < 1e37f && z > zHuge)
            zHuge = z;
        count++;
        next += 8;
        if ((qpcw >> 28) & 1)
        {
            o->ended = 1;
            break;
        }
    }
    s->vertCount = n;
    s->zMax = zMax;
    s->zHuge = zHuge;
    o->next = next;
    o->uvIn = uvIn;
    o->count = count;
}

static void decode_run_of(u32 pcw, TaScene *s, const u32 *data, u32 words, const Header *h, DecodeRun *o)
{
    u32 tex = (pcw >> 3) & 1, col = (pcw >> 4) & 3, uv16 = tex ? pcw & 1 : 0, two = (pcw >> 6) & 1;
    if (col == 3) col = 2;
    switch ((tex << 4) | (col << 2) | (uv16 << 1) | two)
    {
#define DECODE_RUN(t, c, u, w) \
    case (t << 4) | (c << 2) | (u << 1) | w: decode_run<t, c, u, w>(s, data, words, h, o); break;
    DECODE_RUN(0, 0, 0, 0) DECODE_RUN(0, 0, 0, 1) DECODE_RUN(0, 1, 0, 0) DECODE_RUN(0, 1, 0, 1)
    DECODE_RUN(0, 2, 0, 0) DECODE_RUN(0, 2, 0, 1)
    DECODE_RUN(1, 0, 0, 0) DECODE_RUN(1, 0, 0, 1) DECODE_RUN(1, 0, 1, 0) DECODE_RUN(1, 0, 1, 1)
    DECODE_RUN(1, 1, 0, 0) DECODE_RUN(1, 1, 0, 1) DECODE_RUN(1, 1, 1, 0) DECODE_RUN(1, 1, 1, 1)
    DECODE_RUN(1, 2, 0, 0) DECODE_RUN(1, 2, 0, 1) DECODE_RUN(1, 2, 1, 0) DECODE_RUN(1, 2, 1, 1)
#undef DECODE_RUN
    }
}

static void decode_sprite(TaScene *s, const u32 *p, const Header *h)
{
    TaStrip *st = add_strip(s);
    const f32 *pf = (const f32 *)p;
    f32 ax = pf[1], ay = pf[2], az = pf[3], bx = pf[4], by = pf[5], bz = pf[6];
    f32 cx = pf[7], cy = pf[8], cz = pf[9], dx = pf[10], dy = pf[11];
    f32 au = fl(p[13] & 0xFFFF0000u), av = fl(p[13] << 16), bu = fl(p[14] & 0xFFFF0000u), bv = fl(p[14] << 16);
    f32 cu = fl(p[15] & 0xFFFF0000u), cv = fl(p[15] << 16);
    u32 base = h->spriteBase, offset = h->spriteOffset;
    TaVertex *v;
    if (!st) return;
    st->isp = h->isp;
    st->tsp = h->tsp;
    st->tcw = h->tcw;
    st->pcw = h->pcw;
    st->list = h->list;
    st->clip = h->clip;
    st->pass = h->pass;
    if (h->pass + 1 > s->passes) s->passes = h->pass + 1;
    st->first = s->vertCount;
    st->count = 4;
    while (s->vertCount + 4 > s->vertCap)
        if (!grow_vertices(s)) return;
    v = &s->verts[s->vertCount];
    s->vertCount += 4;
#define SPRITE_VERTEX(X, Y, Z, U, V) \
    v->x = X; v->y = Y; v->z = Z; v->u = U; v->v = V; v->base = base; v->offset = offset; v++;
    f32 dz = az + cz - bz, du = au + cu - bu, dv = av + cv - bv;
    {
        double abx = (double)bx - ax, aby = (double)by - ay, acx = (double)cx - ax, acy = (double)cy - ay;
        double apx = (double)dx - ax, apy = (double)dy - ay, det = abx * acy - aby * acx;
        if (det != 0.0)
        {
            double kb = (apx * acy - apy * acx) / det, kc = (abx * apy - aby * apx) / det;
            dz = (f32)(az + kb * ((double)bz - az) + kc * ((double)cz - az));
            du = (f32)(au + kb * ((double)bu - au) + kc * ((double)cu - au));
            dv = (f32)(av + kb * ((double)bv - av) + kc * ((double)cv - av));
        }
    }
    SPRITE_VERTEX(ax, ay, az, au, av);
    SPRITE_VERTEX(bx, by, bz, bu, bv);
    SPRITE_VERTEX(dx, dy, dz, du, dv);
    SPRITE_VERTEX(cx, cy, cz, cu, cv);
#undef SPRITE_VERTEX
    note_z(s, az);
    note_z(s, bz);
    note_z(s, dz);
    note_z(s, cz);
}

static u32 reg_of(const u32 *regs, u32 addr)
{
    return regs ? regs[(addr - 0x005F8000u) >> 2] : pvr_reg(addr);
}

static u32 background_fog(const u32 *regs, u32 tsp, u32 color, f32 invW)
{
    u32 mode = (tsp >> 22) & 3, den = reg_of(regs, 0x005F80B8), col = reg_of(regs, 0x005F80B0) & 0xFFFFFFu;
    u32 entry, idx, k, r, g, b;
    f32 z, m, f;
    int e;
    if (mode != 0 && mode != 3) return color;
    z = (f32)((den >> 8) & 0xFF) / 128.0f * (f32)ldexp(1.0, (int)(s8)(den & 0xFF)) * invW;
    if (!(z >= 1.0f)) z = 1.0f;
    if (z > 255.9999f) z = 255.9999f;
    m = frexpf(z, &e) * 32.0f - 16.0f;
    idx = (u32)m + (u32)(e - 1) * 16;
    if (idx > 127) idx = 127;
    f = m - floorf(m);
    entry = reg_of(regs, 0x005F8200 + idx * 4);
    k = (u32)(((entry >> 8) & 0xFF) * (1.0f - f) + (entry & 0xFF) * f + 0.5f);
    if (mode == 3) return (k << 24) | col;
    r = (((color >> 16) & 255) * (255 - k) + ((col >> 16) & 255) * k + 127) / 255;
    g = (((color >> 8) & 255) * (255 - k) + ((col >> 8) & 255) * k + 127) / 255;
    b = ((color & 255) * (255 - k) + (col & 255) * k + 127) / 255;
    return (color & 0xFF000000u) | (r << 16) | (g << 8) | b;
}

struct BgPlane
{
    f32 x0, y0, dx1, dy1, dx2, dy2, inv;
};

static f32 bg_at(const BgPlane *pl, f32 f0, f32 f1, f32 f2, f32 x, f32 y)
{
    f32 a, b;
    if (pl->inv == 0.0f) return f0;
    a = ((f1 - f0) * pl->dy2 - (f2 - f0) * pl->dy1) * pl->inv;
    b = (pl->dx1 * (f2 - f0) - pl->dx2 * (f1 - f0)) * pl->inv;
    return f0 + a * (x - pl->x0) + b * (y - pl->y0);
}

static u32 bg_color_at(const BgPlane *pl, const u32 *c, f32 x, f32 y)
{
    u32 out = 0, sh;
    for (sh = 0; sh < 32; sh += 8)
    {
        f32 f = bg_at(pl, (f32)((c[0] >> sh) & 255), (f32)((c[1] >> sh) & 255), (f32)((c[2] >> sh) & 255), x, y);
        int k = (int)(f + 0.5f);
        out |= (u32)(k < 0 ? 0 : k > 255 ? 255 : k) << sh;
    }
    return out;
}

static void add_textured_background(TaScene *s, const u32 *regs, u32 addr, u32 tagReg, u32 isp)
{
    u32 skip = (tagReg >> 24) & 7, words = 3 + skip, uv16 = (isp >> 22) & 1, offset = (isp >> 24) & 1;
    u32 vaddr, k, base[3], offs[3];
    f32 x[3], y[3], u[3], v[3];
    static const f32 cx[4] = { 0.0f, 1280.0f, 0.0f, 1280.0f }, cy[4] = { 0.0f, 0.0f, 1024.0f, 1024.0f };
    BgPlane pl;
    TaStrip *st;
    f32 det;
    if (((tagReg >> 27) & 1) && ((reg_of(regs, 0x005F8074) >> 8) & 1)) words += skip;
    vaddr = addr + 12 + (tagReg & 7) * words * 4;
    for (k = 0; k < 3; k++, vaddr += words * 4)
    {
        u32 w = 3;
        x[k] = fl(vram32_read32(vaddr));
        y[k] = fl(vram32_read32(vaddr + 4));
        if (uv16)
        {
            u32 uv = vram32_read32(vaddr + 12);
            u[k] = fl(uv & 0xFFFF0000u);
            v[k] = fl(uv << 16);
            w = 4;
        }
        else
        {
            u[k] = fl(vram32_read32(vaddr + 12));
            v[k] = fl(vram32_read32(vaddr + 16));
            w = 5;
        }
        base[k] = vram32_read32(vaddr + w * 4);
        offs[k] = offset ? vram32_read32(vaddr + w * 4 + 4) : 0;
    }
    pl.x0 = x[0];
    pl.y0 = y[0];
    pl.dx1 = x[1] - x[0];
    pl.dy1 = y[1] - y[0];
    pl.dx2 = x[2] - x[0];
    pl.dy2 = y[2] - y[0];
    det = pl.dx1 * pl.dy2 - pl.dx2 * pl.dy1;
    pl.inv = det > 1e-6f || det < -1e-6f ? 1.0f / det : 0.0f;
    while (s->vertCount + 4 > s->vertCap)
        if (!grow_vertices(s)) return;
    st = add_strip(s);
    if (!st) return;
    st->isp = (isp & 0x07FFFFFFu) | (7u << 29);
    st->tsp = vram32_read32(addr + 4);
    st->tcw = vram32_read32(addr + 8);
    st->pcw = (4u << 29) | (1u << 3) | (offset << 2) | (((isp >> 23) & 1) << 1) | uv16;
    st->list = TA_LIST_OPAQUE;
    st->pass = 0;
    st->first = s->vertCount;
    st->count = 4;
    for (k = 0; k < 4; k++)
    {
        TaVertex *vt = &s->verts[s->vertCount++];
        vt->x = cx[k];
        vt->y = cy[k];
        vt->z = s->bgDepth;
        vt->u = bg_at(&pl, u[0], u[1], u[2], cx[k], cy[k]);
        vt->v = bg_at(&pl, v[0], v[1], v[2], cx[k], cy[k]);
        vt->base = bg_color_at(&pl, base, cx[k], cy[k]);
        vt->offset = offset ? bg_color_at(&pl, offs, cx[k], cy[k]) : 0;
    }
    note_z(s, s->bgDepth);
}

static void decode_background(TaScene *s, const u32 *regs)
{
    u32 tagReg = reg_of(regs, 0x005F808C), base = reg_of(regs, 0x005F8020) & 0x00F00000u;
    u32 addr = base + ((tagReg >> 3) & 0x1FFFFF) * 4, isp = vram32_read32(addr);
    u32 skip = (tagReg >> 24) & 7, vertexStart = addr + 12, colorWord = 3 + ((isp >> 25) & 1 ? 2 : 0);
    (void)skip;
    s->bgColor = vram32_read32(vertexStart + colorWord * 4);
    s->bgColorFog = background_fog(regs, vram32_read32(addr + 4), s->bgColor, fl(reg_of(regs, 0x005F8088)));
    s->bgDepth = fl(reg_of(regs, 0x005F8088)) - 1e-6f;
    if (!(s->bgDepth >= 1e-11f)) s->bgDepth = 1e-11f;
    if ((isp >> 25) & 1) add_textured_background(s, regs, addr, tagReg, isp);
}

int g_ta_trans_always_last;

void ta_scene_decode(TaScene *s, const u32 *data, u32 words, const u32 *regs)
{
    Header h;
    u32 pos = 0, list = 0xFF, vertexWords = 8, ended = 0, pass = 0;
    TaStrip *strip = NULL;
    TaModVol *vol = NULL;
    memset(&h, 0, sizeof(h));
    h.faceColor = h.faceOffset = 0xFFFFFFFFu;
    s->vertCount = 0;
    s->stripCount = 0;
    s->zMax = 0.0f;
    s->zHuge = 0.0f;
    s->modTriCount = 0;
    s->modVolCount = 0;
    s->passes = 1;
    decode_background(s, regs);
    while (pos + 8 <= words)
    {
        const u32 *p = data + pos;
        EMU_PREFETCH(p + 128);
        u32 pcw = p[0], type = pcw >> 29, size = param_words(pcw, list, vertexWords);
        if (pos + size > words) break;
        switch (type)
        {
        case PARA_END_OF_LIST:
            if (list != 0xFF) ended |= 1u << list;
            list = 0xFF;
            strip = NULL;
            vol = NULL;
            break;
        case PARA_POLYGON:
        case PARA_SPRITE:
            if (list == 0xFF)
            {
                list = (pcw >> 24) & 7;
                if (ended & (1u << list))
                {
                    pass++;
                    ended = 0;
                }
            }
            h.pcw = pcw;
            h.clip = ((pcw >> 16) & 3) >= 2 ? (((pcw >> 16) & 3) << 24) | h.clipRect : 0;
            h.isp = p[1];
            h.tsp = p[2];
            h.tcw = p[3];
            h.list = list;
            h.pass = pass;
            h.sprite = type == PARA_SPRITE;
            if (h.sprite)
            {
                h.spriteBase = p[4];
                h.spriteOffset = p[5];
            }
            else if (((pcw >> 4) & 3) == 2)
            {
                if (size == 16 && !((pcw >> 6) & 1))
                {
                    h.faceColor = argb_from_floats(fl(p[8]), fl(p[9]), fl(p[10]), fl(p[11]));
                    h.faceOffset = argb_from_floats(fl(p[12]), fl(p[13]), fl(p[14]), fl(p[15]));
                }
                else
                    h.faceColor = argb_from_floats(fl(p[4]), fl(p[5]), fl(p[6]), fl(p[7]));
            }
            vertexWords = vertex_words(pcw, list, h.sprite);
            strip = NULL;
            vol = list == TA_LIST_OPAQUE_MOD || list == TA_LIST_TRANS_MOD ? add_mod_vol(s, h.isp, list, (h.pcw >> 6) & 1, h.pass) : NULL;
            break;
        case PARA_VERTEX:
            if (list == TA_LIST_OPAQUE_MOD || list == TA_LIST_TRANS_MOD)
            {
                TaModTri *t;
                u32 k;
                if (!vol) vol = add_mod_vol(s, h.isp, list, (h.pcw >> 6) & 1, h.pass);
                t = vol ? add_mod_tri(s) : NULL;
                if (!t) return;
                for (k = 0; k < 3; k++)
                {
                    t->x[k] = fl(p[1 + k * 3]);
                    t->y[k] = fl(p[2 + k * 3]);
                    t->z[k] = fl(p[3 + k * 3]);
                }
                vol->count++;
                break;
            }
            if (h.sprite)
            {
                decode_sprite(s, p, &h);
                break;
            }
            if (!strip)
            {
                strip = add_strip(s);
                if (!strip) return;
                strip->isp = h.isp;
                strip->tsp = h.tsp;
                strip->tcw = h.tcw;
                strip->pcw = h.pcw;
                strip->list = h.list;
                strip->clip = h.clip;
                strip->pass = h.pass;
                if (h.pass + 1 > s->passes) s->passes = h.pass + 1;
                strip->first = s->vertCount;
                strip->count = 0;
                strip->uvIn = 3;
            }
            {
                TaVertex *v = add_vertex(s);
                if (!v) return;
                u32 in = decode_vertex(v, p, &h);
                note_z(s, v->z);
                if (!strip->count) strip->key = strip_key(v);
                strip->count++;
                strip->uvIn &= in;
            }
            if ((pcw >> 28) & 1)
            {
                strip = NULL;
                break;
            }
            if (size == 8)
            {
                DecodeRun run;
                run.next = pos + 8;
                run.uvIn = strip->uvIn;
                run.count = strip->count;
                decode_run_of(h.pcw, s, data, words, &h, &run);
                strip->uvIn = run.uvIn;
                strip->count = run.count;
                if (run.full) return;
                if (run.ended) strip = NULL;
                pos = run.next;
                continue;
            }
            break;
        case PARA_USER_CLIP:
            h.clipRect = (p[4] & 63) | ((p[5] & 63) << 6) | ((p[6] & 63) << 12) | ((p[7] & 63) << 18);
            break;
        default:
            break;
        }
        pos += size;
    }
}
