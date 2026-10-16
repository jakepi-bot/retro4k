/* engine.c — SDL2 host: window, integer scaling, gamepad input, main loop.
 *
 * The virtual canvas is always 320x240. The window is filled with the largest
 * integer multiple that fits, so pixels stay square and crisp (9x on a 4K
 * panel). Never a fractional scale, never bilinear blur.
 */
#include "r4k.h"
#include <SDL2/SDL.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

void r4k_audio_init(void);
void r4k_audio_shutdown(void);

static unsigned g_seed = 0;
static bool     g_demo = false;
static int      g_players = 1;
static int      g_start_level = 1;
static bool     g_scanlines = true;
static bool     g_fullscreen = false;

unsigned r4k_seed(void) { return g_seed ? g_seed : 1u; }
bool     r4k_demo(void) { return g_demo; }
int      r4k_start_level(void) { return g_start_level; }
int      r4k_players(void) { return g_players; }
void     r4k_set_players(int n) { g_players = (n >= 2) ? 2 : 1; }
bool     r4k_scanlines(void) { return g_scanlines; }
void     r4k_set_scanlines(bool on) { g_scanlines = on; }
bool     r4k_fullscreen(void) { return g_fullscreen; }

/* xorshift32 — small, fast, and identical on every platform. */
static uint32_t g_rng = 0x1234567u;

void r4k_srand(unsigned seed) { g_rng = seed ? seed : 1u; }

uint32_t r4k_rand(void)
{
    uint32_t x = g_rng;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    g_rng = x;
    return x >> 1;          /* keep it non-negative as an int */
}

int r4k_rand_below(int n) { return n > 0 ? (int)(r4k_rand() % (uint32_t)n) : 0; }

#define MAX_SCRIPT 1024

typedef struct {
    int  frame;
    int  frame_end;
    int  btn;
    int  pad;
} ScriptStep;

typedef struct {
    const R4KGame **games;
    int   ngames;
    int   current;      /* -1 = launcher */
    R4KLauncher lc;
    bool  quit;
    bool  fullscreen;
    bool  scanlines;
    /* headless test harness */
    bool  headless;
    const char *shot;
    const char *shot_dir;
    int   shot_every;
    int   shot_at;
    int   limit;
    int   debug_every;
    bool  audio_selftest;
    bool  present_info;
    bool  write_failed;  /* a --shot/--shot-dir write did not land */
    int   frames;
    int   start_game;   /* index or -1 */
    ScriptStep script[MAX_SCRIPT];
    int   nscript;
    bool  script_overflow;   /* a --script exceeded MAX_SCRIPT: loud failure, not silent truncation */
} App;

static SDL_Window   *g_win;
static SDL_Renderer *g_ren;
static SDL_Texture  *g_tex;
static SDL_GameController *g_pad[R4K_MAX_PADS];
static bool g_prev[R4K_MAX_PADS][R4K_BTN_COUNT];
static R4KCanvas g_canvas;
static uint32_t g_buf[R4K_CANVAS_W * R4K_CANVAS_H];

void r4k_set_fullscreen(bool on)
{
    g_fullscreen = on;
    if (g_win) SDL_SetWindowFullscreen(g_win, on ? SDL_WINDOW_FULLSCREEN_DESKTOP : 0);
}

/* ---------------------------------------------------------------- input */

static int ctrl_button(Uint8 b)
{
    switch (b) {
    case SDL_CONTROLLER_BUTTON_DPAD_UP:    return R4K_UP;
    case SDL_CONTROLLER_BUTTON_DPAD_DOWN:  return R4K_DOWN;
    case SDL_CONTROLLER_BUTTON_DPAD_LEFT:  return R4K_LEFT;
    case SDL_CONTROLLER_BUTTON_DPAD_RIGHT: return R4K_RIGHT;
    case SDL_CONTROLLER_BUTTON_A:          return R4K_A;
    case SDL_CONTROLLER_BUTTON_B:          return R4K_B;
    case SDL_CONTROLLER_BUTTON_X:          return R4K_A;
    case SDL_CONTROLLER_BUTTON_Y:          return R4K_B;
    case SDL_CONTROLLER_BUTTON_START:      return R4K_START;
    case SDL_CONTROLLER_BUTTON_BACK:       return R4K_SELECT;
    case SDL_CONTROLLER_BUTTON_LEFTSHOULDER:  return R4K_L;
    case SDL_CONTROLLER_BUTTON_RIGHTSHOULDER: return R4K_R;
    default: return -1;
    }
}

