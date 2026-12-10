// Included by hle_arcade.cpp: the NAOMI library's coin and credit counting.
// S, C, O, B are guest addresses (see hle_arcade.cpp); the library's own
// words (a flag, the service credits per player) live in its RAM copy.

// S: the coin settings.
#define S_MAXCRED  0x00   // most credits
#define S_PLAYERS1 0x04   // players less one
#define S_INDIV    0x08   // a credit count per player
#define S_FREEPLAY 0x0C
#define S_COINSET  0x10   // the coin setting less one (26: free play)
#define S_SEQ      0x14   // [8] credits a sequence (start, continue...) costs
#define S_MULT     0x34   // [2] credit units a coin of chute A, B gives
#define S_BONUS    0x3C   // a unit more every N units (0: none)
#define S_COINPC   0x40   // units a credit
// C: the coin state.
#define C_SEQIDX   0x00   // [4] the sequence each player is in
#define C_CRED     0x10   // [4] credits
#define C_FRAC     0x20   // [4] units toward the next credit
#define C_BONACC   0x30   // [4] bonus units
#define C_PEND     0x40   // [4] coins to count this frame, per input
#define C_SVCCNT   0x50   // service credits since the last coin (common pool)
#define C_SVCHOLD  0x54   // [4] how long each service switch is held
#define C_COINCNT  0x64   // [4] coin counters
#define C_RING     0x74   // [16] events: 1 a coin, 2 a credit
#define C_RHEAD    0xB4
#define C_RTAIL    0xB8
#define C_ADD      0xBC   // [4] coins the game counted itself this frame
#define C_IN       0xCC
#define C_INPREV   0xD0
#define C_RISE     0xD4
#define C_FALL     0xD8
// B: the bookkeeping.
#define B_CRED     0x00   // [4] credits
#define B_CREDADD  0x10   // [4] credits gained
#define B_CHUTE    0x20   // [4] coins per input
#define B_COINS    0x30
#define B_COINCRED 0x34   // credits from coins
#define B_SVCCRED  0x38   // credits from the service switches
#define B_ALLCRED  0x3C

#define F(base, off) rd32((base) + (off))
#define FI(base, off, i) rd32((base) + (off) + 4 * (i))
#define SETF(base, off, v) wr32((base) + (off), (v))
#define SETFI(base, off, i, v) wr32((base) + (off) + 4 * (i), (v))
#define SVC_SINCE_COIN(p) (LIB_SERVICE + 4 * (p))

static void ring_push(u32 c, u32 event)
{
    u32 head = F(c, C_RHEAD), next = (head + 1) & 15;
    if (next == F(c, C_RTAIL)) return;   // full: dropped
    SETFI(c, C_RING, head, event);
    SETF(c, C_RHEAD, next);
}

// A coin for pool or player p, through chute 0 or 1; returns the credits it
// gave. The coin restarts the service credits' allowance, even refused.
static u32 coin_one(u32 s, u32 c, u32 p, u32 chute)
{
    u32 added = 0, b = F(s, S_INDIV) == 0 ? 0 : p;
    if (F(s, S_INDIV) != 0 && mem_read32(LIB_FLAG)) mem_write32(SVC_SINCE_COIN(p), 0);
    SETF(c, C_SVCCNT, 0);
    if (FI(c, C_CRED, p) < F(s, S_MAXCRED) && F(s, S_FREEPLAY) != 1)
    {
        u32 m = FI(s, S_MULT, chute);
        SETFI(c, C_FRAC, p, FI(c, C_FRAC, p) + m);
        if (F(s, S_BONUS) != 0)
        {
            SETFI(c, C_BONACC, b, FI(c, C_BONACC, b) + m);
            while (FI(c, C_BONACC, b) >= F(s, S_BONUS))
            {
                SETFI(c, C_BONACC, b, FI(c, C_BONACC, b) - F(s, S_BONUS));
                SETFI(c, C_FRAC, p, FI(c, C_FRAC, p) + 1);
            }
        }
        while (FI(c, C_FRAC, p) >= F(s, S_COINPC))
        {
            SETFI(c, C_CRED, p, FI(c, C_CRED, p) + 1);
            added++;
            if (FI(c, C_CRED, p) == F(s, S_MAXCRED))
            {
                SETFI(c, C_FRAC, p, 0);
                SETFI(c, C_BONACC, b, 0);
                break;
            }
            SETFI(c, C_FRAC, p, FI(c, C_FRAC, p) - F(s, S_COINPC));
        }
        ring_push(c, added ? 2 : 1);
    }
    // The coin counter counts refused coins too.
    if (F(s, S_INDIV) != 0 || FI(s, S_MULT, 0) == FI(s, S_MULT, 1)) SETFI(c, C_COINCNT, 0, FI(c, C_COINCNT, 0) + 1);
    else SETFI(c, C_COINCNT, chute, FI(c, C_COINCNT, chute) + 1);
    return added;
}

