/* The character viewer: see viewer_gl.h. */
#include "viewer_gl.h"

#include "cast_gl.h"
#include "gl_api.h"

#include <math.h>
#include <string.h>

#define MOVES 512
#define TICKS 1000.0f          /* a second: the game counts in milliseconds (0x26ae0) */

static CastChar V;
static int move_slot[MOVES], moves;
static float lift;

int viewer_gl_count(void) { return cast_count(); }
const char *viewer_gl_name(int who) { return cast_name(who); }
void viewer_gl_free(void) { cast_free(&V); moves = 0; }

int viewer_gl_load(int who)
{
    viewer_gl_free();
    if (cast_load(&V, who) != 0) return -1;
    static const float d[3] = { -0.6f, -0.6f, 0.53f }, fwd[3] = { 0, 1, 0 };     /* (from the left, above and in front) */
    for (int i = 0; i < 3; i++) {
        V.g.sun_col[i] = V.pgl.sun_col[i] = 1.0f;
        V.g.ambient[i] = V.pgl.ambient[i] = 0.7f;
        V.pgl.sun_dir[i] = d[i];
    }
    char_gl_sun(&V.g, d);
    char_gl_view(&V.g, fwd);
    for (int a = 0; a < V.c.set[0].slots && moves < MOVES; a++) {
        const XbAnim *an = V.c.set[0].anim[a];
        if (an && (float)an->end / TICKS > 0.05f) move_slot[moves++] = a;
    }
    /* who sits on something (the wargs' riders) is that much higher than he was measured */
    const XbAnimSet *A = &V.c.set[0];
    float up = 0;
    if (moves && V.g.skin) {
        xbanim_skin(A, A->anim[move_slot[0]], 0, V.g.skin);
        for (int b = 0; b < A->bones; b++) {
            const float *B = A->bind[b], *K = V.g.skin[b];
            up += (B[12] * K[2] + B[13] * K[6] + B[14] * K[10] + K[14] - B[14]) / (float)A->bones;
        }
        lift = up > V.height * 0.2f ? up : 0.0f;
    }
    return moves;
}

static const XbAnim *anim_at(int move) { return V.have && move >= 0 && move < moves ? V.c.set[0].anim[move_slot[move]] : NULL; }
float viewer_gl_length(int move) { const XbAnim *a = anim_at(move); return a ? (float)a->end / TICKS : 0.0f; }

static void mul(float *o, const float *a, const float *b)           /* column-major 4 x 4 */
{
    float r[16];
    for (int c = 0; c < 4; c++)
        for (int q = 0; q < 4; q++) {
            float s = 0;
            for (int k = 0; k < 4; k++) s += a[k * 4 + q] * b[c * 4 + k];
            r[c * 4 + q] = s;
        }
    memcpy(o, r, sizeof r);
}

static int port[4];
void viewer_gl_port(int x, int y, int w, int h) { port[0] = x; port[1] = y; port[2] = w; port[3] = h; }

void viewer_gl_draw(int w, int h, int move, float t, int from, float from_t, float blend, float turn, float nearer, float up)
{
    int px = 0, py = 0;
    if (port[2] > 0 && port[3] > 0) { px = port[0]; py = port[1]; w = port[2]; h = port[3]; }
    port[2] = 0;
    if (!V.have) return;
    const XbAnim *a = anim_at(move), *b = anim_at(from);
    float ta = a ? t * TICKS : 0, tb = b ? from_t * TICKS : 0;
    if (a && ta > (float)a->end) ta = (float)a->end;
    if (b && tb > (float)b->end) tb = (float)b->end;
    glViewport(px, py, w, h);
    glClear(GL_DEPTH_BUFFER_BIT);
    const float fy = 1.0f / tanf(0.61f * 0.5f), fx = fy * (float)h / (float)w;      /* 35 degrees */
    /* as far away as it takes to have him in view (with room for his arms), then nearer */
    float tall = V.height * 1.6f, wide = V.width * 2.6f * (float)h / (float)w, D = (tall > wide ? tall : wide) * 0.5f * fy;
    float dist = D / nearer, mid = V.height * (nearer <= 1.0f ? 0.5f : 0.5f + (up - 0.5f) * (1.0f - 1.0f / nearer) * 1.1f);
    float n = dist * 0.05f, f = dist * 4.0f + 50.0f;
    const float P[16] = { fx, 0, 0, 0,  0, fy, 0, 0,  0, 0, (f + n) / (n - f), -1,  0, 0, 2 * f * n / (n - f), 0 };
    static const float S[16] = { 1, 0, 0, 0,  0, 0, -1, 0,  0, 1, 0, 0,  0, 0, 0, 1 };      /* x right, y ahead, z up */
    float VP[16], c = cosf(turn), s = sinf(turn);
    mul(VP, P, S);
    float M[16] = { c, s, 0, 0,  -s, c, 0, 0,  0, 0, 1, 0,  0, dist, -mid - V.low - lift + V.height * 0.02f, 1 };
    glEnable(GL_DEPTH_TEST);
    glDepthMask(GL_TRUE);
    char_gl_alpha = 1.0f;
    if (b && blend < 1.0f) char_gl_draw_blend(&V.g, b, tb, a, ta, blend, VP, M);
    else char_gl_draw(&V.g, a, ta, VP, M);
    for (int i = 0; i < V.nheld && V.g.skin; i++) {
        float W[16], PM[16];
        mul(W, V.g.skin[V.held[i].bone], V.c.set[0].bind[V.held[i].bone]);
        mul(PM, M, W);
        const float white[4] = { 1, 1, 1, 1 };
        props_gl_gloss = V.held[i].gloss;
        props_gl_draw_one(&V.pgl, V.held[i].prop, V.held[i].tex, PM, white, VP);
        props_gl_gloss = -1;
    }
    glDisable(GL_DEPTH_TEST);
}
