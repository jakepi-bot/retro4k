/* drop.c — DROP ZONE: falling-block game, two players at once.
 * Mechanics in the classic vein (10x20 well, 7 pieces, line clears, speed
 * ramp). All colours, art and sound are original to this project.
 */
#include "r4k.h"
#include <string.h>
#include <stdlib.h>
#include <stdio.h>
#include <time.h>

#ifndef R4K_HANDHELD
#define R4K_HANDHELD 0
#endif

#if R4K_HANDHELD
#define DROP_CELL 10
#else
#define DROP_CELL 8
#endif

#ifndef DROP_CELL
#define DROP_CELL 8
#endif
#define CELL DROP_CELL

#define BW     10
#define BH     20
#define BOARD_Y 40
typedef struct {
    int   board[BH][BW];
    int   type, next, rot, px, py;
    float fall, interval;
    float hx_timer;
    int   score, lines, level;
    bool  over;
} Player;

static Player g_p[2];
static bool   g_two;      /* set from the launch screen's player count */

static const int SHAPES[7][4][4] = {
    { {0,0,0,0}, {1,1,1,1}, {0,0,0,0}, {0,0,0,0} },  /* I */
    { {0,1,1,0}, {0,1,1,0}, {0,0,0,0}, {0,0,0,0} },  /* O */
    { {0,1,0,0}, {1,1,1,0}, {0,0,0,0}, {0,0,0,0} },  /* T */
    { {0,1,1,0}, {1,1,0,0}, {0,0,0,0}, {0,0,0,0} },  /* S */
    { {1,1,0,0}, {0,1,1,0}, {0,0,0,0}, {0,0,0,0} },  /* Z */
    { {1,0,0,0}, {1,1,1,0}, {0,0,0,0}, {0,0,0,0} },  /* J */
    { {0,0,1,0}, {1,1,1,0}, {0,0,0,0}, {0,0,0,0} },  /* L */
};

static const uint32_t PCOL[7] = {
    R4K_RGB(0x4A,0xC8,0xE8), R4K_RGB(0xEC,0xC4,0x48), R4K_RGB(0xC0,0x6C,0xE0),
    R4K_RGB(0x5C,0xC9,0x6E), R4K_RGB(0xE2,0x3E,0x32), R4K_RGB(0x4A,0x6C,0xE8),
    R4K_RGB(0xE8,0x8C,0x38),
};

static void shape_of(int type, int rot, int out[4][4])
{
    for (int r = 0; r < 4; r++)
        for (int c = 0; c < 4; c++) out[r][c] = SHAPES[type][r][c];
    for (int k = 0; k < (rot & 3); k++) {
        int t[4][4];
        for (int r = 0; r < 4; r++)
            for (int c = 0; c < 4; c++) t[r][c] = out[3 - c][r];
        memcpy(out, t, sizeof t);
    }
}

static bool collide(const Player *p, int type, int rot, int px, int py)
{
    int s[4][4];
    shape_of(type, rot, s);
    for (int r = 0; r < 4; r++) {
        for (int c = 0; c < 4; c++) {
            if (!s[r][c]) continue;
            int bx = px + c, by = py + r;
            if (bx < 0 || bx >= BW || by >= BH) return true;
            if (by >= 0 && p->board[by][bx]) return true;
        }
    }
    return false;
}

static void set_interval(Player *p)
{
    p->interval = 0.90f - 0.07f * (float)(p->level - 1);
    if (p->interval < 0.08f) p->interval = 0.08f;
}

static void spawn(Player *p)
{
    p->type = p->next;
    p->next = r4k_rand_below(7);
    p->rot = 0;
    p->px = 3;
    p->py = -1;
    p->fall = 0.0f;
    if (collide(p, p->type, p->rot, p->px, p->py)) p->over = true;
}

