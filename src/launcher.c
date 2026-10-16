/* launcher.c — the front screen.
 *
 * Two focus rows: the game row and the players row. D-pad moves, A starts,
 * SELECT opens the options menu (handled by the engine). Every label is width
 * checked against its container by r4k_launcher_selfcheck(), so a text
 * overflow is caught by a test rather than by the user.
 */
#include "r4k.h"
#include <string.h>
#include <stdio.h>
#include <math.h>

#define TILE_W   92
#define TILE_H   110
#define TILE_GAP 6
#define TILE_Y   46
#define TEXT_INSET 9
#define TEXT_MAXW (TILE_W - TEXT_INSET)      /* 83px -> 14 chars at scale 1 */
#define MAX_TITLE 14

static const uint32_t BG_TOP    = R4K_RGB(0x1B, 0x22, 0x33);
static const uint32_t BG_BOT    = R4K_RGB(0x07, 0x09, 0x10);
static const uint32_t ACCENT    = R4K_RGB(0xEC, 0xC4, 0x48);
static const uint32_t INK       = R4K_RGB(0xF2, 0xF6, 0xFF);
static const uint32_t DIM       = R4K_RGB(0x6C, 0x77, 0x8C);
static const uint32_t PANEL     = R4K_RGB(0x16, 0x1B, 0x26);
static const uint32_t PANEL_SEL = R4K_RGB(0x25, 0x2E, 0x42);
static const uint32_t BLUE      = R4K_RGB(0x4A, 0x9E, 0xE2);
static const uint32_t GREEN     = R4K_RGB(0x5C, 0xC9, 0x6E);
static const uint32_t RED       = R4K_RGB(0xE2, 0x3E, 0x32);
static const uint32_t PILL_Y    = R4K_RGB(0xEC, 0xC4, 0x48);

void r4k_launcher_init(R4KLauncher *l)
{
    l->selected = 0;
    l->focus = 0;
    l->anim = 0.0f;
}

/* --------------------------------------------------------------- previews */
/* Drawn from primitives and animated off `t`, so the screen is never static.
 * Each fits inside a w x h box at (x, y). */

static void prev_drop(R4KCanvas *c, int x, int y, int w, int h, float t)
{
    static const uint32_t COL[5] = {
        R4K_RGB(0x4A,0xC8,0xE8), R4K_RGB(0xEC,0xC4,0x48), R4K_RGB(0xC0,0x6C,0xE0),
        R4K_RGB(0x5C,0xC9,0x6E), R4K_RGB(0xE2,0x3E,0x32),
    };
    const int cell = 7;
    const int bw = 7 * cell;
    const int bx = x + (w - bw) / 2;
    const int by = y + 6;
    const int ih = h - 12;

    r4k_rect(c, bx, by, bw, ih, R4K_RGB(0x0B,0x0E,0x16));
    r4k_frame(c, bx - 1, by - 1, bw + 2, ih + 2, R4K_RGB(0x3A,0x46,0x5E));

    for (int col = 0; col < 7; col++) {
        int height = 1 + ((col == 2 || col == 4) ? 2 : (col == 3 ? 3 : 0));
        for (int row = 0; row < height; row++) {
            int cy = by + ih - (row + 1) * cell;
            r4k_rect(c, bx + col * cell, cy, cell - 1, cell - 1, COL[(col + row) % 5]);
        }
    }

    int fall = (int)(t * 26.0f) % (ih - 22);
    int px = bx + 3 * cell;
    int py = by + fall;
    r4k_rect(c, px,           py, cell - 1, cell - 1, COL[2]);
    r4k_rect(c, px + cell,    py, cell - 1, cell - 1, COL[2]);
    r4k_rect(c, px + 2 * cell, py, cell - 1, cell - 1, COL[2]);
    r4k_rect(c, px + cell, py + cell, cell - 1, cell - 1, COL[2]);
}

