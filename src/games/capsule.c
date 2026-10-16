/* capsule.c — CAPSULE CLASH: two-tone capsules drop into a bottle, and four
 * or more of a colour in a line clear away. Original art and audio; the
 * mechanics are the well-loved ones.
 */
#include "r4k.h"
#include <string.h>
#include <stdlib.h>
#include <stdio.h>
#include <time.h>

#define MW 8      /* bottle width  in cells */
#define MH 16     /* bottle height in cells */
#define CELL 8

#define EMPTY 0
/* bottle cell values: 1..3 = settled colour, 4..6 = virus of colour (v-3) */

typedef struct {
    int  bottle[MH][MW];
    int  p1col, p2col;   /* the falling capsule's two halves */
    int  orient;         /* 0 vert(p1 top) 1 horiz(p1 left) 2 vert(p1 bottom) 3 horiz(p1 right) */
    int  px, py;
    float fall, interval;
    int  score, level, viruses;
    bool over, won;
    float chain_msg;
    int  chain_last;
} Game;

static Game g;

#define BOTTLE_X 128
#define BOTTLE_Y 56

static const uint32_t COLOURS[3] = {
    R4K_RGB(0xE2,0x3E,0x32),  /* red   */
    R4K_RGB(0xEC,0xC4,0x48),  /* yellow*/
    R4K_RGB(0x4A,0x9E,0xE2),  /* blue  */
};

static void capsule_cells(int orient, int px, int py, int *x1, int *y1, int *x2, int *y2)
{
    switch (orient & 3) {
    case 0: *x1 = px;     *y1 = py;     *x2 = px;     *y2 = py + 1; break; /* p1 top    */
    case 1: *x1 = px;     *y1 = py;     *x2 = px + 1; *y2 = py;     break; /* p1 left   */
    case 2: *x1 = px;     *y1 = py + 1; *x2 = px;     *y2 = py;     break; /* p1 bottom */
    default:*x1 = px + 1; *y1 = py;     *x2 = px;     *y2 = py;     break; /* p1 right  */
    }
}

static bool free_cell(int x, int y)
{
    if (x < 0 || x >= MW || y >= MH) return false;
    if (y < 0) return true;
    return g.bottle[y][x] == EMPTY;
}

static bool capsule_fits(int orient, int px, int py)
{
    int x1, y1, x2, y2;
    capsule_cells(orient, px, py, &x1, &y1, &x2, &y2);
    return free_cell(x1, y1) && free_cell(x2, y2);
}

static void new_capsule(void)
{
    g.p1col = r4k_rand_below(3);
    g.p2col = r4k_rand_below(3);
    g.orient = 0;
    g.px = MW / 2 - 1;
    g.py = 0;
    g.fall = 0.0f;
    if (!capsule_fits(g.orient, g.px, g.py)) g.over = true;
}

/* removed: unused helper */

static void count_viruses(void)
{
    g.viruses = 0;
    for (int y = 0; y < MH; y++)
        for (int x = 0; x < MW; x++)
            if (g.bottle[y][x] >= 4) g.viruses++;
}

static void place_viruses(int n)
{
    int placed = 0, guard = 0;
    while (placed < n && guard < 4000) {
        guard++;
        int x = r4k_rand_below(MW);
        int y = 4 + r4k_rand_below(MH - 4);     /* keep the top rows clear */
        if (g.bottle[y][x] != EMPTY) continue;
        g.bottle[y][x] = 4 + r4k_rand_below(3);
        placed++;
    }
}

static void start_level(int level)
{
    memset(g.bottle, 0, sizeof g.bottle);
    g.level = level;
    int n = 4 + level * 4;
    if (n > MW * (MH - 4)) n = MW * (MH - 4);
    place_viruses(n);
    count_viruses();
    g.over = false;
    g.won = false;
    g.chain_msg = 0.0f;
    g.chain_last = 0;
    g.interval = 0.70f - 0.05f * (float)(level - 1);
    if (g.interval < 0.12f) g.interval = 0.12f;
    new_capsule();
}

/* Pills and viruses share a colour space: a virus of colour N continues a run
 * of N pills, which is the whole point of the game. */
