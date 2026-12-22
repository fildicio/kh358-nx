/* TEST ONLY (1223g): what is drawn round Twilight Town's floor portal (mo/mo#46), where white and purple tiles showed.
 * While the portal, or the Examine mark, is in the 3D list, a few pictures of it are kept in
 * sdmc:/switch/khdays/portal-N.bin: the list, the DS's texture memory and each HD picture's name and place on the card,
 * enough to draw that moment again on a computer. One short line each in present.log. It changes nothing drawn.
 * tools/tests/portal_log_test.sh reads one back. To be removed once the tiles are explained. */
#ifndef KHDAYS_PORTAL_LOG_H
#define KHDAYS_PORTAL_LOG_H
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "../../gfx/g3d.h"

enum { PORTAL_SAVES = 5, PORTAL_MARK_SAVES = 3, PORTAL_STEADY = 40, PORTAL_APART = 300, PORTAL_MARK_PROGRAM = 2 };
typedef struct {
    unsigned steady_portal, steady_mark; /* pictures in a row with each */
    unsigned since;                      /* pictures since the last save */
    int saves, mark_saves, near_saved, files;
} KhdaysPortalLog;
typedef struct { /* an HD picture in the file: its name's bytes follow it */
    int32_t id;
    uint32_t width, height, info, version, format, bytes, first, handle, name_bytes;
} KhdaysPortalPicture;
typedef void (*KhdaysPortalAsk)(int32_t id, KhdaysPortalPicture *out, const char **name);

/* bit 0: the portal's own polygons are in `list`; bit 1: the Examine mark */
static inline int khdays_portal_seen(const KhdaysG3dList *list, const char *(*name_of)(int))
{
    int seen = 0;
    int32_t last = -1;
    for (int i = 0; i < list->npolys && seen != 3; ++i) {
        const KhdaysG3dPolygon *p = &list->polys[i];
        if (p->flags & KHDAYS_G3D_SEQUENCE) {
            seen |= p->pltt / 4u == PORTAL_MARK_PROGRAM ? 2 : 0;
        } else if (p->replacement >= 0 && p->replacement != last) {
            const char *name = name_of(last = p->replacement);
            /* its swirl's picture by either name: the same one is in other files too */
            seen |= name != NULL && (strstr(name, "mo#46") != NULL || strstr(name, "uzu") != NULL) ? 1 : 0;
        }
    }
    return seen;
}

/* once a picture: whether to save this one. The portal steady, then the portal with the mark (close to it, as in the
 * bad screenshot) at once, then every PORTAL_APART pictures; the mark with no portal fewer times */
static inline int khdays_portal_due(KhdaysPortalLog *l, int seen)
{
    l->steady_portal = (seen & 1) ? l->steady_portal + 1u : 0u;
    l->steady_mark = (seen & 2) ? l->steady_mark + 1u : 0u;
    ++l->since;
    if (l->steady_portal >= PORTAL_STEADY && l->saves < PORTAL_SAVES) {
        const int near_now = l->steady_mark >= PORTAL_STEADY && !l->near_saved;
        /* the last save is held for the portal with the mark */
        if (near_now || l->saves == 0 ||
            (l->since >= PORTAL_APART && (l->near_saved || l->saves < PORTAL_SAVES - 1))) {
            l->near_saved |= l->steady_mark >= PORTAL_STEADY;
            ++l->saves;
            l->since = 0;
            return 1;
        }
    } else if (l->steady_portal == 0u && l->steady_mark == PORTAL_STEADY && l->mark_saves < PORTAL_MARK_SAVES) {
        ++l->mark_saves;
        l->since = 0;
        return 1;
    }
    return 0;
}

/* "KPL1", 8 counts, the polygons, the vertices, the texture and palette memory, the 3D's registers, the pictures */
static inline int khdays_portal_write(FILE *f, const KhdaysG3dList *list, uint32_t disp3dcnt, int seen, const void *tex,
                                      uint32_t tex_bytes, const void *pal, uint32_t pal_bytes, const void *io,
                                      uint32_t io_bytes, KhdaysPortalAsk ask)
{
    uint32_t head[9] = {0x314c504bu,        (uint32_t)list->npolys, (uint32_t)list->nverts, tex_bytes, pal_bytes, io_bytes,
                        list->swap_params, disp3dcnt,              (uint32_t)seen};
    int ok = fwrite(head, sizeof(head), 1, f) == 1;
    const size_t np = (size_t)list->npolys, nv = (size_t)list->nverts;
    ok = ok && fwrite(list->polys, sizeof(KhdaysG3dPolygon), np, f) == np;
    ok = ok && fwrite(list->verts, sizeof(KhdaysG3dVertex), nv, f) == nv;
    ok = ok && fwrite(tex, 1, tex_bytes, f) == tex_bytes && fwrite(pal, 1, pal_bytes, f) == pal_bytes &&
         fwrite(io, 1, io_bytes, f) == io_bytes;
    for (int i = 0; ok && i < list->npolys; ++i) {
        const int32_t id = list->polys[i].replacement;
        int before = id < 0;
        for (int k = 0; k < i && !before; ++k) {
            before = list->polys[k].replacement == id;
        }
        if (!before) {
            KhdaysPortalPicture p;
            const char *name = NULL;
            memset(&p, 0, sizeof(p));
            ask(id, &p, &name);
            p.id = id;
            p.name_bytes = name != NULL ? (uint32_t)strlen(name) : 0u;
            ok = fwrite(&p, sizeof(p), 1, f) == 1 &&
                 (p.name_bytes == 0u || fwrite(name, 1, p.name_bytes, f) == p.name_bytes);
        }
    }
    return ok;
}
#endif
