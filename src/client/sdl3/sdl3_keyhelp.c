/*
 * XPilot TNG: The Next Generation - Modern SDL3 Client
 * Key help: the key bindings grouped in two columns on a slate panel,
 * keys drawn as small key caps.  Opened by the help button of the
 * modern layout; Esc, the close button or a click outside closes it,
 * the mouse wheel scrolls when it does not fit.
 */

#include "sdl3_client.h"
#include <ctype.h>

#define KH_MAX_W        880.0f
#define KH_PAD          18.0f
#define KH_HEAD_H       34.0f
#define KH_ROW_H        20.0f
#define KH_GROUP_H      26.0f      /* heading of a group */
#define KH_GROUP_GAP    12.0f
#define KH_CAP_H        15.0f
#define KH_CAP_PAD      5.0f
#define KH_CAP_GAP      3.0f
#define KH_CAPS_MAX_W   150.0f     /* key cap column, wraps beyond */
#define KH_MAX_KEYS     6

typedef struct {
    const char *option;
    const char *label;
} kh_entry_t;

typedef struct {
    const char *title;
    const kh_entry_t *entries;
    int n;
} kh_group_t;

/* the same grouping as the launcher's keyboard page */
static const kh_entry_t kh_flight[] = {
    { "keyTurnLeft", "Turn left" },            { "keyTurnRight", "Turn right" },
    { "keyThrust", "Thrust" },                 { "keyShield", "Shield" },
    { "keyRefuel", "Refuel" },                 { "keyRepair", "Repair" },
    { "keyCloak", "Cloak" },                   { "keyEmergencyThrust", "Emergency thrust" },
    { "keyEmergencyShield", "Emergency shield" }, { "keyPhasing", "Phasing" },
    { "keyDeflector", "Deflector" },           { "keyHyperJump", "Hyperjump" },
    { "keySelfDestruct", "Self destruct" },    { "keyChangeHome", "Change home base" },
    { "keyIncreasePower", "Increase power" },  { "keyDecreasePower", "Decrease power" },
    { "keyIncreaseTurnspeed", "Increase turnspeed" },
    { "keyDecreaseTurnspeed", "Decrease turnspeed" },
    { "keyToggleAutoPilot", "Autopilot" },
};
static const kh_entry_t kh_weapons[] = {
    { "keyFireShot", "Fire shot" },            { "keyFireMissile", "Fire missile" },
    { "keyFireTorpedo", "Fire torpedo" },      { "keyFireHeat", "Fire heat seeker" },
    { "keyFireLaser", "Fire laser" },          { "keyDropMine", "Drop mine" },
    { "keyDetachMine", "Detach mine" },        { "keyDetonateMines", "Detonate mines" },
    { "keyEcm", "ECM" },                       { "keyTransporter", "Transporter" },
    { "keyTractorBeam", "Tractor beam" },      { "keyPressorBeam", "Pressor beam" },
    { "keyConnector", "Connector" },           { "keyDropBall", "Drop ball" },
};
static const kh_entry_t kh_modifiers[] = {
    { "keyToggleNuclear", "Nuclear" },         { "keyToggleCluster", "Cluster" },
    { "keyToggleImplosion", "Implosion" },     { "keyToggleVelocity", "Velocity" },
    { "keyToggleMini", "Mini" },               { "keyToggleSpread", "Spread" },
    { "keyTogglePower", "Power" },             { "keyToggleLaser", "Laser (stun/blind)" },
    { "keyClearModifiers", "Clear modifiers" },
    { "keyLoadModifiers1", "Modifier bank 1" }, { "keyLoadModifiers2", "Modifier bank 2" },
    { "keyLoadModifiers3", "Modifier bank 3" }, { "keyLoadModifiers4", "Modifier bank 4" },
    { "keyReprogram", "Reprogram bank (hold)" },
};
static const kh_entry_t kh_locks[] = {
    { "keyLockClose", "Lock closest" },        { "keyLockNextClose", "Lock next closest" },
    { "keyLockNext", "Lock next" },            { "keyLockPrev", "Lock previous" },
    { "keyLoadLock1", "Lock bank 1" },         { "keyLoadLock2", "Lock bank 2" },
    { "keyLoadLock3", "Lock bank 3" },         { "keyLoadLock4", "Lock bank 4" },
    { "keyTankNext", "Next tank" },            { "keyTankPrev", "Previous tank" },
    { "keyTankDetach", "Detach tank" },        { "keySelectItem", "Select item" },
    { "keyLoseItem", "Lose item" },
};
static const kh_entry_t kh_interface[] = {
    { "keyTalk", "Talk" },                     { "keyIdMode", "ID mode" },
    { "keyPause", "Pause" },                   { "keyToggleCompass", "Compass" },
    { "keyToggleOwnedItems", "Owned items" },  { "keyToggleMessages", "Messages" },
    { "keyToggleRadarScore", "Radar / score" }, { "keyToggleFullScreen", "Fullscreen" },
    { "keyToggleSound", "Sound" },             { "keyToggleRecord", "Record session" },
    { "keySwapSettings", "Swap settings" },    { "keySwapScaleFactor", "Swap scale factor" },
    { "keyPointerControl", "Pointer control" },
    { "keyPrintMessagesStdout", "Print messages to stdout" },
    { "keyYes", "Yes (prompts)" },             { "keyNo", "No (prompts)" },
    { "keyExit", "Exit" },
};
static const kh_entry_t kh_voice[] = {
    { "keyVoiceTeam", "Push-to-talk, team" },  { "keyVoiceAll", "Push-to-talk, all" },
};

