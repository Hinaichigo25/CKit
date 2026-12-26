#define __USE_MINGW_ANSI_STDIO 1
#include "ctest.h"
#include "ckimage.h"
#include "ckparallel.h"
#include "ckpath.h"
#include "cktime.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

#define TMP "tests/bin/image_tmp"
#define FIX "tests/fixtures/image/"

static uint32_t at(const ck_image *img, int x, int y) { /* 0xRRGGBBAA */
    const uint8_t *p = img->px + ((size_t)y * (size_t)img->w + (size_t)x) * 4;
    return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3];
}
static void set(ck_image *img, int x, int y, uint32_t rgba) { ck_image_fill(img, x, y, 1, 1, rgba); }
static bool same(const ck_image *a, const ck_image *b) { return a && b && a->w == b->w && a->h == b->h && !memcmp(a->px, b->px, (size_t)a->w * (size_t)a->h * 4); }
/* The largest difference in any colour of any pixel. */
static int apart(const ck_image *a, const ck_image *b) {
    if (!a || !b || a->w != b->w || a->h != b->h) return 999;
    int most = 0;
    for (size_t i = 0, n = (size_t)a->w * (size_t)a->h * 4; i < n; i++) {
        int d = abs(a->px[i] - b->px[i]);
        if (d > most) most = d;
    }
    return most;
}
/* Soft shapes in all colours, as a photo has them; with see-through parts if asked. */
static ck_image *scene(int w, int h, bool alpha, int kind) {
    ck_image *img = ck_image_new(w, h);
    for (int y = 0; y < h; y++)
        for (int x = 0; x < w; x++) {
            double u = (double)x / w, v = (double)y / h;
            int r = (int)(127 + 120 * sin(u * 7 + kind * 2.1) * cos(v * 3 + kind)), g = (int)(127 + 120 * sin(v * 5 - u * 4 + kind * 0.7)), b = (int)(255 * (kind % 2 ? u : 1 - u) * v);
            int a = alpha ? (int)(255 * fabs(sin(u * 3.14159))) : 255;
            set(img, x, y, (uint32_t)r << 24 | (uint32_t)g << 16 | (uint32_t)b << 8 | (uint32_t)a);
        }
    return img;
}
static void load_many(void *ctx, size_t from, size_t to) {
    int *wrong = ctx;
    for (size_t i = from; i < to; i++) {
        ck_image *img = i % 2 ? ck_image_load(TMP "/soft.png") : ck_image_load_fit(TMP "/photo.jpg", 64, 64);
        ck_image_facts f;
        if (!img || !ck_image_look(TMP "/soft.png", &f) || (i % 2 ? img->w != 64 || img->h != 48 : img->w != 64 || img->h != 48)) __atomic_add_fetch(wrong, 1, __ATOMIC_RELAXED);
        ck_image_free(img);
    }
}

