/* music.c — the four tunes, written as note tables.
 *
 * Notes are MIDI numbers (0 = a rest) and `len` is in steps. Lead and bass
 * loop independently. Each tune has a calm section and a busier one; a game
 * calls r4k_music_intensity() as it heats up and the channels switch at the
 * next step boundary.
 *
 * Tempos are deliberately slow — 225 to 250 ms a step — so a phrase runs ten
 * seconds or so instead of looping every two.
 */
#include "r4k.h"

/* note names (MIDI) */
#define G2 43
#define A2 45
#define B2 47
#define C3 48
#define D3 50
#define E3 52
#define F3 53
#define G3 55
#define A3 57
#define B3 59
#define C4 60
#define D4 62
#define E4 64
#define F4 65
#define G4 67
#define A4 69
#define B4 71
#define C5 72
#define D5 74
#define E5 76
#define F5 77
#define G5 79
#define A5 81
#define B5 83
#define C6 84
#define R   0

/* ===================== launch screen: warm and unhurried ================ */

static const R4KStep MENU_LEAD[] = {
    {E4,2},{G4,1},{A4,1},{G4,2}, {E4,2},{R,2},
    {D4,2},{E4,1},{G4,1},{E4,2}, {C4,2},{R,2},
    {A4,2},{C5,1},{B4,1},{A4,2}, {G4,2},{R,2},
    {E4,2},{D4,1},{E4,1},{C4,4}, {R,2},
};
static const R4KStep MENU_BASS[] = {
    {C3,2},{C3,2}, {A2,2},{A2,2}, {F3,2},{F3,2}, {G2,2},{G2,2},
    {C3,2},{C3,2}, {A2,2},{A2,2}, {F3,2},{F3,2}, {G2,2},{G2,2},
    {C3,2},{C3,2}, {A2,2},{A2,2},
};
static const R4KStep MENU_LEAD2[] = {
    {E5,1},{D5,1},{C5,1},{D5,1}, {E5,2},{G5,2},{E5,2},
    {D5,1},{C5,1},{B4,1},{C5,1}, {D5,2},{E5,2},{D5,2},
    {C5,1},{B4,1},{A4,1},{B4,1}, {C5,2},{E5,2},{C5,2},
    {B4,1},{A4,1},{G4,1},{A4,1}, {B4,2},{C5,2},{G4,2}, {R,2},
};
static const R4KStep MENU_BASS2[] = {
    {C3,1},{E3,1},{G3,1},{E3,1}, {A2,1},{C3,1},{E3,1},{C3,1},
    {F3,1},{A3,1},{C4,1},{A3,1}, {G2,1},{B2,1},{D3,1},{B2,1},
    {C3,1},{E3,1},{G3,1},{E3,1}, {A2,1},{C3,1},{E3,1},{C3,1},
    {F3,1},{A3,1},{C4,1},{A3,1}, {G2,1},{B2,1},{D3,1},{B2,1},
    {C3,1},{E3,1},{G3,1},{E3,1}, {A2,1},{C3,1},{E3,1},{C3,1},
};

/* ===================== DROP ZONE: steady and hypnotic =================== */

static const R4KStep DROP_LEAD[] = {
    {A4,4},{R,2},{C5,2}, {B4,4},{R,2},{A4,2},
    {G4,4},{R,2},{E4,2}, {G4,4},{R,2},{A4,2},
    {A4,4},{R,2},{E4,2}, {D4,4},{R,2},{C4,2},
};
static const R4KStep DROP_BASS[] = {
    {A2,2},{A2,2},{A2,2},{A2,2}, {C3,2},{C3,2},{C3,2},{C3,2},
    {B2,2},{B2,2},{B2,2},{B2,2}, {G2,2},{G2,2},{G2,2},{G2,2},
    {A2,2},{A2,2},{A2,2},{A2,2},
};
static const R4KStep DROP_LEAD2[] = {
    {A4,1},{C5,1},{E5,1},{C5,1}, {A4,1},{C5,1},{E5,1},{C5,1},
    {B4,1},{D5,1},{F5,1},{D5,1}, {B4,1},{D5,1},{F5,1},{D5,1},
    {G4,1},{B4,1},{D5,1},{B4,1}, {G4,1},{B4,1},{D5,1},{B4,1},
    {A4,1},{C5,1},{E5,1},{C5,1}, {A4,1},{C5,1},{E5,1},{C5,1},
    {E4,1},{G4,1},{B4,1},{G4,1}, {E4,1},{G4,1},{B4,1},{G4,1},
};
static const R4KStep DROP_BASS2[] = {
    {A2,1},{A2,1},{E3,1},{A2,1}, {A2,1},{A2,1},{E3,1},{A2,1},
    {C3,1},{C3,1},{G3,1},{C3,1}, {C3,1},{C3,1},{G3,1},{C3,1},
    {B2,1},{B2,1},{F3,1},{B2,1}, {B2,1},{B2,1},{F3,1},{B2,1},
    {G2,1},{G2,1},{D3,1},{G2,1}, {G2,1},{G2,1},{D3,1},{G2,1},
    {A2,1},{A2,1},{E3,1},{A2,1}, {A2,1},{A2,1},{E3,1},{A2,1},
};

