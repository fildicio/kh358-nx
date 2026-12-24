/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
/* The two list calls capture_copy.c uses, without the rest of g3d_geometry.c. */
#include "../../port/gfx/g3d.h"
#include <stdlib.h>
#include <string.h>
int khdays_g3d_list_reserve(KhdaysG3dList *l, int32_t polys, int32_t verts)
{
    if (polys > l->poly_capacity) {
        l->polys = realloc(l->polys, sizeof(*l->polys) * (size_t)polys), l->poly_capacity = polys;
    }
    if (verts > l->vert_capacity) {
        l->verts = realloc(l->verts, sizeof(*l->verts) * (size_t)verts), l->vert_capacity = verts;
    }
    return l->polys != NULL && l->verts != NULL;
}
void khdays_g3d_list_free(KhdaysG3dList *l)
{
    free(l->polys), free(l->verts);
    memset(l, 0, sizeof(*l));
}
