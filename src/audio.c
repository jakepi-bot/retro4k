/* audio.c — original chiptune sound. No sample files, no codecs: every sound
 * effect and every note of music is synthesised at runtime.
 *
 * The music is a small sequencer: each tune has a lead and a bass line of
 * (midi note, length) steps, and the audio callback walks them. Nothing is
 * allocated in the callback.
 */
#include "r4k.h"
#include <SDL2/SDL.h>
#include <stdio.h>
#include <string.h>
#include <math.h>

#define SR        48000
#define MAX_VOICE 8
#define MUS_CH    2          /* 0 = lead, 1 = bass */

typedef struct {
    float phase;
    float step;
    int   samples;
    int   total;
    float vol;
    float duty;
} Voice;

typedef struct {
    const R4KStep *sec[2];   /* 0 = calm, 1 = busy */
    int   len[2];
    int   section;           /* which one is playing now  */
    int   want;              /* which one should be       */
    int   idx;
    int   remain;            /* samples left in the current step */
    int   total;             /* length of the current step       */
    float phase;
    float inc;
    float duty;
    float vol;
    bool  sounding;
} MusCh;

static Voice   g_voice[MAX_VOICE];
static MusCh   g_mus[MUS_CH];
static int     g_step_samples = 6000;
static bool    g_music_on  = true;
static int     g_music_vol = 45;
static int     g_sfx_vol   = 85;
static bool    g_have_tune;
static SDL_mutex *g_lock;
static SDL_AudioDeviceID g_dev;
static int     g_enabled;

static float midi_hz(int n) { return 440.0f * powf(2.0f, (n - 69) / 12.0f); }

static void mus_advance(MusCh *m)
{
    /* change section only on a step boundary, never mid-note */
    if (m->section != m->want && m->len[m->want] > 0) {
        m->section = m->want;
        m->idx = 0;
    }
    const R4KStep *steps = m->sec[m->section];
    int n = m->len[m->section];
    if (!steps || n <= 0) { m->sounding = false; m->remain = 1; return; }

    const R4KStep *s = &steps[m->idx];
    int len = s->len > 0 ? s->len : 1;
    m->total = m->remain = len * g_step_samples;
    if (s->note > 0) {
        m->inc = midi_hz(s->note) / (float)SR;
        m->sounding = true;
    } else {
        m->sounding = false;      /* a rest still consumes its time */
    }
    m->idx++;
    if (m->idx >= n) m->idx = 0;
}

static void audio_cb(void *ud, Uint8 *stream, int len)
{
    (void)ud;
    Sint16 *out = (Sint16 *)stream;
    int frames = len / (int)sizeof(Sint16);
    memset(stream, 0, (size_t)len);
    if (!g_lock) return;

    SDL_LockMutex(g_lock);
    const float musgain = (float)g_music_vol / 100.0f;

    for (int i = 0; i < frames; i++) {
        float mix = 0.0f;

        for (int v = 0; v < MAX_VOICE; v++) {
            Voice *vo = &g_voice[v];
            if (vo->samples <= 0) continue;
            float s = (vo->phase < vo->duty) ? 1.0f : -1.0f;
            int elapsed = vo->total - vo->samples;
            float env = 1.0f;
            if (elapsed < 64) env = (float)elapsed / 64.0f;
            if (vo->samples < 256) env *= (float)vo->samples / 256.0f;
            mix += s * vo->vol * env;
            vo->phase += vo->step;
            if (vo->phase >= 1.0f) vo->phase -= 1.0f;
            vo->samples--;
        }

        if (g_have_tune && g_music_on) {
            for (int c = 0; c < MUS_CH; c++) {
                MusCh *m = &g_mus[c];
                if (m->remain <= 0) mus_advance(m);
                if (m->sounding && m->remain > 0) {
                    float s = (m->phase < m->duty) ? 1.0f : -1.0f;
                    float env = 1.0f;
                    int elapsed = m->total - m->remain;
                    if (elapsed < 90) env = (float)elapsed / 90.0f;
                    /* plucky decay so repeated notes do not smear together */
                    env *= 0.45f + 0.55f * ((float)m->remain / (float)(m->total ? m->total : 1));
                    if (m->remain < 160) env *= (float)m->remain / 160.0f;
                    mix += s * m->vol * env * musgain;
                    m->phase += m->inc;
                    if (m->phase >= 1.0f) m->phase -= 1.0f;
                }
                m->remain--;
            }
        }

        if (mix > 1.0f) mix = 1.0f;
        if (mix < -1.0f) mix = -1.0f;
        out[i] = (Sint16)(mix * 9000.0f);
    }
    SDL_UnlockMutex(g_lock);
}

void r4k_audio_init(void)
{
    if (SDL_InitSubSystem(SDL_INIT_AUDIO) != 0) return;
    SDL_AudioSpec want, have;
    memset(&want, 0, sizeof want);
    want.freq = SR;
    want.format = AUDIO_S16SYS;
    want.channels = 1;
    want.samples = 1024;
    want.callback = audio_cb;
    g_dev = SDL_OpenAudioDevice(NULL, 0, &want, &have, 0);
    if (!g_dev) return;
    g_lock = SDL_CreateMutex();
    if (!g_lock) { SDL_CloseAudioDevice(g_dev); g_dev = 0; return; }
    SDL_PauseAudioDevice(g_dev, 0);
    g_enabled = 1;
}