/* ===================== CAPSULE CLASH: gentle and bouncy ================= */

static const R4KStep CAP_LEAD[] = {
    {E4,2},{G4,2},{C5,2},{R,2},{R,2},
    {B4,2},{G4,2},{E4,2},{R,2},{R,2},
    {F4,2},{A4,2},{D5,2},{R,2},{R,2},
    {C5,2},{A4,2},{F4,2},{R,2},{R,2},
};
static const R4KStep CAP_BASS[] = {
    {C3,2},{C3,2}, {G2,2},{G2,2}, {F3,2},{F3,2}, {D3,2},{D3,2},
    {C3,2},{C3,2}, {G2,2},{G2,2}, {F3,2},{F3,2}, {D3,2},{D3,2},
    {C3,2},{C3,2}, {G2,2},{G2,2},
};
static const R4KStep CAP_LEAD2[] = {
    {C5,1},{E5,1},{G5,1},{E5,1}, {C5,1},{E5,1},{G5,1},{E5,1},
    {B4,1},{D5,1},{G5,1},{D5,1}, {B4,1},{D5,1},{G5,1},{D5,1},
    {F4,1},{A4,1},{D5,1},{A4,1}, {F4,1},{A4,1},{D5,1},{A4,1},
    {C5,1},{E5,1},{G5,1},{E5,1}, {C5,1},{E5,1},{G5,1},{E5,1},
    {G4,1},{C5,1},{E5,1},{C5,1}, {G4,1},{C5,1},{E5,1},{C5,1},
};
static const R4KStep CAP_BASS2[] = {
    {C3,1},{G3,1},{C3,1},{G3,1}, {G2,1},{D3,1},{G2,1},{D3,1},
    {F3,1},{C4,1},{F3,1},{C4,1}, {D3,1},{A3,1},{D3,1},{A3,1},
    {C3,1},{G3,1},{C3,1},{G3,1}, {G2,1},{D3,1},{G2,1},{D3,1},
    {F3,1},{C4,1},{F3,1},{C4,1}, {D3,1},{A3,1},{D3,1},{A3,1},
    {C3,1},{G3,1},{C3,1},{G3,1}, {G2,1},{D3,1},{G2,1},{D3,1},
};

/* ===================== BRICK RUNNER: moving, not frantic ================ */

static const R4KStep RUN_LEAD[] = {
    {C5,2},{E5,2},{G5,2},{R,2},{R,2},
    {F5,2},{E5,2},{D5,2},{R,2},{R,2},
    {C5,2},{E5,2},{A5,2},{R,2},{R,2},
    {G5,2},{E5,2},{C5,2},{R,2},{R,2},
};
static const R4KStep RUN_BASS[] = {
    {C3,2},{C3,2}, {A2,2},{A2,2}, {F3,2},{F3,2}, {G2,2},{G2,2},
    {C3,2},{C3,2}, {A2,2},{A2,2}, {F3,2},{F3,2}, {G2,2},{G2,2},
    {C3,2},{C3,2}, {G2,2},{G2,2},
};
static const R4KStep RUN_LEAD2[] = {
    {C5,1},{E5,1},{G5,1},{C6,1}, {G5,1},{E5,1},{C5,1},{E5,1},
    {F5,1},{A5,1},{C6,1},{A5,1}, {F5,1},{D5,1},{A4,1},{D5,1},
    {C5,1},{E5,1},{A5,1},{E5,1}, {C5,1},{A4,1},{E5,1},{A4,1},
    {G5,1},{E5,1},{C5,1},{G4,1}, {E5,1},{C5,1},{G4,1},{E4,1},
    {C5,1},{E5,1},{G5,1},{C6,1}, {G5,1},{E5,1},{C5,1},{R,2},
};
static const R4KStep RUN_BASS2[] = {
    {C3,1},{G3,1},{C3,1},{G3,1}, {A2,1},{E3,1},{A2,1},{E3,1},
    {F3,1},{C4,1},{F3,1},{C4,1}, {G2,1},{D3,1},{G2,1},{D3,1},
    {C3,1},{G3,1},{C3,1},{G3,1}, {A2,1},{E3,1},{A2,1},{E3,1},
    {F3,1},{C4,1},{F3,1},{C4,1}, {G2,1},{D3,1},{G2,1},{D3,1},
    {C3,1},{G3,1},{C3,1},{G3,1}, {A2,1},{E3,1},{A2,1},{E3,1},
};

/* ===================== BRICK RUNNER boss: darker and driving ========== */

