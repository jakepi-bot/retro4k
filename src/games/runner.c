/* runner.c — BRICK RUNNER: a side-scrolling platformer. Hand-built original
 * level, original character art drawn from primitives, original sound.
 */
#include "r4k.h"
#include <string.h>
#include <stdlib.h>
#include <stdio.h>
#include <math.h>
#include <time.h>

#define TILE 16
#define LW   140        /* level width  in tiles */
#define LH   15         /* level height in tiles */
#define VIEW_W (R4K_CANVAS_W / TILE)   /* 20 */
#define VIEW_H (R4K_CANVAS_H / TILE)   /* 15 */

enum {
    T_EMPTY = 0, T_GROUND, T_BRICK, T_QUESTION, T_USED, T_PIPE, T_COIN, T_FLAG
};

static uint8_t g_tile[LH][LW];

typedef struct {
    float x, y, vx, vy;
    bool  on_ground, facing_left;
    float coyote, jump_buffer;
    float anim;
} Player;

typedef struct {
    float x, y, vx;
    bool  alive, on_ground;
    float squash;   /* stomp animation */
} Enemy;

#define MAX_ENEMY 16
static Player g_pl;
static Enemy  g_en[MAX_ENEMY];
static int    g_nen;
static float  g_cam;
static int    g_score[2], g_coins, g_lives[2];
static float  g_time_left;
static bool   g_won, g_dead;
static float  g_dead_timer;
static bool   g_two;      /* two players, taking turns   */
static int    g_turn;     /* whose turn it is            */

#define P_SCORE (g_score[g_turn])
#define P_LIVES (g_lives[g_turn])

/* ------------------------------------------------------------- the level */

static void set_t(int x, int y, int t)
{
    if (x >= 0 && x < LW && y >= 0 && y < LH) g_tile[y][x] = (uint8_t)t;
}

static void add_enemy(int tx, int ty)
{
    if (g_nen >= MAX_ENEMY) return;
    g_en[g_nen].x = (float)(tx * TILE);
    g_en[g_nen].y = (float)(ty * TILE);
    g_en[g_nen].vx = -42.0f;
    g_en[g_nen].alive = true;
    g_en[g_nen].on_ground = false;
    g_en[g_nen].squash = 0.0f;
    g_nen++;
}

static void build_level(void)
{
    memset(g_tile, 0, sizeof g_tile);
    g_nen = 0;

    for (int x = 0; x < LW; x++) { set_t(x, 13, T_GROUND); set_t(x, 14, T_GROUND); }

    /* three pits to jump */
    for (int x = 44; x <= 45; x++) { set_t(x, 13, T_EMPTY); set_t(x, 14, T_EMPTY); }
    for (int x = 76; x <= 78; x++) { set_t(x, 13, T_EMPTY); set_t(x, 14, T_EMPTY); }
    for (int x = 104; x <= 105; x++) { set_t(x, 13, T_EMPTY); set_t(x, 14, T_EMPTY); }

    /* question blocks */
    const int qx[] = { 14, 20, 34, 52, 68, 90, 112, 126 };
    const int qy[] = {  9,  9,  9,  9,  5,  9,   9,   9 };
    for (size_t i = 0; i < sizeof qx / sizeof qx[0]; i++) set_t(qx[i], qy[i], T_QUESTION);

    /* brick clusters */
    for (int x = 18; x <= 22; x++) if (x != 20) set_t(x, 5, T_BRICK);
    for (int x = 30; x <= 36; x++) set_t(x, 9, T_BRICK);
    for (int x = 88; x <= 94; x++) set_t(x, 9, T_BRICK);
    for (int x = 108; x <= 114; x++) if (x != 112) set_t(x, 5, T_BRICK);
    for (int x = 122; x <= 128; x++) if (x != 126) set_t(x, 5, T_BRICK);

    /* pipes: 2 tiles wide, sitting on the ground */
    struct { int x, h; } pipes[] = { {26, 2}, {58, 3}, {96, 2}, {132, 2} };
    for (size_t i = 0; i < sizeof pipes / sizeof pipes[0]; i++)
        for (int y = 13 - pipes[i].h; y <= 12; y++) {
            set_t(pipes[i].x, y, T_PIPE);
            set_t(pipes[i].x + 1, y, T_PIPE);
        }

    /* coins: arcs over the pits and a few free ones */
    const int cx[] = { 21, 22, 23, 44, 45, 63, 64, 76, 77, 78, 92, 93, 104, 105, 118, 119 };
    const int cy[] = {  8,  8,  8,  9,  9,  8,  8, 10, 10, 10,  7,  7,  9,  9,   8,   8 };
    for (size_t i = 0; i < sizeof cx / sizeof cx[0]; i++) set_t(cx[i], cy[i], T_COIN);

    /* the flagpole */
    for (int y = 6; y <= 12; y++) set_t(137, y, T_FLAG);

    /* enemies */
    add_enemy(22, 12); add_enemy(40, 12); add_enemy(50, 12); add_enemy(64, 12);
    add_enemy(84, 12); add_enemy(100, 12); add_enemy(118, 12); add_enemy(130, 12);
}

