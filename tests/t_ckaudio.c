#define __USE_MINGW_ANSI_STDIO 1
#include "ctest.h"
#include "ckaudio.h"
#include "ckpath.h"
#include "cktime.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

#define TMP "tests/bin/audio_tmp"
#define PI 3.14159265358979323846

/* The pitch of one channel, from how often it crosses zero going up. */
static double pitch(const float *samples, size_t frames, int channels, int rate) {
    size_t ups = 0, first = 0, last = 0;
    for (size_t i = 1; i < frames; i++)
        if (samples[(i - 1) * (size_t)channels] < 0 && samples[i * (size_t)channels] >= 0) {
            if (!ups) first = i;
            last = i, ups++;
        }
    return ups > 1 ? (double)(ups - 1) * rate / (double)(last - first) : 0;
}
static double pitch_of(const ck_sound *s) { return pitch(s->samples, s->frames, s->channels, s->rate); }
static double loudness(const float *samples, size_t n) {
    double sum = 0;
    for (size_t i = 0; i < n; i++) sum += (double)samples[i] * samples[i];
    return n ? sqrt(sum / (double)n) : 0;
}
static bool near(double a, double b, double by) { return fabs(a - b) <= by; }
/* A steady tone without faded ends, so that every sample is known. */
static ck_sound *steady(double hz, double seconds, int rate, int channels) {
    ck_sound *s = ck_sound_new(rate, channels, (size_t)(seconds * rate));
    for (size_t i = 0; s && i < s->frames; i++)
        for (int c = 0; c < channels; c++) s->samples[i * (size_t)channels + (size_t)c] = (float)(0.5 * sin(2 * PI * hz * (c + 1) * (double)i / rate)); /* each channel an octave up */
    return s;
}
/* The largest difference between two sounds of the same shape. */
static double differ(const ck_sound *a, const ck_sound *b) {
    if (!a || !b || a->rate != b->rate || a->channels != b->channels || a->frames != b->frames) return 99;
    double most = 0;
    for (size_t i = 0, n = a->frames * (size_t)a->channels; i < n; i++) most = fmax(most, fabs((double)a->samples[i] - b->samples[i]));
    return most;
}
/* Takes what a silent output would play until the voice has ended, or for at most `limit` seconds of sound. */
static float *heard(ck_audio *a, ck_voice v, double limit, size_t *frames) {
    size_t cap = (size_t)(limit * ck_audio_rate(a)), n = 0;
    float *out = calloc(cap * 2 + 2, sizeof(float));
    double started = ck_seconds();
    while (n < cap && ck_voice_playing(a, v) && ck_seconds() - started < 20) {
        size_t piece = cap - n < 480 ? cap - n : 480;
        double before = ck_voice_at(a, v);
        ck_audio_render(a, out + n * 2, piece);
        if (ck_voice_at(a, v) == before && loudness(out + n * 2, piece * 2) == 0) ck_sleep(0.002); /* a file that is still being read: wait for it */
        else n += piece;
    }
    *frames = n;
    return out;
}

