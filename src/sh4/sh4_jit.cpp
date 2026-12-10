// HarissaDC - Dreamcast emulator for the Xbox 360
// Copyright (C) 2026 Mohamed Aymen
// SPDX-License-Identifier: GPL-2.0-only
#include "sh4_jit.h"

#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <math.h>
#include <string.h>

#include "sh4.h"
#include "sh4_jit_internal.h"
#include "sh4_mmr.h"
#include "sh4_mmu.h"
#if defined(_XBOX)
#include <xtl.h>
#elif defined(SH4_JIT_ABI_ELFV1)
#include <signal.h>
#include <ucontext.h>
#endif
#include "../core/log.h"
#include "../core/sched.h"
#include "../mem/mem.h"
#include "../hw/pvr.h"

#define MAX_BLOCKS (1u << 18)
#define MAX_LINKS (1u << 18)
#define RAM_PAGES (RAM_SIZE >> 12)
#define RAM_PAGES_MAX (RAM_SIZE_MAX >> 12)
#define DEAD_TARGET 0xFFFFFFFFu

struct JitBlock
{
    u32 pc;
    u32 off;
    u32 *code;
    u32 words;
    int pure;
    int headPure;
    u32 fpMode;
    u32 nextVersion;
    u32 firstLink, endLink;
    u32 len;
    u32 litFirst;
    u32 litCount;
    u16 idleFails;
    u16 idleHit;
    u16 writeTurns;
    u16 promoted;
    u16 samples;
    u16 tier2;
    u16 countdown;
    s8 cdReg;
    s16 cdOff;
    u16 cdTurn;
    u16 cdHold, cdBack;
};
#define CD_NO_COPY 0x7FFF

struct LinkSite
{
    u32 *site, *exit;
    u32 *busyExit;
    u32 target, off, fpMode;
    u32 savedTarget;
    u32 inList;
    u32 next;
    u32 deferred;
};

#define FP_MODE_MASK (FPSCR_PR | FPSCR_SZ | FPSCR_DN)
#define MMU_MODE 0x80000000u
#define MMU_MD 0x40000000u

static u32 *s_mem;
static u32 s_memWords, s_pos, s_firstBlockWord;
#define HOT_WORDS 3840
#define COLD_WORDS 4096
static u32 s_hotEnd, s_coldPos, s_pairEnd;
int g_sh4_jit_split = 1;

static u32 *s_nearRefill[2][2];
static void (*s_flush)(void *addr, u32 len);

static void new_pair(void)
{
    PpcCode rc;
    if (s_pairEnd > s_pos) s_pos = s_pairEnd;
    s_hotEnd = s_pos + HOT_WORDS;
    s_coldPos = s_hotEnd;
    s_pairEnd = s_hotEnd + COLD_WORDS;
    rc.buf = s_mem + s_coldPos;
    rc.pos = 0;
    rc.cap = COLD_WORDS;
    rc.overflow = 0;
    sh4_jit_gen_refill_copy(&rc, s_nearRefill);
    if (s_flush) s_flush(rc.buf, rc.pos * 4);
    s_coldPos += rc.pos;
}
static JitBlock *s_blocks;
static u32 s_blockCount;
#define RB_ENTRIES 2048u
static u32 **s_rbDir;
static u32 *s_rbZero;
static u32 s_rbPages;
#define RB_CHUNK_BYTES 0x10000u
#define RB_CHUNK_PAGES (RB_CHUNK_BYTES / (RB_ENTRIES * 4u))
#define RB_MAX_CHUNKS ((RAM_SIZE_MAX >> 12) / RB_CHUNK_PAGES)
static u32 *s_rbChunks[RB_MAX_CHUNKS];
static u32 s_rbChunkCount, s_rbChunkUsed;
#define RB(off) (s_rbDir[(off) >> 12][((off) & 4095u) >> 1])
static u32 *rb_page(u32 page)
{
    u32 *p = s_rbDir[page];
    if (p != s_rbZero) return p;
    if (!s_rbChunkCount || s_rbChunkUsed == RB_CHUNK_PAGES)
    {
        if (s_rbChunkCount == RB_MAX_CHUNKS) return NULL;
        p = (u32 *)mem_big_alloc(RB_CHUNK_BYTES);
        if (!p) return NULL;
        s_rbChunks[s_rbChunkCount++] = p;
        s_rbChunkUsed = 0;
    }
    p = s_rbChunks[s_rbChunkCount - 1] + s_rbChunkUsed++ * RB_ENTRIES;
    s_rbDir[page] = p;
    s_rbPages++;
    return p;
}
static u8 s_pages[RAM_PAGES_MAX];
static u8 s_spills[RAM_PAGES_MAX];
static u8 *s_codeBits;
#define CODE_BIT(off) (s_codeBits[(off) >> 4] & (1u << (((off) >> 1) & 7)))
static u8 *s_busyBits;
static u8 *s_loopBits;
#define LOOP_BIT(off) (s_loopBits[(off) >> 4] & (1u << (((off) >> 1) & 7)))
#define BUSY_BIT(off) (s_busyBits[(off) >> 4] & (1u << (((off) >> 1) & 7)))
static u8 *s_libWaitBits, *s_libPollBits;
#define LIBPOLL_BIT(off) (s_libPollBits[(off) >> 4] & (1u << (((off) >> 1) & 7)))
#define LIBWAIT_BIT(off) (s_libWaitBits[(off) >> 4] & (1u << (((off) >> 1) & 7)))
static u8 *s_shadow;
static u8 *s_litBits;

static void mark_code(u32 off, u32 bytes)
{
    u32 end = off + bytes;
    if (g_mmu_on && !s_shadow)
    {
        s_shadow = (u8 *)malloc(RAM_SIZE);
        if (s_shadow) memcpy(s_shadow, g_ram, RAM_SIZE);
    }
    {
        if (s_shadow)
        {
            u32 a = off & ~3u, b = (end + 3) & ~3u;
            if (b > RAM_SIZE) b = RAM_SIZE;
            if (a < b) memcpy(s_shadow + a, g_ram + a, b - a);
        }
    }
    for (off &= ~1u; off < end && off < RAM_SIZE; off += 2) s_codeBits[off >> 4] |= (u8)(1u << ((off >> 1) & 7));
}

static u8 *s_insnBits;
static u8 *s_litWritten;

#define BITMAPS_SIZE(ram) ((ram) / 16 * 6 + (ram) / 32 * 2)
static u8 *s_bitmaps;
static u32 s_tablesRam;

static int jit_size_tables(void)
{
    u32 p, ram = RAM_SIZE;
    if (s_tablesRam == ram && s_rbDir && s_bitmaps) return 0;
    for (p = 0; p < s_rbChunkCount; p++) mem_big_free(s_rbChunks[p], RB_CHUNK_BYTES);
    s_rbChunkCount = s_rbChunkUsed = 0;
    mem_big_free(s_rbDir, (s_tablesRam >> 12) * (u32)sizeof(u32 *));
    s_rbDir = NULL;
    mem_big_free(s_bitmaps, BITMAPS_SIZE(s_tablesRam));
    s_bitmaps = NULL;
    free(s_shadow);
    s_shadow = NULL;
    s_tablesRam = 0;
    s_rbPages = 0;
    if (!s_rbZero) s_rbZero = (u32 *)mem_big_alloc(RB_ENTRIES * (u32)sizeof(u32));
    s_rbDir = (u32 **)mem_big_alloc((ram >> 12) * (u32)sizeof(u32 *));
    s_bitmaps = (u8 *)mem_big_alloc(BITMAPS_SIZE(ram));
    if (!s_rbZero || !s_rbDir || !s_bitmaps)
    {
        mem_big_free(s_rbDir, (ram >> 12) * (u32)sizeof(u32 *));
        mem_big_free(s_bitmaps, BITMAPS_SIZE(ram));
        s_rbDir = NULL;
        s_bitmaps = NULL;
        LOG_ERROR("[jit] out of memory for the tables of %u MB of RAM", ram >> 20);
        return -1;
    }
    for (p = 0; p < (ram >> 12); p++) s_rbDir[p] = s_rbZero;
    s_codeBits = s_bitmaps;
    s_busyBits = s_codeBits + ram / 16;
    s_loopBits = s_busyBits + ram / 16;
    s_libWaitBits = s_loopBits + ram / 16;
    s_libPollBits = s_libWaitBits + ram / 16;
    s_insnBits = s_libPollBits + ram / 16;
    s_litBits = s_insnBits + ram / 16;
    s_litWritten = s_litBits + ram / 32;
    memset(s_pages, 0, sizeof(s_pages));
    memset(s_spills, 0, sizeof(s_spills));
    s_tablesRam = ram;
    return 0;
}

static void mark_insns(u32 off, u32 bytes)
{
    u32 end = off + bytes;
    for (off &= ~1u; off < end && off < RAM_SIZE; off += 2) s_insnBits[off >> 4] |= (u8)(1u << ((off >> 1) & 7));
}

struct LitRec
{
    u32 off, val, size;
};
#define LIT_POOL (1u << 18)
static LitRec *s_litPool;
static u32 s_litPoolN;
static int s_litCapture;

void sh4_jit_note_literal(u32 addr, u32 bytes)
{
    if (s_litCapture == 1)
    {
        u32 o = addr & (RAM_SIZE - 1);
        if (!s_litPool) s_litPool = (LitRec *)malloc(LIT_POOL * sizeof(LitRec));
        if (s_litPool && s_litPoolN < LIT_POOL)
        {
            LitRec *r = &s_litPool[s_litPoolN++];
            r->off = o;
            r->size = bytes;
            r->val = bytes == 4 ? buf_r32(g_ram, o) : buf_r16(g_ram, o);
        }
        else
            s_litCapture = 2;
    }
    u32 off = addr & (RAM_SIZE - 1), w;
    u8 bit = (u8)(1u << ((off >> 9) & 7));
    mark_code(off, bytes);
    for (w = off & ~3u; w < off + bytes && w < RAM_SIZE; w += 4) s_litBits[w >> 5] |= (u8)(1u << ((w >> 2) & 7));
    if (!(s_pages[off >> 12] & bit))
    {
        s_pages[off >> 12] |= bit;
        sh4_mmu_code_changed(off & ~4095u);
    }
}

int sh4_jit_literal_written(u32 addr)
{
    u32 w = (addr & (RAM_SIZE - 1)) >> 2;
    return (s_litWritten[w >> 3] >> (w & 7)) & 1;
}
static LinkSite *s_links;
static u32 s_linkCount;
static u32 s_pageLinks[RAM_PAGES_MAX];
static u32 *s_exit;
static int s_enabled, s_reference;
static Sh4JitStats s_stats;
void (*g_sh4_jit_block_hook)(u32 pc);
void (*g_sh4_jit_dispatch_hook)(u32 pc);

typedef void (*EnterFn)(u32 *code);
static EnterFn s_enter;
typedef void (*NfKernelFn)(NfK *k);
static NfKernelFn s_nfKernel, s_nfKernelRam;
int g_sh4_jit_native_kernel = 1;
#if defined(SH4_JIT_ABI_ELFV1)
struct FnDesc { u64 entry, toc, env; };
static FnDesc s_enterDesc, s_nfKernelDesc, s_nfKernelRamDesc;
#endif

static u32 find_block_at(u32 off, u32 pc, u32 mode)
{
    u32 *slot = &RB(off & (RAM_SIZE - 1)), idx = *slot, *prev = slot, depth = 0;
    while (idx)
    {
        JitBlock *b = &s_blocks[idx - 1];
        if (b->pc != pc) return 0;
        if (sh4_jit_key_match(mode, b->fpMode))
        {
            if (depth >= 2)
            {
                *prev = b->nextVersion;
                b->nextVersion = *slot;
                *slot = idx;
            }
            return idx;
        }
        prev = &b->nextVersion;
        idx = b->nextVersion;
        depth++;
    }
    return 0;
}

static u32 find_block(u32 pc, u32 mode)
{
    return find_block_at(pc & (RAM_SIZE - 1), pc, mode);
}

u32 g_sh4_jit_lookup_why[8];
int g_sh4_jit_exit_why;
u32 g_sh4_jit_exit_fail[11];

static u32 mode_of_first(u32 pc)
{
    int ok;
    u32 off = sh4_mmu_peek(pc, &ok) & (RAM_SIZE - 1), idx = ok ? RB(off) : 0;
    return idx ? s_blocks[idx - 1].fpMode : 0;
}

static void lookup_why(u32 pc, u32 mode)
{
    const u8 *tc = (const u8 *)sh4_mmu_tc() + ((pc >> 10) & 4095) * MMU_TC_ENTRY;
    u32 tag = ((((pc >> 10) << 1) | ((mode & MMU_MD) ? 1u : 0u)) + 1) | (g_ccn.pteh << 24), idx, off;
    if (*(const u32 *)(tc + MMU_TC_OFF_TAG_READ) != tag) { g_sh4_jit_lookup_why[0]++; return; }
    off = (pc + *(const u32 *)(tc + MMU_TC_OFF_RAM_DELTA)) & (RAM_SIZE - 1);
    idx = RB(off);
    if (!idx) { g_sh4_jit_lookup_why[1]++; return; }
    if (s_blocks[idx - 1].pc != pc) { g_sh4_jit_lookup_why[2]++; return; }
    while (idx && !sh4_jit_key_match(mode, s_blocks[idx - 1].fpMode)) idx = s_blocks[idx - 1].nextVersion;
    g_sh4_jit_lookup_why[idx ? 4 : 3]++;
}

const Sh4JitLookup *sh4_jit_lookup(void)
{
    static Sh4JitLookup l;
    l.ramBlockDir = (const u32 *const *)s_rbDir;
    l.blocks = (const u8 *)s_blocks;
    l.blockSize = (u32)sizeof(JitBlock);
    l.offPc = (u32)offsetof(JitBlock, pc);
    l.offCode = (u32)offsetof(JitBlock, code);
    l.offFpMode = (u32)offsetof(JitBlock, fpMode);
    l.offNextVersion = (u32)offsetof(JitBlock, nextVersion);
    l.jcache = g_sh4_jit_jcache;
    return &l;
}

static void patch_branch(u32 *site, const u32 *to)
{
    *site = ppc_b_word(site, to);
    if (s_flush) s_flush(site, 4);
}

#define MAX_FAST_SITES (1u << 19)
struct FastSite
{
    u32 fault;
    u32 site, stub;
};
static FastSite *s_fast;
static u32 s_fastCount;

int sh4_jit_fast_room(u32 n)
{
    return s_fast && s_fastCount + n <= MAX_FAST_SITES;
}

