#define __USE_MINGW_ANSI_STDIO 1
#include <winsock2.h>

#include "ctest.h"
#include "ckcache.h"
#include "ckhash.h"
#include "ckhttp.h"
#include "ckpath.h"
#include "ckthread.h"
#include "cktime.h"

#include <stdatomic.h>

#define DIR_NAME "tests/bin/http_tmp"

/* ---- a small server on this PC, so the tests need no internet. One request for each connection. ---- */
static SOCKET listener = INVALID_SOCKET;
static int port;
static atomic_int served;
static char big[300000];
static const char *file_tag = "\"v1\""; /* what /file says its file is */
static atomic_int file_asked, file_from;
static const char packed[] = "\x1f\x8b\x08\x00\x00\x00\x00\x00\x02\xff\xcb\x48\xcd\xc9\xc9\xd7\x51\x28\xcd\x2b\x48\x4c\xce\x4e\x4d\x51\xc8\x18\xe5\x93\xc4\x07\x00\x0f\x66\xef\x22\x40\x01\x00\x00";

static void send_all(SOCKET s, const char *p, size_t n) {
    while (n) {
        int k = send(s, p, n > 20000 ? 20000 : (int)n, 0);
        if (k <= 0) return;
        p += k, n -= (size_t)k;
    }
}
static atomic_int page_version = 1;
static void reply(SOCKET s, const char *status, const char *more, const char *body, size_t n) {
    char *head = ck_format("HTTP/1.1 %s\r\nContent-Length: %zu\r\nConnection: close\r\n%s\r\n", status, n, more);
    send_all(s, head, strlen(head)), send_all(s, body, n);
    free(head);
}
static void serve(SOCKET s) {
    ck_text in = {0};
    ck_reserve(&in, 0);
    char buf[8192];
    size_t head = 0, length = 0;
    for (;;) { /* the head, then as much body as it announces */
        if (!head) {
            const char *end = strstr(in.p, "\r\n\r\n");
            if (end) {
                head = (size_t)(end - in.p) + 4;
                const char *l = ck_find_nocase(in.p, "content-length:");
                if (l) length = (size_t)atoi(l + 15);
            }
        }
        if (head && in.len >= head + length) break;
        int k = recv(s, buf, sizeof buf, 0);
        if (k <= 0) { ck_text_free(&in); return; }
        ck_addn(&in, buf, (size_t)k);
    }
    atomic_fetch_add(&served, 1);
    char path[128] = "";
    sscanf(in.p, "%*s %127s", path);
    path[strcspn(path, "?")] = '\0';
    if (!strcmp(path, "/tagged") || !strcmp(path, "/dated")) { /* a page with versions: "still right" for who has the current one */
        char mark[80], want[120];
        int v = atomic_load(&page_version);
        if (path[1] == 't') snprintf(mark, sizeof mark, "ETag: \"v%d\"\r\n", v), snprintf(want, sizeof want, "If-None-Match: \"v%d\"\r\n", v);
        else snprintf(mark, sizeof mark, "Last-Modified: Thu, 0%d Dec 2026 10:00:00 GMT\r\n", v), snprintf(want, sizeof want, "If-Modified-Since: Thu, 0%d Dec 2026 10:00:00 GMT\r\n", v);
        char *more = ck_format("%sContent-Type: text/plain\r\n", mark), body[32];
        snprintf(body, sizeof body, "version %d", v);
        if (ck_find_nocase(in.p, want)) reply(s, "304 Not Modified", mark, "", 0);
        else if (v == 9) reply(s, "500 Broken", "", "oops", 4);
        else reply(s, "200 OK", more, body, strlen(body));
        free(more);
    } else if (!strcmp(path, "/hello")) reply(s, "200 OK", "Content-Type: text/plain; charset=utf-8\r\n", "hello", 5);
    else if (!strcmp(path, "/echo")) reply(s, "200 OK", "", in.p, in.len); /* the request itself, to look at */
    else if (!strcmp(path, "/missing")) reply(s, "404 Not Found", "", "no such thing", 13);
    else if (!strcmp(path, "/created")) reply(s, "201 Created", "", "", 0);
    else if (!strcmp(path, "/moved")) reply(s, "302 Found", "Location: /hello\r\n", "go there", 8);
    else if (!strcmp(path, "/big")) reply(s, "200 OK", "", big, sizeof big);
    else if (!strcmp(path, "/packed")) reply(s, "200 OK", "Content-Encoding: gzip\r\n", packed, sizeof packed - 1);
    else if (!strcmp(path, "/pieces")) {
        static const char a[] = "HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\nConnection: close\r\n\r\n5\r\nfirst\r\n8\r\n, second\r\n0\r\n\r\n";
        send_all(s, a, sizeof a - 1);
    } else if (!strcmp(path, "/slow")) ck_sleep(1.5), reply(s, "200 OK", "", "late", 4);
    else if (!strcmp(path, "/half")) send_all(s, "HTTP/1.1 200 OK\r\nContent-Length: 1000\r\nConnection: close\r\n\r\nonly this", 69);
    else if (!strcmp(path, "/lines")) reply(s, "200 OK", "", "first\r\nsecond\n\nlast", 20);
    else if (!strcmp(path, "/events")) { /* as a chat model sends its words, with pauses */
        static const char *const parts[] = {"HTTP/1.1 200 OK\r\nContent-Type: text/event-stream\r\nConnection: close\r\n\r\n: hello\n\ndata: one\n\nda",
                                            "ta: two\ndata:  and more\nevent: x\n\n", "id: 7\r\ndata: three\r\n\r\ndata: [DONE]"};
        for (int i = 0; i < 3; i++) send_all(s, parts[i], strlen(parts[i])), ck_sleep(0.15);
    } else if (!strcmp(path, "/stall")) {
        static const char begun[] = "HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\nConnection: close\r\n\r\n5\r\nbegun\r\n";
        send_all(s, begun, sizeof begun - 1);
        ck_sleep(1.0);
    } else if (!strcmp(path, "/chunks")) { /* in pieces that say their length, as most servers stream */
        static const char *const parts[] = {"HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\nConnection: close\r\n\r\n", "5\r\nfirst\r\n", "8\r\n, second\r\n", "0\r\n\r\n"};
        for (int i = 0; i < 4; i++) send_all(s, parts[i], strlen(parts[i])), ck_sleep(0.15);
    } else if (ck_starts(path, "/file")) { /* a file server: parts on request, unless told otherwise by the path */
        const char *r = ck_find_nocase(in.p, "\r\nrange: bytes="), *cond = ck_find_nocase(in.p, "\r\nif-range: ");
        size_t from = r ? (size_t)atoll(r + 15) : 0;
        bool same = !cond || !strncmp(cond + 12, file_tag, strlen(file_tag));
        atomic_fetch_add(&file_asked, 1);
        if (r) atomic_store(&file_from, (int)from);
        if (!strcmp(path, "/file/whole") || !same) from = 0, r = NULL;
        if (r && from >= sizeof big) reply(s, "416 Range Not Satisfiable", "", "", 0);
        else {
            size_t n = sizeof big - from, sent = !strcmp(path, "/file/flaky") && n > 100000 ? 100000 : n; /* flaky: it breaks off each time */
            char *head = ck_format("HTTP/1.1 %s\r\nContent-Length: %zu\r\nConnection: close\r\n%s%s%s\r\n", r ? "206 Partial Content" : "200 OK", n,
                                   strcmp(path, "/file/notag") ? "ETag: " : "", strcmp(path, "/file/notag") ? file_tag : "", strcmp(path, "/file/notag") ? "\r\n" : "");
            send_all(s, head, strlen(head)), send_all(s, big + from, sent);
            free(head);
        }
    } else if (strcmp(path, "/drop")) reply(s, "500 Oops", "", "", 0); /* /drop: closed without a word */
    ck_text_free(&in);
}
static void server(void *ctx) {
    (void)ctx;
    for (SOCKET s; (s = accept(listener, NULL, NULL)) != INVALID_SOCKET;) {
        serve(s);
        shutdown(s, SD_SEND);
        char rest[256];
        while (recv(s, rest, sizeof rest, 0) > 0) {} /* until the other side has read it all */
        closesocket(s);
    }
}
static ck_thread *start_server(void) {
    WSADATA w;
    WSAStartup(MAKEWORD(2, 2), &w);
    struct sockaddr_in at = {.sin_family = AF_INET, .sin_addr.s_addr = htonl(INADDR_LOOPBACK)};
    int size = sizeof at;
    listener = socket(AF_INET, SOCK_STREAM, 0);
    bind(listener, (struct sockaddr *)&at, sizeof at), listen(listener, 16);
    getsockname(listener, (struct sockaddr *)&at, &size);
    port = ntohs(at.sin_port);
    for (size_t i = 0; i < sizeof big; i++) big[i] = (char)('a' + i % 23);
    return ck_thread_start(server, NULL, 0);
}
static const char *at(const char *path) { /* good until four more were asked for; each thread has its own */
    static _Thread_local char texts[4][96];
    static _Thread_local int next;
    char *t = texts[next++ % 4];
    snprintf(t, sizeof texts[0], "http://127.0.0.1:%d%s", port, path);
    return t;
}
#define FAILS(call, words)               \
    do {                                 \
        CHECK(!(call));                  \
        CHECK_EQ_STR(ck_error(), words); \
    } while (0)