static void open_controllers(void)
{
    for (int i = 0; i < SDL_NumJoysticks() && i < R4K_MAX_PADS; i++) {
        if (!SDL_IsGameController(i)) continue;
        if (g_pad[i]) continue;
        g_pad[i] = SDL_GameControllerOpen(i);
        if (g_pad[i]) {
            fprintf(stderr, "[retro4k] controller %d: %s\n", i,
                    SDL_GameControllerName(g_pad[i]));
        }
    }
}

static void gather_pads(App *app, R4KPad *pads, int *npads)
{
    const Uint8 *k = SDL_GetKeyboardState(NULL);
    memset(pads, 0, sizeof(R4KPad) * R4K_MAX_PADS);

    /* --- keyboard player 1: arrows / X,Z --- */
    R4KPad *p0 = &pads[0];
    p0->held[R4K_UP]     = k[SDL_SCANCODE_UP]     || k[SDL_SCANCODE_W];
    p0->held[R4K_DOWN]   = k[SDL_SCANCODE_DOWN]   || k[SDL_SCANCODE_S];
    p0->held[R4K_LEFT]   = k[SDL_SCANCODE_LEFT]   || k[SDL_SCANCODE_A];
    p0->held[R4K_RIGHT]  = k[SDL_SCANCODE_RIGHT]  || k[SDL_SCANCODE_D];
    p0->held[R4K_A]      = k[SDL_SCANCODE_X]      || k[SDL_SCANCODE_K];
    p0->held[R4K_B]      = k[SDL_SCANCODE_Z]      || k[SDL_SCANCODE_J];
    p0->held[R4K_START]  = k[SDL_SCANCODE_RETURN] || k[SDL_SCANCODE_1];
    p0->held[R4K_SELECT] = k[SDL_SCANCODE_RSHIFT] || k[SDL_SCANCODE_2];
    p0->held[R4K_L]      = k[SDL_SCANCODE_Q];
    p0->held[R4K_R]      = k[SDL_SCANCODE_E];

    /* --- keyboard player 2: IJKL / N,M --- */
    R4KPad *p1 = &pads[1];
    p1->held[R4K_UP]     = k[SDL_SCANCODE_I];
    p1->held[R4K_DOWN]   = k[SDL_SCANCODE_K];
    p1->held[R4K_LEFT]   = k[SDL_SCANCODE_J];
    p1->held[R4K_RIGHT]  = k[SDL_SCANCODE_L];
    p1->held[R4K_A]      = k[SDL_SCANCODE_N];
    p1->held[R4K_B]      = k[SDL_SCANCODE_M];
    p1->held[R4K_START]  = k[SDL_SCANCODE_U];
    p1->held[R4K_SELECT] = k[SDL_SCANCODE_Y];

    /* --- controllers --- */
    for (int i = 0; i < R4K_MAX_PADS; i++) {
        SDL_GameController *gc = g_pad[i];
        if (!gc) continue;
        for (Uint8 b = 0; b < SDL_CONTROLLER_BUTTON_MAX; b++) {
            int btn = ctrl_button(b);
            if (btn >= 0 && SDL_GameControllerGetButton(gc, b)) pads[i].held[btn] = true;
        }
        /* left stick as a d-pad */
        const int DEAD = 12000;
        Sint16 ax = SDL_GameControllerGetAxis(gc, SDL_CONTROLLER_AXIS_LEFTX);
        Sint16 ay = SDL_GameControllerGetAxis(gc, SDL_CONTROLLER_AXIS_LEFTY);
        if (ax < -DEAD) pads[i].held[R4K_LEFT]  = true;
        if (ax >  DEAD) pads[i].held[R4K_RIGHT] = true;
        if (ay < -DEAD) pads[i].held[R4K_UP]    = true;
        if (ay >  DEAD) pads[i].held[R4K_DOWN]  = true;
    }

    /* --- scripted input (headless tests) --- */
    for (int s = 0; s < app->nscript; s++) {
        if (app->frames >= app->script[s].frame && app->frames <= app->script[s].frame_end) {
            int pi = app->script[s].pad;
            if (pi < 0 || pi >= R4K_MAX_PADS) pi = 0;
            pads[pi].held[app->script[s].btn] = true;
        }
    }

    for (int i = 0; i < R4K_MAX_PADS; i++) {
        for (int b = 0; b < R4K_BTN_COUNT; b++) {
            pads[i].pressed[b] = pads[i].held[b] && !g_prev[i][b];
            g_prev[i][b] = pads[i].held[b];
        }
    }

    /* Both keyboard players always exist, so a game can read pads[1] for
     * player 2 without a second controller being plugged in. Which players
     * are actually playing comes from r4k_players(). */
    *npads = R4K_MAX_PADS;
}