static void lock_piece(Player *p)
{
    int s[4][4];
    shape_of(p->type, p->rot, s);
    for (int r = 0; r < 4; r++)
        for (int c = 0; c < 4; c++)
            if (s[r][c]) {
                int bx = p->px + c, by = p->py + r;
                if (by >= 0 && by < BH && bx >= 0 && bx < BW) p->board[by][bx] = p->type + 1;
            }

    int cleared = 0;
    for (int y = BH - 1; y >= 0; y--) {
        bool full = true;
        for (int x = 0; x < BW; x++) if (!p->board[y][x]) { full = false; break; }
        if (full) {
            for (int yy = y; yy > 0; yy--) memcpy(p->board[yy], p->board[yy - 1], sizeof p->board[0]);
            memset(p->board[0], 0, sizeof p->board[0]);
            cleared++;
            y++;   /* the row above just moved down into y */
        }
    }

    if (cleared) {
        static const int SC[5] = { 0, 100, 300, 500, 800 };
        if (cleared > 4) cleared = 4;
        p->score += SC[cleared] * p->level;
        p->lines += cleared;
        p->level = 1 + p->lines / 10;
        set_interval(p);
        r4k_sfx(cleared >= 4 ? 1400 : 880, 70, 45);
    } else {
        r4k_sfx(160, 35, 25);
    }
    spawn(p);
}

static void try_move(Player *p, int dx)
{
    if (!collide(p, p->type, p->rot, p->px + dx, p->py)) p->px += dx;
}

/* --- demo AI: greedy placement, so the game can play itself --- */

static bool collide_arr(const int b[BH][BW], const int s[4][4], int px, int py)
{
    for (int r = 0; r < 4; r++) {
        for (int c = 0; c < 4; c++) {
            if (!s[r][c]) continue;
            int bx = px + c, by = py + r;
            if (bx < 0 || bx >= BW || by >= BH) return true;
            if (by >= 0 && b[by][bx]) return true;
        }
    }
    return false;
}

static void extent(const int s[4][4], int *lo, int *hi)
{
    *lo = 4; *hi = -1;
    for (int r = 0; r < 4; r++)
        for (int c = 0; c < 4; c++)
            if (s[r][c]) { if (c < *lo) *lo = c; if (c > *hi) *hi = c; }
}

static int simulate(const int board[BH][BW], int type, int rot, int col,
                    int *height_out, int *holes_out)
{
    int s[4][4];
    shape_of(type, rot, s);
    int py = -4;
    while (!collide_arr(board, s, col, py + 1)) py++;

    int b[BH][BW];
    memcpy(b, board, sizeof b);
    for (int r = 0; r < 4; r++)
        for (int c = 0; c < 4; c++)
            if (s[r][c]) {
                int by = py + r, bx = col + c;
                if (by >= 0 && by < BH && bx >= 0 && bx < BW) b[by][bx] = type + 1;
            }

    int lines = 0;
    for (int y = 0; y < BH; y++) {
        bool full = true;
        for (int x = 0; x < BW; x++) if (!b[y][x]) { full = false; break; }
        if (full) lines++;
    }

    int top = BH, holes = 0;
    for (int x = 0; x < BW; x++) {
        bool seen = false;
        for (int y = 0; y < BH; y++) {
            if (b[y][x]) { if (!seen) { seen = true; if (y < top) top = y; } }
            else if (seen) holes++;
        }
    }
    *height_out = BH - top;
    *holes_out = holes;
    return lines;
}

static void ai_play(Player *p, float dt)
{
    int best_score = -1000000, best_rot = p->rot, best_col = p->px;
    for (int rot = 0; rot < 4; rot++) {
        int s[4][4];
        shape_of(p->type, rot, s);
        int lo, hi;
        extent(s, &lo, &hi);
        for (int col = -lo; col + hi < BW; col++) {
            int h = 0, holes = 0;
            int lines = simulate(p->board, p->type, rot, col, &h, &holes);
            int sc = lines * 1200 - h * 10 - holes * 40;
            if (sc > best_score) { best_score = sc; best_rot = rot; best_col = col; }
        }
    }
    if (p->rot != best_rot) {
        int nr = (p->rot + 1) & 3;
        if (!collide(p, p->type, nr, p->px, p->py)) p->rot = nr;
    } else if (p->px < best_col) {
        try_move(p, 1);
    } else if (p->px > best_col) {
        try_move(p, -1);
    } else {
        p->fall += dt * 14.0f;
    }
}

