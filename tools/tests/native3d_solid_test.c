/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
/* native3d_solid_test.sh */
#include <deko3d.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "native3d_sort.h"
#define TARGETS 6
typedef struct State {
    DkBlendState blend[TARGETS];
    DkColorState color;
    DkColorWriteState write;
} State;
#include "cut.h"

static float factor(DkBlendFactor f, float sa, float da)
{
    switch (f) {
    case DkBlendFactor_Zero: return 0;
    case DkBlendFactor_One: return 1;
    case DkBlendFactor_SrcAlpha: return sa;
    case DkBlendFactor_InvSrcAlpha: return 1 - sa;
    case DkBlendFactor_InvDstAlpha: return 1 - da;
    default: printf("a factor the test does not know: %d\n", (int)f); exit(2);
    }
}
static float unorm(float v) { return roundf(fminf(fmaxf(v, 0), 1) * 255) / 255; }

/* the pixel `src` (what the fragment shader gives each target) written over `dst` by the state */
static void draw(const State *s, const float src[TARGETS][4], float dst[TARGETS][4])
{
    for (int i = 0; i < TARGETS; ++i) {
        const unsigned mask = (s->write.masks >> (4 * i)) & 15u;
        float o[4];
        const float sa = src[i][3], da = dst[i][3];
        memcpy(o, src[i], sizeof(o));
        if ((s->color.blendEnableMask >> i) & 1u) {
            const DkBlendState *b = &s->blend[i];
            for (int c = 0; c < 4; ++c) {
                const float x = src[i][c], y = dst[i][c];
                const DkBlendOp op = c == 3 ? b->alphaBlendOp : b->colorBlendOp;
                const float fs = factor(c == 3 ? b->srcAlphaBlendFactor : b->srcColorBlendFactor, sa, da);
                const float fd = factor(c == 3 ? b->dstAlphaBlendFactor : b->dstColorBlendFactor, sa, da);
                o[c] = op == DkBlendOp_Max ? fmaxf(x, y) : x * fs + y * fd;
            }
        }
        for (int c = 0; c < 4; ++c) {
            if (mask >> c & 1u) {
                dst[i][c] = i == 5 ? o[c] : unorm(o[c]);
            }
        }
    }
}

int main(void)
{
    unsigned solids = 0, blends = 0;
    srand(358);
    for (int round = 0; round < 400000; ++round) {
        const int out = rand() % OUTPUTS, blending = rand() & 1, n = 1 + rand() % 6;
        const int rear = (out & OUT_FIRST) ? 0 : 31; /* no first target only over a rear plane that is there (prepare) */
        float was[TARGETS][4], now[TARGETS][4];
        memset(was, 0, sizeof(was));
        if (rear) {
            was[0][0] = unorm(0.3f), was[1][3] = 1;
        } else {
            was[0][3] = 1;
        }
        was[2][3] = was[3][3] = 1;
        was[4][3] = (float)rear / 31.0f;
        memcpy(now, was, sizeof(was));
        for (int k = 0; k < n; ++k) {
            State a, b;
            const int solid = rand() & 1, alpha = solid ? 31 : 1 + rand() % 30;
            const float ca = alpha == 31 || !blending ? 1.0f : (float)(alpha + 1) * 0.03125f;
            float src[TARGETS][4], rgb[3];
            for (int c = 0; c < 3; ++c) rgb[c] = (float)(rand() % 256) / 255.0f;
            const int fogged = rand() & 1;
            for (int c = 0; c < 3; ++c) src[0][c] = rgb[c] * ca, src[1][c] = rgb[c], src[2][c] = src[3][c] = src[4][c] = 0;
            src[0][3] = ca, src[1][3] = 1;
            src[2][0] = (float)fogged, src[2][3] = alpha == 31 || !fogged ? 1 : 0;
            src[3][0] = (float)(rand() % 64) / 255.0f, src[3][3] = alpha == 31 ? 1 : 0;
            src[4][0] = alpha == 31 ? 0 : 1, src[4][1] = (float)(rand() & 1), src[4][3] = (float)alpha * 0.0322580645f;
            src[5][0] = (float)(rand() & 0xffffff), src[5][1] = src[5][2] = src[5][3] = 0;
            memset(&a, 0, sizeof(a));
            for (int i = 0; i < TARGETS; ++i) dkBlendStateDefaults(&a.blend[i]);
            dkColorStateDefaults(&a.color);
            dkColorWriteStateDefaults(&a.write);
            polygon_targets(&a, 1, solid, blending, out);
            b = a;
#ifdef SAB_TRANSLUCENT
            solid_targets(&b, out);
#else
            if (solid) solid_targets(&b, out);
#endif
#ifdef SAB_NOBLEND
            if (solid) b.color.blendEnableMask = 0;
#endif
#ifdef SAB_FIRSTKEPT
            if (solid) dkColorWriteStateSetMask(&b.write, 0, DkColorMask_R | DkColorMask_G | DkColorMask_B);
#endif
            draw(&a, src, was);
            draw(&b, src, now);
            solids += (unsigned)solid, blends += (unsigned)!solid;
        }
        /* native3d_pack.hlsl's reading of them */
        for (int c = 0; c < 3; ++c) {
            const float fw = (out & OUT_FIRST) ? was[1][c] : 0, fn = (out & OUT_FIRST) ? now[1][c] : 0;
            const float pw = floorf((was[0][c] + fw * was[0][3]) * 255 + 0.13f), pn = floorf((now[0][c] + fn * now[0][3]) * 255 + 0.13f);
            if (was[4][3] > 0 && pw != pn) {
                printf("round %d out %d: channel %d %.0f, was %.0f: FAIL\n", round, out, c, pn, pw);
                return 1;
            }
        }
        if (memcmp(was[4], now[4], sizeof(was[4])) != 0 || was[2][0] != now[2][0] || was[3][0] != now[3][0] || was[5][0] != now[5][0]) {
            printf("round %d out %d: the flags, fog, ID or depth differ: FAIL\n", round, out);
            return 1;
        }
    }
    printf("native3d_solid_test: 400000 pixels, %u solid and %u translucent draws: the same picture\n", solids, blends);
    return 0;
}