#define KH_GROUP(t, a) { t, a, (int)(sizeof(a) / sizeof(a[0])) }
static const kh_group_t kh_groups[] = {
    KH_GROUP("Flight", kh_flight),
    KH_GROUP("Weapons", kh_weapons),
    KH_GROUP("Modifiers", kh_modifiers),
    KH_GROUP("Locks & items", kh_locks),
    KH_GROUP("Interface", kh_interface),
    KH_GROUP("Voice", kh_voice),
};
#define KH_NUM_GROUPS ((int)(sizeof(kh_groups) / sizeof(kh_groups[0])))

/* ------------------------------------------------------------------ */
/* Collected rows                                                      */
/* ------------------------------------------------------------------ */

typedef struct {
    char label[64];
    char keys[KH_MAX_KEYS][24];
    int  nkeys;
    int  lines;                 /* key cap lines after wrapping */
} kh_row_t;

typedef struct {
    char      title[32];
    kh_row_t *rows;
    int       n;
    int       column;
    float     height;
} kh_section_t;

static bool         kh_open = false;
static kh_section_t kh_sections[KH_NUM_GROUPS + 1];      /* + "Other" */
static int          kh_num_sections = 0;
static float        kh_scroll = 0.0f;
static bool         kh_close_hover = false;

/* Friendlier names for the X keysym names the client uses. */
static void Kh_key_name(const char *x, char *out, size_t size)
{
    static const struct { const char *x, *nice; } names[] = {
        { "space", "Space" },        { "Return", "Enter" },      { "Linefeed", "Linefeed" },
        { "Escape", "Esc" },         { "BackSpace", "Backspace" }, { "Delete", "Del" },
        { "Insert", "Ins" },         { "Prior", "PgUp" },        { "Next", "PgDn" },
        { "Caps_Lock", "Caps" },     { "Shift_L", "L-Shift" },   { "Shift_R", "R-Shift" },
        { "Control_L", "L-Ctrl" },   { "Control_R", "R-Ctrl" },  { "Alt_L", "L-Alt" },
        { "Alt_R", "R-Alt" },        { "Meta_L", "L-Meta" },     { "Meta_R", "R-Meta" },
        { "quoteright", "'" },       { "quoteleft", "`" },       { "backslash", "\\" },
        { "slash", "/" },            { "semicolon", ";" },       { "comma", "," },
        { "period", "." },           { "equal", "=" },           { "minus", "-" },
        { "bracketleft", "[" },      { "bracketright", "]" },    { "Print", "Print" },
        { "KP_Add", "Num +" },       { "KP_Subtract", "Num -" }, { "KP_Multiply", "Num *" },
        { "KP_Divide", "Num /" },    { "KP_Enter", "Num Enter" }, { "KP_Decimal", "Num ." },
        { "KP_Delete", "Num Del" },  { "KP_Insert", "Num Ins" },
    };

    for (size_t i = 0; i < sizeof(names) / sizeof(names[0]); i++) {
        if (!strcmp(x, names[i].x)) {
            strlcpy(out, names[i].nice, size);
            return;
        }
    }
    if (!strncmp(x, "KP_", 3)) {
        snprintf(out, size, "Num %s", x + 3);
        return;
    }
    strlcpy(out, x, size);
    if (out[0] && !out[1])
        out[0] = (char)toupper((unsigned char)out[0]);
}