static void update_player(Player *p, const R4KPad *pad, float dt, bool demo)
{
    if (p->over) return;

    p->fall += dt;
    if (p->fall >= p->interval) {
        p->fall = 0.0f;
        if (!collide(p, p->type, p->rot, p->px, p->py + 1)) p->py++;
        else lock_piece(p);
    }

    if (demo) { ai_play(p, dt); return; }

    if (pad->pressed[R4K_LEFT])  { try_move(p, -1); p->hx_timer = 0.0f; }
    if (pad->pressed[R4K_RIGHT]) { try_move(p,  1); p->hx_timer = 0.0f; }
    if (pad->held[R4K_LEFT] || pad->held[R4K_RIGHT]) {
        p->hx_timer += dt;
        if (p->hx_timer >= 0.09f) {
            p->hx_timer = 0.0f;
            try_move(p, pad->held[R4K_LEFT] ? -1 : 1);
        }
    }

    if (pad->pressed[R4K_A]) {
        int nr = (p->rot + 1) & 3;
        if (!collide(p, p->type, nr, p->px, p->py)) p->rot = nr;
    }
    if (pad->pressed[R4K_B]) {
        int nr = (p->rot + 3) & 3;
        if (!collide(p, p->type, nr, p->px, p->py)) p->rot = nr;
    }
    if (pad->held[R4K_DOWN]) p->fall += dt * 9.0f;
}

static void cell(R4KCanvas *c, int x, int y, uint32_t col)
{
    r4k_rect(c, x, y, CELL - 1, CELL - 1, col);
    /* bevel: lighter top/left, darker bottom/right */
    int r = (int)((col >> 16) & 0xFF), g = (int)((col >> 8) & 0xFF), b = (int)(col & 0xFF);
    uint32_t hi = R4K_RGB(r + (255 - r) / 3, g + (255 - g) / 3, b + (255 - b) / 3);
    uint32_t lo = R4K_RGB(r / 2, g / 2, b / 2);
    r4k_hline(c, x, y, CELL - 1, hi);
    r4k_vline(c, x, y, CELL - 1, hi);
    r4k_hline(c, x, y + CELL - 2, CELL - 1, lo);
    r4k_vline(c, x + CELL - 2, y, CELL - 1, lo);
}

static void draw_board(R4KCanvas *c, const Player *p, int ox, const char *label)
{
    r4k_rect(c, ox, BOARD_Y, BW * CELL, BH * CELL, R4K_RGB(0x0B,0x0E,0x16));
    for (int x = 1; x < BW; x++) r4k_vline(c, ox + x * CELL - 1, BOARD_Y, BH * CELL, R4K_RGB(0x14,0x19,0x24));
    for (int y = 1; y < BH; y++) r4k_hline(c, ox, BOARD_Y + y * CELL - 1, BW * CELL, R4K_RGB(0x14,0x19,0x24));
    r4k_frame(c, ox - 1, BOARD_Y - 1, BW * CELL + 2, BH * CELL + 2, R4K_RGB(0x3A,0x46,0x5E));

    for (int y = 0; y < BH; y++)
        for (int x = 0; x < BW; x++)
            if (p->board[y][x]) cell(c, ox + x * CELL, BOARD_Y + y * CELL, PCOL[p->board[y][x] - 1]);

    int s[4][4];
    shape_of(p->type, p->rot, s);
    for (int r = 0; r < 4; r++)
        for (int cc = 0; cc < 4; cc++)
            if (s[r][cc] && p->py + r >= 0)
                cell(c, ox + (p->px + cc) * CELL, BOARD_Y + (p->py + r) * CELL, PCOL[p->type]);

    r4k_text_center(c, ox + BW * CELL / 2, BOARD_Y - 12, label, R4K_RGB(0xF2,0xF6,0xFF), 1);
}

