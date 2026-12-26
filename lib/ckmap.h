/* ckmap.h - a lookup table from texts (copied in) to whole numbers. Start with {0}.

       ck_map seen = {0};
       (*ck_map_add(&seen, "AAPL"))++;
       int64_t n;
       if (ck_map_get(&seen, "AAPL", &n)) show(n);
       ck_map_free(&seen);

   Going through it gives the keys in the order they were first added, like a Python dict. To look up a thing
   instead of a number, store its index, or the pointer as (intptr_t).
   Adding anything moves things: a pointer to a key or value is only good until the next add or set.
   Several threads may look things up at once, as long as none changes it. */
#ifndef CKIT_CKMAP_H
#define CKIT_CKMAP_H

#include "base.h"

typedef struct {
    struct ck_map_entry *e; /* in the order they were added; a removed one has no key */
    uint64_t *slot;         /* hash in the upper half, place in e plus 1 in the lower */
    size_t n;               /* how many keys there are */
    size_t used, cap, slots;
    ck_arena keys;
} ck_map;

bool ck_map_get(const ck_map *m, const char *key, int64_t *value); /* false, and *value left alone, if it is not there */
int64_t *ck_map_find(const ck_map *m, const char *key); /* the value itself, to change it; or NULL */
int64_t *ck_map_add(ck_map *m, const char *key);        /* its value, added as 0 if it was not there */
/* The same for a key given by its length, which may hold NULs and needs none behind it. ck_map_next doesn't tell a key's
   length, so for keys with NULs in them keep it with what the value points to. */
int64_t *ck_map_find_n(const ck_map *m, const char *key, size_t len);
int64_t *ck_map_add_n(ck_map *m, const char *key, size_t len);
void ck_map_set(ck_map *m, const char *key, int64_t value);
bool ck_map_remove(ck_map *m, const char *key);         /* false if it was not there */
/* size_t at = 0; while (ck_map_next(&m, &at, &key, &value)) ... Removing along the way is fine; key and value may be NULL. */
bool ck_map_next(const ck_map *m, size_t *at, const char **key, int64_t *value);
void ck_map_clear(ck_map *m); /* empty, but keeps its memory */
void ck_map_free(ck_map *m);

#endif
