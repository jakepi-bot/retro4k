/* capsule.c — CAPSULE CLASH: two-tone capsules drop into a bottle, and four
 * or more of a colour in a line clears away. Original art and audio.
 *
 * One or two players (two bottles, played simultaneously). Matches animate
 * out rather than vanishing, viruses idle, the bottle shakes on a lock, and
 * chains are announced.
 */
#include "r4k.h"
#include <string.h>
#include <stdlib.h>
#include <stdio.h>
#include <math.h>

#ifndef R4K_HANDHELD
#define R4K_HANDHELD 0
#endif

#if R4K_HANDHELD
#define CAP_CELL 10
#else
#define CAP_CELL 8
#endif

#ifndef CAP_CELL
#define CAP_CELL 8
#endif
#define CELL CAP_CELL
#define MW    8
#define MH    16
#define BY    56     /* bottle top, canvas y   */

#define EMPTY 0
/* bottle cell: 1..3 = settled pill colour, 4..6 = virus of colour (v-3) */

typedef enum { ST_PLAY, ST_CLEAR, ST_OVER, ST_WON } State;

typedef struct {
    int   bottle[MH][MW];
    int   clearing[MH][MW];   /* colour while a cell animates out */
    int   p1col, p2col;
    int   next_p1col, next_p2col;
    int   orient;
    int   px, py;
    float fall, interval;
    int   score, level, viruses;
    State state;
    float clear_t;
    int   chain;
    float chain_msg;
    int   chain_last;
    float shake;
    float squash;
    float t;
    int   cleared_total;
} Game;

static Game g[2];
static bool g_two;

static const uint32_t COLOURS[3] = {
    R4K_RGB(0xE2,0x3E,0x32), R4K_RGB(0xEC,0xC4,0x48), R4K_RGB(0x4A,0x9E,0xE2),
};

static int bottle_x(int i) { return g_two ? (i == 0 ? 52 : 204) : 128; }

static void capsule_cells(int orient, int px, int py, int *x1, int *y1, int *x2, int *y2)
{
    switch (orient & 3) {
    case 0:  *x1 = px;     *y1 = py;     *x2 = px;     *y2 = py + 1; break;
    case 1:  *x1 = px;     *y1 = py;     *x2 = px + 1; *y2 = py;     break;
    case 2:  *x1 = px;     *y1 = py + 1; *x2 = px;     *y2 = py;     break;
    default: *x1 = px + 1; *y1 = py;     *x2 = px;     *y2 = py;     break;
    }
}

static bool free_cell(const Game *G, int x, int y)
{
    if (x < 0 || x >= MW || y >= MH) return false;
    if (y < 0) return true;
    return G->bottle[y][x] == EMPTY;
}

static bool capsule_fits(const Game *G, int orient, int px, int py)
{
    int x1, y1, x2, y2;
    capsule_cells(orient, px, py, &x1, &y1, &x2, &y2);
    return free_cell(G, x1, y1) && free_cell(G, x2, y2);
}

static void new_capsule(Game *G)
{
    /* A freshly spawned capsule also pre-rolls the one after it, so the
     * player can see what is coming — Dr-Mario style. next_* are seeded in
     * start_level() (and in reset cases) before we get here. */
    if (G->next_p1col < 0) {   /* very first capsule */
        G->next_p1col = r4k_rand_below(3);
        G->next_p2col = r4k_rand_below(3);
    }
    G->p1col = G->next_p1col;
    G->p2col = G->next_p2col;
    G->orient = 0;
    G->px = MW / 2 - 1;
    G->py = 0;
    G->fall = 0.0f;
    /* pre-roll the next capsule */
    G->next_p1col = r4k_rand_below(3);
    G->next_p2col = r4k_rand_below(3);

    if (!capsule_fits(G, G->orient, G->px, G->py)) G->state = ST_OVER;
}

static void count_viruses(Game *G)
{
    G->viruses = 0;
    for (int y = 0; y < MH; y++)
        for (int x = 0; x < MW; x++)
            if (G->bottle[y][x] >= 4) G->viruses++;
}

