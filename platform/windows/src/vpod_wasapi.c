/* WASAPI shared-mode stereo 16-bit PCM output with lock-free ring buffer. */
#include "vpod_wasapi.h"
#include <stdlib.h>
#include <string.h>

#ifdef _WIN32

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef COBJMACROS
#define COBJMACROS
#endif
#include <initguid.h>
#include <windows.h>
#include <mmdeviceapi.h>
#include <audioclient.h>
#include <math.h>

#define RING_FRAMES 16384u

struct VpodWasapi {
    IMMDeviceEnumerator *enumerator;
    IMMDevice           *device;
    IAudioClient        *client;
    IAudioRenderClient  *render;
    HANDLE               thread;
    HANDLE               stop_evt;
    uint32_t             rate_hz;
    uint32_t             pending_rate_hz;
    uint32_t             buf_frames;
    float                gain;
    float                host_gain;
    CRITICAL_SECTION     lock;
    int16_t              ring[RING_FRAMES * 2u];
    uint32_t             rpos;
    uint32_t             wpos;
    volatile LONG        running;
};

static uint32_t ring_used(const VpodWasapi *ctx) {
    return (ctx->wpos - ctx->rpos) % RING_FRAMES;
}

static int init_client(VpodWasapi *ctx, uint32_t rate_hz) {
    HRESULT hr;
    if (ctx->render) { IAudioRenderClient_Release(ctx->render); ctx->render = NULL; }
    if (ctx->client) { IAudioClient_Stop(ctx->client); IAudioClient_Release(ctx->client); ctx->client = NULL; }
    if (!ctx->device) {
        hr = IMMDeviceEnumerator_GetDefaultAudioEndpoint(
            ctx->enumerator, eRender, eConsole, &ctx->device);
        if (FAILED(hr)) return -1;
    }
    hr = IMMDevice_Activate(
        ctx->device, &IID_IAudioClient, CLSCTX_ALL, NULL, (void **)&ctx->client);
    if (FAILED(hr)) return -1;

    WAVEFORMATEX wfx;
    memset(&wfx, 0, sizeof wfx);
    wfx.wFormatTag      = WAVE_FORMAT_PCM;
    wfx.nChannels       = 2;
    wfx.nSamplesPerSec  = rate_hz ? rate_hz : 44100u;
    wfx.wBitsPerSample  = 16;
    wfx.nBlockAlign     = 4;
    wfx.nAvgBytesPerSec = wfx.nSamplesPerSec * 4u;

    /* 50 ms shared-mode buffer; AUTOCONVERTPCM adapts cleanly to device mixer rate */
    REFERENCE_TIME hns_dur = 500000;
    DWORD flags = AUDCLNT_STREAMFLAGS_AUTOCONVERTPCM | AUDCLNT_STREAMFLAGS_SRC_DEFAULT_QUALITY;
    hr = IAudioClient_Initialize(
        ctx->client, AUDCLNT_SHAREMODE_SHARED, flags, hns_dur, 0, &wfx, NULL);
    if (FAILED(hr)) {
        hr = IAudioClient_Initialize(
            ctx->client, AUDCLNT_SHAREMODE_SHARED, 0, hns_dur, 0, &wfx, NULL);
        if (FAILED(hr)) return -1;
    }
    hr = IAudioClient_GetBufferSize(ctx->client, &ctx->buf_frames);
    if (FAILED(hr)) return -1;
    hr = IAudioClient_GetService(
        ctx->client, &IID_IAudioRenderClient, (void **)&ctx->render);
    if (FAILED(hr)) return -1;
    ctx->rate_hz = wfx.nSamplesPerSec;
    return SUCCEEDED(IAudioClient_Start(ctx->client)) ? 0 : -1;
}

static DWORD WINAPI audio_thread_proc(LPVOID arg) {
    VpodWasapi *ctx = (VpodWasapi *)arg;
    CoInitializeEx(NULL, COINIT_MULTITHREADED);
    init_client(ctx, ctx->rate_hz);

    while (InterlockedCompareExchange(&ctx->running, 1, 1) == 1) {
        if (ctx->pending_rate_hz != 0 && ctx->pending_rate_hz != ctx->rate_hz) {
            uint32_t nr = ctx->pending_rate_hz;
            ctx->pending_rate_hz = 0;
            init_client(ctx, nr);
        }
        if (!ctx->client || !ctx->render) {
            if (WaitForSingleObject(ctx->stop_evt, 25) == WAIT_OBJECT_0) break;
            continue;
        }
        UINT32 pad = 0;
        if (FAILED(IAudioClient_GetCurrentPadding(ctx->client, &pad))) {
            Sleep(10);
            continue;
        }
        UINT32 avail = (ctx->buf_frames > pad) ? (ctx->buf_frames - pad) : 0;
        if (avail == 0) {
            if (WaitForSingleObject(ctx->stop_evt, 4) == WAIT_OBJECT_0) break;
            continue;
        }
        BYTE *dst = NULL;
        if (SUCCEEDED(IAudioRenderClient_GetBuffer(ctx->render, avail, &dst)) && dst) {
            int16_t *out = (int16_t *)dst;
            EnterCriticalSection(&ctx->lock);
            uint32_t used = ring_used(ctx);
            uint32_t copy = avail < used ? avail : used;
            float gain = ctx->gain * ctx->host_gain;
            for (uint32_t i = 0; i < copy; i++) {
                uint32_t idx = ((ctx->rpos + i) % RING_FRAMES) * 2u;
                int32_t l = (int32_t)((float)ctx->ring[idx] * gain);
                int32_t r = (int32_t)((float)ctx->ring[idx + 1u] * gain);
                if (l > 32767) l = 32767; else if (l < -32768) l = -32768;
                if (r > 32767) r = 32767; else if (r < -32768) r = -32768;
                out[i * 2u]      = (int16_t)l;
                out[i * 2u + 1u] = (int16_t)r;
            }
            ctx->rpos = (ctx->rpos + copy) % RING_FRAMES;
            LeaveCriticalSection(&ctx->lock);
            if (copy < avail) {
                memset(out + copy * 2u, 0, (size_t)(avail - copy) * 4u);
            }
            IAudioRenderClient_ReleaseBuffer(ctx->render, avail, 0);
        }
        if (WaitForSingleObject(ctx->stop_evt, 4) == WAIT_OBJECT_0) break;
    }

    if (ctx->render) { IAudioRenderClient_Release(ctx->render); ctx->render = NULL; }
    if (ctx->client) { IAudioClient_Stop(ctx->client); IAudioClient_Release(ctx->client); ctx->client = NULL; }
    if (ctx->device) { IMMDevice_Release(ctx->device); ctx->device = NULL; }
    if (ctx->enumerator) { IMMDeviceEnumerator_Release(ctx->enumerator); ctx->enumerator = NULL; }
    CoUninitialize();
    return 0;
}