CTEST_SUITE("pictures") {
    CTEST("made, filled, cut, turned and mirrored") {
        ck_image *img = ck_image_new(3, 2);
        CHECK(img && img->w == 3 && img->h == 2 && at(img, 2, 1) == 0);
        CHECK(!ck_image_new(0, 5) && !ck_image_new(5, -1) && !ck_image_new(70000, 1));
        CHECK_EQ_STR(ck_error(), "A picture can't be 70000 x 1 pixels");
        /* a b c
           d e f */
        const uint32_t a = 0xFF0000FF, b = 0x00FF00FF, c = 0x0000FFFF, d = 0xFFFF00FF, e = 0x00FFFF80, f = 0xFF00FF00;
        set(img, 0, 0, a), set(img, 1, 0, b), set(img, 2, 0, c), set(img, 0, 1, d), set(img, 1, 1, e), set(img, 2, 1, f);
        CHECK(!ck_image_solid(img));
        ck_image *t = ck_image_turn(img, 1); /* d a / e b / f c */
        CHECK(t && t->w == 2 && t->h == 3 && at(t, 0, 0) == d && at(t, 1, 0) == a && at(t, 0, 2) == f && at(t, 1, 2) == c);
        ck_image *back = ck_image_turn(t, -1), *round = ck_image_turn(img, 4), *half = ck_image_turn(img, 2), *other = ck_image_turn(img, -5);
        CHECK(same(back, img) && same(round, img) && half && at(half, 0, 0) == f && at(half, 2, 1) == a);
        ck_image *three = ck_image_turn(img, 3);
        CHECK(same(other, three) && three && at(three, 0, 0) == c && at(three, 1, 2) == d);
        ck_image *lr = ck_image_flip(img, false), *ud = ck_image_flip(img, true);
        CHECK(lr && at(lr, 0, 0) == c && at(lr, 2, 1) == d && ud && at(ud, 0, 0) == d && at(ud, 2, 1) == c);
        ck_image *part = ck_image_crop(img, 1, 0, 2, 1), *over = ck_image_crop(img, 2, 1, 10, 10), *neg = ck_image_crop(img, -5, -5, 6, 6);
        CHECK(part && part->w == 2 && part->h == 1 && at(part, 0, 0) == b && at(part, 1, 0) == c);
        CHECK(over && over->w == 1 && over->h == 1 && at(over, 0, 0) == f && neg && neg->w == 1 && at(neg, 0, 0) == a);
        CHECK(!ck_image_crop(img, 3, 0, 1, 1) && !ck_image_crop(img, 0, 0, 0, 1));
        ck_image *copy = ck_image_copy(img);
        CHECK(same(copy, img));
        ck_image_fill(copy, -1, -1, 3, 2, 0x11223344), ck_image_fill(copy, 2, 1, 50, 50, 0xFFFFFFFF), ck_image_fill(copy, 9, 9, 1, 1, 1);
        CHECK(at(copy, 0, 0) == 0x11223344 && at(copy, 1, 0) == 0x11223344 && at(copy, 2, 0) == c && at(copy, 2, 1) == 0xFFFFFFFF && at(copy, 0, 1) == d);
        ck_image_premultiply(copy);
        CHECK(at(copy, 0, 0) == 0x05090E44 && at(copy, 2, 0) == c);
        ck_image *all[] = {img, t, back, round, half, other, three, lr, ud, part, over, neg, copy};
        for (size_t i = 0; i < sizeof all / sizeof *all; i++) ck_image_free(all[i]);
        ck_image_free(NULL);
    }
    CTEST("one picture laid onto another") {
        ck_image *img = ck_image_new(4, 4), *src = ck_image_new(2, 2);
        ck_image_fill(img, 0, 0, 4, 4, 0x0000FFFF); /* solid blue */
        set(src, 0, 0, 0xFF0000FF), set(src, 1, 0, 0xFF000080), set(src, 0, 1, 0xFF000000), set(src, 1, 1, 0x00FF00FF);
        ck_image_draw(img, src, 1, 1);
        CHECK(at(img, 1, 1) == 0xFF0000FF && at(img, 1, 2) == 0x0000FFFF && at(img, 2, 2) == 0x00FF00FF && at(img, 0, 0) == 0x0000FFFF);
        CHECK(at(img, 2, 1) == 0x80007FFF); /* half red over blue */
        ck_image_draw(img, src, -1, -1), ck_image_draw(img, src, 3, 3), ck_image_draw(img, src, 40, 0), ck_image_draw(img, src, 0, -40); /* over the edges */
        CHECK(at(img, 0, 0) == 0x00FF00FF && at(img, 3, 3) == 0xFF0000FF);
        ck_image *clear = ck_image_new(2, 2); /* onto nothing: as it is; half onto half: more than half */
        ck_image_draw(clear, src, 0, 0);
        CHECK(same(clear, src));
        ck_image_draw(clear, src, 0, 0);
        CHECK(at(clear, 1, 0) == 0xFF0000C0);
        ck_image_free(img), ck_image_free(src), ck_image_free(clear);
    }
    CTEST("written and read back, in every format") {
        ck_remove_tree(TMP);
        CHECK(ck_make_dirs(TMP));
        ck_image *soft = scene(64, 48, true, 0), *photo = scene(640, 480, false, 1);
        static const char *const exact[] = {"png", "bmp", "tiff"};
        for (size_t i = 0; i < 3; i++) {
            for (int alpha = 0; alpha < 2; alpha++) {
                ck_image *img = alpha ? soft : photo;
                size_t len;
                void *bytes = ck_image_write(img, exact[i], 0, &len);
                CHECK(bytes && len > 100);
                ck_image *got = bytes ? ck_image_read(bytes, len) : NULL;
                CHECK(same(got, img));
                ck_image_facts f;
                CHECK(bytes && ck_image_look_at(bytes, len, &f) && f.w == img->w && f.h == img->h && f.frames == 1 && f.turn == 1 && !strcmp(f.kind, exact[i]) && f.alpha == (alpha == 1));
                ck_image_free(got), free(bytes);
            }
        }
        CHECK(ck_image_save(soft, TMP "/soft.png", 0) && ck_image_save(photo, TMP "/photo.jpg", 0) && ck_image_save(photo, TMP "/Photo \xc3\xa9.JPEG", 30));
        CHECK(ck_image_save(soft, TMP "/soft.bmp", 0) && ck_image_save(soft, TMP "/soft.tif", 0) && ck_image_save(soft, TMP "/soft.jpg", 100));
        CHECK(ck_file_size(TMP "/soft.png.tmp") == -1 && ck_file_size(TMP "/photo.jpg") > ck_file_size(TMP "/Photo \xc3\xa9.JPEG") * 2);
        ck_image *got = ck_image_load(TMP "/soft.png"), *bmp = ck_image_load(TMP "/soft.bmp"), *tif = ck_image_load(TMP "/soft.tif");
        CHECK(same(got, soft) && same(bmp, soft) && same(tif, soft));
        ck_image_free(got), ck_image_free(bmp), ck_image_free(tif);
        got = ck_image_load(TMP "/photo.jpg"); /* JPEG loses a little, and only a little */
        CHECK(apart(got, photo) <= 12);
        ck_image_free(got);
        got = ck_image_load(TMP "/Photo \xc3\xa9.JPEG");
        CHECK(apart(got, photo) <= 90 && apart(got, photo) > 2);
        ck_image_free(got);
        got = ck_image_load(TMP "/soft.jpg"); /* no see-through in JPEG: on white */
        CHECK(got && ck_image_solid(got) && (at(got, 0, 10) >> 8) > 0xF0F0F0);
        ck_image_free(got);
        ck_image_facts f;
        CHECK(ck_image_look(TMP "/photo.jpg", &f) && f.w == 640 && f.h == 480 && !strcmp(f.kind, "jpeg") && !f.alpha && f.frames == 1);
        CHECK(ck_image_look(TMP "/soft.png", &f) && f.w == 64 && f.h == 48 && !strcmp(f.kind, "png") && f.alpha);

        /* what can't be */
        CHECK(!ck_image_save(soft, TMP "/soft.gif", 0));
        CHECK_EQ_STR(ck_error(), "Can't write " TMP "/soft.gif: the name should end in .png, .jpg, .bmp or .tif");
        CHECK(!ck_image_save(soft, TMP "/no/such/folder/a.png", 0) && ck_file_size(TMP "/no") == -1);
        size_t len = 5;
        CHECK(!ck_image_write(soft, "webp", 0, &len) && len == 0);
        CHECK(!ck_image_load(TMP "/none.png") && ck_missing());
        CHECK(!ck_image_look(TMP "/none.png", &f) && ck_missing() && f.w == 0);
        CHECK(ck_write_file(TMP "/text.png", "this is no picture at all", 25) && !ck_image_load(TMP "/text.png"));
        CHECK_EQ_STR(ck_error(), "Can't read " TMP "/text.png: it is not a picture, or of a kind this PC has no reader for");
        CHECK(!ck_image_read("", 0) && !ck_image_read_frames("x", 1) && !ck_image_look_at("abc", 3, &f));
        size_t n;
        char *whole = ck_read_file(TMP "/soft.png", &n); /* a file that breaks off */
        CHECK(whole && n > 40 && !ck_image_read(whole, 20));
        CHECK(strstr(ck_error(), "Can't read the picture") != NULL);
        free(whole);
        ck_image_free(soft), ck_image_free(photo);
    }
    CTEST("resizing") {
        ck_image *flat = ck_image_new(100, 60);
        ck_image_fill(flat, 0, 0, 100, 60, 0x336699FF);
        static const int sizes[][2] = {{50, 30}, {33, 7}, {1, 1}, {250, 160}, {100, 61}, {7, 200}};
        for (size_t i = 0; i < sizeof sizes / sizeof *sizes; i++) { /* one colour stays exactly that colour, at any size */
            ck_image *r = ck_image_resize(flat, sizes[i][0], sizes[i][1]);
            CHECK(r && r->w == sizes[i][0] && r->h == sizes[i][1]);
            bool ok = r != NULL;
            for (int k = 0; ok && k < r->w * r->h; k++) ok = at(r, k % r->w, k / r->w) == 0x336699FF;
            CHECK(ok);
            ck_image_free(r);
        }
        ck_image *same_size = ck_image_resize(flat, 100, 60);
        CHECK(same(same_size, flat) && !ck_image_resize(flat, 0, 10));
        ck_image_free(same_size), ck_image_free(flat);

        ck_image *check = ck_image_new(256, 256); /* a fine checkerboard, shrunk, is its average: grey */
        for (int y = 0; y < 256; y++)
            for (int x = 0; x < 256; x++) set(check, x, y, (x + y) % 2 ? 0xFFFFFFFF : 0x000000FF);
        ck_image *grey = ck_image_resize(check, 32, 32), *grey3 = ck_image_resize(check, 85, 85);
        bool ok = grey && grey3;
        for (int k = 0; ok && k < 32 * 32; k++) ok = abs((int)(at(grey, k % 32, k / 32) >> 24) - 128) <= 1;
        CHECK(ok);
        for (int k = 0; ok && k < 85 * 85; k++) ok = abs((int)(at(grey3, k % 85, k / 85) >> 24) - 128) <= 40; /* not a whole factor: still no stripes to speak of */
        CHECK(ok);
        ck_image_free(check), ck_image_free(grey), ck_image_free(grey3);

        /* see-through red beside solid blue: the edge may fade, but must not turn purple */
        ck_image *edge = ck_image_new(64, 8);
        ck_image_fill(edge, 0, 0, 32, 8, 0xFF000000), ck_image_fill(edge, 32, 0, 32, 8, 0x0000FFFF);
        ck_image *small = ck_image_resize(edge, 16, 2), *large = ck_image_resize(edge, 200, 20);
        ok = small && large;
        for (int k = 0; ok && k < 16; k++) ok = (at(small, k, 0) & 0xFF) == 0 || (at(small, k, 0) >> 24) <= 2;
        CHECK(ok);
        for (int k = 0; ok && k < 200; k++) ok = (at(large, k, 10) & 0xFF) < 8 || (at(large, k, 10) >> 24) <= 2;
        CHECK(ok);
        CHECK(small && (at(small, 0, 0) & 0xFF) == 0 && at(small, 15, 1) == 0x0000FFFF); /* far from the edge: untouched */
        ck_image_free(edge), ck_image_free(small), ck_image_free(large);

        /* smaller and back is still the same picture, near enough; a slope stays a slope when enlarged */
        ck_image *photo = scene(640, 480, false, 1), *half = ck_image_resize(photo, 320, 240), *again = ck_image_resize(half, 640, 480);
        CHECK(apart(again, photo) <= 12);
        ck_image *tenth = ck_image_resize(photo, 64, 48), *direct = scene(64, 48, false, 1);
        CHECK(apart(tenth, direct) <= 14); /* a big step down lands where the scene drawn small is */
        ck_image_free(half), ck_image_free(again), ck_image_free(tenth), ck_image_free(direct);

        ck_image *fit = ck_image_fit(photo, 100, 100), *tall = ck_image_fit(photo, 1000, 48), *never = ck_image_fit(photo, 5000, 5000);
        CHECK(fit && fit->w == 100 && fit->h == 75 && tall && tall->w == 64 && tall->h == 48 && same(never, photo) && !ck_image_fit(photo, 0, 5));
        ck_image *cover = ck_image_cover(photo, 100, 100), *wide = ck_image_cover(photo, 300, 30), *grown = ck_image_cover(photo, 1280, 1000);
        CHECK(cover && cover->w == 100 && cover->h == 100 && wide && wide->w == 300 && wide->h == 30 && grown && grown->w == 1280 && grown->h == 1000);
        ck_image *middle = ck_image_crop(photo, 80, 0, 480, 480), *expect = middle ? ck_image_resize(middle, 100, 100) : NULL;
        CHECK(same(cover, expect)); /* cut evenly from both sides */
        ck_image *all[] = {photo, fit, tall, never, cover, wide, grown, middle, expect};
        for (size_t i = 0; i < sizeof all / sizeof *all; i++) ck_image_free(all[i]);
    }
    CTEST("a photo that lies on its side is loaded upright") {
        ck_image_facts f;
        CHECK(ck_image_look(FIX "turned.jpg", &f) && f.w == 4 && f.h == 8 && f.turn == 6 && !strcmp(f.kind, "jpeg"));
        ck_image *img = ck_image_load(FIX "turned.jpg");
        CHECK(img && img->w == 4 && img->h == 8);
        if (img) { /* stored: red on the left, blue on the right; upright: red on top */
            CHECK((at(img, 1, 1) >> 24) > 200 && ((at(img, 1, 1) >> 8) & 0xFF) < 60 && (at(img, 2, 6) >> 24) < 60 && ((at(img, 2, 6) >> 8) & 0xFF) > 200);
        }
        ck_image *fit = ck_image_load_fit(FIX "turned.jpg", 2, 100); /* fitted as it will stand */
        CHECK(fit && fit->w == 2 && fit->h == 4 && (at(fit, 0, 0) >> 24) > 200 && ((at(fit, 1, 3) >> 8) & 0xFF) > 200);
        ck_frames *one = ck_image_load_frames(FIX "turned.jpg");
        CHECK(one && one->n == 1 && one->frame[0]->w == 4 && one->frame[0]->h == 8 && one->loops == 1 && one->seconds[0] == 0);
        ck_frames_free(one), ck_image_free(img), ck_image_free(fit);
    }
    CTEST("loading to fit: the same picture as loading and resizing, only quicker") {
        ck_image *photo = scene(2400, 1800, false, 2);
        CHECK(photo && ck_image_save(photo, TMP "/large.jpg", 92) && ck_image_save(photo, TMP "/large.png", 0));
        static const char *const files[] = {TMP "/large.jpg", TMP "/large.png"};
        for (int i = 0; i < 2; i++) {
            ck_image *whole = ck_image_load(files[i]), *slow = whole ? ck_image_fit(whole, 200, 200) : NULL;
            double t0 = ck_seconds();
            ck_image *quick = ck_image_load_fit(files[i], 200, 200);
            double t1 = ck_seconds();
            ck_image *again = ck_image_load(files[i]);
            double t2 = ck_seconds();
            CHECK(quick && quick->w == 200 && quick->h == 150 && apart(quick, slow) <= 6);
            printf("  %s 2400 x 1800 to fit 200: %.1f ms, loading it whole %.1f ms\n", i ? "png" : "jpeg", (t1 - t0) * 1000, (t2 - t1) * 1000);
            ck_image *larger = ck_image_load_fit(files[i], 9999, 9999);
            CHECK(same(larger, whole)); /* never enlarged */
            ck_image_free(whole), ck_image_free(slow), ck_image_free(quick), ck_image_free(again), ck_image_free(larger);
        }
        size_t len;
        char *bytes = ck_read_file(TMP "/large.jpg", &len);
        ck_image *mem = bytes ? ck_image_read_fit(bytes, len, 100, 50) : NULL;
        CHECK(mem && mem->w == 67 && mem->h == 50 && !ck_image_load_fit(TMP "/large.jpg", 0, 0));
        free(bytes), ck_image_free(mem);
        double t0 = ck_seconds();
        ck_image *half = ck_image_resize(photo, 1200, 900);
        double t1 = ck_seconds();
        ck_image *thumb = ck_image_resize(photo, 200, 150);
        double t2 = ck_seconds();
        printf("  resizing 2400 x 1800: to half %.1f ms, to 200 x 150 %.1f ms\n", (t1 - t0) * 1000, (t2 - t1) * 1000);
        ck_image_free(half), ck_image_free(thumb), ck_image_free(photo);
    }
    CTEST("an animation: every frame whole, with its time") {
        ck_frames *f = ck_image_load_frames(FIX "anim.gif");
        CHECK(f && f->n == 3 && f->loops == 2);
        if (f && f->n == 3) {
            CHECK(fabs(f->seconds[0] - 0.1) < 1e-9 && fabs(f->seconds[1] - 0.25) < 1e-9 && fabs(f->seconds[2] - 0.1) < 1e-9); /* "no delay" is a tenth */
            for (int i = 0; i < 3; i++) CHECK(f->frame[i]->w == 4 && f->frame[i]->h == 4);
            CHECK(at(f->frame[0], 0, 0) == 0xFF0000FF && at(f->frame[0], 3, 3) == 0xFF0000FF);
            CHECK(at(f->frame[1], 0, 0) == 0x0000FFFF && at(f->frame[1], 1, 1) == 0x0000FFFF && at(f->frame[1], 2, 2) == 0xFF0000FF && at(f->frame[1], 3, 0) == 0xFF0000FF);
            CHECK(at(f->frame[2], 0, 0) == 0x00FF00FF && at(f->frame[2], 3, 3) == 0x00FF00FF);
        }
        ck_frames_free(f);
        f = ck_image_load_frames(FIX "clear.gif"); /* the first frame is taken away before the second */
        CHECK(f && f->n == 2 && f->loops == 0);
        if (f && f->n == 2) CHECK(at(f->frame[0], 2, 2) == 0xFF0000FF && (at(f->frame[1], 0, 0) & 0xFF) == 0 && at(f->frame[1], 1, 1) == 0xFFFF00FF && (at(f->frame[1], 3, 3) & 0xFF) == 0);
        ck_frames_free(f);
        ck_image_facts facts;
        CHECK(ck_image_look(FIX "anim.gif", &facts) && facts.frames == 3 && facts.w == 4 && !strcmp(facts.kind, "gif"));
        ck_image *first = ck_image_load(FIX "anim.gif");
        CHECK(first && at(first, 1, 1) == 0xFF0000FF);
        ck_image_free(first);
        size_t len;
        char *bytes = ck_read_file(FIX "anim.gif", &len);
        f = bytes ? ck_image_read_frames(bytes, len) : NULL;
        CHECK(f && f->n == 3);
        ck_frames_free(f), free(bytes);
        ck_frames_free(NULL);
        CHECK(!ck_image_load_frames(TMP "/none.gif") && ck_missing());
    }
    CTEST("thumbnails are made once") {
        ck_cache *c = ck_cache_open(TMP "/thumbs", NULL);
        CHECK(c != NULL);
        if (!c) return;
        double t0 = ck_seconds();
        ck_image *first = ck_image_thumb(c, TMP "/large.jpg", 128);
        double t1 = ck_seconds();
        ck_image *second = ck_image_thumb(c, TMP "/large.jpg", 128);
        double t2 = ck_seconds();
        printf("  thumbnail of a 2400 x 1800 jpeg: made in %.1f ms, from the cache in %.2f ms\n", (t1 - t0) * 1000, (t2 - t1) * 1000);
        CHECK(first && first->w == 128 && first->h == 96 && apart(first, second) <= 16 && ck_cache_count(c) == 1);
        ck_image *other = ck_image_thumb(c, TMP "/large.jpg", 64), *clear = ck_image_thumb(c, TMP "/soft.png", 32), *clear2 = ck_image_thumb(c, TMP "/soft.png", 32);
        CHECK(other && other->w == 64 && ck_cache_count(c) == 3 && clear && !ck_image_solid(clear) && same(clear, clear2)); /* see-through ones are kept exactly */
        ck_image *red = ck_image_new(40, 40); /* the file changes: so does its thumbnail */
        ck_image_fill(red, 0, 0, 40, 40, 0xFF0000FF);
        ck_sleep(0.02);
        CHECK(ck_image_save(red, TMP "/soft.png", 0));
        ck_image *changed = ck_image_thumb(c, TMP "/soft.png", 32);
        CHECK(changed && changed->w == 32 && (at(changed, 5, 5) >> 24) > 250 && ((at(changed, 5, 5) >> 16) & 0xFF) < 5);
        CHECK(!ck_image_thumb(c, TMP "/none.png", 32) && ck_missing());
        ck_image *soft = scene(64, 48, true, 0); /* as it was, for the tests that follow */
        CHECK(ck_image_save(soft, TMP "/soft.png", 0));
        ck_image *all[] = {first, second, other, clear, clear2, red, changed, soft};
        for (size_t i = 0; i < sizeof all / sizeof *all; i++) ck_image_free(all[i]);
        ck_cache_close(c);
    }
    CTEST("pictures that look alike") {
        ck_image *a = scene(640, 480, false, 1), *b = scene(640, 480, false, 2), *c = scene(640, 480, false, 3);
        uint64_t ha = ck_image_look_hash(a), hb = ck_image_look_hash(b), hc = ck_image_look_hash(c);
        ck_image *small = ck_image_resize(a, 97, 61), *large = ck_image_resize(a, 1000, 900), *bright = ck_image_copy(a);
        for (size_t i = 0; i < (size_t)640 * 480 * 4; i++)
            if (i % 4 != 3) bright->px[i] = (uint8_t)(bright->px[i] > 225 ? 255 : bright->px[i] + 30);
        size_t len;
        void *jpg = ck_image_write(a, "jpeg", 20, &len);
        ck_image *lossy = jpg ? ck_image_read(jpg, len) : NULL, *mirror = ck_image_flip(a, false);
        CHECK(ck_image_apart(ha, ha) == 0 && ck_image_apart(ha, ck_image_look_hash(small)) <= 5 && ck_image_apart(ha, ck_image_look_hash(large)) <= 5);
        CHECK(ck_image_apart(ha, ck_image_look_hash(bright)) <= 5 && lossy && ck_image_apart(ha, ck_image_look_hash(lossy)) <= 5);
        CHECK(ck_image_apart(ha, hb) > 12 && ck_image_apart(ha, hc) > 12 && ck_image_apart(hb, hc) > 12 && ck_image_apart(ha, ck_image_look_hash(mirror)) > 12);
        ck_image *dot = ck_image_new(1, 1), *line = ck_image_new(3, 1); /* too small for patches: no crash, and some answer */
        ck_image_look_hash(dot), ck_image_look_hash(line);
        ck_image *all[] = {a, b, c, small, large, bright, lossy, mirror, dot, line};
        for (size_t i = 0; i < sizeof all / sizeof *all; i++) ck_image_free(all[i]);
        free(jpg);
    }
    CTEST("many threads at once") {
        ck_image *photo = scene(640, 480, false, 1);
        CHECK(ck_image_save(photo, TMP "/photo.jpg", 0));
        ck_image_free(photo);
        int wrong = 0;
        ck_parallel(48, 1, load_many, &wrong);
        CHECK_EQ_INT(wrong, 0);
        ck_remove_tree(TMP);
    }
}
CTEST_MAIN()
