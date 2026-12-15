/*
 * XPilot TNG: The Next Generation - Modern SDL3 Client
 * Overlay panel primitives: translucent rounded panels and dots.
 */

#include "sdl3_client.h"

#define CORNER_SEGS 6
#define MAX_PTS     (4 * (CORNER_SEGS + 1))

#define PANEL_BG_ALPHA 0.55f
static const SDL_FColor panel_border = { 1.0f, 1.0f, 1.0f, 0.12f };

/* Outline of a rounded rectangle, clockwise, MAX_PTS points. */
static int Rounded_rect_points(SDL_FPoint *pts, float x, float y, float w, float h, float r)
{
    if (r > w / 2) r = w / 2;
    if (r > h / 2) r = h / 2;

    const float cx[4] = { x + w - r, x + w - r, x + r,     x + r };
    const float cy[4] = { y + r,     y + h - r, y + h - r, y + r };
    int n = 0;

    for (int c = 0; c < 4; c++) {
        float a0 = -SDL_PI_F / 2 + c * SDL_PI_F / 2;
        for (int i = 0; i <= CORNER_SEGS; i++) {
            float a = a0 + (SDL_PI_F / 2) * i / CORNER_SEGS;
            pts[n].x = cx[c] + r * SDL_cosf(a);
            pts[n].y = cy[c] + r * SDL_sinf(a);
            n++;
        }
    }
    return n;
}

static void Fill_fan(const SDL_FPoint *pts, int n, float cx, float cy, SDL_FColor col)
{
    SDL_Vertex v[MAX_PTS + 1];
    int idx[3 * MAX_PTS];
    int ni = 0;

    v[0] = (SDL_Vertex){ { cx, cy }, col, { 0, 0 } };
    for (int i = 0; i < n; i++) {
        v[i + 1] = (SDL_Vertex){ pts[i], col, { 0, 0 } };
        idx[ni++] = 0;
        idx[ni++] = i + 1;
        idx[ni++] = (i + 1) % n + 1;
    }
    SDL_RenderGeometry(tng_renderer, NULL, v, n + 1, idx, ni);
}

/* Rounded panel in color bg with a faint border. */
void SDL3_Fill_Panel_Color(float x, float y, float w, float h, float radius, SDL_FColor bg)
{
    SDL_FPoint pts[MAX_PTS + 1];
    int n = Rounded_rect_points(pts, x, y, w, h, radius);

    Fill_fan(pts, n, x + w / 2, y + h / 2, bg);
    pts[n] = pts[0];
    SDL_SetRenderDrawColorFloat(tng_renderer, panel_border.r, panel_border.g,
                                panel_border.b, panel_border.a);
    SDL_RenderLines(tng_renderer, pts, n + 1);
}

/* Rounded black panel with a faint border, bg_alpha 1.0 is opaque. */
void SDL3_Fill_Panel_Alpha(float x, float y, float w, float h, float radius, float bg_alpha)
{
    SDL3_Fill_Panel_Color(x, y, w, h, radius, (SDL_FColor){ 0.0f, 0.0f, 0.0f, bg_alpha });
}

/* Translucent panel: the common overlay look. */
void SDL3_Fill_Panel(float x, float y, float w, float h, float radius)
{
    SDL3_Fill_Panel_Alpha(x, y, w, h, radius, PANEL_BG_ALPHA);
}

void SDL3_Fill_Dot(float cx, float cy, float r, SDL_FColor col)
{
    SDL_FPoint pts[MAX_PTS];
    int n = Rounded_rect_points(pts, cx - r, cy - r, 2 * r, 2 * r, r);

    Fill_fan(pts, n, cx, cy, col);
}
