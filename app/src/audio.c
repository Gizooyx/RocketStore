/* RocketStore for PS4 - background music: "Space Cadet Training Montage" by Zane Little Music (CC0, OpenGameArt.org),
 * stored as raw 48 kHz mono 16-bit PCM in the package and looped with a short crossfade. GPL-3.0-or-later. */
#include "common.h"
#include <math.h>
#include <pthread.h>
#include <stdlib.h>
#include <orbis/AudioOut.h>

#define RATE 48000
#define GRAIN 256
#define XFADE (RATE / 4) /* 0.25 s crossfade at the loop point */

static int16_t* track; static size_t frames;
static volatile bool enabled = true;
static volatile float volume = 0.6f;
static float level;
static size_t pos;

bool audio_load(void) {
    uint8_t* d;
    size_t n = plat_read_file("/app0/assets/audio/space-cadet.pcm", &d);
    if (n < RATE * 2) { plat_log("music missing"); return false; }
    track = (int16_t*)d; frames = n / 2;
    plat_log("music: %.1f s", frames / (double)RATE);
    return true;
}

void audio_set_enabled(bool on) { enabled = on; }
bool audio_enabled(void) { return enabled; }
void audio_set_volume(int percent) { volume = percent / 100.0f; }

static void render(int16_t* buf, int n) {
    for (int i = 0; i < n; i++) {
        float goal = enabled ? volume : 0;
        level += (goal - level) * 0.0004f;
        float s = 0;
        if (track) {
            s = track[pos] / 32768.0f;
            size_t tail = frames - XFADE;
            if (pos >= tail) { /* fade the end out and the start in */
                float k = (pos - tail) / (float)XFADE;
                s = s * (1 - k) + track[pos - tail] / 32768.0f * k;
            }
            if (++pos >= frames) pos = XFADE;
        }
        int16_t v = (int16_t)(fmaxf(-1, fminf(1, s * level)) * 32000);
        buf[2 * i] = v; buf[2 * i + 1] = v;
    }
}

static void* run(void* arg) {
    (void)arg;
    int rc = sceAudioOutInit();
    /* like the toolchain sample: the system user id (0xFF) opens the main port reliably */
    int h = sceAudioOutOpen(0xFF, ORBIS_AUDIO_OUT_PORT_TYPE_MAIN, 0, GRAIN, RATE, ORBIS_AUDIO_OUT_PARAM_FORMAT_S16_STEREO);
    if (h <= 0) h = sceAudioOutOpen(plat_user_id(), ORBIS_AUDIO_OUT_PORT_TYPE_MAIN, 0, GRAIN, RATE, ORBIS_AUDIO_OUT_PARAM_FORMAT_S16_STEREO);
    plat_log("audio init 0x%08X, open 0x%08X", (unsigned)rc, (unsigned)h);
    if (h <= 0) return NULL;
    int16_t buf[GRAIN * 2];
    for (;;) {
        render(buf, GRAIN);
        sceAudioOutOutput(h, buf); /* blocks until the grain is played */
    }
    return NULL;
}

void audio_start(void) {
    pthread_t th;
    pthread_create(&th, NULL, run, NULL);
}
