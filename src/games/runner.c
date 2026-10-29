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
    T_EMPTY = 0, T_GROUND, T_BRICK, T_QUESTION, T_USED, T_PIPE, T_COIN, T_FLAG,
    T_QMUSH   /* a question block holding a mushroom instead of a coin */
};

static uint8_t g_tile[LH][LW];

typedef struct {
    float x, y, vx, vy;
    bool  on_ground, facing_left;
    float coyote, jump_buffer;
    float anim;
    bool  big;       /* grown: taller, and a hit shrinks rather than kills */
} Player;

typedef struct {
    float x, y, vx;
    bool  alive, on_ground;
    float squash;   /* stomp animation */
    int   kind;     /* 0 mushroom, 1 turtle, 2 flying turtle, 3 pipe plant, 4 bullet */
    float phase;     /* animation / bobbing */
} Enemy;

typedef struct {
    float x, y, vx, vy;
    bool  alive, emerging;
    float emerge;
} Powerup;

typedef struct {
    float x, y, vx, vy;
    bool  alive, on_ground;
    int   hp;
    int   kind;
    float flash;      /* brief flash after taking a hit */
    float attack;     /* countdown to the next dodgeable jump */
    float wind;       /* telegraphed wind-up before the jump   */
    float shot_cd;    /* countdown to the next fired attack  */
    float hit_cd;     /* cannot be damaged again this quickly */
} Boss;

typedef struct { float x, y, vx; bool alive; } BossShot;

static BossShot g_bshot[4];



#define MAX_ENEMY 16
#define MAX_PART  48
#define MAX_BUMP  6

typedef struct { float x, y, vx, vy, life; uint32_t col; } Particle;
typedef struct { int tx, ty; float t; } Bump;
static void spawn_spark(float x, float y, uint32_t col, float up);

static Player g_pl;
static float  g_pl_h = 16.0f;   /* player height; grows to 24 with a mushroom */
static Enemy  g_en[MAX_ENEMY];
static Powerup g_pw;
static Boss    g_boss;
static int     g_level;       /* index into LEVELS */
static Particle g_part[MAX_PART];
static Bump     g_bump[MAX_BUMP];
static int    g_nbump;

/* Pipes are recorded so they can be drawn with a rim and so DOWN on one can
 * take you somewhere. warp is an index into this table, or -1 for a plain
 * pipe. */
#define MAX_PIPES 8
typedef struct { int x, top, warp; } Pipe;
static Pipe  g_pipe[MAX_PIPES];
static int   g_npipe;
static float g_pipe_t;        /* > 0 while entering or leaving a pipe */
static int   g_pipe_dir;      /* 1 entering, -1 emerging, 0 idle */
static int   g_pipe_from;     /* which pipe we went into */
static int   g_pipe_draw;     /* which pipe to mask the sprite behind */
static int    g_nen;
static float  g_cam;
static int    g_score[2], g_coins, g_lives[2];
static float  g_time_left;
static float  g_invuln;    /* grace period after shrinking */
static float  g_land_t;    /* >0 right after a hard landing: squash frame */
static float  g_time_acc;  /* free-running clock for blink/sparkle/flap */
static float  g_cleared_t; /* >0 while the course-clear pause shows */
static int    g_blocked;   /* columns no player can pass, per level */
static bool   g_won, g_dead;
static float  g_dead_timer;
static bool   g_two;      /* two players, taking turns   */
static int    g_turn;     /* whose turn it is            */

/* Palette selected per world band. The three bands share no colors with each
 * other (outlines excepted) so day / cavern / ember read at a glance. */
static uint32_t g_pal_dirt, g_pal_grass, g_pal_brick, g_pal_bricklit;
static uint32_t g_pal_pipe, g_pal_pipelt, g_pal_hill2;

#define P_SCORE (g_score[g_turn])
#define P_LIVES (g_lives[g_turn])
static void play_level_music(void);

#define PL_W       12.0f
#define PL_H_SMALL 16.0f
#define PL_H_BIG   24.0f
#define PL_H (g_pl_h)

/* ------------------------------------------------------------- the level */

static void set_t(int x, int y, int t)
{
    if (x >= 0 && x < LW && y >= 0 && y < LH) g_tile[y][x] = (uint8_t)t;
}

static void add_enemy(int tx, int ty, int kind)
{
    if (g_nen >= MAX_ENEMY) return;
    g_en[g_nen].x = (float)(tx * TILE);
    g_en[g_nen].y = (float)(ty * TILE);
    g_en[g_nen].alive = true;
    g_en[g_nen].on_ground = false;
    g_en[g_nen].squash = 0.0f;
    g_en[g_nen].kind = kind;
    g_en[g_nen].phase = 0.0f;
    switch (kind) {
      case 1: g_en[g_nen].vx = -38.0f; break;
      case 2: g_en[g_nen].vx = -34.0f; break;
      case 3: g_en[g_nen].vx = 0.0f; break;
      case 4: g_en[g_nen].vx = -90.0f; break;
      default: g_en[g_nen].vx = -42.0f;
    }
    g_nen++;
}

/* ------------------------------------------------------------ level data */

typedef struct { int x0, x1; }     Span;
typedef struct { int x, y, mush; } QBlock;
typedef struct { int x0, x1, y; }  BrickRun;
typedef struct { int x, h, warp; } PipeDef;
typedef struct { int x, y, k; } Spot;

/* Every level is assembled from the same handful of parts, so adding one is
 * data rather than code.
 *
 * Interactive blocks all sit on row 9, and that is deliberate: row 9 is the
 * lowest row a small player can hit from the ground. A 61px jump from y=192
 * puts their head at y=131, and row 9's underside is y=160, so it is reachable
 * with room to spare — while anything on row 5 (underside y=96) is scenery that
 * nobody can ever touch. */
typedef struct {
    const char *name;
    Span     gaps[6];  int ngaps;
    QBlock   q[8];     int nq;
    BrickRun b[9];     int nb;
    PipeDef  p[5];     int np;
    Spot     c[20];    int nc;
    Spot     e[14];    int ne;
    int      flag_x;   /* -1 when the level is won by beating the boss instead */
    int      boss;
} LevelSpec;

static const LevelSpec LEVELS[] = {
    {   /* 1 — a gentle introduction: one pit at a time, one pipe to learn */
        "GREEN HILLS",
        .gaps = { {44,45}, {76,78}, {104,105} }, .ngaps = 3,
        .q  = { {14,9,1}, {20,9,0}, {52,9,0}, {68,9,1}, {84,9,0}, {100,9,0}, {118,9,0} }, .nq = 7,
        .b  = { {17,19,9}, {30,36,9}, {88,94,9}, {108,114,9}, {122,128,9} }, .nb = 5,
        .p  = { {26,2,2}, {58,3,-1}, {96,2,-1}, {132,2,-1} }, .np = 4,
        .c  = { {21,8},{22,8},{23,8},{44,9},{45,9},{63,8},{64,8},{76,10},{77,10},{78,10},
                {92,7},{93,7},{104,9},{105,9},{118,8},{119,8} }, .nc = 16,
        .e  = { {34,12},{40,12},{50,12},{64,12},{84,12},{100,12},{118,12},{130,12} }, .ne = 8,
        .flag_x = 137, .boss = 0,
    },
    {   /* 2 — pipes everywhere, and the gaps get wider */
        "PIPELINE",
        .gaps = { {30,32}, {62,64}, {88,91}, {112,113} }, .ngaps = 4,
        .q  = { {18,9,1}, {44,9,0}, {72,9,1}, {98,9,0}, {124,9,0} }, .nq = 5,
        .b  = { {24,28,9}, {52,58,9}, {76,82,9}, {116,120,9} }, .nb = 4,
        /* The pipe must not sit immediately before a pit: clearing it lands you
         * in the pit. It was at 60, with the gap at 62-64. */
        .p  = { {14,3,3}, {38,2,-1}, {68,2,-1}, {94,2,-1}, {128,2,-1} }, .np = 5,
        .c  = { {31,10},{32,10},{44,8},{62,10},{63,10},{64,10},{70,8},{88,10},{89,10},
                {112,9},{113,9},{124,8} }, .nc = 12,
        .e  = { {20,12},{26,12},{42,12},{48,12},{60,12},{66,12},{78,12},
                {86,12},{96,12},{108,12},{122,12},{132,12} }, .ne = 12,
        .flag_x = 136, .boss = 0,
    },
    {   /* 3 — a boss in a proven arena */
        "OVERSEER",
        .gaps = { {30,32}, {70,73} }, .ngaps = 2,
        .q  = { {14,9,1}, {48,9,1}, {86,9,0} }, .nq = 3,
        .b  = { {20,26,9}, {54,60,9}, {78,84,9} }, .nb = 3,
        .p  = { {32,2,-1}, {94,2,-1} }, .np = 2,
        .c  = { {31,10},{32,10},{48,8},{70,10},{71,10},{72,10},{73,10},{86,8} }, .nc = 8,
        .e  = { {18,12},{34,12},{44,12},{62,12},{74,12},{92,12} }, .ne = 6,
        .flag_x = -1, .boss = 1,
    },
    {   /* 4 — W2-1: a high ledge route; this is the proven clearable pattern */
        "HIGH LEDGE",
        .gaps = { {30,32}, {70,73} }, .ngaps = 2,
        .q  = { {18,9,1}, {54,9,0}, {92,9,0} }, .nq = 3,
        .b  = { {20,26,9}, {58,64,9}, {82,88,9} }, .nb = 3,
        .p  = { {34,2,-1}, {98,2,-1} }, .np = 2,
        .c  = { {31,10},{32,10},{54,8},{70,10},{71,10},{72,10},{73,10},{92,8} }, .nc = 8,
        .e  = { {22,12},{38,12},{48,12},{68,12},{80,12},{96,12} }, .ne = 6,
        .flag_x = 136, .boss = 0,
    },
    {   /* 5 — W2-2: a low-ceiling underground valley; proven pipe pattern */
        "UNDER VALLEY",
        .gaps = { {30,32}, {62,64}, {88,91}, {112,113} }, .ngaps = 4,
        .q  = { {18,9,1}, {44,9,0}, {72,9,1}, {98,9,0}, {124,9,0} }, .nq = 5,
        .b  = { {24,28,9}, {52,58,9}, {76,82,9}, {116,120,9} }, .nb = 4,
        .p  = { {14,3,3}, {38,2,-1}, {68,2,-1}, {94,2,-1}, {128,2,-1} }, .np = 5,
        .c  = { {31,10},{32,10},{44,8},{46,8},{62,10},{63,10},{64,10},{70,8},{88,10},{89,10},
                {112,9},{113,9},{124,8} }, .nc = 13,
        .e  = { {22,12},{30,12},{44,12},{52,12},{64,12},{72,12},{80,12},
                {88,12},{98,12},{110,12},{124,12},{134,12} }, .ne = 12,
        .flag_x = 136, .boss = 0,
    },
    {   /* 6 - a boss behind a short gauntlet */
        "PIPE BOSS",
        .gaps = { {30,32}, {70,73} }, .ngaps = 2,
        .q  = { {14,9,1}, {52,9,1}, {88,9,0} }, .nq = 3,
        .b  = { {22,28,9}, {56,62,9}, {80,86,9} }, .nb = 3,
        .p  = { {36,3,-1}, {96,3,-1} }, .np = 2,
        .c  = { {31,10},{32,10},{52,8},{70,10},{71,10},{72,10},{73,10},{88,8} }, .nc = 8,
        .e  = { {20,12},{38,12},{46,12},{66,12},{78,12},{94,12} }, .ne = 6,
        .flag_x = -1, .boss = 2,
    },
    {   /* 7 - a brick maze */
        "MAZE II",
        .gaps = { {26,28}, {54,56}, {96,98} }, .ngaps = 3,
        .q  = { {12,9,1}, {40,9,0}, {66,9,1}, {78,9,0}, {110,9,0} }, .nq = 5,
        .b  = { {18,24,9}, {30,36,9}, {44,50,9}, {60,65,9}, {67,72,9},
                {78,82,9}, {88,94,9}, {102,108,9}, {114,120,9} }, .nb = 9,
        .p  = { {39,2,2}, {84,3,-1}, {126,2,-1} }, .np = 3,
        .c  = { {27,10},{28,10},{40,8},{54,10},{55,10},{56,10},{66,8},{84,8},
                {96,10},{97,10},{98,10},{110,8} }, .nc = 12,
        .e  = { {20,12},{26,12},{42,12},{48,12},{60,12},{66,12},{78,12},
                {86,12},{96,12},{108,12},{122,12},{132,12} }, .ne = 12,
        .flag_x = 136, .boss = 0,
    },
    {   /* 8 - high ground and long gaps */
        "SKY BRIDGE",
        .gaps = { {40,41}, {70,72}, {100,102}, {128,129} }, .ngaps = 4,
        .q  = { {14,9,1}, {34,9,0}, {58,8,1}, {84,9,0}, {108,9,0} }, .nq = 5,
        .b  = { {17,19,9}, {40,44,9}, {62,66,9}, {90,94,9}, {112,118,9} }, .nb = 5,
        .p  = { {50,2,-1}, {80,3,-1} }, .np = 2,
        .c  = { {21,8},{22,8},{23,8},{40,7},{41,7},{59,9},{70,10},{71,10},{72,10},
                {85,8},{100,9},{101,9},{128,9} }, .nc = 13,
        .e  = { {36,12},{46,12},{76,12},{94,12},{110,12},{124,12} }, .ne = 6,
        .flag_x = 136, .boss = 0,
    },
    {   /* 9 - the final boss in a proven arena */
        "FINAL BOSS",
        .gaps = { {30,32}, {70,73} }, .ngaps = 2,
        .q  = { {16,9,1}, {50,9,1}, {90,9,0} }, .nq = 3,
        .b  = { {22,28,9}, {56,62,9}, {80,86,9} }, .nb = 3,
        .p  = { {40,2,-1}, {100,2,-1} }, .np = 2,
        .c  = { {31,10},{32,10},{50,8},{70,10},{71,10},{72,10},{73,10},{90,8} }, .nc = 8,
        .e  = { {20,12},{36,12},{46,12},{64,12},{76,12},{94,12} }, .ne = 6,
        .flag_x = -1, .boss = 3,
    },
};
#define NLEVELS ((int)(sizeof LEVELS / sizeof LEVELS[0]))
static bool is_solid_t(int t)
{
    return t == T_GROUND || t == T_BRICK || t == T_QUESTION ||
           t == T_USED   || t == T_PIPE   || t == T_QMUSH;
}

