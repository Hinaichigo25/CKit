/* ckaudio.c - see ckaudio.h. Files are decoded by Media Foundation, used from C; WAV is read and written here,
   exactly; the mixer and the resampler are ours. The speakers are in ckaudio_out.c, because the Windows headers for
   them and the ones for decoding can't be included in one file with every MinGW. */
#define __USE_MINGW_ANSI_STDIO 1
#define COBJMACROS
#include "ckaudio.h"

#include <math.h>
#include <process.h>
#include <stdlib.h>
#include <string.h>
#include <windows.h>
#include <mfapi.h>
#include <mfidl.h>
#include <mfreadwrite.h>
#include <propsys.h>
#include <shlwapi.h>
#include <shobjidl.h>

#include "ckaudio_out.h"
#include "ckparallel.h"
#include "ckpath.h"
#include "ckthread.h"

#define PI 3.14159265358979323846
#define DROP(x) ((x) ? (void)(x)->lpVtbl->Release(x) : (void)0)
HRESULT WINAPI MFCreateMFByteStreamOnStream(IStream *stream, IMFByteStream **out); /* MinGW's headers leave it out */

/* ---- a sound in memory. In front of what the caller sees sits a count of who still needs it: a sound that is
        playing is kept by its voices, so freeing it meanwhile is safe. ---- */
typedef struct {
    LONG users;
    ck_sound s;
} boxed;
static boxed *box_of(const ck_sound *s) { return (boxed *)(void *)((char *)(uintptr_t)s - offsetof(boxed, s)); }
ck_sound *ck_sound_new(int rate, int channels, size_t frames) {
    if (rate < 1000 || rate > 768000 || channels < 1 || channels > 32) return ck_fail("A sound can't have %d frames a second and %d channels", rate, channels), NULL;
    boxed *b = frames < SIZE_MAX / 4 / (size_t)channels ? malloc(sizeof *b) : NULL;
    float *samples = b ? calloc(frames * (size_t)channels + 1, sizeof(float)) : NULL;
    if (!samples) return free(b), ck_fail("There is not enough memory for a sound of %.0f seconds", (double)frames / rate), NULL;
    *b = (boxed){1, {rate, channels, frames, samples}};
    return &b->s;
}
ck_sound *ck_sound_copy(const ck_sound *s) {
    ck_sound *c = ck_sound_new(s->rate, s->channels, s->frames);
    if (c) memcpy(c->samples, s->samples, s->frames * (size_t)s->channels * sizeof(float));
    return c;
}
void ck_sound_free(ck_sound *s) {
    if (s && !InterlockedDecrement(&box_of(s)->users)) free(s->samples), free(box_of(s));
}

/* ---- WAV, read and written here ---- */
static uint32_t le32(const uint8_t *p) { return p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24; }
static uint16_t le16(const uint8_t *p) { return (uint16_t)(p[0] | p[1] << 8); }
/* 1 a sound was made, 0 it is a WAV we can't read (ck_error says why), -1 it is no WAV or one in a coding of its own. */
static int wav_read(const uint8_t *d, size_t len, const char *name, ck_sound **out) {
    if (len < 12 || memcmp(d, "RIFF", 4) || memcmp(d + 8, "WAVE", 4)) return -1;
    int format = 0, channels = 0, bits = 0, align = 0;
    uint32_t rate = 0;
    for (size_t at = 12; at + 8 <= len;) {
        uint32_t size = le32(d + at + 4);
        const uint8_t *body = d + at + 8;
        size_t room = len - at - 8;
        if (!memcmp(d + at, "fmt ", 4) && size >= 16 && room >= 16) {
            format = le16(body), channels = le16(body + 2), rate = le32(body + 4), align = le16(body + 12), bits = le16(body + 14);
            if (format == 0xFFFE && size >= 26 && room >= 26) format = le16(body + 24); /* the long form: the real coding comes later */
        } else if (!memcmp(d + at, "data", 4)) {
            if (format != 1 && format != 3) return -1; /* packed in some way: Windows may know how */
            int bytes = bits / 8;
            bool ok = channels >= 1 && channels <= 32 && align == bytes * channels && (format == 1 ? bytes >= 1 && bytes <= 4 : bytes == 4 || bytes == 8);
            if (!ok) return ck_fail("Can't read %s: it says it has %d channels of %d bits, which can't be", name, channels, bits), 0;
            if (size > room) size = (uint32_t)room; /* a recording that was cut off: what is there */
            size_t frames = size / (size_t)align;
            ck_sound *s = ck_sound_new((int)rate, channels, frames);
            if (!s) return 0;
            float *o = s->samples;
            for (size_t i = 0, n = frames * (size_t)channels; i < n; i++, body += bytes) {
                if (format == 3) {
                    float f;
                    double g;
                    if (bytes == 4) memcpy(&f, body, 4), o[i] = f;
                    else memcpy(&g, body, 8), o[i] = (float)g;
                } else if (bytes == 1) o[i] = (float)(body[0] - 128) / 128.0f;
                else if (bytes == 2) o[i] = (float)(int16_t)le16(body) / 32768.0f;
                else if (bytes == 3) o[i] = (float)((int32_t)((uint32_t)body[0] << 8 | (uint32_t)body[1] << 16 | (uint32_t)body[2] << 24) >> 8) / 8388608.0f;
                else o[i] = (float)((double)(int32_t)le32(body) / 2147483648.0);
            }
            *out = s;
            return 1;
        }
        at += 8 + (size_t)size + (size & 1);
    }
    return ck_fail("Can't read %s: it is a WAV file without sound in it", name), 0;
}
static inline int16_t to16(float f) {
    float v = f * 32767.0f;
    return (int16_t)lrintf(v > 32767.0f ? 32767.0f : v < -32768.0f ? -32768.0f : v);
}
void *ck_sound_write_wav(const ck_sound *s, size_t *len) {
    size_t n = s->frames * (size_t)s->channels, data = n * 2;
    *len = 0;
    if (data > 0xFFFFFF00u) return ck_fail("The sound is too long for a WAV file, which holds 4 GB"), NULL;
    uint8_t *out = malloc(44 + data);
    if (!out) return ck_fail("There is not enough memory to write the sound"), NULL;
    uint32_t head[11] = {0x46464952, (uint32_t)(36 + data), 0x45564157, 0x20746d66, 16, 1u | (uint32_t)s->channels << 16, (uint32_t)s->rate, (uint32_t)(s->rate * s->channels * 2), (uint32_t)(s->channels * 2) | 16u << 16, 0x61746164, (uint32_t)data};
    memcpy(out, head, 44);
    int16_t *o = (int16_t *)(void *)(out + 44);
    for (size_t i = 0; i < n; i++) o[i] = to16(s->samples[i]);
    *len = 44 + data;
    return out;
}