/* ------------------------------------------------------------ options menu */
/* START opens this from a game, SELECT from the launch screen. It is the
 * controller route to fullscreen, scanlines and volume, so nothing at all
 * requires a keyboard. */
enum {
    M_RESUME = 0, M_SCANLINES, M_FULLSCREEN, M_MUSIC,
    M_MUSIC_VOL, M_SFX_VOL, M_QUIT, M_COUNT
};

typedef struct {
    bool  open;
    int   sel;
    float anim;
} R4KMenu;

static R4KMenu g_menu;
static bool    g_quit_to_launcher;

static const char *menu_label(int i)
{
    switch (i) {
    case M_RESUME:     return "RESUME";
    case M_SCANLINES:  return "SCANLINES";
    case M_FULLSCREEN: return "FULLSCREEN";
    case M_MUSIC:      return "MUSIC";
    case M_MUSIC_VOL:  return "MUSIC VOL";
    case M_SFX_VOL:    return "SOUND VOL";
    case M_QUIT:       return "QUIT TO MENU";
    }
    return "";
}

static void menu_update(const R4KPad *p, float dt)
{
    g_menu.anim += dt;
    if (p->pressed[R4K_UP]) {
        g_menu.sel = (g_menu.sel + M_COUNT - 1) % M_COUNT;
        r4k_sfx(620, 30, 30);
    }
    if (p->pressed[R4K_DOWN]) {
        g_menu.sel = (g_menu.sel + 1) % M_COUNT;
        r4k_sfx(620, 30, 30);
    }

    int d = 0;
    if (p->pressed[R4K_LEFT])  d = -1;
    if (p->pressed[R4K_RIGHT]) d = 1;
    bool act = p->pressed[R4K_A];

    switch (g_menu.sel) {
    case M_RESUME:     if (act) g_menu.open = false; break;
    case M_SCANLINES:  if (act) r4k_set_scanlines(!r4k_scanlines()); break;
    case M_FULLSCREEN: if (act) r4k_set_fullscreen(!r4k_fullscreen()); break;
    case M_MUSIC:      if (act) r4k_set_music_enabled(!r4k_music_enabled()); break;
    case M_MUSIC_VOL:
        if (d) r4k_set_music_volume(r4k_music_volume() + d * 5);
        break;
    case M_SFX_VOL:
        if (d) { r4k_set_sfx_volume(r4k_sfx_volume() + d * 5); r4k_sfx(900, 50, 50); }
        break;
    case M_QUIT:
        if (act) { g_menu.open = false; g_quit_to_launcher = true; }
        break;
    }
    if (p->pressed[R4K_B]) { g_menu.open = false; r4k_sfx(380, 40, 30); }
}

