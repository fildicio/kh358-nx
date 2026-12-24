/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
#include "occl_probe.h"

#include <stdio.h>
#include <string.h>

int khdays_occl_sampler_frame(OcclSampler *s, int enabled)
{
    if (!enabled) {
        return 0;
    }
    ++s->frames;
#ifdef KHDAYS_OCCL_SABOTAGE
    return s->frames % OCCL_PERIOD == 1; /* off by one: the first frame samples */
#else
    return s->frames % OCCL_PERIOD == 0;
#endif
}

void khdays_occl_collect(const uint64_t *reports, const OcclQuery *q, int count, uint32_t unqueried, OcclResult *out)
{
    memset(out, 0, sizeof(*out));
    out->unqueried = unqueried;
    for (int i = 0; i < count; ++i) {
        const uint64_t samples = reports[2 * OCCL_AT_QUERY(i)];
        if (samples == OCCL_REPORT_UNWRITTEN) {
            ++out->unread;
            continue;
        }
        ++out->draws;
        out->tris += q[i].tris;
        out->verts += q[i].verts;
        out->samples += samples;
        if (samples == 0) {
            ++out->zero;
            out->tris_zero += q[i].tris;
            out->verts_zero += q[i].verts;
        }
    }
    {
        const uint64_t a = reports[2 * OCCL_AT_START + 1], b = reports[2 * OCCL_AT_END + 1];
        out->gpu3d_ms = (a != 0 && b > a && a != OCCL_REPORT_UNWRITTEN && b != OCCL_REPORT_UNWRITTEN)
                            ? (double)(b - a) / OCCL_TICKS_PER_MS : 0.0;
    }
}

int khdays_occl_format(const OcclResult *r, uint32_t frame_no, char *out, size_t size)
{
    const double tri_share = r->tris ? 100.0 * (double)r->tris_zero / (double)r->tris : 0.0;
    const double vert_share = r->verts ? 100.0 * (double)r->verts_zero / (double)r->verts : 0.0;
    /* the whole frame's draws time is not only models: this bounds it by treating all of it as model corners */
    const double gain_ms = r->gpu3d_ms * vert_share / 100.0;
    return snprintf(out, size,
                    "occl_probe: frame %u: model draws %u, 0 samples %u (%.1f%%), triangles %llu of which hidden %llu "
                    "(%.1f%%), corners %llu hidden %llu (%.1f%%), samples %llu, unread %u, unqueried %u, "
                    "draws span %.2f ms (probe frame, inflated), gain upper bound %.2f ms",
                    frame_no, r->draws, r->zero, r->draws ? 100.0 * r->zero / r->draws : 0.0,
                    (unsigned long long)r->tris, (unsigned long long)r->tris_zero, tri_share,
                    (unsigned long long)r->verts, (unsigned long long)r->verts_zero, vert_share,
                    (unsigned long long)r->samples, r->unread, r->unqueried, r->gpu3d_ms, gain_ms);
}