/* -------------------------------------------------------------- collision */

static bool solid_tile(int t)
{
    return t == T_GROUND || t == T_BRICK || t == T_QUESTION ||
           t == T_USED   || t == T_PIPE;
}

static bool solid_at(int tx, int ty)
{
    if (tx < 0 || tx >= LW) return true;   /* invisible walls at both ends */
    if (ty < 0 || ty >= LH) return false;
    return solid_tile(g_tile[ty][tx]);
}

static bool hits(float x, float y, float w, float h)
{
    int x0 = (int)floorf(x / TILE);
    int x1 = (int)floorf((x + w - 0.01f) / TILE);
    int y0 = (int)floorf(y / TILE);
    int y1 = (int)floorf((y + h - 0.01f) / TILE);
    for (int ty = y0; ty <= y1; ty++)
        for (int tx = x0; tx <= x1; tx++)
            if (solid_at(tx, ty)) return true;
    return false;
}

#define PL_W 12.0f
#define PL_H 16.0f

/* ------------------------------------------------------------- lifecycle */

static void reset_player(bool full)
{
    g_pl.x = 3 * TILE;
    g_pl.y = 11 * TILE;
    g_pl.vx = g_pl.vy = 0.0f;
    g_pl.on_ground = false;
    g_pl.facing_left = false;
    g_pl.coyote = g_pl.jump_buffer = 0.0f;
    g_pl.anim = 0.0f;
    g_cam = 0.0f;
    if (full) {
        g_lives[0] = g_lives[1] = 3;
        g_score[0] = g_score[1] = 0;
        g_coins = 0;
        g_time_left = 300.0f;
        g_turn = 0;
    }
    g_dead = false;
    g_dead_timer = 0.0f;
}

static void runner_init(void)
{
    r4k_srand(r4k_seed() ^ 0x7ab3);
    g_two = (r4k_players() == 2);
    g_turn = 0;
    r4k_music_play(&TUNE_RUNNER);
    build_level();
    reset_player(true);
    g_won = false;
}

static void kill_player(void)
{
    if (g_dead || g_won) return;
    g_dead = true;
    g_dead_timer = 0.0f;
    P_LIVES--;
    r4k_sfx(220, 260, 45);
}

static void touch_tile_effects(void)
{
    /* coins are collected by overlap, question blocks are hit from below */
    int x0 = (int)(g_pl.x / TILE), x1 = (int)((g_pl.x + PL_W - 1) / TILE);
    int y0 = (int)(g_pl.y / TILE), y1 = (int)((g_pl.y + PL_H - 1) / TILE);
    for (int ty = y0; ty <= y1; ty++) {
        for (int tx = x0; tx <= x1; tx++) {
            if (tx < 0 || tx >= LW || ty < 0 || ty >= LH) continue;
            if (g_tile[ty][tx] == T_COIN) {
                g_tile[ty][tx] = T_EMPTY;
                g_coins++;
                P_SCORE += 200;
                r4k_sfx(1180, 55, 40);
            } else if (g_tile[ty][tx] == T_FLAG) {
                g_won = true;
                r4k_sfx(1046, 120, 50);
            }
        }
    }
}

