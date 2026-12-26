/* ckimage.h - pictures: loading, saving, resizing, cropping, turning, thumbnails, and telling whether two look alike.
   Target ckit::image (it adds windowscodecs and ole32 to the link). Windows reads and writes the files, so there is
   no DLL to ship; the resizing is our own.

       ck_image *photo = ck_image_load("D:\\Photos\\a.jpg");            upright, however the camera was held
       if (!photo) show(ck_error());
       ck_image *small = ck_image_fit(photo, 1600, 1600);               at most that large, same shape
       if (!ck_image_save(small, "D:\\Out\\a.jpg", 85)) show(ck_error());
       ck_image_free(small), ck_image_free(photo);

       ck_image *t = ck_image_thumb(cache, "D:\\Photos\\a.jpg", 256);   made once, then from the cache (ckcache.h)

   A ck_image is w * h pixels of 4 bytes: red, green, blue, and alpha (255 solid, 0 see-through), row after row from
   the top. Colours are as in the file, not multiplied by alpha. Functions that give a ck_image give a new one that
   the caller frees; the one passed in stays as it was.
   Read: PNG, JPEG, BMP, GIF, TIFF, ICO, and what the PC has codecs for (WebP on Windows 10 and later; HEIC and AVIF
   with the extensions from the Microsoft Store). Written: PNG, JPEG, BMP, TIFF.
   Any thread may call these, also several at once. */
#ifndef CKIT_CKIMAGE_H
#define CKIT_CKIMAGE_H

#include "base.h"
#include "ckcache.h"

typedef struct {
    int w, h;
    uint8_t *px; /* w * h * 4 bytes: px[(y * w + x) * 4] is the red of the pixel at x, y */
} ck_image;

ck_image *ck_image_new(int w, int h); /* all see-through black. NULL (with ck_error) for a size below 1 or beyond 65535 */
ck_image *ck_image_copy(const ck_image *img);
void ck_image_free(ck_image *img);    /* nothing happens for NULL */

/* ---- reading ---- */
typedef struct {
    int w, h;      /* as it will be loaded: upright */
    int frames;    /* more than 1 for an animation */
    int turn;      /* how the file lies: 1 upright, 2 to 8 as cameras note it (EXIF orientation) */
    bool alpha;    /* the format can hold see-through pixels */
    char kind[8];  /* "png", "jpeg", "bmp", "gif", "tiff", "ico", "webp", "heif", ...: what it is, whatever its name says */
} ck_image_facts;
/* What a file holds, without loading its pixels: quick enough for a whole folder. */
bool ck_image_look(const char *path, ck_image_facts *out);
bool ck_image_look_at(const void *data, size_t len, ck_image_facts *out);

ck_image *ck_image_load(const char *path);             /* NULL with ck_error() set */
ck_image *ck_image_read(const void *data, size_t len); /* from the bytes of a file */
/* Loaded to fit into w x h, same shape, never enlarged. Much quicker than loading and then resizing, most of all for
   JPEG photos, because the decoder itself leaves out what will not be seen. For previews and thumbnails. */
ck_image *ck_image_load_fit(const char *path, int w, int h);
ck_image *ck_image_read_fit(const void *data, size_t len, int w, int h);

/* An animation (GIF): every frame as a whole picture, ready to show, with how long each stays. A file that does not
   move gives one frame. */
typedef struct {
    ck_image **frame;
    double *seconds; /* how long each one is shown */
    size_t n;
    int loops;       /* how often it plays; 0: for ever */
} ck_frames;
ck_frames *ck_image_load_frames(const char *path);
ck_frames *ck_image_read_frames(const void *data, size_t len);
void ck_frames_free(ck_frames *f);

/* ---- writing ---- */
/* The ending of the name picks the format: .png, .jpg or .jpeg, .bmp, .tif or .tiff. quality counts for JPEG, from 1 to
   100; 0 stands for 90. JPEG knows no see-through: such pixels are laid on white. The file is never half there. */
bool ck_image_save(const ck_image *img, const char *path, int quality);
/* The same into memory; kind is "png", "jpeg", "bmp" or "tiff". Caller frees. */
void *ck_image_write(const ck_image *img, const char *kind, int quality, size_t *len);

/* ---- changing ---- */
/* To exactly w x h. Smooth both ways: shrinking averages everything that falls into a pixel, enlarging stays sharp
   without stairs. The colour of see-through pixels does not leak into their neighbours. Uses all cores for large pictures. */
ck_image *ck_image_resize(const ck_image *img, int w, int h);
ck_image *ck_image_fit(const ck_image *img, int w, int h);   /* as large as fits into w x h, same shape; never enlarged */
ck_image *ck_image_cover(const ck_image *img, int w, int h); /* exactly w x h, filled: what sticks out at the sides is cut off evenly */
ck_image *ck_image_crop(const ck_image *img, int x, int y, int w, int h); /* the part that lies inside; NULL if none does */
ck_image *ck_image_turn(const ck_image *img, int quarters);  /* quarter turns clockwise; negative: the other way */
ck_image *ck_image_flip(const ck_image *img, bool upside_down); /* mirrored left to right, or top to bottom */
/* Lays src onto img with its top left at x, y, see-through where src is; what sticks out is left off. */
void ck_image_draw(ck_image *img, const ck_image *src, int x, int y);
void ck_image_fill(ck_image *img, int x, int y, int w, int h, uint32_t rgba); /* 0xRRGGBBAA; replaces, does not blend */
bool ck_image_solid(const ck_image *img);     /* no pixel is see-through at all */
void ck_image_premultiply(ck_image *img);     /* colours times alpha, in place: what most drawing code wants to be given */

/* ---- thumbnails ---- */
/* The picture at path, fitted into size x size. Made once and kept in the cache; made again by itself when the file
   changes. A whole folder is quick the second time. */
ck_image *ck_image_thumb(ck_cache *c, const char *path, int size);

/* ---- looking alike ---- */
/* 64 bits that say what a picture looks like. Pictures that look the same to the eye (another size, another format,
   saved again, a little brighter) have nearly the same bits: ck_image_apart counts the bits that differ. 0 to 5: the
   same picture; up to about 10: probably; random pictures are about 32 apart. Mirrored or turned ones do not match. */
uint64_t ck_image_look_hash(const ck_image *img);
static inline int ck_image_apart(uint64_t a, uint64_t b) { return __builtin_popcountll(a ^ b); }

#endif
