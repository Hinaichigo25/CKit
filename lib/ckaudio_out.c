/* ckaudio_out.c - see ckaudio_out.h. The speakers are reached through WASAPI, used from C. */
#define __USE_MINGW_ANSI_STDIO 1
#define COBJMACROS
#include "ckaudio_out.h"

#include <stdlib.h>
#include <string.h>
#include <windows.h>
#include <audioclient.h>
#include <mmdeviceapi.h>

#include "ckthread.h"

#define DROP(x) ((x) ? (void)(x)->lpVtbl->Release(x) : (void)0)

struct ck_speakers {
    ck_speakers_use use;
    ck_thread *thread;
    HANDLE ready, tick;
    volatile LONG quit;
    bool opened;
    int rate;
    char *why;
};

/* ---- a thread that hands Windows the next few milliseconds whenever it asks ---- */
static const GUID enumerator_class = {0xbcde0395, 0xe52f, 0x467c, {0x8e, 0x3d, 0xc4, 0x57, 0x92, 0x91, 0x69, 0x2e}}, enumerator_id = {0xa95664d2, 0x9614, 0x4f35, {0xa7, 0x46, 0xde, 0x8d, 0xb6, 0x36, 0x17, 0xe6}};
static const GUID client_id = {0x1cb9ad4c, 0xdbfa, 0x4c32, {0xb1, 0x78, 0xc2, 0xf5, 0x68, 0xa7, 0x03, 0xb2}}, render_id = {0xf294acfc, 0x3146, 0x4483, {0xa7, 0xbf, 0xad, 0xdc, 0xa7, 0xc2, 0x60, 0xe2}};
static const GUID float_format = {0x00000003, 0x0000, 0x0010, {0x80, 0x00, 0x00, 0xaa, 0x00, 0x38, 0x9b, 0x71}};
typedef struct {
    IMMDeviceEnumerator *all;
    IAudioClient *client;
    IAudioRenderClient *out;
    wchar_t *id; /* of the speakers in use */
    UINT32 frames;
    int rate;
} speakers;
static void speakers_close(speakers *sp) {
    if (sp->client) IAudioClient_Stop(sp->client);
    DROP(sp->out), DROP(sp->client);
    if (sp->id) CoTaskMemFree(sp->id);
    sp->out = NULL, sp->client = NULL, sp->id = NULL;
}
/* The id of the speakers the user has chosen right now; caller frees with CoTaskMemFree. NULL if there are none. */
static wchar_t *chosen(speakers *sp, IMMDevice **device) {
    IMMDevice *d = NULL;
    wchar_t *id = NULL;
    if (SUCCEEDED(IMMDeviceEnumerator_GetDefaultAudioEndpoint(sp->all, eRender, eConsole, &d))) IMMDevice_GetId(d, &id);
    if (device) *device = d;
    else DROP(d);
    return id;
}
static HRESULT speakers_open(speakers *sp, HANDLE tick) {
    IMMDevice *device = NULL;
    WAVEFORMATEX *theirs = NULL;
    sp->id = chosen(sp, &device);
    HRESULT hr = device ? IMMDevice_Activate(device, &client_id, CLSCTX_ALL, NULL, (void **)&sp->client) : HRESULT_FROM_WIN32(ERROR_NOT_FOUND);
    if (SUCCEEDED(hr)) hr = IAudioClient_GetMixFormat(sp->client, &theirs);
    if (SUCCEEDED(hr)) { /* their rate, but stereo floats: Windows turns that into whatever the speakers take */
        WAVEFORMATEXTENSIBLE ours = {{WAVE_FORMAT_EXTENSIBLE, 2, theirs->nSamplesPerSec, theirs->nSamplesPerSec * 8, 8, 32, 22}, {32}, SPEAKER_FRONT_LEFT | SPEAKER_FRONT_RIGHT, float_format};
        sp->rate = (int)theirs->nSamplesPerSec;
        hr = IAudioClient_Initialize(sp->client, AUDCLNT_SHAREMODE_SHARED, AUDCLNT_STREAMFLAGS_EVENTCALLBACK | AUDCLNT_STREAMFLAGS_AUTOCONVERTPCM | AUDCLNT_STREAMFLAGS_SRC_DEFAULT_QUALITY, 300000, 0, &ours.Format, NULL);
    }
    if (SUCCEEDED(hr)) hr = IAudioClient_SetEventHandle(sp->client, tick);
    if (SUCCEEDED(hr)) hr = IAudioClient_GetBufferSize(sp->client, &sp->frames);
    if (SUCCEEDED(hr)) hr = IAudioClient_GetService(sp->client, &render_id, (void **)&sp->out);
    if (SUCCEEDED(hr)) hr = IAudioClient_Start(sp->client);
    if (theirs) CoTaskMemFree(theirs);
    DROP(device);
    if (FAILED(hr)) speakers_close(sp);
    return hr;
}
static void speakers_thread(void *ctx) {
    ck_speakers *a = ctx;
    speakers sp = {0};
    bool com = SUCCEEDED(CoInitializeEx(NULL, COINIT_MULTITHREADED));
    HRESULT hr = CoCreateInstance(&enumerator_class, NULL, CLSCTX_ALL, &enumerator_id, (void **)&sp.all);
    if (SUCCEEDED(hr)) hr = speakers_open(&sp, a->tick);
    if (FAILED(hr)) a->why = hr == HRESULT_FROM_WIN32(ERROR_NOT_FOUND) || (unsigned long)hr == 0x80070490ul ? ck_strdup("There are no speakers or headphones to play sound on") : ck_format("Can't use the speakers (Windows error 0x%08lX)", (unsigned long)hr);
    else a->rate = sp.rate, a->opened = true;
    SetEvent(a->ready);
    /* sound gets its turn before ordinary work, so that a busy PC does not make it stutter */
    HMODULE avrt = a->opened ? LoadLibraryW(L"avrt.dll") : NULL;
    HANDLE(WINAPI * favour)(const wchar_t *, DWORD *) = avrt ? (HANDLE(WINAPI *)(const wchar_t *, DWORD *))(void *)GetProcAddress(avrt, "AvSetMmThreadCharacteristicsW") : NULL;
    BOOL(WINAPI * unfavour)(HANDLE) = avrt ? (BOOL(WINAPI *)(HANDLE))(void *)GetProcAddress(avrt, "AvRevertMmThreadCharacteristics") : NULL;
    DWORD task = 0;
    HANDLE favoured = favour ? favour(L"Pro Audio", &task) : NULL;
    ULONGLONG looked = GetTickCount64();
    while (a->opened && !a->quit) {
        WaitForSingleObject(a->tick, sp.client ? 100 : 300);
        if (a->quit) break;
        UINT32 waiting = 0;
        BYTE *buf = NULL;
        if (sp.client) {
            hr = IAudioClient_GetCurrentPadding(sp.client, &waiting);
            UINT32 room = SUCCEEDED(hr) ? sp.frames - waiting : 0;
            if (SUCCEEDED(hr) && room) hr = IAudioRenderClient_GetBuffer(sp.out, room, &buf);
            if (SUCCEEDED(hr) && room) {
                a->use.render(a->use.ctx, (float *)(void *)buf, room);
                hr = IAudioRenderClient_ReleaseBuffer(sp.out, room, 0);
            }
            if (FAILED(hr)) speakers_close(&sp); /* unplugged, or switched off: look for others below */
        }
        ULONGLONG now = GetTickCount64();
        if (now - looked >= (sp.client ? 1000u : 300u)) { /* has the user chosen other speakers? */
            looked = now;
            wchar_t *id = chosen(&sp, NULL);
            bool other = id && (!sp.id || wcscmp(id, sp.id));
            if (id) CoTaskMemFree(id);
            if (other || !sp.client) {
                speakers_close(&sp);
                if (SUCCEEDED(speakers_open(&sp, a->tick))) a->use.rate(a->use.ctx, sp.rate);
            }
        }
    }
    if (favoured && unfavour) unfavour(favoured);
    speakers_close(&sp);
    DROP(sp.all);
    if (com) CoUninitialize();
}
ck_speakers *ck_speakers_open(ck_speakers_use use, int *rate) {
    ck_speakers *s = ck_calloc(1, sizeof *s);
    s->use = use;
    s->ready = CreateEventW(NULL, TRUE, FALSE, NULL), s->tick = CreateEventW(NULL, FALSE, FALSE, NULL);
    s->thread = ck_thread_start(speakers_thread, s, 0);
    WaitForSingleObject(s->ready, INFINITE);
    if (s->opened) {
        *rate = s->rate;
        return s;
    }
    char *why = ck_strdup(s->why ? s->why : "Can't use the speakers");
    ck_speakers_close(s);
    ck_fail("%s", why);
    free(why);
    return NULL;
}
void ck_speakers_close(ck_speakers *s) {
    if (!s) return;
    s->quit = 1, SetEvent(s->tick);
    ck_thread_join(s->thread);
    CloseHandle(s->ready), CloseHandle(s->tick);
    free(s->why), free(s);
}
