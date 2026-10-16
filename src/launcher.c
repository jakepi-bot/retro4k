/* launcher.c — the front screen: pick one of the three games.
 * Previews are drawn procedurally, so there are no image files anywhere.
 */
#include "r4k.h"
#include <string.h>
#include <math.h>

#define TILE_W 88
#define TILE_H 104
#define TILE_GAP 8
#define TILE_Y 52

static const uint32_t BG_TOP = R4K_RGB(0x1E, 0x24, 0x33);
static const uint32_t BG_BOT = R4K_RGB(0x0A, 0x0C, 0x13);
static const uint32_t ACCENT = R4K_RGB(0xEC, 0xC4, 0x48);
static const uint32_t INK    = R4K_RGB(0xF2, 0xF6, 0xFF);
static const uint32_t DIM    = R4K_RGB(0x6C, 0x77, 0x8C);

void r4k_launcher_init(R4KLauncher *l)
{
    l->selected = 0;
    l->anim = 0.0f;
}

void r4k_launcher_update(R4KLauncher *l, const R4KPad *pads, int npads,
                         float dt, int *launch)
{
    (void)npads;
    l->anim += dt;
    const R4KPad *p = &pads[0];
    if (p->pressed[R4K_LEFT])  { l->selected = (l->selected + 2) % 3; r4k_sfx(520, 45, 35); }
    if (p->pressed[R4K_RIGHT]) { l->selected = (l->selected + 1) % 3; r4k_sfx(520, 45, 35); }
    if (p->pressed[R4K_UP])    { l->selected = (l->selected + 2) % 3; r4k_sfx(520, 45, 35); }
    if (p->pressed[R4K_DOWN])  { l->selected = (l->selected + 1) % 3; r4k_sfx(520, 45, 35); }
    if (p->pressed[R4K_A] || p->pressed[R4K_START]) {
        r4k_sfx(880, 90, 45);
        if (launch) *launch = l->selected;
    }
}

/* --- procedural previews (original art, drawn in code) --- */

static void prev_drop(R4KCanvas *c, int x, int y)
{
    /* a little stack of blocks plus a falling piece */
    static const uint32_t COL[5] = {
        R4K_RGB(0xE2,0x3E,0x32), R4K_RGB(0x4A,0x9E,0xE2), R4K_RGB(0xEC,0xC4,0x48),
        R4K_RGB(0x5C,0xC9,0x6E), R4K_RGB(0xC0,0x6C,0xE0),
    };
    for (int i = 0; i < 6; i++) {
        int bx = x + (i % 3) * 10;
        int by = y + 54 - (i / 3) * 10;
        r4k_rect(c, bx, by, 9, 9, COL[i % 5]);
        r4k_frame(c, bx, by, 9, 9, R4K_RGB(0x10,0x14,0x1C));
    }
    /* falling T piece */
    int fx = x + 14, fy = y + 8;
    r4k_rect(c, fx,     fy,     9, 9, COL[4]);
    r4k_rect(c, fx + 10, fy,     9, 9, COL[4]);
    r4k_rect(c, fx + 20, fy,     9, 9, COL[4]);
    r4k_rect(c, fx + 10, fy + 10, 9, 9, COL[4]);
}

static void prev_capsule(R4KCanvas *c, int x, int y)
{
    /* the bottle: pills and a couple of viruses */
    int bx = x + 12, by = y + 8;
    r4k_frame(c, bx - 2, by - 2, 40, 60, R4K_RGB(0x8A,0x94,0xA8));
    /* a vertical pill */
    r4k_rect(c, bx + 4, by + 4, 9, 9, R4K_RGB(0xE2,0x3E,0x32));
    r4k_rect(c, bx + 4, by + 14, 9, 9, R4K_RGB(0xEC,0xC4,0x48));
    /* a horizontal pill */
    r4k_rect(c, bx + 16, by + 30, 9, 9, R4K_RGB(0x4A,0x9E,0xE2));
    r4k_rect(c, bx + 26, by + 30, 9, 9, R4K_RGB(0x4A,0x9E,0xE2));
    /* viruses */
    static const uint32_t VC[3] = { R4K_RGB(0x5C,0xC9,0x6E), R4K_RGB(0xE2,0x3E,0x32), R4K_RGB(0xEC,0xC4,0x48) };
    for (int i = 0; i < 3; i++) {
        int vx = bx + 4 + i * 12, vy = by + 46;
        r4k_rect(c, vx, vy, 9, 9, VC[i]);
        r4k_px(c, vx + 2, vy + 3, R4K_RGB(0x10,0x14,0x1C));
        r4k_px(c, vx + 6, vy + 3, R4K_RGB(0x10,0x14,0x1C));
    }
}

