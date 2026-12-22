/* portal_log.h: when it saves, and what it writes (portal_read.py reads the file back) */
#include "portal_log.h"
#include <assert.h>
static const char *names[3] = {"HD/graphics/mo/mo#46/tex/uzu@uzu_pl", "floor", NULL};
static const char *name_of(int id) { return names[id]; }
static void ask(int32_t id, KhdaysPortalPicture *o, const char **n) { *n = names[id]; o->width = 7; }
static int run(KhdaysPortalLog *l, int seen, int n) { int c = 0; while (n--) c += khdays_portal_due(l, seen); return c; }
int main(int argc, char **argv)
{
    KhdaysG3dPolygon p[4]; KhdaysG3dVertex v[3]; KhdaysG3dList list;
    static unsigned char tex[64], pal[32], io[16];
    memset(p, 0, sizeof(p)); memset(v, 0, sizeof(v)); memset(&list, 0, sizeof(list));
    list.polys = p; list.verts = v; list.nverts = 3; list.npolys = 4; v[2].x = 5;
    p[0].replacement = 1; p[1].replacement = 1; p[2].replacement = 0; p[3].replacement = -1;
    p[3].flags = KHDAYS_G3D_SEQUENCE; p[3].pltt = 9;
    assert(khdays_portal_seen(&list, name_of) == 3);
    p[3].pltt = 4; assert(khdays_portal_seen(&list, name_of) == 1);
    list.npolys = 2; assert(khdays_portal_seen(&list, name_of) == 0); list.npolys = 4;
    KhdaysPortalLog l = {0};
    assert(run(&l, 0, 1000) == 0 && run(&l, 1, 39) == 0 && run(&l, 1, 1) == 1); /* steady first */
    assert(run(&l, 1, 5000) == 3 && !l.near_saved); /* one held for the mark */
    assert(run(&l, 3, 40) == 1 && l.near_saved && run(&l, 3, 5000) == 0);
    KhdaysPortalLog m = {0};
    for (int i = 0; i < 9; ++i) { run(&m, 2, 100); run(&m, 0, 5); }
    assert(m.mark_saves == 3 && run(&m, 1, 40) == 1); /* other marks do not use up the portal's */
    FILE *f = fopen(argv[argc - 1], "wb"); tex[3] = 9;
    assert(khdays_portal_write(f, &list, 5, 3, tex, sizeof tex, pal, sizeof pal, io, sizeof io, ask)); fclose(f);
    return 0;
}
