/* ckcache.h - a folder that keeps what took long to make or to fetch (thumbnails, downloads, answers), and stays under
   a size you choose by forgetting what was used longest ago. Part of ckit::base.

       ck_cache *c = ck_cache_open("D:\\App\\cache\\thumbs", &(ck_cache_how){.max_bytes = 500 * CK_MB});
       ...
       size_t len;
       void *png = ck_cache_get(c, key, &len);                 key: any text, such as "D:\\Photos\\a.jpg 256 1766600000"
       if (!png) {
           png = make_thumbnail(path, &len);                   the slow part
           ck_cache_put(c, key, png, len);
       }
       ...
       ck_cache_close(c);

   Everything in the cache can vanish at any time (the limit, the user clearing space), so keep nothing there that can't
   be made again. To make an entry out of date when its source changes, put what it depends on into the key: the
   file's time and size, a version number. Old entries are then never asked for again and fall out by themselves.
   One ck_cache may be used by several threads at once, and several programs may share a folder: an entry is always
   there whole or not at all. The folder should hold nothing else; ck_cache_clear empties it. */
#ifndef CKIT_CKCACHE_H
#define CKIT_CKCACHE_H

#include "base.h"

#define CK_KB ((int64_t)1024)
#define CK_MB ((int64_t)1024 * 1024)
#define CK_GB ((int64_t)1024 * 1024 * 1024)

typedef struct ck_cache ck_cache;
typedef struct {
    int64_t max_bytes; /* when more is kept, the entries used longest ago go until a tenth is free again; 0: no limit */
    double max_age;    /* seconds after which an entry counts as gone, from when it was put; 0: never */
} ck_cache_how;

ck_cache *ck_cache_open(const char *folder, const ck_cache_how *how); /* makes the folder; how may be NULL. NULL with ck_error() set */
void ck_cache_close(ck_cache *c);                                     /* nothing happens for NULL; the files stay */

/* What was put under that key, with a zero byte after it; caller frees. NULL if there is nothing, or nothing that is
   still good; len may be NULL. Getting an entry counts as using it. */
void *ck_cache_get(ck_cache *c, const char *key, size_t *len);
bool ck_cache_put(ck_cache *c, const char *key, const void *data, size_t len);
/* The same with a lifetime of its own, in seconds, which counts in place of max_age; 0: never out of date. */
bool ck_cache_put_for(ck_cache *c, const char *key, const void *data, size_t len, double seconds);

/* For what is too large for memory, or is made by something that writes files.
   ck_cache_path: the entry's file, for reading, if it is there and good; counts as using it. The file can vanish later
   like any entry, but never while it is open. NULL if there is none. Caller frees.
   ck_cache_new_path: where to write a new entry. Then ck_cache_keep makes it the entry (false if the file is not there),
   or ck_cache_drop throws it away. Caller frees the path after either. */
char *ck_cache_path(ck_cache *c, const char *key);
char *ck_cache_new_path(ck_cache *c, const char *key);
bool ck_cache_keep(ck_cache *c, const char *key, const char *new_path, double seconds); /* seconds as for ck_cache_put_for; -1 for max_age */
void ck_cache_drop(const char *new_path);

bool ck_cache_has(ck_cache *c, const char *key);    /* there and good; does not count as using it */
double ck_cache_age(ck_cache *c, const char *key);  /* seconds since it was put, also if it is out of date by now; -1 if there is none */
bool ck_cache_renew(ck_cache *c, const char *key);  /* it counts as put just now; false if there is none */
void ck_cache_remove(ck_cache *c, const char *key); /* nothing happens if there is none */
bool ck_cache_clear(ck_cache *c);                   /* everything; false if something could not be removed (it is in use) */

/* What is kept right now: its size in bytes and how many entries. Other programs using the same folder are seen at
   the next ck_cache_tidy, which also runs by itself when the limit is passed. */
int64_t ck_cache_bytes(ck_cache *c);
size_t ck_cache_count(ck_cache *c);
/* Looks through the folder: removes what is out of date and what a crash left half written, and enforces the limit.
   Worth calling once after opening, from a thread that has time. */
void ck_cache_tidy(ck_cache *c);

/* For tests: this cache's clock runs that many seconds ahead. */
void ck_cache_pretend(ck_cache *c, double seconds_later);

#endif
