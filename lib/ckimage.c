/* ckimage.c - see ckimage.h. Files are read and written by the Windows Imaging Component (WIC), used from C. */
#define __USE_MINGW_ANSI_STDIO 1
#define COBJMACROS
#include "ckimage.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>
#include <windows.h>
#include <wincodec.h>

#include "ckparallel.h"
#include "ckpath.h"

/* ---- the picture itself ---- */
ck_image *ck_image_new(int w, int h) {
    if (w < 1 || h < 1 || w > 65535 || h > 65535) return ck_fail("A picture can't be %d x %d pixels", w, h), NULL;
    ck_image *img = malloc(sizeof *img);
    uint8_t *px = calloc((size_t)w * (size_t)h, 4);
    if (!img || !px) return free(img), free(px), ck_fail("There is not enough memory for a picture of %d x %d pixels", w, h), NULL;
    *img = (ck_image){w, h, px};
    return img;
}
ck_image *ck_image_copy(const ck_image *img) {
    ck_image *c = ck_image_new(img->w, img->h);
    if (c) memcpy(c->px, img->px, (size_t)img->w * (size_t)img->h * 4);
    return c;
}
void ck_image_free(ck_image *img) {
    if (img) free(img->px), free(img);
}
bool ck_image_solid(const ck_image *img) {
    size_t n = (size_t)img->w * (size_t)img->h;
    uint8_t all = 255;
    for (size_t i = 0; i < n; i++) all &= img->px[i * 4 + 3];
    return all == 255;
}
static inline uint8_t times(unsigned c, unsigned a) { /* c * a / 255, rounded */
    unsigned t = c * a + 128;
    return (uint8_t)((t + (t >> 8)) >> 8);
}
void ck_image_premultiply(ck_image *img) {
    size_t n = (size_t)img->w * (size_t)img->h;
    for (uint8_t *p = img->px, *end = p + n * 4; p < end; p += 4) {
        unsigned a = p[3];
        if (a != 255) p[0] = times(p[0], a), p[1] = times(p[1], a), p[2] = times(p[2], a);
    }
}

/* Where each pixel of the result comes from, for the eight ways a picture can lie (the numbers cameras write). */
static ck_image *oriented(const ck_image *in, int turn) {
    int W = in->w, H = in->h;
    bool swap = turn >= 5;
    ck_image *out = ck_image_new(swap ? H : W, swap ? W : H);
    if (!out) return NULL;
    const uint32_t *src = (const uint32_t *)(const void *)in->px;
    uint32_t *dst = (uint32_t *)(void *)out->px;
    for (int y = 0; y < out->h; y++) {
        /* the source of (0, y), and the step to the source of (1, y) */
        int sx, sy, dx = 0, dy = 0;
        switch (turn) {
        case 2: sx = W - 1, sy = y, dx = -1; break;
        case 3: sx = W - 1, sy = H - 1 - y, dx = -1; break;
        case 4: sx = 0, sy = H - 1 - y, dx = 1; break;
        case 5: sx = y, sy = 0, dy = 1; break;
        case 6: sx = y, sy = H - 1, dy = -1; break;
        case 7: sx = W - 1 - y, sy = H - 1, dy = -1; break;
        case 8: sx = W - 1 - y, sy = 0, dy = 1; break;
        default: sx = 0, sy = y, dx = 1;
        }
        const uint32_t *s = src + (size_t)sy * (size_t)W + (size_t)sx;
        ptrdiff_t step = (ptrdiff_t)dy * W + dx;
        for (int x = 0; x < out->w; x++, s += step) *dst++ = *s;
    }
    return out;
}
ck_image *ck_image_turn(const ck_image *img, int quarters) {
    static const int as[4] = {1, 6, 3, 8};
    return oriented(img, as[((quarters % 4) + 4) % 4]);
}
ck_image *ck_image_flip(const ck_image *img, bool upside_down) { return oriented(img, upside_down ? 4 : 2); }
ck_image *ck_image_crop(const ck_image *img, int x, int y, int w, int h) {
    int x0 = x < 0 ? 0 : x, y0 = y < 0 ? 0 : y;
    int x1 = (int64_t)x + w > img->w ? img->w : x + w, y1 = (int64_t)y + h > img->h ? img->h : y + h;
    if (w < 1 || h < 1 || x1 <= x0 || y1 <= y0) return ck_fail("The part to cut out lies outside the picture"), NULL;
    ck_image *out = ck_image_new(x1 - x0, y1 - y0);
    for (int r = 0; out && r < out->h; r++) memcpy(out->px + (size_t)r * (size_t)out->w * 4, img->px + ((size_t)(y0 + r) * (size_t)img->w + (size_t)x0) * 4, (size_t)out->w * 4);
    return out;
}
void ck_image_fill(ck_image *img, int x, int y, int w, int h, uint32_t rgba) {
    int x0 = x < 0 ? 0 : x, y0 = y < 0 ? 0 : y;
    int x1 = (int64_t)x + w > img->w ? img->w : x + w, y1 = (int64_t)y + h > img->h ? img->h : y + h;
    if (w < 1 || h < 1) return;
    uint8_t c[4] = {(uint8_t)(rgba >> 24), (uint8_t)(rgba >> 16), (uint8_t)(rgba >> 8), (uint8_t)rgba};
    for (int r = y0; r < y1; r++)
        for (uint8_t *p = img->px + ((size_t)r * (size_t)img->w + (size_t)x0) * 4, *end = p + (size_t)(x1 > x0 ? x1 - x0 : 0) * 4; p < end; p += 4) memcpy(p, c, 4);
}
void ck_image_draw(ck_image *img, const ck_image *src, int x, int y) {
    int x0 = x < 0 ? -x : 0, y0 = y < 0 ? -y : 0; /* the part of src that lands inside */
    int x1 = (int64_t)x + src->w > img->w ? img->w - x : src->w, y1 = (int64_t)y + src->h > img->h ? img->h - y : src->h;
    for (int r = y0; r < y1; r++) {
        const uint8_t *s = src->px + ((size_t)r * (size_t)src->w + (size_t)x0) * 4;
        uint8_t *d = img->px + ((size_t)(y + r) * (size_t)img->w + (size_t)(x + x0)) * 4;
        for (int i = x0; i < x1; i++, s += 4, d += 4) {
            unsigned a = s[3];
            if (a == 255 || !d[3]) memcpy(d, s, 4);
            else if (a) { /* "over", with colours that are not multiplied by alpha */
                unsigned under = times(d[3], 255 - a), all = a + under;
                for (int k = 0; k < 3; k++) d[k] = (uint8_t)((s[k] * a + d[k] * under + all / 2) / all);
                d[3] = (uint8_t)all;
            }
        }
    }
}

