// The loop of Dead or Alive 2's vertex strip function (sh4_jit.cpp:
// native_doa2_strips), included twice: NF_EXACT 0, each FPU result as it is
// (an iteration's results are then screened for denormals before its store
// queue is sent, NF_SCREEN), and NF_EXACT 1, with FPSCR.DN's flush after each
// one (setFR), run again from the iteration's start when the screen found
// one. NF_L names a label of this copy. One instruction per line, its cycles
// in `ran` (sh4_step charges one, a taken bt/bf one more).
NF_L(L_BC4):
#if !NF_EXACT
    NF_KERNEL();
    if (!first && ((s32)g_sh4.cycles - ran <= 0 || g_sh4.breakSlice)) NF_STOP_HERE(0x8C101BC4u);
    first = 0;
    NF_SAVE();
#endif
    NF_CHECK_ITER();
    NF_PAIR_H(f6, f7, r14, 0x8C101BC4u); r14 += 8; ran++;   // fmov @r14+,dr6
    r7 = r6; ran++;                                     // mov r6,r7
    f2 = 0.0f; ran++;                                   // fldi0 fr2
    NF_RES(f2, f2 + f7, 0); ran++;                      // fadd fr7,fr2
    f7 = 1.0f; ran++;                                   // fldi1 fr7
    r6 += 64; ran++;                                    // add #64,r6
    f3 = 0.0f; ran++;                                   // fldi0 fr3
    r5 += 32; ran++;                                    // add #32,r5
    NF_PAIR_H(f0, f1, r14, 0x8C101BD4u); r14 += 8; ran++;   // fmov @r14+,dr0
    {                                                   // ftrv xmtrx,fv4
        f64 v0 = f4, v1 = f5, v2 = f6, v3 = f7, y0, y1, y2, y3;
        y0 = x[0] * v0 + x[4] * v1 + x[8] * v2 + x[12] * v3;
        y1 = x[1] * v0 + x[5] * v1 + x[9] * v2 + x[13] * v3;
        y2 = x[2] * v0 + x[6] * v1 + x[10] * v2 + x[14] * v3;
        y3 = x[3] * v0 + x[7] * v1 + x[11] * v2 + x[15] * v3;
        NF_RES(f4, (f32)y0, 1);
        NF_RES(f5, (f32)y1, 2);
        NF_RES(f6, (f32)y2, 3);
        // w (fr7) is set again by fldi1 on every path before it is read,
        // with no stop in between: not screened.
#if NF_EXACT
        NF_RES(f7, (f32)y3, 0);
#else
        f7 = (f32)y3;
#endif
        ran++;
    }
    f11 = 0.0f; ran++;                                  // fldi0 fr11
    r3--; t = r3 == 0; ran++;                           // dt r3
    NF_RAM_H(o, r4, 0x8C101BDCu); r0 = buf_r32(g_ram, o); r4 += 4; ran++;   // mov.l @r4+,r0
    tk = t; ran++;                                      // bt/s C5C
    r1 = r14; ran++;                                    // mov r14,r1
    if (tk) goto NF_L(L_C5C);
    NF_RES(f3, NF_FIPR(f0, f1, f2, f3, f12, f13, f14, f15), 4); ran++;   // fipr fv12,fv0
    t = (r0 & 1) == 0; ran++;                           // tst #1,r0
    NF_RAM_H(o, r4, 0x8C101BE6u); r14 = buf_r32(g_ram, o); r4 += 4; ran++;  // mov.l @r4+,r14
    tk = !t; ran++;                                     // bf/s C0C
    f7 = 1.0f; ran++;                                   // fldi1 fr7
    if (tk) goto NF_L(L_C0C);
    NF_RES(f7, f7 / f4, 5); ran++;                    // fdiv fr4,fr7
    NF_PREF_MID(r4); ran++;                             // pref @r4
NF_L(L_BF0):
    t = f3 > f11; ran++;                                // fcmp/gt fr11,fr3
    r14 += r4; ran++;                                   // add r4,r14
    fpul = fr15bits; ran++;                             // flds fr15,fpul (fr15 is not written here)
    NF_RES(f11, NF_FIPR(f8, f9, f10, f11, f0, f1, f2, f3), 6); ran++;   // fipr fv0,fv8
    NF_PREF_MID(r14); ran++;                            // pref @r14
    tk = !t; ran++;                                     // bf/s C38
    f2 = f15; ran++;                                    // fsts fpul,fr2 (fpul = fr15)
    if (tk) goto NF_L(L_C38);
    NF_RES(f2, f2 + f3, 7); ran++;                    // fadd fr3,fr2
    f3 = 0.0f; ran++;                                   // fldi0 fr3
    ran++;                                              // bra C26
    fpul = nf_to_int_sat((f64)f11); ran++;              // ftrc fr11,fpul
    goto NF_L(L_C26);
NF_L(L_C08):
    r4 -= 28; ran++;                                    // add #-28,r4
    f7 = 1.0f; ran++;                                   // fldi1 fr7
NF_L(L_C0C):
    NF_RES(f7, f7 / f4, 5); ran++;                    // fdiv fr4,fr7