static void update_player(float dt, const R4KPad *p)
{
    const float ACCEL = 900.0f, MAXV = 148.0f, FRIC = 1500.0f;
    const float GRAV = 1500.0f, JUMP = -430.0f;

    float dir = 0.0f;
    if (p->held[R4K_LEFT])  dir -= 1.0f;
    if (p->held[R4K_RIGHT]) dir += 1.0f;

    if (dir != 0.0f) {
        g_pl.vx += dir * ACCEL * dt;
        g_pl.facing_left = (dir < 0.0f);
    } else {
        float f = FRIC * dt;
        if (g_pl.vx > f) g_pl.vx -= f;
        else if (g_pl.vx < -f) g_pl.vx += f;
        else g_pl.vx = 0.0f;
    }
    if (g_pl.vx >  MAXV) g_pl.vx =  MAXV;
    if (g_pl.vx < -MAXV) g_pl.vx = -MAXV;

    /* jump with a little grace on both sides */
    if (p->pressed[R4K_A]) g_pl.jump_buffer = 0.12f;
    if (g_pl.jump_buffer > 0.0f) g_pl.jump_buffer -= dt;
    if (g_pl.coyote > 0.0f) g_pl.coyote -= dt;

    if (g_pl.jump_buffer > 0.0f && g_pl.coyote > 0.0f) {
        g_pl.vy = JUMP;
        g_pl.on_ground = false;
        g_pl.coyote = 0.0f;
        g_pl.jump_buffer = 0.0f;
        r4k_sfx(520, 90, 35);
    }
    /* variable height: releasing early cuts the rise */
    if (!p->held[R4K_A] && g_pl.vy < -120.0f) g_pl.vy = -120.0f;

    g_pl.vy += GRAV * dt;
    if (g_pl.vy > 620.0f) g_pl.vy = 620.0f;

    /* --- horizontal, one pixel at a time --- */
    float step = g_pl.vx * dt;
    float sgn = step < 0.0f ? -1.0f : 1.0f;
    int n = (int)fabsf(step);
    for (int i = 0; i < n; i++) {
        if (hits(g_pl.x + sgn, g_pl.y, PL_W, PL_H)) { g_pl.vx = 0.0f; break; }
        g_pl.x += sgn;
    }
    float frac = fabsf(step) - (float)n;
    if (frac > 0.0f && g_pl.vx != 0.0f) {
        if (!hits(g_pl.x + sgn * frac, g_pl.y, PL_W, PL_H)) g_pl.x += sgn * frac;
    }

    /* --- vertical, one pixel at a time --- */
    step = g_pl.vy * dt;
    sgn = step < 0.0f ? -1.0f : 1.0f;
    n = (int)fabsf(step);
    frac = fabsf(step) - (float)n;
    g_pl.on_ground = false;
    for (int i = 0; i < n; i++) {
        if (hits(g_pl.x, g_pl.y + sgn, PL_W, PL_H)) {
            if (sgn > 0.0f) { g_pl.on_ground = true; g_pl.coyote = 0.10f; }
            else {
                /* bonked a block from below: question blocks pop a coin */
                int ty = (int)((g_pl.y - 1.0f) / TILE);
                int tx = (int)((g_pl.x + PL_W / 2) / TILE);
                if (tx >= 0 && tx < LW && ty >= 0 && ty < LH && g_tile[ty][tx] == T_QUESTION) {
                    g_tile[ty][tx] = T_USED;
                    g_coins++;
                    P_SCORE += 200;
                    r4k_sfx(1046, 70, 45);
                }
            }
            g_pl.vy = 0.0f;
            break;
        }
        g_pl.y += sgn;
    }
    if (g_pl.on_ground) g_pl.coyote = 0.10f;
    if (frac > 0.0f && g_pl.vy != 0.0f) {
        if (!hits(g_pl.x, g_pl.y + sgn * frac, PL_W, PL_H)) g_pl.y += sgn * frac;
    }

    if (g_pl.vx != 0.0f && g_pl.on_ground) g_pl.anim += dt * 10.0f;

    if (g_pl.y > (float)(LH * TILE) + 32.0f) kill_player();   /* fell in a pit */
    touch_tile_effects();
}

