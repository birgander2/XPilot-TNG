/*
 * XPilot TNG: The Next Generation - Modern SDL3 Client
 * Modern window layout: the playfield fills the window, radar and
 * scoreboard float top left, an icon bar sits top right.  The net
 * display (sdl3_netstats.c) is shared with the classic layout.
 */

#include "sdl3_client.h"
#include "version.h"
#include <time.h>

#define LAYOUT_MARGIN   8.0f
#define LAYOUT_GAP      6.0f
#define COLUMN_W        262.0f          /* radar (256) plus panel inset */
#define RADAR_INSET     3.0f
#define BAR_H           22.0f
#define ICON_SZ         22.0f
#define ICON_GAP        2.0f
#define PANEL_RADIUS    6.0f

enum { ICON_FX, ICON_FULLSCREEN, ICON_QUIT, NUM_ICONS };

static int icon_hover = -1;
static int icon_pressed = -1;

static const SDL_Color  text_dim     = { 200, 200, 200, 200 };

/* ------------------------------------------------------------------ */
/* Geometry                                                            */
/* ------------------------------------------------------------------ */

static float Radar_panel_y(void)
{
    return LAYOUT_MARGIN + BAR_H + LAYOUT_GAP;
}

static float Radar_panel_h(void)
{
    int rh = (int)RadarHeight;

    if (rh <= 0 || rh > RADAR_HEIGHT)
        rh = RADAR_HEIGHT;
    return (float)rh + 2 * RADAR_INSET;
}

static SDL_FRect Icon_rect(int i)
{
    float bar_w = NUM_ICONS * ICON_SZ + (NUM_ICONS + 1) * ICON_GAP;
    float x0 = (float)top_width - LAYOUT_MARGIN - bar_w;

    return (SDL_FRect){ x0 + ICON_GAP + i * (ICON_SZ + ICON_GAP),
                        LAYOUT_MARGIN, ICON_SZ, ICON_SZ };
}

static int Icon_at(int x, int y)
{
    for (int i = 0; i < NUM_ICONS; i++) {
        SDL_FRect r = Icon_rect(i);

        if (x >= r.x && x < r.x + r.w && y >= r.y && y < r.y + r.h)
            return i;
    }
    return -1;
}

/* Talk messages start right of the radar column while it is shown. */
float SDL3_Modern_Messages_X(void)
{
    if (show_sidebar)
        return LAYOUT_MARGIN + COLUMN_W + 2 * LAYOUT_GAP;
    return LAYOUT_MARGIN + 2.0f;
}

/* ------------------------------------------------------------------ */
/* Title row and icon bar                                              */
/* ------------------------------------------------------------------ */

static void Paint_title_row(void)
{
    char clock_buf[16] = "";
    time_t now = time(NULL);
    struct tm *tm = localtime(&now);
    const char *title = "XPilot TNG " VERSION;
    float ty = LAYOUT_MARGIN + (BAR_H - 12.0f) / 2;

    if (tm)
        snprintf(clock_buf, sizeof(clock_buf), "%02d:%02d", tm->tm_hour, tm->tm_min);

    SDL3_Fill_Panel(LAYOUT_MARGIN, LAYOUT_MARGIN, COLUMN_W, BAR_H, PANEL_RADIUS);
    SDL3_Draw_Text_Len_Color(title, (int)strlen(title), LAYOUT_MARGIN + 8.0f, ty, text_dim);
    if (clock_buf[0]) {
        float cw = SDL3_Text_Width(clock_buf);

        SDL3_Draw_Text_Len_Color(clock_buf, (int)strlen(clock_buf),
                                 LAYOUT_MARGIN + COLUMN_W - 8.0f - cw, ty, text_dim);
    }
}

static void Line(float x1, float y1, float x2, float y2)
{
    SDL_RenderLine(tng_renderer, x1, y1, x2, y2);
}

