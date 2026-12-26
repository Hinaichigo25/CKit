/* cksettings.h - an app's settings in one file: read with a value for when the file has none, change, save.
   Target ckit::settings.

       ck_settings *s = ck_settings_open(path);                 a file that isn't there yet is fine
       int w = (int)ck_settings_int(s, "window_w", 1200);       1200 until one was saved
       ck_settings_set_int(s, "window_w", w);
       if (!ck_settings_save(s)) show(ck_error());
       ck_settings_close(s);

   The file is JSON, one name and value a line, so people can read and change it. What it holds that the app never
   asked for stays in it, so an older version of the app does not lose what a newer one saved.

   Saving only writes when something was changed, and only writes what was changed here into the file as it is at
   that moment. Two windows of one app can so share a file without undoing each other, and setting a value in every
   frame costs nothing.

   A file that is not settings (cut off, or changed by hand with a mistake) is not lost: the first save moves it to its
   name with ".bad" behind. If the file can't be read at all, saving fails and leaves it alone.
   One ck_settings is for one thread at a time. */
#ifndef CKIT_CKSETTINGS_H
#define CKIT_CKSETTINGS_H

#include "base.h"

typedef struct ck_settings ck_settings;

ck_settings *ck_settings_open(const char *path); /* never NULL */
void ck_settings_close(ck_settings *s);          /* does not save */
/* False if the file was there but could not be read as settings; why is in ck_error() right after opening or
   ck_settings_reload. The settings are then empty. */
bool ck_settings_ok(const ck_settings *s);

/* What the file has under this name, or `otherwise` if it has nothing there or something of another kind. */
bool ck_settings_bool(const ck_settings *s, const char *name, bool otherwise);
int64_t ck_settings_int(const ck_settings *s, const char *name, int64_t otherwise); /* 2.9 gives 2 */
double ck_settings_num(const ck_settings *s, const char *name, double otherwise);
/* Good until this ck_settings is changed, saved, read again or closed: copy it to keep it. otherwise may be NULL. */
const char *ck_settings_text(const ck_settings *s, const char *name, const char *otherwise);
/* A list of texts, added to out. False, and nothing added, if there is no list under this name. */
bool ck_settings_list(const ck_settings *s, const char *name, ck_list *out);
bool ck_settings_has(const ck_settings *s, const char *name);

void ck_settings_set_bool(ck_settings *s, const char *name, bool v);
void ck_settings_set_int(ck_settings *s, const char *name, int64_t v);
void ck_settings_set_num(ck_settings *s, const char *name, double v);
void ck_settings_set_text(ck_settings *s, const char *name, const char *v);
void ck_settings_set_list(ck_settings *s, const char *name, const ck_list *v);
/* One text into a list, at its end, or out of it, for a list that several windows add to (tags, hidden games): saving does
   just that to the list the file has by then, where ck_settings_set_list puts the whole list in its place. Adding what is
   there already changes nothing, and so does removing what is not. nocase: "D:\Music" and "d:\music" are the same. */
void ck_settings_list_add(ck_settings *s, const char *name, const char *text, bool nocase);
void ck_settings_list_remove(ck_settings *s, const char *name, const char *text, bool nocase);
void ck_settings_remove(ck_settings *s, const char *name);

bool ck_settings_changed(const ck_settings *s); /* something was set or removed since the last save */
/* Makes the folder if it is missing. True too when there was nothing to save. After a failure the changes are kept
   for the next try. */
bool ck_settings_save(ck_settings *s);
/* Reads the file again, for what another window or the user changed. What was changed here and not saved stays. */
bool ck_settings_reload(ck_settings *s);

#endif
