/*
 * XPilot TNG: The Next Generation - Modern SDL3 Client
 * Asteroid effects: textured, faceted rock bodies and break-up bursts.
 *
 * Every asteroid shape gets a few irregular height meshes: Delaunay over
 * scattered points, hills rising from the outline times fractal noise,
 * plus some craters. The triangles are flat shaded like the wall
 * landscape (sdl3_terrain.c) under a light that stays fixed while the
 * mesh turns with the asteroid, on top of a rock texture from
 * lib/textures. The outline is still exactly the classic shape.
 *
 * The server sends only 4 bits of an asteroid's type, too few for the
 * looks, so a small tracker follows the asteroids from frame to frame:
 * a new one gets a random mesh and texture, the pieces of a broken one
 * inherit its texture. An asteroid that vanishes inside the view while
 * debris shows up there broke up: fragments, dust and sparks.
 * Purely cosmetic, client side only.
 */

#include "sdl3_client.h"
#include "gfx2d.h"
#include "astershape.h"

static bool fxAsteroids = true;

static xp_option_t asteroid_fx_options[] = {
    XP_BOOL_OPTION("fxAsteroids", true, &fxAsteroids, NULL,
                   XP_OPTFLAG_CONFIG_FX,
                   "Asteroids as textured, faceted rocks lit from the upper left;\n"
                   "they burst into tumbling fragments, dust and sparks.\n"),
};

void Store_asteroid_fx_options(void)
{
    STORE_OPTIONS(asteroid_fx_options);
}

static inline bool am_enabled(void)
{
    return fxAsteroids && !Fx_classic() && tng_renderer;
}

static inline float am_clamp01(float v)
{
    return v < 0.0f ? 0.0f : (v > 1.0f ? 1.0f : v);
}

/* ------------------------------------------------------------------ */
/* Meshes                                                             */
/* ------------------------------------------------------------------ */

#define AM_VARIANTS     6       /* meshes per shape */
#define AM_MAX_V        64
#define AM_MAX_T        128
#define AM_MAX_L        200
#define AM_DT_MAX       512     /* Delaunay work space */

/* light from the upper left, slightly above (world: y up, z towards viewer) */
static const float am_light[3] = { -0.50f, 0.60f, 0.62f };

static const int am_shape[NUM_ASTEROID_SHAPES][NUM_ASTEROID_POINTS][2] = {
    { ASTEROID_SHAPE_0 },
    { ASTEROID_SHAPE_1 },
};

typedef struct {
    int     nv, nt, nl;
    float   x[AM_MAX_V], y[AM_MAX_V];   /* shape units, radius 10, y up */
    uint8_t tri[AM_MAX_T][3];
    float   nrm[AM_MAX_T][3];           /* facet normals, z towards viewer */
    uint8_t line[AM_MAX_L][2];          /* lattice lines (inner edges) */
} am_mesh_t;

/* [shape][variant][0: coarse for small rocks, 1: dense] */
static am_mesh_t am_mesh[NUM_ASTEROID_SHAPES][AM_VARIANTS][2];
static bool      am_meshes_built;

static uint32_t am_rng;

static float am_rnd(void)
{
    am_rng = am_rng * 1664525u + 1013904223u;
    return (float)(am_rng >> 8) * (1.0f / 16777216.0f);
}

static float am_hash(int x, int y, uint32_t seed)
{
    uint32_t h = (uint32_t)x * 374761393u + (uint32_t)y * 668265263u + seed * 2246822519u;
    h = (h ^ (h >> 13)) * 1274126177u;
    h ^= h >> 16;
    return (float)(h & 0xffffff) / 16777215.0f;
}

static float am_noise(float x, float y, uint32_t seed)
{
    int xi = (int)floorf(x), yi = (int)floorf(y);
    float fx = x - (float)xi, fy = y - (float)yi;
    float u = fx * fx * (3.0f - 2.0f * fx), v = fy * fy * (3.0f - 2.0f * fy);
    float a = am_hash(xi, yi, seed), b = am_hash(xi + 1, yi, seed);
    float c = am_hash(xi, yi + 1, seed), d = am_hash(xi + 1, yi + 1, seed);
    float top = a + (b - a) * u, bot = c + (d - c) * u;
    return top + (bot - top) * v;
}

static float am_fbm(float x, float y, uint32_t seed)
{
    float sum = 0.0f, amp = 0.5f, norm = 0.0f, f = 0.16f;
    for (int o = 0; o < 4; o++) {
        sum += amp * am_noise(x * f + 7.0f, y * f + 3.0f, seed + (uint32_t)o * 101u);
        norm += amp;
        amp *= 0.5f;
        f *= 2.0f;
    }
    return sum / norm;
}

static bool am_inside(int s, float x, float y)
{
    bool in = false;
    for (int i = 0, j = NUM_ASTEROID_POINTS - 1; i < NUM_ASTEROID_POINTS; j = i++) {
        float xi = (float)am_shape[s][i][0], yi = (float)am_shape[s][i][1];
        float xj = (float)am_shape[s][j][0], yj = (float)am_shape[s][j][1];
        if ((yi > y) != (yj > y) && x < (xj - xi) * (y - yi) / (yj - yi) + xi)
            in = !in;
    }
    return in;
}