/* Can the player physically get past this column at all?
 *
 * Either they can jump onto whatever is stacked on the ground (61px is the
 * most a small player has), or there is a ceiling with at least 16px of
 * headroom under it. Anything else is a wall nobody can pass — which is what a
 * brick sitting on a 3-high pipe was: a 64px wall, and the player was stuck
 * against it forever. The threshold matches the jump.
 *
 * This is a floor on reachability, not a difficulty judgement: it says a wall
 * is not impossible, not that the level is easy. */
static bool column_passable(int x)
{
    if (g_tile[12][x] != T_EMPTY && is_solid_t(g_tile[12][x])) {
        int t = 12;
        while (t > 0 && is_solid_t(g_tile[t - 1][x])) t--;
        return (208 - t * TILE) <= 61;
    }
    for (int y = 12; y >= 0; y--)
        if (is_solid_t(g_tile[y][x]))
            return (208 - (y + 1) * TILE) >= 16;
    return true;
}

static int count_impassable_columns(void)
{
    int n = 0;
    for (int x = 0; x < LW; x++) if (!column_passable(x)) n++;
    return n;
}

static void build_level(const LevelSpec *L)
{
    memset(g_tile, 0, sizeof g_tile);
    g_nen = 0;
    g_npipe = 0;
    g_boss.alive = false;

    for (int x = 0; x < LW; x++) { set_t(x, 13, T_GROUND); set_t(x, 14, T_GROUND); }

    for (int i = 0; i < L->ngaps; i++)
        for (int x = L->gaps[i].x0; x <= L->gaps[i].x1; x++) {
            set_t(x, 13, T_EMPTY);
            set_t(x, 14, T_EMPTY);
        }

    for (int i = 0; i < L->nq; i++)
        set_t(L->q[i].x, L->q[i].y, L->q[i].mush ? T_QMUSH : T_QUESTION);

    for (int i = 0; i < L->nb; i++)
        for (int x = L->b[i].x0; x <= L->b[i].x1; x++) set_t(x, L->b[i].y, T_BRICK);

    for (int i = 0; i < L->np; i++) {
        for (int y = 13 - L->p[i].h; y <= 12; y++) {
            set_t(L->p[i].x, y, T_PIPE);
            set_t(L->p[i].x + 1, y, T_PIPE);
        }
        if (g_npipe < MAX_PIPES) {
            g_pipe[g_npipe].x    = L->p[i].x;
            g_pipe[g_npipe].top  = 13 - L->p[i].h;
            g_pipe[g_npipe].warp = L->p[i].warp;
            g_npipe++;
        }
    }

    for (int i = 0; i < L->nc; i++) set_t(L->c[i].x, L->c[i].y, T_COIN);

    /* Never leave a block sitting directly on top of a pipe. A 3-high pipe is
     * 48px and a block on row 9 adds another 16, making a 64px wall — and a
     * small player can only jump 61px, so the level cannot be finished. Level 3
     * shipped with exactly that and the player got stuck against it forever.
     * Clearing the row above every pipe makes that unrepresentable. */
    for (int i = 0; i < g_npipe; i++) {
        int above = g_pipe[i].top - 1;
        if (above >= 0) {
            set_t(g_pipe[i].x, above, T_EMPTY);
            set_t(g_pipe[i].x + 1, above, T_EMPTY);
        }
    }

    if (L->flag_x >= 0)
        for (int y = 6; y <= 12; y++) set_t(L->flag_x, y, T_FLAG);

    for (int i = 0; i < L->ne; i++) {
        int ek = L->e[i].k;
        if (ek == 0 && g_level >= 3) {
            if (i % 5 == 2) ek = 1;       /* turtle shell */
            else if (i % 7 == 4) ek = 2;   /* flying turtle */
            else if (i % 9 == 6 && g_level >= 6) ek = 4;   /* bullet */
        }
        int ex = L->e[i].x, ey = L->e[i].y;
        /* An enemy spawned over a pit walks off the edge and falls out of the
         * world before the camera ever shows it. Skip those placements. */
        if (ey + 1 < LH && is_solid_t(g_tile[ey + 1][ex])) add_enemy(ex, ey, ek);
    }

    if (L->boss) {
        g_boss.alive     = true;
        g_boss.x         = 120.0f * TILE;
        g_boss.y         = 11.0f * TILE;
        g_boss.vx        = -34.0f;
        g_boss.vy        = 0.0f;
        g_boss.hp        = 3;
        g_boss.kind      = L->boss ? L->boss : 1;
        g_boss.flash     = 0.0f;
        g_boss.attack    = 1.0f;
        g_boss.wind      = 0.0f;
        g_boss.shot_cd   = 1.2f;
        g_boss.hit_cd    = 0.0f;
        g_boss.on_ground = false;
    }
    for (int i = 0; i < 4; i++) g_bshot[i].alive = false;

    g_blocked = count_impassable_columns();
}

static const char *level_name(void)
{
    if (g_level < 0 || g_level >= NLEVELS) return "";
    return LEVELS[g_level].name;
}


/* -------------------------------------------------------------- collision */

static bool solid_tile(int t)
{
    return is_solid_t(t);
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

#define PL_W       12.0f
#define PL_H_SMALL 16.0f
#define PL_H_BIG   24.0f
#define PL_H (g_pl_h)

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
    g_pl.big = false;
    g_pl_h = PL_H_SMALL;
    g_invuln = 0.0f;
    g_pw.alive = false;
    g_nbump = 0;
    g_pipe_t = 0.0f;
    g_pipe_dir = 0;
    g_pipe_draw = -1;
    g_cleared_t = 0.0f;
    for (int i = 0; i < MAX_PART; i++) g_part[i].life = 0.0f;
    g_cam = 0.0f;
    /* Every life gets a fresh timer.
     *
     * This assignment used to sit inside the `full` branch only, so dying on a
     * time-out respawned the player at timer 0 — they re-died on the very next
     * frame, lost all three lives in about three seconds, and the game silently
     * restarted without them ever getting to play. */
    g_time_left = 300.0f;
    if (full) {
        g_lives[0] = g_lives[1] = 3;
        g_score[0] = g_score[1] = 0;
        g_coins = 0;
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
    g_level = r4k_start_level() - 1;
    if (g_level < 0) g_level = 0;
    if (g_level >= NLEVELS) g_level = NLEVELS - 1;
    build_level(&LEVELS[g_level]);
    play_level_music();
    reset_player(true);
    if (r4k_demo()) { g_lives[0] = g_lives[1] = 99; }   /* QA: don't reset the run */
    g_won = false;
}

/* Reaching the flag — or beating the boss on the last level — moves on after a
 * short pause, so the screen does not cut mid-stride. */
static void level_cleared(void)
{
    if (g_cleared_t > 0.0f || g_won) return;
    g_cleared_t = 1.5f;
    r4k_sfx(1046, 180, 55);
}

static void play_level_music(void)
{
    r4k_music_play(LEVELS[g_level].boss ? &TUNE_BOSS : &TUNE_RUNNER);
}

static void advance_level(void)
{
    g_level++;
    if (g_level >= NLEVELS) {
        g_won = true;
        r4k_sfx(1320, 260, 55);
        return;
    }
    build_level(&LEVELS[g_level]);
    play_level_music();
    reset_player(false);
    g_time_left = 300.0f;
    r4k_sfx(760, 120, 45);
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
                spawn_spark((float)(tx * TILE) + 8.0f, (float)(ty * TILE) + 4.0f,
                            R4K_RGB(0xEF,0xC4,0x3B), -120.0f);
                r4k_sfx(1180, 55, 40);
            } else if (g_tile[ty][tx] == T_FLAG) {
                level_cleared();
                return;      /* the level was rebuilt underneath us */
            }
        }
    }
}

/* --------------------------------------------------- blocks and power-ups */

static void add_bump(int tx, int ty)
{
    for (int i = 0; i < g_nbump; i++)
        if (g_bump[i].tx == tx && g_bump[i].ty == ty) { g_bump[i].t = 0.18f; return; }
    if (g_nbump >= MAX_BUMP) return;
    g_bump[g_nbump].tx = tx;
    g_bump[g_nbump].ty = ty;
    g_bump[g_nbump].t  = 0.18f;
    g_nbump++;
}

/* how far up a just-hit block is drawn */
static float bump_offset(int tx, int ty)
{
    for (int i = 0; i < g_nbump; i++)
        if (g_bump[i].tx == tx && g_bump[i].ty == ty) {
            float p = 1.0f - g_bump[i].t / 0.18f;
            return -3.0f * sinf(p * 3.14159265f);
        }
    return 0.0f;
}

static void spawn_mushroom(int tx, int ty)
{
    g_pw.x = (float)(tx * TILE) + 2.0f;
    g_pw.y = (float)(ty * TILE);
    g_pw.vx = 0.0f;
    g_pw.vy = 0.0f;
    g_pw.alive = true;
    g_pw.emerging = true;
    g_pw.emerge = 0.0f;
}

static void spawn_brick_particles(int tx, int ty)
{
    for (int i = 0; i < 4; i++) {
        for (int k = 0; k < MAX_PART; k++) {
            if (g_part[k].life > 0.0f) continue;
            g_part[k].x  = (float)(tx * TILE) + 2.0f + (float)(i % 2) * 7.0f;
            g_part[k].y  = (float)(ty * TILE) + 2.0f + (float)(i / 2) * 7.0f;
            g_part[k].vx = ((i % 2) ? 1.0f : -1.0f) * (36.0f + (float)i * 10.0f);
            g_part[k].vy = -180.0f - (float)(i / 2) * 50.0f;
            g_part[k].life = 0.85f;
            g_part[k].col  = R4K_RGB(0xC0,0x5A,0x30);
            break;
        }
    }
}

/* Small visual burst: coin sparkles, power-up pops, stomp puffs, boss hits.
 * Purely cosmetic — gameplay never reads particle state. */
static void spawn_spark(float x, float y, uint32_t col, float up)
{
    for (int k = 0; k < MAX_PART; k++) {
        if (g_part[k].life > 0.0f) continue;
        g_part[k].x  = x;
        g_part[k].y  = y;
        g_part[k].vx = ((float)(rand() % 60) - 30.0f);
        g_part[k].vy = up;
        g_part[k].life = 0.45f;
        g_part[k].col  = col;
        return;
    }
}

static void grow_player(void)
{
    if (g_pl.big) return;
    g_pl.y -= (PL_H_BIG - PL_H_SMALL);   /* keep the feet where they were */
    g_pl_h = PL_H_BIG;
    g_pl.big = true;
    g_invuln = 0.5f;
}

static void shrink_player(void)
{
    g_pl_h = PL_H_SMALL;
    g_pl.big = false;
    g_pl.y += (PL_H_BIG - PL_H_SMALL);
    g_invuln = 1.6f;
    r4k_sfx(260, 150, 45);
}

