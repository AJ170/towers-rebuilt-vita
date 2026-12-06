/* Loading for pfxdraw_gl.c, kept apart: it needs xbox_pfx.h (the viewer's reader: frame
 * textures, the tag-700 asset), whose names clash with the game's fx/pfx.h. */
#include "pfxdraw_gl.h"
#include "xbox_pfx.h"
#include "xbox_props.h"
#include "props_gl.h"

#include <stdlib.h>
#include <string.h>

int pfx_machine_init(uint8_t *data, uint32_t size);   /* src/game/fx/pfx_machine.c */

static void mesh_draw(PfxDrawGL *g, int prop, const float model[16], const float rgba[4])
{
    const XbProps *P = g->mesh_props;
    if (!P || prop < 0 || prop >= P->prop_count) return;
    props_gl_draw_one(g->mesh_gl, prop, P->prop_texture ? P->prop_texture[prop] : -1, model, rgba, g->vp);
}

static void mesh_free(PfxDrawGL *g)
{
    if (g->mesh_gl) { props_gl_free(g->mesh_gl); free(g->mesh_gl); }
    if (g->mesh_props) { xbprops_free(g->mesh_props); free(g->mesh_props); }
    g->mesh_gl = g->mesh_props = NULL;
}

static int load(PfxDrawGL *g, const uint8_t *bundle, size_t size, int start_machine)
{
    memset(g, 0, sizeof *g);
    XbPfx p;
    if (xbpfx_load_bundle(&p, bundle, size) != 0) return -1;
    /* ClPfxMachine::initialize changes the asset in place (frame numbers -> texture indices)
       and keeps pointing into it: a copy of its own */
    uint8_t *copy = malloc(p.size);
    if (!copy) { xbpfx_free(&p); return -1; }
    memcpy(copy, p.data, p.size);
    if (start_machine && !pfx_machine_init(copy, (uint32_t)p.size)) { free(copy); xbpfx_free(&p); return -1; }
    /* the props of the mesh particles, read from the copy (it outlives the bundle) */
    XbProps *mp = calloc(1, sizeof *mp);
    PropsGL *mg = calloc(1, sizeof *mg);
    if (mp && mg && xbprops_load_pfx(mp, copy, p.size) == 0 && mp->prop_count && props_gl_init(mg, mp, NULL) == 0) {
        g->mesh_props = mp; g->mesh_gl = mg;
        g->mesh_draw = mesh_draw; g->mesh_free = mesh_free;
    } else {
        if (mp) xbprops_free(mp);
        free(mp); free(mg);
    }
    int r = pfxdraw_gl_init(g, p.frame_tex, p.frame_id, p.frame_count);
    g->asset = copy;
    xbpfx_free(&p);
    return r;
}

int pfxdraw_gl_load(PfxDrawGL *g, const uint8_t *bundle, size_t size) { return load(g, bundle, size, 1); }

int pfxdraw_gl_load_level(PfxDrawGL *g, const uint8_t *bundle, size_t size) { return load(g, bundle, size, 0); }