static float Kh_cap_w(const char *key)
{
    return SDL3_Text_Width(key) + 2 * KH_CAP_PAD;
}

/* Number of key cap lines a row needs in the key cap column. */
static int Kh_cap_lines(const kh_row_t *r)
{
    int lines = 1;
    float x = 0.0f;

    for (int k = 0; k < r->nkeys; k++) {
        float w = Kh_cap_w(r->keys[k]);

        if (x > 0.0f && x + w > KH_CAPS_MAX_W) {
            lines++;
            x = 0.0f;
        }
        x += w + KH_CAP_GAP;
    }
    return lines;
}

static void Kh_add_keys(kh_row_t *r, keys_t key)
{
    for (int i = 0; i < num_keydefs && r->nkeys < KH_MAX_KEYS; i++) {
        const char *x;

        if (keydefs[i].key != key)
            continue;
        x = Xp_keysym_to_string(keydefs[i].keysym);
        if (x && x[0])
            Kh_key_name(x, r->keys[r->nkeys++], sizeof(r->keys[0]));
    }
}

static float Kh_section_height(const kh_section_t *s)
{
    float h = KH_GROUP_H;

    for (int i = 0; i < s->n; i++)
        h += KH_ROW_H + (s->rows[i].lines - 1) * (KH_CAP_H + KH_CAP_GAP);
    return h;
}

static void Kh_free(void)
{
    for (int i = 0; i < kh_num_sections; i++)
        free(kh_sections[i].rows);
    kh_num_sections = 0;
}

/* Gather the current bindings; keys without one are left out. */
static void Kh_collect(void)
{
    bool listed[NUM_KEYS] = { false };
    xp_option_t *opt;

    Kh_free();
    for (int g = 0; g < KH_NUM_GROUPS; g++) {
        kh_section_t *s = &kh_sections[kh_num_sections];

        s->rows = calloc((size_t)kh_groups[g].n, sizeof(kh_row_t));
        s->n = 0;
        if (!s->rows)
            continue;
        strlcpy(s->title, kh_groups[g].title, sizeof(s->title));
        for (int e = 0; e < kh_groups[g].n; e++) {
            kh_row_t *r = &s->rows[s->n];

            opt = Find_option(kh_groups[g].entries[e].option);
            if (!opt || opt->key == KEY_DUMMY)
                continue;
            listed[opt->key] = true;
            strlcpy(r->label, kh_groups[g].entries[e].label, sizeof(r->label));
            Kh_add_keys(r, opt->key);
            if (r->nkeys > 0) {
                r->lines = Kh_cap_lines(r);
                s->n++;
            }
        }
        if (s->n > 0)
            kh_num_sections++;
        else
            free(s->rows);
    }

    /* bound keys the groups do not know (talk window cursor keys aside) */
    {
        kh_section_t *s = &kh_sections[kh_num_sections];

        s->rows = calloc(NUM_KEYS, sizeof(kh_row_t));
        s->n = 0;
        if (s->rows) {
            strlcpy(s->title, "Other", sizeof(s->title));
            for (int i = 0; i < num_keydefs; i++) {
                keys_t key = keydefs[i].key;
                const char *name = Get_keyResourceString(key);
                const char *help = Get_keyHelpString(key);

                if (key == KEY_DUMMY || key >= NUM_KEYS || listed[key] || !help
                    || (name && !strncmp(name, "keyTalkCursor", 13)))
                    continue;
                listed[key] = true;

                kh_row_t *r = &s->rows[s->n];
                size_t len = strcspn(help, ".\n");

                if (len >= sizeof(r->label))
                    len = sizeof(r->label) - 1;
                memcpy(r->label, help, len);
                r->label[len] = '\0';
                Kh_add_keys(r, key);
                if (r->nkeys > 0) {
                    r->lines = Kh_cap_lines(r);
                    s->n++;
                }
            }
            if (s->n > 0)
                kh_num_sections++;
            else
                free(s->rows);
        }
    }

    /* two columns of about equal height, groups kept in order */
    float total = 0.0f, left = 0.0f;

    for (int i = 0; i < kh_num_sections; i++) {
        kh_sections[i].height = Kh_section_height(&kh_sections[i]);
        total += kh_sections[i].height + KH_GROUP_GAP;
    }
    for (int i = 0; i < kh_num_sections; i++) {
        kh_section_t *s = &kh_sections[i];

        s->column = (left + s->height / 2 > total / 2) ? 1 : 0;
        if (s->column == 0)
            left += s->height + KH_GROUP_GAP;
    }
}