/* ---- Windows' decoders ---- */
static bool fail_hr(HRESULT hr, const char *what, const char *name) {
    unsigned long code = (unsigned long)hr;
    if (code == 0xC00D36C4ul || code == 0xC00D5212ul || code == 0xC00D36B4ul || code == 0xC00D36E5ul) return ck_fail("%s %s: it is not a sound, or of a kind this PC has no reader for", what, name);
    if ((code & 0xFFFF0000ul) == 0x80070000ul) return ck_fail_code(code & 0xFFFF, "%s %s", what, name);
    return ck_fail("%s %s (Windows error 0x%08lX)", what, name, code);
}
/* Once for the program: COM's shared room is kept open, so that any thread may use it, and Media Foundation starts. */
static bool windows_ready(void) {
    static volatile LONG state; /* 0 not tried, 1 ready, 2 failed */
    static SRWLOCK lock = SRWLOCK_INIT;
    if (state == 1) return true;
    AcquireSRWLockExclusive(&lock);
    if (!state) {
        HMODULE combase = LoadLibraryW(L"combase.dll");
        HRESULT(WINAPI * keep_open)(void **) = combase ? (HRESULT(WINAPI *)(void **))(void *)GetProcAddress(combase, "CoIncrementMTAUsage") : NULL;
        void *cookie;
        if (keep_open) keep_open(&cookie);
        HRESULT hr = MFStartup(MF_VERSION, MFSTARTUP_LITE);
        if (FAILED(hr)) fail_hr(hr, "Can't use", "Windows' sound codecs");
        state = SUCCEEDED(hr) ? 1 : 2;
    } else if (state == 2) ck_fail("Can't use Windows' sound codecs");
    bool ok = state == 1;
    ReleaseSRWLockExclusive(&lock);
    return ok;
}
typedef struct {
    IMFSourceReader *r;
    int rate, channels, kbps;
    double seconds;
} source;
#define AUDIO ((DWORD)MF_SOURCE_READER_FIRST_AUDIO_STREAM)
static bool source_format(source *src) {
    IMFMediaType *is = NULL;
    UINT32 rate = 0, channels = 0;
    bool ok = SUCCEEDED(IMFSourceReader_GetCurrentMediaType(src->r, AUDIO, &is)) && SUCCEEDED(IMFMediaType_GetUINT32(is, &MF_MT_AUDIO_SAMPLES_PER_SECOND, &rate))
              && SUCCEEDED(IMFMediaType_GetUINT32(is, &MF_MT_AUDIO_NUM_CHANNELS, &channels)) && rate >= 1000 && channels >= 1 && channels <= 32;
    DROP(is);
    src->rate = (int)rate, src->channels = (int)channels;
    return ok;
}
/* Opens a file, or the bytes of one, to give floats. */
static bool source_open(source *src, const char *path, const void *data, size_t len) {
    const char *name = path ? path : "the sound";
    *src = (source){0};
    if (!windows_ready()) return false;
    if (path && ck_file_size(path) < 0) return ck_fail_code(ERROR_FILE_NOT_FOUND, "Can't read %s", path);
    HRESULT hr;
    if (path) {
        wchar_t *w = ck_wide_path(path);
        hr = MFCreateSourceReaderFromURL(w, NULL, &src->r);
        free(w);
    } else {
        IStream *stream = len <= 0x7FFFFFFFu ? SHCreateMemStream(data, (UINT)len) : NULL;
        IMFByteStream *bytes = NULL;
        hr = stream ? MFCreateMFByteStreamOnStream(stream, &bytes) : E_OUTOFMEMORY;
        if (SUCCEEDED(hr)) hr = MFCreateSourceReaderFromByteStream(bytes, NULL, &src->r);
        DROP(bytes), DROP(stream);
    }
    IMFMediaType *native = NULL, *want = NULL;
    if (SUCCEEDED(hr)) hr = IMFSourceReader_SetStreamSelection(src->r, (DWORD)MF_SOURCE_READER_ALL_STREAMS, FALSE);
    if (SUCCEEDED(hr)) hr = IMFSourceReader_SetStreamSelection(src->r, AUDIO, TRUE);
    if (SUCCEEDED(hr) && SUCCEEDED(IMFSourceReader_GetNativeMediaType(src->r, AUDIO, 0, &native))) {
        UINT32 bytes = 0;
        if (SUCCEEDED(IMFMediaType_GetUINT32(native, &MF_MT_AUDIO_AVG_BYTES_PER_SECOND, &bytes))) src->kbps = (int)((bytes * 8 + 500) / 1000);
    }
    if (SUCCEEDED(hr)) hr = MFCreateMediaType(&want);
    if (SUCCEEDED(hr)) hr = IMFMediaType_SetGUID(want, &MF_MT_MAJOR_TYPE, &MFMediaType_Audio);
    if (SUCCEEDED(hr)) hr = IMFMediaType_SetGUID(want, &MF_MT_SUBTYPE, &MFAudioFormat_Float);
    if (SUCCEEDED(hr)) hr = IMFSourceReader_SetCurrentMediaType(src->r, AUDIO, NULL, want);
    if (SUCCEEDED(hr) && !source_format(src)) hr = (HRESULT)0xC00D36B4ul;
    if (SUCCEEDED(hr)) {
        PROPVARIANT v;
        PropVariantInit(&v);
        if (SUCCEEDED(IMFSourceReader_GetPresentationAttribute(src->r, (DWORD)MF_SOURCE_READER_MEDIASOURCE, &MF_PD_DURATION, &v)) && v.vt == VT_UI8) src->seconds = (double)v.uhVal.QuadPart / 1e7;
        PropVariantClear(&v);
    }
    DROP(native), DROP(want);
    if (SUCCEEDED(hr)) return true;
    DROP(src->r), src->r = NULL;
    return fail_hr(hr, "Can't read", name);
}
/* The next piece: floats added to *buf, and where in the file it starts, in seconds. False at the end, or when
   something is wrong (then *failed). */