static bool is_set(void *flag) { return atomic_load((atomic_int *)flag); }
static void set_soon(void *flag) { ck_sleep(0.2), atomic_store((atomic_int *)flag, 1); }
CTEST_SUITE("asking a server") {
    CTEST("a plain answer") {
        ck_answer a = {0};
        CHECK(ck_http(&a, at("/hello"), NULL));
        CHECK(a.status == 200 && a.body.len == 5 && !strcmp(a.body.p, "hello") && a.type && !strcmp(a.type, "text/plain; charset=utf-8"));
        ck_answer_free(&a);
        CHECK(!a.body.p && !a.type && !a.status);
        ck_answer_free(&a);
        CHECK(ck_http(&a, at("/created"), NULL) && a.status == 201 && a.body.len == 0 && !strcmp(ck_cstr(&a.body), "") && !a.type);
        ck_answer_free(&a);
    }
    CTEST("what is sent: method, headers, token, type, agent and body") {
        ck_answer a = {0};
        CHECK(ck_http(&a, at("/echo?q=a%20b&k=1"), NULL));
        CHECK(ck_starts(a.body.p, "GET /echo?q=a%20b&k=1 HTTP/1.1\r\n") && strstr(a.body.p, "User-Agent: CKit\r\n") && !strstr(a.body.p, "Authorization"));
        ck_http_how how = {.headers = (const char *[]){"X-One: 1", "Accept: application/json", NULL}, .token = "abc.def", .type = "application/json", .agent = "Tester/2.0 (me)", .body = "{\"n\": 1}"};
        CHECK(ck_http(&a, at("/echo"), &how));
        CHECK(ck_starts(a.body.p, "POST /echo HTTP/1.1\r\n") && ck_ends(a.body.p, "\r\n\r\n{\"n\": 1}"));
        CHECK(strstr(a.body.p, "X-One: 1\r\n") && strstr(a.body.p, "Accept: application/json\r\n") && strstr(a.body.p, "Authorization: Bearer abc.def\r\n"));
        CHECK(strstr(a.body.p, "Content-Type: application/json\r\n") && strstr(a.body.p, "User-Agent: Tester/2.0 (me)\r\n") && strstr(a.body.p, "Content-Length: 8\r\n"));
        how = (ck_http_how){.method = "PUT", .body = "a\0b\xff", .body_len = 4};
        CHECK(ck_http(&a, at("/echo"), &how));
        CHECK(ck_starts(a.body.p, "PUT /echo") && a.body.len > 4 && !memcmp(a.body.p + a.body.len - 4, "a\0b\xff", 4));
        how = (ck_http_how){.method = "DELETE"};
        CHECK(ck_http(&a, at("/echo"), &how) && ck_starts(a.body.p, "DELETE /echo"));
        ck_answer_free(&a);
    }
    CTEST("large, in pieces, and compressed answers arrive whole") {
        ck_answer a = {0};
        CHECK(ck_http(&a, at("/big"), NULL) && a.body.len == sizeof big && !memcmp(a.body.p, big, sizeof big) && a.body.p[a.body.len] == '\0');
        CHECK(ck_http(&a, at("/pieces"), NULL) && !strcmp(a.body.p, "first, second"));
        CHECK(ck_http(&a, at("/packed"), NULL) && a.body.len == 320 && ck_starts(a.body.p, "hello, unpacked hello, unpacked "));
        ck_answer_free(&a);
    }
    CTEST("an answer that says no is a failure with its number, and its text is kept") {
        ck_answer a = {0};
        FAILS(ck_http(&a, at("/missing?key=SECRET"), NULL), "127.0.0.1/missing answered: 404"); /* the key is not in the message */
        CHECK(a.status == 404 && !strcmp(a.body.p, "no such thing") && !strcmp(ck_reason(), "404"));
        FAILS(ck_http(&a, at("/other"), NULL), "127.0.0.1/other answered: 500");
        ck_answer_free(&a);
    }
    CTEST("redirects are followed, unless told to stay or a token is sent") {
        ck_answer a = {0};
        CHECK(ck_http(&a, at("/moved"), NULL) && a.status == 200 && !strcmp(a.body.p, "hello"));
        CHECK(a.url && ck_ends(a.url, "/hello")); /* where the answer came from */
        CHECK(!ck_http(&a, at("/moved"), &(ck_http_how){.stay = true}) && a.status == 302 && !strcmp(a.body.p, "go there"));
        CHECK(a.url && ck_ends(a.url, "/moved"));
        CHECK(!ck_http(&a, at("/moved"), &(ck_http_how){.token = "t"}) && a.status == 302);
        ck_answer_free(&a);
    }
    CTEST("what goes wrong on the way") {
        ck_answer a = {0};
        FAILS(ck_http(&a, at("/drop"), NULL), "Can't reach 127.0.0.1: it gave no proper answer");
        CHECK(a.status == 0 && !strcmp(ck_cstr(&a.body), ""));
        FAILS(ck_http(&a, at("/half"), NULL), "Can't reach 127.0.0.1: the connection broke");
        CHECK(a.status == 200 && !strcmp(a.body.p, "only this")); /* what did arrive is kept */
        FAILS(ck_http(&a, at("/big"), &(ck_http_how){.max = 1000}), "127.0.0.1 sent more than the 1000 bytes that were allowed");
        CHECK(ck_http(&a, at("/hello"), &(ck_http_how){.max = 5}));
        double began = ck_seconds();
        FAILS(ck_http(&a, at("/slow"), &(ck_http_how){.timeout = 0.3}), "Can't reach 127.0.0.1: it took too long");
        CHECK(ck_seconds() - began < 0.8);
        ck_sleep(1.5); /* until the server is done with that one */
        /* a port nobody listens on: the one after ours is free more often than not, so only look at how it fails */
        SOCKET s = socket(AF_INET, SOCK_STREAM, 0);
        struct sockaddr_in free_at = {.sin_family = AF_INET, .sin_addr.s_addr = htonl(INADDR_LOOPBACK)};
        int size = sizeof free_at;
        bind(s, (struct sockaddr *)&free_at, sizeof free_at), getsockname(s, (struct sockaddr *)&free_at, &size);
        closesocket(s);
        char *nobody = ck_format("http://127.0.0.1:%d/", ntohs(free_at.sin_port));
        FAILS(ck_http(&a, nobody, &(ck_http_how){.timeout = 3}), "Can't reach 127.0.0.1: nothing answers there");
        free(nobody), ck_answer_free(&a);
    }
    CTEST("a request that is told to stop") {
        ck_answer a = {0};
        atomic_int flag = 0;
        ck_http_how how = {.stop = is_set, .stop_ctx = &flag};
        CHECK(ck_http(&a, at("/hello"), &how));
        double began = ck_seconds();
        ck_thread *t = ck_thread_start(set_soon, &flag, 0);
        FAILS(ck_http(&a, at("/slow"), &how), "The request to 127.0.0.1 was stopped");
        CHECK(ck_seconds() - began < 0.8);
        ck_thread_join(t);
        int before = atomic_load(&served);
        FAILS(ck_http(&a, at("/hello"), &how), "The request to 127.0.0.1 was stopped"); /* before it began: never sent */
        CHECK(!ck_http_save(at("/hello"), DIR_NAME "/no.txt", &how) && !ck_is_file(DIR_NAME "/no.txt"));
        ck_download *d = ck_download_start(at("/hello"), DIR_NAME "/no.txt", &(ck_download_how){.http = &how});
        CHECK(ck_download_wait(d, 1) && !ck_download_look(d).ok);
        CHECK_EQ_STR(ck_download_error(d), "The request to 127.0.0.1 was stopped");
        ck_download_close(d);
        CHECK_EQ_INT(atomic_load(&served), before);
        ck_sleep(1.5); /* until the server is done with the slow one */
        atomic_store(&flag, 0);
        ck_stream *s = ck_http_start(at("/stall"), &how);
        ck_text got = {0};
        CHECK(ck_stream_take(s, &got, 1) == CK_GOT);
        began = ck_seconds(), atomic_store(&flag, 1);
        CHECK(ck_stream_take(s, &got, 3) == CK_ENDED && ck_seconds() - began < 0.6 && !ck_stream_ok(s));
        ck_stream_close(s), ck_text_free(&got), ck_answer_free(&a);
    }
    CTEST("what is not an address or not a header never leaves the PC") {
        ck_answer a = {0};
        int before = atomic_load(&served);
        FAILS(ck_http(&a, "ftp://example.com/x", NULL), "\"ftp://example.com/x\" is not a web address: it should start with https:// or http://");
        FAILS(ck_http(&a, "example.com?key=SECRET", NULL), "\"example.com\" is not a web address: it should start with https:// or http://");
        FAILS(ck_http(&a, "", NULL), "\"\" is not a web address: it should start with https:// or http://");
        FAILS(ck_http(&a, at("/echo"), &(ck_http_how){.headers = (const char *[]){"X-A: 1\r\nX-Evil: 2", NULL}}), "\"X-A: 1\r\nX-Evil: 2\" is not a header like \"Name: value\"");
        FAILS(ck_http(&a, at("/echo"), &(ck_http_how){.headers = (const char *[]){"no colon", NULL}}), "\"no colon\" is not a header like \"Name: value\"");
        FAILS(ck_http(&a, at("/echo"), &(ck_http_how){.token = "a\nb"}), "The token has a line end in it");
        CHECK(atomic_load(&served) == before && a.status == 0);
        ck_answer_free(&a);
    }
    CTEST("many threads at once") {
        enum { N = 6 };
        static struct ask { bool ok; } asks[N];
        ck_thread *t[N];
        void each(void *ctx);
        for (int i = 0; i < N; i++) t[i] = ck_thread_start(each, &asks[i], 0);
        int good = 0;
        for (int i = 0; i < N; i++) ck_thread_join(t[i]), good += asks[i].ok;
        CHECK_EQ_INT(good, N);
    }
}
void each(void *ctx) {
    bool *ok = ctx;
    ck_answer a = {0};
    *ok = true;
    for (int i = 0; i < 5; i++) *ok &= ck_http(&a, at("/big"), NULL) && a.body.len == sizeof big && !memcmp(a.body.p, big, sizeof big);
    ck_answer_free(&a);
}