/* Topmost occupied row, or MH when the bottle is empty. Used to decide when
 * the music should get busier. */
static int stack_top(const Game *G)
{
    for (int y = 0; y < MH; y++)
        for (int x = 0; x < MW; x++)
            if (G->bottle[y][x]) return y;
    return MH;
}

static void place_viruses(Game *G, int n)
{
    int placed = 0, guard = 0;
    while (placed < n && guard < 4000) {
        guard++;
        int x = r4k_rand_below(MW);
        int y = 4 + r4k_rand_below(MH - 4);
        if (G->bottle[y][x] != EMPTY) continue;
        G->bottle[y][x] = 4 + r4k_rand_below(3);
        placed++;
    }
}

static void start_level(Game *G, int level)
{
    memset(G->bottle, 0, sizeof G->bottle);
    memset(G->clearing, 0, sizeof G->clearing);
    G->level = level;
    int n = 4 + level * 4;
    if (n > MW * (MH - 4)) n = MW * (MH - 4);
    place_viruses(G, n);
    count_viruses(G);
    G->state = ST_PLAY;
    G->chain_msg = 0.0f;
    G->chain_last = 0;
    G->chain = 0;
    G->clear_t = 0.0f;
    G->shake = 0.0f;
    G->squash = 0.0f;
    G->cleared_total = 0;
    G->interval = 0.70f - 0.05f * (float)(level - 1);
    if (G->interval < 0.12f) G->interval = 0.12f;
    G->next_p1col = -1;   /* force new_capsule() to seed the very first pair */
    G->next_p2col = -1;
    new_capsule(G);
}

/* Pills and viruses share a colour space: a virus of colour N continues a run
 * of N pills, which is the whole point of the game. */
static int cell_color(int v)
{
    if (v >= 1 && v <= 3) return v;
    if (v >= 4 && v <= 6) return v - 3;
    return 0;
}

static int find_matches(const Game *G, bool mark[MH][MW])
{
    int found = 0;
    memset(mark, 0, sizeof(bool) * MH * MW);

    for (int y = 0; y < MH; y++) {
        int x = 0;
        while (x < MW) {
            int c = cell_color(G->bottle[y][x]);
            if (c == 0) { x++; continue; }
            int run = 1;
            while (x + run < MW && cell_color(G->bottle[y][x + run]) == c) run++;
            if (run >= 4) {
                for (int i = 0; i < run; i++) mark[y][x + i] = true;
                found += run;
            }
            x += run;
        }
    }
    for (int x = 0; x < MW; x++) {
        int y = 0;
        while (y < MH) {
            int c = cell_color(G->bottle[y][x]);
            if (c == 0) { y++; continue; }
            int run = 1;
            while (y + run < MH && cell_color(G->bottle[y + run][x]) == c) run++;
            if (run >= 4) {
                for (int i = 0; i < run; i++) mark[y + i][x] = true;
                found += run;
            }
            y += run;
        }
    }
    return found;
}

/* Drop floating pill cells. Viruses never fall: they stay where they were
 * placed and pills stack on top of them. */
static bool apply_gravity(Game *G)
{
    bool moved = false;
    for (int x = 0; x < MW; x++) {
        int write = MH - 1;
        for (int y = MH - 1; y >= 0; y--) {
            int v = G->bottle[y][x];
            if (v == EMPTY) continue;
            if (v >= 4) { write = y - 1; continue; }
            if (write != y) {
                G->bottle[write][x] = v;
                G->bottle[y][x] = EMPTY;
                moved = true;
            }
            write--;
        }
    }
    return moved;
}

/* Move the current matches into `clearing` so they can be drawn animating
 * out, rather than disappearing instantly. */