static bool source_next(source *src, float **buf, size_t *n, size_t *cap, bool *failed, double *starts) {
    for (;;) {
        IMFSample *sample = NULL;
        DWORD flags = 0;
        LONGLONG when = 0;
        HRESULT hr = IMFSourceReader_ReadSample(src->r, AUDIO, 0, NULL, &flags, &when, &sample);
        if (starts) *starts = (double)when / 1e7;
        if (FAILED(hr) || (flags & MF_SOURCE_READERF_ERROR)) {
            DROP(sample);
            *failed = true;
            return fail_hr(FAILED(hr) ? hr : (HRESULT)0xC00D36B4ul, "Can't read", "the sound: the file is damaged");
        }
        if (flags & MF_SOURCE_READERF_CURRENTMEDIATYPECHANGED) source_format(src);
        IMFMediaBuffer *mb = NULL;
        BYTE *bytes = NULL;
        DWORD len = 0;
        bool got = false;
        if (sample && SUCCEEDED(IMFSample_ConvertToContiguousBuffer(sample, &mb)) && SUCCEEDED(IMFMediaBuffer_Lock(mb, &bytes, NULL, &len))) {
            size_t count = len / sizeof(float);
            if (*n + count + 1 > *cap) *buf = ck_grow(*buf, cap, *n + count + 1, sizeof(float));
            memcpy(*buf + *n, bytes, count * sizeof(float));
            *n += count, got = count > 0;
            IMFMediaBuffer_Unlock(mb);
        }
        DROP(mb), DROP(sample);
        if (got) return true;
        if (flags & MF_SOURCE_READERF_ENDOFSTREAM) return false;
    }
}
static ck_sound *decode_all(const char *path, const void *data, size_t len) {
    source src;
    if (!source_open(&src, path, data, len)) return NULL;
    float *buf = NULL;
    size_t n = 0, cap = 0;
    bool failed = false;
    int rate = src.rate, channels = src.channels;
    if (src.seconds > 0) buf = ck_grow(buf, &cap, (size_t)(src.seconds * rate * channels) + 65536, sizeof(float));
    while (source_next(&src, &buf, &n, &cap, &failed, NULL)) {}
    DROP(src.r);
    ck_sound *s = failed ? NULL : ck_sound_new(rate, channels, 0);
    if (s) free(s->samples), s->samples = buf ? buf : calloc(1, sizeof(float)), s->frames = n / (size_t)channels, buf = NULL;
    free(buf);
    return s;
}
ck_sound *ck_sound_read(const void *data, size_t len) {
    ck_sound *s = NULL;
    int wav = wav_read(data, len, "the sound", &s);
    return wav >= 0 ? s : decode_all(NULL, data, len);
}
ck_sound *ck_sound_load(const char *path) {
    uint8_t head[12] = {0};
    FILE *f = ck_fopen(path, "rb");
    if (!f) return NULL;
    size_t got = fread(head, 1, sizeof head, f);
    fclose(f);
    if (got == 12 && !memcmp(head, "RIFF", 4) && !memcmp(head + 8, "WAVE", 4)) {
        size_t len;
        uint8_t *all = (uint8_t *)ck_read_file(path, &len);
        ck_sound *s = NULL;
        int wav = all ? wav_read(all, len, path, &s) : 0;
        free(all);
        if (wav >= 0) return s;
    }
    return decode_all(path, NULL, 0);
}
/* A text from the file's tags, as Explorer shows them. */
static void tag(IPropertyStore *store, const GUID *set, DWORD id, char *out, size_t cap) {
    PROPERTYKEY key = {*set, id};
    PROPVARIANT v;
    PropVariantInit(&v);
    const wchar_t *w = NULL;
    if (SUCCEEDED(IPropertyStore_GetValue(store, &key, &v))) w = v.vt == VT_LPWSTR ? v.pwszVal : v.vt == (VT_VECTOR | VT_LPWSTR) && v.calpwstr.cElems ? v.calpwstr.pElems[0] : NULL;
    char *text = w ? ck_narrow(w) : NULL;
    if (text) ck_copy(out, cap, text);
    free(text);
    PropVariantClear(&v);
}
bool ck_sound_look(const char *path, ck_sound_facts *out) {
    *out = (ck_sound_facts){0};
    source src;
    if (!source_open(&src, path, NULL, 0)) return false;
    out->seconds = src.seconds, out->rate = src.rate, out->channels = src.channels, out->kbps = src.kbps;
    DROP(src.r);
    static const GUID summary = {0xf29f85e0, 0x4ff9, 0x1068, {0xab, 0x91, 0x08, 0x00, 0x2b, 0x27, 0xb3, 0xd9}}, music = {0x56a3372e, 0xce9c, 0x11d2, {0x9f, 0x0e, 0x00, 0x60, 0x97, 0xc6, 0x86, 0xf6}};
    static const GUID store_id = {0x886d8eeb, 0x8cf2, 0x4446, {0x8d, 0x02, 0xcd, 0xba, 0x1d, 0xbd, 0xcf, 0x99}};
    char *full = ck_full_path(path);
    wchar_t *w = full ? ck_wide(full) : NULL;
    IPropertyStore *store = NULL;
    if (w && SUCCEEDED(SHGetPropertyStoreFromParsingName(w, NULL, GPS_DEFAULT, &store_id, (void **)&store))) {
        tag(store, &summary, 2, out->title, sizeof out->title), tag(store, &music, 2, out->artist, sizeof out->artist), tag(store, &music, 4, out->album, sizeof out->album);
        DROP(store);
    }
    free(full), free(w);
    return true;
}