int sh4_jit_add_fast_site(const u32 *fault, const u32 *site, const u32 *stub)
{
    FastSite *f;
    if (!sh4_jit_fast_room(1)) return 0;
    f = &s_fast[s_fastCount++];
    f->fault = (u32)(fault - s_mem);
    f->site = (u32)(site - s_mem);
    f->stub = (u32)(stub - s_mem);
    return 1;
}

static uintptr_t fast_fault(uintptr_t pc)
{
    u32 lo = 0, hi = s_fastCount, off;
    if (!s_fast || pc < (uintptr_t)s_mem) return 0;
    off = (u32)((pc - (uintptr_t)s_mem) / 4);
    while (lo < hi)
    {
        u32 mid = (lo + hi) / 2;
        if (s_fast[mid].fault < off) lo = mid + 1;
        else hi = mid;
    }
    if (lo >= s_fastCount || s_fast[lo].fault != off) return 0;
    patch_branch(s_mem + s_fast[lo].site, s_mem + s_fast[lo].stub);
    return (uintptr_t)(s_mem + s_fast[lo].site);
}

#if defined(_XBOX)
static int fast_filter(EXCEPTION_POINTERS *ep)
{
    uintptr_t to;
    if (ep->ExceptionRecord->ExceptionCode != EXCEPTION_ACCESS_VIOLATION) return EXCEPTION_CONTINUE_SEARCH;
    to = fast_fault((uintptr_t)ep->ContextRecord->Iar);
    if (!to) return EXCEPTION_CONTINUE_SEARCH;
    ep->ContextRecord->Iar = (DWORD)to;
    return EXCEPTION_CONTINUE_EXECUTION;
}
#elif defined(SH4_JIT_ABI_ELFV1)
static struct sigaction s_oldSegv;
static int s_segvInstalled;
static void fast_sigsegv(int sig, siginfo_t *si, void *ctx)
{
    ucontext_t *uc = (ucontext_t *)ctx;
    uintptr_t to = fast_fault((uintptr_t)uc->uc_mcontext.gp_regs[32]);
    if (to)
    {
        uc->uc_mcontext.gp_regs[32] = to;
        return;
    }
    sigaction(SIGSEGV, &s_oldSegv, NULL);
    if ((s_oldSegv.sa_flags & SA_SIGINFO) && s_oldSegv.sa_sigaction) s_oldSegv.sa_sigaction(sig, si, ctx);
    else raise(sig);
}
#endif
static u32 *unchained(const LinkSite *l)
{
    return !l->deferred && l->busyExit ? l->busyExit : l->exit;
}

void sh4_jit_add_link(u32 *site, u32 *exit, u32 target, u32 off, u32 fpMode, int deferred, u32 *busyExit)
{
    u32 page, idx;
    LinkSite *l;
    if (s_linkCount >= MAX_LINKS) return;
    off &= RAM_SIZE - 1;
    page = off >> 12;
    l = &s_links[s_linkCount];
    l->site = site;
    l->exit = exit;
    l->busyExit = busyExit;
    l->target = target;
    l->savedTarget = target;
    l->off = off;
    l->fpMode = fpMode;
    l->deferred = deferred && !BUSY_BIT(off);
    if (l->deferred) s_loopBits[off >> 4] |= (u8)(1u << ((off >> 1) & 7));
    l->next = s_pageLinks[page];
    l->inList = 1;
    s_pageLinks[page] = ++s_linkCount;
    idx = l->deferred ? 0 : find_block_at(off, target, fpMode);
    if (idx)
    {
        *site = ppc_b_word(site, s_blocks[idx - 1].code);
        s_stats.links++;
    }
    else if (unchained(l) != exit)
        *site = ppc_b_word(site, unchained(l));
}

static void link_resolve(const JitBlock *b)
{
    u32 *prev = &s_pageLinks[b->off >> 12], i;
    while ((i = *prev) != 0)
    {
        LinkSite *l = &s_links[i - 1];
        if (l->target == DEAD_TARGET)
        {
            *prev = l->next;
            l->inList = 0;
            continue;
        }
        if (l->target == b->pc && l->off == b->off && sh4_jit_key_match(l->fpMode, b->fpMode) && !l->deferred)
        {
            patch_branch(l->site, b->code);
            s_stats.links++;
        }
        prev = &l->next;
    }
}

#define BUSY_FAILS 16
static void promote_head(u32 pc)
{
    u32 off = pc & (RAM_SIZE - 1), i;
    if (LIBWAIT_BIT(off)) return;
    s_busyBits[off >> 4] |= (u8)(1u << ((off >> 1) & 7));
    for (i = s_pageLinks[off >> 12]; i; i = s_links[i - 1].next)
    {
        LinkSite *l = &s_links[i - 1];
        u32 idx;
        if (!l->deferred || l->target != pc) continue;
        l->deferred = 0;
        idx = find_block(pc, l->fpMode);
        if (idx)
        {
            patch_branch(l->site, s_blocks[idx - 1].code);
            s_stats.links++;
        }
        else if (l->busyExit)
            patch_branch(l->site, l->busyExit);
    }
    s_stats.busyHeads++;
}

static void unlink_page(u32 page)
{
    u32 *prev = &s_pageLinks[page], i;
    while ((i = *prev) != 0)
    {
        LinkSite *l = &s_links[i - 1];
        if (l->target == DEAD_TARGET)
        {
            *prev = l->next;
            l->inList = 0;
            continue;
        }
        if (*l->site != ppc_b_word(l->site, unchained(l))) patch_branch(l->site, unchained(l));
        prev = &l->next;
    }
}

EMU_CACHE_ALIGNED u32 g_sh4_jit_jcache[SH4_JIT_JCACHE * 8];

static void ras_clear(void)
{
    memset(g_sh4.jitRas, 0, sizeof(g_sh4.jitRas));
}

static void jcache_clear_off(u32 off)
{
    u32 *e = &g_sh4_jit_jcache[((off >> 1) & (SH4_JIT_JCACHE - 1)) * 8];
    e[0] = ~0u;
}

static void jcache_clear_page(u32 page)
{
    u32 i, first = (page * 2048) & (SH4_JIT_JCACHE - 1);
    for (i = 0; i < 2048; i++) g_sh4_jit_jcache[(first + i) * 8] = ~0u;
}

static void jcache_clear(void)
{
    memset(g_sh4_jit_jcache, 0xFF, sizeof(g_sh4_jit_jcache));
    ras_clear();
}

static void kill_block(u32 idx)
{
    while (idx)
    {
        JitBlock *b = &s_blocks[idx - 1];
        u32 k;
        ras_clear();
        for (k = b->firstLink; k < b->endLink; k++) s_links[k].target = DEAD_TARGET;
        b->endLink = b->firstLink;
        idx = b->nextVersion;
    }
}

#define REV_SLOTS 16384u
#define REV_WAYS 4u
#define REV_BYTES 132u
struct RevEntry
{
    u32 idx, pc, off, fpMode, len, linkFirst, linkEnd;
    u8 bytes[REV_BYTES];
};
static RevEntry *s_rev;
static u32 s_revNext;
u32 g_sh4_jit_revived;

static u32 rev_hash(const u8 *b, u32 len, u32 pc, u32 mode)
{
    u32 h = 2166136261u ^ pc ^ (mode * 31u), i;
    for (i = 0; i < len; i++) h = (h ^ b[i]) * 16777619u;
    h ^= h >> 15;
    h *= 0x2C1B3C6Du;
    h ^= h >> 12;
    h *= 0x297A2D39u;
    h ^= h >> 15;
    return h;
}

static RevEntry *rev_set(u32 hash)
{
    return &s_rev[(hash & (REV_SLOTS / REV_WAYS - 1)) * REV_WAYS];
}

static int rev_is(const RevEntry *e, u32 pc, u32 off, u32 fpMode, u32 len, const u8 *bytes)
{
    return e->idx && e->pc == pc && e->off == off && e->fpMode == fpMode && e->len == len && !memcmp(e->bytes, bytes, len);
}

static int rev_same_literals(const JitBlock *a, const JitBlock *b)
{
    u32 k;
    if (a->litCount != b->litCount) return 0;
    for (k = 0; k < a->litCount; k++)
    {
        const LitRec *x = &s_litPool[a->litFirst + k], *y = &s_litPool[b->litFirst + k];
        if (x->off != y->off || x->val != y->val || x->size != y->size) return 0;
    }
    return 1;
}

static void rev_keep(u32 idx)
{
    for (; idx; idx = s_blocks[idx - 1].nextVersion)
    {
        JitBlock *b = &s_blocks[idx - 1];
        RevEntry *set, *e = NULL;
        u32 w;
        if (!(b->fpMode & MMU_MODE) || !s_shadow || b->len > REV_BYTES || b->litCount == 0xFFFFu || b->off + b->len > RAM_SIZE ||
            b->tier2)
            continue;
        if (!s_rev) s_rev = (RevEntry *)calloc(REV_SLOTS, sizeof(RevEntry));
        if (!s_rev) return;
        set = rev_set(rev_hash(s_shadow + b->off, b->len, b->pc, b->fpMode));
        for (w = 0; w < REV_WAYS && !e; w++)
            if (rev_is(&set[w], b->pc, b->off, b->fpMode, b->len, s_shadow + b->off) &&
                rev_same_literals(&s_blocks[set[w].idx - 1], b))
                e = &set[w];
        for (w = 0; w < REV_WAYS && !e; w++)
            if (!set[w].idx) e = &set[w];
        if (!e) e = &set[s_revNext++ & (REV_WAYS - 1)];
        e->idx = idx;
        e->pc = b->pc;
        e->off = b->off;
        e->fpMode = b->fpMode;
        e->len = b->len;
        e->linkFirst = b->firstLink;
        e->linkEnd = b->endLink;
        memcpy(e->bytes, s_shadow + b->off, b->len);
    }
}

static void mark_insns(u32 off, u32 bytes);

static u32 rev_take(u32 off, u32 pc, u32 fpMode, u32 len)
{
    RevEntry *set, *e = NULL;
    JitBlock *b = NULL;
    u32 k, first, a, end, w;
    if (!s_rev || len > REV_BYTES || off + len > RAM_SIZE) return 0;
    set = rev_set(rev_hash(g_ram + off, len, pc, fpMode));
    for (w = 0; w < REV_WAYS && !e; w++)
    {
        if (!rev_is(&set[w], pc, off, fpMode, len, g_ram + off)) continue;
        b = &s_blocks[set[w].idx - 1];
        for (k = 0; k < b->litCount; k++)
        {
            const LitRec *r = &s_litPool[b->litFirst + k];
            if ((r->size == 4 ? buf_r32(g_ram, r->off) : buf_r16(g_ram, r->off)) != r->val) break;
        }
        if (k == b->litCount) e = &set[w];
    }
    if (!e) return 0;
    s_litCapture = 0;
    for (k = e->linkFirst; k < e->linkEnd; k++)
    {
        LinkSite *l = &s_links[k];
        u32 t;
        if (l->savedTarget == DEAD_TARGET) continue;
        l->target = l->savedTarget;
        if (!l->inList)
        {
            l->next = s_pageLinks[l->off >> 12];
            s_pageLinks[l->off >> 12] = k + 1;
            l->inList = 1;
        }
        t = l->deferred ? 0 : find_block_at(l->off, l->target, l->fpMode);
        patch_branch(l->site, t ? s_blocks[t - 1].code : unchained(l));
    }
    first = e->linkFirst;
    b->firstLink = first;
    b->endLink = e->linkEnd;
    b->nextVersion = RB(off) && s_blocks[RB(off) - 1].pc == pc ? RB(off) : 0;
    b->idleFails = 0;
    b->idleHit = 0;
    b->writeTurns = 0;
    b->samples = 0;
    if (!rb_page(off >> 12)) return 0;
    RB(off) = e->idx;
    jcache_clear_off(off);
    end = off + len;
    for (a = off & ~511u; a < end && a < RAM_SIZE; a += 512)
    {
        u8 bit = (u8)(1u << ((a >> 9) & 7));
        if (!(s_pages[a >> 12] & bit))
        {
            s_pages[a >> 12] |= bit;
            sh4_mmu_code_changed(a & ~4095u);
        }
    }
    mark_code(off, len);
    mark_insns(off, len);
    for (k = 0; k < b->litCount; k++) sh4_jit_note_literal(s_litPool[b->litFirst + k].off, s_litPool[b->litFirst + k].size);
    if (((end - 1) >> 12) != (off >> 12)) s_spills[off >> 12] = 1;
    link_resolve(b);
    e->idx = 0;
    g_sh4_jit_revived++;
    return (u32)(b - s_blocks) + 1;
}

static void clear_page(u32 page)
{
    u32 *slot = s_rbDir[page], i;
    for (i = 0; i < RB_ENTRIES && slot != s_rbZero; i++)
        if (slot[i])
        {
            rev_keep(slot[i]);
            kill_block(slot[i]);
        }
    if (slot != s_rbZero) memset(slot, 0, RB_ENTRIES * sizeof(u32));
    memset(&s_codeBits[page * 256], 0, 256);
    memset(&s_insnBits[page * 256], 0, 256);
    memset(&s_busyBits[page * 256], 0, 256);
    memset(&s_loopBits[page * 256], 0, 256);
    memset(&s_libWaitBits[page * 256], 0, 256);
    memset(&s_libPollBits[page * 256], 0, 256);
    memset(&s_litBits[page * 128], 0, 128);
    s_pages[page] = 0;
    s_spills[page] = 0;
    unlink_page(page);
    jcache_clear_page(page);
}

int sh4_jit_ram_has_code(u32 off)
{
    off &= (RAM_SIZE - 1) & ~1023u;
    return (s_pages[off >> 12] >> ((off >> 9) & 7)) & 3;
}

static void remark_after_kill(u32 lo, u32 end)
{
    u32 h, a;
    for (a = lo; a < end && a < RAM_SIZE; a += 2)
        if (!((s_litBits[a >> 5] >> ((a >> 2) & 7)) & 1))
        {
            s_codeBits[a >> 4] &= (u8)~(1u << ((a >> 1) & 7));
            s_insnBits[a >> 4] &= (u8)~(1u << ((a >> 1) & 7));
        }
    for (h = lo >= 130 ? (lo - 130) & ~1u : 0; h < end && h < RAM_SIZE; h += 2)
    {
        u32 v;
        for (v = RB(h); v; v = s_blocks[v - 1].nextVersion)
        {
            u32 e = h + s_blocks[v - 1].len, from = h > lo ? h : lo, to = e < end ? e : end;
            for (a = from; a < to; a += 2)
            {
                s_codeBits[a >> 4] |= (u8)(1u << ((a >> 1) & 7));
                s_insnBits[a >> 4] |= (u8)(1u << ((a >> 1) & 7));
            }
        }
    }
}