VpodWasapi *vpod_wasapi_open(uint32_t sample_rate_hz) {
    VpodWasapi *ctx = (VpodWasapi *)calloc(1, sizeof *ctx);
    if (!ctx) return NULL;
    ctx->rate_hz = (sample_rate_hz >= 8000u && sample_rate_hz <= 96000u) ? sample_rate_hz : 44100u;
    ctx->gain = 1.0f;
    ctx->host_gain = 1.0f;
    InitializeCriticalSection(&ctx->lock);
    ctx->stop_evt = CreateEventA(NULL, TRUE, FALSE, NULL);
    CoInitializeEx(NULL, COINIT_MULTITHREADED);
    if (FAILED(CoCreateInstance(&CLSID_MMDeviceEnumerator, NULL, CLSCTX_ALL,
                                &IID_IMMDeviceEnumerator, (void **)&ctx->enumerator))) {
        CloseHandle(ctx->stop_evt);
        DeleteCriticalSection(&ctx->lock);
        free(ctx);
        return NULL;
    }
    InterlockedExchange(&ctx->running, 1);
    ctx->thread = CreateThread(NULL, 0, audio_thread_proc, ctx, 0, NULL);
    return ctx;
}

void vpod_wasapi_set_rate(VpodWasapi *ctx, uint32_t sample_rate_hz) {
    if (!ctx || sample_rate_hz < 8000u || sample_rate_hz > 96000u) return;
    ctx->pending_rate_hz = sample_rate_hz;
}

void vpod_wasapi_set_volume(VpodWasapi *ctx, uint32_t packed_cb) {
    if (!ctx) return;
    uint32_t left_cb = packed_cb & 0xffffu;
    if (left_cb == 0xffffu) {
        ctx->gain = 0.0f;
    } else {
        float db = -((float)left_cb / 10.0f);
        ctx->gain = powf(10.0f, db / 20.0f);
    }
}

void vpod_wasapi_set_host_volume(VpodWasapi *ctx, float gain) {
    if (!ctx) return;
    if (gain < 0.0f) gain = 0.0f;
    if (gain > 1.0f) gain = 1.0f;
    ctx->host_gain = gain;
}

void vpod_wasapi_write(VpodWasapi *ctx, const int16_t *stereo_pcm, uint32_t frames) {
    if (!ctx || !stereo_pcm || frames == 0) return;
    EnterCriticalSection(&ctx->lock);
    for (uint32_t i = 0; i < frames; i++) {
        uint32_t next = (ctx->wpos + 1u) % RING_FRAMES;
        if (next == ctx->rpos) ctx->rpos = (ctx->rpos + 1u) % RING_FRAMES;
        ctx->ring[ctx->wpos * 2u]      = stereo_pcm[i * 2u];
        ctx->ring[ctx->wpos * 2u + 1u] = stereo_pcm[i * 2u + 1u];
        ctx->wpos = next;
    }
    LeaveCriticalSection(&ctx->lock);
}

void vpod_wasapi_close(VpodWasapi *ctx) {
    if (!ctx) return;
    InterlockedExchange(&ctx->running, 0);
    if (ctx->stop_evt) SetEvent(ctx->stop_evt);
    if (ctx->thread) {
        WaitForSingleObject(ctx->thread, 2000);
        CloseHandle(ctx->thread);
    }
    if (ctx->stop_evt) CloseHandle(ctx->stop_evt);
    DeleteCriticalSection(&ctx->lock);
    free(ctx);
}

#else

/* Non-Windows syntax-check stub */
struct VpodWasapi { uint32_t rate_hz; };
VpodWasapi *vpod_wasapi_open(uint32_t rate) { (void)rate; return NULL; }
void vpod_wasapi_set_rate(VpodWasapi *ctx, uint32_t rate) { (void)ctx; (void)rate; }
void vpod_wasapi_set_volume(VpodWasapi *ctx, uint32_t cb) { (void)ctx; (void)cb; }
void vpod_wasapi_set_host_volume(VpodWasapi *ctx, float gain) { (void)ctx; (void)gain; }
void vpod_wasapi_write(VpodWasapi *ctx, const int16_t *p, uint32_t n) { (void)ctx; (void)p; (void)n; }
void vpod_wasapi_close(VpodWasapi *ctx) { (void)ctx; }

#endif /* _WIN32 */