static void update_enemies(float dt)
{
    for (int i = 0; i < g_nen; i++) {
        Enemy *e = &g_en[i];
        if (!e->alive) { if (e->squash > 0.0f) e->squash -= dt; continue; }
        if (e->x < g_cam - 96.0f || e->x > g_cam + R4K_CANVAS_W + 160.0f) continue;

        e->x += e->vx * dt;

        /* turn at a wall */
        if (hits(e->x, e->y, 14.0f, 14.0f)) {
            e->x -= e->vx * dt;
            e->vx = -e->vx;
        }
        /* turn at a ledge */
        float ahead = (e->vx > 0.0f) ? (e->x + 16.0f) : (e->x - 2.0f);
        if (!hits(ahead, e->y + 14.0f, 2.0f, 4.0f) && e->on_ground) {
            e->vx = -e->vx;
        }
        /* gravity */
        if (!hits(e->x, e->y + 1.0f, 14.0f, 14.0f)) {
            e->y += 90.0f * dt;
            e->on_ground = false;
        } else {
            e->on_ground = true;
        }

        /* player interaction */
        if (g_dead || g_won) continue;
        bool overlap = (g_pl.x < e->x + 14.0f && g_pl.x + PL_W > e->x &&
                        g_pl.y < e->y + 14.0f && g_pl.y + PL_H > e->y);
        if (overlap) {
            bool stomping = (g_pl.vy > 60.0f) && (g_pl.y + PL_H - g_pl.vy * dt <= e->y + 6.0f);
            if (stomping) {
                e->alive = false;
                e->squash = 0.25f;
                g_pl.vy = -330.0f;
                P_SCORE += 100;
                r4k_sfx(300, 80, 45);
            } else {
                kill_player();
            }
        }
    }
}

/* --- demo AI: run right, jump when something is in the way --- */

static void ai_input(R4KPad *p)
{
    memset(p, 0, sizeof *p);
    p->held[R4K_RIGHT] = true;

    bool wall  = hits(g_pl.x + 3.0f, g_pl.y, PL_W, PL_H);
    bool gap   = g_pl.on_ground && !hits(g_pl.x + 22.0f, g_pl.y + PL_H + 1.0f, 4.0f, 4.0f);
    bool enemy = false;
    for (int i = 0; i < g_nen; i++)
        if (g_en[i].alive && g_en[i].x > g_pl.x && (g_en[i].x - g_pl.x) < 46.0f) enemy = true;

    if (g_pl.on_ground && (wall || gap || enemy)) {
        p->pressed[R4K_A] = true;
        p->held[R4K_A] = true;
    } else if (g_pl.vy < 0.0f) {
        /* keep holding while rising, or the variable-jump cut kills the jump */
        p->held[R4K_A] = true;
    }
}

/* Two players take turns: losing a life hands the controller over on a fresh
 * level, the way the arcade cabinets this follows did it. */
static void next_turn(void)
{
    if (!g_two) {
        if (P_LIVES <= 0) runner_init();
        else              reset_player(false);
        return;
    }
    int other = 1 - g_turn;
    if (g_lives[other] > 0) {
        g_turn = other;
        build_level();
        reset_player(false);
        g_time_left = 300.0f;
    } else if (P_LIVES > 0) {
        reset_player(false);
    } else {
        runner_init();
    }
}

static void runner_update(const R4KPad *pads, int npads, float dt)
{
    (void)npads;
    const R4KPad *p = &pads[0];
    R4KPad aipad;
    if (r4k_demo()) { ai_input(&aipad); p = &aipad; }

    if (g_won) {
        if (p->pressed[R4K_A] || p->pressed[R4K_START]) {
            runner_init();
        }
        return;
    }
    if (g_dead) {
        g_dead_timer += dt;
        if (g_dead_timer > 1.1f) next_turn();
        return;
    }

    g_time_left -= dt * 2.5f;
    if (g_time_left <= 0.0f) { g_time_left = 0.0f; kill_player(); return; }

    update_player(dt, p);
    update_enemies(dt);

    /* camera follows, clamped to the level */
    float target = g_pl.x + PL_W / 2.0f - R4K_CANVAS_W / 2.0f;
    if (target < 0.0f) target = 0.0f;
    float maxcam = (float)(LW * TILE - R4K_CANVAS_W);
    if (target > maxcam) target = maxcam;
    g_cam += (target - g_cam) * (1.0f - expf(-dt * 12.0f));
}