static float am_edge_dist(int s, float x, float y)
{
    float best = 1e9f;
    for (int i = 0; i < NUM_ASTEROID_POINTS; i++) {
        const int *a = am_shape[s][i], *b = am_shape[s][(i + 1) % NUM_ASTEROID_POINTS];
        float ax = (float)a[0], ay = (float)a[1];
        float ex = (float)b[0] - ax, ey = (float)b[1] - ay;
        float t = ((x - ax) * ex + (y - ay) * ey) / (ex * ex + ey * ey);
        t = am_clamp01(t);
        float dx = x - ax - t * ex, dy = y - ay - t * ey;
        best = fminf(best, sqrtf(dx * dx + dy * dy));
    }
    return best;
}

typedef struct {
    int    v[3];
    double cx, cy, r2;
} am_dtri_t;

static void am_circum(am_dtri_t *t, const float *px, const float *py)
{
    double ax = px[t->v[0]], ay = py[t->v[0]];
    double bx = px[t->v[1]], by = py[t->v[1]];
    double cx = px[t->v[2]], cy = py[t->v[2]];
    double d = 2.0 * (ax * (by - cy) + bx * (cy - ay) + cx * (ay - by));

    if (fabs(d) < 1e-12) {      /* degenerate: always replace it */
        t->cx = t->cy = 0.0;
        t->r2 = 1e30;
        return;
    }
    double a2 = ax * ax + ay * ay, b2 = bx * bx + by * by, c2 = cx * cx + cy * cy;
    t->cx = (a2 * (by - cy) + b2 * (cy - ay) + c2 * (ay - by)) / d;
    t->cy = (a2 * (cx - bx) + b2 * (ax - cx) + c2 * (bx - ax)) / d;
    t->r2 = (ax - t->cx) * (ax - t->cx) + (ay - t->cy) * (ay - t->cy);
}

/*
 * Bowyer-Watson over n points; px, py need room for 3 more (the super
 * triangle). Returns the number of triangles written to out.
 */
static int am_delaunay(int n, float *px, float *py, int (*out)[3], int max_out)
{
    static am_dtri_t tris[AM_DT_MAX];
    static int edges[AM_DT_MAX][2];
    int nt = 1, no = 0;

    px[n] = -1000.0f; py[n] = -1000.0f;
    px[n + 1] = 1000.0f; py[n + 1] = -1000.0f;
    px[n + 2] = 0.0f; py[n + 2] = 1000.0f;
    tris[0] = (am_dtri_t){ { n, n + 1, n + 2 }, 0, 0, 0 };
    am_circum(&tris[0], px, py);

    for (int i = 0; i < n; i++) {
        int ne = 0;
        for (int k = 0; k < nt; ) {
            double dx = px[i] - tris[k].cx, dy = py[i] - tris[k].cy;
            if (dx * dx + dy * dy < tris[k].r2) {
                for (int q = 0; q < 3 && ne < AM_DT_MAX; q++) {
                    edges[ne][0] = tris[k].v[q];
                    edges[ne][1] = tris[k].v[(q + 1) % 3];
                    ne++;
                }
                tris[k] = tris[--nt];
            } else {
                k++;
            }
        }
        /* edges shared by two removed triangles are inside the hole */
        for (int a = 0; a < ne; a++) {
            bool shared = false;
            for (int b = 0; b < ne; b++) {
                if (a != b && ((edges[a][0] == edges[b][0] && edges[a][1] == edges[b][1])
                               || (edges[a][0] == edges[b][1] && edges[a][1] == edges[b][0]))) {
                    shared = true;
                    break;
                }
            }
            if (shared || nt >= AM_DT_MAX)
                continue;
            tris[nt] = (am_dtri_t){ { edges[a][0], edges[a][1], i }, 0, 0, 0 };
            am_circum(&tris[nt], px, py);
            nt++;
        }
    }
    for (int k = 0; k < nt && no < max_out; k++) {
        if (tris[k].v[0] >= n || tris[k].v[1] >= n || tris[k].v[2] >= n)
            continue;
        out[no][0] = tris[k].v[0];
        out[no][1] = tris[k].v[1];
        out[no][2] = tris[k].v[2];
        no++;
    }
    return no;
}