NF_L(L_C0E):
    r4 += 24; ran++;                                    // add #24,r4
    t = f3 > f11; ran++;                                // fcmp/gt fr11,fr3
    fpul = fr15bits; ran++;                             // flds fr15,fpul
    NF_RES(f11, NF_FIPR(f8, f9, f10, f11, f0, f1, f2, f3), 6); ran++;   // fipr fv0,fv8
    r14 = r4; ran++;                                    // mov r4,r14
    r14 -= 32; ran++;                                   // add #-32,r14
    NF_PREF_MID(r4); ran++;                             // pref @r4
    tk = !t; ran++;                                     // bf/s C38
    f2 = f15; ran++;                                    // fsts fpul,fr2
    if (tk) goto NF_L(L_C38);
    NF_RES(f2, f2 + f3, 7); ran++;                    // fadd fr3,fr2
    fpul = nf_to_int_sat((f64)f11); ran++;              // ftrc fr11,fpul
    f3 = 0.0f; ran++;                                   // fldi0 fr3
NF_L(L_C26):
    r0 = fpul; ran++;                                   // sts fpul,r0
    t = (s32)r0 > (s32)r2; ran++;                       // cmp/gt r2,r0
    r0 <<= 2; ran++;                                    // shll2 r0
    ran++;                                              // bf C3A (taken: a cycle more)
    if (!t)
    {
        ran++;
        goto NF_L(L_C3A);
    }
    sz = 0; ran++;                                      // fschg
    NF_RAM(o, r8 + r0, 0x8C101C30u); f3 = NF_LOAD(o); ran++;   // fmov.s @(r0,r8),fr3
    ran++;                                              // bra C3A
    sz = 1; ran++;                                      // fschg
    goto NF_L(L_C3A);
NF_L(L_C38):
    f3 = 0.0f; ran++;                                   // fldi0 fr3
NF_L(L_C3A):
    NF_PAIR_H(f0, f1, r1, 0x8C101C3Au); ran++;          // fmov @r1,dr0 (r1 = r14 + 16 at the iteration's start)
    NF_RES(f6, f6 * f7, 8); ran++;                    // fmul fr7,fr6
    NF_SQ_BEGIN();
    NF_SQ2_W(r6, f2, f3, 0x8C101C3Eu, 6); r6 -= 8; ran++;   // fmov dr2,@-r6
    NF_RES(f5, f5 * f7, 9); ran++;                   // fmul fr7,fr5
    NF_SQ2_W(r6, f0, f1, 0x8C101C42u, 4); r6 -= 8; ran++;   // fmov dr0,@-r6
    t = r3 == 0; ran++;                                 // tst r3,r3
    NF_SQ2_W(r6, f6, f7, 0x8C101C46u, 2); r6 -= 8; ran++;   // fmov dr6,@-r6
    NF_SQ2_W(r6, f4, f5, 0x8C101C48u, 0); r6 -= 8; qw1 = f5; ran++;   // fmov dr4,@-r6
    tk = t; ran++;                                      // bt/s C52
    NF_SQ_PCW(); ran++;                                 // mov.l r7,@r6 (r6: the queue word just written)
    if (tk) goto NF_L(L_C52);
    NF_PAIR(f4, f5, r14, 0x8C101C4Eu); r14 += 8; ran++; // fmov @r14+,dr4
    ran++;                                              // bra BC4
    NF_SCREEN();
    NF_SEND_VTX(r6); ran++;                             // pref @r6
    goto L_BC4_f;
NF_L(L_C52):
    NF_SCREEN();
    NF_SEND_VTX(r6); ran++;                             // pref @r6
    r6 += 32; ran++;                                    // add #32,r6
    ran++;                                              // rts
    sz = 0; ran++;                                      // fschg
    NF_RETURN();
NF_L(L_C5C):
    r7 = r6; ran++;                                     // mov r6,r7
    t = r7 & 1; r7 = (u32)((s32)r7 >> 1); ran++;        // shar r7
    t = (s32)r0 > 0; ran++;                             // cmp/pl r0
    tk = !t; ran++;                                     // bf/s C08
    NF_RES(f3, NF_FIPR(f0, f1, f2, f3, f12, f13, f14, f15), 4); ran++;   // fipr fv12,fv0
    if (tk) goto NF_L(L_C08);
    t = (r0 & 128) == 0; ran++;                         // tst #128,r0
    f7 = 1.0f; ran++;                                   // fldi1 fr7
    ran++;                                              // bt C08
    if (t)
    {
        ran++;
        goto NF_L(L_C08);
    }
    NF_RAM_H(o, r4, 0x8C101C6Cu); r3 = buf_r32(g_ram, o); r4 += 4; ran++;   // mov.l @r4+,r3
    NF_RAM_H(o, r4, 0x8C101C6Eu); r0 = buf_r32(g_ram, o); r4 += 4; ran++;   // mov.l @r4+,r0
    NF_RAM_H(o, r4, 0x8C101C70u); r14 = buf_r32(g_ram, o); r4 += 4; ran++;  // mov.l @r4+,r14
    t = (r0 & 1) == 0; ran++;                           // tst #1,r0
    NF_RES(f7, f7 / f4, 5); ran++;                    // fdiv fr4,fr7
    ran++;                                              // bf C0E
    if (!t)
    {
        ran++;
        goto NF_L(L_C0E);
    }
    ran++;                                              // bra BF0
    NF_PREF_MID(r4); ran++;                             // pref @r4
    goto NF_L(L_BF0);
