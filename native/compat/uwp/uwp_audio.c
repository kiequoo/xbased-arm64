/*
 * xbased — the Xbox build's (XBASED_UWP) sound out: XAudio2 2.9.
 *
 * SDL3-uwp's WASAPI device never opens on the console (its activation waits
 * forever): the menu had no sounds, and a game's start stopped at its APU's
 * opening. XAudio2, the console's own way (the other ports' too), plays an
 * SDL_AudioStream here instead: the callers' stream as before (put, clear,
 * gain), its callback asked for more as SDL's device asks.
 *
 * One thread a stream makes the engine and its voices (COM's multithreaded
 * apartment of its own) and keeps a few buffers queued: an engine that
 * never comes up holds that thread alone, the run going on silent.
 */
#ifdef XBASED_UWP
#define COBJMACROS
#include "native/compat/uwp/uwp.h"

#include <SDL3/SDL.h>
#include <windows.h>
#include <xaudio2.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#define NBUF 3  /* buffers queued: three a stream's frames ahead */

typedef struct UA {
    IXAudio2VoiceCallback vcb;  /* first: the voice's callbacks find the rest */
    struct UA *next;
    SDL_AudioStream *st;
    SDL_AudioSpec spec;
    int buf_bytes;
    void (*cb)(void *, SDL_AudioStream *, int, int);
    void *user;
    SDL_Thread *th;
    SDL_AtomicInt paused, stop, up;  /* up: 1 playing, -1 failed, 0 coming up */
    HANDLE ev;
    uint8_t *bufs;
} UA;

static SDL_SpinLock g_lock;
static UA *g_all;

static void STDMETHODCALLTYPE vc_pass_start(IXAudio2VoiceCallback *t, UINT32 n)
{
    (void)t;
    (void)n;
}
static void STDMETHODCALLTYPE vc_none(IXAudio2VoiceCallback *t)
{
    (void)t;
}
static void STDMETHODCALLTYPE vc_buf(IXAudio2VoiceCallback *t, void *ctx)
{
    (void)t;
    (void)ctx;
}
static void STDMETHODCALLTYPE vc_buf_end(IXAudio2VoiceCallback *t, void *ctx)
{
    (void)ctx;
    SetEvent(((UA *)t)->ev);    /* a buffer free: the thread fills it */
}
static void STDMETHODCALLTYPE vc_error(IXAudio2VoiceCallback *t, void *ctx, HRESULT hr)
{
    (void)ctx;
    (void)hr;
    SetEvent(((UA *)t)->ev);
}
static IXAudio2VoiceCallbackVtbl g_vcb = {vc_pass_start, vc_none, vc_none, vc_buf, vc_buf_end, vc_buf, vc_error};

/* a buffer's worth from the stream (the callback asked first for what it
 * lacks), silence for what it hasn't */
static void fill(UA *a, uint8_t *b)
{
    const int need = a->buf_bytes;
    if (a->cb) {
        const int have = SDL_GetAudioStreamAvailable(a->st);
        if (have >= 0 && have < need) {
            a->cb(a->user, a->st, need - have, need);
        }
    }
    int got = SDL_GetAudioStreamData(a->st, b, need);
    if (got < 0) {
        got = 0;
    }
    if (got < need) {
        memset(b + got, 0, (size_t)(need - got));
    }
}