static const R4KStep BOSS_LEAD[] = {
    {A4,2},{C5,2},{E5,2},{C5,2}, {A4,2},{E4,2},{A4,3},{R,1},
    {G4,2},{B4,2},{D5,2},{B4,2}, {G4,2},{D4,2},{G4,3},{R,1},
    {F4,2},{A4,2},{C5,2},{A4,2}, {E4,2},{G4,2},{E4,3},{R,1},
};
static const R4KStep BOSS_BASS[] = {
    {A2,2},{A2,2}, {A2,2},{E3,2}, {G2,2},{G2,2}, {G2,2},{D3,2},
    {F3,2},{F3,2}, {F3,2},{C4,2}, {E3,2},{E3,2}, {E3,2},{B2,2},
    {A2,2},{A2,2}, {A2,2},{E3,2}, {E3,2},{E3,2}, {E3,2},{B2,2},
};
static const R4KStep BOSS_LEAD2[] = {
    {A4,1},{C5,1},{E5,1},{A5,1}, {E5,1},{C5,1},{A4,1},{C5,1},
    {G4,1},{B4,1},{D5,1},{G5,1}, {D5,1},{B4,1},{G4,1},{B4,1},
    {F4,1},{A4,1},{C5,1},{F5,1}, {C5,1},{A4,1},{F4,1},{A4,1},
    {E4,1},{G4,1},{B4,1},{E5,1}, {B4,1},{G4,1},{E4,1},{R,2},
};
static const R4KStep BOSS_BASS2[] = {
    {A2,1},{E3,1},{A2,1},{E3,1}, {A2,1},{E3,1},{A2,1},{E3,1},
    {G2,1},{D3,1},{G2,1},{D3,1}, {G2,1},{D3,1},{G2,1},{D3,1},
    {F3,1},{C4,1},{F3,1},{C4,1}, {F3,1},{C4,1},{F3,1},{C4,1},
    {E3,1},{B2,1},{E3,1},{B2,1}, {E3,1},{B2,1},{E3,1},{R,2},
};

const R4KTune TUNE_MENU = {
    .lead = MENU_LEAD, .lead_len = (int)(sizeof MENU_LEAD / sizeof MENU_LEAD[0]),
    .bass = MENU_BASS, .bass_len = (int)(sizeof MENU_BASS / sizeof MENU_BASS[0]),
    .step_ms = 250, .lead_duty = 50,
    .lead2 = MENU_LEAD2, .lead2_len = (int)(sizeof MENU_LEAD2 / sizeof MENU_LEAD2[0]),
    .bass2 = MENU_BASS2, .bass2_len = (int)(sizeof MENU_BASS2 / sizeof MENU_BASS2[0]),
};

const R4KTune TUNE_DROP = {
    .lead = DROP_LEAD, .lead_len = (int)(sizeof DROP_LEAD / sizeof DROP_LEAD[0]),
    .bass = DROP_BASS, .bass_len = (int)(sizeof DROP_BASS / sizeof DROP_BASS[0]),
    .step_ms = 240, .lead_duty = 50,
    .lead2 = DROP_LEAD2, .lead2_len = (int)(sizeof DROP_LEAD2 / sizeof DROP_LEAD2[0]),
    .bass2 = DROP_BASS2, .bass2_len = (int)(sizeof DROP_BASS2 / sizeof DROP_BASS2[0]),
};

const R4KTune TUNE_CAPSULE = {
    .lead = CAP_LEAD, .lead_len = (int)(sizeof CAP_LEAD / sizeof CAP_LEAD[0]),
    .bass = CAP_BASS, .bass_len = (int)(sizeof CAP_BASS / sizeof CAP_BASS[0]),
    .step_ms = 245, .lead_duty = 50,
    .lead2 = CAP_LEAD2, .lead2_len = (int)(sizeof CAP_LEAD2 / sizeof CAP_LEAD2[0]),
    .bass2 = CAP_BASS2, .bass2_len = (int)(sizeof CAP_BASS2 / sizeof CAP_BASS2[0]),
};

const R4KTune TUNE_BOSS = {
    .lead = BOSS_LEAD, .lead_len = (int)(sizeof BOSS_LEAD / sizeof BOSS_LEAD[0]),
    .bass = BOSS_BASS, .bass_len = (int)(sizeof BOSS_BASS / sizeof BOSS_BASS[0]),
    .step_ms = 205, .lead_duty = 28,
    .lead2 = BOSS_LEAD2, .lead2_len = (int)(sizeof BOSS_LEAD2 / sizeof BOSS_LEAD2[0]),
    .bass2 = BOSS_BASS2, .bass2_len = (int)(sizeof BOSS_BASS2 / sizeof BOSS_BASS2[0]),
};

const R4KTune TUNE_RUNNER = {
    .lead = RUN_LEAD, .lead_len = (int)(sizeof RUN_LEAD / sizeof RUN_LEAD[0]),
    .bass = RUN_BASS, .bass_len = (int)(sizeof RUN_BASS / sizeof RUN_BASS[0]),
    .step_ms = 225, .lead_duty = 50,
    .lead2 = RUN_LEAD2, .lead2_len = (int)(sizeof RUN_LEAD2 / sizeof RUN_LEAD2[0]),
    .bass2 = RUN_BASS2, .bass2_len = (int)(sizeof RUN_BASS2 / sizeof RUN_BASS2[0]),
};