static void prev_capsule(R4KCanvas *c, int x, int y, int w, int h, float t)
{
    const int cell = 7;
    const int bw = 6 * cell;
    const int bx = x + (w - bw) / 2;
    const int by = y + 6;
    const int ih = h - 12;
    static const uint32_t VC[3] = { GREEN, RED, PILL_Y };

    r4k_rect(c, bx, by, bw, ih, R4K_RGB(0x0B,0x0E,0x16));
    r4k_frame(c, bx - 1, by - 1, bw + 2, ih + 2, R4K_RGB(0x8A,0x94,0xA8));

    for (int i = 0; i < 4; i++)
        r4k_rect(c, bx + i * cell, by + ih - cell, cell - 1, cell - 1,
                 (i % 2) ? PILL_Y : RED);
    for (int i = 0; i < 2; i++)
        r4k_rect(c, bx + i * cell, by + ih - 2 * cell, cell - 1, cell - 1,
                 (i % 2) ? BLUE : PILL_Y);

    for (int i = 0; i < 3; i++) {
        bool lit = (sinf(t * 2.4f + i * 0.7f) > -0.3f);
        int vx = bx + 1 + i * 2 * cell;
        int vy = by + 8 + (i % 2) * cell;
        r4k_rect(c, vx, vy, cell - 1, cell - 1, lit ? VC[i] : R4K_RGB(0x2A,0x30,0x3E));
        if (lit) {
            r4k_px(c, vx + 2, vy + 2, R4K_RGB(0x10,0x14,0x1C));
            r4k_px(c, vx + 4, vy + 2, R4K_RGB(0x10,0x14,0x1C));
        }
    }

    int fall = (int)(t * 22.0f) % (ih - 22);
    int px = bx + 2 * cell;
    int py = by + fall;
    r4k_rect(c, px, py, cell - 1, cell - 1, RED);
    r4k_rect(c, px, py + cell, cell - 1, cell - 1, PILL_Y);
}

static void prev_runner(R4KCanvas *c, int x, int y, int w, int h, float t)
{
    const int ground = y + h - 14;
    r4k_rect(c, x + 2, ground, w - 4, 4, R4K_RGB(0x5A,0x8C,0x3E));
    r4k_rect(c, x + 2, ground + 4, w - 4, 10, R4K_RGB(0x7A,0x4A,0x28));

    for (int i = 0; i < 3; i++)
        r4k_rect(c, x + 10 + i * 12, ground - 34, 11, 11, R4K_RGB(0xC0,0x5A,0x30));

    int qb = (int)(sinf(t * 3.0f) * 2.0f);
    r4k_rect(c, x + 46, ground - 34 + qb, 11, 11, ACCENT);
    r4k_text(c, x + 49, ground - 31 + qb, "?", R4K_RGB(0x5A,0x40,0x10), 1);

    int cw = (int)(fabsf(sinf(t * 4.0f)) * 5.0f) + 2;
    r4k_rect(c, x + 64 - cw / 2, ground - 24, cw, 8, ACCENT);

    int px = x + 16;
    int py = ground - 16;
    bool step = (((int)(t * 8.0f)) & 1);
    r4k_rect(c, px + 2, py,     6, 4, R4K_RGB(0x4A,0x2C,0x18));
    r4k_rect(c, px + 2, py + 3, 6, 5, R4K_RGB(0xF2,0xC8,0xA0));
    r4k_rect(c, px + 1, py + 8, 8, 5, RED);
    if (step) {
        r4k_rect(c, px,     py + 13, 4, 3, R4K_RGB(0x3A,0x4A,0x8C));
        r4k_rect(c, px + 5, py + 13, 4, 3, R4K_RGB(0x3A,0x4A,0x8C));
    } else {
        r4k_rect(c, px + 2, py + 13, 3, 3, R4K_RGB(0x3A,0x4A,0x8C));
        r4k_rect(c, px + 6, py + 13, 3, 3, R4K_RGB(0x3A,0x4A,0x8C));
    }
}

/* ---------------------------------------------------------------- update */

