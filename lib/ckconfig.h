/* ckconfig.h - a settings file that a person writes by hand (TOML, or the older .ini), read with messages that name
   the line. Part of ckit::base. For settings the program itself saves, see cksettings.h.

       # app.toml
       title = "My library"
       [window]
       width = 1280
       dark = true
       [[folder]]                      one of these for every folder
       path = 'D:\Music'

       ck_config *c = ck_config_load("D:\\App\\app.toml");
       if (!c) show(ck_error());                              app.toml, line 3: "widht = " has nothing after the =
       int w = (int)ck_config_int(c, "window.width", 1024);   what the file says, or 1024 if it says nothing
       bool dark = ck_config_bool(c, "window.dark", false);
       for (size_t i = 0; i < ck_config_count(c, "folder"); i++) add(ck_config_textf(c, "", "folder[%zu].path", i));
       char *wrong = ck_config_problems(c);                   NULL if all is well
       if (wrong) show(wrong), free(wrong);                   app.toml, line 5: "drak" is not a setting here. Did you mean "dark"?
       ck_config_free(c);

   A file that is not there is no failure for the program: ask ck_missing() after a NULL and go on with ck_config_read("", ...).
   A key is the way to a value: "window.width", "folder[2].path", and "sizes[0]" in a list. A name with a dot in it is
   written in quotes: servers."example.com".port. All of TOML 1.0 is read. One ck_config is for one thread at a time. */
#ifndef CKIT_CKCONFIG_H
#define CKIT_CKCONFIG_H

#include "base.h"

typedef struct ck_config ck_config;
ck_config *ck_config_load(const char *path);                   /* NULL with ck_error() set: unreadable, or a mistake in it */
ck_config *ck_config_read(const char *text, const char *name); /* from text; name is what messages call it */
/* The older kind: [section] and name = value, where a value needs no quotes (path = C:\Tools) and ; starts a comment
   line. Numbers, true/false, yes/no and on/off are understood as such; everything else is text. */
ck_config *ck_config_load_ini(const char *path);
ck_config *ck_config_read_ini(const char *text, const char *name);
void ck_config_free(ck_config *c); /* nothing happens for NULL */

/* What the file says under that key, or `otherwise` if it says nothing. A value of the wrong kind (text where a
   number belongs) also gives `otherwise`, and is noted for ck_config_problems. Texts are good until ck_config_free. */
const char *ck_config_text(ck_config *c, const char *key, const char *otherwise);
int64_t ck_config_int(ck_config *c, const char *key, int64_t otherwise);
double ck_config_num(ck_config *c, const char *key, double otherwise); /* a whole number is fine too */
bool ck_config_bool(ck_config *c, const char *key, bool otherwise);
/* The same, but only from min to max: anything else is noted as a problem and gives `otherwise`. */
int64_t ck_config_int_in(ck_config *c, const char *key, int64_t min, int64_t max, int64_t otherwise);
double ck_config_num_in(ck_config *c, const char *key, double min, double max, double otherwise);
/* One of the words in `among` ("small medium large"), capitals or not: which one, counted from 0. Anything else is
   noted as a problem and gives `otherwise`. */
int ck_config_choice(ck_config *c, const char *key, const char *among, int otherwise);
/* A date or a moment (2026-12-24, 2026-12-24 18:30, 2026-12-24T18:30:00Z), as ck_now counts. Without a place it is on
   this PC's clock; a date alone is its first second. */
int64_t ck_config_moment(ck_config *c, const char *key, int64_t otherwise);
/* The same getters with the key put together as printf does: ck_config_textf(c, "", "folder[%zu].path", i). */
const char *ck_config_textf(ck_config *c, const char *otherwise, const char *fmt, ...) __attribute__((format(gnu_printf, 3, 4)));
int64_t ck_config_intf(ck_config *c, int64_t otherwise, const char *fmt, ...) __attribute__((format(gnu_printf, 3, 4)));
double ck_config_numf(ck_config *c, double otherwise, const char *fmt, ...) __attribute__((format(gnu_printf, 3, 4)));
bool ck_config_boolf(ck_config *c, bool otherwise, const char *fmt, ...) __attribute__((format(gnu_printf, 3, 4)));

bool ck_config_has(ck_config *c, const char *key);
size_t ck_config_count(ck_config *c, const char *key); /* how many in a list, or names in a section; 0 if not there. "" is the top */
/* The i-th name in a section, in the order of the file: for sections whose names the person chooses. NULL past the end. */
const char *ck_config_name(ck_config *c, const char *key, size_t i);
/* Must be there: if not, that is noted as a problem, and this is false. */
bool ck_config_need(ck_config *c, const char *key);
/* Everything under key is the person's own business: none of it counts as unknown. */
void ck_config_allow(ck_config *c, const char *key);
/* "app.toml, line 12" for a message of your own about that key; "app.toml" if the key is not there. Good until the next call. */
const char *ck_config_where(ck_config *c, const char *key);
/* A problem of your own about that key, in the same list: ck_config_complain(c, "port", "is taken by another program"). */
void ck_config_complain(ck_config *c, const char *key, const char *fmt, ...) __attribute__((format(gnu_printf, 3, 4)));

/* What is wrong with the file, one line each: values of the wrong kind or out of range, what ck_config_need missed,
   and every setting in the file that the program never asked for, which is how a misspelt name shows itself. Call it
   after everything was asked for. NULL if there is nothing; caller frees. */
char *ck_config_problems(ck_config *c);
bool ck_config_changed(const ck_config *c); /* the file was written to since it was loaded: load it again */

#endif