static void update_powerup(float dt)
{
    if (!g_pw.alive) return;

    if (g_pw.emerging) {                 /* rises up out of the block */
        g_pw.emerge += dt;
        g_pw.y -= 24.0f * dt;
        if (g_pw.emerge >= 0.55f) { g_pw.emerging = false; g_pw.vx = 46.0f; }
        return;
    }

    g_pw.vy += 900.0f * dt;
    if (g_pw.vy > 320.0f) g_pw.vy = 320.0f;

    float step = g_pw.vy * dt;
    float sgn = step < 0.0f ? -1.0f : 1.0f;
    int n = (int)fabsf(step);
    for (int i = 0; i < n; i++) {
        if (hits(g_pw.x, g_pw.y + sgn, 12.0f, 12.0f)) { g_pw.vy = 0.0f; break; }
        g_pw.y += sgn;
    }

    float dx = g_pw.vx * dt;
    if (hits(g_pw.x + dx, g_pw.y, 12.0f, 12.0f)) g_pw.vx = -g_pw.vx;
    else                                          g_pw.x += dx;

    /* A mushroom walks straight off a ledge rather than turning back the way
     * an enemy does — it has to be able to reach you. */

    bool picked = (g_pl.x < g_pw.x + 12.0f && g_pl.x + PL_W > g_pw.x &&
                   g_pl.y < g_pw.y + 12.0f && g_pl.y + PL_H > g_pw.y);
    if (picked) {
        g_pw.alive = false;
        spawn_spark(g_pw.x + 6.0f, g_pw.y, R4K_RGB(0xE2,0x3E,0x32), -110.0f);
        spawn_spark(g_pw.x + 6.0f, g_pw.y, R4K_RGB(0xF2,0xF6,0xFF), -150.0f);
        P_SCORE += 1000;
        if (g_pl.big) {
            r4k_sfx(1180, 130, 45);
        } else {
            grow_player();
            r4k_sfx(880, 130, 45);
        }
    }
    if (g_pw.y > (float)(LH * TILE) + 40.0f) g_pw.alive = false;
}

static void update_particles(float dt)
{
    for (int i = 0; i < MAX_PART; i++) {
        Particle *q = &g_part[i];
        if (q->life <= 0.0f) continue;
        q->life -= dt;
        q->vy += 1100.0f * dt;
        q->x += q->vx * dt;
        q->y += q->vy * dt;
    }
}

static void update_bumps(float dt)
{
    for (int i = 0; i < g_nbump; i++) {
        g_bump[i].t -= dt;
        if (g_bump[i].t <= 0.0f) {
            g_bump[i] = g_bump[g_nbump - 1];
            g_nbump--;
            i--;
        }
    }
}

/* --------------------------------------------------------- pipes and warps */

/* Index of the pipe the player is standing on top of, or -1. */
static int pipe_stand_on(void)
{
    if (!g_pl.on_ground) return -1;
    int cx = (int)((g_pl.x + PL_W / 2.0f) / TILE);
    int by = (int)((g_pl.y + PL_H + 1.0f) / TILE);   /* the row under the feet */
    for (int i = 0; i < g_npipe; i++) {
        if (g_pipe[i].top != by) continue;
        if (cx == g_pipe[i].x || cx == g_pipe[i].x + 1) return i;
    }
    return -1;
}

/* How far the sprite should be sunk into the pipe right now, in pixels. */
static int pipe_sink(void)
{
    if (g_pipe_dir > 0) {
        float p = 1.0f - g_pipe_t / 0.55f;
        if (p < 0.0f) p = 0.0f;
        if (p > 1.0f) p = 1.0f;
        return (int)(p * (PL_H + 4.0f));
    }
    if (g_pipe_dir < 0) {
        float p = g_pipe_t / 0.45f;
        if (p < 0.0f) p = 0.0f;
        if (p > 1.0f) p = 1.0f;
        return (int)(p * (PL_H + 4.0f));
    }
    return 0;
}

static void update_pipe_warp(float dt)
{
    g_pipe_t -= dt;
    if (g_pipe_t > 0.0f) return;

    if (g_pipe_dir > 0) {
        int w = g_pipe[g_pipe_from].warp;
        if (w < 0 || w >= g_npipe) { g_pipe_dir = 0; return; }
        g_pl.x  = (float)(g_pipe[w].x * TILE) + 2.0f;
        g_pl.y  = (float)(g_pipe[w].top * TILE) - PL_H;
        g_pl.vx = g_pl.vy = 0.0f;
        g_pl.on_ground = true;
        /* keep the camera sane across the jump */
        float target = g_pl.x + PL_W / 2.0f - R4K_CANVAS_W / 2.0f;
        if (target < 0.0f) target = 0.0f;
        float maxcam = (float)(LW * TILE - R4K_CANVAS_W);
        if (target > maxcam) target = maxcam;
        g_cam = target;
        g_pipe_draw = w;
        g_pipe_t = 0.45f;
        g_pipe_dir = -1;
        r4k_sfx(620, 110, 40);
    } else {
        g_pipe_dir = 0;
    }
}

/* --- the boss: three stomps, and it does not stop coming --- */

static void update_boss(float dt)
{
    if (!g_boss.alive) return;
    Boss *b = &g_boss;
    if (b->flash > 0.0f) b->flash -= dt;

    b->x += b->vx * dt;
    /* The horizontal test uses a box that stops above the boss's feet. With the
     * full 22px height the box dips into the ground tile it is standing on, so
     * it registered a wall every frame, flipped direction every frame, and
     * never actually moved. */
    if (hits(b->x, b->y, 22.0f, 20.0f)) {
        b->x -= b->vx * dt;
        b->vx = -b->vx;
    }
    /* Vertical motion must be integrated from vy even while resting: the
     * old code only moved inside the "airborne" branch, so a hop that set
     * vy negative was immediately cancelled by the ground probe and the boss
     * never left the floor. */
    b->vy += 850.0f * dt;
    if (b->vy > 400.0f) b->vy = 400.0f;
    if (b->vy < 0.0f) {
        b->y += b->vy * dt;
        b->on_ground = false;
    } else if (hits(b->x, b->y + 1.0f, 22.0f, 22.0f)) {
        b->vy = 0.0f;
        b->on_ground = true;
    } else {
        b->y += b->vy * dt;
        b->on_ground = false;
    }

    /* it holds its arena rather than wandering off down the level */
    if (b->x < 106.0f * TILE) { b->x = 106.0f * TILE; b->vx =  38.0f; }
    if (b->x > 131.0f * TILE) { b->x = 131.0f * TILE; b->vx = -38.0f; }

    /* A dodgeable hop every second or so. The boss crouches for a moment
     * first, so the attack is telegraphed rather than surprising. */
    b->attack -= dt;
    if (b->attack <= 0.0f && b->on_ground) {
        b->wind = 0.35f;                       /* visible wind-up */
        b->attack = 0.95f + (float)(r4k_rand() % 40) / 100.0f;
    }
    if (b->wind > 0.0f) {
        b->wind -= dt;
        if (b->wind <= 0.0f && b->on_ground) {
            float hop = (b->kind == 2) ? -340.0f : (b->kind == 3 ? -380.0f : -295.0f);
            b->vy = hop;
            b->shot_cd = (b->kind == 3) ? 0.7f : (b->kind == 2 ? 1.0f : 1.2f);
            r4k_sfx(520, 60, 40);
        }
    }
    if (b->hit_cd > 0.0f) b->hit_cd -= dt;

    /* Boss also fires a shot so the encounter has to be dodged, not just
       stomped. This is what makes the fight about timing instead of piling
       three jumps on top of one another. */
    b->shot_cd -= dt;
    if (b->shot_cd <= 0.0f && b->on_ground) {
        for (int k = 0; k < 4; k++) {
            if (g_bshot[k].alive) continue;
            float d = (g_pl.x > b->x) ? 1.0f : -1.0f;
            g_bshot[k].x = b->x + 10.0f;
            g_bshot[k].y = b->y + 8.0f;
            g_bshot[k].vx = d * 180.0f;
            g_bshot[k].alive = true;
            r4k_sfx(330, 60, 35);
            break;
        }
        b->shot_cd = 1.2f + (float)(r4k_rand() % 60) / 100.0f;
    }

    if (g_dead || g_won) return;

    bool overlap = (g_pl.x < b->x + 22.0f && g_pl.x + PL_W > b->x &&
                    g_pl.y < b->y + 22.0f && g_pl.y + PL_H > b->y);
    if (!overlap) return;

    bool stomping = (g_pl.vy > 60.0f) &&
                    (g_pl.y + PL_H - g_pl.vy * dt <= b->y + 10.0f);
    if (stomping && b->hit_cd <= 0.0f) {
        g_pl.vy = -350.0f;
        b->hp--;
        b->flash = 0.4f;
        b->hit_cd = 0.90f;
        spawn_spark(b->x + 11.0f, b->y + 6.0f, R4K_RGB(0xFF,0xF4,0xA0), -130.0f);
        spawn_spark(b->x + 11.0f, b->y + 6.0f, R4K_RGB(0xE2,0x3E,0x32), -170.0f);
        P_SCORE += 400;
        r4k_sfx(240, 130, 50);
        /* A boss survives a stomp, so unlike an enemy the player is STILL
         * overlapping it next frame — and since the bounce makes vy negative,
         * that same overlap reads as a hit and kills them instantly. Without
         * this grace period the boss could never be beaten at all: every
         * successful stomp was immediately fatal. */
        g_invuln = 0.55f;
        if (b->hp <= 0) {
            b->alive = false;
            spawn_brick_particles((int)(b->x / TILE), (int)(b->y / TILE));
            for (int pi = 0; pi < 8; pi++)
                spawn_spark(b->x + 11.0f, b->y + 11.0f,
                            (pi & 1) ? R4K_RGB(0xFF,0xF4,0xA0) : R4K_RGB(0xEC,0xC4,0x48),
                            -220.0f + (float)pi * 22.0f);
            P_SCORE += 2000;
            level_cleared();
        }
    } else if (g_invuln > 0.0f || b->hit_cd > 0.0f) {
        /* still flashing, or boss on damage cooldown */
    } else if (g_pl.big) {
        shrink_player();
    } else {
        kill_player();
    }
}

