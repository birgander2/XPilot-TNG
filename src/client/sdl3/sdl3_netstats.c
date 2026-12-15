/*
 * XPilot TNG: The Next Generation - Modern SDL3 Client
 * Net display: one compact line bottom right with input lag, received
 * kB/s and client fps, plus packet loss/drop only while they occur.
 * A traffic light dot summarizes the connection quality.
 */

#include "sdl3_client.h"

#define NET_PANEL_MARGIN  8.0f
#define NET_PANEL_H       22.0f

static const SDL_Color text_yellow = { 255, 220, 64, 255 };
static const SDL_Color text_dim    = { 200, 200, 200, 200 };

/* Transport of the game connection; only UDP exists so far. */
static const char *Net_transport_name(void)
{
    return "udp";
}

void SDL3_Paint_net_display(void)
{
    static Uint64 last_ticks = 0;
    static unsigned long last_bytes = 0;
    static double kbps = 0.0;
    char buf[96];
    int fps = (FPS > 0) ? (int)FPS : 50;
    int lag_ms = (int)(packet_lag_avg * 1000.0 / fps + 0.5);
    int loss = packet_loss * 100 / fps;
    int drop = packet_drop * 100 / fps;
    Uint64 now = SDL_GetTicks();
    size_t n;

    if (!tng_renderer) return;

    /* bytes per millisecond == kB/s */
    if (last_ticks == 0 || net_bytes_in < last_bytes) {
        last_ticks = now;
        last_bytes = net_bytes_in;
    } else if (now - last_ticks >= 1000) {
        kbps = (double)(net_bytes_in - last_bytes) / (double)(now - last_ticks);
        last_ticks = now;
        last_bytes = net_bytes_in;
    }

    /* fixed field widths (monospace font) keep the box from jittering */
    n = (size_t)snprintf(buf, sizeof(buf), "%4d ms  %5.1f kB/s  %3d fps",
                         MIN(lag_ms, 9999), MIN(kbps, 999.9),
                         MIN((int)(clientFPS + 0.5), 999));
    if (loss > 0 && n < sizeof(buf))
        n += (size_t)snprintf(buf + n, sizeof(buf) - n, "  loss %3d%%", loss);
    if (drop > 0 && n < sizeof(buf))
        n += (size_t)snprintf(buf + n, sizeof(buf) - n, "  drop %3d%%", drop);

    /* traffic light: red on heavy lag or loss, yellow on any trouble */
    SDL_FColor dot;
    if (lag_ms >= 200 || loss >= 10)
        dot = (SDL_FColor){ 0.95f, 0.25f, 0.2f, 1.0f };
    else if (lag_ms >= 100 || loss > 0 || drop > 0)
        dot = (SDL_FColor){ 1.0f, 0.8f, 0.2f, 1.0f };
    else
        dot = (SDL_FColor){ 0.3f, 0.85f, 0.35f, 1.0f };

    const char *proto = Net_transport_name();
    float pw = SDL3_Text_Width(proto);
    float tw = SDL3_Text_Width(buf);
    float w = 24.0f + pw + 12.0f + tw + 10.0f;
    float x = (float)top_width - NET_PANEL_MARGIN - w;
    float y = (float)top_height - NET_PANEL_MARGIN - NET_PANEL_H;
    float ty = y + (NET_PANEL_H - 12.0f) / 2;

    SDL3_Fill_Panel(x, y, w, NET_PANEL_H, 6.0f);
    SDL3_Fill_Dot(x + 12.0f, y + NET_PANEL_H / 2, 4.0f, dot);
    SDL3_Draw_Text_Len_Color(proto, (int)strlen(proto), x + 24.0f, ty, text_dim);
    SDL3_Draw_Text_Len_Color(buf, (int)strlen(buf), x + 24.0f + pw + 12.0f, ty,
                             text_yellow);
}