void r4k_audio_shutdown(void)
{
    if (g_dev) { SDL_CloseAudioDevice(g_dev); g_dev = 0; }
    if (g_lock) { SDL_DestroyMutex(g_lock); g_lock = NULL; }
    g_enabled = 0;
}

void r4k_sfx(int freq_hz, int ms, int vol_pct)
{
    if (!g_enabled || !g_lock || freq_hz <= 0 || ms <= 0) return;
    SDL_LockMutex(g_lock);
    int slot = -1;
    for (int i = 0; i < MAX_VOICE; i++)
        if (g_voice[i].samples <= 0) { slot = i; break; }
    if (slot < 0) slot = 0;
    Voice *vo = &g_voice[slot];
    vo->phase = 0.0f;
    vo->step = (float)freq_hz / (float)SR;
    vo->total = vo->samples = (SR * ms) / 1000;
    vo->vol = ((float)vol_pct / 100.0f) * ((float)g_sfx_vol / 100.0f);
    vo->duty = 0.5f;
    SDL_UnlockMutex(g_lock);
}

void r4k_jingle(const int *freqs, const int *durs, int n)
{
    for (int i = 0; i < n; i++) {
        r4k_sfx(freqs[i], durs[i], 40);
        SDL_Delay((Uint32)durs[i]);
    }
}

/* ------------------------------------------------------------------ music */

void r4k_music_play(const R4KTune *t)
{
    if (!g_lock) return;
    SDL_LockMutex(g_lock);
    memset(g_mus, 0, sizeof g_mus);
    if (t && t->lead_len > 0) {
        g_step_samples = (SR * (t->step_ms > 0 ? t->step_ms : 200)) / 1000;

        g_mus[0].sec[0] = t->lead;       g_mus[0].len[0] = t->lead_len;
        g_mus[0].sec[1] = t->lead2;      g_mus[0].len[1] = t->lead2_len;
        g_mus[0].duty   = (t->lead_duty ? t->lead_duty : 50) / 100.0f;
        g_mus[0].vol    = 0.26f;

        g_mus[1].sec[0] = t->bass;       g_mus[1].len[0] = t->bass_len;
        g_mus[1].sec[1] = t->bass2;      g_mus[1].len[1] = t->bass2_len;
        g_mus[1].duty   = 0.5f;
        g_mus[1].vol    = 0.34f;

        for (int i = 0; i < MUS_CH; i++) {
            g_mus[i].section = 0;
            g_mus[i].want = 0;
            g_mus[i].idx = 0;
            g_mus[i].remain = 0;
        }
        g_have_tune = true;
    } else {
        g_have_tune = false;
    }
    SDL_UnlockMutex(g_lock);
}

void r4k_music_intensity(int busy)
{
    if (!g_lock) return;
    SDL_LockMutex(g_lock);
    for (int i = 0; i < MUS_CH; i++)
        g_mus[i].want = (busy && g_mus[i].len[1] > 0) ? 1 : 0;
    SDL_UnlockMutex(g_lock);
}

void r4k_music_stop(void) { r4k_music_play(NULL); }

void r4k_set_music_enabled(bool on) { g_music_on = on; }
bool r4k_music_enabled(void)        { return g_music_on; }
void r4k_set_music_volume(int pct)  { g_music_vol = pct < 0 ? 0 : (pct > 100 ? 100 : pct); }
void r4k_set_sfx_volume(int pct)    { g_sfx_vol   = pct < 0 ? 0 : (pct > 100 ? 100 : pct); }
int  r4k_music_volume(void)         { return g_music_vol; }
int  r4k_sfx_volume(void)           { return g_sfx_vol; }

/* Render one second of the menu theme through the real callback and measure
 * it. Makes "we added music" something a test can actually check. */
int r4k_audio_selftest(char *out, size_t n)
{
    if (!g_lock) {
        g_lock = SDL_CreateMutex();     /* no device in headless mode */
        if (!g_lock) { snprintf(out, n, "no mutex"); return 1; }
    }
    g_music_on = true;
    r4k_music_play(&TUNE_MENU);

    enum { FR = SR };                   /* one second */
    static Sint16 buf[FR];
    audio_cb(NULL, (Uint8 *)buf, FR * (int)sizeof(Sint16));

    long long sum = 0;
    int nz = 0, peak = 0;
    for (int i = 0; i < FR; i++) {
        if (buf[i]) nz++;
        int a = buf[i] < 0 ? -buf[i] : buf[i];
        if (a > peak) peak = a;
        sum += (long long)buf[i] * buf[i];
    }
    double rms = sqrt((double)sum / (double)FR);
    snprintf(out, n, "samples=%d non-zero=%d peak=%d rms=%.1f", FR, nz, peak, rms);
    return (nz > FR / 4 && rms > 100.0) ? 0 : 1;
}