/* ------------------------------------------------------------------ */
/* Layout and painting                                                 */
/* ------------------------------------------------------------------ */

static float Kh_content_h(void)
{
    float col[2] = { 0.0f, 0.0f };

    for (int i = 0; i < kh_num_sections; i++)
        col[kh_sections[i].column] += kh_sections[i].height + KH_GROUP_GAP;
    return SDL_max(col[0], col[1]);
}

static void Kh_layout(float *x, float *y, float *w, float *h, float *body_h)
{
    float content = Kh_content_h();
    float max_h = (float)top_height - 60.0f;

    *w = SDL_min(KH_MAX_W, (float)top_width - 40.0f);
    *h = KH_HEAD_H + KH_PAD + content;
    if (*h > max_h)
        *h = max_h;
    *body_h = *h - KH_HEAD_H - KH_PAD / 2;
    *x = ((float)top_width - *w) / 2.0f;
    *y = ((float)top_height - *h) / 2.0f;
}

static SDL_FRect Kh_close_rect(float x, float y, float w)
{
    const float cw = SDL3_Text_Width("Close") + Kh_cap_w("Esc") + 18.0f;

    return (SDL_FRect){ x + w - KH_PAD - cw + 6.0f, y + 6.0f, cw, 22.0f };
}

static void Kh_draw_cap(const char *key, float x, float y)
{
    static const SDL_FColor cap_bg = { 1.0f, 1.0f, 1.0f, 0.08f };
    static const SDL_Color cap_text = { 235, 242, 255, 255 };
    float w = Kh_cap_w(key);

    SDL3_Fill_Panel_Color(x, y, w, KH_CAP_H, 3.0f, cap_bg);
    SDL3_Draw_Text_Len_Color(key, (int)strlen(key), x + KH_CAP_PAD, y + 1.0f, cap_text);
}

static void Kh_draw_section(const kh_section_t *s, float x, float y, float w)
{
    static const SDL_Color label_col = { 200, 208, 220, 255 };

    SDL3_Popup_Text(s->title, x, y + 4.0f, XP_COLOR_WHITE);
    SDL3_Popup_Separator(x, x + w, y + 18.0f, XP_COLOR_WHITE);
    y += KH_GROUP_H;

    for (int i = 0; i < s->n; i++) {
        const kh_row_t *r = &s->rows[i];
        float cx = x, cy = y + 2.0f;
        float row_h = KH_ROW_H + (r->lines - 1) * (KH_CAP_H + KH_CAP_GAP);

        for (int k = 0; k < r->nkeys; k++) {
            float cw = Kh_cap_w(r->keys[k]);

            if (cx > x && cx + cw > x + KH_CAPS_MAX_W) {
                cx = x;
                cy += KH_CAP_H + KH_CAP_GAP;
            }
            Kh_draw_cap(r->keys[k], cx, cy);
            cx += cw + KH_CAP_GAP;
        }
        SDL3_Draw_Text_Len_Color(r->label, (int)strlen(r->label),
                                 x + KH_CAPS_MAX_W + 12.0f, y + 3.0f, label_col);
        if (i < s->n - 1) {
            SDL_SetRenderDrawColorFloat(tng_renderer, 1.0f, 1.0f, 1.0f, 0.05f);
            SDL_RenderLine(tng_renderer, x, y + row_h - 1.0f, x + w, y + row_h - 1.0f);
        }
        y += row_h;
    }
}