static int cell_color(int v)
{
    if (v >= 1 && v <= 3) return v;      /* settled pill half */
    if (v >= 4 && v <= 6) return v - 3;  /* virus, same colour */
    return 0;
}

/* Mark every run of 4+ of one colour, horizontally and vertically. */
static int find_matches(bool mark[MH][MW])
{
    int found = 0;
    memset(mark, 0, sizeof(bool) * MH * MW);

    for (int y = 0; y < MH; y++) {
        int x = 0;
        while (x < MW) {
            int c = cell_color(g.bottle[y][x]);
            if (c == 0) { x++; continue; }
            int run = 1;
            while (x + run < MW && cell_color(g.bottle[y][x + run]) == c) run++;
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
            int c = cell_color(g.bottle[y][x]);
            if (c == 0) { y++; continue; }
            int run = 1;
            while (y + run < MH && cell_color(g.bottle[y + run][x]) == c) run++;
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
static bool apply_gravity(void)
{
    bool moved = false;
    for (int x = 0; x < MW; x++) {
        int write = MH - 1;
        for (int y = MH - 1; y >= 0; y--) {
            int v = g.bottle[y][x];
            if (v == EMPTY) continue;
            if (v >= 4) {
                /* virus: fixed, and the column below it stays clear */
                write = y - 1;
                continue;
            }
            if (write != y) {
                g.bottle[write][x] = v;
                g.bottle[y][x] = EMPTY;
                moved = true;
            }
            write--;
        }
    }
    return moved;
}

static void resolve_matches(void)
{
    bool mark[MH][MW];
    int chain = 0;
    int total_viruses = 0;
    for (;;) {
        int found = find_matches(mark);
        if (!found) break;
        chain++;

        int viruses_here = 0;
        for (int y = 0; y < MH; y++)
            for (int x = 0; x < MW; x++)
                if (mark[y][x]) {
                    if (g.bottle[y][x] >= 4) viruses_here++;
                    g.bottle[y][x] = EMPTY;
                }

        /* scoring: 100 per cleared piece, doubling per chain step */
        int base = 100 * (chain == 1 ? 1 : (1 << (chain - 1)));
        g.score += found * base;
        total_viruses += viruses_here;

        if (chain == 1) r4k_sfx(660, 80, 45);
        else            r4k_sfx(990, 80, 50);

        while (apply_gravity()) { /* settle, then look again */ }
    }
    if (total_viruses > 0) {
        g.chain_msg = 1.2f;
        g.chain_last = total_viruses;
    }
    count_viruses();
    if (g.viruses == 0) g.won = true;
}

static void lock_capsule(void)
{
    int x1, y1, x2, y2;
    capsule_cells(g.orient, g.px, g.py, &x1, &y1, &x2, &y2);
    if (y1 >= 0 && y1 < MH && x1 >= 0 && x1 < MW) g.bottle[y1][x1] = g.p1col + 1;
    if (y2 >= 0 && y2 < MH && x2 >= 0 && x2 < MW) g.bottle[y2][x2] = g.p2col + 1;
    resolve_matches();
    if (!g.won) new_capsule();
}

static void capsule_init(void)
{
    r4k_srand(r4k_seed() ^ 0x1c7b);
    g.score = 0;
    start_level(1);
}

/* --- demo AI: drop the capsule where it best lines up with its own colours --- */

static int adj_score(int x, int y, int col)
{
    static const int dx[3] = { 0, -1, 1 };
    static const int dy[3] = { 1,  0, 0 };
    int sc = 0;
    for (int k = 0; k < 3; k++) {
        int nx = x + dx[k], ny = y + dy[k];
        if (nx < 0 || nx >= MW || ny < 0 || ny >= MH) continue;
        int v = g.bottle[ny][nx];
        if (v == col + 1)      sc += 12;
        else if (v == 4 + col) sc += 30;   /* lining up on a virus is the goal */
    }
    return sc;
}

static void ai_play(float dt)
{
    int best_col = g.px, best_orient = g.orient, best_sc = -100000;
    for (int o = 0; o < 4; o++) {
        for (int col = 0; col < MW; col++) {
            if (!capsule_fits(o, col, g.py)) continue;
            int y = g.py;
            while (capsule_fits(o, col, y + 1)) y++;
            int x1, y1, x2, y2;
            capsule_cells(o, col, y, &x1, &y1, &x2, &y2);
            int sc = adj_score(x1, y1, g.p1col) + adj_score(x2, y2, g.p2col);
            /* tie-break toward the emptier column so the demo spreads out */
            sc = sc * 100 + y;
            if (sc > best_sc) { best_sc = sc; best_col = col; best_orient = o; }
        }
    }
    if (g.px != best_col) {
        int nx = g.px + ((g.px < best_col) ? 1 : -1);
        if (capsule_fits(g.orient, nx, g.py)) g.px = nx;
        else g.fall += dt * 10.0f;
    } else if (g.orient != best_orient) {
        int no = (g.orient + 1) & 3;
        if (capsule_fits(no, g.px, g.py)) g.orient = no;
    } else {
        g.fall += dt * 10.0f;
    }
}

static void capsule_update(const R4KPad *pads, int npads, float dt)
{
    (void)npads;
    if (g.chain_msg > 0.0f) g.chain_msg -= dt;
    if (g.over || g.won) {
        const R4KPad *p = &pads[0];
        if (p->pressed[R4K_A] || p->pressed[R4K_START]) {
            if (g.won) {
                start_level(g.level + 1);
            } else {
                g.score = 0;
                start_level(1);
            }
            r4k_sfx(880, 90, 45);
        }
        return;
    }

    const R4KPad *p = &pads[0];
    g.fall += dt;
    if (g.fall >= g.interval) {
        g.fall = 0.0f;
        if (capsule_fits(g.orient, g.px, g.py + 1)) g.py++;
        else lock_capsule();
    }
    if (g.over || g.won) return;

    if (r4k_demo()) { ai_play(dt); return; }

    if (p->pressed[R4K_LEFT]  && capsule_fits(g.orient, g.px - 1, g.py)) g.px--;
    if (p->pressed[R4K_RIGHT] && capsule_fits(g.orient, g.px + 1, g.py)) g.px++;
    if (p->pressed[R4K_A]) {
        int no = (g.orient + 1) & 3;
        if (capsule_fits(no, g.px, g.py)) g.orient = no;
    }
    if (p->pressed[R4K_B]) {
        int no = (g.orient + 3) & 3;
        if (capsule_fits(no, g.px, g.py)) g.orient = no;
    }
    if (p->held[R4K_DOWN]) g.fall += dt * 8.0f;
}

static void draw_cell(R4KCanvas *c, int cx, int cy, uint32_t col, bool virus)
{
    int x = BOTTLE_X + cx * CELL, y = BOTTLE_Y + cy * CELL;
    r4k_rect(c, x, y, CELL - 1, CELL - 1, col);
    int r = (int)((col >> 16) & 0xFF), gg = (int)((col >> 8) & 0xFF), b = (int)(col & 0xFF);
    r4k_hline(c, x, y, CELL - 1, R4K_RGB(r + (255-r)/3, gg + (255-gg)/3, b + (255-b)/3));
    r4k_vline(c, x, y, CELL - 1, R4K_RGB(r + (255-r)/3, gg + (255-gg)/3, b + (255-b)/3));
    r4k_hline(c, x, y + CELL - 2, CELL - 1, R4K_RGB(r/2, gg/2, b/2));
    r4k_vline(c, x + CELL - 2, y, CELL - 1, R4K_RGB(r/2, gg/2, b/2));
    if (virus) {   /* eyes so viruses read differently from pills */
        r4k_px(c, x + 2, y + 3, R4K_RGB(0x10,0x14,0x1C));
        r4k_px(c, x + 5, y + 3, R4K_RGB(0x10,0x14,0x1C));
        r4k_hline(c, x + 2, y + 5, 4, R4K_RGB(0x10,0x14,0x1C));
    }
}

static void capsule_draw(R4KCanvas *c)
{
    r4k_gradient(c, R4K_RGB(0x10,0x18,0x2A), R4K_RGB(0x06,0x08,0x10));

    /* the bottle */
    r4k_rect(c, BOTTLE_X - 2, BOTTLE_Y - 2, MW * CELL + 4, MH * CELL + 4, R4K_RGB(0x0B,0x0E,0x16));
    r4k_frame(c, BOTTLE_X - 3, BOTTLE_Y - 3, MW * CELL + 6, MH * CELL + 6, R4K_RGB(0x8A,0x94,0xA8));
    r4k_frame(c, BOTTLE_X - 4, BOTTLE_Y - 4, MW * CELL + 8, MH * CELL + 8, R4K_RGB(0x4A,0x54,0x68));

    for (int y = 0; y < MH; y++) {
        for (int x = 0; x < MW; x++) {
            int v = g.bottle[y][x];
            if (!v) continue;
            if (v >= 4) draw_cell(c, x, y, COLOURS[v - 4], true);
            else        draw_cell(c, x, y, COLOURS[v - 1], false);
        }
    }

    if (!g.over && !g.won) {
        int x1, y1, x2, y2;
        capsule_cells(g.orient, g.px, g.py, &x1, &y1, &x2, &y2);
        if (y1 >= 0) draw_cell(c, x1, y1, COLOURS[g.p1col], false);
        if (y2 >= 0) draw_cell(c, x2, y2, COLOURS[g.p2col], false);
    }

    /* HUD */
    r4k_text_center(c, 160, 18, "CAPSULE CLASH", R4K_RGB(0x4A,0x9E,0xE2), 2);
    char buf[64];
    snprintf(buf, sizeof buf, "SCORE %d", g.score);
    r4k_text(c, 16, 60, buf, R4K_RGB(0xF2,0xF6,0xFF), 1);
    snprintf(buf, sizeof buf, "LEVEL %d", g.level);
    r4k_text(c, 16, 74, buf, R4K_RGB(0xF2,0xF6,0xFF), 1);
    snprintf(buf, sizeof buf, "VIRUS %d", g.viruses);
    r4k_text(c, 16, 88, buf, R4K_RGB(0xE2,0x3E,0x32), 1);

    r4k_text(c, 232, 60, "ARROWS", R4K_RGB(0x6C,0x77,0x8C), 1);
    r4k_text(c, 232, 74, "X Z ROT", R4K_RGB(0x6C,0x77,0x8C), 1);
    r4k_text(c, 232, 88, "DOWN DROP", R4K_RGB(0x6C,0x77,0x8C), 1);

    if (g.chain_msg > 0.0f) {
        snprintf(buf, sizeof buf, "CLEARED %d", g.chain_last);
        r4k_text_center(c, 160, 210, buf, R4K_RGB(0xEC,0xC4,0x48), 1);
    }

    if (g.over || g.won) {
        /* sit below the bottle so it does not hide the stack */
        r4k_rect(c, 96, 192, 128, 30, R4K_RGB(0x10,0x14,0x1C));
        r4k_frame(c, 96, 192, 128, 30, g.won ? R4K_RGB(0x5C,0xC9,0x6E) : R4K_RGB(0xE2,0x3E,0x32));
        r4k_text_center(c, 160, 198, g.won ? "LEVEL CLEAR" : "BOTTLE FULL",
                        g.won ? R4K_RGB(0x5C,0xC9,0x6E) : R4K_RGB(0xE2,0x3E,0x32), 1);
        r4k_text_center(c, 160, 210, "PRESS A OR ENTER", R4K_RGB(0x6C,0x77,0x8C), 1);
    }
}

static void capsule_shutdown(void) { }

static void capsule_debug(char *out, size_t n)
{
    int filled = 0;
    for (int y = 0; y < MH; y++)
        for (int x = 0; x < MW; x++)
            if (g.bottle[y][x]) filled++;
    snprintf(out, n, "sc=%d lv=%d viruses=%d filled=%d px=%d py=%d or=%d over=%d won=%d",
             g.score, g.level, g.viruses, filled, g.px, g.py, g.orient,
             (int)g.over, (int)g.won);
}

const R4KGame GAME_CAPSULE = {
    .id       = "capsule",
    .title    = "CAPSULE CLASH",
    .subtitle = "MATCH THE VIRUSES",
    .hint     = "LINE UP 4 OF ONE COLOUR TO CLEAR IT",
    .init     = capsule_init,
    .update   = capsule_update,
    .draw     = capsule_draw,
    .shutdown = capsule_shutdown,
    .debug    = capsule_debug,
};