/* ---- resizing: big steps down by plain averaging, the rest with a Lanczos filter, on colours times alpha ---- */
typedef struct {
    int *from, *n, width; /* for each pixel of the result: the first source pixel, how many, and at most how many */
    int16_t *weight;      /* width weights for each, adding up to 1 << 14 */
} taps;
static double lanczos3(double x) {
    if (x < 0) x = -x;
    if (x < 1e-9) return 1;
    if (x >= 3) return 0;
    double px = 3.14159265358979323846 * x;
    return 3 * sin(px) * sin(px / 3) / (px * px);
}
static void taps_make(taps *t, int in, int out) {
    double scale = (double)in / out, wide = scale > 1 ? scale : 1, reach = 3 * wide;
    t->width = (int)ceil(reach * 2) + 2;
    t->from = ck_alloc((size_t)out * sizeof(int)), t->n = ck_alloc((size_t)out * sizeof(int));
    t->weight = ck_calloc((size_t)out * (size_t)t->width, sizeof(int16_t));
    double *w = ck_alloc((size_t)t->width * sizeof(double));
    for (int o = 0; o < out; o++) {
        double middle = (o + 0.5) * scale, sum = 0;
        int a = (int)floor(middle - reach), b = (int)ceil(middle + reach);
        if (a < 0) a = 0;
        if (b > in) b = in;
        if (b - a > t->width) b = a + t->width;
        for (int i = a; i < b; i++) sum += w[i - a] = lanczos3((i + 0.5 - middle) / wide);
        int16_t *q = t->weight + (size_t)o * (size_t)t->width;
        int total = 0, largest = 0;
        for (int i = 0; i < b - a; i++) {
            q[i] = (int16_t)lrint(w[i] / sum * 16384);
            total += q[i];
            if (q[i] > q[largest]) largest = i;
        }
        q[largest] = (int16_t)(q[largest] + 16384 - total); /* exactly 1 in all: flat areas stay flat */
        t->from[o] = a, t->n[o] = b - a;
    }
    free(w);
}
static void taps_free(taps *t) { free(t->from), free(t->n), free(t->weight); }
static inline uint8_t fixed(int v) {
    v = (v + 8192) >> 14;
    return (uint8_t)(v < 0 ? 0 : v > 255 ? 255 : v);
}
typedef struct {
    const uint8_t *in;
    uint8_t *out;
    int in_w, in_h, out_w, out_h, k;
    const taps *t;
    bool solid;
} pass;
/* Each block of k x k pixels becomes their average; the last blocks of a row or column may be smaller. */
static void shrink_rows(void *ctx, size_t from, size_t to) {
    const pass *p = ctx;
    int k = p->k;
    for (size_t oy = from; oy < to; oy++) {
        int y0 = (int)oy * k, y1 = y0 + k > p->in_h ? p->in_h : y0 + k;
        uint8_t *d = p->out + oy * (size_t)p->out_w * 4;
        for (int ox = 0; ox < p->out_w; ox++, d += 4) {
            int x0 = ox * k, x1 = x0 + k > p->in_w ? p->in_w : x0 + k;
            unsigned sum[4] = {0}, count = (unsigned)((x1 - x0) * (y1 - y0));
            for (int y = y0; y < y1; y++)
                for (const uint8_t *s = p->in + ((size_t)y * (size_t)p->in_w + (size_t)x0) * 4, *end = s + (size_t)(x1 - x0) * 4; s < end; s += 4) sum[0] += s[0], sum[1] += s[1], sum[2] += s[2], sum[3] += s[3];
            for (int c = 0; c < 4; c++) d[c] = (uint8_t)((sum[c] + count / 2) / count);
        }
    }
}
static void across_rows(void *ctx, size_t from, size_t to) { /* in_h rows of in_w become rows of out_w */
    const pass *p = ctx;
    for (size_t y = from; y < to; y++) {
        const uint8_t *row = p->in + y * (size_t)p->in_w * 4;
        uint8_t *d = p->out + y * (size_t)p->out_w * 4;
        for (int o = 0; o < p->out_w; o++, d += 4) {
            const int16_t *w = p->t->weight + (size_t)o * (size_t)p->t->width;
            const uint8_t *s = row + (size_t)p->t->from[o] * 4;
            int r = 0, g = 0, b = 0, a = 0;
            for (int i = 0, n = p->t->n[o]; i < n; i++, s += 4) r += w[i] * s[0], g += w[i] * s[1], b += w[i] * s[2], a += w[i] * s[3];
            d[0] = fixed(r), d[1] = fixed(g), d[2] = fixed(b), d[3] = fixed(a);
        }
    }
}
static void down_rows(void *ctx, size_t from, size_t to) { /* in_h rows become out_h rows, same width */
    const pass *p = ctx;
    size_t row_len = (size_t)p->out_w * 4;
    int *sum = ck_alloc(row_len * sizeof(int));
    for (size_t o = from; o < to; o++) {
        const int16_t *w = p->t->weight + o * (size_t)p->t->width;
        memset(sum, 0, row_len * sizeof(int));
        for (int i = 0, n = p->t->n[o]; i < n; i++) {
            const uint8_t *s = p->in + (size_t)(p->t->from[o] + i) * row_len;
            int wi = w[i];
            for (size_t x = 0; x < row_len; x++) sum[x] += wi * s[x];
        }
        uint8_t *d = p->out + o * row_len;
        for (size_t x = 0; x < row_len; x++) d[x] = fixed(sum[x]);
        if (!p->solid) /* back from colours times alpha */
            for (uint8_t *q = d, *end = d + row_len; q < end; q += 4) {
                unsigned a = q[3];
                if (a && a != 255)
                    for (int c = 0; c < 3; c++) {
                        unsigned v = (q[c] * 255u + a / 2) / a;
                        q[c] = (uint8_t)(v > 255 ? 255 : v);
                    }
            }
    }
    free(sum);
}
ck_image *ck_image_resize(const ck_image *img, int w, int h) {
    ck_image *out = ck_image_new(w, h);
    if (!out) return NULL;
    if (w == img->w && h == img->h) return memcpy(out->px, img->px, (size_t)w * (size_t)h * 4), out;
    bool solid = ck_image_solid(img);
    const uint8_t *cur = img->px;
    uint8_t *mine = NULL; /* what cur points at, once it is a copy of ours */
    int cw = img->w, ch = img->h;
    if (!solid) {
        ck_image *pre = ck_image_copy(img);
        if (!pre) return ck_image_free(out), NULL;
        ck_image_premultiply(pre);
        cur = mine = pre->px;
        free(pre);
    }
    int kx = cw / w, ky = ch / h, k = (kx < ky ? kx : ky) / 2; /* keeps at least twice the final size for the filter */
    if (k >= 2) {
        int nw = (cw + k - 1) / k, nh = (ch + k - 1) / k;
        uint8_t *small = malloc((size_t)nw * (size_t)nh * 4);
        if (small) {
            pass p = {.in = cur, .out = small, .in_w = cw, .in_h = ch, .out_w = nw, .out_h = nh, .k = k};
            ck_parallel((size_t)nh, 0, shrink_rows, &p);
            free(mine);
            cur = mine = small, cw = nw, ch = nh;
        }
    }
    uint8_t *mid = malloc((size_t)w * (size_t)ch * 4);
    if (!mid) {
        free(mine), ck_image_free(out);
        return ck_fail("There is not enough memory to resize a picture to %d x %d pixels", w, h), NULL;
    }
    taps tx, ty;
    taps_make(&tx, cw, w), taps_make(&ty, ch, h);
    pass across = {.in = cur, .out = mid, .in_w = cw, .in_h = ch, .out_w = w, .out_h = ch, .t = &tx};
    ck_parallel((size_t)ch, 0, across_rows, &across);
    pass down = {.in = mid, .out = out->px, .in_w = w, .in_h = ch, .out_w = w, .out_h = h, .t = &ty, .solid = solid};
    ck_parallel((size_t)h, 0, down_rows, &down);
    taps_free(&tx), taps_free(&ty);
    free(mid), free(mine);
    return out;
}
/* The size that fits into w x h with the same shape, never larger than it is. */
static void fit_size(int iw, int ih, int w, int h, int *ow, int *oh) {
    double s = (double)w / iw < (double)h / ih ? (double)w / iw : (double)h / ih;
    if (s > 1) s = 1;
    *ow = (int)lrint(iw * s), *oh = (int)lrint(ih * s);
    if (*ow < 1) *ow = 1;
    if (*oh < 1) *oh = 1;
}
ck_image *ck_image_fit(const ck_image *img, int w, int h) {
    if (w < 1 || h < 1) return ck_fail("A picture can't be fitted into %d x %d pixels", w, h), NULL;
    int ow, oh;
    fit_size(img->w, img->h, w, h, &ow, &oh);
    return ck_image_resize(img, ow, oh);
}
ck_image *ck_image_cover(const ck_image *img, int w, int h) {
    if (w < 1 || h < 1) return ck_fail("A picture can't be %d x %d pixels", w, h), NULL;
    /* the part of the picture with the shape of w x h, from its middle */
    double shape = (double)w / h;
    int cw = img->w, ch = (int)lrint(img->w / shape);
    if (ch > img->h) ch = img->h, cw = (int)lrint(img->h * shape);
    if (cw < 1) cw = 1;
    if (ch < 1) ch = 1;
    ck_image *part = ck_image_crop(img, (img->w - cw) / 2, (img->h - ch) / 2, cw, ch), *out = part ? ck_image_resize(part, w, h) : NULL;
    ck_image_free(part);
    return out;
}

