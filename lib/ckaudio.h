/* ckaudio.h - sound: loading files, playing them (many at once, mixed), and looking at them.
   Target ckit::audio. Windows decodes the files and owns the speakers, so there is no DLL to ship; the mixing is ours.

       ck_audio *out = ck_audio_open(NULL);                     the speakers the user has chosen in Windows
       ck_sound *click = ck_sound_load("D:\\App\\click.wav");
       ck_audio_play(out, click, NULL);                         returns at once; it plays on its own
       ck_voice music = ck_audio_play_file(out, "D:\\Music\\song.mp3", &(ck_play_how){.volume = 0.5, .loop = true});
       ...
       ck_voice_stop(out, music, 0.5);                          fades out in half a second
       ck_sound_free(click);
       ck_audio_close(out);

   A ck_sound is a whole sound in memory: for short ones played often, and for looking at (waveforms, loudness).
   ck_audio_play_file plays straight from the file, however long, holding about a second of it in memory.
   Read: WAV, MP3, AAC and M4A, FLAC, WMA, and what else the PC has codecs for. Written: WAV, FLAC, M4A.
   Nothing here calls back: to know whether something still plays, ask (ck_voice_playing).
   Any thread may call these, also several at once. */
#ifndef CKIT_CKAUDIO_H
#define CKIT_CKAUDIO_H

#include "base.h"

/* ---- a sound in memory ---- */
typedef struct {
    int rate;       /* frames a second: 44100, 48000, ... */
    int channels;   /* 1 mono, 2 stereo (left, right), ... */
    size_t frames;  /* a frame is one sample for every channel */
    float *samples; /* frames * channels of them, frame after frame, from -1 to 1 */
} ck_sound;

/* Sounds are made by the functions here, never by filling in a ck_sound of your own: what is in one may be changed. */
ck_sound *ck_sound_new(int rate, int channels, size_t frames); /* silence. NULL (with ck_error) for sizes that can't be */
ck_sound *ck_sound_copy(const ck_sound *s);
void ck_sound_free(ck_sound *s); /* nothing happens for NULL. One that is playing plays on to its end: it is freed after */
static inline double ck_sound_seconds(const ck_sound *s) { return (double)s->frames / s->rate; }

ck_sound *ck_sound_load(const char *path);             /* NULL with ck_error() set */
ck_sound *ck_sound_read(const void *data, size_t len); /* from the bytes of a file */

typedef struct {
    double seconds;
    int rate, channels;
    int kbps;                                /* how much the file spends on a second, in 1000 bits; 0 if unknown */
    char title[128], artist[128], album[128]; /* from the file's tags; "" if it has none */
} ck_sound_facts;
/* What a file holds, without decoding it: quick enough for a whole folder. */
bool ck_sound_look(const char *path, ck_sound_facts *out);

/* The ending of the name picks the format: .wav (exact, large), .flac (exact, about half), .m4a (small; kbps counts, 0
   stands for 192). The file is never half there. */
bool ck_sound_save(const ck_sound *s, const char *path, int kbps);
void *ck_sound_write_wav(const ck_sound *s, size_t *len); /* a .wav file in memory, 16 bits; caller frees */

/* ---- changing: each gives a new sound, the one passed in stays as it was ---- */
/* Another rate, another number of channels, or both; 0 keeps what it has. Stereo to mono is the average, mono to stereo
   the same on both sides. The pitch stays: this is for making sounds fit together, and it is done with care. */
ck_sound *ck_sound_convert(const ck_sound *s, int rate, int channels);
ck_sound *ck_sound_part(const ck_sound *s, double from, double seconds); /* what lies inside; NULL if nothing does */
ck_sound *ck_sound_join(const ck_sound *a, const ck_sound *b);           /* b after a; b is converted to fit a */
/* A plain tone, for beeps and for tests: hz cycles a second, at this volume (1 is as loud as it gets), mono, 48000
   frames a second, with the first and last hundredth of a second faded so that it does not click. */