static bool begin_clear(Game *G)
{
    bool mark[MH][MW];
    int found = find_matches(G, mark);
    if (!found) return false;

    int viruses_here = 0;
    for (int y = 0; y < MH; y++) {
        for (int x = 0; x < MW; x++) {
            if (!mark[y][x]) continue;
            if (G->bottle[y][x] >= 4) viruses_here++;
            G->clearing[y][x] = cell_color(G->bottle[y][x]);
            G->bottle[y][x] = EMPTY;
        }
    }

    G->chain++;
    int base = 100 * (G->chain == 1 ? 1 : (1 << (G->chain - 1)));
    G->score += found * base;
    G->cleared_total += viruses_here;
    G->viruses -= viruses_here;
    if (G->viruses < 0) G->viruses = 0;
    G->clear_t = 0.34f;
    G->shake = 0.14f;
    G->state = ST_CLEAR;
    if (viruses_here > 0) {
        G->chain_msg = 1.1f;
        G->chain_last = G->cleared_total;
    }
    r4k_sfx(G->chain > 1 ? 1180 : 760, 90, 45);
    return true;
}

static void lock_capsule(Game *G)
{
    int x1, y1, x2, y2;
    capsule_cells(G->orient, G->px, G->py, &x1, &y1, &x2, &y2);
    if (y1 >= 0 && y1 < MH && x1 >= 0 && x1 < MW) G->bottle[y1][x1] = G->p1col + 1;
    if (y2 >= 0 && y2 < MH && x2 >= 0 && x2 < MW) G->bottle[y2][x2] = G->p2col + 1;

    G->squash = 0.12f;
    G->chain = 0;
    if (!begin_clear(G)) {
        r4k_sfx(180, 40, 28);
        new_capsule(G);
    }
}

static void capsule_init(void)
{
    r4k_srand(r4k_seed() ^ 0x1c7b);
    g_two = (r4k_players() == 2);
    r4k_music_play(&TUNE_CAPSULE);
    for (int i = 0; i < 2; i++) {
        memset(&g[i], 0, sizeof g[i]);
        start_level(&g[i], 1);
    }
}

/* ------------------------------------------------------------------ demo AI */

static int adj_score(const Game *G, int x, int y, int col)
{
    static const int dx[3] = { 0, -1, 1 };
    static const int dy[3] = { 1,  0, 0 };
    int sc = 0;
    for (int k = 0; k < 3; k++) {
        int nx = x + dx[k], ny = y + dy[k];
        if (nx < 0 || nx >= MW || ny < 0 || ny >= MH) continue;
        int v = G->bottle[ny][nx];
        if (v == col + 1)      sc += 12;
        else if (v == 4 + col) sc += 30;
    }
    return sc;
}

static void ai_play(Game *G, float dt)
{
    int best_col = G->px, best_orient = G->orient, best_sc = -100000;
    for (int o = 0; o < 4; o++) {
        for (int col = 0; col < MW; col++) {
            if (!capsule_fits(G, o, col, G->py)) continue;
            int y = G->py;
            while (capsule_fits(G, o, col, y + 1)) y++;
            int x1, y1, x2, y2;
            capsule_cells(o, col, y, &x1, &y1, &x2, &y2);
            int sc = adj_score(G, x1, y1, G->p1col) + adj_score(G, x2, y2, G->p2col);
            sc = sc * 100 + y;      /* tie-break toward the emptier column */
            if (sc > best_sc) { best_sc = sc; best_col = col; best_orient = o; }
        }
    }
    if (G->px != best_col) {
        int nx = G->px + ((G->px < best_col) ? 1 : -1);
        if (capsule_fits(G, G->orient, nx, G->py)) G->px = nx;
        else G->fall += dt * 10.0f;
    } else if (G->orient != best_orient) {
        int no = (G->orient + 1) & 3;
        if (capsule_fits(G, no, G->px, G->py)) G->orient = no;
    } else {
        G->fall += dt * 10.0f;
    }
}

/* ------------------------------------------------------------------ update */

