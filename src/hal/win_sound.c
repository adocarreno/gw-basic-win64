/* win_sound.c - the notes of PLAY, SOUND and BEEP: square waves through waveOut, which also keeps the queue. */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <mmsystem.h>
#include <stdlib.h>
#include <string.h>
#include "hal.h"

enum { RATE = 44100, QUEUE = 32, LOUD = 24, HIGHEST = 18000 };   /* notes above HIGHEST hertz cannot be heard */
static HWAVEOUT dev;
static WAVEHDR *notes[QUEUE];
static unsigned put, get;                   /* counters; the notes in between are waiting or sound */
static double phase, end;                   /* when the last note ends, in seconds */

static double now(void) {
    LARGE_INTEGER t, hz;
    QueryPerformanceFrequency(&hz);
    QueryPerformanceCounter(&t);
    return (double)t.QuadPart / (double)hz.QuadPart;
}
static void collect(void) {
    while (get != put && notes[get % QUEUE]->dwFlags & WHDR_DONE) {
        WAVEHDR *h = notes[get++ % QUEUE];
        waveOutUnprepareHeader(dev, h, sizeof *h);
        free(h);
    }
}
void hal_quiet(void) {
    if (!dev) return;
    waveOutReset(dev);
    collect();
    end = 0;
}
bool hal_note(bool back, int hz, int time) {
    static bool tried;
    if (!hal_screen()) return true;         /* no sound when the output goes to a file */
    if (!tried) {
        WAVEFORMATEX f = {.wFormatTag = WAVE_FORMAT_PCM, .nChannels = 1, .nSamplesPerSec = RATE, .nAvgBytesPerSec = RATE,
                          .nBlockAlign = 1, .wBitsPerSample = 8};
        tried = true;
        if (waveOutOpen(&dev, WAVE_MAPPER, &f, 0, 0, CALLBACK_NULL) != MMSYSERR_NOERROR) dev = 0;
    }
    double t = now();
    if (!back && end - t > 0.02) return false;      /* a little early, so that there is no gap */
    if (dev) {
        collect();
        if (put - get == QUEUE) return false;
        size_t n = (size_t)((double)time * RATE / 400);
        WAVEHDR *h = calloc(1, sizeof *h + n);
        if (!h) return true;
        uint8_t *b = (uint8_t *)(h + 1);
        if (hz && hz < HIGHEST) for (size_t i = 0; i < n; i++) {
            phase += (double)hz / RATE;
            phase -= (int)phase;
            b[i] = phase < 0.5 ? 128 + LOUD : 128 - LOUD;
        } else memset(b, 128, n);
        h->lpData = (LPSTR)b;
        h->dwBufferLength = (DWORD)n;
        if (waveOutPrepareHeader(dev, h, sizeof *h) != MMSYSERR_NOERROR || waveOutWrite(dev, h, sizeof *h) != MMSYSERR_NOERROR) free(h);
        else notes[put++ % QUEUE] = h;
    } else if (end - t > QUEUE * 0.25) return false;                /* no device: take the time anyway */
    end = (end > t ? end : t) + time / 400.0;
    return true;
}