ck_sound *ck_sound_tone(double hz, double seconds, double volume);
void ck_sound_gain(ck_sound *s, double factor);                /* in place: 0.5 is half as loud, 2 twice (and may clip) */
void ck_sound_fade(ck_sound *s, double in, double out);        /* in place: seconds of fading in at the start and out at the end */

/* ---- looking ---- */
double ck_sound_peak(const ck_sound *s); /* the largest sample, as a positive number: 1 is full, more than 1 will clip */
double ck_sound_rms(const ck_sound *s);  /* how loud it is on the whole: the root of the mean square. A full sine has 0.707 */
/* For drawing a waveform n columns wide: the lowest and the highest sample in each column, all channels together. */
void ck_sound_wave(const ck_sound *s, float *low, float *high, size_t n);

/* ---- playing ---- */
typedef struct ck_audio ck_audio;
typedef struct {
    bool silent; /* no speakers at all: you take what would be heard with ck_audio_render. For tests and for mixing into a file */
    int rate;    /* for silent: frames a second; 0 for 48000. With speakers, Windows decides */
} ck_audio_how;
/* how may be NULL. NULL with ck_error() set if there are no speakers or headphones. When the user picks other
   speakers in Windows, or pulls the headphones, the sound moves along by itself within a second. */
ck_audio *ck_audio_open(const ck_audio_how *how);
void ck_audio_close(ck_audio *a);                 /* stops everything; nothing happens for NULL */
void ck_audio_volume(ck_audio *a, double volume); /* of everything: 1 as it is, 0 silent */
int ck_audio_rate(const ck_audio *a);
size_t ck_audio_playing(ck_audio *a);             /* how many voices are sounding or paused */
void ck_audio_stop_all(ck_audio *a, double fade);
/* For silent: the next `frames` frames of what would be heard, stereo, into out (frames * 2 floats). */
void ck_audio_render(ck_audio *a, float *out, size_t frames);

typedef uint64_t ck_voice; /* one sound that is playing. 0 is none, and every function below does nothing for it, or for one that has ended */
typedef struct {
    double volume;  /* 1 as it is; 0 stands for 1 (to start silent, start paused and set the volume) */
    double pan;     /* -1 all left, 0 as it is, 1 all right */
    double speed;   /* 2 plays twice as fast and an octave higher; 0 stands for 1 */
    double from;    /* seconds into the sound to start at */
    double fade_in; /* seconds */
    bool loop;      /* starts again at its end, until stopped */
    bool paused;    /* starts paused: ck_voice_pause(a, v, false) lets it go */
} ck_play_how;
/* Starts a sound; how may be NULL. The same sound can play many times at once. 0 (with ck_error) if it can't. */
ck_voice ck_audio_play(ck_audio *a, const ck_sound *s, const ck_play_how *how);
/* Plays a file as it is read, for music and anything long. 0 (with ck_error) if the file can't be read. */
ck_voice ck_audio_play_file(ck_audio *a, const char *path, const ck_play_how *how);

void ck_voice_stop(ck_audio *a, ck_voice v, double fade); /* fade: seconds it takes to go quiet; 0 stops at once, without a click */
void ck_voice_pause(ck_audio *a, ck_voice v, bool paused);
void ck_voice_volume(ck_audio *a, ck_voice v, double volume, double over); /* reaches it within `over` seconds */
void ck_voice_pan(ck_audio *a, ck_voice v, double pan);
void ck_voice_speed(ck_audio *a, ck_voice v, double speed);
void ck_voice_seek(ck_audio *a, ck_voice v, double seconds);
double ck_voice_at(ck_audio *a, ck_voice v);     /* seconds into the sound; -1 once it has ended */
double ck_voice_length(ck_audio *a, ck_voice v); /* seconds in all; 0 if unknown; -1 once it has ended */
bool ck_voice_playing(ck_audio *a, ck_voice v);  /* false once it has ended or was stopped; true while paused */

#endif