static void am_build_mesh(am_mesh_t *m, int s, int variant, bool dense)
{
    float px[AM_MAX_V + 3], py[AM_MAX_V + 3], h[AM_MAX_V];
    float crater[3][4];
    int tri[AM_DT_MAX][3];
    const uint32_t nseed = 17u + (uint32_t)s * 101u + (uint32_t)variant * 53u;
    int n = 0, nb, nc = 0;

    am_rng = 900u + (uint32_t)s * 37u + (uint32_t)variant * 7919u + (dense ? 0u : 31u);
    const float rise = 2.6f + am_rnd() * 1.4f;
    const float height = 4.0f + am_rnd() * 2.5f;

    /* outline: the shape points, plus a point at a random place on each edge */
    for (int i = 0; i < NUM_ASTEROID_POINTS; i++) {
        const int *a = am_shape[s][i], *b = am_shape[s][(i + 1) % NUM_ASTEROID_POINTS];
        px[n] = (float)a[0];
        py[n] = (float)a[1];
        n++;
        if (dense) {
            float t = 0.35f + 0.3f * am_rnd();
            px[n] = (float)a[0] + (float)(b[0] - a[0]) * t;
            py[n] = (float)a[1] + (float)(b[1] - a[1]) * t;
            n++;
        }
    }
    nb = n;

    /* inside: dart throwing with a minimum distance, irregular but even */
    const float md = dense ? 2.0f : 3.4f;
    const int want = dense ? 34 : 9;
    for (int tries = 0; tries < 3000 && n - nb < want && n < AM_MAX_V; tries++) {
        float x = (am_rnd() * 2.0f - 1.0f) * 10.0f, y = (am_rnd() * 2.0f - 1.0f) * 10.0f;
        bool ok = am_inside(s, x, y) && am_edge_dist(s, x, y) >= md * 0.55f;
        for (int k = 0; ok && k < n; k++)
            if ((px[k] - x) * (px[k] - x) + (py[k] - y) * (py[k] - y) < md * md)
                ok = false;
        if (ok) {
            px[n] = x;
            py[n] = y;
            n++;
        }
    }

    /* craters: a bowl with a raised rim */
    int want_c = 1 + (int)(am_rnd() * 3.0f);
    for (int k = 0; k < want_c && nc < 3; k++) {
        for (int t = 0; t < 50; t++) {
            float x = (am_rnd() * 2.0f - 1.0f) * 7.0f, y = (am_rnd() * 2.0f - 1.0f) * 7.0f;
            if (am_inside(s, x, y) && am_edge_dist(s, x, y) > 2.5f) {
                crater[nc][0] = x;
                crater[nc][1] = y;
                crater[nc][2] = 1.8f + am_rnd() * 2.2f;
                crater[nc][3] = 0.6f + am_rnd() * 0.6f;
                nc++;
                break;
            }
        }
    }

    for (int i = 0; i < n; i++) {
        if (i < nb) {
            h[i] = 0.0f;
            continue;
        }
        float d = am_edge_dist(s, px[i], py[i]);
        float hh = height * (1.0f - expf(-d / rise)) * (0.4f + 1.2f * am_fbm(px[i], py[i], nseed));
        for (int k = 0; k < nc; k++) {
            float dx = px[i] - crater[k][0], dy = py[i] - crater[k][1];
            float q = sqrtf(dx * dx + dy * dy) / crater[k][2];
            if (q < 1.0f)
                hh -= crater[k][3] * height * 0.45f * (1.0f - q * q);
            else if (q < 1.5f)
                hh += crater[k][3] * height * 0.18f * sinf((q - 1.0f) / 0.5f * (float)M_PI);
        }
        h[i] = hh;
    }

    int nt = am_delaunay(n, px, py, tri, AM_DT_MAX);

    m->nv = n;
    for (int i = 0; i < n; i++) {
        m->x[i] = px[i];
        m->y[i] = py[i];
    }
    m->nt = 0;
    for (int k = 0; k < nt && m->nt < AM_MAX_T; k++) {
        const int *t = tri[k];
        float mx = (px[t[0]] + px[t[1]] + px[t[2]]) / 3.0f;
        float my = (py[t[0]] + py[t[1]] + py[t[2]]) / 3.0f;
        if (!am_inside(s, mx, my))
            continue;           /* hull triangle over a concave dent */

        float ux = px[t[1]] - px[t[0]], uy = py[t[1]] - py[t[0]], uz = h[t[1]] - h[t[0]];
        float vx = px[t[2]] - px[t[0]], vy = py[t[2]] - py[t[0]], vz = h[t[2]] - h[t[0]];
        float nx = uy * vz - uz * vy, ny = uz * vx - ux * vz, nz = ux * vy - uy * vx;
        float len = sqrtf(nx * nx + ny * ny + nz * nz);
        if (len < 1e-6f)
            continue;
        if (nz < 0.0f) {
            nx = -nx;
            ny = -ny;
            nz = -nz;
        }
        for (int q = 0; q < 3; q++)
            m->tri[m->nt][q] = (uint8_t)t[q];
        m->nrm[m->nt][0] = nx / len;
        m->nrm[m->nt][1] = ny / len;
        m->nrm[m->nt][2] = nz / len;
        m->nt++;
    }

    /* lattice lines: every inner edge once (the outline is drawn separately) */
    m->nl = 0;
    for (int k = 0; k < m->nt; k++) {
        for (int q = 0; q < 3; q++) {
            int a = m->tri[k][q], b = m->tri[k][(q + 1) % 3];
            if (a > b) {
                int tmp = a;
                a = b;
                b = tmp;
            }
            if (b < nb && (b - a == 1 || (a == 0 && b == nb - 1)))
                continue;
            bool dup = false;
            for (int l = 0; l < m->nl && !dup; l++)
                dup = m->line[l][0] == a && m->line[l][1] == b;
            if (!dup && m->nl < AM_MAX_L) {
                m->line[m->nl][0] = (uint8_t)a;
                m->line[m->nl][1] = (uint8_t)b;
                m->nl++;
            }
        }
    }
}

static void am_build_all(void)
{
    for (int s = 0; s < NUM_ASTEROID_SHAPES; s++)
        for (int v = 0; v < AM_VARIANTS; v++)
            for (int d = 0; d < 2; d++)
                am_build_mesh(&am_mesh[s][v][d], s, v, d != 0);
    am_meshes_built = true;
}