CTEST_SUITE("sound") {
    CTEST("made, cut, joined, faded and measured") {
        ck_sound *s = ck_sound_tone(440, 1, 0.8);
        CHECK(s && s->rate == 48000 && s->channels == 1 && s->frames == 48000 && ck_sound_seconds(s) == 1);
        CHECK(near(ck_sound_peak(s), 0.8, 0.001) && near(ck_sound_rms(s), 0.8 * 0.7071, 0.01) && near(pitch_of(s), 440, 0.5));
        CHECK(s->samples[0] == 0 && fabsf(s->samples[10]) < 0.02f && fabsf(s->samples[47990]) < 0.02f); /* no click at either end */
        CHECK(!ck_sound_new(0, 1, 10) && !ck_sound_new(48000, 0, 10) && !ck_sound_new(48000, 99, 10));
        CHECK_EQ_STR(ck_error(), "A sound can't have 48000 frames a second and 99 channels");
        ck_sound *part = ck_sound_part(s, 0.25, 0.5), *tail = ck_sound_part(s, 0.9, 5), *head = ck_sound_part(s, -1, 1.5);
        CHECK(part && part->frames == 24000 && part->samples[0] == s->samples[12000] && part->samples[23999] == s->samples[35999]);
        CHECK(tail && tail->frames == 4800 && head && head->frames == 24000 && !ck_sound_part(s, 2, 1) && !ck_sound_part(s, 0.5, 0));
        ck_sound *both = ck_sound_join(part, tail);
        CHECK(both && both->frames == 28800 && both->samples[24000] == tail->samples[0]);
        ck_sound *copy = ck_sound_copy(s);
        ck_sound_gain(copy, 0.5);
        CHECK(near(ck_sound_peak(copy), 0.4, 0.001));
        ck_sound_fade(copy, 0.5, 0.25);
        CHECK(copy->samples[0] == 0 && fabsf(copy->samples[12000]) <= 0.2f + 1e-4f && near(loudness(copy->samples + 24000, 12000), 0.4 * 0.7071, 0.01) && fabsf(copy->samples[47000]) < 0.04f);
        float low[100], high[100];
        ck_sound_wave(s, low, high, 100);
        CHECK(near(high[50], 0.8, 0.01) && near(low[50], -0.8, 0.01) && high[0] < 0.8f && high[0] > 0.3f);
        ck_sound_wave(part, low, high, 100); /* more columns than... no: fewer frames a column */
        float one_low[3], one_high[3];
        ck_sound *tiny = ck_sound_new(48000, 2, 2);
        tiny->samples[0] = 0.5f, tiny->samples[1] = -0.25f, tiny->samples[2] = 0.1f, tiny->samples[3] = 0.9f;
        ck_sound_wave(tiny, one_low, one_high, 3); /* more columns than frames */
        CHECK(one_high[0] == 0.5f && one_low[0] == -0.25f && one_high[2] == 0.9f && near(ck_sound_peak(tiny), 0.9, 1e-6));
        ck_sound *none = ck_sound_new(44100, 2, 0);
        CHECK(none && ck_sound_peak(none) == 0 && ck_sound_rms(none) == 0);
        ck_sound *all[] = {s, part, tail, head, both, copy, tiny, none};
        for (size_t i = 0; i < sizeof all / sizeof *all; i++) ck_sound_free(all[i]);
        ck_sound_free(NULL);
    }
    CTEST("another rate and other channels") {
        ck_sound *s = steady(1000, 1, 48000, 1);
        ck_sound *down = ck_sound_convert(s, 44100, 0), *up = ck_sound_convert(s, 96000, 0), *low = ck_sound_convert(s, 8000, 0);
        CHECK(down && down->rate == 44100 && down->frames == 44100 && near(pitch_of(down), 1000, 0.5) && near(loudness(down->samples + 2000, 40000), 0.3536, 0.002));
        CHECK(up && up->frames == 96000 && near(pitch_of(up), 1000, 0.5) && near(loudness(up->samples + 4000, 88000), 0.3536, 0.002));
        CHECK(low && low->frames == 8000 && near(pitch_of(low), 1000, 1) && near(loudness(low->samples + 400, 7200), 0.3536, 0.003));
        ck_sound *back = down ? ck_sound_convert(down, 48000, 0) : NULL; /* there and back: the same sound, but for its very ends */
        double worst = 0;
        for (size_t i = 500; back && i < 47500; i++) worst = fmax(worst, fabs((double)back->samples[i] - s->samples[i]));
        CHECK(back && back->frames == 48000 && worst < 0.002);
        /* a tone too high for the new rate is taken out, not folded down into a false one */
        ck_sound *high = steady(15000, 1, 48000, 1), *gone = ck_sound_convert(high, 16000, 0);
        CHECK(gone && loudness(gone->samples + 800, 14400) < 0.002);
        ck_sound *stereo = steady(500, 0.5, 48000, 2), *mono = ck_sound_convert(stereo, 0, 1), *wide = ck_sound_convert(s, 0, 2), *six = ck_sound_convert(stereo, 0, 6);
        CHECK(mono && mono->channels == 1 && mono->frames == 24000 && near(mono->samples[100], (stereo->samples[200] + stereo->samples[201]) / 2, 1e-6));
        CHECK(wide && wide->channels == 2 && wide->samples[200] == s->samples[100] && wide->samples[201] == s->samples[100]);
        CHECK(six && six->channels == 6 && six->samples[600] == stereo->samples[200] && six->samples[601] == stereo->samples[201] && six->samples[602] == 0);
        ck_sound *two = six ? ck_sound_convert(six, 44100, 2) : NULL, *same = ck_sound_convert(s, 0, 0);
        CHECK(two && two->channels == 2 && two->rate == 44100 && near(pitch_of(two), 500, 1) && differ(same, s) == 0);
        CHECK(!ck_sound_convert(s, 12, 1) && !ck_sound_convert(s, 48000, 40));
        ck_sound *joined = ck_sound_join(s, stereo); /* the second is made to fit the first */
        CHECK(joined && joined->channels == 1 && joined->frames == 72000);
        ck_sound *all[] = {s, down, up, low, back, high, gone, stereo, mono, wide, six, two, same, joined};
        for (size_t i = 0; i < sizeof all / sizeof *all; i++) ck_sound_free(all[i]);
    }
    CTEST("WAV files of every kind") {
        ck_remove_tree(TMP);
        CHECK(ck_make_dirs(TMP));
        ck_sound *s = steady(441, 0.5, 44100, 2);
        size_t len;
        uint8_t *wav = ck_sound_write_wav(s, &len);
        CHECK(wav && len == 44 + 22050 * 4 && !memcmp(wav, "RIFF", 4));
        ck_sound *got = wav ? ck_sound_read(wav, len) : NULL;
        CHECK(differ(got, s) < 1.0 / 32000);
        ck_sound_free(got);
        CHECK(ck_sound_save(s, TMP "/a \xc3\xa9.wav", 0) && ck_file_size(TMP "/a \xc3\xa9.wav") == (int64_t)len && ck_file_size(TMP "/a \xc3\xa9.wav.tmp.wav") == -1);
        got = ck_sound_load(TMP "/a \xc3\xa9.wav");
        CHECK(differ(got, s) < 1.0 / 32000);
        ck_sound_free(got);
        ck_sound_facts f;
        CHECK(ck_sound_look(TMP "/a \xc3\xa9.wav", &f) && f.rate == 44100 && f.channels == 2 && near(f.seconds, 0.5, 0.001) && f.kbps == 1411 && !f.title[0] && !f.artist[0]);
        /* other sample sizes, written here by hand: 8 bits, 24 bits, 32-bit floats, and the long header */
        static const struct { int format, bits; double exact; } kinds[] = {{1, 8, 1.0 / 100}, {1, 24, 1e-6}, {1, 32, 1e-6}, {3, 32, 0}, {3, 64, 1e-7}, {0xFFFE, 24, 1e-6}};
        for (size_t k = 0; wav && k < sizeof kinds / sizeof *kinds; k++) {
            int bytes = kinds[k].bits / 8, format = kinds[k].format, head = format == 0xFFFE ? 68 : 44;
            size_t n = s->frames * 2;
            uint8_t *w = calloc(1, (size_t)head + n * (size_t)bytes + 9), *d = w + head;
            uint32_t h[] = {0x46464952, (uint32_t)((size_t)head - 8 + n * (size_t)bytes), 0x45564157, 0x20746d66, (uint32_t)(head - 28), (uint32_t)format | 2u << 16, 44100, (uint32_t)(44100 * 2 * bytes), (uint32_t)(2 * bytes) | (uint32_t)kinds[k].bits << 16};
            memcpy(w, h, 36);
            if (format == 0xFFFE) w[36] = 22, w[38] = (uint8_t)kinds[k].bits, w[40] = 3, w[44] = 1; /* the real coding: plain */
            memcpy(w + head - 8, "data", 4);
            uint32_t size = (uint32_t)(n * (size_t)bytes);
            memcpy(w + head - 4, &size, 4);
            for (size_t i = 0; i < n; i++, d += bytes) {
                double v = s->samples[i];
                if (format == 3 && bytes == 4) memcpy(d, &s->samples[i], 4);
                else if (format == 3) memcpy(d, &v, 8);
                else if (bytes == 1) d[0] = (uint8_t)(128 + lrint(v * 127));
                else {
                    int32_t q = (int32_t)llrint(v * (bytes == 3 ? 8388607.0 : 2147483647.0));
                    memcpy(d, &q, (size_t)bytes);
                }
            }
            got = ck_sound_read(w, (size_t)head + n * (size_t)bytes);
            CHECK(differ(got, s) <= kinds[k].exact);
            ck_sound_free(got), free(w);
        }
        got = wav ? ck_sound_read(wav, len - 1000) : NULL; /* a recording that was cut off: what is there */
        CHECK(got && got->frames == 22050 - 250);
        ck_sound_free(got);
        CHECK(!ck_sound_read("RIFF\0\0\0\0WAVEjunk", 16));
        CHECK_EQ_STR(ck_error(), "Can't read the sound: it is a WAV file without sound in it");
        CHECK(!ck_sound_load(TMP "/none.wav") && ck_missing() && !ck_sound_look(TMP "/none.mp3", &f) && ck_missing());
        CHECK(ck_write_file(TMP "/text.mp3", "this is no sound at all, however it is named", 44) && !ck_sound_load(TMP "/text.mp3"));
        CHECK(strstr(ck_error(), "Can't read " TMP "/text.mp3") != NULL);
        CHECK(!ck_sound_save(s, TMP "/a.ogg", 0));
        CHECK_EQ_STR(ck_error(), "Can't write " TMP "/a.ogg: the name should end in .wav, .flac or .m4a");
        CHECK(!ck_sound_save(s, TMP "/no/such/a.wav", 0));
        free(wav), ck_sound_free(s);
    }
    CTEST("FLAC and M4A, through Windows' codecs") {
        ck_sound *s = steady(441, 2, 44100, 2), *odd = steady(300, 1, 22050, 1);
        ck_sound_facts f;
        CHECK(ck_sound_save(s, TMP "/a.flac", 0));
        ck_sound *got = ck_sound_load(TMP "/a.flac");
        CHECK(differ(got, s) < 1e-6); /* nothing lost */
        CHECK(ck_file_size(TMP "/a.flac") > 1000 && ck_file_size(TMP "/a.flac") < (int64_t)s->frames * 4 && ck_file_size(TMP "/a.flac.tmp.flac") == -1);
        CHECK(ck_sound_look(TMP "/a.flac", &f) && f.rate == 44100 && f.channels == 2 && near(f.seconds, 2, 0.01));
        ck_sound_free(got);
        size_t len;
        char *bytes = ck_read_file(TMP "/a.flac", &len);
        got = bytes ? ck_sound_read(bytes, len) : NULL; /* from memory, with no name to go by */
        CHECK(differ(got, s) < 1e-6);
        ck_sound_free(got), free(bytes);

        CHECK(ck_sound_save(s, TMP "/a.m4a", 128));
        got = ck_sound_load(TMP "/a.m4a");
        CHECK(got && got->rate == 44100 && got->channels == 2 && near(ck_sound_seconds(got), 2, 0.1));
        if (got && got->frames > 60000) { /* lossy: the same tone at the same loudness, not the same samples */
            CHECK(near(pitch(got->samples + 8000, 40000, 2, 44100), 441, 1) && near(pitch(got->samples + 8001, 40000, 2, 44100), 882, 2) && near(loudness(got->samples + 8000, 80000), 0.3536, 0.01));
        }
        CHECK(ck_sound_look(TMP "/a.m4a", &f) && near(f.seconds, 2, 0.1) && f.kbps > 60 && f.kbps < 200 && ck_file_size(TMP "/a.m4a") < 60000);
        ck_sound_free(got);
        CHECK(ck_sound_save(odd, TMP "/odd.m4a", 0)); /* a rate AAC does not take: converted on the way */
        got = ck_sound_load(TMP "/odd.m4a");
        CHECK(got && got->rate == 48000 && got->channels == 1 && near(pitch(got->samples + 8000, 30000, 1, 48000), 300, 1));
        ck_sound_free(got), ck_sound_free(s), ck_sound_free(odd);
    }
    CTEST("playing, as a silent output hears it") {
        ck_audio *a = ck_audio_open(&(ck_audio_how){.silent = true});
        CHECK(a && ck_audio_rate(a) == 48000 && ck_audio_playing(a) == 0 && !ck_audio_open(&(ck_audio_how){.silent = true, .rate = 5}));
        if (!a) return;
        ck_sound *s = steady(480, 0.5, 48000, 2), *mono = steady(480, 0.5, 48000, 1);
        float out[4800 * 2];
        ck_audio_render(a, out, 4800);
        CHECK(loudness(out, 9600) == 0); /* nothing plays: silence */
        ck_voice v = ck_audio_play(a, s, NULL);
        CHECK(v && ck_voice_playing(a, v) && ck_audio_playing(a) == 1 && ck_voice_at(a, v) == 0 && near(ck_voice_length(a, v), 0.5, 1e-9));
        ck_audio_render(a, out, 4800);
        CHECK(!memcmp(out, s->samples, sizeof out) && near(ck_voice_at(a, v), 0.1, 1e-9)); /* at its own rate: sample for sample */
        ck_voice_pause(a, v, true);
        ck_audio_render(a, out, 4800);
        CHECK(loudness(out, 9600) == 0 && near(ck_voice_at(a, v), 0.1, 1e-9) && ck_voice_playing(a, v));
        ck_voice_pause(a, v, false);
        ck_voice_seek(a, v, 0.4);
        ck_audio_render(a, out, 4800);
        CHECK(!memcmp(out, s->samples + 19200 * 2, sizeof out) && !ck_voice_playing(a, v) && ck_voice_at(a, v) == -1 && ck_voice_length(a, v) == -1 && ck_audio_playing(a) == 0);
        ck_voice_stop(a, v, 0), ck_voice_pause(a, v, true), ck_voice_volume(a, v, 1, 0), ck_voice_seek(a, v, 0), ck_voice_stop(a, 0, 0); /* one that has ended: nothing happens */

        ck_audio_volume(a, 0); /* set before anything plays: not even the first moment is heard */
        v = ck_audio_play(a, s, NULL);
        ck_audio_render(a, out, 4800);
        CHECK(loudness(out, 9600) == 0);
        ck_voice_stop(a, v, 0), ck_audio_render(a, out, 4800), ck_audio_volume(a, 1);

        /* volume, left and right, and the volume of everything */
        v = ck_audio_play(a, mono, &(ck_play_how){.volume = 0.5, .pan = -1});
        ck_audio_render(a, out, 4800);
        CHECK(out[200] == mono->samples[100] * 0.5f && out[201] == 0);
        ck_voice_pan(a, v, 0.5);
        ck_audio_render(a, out, 4800);
        CHECK(near(out[200], mono->samples[4900] * 0.25, 1e-6) && near(out[201], mono->samples[4900] * 0.5, 1e-6));
        ck_voice_pan(a, v, 0), ck_voice_volume(a, v, 1, 0.05); /* reached in a twentieth of a second, not in a jump */
        ck_audio_render(a, out, 4800);
        CHECK(fabsf(out[2]) < fabsf(mono->samples[9601]) * 0.6f && near(out[4000 * 2], mono->samples[13600], 1e-5));
        ck_audio_volume(a, 0.5);
        ck_audio_render(a, out, 4800); /* glides there during the next piece */
        ck_audio_render(a, out, 2400);
        CHECK(near(out[100], mono->samples[19250] * 0.5, 1e-6));
        ck_audio_volume(a, 1);
        ck_audio_render(a, out, 2400);
        ck_voice_stop(a, v, 0);
        ck_audio_render(a, out, 4800);
        CHECK(!ck_voice_playing(a, v) && loudness(out + 1000, 8000) == 0 && fabsf(out[2] - out[0]) < 0.1f); /* "at once" is a few milliseconds, with no jump */

        /* twice as fast is an octave up; a sound at another rate keeps its pitch; a loop goes round */
        v = ck_audio_play(a, s, &(ck_play_how){.speed = 2, .loop = true});
        ck_audio_render(a, out, 4800);
        CHECK(near(pitch(out, 4800, 2, 48000), 960, 3) && near(pitch(out + 1, 4800, 2, 48000), 1920, 6));
        for (int i = 0; i < 10; i++) ck_audio_render(a, out, 4800);
        CHECK(ck_voice_playing(a, v) && ck_voice_at(a, v) < 0.5 && near(loudness(out, 9600), 0.3536, 0.01));
        ck_voice_speed(a, v, 0.5);
        ck_audio_render(a, out, 4800);
        CHECK(near(pitch(out, 4800, 2, 48000), 240, 3));
        ck_voice_stop(a, v, 0.05); /* fades out */
        ck_audio_render(a, out, 4800);
        CHECK(!ck_voice_playing(a, v) && loudness(out, 2000) > loudness(out + 3000, 1600) * 2 && loudness(out + 5000, 4600) == 0);
        ck_sound *cd = steady(441, 0.5, 44100, 1);
        v = ck_audio_play(a, cd, &(ck_play_how){.from = 0.1, .fade_in = 0.05});
        CHECK(near(ck_voice_at(a, v), 0.1, 1e-9));
        ck_audio_render(a, out, 4800);
        CHECK(near(pitch(out + 4800, 2400, 2, 48000), 441, 3) && fabsf(out[20]) < 0.01f && loudness(out, 1000) < loudness(out + 6000, 3600) / 2 && near(ck_voice_at(a, v), 0.2, 1e-6));
        ck_voice_stop(a, v, 0);
        ck_audio_render(a, out, 4800);

        /* started paused; many at once; louder than full is cut, not wrapped; freed while it plays */
        v = ck_audio_play(a, mono, &(ck_play_how){.paused = true});
        ck_audio_render(a, out, 4800);
        CHECK(loudness(out, 9600) == 0 && ck_voice_at(a, v) == 0);
        ck_voice_stop(a, v, 5);
        CHECK(!ck_voice_playing(a, v)); /* a paused one stops at once: there is nothing to fade */
        ck_voice many[8];
        for (int i = 0; i < 8; i++) many[i] = ck_audio_play(a, mono, NULL);
        CHECK(ck_audio_playing(a) == 8 && many[7] != many[0]);
        ck_audio_render(a, out, 4800);
        float most = 0;
        for (int i = 0; i < 9600; i++) most = fmaxf(most, fabsf(out[i]));
        CHECK(most == 1.0f);
        ck_audio_stop_all(a, 0);
        ck_audio_render(a, out, 4800);
        CHECK(ck_audio_playing(a) == 0);
        ck_sound *brief = steady(480, 0.2, 48000, 1);
        float first = brief->samples[100];
        v = ck_audio_play(a, brief, NULL);
        ck_sound_free(brief); /* it plays on to its end */
        ck_audio_render(a, out, 4800);
        CHECK(out[200] == first && ck_voice_playing(a, v));
        ck_audio_render(a, out, 4800), ck_audio_render(a, out, 4800);
        CHECK(!ck_voice_playing(a, v));
        ck_sound *empty = ck_sound_new(48000, 1, 0);
        CHECK(!ck_audio_play(a, empty, NULL));
        v = ck_audio_play(a, s, &(ck_play_how){.loop = true}); /* closing with something still playing */
        ck_sound_free(empty), ck_sound_free(s), ck_sound_free(mono), ck_sound_free(cd);
        ck_audio_close(a);
        ck_audio_close(NULL);
    }
    CTEST("a file played as it is read") {
        ck_audio *a = ck_audio_open(&(ck_audio_how){.silent = true, .rate = 44100});
        ck_sound *s = steady(441, 3, 44100, 2);
        CHECK(a && s && ck_sound_save(s, TMP "/long.wav", 0) && ck_sound_save(s, TMP "/long.flac", 0));
        if (!a || !s) return;
        static const char *const files[] = {TMP "/long.wav", TMP "/long.flac", TMP "/a.m4a"};
        for (int i = 0; i < 3; i++) {
            ck_voice v = ck_audio_play_file(a, files[i], NULL);
            CHECK(v && ck_voice_playing(a, v) && near(ck_voice_length(a, v), i == 2 ? 2 : 3, 0.1));
            size_t n;
            float *out = heard(a, v, 5, &n);
            CHECK(!ck_voice_playing(a, v) && near((double)n / 44100, i == 2 ? 2 : 3, 0.1));
            CHECK(n > 80000 && near(pitch(out + 8000, 60000, 2, 44100), 441, 0.5) && near(loudness(out + 8000, 120000), 0.3536, 0.01));
            if (i < 2 && n >= 132300) { /* exact formats: what is heard is the file, sample for sample */
                double worst = 0;
                for (size_t k = 0; k < 132300 * 2; k++) worst = fmax(worst, fabs((double)out[k] - s->samples[k]));
                CHECK(worst < 1.0 / 30000);
            }
            free(out);
        }
        /* from the middle, to another place, twice as fast, and round and round */
        ck_voice v = ck_audio_play_file(a, TMP "/long.wav", &(ck_play_how){.from = 2.5});
        size_t n;
        float *out = heard(a, v, 5, &n);
        CHECK(near((double)n / 44100, 0.5, 0.05) && near(out[2000], s->samples[(110250 + 1000) * 2], 1.0 / 30000));
        free(out);
        v = ck_audio_play_file(a, TMP "/long.flac", &(ck_play_how){.speed = 2});
        out = heard(a, v, 0.5, &n);
        CHECK(near(ck_voice_at(a, v), 1, 0.02) && near(pitch(out + 4000, 16000, 2, 44100), 882, 2));
        free(out);
        ck_voice_seek(a, v, 2.75);
        out = heard(a, v, 5, &n);
        CHECK(near((double)n / 44100, 0.125, 0.03) && !ck_voice_playing(a, v));
        free(out);
        v = ck_audio_play_file(a, TMP "/long.wav", &(ck_play_how){.loop = true, .from = 2});
        out = heard(a, v, 4, &n);
        CHECK(n == 4 * 44100 && ck_voice_playing(a, v) && near(ck_voice_at(a, v), 0, 0.05) && near(loudness(out + 300000, 50000), 0.3536, 0.01)); /* 2 to 3, then 0 to 3 */
        free(out);
        ck_voice_stop(a, v, 0.1);
        out = heard(a, v, 1, &n);
        CHECK(!ck_voice_playing(a, v) && near((double)n / 44100, 0.1, 0.03));
        free(out);
        CHECK(!ck_audio_play_file(a, TMP "/none.mp3", NULL) && ck_missing() && !ck_audio_play_file(a, TMP "/text.mp3", NULL));
        v = ck_audio_play_file(a, TMP "/long.flac", NULL); /* closing while its thread is reading */
        ck_audio_close(a);
        ck_sound_free(s);
    }
    CTEST("the real speakers, with the volume at nothing") {
        ck_audio *a = ck_audio_open(NULL);
        if (!a) {
            printf("  no speakers on this PC (%s): not tested\n", ck_error());
            ck_remove_tree(TMP);
            return;
        }
        ck_audio_volume(a, 0); /* nothing is to be heard: only that Windows comes and takes it */
        ck_sound *s = ck_sound_tone(440, 0.2, 0.5);
        ck_voice v = ck_audio_play(a, s, NULL), file = ck_audio_play_file(a, TMP "/long.flac", &(ck_play_how){.from = 2.7});
        CHECK(v && file && ck_audio_rate(a) >= 8000);
        double started = ck_seconds();
        while ((ck_voice_playing(a, v) || ck_voice_playing(a, file)) && ck_seconds() - started < 5) ck_sleep(0.01);
        double took = ck_seconds() - started;
        CHECK(!ck_voice_playing(a, v) && !ck_voice_playing(a, file) && took > 0.15 && took < 3);
        printf("  %d frames a second; 0.3 s of sound took %.2f s\n", ck_audio_rate(a), took);
        ck_sound_free(s);
        ck_audio_close(a);
        ck_remove_tree(TMP);
    }
}
CTEST_MAIN()
