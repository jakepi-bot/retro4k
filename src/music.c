/* music.c — the four tunes, written as note tables.
 *
 * Notes are MIDI numbers (0 = rest) and `len` is in steps. Lead and bass loop
 * independently, so they can have different lengths as long as the phrase
 * lines up. Every melody here is original.
 */
#include "r4k.h"

/* handy note names (MIDI) */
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
#define D6 86
#define E6 88
#define R   0

/* ---- launch screen: warm and welcoming -------------------------------- */
static const R4KStep MENU_LEAD[] = {
    {E5,1},{G5,1},{A5,1},{G5,1}, {E5,1},{D5,1},{E5,2},
    {C5,1},{D5,1},{E5,1},{D5,1}, {C5,1},{B4,1},{C5,2},
};
static const R4KStep MENU_BASS[] = {
    {C3,2},{C3,2}, {G2,2},{G2,2}, {A2,2},{A2,2}, {F3,2},{F3,2},
};

/* ---- DROP ZONE: steady, hypnotic, a bit relentless -------------------- */
static const R4KStep DROP_LEAD[] = {
    {A4,1},{A4,1},{C5,1},{A4,1}, {B4,1},{B4,1},{D5,1},{B4,1},
    {A4,1},{A4,1},{C5,1},{A4,1}, {G4,1},{G4,1},{B4,1},{G4,1},
};
static const R4KStep DROP_BASS[] = {
    {A2,2},{A2,2}, {C3,2},{C3,2}, {B2,2},{B2,2}, {G2,2},{G2,2},
};

/* ---- CAPSULE CLASH: bouncy and cheerful ------------------------------- */
static const R4KStep CAP_LEAD[] = {
    {E5,1},{G5,1},{C6,1},{G5,1}, {E5,1},{C5,1},{E5,2},
    {F5,1},{A5,1},{D6,1},{A5,1}, {F5,1},{D5,1},{F5,2},
};
static const R4KStep CAP_BASS[] = {
    {C3,2},{C3,2}, {G2,2},{G2,2}, {F3,2},{F3,2}, {D3,2},{D3,2},
};

/* ---- BRICK RUNNER: bright and forward-moving -------------------------- */
static const R4KStep RUN_LEAD[] = {
    {C6,1},{B5,1},{A5,1},{B5,1}, {C6,1},{E6,1},{C6,1},{A5,1},
    {G5,1},{A5,1},{B5,1},{A5,1}, {G5,1},{E5,1},{C5,2},
};
static const R4KStep RUN_BASS[] = {
    {C3,2},{C3,2}, {A2,2},{A2,2}, {G2,2},{G2,2}, {C3,2},{C3,2},
};

const R4KTune TUNE_MENU = {
    .lead = MENU_LEAD, .lead_len = (int)(sizeof MENU_LEAD / sizeof MENU_LEAD[0]),
    .bass = MENU_BASS, .bass_len = (int)(sizeof MENU_BASS / sizeof MENU_BASS[0]),
    .step_ms = 140, .lead_duty = 25,
};

const R4KTune TUNE_DROP = {
    .lead = DROP_LEAD, .lead_len = (int)(sizeof DROP_LEAD / sizeof DROP_LEAD[0]),
    .bass = DROP_BASS, .bass_len = (int)(sizeof DROP_BASS / sizeof DROP_BASS[0]),
    .step_ms = 118, .lead_duty = 12,
};

const R4KTune TUNE_CAPSULE = {
    .lead = CAP_LEAD, .lead_len = (int)(sizeof CAP_LEAD / sizeof CAP_LEAD[0]),
    .bass = CAP_BASS, .bass_len = (int)(sizeof CAP_BASS / sizeof CAP_BASS[0]),
    .step_ms = 145, .lead_duty = 25,
};

const R4KTune TUNE_RUNNER = {
    .lead = RUN_LEAD, .lead_len = (int)(sizeof RUN_LEAD / sizeof RUN_LEAD[0]),
    .bass = RUN_BASS, .bass_len = (int)(sizeof RUN_BASS / sizeof RUN_BASS[0]),
    .step_ms = 112, .lead_duty = 25,
};