static int kill_covering(u32 off)
{
    u32 w0 = off & ~3u, lo = w0 >= 130 ? w0 - 130 : 0, h, killedLo = ~0u, killedHi = 0, killedEnd = 0, *prev, i;
    for (h = lo & ~1u; h <= w0 + 2; h += 2)
    {
        u32 idx = RB(h), v, len = 0;
        if (!idx) continue;
        for (v = idx; v; v = s_blocks[v - 1].nextVersion)
            if (s_blocks[v - 1].len > len) len = s_blocks[v - 1].len;
        if (h + len <= w0) continue;
        rev_keep(idx);
        kill_block(idx);
        RB(h) = 0;
        jcache_clear_off(h);
        if (h < killedLo) killedLo = h;
        killedHi = h;
        if (h + len > killedEnd) killedEnd = h + len;
    }
    if (killedLo == ~0u)
    {
        remark_after_kill(w0, w0 + 4);
        return 0;
    }
    remark_after_kill(killedLo, killedEnd);
    for (h = killedLo >> 12; h <= killedHi >> 12; h++)
    {
        prev = &s_pageLinks[h];
        while ((i = *prev) != 0)
        {
            LinkSite *l = &s_links[i - 1];
            if (l->target == DEAD_TARGET)
            {
                *prev = l->next;
                l->inList = 0;
                continue;
            }
            if (l->off >= killedLo && l->off <= killedHi && !RB(l->off) && *l->site != ppc_b_word(l->site, unchained(l)))
                patch_branch(l->site, unchained(l));
            prev = &l->next;
        }
    }
    return 1;
}

void sh4_jit_ram_written(u32 off)
{
    u32 page = off >> 12;
    if (!(s_pages[page] & (1u << ((off >> 9) & 7)))) return;
    s_stats.codePartWrites++;
    if (!CODE_BIT(off) && !CODE_BIT((off & ~3u) + 2) && !CODE_BIT(off & ~3u)) return;
    if (g_mmu_on && s_shadow)
    {
        u32 a = off & ~3u;
        if (buf_r32(s_shadow, a) == buf_r32(g_ram, a)) return;
        if (!((s_litBits[a >> 5] >> ((a >> 2) & 7)) & 1) && ((s_insnBits[a >> 4] >> ((a >> 1) & 7)) & 3))
        {
            if (kill_covering(off))
            {
                sh4_jit_stop_chain();
                s_stats.invalidations++;
            }
            return;
        }
    }
    {
        u32 a = off & ~3u;
        if (!((s_insnBits[a >> 4] >> ((a >> 1) & 7)) & 3)) s_litWritten[a >> 5] |= (u8)(1u << ((a >> 2) & 7));
    }
    clear_page(page);
    sh4_mmu_code_changed(page << 12);
    sh4_jit_stop_chain();
    if (page > 0 && s_spills[page - 1])
    {
        clear_page(page - 1);
        sh4_mmu_code_changed((page - 1) << 12);
    }
    s_stats.invalidations++;
}

void sh4_jit_flush(void)
{
    s_fastCount = 0;
    jcache_clear();
    if (!s_rbDir || jit_size_tables() != 0) return;
    {
        u32 p;
        for (p = 0; p < RAM_PAGES; p++)
            if (s_rbDir[p] != s_rbZero) memset(s_rbDir[p], 0, RB_ENTRIES * sizeof(u32));
    }
    memset(s_pages, 0, sizeof(s_pages));
    sh4_mmu_code_changed(~0u);
    memset(s_spills, 0, sizeof(s_spills));
    memset(s_bitmaps, 0, BITMAPS_SIZE(RAM_SIZE));
    if (s_rev) memset(s_rev, 0, REV_SLOTS * sizeof(RevEntry));
    s_litPoolN = 0;
    memset(s_pageLinks, 0, sizeof(s_pageLinks));
    s_blockCount = 0;
    s_linkCount = 0;
    s_pos = s_firstBlockWord;
    s_hotEnd = s_coldPos = s_pairEnd = s_pos;
    s_stats.flushes++;
}

static int ends_with(const char *s, const char *suffix)
{
    size_t a = strlen(s), b = strlen(suffix);
    return a >= b && strcmp(s + a - b, suffix) == 0;
}

static int op_is_pure(u16 op)
{
    const char *name = sh4_op_name(op);
    if (strncmp(name, "bsr", 3) == 0 || strncmp(name, "jsr", 3) == 0) return 1;
    if (!sh4_op_writes_memory(op)) return 1;
    return ((op >> 8) & 15) == 15 && strncmp(name, "mov.b R0", 8) != 0 && strncmp(name, "mov.w R0", 8) != 0 &&
           (ends_with(name, ",@-Rn") || ends_with(name, ",@(disp,Rn)") || ends_with(name, ",@Rn"));
}

int sh4_jit_op_pure(u16 op)
{
    return op_is_pure(op);
}

u32 sh4_jit_skip_target(const u32 *ops, u32 i, u32 n)
{
    u16 op = (u16)ops[i];
    u32 side = (u32)sh4_jit_side_exit(op), t, j;
    if (!side || !g_sh4_jit_skips) return 0;
    t = i + 2 + (op & 0xFF);
    if ((op & 0xFF) > 16 || t >= n) return 0;
    for (j = i + side; j < t; j++)
    {
        u16 o = (u16)ops[j];
        if (sh4_jit_side_exit(o) || sh4_op_ends_block(o) || sh4_jit_has_delay_slot(o) || o == 0xF3FD || o == 0xFBFD ||
            (o & 0xF0FF) == 0x406A || (o & 0xF0FF) == 0x4066 || (o & 0xF0FF) == 0x400E)
            return 0;
    }
    return t;
}

int sh4_jit_side_exit(u16 op)
{
    u32 top = op >> 8;
    if (!g_sh4_jit_side_exits || (s8)(op & 0xFF) < 0) return 0;
    if (top == 0x89 || top == 0x8B) return 1;
    if (top == 0x8D || top == 0x8F) return 2;
    return 0;
}

static int is_head_pure(const u32 *ops, u32 n)
{
    u32 i;
    for (i = 0; i < n; i++)
    {
        int side = sh4_jit_side_exit((u16)ops[i]);
        if (!op_is_pure((u16)ops[i])) return 0;
        if (side) return side == 1 || i + 1 >= n || op_is_pure((u16)ops[i + 1]);
    }
    return 1;
}

static int is_pure(u32 pc, const u32 *ops, u32 n, u32 endsWithBranch)
{
    u32 i;
    for (i = 0; i < n; i++)
        if (!op_is_pure((u16)ops[i])) return 0;
    if (endsWithBranch && sh4_jit_has_delay_slot((u16)ops[n - 1]) &&
        !op_is_pure(buf_r16(g_ram, (pc + n * 2) & (RAM_SIZE - 1))))
        return 0;
    return 1;
}

#define IDLE_STATE_SIZE offsetof(Sh4Ctx, sleeping)
#define IDLE_MAX_BLOCKS 32
#define IDLE_RETRY 16
static u8 s_idleState[IDLE_STATE_SIZE];
static int idle_detect(u32 pc, u32 mode)
{
    return !(mode & MMU_MODE) || (pc >= 0x80000000u && pc < 0xC0000000u);
}
static u32 s_idlePc;
static u32 s_idleBlocks;
static u32 s_idleWait;
static u32 s_idleWrote;

static int countdown_reg(const u8 *before)
{
    const Sh4Ctx *old = (const Sh4Ctx *)before;
    int i, k = -1;
    if (memcmp(before + sizeof(g_sh4.r), (const u8 *)&g_sh4 + sizeof(g_sh4.r), IDLE_STATE_SIZE - sizeof(g_sh4.r)) != 0)
        return -1;
    for (i = 0; i < 16; i++)
    {
        if (g_sh4.r[i] == old->r[i]) continue;
        if (k >= 0 || g_sh4.r[i] != old->r[i] - 1 || g_sh4.r[i] == 0) return -1;
        k = i;
    }
    return k;
}

#define CD_WINDOW 2048
#define CD_WINDOW_TURN 64
#define CD_HOLD_MAX 256
static int countdown_verify(u32 pc, int k, s16 *cdOff, u16 *cdTurn, u32 words)
{
    u8 before[IDLE_STATE_SIZE];
    u32 sp = g_sh4.r[15] & 0x1FFFFFFFu, steps, i, lo;
    static u32 s_stack[CD_WINDOW];
    int ok;
    memcpy(before, &g_sh4, IDLE_STATE_SIZE);
    lo = (sp & ~3u) > words * 2 ? (sp & ~3u) - words * 2 : 0;
    for (i = 0; i < words; i++) s_stack[i] = mem_read32(lo + i * 4);
    g_mem_watch_lo = lo;
    g_mem_watch_hi = lo + words * 4;
    g_mem_watch_bad = 0;
    g_mem_watch = 1;
    for (steps = 0; steps < 4096; steps++)
    {
        if (g_sh4_irq_ready) break;
        sh4_step();
        s_stats.interpSteps++;
        if (g_sh4.pc == pc || (g_sh4.pc & 0x1C000000u) != 0x0C000000u) break;
    }
    g_mem_watch = 0;
    if (g_sh4.pc != pc) return g_sh4_irq_ready ? -1 : 0;
    ok = !g_mem_watch_bad && countdown_reg(before) == k;
    if (ok)
    {
        *cdOff = CD_NO_COPY;
        *cdTurn = (u16)(steps + 1);
        for (i = 0; i < words && ok; i++)
        {
            u32 v = mem_read32(lo + i * 4);
            if (v == s_stack[i]) continue;
            if (v == g_sh4.r[k] && s_stack[i] == v + 1)
            {
                if (*cdOff == CD_NO_COPY) *cdOff = (s16)(s32)(lo + i * 4 - sp);
            }
            else
                ok = 0;
        }
    }
    return ok;
}

static int untranslated(u32 a)
{
    return a >= 0x80000000u && a < 0xC0000000u;
}

static u32 s_romPrevPc = ~0u, s_romPollPc = ~0u;
static int s_romPollOk;

static int rom_poll_loop(u32 pc)
{
    if (pc != s_romPollPc)
    {
        u16 ld = mem_read16(pc), ts = mem_read16(pc + 2), br = mem_read16(pc + 4);
        u32 n = (ld >> 8) & 15;
        s_romPollPc = pc;
        s_romPollOk = (ld & 0xF00F) == 0x6002 && (ts & 0xF00F) == 0x2008 &&
                      (((ts >> 8) & 15) == n || ((ts >> 4) & 15) == n) && (br == 0x89FC || br == 0x8BFC);
    }
    return s_romPollOk;
}

static void countdown_skip(const JitBlock *b)
{
    u64 now = sched_now_exact(), next = sched_next(), skip = g_sh4.cycles > 0 ? (u64)g_sh4.cycles : 0;
    u32 turns, count = g_sh4.r[(int)b->cdReg], n;
    if (next != SCHED_NEVER && next > now && next - now > skip) skip = next - now;
    if (skip > 0x10000000u) skip = 0x10000000u;
    turns = b->cdTurn ? (u32)(skip / b->cdTurn) : 0;
    if (turns == 0 || count <= 1) return;
    n = turns < count - 1 ? turns : count - 1;
    if (b->cdOff != CD_NO_COPY)
    {
        u32 a = (g_sh4.r[15] + (u32)(s32)b->cdOff) & 0x1FFFFFFFu;
        if (mem_read32(a) != count) return;
        mem_write32(a, count - n);
    }
    g_sh4.r[(int)b->cdReg] = count - n;
}

struct NativeLoop;
static const NativeLoop *native_at(u32 off, int mmu);

static u32 scan_block(u32 off, u32 *ops, u32 *endsWithBranch, u32 max)
{
    u32 n;
    *endsWithBranch = 0;
    for (n = 0; n < max; n++)
    {
        u16 op = buf_r16(g_ram, (off + n * 2) & (RAM_SIZE - 1));
        int side = sh4_jit_side_exit(op);
        if (n && native_at((off + n * 2) & (RAM_SIZE - 1), 0)) return n;
        ops[n] = op;
        if (side && n + side < max - 1)
        {
            if (side == 2)
            {
                u16 slot = buf_r16(g_ram, (off + n * 2 + 2) & (RAM_SIZE - 1));
                if (sh4_op_ends_block(slot))
                {
                    *endsWithBranch = 1;
                    return n + 1;
                }
                ops[++n] = slot;
            }
            continue;
        }
        if (sh4_op_ends_block(op))
        {
            *endsWithBranch = 1;
            return n + 1;
        }
    }
    return n;
}

static u32 scan_region(u32 off, u32 *ops, u32 *endsWithBranch, u32 max)
{
    u8 target[SH4_JIT_MAX_INSNS2 + 1];
    u32 n, lastBra = 0;
    int reach = 1;
    if (!g_sh4_jit_joins) return scan_block(off, ops, endsWithBranch, max);
    memset(target, 0, sizeof(target));
    *endsWithBranch = 0;
    for (n = 0; n < max; n++)
    {
        u16 op = buf_r16(g_ram, (off + n * 2) & (RAM_SIZE - 1));
        int side;
        if (n && native_at((off + n * 2) & (RAM_SIZE - 1), 0))
        {
            if (!reach)
            {
                *endsWithBranch = 1;
                return lastBra + 1;
            }
            return n;
        }
        if (target[n]) reach = 1;
        if (!reach)
        {
            ops[n] = 0x0009;
            continue;
        }
        side = sh4_jit_side_exit(op);
        ops[n] = op;
        if (side && n + side < max - 1)
        {
            u32 t = n + 2 + (op & 0xFF);
            if (t < max) target[t] = 1;
            if (side == 2)
            {
                u16 slot = buf_r16(g_ram, (off + n * 2 + 2) & (RAM_SIZE - 1));
                if (sh4_op_ends_block(slot))
                {
                    *endsWithBranch = 1;
                    return n + 1;
                }
                ops[++n] = slot;
            }
            continue;
        }
        if ((op >> 12) == 0xA && !(op & 0x800) && n + 2 + (op & 0xFFFu) < max)
        {
            u16 slot = buf_r16(g_ram, (off + n * 2 + 2) & (RAM_SIZE - 1));
            if (!sh4_op_ends_block(slot))
            {
                target[n + 2 + (op & 0xFFF)] = 1;
                lastBra = n;
                ops[++n] = slot;
                reach = 0;
                continue;
            }
        }
        if (sh4_op_ends_block(op))
        {
            *endsWithBranch = 1;
            return n + 1;
        }
    }
    if (!reach)
    {
        *endsWithBranch = 1;
        return lastBra + 1;
    }
    return n;
}