static void draw_next(R4KCanvas *c, int type, int x, int y, const char *label)
{
    int s[4][4];
    shape_of(type, 0, s);
    r4k_text(c, x, y - 10, label, R4K_RGB(0x6C,0x77,0x8C), 1);
    for (int r = 0; r < 4; r++)
        for (int cc = 0; cc < 4; cc++)
            if (s[r][cc]) cell(c, x + cc * CELL, y + r * CELL, PCOL[type]);
}

/* ------------------------------------------------------------- lifecycle */

static void drop_init(void)
{
    r4k_srand(r4k_seed() ^ 0x5f3a);
    g_two = (r4k_players() == 2);
    r4k_music_play(&TUNE_DROP);
    for (int i = 0; i < 2; i++) {
        Player *p = &g_p[i];
        memset(p, 0, sizeof *p);
        p->level = 1;
        p->next = r4k_rand_below(7);
        set_interval(p);
        spawn(p);
    }
}

static void drop_update(const R4KPad *pads, int npads, float dt)
{
    (void)npads;
    bool demo = r4k_demo();
    bool any_over = g_p[0].over || (g_two && g_p[1].over);

    if (any_over && !demo) {
        if (pads[0].pressed[R4K_A]) drop_init();
        return;
    }

    /* the music lifts once either well is getting busy */
    r4k_music_intensity(g_p[0].level >= 3 || (g_two && g_p[1].level >= 3));

    /* Player 2 reads pads[1] unconditionally. It used to fall back to pads[0]
     * when no second controller was attached, so one keyboard drove both
     * wells. Which players are playing is r4k_players(), not npads. */
    update_player(&g_p[0], &pads[0], dt, demo);
    if (g_two) update_player(&g_p[1], &pads[1], dt, demo);
}