void r4k_launcher_update(R4KLauncher *l, const R4KPad *pads, int npads,
                         float dt, int *launch)
{
    (void)npads;
    l->anim += dt;
    const R4KPad *p = &pads[0];

    if (p->pressed[R4K_UP] || p->pressed[R4K_DOWN]) {
        l->focus ^= 1;
        r4k_sfx(560, 35, 30);
    }

    if (l->focus == 0) {
        if (p->pressed[R4K_LEFT])  { l->selected = (l->selected + 2) % 3; r4k_sfx(660, 35, 30); }
        if (p->pressed[R4K_RIGHT]) { l->selected = (l->selected + 1) % 3; r4k_sfx(660, 35, 30); }
    } else {
        if (p->pressed[R4K_LEFT] || p->pressed[R4K_RIGHT]) {
            r4k_set_players(r4k_players() == 1 ? 2 : 1);
            r4k_sfx(720, 35, 30);
        }
    }

    if (p->pressed[R4K_A] || p->pressed[R4K_START]) {
        if (l->focus == 0) {
            r4k_sfx(880, 90, 45);
            if (launch) *launch = l->selected;
        } else {
            l->focus = 0;
            r4k_sfx(660, 35, 30);
        }
    }
}

/* ------------------------------------------------------------------ draw */

static void stars(R4KCanvas *c, float t)
{
    for (int i = 0; i < 26; i++) {
        int sx = (i * 97 + 13) % R4K_CANVAS_W;
        int base = (i * 53 + 7) % R4K_CANVAS_H;
        int sy = (int)(base - t * 6.0f);
        sy = ((sy % R4K_CANVAS_H) + R4K_CANVAS_H) % R4K_CANVAS_H;
        int b = 60 + (i * 29) % 90;
        r4k_px(c, sx, sy, R4K_RGB(b, b, b + 20));
    }
}

static void draw_tile(R4KCanvas *c, const R4KGame *g, int idx, int tx, int ty,
                      bool sel, bool focused, float t)
{
    if (sel) ty += (int)(sinf(t * 4.0f) * 2.0f);

    r4k_rect(c, tx, ty, TILE_W, TILE_H, sel ? PANEL_SEL : PANEL);

    if (sel && focused) {
        int pulse = 128 + (int)(sinf(t * 6.0f) * 90.0f);
        if (pulse > 255) pulse = 255;
        if (pulse < 0) pulse = 0;
        r4k_frame(c, tx, ty, TILE_W, TILE_H, ACCENT);
        r4k_frame(c, tx + 1, ty + 1, TILE_W - 2, TILE_H - 2,
                  R4K_RGB(pulse, pulse / 2, 0));
    } else {
        r4k_frame(c, tx, ty, TILE_W, TILE_H,
                  sel ? R4K_RGB(0x6C,0x77,0x8C) : R4K_RGB(0x2A,0x33,0x45));
    }

    int px = tx + (TILE_W - 72) / 2;
    int py = ty + 6;
    if      (idx == 0) prev_drop(c, px, py, 72, 62, t);
    else if (idx == 1) prev_capsule(c, px, py, 72, 62, t);
    else               prev_runner(c, px, py, 72, 62, t);

    r4k_text_center(c, tx + TILE_W / 2, ty + TILE_H - 30, g->title, sel ? INK : DIM, 1);
    if (g->subtitle)
        r4k_text_center(c, tx + TILE_W / 2, ty + TILE_H - 18, g->subtitle,
                        sel ? BLUE : R4K_RGB(0x4A,0x54,0x68), 1);
}

