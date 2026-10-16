/* retro4k — a tiny from-scratch game engine.
 * Fixed 320x240 virtual canvas, integer-scaled to the window, so a 4K panel
 * gets a perfectly clean 9x. Everything drawn here is original.
 */
#ifndef R4K_H
#define R4K_H

#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>

#define R4K_CANVAS_W 320
#define R4K_CANVAS_H 240
#define R4K_MAX_PADS 2

enum {
    R4K_UP = 0, R4K_DOWN, R4K_LEFT, R4K_RIGHT,
    R4K_A, R4K_B, R4K_START, R4K_SELECT, R4K_L, R4K_R,
    R4K_BTN_COUNT
};

typedef struct {
    bool held[R4K_BTN_COUNT];    /* down right now            */
    bool pressed[R4K_BTN_COUNT]; /* went down this frame      */
} R4KPad;

typedef struct {
    int w, h;
    uint32_t *px;                /* 0xAARRGGBB, row major     */
} R4KCanvas;

typedef struct {
    const char *id;
    const char *title;
    const char *subtitle;
    const char *hint;
    int  max_players;    /* 1, or 2 for a game with a two-player mode */
    void (*init)(void);
    void (*update)(const R4KPad *pads, int npads, float dt);
    void (*draw)(R4KCanvas *c);
    void (*shutdown)(void);
    /* optional: one line of game state for --debug, for automated checks */
    void (*debug)(char *out, size_t n);
} R4KGame;

#define R4K_RGB(r,g,b) (0xFF000000u | ((uint32_t)(r) << 16) | \
                        ((uint32_t)(g) << 8) | (uint32_t)(b))
#define R4K_RGBA(r,g,b,a) (((uint32_t)(a) << 24) | ((uint32_t)(r) << 16) | \
                           ((uint32_t)(g) << 8) | (uint32_t)(b))

/* --- drawing ------------------------------------------------------------ */
void r4k_clear(R4KCanvas *c, uint32_t col);
void r4k_px(R4KCanvas *c, int x, int y, uint32_t col);
void r4k_rect(R4KCanvas *c, int x, int y, int w, int h, uint32_t col);
void r4k_frame(R4KCanvas *c, int x, int y, int w, int h, uint32_t col);
void r4k_hline(R4KCanvas *c, int x, int y, int w, uint32_t col);
void r4k_vline(R4KCanvas *c, int x, int y, int h, uint32_t col);
void r4k_gradient(R4KCanvas *c, uint32_t top, uint32_t bot);

/* --- text: built-in 5x7 pixel font, no external dependency -------------- */
int  r4k_text_w(const char *s, int scale);
void r4k_text(R4KCanvas *c, int x, int y, const char *s, uint32_t col, int scale);
void r4k_text_center(R4KCanvas *c, int cx, int y, const char *s, uint32_t col, int scale);

/* --- sprites: rows of chars mapped through an ink table ----------------- */
typedef struct { char ch; uint32_t col; } R4KInk;

void r4k_sprite(R4KCanvas *c, const char *const *rows, int w, int h,
                int x, int y, const R4KInk *inks, int ninks,
                int scale, bool flip_x);

/* --- audio: original square-wave synth --------------------------------- */
void r4k_sfx(int freq_hz, int ms, int vol_pct);
void r4k_jingle(const int *freqs, const int *durs, int n);

/* --- music: a tiny sequencer running over the same synth ---------------- */
typedef struct { uint8_t note; uint8_t len; } R4KStep;  /* note 0 = a rest */

typedef struct {
    const R4KStep *lead; int lead_len;
    const R4KStep *bass; int bass_len;
    int     step_ms;     /* one step lasts this many ms       */
    uint8_t lead_duty;   /* pulse width %; 50 is mellow, 12 thin */
    /* optional busier variation, used as a game heats up */
    const R4KStep *lead2; int lead2_len;
    const R4KStep *bass2; int bass2_len;
} R4KTune;

void r4k_music_play(const R4KTune *t);
void r4k_music_stop(void);
/* 0 = the calm section, 1 = the busy one. Channels switch at a step boundary,
 * so the change never lands mid-note. */
void r4k_music_intensity(int busy);
void r4k_set_music_enabled(bool on);
bool r4k_music_enabled(void);
void r4k_set_music_volume(int pct);
void r4k_set_sfx_volume(int pct);
int  r4k_music_volume(void);
int  r4k_sfx_volume(void);

extern const R4KTune TUNE_MENU, TUNE_DROP, TUNE_CAPSULE, TUNE_RUNNER, TUNE_BOSS;

/* Renders a second of music through the real audio callback and reports
 * whether it produced sound. Returns 0 when audible. */
int r4k_audio_selftest(char *out, size_t n);

/* --- settings the in-game menu can change ------------------------------- */
bool r4k_scanlines(void);
void r4k_set_scanlines(bool on);
bool r4k_fullscreen(void);
void r4k_set_fullscreen(bool on);

/* How many players the launch screen selected (1 or 2). Read in init(). */
int  r4k_players(void);
void r4k_set_players(int n);

/* Checks every launch-screen label actually fits its container, so a text
 * overflow is caught by a test instead of by the user. Returns the number of
 * overflows and prints each one. */
int r4k_launcher_selfcheck(const R4KGame **games, int ngames);

/* --- launcher ---------------------------------------------------------- */
typedef struct {
    int   selected;
    int   focus;      /* 0 = the game row, 1 = the players row */
    float anim;
} R4KLauncher;

void r4k_launcher_init(R4KLauncher *l);
void r4k_launcher_update(R4KLauncher *l, const R4KPad *pads, int npads,
                         float dt, int *launch);
void r4k_launcher_draw(R4KLauncher *l, R4KCanvas *c,
                       const R4KGame **games, int ngames);

/* --- engine ------------------------------------------------------------ */
int r4k_main(const R4KGame **games, int ngames, int argc, char **argv);

/* Games seed from this so a run can be made reproducible with --seed. */
unsigned r4k_seed(void);

/* Which level to start on, 1-based (--level). A testing hook, like the seed. */
int r4k_start_level(void);

/* True with --demo: games play themselves (attract mode). */
bool r4k_demo(void);

/* Deterministic PRNG. The C library's rand() is implementation-defined, so
 * glibc and msvcrt produce different sequences from the same seed and the
 * games would not match across platforms. This one is ours. */
void     r4k_srand(unsigned seed);
uint32_t r4k_rand(void);
int      r4k_rand_below(int n);

#endif /* R4K_H */