/* ---- writing FLAC and M4A through Windows' encoders ---- */
static bool encode(const ck_sound *s, const wchar_t *wpath, const char *name, bool flac, int kbps) {
    if (!windows_ready()) return false;
    IMFSinkWriter *w = NULL;
    IMFMediaType *out = NULL, *in = NULL;
    DWORD stream = 0;
    UINT32 bits = flac ? 24 : 16, bytes = bits / 8, align = bytes * (UINT32)s->channels;
    static const int steps[] = {96, 128, 160, 192};
    int rate_of = 192;
    for (int i = 3; i >= 0; i--)
        if (kbps > 0 && kbps <= steps[i]) rate_of = steps[i];
    HRESULT hr = MFCreateSinkWriterFromURL(wpath, NULL, NULL, &w);
    if (SUCCEEDED(hr)) hr = MFCreateMediaType(&out);
    if (SUCCEEDED(hr)) hr = MFCreateMediaType(&in);
    if (SUCCEEDED(hr)) {
        IMFMediaType_SetGUID(out, &MF_MT_MAJOR_TYPE, &MFMediaType_Audio), IMFMediaType_SetGUID(out, &MF_MT_SUBTYPE, flac ? &MFAudioFormat_FLAC : &MFAudioFormat_AAC);
        IMFMediaType_SetUINT32(out, &MF_MT_AUDIO_BITS_PER_SAMPLE, bits), IMFMediaType_SetUINT32(out, &MF_MT_AUDIO_SAMPLES_PER_SECOND, (UINT32)s->rate);
        IMFMediaType_SetUINT32(out, &MF_MT_AUDIO_NUM_CHANNELS, (UINT32)s->channels);
        if (!flac) IMFMediaType_SetUINT32(out, &MF_MT_AUDIO_AVG_BYTES_PER_SECOND, (UINT32)(rate_of * 1000 / 8));
        IMFMediaType_SetGUID(in, &MF_MT_MAJOR_TYPE, &MFMediaType_Audio), IMFMediaType_SetGUID(in, &MF_MT_SUBTYPE, &MFAudioFormat_PCM);
        IMFMediaType_SetUINT32(in, &MF_MT_AUDIO_BITS_PER_SAMPLE, bits), IMFMediaType_SetUINT32(in, &MF_MT_AUDIO_SAMPLES_PER_SECOND, (UINT32)s->rate);
        IMFMediaType_SetUINT32(in, &MF_MT_AUDIO_NUM_CHANNELS, (UINT32)s->channels), IMFMediaType_SetUINT32(in, &MF_MT_AUDIO_BLOCK_ALIGNMENT, align);
        IMFMediaType_SetUINT32(in, &MF_MT_AUDIO_AVG_BYTES_PER_SECOND, align * (UINT32)s->rate), IMFMediaType_SetUINT32(in, &MF_MT_ALL_SAMPLES_INDEPENDENT, TRUE);
        hr = IMFSinkWriter_AddStream(w, out, &stream);
    }
    if (SUCCEEDED(hr)) hr = IMFSinkWriter_SetInputMediaType(w, stream, in, NULL);
    if (SUCCEEDED(hr)) hr = IMFSinkWriter_BeginWriting(w);
    for (size_t at = 0; SUCCEEDED(hr) && at < s->frames;) { /* a second at a time */
        size_t n = s->frames - at < (size_t)s->rate ? s->frames - at : (size_t)s->rate;
        IMFMediaBuffer *mb = NULL;
        IMFSample *sample = NULL;
        BYTE *d = NULL;
        hr = MFCreateMemoryBuffer((DWORD)(n * align), &mb);
        if (SUCCEEDED(hr)) hr = IMFMediaBuffer_Lock(mb, &d, NULL, NULL);
        if (SUCCEEDED(hr)) {
            const float *f = s->samples + at * (size_t)s->channels;
            for (size_t i = 0, count = n * (size_t)s->channels; i < count; i++, d += bytes) {
                if (!flac) {
                    int16_t v = to16(f[i]);
                    memcpy(d, &v, 2);
                } else {
                    double x = (double)f[i] * 8388607.0;
                    int32_t v = (int32_t)lrint(x > 8388607.0 ? 8388607.0 : x < -8388608.0 ? -8388608.0 : x);
                    d[0] = (BYTE)v, d[1] = (BYTE)(v >> 8), d[2] = (BYTE)(v >> 16);
                }
            }
            IMFMediaBuffer_Unlock(mb);
            hr = IMFMediaBuffer_SetCurrentLength(mb, (DWORD)(n * align));
        }
        if (SUCCEEDED(hr)) hr = MFCreateSample(&sample);
        if (SUCCEEDED(hr)) hr = IMFSample_AddBuffer(sample, mb);
        if (SUCCEEDED(hr)) hr = IMFSample_SetSampleTime(sample, (LONGLONG)((double)at * 1e7 / s->rate));
        if (SUCCEEDED(hr)) hr = IMFSample_SetSampleDuration(sample, (LONGLONG)((double)n * 1e7 / s->rate));
        if (SUCCEEDED(hr)) hr = IMFSinkWriter_WriteSample(w, stream, sample);
        DROP(sample), DROP(mb);
        at += n;
    }
    if (SUCCEEDED(hr)) hr = IMFSinkWriter_Finalize(w);
    DROP(in), DROP(out), DROP(w);
    return SUCCEEDED(hr) || fail_hr(hr, "Can't write", name);
}
bool ck_sound_save(const ck_sound *s, const char *path, int kbps) {
    const char *ext = ck_ext(path);
    bool wav = !ck_compare_nocase(ext, ".wav"), flac = !ck_compare_nocase(ext, ".flac"), m4a = !ck_compare_nocase(ext, ".m4a");
    if (!wav && !flac && !m4a) return ck_fail("Can't write %s: the name should end in .wav, .flac or .m4a", path);
    char *tmp = ck_format("%s.tmp%s", path, ext); /* the encoders go by the ending, so the unfinished file keeps it */
    wchar_t *wtmp = ck_wide_path(tmp);
    bool ok;
    if (wav) {
        size_t len;
        void *bytes = ck_sound_write_wav(s, &len);
        ok = bytes && ck_write_file(tmp, bytes, len);
        free(bytes);
    } else {
        /* AAC takes one or two channels at 44100 or 48000; FLAC up to eight channels */
        bool fits = flac ? s->channels <= 8 : s->channels <= 2 && (s->rate == 44100 || s->rate == 48000);
        ck_sound *fit = fits ? NULL : ck_sound_convert(s, flac || s->rate == 44100 ? s->rate : 48000, s->channels > 2 ? 2 : s->channels);
        ok = (fits || fit) && encode(fit ? fit : s, wtmp, path, flac, kbps);
        ck_sound_free(fit);
    }
    ok = ok && ck_move(tmp, path, true);
    if (!ok) {
        char *why = ck_strdup(ck_error()); /* removing what is left must not replace the reason */
        DeleteFileW(wtmp);
        ck_fail("%s", why);
        free(why);
    }
    free(tmp), free(wtmp);
    return ok;
}

/* ---- changing ---- */
/* Another number of channels: down to one is the average, up from one a copy on each; more than two down to two
   keeps left and right and adds the middle and the back ones, quieter. */
static ck_sound *rechannel(const ck_sound *s, int channels) {
    ck_sound *o = ck_sound_new(s->rate, channels, s->frames);
    if (!o) return NULL;
    int in = s->channels;
    const float *f = s->samples;
    float *d = o->samples;
    for (size_t i = 0; i < s->frames; i++, f += in, d += channels) {
        if (channels == 1) {
            float sum = 0;
            for (int c = 0; c < in; c++) sum += f[c];
            d[0] = sum / (float)in;
        } else if (in == 1)
            for (int c = 0; c < channels; c++) d[c] = f[0];
        else if (channels == 2 && in > 2) {
            float middle = 0.7071f * f[2], scale = in >= 6 ? 0.4142f : 0.5858f; /* so that all of them at full still fit */
            d[0] = (f[0] + middle + (in >= 6 ? 0.7071f * f[4] : 0)) * scale, d[1] = (f[1] + middle + (in >= 6 ? 0.7071f * f[5] : 0)) * scale;
        } else
            for (int c = 0; c < channels; c++) d[c] = c < in ? f[c] : 0;
    }
    return o;
}
/* Another rate, by weighing the samples around each new moment with a windowed sinc: what the new rate can't carry
   is taken out first, so nothing folds back as false tones. */