static void update_one(Game *G, const R4KPad *p, float dt, bool demo)
{
    G->t += dt;
    if (G->chain_msg > 0.0f) G->chain_msg -= dt;
    if (G->shake > 0.0f)  G->shake  -= dt;
    if (G->squash > 0.0f) G->squash -= dt;

    if (G->state == ST_OVER || G->state == ST_WON) {
        if (!demo && p->pressed[R4K_A]) {
            if (G->state == ST_WON) start_level(G, G->level + 1);
            else { G->score = 0; start_level(G, 1); }
            r4k_sfx(880, 90, 45);
        }
        return;
    }

    /* mid-clear: let the animation finish, then settle and hunt for chains */
    if (G->state == ST_CLEAR) {
        G->clear_t -= dt;
        if (G->clear_t <= 0.0f) {
            memset(G->clearing, 0, sizeof G->clearing);
            while (apply_gravity(G)) { }
            if (!begin_clear(G)) {
                G->chain = 0;
                if (G->viruses == 0) {
                    G->state = ST_WON;
                    r4k_sfx(1320, 200, 50);
                } else {
                    G->state = ST_PLAY;
                    new_capsule(G);
                }
            }
        }
        return;
    }

    G->fall += dt;
    if (G->fall >= G->interval) {
        G->fall = 0.0f;
        if (capsule_fits(G, G->orient, G->px, G->py + 1)) G->py++;
        else { lock_capsule(G); return; }
    }

    if (demo) { ai_play(G, dt); return; }

    if (p->pressed[R4K_LEFT]  && capsule_fits(G, G->orient, G->px - 1, G->py)) G->px--;
    if (p->pressed[R4K_RIGHT] && capsule_fits(G, G->orient, G->px + 1, G->py)) G->px++;
    if (p->pressed[R4K_A]) {
        int no = (G->orient + 1) & 3;
        if (capsule_fits(G, no, G->px, G->py)) G->orient = no;
    }
    if (p->pressed[R4K_B]) {
        int no = (G->orient + 3) & 3;
        if (capsule_fits(G, no, G->px, G->py)) G->orient = no;
    }
    if (p->held[R4K_DOWN]) G->fall += dt * 8.0f;
}

static void capsule_update(const R4KPad *pads, int npads, float dt)
{
    (void)npads;
    bool demo = r4k_demo();

    /* the music picks up as the bottles fill or the level climbs */
    int top = stack_top(&g[0]);
    if (g_two) {
        int t2 = stack_top(&g[1]);
        if (t2 < top) top = t2;
    }
    r4k_music_intensity(top < 7 || g[0].level >= 3);

    update_one(&g[0], &pads[0], dt, demo);
    if (g_two) update_one(&g[1], &pads[1], dt, demo);
}

/* ------------------------------------------------------------------- draw */

static void draw_cell_at(R4KCanvas *c, int x, int y, uint32_t col, bool virus,
                         float scale, int alpha)
{
    int w = (int)(CELL * scale);
    if (w < 2) w = 2;
    int ox = x + (CELL - w) / 2;
    int oy = y + (CELL - w) / 2;

    uint32_t base = col;
    if (alpha < 255) {
        int r  = (int)((base >> 16) & 0xFF), gg = (int)((base >> 8) & 0xFF), b = (int)(base & 0xFF);
        r  = (r  * alpha + 0x0B * (255 - alpha)) / 255;
        gg = (gg * alpha + 0x0E * (255 - alpha)) / 255;
        b  = (b  * alpha + 0x16 * (255 - alpha)) / 255;
        base = R4K_RGB(r, gg, b);
    }
    r4k_rect(c, ox, oy, w - 1, w - 1, base);
    if (w >= 6) {
        int r = (int)((base >> 16) & 0xFF), gg = (int)((base >> 8) & 0xFF), b = (int)(base & 0xFF);
        uint32_t hi = R4K_RGB(r + (255 - r) / 3, gg + (255 - gg) / 3, b + (255 - b) / 3);
        r4k_hline(c, ox, oy, w - 1, hi);
        r4k_vline(c, ox, oy, w - 1, hi);
    }
    if (virus && w >= 6) {
        r4k_px(c, ox + 2, oy + 3, R4K_RGB(0x10,0x14,0x1C));
        r4k_px(c, ox + w - 4, oy + 3, R4K_RGB(0x10,0x14,0x1C));
        r4k_hline(c, ox + 2, oy + 5, w - 5, R4K_RGB(0x10,0x14,0x1C));
    }
}

