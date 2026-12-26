/* ckhttp.h - asking a web server for something, over https or http. Target ckit::http (it adds winhttp to the link).

       ck_answer a = {0};
       if (ck_http(&a, "https://api.example.com/prices?day=2026-12-22", NULL)) use(ck_cstr(&a.body));
       else show(ck_error());                        Can't reach api.example.com: there is no such address, or no internet
       ck_answer_free(&a);

   Windows does the work: its certificates, its proxy settings, no DLL to ship. Connections are kept open and used again,
   so the second request to a server is much faster than the first, and compressed answers arrive unpacked.
   Any thread may call these, also several at once. */
#ifndef CKIT_CKHTTP_H
#define CKIT_CKHTTP_H

#include "base.h"
#include "ckcache.h"

typedef struct {
    const char *method;         /* NULL for GET, or for POST when there is a body */
    const char *const *headers; /* "Name: value" texts, with NULL after the last; or NULL */
    const void *body;
    size_t body_len;            /* 0 for a text: its length is counted */
    const char *type;           /* what the body is, such as "application/json" */
    const char *token;          /* sent as "Authorization: Bearer <token>". Such a request follows no redirect */
    const char *agent;          /* the name this program gives; "CKit" if NULL */
    double timeout;             /* seconds each step may take (connecting, sending, each wait for more); 0 for 30 */
    size_t max;                 /* an answer longer than this many bytes is a failure; 0 for 256 MB */
    bool stay;                  /* follow no redirect: the answer is then the 301 or 302 itself */
    /* NULL, or asked about every 50 ms while the request runs: true ends it at once, and it fails with "The request to
       example.com was stopped". It is called on another thread, so it should do no more than look at an
       atomic flag. Whatever it uses must be there until the request, stream or download has ended. */
    bool (*stop)(void *ctx);
    void *stop_ctx;
} ck_http_how;

typedef struct {
    int status;   /* 200, 404, ...; 0 if no answer arrived */
    ck_text body; /* what arrived, also for a 404 and for a failure halfway */
    char *type;   /* the answer's Content-Type, or NULL */
    char *url;    /* where the answer came from, after any redirects (to see a sign-in page took over); or NULL */
    char *etag;   /* the server's mark for this version of what it sent (its ETag), or NULL */
    char *changed; /* when the server says this last changed (its Last-Modified), as it wrote it, or NULL */
    bool cached;  /* ck_http_cached: this is the kept copy, and the server was not asked or said it is still right */
    bool stale;   /* ck_http_cached: this is the kept copy because the server could not be reached; ck_error() says why */
} ck_answer;

/* True only for an answer from 200 to 299. Otherwise ck_error says why, without the part of the address after a ?, which
   often holds a key. For servers that say "no" with a 404 or 409, look at a->status. how may be NULL. a starts as {0} and may be used again
   for the next request without freeing it in between. */
bool ck_http(ck_answer *a, const char *url, const ck_http_how *how);
void ck_answer_free(ck_answer *a);

/* The same, but the answer goes straight into a file, however large (max counts only if it is set). It is written as
   path.tmp and renamed when all of it is there, so path is never half a download. */
bool ck_http_save(const char *url, const char *path, const ck_http_how *how);

/* A GET whose answer is kept in a cache (ckcache.h), under the address:
   - a copy younger than `fresh` seconds is the answer, and nothing is sent at all;
   - an older one is offered to the server, which answers "still right" in a few bytes if it is (a->cached), or sends
     the new one;
   - if the server can't be reached or fails, the old copy is the answer all the same (a->stale), so a program works
     without internet with what it saw last.
   False only when there is no answer of any age. Only answers with status 200 are kept. An answer to a request with
   a token is kept like any other: use a cache folder of the user's own for those. */
bool ck_http_cached(ck_cache *c, ck_answer *a, const char *url, const ck_http_how *how, double fresh);

/* Text made safe for an address: "a b&c" gives "a%20b%26c". Caller frees. */
char *ck_url_escape(const char *s);