CTEST_SUITE("into a file") {
    CTEST("a download is all there or not there at all") {
        ck_make_dirs(DIR_NAME);
        const char *to = DIR_NAME "/\xE3\x81\x82 big.bin", *tmp = DIR_NAME "/\xE3\x81\x82 big.bin.tmp";
        ck_remove(to);
        CHECK(ck_http_save(at("/big"), to, NULL));
        size_t n = 0;
        char *got = ck_read_file(to, &n);
        CHECK(got && n == sizeof big && !memcmp(got, big, n) && !ck_is_file(tmp));
        free(got);
        CHECK(ck_http_save(at("/hello"), to, NULL) && ck_file_size(to) == 5); /* replaces what was there */
        FAILS(ck_http_save(at("/missing"), to, NULL), "127.0.0.1/missing answered: 404");
        CHECK(ck_file_size(to) == 5 && !ck_is_file(tmp)); /* the old file stays, and no error page was saved */
        CHECK(!ck_http_save(at("/half"), to, NULL) && ck_file_size(to) == 5 && !ck_is_file(tmp));
        FAILS(ck_http_save(at("/big"), to, &(ck_http_how){.max = 70000}), "127.0.0.1 sent more than the 70000 bytes that were allowed");
        CHECK(ck_file_size(to) == 5 && !ck_is_file(tmp));
        CHECK(!ck_http_save(at("/hello"), DIR_NAME "/no such folder/x.bin", NULL) && ck_missing());
        ck_remove(to);
    }
}