/* --------------------------------------------------------------- drawing */

static void draw_tile(R4KCanvas *c, int t, int sx, int sy)
{
    switch (t) {
    case T_GROUND:
        r4k_rect(c, sx, sy, TILE, TILE, R4K_RGB(0x7A,0x4A,0x28));
        r4k_rect(c, sx, sy, TILE, 3, R4K_RGB(0x5A,0x8C,0x3E));
        r4k_hline(c, sx, sy + TILE - 1, TILE, R4K_RGB(0x4A,0x2C,0x18));
        r4k_px(c, sx + 4, sy + 8,  R4K_RGB(0x64,0x3A,0x1E));
        r4k_px(c, sx + 11, sy + 11, R4K_RGB(0x64,0x3A,0x1E));
        break;
    case T_BRICK:
        r4k_rect(c, sx, sy, TILE, TILE, R4K_RGB(0xC0,0x5A,0x30));
        r4k_hline(c, sx, sy, TILE, R4K_RGB(0xE0,0x82,0x50));
        r4k_hline(c, sx, sy + 7, TILE, R4K_RGB(0x7A,0x32,0x18));
        r4k_hline(c, sx, sy + TILE - 1, TILE, R4K_RGB(0x7A,0x32,0x18));
        r4k_vline(c, sx + 7, sy, 7, R4K_RGB(0x7A,0x32,0x18));
        r4k_vline(c, sx + 3, sy + 8, 7, R4K_RGB(0x7A,0x32,0x18));
        r4k_vline(c, sx + 11, sy + 8, 7, R4K_RGB(0x7A,0x32,0x18));
        break;
    case T_QUESTION: {
        r4k_rect(c, sx, sy, TILE, TILE, R4K_RGB(0xEC,0xC4,0x48));
        r4k_frame(c, sx, sy, TILE, TILE, R4K_RGB(0x8A,0x6E,0x20));
        r4k_text(c, sx + 5, sy + 4, "?", R4K_RGB(0x5A,0x40,0x10), 1);
        break;
    }
    case T_USED:
        r4k_rect(c, sx, sy, TILE, TILE, R4K_RGB(0x8A,0x6E,0x4A));
        r4k_frame(c, sx, sy, TILE, TILE, R4K_RGB(0x5A,0x46,0x2E));
        break;
    case T_PIPE:
        r4k_rect(c, sx, sy, TILE, TILE, R4K_RGB(0x3E,0x9E,0x5C));
        r4k_vline(c, sx + 2, sy, TILE, R4K_RGB(0x7A,0xD0,0x92));
        r4k_vline(c, sx + TILE - 2, sy, TILE, R4K_RGB(0x22,0x6A,0x3C));
        break;
    case T_COIN: {
        int cx = sx + TILE / 2, cy = sy + TILE / 2;
        r4k_rect(c, cx - 3, cy - 5, 6, 10, R4K_RGB(0xEC,0xC4,0x48));
        r4k_rect(c, cx - 1, cy - 4, 2, 8, R4K_RGB(0xC0,0x96,0x20));
        break;
    }
    case T_FLAG:
        r4k_rect(c, sx + 7, sy, 3, TILE, R4K_RGB(0xB0,0xB8,0xC8));
        break;
    }
}