static void draw_bottle(R4KCanvas *c, Game *G, int idx)
{
    int shake = 0;
    if (G->shake > 0.0f) shake = (int)(sinf(G->shake * 90.0f) * 1.5f);
    const int bx = bottle_x(idx) + shake;
    const int bw = MW * CELL;
    const int bh = MH * CELL;

    r4k_rect(c, bx - 2, BY - 2, bw + 4, bh + 4, R4K_RGB(0x0B,0x0E,0x16));
    r4k_frame(c, bx - 3, BY - 3, bw + 6, bh + 6, R4K_RGB(0x8A,0x94,0xA8));
    r4k_frame(c, bx - 4, BY - 4, bw + 8, bh + 8, R4K_RGB(0x4A,0x54,0x68));

    for (int y = 0; y < MH; y++) {
        for (int x = 0; x < MW; x++) {
            int sx = bx + x * CELL, sy = BY + y * CELL;

            if (G->clearing[y][x]) {
                float p = 1.0f - (G->clear_t / 0.34f);
                if (p < 0.0f) p = 0.0f;
                if (p > 1.0f) p = 1.0f;
                int flash = (((int)(G->clear_t * 30.0f)) & 1) ? 255 : 150;
                draw_cell_at(c, sx, sy, COLOURS[G->clearing[y][x] - 1], false,
                             1.0f - p * 0.7f, flash);
                continue;
            }

            int v = G->bottle[y][x];
            if (!v) continue;

            float scale = 1.0f;
            if (G->squash > 0.0f) scale = 1.0f - (G->squash / 0.12f) * 0.25f;

            if (v >= 4) {
                int oy = (sinf(G->t * 3.0f + (x + y) * 0.6f) > 0.5f) ? -1 : 0;
                draw_cell_at(c, sx, sy + oy, COLOURS[v - 4], true, scale, 255);
            } else {
                draw_cell_at(c, sx, sy, COLOURS[v - 1], false, scale, 255);
            }
        }
    }

    if (G->state == ST_PLAY) {
        int x1, y1, x2, y2;
        capsule_cells(G->orient, G->px, G->py, &x1, &y1, &x2, &y2);
        if (y1 >= 0) draw_cell_at(c, bx + x1 * CELL, BY + y1 * CELL, COLOURS[G->p1col], false, 1.0f, 255);
        if (y2 >= 0) draw_cell_at(c, bx + x2 * CELL, BY + y2 * CELL, COLOURS[G->p2col], false, 1.0f, 255);
    }
}

static void draw_hud(R4KCanvas *c, Game *G, int idx)
{
    char buf[48];
    /* Player 2's bottle runs to x=268, so the HUD has to clear it — at 262 it
     * was drawn straight over the bottle. */
    int lx = g_two ? (idx == 0 ? 6 : 272) : 12;

    r4k_text(c, lx, 62, "SCORE", R4K_RGB(0x6C,0x77,0x8C), 1);
    snprintf(buf, sizeof buf, "%d", G->score);
    r4k_text(c, lx, 74, buf, R4K_RGB(0xF2,0xF6,0xFF), 1);

    r4k_text(c, lx, 94, "LEVEL", R4K_RGB(0x6C,0x77,0x8C), 1);
    snprintf(buf, sizeof buf, "%d", G->level);
    r4k_text(c, lx, 106, buf, R4K_RGB(0xF2,0xF6,0xFF), 1);

    r4k_text(c, lx, 126, "VIRUS", R4K_RGB(0x6C,0x77,0x8C), 1);
    snprintf(buf, sizeof buf, "%d", G->viruses);
    r4k_text(c, lx, 138, buf, R4K_RGB(0xE2,0x3E,0x32), 1);

    r4k_text(c, lx, 158, "NEXT", R4K_RGB(0x6C,0x77,0x8C), 1);
    draw_cell_at(c, lx + 4, 166, COLOURS[G->next_p1col], false, 1.0f, 255);
    draw_cell_at(c, lx + 4 + CELL, 166, COLOURS[G->next_p2col], false, 1.0f, 255);

    if (G->chain_msg > 0.0f) {
        snprintf(buf, sizeof buf, "CHAIN %d", G->chain_last);
        int a = ((int)(G->chain_msg * 6.0f)) & 1;
        r4k_text_center(c, bottle_x(idx) + MW * CELL / 2, BY - 14, buf,
                        a ? R4K_RGB(0xEC,0xC4,0x48) : R4K_RGB(0xF2,0xF6,0xFF), 1);
    }
}

