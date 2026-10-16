/* audio.c — original square-wave sound. No sample files, no codecs: every
 * sound effect is synthesised from a frequency and a duration.
 */
#include "r4k.h"
#include <SDL2/SDL.h>
#include <string.h>
#include <math.h>

#define SR        48000
#define MAX_VOICE 8

typedef struct {
    float phase;     /* 0..1          */
    float step;      /* per sample    */
    int   samples;   /* remaining     */
    int   total;
    float vol;       /* 0..1          */
    float duty;      /* square duty   */
} Voice;

static Voice   g_voice[MAX_VOICE];
static SDL_mutex *g_lock;
static SDL_AudioDeviceID g_dev;
static int     g_enabled;

static void audio_cb(void *ud, Uint8 *stream, int len)
{
    (void)ud;
    Sint16 *out = (Sint16 *)stream;
    int frames = len / (int)sizeof(Sint16);
    memset(stream, 0, (size_t)len);
    if (!g_lock) return;
    SDL_LockMutex(g_lock);
    for (int i = 0; i < frames; i++) {
        float mix = 0.0f;
        for (int v = 0; v < MAX_VOICE; v++) {
            Voice *vo = &g_voice[v];
            if (vo->samples <= 0) continue;
            float s = (vo->phase < vo->duty) ? 1.0f : -1.0f;
            /* short attack/release so square waves do not click */
            int elapsed = vo->total - vo->samples;
            float env = 1.0f;
            if (elapsed < 64) env = (float)elapsed / 64.0f;
            if (vo->samples < 256) env = env * ((float)vo->samples / 256.0f);
            mix += s * vo->vol * env;
            vo->phase += vo->step;
            if (vo->phase >= 1.0f) vo->phase -= 1.0f;
            vo->samples--;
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
    for (int i = 0; i < MAX_VOICE; i++) {
        if (g_voice[i].samples <= 0) { slot = i; break; }
    }
    if (slot < 0) slot = 0; /* steal */
    Voice *vo = &g_voice[slot];
    vo->phase = 0.0f;
    vo->step = (float)freq_hz / (float)SR;
    vo->total = vo->samples = (SR * ms) / 1000;
    vo->vol = (float)vol_pct / 100.0f;
    vo->duty = 0.5f;
    SDL_UnlockMutex(g_lock);
}

/* Play a short melody; each note waits for the previous one by being queued
 * with an offset. We approximate by scheduling sequentially from the caller. */
void r4k_jingle(const int *freqs, const int *durs, int n)
{
    for (int i = 0; i < n; i++) {
        r4k_sfx(freqs[i], durs[i], 40);
        SDL_Delay((Uint32)durs[i]);
    }
}