/* ---- Windows' picture codecs ---- */
static bool fail_hr(HRESULT hr, const char *what, const char *name) {
    unsigned long code = (unsigned long)hr;
    if (code == 0x88982F50ul || code == 0x88982F07ul) return ck_fail("%s %s: it is not a picture, or of a kind this PC has no reader for", what, name);
    if (code >= 0x88982F60ul && code <= 0x88982F72ul) return ck_fail("%s %s: the file is damaged", what, name);
    if ((code & 0xFFFF0000ul) == 0x80070000ul) return ck_fail_code(code & 0xFFFF, "%s %s", what, name);
    if (code == 0x8007000Eul || code == 0x88982F0Dul) return ck_fail("%s %s: there is not enough memory", what, name);
    return ck_fail("%s %s (Windows error 0x%08lX)", what, name, code);
}
/* The factory everything starts from: made once, usable from every thread, never given back. A thread that has not
   set up COM itself is taken care of by keeping COM's shared room open for the whole program. */
static IWICImagingFactory *factory(void) {
    static IWICImagingFactory *volatile made;
    static SRWLOCK lock = SRWLOCK_INIT;
    if (made) return made;
    AcquireSRWLockExclusive(&lock);
    if (!made) {
        HMODULE combase = LoadLibraryW(L"combase.dll");
        HRESULT(WINAPI * keep_open)(void **) = combase ? (HRESULT(WINAPI *)(void **))(void *)GetProcAddress(combase, "CoIncrementMTAUsage") : NULL;
        void *cookie;
        if (keep_open) keep_open(&cookie);
        IWICImagingFactory *f = NULL;
        HRESULT hr = CoCreateInstance(&CLSID_WICImagingFactory, NULL, CLSCTX_INPROC_SERVER, &IID_IWICImagingFactory, (void **)&f);
        if (FAILED(hr)) fail_hr(hr, "Can't use", "Windows' picture codecs");
        made = f;
    }
    ReleaseSRWLockExclusive(&lock);
    return made;
}
#define DROP(x) ((x) ? (void)(x)->lpVtbl->Release(x) : (void)0)