static void prev_runner(R4KCanvas *c, int x, int y)
{
    int bx = x + 4, by = y + 8;
    /* skyline of blocks */
    r4k_rect(c, bx, by + 40, 56, 6, R4K_RGB(0x5A,0x8C,0x3E));
    r4k_rect(c, bx, by + 46, 56, 8, R4K_RGB(0x7A,0x4A,0x28));
    for (int i = 0; i < 4; i++) {
        r4k_rect(c, bx + 6 + i * 12, by + 28, 10, 10, R4K_RGB(0xE2,0x3E,0x32));
        r4k_frame(c, bx + 6 + i * 12, by + 28, 10, 10, R4K_RGB(0x10,0x14,0x1C));
    }
    r4k_rect(c, bx + 30, by + 16, 10, 10, R4K_RGB(0xEC,0xC4,0x48));
    /* the runner */
    int px = bx + 8, py = by + 18;
    r4k_rect(c, px + 2, py,     6, 5, R4K_RGB(0xF2,0xC8,0xA0)); /* head  */
    r4k_rect(c, px + 1, py + 5, 8, 8, R4K_RGB(0xE2,0x3E,0x32)); /* body  */
    r4k_rect(c, px,     py + 13, 4, 4, R4K_RGB(0x3A,0x4A,0x8C)); /* legs */
    r4k_rect(c, px + 5, py + 13, 4, 4, R4K_RGB(0x3A,0x4A,0x8C));
}

void r4k_launcher_draw(R4KLauncher *l, R4KCanvas *c,
                       const R4KGame **games, int ngames)
{
    r4k_gradient(c, BG_TOP, BG_BOT);

    /* title */
    r4k_text_center(c, R4K_CANVAS_W / 2, 14, "RETRO 4K", INK, 3);
    r4k_text_center(c, R4K_CANVAS_W / 2, 38, "THREE GAMES - ONE LAUNCHER", DIM, 1);

    int total = ngames * TILE_W + (ngames - 1) * TILE_GAP;
    int x0 = (R4K_CANVAS_W - total) / 2;

    for (int i = 0; i < ngames; i++) {
        int tx = x0 + i * (TILE_W + TILE_GAP);
        int ty = TILE_Y;
        bool sel = (i == l->selected);
        int bob = sel ? (int)(sinf(l->anim * 6.0f) * 1.5f) : 0;
        ty += bob;

        uint32_t fill = sel ? R4K_RGB(0x25, 0x2E, 0x42) : R4K_RGB(0x16, 0x1B, 0x26);
        r4k_rect(c, tx, ty, TILE_W, TILE_H, fill);
        r4k_frame(c, tx, ty, TILE_W, TILE_H, sel ? ACCENT : R4K_RGB(0x30, 0x3A, 0x4E));
        if (sel) r4k_frame(c, tx + 1, ty + 1, TILE_W - 2, TILE_H - 2, R4K_RGB(0x8A, 0x6E, 0x20));

        /* preview area */
        int px = tx + (TILE_W - 56) / 2;
        int py = ty + 8;
        if      (i == 0) prev_drop(c, px, py);
        else if (i == 1) prev_capsule(c, px, py);
        else             prev_runner(c, px, py);

        /* label */
        const char *t = games[i]->title;
        r4k_text_center(c, tx + TILE_W / 2, ty + TILE_H - 26, t, sel ? INK : DIM, 1);
        if (games[i]->subtitle)
            r4k_text_center(c, tx + TILE_W / 2, ty + TILE_H - 14, games[i]->subtitle, DIM, 1);
    }

    /* selected game's hint */
    if (l->selected >= 0 && l->selected < ngames && games[l->selected]->hint)
        r4k_text_center(c, R4K_CANVAS_W / 2, TILE_Y + TILE_H + 16, games[l->selected]->hint, ACCENT, 1);

    r4k_text_center(c, R4K_CANVAS_W / 2, R4K_CANVAS_H - 18,
                    "ARROWS / STICK TO CHOOSE    ENTER OR PAD-A TO PLAY", DIM, 1);
    r4k_text_center(c, R4K_CANVAS_W / 2, R4K_CANVAS_H - 8,
                    "ESC BACK    F11 FULLSCREEN    F3 SCANLINES", DIM, 1);
}