/* ------------------------------------------------------------------ */
/* Textures                                                           */
/* ------------------------------------------------------------------ */

static const char *const am_tex_names[] = {
    "limestone.ppm", "structurewall.pnm", "moon.ppm", "dirt12.jpg.pnm",
    "dirt4.gif.pnm", "asteroid.ppm", "mar004.ppm", "misc134.ppm",
    "tx8.ppm", "mars_soil.pnm", "bakedmud.pnm", "bark1.gif.pnm",
    "glass.pnm", "tex27.ppm", "tex.ppm", "lava1.jpg.pnm",
    "tex47.ppm", "blackwhite_gravel.pnm",
};
#define AM_NUM_TEX ((int)SDL_arraysize(am_tex_names))

typedef struct {
    SDL_Texture *tex;
    int          w, h;
    float        avg[3];        /* mean color, for the fragments */
} am_tex_t;

static am_tex_t am_tex[AM_NUM_TEX];
static int      am_tex_ok[AM_NUM_TEX];  /* indices of the loaded ones */
static int      am_num_tex_ok;
static bool     am_tex_tried;

static void am_free_picture(xp_picture_t *pic)
{
    int count = pic->count < 0 ? -pic->count : pic->count;
    if (pic->data) {
        for (int f = 0; f < count; f++)
            free(pic->data[f]);
        free(pic->data);
    }
    free(pic->bbox);
    memset(pic, 0, sizeof(*pic));
}

static void am_load_textures(void)
{
    if (am_tex_tried || !tng_renderer)
        return;
    am_tex_tried = true;
    am_num_tex_ok = 0;

    for (int i = 0; i < AM_NUM_TEX; i++) {
        xp_picture_t pic;
        memset(&pic, 0, sizeof(pic));
        if (Picture_init(&pic, am_tex_names[i], 1) != 0) {
            am_free_picture(&pic);
            continue;
        }
        int w = (int)pic.width, h = (int)pic.height;
        SDL_Surface *surf = w > 0 && h > 0 ? SDL_CreateSurface(w, h, SDL_PIXELFORMAT_ARGB8888) : NULL;
        if (!surf) {
            am_free_picture(&pic);
            continue;
        }
        double sum[3] = { 0, 0, 0 };
        for (int y = 0; y < h; y++) {
            Uint32 *row = (Uint32 *)((Uint8 *)surf->pixels + y * surf->pitch);
            for (int x = 0; x < w; x++) {
                RGB_COLOR c = Picture_get_pixel(&pic, 0, x, y);
                Uint32 r = RED_VALUE(c), g = GREEN_VALUE(c), b = BLUE_VALUE(c);
                row[x] = 0xff000000u | (r << 16) | (g << 8) | b;
                sum[0] += r;
                sum[1] += g;
                sum[2] += b;
            }
        }
        am_free_picture(&pic);

        SDL_Texture *tex = SDL_CreateTextureFromSurface(tng_renderer, surf);
        SDL_DestroySurface(surf);
        if (!tex)
            continue;
        /* the texture turns with the rock: smooth sampling, no pixel crawl */
        SDL_SetTextureScaleMode(tex, SDL_SCALEMODE_LINEAR);
        SDL_SetTextureBlendMode(tex, SDL_BLENDMODE_BLEND);
        am_tex[i].tex = tex;
        am_tex[i].w = w;
        am_tex[i].h = h;
        for (int c = 0; c < 3; c++)
            am_tex[i].avg[c] = (float)(sum[c] / ((double)w * h * 255.0));
        am_tex_ok[am_num_tex_ok++] = i;
    }
    if (am_num_tex_ok == 0)
        warn("FX: no asteroid textures found, drawing plain rock.");
}

/* ------------------------------------------------------------------ */
/* Tracker                                                            */
/* ------------------------------------------------------------------ */

#define AM_MAX_TRACKS   256
#define AM_MAX_PENDING  16
#define AM_MAX_VANISHED 64

typedef struct {
    float   x, y;           /* world pixels */
    float   vx, vy;         /* world pixels per frame */
    float   tox, toy;       /* texture offset, texture pixels */
    long    loop;
    uint8_t type, size, variant;
    int8_t  tex;            /* -1: plain rock */
    bool    has_vel, matched, dead;
} am_track_t;

typedef struct {
    float x, y, vx, vy;
    int   size, tex;
} am_gone_t;

static am_track_t am_tracks[AM_MAX_TRACKS];
static int        am_num_tracks;
static long       am_loop = -1;
static am_gone_t  am_pending[AM_MAX_PENDING];
static int        am_num_pending;

static inline float am_radius(int size)
{
    return 10.0f * 1.4f * (float)size;      /* as drawn */
}

static void am_new_look(am_track_t *t, int tex)
{
    t->variant = (uint8_t)SDL_rand(AM_VARIANTS);
    if (tex < 0 && am_num_tex_ok > 0)
        tex = am_tex_ok[SDL_rand(am_num_tex_ok)];
    t->tex = (int8_t)tex;
    /* keep the texture inside its bounds if it is big enough, no wrapping needed */
    float r = am_radius(t->size);
    int w = tex >= 0 ? am_tex[tex].w : 128, h = tex >= 0 ? am_tex[tex].h : 128;
    t->tox = (float)w > 2.0f * r ? r + SDL_randf() * ((float)w - 2.0f * r) : SDL_randf() * (float)w;
    t->toy = (float)h > 2.0f * r ? r + SDL_randf() * ((float)h - 2.0f * r) : SDL_randf() * (float)h;
}