/* A decoder for a file, or for bytes in memory (stream then stays alive with it). */
static IWICBitmapDecoder *decoder(const char *path, const void *data, size_t len, IWICStream **stream, const char **name) {
    IWICImagingFactory *f = factory();
    IWICBitmapDecoder *dec = NULL;
    *stream = NULL, *name = path ? path : "the picture";
    if (!f) return NULL;
    HRESULT hr;
    if (path) {
        wchar_t *w = ck_wide_path(path);
        hr = IWICImagingFactory_CreateDecoderFromFilename(f, w, NULL, GENERIC_READ, WICDecodeMetadataCacheOnDemand, &dec);
        free(w);
    } else if (len > 0xFFFFFFFFu) hr = E_OUTOFMEMORY;
    else {
        hr = IWICImagingFactory_CreateStream(f, stream);
        if (SUCCEEDED(hr)) hr = IWICStream_InitializeFromMemory(*stream, (BYTE *)(uintptr_t)data, (DWORD)len);
        if (SUCCEEDED(hr)) hr = IWICImagingFactory_CreateDecoderFromStream(f, (IStream *)*stream, NULL, WICDecodeMetadataCacheOnDemand, &dec);
    }
    if (FAILED(hr)) {
        fail_hr(hr, "Can't read", *name);
        DROP(*stream), *stream = NULL;
        return NULL;
    }
    return dec;
}
/* A number from a frame's or a file's notes; `otherwise` if it is not there. */
static unsigned noted(IWICMetadataQueryReader *notes, const wchar_t *what, unsigned otherwise) {
    PROPVARIANT v;
    PropVariantInit(&v);
    unsigned got = otherwise;
    if (notes && SUCCEEDED(IWICMetadataQueryReader_GetMetadataByName(notes, what, &v))) {
        if (v.vt == VT_UI2) got = v.uiVal;
        else if (v.vt == VT_UI1) got = v.bVal;
        else if (v.vt == VT_UI4) got = v.ulVal;
        else if (v.vt == VT_BOOL) got = v.boolVal != 0;
    }
    PropVariantClear(&v);
    return got;
}
static int turn_of(IWICBitmapFrameDecode *frame) {
    IWICMetadataQueryReader *notes = NULL;
    if (FAILED(IWICBitmapFrameDecode_GetMetadataQueryReader(frame, &notes))) return 1;
    unsigned t = noted(notes, L"/app1/ifd/{ushort=274}", 0); /* JPEG */
    if (!t) t = noted(notes, L"/ifd/{ushort=274}", 0);         /* TIFF, and others that keep it the same way */
    if (!t) t = noted(notes, L"System.Photo.Orientation", 1);
    DROP(notes);
    return t >= 1 && t <= 8 ? (int)t : 1;
}
/* The pixels of anything WIC can give pixels of. */
static ck_image *pixels(IWICBitmapSource *src, const char *name) {
    IWICImagingFactory *f = factory();
    IWICFormatConverter *conv = NULL;
    UINT w = 0, h = 0;
    ck_image *img = NULL;
    HRESULT hr = IWICImagingFactory_CreateFormatConverter(f, &conv);
    if (SUCCEEDED(hr)) hr = IWICFormatConverter_Initialize(conv, src, &GUID_WICPixelFormat32bppRGBA, WICBitmapDitherTypeNone, NULL, 0, WICBitmapPaletteTypeCustom);
    if (SUCCEEDED(hr)) hr = IWICFormatConverter_GetSize(conv, &w, &h);
    if (SUCCEEDED(hr) && !(img = ck_image_new((int)(w > 70000 ? 70000 : w), (int)(h > 70000 ? 70000 : h)))) {
        DROP(conv);
        return NULL;
    }
    UINT band = w ? (64u << 20) / (w * 4) : 1; /* some rows at a time: one call can't take more than 4 GB */
    if (!band) band = 1;
    for (UINT y = 0; SUCCEEDED(hr) && y < h; y += band) {
        WICRect part = {0, (INT)y, (INT)w, (INT)(h - y < band ? h - y : band)};
        hr = IWICFormatConverter_CopyPixels(conv, &part, w * 4, (UINT)part.Height * w * 4, img->px + (size_t)y * w * 4);
    }
    DROP(conv);
    if (FAILED(hr)) {
        fail_hr(hr, "Can't read", name);
        ck_image_free(img);
        return NULL;
    }
    return img;
}
/* What a decoder that can shrink while it decodes (JPEG: to a half, a quarter, an eighth) gives at about w x h: far
   quicker than decoding everything, because most of the work is never done. NULL if this one can't, or won't in a
   layout we know. */
