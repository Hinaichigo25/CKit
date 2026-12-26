/* ckpack.h - packing and unpacking: zlib, gzip and zip files. Part of ckit::base; nothing but this file is needed, no zlib.

       size_t n;
       void *small = ck_pack_gzip(data, len, CK_PACK_NORMAL, &n);  what gzip, 7-Zip and every browser unpack; caller frees
       void *data = ck_unpack(packed, len, 0, &n);                 gzip or zlib, whichever it is; caller frees
       if (!data) show(ck_error());                                "The packed data is damaged or cut off"

       ck_zip *z = ck_zip_open("models.zip");
       for (size_t i = 0; i < ck_zip_count(z); i++) puts(ck_zip_at(z, i)->name);
       size_t at;
       if (ck_zip_find(z, "vocab.txt", &at)) text = ck_zip_read(z, at, 0, &n);
       ck_zip_unpack(z, "models", 0);                              all of it into a folder
       ck_zip_close(z);

       ck_zip_new *out = ck_zip_begin("backup.zip");               writing one
       ck_zip_add(out, "notes/today.txt", text, strlen(text), 0);
       ck_zip_add_file(out, "app.db", "D:\\App\\app.db");
       ck_zip_add_folder(out, "pictures", "D:\\App\\pictures");
       if (!ck_zip_end(out)) show(ck_error());                     backup.zip is there whole, or not at all

   What is unpacked is checked against the checksum that was packed with it, so what comes out is what went in, or
   nothing. max is the most bytes that may come out, so that a small file which unpacks to an enormous one can't fill
   the memory; 0 stands for 1 GB. What is packed or unpacked is held in memory as a whole. */
#ifndef CKIT_CKPACK_H
#define CKIT_CKPACK_H

#include "base.h"

/* All return what was packed, *out_len bytes with a 0 behind them (caller frees), or NULL with ck_error() set. */
void *ck_unpack(const void *src, size_t len, size_t max, size_t *out_len);      /* looks at how it starts: gzip, or zlib */
void *ck_unpack_zlib(const void *src, size_t len, size_t max, size_t *out_len); /* as in PNG files and many formats */
void *ck_unpack_gzip(const void *src, size_t len, size_t max, size_t *out_len); /* a .gz file; several in a row give one result */
void *ck_unpack_raw(const void *src, size_t len, size_t max, size_t *out_len);  /* "deflate" with nothing around it, and no check */
void *ck_unpack_file(const char *path, size_t max, size_t *out_len);            /* a .gz file, or one packed with zlib */

/* ---- Packing. What comes out is what zlib's own "deflate" would be read as, by anything. ---- */
typedef enum {
    CK_PACK_NORMAL, /* as small as zlib makes it at its usual setting, give or take a percent */
    CK_PACK_FAST,   /* several times quicker, some percent larger: for what is packed often and kept briefly */
    CK_PACK_SMALL,  /* looks much harder for a little less: for what is packed once and downloaded often */
    CK_PACK_NONE,   /* only wrapped, not made smaller: for what is packed already (pictures, video, zip files) */
} ck_pack_level;
/* All return the packed bytes, *out_len of them (caller frees); NULL only if there is not enough memory for them. What does not get smaller
   is only wrapped, so the result is at most a fiftieth of a percent larger than what went in. */
void *ck_pack_gzip(const void *src, size_t len, ck_pack_level level, size_t *out_len); /* a .gz file */
void *ck_pack_zlib(const void *src, size_t len, ck_pack_level level, size_t *out_len);
void *ck_pack_raw(const void *src, size_t len, ck_pack_level level, size_t *out_len);  /* nothing around it, and no check */
/* from as a .gz file at to, which is there whole or not at all. The same bytes every time, for the same file. */
bool ck_pack_file(const char *from, const char *to, ck_pack_level level);

/* The checksums the formats use, for whoever reads one of their own. Start with 0 (crc) or 1 (adler) and pass the
   result back in to go on: ck_crc32(ck_crc32(0, a, na), b, nb) is the checksum of a followed by b. */
