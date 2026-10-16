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

unsigned r4k_seed(void) { return g_seed ? g_seed : 1u; }
bool     r4k_demo(void) { return g_demo; }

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

#define MAX_SCRIPT 256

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
    int   frames;
    int   start_game;   /* index or -1 */
    ScriptStep script[MAX_SCRIPT];
    int   nscript;
} App;

static SDL_Window   *g_win;
static SDL_Renderer *g_ren;
static SDL_Texture  *g_tex;
static SDL_GameController *g_pad[R4K_MAX_PADS];
static bool g_prev[R4K_MAX_PADS][R4K_BTN_COUNT];
static R4KCanvas g_canvas;
static uint32_t g_buf[R4K_CANVAS_W * R4K_CANVAS_H];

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

    int n = 1;
    if (g_pad[1]) n = 2;
    *npads = n;
}

/* ----------------------------------------------------------- presentation */

static void write_ppm(const char *path, const R4KCanvas *c)
{
    FILE *f = fopen(path, "wb");
    if (!f) return;
    fprintf(f, "P6\n%d %d\n255\n", c->w, c->h);
    for (int i = 0; i < c->w * c->h; i++) {
        uint32_t v = c->px[i];
        unsigned char rgb[3] = { (unsigned char)((v >> 16) & 0xFF),
                                 (unsigned char)((v >> 8) & 0xFF),
                                 (unsigned char)(v & 0xFF) };
        fwrite(rgb, 1, 3, f);
    }
    fclose(f);
}

static void present(App *app)
{
    int ww = 0, wh = 0;
    if (g_win) SDL_GetWindowSize(g_win, &ww, &wh);
    if (ww <= 0 || wh <= 0) return;

    int scale = ww / R4K_CANVAS_W;
    int sy = wh / R4K_CANVAS_H;
    if (sy < scale) scale = sy;
    if (scale < 1) scale = 1;

    int dw = R4K_CANVAS_W * scale;
    int dh = R4K_CANVAS_H * scale;
    SDL_Rect dst = { (ww - dw) / 2, (wh - dh) / 2, dw, dh };

    SDL_UpdateTexture(g_tex, NULL, g_canvas.px, R4K_CANVAS_W * (int)sizeof(uint32_t));
    SDL_SetRenderDrawColor(g_ren, 0, 0, 0, 255);
    SDL_RenderClear(g_ren);
    SDL_RenderCopy(g_ren, g_tex, NULL, &dst);

    if (app->scanlines && scale >= 2) {
        SDL_SetRenderDrawColor(g_ren, 0, 0, 0, 90);
        for (int y = dst.y; y < dst.y + dst.h; y += scale)
            SDL_RenderDrawLine(g_ren, dst.x, y, dst.x + dst.w - 1, y);
    }
    SDL_RenderPresent(g_ren);
}

/* ------------------------------------------------------------------ setup */

static void parse_script(App *app, const char *spec)
{
    /* "30:a,60:start,90:left" — frame:button, pad defaults to 0 */
    char buf[512];
    snprintf(buf, sizeof buf, "%s", spec);
    char *save = NULL;
    for (char *tok = strtok_r(buf, ",", &save); tok; tok = strtok_r(NULL, ",", &save)) {
        if (app->nscript >= MAX_SCRIPT) break;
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
        else if (!strcmp(argv[i], "--debug") && i + 1 < argc) app.debug_every = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--demo"))                   g_demo = true;
        else if (!strcmp(argv[i], "--no-scanlines"))            app.scanlines = false;
        else if (!strcmp(argv[i], "--game") && i + 1 < argc) {
            const char *id = argv[++i];
            for (int g = 0; g < ngames; g++)
                if (!strcmp(games[g]->id, id)) app.start_game = g;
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
    if (!app.headless) r4k_audio_init();
    open_controllers();

    Uint32 flags = SDL_WINDOW_RESIZABLE | SDL_WINDOW_ALLOW_HIGHDPI;
    g_win = SDL_CreateWindow("retro4k", SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED,
                             R4K_CANVAS_W * 4, R4K_CANVAS_H * 4, flags);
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
    g_tex = SDL_CreateTexture(g_ren, SDL_PIXELFORMAT_ARGB8888,
                              SDL_TEXTUREACCESS_STREAMING, R4K_CANVAS_W, R4K_CANVAS_H);
    g_canvas.w = R4K_CANVAS_W;
    g_canvas.h = R4K_CANVAS_H;
    g_canvas.px = g_buf;

    r4k_launcher_init(&app.lc);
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
                    app.fullscreen = !app.fullscreen;
                    SDL_SetWindowFullscreen(g_win, app.fullscreen ? SDL_WINDOW_FULLSCREEN_DESKTOP : 0);
                } else if (sym == SDLK_F3) {
                    app.scanlines = !app.scanlines;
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
        int npads = 1;
        gather_pads(&app, pads, &npads);

        if (app.current < 0) {
            int launch = -1;
            r4k_launcher_update(&app.lc, pads, npads, dt, &launch);
            if (launch >= 0 && launch < app.ngames) {
                app.current = launch;
                if (games[app.current]->init) games[app.current]->init();
                SDL_SetWindowTitle(g_win, games[app.current]->title);
            }
            r4k_launcher_draw(&app.lc, &g_canvas, app.games, app.ngames);
        } else {
            if (games[app.current]->update) games[app.current]->update(pads, npads, dt);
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
                write_ppm(app.shot, &g_canvas);
                fprintf(stderr, "[retro4k] wrote %s at frame %d\n", app.shot, app.frames);
            }
            if (app.shot_dir && app.shot_every > 0 && app.frames % app.shot_every == 0) {
                char path[512];
                snprintf(path, sizeof path, "%s/frame-%05d.ppm", app.shot_dir, app.frames);
                write_ppm(path, &g_canvas);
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
    return 0;
}