struct NativeLoop;
static const NativeLoop *native_at(u32 off, int mmu);

static u32 scan_block_mmu(u32 off, u32 pc, u32 *ops, u32 *endsWithBranch, u32 max)
{
    u32 room = (1024 - (pc & 1023)) / 2, n;
    if (max > room) max = room;
    n = scan_block(off, ops, endsWithBranch, max);
    if (n == room && *endsWithBranch && sh4_jit_has_delay_slot((u16)ops[n - 1]))
    {
        n--;
        *endsWithBranch = 0;
    }
    {
        u32 i;
        for (i = 0; i < n; i++)
        {
            u16 op = (u16)ops[i];
            if (i && native_at((off + i * 2) & (RAM_SIZE - 1), 1))
            {
                n = i;
                *endsWithBranch = 0;
                break;
            }
            if (i + 1 < n && ((op & 0xF0FF) == 0x406A || (op & 0xF0FF) == 0x4066))
            {
                n = i + 1;
                *endsWithBranch = 0;
                break;
            }
            if (sh4_jit_has_delay_slot(op) || sh4_jit_side_exit(op) == 2) i++;
        }
    }
    return n;
}

#define LIB_TURN_CYCLES 16384

struct LibLoop
{
    const char *name;
    u32 head;
    u32 count;
    const u16 *code;
    int poll;
    const int *on;
};

static const u16 s_sofdecServerLoop[42] = {
    0x2FE6, 0x2FD6, 0x2FC6, 0xD416, 0x4F22, 0x9C23, 0x6E43, 0xA008, 0x3C4C, 0x6DE3,
    0x62D2, 0x2228, 0x8902, 0x62D2, 0x420B, 0x54D1, 0x7E08, 0x3EC2, 0x8BF5, 0x4F26,
    0x6CF6, 0x6DF6, 0x000B, 0x6EF6, 0xDC0E, 0xEE00, 0xDB0C, 0xED01, 0xD208, 0x6022,
    0x8801, 0x8B03, 0x4C0B, 0x64B2, 0xAFF8, 0x0009, 0xD303, 0xBFD9, 0x23D2, 0xD202,
    0xAFF2, 0x22E2,
};

static const u16 s_wceDdrawFlip[32] = {
    0x2FE6, 0x2F86, 0x2F96, 0x2FA6, 0x2FB6, 0x2FC6, 0x2FD6, 0x4F22, 0x1F6A, 0x1F48,
    0x6C53, 0x7FEC, 0x6EF3, 0x7FB0, 0xD045, 0xD844, 0x400B, 0x6482, 0x51ED, 0x2CC8,
    0x1F14, 0xE3FF, 0x5911, 0x633A, 0x5A91, 0x2338, 0x6DC3, 0x8D04, 0x1F3C, 0x52D1,
    0x1F28, 0xA002,
};

static const u16 s_wceDdrawFlipStatus[32] = {
    0x2F86, 0x2F96, 0x2FA6, 0x4F22, 0x6843, 0x6A53, 0x7FDC, 0xD026, 0xD924, 0x400B,
    0x6492, 0x5581, 0x903E, 0x6152, 0x5612, 0x5461, 0x034E, 0x6331, 0x603D, 0xC810,
    0x8906, 0xC301, 0xD01F, 0x400B, 0x6492, 0xD01B, 0xA02A, 0x0009, 0x5158, 0x922E,
    0x2128, 0x8905,
};

static const u16 s_wceFrameCounter[32] = {
    0x2F86, 0x4F22, 0x6853, 0x7FF0, 0x2888, 0x8927, 0xD435, 0x6442, 0x2448, 0x8923,
    0xD334, 0x6442, 0x6332, 0x3438, 0xD133, 0xE203, 0x6512, 0x75FF, 0x3526, 0x8915,
    0xE103, 0x3150, 0x8910, 0x2558, 0x8904, 0xE101, 0x3150, 0x8903, 0xA005, 0x0009,
    0xA00A, 0x2842,
};

int g_sh4_jit_wce_msg_poll;
static const u16 s_wceMsgPoll[4] = { 0x9001, 0x402B, 0x0009, 0xFDE7 };

static const u16 s_threadsYield[26] = {
    0x4F22, 0x7FF8, 0x64F3, 0x7404, 0xBD5C, 0x0009, 0xBF7A, 0x0009, 0x2F02, 0xE304,
    0x3033, 0x8902, 0x61F2, 0x7101, 0x2F12, 0x64F3, 0x7404, 0xBD5F, 0x0009, 0x64F2,
    0xBF76, 0x0009, 0x7F08, 0x4F26, 0x000B, 0x0009,
};

static const LibLoop s_libLoops[] = {
    { "Sofdec server loop", 28, 42, s_sofdecServerLoop, 0, NULL },
    { "Windows CE DirectDraw Flip", 0, 32, s_wceDdrawFlip, 1, NULL },
    { "Windows CE DirectDraw GetFlipStatus", 0, 32, s_wceDdrawFlipStatus, 1, NULL },
    { "Windows CE frame counter", 0, 32, s_wceFrameCounter, 1, NULL },
    { "Windows CE message poll", 0, 4, s_wceMsgPoll, 1, &g_sh4_jit_wce_msg_poll },
    { "Threads library yield", 0, 26, s_threadsYield, 1, NULL },
};

#define LIB_POLL_CYCLES 4096
#define LIB_POLL_CALLS 3
static u64 s_pollTurn;
static u32 s_pollPc, s_pollStreak;
static int s_pollWaited;

u32 g_sh4_jit_poll_stats[4];

int g_sh4_jit_countdown_skip = 1;
u32 g_sh4_jit_countdown_pc;

void sh4_jit_lib_poll(u32 pc)
{
    u64 now = sched_now_exact();
    int soon = pc == s_pollPc && now - s_pollTurn < LIB_POLL_CYCLES;
    g_sh4_jit_poll_stats[0]++;
    if (soon) g_sh4_jit_poll_stats[1]++;
    if (soon && g_sh4_irq_ready) g_sh4_jit_poll_stats[3]++;
    s_pollPc = pc;
    s_pollTurn = now;
    if (s_pollWaited)
    {
        s_pollWaited = 0;
        s_pollStreak = LIB_POLL_CALLS - 1;
        return;
    }
    s_pollStreak = soon ? s_pollStreak + 1 : 0;
    if (s_pollStreak >= LIB_POLL_CALLS && g_sh4_jit_idle_skip && !g_sh4_irq_ready)
    {
        s_pollWaited = 1;
        g_sh4_jit_poll_stats[2]++;
        s_stats.idleSkips++;
        g_sh4_idle = 1;
        g_sh4.cycles = 0;
    }
}

static u64 s_libTurn;
static u32 s_libPc;

static void lib_wait_check(u32 off)
{
    u32 k, i;
    for (k = 0; k < sizeof(s_libLoops) / sizeof(s_libLoops[0]); k++)
    {
        const LibLoop *l = &s_libLoops[k];
        u32 start = off - l->head * 2;
        if ((l->on && !*l->on) || off < l->head * 2 || start + l->count * 2 > RAM_SIZE || buf_r16(g_ram, off) != l->code[l->head]) continue;
        for (i = 0; i < l->count && buf_r16(g_ram, start + i * 2) == l->code[i]; i++) {}
        if (i < l->count) continue;
        if (l->poll)
        {
            if (!LIBPOLL_BIT(off)) LOG_INFO("[jit] %s at %08X", l->name, 0x8C000000u | off);
            s_libPollBits[off >> 4] |= (u8)(1u << ((off >> 1) & 7));
            continue;
        }
        if (!LIBWAIT_BIT(off)) LOG_INFO("[jit] %s at %08X", l->name, 0x8C000000u | off);
        s_libWaitBits[off >> 4] |= (u8)(1u << ((off >> 1) & 7));
    }
}

int g_sh4_jit_native = 1;
int g_sh4_jit_native_check;
u32 g_sh4_jit_native_stats[4];

typedef void (*NativeFn)(u32 pc);

struct NativeLoop
{
    const char *name;
    u32 count;
    const u16 *code;
    u32 exitRel;
    NativeFn fn;
    int mmu;
    int steps;
};

static void native_interpret(u32 head, u32 size)
{
    u32 guard = 0;
    g_sh4.pc = head;
    do
    {
        sh4_step();
        s_stats.interpSteps++;
    } while (g_sh4.pc >= head && g_sh4.pc < head + size && ++guard < (1u << 24));
}

static u32 native_ram_read(u32 va)
{
    u32 pa;
    if (va >= 0x80000000u && va < 0xC0000000u && (g_sh4.sr & SR_MD)) pa = va;
    else if (!sh4_mmu_translate_quiet(va, MMU_READ, &pa)) return ~0u;
    if ((pa & 0x1C000000u) != 0x0C000000u) return ~0u;
    return pa & (RAM_SIZE - 1);
}

static const u16 s_wceD3dClip[30] = {
    0xF049, 0xF39D, 0xF149, 0xF248, 0x7418, 0xF1FD, 0xE100, 0xF415, 0x4124, 0xF405,
    0x4124, 0xF135, 0x4124, 0xF035, 0x4124, 0xF235, 0x4124, 0xF425, 0x4124, 0xF245,
    0x4124, 0x2319, 0x221B, 0x6023, 0xC802, 0x8901, 0x4315, 0x8B01, 0x4510, 0x8BE1,
};

static void native_wce_clip(u32 pc)
{
    u32 r1 = g_sh4.r[1], r2 = g_sh4.r[2], r3 = g_sh4.r[3], r4 = g_sh4.r[4], r5 = g_sh4.r[5], t = g_sh4.t;
    u32 dn = (g_sh4.fpscr & FPSCR_DN) != 0, ran = 0, page = ~0u, base = 0, i, done = 0;
    f32 m[16], fr4, X = 0, Y = 0, Z = 0, W = 0;
    if ((g_sh4.fpscr & (FPSCR_PR | FPSCR_SZ)) || (g_sh4.sr & SR_FD) || (s32)r5 <= 0 || r5 > 0x10000u)
    {
        g_sh4_jit_native_stats[1]++;
        native_interpret(pc, 0x3C);
        return;
    }
    for (i = 0; i < r5; i++)
    {
        u32 a = r4 + i * 32, k;
        for (k = 0; k < 12; k += 4)
            if (((a + k) & ~1023u) != page)
            {
                page = (a + k) & ~1023u;
                if ((a + k) & 3 || native_ram_read(a + k) == ~0u)
                {
                    g_sh4_jit_native_stats[1]++;
                    native_interpret(pc, 0x3C);
                    return;
                }
            }
    }
    memcpy(m, g_sh4.xf, sizeof(m));
    memcpy(&fr4, &g_sh4.fr[4], 4);
    page = ~0u;
    while (!done)
    {
        u32 code;
        const f32 *v;
        f64 x, y, z;
        if ((r4 & ~1023u) != page || ((r4 + 8) & ~1023u) != page)
        {
            if ((r4 & ~1023u) != ((r4 + 8) & ~1023u))
            {
                f32 w3[3];
                u32 k;
                for (k = 0; k < 3; k++)
                {
                    u32 va = r4 + k * 4;
                    w3[k] = *(const f32 *)(g_ram + ((native_ram_read(va & ~1023u) + (va & 1023u)) & (RAM_SIZE - 1)));
                }
                page = ~0u;
                v = w3;
                x = v[0];
                y = v[1];
                z = v[2];
                goto have;
            }
            page = r4 & ~1023u;
            base = native_ram_read(page) - page;
        }
        v = (const f32 *)(g_ram + ((r4 + base) & (RAM_SIZE - 1)));
        x = v[0];
        y = v[1];
        z = v[2];
    have:
        r4 += 32;
        X = (f32)((f64)m[0] * x + (f64)m[4] * y + (f64)m[8] * z + (f64)m[12] * 1.0);
        Y = (f32)((f64)m[1] * x + (f64)m[5] * y + (f64)m[9] * z + (f64)m[13] * 1.0);
        Z = (f32)((f64)m[2] * x + (f64)m[6] * y + (f64)m[10] * z + (f64)m[14] * 1.0);
        W = (f32)((f64)m[3] * x + (f64)m[7] * y + (f64)m[11] * z + (f64)m[15] * 1.0);
        if (dn)
        {
            if (fabsf(X) < 1.17549435e-38f) X *= 0.0f;
            if (fabsf(Y) < 1.17549435e-38f) Y *= 0.0f;
            if (fabsf(Z) < 1.17549435e-38f) Z *= 0.0f;
            if (fabsf(W) < 1.17549435e-38f) W *= 0.0f;
        }
        code = (u32)(fr4 > Y);
        code = code << 1 | (u32)(fr4 > X);
        code = code << 1 | (u32)(Y > W);
        code = code << 1 | (u32)(X > W);
        code = code << 1 | (u32)(Z > W);
        code = code << 1 | (u32)(fr4 > Z);
        code = code << 1 | (u32)(Z > fr4);
        r1 = code;
        r3 &= r1;
        r2 |= r1;
        ran += 26;
        if (r2 & 2)
        {
            ran += 2;
            if ((s32)r3 <= 0)
            {
                t = 0;
                done = 1;
                break;
            }
        }
        ran += 2;
        r5--;
        t = r5 == 0;
        if (t) done = 1;
    }
    g_sh4.r[0] = r2;
    g_sh4.r[1] = r1;
    g_sh4.r[2] = r2;
    g_sh4.r[3] = r3;
    g_sh4.r[4] = r4;
    g_sh4.r[5] = r5;
    g_sh4.t = t;
    memcpy(&g_sh4.fr[0], &X, 4);
    memcpy(&g_sh4.fr[1], &Y, 4);
    memcpy(&g_sh4.fr[2], &Z, 4);
    memcpy(&g_sh4.fr[3], &W, 4);
    g_sh4.pc = pc + 0x3C;
    g_sh4.cycles -= (s32)ran;
    g_sh4_jit_native_stats[0]++;
}

