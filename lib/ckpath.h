/* ckpath.h - paths, folders and the usual places. Paths are UTF-8; / and \ both separate. Part of ckit::base.

       ck_files f = {0};
       if (!ck_list_folder(&f, "D:\\Music")) show(ck_error());
       for (size_t i = 0; i < f.n; i++)
           if (!f.v[i].is_dir && ck_has_ext(f.v[i].name, ".mp3 .flac")) play(f.v[i].path);
       ck_files_free(&f); */
#ifndef CKIT_CKPATH_H
#define CKIT_CKPATH_H

#include "base.h"

/* ---- Pieces of a path. These only look at the text, never at the disk. ---- */

char *ck_join(const char *folder, const char *name); /* with one \ between; a name that is a full path stays as it is */
const char *ck_name(const char *path);               /* what follows the last \, inside path: "song.mp3" */
const char *ck_ext(const char *path);                /* its ending, inside path: ".mp3", or "" (also for ".gitignore") */
char *ck_folder(const char *path);                   /* what is before the name: "D:\Music", "D:\", or "" */
char *ck_with_ext(const char *path, const char *ext); /* "a\b.wav" and ".mp3" give "a\b.mp3"; "" takes the ending off */
bool ck_has_ext(const char *path, const char *exts); /* one of ".jpg .jpeg .png", capitals or not */

/* Comparing like Windows compares file names: capitals make no difference in any alphabet. */
int ck_compare_nocase(const char *a, const char *b); /* below, equal to or above 0, like strcmp */
bool ck_same_path(const char *a, const char *b);     /* / and \ are the same too; "a\..\b" is not worked out */

/* Like strstr, but capitals make no difference in any alphabet: where what begins inside s, or NULL. */
const char *ck_find_nocase(const char *s, const char *what);
/* A copy in small letters, in any alphabet; caller frees. For showing: to compare, use the ones above (two Greek texts
   can be equal there and still differ in small letters, which has two for one capital). */
char *ck_lower(const char *s);
char *ck_upper(const char *s); /* the same in capitals */

/* From the drive on, with "." and ".." worked out and / turned into \. NULL if it can't be. */
char *ck_full_path(const char *path);

/* ---- Folders ---- */

typedef struct {
    const char *name;           /* "song.mp3" */
    const char *path;           /* the folder you gave, then the name */
    int64_t size;               /* 0 for a folder */
    int64_t modified, created;  /* Windows' file time: steps of 100 ns since 1601 */
    bool is_dir;
    bool is_link;               /* leads somewhere else: don't go into it when visiting every folder below one */
    bool hidden;
} ck_file;

typedef struct {
    ck_file *v;
    size_t n, cap;
    ck_arena text;
} ck_files;

/* Everything directly in a folder, in the order Windows gives (by name on most disks, but not all). All or nothing: if
   reading stops halfway it is false with an empty list, never a list that only looks complete. Replaces what f held. */
/* Windows keeps these sizes and times beside the names, and for something being written they can lag: ck_file_size and
   ck_file_time ask the file itself. For a link to a file they are the link's own (size 0): ask those two there as well. */
bool ck_list_folder(ck_files *f, const char *folder);
void ck_files_free(ck_files *f);

int64_t ck_file_time(const char *path); /* when a file or folder was last changed, like ck_file.modified; -1 if missing */
/* Moves or renames a file, also to another drive; a folder only within its drive. Never replaces unless told to. */
bool ck_move(const char *from, const char *to, bool replace);

/* Everything in the folder from into the folder to, which is made if it is missing. Files that are there already are
   replaced, others stay. Links are left out. Stops at the first thing it can't copy, with what was done until then. */
bool ck_copy_tree(const char *from, const char *to);

/* ---- Deleting. A link (junction, symbolic link) is removed itself; what it leads to is never touched. ---- */

bool ck_remove_folder(const char *path); /* only if it is empty */
/* A folder and everything in it, for good, read-only files too. True if it is gone, also when it was never there. If
   something can't be deleted the rest still is, and ck_error names the first. Refuses a whole drive and "". */
bool ck_remove_tree(const char *path);
/* A file or folder to the Recycle Bin. Where Windows would delete it for good instead (a network drive, a bin that is
   turned off or too small) it stays where it is and this is false. Shows no windows. */
bool ck_recycle(const char *path);

/* Opens the folder a file or folder is in, in Explorer, with it selected. Doesn't wait, so false only says that it isn't
   there or that Explorer didn't start. */
bool ck_show_file(const char *path);

/* ---- The usual places, without a \ at the end. The caller frees them. ---- */

char *ck_exe_folder(void);                   /* where the running program is */
char *ck_settings_folder(const char *app);   /* %APPDATA%\app; it may not exist yet, see ck_make_dirs. NULL if unknown */
char *ck_temp_folder(void);

#endif