typedef struct shrinker shrinker; /* IWICBitmapSourceTransform, which MinGW's headers leave out */
struct shrinker {
    const struct {
        HRESULT(WINAPI *QueryInterface)(shrinker *, REFIID, void **);
        ULONG(WINAPI *AddRef)(shrinker *);
        ULONG(WINAPI *Release)(shrinker *);
        HRESULT(WINAPI *CopyPixels)(shrinker *, const WICRect *, UINT w, UINT h, GUID *format, int transform, UINT stride, UINT size, BYTE *out);
        HRESULT(WINAPI *GetClosestSize)(shrinker *, UINT *w, UINT *h);
        HRESULT(WINAPI *GetClosestPixelFormat)(shrinker *, GUID *format);
        HRESULT(WINAPI *DoesSupportTransform)(shrinker *, int transform, BOOL *yes);
    } *lpVtbl;
};
static const GUID shrinker_id = {0x3b16811b, 0x6a43, 0x4ec9, {0xb7, 0x13, 0x3d, 0x5a, 0x0c, 0x13, 0xb9, 0x40}};
static ck_image *shrunk_by_decoder(IWICBitmapFrameDecode *frame, UINT w, UINT h) {
    shrinker *shrink = NULL;
    if (FAILED(IWICBitmapFrameDecode_QueryInterface(frame, &shrinker_id, (void **)&shrink))) return NULL;
    ck_image *img = NULL;
    GUID format = GUID_WICPixelFormat24bppBGR;
    if (SUCCEEDED(shrink->lpVtbl->GetClosestSize(shrink, &w, &h)) && SUCCEEDED(shrink->lpVtbl->GetClosestPixelFormat(shrink, &format)) && w && h && w < 65536 && h < 65536) {
        int bytes = IsEqualGUID(&format, &GUID_WICPixelFormat24bppBGR) ? 3 : IsEqualGUID(&format, &GUID_WICPixelFormat32bppBGRA) ? 4 : IsEqualGUID(&format, &GUID_WICPixelFormat8bppGray) ? 1 : 0;
        size_t stride = ((size_t)w * (size_t)bytes + 3) & ~(size_t)3;
        uint8_t *raw = bytes && stride * h < 0xFFFFFFFFu ? malloc(stride * h) : NULL;
        if (raw && SUCCEEDED(shrink->lpVtbl->CopyPixels(shrink, NULL, w, h, &format, 0, (UINT)stride, (UINT)(stride * h), raw)) && (img = ck_image_new((int)w, (int)h))) {
            uint8_t *d = img->px;
            for (UINT y = 0; y < h; y++) {
                const uint8_t *s = raw + y * stride;
                for (UINT x = 0; x < w; x++, s += bytes, d += 4) {
                    if (bytes == 1) d[0] = d[1] = d[2] = s[0], d[3] = 255;
                    else d[0] = s[2], d[1] = s[1], d[2] = s[0], d[3] = bytes == 4 ? s[3] : 255;
                }
            }
        }
        free(raw);
    }
    DROP(shrink);
    return img;
}
/* Frame 0, upright. With fit_w: fitted into that size, the decoder doing as much of the shrinking as it can. */
static ck_image *decode(IWICBitmapDecoder *dec, const char *name, int fit_w, int fit_h) {
    IWICBitmapFrameDecode *frame = NULL;
    UINT w = 0, h = 0;
    HRESULT hr = IWICBitmapDecoder_GetFrame(dec, 0, &frame);
    if (SUCCEEDED(hr)) hr = IWICBitmapFrameDecode_GetSize(frame, &w, &h);
    if (FAILED(hr) || !w || !h) {
        DROP(frame);
        return fail_hr(FAILED(hr) ? hr : (HRESULT)0x88982F60ul, "Can't read", name), NULL;
    }
    int turn = turn_of(frame), tw = 0, th = 0;
    ck_image *img = NULL;
    if (fit_w > 0) {
        if (turn >= 5) fit_size((int)h, (int)w, fit_w, fit_h, &th, &tw); /* it lies on its side: fit what it will be */
        else fit_size((int)w, (int)h, fit_w, fit_h, &tw, &th);
        if (w >= (UINT)tw * 4 && h >= (UINT)th * 4) img = shrunk_by_decoder(frame, (UINT)tw * 2, (UINT)th * 2); /* twice the size stays for our own filter */
    }
    if (!img) img = pixels((IWICBitmapSource *)frame, name);
    DROP(frame);
    if (img && fit_w > 0 && (img->w != tw || img->h != th)) {
        ck_image *exact = ck_image_resize(img, tw, th);
        ck_image_free(img), img = exact;
    }
    if (img && turn != 1) {
        ck_image *up = oriented(img, turn);
        ck_image_free(img), img = up;
    }
    return img;
}
static ck_image *load(const char *path, const void *data, size_t len, int w, int h, bool fit) {
    if (fit && (w < 1 || h < 1)) return ck_fail("A picture can't be fitted into %d x %d pixels", w, h), NULL;
    IWICStream *stream;
    const char *name;
    IWICBitmapDecoder *dec = decoder(path, data, len, &stream, &name);
    if (!dec) return NULL;
    ck_image *img = decode(dec, name, fit ? w : 0, h);
    DROP(dec), DROP(stream);
    return img;
}
ck_image *ck_image_load(const char *path) { return load(path, NULL, 0, 0, 0, false); }
ck_image *ck_image_read(const void *data, size_t len) { return load(NULL, data, len, 0, 0, false); }
ck_image *ck_image_load_fit(const char *path, int w, int h) { return load(path, NULL, 0, w, h, true); }
ck_image *ck_image_read_fit(const void *data, size_t len, int w, int h) { return load(NULL, data, len, w, h, true); }