#if defined(_MSC_VER)
#pragma fp_contract(off)
#endif
static const u16 s_doa2Strips[92] = {
    0xF6E9, 0x6763, 0xF28D, 0xF270, 0xF79D, 0x7640, 0xF38D, 0x7520, 0xF0E9, 0xF5FD,
    0xFB8D, 0x4310, 0x6046, 0x8D3D, 0x61E3, 0xF3ED, 0xC801, 0x6E46, 0x8F10, 0xF79D,
    0xF743, 0x0483, 0xF3B5, 0x3E4C, 0xFF1D, 0xF8ED, 0x0E83, 0x8F1D, 0xF20D, 0xF230,
    0xF38D, 0xA010, 0xFB3D, 0x0009, 0x74E4, 0xF79D, 0xF743, 0x7418, 0xF3B5, 0xFF1D,
    0xF8ED, 0x6E43, 0x7EE0, 0x0483, 0x8F0C, 0xF20D, 0xF230, 0xFB3D, 0xF38D, 0x005A,
    0x3027, 0x4008, 0x8B05, 0xF3FD, 0xF386, 0xA002, 0xF3FD, 0x0009, 0xF38D, 0xF018,
    0xF672, 0xF62B, 0xF572, 0xF60B, 0x2338, 0xF66B, 0xF64B, 0x8D02, 0x2672, 0xF4E9,
    0xAFB8, 0x0683, 0x7620, 0x000B, 0xF3FD, 0x0009, 0x6763, 0x4721, 0x4015, 0x8FD1,
    0xF3ED, 0xC880, 0xF79D, 0x89CD, 0x6346, 0x6046, 0x6E46, 0xC801, 0xF743, 0x8BCA,
    0xAFBA, 0x0483,
};

#if defined(_MSC_VER)
#define NF_LOAD(off) (*(const f32 *)(g_ram + (off)))
#define NF_PUT(p, f) (*(f32 *)(p) = (f))
#else
static inline f32 nf_load(u32 off)
{
    f32 f;
    memcpy(&f, g_ram + off, 4);
    return f;
}
#define NF_LOAD(off) nf_load(off)
#define NF_PUT(p, f) do { f32 nf_ = (f); memcpy((p), &nf_, 4); } while (0)
#endif

static const f64 s_nfMin2 = (f64)1.17549435e-38f * (f64)1.17549435e-38f;
static inline f32 nf_dn(f32 f)
{
#if defined(_XBOX)
    return (f32)__fsel((f64)f * f - s_nfMin2, f, f * 0.0f);
#else
    return (f64)f * f - s_nfMin2 >= 0.0 ? f : f * 0.0f;
#endif
}

static inline u32 nf_to_int_sat(f64 v)
{
#if defined(_XBOX)
    return (u32)(s32)v;
#endif
    if (v != v) return 0x80000000u;
    if (v >= 2147483648.0) return 0x7FFFFFFFu;
    if (v <= -2147483648.0) return 0x80000000u;
    return (u32)(s32)v;
}

void sh4_sq_flush(u32 addr);

#define NF_LOG_MAX 4096
struct NfSend { u32 addr, w[8]; };
static NfSend *s_nfLog[2];
static u32 s_nfLogN[2], s_nfDry;
static u32 s_nfRedos;

static void nf_log(int k, u32 a)
{
    if (s_nfLogN[k] < NF_LOG_MAX)
    {
        NfSend *s = &s_nfLog[k][s_nfLogN[k]];
        s->addr = a;
        memcpy(s->w, g_sq[(a >> 5) & 1], 32);
    }
    s_nfLogN[k]++;
}

static void nf_sq_hook(u32 a)
{
    nf_log(1, a);
}

static u32 s_nfVtxBad;

static void nf_check_vtx(u32 a, u32 pcw, f32 w1, f32 w2, f32 w3, f32 w4, f32 w5, f32 w6, f32 w7)
{
    u32 w[8];
    w[0] = pcw;
    memcpy(&w[1], &w1, 4);
    memcpy(&w[2], &w2, 4);
    memcpy(&w[3], &w3, 4);
    memcpy(&w[4], &w4, 4);
    memcpy(&w[5], &w5, 4);
    memcpy(&w[6], &w6, 4);
    memcpy(&w[7], &w7, 4);
    if (memcmp(w, g_sq[(a >> 5) & 1], 32) && s_nfVtxBad++ < 4)
        LOG_INFO("[jit] native vertex words differ from the queue's at %08X: %08X %08X / %08X %08X", a, w[0], w[1],
                 g_sq[(a >> 5) & 1][0], g_sq[(a >> 5) & 1][1]);
}

#if defined(_XBOX)
static inline f64 nf_flag(f32 v)
{
    f64 q = (f64)v * v;
    return __fsel(q - s_nfMin2, 0.0, q);
}
#else
static inline f64 nf_flag(f32 v)
{
    f64 q = (f64)v * v;
    return q - s_nfMin2 >= 0.0 ? 0.0 : q;
}
#endif

struct NfIter
{
    u32 r0, r1, r3, r4, r5, r6, r7, r14, t, fpul;
    f32 f0, f1, f2, f3, f4, f5, f6, f7, f11;
    s32 ran;
};
static NfIter s_nfIt;

static u32 s_nfKernelBuf[NF_LOG_MAX * 8];
static u32 nf_ram_room(u32 off, u32 max)
{
    u32 n = (RAM_SIZE - off) / 32, end, b;
    if (n > max) n = max;
    if (!g_mem_code_pages) return n;
    end = off + n * 32;
    for (b = off & ~511u; b < end; b += 512)
        if (g_mem_code_pages[b >> 12] & (1u << ((b >> 9) & 7))) return b > off ? (b - off) / 32 : 0;
    return n;
}

static void nf_kernel_run(int ram, NfK *k, u32 *r0, u32 *r1, u32 *r3, u32 *r4, u32 *r5, u32 *r6, u32 *r7, u32 *r14, u32 *t, u32 *fpul,
                          f32 *f0, f32 *f1, f32 *f2, f32 *f3, f32 *f4, f32 *f5, f32 *f6, f32 *f7, f32 *f11, s32 *ran, int *first)
{
    u32 n = 1u << 16, i, r6Start = *r6, *d;
    if (g_sh4.breakSlice) return;
    if (s_nfDry)
    {
        n = s_nfLogN[0] < NF_LOG_MAX ? NF_LOG_MAX - s_nfLogN[0] : 0;
        d = s_nfKernelBuf;
    }
    else if (ram)
    {
        u32 off = (*r6 + 32) & (RAM_SIZE - 32);
        n = nf_ram_room(off, 512);
        d = (u32 *)(void *)(g_ram + off);
    }
    else d = pvr_ta_vertices8(&n);
    if (!d || !n) return;
    k->r0 = *r0; k->r1 = *r1; k->r3 = *r3; k->r4 = *r4; k->r5 = *r5; k->r6 = *r6; k->r7 = *r7; k->r14 = *r14;
    k->t = *t; k->fpul = *fpul;
    k->f[0] = *f0; k->f[1] = *f1; k->f[2] = *f2; k->f[3] = *f3; k->f[4] = *f4; k->f[5] = *f5; k->f[6] = *f6;
    k->f[7] = *f7; k->f[8] = *f11;
    k->ran = *ran;
    k->limit = g_sh4.cycles;
    k->taLeft = n;
    k->done = 0;
    k->ta = d;
    (ram ? s_nfKernelRam : s_nfKernel)(k);
    if (!k->done) return;
    *r0 = k->r0; *r1 = k->r1; *r3 = k->r3; *r4 = k->r4; *r5 = k->r5; *r6 = k->r6; *r7 = k->r7; *r14 = k->r14;
    *t = k->t; *fpul = k->fpul;
    *f0 = k->f[0]; *f1 = k->f[1]; *f2 = k->f[2]; *f3 = k->f[3]; *f4 = k->f[4]; *f5 = k->f[5]; *f6 = k->f[6];
    *f7 = k->f[7]; *f11 = k->f[8];
    *ran = k->ran;
    *first = 0;
    if (!s_nfDry)
    {
        if (!ram) pvr_ta_vertices8_done(k->done);
        return;
    }
    for (i = 0; i < k->done && s_nfLogN[0] < NF_LOG_MAX; i++)
    {
        NfSend *s = &s_nfLog[0][s_nfLogN[0]++];
        s->addr = r6Start + 32 * (i + 1);
        memcpy(s->w, &d[i * 8], 32);
    }
}

static void native_doa2_strips(u32 pc)
{
    u32 r0 = g_sh4.r[0], r1 = g_sh4.r[1], r2 = g_sh4.r[2], r3 = g_sh4.r[3], r4 = g_sh4.r[4], r5 = g_sh4.r[5];
    u32 r6 = g_sh4.r[6], r7 = g_sh4.r[7], r8 = g_sh4.r[8], r14 = g_sh4.r[14], t = g_sh4.t, fpul = g_sh4.fpul;
    u32 fr15bits = g_sh4.fr[15], sz = 1, stop, o, o2;
    int dn = (g_sh4.fpscr & FPSCR_DN) != 0, first = 1, tk;
    s32 ran = 0;
    f32 f0, f1, f2, f3, f4, f5, f6, f7, f8, f9, f10, f11, f12, f13, f14, f15;
    f32 qw1;
    u32 *q = g_sq[0];
    int taDirect;
    NfIter *it = &s_nfIt;
    const u32 ramMask = RAM_SIZE - 1;
    NfK kk;
    int useKernel = 0, ramKernel = 0;
    f32 sc0 = 1.0f, sc1 = 1.0f, sc2 = 1.0f, sc3 = 1.0f, sc4 = 1.0f, sc5 = 1.0f, sc6 = 1.0f, sc7 = 1.0f, sc8 = 1.0f, sc9 = 1.0f;
    f64 x[16];
    u32 i;
    if ((g_sh4.fpscr & (FPSCR_PR | FPSCR_SZ)) != FPSCR_SZ || (g_sh4.sr & SR_FD) || g_mmu_on)
    {
        g_sh4_jit_native_stats[1]++;
        native_interpret(pc, 0xB8);
        return;
    }
    {
        f32 fr[16];
        memcpy(fr, g_sh4.fr, sizeof(fr));
        f0 = fr[0]; f1 = fr[1]; f2 = fr[2]; f3 = fr[3]; f4 = fr[4]; f5 = fr[5]; f6 = fr[6]; f7 = fr[7];
        f8 = fr[8]; f9 = fr[9]; f10 = fr[10]; f11 = fr[11]; f12 = fr[12]; f13 = fr[13]; f14 = fr[14]; f15 = fr[15];
        memcpy(fr, g_sh4.xf, sizeof(fr));
        for (i = 0; i < 16; i++) x[i] = fr[i];
    }
    qw1 = 0.0f;
    taDirect = !g_mmu_sq_only && ((g_ccn.qacr0 >> 2) & 7) == 4 && ((g_ccn.qacr1 >> 2) & 7) == 4;
    ramKernel = !taDirect && !g_mmu_sq_only && ((g_ccn.qacr0 >> 2) & 7) == 3 && ((g_ccn.qacr1 >> 2) & 7) == 3;
    if ((ramKernel ? s_nfKernelRam : s_nfKernel) && g_sh4_jit_native_kernel && (taDirect || ramKernel))
    {
        kk.r2 = r2;
        kk.r8 = r8;
        kk.c[0] = f8; kk.c[1] = f9; kk.c[2] = f10; kk.c[3] = f12; kk.c[4] = f13; kk.c[5] = f14; kk.c[6] = f15;
        memcpy(kk.x, g_sh4.xf, sizeof(kk.x));
        kk.one = 1.0f;
        kk.zero = 0.0f;
        kk.fmin2 = s_nfMin2;
        kk.ram = g_ram;
        kk.sq = &g_sq[0][0];
        useKernel = 1;
    }
#define NF_CAT2(a, b) a##b
#define NF_CAT(a, b) NF_CAT2(a, b)
#define NF_L(n) NF_CAT(n, NF_SUF)
#define NF_STOP_HERE(at) do { stop = pc + ((at) - 0x8C101BC4u); goto out; } while (0)
#define NF_RETURN() do { stop = g_sh4.pr; goto out; } while (0)
#define NF_SAVE() do { it->r0 = r0; it->r1 = r1; it->r3 = r3; it->r4 = r4; it->r5 = r5; it->r6 = r6; it->r7 = r7; \
        it->r14 = r14; it->t = t; it->fpul = fpul; it->f0 = f0; it->f1 = f1; it->f2 = f2; it->f3 = f3; it->f4 = f4; \
        it->f5 = f5; it->f6 = f6; it->f7 = f7; it->f11 = f11; it->ran = ran; \
        sc0 = sc1 = sc2 = sc3 = sc4 = sc5 = sc6 = sc7 = sc8 = sc9 = 1.0f; } while (0)
#define NF_REDO() do { r0 = it->r0; r1 = it->r1; r3 = it->r3; r4 = it->r4; r5 = it->r5; r6 = it->r6; r7 = it->r7; \
        r14 = it->r14; t = it->t; fpul = it->fpul; f0 = it->f0; f1 = it->f1; f2 = it->f2; f3 = it->f3; f4 = it->f4; \
        f5 = it->f5; f6 = it->f6; f7 = it->f7; f11 = it->f11; \
        ran = it->ran; sz = 1; s_nfRedos++; goto L_BC4_x; } while (0)
#define NF_RAM(off, a, at) do { u32 a_ = (a); if (((a_ ^ 0x0C000000u) & 0x1C000003u) || a_ >= 0xE0000000u) NF_STOP(at); \
        (off) = a_ & ramMask; } while (0)
#define NF_PAIR(fa, fb, a, at) do { u32 c_ = (a); NF_RAM(o, c_, (at)); if ((c_ & 0x03FFFFFCu) == 0x03FFFFFCu) NF_STOP(at); \
        o2 = (o + 4) & ramMask; fa = NF_LOAD(o); fb = NF_LOAD(o2); } while (0)
#define NF_SQ2(a, fa, fb, at) do { u32 b_ = (a) - 8; if ((b_ >> 26) != 0x38 || (b_ & 3)) NF_STOP(at); \
        NF_PUT(&g_sq[(b_ >> 5) & 1][(b_ >> 2) & 7], (fa)); NF_PUT(&g_sq[((b_ + 4) >> 5) & 1][((b_ + 4) >> 2) & 7], (fb)); } while (0)
#define NF_PREF_SEND(a) do { u32 p_ = (a); if ((p_ & 0xFC000000u) == 0xE0000000u) { if (s_nfDry) nf_log(0, p_); else sh4_sq_flush(p_); } \
        else if (((p_ >> 26) & 7) == 3) EMU_PREFETCH(g_ram + (p_ & ramMask & ~31u)); } while (0)
#define NF_SEND_VTX(a) do { u32 v_ = (a), *d_; \
        if (taDirect && !s_nfDry && !(v_ & 0x0380001Fu) && (d_ = pvr_ta_vertex8(r7)) != NULL) { d_[0] = r7; \
            NF_PUT(d_ + 1, qw1); NF_PUT(d_ + 2, f6); NF_PUT(d_ + 3, f7); NF_PUT(d_ + 4, f0); NF_PUT(d_ + 5, f1); \
            NF_PUT(d_ + 6, f2); NF_PUT(d_ + 7, f3); } \
        else { if (s_nfDry && !(v_ & 0x0380001Fu)) nf_check_vtx(v_, r7, qw1, f6, f7, f0, f1, f2, f3); NF_PREF_SEND(v_); } } while (0)