void r4k_launcher_draw(R4KLauncher *l, R4KCanvas *c,
                       const R4KGame **games, int ngames)
{
    const float t = l->anim;

    r4k_gradient(c, BG_TOP, BG_BOT);
    stars(c, t);

    r4k_text_center(c, R4K_CANVAS_W / 2 + 1, 11, "RETRO 4K", R4K_RGB(0x0A,0x0C,0x13), 2);
    r4k_text_center(c, R4K_CANVAS_W / 2, 10, "RETRO 4K", INK, 2);
    r4k_text_center(c, R4K_CANVAS_W / 2, 30, "THREE GAMES - ONE LAUNCHER", DIM, 1);

    int total = ngames * TILE_W + (ngames - 1) * TILE_GAP;
    int x0 = (R4K_CANVAS_W - total) / 2;
    for (int i = 0; i < ngames; i++)
        draw_tile(c, games[i], i, x0 + i * (TILE_W + TILE_GAP), TILE_Y,
                  i == l->selected, l->focus == 0, t);

    /* players row */
    const int py = 172;
    bool pfoc = (l->focus == 1);
    const R4KGame *sel = games[l->selected];
    int maxp = sel->max_players > 0 ? sel->max_players : 1;

    if (maxp < 2) {
        r4k_text_center(c, R4K_CANVAS_W / 2, py, "1 PLAYER ONLY",
                        pfoc ? ACCENT : DIM, 1);
    } else {
        char buf[32];
        snprintf(buf, sizeof buf, "PLAYERS  < %d >", r4k_players());
        r4k_text_center(c, R4K_CANVAS_W / 2, py, buf, pfoc ? ACCENT : INK, 1);
    }

    if (sel->hint)
        r4k_text_center(c, R4K_CANVAS_W / 2, 192, sel->hint, DIM, 1);

#ifndef R4K_HANDHELD
    r4k_hline(c, 0, 206, R4K_CANVAS_W, R4K_RGB(0x1E,0x24,0x33));
    r4k_text_center(c, R4K_CANVAS_W / 2, 212,
                    "DPAD CHOOSE    A START    B QUIT    SELECT OPTIONS", R4K_RGB(0x8A,0x94,0xA8), 1);
    r4k_text_center(c, R4K_CANVAS_W / 2, 224,
                    "ESC BACK    F11 FULLSCREEN    F3 SCANLINES", R4K_RGB(0x4A,0x54,0x68), 1);
#endif
}

/* -------------------------------------------------------------- selfcheck */

int r4k_launcher_selfcheck(const R4KGame **games, int ngames)
{
    int bad = 0;

    for (int i = 0; i < ngames; i++) {
        const R4KGame *g = games[i];
        if (g->title) {
            int w = r4k_text_w(g->title, 1);
            if (w > TEXT_MAXW) {
                printf("  launcher: game %d title \"%s\" is %dpx, container is %dpx\n",
                       i, g->title, w, TEXT_MAXW);
                bad++;
            }
        }
        if (g->subtitle) {
            int w = r4k_text_w(g->subtitle, 1);
            if (w > TEXT_MAXW) {
                printf("  launcher: game %d subtitle \"%s\" is %dpx, container is %dpx\n",
                       i, g->subtitle, w, TEXT_MAXW);
                bad++;
            }
        }
        if (g->hint) {
            int w = r4k_text_w(g->hint, 1);
            if (w > R4K_CANVAS_W - 24) {
                printf("  launcher: game %d hint \"%s\" is %dpx, canvas is %dpx\n",
                       i, g->hint, w, R4K_CANVAS_W);
                bad++;
            }
        }
    }

    static const char *FIXED[] = {
        "THREE GAMES - ONE LAUNCHER",
        "DPAD CHOOSE    A START    B QUIT    SELECT OPTIONS",
        "ESC BACK    F11 FULLSCREEN    F3 SCANLINES",
        "PLAYERS  < 2 >",
        "1 PLAYER ONLY",
    };
    for (size_t i = 0; i < sizeof FIXED / sizeof FIXED[0]; i++) {
        int w = r4k_text_w(FIXED[i], 1);
        if (w > R4K_CANVAS_W - 16) {
            printf("  launcher: fixed label \"%s\" is %dpx, canvas is %dpx\n",
                   FIXED[i], w, R4K_CANVAS_W);
            bad++;
        }
    }

    printf("  launcher: %d overflow(s)\n", bad);
    return bad;
}