/* Once per received frame, before anything is drawn. */
void Fx_asteroids_frame_begin(void)
{
    static int match[AM_MAX_TRACKS * 2];
    am_gone_t gone[AM_MAX_VANISHED];
    int ngone = 0;

    if (!am_enabled()) {
        am_num_tracks = 0;
        am_num_pending = 0;
        am_loop = -1;
        return;
    }
    long dl = loops - am_loop;
    if (am_loop >= 0 && dl == 0)
        return;                         /* the same server frame again */
    bool fresh = am_loop < 0 || dl < 0 || dl > 3;
    if (fresh) {
        if (dl < 0 || dl > 50)
            am_num_tracks = 0;          /* stale: start over */
        dl = 1;
    }
    am_loop = loops;
    am_num_pending = 0;
    am_load_textures();

    for (int k = 0; k < am_num_tracks; k++)
        am_tracks[k].matched = false;

    int na = num_asteroids < (int)SDL_arraysize(match) ? num_asteroids : (int)SDL_arraysize(match);

    /* known asteroids: the nearest unmatched track of the same type and size */
    for (int i = 0; i < na; i++) {
        const asteroid_t *a = &asteroid_ptr[i];
        int best = -1;
        float bd = 1e30f;
        for (int k = 0; k < am_num_tracks; k++) {
            am_track_t *t = &am_tracks[k];
            if (t->matched || t->type != a->type || t->size != a->size)
                continue;
            /* generous: bounces and hits change the course within a frame */
            float px = t->x, py = t->y, lim = 40.0f * (float)dl;
            if (t->has_vel) {
                px += t->vx * (float)dl;
                py += t->vy * (float)dl;
                lim = 30.0f + 6.0f * (float)dl;
            }
            float dx = Fx_wrap_dx((float)a->x - px), dy = Fx_wrap_dy((float)a->y - py);
            float d2 = dx * dx + dy * dy;
            if (d2 < lim * lim && d2 < bd) {
                bd = d2;
                best = k;
            }
        }
        match[i] = best;
        if (best < 0)
            continue;
        am_track_t *t = &am_tracks[best];
        float vx = Fx_wrap_dx((float)a->x - t->x) / (float)dl;
        float vy = Fx_wrap_dy((float)a->y - t->y) / (float)dl;
        t->vx = t->has_vel ? 0.5f * (t->vx + vx) : vx;
        t->vy = t->has_vel ? 0.5f * (t->vy + vy) : vy;
        t->has_vel = true;
        t->x = (float)a->x;
        t->y = (float)a->y;
        t->loop = loops;
        t->matched = true;
    }

    /* tracks without an asteroid: gone inside the view means maybe broken */
    for (int k = 0; k < am_num_tracks; k++) {
        am_track_t *t = &am_tracks[k];
        if (t->matched)
            continue;
        float px = t->x + (t->has_vel ? t->vx * (float)dl : 0.0f);
        float py = t->y + (t->has_vel ? t->vy * (float)dl : 0.0f);
        if (!fresh && loops - t->loop <= 3 && Fx_in_server_view(px, py, 20.0f)) {
            am_gone_t g = { px, py, t->vx, t->vy, t->size, t->tex };
            if (ngone < AM_MAX_VANISHED)
                gone[ngone++] = g;
            if (am_num_pending < AM_MAX_PENDING)
                am_pending[am_num_pending++] = g;
            t->dead = true;
        } else if (loops - t->loop > 3) {
            t->dead = true;
        }
    }

    /* new asteroids: pieces of a broken one keep its texture */
    for (int i = 0; i < na; i++) {
        if (match[i] >= 0 || am_num_tracks >= AM_MAX_TRACKS)
            continue;
        const asteroid_t *a = &asteroid_ptr[i];
        int tex = -1;
        for (int g = 0; g < ngone && tex < 0; g++) {
            float dx = Fx_wrap_dx((float)a->x - gone[g].x), dy = Fx_wrap_dy((float)a->y - gone[g].y);
            float r = 2.5f * am_radius(gone[g].size);
            if (gone[g].size == a->size + 1 && dx * dx + dy * dy < r * r)
                tex = gone[g].tex;
        }
        am_track_t *t = &am_tracks[am_num_tracks++];
        memset(t, 0, sizeof(*t));
        t->x = (float)a->x;
        t->y = (float)a->y;
        t->type = a->type;
        t->size = a->size;
        t->loop = loops;
        t->matched = true;
        am_new_look(t, tex);
    }

    for (int k = 0; k < am_num_tracks; ) {
        if (am_tracks[k].dead)
            am_tracks[k] = am_tracks[--am_num_tracks];
        else
            k++;
    }
}

/* The track of an asteroid drawn at world position x, y (any wrap copy). */
static const am_track_t *am_find_track(int x, int y, int type, int size)
{
    for (int k = 0; k < am_num_tracks; k++) {
        const am_track_t *t = &am_tracks[k];
        if (t->type != type || t->size != size || t->loop != am_loop)
            continue;
        if (fabsf(Fx_wrap_dx((float)x - t->x)) < 0.5f && fabsf(Fx_wrap_dy((float)y - t->y)) < 0.5f)
            return t;
    }
    return NULL;
}