CTEST_SUITE("addresses") {
    CTEST("an answer read while it arrives: all of it, by line, and by event") {
        ck_text t = {0};
        ck_stream *s = ck_http_start(at("/big"), NULL), *s2;
        ck_got g;
        int pieces = 0;
        while ((g = ck_stream_take(s, &t, CK_FOREVER)) == CK_GOT) pieces++;
        CHECK(g == CK_ENDED && pieces >= 1 && t.len == sizeof big && !memcmp(t.p, big, sizeof big));
        CHECK(ck_stream_ok(s) && ck_stream_status(s) == 200 && !ck_stream_error(s)[0]);
        CHECK(ck_stream_take(s, &t, 0) == CK_ENDED && ck_stream_line(s, &t, 0) == CK_ENDED && ck_stream_event(s, &t, 0) == CK_ENDED);
        ck_stream_close(s);

        s = ck_http_start(at("/lines"), NULL);
        const char *want[] = {"first", "second", "", "last"};
        for (int i = 0; i < 4; i++) {
            CHECK(ck_stream_line(s, &t, 5) == CK_GOT);
            CHECK_EQ_STR(ck_cstr(&t), want[i]);
        }
        CHECK(ck_stream_line(s, &t, 5) == CK_ENDED && ck_stream_ok(s));
        ck_stream_close(s);

        s = ck_http_start(at("/events"), NULL);
        CHECK(ck_stream_event(s, &t, 0) == CK_NOTHING_YET || !strcmp(ck_cstr(&t), "one")); /* asking never waits */
        const char *events[] = {"one", "two\n and more", "three", "[DONE]"};
        double t0 = ck_seconds(), first = 0;
        for (int i = !strcmp(ck_cstr(&t), "one"); i < 4; i++) {
            CHECK(ck_stream_event(s, &t, 5) == CK_GOT);
            CHECK_EQ_STR(ck_cstr(&t), events[i]);
            if (i == 0) first = ck_seconds() - t0;
        }
        CHECK(first < 0.25); /* the first one is there long before the last was sent */
        s2 = ck_http_start(at("/chunks"), NULL);
        t0 = ck_seconds();
        ck_text_clear(&t);
        CHECK(ck_stream_take(s2, &t, 5) == CK_GOT && !strcmp(ck_cstr(&t), "first") && ck_seconds() - t0 < 0.3);
        CHECK(ck_stream_take(s2, &t, 5) == CK_GOT && !strcmp(ck_cstr(&t), "first, second") && ck_seconds() - t0 < 0.45);
        CHECK(ck_stream_take(s2, &t, 5) == CK_ENDED && ck_stream_ok(s2));
        ck_stream_close(s2);
        CHECK(ck_stream_event(s, &t, 5) == CK_ENDED && ck_stream_ok(s));
        ck_stream_close(s);
        ck_text_free(&t);
        ck_stream_close(NULL);
    }
    CTEST("a stream that fails says why, and one that is closed early stops at once") {
        ck_text t = {0};
        ck_stream *s = ck_http_start(at("/missing"), NULL);
        CHECK(ck_stream_take(s, &t, 5) == CK_ENDED && t.len == 0);
        CHECK(!ck_stream_ok(s) && ck_stream_status(s) == 404);
        CHECK_EQ_STR(ck_stream_error(s), "127.0.0.1/missing answered: 404: no such thing");
        ck_stream_close(s);
        s = ck_http_start("ftp://nowhere", NULL);
        CHECK(ck_stream_line(s, &t, 5) == CK_ENDED && !ck_stream_ok(s) && strstr(ck_stream_error(s), "not a web address"));
        ck_stream_close(s);
        s = ck_http_start(at("/half"), NULL); /* 1000 bytes announced, 9 sent */
        CHECK(ck_stream_take(s, &t, 5) == CK_GOT);
        CHECK_EQ_STR(ck_cstr(&t), "only this");
        CHECK(ck_stream_take(s, &t, 5) == CK_ENDED && !ck_stream_ok(s) && strstr(ck_stream_error(s), "the connection broke"));
        ck_stream_close(s);
        ck_http_how how = {.method = "POST", .body = "{\"stream\": true}", .type = "application/json", .headers = (const char *[]){"X-One: 1", NULL}};
        s = ck_http_start(at("/echo"), &how);
        how = (ck_http_how){0}; /* it was copied */
        ck_text_clear(&t);
        while (ck_stream_take(s, &t, 5) == CK_GOT) {}
        CHECK(ck_starts(ck_cstr(&t), "POST /echo") && strstr(t.p, "X-One: 1\r\n") && ck_ends(t.p, "{\"stream\": true}"));
        ck_stream_close(s);
        ck_text_clear(&t);
        s = ck_http_start(at("/stall"), NULL);
        double t0 = ck_seconds();
        CHECK(ck_stream_take(s, &t, 5) == CK_GOT);
        CHECK(ck_seconds() - t0 < 0.5 && ck_stream_status(s) == 200);
        CHECK(ck_stream_take(s, &t, 0.05) == CK_NOTHING_YET);
        t0 = ck_seconds();
        ck_stream_close(s); /* while the server still holds the line */
        CHECK(ck_seconds() - t0 < 0.5);
        ck_text_free(&t);
        ck_sleep(1.0); /* until the server is free again */
    }
    CTEST("a large file: fetched, checked, and never half there") {
        ck_remove_tree(DIR_NAME);
        CHECK(ck_make_dirs(DIR_NAME));
        uint8_t sum[CK_SHA256];
        char hex[65], *path = DIR_NAME "/model.bin";
        ck_sha256(big, sizeof big, sum), ck_hex(sum, sizeof sum, hex);
        ck_download *d = ck_download_start(at("/file"), path, &(ck_download_how){.sha256 = hex});
        CHECK(ck_download_wait(d, CK_FOREVER));
        ck_download_state st = ck_download_look(d);
        CHECK(st.done && st.ok && st.got == (int64_t)sizeof big && st.all == st.got && !ck_download_error(d)[0]);
        CHECK(ck_file_size(path) == (int64_t)sizeof big && !ck_is_file(DIR_NAME "/model.bin.part") && !ck_is_file(DIR_NAME "/model.bin.part.tag"));
        size_t n;
        char *got = ck_read_file(path, &n);
        CHECK(got && n == sizeof big && !memcmp(got, big, n));
        free(got);
        ck_download_close(d);
        ck_download_close(NULL);

        hex[0] = hex[0] == '0' ? '1' : '0'; /* another file than expected */
        ck_remove(path);
        d = ck_download_start(at("/file"), path, &(ck_download_how){.sha256 = hex});
        CHECK(ck_download_wait(d, 30));
        st = ck_download_look(d);
        CHECK(st.done && !st.ok && strstr(ck_download_error(d), "not the file that was expected"));
        CHECK(!ck_is_file(path) && !ck_is_file(DIR_NAME "/model.bin.part"));
        ck_download_close(d);

        d = ck_download_start(at("/missing"), path, NULL);
        CHECK(ck_download_wait(d, 30) && !ck_download_look(d).ok && strstr(ck_download_error(d), "404") && !ck_is_file(path));
        ck_download_close(d);
        d = ck_download_start(at("/file"), DIR_NAME "/no/such/folder/x.bin", NULL);
        CHECK(ck_download_wait(d, 30) && !ck_download_look(d).ok && ck_download_error(d)[0]);
        ck_download_close(d);
    }
    CTEST("a connection that keeps breaking is taken up where it stopped") {
        char *path = DIR_NAME "/flaky.bin";
        atomic_store(&file_asked, 0);
        ck_download *d = ck_download_start(at("/file/flaky"), path, NULL);
        CHECK(ck_download_wait(d, 60));
        CHECK(ck_download_look(d).ok);
        CHECK_EQ_INT(atomic_load(&file_asked), 3); /* 100000 a time */
        CHECK_EQ_INT(atomic_load(&file_from), 200000);
        size_t n;
        char *got = ck_read_file(path, &n);
        CHECK(got && n == sizeof big && !memcmp(got, big, n));
        free(got);
        ck_download_close(d);
    }
    CTEST("a download started again goes on from its .part file, if it is still the same file") {
        char *path = DIR_NAME "/again.bin", *part = DIR_NAME "/again.bin.part", *tag = DIR_NAME "/again.bin.part.tag";
        size_t n;
#define FETCH(url, how)                                    \
    do {                                                   \
        ck_download *d = ck_download_start(at(url), path, how); \
        CHECK(ck_download_wait(d, 60));                    \
        CHECK(ck_download_look(d).ok);                     \
        ck_download_close(d);                              \
        char *got = ck_read_file(path, &n);                \
        CHECK(got && n == sizeof big && !memcmp(got, big, n)); \
        free(got);                                         \
        ck_remove(path);                                   \
    } while (0)
        CHECK(ck_write_file(part, big, 123456) && ck_write_file(tag, file_tag, strlen(file_tag)));
        atomic_store(&file_asked, 0);
        FETCH("/file", NULL);
        CHECK_EQ_INT(atomic_load(&file_asked), 1);
        CHECK_EQ_INT(atomic_load(&file_from), 123456);

        CHECK(ck_write_file(part, "something else", 14) && ck_write_file(tag, "\"v0\"", 4)); /* the server has a newer file now */
        FETCH("/file", NULL);
        CHECK(ck_write_file(part, "something else", 14)); /* nothing says which file this was part of: not trusted */
        atomic_store(&file_from, -1);
        FETCH("/file", NULL);
        CHECK_EQ_INT(atomic_load(&file_from), -1);
        uint8_t sum[CK_SHA256];
        char hex[65];
        ck_sha256(big, sizeof big, sum), ck_hex(sum, sizeof sum, hex);
        CHECK(ck_write_file(part, big, 1000)); /* but with a checksum to test the result against, it is */
        FETCH("/file/notag", &(ck_download_how){.sha256 = hex});
        CHECK_EQ_INT(atomic_load(&file_from), 1000);
        CHECK(ck_write_file(part, big, 5000) && ck_write_file(tag, file_tag, strlen(file_tag))); /* a server that only sends whole files */
        FETCH("/file/whole", NULL);
        CHECK(ck_write_file(part, big, sizeof big) && ck_write_file(tag, file_tag, strlen(file_tag))); /* all of it was there already */
        FETCH("/file", NULL);
        CHECK(ck_write_file(part, big, sizeof big)); /* the same, with a checksum: nothing is fetched again */
        atomic_store(&file_asked, 0);
        FETCH("/file/notag", &(ck_download_how){.sha256 = hex});
        CHECK_EQ_INT(atomic_load(&file_asked), 1);
        CHECK(!ck_is_file(part) && !ck_is_file(tag));
    }
    CTEST("closing a download keeps what it has, and progress can be watched") {
        char *path = DIR_NAME "/stopped.bin";
        ck_download *d = ck_download_start(at("/file/flaky"), path, &(ck_download_how){.tries = 1});
        ck_download_state st = ck_download_look(d);
        CHECK(!st.ok && st.got >= 0);
        while (!(st = ck_download_look(d)).done && st.got < 100000) ck_sleep(0.01);
        CHECK(st.all == (int64_t)sizeof big);
        ck_download_close(d);
        CHECK(!ck_is_file(path) && ck_file_size(DIR_NAME "/stopped.bin.part") >= 100000);
        d = ck_download_start(at("/file"), path, NULL);
        CHECK(ck_download_wait(d, 60) && ck_download_look(d).ok && ck_download_look(d).speed == 0);
        ck_download_close(d);
        ck_remove_tree(DIR_NAME);
    }
    CTEST("answers kept in a cache: not asked twice, asked cheaply, and there without a server") {
        ck_remove_tree("tests/bin/http_cache");
        ck_cache *c = ck_cache_open("tests/bin/http_cache", NULL);
        CHECK(c != NULL);
        if (!c) return;
        ck_answer a = {0};
        for (int kind = 0; kind < 2; kind++) {
            const char *page = kind ? "/dated" : "/tagged";
            atomic_store(&page_version, 1);
            ck_cache_pretend(c, 0);
            int before = atomic_load(&served);
            CHECK(ck_http_cached(c, &a, at(page), NULL, 60) && !a.cached && !a.stale && !strcmp(ck_cstr(&a.body), "version 1"));
            CHECK(a.type && !strcmp(a.type, "text/plain") && (kind ? a.changed != NULL : a.etag && !strcmp(a.etag, "\"v1\"")));
            CHECK(ck_http_cached(c, &a, at(page), NULL, 60) && a.cached && !strcmp(ck_cstr(&a.body), "version 1") && a.status == 200);
            CHECK(a.type && !strcmp(a.type, "text/plain") && a.url && strstr(a.url, page));
            CHECK_EQ_INT(atomic_load(&served) - before, 1); /* young enough: the server was not asked */
            ck_cache_pretend(c, 100);
            CHECK(ck_http_cached(c, &a, at(page), NULL, 60) && a.cached && !a.stale && !strcmp(ck_cstr(&a.body), "version 1"));
            CHECK_EQ_INT(atomic_load(&served) - before, 2); /* asked, and it said "still right" */
            CHECK(ck_http_cached(c, &a, at(page), NULL, 60) && a.cached);
            CHECK_EQ_INT(atomic_load(&served) - before, 2); /* which counts as fetched anew */
            atomic_store(&page_version, 2);
            ck_cache_pretend(c, 200);
            CHECK(ck_http_cached(c, &a, at(page), NULL, 60) && !a.cached && !strcmp(ck_cstr(&a.body), "version 2"));
            CHECK(ck_http_cached(c, &a, at(page), NULL, 0) && a.cached && !strcmp(ck_cstr(&a.body), "version 2")); /* fresh 0: always asked */
            CHECK_EQ_INT(atomic_load(&served) - before, 4);
            atomic_store(&page_version, 9); /* the server breaks */
            ck_cache_pretend(c, 300);
            CHECK(ck_http_cached(c, &a, at(page), NULL, 60) && a.stale && !a.cached && !strcmp(ck_cstr(&a.body), "version 2"));
            CHECK(strstr(ck_error(), "answered: 500") != NULL);
        }
        /* no server at all, and nothing kept: the failure as it is */
        CHECK(!ck_http_cached(c, &a, "http://127.0.0.1:9/none", NULL, 60) && a.status == 0);
        CHECK(!ck_http_cached(c, &a, at("/missing"), NULL, 60) && a.status == 404 && !strcmp(ck_cstr(&a.body), "no such thing"));
        CHECK(!ck_http_cached(c, &a, at("/missing"), NULL, 60) && a.status == 404); /* a "no" is not kept */
        CHECK(ck_http_cached(c, &a, at("/hello"), NULL, 60) && !a.cached && ck_http_cached(c, &a, at("/hello"), NULL, 60) && a.cached); /* no mark needed */
        FAILS(ck_http_cached(c, &a, at("/hello"), &(ck_http_how){.body = "x"}, 60), "Only a GET can be answered from a cache");
        ck_answer_free(&a);
        ck_cache_close(c);
        ck_remove_tree("tests/bin/http_cache");
    }
    CTEST("text made safe for an address") {
        char *e = ck_url_escape("a b&c=d/e?f#g+h");
        CHECK_EQ_STR(e, "a%20b%26c%3Dd%2Fe%3Ff%23g%2Bh");
        free(e), e = ck_url_escape("AZaz09-_.~");
        CHECK_EQ_STR(e, "AZaz09-_.~");
        free(e), e = ck_url_escape("\xE3\x81\x82%");
        CHECK_EQ_STR(e, "%E3%81%82%25");
        free(e), e = ck_url_escape("");
        CHECK_EQ_STR(e, "");
        free(e);
    }
}