uint32_t ck_crc32(uint32_t crc, const void *data, size_t len);
uint32_t ck_adler32(uint32_t adler, const void *data, size_t len);

/* ---- zip files: also .docx, .xlsx, .epub, .jar and many more. Large ones (over 4 GB, "zip64") work; ones with a
   password, or split over several files, are refused. One ck_zip is for one thread at a time. ---- */

typedef struct ck_zip ck_zip;
typedef struct {
    const char *name; /* "docs/readme.txt": always with /, and UTF-8 whatever the file used. A folder's ends with / */
    int64_t size;     /* unpacked, in bytes */
    int64_t packed;   /* as it sits in the file */
    int64_t changed;  /* when, as ck_now counts. Exact if the zip says so (ours do); else to 2 seconds, on the packing PC's clock */
    bool folder;
    bool safe;        /* its name stays inside the folder it is unpacked to: no "..", no drive, no name Windows can't hold */
} ck_zip_entry;

ck_zip *ck_zip_open(const char *path);                   /* NULL with ck_error() set if it is no zip file */
ck_zip *ck_zip_open_mem(const void *data, size_t len);   /* one that is in memory; data is not copied and must stay */
void ck_zip_close(ck_zip *z);                            /* nothing happens for NULL */
size_t ck_zip_count(const ck_zip *z);
const ck_zip_entry *ck_zip_at(const ck_zip *z, size_t i); /* NULL past the end; good until the zip is closed */
/* Where the entry of that name is; / and \ count as the same. Exact first; if there is none, capitals are ignored. */
bool ck_zip_find(const ck_zip *z, const char *name, size_t *at);
/* One entry, unpacked: *out_len bytes with a 0 behind them (caller frees), or NULL with ck_error() set. */
void *ck_zip_read(ck_zip *z, size_t i, size_t max, size_t *out_len);
/* One entry into a file of any name, with the folders it needs. */
bool ck_zip_save(ck_zip *z, size_t i, const char *path);
/* Everything into folder, which is made if missing; files that are there are replaced. Nothing is written if one name
   is not safe, or if all of it unpacks to more than max bytes (0: 4 GB). */
bool ck_zip_unpack(ck_zip *z, const char *folder, int64_t max);

/* ---- Writing a zip file. What 7-Zip, Explorer and Python read: names in any alphabet, times, and files and zips past
   4 GB ("zip64") when needed. It is written beside its name and gets the name in ck_zip_end, so a zip that is
   there is complete. After something went wrong, what follows does nothing and ck_zip_end tells the first reason. ---- */

typedef struct ck_zip_new ck_zip_new;
ck_zip_new *ck_zip_begin(const char *path);          /* replaces a file of that name, but only in ck_zip_end */
void ck_zip_level(ck_zip_new *z, ck_pack_level level); /* for what is added from now on; CK_PACK_NORMAL to begin with */
/* name is where it sits inside: "docs/readme.txt" (\ becomes /). Names that would not be safe to unpack and a name
   that is there already are refused. changed is when, as ck_now counts; 0 for now. What packing does not make
   smaller is kept as it is. */
bool ck_zip_add(ck_zip_new *z, const char *name, const void *data, size_t len, int64_t changed);
bool ck_zip_add_file(ck_zip_new *z, const char *name, const char *path); /* with the file's own time */
/* Everything in folder and below, under name ("" for the top of the zip), empty folders too. Links are left out, so
   nothing from outside comes in and no folder is walked twice. */
bool ck_zip_add_folder(ck_zip_new *z, const char *name, const char *folder);
size_t ck_zip_added(const ck_zip_new *z);            /* how many entries so far */
bool ck_zip_end(ck_zip_new *z);                      /* finishes and frees it; false with ck_error() set, and then no file */
void ck_zip_cancel(ck_zip_new *z);                   /* gives up and frees it; nothing happens for NULL */
/* A whole folder as a zip, in one call. */
bool ck_zip_folder(const char *folder, const char *zip_path, ck_pack_level level);

#endif