static void draw_player(R4KCanvas *c, int sx, int sy)
{
    uint32_t skin = R4K_RGB(0xF2,0xC8,0xA0);
    uint32_t shirt = R4K_RGB(0xE2,0x3E,0x32);
    uint32_t pants = R4K_RGB(0x3A,0x4A,0x8C);
    uint32_t hair  = R4K_RGB(0x4A,0x2C,0x18);

    r4k_rect(c, sx + 2, sy,     8, 4, hair);
    r4k_rect(c, sx + 2, sy + 3, 8, 5, skin);
    r4k_px(c, sx + 4, sy + 5, R4K_RGB(0x10,0x14,0x1C));
    r4k_px(c, sx + 7, sy + 5, R4K_RGB(0x10,0x14,0x1C));
    r4k_rect(c, sx + 1, sy + 8, 10, 5, shirt);
    r4k_rect(c, sx + 2, sy + 8, 2, 5, skin);   /* arms */
    r4k_rect(c, sx + 8, sy + 8, 2, 5, skin);

    int ph = (int)(g_pl.anim) & 1;
    if (!g_pl.on_ground) {
        r4k_rect(c, sx + 1, sy + 13, 5, 3, pants);
        r4k_rect(c, sx + 7, sy + 13, 4, 3, pants);
    } else if (ph) {
        r4k_rect(c, sx + 1, sy + 13, 4, 3, pants);
        r4k_rect(c, sx + 8, sy + 13, 4, 3, pants);
    } else {
        r4k_rect(c, sx + 3, sy + 13, 3, 3, pants);
        r4k_rect(c, sx + 7, sy + 13, 3, 3, pants);
    }
}

static void draw_enemy(R4KCanvas *c, const Enemy *e)
{
    int sx = (int)(e->x - g_cam), sy = (int)e->y;
    if (!e->alive) {
        if (e->squash > 0.0f) r4k_rect(c, sx, sy + 11, 14, 3, R4K_RGB(0x8A,0x5A,0x2C));
        return;
    }
    r4k_rect(c, sx, sy + 2, 14, 12, R4K_RGB(0x9A,0x5A,0x2C));
    r4k_rect(c, sx + 1, sy, 12, 4, R4K_RGB(0xC0,0x82,0x4A));
    r4k_rect(c, sx + 2, sy + 5, 4, 4, R4K_RGB(0xF2,0xF6,0xFF));
    r4k_rect(c, sx + 8, sy + 5, 4, 4, R4K_RGB(0xF2,0xF6,0xFF));
    r4k_px(c, sx + 4, sy + 6, R4K_RGB(0x10,0x14,0x1C));
    r4k_px(c, sx + 10, sy + 6, R4K_RGB(0x10,0x14,0x1C));
    r4k_rect(c, sx + 1, sy + 12, 4, 2, R4K_RGB(0x5A,0x32,0x14));
    r4k_rect(c, sx + 9, sy + 12, 4, 2, R4K_RGB(0x5A,0x32,0x14));
}