CTEST_SUITE("the real internet") {
    CTEST("https, only when CKIT_TEST_INTERNET is set") {
        if (!getenv("CKIT_TEST_INTERNET")) CTEST_SKIP("no CKIT_TEST_INTERNET");
        else {
            ck_answer a = {0};
            double t0 = ck_seconds();
            CHECK(ck_http(&a, "https://example.com/", NULL) && a.status == 200 && ck_find_nocase(a.body.p, "<html"));
            double first = ck_seconds() - t0;
            t0 = ck_seconds();
            CHECK(ck_http(&a, "https://example.com/", NULL));
            printf("  first %.0f ms, again %.0f ms\n", first * 1000, (ck_seconds() - t0) * 1000);
            FAILS(ck_http(&a, "https://no-such-host.invalid/", NULL), "Can't reach no-such-host.invalid: there is no such address, or no internet");
            CHECK(!ck_http(&a, "https://expired.badssl.com/", NULL) && a.status == 0);
            printf("  a bad certificate: %s\n", ck_error());
            ck_answer_free(&a);
        }
    }
}

int main(int argc, char **argv) {
    ck_thread *t = start_server();
    int failed = ctest_run_all(argc, argv);
    closesocket(listener); /* which ends the server's wait for the next connection */
    ck_thread_join(t);
    WSACleanup();
    return failed;
}