enum { CROSSINGS = 16, STEPS = 512 };
typedef struct {
    const ck_sound *in;
    ck_sound *out;
    double ratio, cut;
    const float *curve;
} rerate;
static void rerate_part(void *ctx, size_t from, size_t to) {
    const rerate *r = ctx;
    int ch = r->in->channels;
    double reach = CROSSINGS / r->cut;
    int64_t frames = (int64_t)r->in->frames;
    for (size_t i = from; i < to; i++) {
        double middle = (double)i / r->ratio;
        int64_t a = (int64_t)ceil(middle - reach), b = (int64_t)floor(middle + reach);
        double sum[32] = {0}, total = 0;
        for (int64_t j = a; j <= b; j++) {
            double x = fabs((double)j - middle) * r->cut * STEPS;
            int k = (int)x;
            double w = r->curve[k] + (r->curve[k + 1] - r->curve[k]) * (x - k);
            total += w;
            if (j < 0 || j >= frames) continue; /* silence outside */
            const float *f = r->in->samples + (size_t)j * (size_t)ch;
            for (int c = 0; c < ch; c++) sum[c] += w * f[c];
        }
        float *d = r->out->samples + i * (size_t)ch;
        for (int c = 0; c < ch; c++) d[c] = (float)(sum[c] / total);
    }
}
static ck_sound *rerated(const ck_sound *s, int rate) {
    double ratio = (double)rate / s->rate;
    ck_sound *o = ck_sound_new(rate, s->channels, (size_t)llrint((double)s->frames * ratio));
    if (!o) return NULL;
    float *curve = ck_alloc((CROSSINGS * STEPS + 2) * sizeof(float));
    for (int i = 0; i < CROSSINGS * STEPS + 2; i++) { /* sinc, fading out under a Blackman-Harris window */
        double x = (double)i / STEPS, t = x / CROSSINGS;
        double window = t >= 1 ? 0 : 0.35875 + 0.48829 * cos(PI * t) + 0.14128 * cos(2 * PI * t) + 0.01168 * cos(3 * PI * t);
        curve[i] = (float)((x < 1e-9 ? 1 : sin(PI * x) / (PI * x)) * window);
    }
    rerate r = {s, o, ratio, (ratio < 1 ? ratio : 1) * 0.95, curve};
    ck_parallel(o->frames, 4096, rerate_part, &r);
    free(curve);
    return o;
}
ck_sound *ck_sound_convert(const ck_sound *s, int rate, int channels) {
    if (rate == 0) rate = s->rate;
    if (channels == 0) channels = s->channels;
    if (rate < 1000 || rate > 768000 || channels < 1 || channels > 32) return ck_fail("A sound can't have %d frames a second and %d channels", rate, channels), NULL;
    /* fewer channels first, more channels last: the costly step then has less to do */
    ck_sound *a = channels < s->channels ? rechannel(s, channels) : NULL;
    if (channels < s->channels && !a) return NULL;
    const ck_sound *cur = a ? a : s;
    ck_sound *b = rate != cur->rate ? rerated(cur, rate) : NULL;
    if (rate != cur->rate && !b) return ck_sound_free(a), NULL;
    if (b) cur = b;
    ck_sound *c = channels != cur->channels ? rechannel(cur, channels) : cur == s ? ck_sound_copy(s) : NULL;
    ck_sound *out = c ? c : b ? b : a;
    if (out != a) ck_sound_free(a);
    if (out != b) ck_sound_free(b);
    return channels != cur->channels && !c ? NULL : out;
}
ck_sound *ck_sound_part(const ck_sound *s, double from, double seconds) {
    double a = from * s->rate, b = (from + seconds) * s->rate;
    if (a < 0) a = 0;
    if (b > (double)s->frames) b = (double)s->frames;
    if (!(b - a >= 1)) return ck_fail("The part to cut out lies outside the sound"), NULL;
    size_t first = (size_t)llrint(a), n = (size_t)llrint(b) - first;
    ck_sound *o = ck_sound_new(s->rate, s->channels, n);
    if (o) memcpy(o->samples, s->samples + first * (size_t)s->channels, n * (size_t)s->channels * sizeof(float));
    return o;
}
ck_sound *ck_sound_join(const ck_sound *a, const ck_sound *b) {
    ck_sound *fit = b->rate != a->rate || b->channels != a->channels ? ck_sound_convert(b, a->rate, a->channels) : NULL;
    if ((b->rate != a->rate || b->channels != a->channels) && !fit) return NULL;
    const ck_sound *second = fit ? fit : b;
    ck_sound *o = ck_sound_new(a->rate, a->channels, a->frames + second->frames);
    if (o) {
        size_t na = a->frames * (size_t)a->channels;
        memcpy(o->samples, a->samples, na * sizeof(float));
        memcpy(o->samples + na, second->samples, second->frames * (size_t)a->channels * sizeof(float));
    }
    ck_sound_free(fit);
    return o;
}
void ck_sound_gain(ck_sound *s, double factor) {
    float g = (float)factor;
    for (size_t i = 0, n = s->frames * (size_t)s->channels; i < n; i++) s->samples[i] *= g;
}
void ck_sound_fade(ck_sound *s, double in, double out) {
    size_t a = (size_t)(in > 0 ? in * s->rate : 0), b = (size_t)(out > 0 ? out * s->rate : 0);
    if (a > s->frames) a = s->frames;
    if (b > s->frames) b = s->frames;
    for (size_t i = 0; i < a; i++)
        for (int c = 0; c < s->channels; c++) s->samples[i * (size_t)s->channels + (size_t)c] *= (float)i / (float)a;
    for (size_t i = 0; i < b; i++)
        for (int c = 0; c < s->channels; c++) s->samples[(s->frames - 1 - i) * (size_t)s->channels + (size_t)c] *= (float)i / (float)b;
}
ck_sound *ck_sound_tone(double hz, double seconds, double volume) {
    ck_sound *s = ck_sound_new(48000, 1, (size_t)llrint((seconds > 0 ? seconds : 0) * 48000));
    if (!s) return NULL;
    for (size_t i = 0; i < s->frames; i++) s->samples[i] = (float)(volume * sin(2 * PI * hz * (double)i / 48000));
    double edge = seconds < 0.04 ? seconds / 4 : 0.01;
    ck_sound_fade(s, edge, edge);
    return s;
}
double ck_sound_peak(const ck_sound *s) {
    float most = 0;
    for (size_t i = 0, n = s->frames * (size_t)s->channels; i < n; i++) {
        float v = fabsf(s->samples[i]);
        if (v > most) most = v;
    }
    return most;
}
double ck_sound_rms(const ck_sound *s) {
    double sum = 0;
    size_t n = s->frames * (size_t)s->channels;
    for (size_t i = 0; i < n; i++) sum += (double)s->samples[i] * s->samples[i];
    return n ? sqrt(sum / (double)n) : 0;
}
void ck_sound_wave(const ck_sound *s, float *low, float *high, size_t n) {
    for (size_t col = 0; col < n; col++) {
        size_t a = (size_t)((double)col * (double)s->frames / (double)n), b = (size_t)((double)(col + 1) * (double)s->frames / (double)n);
        if (b <= a) b = a + 1;
        if (b > s->frames) b = s->frames;
        float lo = 0, hi = 0;
        if (a < b) lo = hi = s->samples[a * (size_t)s->channels];
        for (const float *f = s->samples + a * (size_t)s->channels, *end = s->samples + b * (size_t)s->channels; f < end; f++) {
            if (*f < lo) lo = *f;
            if (*f > hi) hi = *f;
        }
        low[col] = lo, high[col] = hi;
    }
}