// One credit from a service switch to pool or player p (not past the most,
// none in free play).
static u32 service_credit(u32 s, u32 c, u32 p)
{
    if (FI(c, C_CRED, p) >= F(s, S_MAXCRED) || F(s, S_FREEPLAY) == 1) return 0;
    SETFI(c, C_CRED, p, FI(c, C_CRED, p) + 1);
    if (FI(c, C_CRED, p) == F(s, S_MAXCRED)) SETFI(c, C_FRAC, p, 0);
    SETFI(c, C_BONACC, p, 0);
    ring_push(c, 2);
    return 1;
}

static void bookkeeping(u32 b, u32 coinCredits, u32 svcCredits)
{
    SETF(b, B_SVCCRED, F(b, B_SVCCRED) + svcCredits);
    SETF(b, B_COINCRED, F(b, B_COINCRED) + coinCredits);
    SETF(b, B_ALLCRED, F(b, B_ALLCRED) + coinCredits + svcCredits);
}

// One credit pool: a coin per input and frame, one service credit at most.
static u32 common_update(u32 s, u32 c, u32 svcMask, u32 b)
{
    u32 activity = 0, coinCredits = 0, svcCredits = 0, i;
    for (i = 0; i < 4; i++)
    {
        if (FI(c, C_PEND, i) == 0) continue;
        SETFI(c, C_PEND, i, FI(c, C_PEND, i) - 1);
        mem_write32(SVC_SINCE_COIN(i), 0);
        coinCredits += coin_one(s, c, 0, i & 1);
        activity = 1;
        SETF(b, B_COINS, F(b, B_COINS) + 1);
        SETFI(b, B_CHUTE, i, FI(b, B_CHUTE, i) + 1);
    }
    if (svcMask != 0 && F(c, C_SVCCNT) < 9)
    {
        if (FI(c, C_CRED, 0) < F(s, S_MAXCRED)) SETF(c, C_SVCCNT, F(c, C_SVCCNT) + 1);
        svcCredits += service_credit(s, c, 0);
        activity = 1;
    }
    bookkeeping(b, coinCredits, svcCredits);
    return activity;
}