/* ------------------------------------------------------------------ */
/* Fragments                                                          */
/* ------------------------------------------------------------------ */

#define AM_MAX_CHUNKS   192
#define AM_CHUNK_PTS    5

typedef struct {
    float x, y, vx, vy;     /* world pixels, per second */
    float rot, vrot;
    float age, life;
    float shade;
    float col[3];
    float px[AM_CHUNK_PTS], py[AM_CHUNK_PTS];
    int   n;
} am_chunk_t;

static am_chunk_t am_chunks[AM_MAX_CHUNKS];
static int        am_num_chunks;

static void am_spawn_chunks(const am_gone_t *g, float vx, float vy)
{
    static const float plain[3] = { 0.36f, 0.32f, 0.28f };
    const float *col = g->tex >= 0 ? am_tex[g->tex].avg : plain;
    float r = am_radius(g->size);
    int n = Fx_count(5.0f + 3.0f * (float)g->size);

    for (int i = 0; i < n && am_num_chunks < AM_MAX_CHUNKS; i++) {
        am_chunk_t *c = &am_chunks[am_num_chunks++];
        float a = SDL_randf() * 2.0f * (float)M_PI, sp = 30.0f + SDL_randf() * 70.0f;
        c->x = g->x + cosf(a) * r * 0.4f;
        c->y = g->y + sinf(a) * r * 0.4f;
        c->vx = vx + cosf(a) * sp;
        c->vy = vy + sinf(a) * sp;
        c->rot = SDL_randf() * 6.283f;
        c->vrot = (SDL_randf() - 0.5f) * 8.0f;
        c->age = 0.0f;
        c->life = 1.4f + SDL_randf() * 0.8f;
        c->shade = 0.7f + SDL_randf() * 0.5f;
        for (int k = 0; k < 3; k++)
            c->col[k] = col[k];
        c->n = 4 + SDL_rand(2);
        float cs = 1.5f + SDL_randf() * (1.5f + 0.8f * (float)g->size);
        for (int k = 0; k < c->n; k++) {
            float t = (float)k / (float)c->n * 2.0f * (float)M_PI;
            float rr = cs * (0.6f + 0.5f * SDL_randf());
            c->px[k] = cosf(t) * rr;
            c->py[k] = sinf(t) * rr;
        }
    }
}

/* After this frame's debris was seen: which vanished asteroids broke up? */
void Fx_asteroids_resolve(void)
{
    float send = (float)spark_rand / 128.0f;    /* share of debris the server sends */

    if (!am_enabled()) {
        am_num_pending = 0;
        return;
    }
    for (int i = 0; i < am_num_pending; i++) {
        const am_gone_t *g = &am_pending[i];
        /* no debris, no break-up: e.g. dropped by the object limit */
        if (send >= 0.05f && Fx_debris_near(g->x, g->y, am_radius(g->size) + 60.0f) < 2)
            continue;
        float tps = Fx_ticks_per_sec();
        Fx_spawn_rock_burst(g->x, g->y, g->vx * tps, g->vy * tps, g->size);
        am_spawn_chunks(g, g->vx * tps, g->vy * tps);
    }
    am_num_pending = 0;
}

/* Outline lit by the screen light: bright towards it, dim away from it. */
static void am_lit_outline(const SDL_FPoint *p, int n, float r, float g, float b, float alpha)
{
    /* screen light: the world light with y flipped */
    float lx = am_light[0], ly = -am_light[1], ll = sqrtf(lx * lx + ly * ly);
    float area2 = 0.0f;

    lx /= ll;
    ly /= ll;
    for (int i = 0; i < n; i++) {
        SDL_FPoint a = p[i], c = p[(i + 1) % n];
        area2 += a.x * c.y - c.x * a.y;
    }
    SDL_SetRenderDrawBlendMode(tng_renderer, SDL_BLENDMODE_BLEND);
    for (int i = 0; i < n; i++) {
        SDL_FPoint a = p[i], c = p[(i + 1) % n];
        float ex = c.x - a.x, ey = c.y - a.y, el = sqrtf(ex * ex + ey * ey);
        if (el < 1e-4f)
            continue;
        float nx = ey / el, ny = -ex / el;
        if (area2 < 0.0f) {
            nx = -nx;
            ny = -ny;
        }
        float k = 0.25f + 0.75f * (0.5f + 0.5f * (nx * lx + ny * ly));
        SDL_SetRenderDrawColor(tng_renderer, (Uint8)(am_clamp01(r * k) * 255.0f),
                               (Uint8)(am_clamp01(g * k) * 255.0f),
                               (Uint8)(am_clamp01(b * k) * 255.0f),
                               (Uint8)(am_clamp01(alpha) * 255.0f));
        SDL_RenderLine(tng_renderer, a.x, a.y, c.x, c.y);
    }
}