static void capsule_draw(R4KCanvas *c)
{
    r4k_gradient(c, R4K_RGB(0x10,0x18,0x2A), R4K_RGB(0x06,0x08,0x10));
    r4k_text_center(c, 160, 16, "CAPSULE CLASH", R4K_RGB(0x4A,0x9E,0xE2), 2);

    draw_bottle(c, &g[0], 0);
    draw_hud(c, &g[0], 0);

    if (g_two) {
        draw_bottle(c, &g[1], 1);
        draw_hud(c, &g[1], 1);
        r4k_text_center(c, 160, 96, "P1", R4K_RGB(0x4A,0x9E,0xE2), 1);
        r4k_text_center(c, 160, 108, "VS", R4K_RGB(0x6C,0x77,0x8C), 1);
        r4k_text_center(c, 160, 120, "P2", R4K_RGB(0x5C,0xC9,0x6E), 1);
    }
#ifndef R4K_HANDHELD
    if (!g_two) {
        r4k_text(c, 236, 62, "ARROWS", R4K_RGB(0x4A,0x9E,0xE2), 1);
        r4k_text(c, 236, 74, "X Z ROTATE", R4K_RGB(0x6C,0x77,0x8C), 1);
        r4k_text(c, 236, 86, "DOWN DROP", R4K_RGB(0x6C,0x77,0x8C), 1);
        r4k_text(c, 236, 106, "START", R4K_RGB(0xEC,0xC4,0x48), 1);
        r4k_text(c, 236, 118, "OPTIONS", R4K_RGB(0x6C,0x77,0x8C), 1);
    }
#endif

    for (int i = 0; i < (g_two ? 2 : 1); i++) {
        Game *G = &g[i];
        if (G->state != ST_OVER && G->state != ST_WON) continue;
        const char *msg = (G->state == ST_WON) ? "LEVEL CLEAR" : "BOTTLE FULL";
        uint32_t col = (G->state == ST_WON) ? R4K_RGB(0x5C,0xC9,0x6E) : R4K_RGB(0xE2,0x3E,0x32);
        int w = r4k_text_w(msg, 1) + 22;
        int x = bottle_x(i) + MW * CELL / 2 - w / 2;
        int y = BY + MH * CELL + 8;
        r4k_rect(c, x, y, w, 26, R4K_RGB(0x10,0x14,0x1C));
        r4k_frame(c, x, y, w, 26, col);
        r4k_text_center(c, x + w / 2, y + 4, msg, col, 1);
        r4k_text_center(c, x + w / 2, y + 15, "A TO RESTART", R4K_RGB(0x6C,0x77,0x8C), 1);
    }
}

static void capsule_shutdown(void) { }

static void capsule_debug(char *out, size_t n)
{
    if (!g_two) {
        snprintf(out, n, "sc=%d lv=%d viruses=%d cleared=%d state=%d",
                 g[0].score, g[0].level, g[0].viruses, g[0].cleared_total, (int)g[0].state);
    } else {
        snprintf(out, n, "P1 sc=%d viruses=%d | P2 sc=%d viruses=%d",
                 g[0].score, g[0].viruses, g[1].score, g[1].viruses);
    }
}

const R4KGame GAME_CAPSULE = {
    .id       = "capsule",
    .title    = "CAPSULE CLASH",
    .subtitle = "MATCH VIRUSES",
    .hint     = "LINE UP FOUR OF A COLOUR TO CLEAR IT",
    .max_players = 2,
    .init     = capsule_init,
    .update   = capsule_update,
    .draw     = capsule_draw,
    .shutdown = capsule_shutdown,
    .debug    = capsule_debug,
};