/* ---- a file played as it is read: a thread of its own decodes about a second ahead into a ring ---- */
typedef struct {
    source src;
    float *ring;      /* cap frames of `channels`; frame number f sits at f % cap */
    size_t cap;
    int64_t first, n; /* the frames held: number `first` and the n after it. Numbers count from the start of the file */
    int rate, channels;
    double seconds;
    SRWLOCK lock;
    HANDLE wake;
    volatile LONG stop, serial;
    double seek; /* where the decoder is to go next; below 0: nowhere */
    bool ended, loop, broken;
    LONG *alive; /* the audio's count of such threads */
} stream;
static void stream_thread(void *ctx) {
    stream *st = ctx;
    float *piece = NULL;
    size_t n = 0, cap = 0, given = 0;
    double target = st->seek > 0 ? st->seek : -1; /* after a jump: the place that was asked for */
    LONG serial = st->serial;
    while (!st->stop) {
        AcquireSRWLockExclusive(&st->lock);
        double seek = st->seek;
        st->seek = -1;
        if (serial != st->serial) serial = st->serial, n = given = 0; /* what was decoded for the old place is of no use */
        /* hand over what is waiting, as far as there is room */
        size_t ch = (size_t)st->channels, frames = (n - given) / ch, room = st->cap - (size_t)st->n;
        if (frames > room) frames = room;
        for (size_t i = 0; i < frames; i++) memcpy(st->ring + (size_t)((st->first + st->n + (int64_t)i) % (int64_t)st->cap) * ch, piece + given + i * ch, ch * sizeof(float));
        st->n += (int64_t)frames, given += frames * ch;
        bool full = given < n, ended = st->ended;
        ReleaseSRWLockExclusive(&st->lock);
        if (seek >= 0) {
            PROPVARIANT to;
            PropVariantInit(&to);
            to.vt = VT_I8, to.hVal.QuadPart = (LONGLONG)(seek * 1e7);
            IMFSourceReader_SetCurrentPosition(st->src.r, &GUID_NULL, &to);
            n = given = 0, ended = false, target = seek;
            AcquireSRWLockExclusive(&st->lock);
            st->ended = false;
            ReleaseSRWLockExclusive(&st->lock);
            continue;
        }
        if (full || ended) {
            WaitForSingleObject(st->wake, 20);
            continue;
        }
        n = given = 0;
        bool failed = false;
        double starts = 0;
        bool more = source_next(&st->src, &piece, &n, &cap, &failed, &starts);
        if (more && target >= 0) { /* a decoder lands at or before the place asked for: what lies before it is left out */
            int64_t early = llrint((target - starts) * st->rate), frames = (int64_t)(n / (size_t)st->channels);
            if (early >= frames) {
                n = 0;
                continue;
            }
            if (early > 0) given = (size_t)early * (size_t)st->channels;
            target = -1;
        }
        if (!more) {
            target = -1;
            AcquireSRWLockExclusive(&st->lock);
            if (st->loop && !failed && st->first + st->n > 0) st->seek = 0; /* round again; the frame numbers go on counting */
            else st->ended = true, st->broken = failed;
            ReleaseSRWLockExclusive(&st->lock);
        }
    }
    DROP(st->src.r);
    CloseHandle(st->wake);
    LONG *alive = st->alive;
    free(piece), free(st->ring), free(st);
    InterlockedDecrement(alive);
}

static unsigned __stdcall stream_main(void *ctx) {
    stream_thread(ctx);
    return 0;
}

/* ---- the mixer ---- */
typedef struct {
    bool used, paused, loop, ending;
    uint32_t turn;        /* told apart from whoever had this place before */
    boxed *sound;         /* or */
    stream *st;
    double at;            /* frames into the source; for a stream, counted from the start of the file and on through loops */
    double speed;
    float vol, vol_goal, vol_step; /* the step is for one frame of output */
    float fade, fade_goal, fade_step;
    float pan;
} voice;
struct ck_audio {
    ck_lock lock;
    voice *v;
    size_t n, cap;
    uint32_t turns;
    int rate;
    float master, master_now;
    bool silent;
    LONG streams;
    ck_speakers *out; /* NULL for a silent one */
};
/* One frame of a voice's source as left and right; false if it lies outside what there is. */
static inline bool frame_at(const voice *v, int64_t i, float out[2]) {
    const float *f;
    int ch;
    if (v->sound) {
        int64_t frames = (int64_t)v->sound->s.frames;
        if (v->loop && frames) i = ((i % frames) + frames) % frames;
        else if (i < 0 || i >= frames) return out[0] = out[1] = 0, false;
        ch = v->sound->s.channels, f = v->sound->s.samples + (size_t)i * (size_t)ch;
    } else {
        const stream *st = v->st;
        if (i < st->first || i >= st->first + st->n) return out[0] = out[1] = 0, false;
        ch = st->channels, f = st->ring + (size_t)(i % (int64_t)st->cap) * (size_t)ch;
    }
    out[0] = f[0], out[1] = ch > 1 ? f[1] : f[0];
    return true;
}
static void voice_end(ck_audio *a, voice *v) {
    if (v->sound) ck_sound_free(&v->sound->s);
    if (v->st) v->st->stop = 1, SetEvent(v->st->wake); /* its thread frees it */
    (void)a;
    *v = (voice){.turn = v->turn};
}
/* Adds `frames` frames of one voice to out. */
static void voice_mix(ck_audio *a, voice *v, float *out, size_t frames) {
    if (v->paused) return;
    stream *st = v->st;
    if (st) AcquireSRWLockShared(&st->lock);
    int src_rate = st ? st->rate : v->sound->s.rate;
    double step = v->speed * src_rate / a->rate, end = st ? 0 : (double)v->sound->s.frames;
    float left = v->pan > 0 ? 1 - v->pan : 1, right = v->pan < 0 ? 1 + v->pan : 1;
    bool done = false;
    for (size_t i = 0; i < frames; i++) {
        int64_t whole = (int64_t)floor(v->at);
        float t = (float)(v->at - (double)whole), p0[2], p1[2], p2[2], p3[2];
        if (!frame_at(v, whole, p1)) { /* past the end, or a stream that has nothing ready */
            if (!st) {
                done = true;
                break;
            }
            if (st->ended && whole >= st->first + st->n) done = true;
            break; /* not ready yet: silence, and it stays where it is */
        }
        float l, r;
        if (t == 0) l = p1[0], r = p1[1];
        else { /* between two frames: a curve through four of them */
            frame_at(v, whole - 1, p0);
            if (!frame_at(v, whole + 1, p2)) p2[0] = p1[0], p2[1] = p1[1];
            if (!frame_at(v, whole + 2, p3)) p3[0] = p2[0], p3[1] = p2[1];
            if (whole - 1 < 0 && !v->loop) p0[0] = p1[0], p0[1] = p1[1];
            float t2 = t * t, t3 = t2 * t;
            l = 0.5f * (2 * p1[0] + (p2[0] - p0[0]) * t + (2 * p0[0] - 5 * p1[0] + 4 * p2[0] - p3[0]) * t2 + (3 * p1[0] - p0[0] - 3 * p2[0] + p3[0]) * t3);
            r = 0.5f * (2 * p1[1] + (p2[1] - p0[1]) * t + (2 * p0[1] - 5 * p1[1] + 4 * p2[1] - p3[1]) * t2 + (3 * p1[1] - p0[1] - 3 * p2[1] + p3[1]) * t3);
        }
        float g = v->vol * v->fade;
        out[i * 2] += l * g * left, out[i * 2 + 1] += r * g * right;
        if (v->vol != v->vol_goal) v->vol = fabsf(v->vol_goal - v->vol) <= fabsf(v->vol_step) ? v->vol_goal : v->vol + v->vol_step;
        if (v->fade != v->fade_goal) v->fade = fabsf(v->fade_goal - v->fade) <= fabsf(v->fade_step) ? v->fade_goal : v->fade + v->fade_step;
        if (v->ending && v->fade <= 0) {
            done = true;
            break;
        }
        v->at += step;
        if (!st && v->at >= end) {
            if (v->loop && end > 0) v->at -= end;
            else {
                done = true;
                break;
            }
        }
    }
    if (st) {
        ReleaseSRWLockShared(&st->lock);
        AcquireSRWLockExclusive(&st->lock); /* what was played can go, but for the frame before, which the curve needs */
        int64_t keep = (int64_t)floor(v->at) - 1, drop = keep - st->first;
        if (drop > st->n) drop = st->n;
        if (drop > 0) st->first += drop, st->n -= drop;
        ReleaseSRWLockExclusive(&st->lock);
        SetEvent(st->wake);
    }
    if (done) voice_end(a, v);
}
/* The next frames of everything together, stereo. */
static void render(ck_audio *a, float *out, size_t frames) {
    memset(out, 0, frames * 2 * sizeof(float));
    ck_lock_take(&a->lock);
    for (size_t i = 0; i < a->n; i++)
        if (a->v[i].used) voice_mix(a, &a->v[i], out, frames);
    float goal = a->master, now = a->master_now, step = frames ? (goal - now) / (float)frames : 0;
    a->master_now = goal;
    ck_lock_give(&a->lock);
    for (size_t i = 0; i < frames; i++) { /* the volume glides to where it was set, and nothing leaves louder than full */
        now += step;
        float l = out[i * 2] * now, r = out[i * 2 + 1] * now;
        out[i * 2] = l > 1 ? 1 : l < -1 ? -1 : l, out[i * 2 + 1] = r > 1 ? 1 : r < -1 ? -1 : r;
    }
}
/* A silent output is in no hurry: it waits until the files being played have decoded what the next frames need, so
   that what it gives is the same every time, however busy the PC is. */