static void menu_draw(R4KCanvas *c)
{
    /* dim whatever is behind it */
    for (int i = 0; i < R4K_CANVAS_W * R4K_CANVAS_H; i++) {
        uint32_t v = c->px[i];
        c->px[i] = R4K_RGB(((v >> 16) & 0xFF) / 3, ((v >> 8) & 0xFF) / 3, (v & 0xFF) / 3);
    }

    const int w = 216;
    const int h = M_COUNT * 16 + 22;
    const int x = (R4K_CANVAS_W - w) / 2;
    const int y = (R4K_CANVAS_H - h) / 2;

    r4k_rect(c, x, y, w, h, R4K_RGB(0x12, 0x16, 0x20));
    r4k_frame(c, x, y, w, h, R4K_RGB(0x4A, 0x9E, 0xE2));
    r4k_frame(c, x + 1, y + 1, w - 2, h - 2, R4K_RGB(0x25, 0x2E, 0x42));
    r4k_text_center(c, R4K_CANVAS_W / 2, y + 7, "OPTIONS", R4K_RGB(0xF2, 0xF6, 0xFF), 1);

    for (int i = 0; i < M_COUNT; i++) {
        int ry = y + 22 + i * 16;
        bool sel = (i == g_menu.sel);
        if (sel) r4k_rect(c, x + 5, ry - 4, w - 10, 14, R4K_RGB(0x25, 0x3A, 0x52));
        r4k_text(c, x + 12, ry, menu_label(i),
                 sel ? R4K_RGB(0xEC, 0xC4, 0x48) : R4K_RGB(0xB8, 0xC2, 0xD4), 1);

        char buf[24];
        const char *val = "";
        switch (i) {
        case M_SCANLINES:  val = r4k_scanlines()  ? "ON" : "OFF"; break;
        case M_FULLSCREEN: val = r4k_fullscreen() ? "ON" : "OFF"; break;
        case M_MUSIC:      val = r4k_music_enabled() ? "ON" : "OFF"; break;
        case M_MUSIC_VOL:  snprintf(buf, sizeof buf, "%d%%", r4k_music_volume()); val = buf; break;
        case M_SFX_VOL:    snprintf(buf, sizeof buf, "%d%%", r4k_sfx_volume());   val = buf; break;
        }
        if (*val) {
            int vw = r4k_text_w(val, 1);
            r4k_text(c, x + w - 14 - vw, ry, val,
                     sel ? R4K_RGB(0xF2, 0xF6, 0xFF) : R4K_RGB(0x8A, 0x94, 0xA8), 1);
        }
    }
    r4k_text_center(c, R4K_CANVAS_W / 2, y + h + 7,
                    "DPAD MOVE   A CHANGE   B CLOSE", R4K_RGB(0x6C, 0x77, 0x8C), 1);
}

/* ----------------------------------------------------------- presentation */

static bool write_ppm(const char *path, const R4KCanvas *c)
{
    FILE *f = fopen(path, "wb");
    if (!f) return false;
    bool ok = fprintf(f, "P6\n%d %d\n255\n", c->w, c->h) > 0;
    for (int i = 0; i < c->w * c->h && ok; i++) {
        uint32_t v = c->px[i];
        unsigned char rgb[3] = { (unsigned char)((v >> 16) & 0xFF),
                                 (unsigned char)((v >> 8) & 0xFF),
                                 (unsigned char)(v & 0xFF) };
        if (fwrite(rgb, 1, 3, f) != 3) ok = false;
    }
    if (fclose(f) != 0) ok = false;
    return ok;
}

/* Largest whole multiple of the canvas that fits inside w x h. */
static int fit_scale(int w, int h)
{
    int s = w / R4K_CANVAS_W;
    int sy = h / R4K_CANVAS_H;
    if (sy < s) s = sy;
    return s < 1 ? 1 : s;
}

static void present(App *app)
{
    (void)app;
    int ww = 0, wh = 0;

    /* Ask the RENDERER how large its output is, in real pixels.
     *
     * SDL_GetWindowSize reports logical points, and on a Retina or otherwise
     * scaled macOS display that is only half the actual pixel count. Using it
     * computed the scale from the point size, so the game drew into a quarter
     * of the window with black bars around it — it looked tiny and seemed to
     * ignore the display's scaling. The renderer's output size is in pixels and
     * is right on every platform. */
    if (g_ren) SDL_GetRendererOutputSize(g_ren, &ww, &wh);
    if (ww <= 0 || wh <= 0) {
        if (g_win) SDL_GetWindowSize(g_win, &ww, &wh);
    }
    if (ww <= 0 || wh <= 0) return;

    int scale = fit_scale(ww, wh);

    int dw = R4K_CANVAS_W * scale;
    int dh = R4K_CANVAS_H * scale;
    SDL_Rect dst = { (ww - dw) / 2, (wh - dh) / 2, dw, dh };

    SDL_UpdateTexture(g_tex, NULL, g_canvas.px, R4K_CANVAS_W * (int)sizeof(uint32_t));
    SDL_SetRenderDrawColor(g_ren, 0, 0, 0, 255);
    SDL_RenderClear(g_ren);
    SDL_RenderCopy(g_ren, g_tex, NULL, &dst);

    if (g_scanlines && scale >= 2) {
        SDL_SetRenderDrawColor(g_ren, 0, 0, 0, 90);
        for (int y = dst.y; y < dst.y + dst.h; y += scale)
            SDL_RenderDrawLine(g_ren, dst.x, y, dst.x + dst.w - 1, y);
    }
    SDL_RenderPresent(g_ren);
}

