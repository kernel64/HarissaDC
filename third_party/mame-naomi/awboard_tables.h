// license:BSD-3-Clause
// copyright-holders:Olivier Galibert,Andreas Naive
//
// The Atomiswave ROM board's cipher tables (bit permutations, S-boxes, XOR
// words and the address bit order), as recovered by the authors above and
// published in MAME's src/mame/sega/awboard.cpp. Only the values are taken;
// the decryption itself is HarissaDC's own (src/hw/atomiswave.cpp).
//
// Redistribution and use in source and binary forms, with or without
// modification, are permitted provided that the following conditions are met:
// 1. Redistributions of source code must retain the above copyright notice,
//    this list of conditions and the following disclaimer.
// 2. Redistributions in binary form must reproduce the above copyright
//    notice, this list of conditions and the following disclaimer in the
//    documentation and/or other materials provided with the distribution.
// 3. Neither the name of the copyright holder nor the names of its
//    contributors may be used to endorse or promote products derived from
//    this software without specific prior written permission.
//
// THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS "AS IS"
// AND ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE
// IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE
// ARE DISCLAIMED. IN NO EVENT SHALL THE COPYRIGHT HOLDER OR CONTRIBUTORS BE
// LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR
// CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF
// SUBSTITUTE GOODS OR SERVICES; LOSS OF USE, DATA, OR PROFITS; OR BUSINESS
// INTERRUPTION) HOWEVER CAUSED AND ON ANY THEORY OF LIABILITY, WHETHER IN
// CONTRACT, STRICT LIABILITY, OR TORT (INCLUDING NEGLIGENCE OR OTHERWISE)
// ARISING IN ANY WAY OUT OF THE USE OF THIS SOFTWARE, EVEN IF ADVISED OF THE
// POSSIBILITY OF SUCH DAMAGE.

#ifndef MAME_AWBOARD_TABLES_H
#define MAME_AWBOARD_TABLES_H

static const unsigned char AW_PERMUTATION[4][16] = {
    { 14, 1, 11, 15, 7, 3, 8, 13, 0, 4, 2, 12, 6, 10, 5, 9 },
    { 8, 10, 1, 3, 7, 4, 11, 2, 5, 15, 6, 0, 12, 13, 9, 14 },
    { 4, 5, 9, 6, 1, 13, 7, 11, 10, 0, 14, 12, 8, 15, 2, 3 },
    { 12, 7, 11, 2, 0, 5, 15, 6, 1, 8, 14, 4, 9, 13, 3, 10 }
};

struct AwSboxes { unsigned char s0[32], s1[16], s2[16], s3[8]; };
static const AwSboxes AW_SBOXES[4] = {
    {
        { 11, 8, 6, 25, 2, 7, 23, 28, 5, 10, 21, 20, 1, 26, 17, 19, 14, 27, 22, 30, 15, 4, 9, 24, 31, 3, 16, 12, 0, 18, 29, 13 },
        { 13, 5, 9, 6, 4, 2, 11, 10, 12, 0, 8, 1, 3, 14, 15, 7 },
        { 1, 13, 11, 3, 8, 7, 9, 10, 12, 15, 4, 14, 0, 5, 6, 2 },
        { 3, 0, 5, 6, 2, 4, 1, 7 }
    },
    {
        { 9, 15, 28, 7, 13, 24, 2, 23, 21, 1, 22, 16, 18, 8, 17, 31, 27, 6, 30, 12, 4, 20, 5, 19, 0, 25, 3, 29, 10, 14, 11, 26 },
        { 5, 2, 13, 11, 8, 6, 12, 1, 4, 3, 0, 10, 14, 15, 7, 9 },
        { 11, 6, 10, 0, 12, 1, 8, 14, 2, 9, 13, 3, 7, 4, 15, 5 },
        { 1, 5, 6, 2, 4, 7, 3, 0 }
    },
    {
        { 17, 25, 29, 27, 5, 11, 10, 21, 2, 8, 13, 0, 30, 3, 14, 16, 22, 1, 7, 15, 31, 18, 4, 20, 9, 19, 26, 24, 23, 28, 12, 6 },
        { 15, 3, 2, 11, 7, 14, 6, 12, 1, 13, 0, 8, 9, 4, 10, 5 },
        { 6, 12, 5, 7, 4, 8, 2, 3, 1, 14, 13, 11, 9, 10, 0, 15 },
        { 5, 1, 0, 3, 4, 6, 2, 7 }
    },
    {
        { 7, 21, 9, 20, 10, 28, 31, 11, 16, 15, 14, 30, 27, 23, 5, 25, 0, 22, 24, 2, 6, 17, 3, 18, 4, 12, 13, 19, 26, 1, 29, 8 },
        { 10, 6, 5, 1, 13, 0, 9, 2, 15, 14, 7, 11, 8, 3, 12, 4 },
        { 8, 6, 15, 13, 2, 7, 1, 3, 11, 0, 14, 10, 4, 5, 12, 9 },
        { 6, 5, 4, 1, 0, 2, 3, 7 }
    }
};

// -1: unknown (no game uses it).
static const int AW_XOR[16] = { 0x0000, -1, 0x97CF, 0x4BE3, 0x2255, 0x8DD6, -1, 0xC6A2, 0xA1E8, 0xB3BF, 0x3B1A, 0x547A, -1, 0x935F, -1, -1 };

// The address bits mixed into each word, in order.
static const unsigned char AW_ADDRESS_ORDER[16] = { 13, 5, 2, 14, 10, 9, 4, 15, 11, 6, 1, 12, 8, 7, 3, 0 };

#endif