static const struct {
    GUID id;
    const char *kind;
} kinds[] = {
    {{0x1b7cfaf4, 0x713f, 0x473c, {0xbb, 0xcd, 0x61, 0x37, 0x42, 0x5f, 0xae, 0xaf}}, "png"},
    {{0x19e4a5aa, 0x5662, 0x4fc5, {0xa0, 0xc0, 0x17, 0x58, 0x02, 0x8e, 0x10, 0x57}}, "jpeg"},
    {{0x0af1d87e, 0xfcfe, 0x4188, {0xbd, 0xeb, 0xa7, 0x90, 0x64, 0x71, 0xcb, 0xe3}}, "bmp"},
    {{0x1f8a5601, 0x7d4d, 0x4cbd, {0x9c, 0x82, 0x1b, 0xc8, 0xd4, 0xee, 0xb9, 0xa5}}, "gif"},
    {{0x163bcc30, 0xe2e9, 0x4f0b, {0x96, 0x1d, 0xa3, 0xe9, 0xfd, 0xb7, 0x88, 0xa3}}, "tiff"},
    {{0xa3a860c4, 0x338f, 0x4c17, {0x91, 0x9a, 0xfb, 0xa4, 0xb5, 0x62, 0x8f, 0x21}}, "ico"},
    {{0x57a37caa, 0x367a, 0x4540, {0x91, 0x6b, 0xf1, 0x83, 0xc5, 0x09, 0x3a, 0x4b}}, "jxr"},
    {{0x9967cb95, 0x2e85, 0x4ac8, {0x8c, 0xa2, 0x83, 0xd7, 0xcc, 0xd4, 0x25, 0xc9}}, "dds"},
    {{0xe094b0e2, 0x67f2, 0x45b3, {0xb0, 0xea, 0x11, 0x53, 0x37, 0xca, 0x7c, 0xf3}}, "webp"},
    {{0xe1e62521, 0x6787, 0x405b, {0xa3, 0x39, 0x50, 0x07, 0x15, 0xb5, 0x76, 0x3f}}, "heif"},
    {{0xfe99ce60, 0xf19c, 0x433c, {0xa3, 0xae, 0x00, 0xac, 0xef, 0xa9, 0xca, 0x21}}, "raw"},
};
static const GUID *container(const char *kind) {
    for (size_t i = 0; i < 5; i++) /* the ones that can be written, but for gif */
        if (i != 3 && !ck_compare_nocase(kind, kinds[i].kind)) return &kinds[i].id;
    return !ck_compare_nocase(kind, "jpg") ? &kinds[1].id : !ck_compare_nocase(kind, "tif") ? &kinds[4].id : NULL;
}
static bool look(const char *path, const void *data, size_t len, ck_image_facts *out) {
    *out = (ck_image_facts){0};
    IWICStream *stream;
    const char *name;
    IWICBitmapDecoder *dec = decoder(path, data, len, &stream, &name);
    if (!dec) return false;
    IWICBitmapFrameDecode *frame = NULL;
    UINT w = 0, h = 0, frames = 1;
    GUID kind = {0}, format = {0};
    HRESULT hr = IWICBitmapDecoder_GetFrame(dec, 0, &frame);
    if (SUCCEEDED(hr)) hr = IWICBitmapFrameDecode_GetSize(frame, &w, &h);
    if (SUCCEEDED(hr)) {
        IWICBitmapDecoder_GetFrameCount(dec, &frames);
        IWICBitmapDecoder_GetContainerFormat(dec, &kind);
        out->turn = turn_of(frame);
        out->w = (int)(out->turn >= 5 ? h : w), out->h = (int)(out->turn >= 5 ? w : h), out->frames = (int)frames;
        ck_copy(out->kind, sizeof out->kind, "other");
        for (size_t i = 0; i < sizeof kinds / sizeof *kinds; i++)
            if (IsEqualGUID(&kind, &kinds[i].id)) ck_copy(out->kind, sizeof out->kind, kinds[i].kind);
        IWICComponentInfo *info = NULL;
        IWICPixelFormatInfo2 *pixel = NULL;
        BOOL alpha = FALSE;
        if (SUCCEEDED(IWICBitmapFrameDecode_GetPixelFormat(frame, &format)) && SUCCEEDED(IWICImagingFactory_CreateComponentInfo(factory(), &format, &info))
            && SUCCEEDED(IWICComponentInfo_QueryInterface(info, &IID_IWICPixelFormatInfo2, (void **)&pixel)))
            IWICPixelFormatInfo2_SupportsTransparency(pixel, &alpha);
        out->alpha = alpha || !strcmp(out->kind, "gif") || !strcmp(out->kind, "ico");
        DROP(pixel), DROP(info);
    } else fail_hr(hr, "Can't read", name);
    DROP(frame), DROP(dec), DROP(stream);
    return SUCCEEDED(hr);
}
bool ck_image_look(const char *path, ck_image_facts *out) { return look(path, NULL, 0, out); }
bool ck_image_look_at(const void *data, size_t len, ck_image_facts *out) { return look(NULL, data, len, out); }