#define NF_FIPR(a0, a1, a2, a3, b0, b1, b2, b3) ((f32)((f64)(a0) * (b0) + (f64)(a1) * (b1) + (f64)(a2) * (b2) + (f64)(a3) * (b3)))
#define NF_SPAN_OK(a, n) (!((((a) ^ 0x0C000000u) & 0x1C000003u)) && (a) < 0xE0000000u && ((a) & 0x03FFFFFFu) <= 0x04000000u - (n))
#define NF_KERNEL() do { if (useKernel && r3 != 1) nf_kernel_run(ramKernel, &kk, &r0, &r1, &r3, &r4, &r5, &r6, &r7, &r14, &t, &fpul, \
        &f0, &f1, &f2, &f3, &f4, &f5, &f6, &f7, &f11, &ran, &first); } while (0)
#define NF_SUF _f
#define NF_EXACT 0
#define NF_CHECK_ITER() do { if (!NF_SPAN_OK(r14, 24) || !NF_SPAN_OK(r4, 20)) NF_REDO(); } while (0)
#define NF_PAIR_H(fa, fb, a, at) do { o = (a) & ramMask; fa = NF_LOAD(o); fb = NF_LOAD((o + 4) & ramMask); } while (0)
#define NF_RAM_H(off, a, at) ((off) = (a) & ramMask)
#define NF_SQ_BEGIN() do { u32 b_ = r6 - 32; if ((b_ >> 26) != 0x38 || (b_ & 31)) NF_REDO(); q = g_sq[(b_ >> 5) & 1]; } while (0)
#define NF_SQ2_W(a, fa, fb, at, k) do { NF_PUT(&q[k], (fa)); NF_PUT(&q[(k) + 1], (fb)); } while (0)
#define NF_SQ_PCW() (q[0] = r7)
#define NF_RES(d, e, s) do { d = (e); NF_CAT(sc, s) = d; } while (0)
#define NF_SCREEN() do { if (dn && ((nf_flag(sc0) + nf_flag(sc1)) + (nf_flag(sc2) + nf_flag(sc3)) + \
            ((nf_flag(sc4) + nf_flag(sc5)) + (nf_flag(sc6) + nf_flag(sc7))) + (nf_flag(sc8) + nf_flag(sc9))) != 0.0) \
            NF_REDO(); } while (0)
#define NF_STOP(at) do { NF_SCREEN(); NF_STOP_HERE(at); } while (0)
#define NF_PREF_MID(a) do { u32 p_ = (a); if ((p_ & 0xFC000000u) == 0xE0000000u) NF_REDO(); \
        if (((p_ >> 26) & 7) == 3) EMU_PREFETCH(g_ram + (p_ & ramMask & ~31u)); } while (0)
#include "sh4_native_doa2.inc"
#undef NF_SUF
#undef NF_EXACT
#undef NF_RES
#undef NF_SCREEN
#undef NF_STOP
#undef NF_PREF_MID
#undef NF_CHECK_ITER
#undef NF_PAIR_H
#undef NF_RAM_H
#undef NF_SQ_BEGIN
#undef NF_SQ2_W
#undef NF_SQ_PCW
#define NF_SUF _x
#define NF_EXACT 1
#define NF_CHECK_ITER() do { } while (0)
#define NF_PAIR_H(fa, fb, a, at) NF_PAIR(fa, fb, a, at)
#define NF_RAM_H(off, a, at) NF_RAM(off, a, at)
#define NF_SQ_BEGIN() do { } while (0)
#define NF_SQ2_W(a, fa, fb, at, k) NF_SQ2(a, fa, fb, at)
#define NF_SQ_PCW() (g_sq[(r6 >> 5) & 1][(r6 >> 2) & 7] = r7)
#define NF_RES(d, e, s) do { d = (e); if (dn) d = nf_dn(d); } while (0)
#define NF_SCREEN() do { } while (0)
#define NF_STOP(at) NF_STOP_HERE(at)
#define NF_PREF_MID(a) NF_PREF_SEND(a)
#include "sh4_native_doa2.inc"
#undef NF_SUF
#undef NF_EXACT
#undef NF_RES
#undef NF_SCREEN
#undef NF_STOP
#undef NF_PREF_MID
#undef NF_CHECK_ITER
#undef NF_PAIR_H
#undef NF_RAM_H
#undef NF_SQ_BEGIN
#undef NF_SQ2_W
#undef NF_SQ_PCW
#undef NF_SPAN_OK
#undef NF_CAT2
#undef NF_CAT
#undef NF_L
#undef NF_STOP_HERE
#undef NF_RETURN
#undef NF_SAVE
#undef NF_REDO
#undef NF_KERNEL
#undef NF_RAM
#undef NF_PAIR
#undef NF_SQ2
#undef NF_PREF_SEND
#undef NF_SEND_VTX
#undef NF_FIPR
out:
    if (stop == pc && !ran)
    {
        g_sh4_jit_native_stats[1]++;
        native_interpret(pc, 0xB8);
        return;
    }
    g_sh4.r[0] = r0; g_sh4.r[1] = r1; g_sh4.r[3] = r3; g_sh4.r[4] = r4; g_sh4.r[5] = r5;
    g_sh4.r[6] = r6; g_sh4.r[7] = r7; g_sh4.r[14] = r14;
    g_sh4.t = t;
    g_sh4.fpul = fpul;
    NF_PUT(&g_sh4.fr[0], f0); NF_PUT(&g_sh4.fr[1], f1); NF_PUT(&g_sh4.fr[2], f2); NF_PUT(&g_sh4.fr[3], f3);
    NF_PUT(&g_sh4.fr[4], f4); NF_PUT(&g_sh4.fr[5], f5); NF_PUT(&g_sh4.fr[6], f6); NF_PUT(&g_sh4.fr[7], f7);
    NF_PUT(&g_sh4.fr[11], f11);
    (void)f8; (void)f9; (void)f10; (void)f12; (void)f13; (void)f14;
    if (!sz) sh4_set_fpscr(g_sh4.fpscr & ~FPSCR_SZ);
    g_sh4.pc = stop;
    g_sh4.cycles -= ran;
    g_sh4_jit_native_stats[0]++;
}

static const NativeLoop s_nativeLoops[] = {
    { "Windows CE Direct3D clip codes", 30, s_wceD3dClip, 0x3C, native_wce_clip, 1, 0 },
    { "Dead or Alive 2 vertex strips", 92, s_doa2Strips, 0xB8, native_doa2_strips, 0, 1 },
};

static const NativeLoop *native_at(u32 off, int mmu)
{
    u32 k, i;
    if (!g_sh4_jit_native) return NULL;
    for (k = 0; k < sizeof(s_nativeLoops) / sizeof(s_nativeLoops[0]); k++)
    {
        const NativeLoop *l = &s_nativeLoops[k];
        if (l->mmu != mmu || off + l->count * 2 > RAM_SIZE || buf_r16(g_ram, off) != l->code[0]) continue;
        for (i = 1; i < l->count && buf_r16(g_ram, off + i * 2) == l->code[i]; i++) {}
        if (i == l->count) return l;
    }
    return NULL;
}

static void native_check_steps(u32 pc, const NativeLoop *l)
{
    Sh4Ctx before, after;
    u32 sqBefore[2][8], sqAfter[2][8], fallbacks = g_sh4_jit_native_stats[1], k, n;
    s32 ran;
    int bad = 0;
    g_sh4.pc = pc;
    before = g_sh4;
    if (!s_nfLog[0])
    {
        s_nfLog[0] = (NfSend *)calloc(NF_LOG_MAX, sizeof(NfSend));
        s_nfLog[1] = (NfSend *)calloc(NF_LOG_MAX, sizeof(NfSend));
    }
    memcpy(sqBefore, g_sq, sizeof(sqBefore));
    s_nfLogN[0] = s_nfLogN[1] = 0;
    s_nfDry = 1;
    l->fn(pc);
    s_nfDry = 0;
    if (g_sh4_jit_native_stats[1] != fallbacks) return;
    after = g_sh4;
    memcpy(sqAfter, g_sq, sizeof(sqAfter));
    ran = before.cycles - after.cycles;
    g_sh4 = before;
    memcpy(g_sq, sqBefore, sizeof(sqBefore));
    g_sq_flush_hook = nf_sq_hook;
    g_sh4_irq_hold = 1;
    for (k = 0; g_sh4.cycles > after.cycles && k < (1u << 20); k++) sh4_step();
    g_sh4_irq_hold = 0;
    g_sq_flush_hook = NULL;
    g_sh4_jit_native_stats[2]++;
    if (memcmp(g_sh4.r, after.r, sizeof(g_sh4.r)) || memcmp(g_sh4.fr, after.fr, sizeof(g_sh4.fr)) ||
        memcmp(g_sh4.xf, after.xf, sizeof(g_sh4.xf)) || g_sh4.t != after.t || g_sh4.pc != after.pc ||
        g_sh4.fpul != after.fpul || g_sh4.fpscr != after.fpscr || memcmp(g_sq, sqAfter, sizeof(sqAfter)))
        bad = 1;
    n = s_nfLogN[0] < NF_LOG_MAX ? s_nfLogN[0] : NF_LOG_MAX;
    if (s_nfLogN[0] != s_nfLogN[1]) bad = 1;
    for (k = 0; k < n && !bad; k++)
        if (s_nfLog[0][k].addr != s_nfLog[1][k].addr || memcmp(s_nfLog[0][k].w, s_nfLog[1][k].w, 32)) bad = 1;
    if (bad)
    {
        g_sh4_jit_native_stats[3]++;
        LOG_INFO("[jit] native %s at %08X differs after %d instructions: pc %08X/%08X t %u/%u fpul %08X/%08X fpscr %08X/%08X sends %u/%u",
                 l->name, pc, ran, after.pc, g_sh4.pc, after.t, g_sh4.t, after.fpul, g_sh4.fpul, after.fpscr, g_sh4.fpscr,
                 s_nfLogN[0], s_nfLogN[1]);
        for (k = 0; k < 16; k++)
            if (g_sh4.r[k] != after.r[k] || g_sh4.fr[k] != after.fr[k])
                LOG_INFO("[jit]   r%u %08X/%08X fr%u %08X/%08X", k, after.r[k], g_sh4.r[k], k, after.fr[k], g_sh4.fr[k]);
        for (k = 0; k < n; k++)
            if (s_nfLog[0][k].addr != s_nfLog[1][k].addr || memcmp(s_nfLog[0][k].w, s_nfLog[1][k].w, 32))
            {
                u32 w;
                LOG_INFO("[jit]   send %u: %08X/%08X", k, s_nfLog[0][k].addr, s_nfLog[1][k].addr);
                for (w = 0; w < 8; w++) LOG_INFO("[jit]     w%u %08X/%08X", w, s_nfLog[0][k].w[w], s_nfLog[1][k].w[w]);
                break;
            }
    }
}

void sh4_jit_native_call(u32 pc, const void *loop)
{
    const NativeLoop *l = (const NativeLoop *)loop;
    Sh4Ctx before, after;
    if (!g_sh4_jit_native_check)
    {
        l->fn(pc);
        return;
    }
    if (l->steps)
    {
        native_check_steps(pc, l);
        return;
    }
    before = g_sh4;
    l->fn(pc);
    after = g_sh4;
    g_sh4 = before;
    native_interpret(pc, l->exitRel);
    g_sh4_jit_native_stats[2]++;
    if (memcmp(g_sh4.r, after.r, sizeof(g_sh4.r)) || memcmp(g_sh4.fr, after.fr, sizeof(g_sh4.fr)) || g_sh4.t != after.t ||
        g_sh4.pc != after.pc)
    {
        u32 k;
        g_sh4_jit_native_stats[3]++;
        LOG_INFO("[jit] native %s at %08X differs: pc %08X/%08X t %u/%u", l->name, pc, after.pc, g_sh4.pc, after.t, g_sh4.t);
        for (k = 0; k < 16; k++)
            if (g_sh4.r[k] != after.r[k] || g_sh4.fr[k] != after.fr[k])
                LOG_INFO("[jit]   r%u %08X/%08X fr%u %08X/%08X", k, after.r[k], g_sh4.r[k], k, after.fr[k], g_sh4.fr[k]);
    }
}

