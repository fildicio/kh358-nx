/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
/* occl_probe (settings.ini, default off): would occlusion culling of the HD models pay? Plain C, no deko3d, so the
 * host test (tools/tests/occl_probe_test.c) runs the very code the Switch build does.
 *
 * Once every OCCL_PERIOD frames, for that one frame, native3d_deko3d.c wraps each HD model draw (a draw whose
 * polygons are a mod's) with a samples-passed query (ResetCounter, draw, ReportCounter), drawn in the normal order
 * with the normal depth test. When the frame is collected, khdays_occl_collect reads the reports: how many of the
 * draws passed no sample at all (fully hidden by what drew before them), their share of triangles and corners. */
#ifndef KHDAYS_OCCL_PROBE_H
#define KHDAYS_OCCL_PROBE_H

#include <stddef.h>
#include <stdint.h>

#define OCCL_PERIOD 300
#define OCCL_MAX_QUERIES 480
#define OCCL_REPORT_UNWRITTEN UINT64_MAX /* the block's fill before the GPU writes: a report still this was not written */
#define OCCL_TICKS_PER_MS 614400.0       /* the GPU's timestamp clock, 614.4 MHz */
/* the report block's slots (16 bytes each, {value, timestamp}): the draws' start and end, then one a query */
#define OCCL_AT_START 0
#define OCCL_AT_END 1
#define OCCL_AT_QUERY(q) (2 + (q))
#define OCCL_SLOTS (2 + OCCL_MAX_QUERIES)

typedef struct OcclSampler {
    uint32_t frames;
} OcclSampler;

/* One frame prepared: 1 when this is the probe frame (every OCCL_PERIOD-th while `enabled`; never when off). */
int khdays_occl_sampler_frame(OcclSampler *s, int enabled);

typedef struct OcclQuery {
    uint32_t tris;  /* the draw's triangles */
    uint32_t verts; /* its corners (the vertex shader's runs) */
} OcclQuery;

typedef struct OcclResult {
    uint32_t draws;        /* model draws queried */
    uint32_t zero;         /* of them, with 0 samples passed */
    uint32_t unread;       /* queried but the report was not written (not counted above) */
    uint32_t unqueried;    /* model draws past OCCL_MAX_QUERIES (not queried) */
    uint64_t tris, tris_zero, verts, verts_zero, samples;
    double gpu3d_ms;       /* the frame's draws start to end (0: a stamp missing) */
} OcclResult;

/* `reports`: the block as uint64 pairs {value, timestamp}; `q` the queries recorded, `unqueried` those left out. */
void khdays_occl_collect(const uint64_t *reports, const OcclQuery *q, int count, uint32_t unqueried, OcclResult *out);

/* The log line; the gain's upper bound: the draws' time spread over their corners, the zero ones' share saved. */
int khdays_occl_format(const OcclResult *r, uint32_t frame_no, char *out, size_t size);

#endif