/* Open at the largest whole multiple of the canvas that fits comfortably on
 * the display, so the game is neither a postage stamp on a laptop nor a sliver
 * on a 4K panel. */
static void default_window_size(int *w, int *h)
{
    int aw = 1280, ah = 960;
    SDL_Rect b;
    if (SDL_GetDisplayUsableBounds(0, &b) == 0) { aw = b.w; ah = b.h; }

    int best = 1;
    for (int s = 1; s <= 8; s++) {
        if (R4K_CANVAS_W * s <= aw * 80 / 100 && R4K_CANVAS_H * s <= ah * 80 / 100)
            best = s;
    }
    *w = R4K_CANVAS_W * best;
    *h = R4K_CANVAS_H * best;
}

/* Reports what the window and the renderer actually think their sizes are, so
 * "the game is tiny on my Mac" is answerable with one command. On a Retina
 * display output(px) is twice window(pts) and that is exactly the bug this
 * guards against. */
static int present_info(void)
{
    int ww = 0, wh = 0, ow = 0, oh = 0;
    if (g_win) SDL_GetWindowSize(g_win, &ww, &wh);
    if (g_ren) SDL_GetRendererOutputSize(g_ren, &ow, &oh);
    int s = (ow / R4K_CANVAS_W < oh / R4K_CANVAS_H) ? ow / R4K_CANVAS_W : oh / R4K_CANVAS_H;
    if (s < 1) s = 1;
    printf("window(pts)=%dx%d  output(px)=%dx%d  scale=%dx  shown=%dx%d\n",
           ww, wh, ow, oh, s, R4K_CANVAS_W * s, R4K_CANVAS_H * s);
    printf("%s\n", (ow == ww && oh == wh)
                   ? "output matches the window in points: no HiDPI scaling in play"
                   : "output is larger than the window in points: HiDPI, and the "
                     "renderer size is what the game scales against");
    return 0;
}

/* ------------------------------------------------------------------ setup */

static void parse_script(App *app, const char *spec)
{
    /* The old implementation read the spec into a fixed 512-byte buffer and
     * silently truncated anything beyond it, and silently dropped steps once
     * MAX_SCRIPT filled up. Both made a long test script disappear without
     * a sound — so a "passing" test may have been running with no inputs.
     * Now: keep the whole string, and fail loudly on overflow. */
    int len = (int)strlen(spec);
    char *buf = malloc((size_t)len + 1);
    if (!buf) {
        fprintf(stderr, "retro4k: out of memory parsing --script\n");
        app->script_overflow = true;
        return;
    }
    memcpy(buf, spec, (size_t)len + 1);
    char *save = NULL;
    for (char *tok = strtok_r(buf, ",", &save); tok; tok = strtok_r(NULL, ",", &save)) {
        if (app->nscript >= MAX_SCRIPT) {
            fprintf(stderr, "retro4k: --script exceeds %d entries and was truncated; "
                    "raise MAX_SCRIPT (currently %d)\n", MAX_SCRIPT, MAX_SCRIPT);
            app->script_overflow = true;
            break;
        }
        int f0 = 0, f1 = 0, pad = 0;
        char name[32] = {0};
        if (sscanf(tok, "%d-%d:%31s", &f0, &f1, name) == 3) { /* held range */ }
        else if (sscanf(tok, "%d:%31s", &f0, name) == 2) f1 = f0;
        else continue;
        char *dot = strchr(name, '@');
        if (dot) { *dot = 0; pad = atoi(dot + 1); }
        static const struct { const char *n; int b; } T[] = {
            {"up", R4K_UP}, {"down", R4K_DOWN}, {"left", R4K_LEFT}, {"right", R4K_RIGHT},
            {"a", R4K_A}, {"b", R4K_B}, {"start", R4K_START}, {"select", R4K_SELECT},
        };
        for (size_t i = 0; i < sizeof T / sizeof T[0]; i++) {
            if (strcmp(name, T[i].n) == 0) {
                app->script[app->nscript].frame = f0;
                app->script[app->nscript].frame_end = f1;
                app->script[app->nscript].btn = T[i].b;
                app->script[app->nscript].pad = pad;
                app->nscript++;
                break;
            }
        }
    }
    free(buf);
}