static u32 s_litFirstOut, s_litCountOut;
static u32 compile_at(u32 off, u32 pc, u32 fpMode, int tier2)
{
    PpcCode c;
    if (g_sh4_jit_mark_blocks) g_sh4_jit_phase = SH4_PHASE_COMPILE;
    Sh4JitGenInfo info;
    Sh4JitGenOut out;
    u32 n, ops[SH4_JIT_MAX_INSNS2], endsWithBranch, words;
    u32 startPos, startLink, a, end, max = tier2 ? SH4_JIT_MAX_INSNS2 : SH4_JIT_MAX_INSNS, sites, attempt, k;
    JitBlock *b;
    off &= RAM_SIZE - 1;
    if (s_memWords - (s_pairEnd > s_pos ? s_pairEnd : s_pos) < max * 96 + 256 + HOT_WORDS + COLD_WORDS ||
        s_blockCount >= MAX_BLOCKS)
        sh4_jit_flush();
    n = (fpMode & MMU_MODE) ? scan_block_mmu(off, pc, ops, &endsWithBranch, max)
        : tier2             ? scan_region(off, ops, &endsWithBranch, max)
                            : scan_block(off, ops, &endsWithBranch, max);
    if (!n) return 0;
    memset(&info, 0, sizeof(info));
    info.fpMode = fpMode & ~(MMU_MODE | MMU_MD);
    info.pure = is_pure(pc, ops, n, endsWithBranch);
    info.link = g_sh4_jit_block_hook == NULL;
    if (fpMode & MMU_MODE)
    {
        info.mmu = 1;
        info.md = (fpMode & MMU_MD) != 0;
        info.physStart = off;
        info.linkMmu = fpMode & (MMU_MODE | MMU_MD);
        info.fpAny = 1;
        for (k = 0; k < n && info.fpAny; k++)
            if (sh4_jit_is_fpu_op((u16)ops[k])) info.fpAny = 0;
        if (info.fpAny && endsWithBranch && sh4_jit_has_delay_slot((u16)ops[n - 1]) &&
            sh4_jit_is_fpu_op(buf_r16(g_ram, (off + n * 2) & (RAM_SIZE - 1))))
            info.fpAny = 0;
        if (info.fpAny) fpMode = sh4_jit_any_key(fpMode);
    }
    if (!tier2) lib_wait_check(off);
    if ((fpMode & MMU_MODE) && !tier2)
    {
        u32 r = rev_take(off, pc, fpMode, n * 2 + 2);
        if (r) return r;
    }
    info.libPoll = LIBPOLL_BIT(off) != 0;
    if (!tier2)
    {
        const NativeLoop *l = native_at(off, (fpMode & MMU_MODE) != 0);
        if (l)
        {
            static u32 s_nativeSeen;
            if (!(s_nativeSeen & (1u << (l - s_nativeLoops)))) LOG_INFO("[jit] native %s at %08X", l->name, pc);
            s_nativeSeen |= 1u << (l - s_nativeLoops);
            info.native = l;
            info.fpAny = 0;
        }
    }
    info.exit = s_exit;
    info.tier2 = tier2;
    info.busy = BUSY_BIT(off) != 0;
    for (a = 0; a < 16; a++)
    {
        if ((g_sh4.r[a] >> 26) == 0x38) info.sqRegs |= 1u << a;
        if ((g_sh4.r[a] >> 26) == 0x1F && sh4_ocram_simple()) info.ocRegs |= 1u << a;
        if (((g_sh4.r[a] >> 26) & 7) == 3 && (g_sh4.r[a] & 0x03FFFFFFu) >= RAM_SIZE) info.mirror = 1;
    }
    startLink = s_linkCount;
    sites = s_fastCount;
    {
        u32 capFirst = s_litPoolN;
        s_litCapture = (fpMode & MMU_MODE) && !tier2 ? 1 : 0;
    for (attempt = g_sh4_jit_split ? 0 : 2;; attempt++)
    {
        if (attempt == 0 && s_hotEnd <= s_pos) continue;
        if (s_litCapture) s_litPoolN = capFirst;
        if (attempt == 1)
            new_pair();
        else if (attempt == 2 && g_sh4_jit_split)
            s_pos = s_pairEnd > s_pos ? s_pairEnd : s_pos;
        startPos = s_pos;
        startLink = s_linkCount;
        c.buf = s_mem + s_pos;
        c.pos = 0;
        c.overflow = 0;
        if (attempt < 2)
        {
            c.cap = s_hotEnd > s_pos ? s_hotEnd - s_pos : 0;
            info.coldPos = s_coldPos - s_pos;
            info.coldCap = s_pairEnd - s_pos;
            memcpy(info.nearRefill, s_nearRefill, sizeof(info.nearRefill));
        }
        else
        {
            c.cap = s_memWords - s_pos;
            info.coldPos = info.coldCap = 0;
            memset(info.nearRefill, 0, sizeof(info.nearRefill));
        }
        memset(&out, 0, sizeof(out));
        info.out = &out;
        info.dry = 0;
        info.initDirty = info.initDirtyFr = 0;
        if (tier2)
        {
            info.dry = 1;
            sh4_jit_gen_block(&c, pc, ops, n, endsWithBranch, &info);
            s_fastCount = sites;
            if (!c.overflow && !out.loops) return 0;
            if (!c.overflow)
            {
                info.dry = 0;
                info.initDirty = out.loopDirty;
                info.initDirtyFr = out.loopDirtyFr;
                memset(&out, 0, sizeof(out));
                c.pos = 0;
                sh4_jit_gen_block(&c, pc, ops, n, endsWithBranch, &info);
            }
        }
        else
            sh4_jit_gen_block(&c, pc, ops, n, endsWithBranch, &info);
        if (!c.overflow) break;
        s_fastCount = sites;
        for (k = startLink; k < s_linkCount; k++) s_links[k].target = s_links[k].savedTarget = DEAD_TARGET;
        if (attempt >= 2)
        {
            s_litCapture = 0;
            return 0;
        }
    }
        s_litFirstOut = capFirst;
        s_litCountOut = s_litCapture == 1 ? s_litPoolN - capFirst : 0xFFFFu;
        s_litCapture = 0;
    }
    if (tier2)
    {
        s_stats.tier2Blocks++;
        if (out.loops) s_stats.tier2Loops++;
        if (g_sh4_jit_tier2_log)
            LOG_INFO("[jit] second tier %08X: %u instructions, %u words%s", pc, n, c.pos, out.loops ? ", loop" : "");
    }
    words = c.pos;
    s_pos += words;
    if (s_flush) s_flush(s_mem + startPos, words * 4);
    if (attempt < 2)
    {
        if (out.coldEnd > info.coldPos)
        {
            if (s_flush) s_flush(s_mem + s_coldPos, (startPos + out.coldEnd - s_coldPos) * 4);
            s_coldPos = startPos + out.coldEnd;
        }
    }
    else if (g_sh4_jit_split)
        s_hotEnd = s_coldPos = s_pairEnd = s_pos;

    b = &s_blocks[s_blockCount];
    b->pc = pc;
    b->off = off;
    b->code = s_mem + startPos;
    b->words = words;
    b->pure = info.pure;
    b->headPure = info.pure || is_head_pure(ops, n);
    b->fpMode = fpMode;
    b->nextVersion = RB(off) && s_blocks[RB(off) - 1].pc == pc ? RB(off) : 0;
    b->firstLink = startLink;
    b->endLink = s_linkCount;
    b->len = n * 2 + 2;
    b->litFirst = s_litFirstOut;
    b->litCount = s_litCountOut;
    b->idleFails = 0;
    b->idleHit = 0;
    b->countdown = 0;
    b->cdHold = b->cdBack = 0;
    b->cdReg = -1;
    b->cdOff = CD_NO_COPY;
    b->cdTurn = 0;
    b->writeTurns = 0;
    b->promoted = 0;
    b->samples = 0;
    b->tier2 = (u16)tier2;
    s_blockCount++;
    {
        u32 *page = rb_page(off >> 12);
        if (page) page[(off & 4095u) >> 1] = s_blockCount;
    }
    jcache_clear_off(off);
    end = off + n * 2 + 2;
    for (a = off & ~511u; a < end && a < RAM_SIZE; a += 512)
    {
        u8 bit = (u8)(1u << ((a >> 9) & 7));
        if (!(s_pages[a >> 12] & bit))
        {
            s_pages[a >> 12] |= bit;
            sh4_mmu_code_changed(a & ~4095u);
        }
    }
    mark_code(off, n * 2 + 2);
    mark_insns(off, n * 2 + 2);
    if (((end - 1) >> 12) != (off >> 12)) s_spills[off >> 12] = 1;
    link_resolve(b);
    s_stats.blocksCompiled++;
    s_stats.codeBytes = (s_pairEnd > s_pos ? s_pairEnd : s_pos) * 4;
    return s_blockCount;
}

static u32 compile_ex(u32 pc, u32 fpMode, int tier2)
{
    return compile_at(pc & (RAM_SIZE - 1), pc, fpMode, tier2);
}

static u32 compile(u32 pc)
{
    return compile_ex(pc, g_sh4.fpscr & FP_MODE_MASK, 0);
}

#define TIER2_SAMPLES 16

static u32 branch_target(u16 op, u32 pc)
{
    u32 top = op >> 8;
    if (top == 0x89 || top == 0x8B || top == 0x8D || top == 0x8F) return pc + 4 + (u32)((s32)(s8)(op & 0xFF) * 2);
    if ((op >> 12) == 0xA)
    {
        s32 d = op & 0xFFF;
        if (d & 0x800) d -= 0x1000;
        return pc + 4 + (u32)(d * 2);
    }
    return 0;
}

static u32 loop_head(u32 pc)
{
    u32 ops[SH4_JIT_MAX_INSNS2], n, ends, head, last;
    n = scan_region(pc & (RAM_SIZE - 1), ops, &ends, SH4_JIT_MAX_INSNS2);
    if (!ends) return pc;
    head = branch_target((u16)ops[n - 1], pc + (n - 1) * 2);
    if (!head || head > pc || pc - head > 256) return pc;
    if (head == pc) return pc;
    n = scan_region(head & (RAM_SIZE - 1), ops, &ends, SH4_JIT_MAX_INSNS2);
    last = head + (n - 1) * 2;
    return ends && branch_target((u16)ops[n - 1], last) == head && last >= pc ? head : pc;
}

static void replace_block(u32 oldIdx, u32 newIdx)
{
    JitBlock *o = &s_blocks[oldIdx - 1], *nb = &s_blocks[newIdx - 1];
    u32 *prev = &nb->nextVersion, k;
    while (*prev && *prev != oldIdx) prev = &s_blocks[*prev - 1].nextVersion;
    if (*prev == oldIdx) *prev = o->nextVersion;
    for (k = o->firstLink; k < o->endLink; k++) s_links[k].target = DEAD_TARGET;
    o->endLink = o->firstLink;
    o->tier2 = 1;
    patch_branch(o->code, nb->code);
}

static u32 tier2_compile(u32 idx, u32 pc)
{
    u32 mode = s_blocks[idx - 1].fpMode, head, oldIdx, newIdx, flushes = (u32)s_stats.flushes;
    s_blocks[idx - 1].tier2 = 1;
    head = loop_head(pc);
    if (LIBWAIT_BIT(head & (RAM_SIZE - 1)) || LIBWAIT_BIT(pc & (RAM_SIZE - 1))) return idx;
    if (native_at(head & (RAM_SIZE - 1), 0) || native_at(pc & (RAM_SIZE - 1), 0)) return idx;
    oldIdx = find_block(head, mode);
    if (oldIdx && s_blocks[oldIdx - 1].tier2 && oldIdx != idx) return idx;
    newIdx = compile_ex(head, mode, 1);
    if ((u32)s_stats.flushes != flushes) return find_block(pc, mode);
    if (!newIdx) return idx;
    if (oldIdx) replace_block(oldIdx, newIdx);
    return head == pc ? newIdx : idx;
}

static void run_reference_block(const u32 *ops, u32 n, u32 endsWithBranch, int mmu)
{
    u32 i, last = ops[n - 1];
    int slot = endsWithBranch && sh4_jit_has_delay_slot((u16)last) && last != 0x002B;
    g_sh4.cycles -= (s32)(n + slot);
    for (i = 0; i < n; i++)
    {
        u16 op = (u16)ops[i];
        u32 next, oldSr = g_sh4.sr;
        int side = i + 1 < n || !endsWithBranch ? sh4_jit_side_exit(op) : 0;
        g_sh4.pc += 2;
        next = g_sh4.pc + (side == 2 ? 2 : 0);
        if (i == n - 1 && slot) g_sh4.cycles++;
        if (mmu)
        {
            if (sh4_jit_mmu_op(op, g_sh4.pc - 2))
            {
                if (side == 2) g_sh4.cycles++;
                return;
            }
        }
        else
            g_sh4_ops[op](op);
        if (mmu && (op & 0xF0FF) == 0x400E && ((g_sh4.sr ^ oldSr) & SR_MD))
        {
            g_sh4.cycles += (s32)(n - 1 - i + slot);
            return;
        }
        if (side)
        {
            if (side == 2)
            {
                g_sh4.cycles++;
                i++;
            }
            if (g_sh4.pc != next)
            {
                u32 t = sh4_jit_skip_target(ops, i + 1 - side, n);
                if (t)
                {
                    g_sh4.cycles += (s32)(t - i - 1);
                    i = t - 1;
                    continue;
                }
                g_sh4.cycles += (s32)(n - 1 - i + slot);
                return;
            }
        }
    }
}

static int s_running;
#define TAKEN_CYCLES jitTemp[3]

s32 sh4_jit_cycles_left(void)
{
    return g_sh4.cycles + (s32)g_sh4.TAKEN_CYCLES;
}

void sh4_jit_stop_chain(void)
{
    if (s_running && g_sh4.cycles > 0)
    {
        g_sh4.TAKEN_CYCLES += (u32)g_sh4.cycles;
        g_sh4.cycles = 0;
    }
}