// A credit count per player.
static u32 individual_update(u32 s, u32 c, u32 svcMask, u32 b)
{
    u32 activity = 0, coinCredits = 0, svcCredits = 0, i;
    s32 last = (s32)F(s, S_PLAYERS1), p;
    for (i = 0; i < 4; i++)
    {
        if (i > 0 && (s32)(i - 1) == last) break;
        if (FI(c, C_PEND, i) == 0) continue;
        SETFI(c, C_PEND, i, FI(c, C_PEND, i) - 1);
        activity = 1;
        coinCredits += coin_one(s, c, i, 0);
        SETF(b, B_COINS, F(b, B_COINS) + 1);
        SETFI(b, B_CHUTE, i, FI(b, B_CHUTE, i) + 1);
    }
    if (svcMask != 0)
    {
        if (mem_read32(LIB_FLAG))
        {
            // Each player's own switch, 9 credits at most since a coin.
            for (p = 0; p <= last; p++)
            {
                if (!(svcMask & (1u << p)) || (s32)mem_read32(SVC_SINCE_COIN(p)) >= 9) continue;
                activity = 1;
                if (FI(c, C_CRED, p) < F(s, S_MAXCRED)) mem_write32(SVC_SINCE_COIN(p), mem_read32(SVC_SINCE_COIN(p)) + 1);
                svcCredits += service_credit(s, c, (u32)p);
            }
        }
        else if (F(c, C_SVCCNT) < 9)
        {
            // Any switch: a credit to every player below the most.
            activity = 1;
            for (p = 0; p <= last; p++)
                if (FI(c, C_CRED, p) < F(s, S_MAXCRED))
                {
                    SETF(c, C_SVCCNT, F(c, C_SVCCNT) + 1);
                    break;
                }
            for (p = 0; p <= last; p++) svcCredits += service_credit(s, c, (u32)p);
        }
    }
    bookkeeping(b, coinCredits, svcCredits);
    return activity;
}

// Slot 8: each player's credits, units and state (2 may start the sequence
// he is in, 1 has some but not enough, 0 has none).
static void coin_status(u32 s, u32 c, u32 o)
{
    s32 last = (s32)F(s, S_PLAYERS1), p;
    u8 cpc = (u8)F(s, S_COINPC);
    int indiv = F(s, S_INDIV) == 1;
    for (p = 0; p <= last; p++)
    {
        u32 k = indiv ? (u32)p : 0;
        u8 cr = (u8)FI(c, C_CRED, k), fr = (u8)FI(c, C_FRAC, k), state;
        if (indiv || p == 0)
        {
            wr8(o + 4 * k, cr);
            wr8(o + 4 * k + 1, fr);
            wr8(o + 4 * k + 2, cpc);
        }
        if (F(s, S_FREEPLAY) == 1) state = 2;
        else if ((cr | fr) == 0) state = 0;
        else state = (s32)cr >= (s32)FI(s, S_SEQ, FI(c, C_SEQIDX, p)) ? 2 : 1;
        wr8(o + 4 * p + 3, state);
    }
}

// Slot 9, once a frame: inputs bits 0-3 the coin switches (a coin when one
// is let go), 4-7 the service switches (a credit when held 7 frames);
// returns 1 when a coin or a service switch was counted.
static u32 coin_update(u32 s, u32 c, u32 o, u32 inputs, u32 coinInc, u32 b)
{
    u32 before[4], old = F(c, C_IN), svcMask = 0, activity, i;
    for (i = 0; i < 4; i++) before[i] = FI(c, C_CRED, i);
    SETF(c, C_INPREV, old);
    SETF(c, C_IN, inputs);
    SETF(c, C_RISE, inputs & ~old);
    SETF(c, C_FALL, old & ~inputs);
    for (i = 0; i < 4; i++)
    {
        u32 bit = 0x10u << i, h = FI(c, C_SVCHOLD, i);
        SETFI(c, C_PEND, i, 0);
        SETFI(c, C_ADD, i, rd32(coinInc + i * 4));
        if (h == 0) h = (F(c, C_RISE) & bit) ? 1 : 0;
        else h = (inputs & bit) ? h + 1 : 0;
        if (h >= 7)
        {
            h = 0;
            svcMask |= 1u << i;
        }
        SETFI(c, C_SVCHOLD, i, h);
    }
    if (F(s, S_INDIV) == 0)
    {
        for (i = 0; i < 4; i++) SETFI(c, C_PEND, i, ((F(c, C_FALL) >> i) & 1) + FI(c, C_ADD, i));
        activity = common_update(s, c, svcMask, b);
    }
    else
    {
        s32 last = (s32)F(s, S_PLAYERS1), k;
        for (k = 0; k <= last && k < 4; k++) SETFI(c, C_PEND, k, ((F(c, C_FALL) >> k) & 1) + FI(c, C_ADD, k));
        activity = individual_update(s, c, svcMask, b);
    }
    if (activity == 1)
        for (i = 0; i < 4; i++)
        {
            SETFI(b, B_CRED, i, FI(c, C_CRED, i));
            SETFI(b, B_CREDADD, i, FI(b, B_CREDADD, i) + FI(c, C_CRED, i) - before[i]);
        }
    coin_status(s, c, o);
    for (i = 0; i < 4; i++) SETFI(c, C_ADD, i, 0);
    return activity;
}