/* ---- An answer that is read while it arrives: a model that writes word by word, a log that grows, anything long.
   The request runs on a thread of its own, so a window can ask in every frame without ever waiting:

       ck_stream *s = ck_http_start(url, &how);              returns at once
       ...
       ck_got g = ck_stream_take(s, &text, 0);               every frame: what arrived since is added to text
       if (g == CK_ENDED) { if (!ck_stream_ok(s)) show(ck_stream_error(s)); ck_stream_close(s); }

   A program without a window gives a time to wait instead of 0, or CK_FOREVER (ckthread.h).
   What a server sends as a stream (in chunks, or as events) is there as soon as it was sent. An answer whose whole
   length was announced up front is no stream: Windows hands that on in larger pieces, the last when it ends.
   how is copied, body and all, so nothing has to be kept. how.timeout counts for each wait for more, so give a model
   that thinks before it answers enough of it. how.max counts as for ck_http. ---- */

typedef struct ck_stream ck_stream;
typedef enum {
    CK_NOTHING_YET, /* nothing new within the time; it is still running */
    CK_GOT,         /* something was given */
    CK_ENDED,       /* all of it was given before: look at ck_stream_ok */
} ck_got;

ck_stream *ck_http_start(const char *url, const ck_http_how *how); /* never NULL: what goes wrong shows at the end */
/* Everything that arrived and was not taken yet, added to out. */
ck_got ck_stream_take(ck_stream *s, ck_text *out, double seconds);
/* The next whole line in place of what out held, without its line end. A last line needs no line end. */
ck_got ck_stream_line(ck_stream *s, ck_text *out, double seconds);
/* The next event of a server that sends them ("text/event-stream", as chat models do): what its "data:" lines hold, in
   place of what out held. Comments and other fields are skipped. */
ck_got ck_stream_event(ck_stream *s, ck_text *out, double seconds);
int ck_stream_status(ck_stream *s);        /* 200, 404, ...; 0 while no answer has begun */
bool ck_stream_ok(ck_stream *s);           /* it ended, whole, with a status from 200 to 299 */
const char *ck_stream_error(ck_stream *s); /* "" if nothing went wrong so far. After a "no" it ends with what the server said */
void ck_stream_close(ck_stream *s);        /* stops it if it still runs, and frees it. Nothing happens for NULL */

/* ---- A large file, such as a model: fetched in the background, picked up where it stopped, and checked.

       ck_download *d = ck_download_start(url, "models\\arctic_embed.onnx", &(ck_download_how){.sha256 = "9f2c..."});
       ...
       ck_download_state st = ck_download_look(d);           every frame, for a progress bar
       if (st.done) { if (!st.ok) show(ck_download_error(d)); ck_download_close(d); }

   It arrives in path with ".part" behind and gets its name only when all of it is there and, if a SHA-256 was given,
   is the file that was expected: path is never half a file or the wrong one. A connection that breaks is taken up
   again from where it stopped, and so is a download that was closed or whose program ended: starting it again goes
   on from the .part file, if the server can do that and still has the same file. ---- */

typedef struct ck_download ck_download;
typedef struct {
    const ck_http_how *http; /* headers, token, agent, timeout; NULL for none. method, body and max do not count */
    const char *sha256;      /* 64 hex digits the finished file must have; NULL: not checked */
    int tries;               /* how often in a row it takes a broken connection up again without getting a byte; 0 for 5 */
} ck_download_how;
typedef struct {
    int64_t got, all; /* bytes that are there, and bytes in all; all is -1 while or if the server does not say */
    double speed;     /* bytes a second lately */
    bool done, ok;    /* done: it ended. ok: and the file is in place */
} ck_download_state;

ck_download *ck_download_start(const char *url, const char *path, const ck_download_how *how); /* never NULL */
ck_download_state ck_download_look(ck_download *d);
bool ck_download_wait(ck_download *d, double seconds); /* true once it has ended; CK_FOREVER waits for that */
const char *ck_download_error(ck_download *d);         /* "" unless it ended and failed */
/* Stops it if it still runs, keeping the .part file for the next start, and frees it. Nothing happens for NULL. */
void ck_download_close(ck_download *d);

#endif