static void runner_draw(R4KCanvas *c)
{
    r4k_gradient(c, R4K_RGB(0x4A,0x84,0xD8), R4K_RGB(0xA8,0xD0,0xF0));

    /* distant hills, so scrolling is visible */
    for (int i = 0; i < 8; i++) {
        int hx = (int)(i * 96 - (g_cam * 0.35f));
        hx = ((hx % 768) + 768) % 768 - 96;
        int hh = 34 + (i % 3) * 12;
        for (int k = 0; k < hh; k++) {
            int w = (k + 1) * 3;   /* narrow at the top, wide at the base */
            r4k_hline(c, hx - w / 2 + 40, 240 - 32 - hh + k, w, R4K_RGB(0x6E,0xA8,0x74));
        }
    }

    int cam_tile = (int)(g_cam / TILE);
    for (int ty = 0; ty < VIEW_H; ty++) {
        for (int tx = cam_tile - 1; tx <= cam_tile + VIEW_W; tx++) {
            if (tx < 0 || tx >= LW) continue;
            int t = g_tile[ty][tx];
            if (!t) continue;
            int sx = (int)(tx * TILE - g_cam);
            if (t == T_FLAG) {
                r4k_rect(c, sx + 7, ty * TILE, 3, TILE, R4K_RGB(0xB0,0xB8,0xC8));
                if (ty == 6) {
                    r4k_rect(c, sx + 10, ty * TILE + 2, 12, 9, R4K_RGB(0x5C,0xC9,0x6E));
                    r4k_px(c, sx + 11, ty * TILE + 4, R4K_RGB(0x2A,0x6A,0x3C));
                }
                continue;
            }
            draw_tile(c, t, sx, ty * TILE);
        }
    }

    for (int i = 0; i < g_nen; i++) {
        Enemy *e = &g_en[i];
        if (e->x < g_cam - 32.0f || e->x > g_cam + R4K_CANVAS_W + 32.0f) continue;
        draw_enemy(c, e);
    }

    if (!g_dead) draw_player(c, (int)(g_pl.x - g_cam), (int)g_pl.y);

    /* HUD bar */
    r4k_rect(c, 0, 0, R4K_CANVAS_W, 12, R4K_RGBA(0x0A,0x0C,0x13,0xC0));
    char buf[64];
    snprintf(buf, sizeof buf, "P%d  SCORE %d", g_turn + 1, P_SCORE);
    r4k_text(c, 6, 3, buf, R4K_RGB(0xF2,0xF6,0xFF), 1);
    snprintf(buf, sizeof buf, "COIN %d", g_coins);
    r4k_text(c, 116, 3, buf, R4K_RGB(0xEC,0xC4,0x48), 1);
    snprintf(buf, sizeof buf, "LIVES %d", P_LIVES);
    r4k_text(c, 190, 3, buf, R4K_RGB(0x5C,0xC9,0x6E), 1);
    snprintf(buf, sizeof buf, "TIME %d", (int)g_time_left);
    r4k_text(c, 264, 3, buf, R4K_RGB(0x4A,0x9E,0xE2), 1);

    if (g_two) {
        /* two players take turns, so show whose turn it is and how each is doing */
        r4k_rect(c, 0, 12, R4K_CANVAS_W, 13, R4K_RGBA(0x0A,0x0C,0x13,0xB0));
        snprintf(buf, sizeof buf, "P1  LIVES %d", g_lives[0]);
        r4k_text(c, 8, 15, buf,
                 g_turn == 0 ? R4K_RGB(0xEC,0xC4,0x48) : R4K_RGB(0x6C,0x77,0x8C), 1);
        snprintf(buf, sizeof buf, "P2  LIVES %d", g_lives[1]);
        r4k_text(c, 196, 15, buf,
                 g_turn == 1 ? R4K_RGB(0xEC,0xC4,0x48) : R4K_RGB(0x6C,0x77,0x8C), 1);
        r4k_text_center(c, 160, 15, g_turn == 0 ? "P1 UP" : "P2 UP",
                        R4K_RGB(0xF2,0xF6,0xFF), 1);
    }

    if (g_won) {
        r4k_rect(c, 84, 100, 152, 34, R4K_RGBA(0x0A,0x0C,0x13,0xE0));
        r4k_frame(c, 84, 100, 152, 34, R4K_RGB(0x5C,0xC9,0x6E));
        r4k_text_center(c, 160, 108, g_two ? "PLAYER 1 CLEARS IT" : "COURSE CLEAR",
                        R4K_RGB(0x5C,0xC9,0x6E), 1);
        snprintf(buf, sizeof buf, "SCORE %d", P_SCORE);
        r4k_text_center(c, 160, 120, buf, R4K_RGB(0xF2,0xF6,0xFF), 1);
        r4k_text_center(c, 160, 128, "PRESS A TO PLAY AGAIN", R4K_RGB(0x6C,0x77,0x8C), 1);
    } else if (P_LIVES <= 0 && g_dead) {
        r4k_text_center(c, 160, 112, g_two ? "BOTH PLAYERS OUT" : "GAME OVER",
                        R4K_RGB(0xE2,0x3E,0x32), 2);
    }
}

static void runner_shutdown(void) { }

static void runner_debug(char *out, size_t n)
{
    snprintf(out, n, "x=%.1f y=%.1f cam=%.1f sc=%d coins=%d lives=%d won=%d dead=%d p=%d",
             g_pl.x, g_pl.y, g_cam, P_SCORE, g_coins, P_LIVES,
             (int)g_won, (int)g_dead, g_turn + 1);
}

const R4KGame GAME_RUNNER = {
    .id       = "runner",
    .title    = "BRICK RUNNER",
    .subtitle = "RUN AND JUMP",
    .hint     = "REACH THE FLAG AT THE FAR RIGHT",
    .max_players = 2,
    .init     = runner_init,
    .update   = runner_update,
    .draw     = runner_draw,
    .shutdown = runner_shutdown,
    .debug    = runner_debug,
};
