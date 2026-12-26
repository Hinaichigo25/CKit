#define __USE_MINGW_ANSI_STDIO 1
#include "ckhttp.h"

#include <io.h>
#include <stdlib.h>
#include <string.h>
#include <windows.h>

#include <winhttp.h>

#include "ckhash.h"
#include "ckpath.h"
#include "ckthread.h"
#include "cktime.h"

#ifndef WINHTTP_OPTION_DECOMPRESSION
#define WINHTTP_OPTION_DECOMPRESSION 118
#define WINHTTP_DECOMPRESSION_FLAG_ALL 0x00000003
#endif

/* One session for the whole program: WinHTTP keeps each server's connection under it and uses it again, which saves
   the name lookup and the TLS handshake (most of the time a small request takes). Never closed. */
static HINTERNET session(void) {
    static void *volatile kept;
    HINTERNET s = kept;
    if (s) return s;
    s = WinHttpOpen(L"CKit", WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY, WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    if (!s) s = WinHttpOpen(L"CKit", WINHTTP_ACCESS_TYPE_DEFAULT_PROXY, WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0); /* before Windows 8.1 */
    if (!s) return NULL;
    DWORD unpack = WINHTTP_DECOMPRESSION_FLAG_ALL;
    WinHttpSetOption(s, WINHTTP_OPTION_DECOMPRESSION, &unpack, sizeof unpack); /* older Windows: answers just come as they are */
    void *first = InterlockedCompareExchangePointer(&kept, s, NULL);
    if (first) WinHttpCloseHandle(s), s = first; /* another thread was faster */
    return s;
}

static const char *in_words(DWORD code) {
    switch (code) {
    case ERROR_WINHTTP_TIMEOUT: return "it took too long";
    case ERROR_WINHTTP_NAME_NOT_RESOLVED: return "there is no such address, or no internet";
    case ERROR_WINHTTP_CANNOT_CONNECT: return "nothing answers there";
    case ERROR_WINHTTP_CONNECTION_ERROR: return "the connection broke";
    case ERROR_WINHTTP_SECURE_FAILURE: return "its certificate is not trusted";
    case ERROR_WINHTTP_INVALID_SERVER_RESPONSE: return "it gave no proper answer";
    case ERROR_WINHTTP_REDIRECT_FAILED: return "it sends on to an address that can't be followed";
    default: return NULL;
    }
}

static bool no_reach(DWORD code, const char *host) {
    const char *words = in_words(code);
    return words ? ck_fail_why(words, "Can't reach %s", host) : ck_fail_code(code, "Can't reach %s", host);
}

/* WinHTTP's own time limits fire late or not at all: a server that answered after 1.5 s passed a limit of 0.3 s. So a
   timer ends the request by closing it, which makes the call that waits on it return at once. */
typedef struct {
    HINTERNET req;
    volatile LONG fired;
} watch;

static VOID CALLBACK too_late(PVOID arg, BOOLEAN timer) {
    watch *w = arg;
    (void)timer;
    if (!InterlockedExchange(&w->fired, 1)) WinHttpCloseHandle(w->req);
}

typedef struct {
    ck_text *text; /* the answer goes here, */
    FILE *file;    /* or here, */
    bool (*put)(void *ctx, const char *data, size_t n); /* or here, piece by piece; false ends the request */
    void (*began)(void *ctx, HINTERNET req, int status); /* the answer's head is there */
    void *ctx;
    const char *more; /* header lines of our own, each ending in \r\n */
    bool raw;         /* as the server has it, not unpacked: for parts of a file */
    bool soon;        /* hand each piece on when it comes, rather than when 64 KB are together */
    size_t max, got;
    SRWLOCK lock;     /* for the two below */
    watch *live;      /* the request that is running, for whoever stops it */
    bool stop;
} sink;

/* Ends the request from another thread: closing it makes the call that waits on it return at once. */
static void stop_sink(sink *to) {
    AcquireSRWLockExclusive(&to->lock);
    to->stop = true;
    if (to->live && !InterlockedExchange(&to->live->fired, 1)) WinHttpCloseHandle(to->live->req);
    ReleaseSRWLockExclusive(&to->lock);
}

typedef struct {
    sink *to;
    const ck_http_how *how;
} asker;
static VOID CALLBACK ask_stop(PVOID arg, BOOLEAN timer) {
    asker *k = arg;
    (void)timer;
    if (k->how->stop(k->how->stop_ctx)) stop_sink(k->to);
}

static bool one_try(ck_answer *a, sink *to, const char *url, const ck_http_how *how, const char *host, const URL_COMPONENTS *c, const wchar_t *headers, DWORD *code) {
    HINTERNET s = session(), con = NULL, req = NULL;
    bool ok = false, https = c->nScheme == INTERNET_SCHEME_HTTPS;
    const void *body = how->body;
    size_t len = body && !how->body_len ? strlen(body) : how->body_len;
    wchar_t *verb = ck_wide(how->method ? how->method : body ? "POST" : "GET"), *agent = how->agent ? ck_wide(how->agent) : NULL;
    DWORD ms = (DWORD)((how->timeout > 0 ? how->timeout : 30) * 1000), status = 0, size = sizeof status;
    watch late = {0};
    HANDLE timer = NULL;
    (void)url;
    *code = 0;
    if (s) con = WinHttpConnect(s, c->lpszHostName, c->nPort, 0);
    if (con) req = WinHttpOpenRequest(con, verb, c->lpszUrlPath, NULL, WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, https ? WINHTTP_FLAG_SECURE : 0);
    bool go = req != NULL;
    if (req) {
        late.req = req;
        AcquireSRWLockExclusive(&to->lock);
        go = !to->stop;
        if (go) to->live = &late;
        ReleaseSRWLockExclusive(&to->lock);
    }
    if (go) {
        if (to->raw) {
            DWORD none = 0;
            WinHttpSetOption(req, WINHTTP_OPTION_DECOMPRESSION, &none, sizeof none);
        }
        WinHttpSetTimeouts(req, (int)ms, (int)ms, (int)ms, (int)ms);
        if (!CreateTimerQueueTimer(&timer, NULL, too_late, &late, ms, 0, WT_EXECUTEONLYONCE)) timer = NULL;
        if (how->stay || how->token) { /* a token must not travel on to wherever a redirect points */
            DWORD never = WINHTTP_OPTION_REDIRECT_POLICY_NEVER;
            WinHttpSetOption(req, WINHTTP_OPTION_REDIRECT_POLICY, &never, sizeof never);
        }
        if (agent) WinHttpSetOption(req, WINHTTP_OPTION_USER_AGENT, agent, (DWORD)wcslen(agent));
        ok = len <= 0xFFFFFFFFu && WinHttpSendRequest(req, *headers ? headers : WINHTTP_NO_ADDITIONAL_HEADERS, (DWORD)-1, (void *)(uintptr_t)body, (DWORD)len, (DWORD)len, 0)
             && WinHttpReceiveResponse(req, NULL) && WinHttpQueryHeaders(req, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, NULL, &status, &size, NULL);
    }
    if (!ok) *code = len > 0xFFFFFFFFu ? ERROR_FILE_TOO_LARGE : GetLastError();
    if (ok) {
        a->status = (int)status;
        if (to->began) to->began(to->ctx, req, (int)status);
        wchar_t type[256];
        DWORD n = sizeof type;
        free(a->type), free(a->etag), free(a->changed); /* an answer used again keeps nothing of the one before */
        a->type = a->etag = a->changed = NULL, a->cached = a->stale = false;
        if (WinHttpQueryHeaders(req, WINHTTP_QUERY_CONTENT_TYPE, NULL, type, &n, NULL)) a->type = ck_narrow(type);
        n = sizeof type;
        if (WinHttpQueryHeaders(req, WINHTTP_QUERY_ETAG, NULL, type, &n, NULL)) a->etag = ck_narrow(type);
        n = sizeof type;
        if (WinHttpQueryHeaders(req, WINHTTP_QUERY_LAST_MODIFIED, NULL, type, &n, NULL)) a->changed = ck_narrow(type);
        DWORD ulen = 0; /* the address after redirects: first its size in bytes, then the address */
        WinHttpQueryOption(req, WINHTTP_OPTION_URL, NULL, &ulen);
        if (ulen) {
            wchar_t *u = ck_calloc(ulen / sizeof(wchar_t) + 1, sizeof(wchar_t));
            if (WinHttpQueryOption(req, WINHTTP_OPTION_URL, u, &ulen)) free(a->url), a->url = ck_narrow(u);
            free(u);
        }
        bool good = status >= 200 && status <= 299;
        enum { PIECE = 1 << 16 };
        char *buf = ck_alloc(PIECE);
        for (DWORD got = 0;;) {
            if (timer) ChangeTimerQueueTimer(NULL, timer, ms, 0); /* each wait for more gets the whole time again */
            /* WinHttpReadData alone waits until the buffer is full or the answer ends: a word of a model would sit there */
            DWORD ready = PIECE;
            if (to->soon && !WinHttpQueryDataAvailable(req, &ready)) { ok = false, *code = GetLastError(); break; }
            if (!ready) break;
            if (!WinHttpReadData(req, buf, ready < PIECE ? ready : PIECE, &got)) { ok = false, *code = GetLastError(); break; }
            if (!got) break;
            to->got += got;
            if (to->max && to->got > to->max) { ok = false, *code = ERROR_FILE_TOO_LARGE; break; }
            /* a file only gets what was asked for: an error page goes to the text, for whoever wants to read it */
            if (to->put && good) { if (!to->put(to->ctx, buf, got)) { ok = false, *code = ERROR_WRITE_FAULT; break; } }
            else if (to->file && good) { if (fwrite(buf, 1, got, to->file) != got) { ok = false, *code = ERROR_WRITE_FAULT; break; } }
            else if (a->body.len + got <= (64u << 20) || !(to->file || to->put)) ck_addn(&a->body, buf, got);
        }
        free(buf);
        /* A connection that ends early looks like the end of the answer. The announced length tells them apart, unless
           the answer was unpacked on the way, which changes its length. */
        wchar_t packed[64];
        DWORD length = 0, lsize = sizeof length, psize = sizeof packed;
        bool head = how->method && !ck_compare_nocase(how->method, "HEAD");
        if (ok && !head && !InterlockedCompareExchange(&late.fired, 0, 0) && (to->raw || !WinHttpQueryHeaders(req, WINHTTP_QUERY_CONTENT_ENCODING, NULL, packed, &psize, NULL))
            && WinHttpQueryHeaders(req, WINHTTP_QUERY_CONTENT_LENGTH | WINHTTP_QUERY_FLAG_NUMBER, NULL, &length, &lsize, NULL) && to->got < length)
            ok = false, *code = ERROR_WINHTTP_CONNECTION_ERROR;
    }
    AcquireSRWLockExclusive(&to->lock);
    to->live = NULL;
    bool stopped = to->stop;
    ReleaseSRWLockExclusive(&to->lock);
    if (timer) DeleteTimerQueueTimer(NULL, timer, INVALID_HANDLE_VALUE); /* waits for too_late if it is running */
    if (late.fired) {
        if (!ok) *code = ERROR_WINHTTP_TIMEOUT;
        req = NULL; /* too_late or stop_sink closed it */
    }
    if (stopped && !ok) *code = ERROR_CANCELLED; /* also when it never began */
    if (req) WinHttpCloseHandle(req);
    if (con) WinHttpCloseHandle(con);
    free(verb), free(agent);
    (void)host;
    return ok;
}

static bool request(ck_answer *a, sink *to, const char *url, const ck_http_how *how) {
    static const ck_http_how plain;
    if (!how) how = &plain;
    ck_answer_free(a); /* what an earlier request left in it */
    ck_reserve(&a->body, 0); /* "" rather than NULL when nothing arrives */

    wchar_t host[256] = {0}, *w = ck_wide(url);
    URL_COMPONENTS c = {.dwStructSize = sizeof c, .lpszHostName = host, .dwHostNameLength = 255, .dwUrlPathLength = (DWORD)-1, .dwExtraInfoLength = (DWORD)-1};
    if (!WinHttpCrackUrl(w, 0, 0, &c) || (c.nScheme != INTERNET_SCHEME_HTTPS && c.nScheme != INTERNET_SCHEME_HTTP) || !host[0]) {
        free(w);
        return ck_fail("\"%.*s\" is not a web address: it should start with https:// or http://", (int)strcspn(url, "?"), url);
    }
    char *name = ck_narrow(host);

    ck_text h = {0};
    ck_reserve(&h, 0);
    bool ok = true;
    for (const char *const *p = how->headers; ok && p && *p; p++) {
        ok = !strpbrk(*p, "\r\n") && strchr(*p, ':'); /* a line end inside one would start a header of someone else's making */
        if (ok) ck_addf(&h, "%s\r\n", *p);
        else ck_fail("\"%.60s\" is not a header like \"Name: value\"", *p);
    }
    if (ok && how->token && strpbrk(how->token, "\r\n")) ok = ck_fail("The token has a line end in it");
    if (ok && how->type && strpbrk(how->type, "\r\n")) ok = ck_fail("The body's type has a line end in it");
    if (ok && how->token) ck_addf(&h, "Authorization: Bearer %s\r\n", how->token);
    if (ok && how->type) ck_addf(&h, "Content-Type: %s\r\n", how->type);
    if (ok && to->more) ck_add(&h, to->more);
    if (ok) {
        wchar_t *headers = ck_wide(ck_cstr(&h));
        DWORD code = 0;
        asker k = {to, how};
        HANDLE asking = NULL;
        if (how->stop) {
            ask_stop(&k, TRUE); /* stopped before it began: nothing is sent */
            if (!CreateTimerQueueTimer(&asking, NULL, ask_stop, &k, 50, 50, WT_EXECUTEDEFAULT)) asking = NULL;
        }
        ok = one_try(a, to, url, how, name, &c, headers, &code);
        /* A kept connection that the server closed meanwhile only shows when it is used. Nothing arrived, so asking again
           is safe for a request without a body; with one, the server may have acted on it already. */
        bool again = !ok && !a->status && !to->got && code != ERROR_CANCELLED && (code == ERROR_WINHTTP_RESEND_REQUEST || (code == ERROR_WINHTTP_CONNECTION_ERROR && !how->body));
        if (again) {
            ck_text_clear(&a->body);
            ok = one_try(a, to, url, how, name, &c, headers, &code);
        }
        if (asking) DeleteTimerQueueTimer(NULL, asking, INVALID_HANDLE_VALUE);
        free(headers);
        if (!ok && code == ERROR_FILE_TOO_LARGE) ck_fail("%s sent more than the %zu bytes that were allowed", name, to->max);
        else if (!ok && code == ERROR_WRITE_FAULT) ck_fail("Can't save what %s sent: the disk may be full", name);
        else if (!ok && code == ERROR_CANCELLED) ck_fail("The request to %s was stopped", name);
        else if (!ok) no_reach(code, name);
        else if (a->status < 200 || a->status > 299) {
            char *path = ck_narrow(c.lpszUrlPath);
            path[strcspn(path, "?")] = '\0'; /* what follows a ? often holds a key: it stays out of messages and logs */
            char why[16];
            ck_fmt(why, sizeof why, "%d", a->status);
            ok = ck_fail_why(why, "%s%s answered", name, path);
            free(path);
        }
    }
    ck_text_free(&h);
    free(name), free(w);
    return ok;
}

bool ck_http(ck_answer *a, const char *url, const ck_http_how *how) {
    sink to = {.text = &a->body, .max = how && how->max ? how->max : (size_t)256 << 20};
    return request(a, &to, url, how);
}

void ck_answer_free(ck_answer *a) {
    ck_text_free(&a->body);
    free(a->type);
    free(a->url);
    free(a->etag), free(a->changed);
    *a = (ck_answer){0};
}

/* ---- answers kept in a cache. An entry is three lines (ETag, Last-Modified, Content-Type), then the body. ---- */
static const char *line_of(const char **p, const char *end, size_t *len) {
    const char *from = *p, *nl = memchr(from, '\n', (size_t)(end - from));
    if (!nl) return NULL;
    *len = (size_t)(nl - from), *p = nl + 1;
    return from;
}
static bool from_kept(ck_answer *a, const char *kept, size_t len, const char *url) {
    const char *p = kept, *end = kept + len, *line[3];
    size_t n[3];
    for (int i = 0; i < 3; i++)
        if (!(line[i] = line_of(&p, end, &n[i]))) return false; /* not one of ours: as if there were none */
    char *body = ck_strndup(p, (size_t)(end - p));
    size_t body_len = (size_t)(end - p);
    ck_answer_free(a);
    a->status = 200, a->cached = true, a->url = ck_strdup(url);
    a->etag = n[0] ? ck_strndup(line[0], n[0]) : NULL, a->changed = n[1] ? ck_strndup(line[1], n[1]) : NULL, a->type = n[2] ? ck_strndup(line[2], n[2]) : NULL;
    ck_addn(&a->body, body, body_len);
    ck_reserve(&a->body, 0);
    free(body);
    return true;
}
static const char *one_line(const char *s) { return s && !strpbrk(s, "\r\n") ? s : ""; }
bool ck_http_cached(ck_cache *c, ck_answer *a, const char *url, const ck_http_how *how, double fresh) {
    if (how && (how->body || (how->method && ck_compare_nocase(how->method, "GET")))) return ck_fail("Only a GET can be answered from a cache");
    char *key = ck_format("ckhttp %s", url);
    size_t len = 0;
    char *kept = ck_cache_get(c, key, &len);
    double age = kept ? ck_cache_age(c, key) : -1;
    bool have = kept && from_kept(a, kept, len, url), ok = have && age >= 0 && age < fresh;
    if (!ok) {
        /* the caller's headers, and ours that offer the copy */
        const char *headers[40];
        size_t n = 0;
        for (const char *const *h = how ? how->headers : NULL; h && *h && n < 36; h++) headers[n++] = *h;
        char *match = have && a->etag ? ck_format("If-None-Match: %s", a->etag) : NULL, *since = have && a->changed ? ck_format("If-Modified-Since: %s", a->changed) : NULL;
        if (match) headers[n++] = match;
        if (since) headers[n++] = since;
        headers[n] = NULL;
        ck_http_how with = how ? *how : (ck_http_how){0};
        with.headers = headers;
        ck_answer fresh_one = {0};
        ok = ck_http(&fresh_one, url, &with);
        if (ok || !have) { /* the new one, or the failure as it is */
            if (ok && fresh_one.status == 200) {
                ck_text entry = {0};
                ck_addf(&entry, "%s\n%s\n%s\n", one_line(fresh_one.etag), one_line(fresh_one.changed), one_line(fresh_one.type));
                ck_addn(&entry, fresh_one.body.p, fresh_one.body.len);
                ck_cache_put_for(c, key, entry.p, entry.len, 0); /* a cache that can't keep it is no reason to fail */
                ck_text_free(&entry);
            }
            ck_answer_free(a);
            *a = fresh_one;
        } else {
            if (fresh_one.status == 304) ck_cache_renew(c, key); /* still right: it counts as fetched now */
            else a->cached = false, a->stale = true;
            ck_answer_free(&fresh_one);
            ok = true;
        }
        free(match), free(since);
    }
    free(key), free(kept);
    return ok;
}

bool ck_http_save(const char *url, const char *path, const ck_http_how *how) {
    char *tmp = ck_format("%s.tmp", path);
    FILE *f = ck_fopen(tmp, "wb");
    bool ok = f != NULL;
    if (ok) {
        ck_answer a = {0};
        sink to = {.file = f, .max = how ? how->max : 0};
        ok = request(&a, &to, url, how);
        char *why = ok ? NULL : ck_strdup(ck_error());
        bool closed = fclose(f) == 0;
        if (ok && !closed) ok = ck_fail("Can't save %s: the disk may be full", path);
        else if (ok) ok = ck_move(tmp, path, true);
        if (!ok) {
            char *now = why ? why : ck_strdup(ck_error());
            ck_remove(tmp);     /* which leaves its own reason if it fails: */
            ck_fail("%s", now); /* the first one is the one to show */
            free(now);
        }
        ck_answer_free(&a);
    }
    free(tmp);
    return ok;
}

/* ---- reading while it arrives ---- */

typedef struct {
    char *url, *method, *type, *token, *agent, *body;
    ck_list headers;
    ck_http_how how;
} kept_how;
static void keep_how(kept_how *k, const char *url, const ck_http_how *how) {
    static const ck_http_how plain;
    if (!how) how = &plain;
    *k = (kept_how){.url = ck_strdup(url), .how = *how};
#define KEEP(f) k->how.f = k->f = how->f ? ck_strdup(how->f) : NULL
    KEEP(method), KEEP(type), KEEP(token), KEEP(agent);
#undef KEEP
    if (how->body) {
        size_t n = how->body_len ? how->body_len : strlen(how->body);
        k->body = ck_alloc(n + 1);
        memcpy(k->body, how->body, n), k->body[n] = 0;
        k->how.body = k->body, k->how.body_len = how->body_len;
    }
    for (const char *const *p = how->headers; p && *p; p++) ck_list_add(&k->headers, *p);
    CK_PUSH(k->headers.v, k->headers.n, k->headers.cap, NULL); /* the NULL that ends the list */
    k->headers.n--;
    k->how.headers = (const char *const *)k->headers.v;
}
static void free_how(kept_how *k) {
    free(k->url), free(k->method), free(k->type), free(k->token), free(k->agent), free(k->body);
    ck_list_free(&k->headers);
}

struct ck_stream {
    kept_how k;
    sink to;
    ck_answer a;
    ck_thread *thread;
    ck_lock lock; /* for everything below */
    ck_signal more;
    ck_text in;   /* what arrived; from `at` on it was not given yet */
    size_t at;
    ck_text event; /* the data of an event whose end has not come yet */
    bool ended, ok;
    int status;
    char *error;
};
static bool stream_put(void *ctx, const char *data, size_t n) {
    ck_stream *s = ctx;
    ck_lock_take(&s->lock);
    if (s->at && s->at == s->in.len) ck_text_clear(&s->in), s->at = 0; /* all given: start over at the front */
    ck_addn(&s->in, data, n);
    ck_lock_give(&s->lock);
    ck_wake(&s->more);
    return true;
}
static void stream_began(void *ctx, HINTERNET req, int status) {
    ck_stream *s = ctx;
    (void)req;
    ck_lock_take(&s->lock);
    s->status = status;
    ck_lock_give(&s->lock);
}
static void stream_run(void *ctx) {
    ck_stream *s = ctx;
    bool ok = request(&s->a, &s->to, s->k.url, &s->k.how);
    char *error = NULL;
    if (!ok && s->a.body.len) error = ck_format("%s: %.300s", ck_error(), s->a.body.p); /* the server's own words say most */
    else if (!ok) error = ck_strdup(ck_error());
    ck_lock_take(&s->lock);
    s->ended = true, s->ok = ok, s->error = error, s->status = s->a.status;
    ck_lock_give(&s->lock);
    ck_wake(&s->more);
}
ck_stream *ck_http_start(const char *url, const ck_http_how *how) {
    ck_stream *s = ck_calloc(1, sizeof *s);
    keep_how(&s->k, url, how);
    s->to = (sink){.put = stream_put, .began = stream_began, .ctx = s, .soon = true, .max = s->k.how.max ? s->k.how.max : (size_t)256 << 20};
    ck_reserve(&s->in, 0);
    s->thread = ck_thread_start(stream_run, s, 0);
    return s;
}
/* Waits, with the lock held, until `ready` says there is something to give, the stream has ended, or the time is up. */
static void await(ck_stream *s, double seconds, bool (*ready)(ck_stream *)) {
    double until = seconds < 0 ? 0 : ck_seconds() + seconds;
    while (!ready(s) && !s->ended) {
        double left = seconds < 0 ? CK_FOREVER : until - ck_seconds();
        if (seconds >= 0 && left <= 0) break;
        ck_wait(&s->more, &s->lock, left);
    }
}
static bool any(ck_stream *s) { return s->in.len > s->at; }
static bool a_line(ck_stream *s) { return memchr(s->in.p + s->at, '\n', s->in.len - s->at) != NULL; }
ck_got ck_stream_take(ck_stream *s, ck_text *out, double seconds) {
    ck_lock_take(&s->lock);
    await(s, seconds, any);
    ck_got g = any(s) ? CK_GOT : s->ended ? CK_ENDED : CK_NOTHING_YET;
    if (g == CK_GOT) ck_addn(out, s->in.p + s->at, s->in.len - s->at), s->at = s->in.len;
    ck_lock_give(&s->lock);
    return g;
}
static ck_got line_locked(ck_stream *s, ck_text *out, double seconds) {
    await(s, seconds, a_line);
    const char *from = s->in.p + s->at, *end = memchr(from, '\n', s->in.len - s->at);
    if (!end && !(s->ended && any(s))) return s->ended ? CK_ENDED : CK_NOTHING_YET;
    size_t n = end ? (size_t)(end - from) : s->in.len - s->at;
    ck_text_clear(out), ck_reserve(out, n);
    ck_addn(out, from, n && from[n - 1] == '\r' ? n - 1 : n);
    s->at += n + (end != NULL);
    return CK_GOT;
}
ck_got ck_stream_line(ck_stream *s, ck_text *out, double seconds) {
    ck_lock_take(&s->lock);
    ck_got g = line_locked(s, out, seconds);
    ck_lock_give(&s->lock);
    return g;
}
ck_got ck_stream_event(ck_stream *s, ck_text *out, double seconds) {
    ck_text line = {0};
    double until = ck_seconds() + (seconds > 0 ? seconds : 0);
    ck_got g;
    ck_lock_take(&s->lock);
    for (;;) {
        g = line_locked(s, &line, seconds < 0 ? seconds : until - ck_seconds() > 0 ? until - ck_seconds() : 0);
        if (g != CK_GOT) break;
        const char *l = ck_cstr(&line);
        if (ck_starts(l, "data:")) { /* several of them are lines of one text */
            if (s->event.p) ck_addc(&s->event, '\n');
            ck_add(&s->event, l + 5 + (l[5] == ' '));
        } else if (!*l && s->event.p) break; /* an empty line ends the event */
    }
    if (g == CK_ENDED && s->event.p) g = CK_GOT; /* the last one may lack its empty line */
    if (g == CK_GOT) {
        ck_text_clear(out), ck_add(out, ck_cstr(&s->event));
        ck_text_free(&s->event);
    }
    ck_lock_give(&s->lock);
    ck_text_free(&line);
    return g;
}
int ck_stream_status(ck_stream *s) {
    ck_lock_take(&s->lock);
    int status = s->status;
    ck_lock_give(&s->lock);
    return status;
}
bool ck_stream_ok(ck_stream *s) {
    ck_lock_take(&s->lock);
    bool ok = s->ended && s->ok;
    ck_lock_give(&s->lock);
    return ok;
}
const char *ck_stream_error(ck_stream *s) {
    ck_lock_take(&s->lock);
    const char *e = s->error ? s->error : ""; /* set once, at the end, and kept until the stream is closed */
    ck_lock_give(&s->lock);
    return e;
}
void ck_stream_close(ck_stream *s) {
    if (!s) return;
    stop_sink(&s->to);
    ck_thread_join(s->thread);
    ck_answer_free(&s->a), free_how(&s->k);
    ck_text_free(&s->in), ck_text_free(&s->event);
    free(s->error), free(s);
}

/* ---- large files ---- */

struct ck_download {
    kept_how k;
    char *path, *part, *tag_file, *sha256;
    int tries;
    sink to;
    ck_thread *thread;
    FILE *file;
    ck_lock lock; /* for everything below */
    ck_signal ended;
    int64_t got, all, from; /* from: where this request started in the file */
    double speed, speed_at; /* speed_at: when it was last worked out, and how much was there then */
    int64_t speed_got;
    bool done, ok, stop, fresh; /* fresh: the server sends the file from its start */
    char *error;
};
static bool header(HINTERNET req, DWORD which, wchar_t *out, DWORD bytes) { return WinHttpQueryHeaders(req, which, NULL, out, &bytes, NULL) != 0; }
static void down_began(void *ctx, HINTERNET req, int status) {
    ck_download *d = ctx;
    wchar_t v[512];
    int64_t length = header(req, WINHTTP_QUERY_CONTENT_LENGTH, v, sizeof v) ? _wtoi64(v) : -1;
    if (status != 200 && status != 206) return;
    d->fresh = status == 200;
    if (d->fresh) { /* from its start: the server can't go on, or has another file than before */
        if (d->file && (fflush(d->file) || _chsize_s(_fileno(d->file), 0))) fclose(d->file), d->file = NULL; /* empties it */
        /* what tells this file from a later one of the same name; a "weak" tag (W/) may not be used for that */
        bool tag = header(req, WINHTTP_QUERY_ETAG, v, sizeof v) && v[0] == '"';
        if (!tag) tag = header(req, WINHTTP_QUERY_LAST_MODIFIED, v, sizeof v);
        char *t = tag ? ck_narrow(v) : NULL;
        if (t && !strpbrk(t, "\r\n")) ck_write_file(d->tag_file, t, strlen(t));
        else ck_remove(d->tag_file);
        free(t);
    }
    ck_lock_take(&d->lock);
    if (d->fresh) d->from = 0, d->got = 0;
    d->all = length < 0 ? -1 : d->from + length;
    ck_lock_give(&d->lock);
}
static bool down_put(void *ctx, const char *data, size_t n) {
    ck_download *d = ctx;
    if (!d->file || fwrite(data, 1, n, d->file) != n) return false;
    double now = ck_seconds();
    ck_lock_take(&d->lock);
    d->got += (int64_t)n;
    if (now - d->speed_at >= 0.25) { /* lately: each new measurement counts for a third */
        double here = (double)(d->got - d->speed_got) / (now - d->speed_at);
        d->speed = d->speed_got || d->speed > 0 ? d->speed * 0.67 + here * 0.33 : here;
        d->speed_at = now, d->speed_got = d->got;
    }
    ck_lock_give(&d->lock);
    return true;
}
/* One request for what is still missing. True: the .part file is whole. *moved: it grew. *again: worth another try. */
static bool down_once(ck_download *d, bool *moved, bool *again) {
    int64_t have = ck_file_size(d->part);
    char *tag = have > 0 ? ck_read_file_max(d->tag_file, 400, NULL) : NULL;
    if (have > 0 && !tag && !d->sha256) have = 0; /* nothing says the server still has the same file: from its start */
    ck_text more = {0};
    if (have > 0) ck_addf(&more, "Range: bytes=%lld-\r\n", (long long)have);
    if (have > 0 && tag) ck_addf(&more, "If-Range: %s\r\n", tag);
    free(tag);
    d->file = ck_fopen(d->part, have > 0 ? "ab" : "wb");
    *moved = *again = false;
    if (!d->file) return ck_text_free(&more), false;
    ck_lock_take(&d->lock);
    d->from = d->got = have > 0 ? have : 0, d->speed_at = ck_seconds(), d->speed_got = d->got;
    ck_lock_give(&d->lock);
    d->to.more = more.p, d->to.got = 0;
    ck_answer a = {0};
    bool ok = request(&a, &d->to, d->k.url, &d->k.how);
    char *why = ok ? NULL : ck_strdup(ck_error());
    if (d->file && fclose(d->file) && ok) ok = false, why = ck_format("Can't save %s: the disk may be full", d->path);
    d->file = NULL, d->to.more = NULL;
    ck_lock_take(&d->lock);
    int64_t got = d->got, all = d->all;
    ck_lock_give(&d->lock);
    *moved = got > have || (d->fresh && got > 0);
    if (a.status == 416) { /* "there is nothing from there on": it was whole already, or it is another file now */
        ck_remove(d->tag_file);
        ok = d->sha256 != NULL; /* the check below decides */
        if (!ok) ck_remove(d->part), *again = true;
    } else if (ok && all >= 0 && got < all) ok = false, *again = true, why = ck_format("%s ended early", d->k.url);
    else if (!ok) *again = a.status < 300 || a.status >= 500 || a.status == 429 || a.status == 408; /* the connection, or a server that is busy */
    if (!ok && why) ck_fail("%s", why);
    free(why), ck_text_free(&more), ck_answer_free(&a);
    return ok;
}
static void down_run(void *ctx) {
    ck_download *d = ctx;
    bool ok = false;
    for (int failed = 0;;) {
        bool moved, again;
        ok = down_once(d, &moved, &again);
        ck_lock_take(&d->lock);
        bool stop = d->stop;
        ck_lock_give(&d->lock);
        AcquireSRWLockShared(&d->to.lock), stop |= d->to.stop, ReleaseSRWLockShared(&d->to.lock); /* how.stop said so */
        if (ok || stop || !again) break;
        failed = moved ? 0 : failed + 1; /* as long as it gets further, it goes on */
        if (failed >= d->tries) break;
        for (double wait = failed ? 0.5 * (1 << (failed < 5 ? failed : 5)) : 0.2, t = 0; t < wait && !stop; t += 0.05) { /* in small steps, to hear a stop */
            ck_sleep(0.05);
            ck_lock_take(&d->lock), stop = d->stop, ck_lock_give(&d->lock);
            stop = stop || (d->k.how.stop && d->k.how.stop(d->k.how.stop_ctx));
        }
        if (stop) break;
    }
    if (ok && d->sha256) {
        uint8_t sum[CK_SHA256];
        char hex[2 * CK_SHA256 + 1];
        ok = ck_hash_file(CK_SHA256, d->part, sum);
        if (ok) ck_hex(sum, sizeof sum, hex);
        if (ok && ck_compare_nocase(hex, d->sha256)) {
            ck_remove(d->part), ck_remove(d->tag_file); /* nothing of it is worth keeping */
            ok = ck_fail("What %s sent is not the file that was expected: its SHA-256 is %s", d->k.url, hex);
        }
    }
    if (ok) ok = ck_move(d->part, d->path, true);
    if (ok) ck_remove(d->tag_file);
    char *error = ok ? NULL : ck_strdup(ck_error());
    ck_lock_take(&d->lock);
    d->done = true, d->ok = ok, d->error = error;
    if (ok) d->all = d->got;
    ck_lock_give(&d->lock);
    ck_wake(&d->ended);
}
ck_download *ck_download_start(const char *url, const char *path, const ck_download_how *how) {
    static const ck_download_how plain;
    if (!how) how = &plain;
    ck_download *d = ck_calloc(1, sizeof *d);
    ck_http_how http = how->http ? *how->http : (ck_http_how){0};
    http.method = NULL, http.body = NULL, http.body_len = 0, http.max = 0;
    keep_how(&d->k, url, &http);
    d->path = ck_strdup(path), d->part = ck_format("%s.part", path), d->tag_file = ck_format("%s.part.tag", path);
    d->sha256 = how->sha256 ? ck_strdup(how->sha256) : NULL, d->tries = how->tries > 0 ? how->tries : 5, d->all = -1;
    d->to = (sink){.put = down_put, .began = down_began, .ctx = d, .raw = true};
    d->thread = ck_thread_start(down_run, d, 0);
    return d;
}
ck_download_state ck_download_look(ck_download *d) {
    ck_lock_take(&d->lock);
    ck_download_state s = {.got = d->got, .all = d->all, .speed = d->done ? 0 : d->speed, .done = d->done, .ok = d->ok};
    if (!d->done && ck_seconds() - d->speed_at > 2) s.speed = 0; /* nothing came for a while */
    ck_lock_give(&d->lock);
    return s;
}
bool ck_download_wait(ck_download *d, double seconds) {
    double until = ck_seconds() + (seconds > 0 ? seconds : 0);
    ck_lock_take(&d->lock);
    while (!d->done) {
        double left = seconds < 0 ? CK_FOREVER : until - ck_seconds();
        if (seconds >= 0 && left <= 0) break;
        ck_wait(&d->ended, &d->lock, left);
    }
    bool done = d->done;
    ck_lock_give(&d->lock);
    return done;
}
const char *ck_download_error(ck_download *d) {
    ck_lock_take(&d->lock);
    const char *e = d->error ? d->error : "";
    ck_lock_give(&d->lock);
    return e;
}
void ck_download_close(ck_download *d) {
    if (!d) return;
    ck_lock_take(&d->lock), d->stop = true, ck_lock_give(&d->lock);
    stop_sink(&d->to);
    ck_thread_join(d->thread);
    free_how(&d->k);
    free(d->path), free(d->part), free(d->tag_file), free(d->sha256), free(d->error), free(d);
}

char *ck_url_escape(const char *s) {
    static const char hex[] = "0123456789ABCDEF";
    ck_text t = {0};
    ck_reserve(&t, strlen(s));
    for (; *s; s++) {
        unsigned char ch = (unsigned char)*s;
        bool safe = (ch >= '0' && ch <= '9') || (ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') || ch == '-' || ch == '_' || ch == '.' || ch == '~';
        if (safe) ck_addc(&t, (char)ch);
        else ck_addc(&t, '%'), ck_addc(&t, hex[ch >> 4]), ck_addc(&t, hex[ch & 15]);
    }
    return ck_take(&t);
}