/* ---- animations. A GIF frame is only the part that changed, laid over what was shown before. ---- */
void ck_frames_free(ck_frames *f) {
    if (!f) return;
    for (size_t i = 0; i < f->n; i++) ck_image_free(f->frame[i]);
    free(f->frame), free(f->seconds), free(f);
}
static ck_frames *frames(const char *path, const void *data, size_t len) {
    IWICStream *stream;
    const char *name;
    IWICBitmapDecoder *dec = decoder(path, data, len, &stream, &name);
    if (!dec) return NULL;
    UINT count = 0;
    GUID kind = {0};
    IWICBitmapDecoder_GetFrameCount(dec, &count), IWICBitmapDecoder_GetContainerFormat(dec, &kind);
    bool gif = IsEqualGUID(&kind, &kinds[3].id) && count > 1, ok = count > 0;
    ck_frames *out = ck_calloc(1, sizeof *out);
    out->frame = ck_calloc(count ? count : 1, sizeof *out->frame), out->seconds = ck_calloc(count ? count : 1, sizeof *out->seconds);
    out->loops = 1;
    if (!ok) fail_hr((HRESULT)0x88982F60ul, "Can't read", name);
    ck_image *canvas = NULL, *before = NULL;
    if (ok && gif) {
        IWICMetadataQueryReader *notes = NULL;
        IWICBitmapDecoder_GetMetadataQueryReader(dec, &notes);
        unsigned w = noted(notes, L"/logscrdesc/Width", 0), h = noted(notes, L"/logscrdesc/Height", 0);
        PROPVARIANT app, v;
        PropVariantInit(&app), PropVariantInit(&v);
        /* how often it plays is in a block that Netscape once added: 3, 1, then the count, low byte first */
        if (notes && SUCCEEDED(IWICMetadataQueryReader_GetMetadataByName(notes, L"/appext/application", &app)) && app.vt == (VT_UI1 | VT_VECTOR) && app.caub.cElems == 11
            && (!memcmp(app.caub.pElems, "NETSCAPE2.0", 11) || !memcmp(app.caub.pElems, "ANIMEXTS1.0", 11))
            && SUCCEEDED(IWICMetadataQueryReader_GetMetadataByName(notes, L"/appext/data", &v)) && v.vt == (VT_UI1 | VT_VECTOR) && v.caub.cElems >= 4 && v.caub.pElems[0] >= 3 && v.caub.pElems[1] == 1)
            out->loops = v.caub.pElems[2] | v.caub.pElems[3] << 8;
        PropVariantClear(&app), PropVariantClear(&v);
        DROP(notes);
        ok = (canvas = ck_image_new((int)w, (int)h)) != NULL;
    }
    unsigned last_way = 0;
    int lx = 0, ly = 0, lw = 0, lh = 0; /* where the frame before was drawn */
    for (UINT i = 0; ok && i < count; i++) {
        IWICBitmapFrameDecode *frame = NULL;
        HRESULT hr = IWICBitmapDecoder_GetFrame(dec, i, &frame);
        ck_image *part = SUCCEEDED(hr) ? pixels((IWICBitmapSource *)frame, name) : NULL;
        if (FAILED(hr)) fail_hr(hr, "Can't read", name);
        if (part && !gif) {
            int turn = turn_of(frame);
            if (turn != 1) {
                ck_image *up = oriented(part, turn);
                ck_image_free(part), part = up;
            }
            out->frame[out->n++] = part, part = NULL;
        } else if (part) {
            IWICMetadataQueryReader *notes = NULL;
            IWICBitmapFrameDecode_GetMetadataQueryReader(frame, &notes);
            int x = (int)noted(notes, L"/imgdesc/Left", 0), y = (int)noted(notes, L"/imgdesc/Top", 0);
            unsigned delay = noted(notes, L"/grctlext/Delay", 0), way = noted(notes, L"/grctlext/Disposal", 0);
            DROP(notes);
            /* what the frame before asked to happen once it was shown: 2 its place is cleared, 3 what was there returns */
            if (last_way == 2) ck_image_fill(canvas, lx, ly, lw, lh, 0);
            else if (last_way == 3 && before) memcpy(canvas->px, before->px, (size_t)canvas->w * (size_t)canvas->h * 4);
            if (way == 3) {
                ck_image_free(before);
                before = ck_image_copy(canvas);
            }
            ck_image_draw(canvas, part, x, y);
            if ((out->frame[out->n] = ck_image_copy(canvas))) out->seconds[out->n++] = delay < 2 ? 0.1 : delay / 100.0; /* as browsers do: "no delay" means a tenth */
            else ok = false;
            last_way = way, lx = x, ly = y, lw = part->w, lh = part->h;
        } else ok = false;
        ck_image_free(part);
        DROP(frame);
    }
    ck_image_free(canvas), ck_image_free(before);
    DROP(dec), DROP(stream);
    if (ok) return out;
    ck_frames_free(out);
    return NULL;
}
ck_frames *ck_image_load_frames(const char *path) { return frames(path, NULL, 0); }
ck_frames *ck_image_read_frames(const void *data, size_t len) { return frames(NULL, data, len); }