void Fx_asteroid_chunks_render(float dt)
{
    SDL_Vertex v[(AM_CHUNK_PTS - 2) * 3];

    if (!am_enabled()) {
        am_num_chunks = 0;
        return;
    }
    float scale = clData.fscale;
    for (int i = 0; i < am_num_chunks; ) {
        am_chunk_t *c = &am_chunks[i];
        c->age += dt;
        if (c->age >= c->life) {
            am_chunks[i] = am_chunks[--am_num_chunks];
            continue;
        }
        float damp = expf(-0.6f * dt);
        c->vx *= damp;
        c->vy *= damp;
        c->x += c->vx * dt;
        c->y += c->vy * dt;
        c->rot += c->vrot * dt;
        i++;

        float sx, sy;
        if (!Fx_world_to_screen(c->x, c->y, &sx, &sy))
            continue;
        float t = c->age / c->life;
        float alpha = t < 0.7f ? 1.0f : 1.0f - (t - 0.7f) / 0.3f;
        float cr = cosf(c->rot), sr = sinf(c->rot);
        SDL_FPoint p[AM_CHUNK_PTS];
        for (int k = 0; k < c->n; k++) {
            float wx = c->px[k] * cr - c->py[k] * sr, wy = c->px[k] * sr + c->py[k] * cr;
            p[k] = (SDL_FPoint){ sx + wx * scale, sy - wy * scale };
        }
        /* tumbling: the brightness follows the turn */
        float k = c->shade * (0.55f + 0.45f * (0.5f + 0.5f * sinf(c->rot * 1.7f)));
        SDL_FColor fc = { am_clamp01(c->col[0] * 0.9f * k), am_clamp01(c->col[1] * 0.9f * k),
                          am_clamp01(c->col[2] * 0.9f * k), alpha };
        int nv = 0;
        for (int q = 1; q + 1 < c->n; q++) {
            v[nv++] = (SDL_Vertex){ p[0], fc, { 0, 0 } };
            v[nv++] = (SDL_Vertex){ p[q], fc, { 0, 0 } };
            v[nv++] = (SDL_Vertex){ p[q + 1], fc, { 0, 0 } };
        }
        SDL_SetRenderDrawBlendMode(tng_renderer, SDL_BLENDMODE_BLEND);
        SDL_RenderGeometry(tng_renderer, NULL, v, nv, NULL, 0);
        if (t < 0.25f) {        /* still glowing from the impact */
            SDL_FColor hot = { 1.0f, 0.59f, 0.24f, 0.6f * (1.0f - t / 0.25f) };
            for (int q = 0; q < nv; q++)
                v[q].color = hot;
            SDL_SetRenderDrawBlendMode(tng_renderer, SDL_BLENDMODE_ADD);
            SDL_RenderGeometry(tng_renderer, NULL, v, nv, NULL, 0);
        }
        am_lit_outline(p, c->n, 0.86f, 0.80f, 0.72f, alpha);
    }
    SDL_SetRenderDrawBlendMode(tng_renderer, SDL_BLENDMODE_BLEND);
}

/* ------------------------------------------------------------------ */
/* Drawing                                                            */
/* ------------------------------------------------------------------ */

/*
 * Draw an asteroid at world position x, y (as Gui_paint_asteroid gets
 * it). Returns false if the classic outline should be drawn instead.
 */