static void wait_for_files(ck_audio *a, size_t frames) {
    for (ULONGLONG started = GetTickCount64(); GetTickCount64() - started < 3000; Sleep(1)) {
        bool ready = true;
        ck_lock_take(&a->lock);
        for (size_t i = 0; i < a->n; i++) {
            const voice *v = &a->v[i];
            stream *st = v->used && !v->paused ? v->st : NULL;
            if (!st) continue;
            AcquireSRWLockShared(&st->lock);
            int64_t need = (int64_t)((double)frames * v->speed * st->rate / a->rate) + 4, have = st->first + st->n - (int64_t)floor(v->at);
            if (have < need && !st->ended) ready = false;
            ReleaseSRWLockShared(&st->lock);
        }
        ck_lock_give(&a->lock);
        if (ready) return;
    }
}
void ck_audio_render(ck_audio *a, float *out, size_t frames) {
    if (!a->silent) memset(out, 0, frames * 2 * sizeof(float));
    for (size_t done = 0; a->silent && done < frames;) { /* in pieces small enough for what a file holds ready */
        size_t n = frames - done < 256 ? frames - done : 256;
        wait_for_files(a, n);
        render(a, out + done * 2, n);
        done += n;
    }
}

/* ---- the speakers are in ckaudio_out.c: they ask for the next frames through these two ---- */
static void speakers_render(void *ctx, float *out, size_t frames) { render(ctx, out, frames); }
static void speakers_rate(void *ctx, int rate) {
    ck_audio *a = ctx;
    ck_lock_take(&a->lock);
    a->rate = rate;
    ck_lock_give(&a->lock);
}
ck_audio *ck_audio_open(const ck_audio_how *how) {
    ck_audio *a = ck_calloc(1, sizeof *a);
    a->master = a->master_now = 1, a->silent = how && how->silent, a->rate = how && how->rate ? how->rate : 48000;
    if (a->silent) {
        if (a->rate >= 1000 && a->rate <= 768000) return a;
        ck_fail("Sound can't have %d frames a second", a->rate);
        free(a);
        return NULL;
    }
    if (windows_ready()) a->out = ck_speakers_open((ck_speakers_use){speakers_render, speakers_rate, a}, &a->rate);
    if (a->out) return a;
    free(a);
    return NULL;
}
void ck_audio_close(ck_audio *a) {
    if (!a) return;
    ck_speakers_close(a->out); /* nobody asks for frames after this */
    for (size_t i = 0; i < a->n; i++)
        if (a->v[i].used) voice_end(a, &a->v[i]);
    while (a->streams) Sleep(1); /* the threads that read files end by themselves */
    free(a->v), free(a);
}
int ck_audio_rate(const ck_audio *a) { return a->rate; }
void ck_audio_volume(ck_audio *a, double volume) {
    ck_lock_take(&a->lock);
    a->master = (float)(volume < 0 ? 0 : volume);
    bool any = false;
    for (size_t i = 0; i < a->n; i++) any |= a->v[i].used;
    if (!any) a->master_now = a->master; /* nothing to glide for, and what plays next must not begin at the old volume */
    ck_lock_give(&a->lock);
}
size_t ck_audio_playing(ck_audio *a) {
    size_t n = 0;
    ck_lock_take(&a->lock);
    for (size_t i = 0; i < a->n; i++) n += a->v[i].used;
    ck_lock_give(&a->lock);
    return n;
}