/* ---- writing ---- */
static HRESULT option(IPropertyBag2 *bag, const wchar_t *name, VARTYPE type, float number, bool yes) {
    PROPBAG2 which = {0};
    VARIANT v;
    VariantInit(&v);
    which.pstrName = (LPOLESTR)(uintptr_t)name;
    v.vt = type;
    if (type == VT_R4) v.fltVal = number;
    else v.boolVal = yes ? VARIANT_TRUE : VARIANT_FALSE;
    return IPropertyBag2_Write(bag, 1, &which, &v);
}
static bool encode(const ck_image *img, const GUID *kind, int quality, IStream *to, const char *name) {
    IWICImagingFactory *f = factory();
    if (!f) return false;
    IWICBitmapEncoder *enc = NULL;
    IWICBitmapFrameEncode *frame = NULL;
    IPropertyBag2 *bag = NULL;
    bool jpeg = IsEqualGUID(kind, &kinds[1].id), bmp = IsEqualGUID(kind, &kinds[2].id), solid = jpeg || ck_image_solid(img);
    GUID want = solid ? GUID_WICPixelFormat24bppBGR : GUID_WICPixelFormat32bppBGRA, format = want;
    HRESULT hr = IWICImagingFactory_CreateEncoder(f, kind, NULL, &enc);
    if (SUCCEEDED(hr)) hr = IWICBitmapEncoder_Initialize(enc, to, WICBitmapEncoderNoCache);
    if (SUCCEEDED(hr)) hr = IWICBitmapEncoder_CreateNewFrame(enc, &frame, &bag);
    if (SUCCEEDED(hr) && jpeg) hr = option(bag, L"ImageQuality", VT_R4, (float)(quality < 1 ? 90 : quality > 100 ? 100 : quality) / 100.0f, false);
    if (SUCCEEDED(hr) && bmp && !solid) hr = option(bag, L"EnableV5Header32bppBGRA", VT_BOOL, 0, true);
    if (SUCCEEDED(hr)) hr = IWICBitmapFrameEncode_Initialize(frame, bag);
    if (SUCCEEDED(hr)) hr = IWICBitmapFrameEncode_SetSize(frame, (UINT)img->w, (UINT)img->h);
    if (SUCCEEDED(hr)) hr = IWICBitmapFrameEncode_SetPixelFormat(frame, &format);
    if (SUCCEEDED(hr) && !IsEqualGUID(&format, &want)) hr = (HRESULT)0x88982F80ul; /* it would take neither of the two layouts we write */
    /* rows in the encoder's order of colours, a few MB at a time; see-through on white where there is no alpha */
    size_t bytes = solid ? 3 : 4, stride = ((size_t)img->w * bytes + 3) & ~(size_t)3;
    UINT band = (UINT)((8u << 20) / stride);
    if (!band) band = 1;
    uint8_t *rows = SUCCEEDED(hr) ? calloc(band, stride) : NULL;
    if (SUCCEEDED(hr) && !rows) hr = E_OUTOFMEMORY;
    for (UINT y = 0; SUCCEEDED(hr) && y < (UINT)img->h; y += band) {
        UINT n = (UINT)img->h - y < band ? (UINT)img->h - y : band;
        for (UINT r = 0; r < n; r++) {
            const uint8_t *s = img->px + (size_t)(y + r) * (size_t)img->w * 4;
            uint8_t *d = rows + r * stride;
            for (int x = 0; x < img->w; x++, s += 4, d += bytes) {
                unsigned a = s[3];
                if (!solid) d[0] = s[2], d[1] = s[1], d[2] = s[0], d[3] = s[3];
                else if (a == 255) d[0] = s[2], d[1] = s[1], d[2] = s[0];
                else d[0] = (uint8_t)(times(s[2], a) + 255 - a), d[1] = (uint8_t)(times(s[1], a) + 255 - a), d[2] = (uint8_t)(times(s[0], a) + 255 - a);
            }
        }
        hr = IWICBitmapFrameEncode_WritePixels(frame, n, (UINT)stride, (UINT)(n * stride), rows);
    }
    free(rows);
    if (SUCCEEDED(hr)) hr = IWICBitmapFrameEncode_Commit(frame);
    if (SUCCEEDED(hr)) hr = IWICBitmapEncoder_Commit(enc);
    DROP(bag), DROP(frame), DROP(enc);
    return SUCCEEDED(hr) || fail_hr(hr, "Can't write", name);
}
bool ck_image_save(const ck_image *img, const char *path, int quality) {
    const char *ext = ck_ext(path);
    const GUID *kind = container(*ext == '.' ? ext + 1 : ext);
    if (!kind) return ck_fail("Can't write %s: the name should end in .png, .jpg, .bmp or .tif", path);
    IWICImagingFactory *f = factory();
    if (!f) return false;
    char *tmp = ck_format("%s.tmp", path);
    wchar_t *wtmp = ck_wide_path(tmp);
    IWICStream *stream = NULL;
    HRESULT hr = IWICImagingFactory_CreateStream(f, &stream);
    if (SUCCEEDED(hr)) hr = IWICStream_InitializeFromFilename(stream, wtmp, GENERIC_WRITE);
    bool ok = SUCCEEDED(hr) ? encode(img, kind, quality, (IStream *)stream, path) : fail_hr(hr, "Can't write", path);
    DROP(stream);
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
void *ck_image_write(const ck_image *img, const char *kind_name, int quality, size_t *len) {
    const GUID *kind = container(kind_name);
    *len = 0;
    if (!kind) return ck_fail("\"%s\" is not a kind of picture that can be written: png, jpeg, bmp or tiff", kind_name), NULL;
    IStream *stream = NULL;
    void *out = NULL;
    HRESULT hr = CreateStreamOnHGlobal(NULL, TRUE, &stream);
    if (FAILED(hr)) return fail_hr(hr, "Can't write", "a picture into memory"), NULL;
    if (encode(img, kind, quality, stream, "a picture into memory")) {
        HGLOBAL mem = NULL;
        STATSTG stat = {0};
        if (SUCCEEDED(GetHGlobalFromStream(stream, &mem)) && SUCCEEDED(IStream_Stat(stream, &stat, STATFLAG_NONAME))) {
            const void *bytes = GlobalLock(mem);
            size_t n = (size_t)stat.cbSize.QuadPart;
            if (bytes && (out = malloc(n + 1))) memcpy(out, bytes, n), *len = n;
            if (bytes) GlobalUnlock(mem);
        }
        if (!out) ck_fail("There is not enough memory to write the picture");
    }
    DROP(stream);
    return out;
}

/* ---- thumbnails ---- */
ck_image *ck_image_thumb(ck_cache *c, const char *path, int size) {
    char *full = ck_full_path(path);
    char *key = ck_format("ckimage thumb 1 %d %lld %lld %s", size, (long long)ck_file_time(path), (long long)ck_file_size(path), full ? full : path);
    size_t len = 0;
    void *kept = ck_cache_get(c, key, &len);
    ck_image *img = kept ? ck_image_read(kept, len) : NULL; /* a kept one that can't be read is made again */
    free(kept);
    if (!img && (img = ck_image_load_fit(path, size, size))) {
        void *bytes = ck_image_write(img, ck_image_solid(img) ? "jpeg" : "png", 88, &len);
        if (bytes) ck_cache_put(c, key, bytes, len); /* a cache that can't keep it is no reason to fail */
        free(bytes);
    }
    free(key), free(full);
    return img;
}

/* ---- looking alike: 9 x 8 patches of brightness, and for each whether the one to its right is brighter ---- */
uint64_t ck_image_look_hash(const ck_image *img) {
    double patch[8][9];
    for (int py = 0; py < 8; py++)
        for (int px = 0; px < 9; px++) {
            int x0 = px * img->w / 9, x1 = (px + 1) * img->w / 9, y0 = py * img->h / 8, y1 = (py + 1) * img->h / 8;
            if (x1 <= x0) x1 = x0 + 1;
            if (y1 <= y0) y1 = y0 + 1;
            uint64_t sum = 0;
            for (int y = y0; y < y1; y++)
                for (const uint8_t *s = img->px + ((size_t)y * (size_t)img->w + (size_t)x0) * 4, *end = s + (size_t)(x1 - x0) * 4; s < end; s += 4) {
                    unsigned a = s[3], light = 77u * s[0] + 150u * s[1] + 29u * s[2]; /* 0 to 65280 */
                    sum += light * a / 255 + (255 - a) * 256; /* see-through counts as white */
                }
            patch[py][px] = (double)sum / ((double)(x1 - x0) * (y1 - y0));
        }
    uint64_t bits = 0;
    for (int py = 0; py < 8; py++)
        for (int px = 0; px < 8; px++) bits = bits << 1 | (patch[py][px + 1] > patch[py][px]);
    return bits;
}