static int SDLCALL feed(void *arg)
{
    UA *a = arg;
    const bool com = SUCCEEDED(CoInitializeEx(NULL, COINIT_MULTITHREADED));
    IXAudio2 *xa = NULL;
    IXAudio2MasteringVoice *mv = NULL;
    IXAudio2SourceVoice *sv = NULL;
    /* (processor 0: 2.9's XAUDIO2_USE_DEFAULT_PROCESSOR) */
    HRESULT hr = XAudio2Create(&xa, 0, (XAUDIO2_PROCESSOR)0);
    if (SUCCEEDED(hr)) {
        hr = IXAudio2_CreateMasteringVoice(xa, &mv, XAUDIO2_DEFAULT_CHANNELS, XAUDIO2_DEFAULT_SAMPLERATE, 0, NULL, NULL,
                                           AudioCategory_GameEffects);
    }
    if (SUCCEEDED(hr)) {
        static const GUID pcm = {0x00000001, 0x0000, 0x0010, {0x80, 0x00, 0x00, 0xaa, 0x00, 0x38, 0x9b, 0x71}};
        static const GUID flt = {0x00000003, 0x0000, 0x0010, {0x80, 0x00, 0x00, 0xaa, 0x00, 0x38, 0x9b, 0x71}};
        const bool is_float = SDL_AUDIO_ISFLOAT(a->spec.format);
        const int bits = SDL_AUDIO_BITSIZE(a->spec.format);
        WAVEFORMATEXTENSIBLE f;
        memset(&f, 0, sizeof(f));
        f.Format.wFormatTag = WAVE_FORMAT_EXTENSIBLE;
        f.Format.nChannels = (WORD)a->spec.channels;
        f.Format.nSamplesPerSec = (DWORD)a->spec.freq;
        f.Format.wBitsPerSample = (WORD)bits;
        f.Format.nBlockAlign = (WORD)(a->spec.channels * bits / 8);
        f.Format.nAvgBytesPerSec = f.Format.nSamplesPerSec * f.Format.nBlockAlign;
        f.Format.cbSize = sizeof(f) - sizeof(WAVEFORMATEX);
        f.Samples.wValidBitsPerSample = (WORD)bits;
        /* SDL's channel orders are the wave's for these */
        f.dwChannelMask = a->spec.channels == 1 ? 0x4 : a->spec.channels == 6 ? 0x3f : a->spec.channels == 8 ? 0x63f : 0x3;
        f.SubFormat = is_float ? flt : pcm;
        hr = IXAudio2_CreateSourceVoice(xa, &sv, &f.Format, 0, XAUDIO2_DEFAULT_FREQ_RATIO, &a->vcb, NULL, NULL);
    }
    SDL_SetAtomicInt(&a->up, SUCCEEDED(hr) ? 1 : -1);
    if (SUCCEEDED(hr)) {
        bool running = false;
        int next = 0;
        while (!SDL_GetAtomicInt(&a->stop)) {
            const bool paused = SDL_GetAtomicInt(&a->paused) != 0;
            if (paused == running) {
                if (paused) {
                    IXAudio2SourceVoice_Stop(sv, 0, XAUDIO2_COMMIT_NOW);
                } else {
                    IXAudio2SourceVoice_Start(sv, 0, XAUDIO2_COMMIT_NOW);
                }
                running = !paused;
            }
            if (running) {
                XAUDIO2_VOICE_STATE vs;
                IXAudio2SourceVoice_GetState(sv, &vs, XAUDIO2_VOICE_NOSAMPLESPLAYED);
                /* the buffer at next went in NBUF submissions ago: free once
                 * fewer than NBUF are queued */
                for (UINT32 q = vs.BuffersQueued; q < NBUF; q++) {
                    uint8_t *b = a->bufs + (size_t)next * (size_t)a->buf_bytes;
                    fill(a, b);
                    XAUDIO2_BUFFER xb;
                    memset(&xb, 0, sizeof(xb));
                    xb.AudioBytes = (UINT32)a->buf_bytes;
                    xb.pAudioData = b;
                    if (FAILED(IXAudio2SourceVoice_SubmitSourceBuffer(sv, &xb, NULL))) {
                        break;
                    }
                    next = (next + 1) % NBUF;
                }
            }
            WaitForSingleObject(a->ev, running ? 50 : 20);
        }
    }
    if (sv) {
        IXAudio2SourceVoice_DestroyVoice(sv);
    }
    if (mv) {
        IXAudio2MasteringVoice_DestroyVoice(mv);
    }
    if (xa) {
        IXAudio2_Release(xa);
    }
    if (com) {
        CoUninitialize();
    }
    return 0;
}

SDL_AudioStream *uwp_audio_open(const SDL_AudioSpec *spec, int frames, void (*cb)(void *, SDL_AudioStream *, int, int),
                                void *user)
{
    SDL_AudioStream *st = SDL_CreateAudioStream(spec, spec);
    if (!st) {
        return NULL;
    }
    UA *a = calloc(1, sizeof(*a));
    if (frames <= 0) {
        frames = spec->freq / 100;   /* 10 ms */
    }
    a->vcb.lpVtbl = &g_vcb;
    a->st = st;
    a->spec = *spec;
    a->buf_bytes = frames * SDL_AUDIO_FRAMESIZE(*spec);
    a->cb = cb;
    a->user = user;
    a->bufs = calloc(NBUF, (size_t)a->buf_bytes);
    a->ev = CreateEventExW(NULL, NULL, 0, EVENT_ALL_ACCESS);
    SDL_SetAtomicInt(&a->paused, 1);    /* as SDL's: paused until resumed */
    a->th = SDL_CreateThread(feed, "snd.xaudio2", a);
    if (!a->th) {
        CloseHandle(a->ev);
        free(a->bufs);
        free(a);
        SDL_DestroyAudioStream(st);
        return NULL;
    }
    SDL_LockSpinlock(&g_lock);
    a->next = g_all;
    g_all = a;
    SDL_UnlockSpinlock(&g_lock);
    return st;
}

static UA *find(SDL_AudioStream *st, bool unlink)
{
    SDL_LockSpinlock(&g_lock);
    UA **p = &g_all;
    while (*p && (*p)->st != st) {
        p = &(*p)->next;
    }
    UA *a = *p;
    if (a && unlink) {
        *p = a->next;
    }
    SDL_UnlockSpinlock(&g_lock);
    return a;
}

void uwp_audio_pause(SDL_AudioStream *st, bool on)
{
    UA *a = find(st, false);
    if (a) {
        SDL_SetAtomicInt(&a->paused, on ? 1 : 0);
        SetEvent(a->ev);
    }
}

void uwp_audio_close(SDL_AudioStream *st)
{
    UA *a = find(st, true);
    if (!a) {
        return;
    }
    SDL_SetAtomicInt(&a->stop, 1);
    SetEvent(a->ev);
    if (SDL_GetAtomicInt(&a->up) == 0) {
        /* an engine still coming up (it may never): its thread left behind,
         * with what it uses */
        SDL_DetachThread(a->th);
        return;
    }
    SDL_WaitThread(a->th, NULL);
    CloseHandle(a->ev);
    SDL_DestroyAudioStream(a->st);
    free(a->bufs);
    free(a);
}
#endif