/* ---- voices. A ck_voice is the place in the list and the turn of whoever has it, so an old one names nobody. ---- */
static ck_voice voice_add(ck_audio *a, voice fresh, const ck_play_how *how) {
    static const ck_play_how plain = {0};
    if (!how) how = &plain;
    fresh.used = true, fresh.paused = how->paused, fresh.loop = how->loop;
    fresh.speed = how->speed > 0 ? how->speed : 1;
    fresh.vol = fresh.vol_goal = (float)(how->volume > 0 ? how->volume : 1);
    fresh.pan = (float)(how->pan < -1 ? -1 : how->pan > 1 ? 1 : how->pan);
    fresh.fade_goal = 1, fresh.fade = how->fade_in > 0 ? 0 : 1;
    ck_lock_take(&a->lock);
    fresh.fade_step = how->fade_in > 0 ? (float)(1 / (how->fade_in * a->rate)) : 1;
    size_t at = 0;
    while (at < a->n && a->v[at].used) at++;
    if (at == a->n) {
        voice none = {0};
        CK_PUSH(a->v, a->n, a->cap, none);
    }
    fresh.turn = ++a->turns;
    a->v[at] = fresh;
    ck_lock_give(&a->lock);
    return (ck_voice)fresh.turn << 32 | (ck_voice)(at + 1);
}
/* The voice a ck_voice names, with the lock taken; NULL (and no lock) if it has ended. */
static voice *voice_of(ck_audio *a, ck_voice id) {
    size_t at = (size_t)(id & 0xFFFFFFFFu);
    if (!a || !at) return NULL;
    ck_lock_take(&a->lock);
    if (at <= a->n && a->v[at - 1].used && a->v[at - 1].turn == (uint32_t)(id >> 32)) return &a->v[at - 1];
    ck_lock_give(&a->lock);
    return NULL;
}
ck_voice ck_audio_play(ck_audio *a, const ck_sound *s, const ck_play_how *how) {
    if (!s->frames) return ck_fail("There is nothing in the sound to play"), 0;
    InterlockedIncrement(&box_of(s)->users);
    voice v = {.sound = box_of(s), .at = how && how->from > 0 ? how->from * s->rate : 0};
    if (v.at >= (double)s->frames) v.at = how && how->loop ? fmod(v.at, (double)s->frames) : (double)s->frames - 1;
    return voice_add(a, v, how);
}
ck_voice ck_audio_play_file(ck_audio *a, const char *path, const ck_play_how *how) {
    source src;
    if (!source_open(&src, path, NULL, 0)) return 0;
    stream *st = ck_calloc(1, sizeof *st);
    st->src = src, st->rate = src.rate, st->channels = src.channels, st->seconds = src.seconds;
    st->cap = (size_t)src.rate, st->ring = ck_alloc(st->cap * (size_t)src.channels * sizeof(float));
    st->wake = CreateEventW(NULL, FALSE, FALSE, NULL);
    st->seek = how && how->from > 0 ? how->from : -1, st->loop = how && how->loop, st->alive = &a->streams;
    InitializeSRWLock(&st->lock);
    voice v = {.st = st, .at = st->seek > 0 ? floor(st->seek * src.rate) : 0};
    st->first = (int64_t)v.at;
    InterlockedIncrement(&a->streams);
    HANDLE t = (HANDLE)_beginthreadex(NULL, 0, stream_main, st, 0, NULL); /* it ends and frees itself: nobody waits for it by name */
    if (t) CloseHandle(t);
    return voice_add(a, v, how);
}
void ck_voice_stop(ck_audio *a, ck_voice id, double fade) {
    voice *v = voice_of(a, id);
    if (!v) return;
    if (v->paused) voice_end(a, v); /* nothing is sounding: nothing can click */
    else {
        double seconds = fade > 0.005 ? fade : 0.005; /* "at once" still takes a moment, or the cut would be heard */
        v->ending = true, v->fade_goal = 0, v->fade_step = -(float)(1 / (seconds * a->rate));
    }
    ck_lock_give(&a->lock);
}
void ck_audio_stop_all(ck_audio *a, double fade) {
    ck_lock_take(&a->lock);
    size_t n = a->n;
    ck_lock_give(&a->lock);
    for (size_t i = 0; i < n; i++) {
        ck_lock_take(&a->lock);
        ck_voice id = a->v[i].used ? (ck_voice)a->v[i].turn << 32 | (ck_voice)(i + 1) : 0;
        ck_lock_give(&a->lock);
        ck_voice_stop(a, id, fade);
    }
}
void ck_voice_pause(ck_audio *a, ck_voice id, bool paused) {
    voice *v = voice_of(a, id);
    if (!v) return;
    v->paused = paused;
    ck_lock_give(&a->lock);
}
void ck_voice_volume(ck_audio *a, ck_voice id, double volume, double over) {
    voice *v = voice_of(a, id);
    if (!v) return;
    double seconds = over > 0.005 ? over : 0.005;
    v->vol_goal = (float)(volume < 0 ? 0 : volume);
    if (v->paused) v->vol = v->vol_goal;
    v->vol_step = (float)((v->vol_goal - v->vol) / (seconds * a->rate));
    if (v->vol_step == 0) v->vol = v->vol_goal;
    ck_lock_give(&a->lock);
}
void ck_voice_pan(ck_audio *a, ck_voice id, double pan) {
    voice *v = voice_of(a, id);
    if (!v) return;
    v->pan = (float)(pan < -1 ? -1 : pan > 1 ? 1 : pan);
    ck_lock_give(&a->lock);
}
void ck_voice_speed(ck_audio *a, ck_voice id, double speed) {
    voice *v = voice_of(a, id);
    if (!v) return;
    if (speed > 0) v->speed = speed < 0.01 ? 0.01 : speed > 100 ? 100 : speed;
    ck_lock_give(&a->lock);
}
static double voice_length(const voice *v) { return v->st ? v->st->seconds : (double)v->sound->s.frames / v->sound->s.rate; }
void ck_voice_seek(ck_audio *a, ck_voice id, double seconds) {
    voice *v = voice_of(a, id);
    if (!v) return;
    double length = voice_length(v);
    if (seconds < 0) seconds = 0;
    if (length > 0 && seconds > length) seconds = length;
    if (v->st) {
        stream *st = v->st;
        AcquireSRWLockExclusive(&st->lock);
        v->at = floor(seconds * st->rate);
        st->first = (int64_t)v->at, st->n = 0, st->seek = seconds, st->ended = false; /* silence until the decoder is there */
        InterlockedIncrement(&st->serial);
        ReleaseSRWLockExclusive(&st->lock);
        SetEvent(st->wake);
    } else {
        v->at = seconds * v->sound->s.rate;
        if (v->at >= (double)v->sound->s.frames) v->at = (double)v->sound->s.frames - 1;
    }
    ck_lock_give(&a->lock);
}
double ck_voice_at(ck_audio *a, ck_voice id) {
    voice *v = voice_of(a, id);
    if (!v) return -1;
    double length = voice_length(v), at = v->at / (v->st ? v->st->rate : v->sound->s.rate);
    if (v->st && v->loop && length > 0) at = fmod(at, length);
    ck_lock_give(&a->lock);
    return at;
}
double ck_voice_length(ck_audio *a, ck_voice id) {
    voice *v = voice_of(a, id);
    if (!v) return -1;
    double length = voice_length(v);
    ck_lock_give(&a->lock);
    return length;
}
bool ck_voice_playing(ck_audio *a, ck_voice id) {
    voice *v = voice_of(a, id);
    if (v) ck_lock_give(&a->lock);
    return v != NULL;
}