// Slot 4: checks S; any field out of range sets every field to its default.
// Returns the bad fields' mask.
static u32 coin_validate(u32 s)
{
    u32 bad = 0, region = mem_read32(D_SYSINFO), k;
    if (F(s, S_COINSET) >= 28) bad |= 1;
    SETF(s, S_FREEPLAY, F(s, S_COINSET) == 26);
    if (region < 8) SETF(s, S_MAXCRED, s_maxCredits[region]);
    if (F(s, S_MAXCRED) < 9 || F(s, S_MAXCRED) > 24) bad |= 1u << 1;
    if ((s32)F(s, S_PLAYERS1) >= 4) bad |= 1u << 2;
    if ((s32)F(s, S_INDIV) >= 2) bad |= 1u << 3;
    if ((s32)F(s, S_FREEPLAY) >= 2) bad |= 1u << 4;
    if (FI(s, S_MULT, 0) < 1 || FI(s, S_MULT, 0) > 9) bad |= 1u << 5;
    if (FI(s, S_MULT, 1) < 1 || FI(s, S_MULT, 1) > 9) bad |= 1u << 6;
    if (F(s, S_BONUS) > 9) bad |= 1u << 7;
    if (F(s, S_COINPC) < 1 || F(s, S_COINPC) > 9) bad |= 1u << 8;
    for (k = 0; k < 8; k++)
        if (FI(s, S_SEQ, k) < 1 || FI(s, S_SEQ, k) > 5) bad |= 1u << (9 + k);
    if (bad)
    {
        SETF(s, S_MAXCRED, 9);
        SETF(s, S_PLAYERS1, 1);
        SETF(s, S_INDIV, 0);
        SETF(s, S_FREEPLAY, 0);
        SETF(s, S_COINSET, 0);
        SETF(s, S_COINPC, 1);
        SETFI(s, S_MULT, 0, 1);
        SETFI(s, S_MULT, 1, 1);
        SETF(s, S_BONUS, 0);
        for (k = 0; k < 8; k++) SETFI(s, S_SEQ, k, 1);
    }
    return bad;
}

// Slot 6: the coin state from S and the credits the game kept.
static void coin_init(u32 s, u32 c, u32 credits, u32 o)
{
    u32 i;
    mem_write32(D_CREDITS, credits);
    mem_write32(LIB_FLAG, mem_read32(0xA020000Cu) == 1 && mem_read32(0xA0200104u) == 1);
    SETF(c, C_SVCCNT, 0);
    SETF(c, C_RHEAD, 0);
    SETF(c, C_RTAIL, 0);
    SETF(c, C_IN, 0);
    SETF(c, C_INPREV, 0);
    SETF(c, C_RISE, 0);
    SETF(c, C_FALL, 0);
    for (i = 0; i < 4; i++)
    {
        SETFI(c, C_CRED, i, rd32(credits + i * 4));
        SETFI(c, C_SEQIDX, i, 0);
        SETFI(c, C_FRAC, i, 0);
        SETFI(c, C_BONACC, i, 0);
        SETFI(c, C_PEND, i, 0);
        SETFI(c, C_COINCNT, i, 0);
        SETFI(c, C_SVCHOLD, i, 0);
        SETFI(c, C_ADD, i, 0);
        mem_write32(SVC_SINCE_COIN(i), 0);
    }
    wr8(o + 16, (u8)(F(s, S_PLAYERS1) | (F(s, S_INDIV) != 0 ? 0x80 : 0)));
    wr8(o + 17, (u8)F(s, S_FREEPLAY));
    wr8(o + 18, 2);
    wr8(o + 19, 1);
}