void sh4_jit_run(s32 cycles)
{
    g_sh4.jitRam = g_ram;
    g_sh4.jitFloatMin = 1.17549435e-38f;
    g_sh4.jitFloatMin2 = (f64)1.17549435e-38f * (f64)1.17549435e-38f;
    g_sh4.jitFloatZero = 0.0f;
    g_sh4.jitFloatOne = 1.0f;
    g_sh4.jitCode = s_codeBits;
    g_sh4.cycles = cycles;
    g_sh4.TAKEN_CYCLES = 0;
    g_sh4.jitAsidTag = g_ccn.pteh << 24;
    g_sh4.jitSqKey = (g_ccn.mmucr & 0x200u) ? ~0u : 0x38u;
    g_sh4.jitSq = &g_sq[0][0];
    s_stats.slices++;
    g_sh4_break = 0;
    s_running = 1;
    if (g_sh4_jit_mark_blocks) g_sh4_jit_phase = SH4_PHASE_DISPATCH;
    s_idlePc = 0;
    if (g_sh4_irq_ready) sh4_irq_check();
    for (;;)
    {
        u32 pc, off, mode, idx = 0, ops[SH4_JIT_MAX_INSNS], n = 0, ends = 0;
        if (g_sh4.jitWhy)
        {
            if (g_sh4.jitWhy < 11) g_sh4_jit_exit_fail[g_sh4.jitWhy]++;
            if (g_sh4.jitWhy == 6 && !(g_sh4_jit_exit_fail[6] & 1023))
                LOG_INFO("[jit] lookup to %08X wanted mode %08X, found %08X (block's first version %08X)", g_sh4.jitWhyKey[2],
                         g_sh4.jitWhyKey[0], g_sh4.jitWhyKey[1], mode_of_first(g_sh4.jitWhyKey[2]));
            g_sh4.jitWhy = 0;
        }
        if (g_sh4.TAKEN_CYCLES)
        {
            g_sh4_jit_lookup_why[5]++;
            g_sh4.cycles += (s32)g_sh4.TAKEN_CYCLES;
            g_sh4.TAKEN_CYCLES = 0;
        }
        if (g_sh4.cycles <= 0 || g_sh4_break) break;
        pc = g_sh4.pc;
        int pure;
        if (g_sh4.sleeping)
        {
            g_sh4.cycles = 0;
            g_sh4_idle = 1;
            break;
        }
        off = pc;
        mode = g_sh4.fpscr & FP_MODE_MASK;
        if (g_mmu_on)
        {
            int mapped;
            if (g_sh4_jit_dispatch_hook && g_sh4_irq_ready) g_sh4_jit_lookup_why[6]++;
            if (g_sh4_jit_dispatch_hook && pc < 0x80000000u)
                lookup_why(pc, mode | MMU_MODE | (g_sh4.sr & SR_MD ? MMU_MD : 0));
            mapped = 0;
            if (!(pc & 1) && !(pc >= 0x80000000u && !(g_sh4.sr & SR_MD)))
            {
                off = sh4_mmu_peek(pc, &mapped);
                if (!mapped && sh4_mmu_fetch_refill(pc))
                {
                    off = sh4_mmu_peek(pc, &mapped);
                    if (g_sh4_jit_dispatch_hook) g_sh4_jit_lookup_why[7]++;
                }
            }
            if (!mapped)
            {
                sh4_step();
                s_stats.interpSteps++;
                continue;
            }
            mode |= MMU_MODE | (g_sh4.sr & SR_MD ? MMU_MD : 0);
        }
        if ((off & 0x1C000000u) != 0x0C000000u)
        {
            if (g_machine == MACHINE_ATOMISWAVE && g_sh4_jit_idle_skip && !g_sh4_irq_ready && s_romPrevPc == pc + 4 &&
                rom_poll_loop(pc))
            {
                s_romPrevPc = ~0u;
                s_stats.idleSkips++;
                g_sh4_idle = 1;
                g_sh4.cycles = 0;
                break;
            }
            s_romPrevPc = pc;
            sh4_step();
            s_stats.interpSteps++;
            s_idlePc = 0;
            continue;
        }
        if (g_sh4_jit_block_hook) g_sh4_jit_block_hook(pc);
        if (g_sh4_jit_dispatch_hook) g_sh4_jit_dispatch_hook(pc);
        if (s_reference)
        {
            n = (mode & MMU_MODE) ? scan_block_mmu(off & (RAM_SIZE - 1), pc, ops, &ends, SH4_JIT_MAX_INSNS)
                                  : scan_block(off & (RAM_SIZE - 1), ops, &ends, SH4_JIT_MAX_INSNS);
            if (!n)
            {
                sh4_step();
                s_stats.interpSteps++;
                s_idlePc = 0;
                continue;
            }
            pure = is_pure(pc, ops, n, ends);
        }
        else
        {
            idx = find_block_at(off, pc, mode);
            if (!idx) idx = compile_at(off, pc, mode, 0);
            if (!idx)
            {
                sh4_step();
                s_stats.interpSteps++;
                s_idlePc = 0;
                continue;
            }
            if (g_sh4_jit_tier2 && !(mode & MMU_MODE) && !s_blocks[idx - 1].tier2 && ++s_blocks[idx - 1].samples >= TIER2_SAMPLES)
            {
                idx = tier2_compile(idx, pc);
                if (!idx) idx = compile(pc);
                if (!idx)
                {
                    sh4_step();
                    s_stats.interpSteps++;
                    s_idlePc = 0;
                    continue;
                }
            }
            pure = s_blocks[idx - 1].headPure;
        }
        if (LIBWAIT_BIT(off & (RAM_SIZE - 1)) && !(mode & MMU_MODE) && g_sh4_jit_idle_skip)
        {
            u64 now = sched_now_exact();
            int idle = pc == s_libPc && now - s_libTurn < LIB_TURN_CYCLES && !g_sh4_irq_ready;
            s_libPc = pc;
            s_libTurn = now;
            if (idle)
            {
                s_stats.idleSkips++;
                g_sh4_idle = 1;
                g_sh4.cycles = 0;
                break;
            }
        }
        if (g_sh4.jitWrote)
        {
            g_sh4.jitWrote = 0;
            s_idleWrote = 1;
            if (idx)
            {
                JitBlock *b = &s_blocks[idx - 1];
                if (idle_detect(pc, mode) && ++b->writeTurns >= BUSY_FAILS && !b->idleHit && !b->promoted && b->countdown != 1 &&
                    b->countdown != 3 && (b->countdown == 2 || b->writeTurns >= 4 * BUSY_FAILS))
                {
                    b->promoted = 1;
                    promote_head(pc);
                }
            }
        }
        else if (idx)
            s_blocks[idx - 1].writeTurns = 0;
        if (!idle_detect(pc, mode))
            s_idlePc = 0;
        else if (pc == s_idlePc && s_idleWrote && (mode & MMU_MODE) && !(untranslated(pc) && untranslated(g_sh4.r[15])))
            s_idlePc = 0;
        else if (pc == s_idlePc && g_sh4_jit_idle_skip && s_idleWrote)
        {
            int k = g_sh4_irq_ready ? -1 : countdown_reg(s_idleState), v = -1;
            JitBlock *b = idx ? &s_blocks[idx - 1] : NULL;
            int each = g_sh4_jit_countdown_pc != 0;
            if (each && pc != g_sh4_jit_countdown_pc)
                ;
            else if (k >= 0 && b && b->countdown != 2 && g_sh4_jit_countdown_skip && each && b->cdHold)
                b->cdHold--;
            else if (k >= 0 && b && b->countdown != 2 && g_sh4_jit_countdown_skip)
            {
                s16 cdOff = CD_NO_COPY;
                u16 cdTurn = 0;
                int known = b->countdown == 1;
                if (!known)
                {
                    if ((v = countdown_verify(pc, k, &cdOff, &cdTurn, CD_WINDOW)) == 1)
                    {
                        b->cdReg = (s8)k;
                        b->cdOff = cdOff;
                        b->cdTurn = cdTurn;
                    }
                }
                else if (each && (v = countdown_verify(pc, k, &cdOff, &cdTurn, CD_WINDOW_TURN)) == 1 &&
                         (cdTurn != b->cdTurn || k != b->cdReg))
                    v = 0;
                if (v == 1 || (known && !each))
                {
                    if (known && b->cdReg != k) b->cdTurn = 0;
                    b->countdown = 1;
                    b->idleHit = 1;
                    b->cdBack = 0;
                    countdown_skip(b);
                    s_stats.idleSkips++;
                    g_sh4_idle = 1;
                    g_sh4.cycles = 0;
                    break;
                }
                if (v == 0)
                {
                    if (!each)
                        b->countdown = 2;
                    else
                    {
                        if (!known) b->countdown = 3;
                        b->cdBack = b->cdBack ? (u16)(b->cdBack * 2 > CD_HOLD_MAX ? CD_HOLD_MAX : b->cdBack * 2) : 1;
                        b->cdHold = b->cdBack;
                    }
                }
                s_idlePc = 0;
                continue;
            }
            s_idlePc = 0;
        }
        else if (pc == s_idlePc && g_sh4_jit_idle_skip)
        {
            if (!g_sh4_irq_ready && memcmp(s_idleState, &g_sh4, sizeof(g_sh4.r)) == 0 &&
                memcmp(s_idleState, &g_sh4, IDLE_STATE_SIZE) == 0)
            {
                if (idx) s_blocks[idx - 1].idleHit = 1;
                s_stats.idleSkips++;
                g_sh4_idle = 1;
                g_sh4.cycles = 0;
                break;
            }
            if (idx && !g_sh4_irq_ready)
            {
                JitBlock *b = &s_blocks[idx - 1];
                if (!b->idleHit && ++b->idleFails >= BUSY_FAILS && !b->promoted)
                {
                    b->promoted = 1;
                    promote_head(pc);
                }
            }
            s_idlePc = 0;
            s_idleWait = IDLE_RETRY;
        }
        if (!idle_detect(pc, mode))
            ;
        else if (s_idleWait) s_idleWait--;
        else if (pure && (!s_idlePc || s_idleBlocks > IDLE_MAX_BLOCKS ||
                          (pc != s_idlePc && LOOP_BIT(pc & (RAM_SIZE - 1)) && !LOOP_BIT(s_idlePc & (RAM_SIZE - 1)))))
        {
            s_idlePc = pc;
            s_idleBlocks = 0;
            s_idleWrote = 0;
            memcpy(s_idleState, &g_sh4, IDLE_STATE_SIZE);
        }
        if (s_reference)
        {
            run_reference_block(ops, n, ends, (mode & MMU_MODE) != 0);
            if (!pure) g_sh4.jitWrote = 1;
        }
        else
        {
#if defined(_XBOX)
            __try
            {
                if (g_sh4_jit_mark_blocks) g_sh4_jit_phase = SH4_PHASE_CODE;
                s_enter(s_blocks[idx - 1].code);
            }
            __except (fast_filter(GetExceptionInformation()))
            {
            }
            if (g_sh4_jit_mark_blocks) g_sh4_jit_phase = SH4_PHASE_DISPATCH;
#else
            s_enter(s_blocks[idx - 1].code);
#endif
        }
        s_stats.blocksRun++;
        s_idleBlocks++;
        if (g_sh4_irq_ready && sh4_irq_check()) s_idlePc = 0;
    }
    s_running = 0;
}

int sh4_jit_machine_changed(void)
{
    if (!s_mem) return 0;
    return sh4_jit_init(s_mem, s_memWords * 4, s_flush);
}

int sh4_jit_init(void *execMem, u32 size, void (*flushIcache)(void *addr, u32 len))
{
#if SH4_JIT_CAN_RUN
    PpcCode c;
    u32 *enter;
    if (!execMem || size < (1u << 20)) return -1;
    jcache_clear();
    s_mem = (u32 *)execMem;
    s_memWords = size / 4;
    s_flush = flushIcache;
    if (jit_size_tables() != 0) return -1;
    if (!s_blocks) s_blocks = (JitBlock *)mem_big_alloc(MAX_BLOCKS * (u32)sizeof(JitBlock));
    if (!s_links) s_links = (LinkSite *)mem_big_alloc(MAX_LINKS * (u32)sizeof(LinkSite));
    if (!s_fast) s_fast = (FastSite *)mem_big_alloc(MAX_FAST_SITES * (u32)sizeof(FastSite));
#if defined(SH4_JIT_ABI_ELFV1)
    if (!s_segvInstalled)
    {
        struct sigaction sa;
        s_segvInstalled = 1;
        memset(&sa, 0, sizeof(sa));
        sa.sa_sigaction = fast_sigsegv;
        sa.sa_flags = SA_SIGINFO;
        sigaction(SIGSEGV, &sa, &s_oldSegv);
    }
#endif
    if (!s_blocks || !s_links) return -1;
    c.buf = s_mem;
    c.pos = 0;
    c.cap = s_memWords;
    c.overflow = 0;
    if (sh4_jit_gen_trampoline(&c, &enter, &s_exit) != 0) return -1;
    {
        u32 *kernel, ram;
        s_nfKernel = s_nfKernelRam = NULL;
        for (ram = 0; ram < 2; ram++)
        {
            u32 at = c.pos;
            NfKernelFn *fn = ram ? &s_nfKernelRam : &s_nfKernel;
            if (sh4_jit_gen_doa2_kernel(&c, &kernel, (int)ram) != 0) continue;
            LOG_INFO("[jit] Dead or Alive 2 vertex kernel%s: %u words", ram ? " (to RAM)" : "", c.pos - at);
#if defined(SH4_JIT_ABI_ELFV1)
            {
                FnDesc *d = ram ? &s_nfKernelRamDesc : &s_nfKernelDesc;
                d->entry = (u64)(uintptr_t)kernel;
                d->toc = ((const u64 *)(const void *)&sh4_jit_run)[1];
                d->env = 0;
                *fn = (NfKernelFn)(void *)d;
            }
#else
            *fn = (NfKernelFn)(void *)kernel;
#endif
        }
    }
    s_firstBlockWord = (c.pos + 15) & ~15u;
    if (s_flush) s_flush(s_mem, c.pos * 4);
#if defined(SH4_JIT_ABI_ELFV1)
    s_enterDesc.entry = (u64)(uintptr_t)enter;
    s_enterDesc.toc = ((const u64 *)(const void *)&sh4_jit_run)[1];
    s_enterDesc.env = 0;
    s_enter = (EnterFn)(void *)&s_enterDesc;
#else
    s_enter = (EnterFn)(void *)enter;
#endif
    sh4_jit_flush();
    memset(&s_stats, 0, sizeof(s_stats));
    LOG_INFO("[jit] %u KB of code memory at %p", size >> 10, execMem);
    return 0;
#else
    (void)execMem;
    (void)size;
    (void)flushIcache;
    return -1;
#endif
}

void sh4_jit_enable(int on)
{
    s_enabled = on && s_mem != NULL;
    g_mem_code_pages = s_enabled ? s_pages : NULL;
    g_mem_code_written = s_enabled ? sh4_jit_ram_written : NULL;
    if (s_enabled) sh4_jit_flush();
}

void sh4_jit_set_reference(int on)
{
    s_reference = on;
    s_enabled = on || s_mem != NULL;
}

int sh4_jit_active(void)
{
    return s_enabled;
}

void sh4_jit_block_map(void (*fn)(void *ctx, const u32 *code, u32 words, u32 pc, u32 off, u32 mode), void *ctx)
{
    u32 i;
    for (i = 0; i < s_blockCount; i++)
        if (s_blocks[i].code) fn(ctx, s_blocks[i].code, s_blocks[i].words, s_blocks[i].pc, s_blocks[i].off, s_blocks[i].fpMode);
}

u32 sh4_jit_block_code(u32 pc, const u32 **code)
{
    u32 idx = 0, off = pc;
    const u32 *end;
    if (g_mmu_on)
    {
        int mapped;
        off = sh4_mmu_peek(pc, &mapped);
        if (!mapped) return 0;
    }
    off &= RAM_SIZE - 1;
    if (s_rbDir && RB(off) && s_blocks[RB(off) - 1].pc == pc) idx = RB(off);
    if (!idx) return 0;
    *code = s_blocks[idx - 1].code;
    end = *code + s_blocks[idx - 1].words;
    return (u32)((end - *code) * 4);
}

void sh4_jit_stats(Sh4JitStats *out)
{
    *out = s_stats;
    out->tablePages = s_rbPages;
}

u32 *g_sh4_jit_fallbacks;
int g_sh4_jit_mark_blocks;
volatile int g_sh4_jit_phase;
u32 *g_sh4_jit_mmu_op_counts;
int g_sh4_jit_direct_indirect = 1;
int g_sh4_jit_ras = 1;
int g_sh4_jit_side_exits = 1;
int g_sh4_jit_skips = 1;
int g_sh4_jit_joins = 1;
int g_sh4_jit_tier2 = 1;
int g_sh4_jit_tier2_log;
int g_sh4_jit_fast_fpu;
int g_sh4_jit_fastmem = 1;
int g_sh4_jit_idle_skip = 1;

void sh4_jit_counted_op(u32 op)
{
    g_sh4_jit_fallbacks[op & 0xFFFF]++;
    g_sh4_ops[op & 0xFFFF](op);
}