static void drop_draw(R4KCanvas *c)
{
    r4k_gradient(c, R4K_RGB(0x14,0x19,0x26), R4K_RGB(0x07,0x09,0x10));
    char buf[64];

    if (!g_two) {
        const int ox = (R4K_CANVAS_W - BW * CELL) / 2;
        r4k_text_center(c, 160, 14, "DROP ZONE", R4K_RGB(0xEC,0xC4,0x48), 2);
        draw_board(c, &g_p[0], ox, "PLAYER 1");

        r4k_text(c, 14, 62, "SCORE", R4K_RGB(0x6C,0x77,0x8C), 1);
        snprintf(buf, sizeof buf, "%d", g_p[0].score);
        r4k_text(c, 14, 74, buf, R4K_RGB(0xF2,0xF6,0xFF), 1);

        r4k_text(c, 14, 94, "LINES", R4K_RGB(0x6C,0x77,0x8C), 1);
        snprintf(buf, sizeof buf, "%d", g_p[0].lines);
        r4k_text(c, 14, 106, buf, R4K_RGB(0xF2,0xF6,0xFF), 1);

        r4k_text(c, 14, 126, "LEVEL", R4K_RGB(0x6C,0x77,0x8C), 1);
        snprintf(buf, sizeof buf, "%d", g_p[0].level);
        r4k_text(c, 14, 138, buf, R4K_RGB(0xF2,0xF6,0xFF), 1);

        draw_next(c, g_p[0].next, 238, 62, "NEXT");
#ifndef R4K_HANDHELD
        r4k_text(c, 212, 130, "ARROWS", R4K_RGB(0x4A,0x9E,0xE2), 1);
        r4k_text(c, 212, 142, "X Z ROTATE", R4K_RGB(0x6C,0x77,0x8C), 1);
        r4k_text(c, 212, 154, "DOWN DROP", R4K_RGB(0x6C,0x77,0x8C), 1);
        r4k_text(c, 212, 174, "START", R4K_RGB(0xEC,0xC4,0x48), 1);
        r4k_text(c, 212, 186, "OPTIONS", R4K_RGB(0x6C,0x77,0x8C), 1);
#endif
    } else {
        draw_board(c, &g_p[0], 16, "PLAYER 1");
        draw_board(c, &g_p[1], 224, "PLAYER 2");

        r4k_text_center(c, 160, 18, "DROP ZONE", R4K_RGB(0xEC,0xC4,0x48), 2);

        draw_next(c, g_p[0].next, 118, 60, "NEXT");
        draw_next(c, g_p[1].next, 186, 60, "NEXT");

        snprintf(buf, sizeof buf, "%d", g_p[0].score);
        r4k_text_center(c, 56, BOARD_Y + BH * CELL + 6, buf, R4K_RGB(0xF2,0xF6,0xFF), 1);
        snprintf(buf, sizeof buf, "%d", g_p[1].score);
        r4k_text_center(c, 264, BOARD_Y + BH * CELL + 6, buf, R4K_RGB(0xF2,0xF6,0xFF), 1);

        snprintf(buf, sizeof buf, "LV %d", g_p[0].level);
        r4k_text_center(c, 56, BOARD_Y + BH * CELL + 18, buf, R4K_RGB(0x6C,0x77,0x8C), 1);
        snprintf(buf, sizeof buf, "LV %d", g_p[1].level);
        r4k_text_center(c, 264, BOARD_Y + BH * CELL + 18, buf, R4K_RGB(0x6C,0x77,0x8C), 1);

        r4k_text_center(c, 160, 150, "P1 ARROWS + X Z", R4K_RGB(0x4A,0x9E,0xE2), 1);
        r4k_text_center(c, 160, 162, "P2 IJKL + N M", R4K_RGB(0x5C,0xC9,0x6E), 1);
        r4k_text_center(c, 160, 180, "START FOR OPTIONS", R4K_RGB(0x6C,0x77,0x8C), 1);
    }

    bool any_over = g_p[0].over || (g_two && g_p[1].over);
    if (any_over) {
        const char *msg;
        if (!g_two)                          msg = "GAME OVER";
        else if (g_p[0].over && g_p[1].over) msg = "DRAW - BOTH OUT";
        else                                 msg = g_p[0].over ? "PLAYER 2 WINS" : "PLAYER 1 WINS";
        int w = r4k_text_w(msg, 1) + 22;
        int x = (R4K_CANVAS_W - w) / 2;
        r4k_rect(c, x, 106, w, 24, R4K_RGB(0x10,0x14,0x1C));
        r4k_frame(c, x, 106, w, 24, R4K_RGB(0xE2,0x3E,0x32));
        r4k_text_center(c, 160, 112, msg, R4K_RGB(0xEC,0xC4,0x48), 1);
        r4k_text_center(c, 160, 122, "PRESS A TO PLAY AGAIN", R4K_RGB(0x6C,0x77,0x8C), 1);
    }
}

static void drop_shutdown(void) { }

static void drop_debug(char *out, size_t n)
{
    snprintf(out, n, "P1 sc=%d ln=%d lv=%d over=%d | P2 sc=%d ln=%d lv=%d over=%d",
             g_p[0].score, g_p[0].lines, g_p[0].level, g_p[0].over,
             g_p[1].score, g_p[1].lines, g_p[1].level, g_p[1].over);
}

const R4KGame GAME_DROP = {
    .id       = "drop",
    .title    = "DROP ZONE",
    .subtitle = "FALLING BLOCKS",
    .hint     = "CLEAR LINES BEFORE THE WELL FILLS UP",
    .max_players = 2,
    .init     = drop_init,
    .update   = drop_update,
    .draw     = drop_draw,
    .shutdown = drop_shutdown,
    .debug    = drop_debug,
};