bool Fx_paint_asteroid(int x, int y, int type, int rot, int size)
{
    static SDL_Vertex tv[AM_MAX_V], sv[AM_MAX_T * 3], dv[AM_MAX_T * 3];
    static int idx[AM_MAX_T * 3];
    static const float rock[3] = { 0.47f, 0.43f, 0.39f };   /* plain, no texture */

    if (!am_enabled() || size <= 0)
        return false;
    if (!am_meshes_built)
        am_build_all();
    am_load_textures();

    const int s = type % NUM_ASTEROID_SHAPES;
    const am_track_t *t = am_find_track(x, y, type, size);
    int variant, tex;
    float tox, toy;
    if (t) {
        variant = t->variant;
        tex = t->tex;
        tox = t->tox;
        toy = t->toy;
    } else {                    /* not tracked (yet): a look from the type */
        variant = type % AM_VARIANTS;
        tex = am_num_tex_ok > 0 ? am_tex_ok[type % am_num_tex_ok] : -1;
        tox = toy = 64.0f;
    }

    const float sc = clData.fscale;
    const float k = 1.4f * (float)size;
    const float cx = (float)PLAYFIELD_X + WINSCALE_f((float)X(x));
    const float cy = WINSCALE_f((float)Y(y));
    const float R = 10.0f * k * sc;     /* screen radius */
    const am_mesh_t *m = &am_mesh[s][variant][R >= 30.0f ? 1 : 0];
    const float ang = (float)rot * 2.0f * (float)M_PI / (float)RES;
    const float c = cosf(ang), sn = sinf(ang);

    const float ll = sqrtf(am_light[0] * am_light[0] + am_light[1] * am_light[1]
                           + am_light[2] * am_light[2]);
    const float lx = am_light[0] / ll, ly = am_light[1] / ll, lz = am_light[2] / ll;

    /* mesh in screen space; it turns with rot, like the classic outline */
    for (int i = 0; i < m->nv; i++) {
        float wx = (m->x[i] * c - m->y[i] * sn) * k, wy = (m->x[i] * sn + m->y[i] * c) * k;
        tv[i].position = (SDL_FPoint){ cx + wx * sc, cy - wy * sc };
        tv[i].color = (SDL_FColor){ 1.0f, 1.0f, 1.0f, 1.0f };
        if (tex >= 0) {
            /* texture fixed to the rock, 1 texel per world pixel */
            tv[i].tex_coord = (SDL_FPoint){ (tox + m->x[i] * k) / (float)am_tex[tex].w,
                                            (toy - m->y[i] * k) / (float)am_tex[tex].h };
        } else {
            tv[i].tex_coord = (SDL_FPoint){ 0.0f, 0.0f };
            tv[i].color = (SDL_FColor){ rock[0], rock[1], rock[2], 1.0f };
        }
    }
    for (int f = 0; f < m->nt; f++)
        for (int q = 0; q < 3; q++)
            idx[f * 3 + q] = m->tri[f][q];

    /* base: the texture, or the plain rock color under the facets (covers seams) */
    SDL_SetRenderDrawBlendMode(tng_renderer, SDL_BLENDMODE_BLEND);
    SDL_RenderGeometry(tng_renderer, tex >= 0 ? am_tex[tex].tex : NULL,
                       tv, m->nv, idx, m->nt * 3);

    /* facets: flat shading from the turned normal against the fixed light */
    int ns = 0, nd = 0;
    for (int f = 0; f < m->nt; f++) {
        const float *n = m->nrm[f];
        float rx = n[0] * c - n[1] * sn, ry = n[0] * sn + n[1] * c;
        float sh = (rx * lx + ry * ly + n[2] * lz) / lz;
        sh = sh < 0.45f ? 0.45f : (sh > 1.55f ? 1.55f : sh);
        SDL_FColor col;
        SDL_Vertex *o;
        if (tex < 0) {
            col = (SDL_FColor){ am_clamp01(rock[0] * sh), am_clamp01(rock[1] * sh),
                                am_clamp01(rock[2] * sh), 1.0f };
            o = &sv[ns];
            ns += 3;
        } else if (sh < 0.999f) {               /* MOD pass: darken */
            col = (SDL_FColor){ sh, sh, sh, 1.0f };
            o = &sv[ns];
            ns += 3;
        } else if (sh > 1.001f) {               /* ADD pass: a little light */
            col = (SDL_FColor){ (sh - 1.0f) * 0.45f, (sh - 1.0f) * 0.42f,
                                (sh - 1.0f) * 0.38f, 1.0f };
            o = &dv[nd];
            nd += 3;
        } else {
            continue;
        }
        for (int q = 0; q < 3; q++) {
            o[q].position = tv[m->tri[f][q]].position;
            o[q].color = col;
            o[q].tex_coord = (SDL_FPoint){ 0.0f, 0.0f };
        }
    }
    if (ns >= 3) {
        SDL_SetRenderDrawBlendMode(tng_renderer, tex < 0 ? SDL_BLENDMODE_BLEND : SDL_BLENDMODE_MOD);
        SDL_RenderGeometry(tng_renderer, NULL, sv, ns, NULL, 0);
    }
    if (nd >= 3) {
        SDL_SetRenderDrawBlendMode(tng_renderer, SDL_BLENDMODE_ADD);
        SDL_RenderGeometry(tng_renderer, NULL, dv, nd, NULL, 0);
    }
    SDL_SetRenderDrawBlendMode(tng_renderer, SDL_BLENDMODE_BLEND);

    /* lattice lines, like fxTerrainMesh; left out on small rocks */
    if (R > 18.0f) {
        if (tex >= 0)
            SDL_SetRenderDrawColor(tng_renderer, 255, 255, 255, 26);
        else
            SDL_SetRenderDrawColor(tng_renderer, (Uint8)(am_clamp01(rock[0] * 1.7f + 0.04f) * 255.0f),
                                   (Uint8)(am_clamp01(rock[1] * 1.7f + 0.04f) * 255.0f),
                                   (Uint8)(am_clamp01(rock[2] * 1.7f + 0.04f) * 255.0f), 77);
        for (int l = 0; l < m->nl; l++) {
            SDL_FPoint a = tv[m->line[l][0]].position, b = tv[m->line[l][1]].position;
            SDL_RenderLine(tng_renderer, a.x, a.y, b.x, b.y);
        }
    }

    /* outline: exactly the classic shape, lit by the same light */
    SDL_FPoint p[NUM_ASTEROID_POINTS];
    for (int i = 0; i < NUM_ASTEROID_POINTS; i++) {
        float ox = (float)am_shape[s][i][0], oy = (float)am_shape[s][i][1];
        float wx = (ox * c - oy * sn) * k, wy = (ox * sn + oy * c) * k;
        p[i] = (SDL_FPoint){ cx + wx * sc, cy - wy * sc };
    }
    am_lit_outline(p, NUM_ASTEROID_POINTS, 0.92f, 0.87f, 0.80f, 1.0f);
    return true;
}

void Fx_asteroid_cleanup(void)
{
    for (int i = 0; i < AM_NUM_TEX; i++) {
        if (am_tex[i].tex)
            SDL_DestroyTexture(am_tex[i].tex);
        am_tex[i].tex = NULL;
    }
    am_num_tex_ok = 0;
    am_tex_tried = false;
    am_num_tracks = 0;
    am_num_pending = 0;
    am_num_chunks = 0;
    am_loop = -1;
}