int r4k_main(const R4KGame **games, int ngames, int argc, char **argv)
{
    App app;
    memset(&app, 0, sizeof app);
    app.games = games;
    app.ngames = ngames;
    app.current = -1;
    app.start_game = -1;
    app.limit = -1;
    app.shot_at = 0;
    app.frames = 0;
    app.shot_every = 0;
    app.scanlines = true;

    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "--shot") && i + 1 < argc)        app.shot = argv[++i];
        else if (!strcmp(argv[i], "--shot-dir") && i + 1 < argc) app.shot_dir = argv[++i];
        else if (!strcmp(argv[i], "--shot-every") && i + 1 < argc) app.shot_every = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--shot-at") && i + 1 < argc) app.shot_at = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--frames") && i + 1 < argc)  app.limit = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--script") && i + 1 < argc)  parse_script(&app, argv[++i]);
        else if (!strcmp(argv[i], "--seed") && i + 1 < argc)  g_seed = (unsigned)strtoul(argv[++i], NULL, 10);
        else if (!strcmp(argv[i], "--level") && i + 1 < argc) g_start_level = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--debug") && i + 1 < argc) app.debug_every = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--demo"))                   g_demo = true;
        else if (!strcmp(argv[i], "--players") && i + 1 < argc) r4k_set_players(atoi(argv[++i]));
        else if (!strcmp(argv[i], "--no-scanlines"))            g_scanlines = false;
        else if (!strcmp(argv[i], "--game") && i + 1 < argc) {
            const char *id = argv[++i];
            for (int g = 0; g < ngames; g++)
                if (!strcmp(games[g]->id, id)) app.start_game = g;
        } else if (!strcmp(argv[i], "--present-info")) {
            app.present_info = true;
        } else if (!strcmp(argv[i], "--audio-selftest")) {
            app.audio_selftest = true;
        } else if (!strcmp(argv[i], "--selfcheck")) {
            int bad = r4k_launcher_selfcheck(games, ngames);

            /* The scaling had a real bug: it was computed from the window size
             * in logical points, which on a Retina Mac is half the pixel count,
             * so the game drew into a quarter of the window. These cases pin
             * the arithmetic — given the pixel size, a 960x720-point window on
             * a 2x display is 1920x1440 pixels and must scale 6x, not 3x. */
            printf("  scaling: %dx%d px -> %dx  (window 960x720 pts on a 2x display)\n",
                   1920, 1440, fit_scale(1920, 1440));
            printf("  scaling: %dx%d px -> %dx  (same window, an unscaled display)\n",
                   960, 720, fit_scale(960, 720));
            printf("  scaling: %dx%d px -> %dx  (3840x2160 4K panel, fullscreen)\n",
                   3840, 2160, fit_scale(3840, 2160));
            if (fit_scale(1920, 1440) != 6) {
                printf("  scaling: WRONG — a HiDPI window is not being scaled to fill\n");
                bad++;
            }
            if (fit_scale(3840, 2160) != 9) {
                printf("  scaling: WRONG — a 4K panel should give 9x\n");
                bad++;
            }

            printf("selfcheck: %s\n", bad ? "FAILED" : "ok");
            return bad ? 1 : 0;
        } else if (!strcmp(argv[i], "--list-games")) {
            for (int g = 0; g < ngames; g++)
                printf("%s\t%s\n", games[g]->id, games[g]->title);
            return 0;
        } else if (!strcmp(argv[i], "--help") || !strcmp(argv[i], "-h")) {
            printf("retro4k [--game <id>] [--frames N] [--shot out.ppm]\n"
                   "        [--shot-dir d --shot-every N] [--script \"30:a,60:start\"]\n"
                   "        [--no-scanlines] [--list-games]\n");
            return 0;
        }
    }

    /* A --script that was silently truncated used to pretend the test
     * passed without ever having exercised the game. Fail it now instead. */
    if (app.script_overflow) return 2;

    app.headless = app.limit >= 0;
    if (app.headless && app.limit < 1) app.limit = 1;
    if (!g_seed) g_seed = (unsigned)time(NULL);
    if (app.headless) {
        SDL_setenv("SDL_VIDEODRIVER", "dummy", 1);
        SDL_setenv("SDL_AUDIODRIVER", "dummy", 1);
    }

    if (SDL_Init(SDL_INIT_VIDEO | SDL_INIT_GAMECONTROLLER) != 0) {
        fprintf(stderr, "SDL_Init failed: %s\n", SDL_GetError());
        return 1;
    }

    if (app.audio_selftest) {
        char msg[160];
        int rc = r4k_audio_selftest(msg, sizeof msg);
        printf("audio: %s -> %s\n", msg, rc ? "SILENT (fail)" : "ok");
        SDL_Quit();
        return rc;
    }
    if (!app.headless) r4k_audio_init();
    open_controllers();

    Uint32 flags = SDL_WINDOW_RESIZABLE | SDL_WINDOW_ALLOW_HIGHDPI;
    int winw = R4K_CANVAS_W * 4, winh = R4K_CANVAS_H * 4;
    default_window_size(&winw, &winh);
    g_win = SDL_CreateWindow("retro4k", SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED,
                             winw, winh, flags);
    if (!g_win) {
        fprintf(stderr, "SDL_CreateWindow failed: %s\n", SDL_GetError());
        SDL_Quit();
        return 1;
    }
    g_ren = SDL_CreateRenderer(g_win, -1, SDL_RENDERER_ACCELERATED | SDL_RENDERER_PRESENTVSYNC);
    if (!g_ren) g_ren = SDL_CreateRenderer(g_win, -1, SDL_RENDERER_SOFTWARE);
    if (!g_ren) {
        fprintf(stderr, "SDL_CreateRenderer failed: %s\n", SDL_GetError());
        SDL_DestroyWindow(g_win);
        SDL_Quit();
        return 1;
    }
    SDL_SetHint(SDL_HINT_RENDER_SCALE_QUALITY, "nearest");

    /* The renderer defaults to BLENDMODE_NONE, which makes the alpha in a draw
     * colour meaningless: the scanline overlay painted solid black instead of
     * darkening the image, and translucent overlays came out opaque. */
    SDL_SetRenderDrawBlendMode(g_ren, SDL_BLENDMODE_BLEND);

    if (app.present_info) {
        int rc = present_info();
        SDL_DestroyRenderer(g_ren);
        SDL_DestroyWindow(g_win);
        SDL_Quit();
        return rc;
    }
    g_tex = SDL_CreateTexture(g_ren, SDL_PIXELFORMAT_ARGB8888,
                              SDL_TEXTUREACCESS_STREAMING, R4K_CANVAS_W, R4K_CANVAS_H);
    g_canvas.w = R4K_CANVAS_W;
    g_canvas.h = R4K_CANVAS_H;
    g_canvas.px = g_buf;

    r4k_launcher_init(&app.lc);
    r4k_music_play(&TUNE_MENU);
    if (app.start_game >= 0) {
        app.current = app.start_game;
        if (games[app.current]->init) games[app.current]->init();
    }

    Uint64 prev = SDL_GetPerformanceCounter();
    Uint64 freq = SDL_GetPerformanceFrequency();

    for (app.frames = 0; ; app.frames++) {
        SDL_Event e;
        while (SDL_PollEvent(&e)) {
            if (e.type == SDL_QUIT) app.quit = true;
            else if (e.type == SDL_KEYDOWN) {
                SDL_Keycode sym = e.key.keysym.sym;
                if (sym == SDLK_ESCAPE) {
                    if (app.current >= 0) {
                        if (games[app.current]->shutdown) games[app.current]->shutdown();
                        app.current = -1;
                        r4k_launcher_init(&app.lc);
                    } else {
                        app.quit = true;
                    }
                } else if (sym == SDLK_F11) {
                    /* Toggle the SHARED setting, not a private copy. app.*
                     * was a second source of truth that nothing read, so F11
                     * appeared to do nothing to the options menu and the menu
                     * could re-apply a stale value over it. */
                    r4k_set_fullscreen(!r4k_fullscreen());
                } else if (sym == SDLK_F3) {
                    r4k_set_scanlines(!r4k_scanlines());
                }
            }
            else if (e.type == SDL_CONTROLLERDEVICEADDED) open_controllers();
            else if (e.type == SDL_CONTROLLERDEVICEREMOVED) {
                for (int i = 0; i < R4K_MAX_PADS; i++) {
                    if (g_pad[i] && !SDL_GameControllerGetAttached(g_pad[i])) {
                        SDL_GameControllerClose(g_pad[i]);
                        g_pad[i] = NULL;
                    }
                }
                open_controllers();
            }
        }
        if (app.quit) break;

        Uint64 now = SDL_GetPerformanceCounter();
        float dt = (float)(now - prev) / (float)freq;
        prev = now;
        if (app.headless) dt = 1.0f / 60.0f;
        if (dt > 0.1f) dt = 0.1f;

        R4KPad pads[R4K_MAX_PADS];
        int npads = R4K_MAX_PADS;
        gather_pads(&app, pads, &npads);

        /* On the launch screen there was no controller route to quitting the
         * app at all — SELECT opens options, START launches. B quits outright. */
        if (app.current < 0 && pads[0].pressed[R4K_B]) {
            app.quit = true;
        }

        bool menu_key = (app.current >= 0) ? pads[0].pressed[R4K_START]
                                           : pads[0].pressed[R4K_SELECT];
        if (menu_key && !g_menu.open) {
            g_menu.open = true;
            g_menu.sel = M_RESUME;
            r4k_sfx(760, 50, 40);
        }

        R4KPad gamepads[R4K_MAX_PADS];
        memcpy(gamepads, pads, sizeof gamepads);
        for (int i = 0; i < R4K_MAX_PADS; i++) {
            gamepads[i].held[R4K_START] = false;
            gamepads[i].pressed[R4K_START] = false;
        }

        if (g_menu.open) {
            menu_update(&pads[0], dt);
            if (g_quit_to_launcher) {
                g_quit_to_launcher = false;
                if (app.current >= 0) {
                    if (games[app.current]->shutdown) games[app.current]->shutdown();
                    app.current = -1;
                    r4k_launcher_init(&app.lc);
                    SDL_SetWindowTitle(g_win, "Retro 4K");
                    r4k_music_play(&TUNE_MENU);
                }
            }
            /* draw the frozen scene, then the menu on top */
            if (app.current < 0) r4k_launcher_draw(&app.lc, &g_canvas, app.games, app.ngames);
            else if (games[app.current]->draw) games[app.current]->draw(&g_canvas);
            menu_draw(&g_canvas);
        } else if (app.current < 0) {
            int launch = -1;
            r4k_launcher_update(&app.lc, pads, npads, dt, &launch);
            if (launch >= 0 && launch < app.ngames) {
                app.current = launch;
                if (games[app.current]->init) games[app.current]->init();
                SDL_SetWindowTitle(g_win, games[app.current]->title);
            }
            r4k_launcher_draw(&app.lc, &g_canvas, app.games, app.ngames);
        } else {
            if (games[app.current]->update) games[app.current]->update(gamepads, npads, dt);
            if (games[app.current]->draw)   games[app.current]->draw(&g_canvas);
        }

        if (app.current >= 0 && app.debug_every > 0 && games[app.current]->debug &&
            app.frames % app.debug_every == 0) {
            char dbg[256];
            games[app.current]->debug(dbg, sizeof dbg);
            fprintf(stderr, "[f%05d] %s\n", app.frames, dbg);
        }

        if (app.headless) {
            if (app.shot && app.frames == app.shot_at) {
                /* Report the truth. This used to print "wrote <path>" even when
                 * the open had failed, so a test reading the screenshot would
                 * carry on against a file that was never created. */
                if (write_ppm(app.shot, &g_canvas)) {
                    fprintf(stderr, "[retro4k] wrote %s at frame %d\n", app.shot, app.frames);
                } else {
                    fprintf(stderr, "[retro4k] FAILED to write %s at frame %d\n",
                            app.shot, app.frames);
                    app.write_failed = true;
                }
            }
            if (app.shot_dir && app.shot_every > 0 && app.frames % app.shot_every == 0) {
                char path[512];
                snprintf(path, sizeof path, "%s/frame-%05d.ppm", app.shot_dir, app.frames);
                if (!write_ppm(path, &g_canvas)) {
                    fprintf(stderr, "[retro4k] FAILED to write %s\n", path);
                    app.write_failed = true;
                }
            }
            if (app.frames + 1 >= app.limit) break;
        } else {
            present(&app);
        }
    }

    if (app.current >= 0 && games[app.current]->shutdown) games[app.current]->shutdown();
    if (!app.headless) r4k_audio_shutdown();
    for (int i = 0; i < R4K_MAX_PADS; i++) if (g_pad[i]) SDL_GameControllerClose(g_pad[i]);
    if (g_tex) SDL_DestroyTexture(g_tex);
    if (g_ren) SDL_DestroyRenderer(g_ren);
    if (g_win) SDL_DestroyWindow(g_win);
    SDL_Quit();
    /* A screenshot that did not land is a failed run, not a quiet one: a test
     * that reads the file must not be told everything was fine. */
    return app.write_failed ? 1 : 0;
}