void SDL3_KeyHelp_Render(void)
{
    static const SDL_Color dim = { 160, 170, 185, 255 };
    float x, y, w, h, body_h;

    if (!kh_open || !tng_renderer)
        return;

    Kh_layout(&x, &y, &w, &h, &body_h);
    float max_scroll = SDL_max(0.0f, Kh_content_h() - body_h);
    kh_scroll = SDL_clamp(kh_scroll, 0.0f, max_scroll);

    SDL_SetRenderClipRect(tng_renderer, NULL);
    SDL3_Fill_Panel_Color(x, y, w, h, 8.0f, SDL3_SCORE_PANEL_BG);

    /* header: title, subtitle, close button */
    SDL3_Popup_Text("Controls", x + KH_PAD, y + 12.0f, XP_COLOR_WHITE);
    SDL3_Draw_Text_Len_Color("key bindings", 12,
                             x + KH_PAD + SDL3_Text_Width("Controls") + 10.0f, y + 12.0f, dim);
    {
        SDL_FRect r = Kh_close_rect(x, y, w);
        SDL_Color c = kh_close_hover ? (SDL_Color){ 255, 255, 255, 255 } : dim;

        if (kh_close_hover) {
            SDL_SetRenderDrawColorFloat(tng_renderer, 1.0f, 1.0f, 1.0f, 0.08f);
            SDL_RenderFillRect(tng_renderer, &r);
        }
        SDL3_Draw_Text_Len_Color("Close", 5, r.x + 6.0f, r.y + 5.0f, c);
        Kh_draw_cap("Esc", r.x + 12.0f + SDL3_Text_Width("Close"), r.y + 3.5f);
    }
    SDL3_Popup_Separator(x + KH_PAD, x + w - KH_PAD, y + KH_HEAD_H - 2.0f, XP_COLOR_WHITE);

    /* body: two columns, scrolled */
    float body_y = y + KH_HEAD_H + 4.0f;
    float col_w = (w - 3 * KH_PAD) / 2.0f;
    float col_y[2] = { body_y - kh_scroll, body_y - kh_scroll };
    SDL_Rect clip = { (int)x, (int)body_y, (int)w, (int)body_h };

    SDL_SetRenderClipRect(tng_renderer, &clip);
    for (int i = 0; i < kh_num_sections; i++) {
        const kh_section_t *s = &kh_sections[i];
        float cx = x + KH_PAD + s->column * (col_w + KH_PAD);

        Kh_draw_section(s, cx, col_y[s->column], col_w);
        col_y[s->column] += s->height + KH_GROUP_GAP;
    }
    SDL_SetRenderClipRect(tng_renderer, NULL);

    /* scroll hint */
    if (max_scroll > 0.0f) {
        float track = body_h - 8.0f;
        float knob = SDL_max(20.0f, track * body_h / (body_h + max_scroll));
        float ky = body_y + 4.0f + (track - knob) * (kh_scroll / max_scroll);
        SDL_FRect kr = { x + w - 7.0f, ky, 3.0f, knob };

        SDL_SetRenderDrawColorFloat(tng_renderer, 1.0f, 1.0f, 1.0f, 0.25f);
        SDL_RenderFillRect(tng_renderer, &kr);
    }
}

/* ------------------------------------------------------------------ */
/* Open, close, input                                                  */
/* ------------------------------------------------------------------ */

void SDL3_KeyHelp_Toggle(void)
{
    if (kh_open) {
        kh_open = false;
        Kh_free();
        return;
    }
    Kh_collect();
    kh_scroll = 0.0f;
    kh_close_hover = false;
    kh_open = true;
}

bool SDL3_KeyHelp_Handle_Key_Down(SDL_Keycode key)
{
    if (!kh_open || key != SDLK_ESCAPE)
        return false;
    SDL3_KeyHelp_Toggle();
    return true;
}

bool SDL3_KeyHelp_Handle_Mouse_Down(int mx, int my, int button)
{
    float x, y, w, h, body_h;

    if (!kh_open)
        return false;
    Kh_layout(&x, &y, &w, &h, &body_h);
    if (button == SDL_BUTTON_LEFT) {
        SDL_FRect r = Kh_close_rect(x, y, w);
        bool inside = mx >= x && mx < x + w && my >= y && my < y + h;
        bool on_close = mx >= r.x && mx < r.x + r.w && my >= r.y && my < r.y + r.h;

        /* the click that closes it goes nowhere else (not to the help button) */
        if (on_close || !inside)
            SDL3_KeyHelp_Toggle();
    }
    return true;
}

void SDL3_KeyHelp_Handle_Mouse_Motion(int mx, int my)
{
    float x, y, w, h, body_h;

    if (!kh_open)
        return;
    Kh_layout(&x, &y, &w, &h, &body_h);
    SDL_FRect r = Kh_close_rect(x, y, w);
    kh_close_hover = mx >= r.x && mx < r.x + r.w && my >= r.y && my < r.y + r.h;
}

bool SDL3_KeyHelp_Handle_Mouse_Wheel(float wheel_y)
{
    if (!kh_open)
        return false;
    kh_scroll -= wheel_y * 3 * KH_ROW_H;
    return true;
}