static void Paint_icon(int i, SDL_FRect r)
{
    bool hot = (i == icon_hover);
    float a = hot ? 1.0f : 0.6f;
    float x0 = r.x + 6, y0 = r.y + 6, x1 = r.x + r.w - 6, y1 = r.y + r.h - 6;
    float mx = r.x + r.w / 2, my = r.y + r.h / 2;

    if (hot) {
        SDL_SetRenderDrawColorFloat(tng_renderer, 1.0f, 1.0f, 1.0f,
                                    icon_pressed == i ? 0.25f : 0.12f);
        SDL_RenderFillRect(tng_renderer, &r);
    }

    switch (i) {
    case ICON_FX: {
        /* four-pointed spark; dimmed when the effects are off */
        bool on = !Fx_classic();
        float k = 2.0f;

        if (on)
            SDL_SetRenderDrawColorFloat(tng_renderer, 1.0f, 0.86f, 0.25f, a);
        else
            SDL_SetRenderDrawColorFloat(tng_renderer, 0.6f, 0.6f, 0.6f, a * 0.7f);
        SDL_FPoint p[9] = {
            { mx, y0 - 1 }, { mx + k, my - k }, { x1 + 1, my }, { mx + k, my + k },
            { mx, y1 + 1 }, { mx - k, my + k }, { x0 - 1, my }, { mx - k, my - k },
            { mx, y0 - 1 }
        };
        SDL_RenderLines(tng_renderer, p, 9);
        if (!on)
            Line(x0, y1, x1, y0);
        break;
    }
    case ICON_FULLSCREEN: {
        /* four corner brackets */
        float l = 4.0f;

        SDL_SetRenderDrawColorFloat(tng_renderer, 1.0f, 1.0f, 1.0f, a);
        Line(x0, y0, x0 + l, y0); Line(x0, y0, x0, y0 + l);
        Line(x1, y0, x1 - l, y0); Line(x1, y0, x1, y0 + l);
        Line(x0, y1, x0 + l, y1); Line(x0, y1, x0, y1 - l);
        Line(x1, y1, x1 - l, y1); Line(x1, y1, x1, y1 - l);
        break;
    }
    case ICON_QUIT:
        if (hot)
            SDL_SetRenderDrawColorFloat(tng_renderer, 1.0f, 0.35f, 0.3f, a);
        else
            SDL_SetRenderDrawColorFloat(tng_renderer, 1.0f, 1.0f, 1.0f, a);
        Line(x0, y0, x1, y1);
        Line(x0 + 1, y0, x1 + 1, y1);
        Line(x1, y0, x0, y1);
        Line(x1 + 1, y0, x0 + 1, y1);
        break;
    default:
        break;
    }
}

static void Paint_icon_bar(void)
{
    SDL_FRect first = Icon_rect(0);
    float bar_w = NUM_ICONS * ICON_SZ + (NUM_ICONS + 1) * ICON_GAP;

    SDL3_Fill_Panel(first.x - ICON_GAP, LAYOUT_MARGIN, bar_w, BAR_H, PANEL_RADIUS);
    for (int i = 0; i < NUM_ICONS; i++)
        Paint_icon(i, Icon_rect(i));
}

/* ------------------------------------------------------------------ */
/* Frame                                                               */
/* ------------------------------------------------------------------ */

void SDL3_Render_Modern_Layout(void)
{
    if (!tng_renderer) return;

    SDL_SetRenderClipRect(tng_renderer, NULL);
    Paint_title_row();

    if (show_sidebar) {
        float ry = Radar_panel_y();
        float rh = Radar_panel_h();
        float sy = ry + rh + LAYOUT_GAP;

        SDL3_Fill_Panel(LAYOUT_MARGIN, ry, COLUMN_W, rh, PANEL_RADIUS);
        Paint_radar_at(LAYOUT_MARGIN + RADAR_INSET, ry + RADAR_INSET, true);
        SDL_SetRenderClipRect(tng_renderer, NULL);

        SDL3_Paint_score_overlay(LAYOUT_MARGIN, sy, COLUMN_W,
                                 (float)top_height - LAYOUT_MARGIN - sy);
    }

    SDL_SetRenderClipRect(tng_renderer, NULL);
    Paint_icon_bar();
}

/* ------------------------------------------------------------------ */
/* Mouse                                                               */
/* ------------------------------------------------------------------ */

void SDL3_Modern_Handle_Mouse_Motion(int x, int y)
{
    icon_hover = Icon_at(x, y);
}

bool SDL3_Modern_Handle_Mouse_Down(int x, int y)
{
    int i = Icon_at(x, y);

    if (i < 0)
        return false;
    icon_pressed = i;
    icon_hover = i;
    return true;
}

bool SDL3_Modern_Handle_Mouse_Up(int x, int y)
{
    int pressed = icon_pressed;

    if (pressed < 0)
        return false;
    icon_pressed = -1;
    if (Icon_at(x, y) != pressed)
        return true;

    switch (pressed) {
    case ICON_FX:
        Set_option("classicGraphics", Fx_classic() ? "false" : "true",
                   xp_option_origin_config);
        break;
    case ICON_FULLSCREEN:
        Toggle_fullscreen();
        break;
    case ICON_QUIT:
        tng_running = false;
        break;
    default:
        break;
    }
    return true;
}