static void update_player(float dt, const R4KPad *p)
{
    const float ACCEL = 900.0f, MAXV = p->held[R4K_B] ? 220.0f : 148.0f, FRIC = 1500.0f;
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
                /* Bonked a block from below. The player's box can straddle a
                 * tile boundary, so pick the solid tile nearest its middle
                 * rather than trusting the centre column — otherwise a block
                 * is hit and nothing happens. A question block pops whatever
                 * it holds; a brick breaks if the player is big, and a small
                 * player only makes it jump. */
                int ty = (int)((g_pl.y - 1.0f) / TILE);
                if (ty >= 0 && ty < LH) {
                    int x0 = (int)(g_pl.x / TILE);
                    int x1 = (int)((g_pl.x + PL_W - 0.01f) / TILE);
                    int cx = (int)((g_pl.x + PL_W / 2.0f) / TILE);
                    int tx = -1, bestd = 999;
                    for (int q = x0; q <= x1; q++) {
                        if (q < 0 || q >= LW || g_tile[ty][q] == 0) continue;
                        int d = (q > cx) ? (q - cx) : (cx - q);
                        if (d < bestd) { bestd = d; tx = q; }
                    }
                    if (tx >= 0) {
                        int t = g_tile[ty][tx];
                        if (t == T_QUESTION) {
                            g_tile[ty][tx] = T_USED;
                            g_coins++;
                            P_SCORE += 200;
                            add_bump(tx, ty);
                            spawn_spark((float)(tx * TILE) + 8.0f, (float)(ty * TILE) - 4.0f,
                                        R4K_RGB(0xEF,0xC4,0x3B), -140.0f);
                            r4k_sfx(1046, 70, 45);
                        } else if (t == T_QMUSH) {
                            g_tile[ty][tx] = T_USED;
                            add_bump(tx, ty);
                            spawn_mushroom(tx, ty);
                            spawn_spark((float)(tx * TILE) + 8.0f, (float)(ty * TILE) - 4.0f,
                                        R4K_RGB(0xF2,0xF6,0xFF), -60.0f);
                            r4k_sfx(760, 110, 45);
                        } else if (t == T_BRICK) {
                            add_bump(tx, ty);
                            if (g_pl.big) {
                                g_tile[ty][tx] = T_EMPTY;
                                P_SCORE += 50;
                                spawn_brick_particles(tx, ty);
                                r4k_sfx(300, 90, 45);
                            } else {
                                r4k_sfx(200, 50, 35);
                            }
                        }
                    }
                }
            }
            if (sgn > 0.0f && g_pl.vy > 300.0f) g_land_t = 0.14f; /* hard landing */
            g_pl.vy = 0.0f;
            break;
        }
        g_pl.y += sgn;
    }
    if (g_pl.on_ground) g_pl.coyote = 0.10f;
    if (frac > 0.0f && g_pl.vy != 0.0f) {
        if (!hits(g_pl.x, g_pl.y + sgn * frac, PL_W, PL_H)) {
            g_pl.y += sgn * frac;
        } else if (sgn > 0.0f) {
            /* Blocked while descending: we are resting on something, even
             * though the sub-pixel step never crossed a whole pixel boundary.
             *
             * This matters more than it looks. Gravity adds 25px/s per frame,
             * which is 0.42px — so while standing still it takes three frames
             * to accumulate a whole pixel, and only on that third frame did the
             * integer loop run and set on_ground. Everything gated on on_ground
             * (coyote time, standing on a pipe) therefore flickered at 20Hz. */
            g_pl.on_ground = true;
            g_pl.coyote = 0.10f;
        }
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

        if (e->kind != 3) {                       /* stationary pipe plant */
            e->x += e->vx * dt;

            /* turn at a wall */
            if (hits(e->x, e->y, 14.0f, 14.0f)) {
                e->x -= e->vx * dt;
                e->vx = -e->vx;
            }
            /* turn at a ledge unless airborne / bullet / flying */
            if (e->kind != 2 && e->kind != 4) {
                float ahead = (e->vx > 0.0f) ? (e->x + 16.0f) : (e->x - 2.0f);
                if (!hits(ahead, e->y + 14.0f, 2.0f, 4.0f) && e->on_ground) {
                    e->vx = -e->vx;
                }
            }
        }

        if (e->kind == 2) {       /* flying turtle bobs instead of falling */
            e->phase += dt * 5.0f;
            e->y += (sinf(e->phase) * 0.45f) * (1.0f / dt) * 0.0f;
            e->y = (float)((int)e->y / TILE) * (float)TILE + 0.4f * sinf(e->phase);
            e->on_ground = false;
        } else if (e->kind == 3) {
            /* pipe plant stays planted; no gravity */
            e->on_ground = false;
        } else {
            /* gravity */
            if (!hits(e->x, e->y + 1.0f, 14.0f, 14.0f)) {
                e->y += 90.0f * dt;
                e->on_ground = false;
            } else {
                e->on_ground = true;
            }
        }

        /* player interaction */
        if (g_dead || g_won) continue;
        bool overlap = (g_pl.x < e->x + 14.0f && g_pl.x + PL_W > e->x &&
                        g_pl.y < e->y + 14.0f && g_pl.y + PL_H > e->y);
        if (overlap) {
            bool stomping = (g_pl.vy > 60.0f) && (g_pl.y + PL_H - g_pl.vy * dt <= e->y + 6.0f);
            if (stomping) {
                e->alive = false;
                e->squash = 0.40f;
                spawn_spark(e->x + 7.0f, e->y + 4.0f, R4K_RGB(0xF2,0xF6,0xFF), -90.0f);
                g_pl.vy = -330.0f;
                P_SCORE += 100;
                r4k_sfx(300, 80, 45);
            } else if (g_invuln > 0.0f) {
                /* still flashing from the last hit */
            } else if (g_pl.big) {
                shrink_player();     /* grown players shrink instead of dying */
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

    /* A boss fight needs different behaviour from a level: running right just
     * runs away from it, and the boss holds its arena so it cannot follow.
     * Close on it and hop when we are near enough to land on its head. */
    /* Dodge boss shots: jump when one is heading toward Mario at foot level. */
    bool dodge_shot = false;
    for (int k = 0; k < 4; k++) {
        if (!g_bshot[k].alive) continue;
        BossShot *ss = &g_bshot[k];
        if (fabsf(ss->y - (g_pl.y + 4.0f)) > 12.0f) continue;
        if (ss->vx < 0.0f && ss->x > g_pl.x && ss->x - g_pl.x < 135.0f) dodge_shot = true;
        if (ss->vx > 0.0f && ss->x < g_pl.x && g_pl.x - ss->x < 135.0f) dodge_shot = true;
    }

    if (g_boss.alive && fabsf(g_boss.x - g_pl.x) < 260.0f) {
        float d = g_boss.x - g_pl.x;          /* + means it is to our right */
        if (d > 6.0f)       p->held[R4K_RIGHT] = true;
        else if (d < -6.0f) p->held[R4K_LEFT]  = true;

        float close = 148.0f + fabsf(g_boss.vx);
        if (dodge_shot) {
            p->pressed[R4K_A] = true;
            p->held[R4K_A] = true;
        } else if (g_pl.on_ground && fabsf(d) < close * 0.5f) {
            p->pressed[R4K_A] = true;
            p->held[R4K_A] = true;
        } else if (g_pl.vy < 0.0f) {
            p->held[R4K_A] = true;   /* keep holding, or the jump gets cut */
        }
        return;
    }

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
        build_level(&LEVELS[g_level]);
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
    /* Whose controller is live. With two players taking turns this has to
     * follow the turn — reading pads[0] unconditionally meant player 1's pad
     * drove player 2's character on player 2's turn. */
    const R4KPad *p = &pads[g_two ? g_turn : 0];
    R4KPad aipad;
    if (r4k_demo()) { ai_input(&aipad); p = &aipad; }

    if (g_won) {
        if (p->pressed[R4K_A] || p->pressed[R4K_START]) {
            runner_init();
        }
        return;
    }
    if (g_cleared_t > 0.0f) {          /* the world holds still for a moment */
        g_cleared_t -= dt;
        if (g_cleared_t <= 0.0f) { g_cleared_t = 0.0f; advance_level(); }
        return;
    }
    if (g_dead) {
        g_dead_timer += dt;
        if (g_dead_timer > 1.1f) next_turn();
        return;
    }

    g_time_left -= dt * 2.5f;
    if (g_time_left <= 0.0f) { g_time_left = 0.0f; kill_player(); return; }

    /* A pipe is a way in: DOWN on top of one takes you to its partner. */
    if (g_pipe_t <= 0.0f && p->pressed[R4K_DOWN]) {
        int pi = pipe_stand_on();
        if (pi >= 0 && g_pipe[pi].warp >= 0) {
            g_pipe_from = pi;
            g_pipe_draw = pi;
            g_pipe_t    = 0.55f;
            g_pipe_dir  = 1;
            r4k_sfx(300, 150, 40);
        }
    }
    if (g_pipe_t > 0.0f) { update_pipe_warp(dt); return; }

    update_player(dt, p);
    update_enemies(dt);
    update_boss(dt);

    /* Move and collide boss shots. */
    if (!g_won && !g_dead) {
        for (int k = 0; k < 4; k++) {
            BossShot *s = &g_bshot[k];
            if (!s->alive) continue;
            s->x += s->vx * dt;
            if (s->x < g_cam - 40.0f || s->x > g_cam + R4K_CANVAS_W + 40.0f) {
                s->alive = false; continue;
            }
            if (g_pl.x < s->x + 4.0f && g_pl.x + PL_W > s->x - 4.0f &&
                g_pl.y < s->y + 6.0f && g_pl.y + PL_H > s->y - 6.0f) {
                if (g_invuln > 0.0f) {
                    r4k_sfx(180, 30, 20);
                } else if (g_pl.big) {
                    shrink_player();
                } else {
                    kill_player();
                }
                s->alive = false;
            }
        }
    }

    update_powerup(dt);
    update_particles(dt);
    update_bumps(dt);
    if (g_invuln > 0.0f) g_invuln -= dt;
    if (g_land_t > 0.0f) g_land_t -= dt;
    g_time_acc += dt;

    /* the music lifts when something is close, or when time is short */
    bool tense = g_time_left < 60.0f;
    for (int i = 0; i < g_nen; i++)
        if (g_en[i].alive && g_en[i].x > g_pl.x && (g_en[i].x - g_pl.x) < 90.0f)
            tense = true;
    r4k_music_intensity(tense);

    /* camera follows, clamped to the level */
    float target = g_pl.x + PL_W / 2.0f - R4K_CANVAS_W / 2.0f;
    if (target < 0.0f) target = 0.0f;
    float maxcam = (float)(LW * TILE - R4K_CANVAS_W);
    if (target > maxcam) target = maxcam;
    g_cam += (target - g_cam) * (1.0f - expf(-dt * 12.0f));
}

/* --------------------------------------------------------------- drawing */

/* A pipe is a shaft with a rim on top, and the rim is wider than the shaft —
 * that lip is what makes it read as a pipe rather than a green column. */
static void draw_pipe(R4KCanvas *c, int tx, int ty, int sx, int sy)
{
    const bool top     = (ty == 0) || (g_tile[ty - 1][tx] != T_PIPE);
    /* is_left means "this tile IS the left-hand column", i.e. there is no pipe
     * to our left. Testing the opposite — whether a pipe sits to our left —
     * and then using it as "am I the left column" put the highlight and the
     * rim lip on the wrong sides, so the pipe read as a flat green block. */
    const bool is_left = (tx == 0) || (g_tile[ty][tx - 1] != T_PIPE);

    uint32_t body = g_pal_pipe;
    uint32_t lit  = g_pal_pipelt;
    uint32_t dk   = R4K_RGB(0x24,0x70,0x3E);
    uint32_t edge = R4K_RGB(0x12,0x3E,0x24);

    r4k_rect(c, sx, sy, TILE, TILE, body);
    if (is_left) {
        r4k_rect(c, sx + 2, sy, 3, TILE, lit);        /* highlight, left side */
        r4k_vline(c, sx, sy, TILE, edge);
    } else {
        r4k_rect(c, sx + TILE - 4, sy, 3, TILE, dk);  /* shade, right side */
        r4k_vline(c, sx + TILE - 1, sy, TILE, edge);
    }

    if (!top) return;

    int rl = is_left ? sx - 2 : sx;      /* the lip is proud on the outside only */
    int rw = TILE + 2;
    int rh = 7;
    r4k_rect(c, rl, sy, rw, rh, body);
    r4k_rect(c, rl + 2, sy + 2, rw - 4, 3, lit);
    r4k_hline(c, rl, sy, rw, edge);
    r4k_hline(c, rl, sy + rh - 1, rw, edge);
    r4k_vline(c, rl, sy, rh, edge);
    r4k_vline(c, rl + rw - 1, sy, rh, edge);
    r4k_vline(c, sx + (is_left ? 0 : TILE - 1), sy + rh, TILE - rh, edge);
    if (top && is_left)
        r4k_rect(c, sx + 4, sy + rh, TILE - 8, 3, R4K_RGB(0x0A,0x0F,0x0A));
}

static void draw_tile(R4KCanvas *c, int t, int sx, int sy)
{
    switch (t) {
    case T_GROUND: {
        /* Dirt with embedded stones and a grass cap that overhangs 1px, so
         * the cap reads as its own layer instead of paint. */
        uint32_t dk = R4K_RGB(0x10,0x14,0x1C);
        r4k_rect(c, sx, sy, TILE, TILE, g_pal_dirt);
        r4k_rect(c, sx + 3, sy + 7, 4, 3, dk);
        r4k_rect(c, sx + 4, sy + 8, 2, 1, g_pal_dirt);
        r4k_rect(c, sx + 10, sy + 11, 3, 2, dk);
        r4k_rect(c, sx + 6, sy + 13, 2, 1, dk);
        r4k_hline(c, sx, sy + TILE - 1, TILE, dk);
        r4k_rect(c, sx - 1, sy, TILE + 2, 4, g_pal_grass);
        r4k_rect(c, sx - 1, sy, TILE + 2, 1, R4K_RGB(0xF2,0xF6,0xFF));
        r4k_rect(c, sx + 2, sy + 2, 3, 2, dk);
        r4k_rect(c, sx + 9, sy + 1, 4, 2, dk);
        break;
    }
    case T_BRICK: {
        /* Fired clay with a dark mortar grid, icy/colored crown, chipped
         * corners and a beveled base. */
        uint32_t mortar = R4K_RGB(0x10,0x14,0x1C);
        r4k_rect(c, sx, sy, TILE, TILE, g_pal_brick);
        r4k_rect(c, sx, sy, TILE, 2, g_pal_bricklit);
        r4k_hline(c, sx, sy + 7, TILE, mortar);
        r4k_hline(c, sx, sy + 12, TILE, mortar);
        r4k_rect(c, sx, sy + 13, TILE, 3, mortar);
        r4k_vline(c, sx + 5, sy + 2, 6, mortar);
        r4k_vline(c, sx + 11, sy + 8, 5, mortar);
        r4k_rect(c, sx, sy, 3, 3, mortar);              /* chips */
        r4k_rect(c, sx + TILE - 3, sy + 5, 3, 3, mortar);
        r4k_rect(c, sx, sy + TILE - 2, TILE, 2, mortar);
        break;
    }
    case T_QUESTION:
    case T_QMUSH: {
        /* Riveted gold block: dark outer frame, light inner bevel, corner
         * rivets, near-black glyph. */
        uint32_t dk = R4K_RGB(0x18,0x18,0x18);
        r4k_rect(c, sx, sy, TILE, TILE, R4K_RGB(0xEF,0xC5,0x47));
        r4k_frame(c, sx, sy, TILE, TILE, R4K_RGB(0x8A,0x6E,0x20));
        r4k_frame(c, sx + 2, sy + 2, TILE - 4, TILE - 4, R4K_RGB(0xFF,0xF4,0xA0));
        r4k_rect(c, sx + 1, sy + 1, 2, 2, dk);           /* rivets */
        r4k_rect(c, sx + TILE - 3, sy + 1, 2, 2, dk);
        r4k_rect(c, sx + 1, sy + TILE - 3, 2, 2, dk);
        r4k_rect(c, sx + TILE - 3, sy + TILE - 3, 2, 2, dk);
        r4k_text(c, sx + 5, sy + 4, "?", dk, 1);
        break;
    }
    case T_USED:
        /* Spent: cold slate with a stamped X — never ground tones again. */
        r4k_rect(c, sx, sy, TILE, TILE, R4K_RGB(0x2E,0x2A,0x33));
        r4k_frame(c, sx, sy, TILE, TILE, R4K_RGB(0x12,0x12,0x18));
        r4k_text(c, sx + 5, sy + 4, "X", R4K_RGB(0x6C,0x77,0x8C), 1);
        break;
    case T_COIN: {
        int cx = sx + TILE / 2, cy = sy + TILE / 2;
        int tw = (sinf(g_time_acc * 6.0f + (float)sx * 0.2f) > 0.0f) ? 6 : 5;
        r4k_rect(c, cx - tw / 2, cy - 5, tw, 10, R4K_RGB(0xEC,0xC4,0x48));
        r4k_rect(c, cx - 1, cy - 4, 2, 8, R4K_RGB(0xC0,0x96,0x20));
        r4k_px(c, cx - 2, cy - 6, R4K_RGB(0xFF,0xF4,0xA0));   /* glint */
        break;
    }
    case T_FLAG:
        r4k_rect(c, sx + 7, sy, 3, TILE, R4K_RGB(0xB0,0xB8,0xC8));
        break;
    }
}

static void draw_player(R4KCanvas *c, int sx, int sy)
{
    /* Capsule-runner rebuild: full dark outline, two-tone shading, no 1px
     * details. Skin appears only on face and hands; arms wear sleeves. */
    uint32_t skin  = R4K_RGB(0xF7,0xC9,0x96);
    uint32_t shade = R4K_RGB(0xD8,0x9A,0x68);
    uint32_t shirt = R4K_RGB(0xCE,0x4B,0x1E);
    uint32_t shirtdk = R4K_RGB(0x8E,0x2E,0x10);
    uint32_t pants = R4K_RGB(0x2A,0x50,0x94);
    uint32_t pantsdk = R4K_RGB(0x1A,0x32,0x60);
    uint32_t shoe  = R4K_RGB(0x6B,0x3E,0x1E);
    uint32_t shoedk = R4K_RGB(0x3E,0x24,0x10);
    uint32_t white = R4K_RGB(0xFF,0xFF,0xFF);
    uint32_t yellow = R4K_RGB(0xF2,0xC9,0x48);
    uint32_t dark  = R4K_RGB(0x10,0x14,0x1C);
    /* a landing squash frame plus a blink every few seconds so the sprite
     * reads as alive instead of a floating stamp */
    bool land = (g_land_t > 0.0f) && g_pl.on_ground;
    if (land) sy += 1;
    bool blink = (fmodf(g_time_acc, 4.0f) < 0.12f);
    /* Three-frame cycle: 0 = lead leg forward, 1 = pass, 2 = other leg
     * forward. B-held run also lowers the body and drives the arms. */
    int ph = ((int)(g_pl.anim)) % 3;
    bool running = g_pl.vx > 120.0f || g_pl.vx < -120.0f;

    if (!g_pl.big) {
        /* cap with shine + full brim */
        r4k_rect(c, sx + 1, sy,     10, 1, dark);
        r4k_rect(c, sx + 1, sy + 1, 10, 1, shirt);
        r4k_rect(c, sx + 2, sy + 1, 2, 1, white);
        r4k_rect(c, sx + 1, sy + 2, 10, 1, shirt);
        r4k_rect(c, sx,     sy + 3, 12, 1, shirtdk);
        r4k_rect(c, sx,     sy + 3, 1, 1, dark);
        r4k_rect(c, sx + 11, sy + 3, 1, 1, dark);
        /* face: whites stay put, pupils blink */
        r4k_rect(c, sx + 1, sy + 4, 10, 1, dark);
        r4k_rect(c, sx + 2, sy + 4, 8, 1, skin);
        r4k_rect(c, sx + 1, sy + 5, 1, 2, dark);
        r4k_rect(c, sx + 2, sy + 5, 1, 2, skin);
        r4k_rect(c, sx + 3, sy + 5, 2, 2, white);
        r4k_rect(c, sx + 5, sy + 5, 2, 2, skin);
        r4k_rect(c, sx + 7, sy + 5, 2, 2, white);
        r4k_rect(c, sx + 9, sy + 5, 1, 2, skin);
        r4k_rect(c, sx + 10, sy + 5, 1, 2, dark);
        if (!blink) {
            r4k_rect(c, sx + 4, sy + 6, 1, 1, dark);
            r4k_rect(c, sx + 7, sy + 6, 1, 1, dark);
        }
        /* nose shadow + moustache bar */
        r4k_rect(c, sx + 1, sy + 7, 1, 1, dark);
        r4k_rect(c, sx + 2, sy + 7, 3, 1, skin);
        r4k_rect(c, sx + 5, sy + 7, 2, 1, shade);
        r4k_rect(c, sx + 7, sy + 7, 3, 1, skin);
        r4k_rect(c, sx + 10, sy + 7, 1, 1, dark);
        r4k_rect(c, sx + 1, sy + 8, 1, 1, dark);
        r4k_rect(c, sx + 2, sy + 8, 2, 1, skin);
        r4k_rect(c, sx + 4, sy + 8, 4, 1, dark);
        r4k_rect(c, sx + 8, sy + 8, 2, 1, skin);
        r4k_rect(c, sx + 10, sy + 8, 1, 1, dark);
        /* shoulders + overall front with two buttons */
        r4k_rect(c, sx,     sy + 9, 12, 1, dark);
        r4k_rect(c, sx + 1, sy + 9, 10, 1, shirt);
        r4k_rect(c, sx,     sy + 10, 1, 2, dark);
        r4k_rect(c, sx + 1, sy + 10, 1, 2, shirt);
        r4k_rect(c, sx + 2, sy + 10, 1, 2, pants);
        r4k_rect(c, sx + 3, sy + 10, 2, 2, yellow);
        r4k_rect(c, sx + 5, sy + 10, 1, 2, pants);
        r4k_rect(c, sx + 6, sy + 10, 2, 2, yellow);
        r4k_rect(c, sx + 8, sy + 10, 2, 2, pants);
        r4k_rect(c, sx + 10, sy + 10, 1, 2, shirt);
        r4k_rect(c, sx + 11, sy + 10, 1, 2, dark);
        /* belt + hands */
        r4k_rect(c, sx,     sy + 12, 1, 1, dark);
        r4k_rect(c, sx + 1, sy + 12, 1, 1, skin);
        r4k_rect(c, sx + 2, sy + 12, 8, 1, pantsdk);
        r4k_rect(c, sx + 10, sy + 12, 1, 1, skin);
        r4k_rect(c, sx + 11, sy + 12, 1, 1, dark);
        if (!g_pl.on_ground) {
            /* tucked legs, arms thrown up */
            r4k_rect(c, sx + 1, sy + 13, 4, 1, pants);
            r4k_rect(c, sx + 7, sy + 13, 4, 1, pants);
            r4k_rect(c, sx,     sy + 6, 2, 2, skin);
            r4k_rect(c, sx + 10, sy + 6, 2, 2, skin);
            r4k_rect(c, sx,     sy + 8, 2, 1, shirt);
            r4k_rect(c, sx + 10, sy + 8, 2, 1, shirt);
        } else if (land) {
            r4k_rect(c, sx,     sy + 13, 12, 1, pants);   /* squash frame */
        } else if (ph == 0) {
            r4k_rect(c, sx,     sy + 13, 4, 1, pants);    /* lead leg */
            r4k_rect(c, sx + 8, sy + 13, 4, 1, pants);
        } else if (ph == 1) {
            r4k_rect(c, sx + 3, sy + 13, 3, 1, pants);    /* pass */
            r4k_rect(c, sx + 6, sy + 13, 3, 1, pants);
        } else {
            r4k_rect(c, sx + 1, sy + 13, 4, 1, pants);
            r4k_rect(c, sx + 7, sy + 13, 4, 1, pants);
        }
        /* heavy shoes with dark soles */
        r4k_rect(c, sx,     sy + 14, 12, 1, shoe);
        r4k_rect(c, sx,     sy + 15, 12, 1, shoedk);
        r4k_rect(c, sx,     sy + 14, 1, 2, dark);
        r4k_rect(c, sx + 11, sy + 14, 1, 2, dark);
        return;
    }

    /* Grown: 14 wide and 24 tall, with a taller cap, a broader face, wider
     * shoulders and longer legs. It has to read as a DIFFERENT, bigger
     * character — not the small one shifted up. The hitbox stays 12 wide, so
     * the sprite is drawn one pixel proud on each side. */
    int ox = sx - 1;
    /* cap crown + shine + wide brim */
    r4k_rect(c, ox + 2, sy,     10, 1, dark);
    r4k_rect(c, ox + 2, sy + 1, 10, 3, shirt);
    r4k_rect(c, ox + 3, sy + 1, 2, 2, white);
    r4k_rect(c, ox + 1, sy + 4, 12, 1, shirtdk);
    r4k_rect(c, ox + 1, sy + 4, 1, 1, dark);
    r4k_rect(c, ox + 12, sy + 4, 1, 1, dark);
    /* face */
    r4k_rect(c, ox + 2, sy + 5, 1, 5, dark);
    r4k_rect(c, ox + 3, sy + 5, 8, 1, skin);
    r4k_rect(c, ox + 3, sy + 6, 1, 2, skin);
    r4k_rect(c, ox + 4, sy + 6, 2, 2, white);
    r4k_rect(c, ox + 6, sy + 6, 2, 2, skin);
    r4k_rect(c, ox + 8, sy + 6, 2, 2, white);
    r4k_rect(c, ox + 10, sy + 6, 1, 2, skin);
    r4k_rect(c, ox + 11, sy + 5, 1, 5, dark);
    if (!blink) {
        r4k_rect(c, ox + 5, sy + 7, 1, 1, dark);
        r4k_rect(c, ox + 8, sy + 7, 1, 1, dark);
    }
    r4k_rect(c, ox + 3, sy + 8, 3, 1, skin);
    r4k_rect(c, ox + 6, sy + 8, 2, 1, shade);   /* nose */
    r4k_rect(c, ox + 8, sy + 8, 3, 1, skin);
    r4k_rect(c, ox + 3, sy + 9, 2, 1, skin);
    r4k_rect(c, ox + 5, sy + 9, 4, 1, dark);    /* moustache */
    r4k_rect(c, ox + 9, sy + 9, 2, 1, skin);
    r4k_rect(c, ox + 3, sy + 10, 8, 1, shade);  /* jaw shadow */
    /* broad shoulders + overall front with buttons */
    r4k_rect(c, ox,     sy + 11, 14, 1, dark);
    r4k_rect(c, ox + 1, sy + 11, 12, 1, shirt);
    r4k_rect(c, ox,     sy + 12, 1, 5, dark);
    r4k_rect(c, ox + 1, sy + 12, 2, 5, shirt);
    r4k_rect(c, ox + 3, sy + 12, 8, 5, pants);
    r4k_rect(c, ox + 11, sy + 12, 2, 5, shirt);
    r4k_rect(c, ox + 13, sy + 12, 1, 5, dark);
    r4k_rect(c, ox + 4, sy + 13, 2, 2, yellow);
    r4k_rect(c, ox + 8, sy + 13, 2, 2, yellow);
    /* belt + hands */
    r4k_rect(c, ox,     sy + 17, 1, 2, dark);
    r4k_rect(c, ox + 1, sy + 17, 2, 2, skin);
    r4k_rect(c, ox + 3, sy + 17, 8, 2, pantsdk);
    r4k_rect(c, ox + 11, sy + 17, 2, 2, skin);
    r4k_rect(c, ox + 13, sy + 17, 1, 2, dark);
    if (!g_pl.on_ground) {
        /* tucked legs, arms thrown up */
        r4k_rect(c, ox + 2, sy + 19, 4, 3, pants);
        r4k_rect(c, ox + 8, sy + 19, 4, 3, pants);
        r4k_rect(c, ox,     sy + 8, 2, 3, skin);
        r4k_rect(c, ox + 12, sy + 8, 2, 3, skin);
        r4k_rect(c, ox,     sy + 11, 2, 1, shirt);
        r4k_rect(c, ox + 12, sy + 11, 2, 1, shirt);
    } else if (land) {
        r4k_rect(c, ox,     sy + 19, 14, 2, pants);   /* squash */
    } else if (ph == 0) {
        r4k_rect(c, ox + 1, sy + 19, 4, 3, pants);    /* lead leg */
        r4k_rect(c, ox + 9, sy + 19, 4, 3, pants);
    } else if (ph == 1) {
        r4k_rect(c, ox + 4, sy + 19, 2, 3, pants);    /* pass */
        r4k_rect(c, ox + 8, sy + 19, 2, 3, pants);
    } else {
        r4k_rect(c, ox + 2, sy + 19, 4, 3, pants);
        r4k_rect(c, ox + 8, sy + 19, 4, 3, pants);
    }
    if (running && g_pl.on_ground) {
        r4k_rect(c, ox - 1, sy + 13, 2, 4, shirt);     /* pump arms */
        r4k_rect(c, ox - 1, sy + 17, 2, 2, skin);
        r4k_rect(c, ox + 13, sy + 13, 2, 4, shirt);
        r4k_rect(c, ox + 13, sy + 17, 2, 2, skin);
    }
    /* heavy shoes with dark soles */
    r4k_rect(c, ox + 1, sy + 22, 12, 1, shoe);
    r4k_rect(c, ox + 1, sy + 23, 12, 1, shoedk);
    r4k_rect(c, ox + 1, sy + 22, 1, 2, dark);
    r4k_rect(c, ox + 12, sy + 22, 1, 2, dark);
}

static void draw_enemy(R4KCanvas *c, const Enemy *e)
{
    int sx = (int)(e->x - g_cam), sy = (int)e->y;
    if (!e->alive) {
        /* the flattened body shrinks away instead of popping */
        if (e->squash > 0.0f) {
            int w = 6 + (int)(e->squash * 20.0f);   /* 14 -> 6 */
            if (w > 14) w = 14;
            r4k_rect(c, sx + (14 - w) / 2, sy + 13, w, 2, R4K_RGB(0x8A,0x5A,0x2C));
        }
        return;
    }
    float flap = sinf(g_time_acc * 10.0f + e->phase);
    switch (e->kind) {
    case 1: { /* dome-shell turtle */
        uint32_t sh = R4K_RGB(0x3A,0x7A,0x3E), rim = R4K_RGB(0x7A,0xDC,0xA0);
        uint32_t dk = R4K_RGB(0x10,0x14,0x1C), wh = R4K_RGB(0xFF,0xFF,0xFF);
        r4k_rect(c, sx + 5, sy + 1, 1, 4, dk);          /* head */
        r4k_rect(c, sx + 6, sy + 1, 3, 4, sh);
        r4k_rect(c, sx + 9, sy + 1, 1, 4, dk);
        r4k_rect(c, sx + 6, sy + 2, 2, 2, wh);          /* eye stripe */
        r4k_rect(c, sx + 6, sy + 3, 2, 1, dk);
        r4k_rect(c, sx + 4, sy + 5, 6, 1, dk);          /* dome crown */
        r4k_rect(c, sx + 4, sy + 5, 6, 1, rim);
        r4k_rect(c, sx + 3, sy + 6, 1, 5, dk);
        r4k_rect(c, sx + 3, sy + 6, 2, 4, rim);         /* rim arc */
        r4k_rect(c, sx + 5, sy + 6, 5, 5, sh);
        r4k_rect(c, sx + 10, sy + 6, 1, 5, sh);
        r4k_rect(c, sx + 11, sy + 6, 1, 5, dk);
        r4k_rect(c, sx + 2, sy + 7, 1, 4, dk);
        r4k_rect(c, sx + 2, sy + 7, 1, 4, sh);
        r4k_rect(c, sx + 12, sy + 7, 1, 4, dk);
        r4k_rect(c, sx + 2, sy + 11, 11, 1, dk);        /* base line */
        int step = (flap > 0.0f) ? 1 : -1;              /* foot shuffle */
        r4k_rect(c, sx + 1 + step, sy + 12, 4, 2, R4K_RGB(0x4A,0x2C,0x18));
        r4k_rect(c, sx + 9 - step, sy + 12, 4, 2, R4K_RGB(0x4A,0x2C,0x18));
        break;
    }
    case 2: { /* chevron-wing flyer */
        uint32_t sh = R4K_RGB(0x3A,0x7A,0x3E), rim = R4K_RGB(0x7A,0xDC,0xA0);
        uint32_t dk = R4K_RGB(0x10,0x14,0x1C), mem = R4K_RGB(0xE8,0xF0,0xFF);
        int wlift = (flap > 0.0f) ? 0 : 3;              /* two-frame beat */
        r4k_rect(c, sx,     sy - 2 + wlift, 5, 2, mem); /* left chevron */
        r4k_rect(c, sx + 3, sy - 4 + wlift, 3, 2, mem);
        r4k_rect(c, sx,     sy - 2 + wlift, 5, 1, dk);
        r4k_rect(c, sx + 9, sy - 2 + wlift, 5, 2, mem); /* right chevron */
        r4k_rect(c, sx + 8, sy - 4 + wlift, 3, 2, mem);
        r4k_rect(c, sx + 9, sy - 2 + wlift, 5, 1, dk);
        r4k_rect(c, sx + 3, sy + 3, 8, 1, dk);          /* dome */
        r4k_rect(c, sx + 3, sy + 3, 8, 1, rim);
        r4k_rect(c, sx + 2, sy + 4, 1, 6, dk);
        r4k_rect(c, sx + 2, sy + 4, 2, 5, rim);
        r4k_rect(c, sx + 4, sy + 4, 6, 6, sh);
        r4k_rect(c, sx + 10, sy + 4, 1, 6, sh);
        r4k_rect(c, sx + 11, sy + 4, 1, 6, dk);
        r4k_rect(c, sx + 2, sy + 10, 10, 1, dk);
        r4k_rect(c, sx + 5, sy, 4, 3, sh);              /* head */
        r4k_rect(c, sx + 6, sy + 1, 2, 2, rim);
        break;
    }
    case 3: { /* spotted snapdragon: round head, jaw, thorn leaves */
        uint32_t hd = R4K_RGB(0xD6,0x60,0x3A), spot = R4K_RGB(0xFF,0xFF,0xFF);
        uint32_t dk = R4K_RGB(0x10,0x14,0x1C), jaw = R4K_RGB(0x6E,0x1A,0x10);
        uint32_t st = R4K_RGB(0x3A,0x7A,0x30), th = R4K_RGB(0x2E,0x5C,0x26);
        bool open = (sinf(g_time_acc * 4.0f + e->phase) > 0.0f);
        r4k_rect(c, sx + 6, sy + 6, 2, 8, st);          /* stem */
        r4k_rect(c, sx + 2, sy + 9, 4, 2, th);          /* thorn leaves */
        r4k_rect(c, sx + 8, sy + 9, 4, 2, th);
        r4k_rect(c, sx + 4, sy, 6, 1, dk);
        r4k_rect(c, sx + 3, sy + 1, 8, 1, hd);
        r4k_rect(c, sx + 3, sy + 1, 2, 2, spot);
        r4k_rect(c, sx + 2, sy + 2, 10, 2, hd);
        r4k_rect(c, sx + 9, sy + 2, 2, 2, spot);
        r4k_rect(c, sx + 2, sy + 2, 1, 2, dk);
        r4k_rect(c, sx + 11, sy + 2, 1, 2, dk);
        r4k_rect(c, sx + 5, sy + 3, 4, open ? 2 : 1, jaw);  /* jaw */
        r4k_rect(c, sx + 3, sy + 4, 8, 1, hd);
        r4k_rect(c, sx + 4, sy + 5, 6, 1, hd);
        r4k_rect(c, sx + 4, sy + 5, 6, 1, dk);
        break;
    }
    case 4: { /* torpedo: nose cone, tail fins, stripe, angry eye */
        uint32_t bd = R4K_RGB(0x2E,0x2A,0x2E), lt = R4K_RGB(0x66,0x66,0x70);
        uint32_t dk = R4K_RGB(0x10,0x14,0x1C), wh = R4K_RGB(0xF2,0xF6,0xFF);
        r4k_rect(c, sx + 1, sy + 2, 3, 2, dk);          /* tail fins */
        r4k_rect(c, sx + 1, sy + 10, 3, 2, dk);
        r4k_rect(c, sx + 3, sy + 4, 8, 6, bd);          /* hull */
        r4k_rect(c, sx + 3, sy + 4, 8, 1, dk);
        r4k_rect(c, sx + 3, sy + 9, 8, 1, dk);
        r4k_rect(c, sx + 4, sy + 5, 6, 1, lt);          /* top stripe */
        r4k_rect(c, sx + 11, sy + 5, 2, 4, bd);         /* nose cone */
        r4k_rect(c, sx + 13, sy + 6, 1, 2, dk);
        r4k_rect(c, sx + 5, sy + 6, 2, 2, wh);          /* angry eye */
        r4k_rect(c, sx + 5, sy + 7, 2, 1, dk);
        r4k_rect(c, sx - 3, sy + 6, 3, 2, wh);          /* exhaust */
        break;
    }
    default: { /* grumbler: trapezoid body, angry brow, white eyes */
        uint32_t cap = R4K_RGB(0x9A,0x5A,0x2C), flesh = R4K_RGB(0xA0,0x5A,0x2C);
        uint32_t shd = R4K_RGB(0x6E,0x3A,0x1A), dk = R4K_RGB(0x10,0x14,0x1C);
        uint32_t wh = R4K_RGB(0xFF,0xFF,0xFF);
        r4k_rect(c, sx + 5, sy, 4, 1, dk);
        r4k_rect(c, sx + 4, sy + 1, 1, 1, dk);
        r4k_rect(c, sx + 5, sy + 1, 4, 1, cap);
        r4k_rect(c, sx + 9, sy + 1, 1, 1, dk);
        r4k_rect(c, sx + 3, sy + 2, 1, 1, dk);
        r4k_rect(c, sx + 4, sy + 2, 6, 1, cap);
        r4k_rect(c, sx + 10, sy + 2, 1, 1, dk);
        r4k_rect(c, sx + 2, sy + 3, 1, 1, dk);
        r4k_rect(c, sx + 3, sy + 3, 8, 1, cap);
        r4k_rect(c, sx + 11, sy + 3, 1, 1, dk);
        r4k_rect(c, sx + 3, sy + 4, 8, 1, dk);          /* brow bar */
        r4k_rect(c, sx + 2, sy + 5, 10, 2, flesh);
        r4k_rect(c, sx + 10, sy + 5, 2, 2, shd);
        r4k_rect(c, sx + 4, sy + 5, 2, 2, wh);
        r4k_rect(c, sx + 8, sy + 5, 2, 2, wh);
        r4k_rect(c, sx + 5, sy + 6, 1, 1, dk);
        r4k_rect(c, sx + 8, sy + 6, 1, 1, dk);
        r4k_rect(c, sx + 1, sy + 7, 12, 5, flesh);
        r4k_rect(c, sx + 1, sy + 7, 1, 5, dk);
        r4k_rect(c, sx + 12, sy + 7, 1, 5, dk);
        r4k_rect(c, sx + 10, sy + 7, 2, 5, shd);
        r4k_rect(c, sx + 1, sy + 12, 4, 2, R4K_RGB(0x3A,0x20,0x10));
        r4k_rect(c, sx + 9, sy + 12, 4, 2, R4K_RGB(0x3A,0x20,0x10));
        break;
    }
    }
}

/* Three distinct bodies in a shared 22x22 box. The post-hit flash no longer
 * recolors the body (that washed out the silhouette); instead a white outline
 * frame marks it, green marks the damage window, red marks the wind-up. */
static void draw_boss(R4KCanvas *c)
{
    if (!g_boss.alive) return;
    int sx = (int)(g_boss.x - g_cam), sy = (int)g_boss.y;
    if (sx < -40 || sx > R4K_CANVAS_W + 40) return;
    bool crouch = (g_boss.wind > 0.0f);
    if (crouch) sy += 2;

    uint32_t dk = R4K_RGB(0x10,0x14,0x1C);
    uint32_t wh = R4K_RGB(0xF2,0xF6,0xFF);
    bool lit = (g_boss.flash > 0.0f) && ((((int)(g_boss.flash * 30.0f)) & 1) != 0);

    if (g_boss.hit_cd <= 0.0f)
        r4k_frame(c, sx - 2, sy - 2, 26, 26, R4K_RGB(0x5C,0xC9,0x6E));
    if (lit)
        r4k_frame(c, sx - 3, sy - 3, 28, 28, wh);

    if (g_boss.kind == 2) {
        /* PIPE SERPENT: pipe base, rising neck, lunging head */
        uint32_t bd = R4K_RGB(0x23,0x80,0x46), lt = R4K_RGB(0x7A,0xCA,0xD8);
        int lunge = crouch ? 2 : 0;
        r4k_rect(c, sx + 2, sy + 14, 18, 8, g_pal_pipe);
        r4k_rect(c, sx + 2, sy + 14, 18, 2, g_pal_pipelt);
        r4k_rect(c, sx + 2, sy + 14, 2, 8, dk);
        r4k_rect(c, sx + 18, sy + 14, 2, 8, dk);
        r4k_rect(c, sx + 9, sy + 6, 4, 9, bd);        /* neck */
        r4k_rect(c, sx + 9, sy + 6, 1, 9, dk);
        r4k_rect(c, sx + 12, sy + 6, 1, 9, dk);
        r4k_rect(c, sx + 10, sy + 7, 1, 6, lt);
        r4k_rect(c, sx + 5, sy + lunge, 12, 6, bd);   /* head */
        r4k_rect(c, sx + 5, sy + lunge, 12, 1, dk);
        r4k_rect(c, sx + 5, sy + lunge, 1, 6, dk);
        r4k_rect(c, sx + 16, sy + lunge, 1, 6, dk);
        r4k_rect(c, sx + 7, sy + 2 + lunge, 3, 3, wh);
        r4k_rect(c, sx + 12, sy + 2 + lunge, 3, 3, wh);
        r4k_rect(c, sx + 8, sy + 3 + lunge, 1, 1, dk);
        r4k_rect(c, sx + 13, sy + 3 + lunge, 1, 1, dk);
        if (crouch) {                                  /* jaw drops */
            r4k_rect(c, sx + 7, sy + 6 + lunge, 8, 2, R4K_RGB(0x6E,0x1A,0x10));
        } else {
            r4k_rect(c, sx + 7, sy + 6 + lunge, 8, 1, dk);
        }
    } else if (g_boss.kind == 3) {
        /* EMBER BRUTE: horned bulk, horns tilt into the wind-up */
        uint32_t bd = R4K_RGB(0x28,0x58,0xA0), tr = R4K_RGB(0x10,0x28,0x48);
        uint32_t hn = R4K_RGB(0xE8,0xD8,0xB0);
        int tilt = crouch ? 2 : 0;
        r4k_rect(c, sx + 1 - tilt, sy, 4, 5, hn);      /* horns */
        r4k_rect(c, sx + 1 - tilt, sy, 4, 1, dk);
        r4k_rect(c, sx + 17 + tilt, sy, 4, 5, hn);
        r4k_rect(c, sx + 17 + tilt, sy, 4, 1, dk);
        r4k_rect(c, sx + 3, sy + 4, 16, 3, tr);        /* brow plate */
        r4k_rect(c, sx + 3, sy + 4, 16, 1, dk);
        r4k_rect(c, sx + 1, sy + 7, 20, 13, bd);       /* bulk */
        r4k_rect(c, sx + 1, sy + 7, 1, 13, dk);
        r4k_rect(c, sx + 20, sy + 7, 1, 13, dk);
        r4k_rect(c, sx + 3, sy + 8, 3, 10, tr);        /* side shade */
        r4k_rect(c, sx + 5, sy + 9, 3, 3, wh);         /* eyes */
        r4k_rect(c, sx + 14, sy + 9, 3, 3, wh);
        r4k_rect(c, sx + 6, sy + 10, 1, 1, dk);
        r4k_rect(c, sx + 15, sy + 10, 1, 1, dk);
        r4k_rect(c, sx + 8, sy + 14, 6, 2, dk);       /* grim jaw */
        r4k_rect(c, sx + 2, sy + 20, 5, 2, tr);       /* feet */
        r4k_rect(c, sx + 15, sy + 20, 5, 2, tr);
        r4k_rect(c, sx + 2, sy + 20, 5, 1, dk);
        r4k_rect(c, sx + 15, sy + 20, 5, 1, dk);
    } else {
        /* OVERSEER CRAB: wide clawed body, claws open on wind-up */
        uint32_t bd = R4K_RGB(0x6A,0x2E,0x8C), tr = R4K_RGB(0x3C,0x18,0x52);
        int open = crouch ? 3 : 0;
        r4k_rect(c, sx,     sy + 8 - open, 5, 9, tr); /* claws */
        r4k_rect(c, sx,     sy + 8 - open, 5, 1, dk);
        r4k_rect(c, sx,     sy + 8 - open, 1, 9, dk);
        r4k_rect(c, sx + 17, sy + 8 - open, 5, 9, tr);
        r4k_rect(c, sx + 17, sy + 8 - open, 5, 1, dk);
        r4k_rect(c, sx + 21, sy + 8 - open, 1, 9, dk);
        r4k_rect(c, sx + 3, sy + 6, 16, 14, bd);       /* carapace */
        r4k_rect(c, sx + 3, sy + 6, 16, 1, dk);
        r4k_rect(c, sx + 3, sy + 6, 1, 14, dk);
        r4k_rect(c, sx + 18, sy + 6, 1, 14, dk);
        r4k_rect(c, sx + 5, sy + 7, 12, 2, tr);       /* shell bands */
        r4k_rect(c, sx + 5, sy + 11, 12, 2, tr);
        r4k_rect(c, sx + 7, sy + 2, 2, 5, tr);        /* eye stalks */
        r4k_rect(c, sx + 13, sy + 2, 2, 5, tr);
        r4k_rect(c, sx + 6, sy, 4, 4, wh);
        r4k_rect(c, sx + 12, sy, 4, 4, wh);
        r4k_rect(c, sx + 7, sy + 1, 2, 2, dk);
        r4k_rect(c, sx + 13, sy + 1, 2, 2, dk);
        r4k_rect(c, sx + 5, sy + 20, 4, 2, tr);       /* feet */
        r4k_rect(c, sx + 13, sy + 20, 4, 2, tr);
    }

    if (crouch) r4k_frame(c, sx - 1, sy + 22, 24, 3, R4K_RGB(0xE2,0x3E,0x32));

    /* hits remaining, so the fight is readable: live pips gold with a dark
     * frame, spent hits as hollow slots */
    for (int i = 0; i < 3; i++) {
        int px = sx + 3 + i * 6;
        if (i < g_boss.hp) {
            r4k_rect(c, px, sy - 8, 5, 4, R4K_RGB(0xEC,0xC4,0x48));
            r4k_frame(c, px, sy - 8, 5, 4, R4K_RGB(0x10,0x14,0x1C));
        } else {
            r4k_frame(c, px, sy - 8, 5, 4, R4K_RGB(0x6C,0x77,0x8C));
        }
    }
}

static void draw_powerup(R4KCanvas *c)
{
    if (!g_pw.alive) return;
    int sx = (int)(g_pw.x - g_cam), sy = (int)g_pw.y;
    uint32_t dk = R4K_RGB(0x10,0x14,0x1C);
    r4k_rect(c, sx + 1, sy, 10, 7, R4K_RGB(0xE2,0x3E,0x32));   /* cap */
    r4k_rect(c, sx + 1, sy, 10, 1, dk);
    r4k_rect(c, sx + 1, sy, 1, 7, dk);
    r4k_rect(c, sx + 10, sy, 1, 7, dk);
    r4k_rect(c, sx + 3, sy + 2, 2, 2, R4K_RGB(0xF2,0xF6,0xFF));
    r4k_rect(c, sx + 7, sy + 2, 2, 2, R4K_RGB(0xF2,0xF6,0xFF));
    r4k_rect(c, sx + 3, sy + 7, 6, 5, R4K_RGB(0xF7,0xC9,0x96)); /* stem */
    r4k_rect(c, sx + 3, sy + 7, 1, 5, dk);
    r4k_rect(c, sx + 8, sy + 7, 1, 5, dk);
    r4k_rect(c, sx + 5, sy + 8, 2, 2, dk);                    /* eyes */
}

static void runner_draw(R4KCanvas *c)
{
    int world = g_level / 3;   /* 0 = day, 1 = cavern, 2 = ember castle */
    uint32_t top, bot, hill;
    if (world >= 2) {
        top = R4K_RGB(0x2E,0x14,0x30); bot = R4K_RGB(0xD0,0x68,0x38); hill = R4K_RGB(0x5A,0x2A,0x44);
        g_pal_dirt = R4K_RGB(0x3A,0x22,0x30); g_pal_grass = R4K_RGB(0xC0,0x7A,0x3A);
        g_pal_brick = R4K_RGB(0x3A,0x3A,0x44); g_pal_bricklit = R4K_RGB(0x9A,0xD0,0xE8);
        g_pal_pipe = R4K_RGB(0x7A,0x3A,0x5A); g_pal_pipelt = R4K_RGB(0xD8,0x8A,0xA8);
        g_pal_hill2 = R4K_RGB(0x3A,0x1A,0x30);
    } else if (world == 1) {
        top = R4K_RGB(0x0B,0x25,0x30); bot = R4K_RGB(0x1D,0x4A,0x53); hill = R4K_RGB(0x14,0x52,0x4E);
        g_pal_dirt = R4K_RGB(0x2E,0x3B,0x3A); g_pal_grass = R4K_RGB(0x3F,0xA3,0x7C);
        g_pal_brick = R4K_RGB(0x4A,0x4A,0x55); g_pal_bricklit = R4K_RGB(0x8A,0x8A,0x96);
        g_pal_pipe = R4K_RGB(0x2E,0x7A,0x8A); g_pal_pipelt = R4K_RGB(0x7A,0xCA,0xD8);
        g_pal_hill2 = R4K_RGB(0x0D,0x3A,0x3E);
    } else {
        top = R4K_RGB(0x4A,0x84,0xD8); bot = R4K_RGB(0xA8,0xD0,0xF0); hill = R4K_RGB(0x6E,0xA8,0x74);
        g_pal_dirt = R4K_RGB(0x52,0x33,0x1C); g_pal_grass = R4K_RGB(0x5A,0x8C,0x3E);
        g_pal_brick = R4K_RGB(0xA0,0x3E,0x23); g_pal_bricklit = R4K_RGB(0xF1,0x84,0x56);
        g_pal_pipe = R4K_RGB(0x3E,0x9E,0x5C); g_pal_pipelt = R4K_RGB(0x8A,0xDC,0xA0);
        g_pal_hill2 = R4K_RGB(0x4E,0x88,0x54);
    }
    r4k_gradient(c, top, bot);

    /* two parallax hill bands plus one motif per world, so scrolling is
     * visible and each band has a backdrop, not a void */
    for (int i = 0; i < 8; i++) {
        int hx = (int)(i * 96 - (g_cam * 0.35f));
        hx = ((hx % 768) + 768) % 768 - 96;
        int hh = 34 + (i % 3) * 12;
        for (int k = 0; k < hh; k++) {
            int w = (k + 1) * 3;   /* narrow at the top, wide at the base */
            r4k_hline(c, hx - w / 2 + 40, 240 - 32 - hh + k, w, hill);
        }
    }
    for (int i = 0; i < 6; i++) {
        int hx = (int)(i * 160 - (g_cam * 0.6f));
        hx = ((hx % 960) + 960) % 960 - 160;
        int hh = 20 + (i % 2) * 10;
        for (int k = 0; k < hh; k++) {
            int w = (k + 1) * 2;
            r4k_hline(c, hx - w / 2 + 60, 240 - 32 - hh + k, w, g_pal_hill2);
        }
    }
    if (world == 0) {
        /* clouds drifting slow */
        for (int i = 0; i < 5; i++) {
            int cx = (int)(i * 200 - (g_cam * 0.2f));
            cx = ((cx % 1000) + 1000) % 1000 - 100;
            int cy = 30 + (i % 3) * 22;
            uint32_t cl = R4K_RGB(0xF2,0xF6,0xFF);
            r4k_rect(c, cx, cy, 34, 8, cl);
            r4k_rect(c, cx + 7, cy - 5, 20, 6, cl);
        }
    } else if (world == 1) {
        /* stalactites hanging from the dark */
        for (int i = 0; i < 10; i++) {
            int cx = (int)(i * 110 - (g_cam * 0.5f));
            cx = ((cx % 1100) + 1100) % 1100 - 100;
            int len = 14 + (i % 4) * 7;
            uint32_t st = R4K_RGB(0x0D,0x3A,0x3E);
            for (int k = 0; k < len; k += 2)
                r4k_hline(c, cx + k / 2, 12 + k, len - k, st);
        }
    } else {
        /* ember glow on the horizon + dark towers */
        r4k_rect(c, 0, 196, R4K_CANVAS_W, 3, R4K_RGB(0xF2,0x8A,0x3A));
        r4k_rect(c, 0, 199, R4K_CANVAS_W, 3, R4K_RGB(0xA0,0x4A,0x2A));
        for (int i = 0; i < 5; i++) {
            int cx = (int)(i * 190 - (g_cam * 0.5f));
            cx = ((cx % 950) + 950) % 950 - 100;
            int th = 40 + (i % 3) * 18;
            uint32_t tw = R4K_RGB(0x1E,0x10,0x24);
            r4k_rect(c, cx, 202 - th, 26, th, tw);
            r4k_rect(c, cx + 4, 202 - th + 6, 4, 5, R4K_RGB(0xF2,0x8A,0x3A));
            r4k_rect(c, cx + 17, 202 - th + 14, 4, 5, R4K_RGB(0xF2,0x8A,0x3A));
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
            if (t == T_PIPE) { draw_pipe(c, tx, ty, sx, ty * TILE); continue; }
            draw_tile(c, t, sx, ty * TILE + (int)bump_offset(tx, ty));
            continue;
        }
    }

    for (int i = 0; i < g_nen; i++) {
        Enemy *e = &g_en[i];
        if (e->x < g_cam - 32.0f || e->x > g_cam + R4K_CANVAS_W + 32.0f) continue;
        draw_enemy(c, e);
    }

    draw_boss(c);

    /* boss shots: dark shell with a hot core, never the flat pip gold */
    for (int k = 0; k < 4; k++) {
        if (!g_bshot[k].alive) continue;
        int bsx = (int)(g_bshot[k].x - g_cam);
        if (bsx < -8 || bsx > R4K_CANVAS_W + 8) continue;
        int bsy = (int)g_bshot[k].y;
        r4k_rect(c, bsx - 3, bsy - 3, 6, 6, R4K_RGB(0x10,0x14,0x1C));
        r4k_rect(c, bsx - 2, bsy - 2, 4, 4, R4K_RGB(0xE2,0x3E,0x32));
        r4k_rect(c, bsx - 1, bsy - 1, 2, 2, R4K_RGB(0xFF,0xF4,0xA0));
    }

    draw_powerup(c);

    for (int i = 0; i < MAX_PART; i++) {
        Particle *q = &g_part[i];
        if (q->life <= 0.0f) continue;
        int ps = (q->life > 0.25f) ? 4 : 2;   /* shrink as they fade */
        r4k_rect(c, (int)(q->x - g_cam), (int)q->y, ps, ps, q->col);
    }

    /* the player flashes briefly after shrinking rather than dying */
    bool flash = (g_invuln > 0.0f) && ((((int)(g_invuln * 14.0f)) & 1) != 0);
    int sink = pipe_sink();
    if (!g_dead && !flash) {
        draw_player(c, (int)(g_pl.x - g_cam), (int)g_pl.y + sink);
    }

    /* redraw the pipe lip over the sprite so it reads as sliding into the
     * pipe instead of standing in front of it */
    if (g_pipe_dir != 0 && g_pipe_draw >= 0 && g_pipe_draw < g_npipe) {
        int pxx = g_pipe[g_pipe_draw].x, ptt = g_pipe[g_pipe_draw].top;
        for (int k = 0; k < 2; k++) {
            int sx2 = (int)((pxx + k) * TILE - g_cam);
            if (sx2 <= -TILE || sx2 >= R4K_CANVAS_W) continue;
            /* Two rows, not one: the sink is PL_H+4 = 20px, which is deeper than
             * a single 16px tile, so one row left the player's legs drawn over
             * the pipe's shaft below the rim. */
            for (int r = 0; r <= 1; r++) {
                if (ptt + r >= LH) break;
                if (g_tile[ptt + r][pxx + k] != T_PIPE) break;
                draw_pipe(c, pxx + k, ptt + r, sx2, (ptt + r) * TILE);
            }
        }
    }

    /* HUD plate: solid bar, icon glyphs, shadowed text, pulsing timer */
    r4k_rect(c, 0, 0, R4K_CANVAS_W, 13, R4K_RGB(0x0A,0x0C,0x13));
    r4k_hline(c, 0, 12, R4K_CANVAS_W, R4K_RGB(0xEC,0xC4,0x48));
    char buf[64];
    uint32_t ink = R4K_RGB(0x10,0x14,0x1C);
    snprintf(buf, sizeof buf, "L%d %s", g_level + 1, level_name());
    r4k_text(c, 5, 3, buf, ink, 1);
    r4k_text(c, 4, 2, buf, R4K_RGB(0xEC,0xC4,0x48), 1);
    /* coin glyph + count */
    r4k_rect(c, 112, 2, 7, 7, ink);
    r4k_rect(c, 113, 3, 5, 5, R4K_RGB(0xEC,0xC4,0x48));
    r4k_rect(c, 114, 3, 2, 2, R4K_RGB(0xFF,0xF4,0xA0));
    snprintf(buf, sizeof buf, "%d", g_coins);
    r4k_text(c, 122, 3, buf, ink, 1);
    r4k_text(c, 121, 2, buf, R4K_RGB(0xF2,0xF6,0xFF), 1);
    /* heart glyph + lives */
    r4k_rect(c, 152, 2, 7, 7, ink);
    r4k_rect(c, 153, 3, 2, 2, R4K_RGB(0xE2,0x3E,0x32));
    r4k_rect(c, 156, 3, 2, 2, R4K_RGB(0xE2,0x3E,0x32));
    r4k_rect(c, 153, 5, 5, 2, R4K_RGB(0xE2,0x3E,0x32));
    r4k_rect(c, 154, 7, 3, 1, R4K_RGB(0xE2,0x3E,0x32));
    snprintf(buf, sizeof buf, "%d", P_LIVES);
    r4k_text(c, 162, 3, buf, ink, 1);
    r4k_text(c, 161, 2, buf, R4K_RGB(0x5C,0xC9,0x6E), 1);
    /* score */
    snprintf(buf, sizeof buf, "SCORE %d", P_SCORE);
    r4k_text(c, 185, 3, buf, ink, 1);
    r4k_text(c, 184, 2, buf, R4K_RGB(0xF2,0xF6,0xFF), 1);
    if (g_pl.big) {
        r4k_text(c, 93, 3, "B", ink, 1);
        r4k_text(c, 92, 2, "B", R4K_RGB(0xEC,0xC4,0x48), 1);
    }
    /* clock glyph + timer; pulses when short */
    bool tense = (g_time_left < 60.0f);
    r4k_rect(c, 272, 2, 7, 7, ink);
    r4k_rect(c, 273, 3, 5, 5, R4K_RGB(0xF2,0xF6,0xFF));
    r4k_rect(c, 275, 4, 1, 3, ink);
    r4k_rect(c, 275, 6, 2, 1, ink);
    snprintf(buf, sizeof buf, "T%d", (int)g_time_left);
    uint32_t tcol = tense ? R4K_RGB(0xE2,0x3E,0x32) : R4K_RGB(0x4A,0x9E,0xE2);
    r4k_text(c, 282, 3, buf, ink, 1);
    r4k_text(c, 281, 2, buf, tcol, 1);
    if (tense && (fmodf(g_time_acc, 0.6f) < 0.3f))
        r4k_hline(c, 281, 10, (int)strlen(buf) * 6, tcol);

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

    if (g_cleared_t > 0.0f) {
        const char *msg = (g_level + 1 >= NLEVELS) ? "FINAL COURSE CLEAR" : "COURSE CLEAR";
        int w = r4k_text_w(msg, 1) + 26;
        int x = 160 - w / 2;
        r4k_rect(c, x, 100, w, 32, R4K_RGBA(0x0A,0x0C,0x13,0xE0));
        r4k_frame(c, x, 100, w, 32, R4K_RGB(0xEC,0xC4,0x48));
        r4k_text_center(c, 160, 107, msg, R4K_RGB(0xEC,0xC4,0x48), 1);
        snprintf(buf, sizeof buf, "%s COMPLETE", level_name());
        r4k_text_center(c, 160, 119, buf, R4K_RGB(0xF2,0xF6,0xFF), 1);
    } else if (g_won) {
        r4k_rect(c, 68, 96, 184, 42, R4K_RGBA(0x0A,0x0C,0x13,0xE0));
        r4k_frame(c, 68, 96, 184, 42, R4K_RGB(0x5C,0xC9,0x6E));
        r4k_text_center(c, 160, 104, "ALL COURSES CLEAR", R4K_RGB(0x5C,0xC9,0x6E), 1);
        snprintf(buf, sizeof buf, "FINAL SCORE %d", P_SCORE);
        r4k_text_center(c, 160, 116, buf, R4K_RGB(0xF2,0xF6,0xFF), 1);
        r4k_text_center(c, 160, 128, "PRESS A TO PLAY AGAIN", R4K_RGB(0x6C,0x77,0x8C), 1);
    } else if (P_LIVES <= 0 && g_dead) {
        r4k_text_center(c, 160, 112, g_two ? "BOTH PLAYERS OUT" : "GAME OVER",
                        R4K_RGB(0xE2,0x3E,0x32), 2);
    }
}

static void runner_shutdown(void) { }

static int count_tiles(int t)
{
    int n = 0;
    for (int y = 0; y < LH; y++)
        for (int x = 0; x < LW; x++)
            if (g_tile[y][x] == t) n++;
    return n;
}

/* Validation helpers, surfaced through --debug so verify.sh can assert them. */
static int count_blocks_over_pipes(void)
{
    int bad = 0;
    for (int i = 0; i < g_npipe; i++) {
        int above = g_pipe[i].top - 1;
        if (above < 0) continue;
        for (int dx = 0; dx < 2; dx++)
            if (is_solid_t(g_tile[above][g_pipe[i].x + dx])) bad++;
    }
    return bad;
}

static int count_enemies_stuck_on_pipes(void)
{
    int bad = 0;
    for (int e = 0; e < g_nen; e++) {
        if (!g_en[e].alive || g_en[e].kind == 3) continue;
        int bottom = (int)((g_en[e].y + 14.0f) / TILE);
        for (int i = 0; i < g_npipe; i++) {
            if (bottom != g_pipe[i].top) continue;
            int cx = (int)((g_en[e].x + 7.0f) / TILE);
            if (cx == g_pipe[i].x || cx == g_pipe[i].x + 1) { bad++; break; }
        }
    }
    return bad;
}

static void runner_debug(char *out, size_t n)
{
    snprintf(out, n, "x=%.1f y=%.1f cam=%.1f sc=%d coins=%d lives=%d won=%d dead=%d p=%d big=%d shroom=%d sw=%.1f,%.1f brick=%d q=%d used=%d pipes=%d pipe=%d/%d lvl=%d cleared=%.1f boss=%d/%d",
             g_pl.x, g_pl.y, g_cam, P_SCORE, g_coins, P_LIVES,
             (int)g_won, (int)g_dead, g_turn + 1, (int)g_pl.big, (int)g_pw.alive,
             g_pw.x, g_pw.y,
             count_tiles(T_BRICK), count_tiles(T_QUESTION) + count_tiles(T_QMUSH),
             count_tiles(T_USED), g_npipe, g_pipe_dir, pipe_stand_on(),
             g_level + 1, g_cleared_t, (int)g_boss.alive, g_boss.hp);
    {
        size_t l = strlen(out);
        snprintf(out + l, n > l ? n - l : 0, " blocked=%d opipe=%d epipe=%d",
                 g_blocked, count_blocks_over_pipes(), count_enemies_stuck_on_pipes());
    }
    if (g_boss.alive) {
        size_t l = strlen(out);
        snprintf(out + l, n > l ? n - l : 0, " bossx=%.1f bossy=%.1f vy=%.1f", g_boss.x, g_boss.y, g_pl.vy);
    }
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
