#define __USE_MINGW_ANSI_STDIO 1
#include <winsock2.h>

#include "ctest.h"
#include "ckhttp.h"
#include "ckserve.h"
#include "ckthread.h"

#include <stdlib.h>
#include <string.h>

/* ---- the other side: a thread that asks, while the test's own thread serves ---- */
typedef struct ask {
    const char *path, *body, *type, *method;
    const char *const *headers;
    ck_answer a;
    bool ok;
    ck_serve *s;
} ask;
static void asking(void *ctx) {
    ask *q = ctx;
    char *url = ck_format("%s%s", ck_serve_address(q->s), q->path);
    q->ok = ck_http(&q->a, url, &(ck_http_how){.method = q->method, .body = q->body, .type = q->type, .headers = q->headers, .timeout = 10});
    free(url);
}
/* What goes over the wire, word for word, and what comes back. */
static char *raw(ck_serve *s, const char *request, size_t len) {
    SOCKET c = socket(AF_INET, SOCK_STREAM, 0);
    struct sockaddr_in at = {.sin_family = AF_INET, .sin_addr.s_addr = htonl(INADDR_LOOPBACK), .sin_port = htons((u_short)ck_serve_port(s))};
    ck_text got = {0};
    ck_reserve(&got, 0);
    if (!connect(c, (struct sockaddr *)&at, sizeof at)) {
        send(c, request, (int)len, 0);
        shutdown(c, SD_SEND);
        char buf[4096];
        for (int k; (k = recv(c, buf, sizeof buf, 0)) > 0;) ck_addn(&got, buf, (size_t)k);
    }
    closesocket(c);
    return ck_take(&got);
}
typedef struct rawjob {
    ck_serve *s;
    const char *request;
    size_t len;
    char *got;
} rawjob;
static void raw_thread(void *ctx) {
    rawjob *j = ctx;
    j->got = raw(j->s, j->request, j->len ? j->len : strlen(j->request));
}
/* Sends it while this thread waits for requests; true if one came through to the app. */
static bool through(ck_serve *s, rawjob *j, const char *request, size_t len, ck_request *r) {
    *j = (rawjob){s, request, len, NULL};
    ck_thread *t = ck_thread_start(raw_thread, j, 0);
    bool came = false; /* a request it refuses, it refuses inside ck_serve_next, and the thread then has its answer */
    while (!came && !ck_thread_done(t, 0)) came = ck_serve_next(s, r, 0.02);
    if (came) ck_serve_answer(s, 200, "text/plain", "seen", 0);
    ck_thread_join(t);
    return came;
}

CTEST_SUITE("serve") {
    ck_serve *s = ck_serve_open(0);
    CTEST("opens on this PC only, and says where") {
        CHECK(s != NULL);
        CHECK(ck_serve_port(s) > 0);
        char want[40];
        CK_FMT(want, "http://127.0.0.1:%d", ck_serve_port(s));
        CHECK_EQ_STR(ck_serve_address(s), want);
        CHECK(ck_serve_open(ck_serve_port(s)) == NULL); /* taken */
        CHECK(strstr(ck_error(), "port") != NULL);
        ck_request r;
        double t = ck_seconds();
        CHECK(!ck_serve_next(s, &r, 0.1));
        CHECK(ck_seconds() - t > 0.05 && ck_seconds() - t < 2);
        CHECK(!ck_serve_next(s, &r, 0));
        ck_serve_close(NULL);
    }
    CTEST("a page: path, what follows the ?, headers, and the answer") {
        const char *headers[] = {"X-Key: abc 123", NULL};
        ask q = {.path = "/a%20page/x?state=s1&code=a%2Fb+c&empty=&k", .headers = headers, .s = s};
        ck_thread *t = ck_thread_start(asking, &q, 0);
        ck_request r;
        CHECK(ck_serve_next(s, &r, 5));
        CHECK_EQ_STR(r.method, "GET");
        CHECK_EQ_STR(r.path, "/a page/x");
        CHECK_EQ_STR(r.query, "state=s1&code=a%2Fb+c&empty=&k");
        CHECK_EQ_STR(r.body, "");
        CHECK_EQ_INT((int)r.body_len, 0);
        CHECK_EQ_STR(ck_serve_header(s, "x-key"), "abc 123");
        CHECK(ck_serve_header(s, "X-Other") == NULL && ck_serve_header(s, "X-Ke") == NULL);
        char v[16], small[3];
        CHECK(ck_serve_param(s, "state", v, sizeof v));
        CHECK_EQ_STR(v, "s1");
        CHECK(ck_serve_param(s, "code", v, sizeof v));
        CHECK_EQ_STR(v, "a/b c");
        CHECK(ck_serve_param(s, "empty", v, sizeof v));
        CHECK_EQ_STR(v, "");
        CHECK(!ck_serve_param(s, "k", v, sizeof v) && !ck_serve_param(s, "tate", v, sizeof v) && !ck_serve_param(s, "none", v, sizeof v));
        CHECK(!ck_serve_param(s, "code", small, sizeof small)); /* does not fit */
        ck_serve_answer(s, 200, "text/html", "<p>\xe5\xa3\xb0</p>", 0);
        ck_serve_answer(s, 404, "text/plain", "twice", 0); /* nothing left to answer: ignored */
        ck_thread_join(t);
        CHECK(q.ok);
        CHECK_EQ_INT(q.a.status, 200);
        CHECK_EQ_STR(ck_cstr(&q.a.body), "<p>\xe5\xa3\xb0</p>");
        CHECK_EQ_STR(q.a.type, "text/html; charset=utf-8");
        ck_answer_free(&q.a);
    }
    CTEST("a posted body, also one with NULs and of a megabyte") {
        size_t n = 1 << 20;
        char *big = ck_alloc(n + 1);
        for (size_t i = 0; i < n; i++) big[i] = (char)(i * 7);
        big[n] = 0;
        rawjob j;
        ck_request r;
        char *head = ck_format("POST /save HTTP/1.1\r\nHost: localhost:%d\r\nContent-Length: %zu\r\n\r\n", ck_serve_port(s), n);
        ck_text all = {0};
        ck_add(&all, head), ck_addn(&all, big, n);
        j = (rawjob){s, all.p, all.len, NULL};
        ck_thread *t = ck_thread_start(raw_thread, &j, 0);
        CHECK(ck_serve_next(s, &r, 5));
        CHECK_EQ_STR(r.method, "POST");
        CHECK_EQ_STR(r.path, "/save");
        CHECK(r.body_len == n && !memcmp(r.body, big, n) && r.body[n] == 0);
        ck_serve_answer(s, 201, "application/octet-stream", "a\0b", 3);
        ck_thread_join(t);
        CHECK(ck_starts(j.got, "HTTP/1.1 201 Created\r\n"));
        CHECK(strstr(j.got, "Content-Type: application/octet-stream\r\n") && strstr(j.got, "Content-Length: 3\r\n") && strstr(j.got, "Cache-Control: no-store\r\n"));
        CHECK(strstr(j.got, "X-Frame-Options: DENY\r\n") && strstr(j.got, "X-Content-Type-Options: nosniff\r\n"));
        free(j.got), free(head), free(big), ck_text_free(&all);

        ask q = {.path = "/form", .body = "name=A+B%26C&n=5", .type = "application/x-www-form-urlencoded", .s = s};
        t = ck_thread_start(asking, &q, 0);
        CHECK(ck_serve_next(s, &r, 5));
        char v[16];
        CHECK(ck_serve_form(s, "name", v, sizeof v));
        CHECK_EQ_STR(v, "A B&C");
        CHECK(ck_serve_form(s, "n", v, sizeof v) && !ck_serve_form(s, "m", v, sizeof v));
        CHECK_EQ_STR(ck_serve_header(s, "Content-Type"), "application/x-www-form-urlencoded");
        ck_serve_answer(s, 409, "application/json", "{\"no\": true}", 0);
        ck_thread_join(t);
        CHECK(!q.ok);
        CHECK_EQ_INT(q.a.status, 409);
        CHECK_EQ_STR(ck_cstr(&q.a.body), "{\"no\": true}");
        ck_answer_free(&q.a);
    }
    CTEST("a request left unanswered gets a 500 when the next is asked for") {
        ask q = {.path = "/forgotten", .s = s};
        ck_thread *t = ck_thread_start(asking, &q, 0);
        ck_request r;
        CHECK(ck_serve_next(s, &r, 5));
        CHECK(!ck_serve_next(s, &r, 0.05));
        ck_thread_join(t);
        CHECK_EQ_INT(q.a.status, 500);
        ck_answer_free(&q.a);
    }
    CTEST("what is not for this server never reaches the app") {
        rawjob j;
        ck_request r;
        char *req;
#define REFUSED(request, len, status)                           \
    CHECK(!through(s, &j, (request), (len), &r));               \
    CHECK(ck_starts(j.got, "HTTP/1.1 " status));                \
    free(j.got)
        REFUSED("GET / HTTP/1.1\r\nHost: evil.example\r\n\r\n", 0, "403"); /* a page elsewhere, with a name that points here */
        REFUSED("GET / HTTP/1.1\r\nHost: 127.0.0.1:1\r\n\r\n", 0, "403");
        REFUSED("GET / HTTP/1.1\r\n\r\n", 0, "403");
        req = ck_format("GET /%%00 HTTP/1.1\r\nHost: 127.0.0.1:%d\r\n\r\n", ck_serve_port(s));
        REFUSED(req, 0, "400");
        free(req);
        req = ck_format("GET /%%4 HTTP/1.1\r\nHost: 127.0.0.1:%d\r\n\r\n", ck_serve_port(s));
        REFUSED(req, 0, "400");
        free(req);
        REFUSED("nonsense\r\n\r\n", 0, "400");
        REFUSED("GET nowhere HTTP/1.1\r\nHost: x\r\n\r\n", 0, "400");
        REFUSED("GET / HTTP/1.1\r\nHost: x\r\nContent-Length: many\r\n\r\n", 0, "400");
        REFUSED("GET / HTTP/1.1\r\nHost: x\r\nContent-Length: -1\r\n\r\n", 0, "400");
        REFUSED("GET / HT\0TP/1.1\r\nHost: x\r\n\r\n", 30, "400");
        REFUSED("POST / HTTP/1.1\r\nHost: x\r\nTransfer-Encoding: chunked\r\n\r\n0\r\n\r\n", 0, "411");
        REFUSED("POST / HTTP/1.1\r\nHost: x\r\nContent-Length: 1048577\r\n\r\n", 0, "413");
        REFUSED("GET / HTTP/1.1\r\nHost: x\r\nContent-Length: 10\r\n\r\nshort", 0, "400"); /* cut off */
        char *long_head = ck_alloc(70001);
        memset(long_head, 'a', 70000), long_head[70000] = 0, memcpy(long_head, "GET /", 5);
        REFUSED(long_head, 0, "400");
        free(long_head);
        ck_serve_max(s, 4);
        req = ck_format("POST / HTTP/1.1\r\nHost: 127.0.0.1:%d\r\nContent-Length: 5\r\n\r\nabcde", ck_serve_port(s));
        REFUSED(req, 0, "413");
        free(req);
        req = ck_format("POST / HTTP/1.0\r\nhost:  LOCALHOST:%d\r\ncontent-length:4\r\n\r\nabcd", ck_serve_port(s)); /* small letters, and localhost */
        CHECK(through(s, &j, req, 0, &r));
        CHECK(ck_starts(j.got, "HTTP/1.1 200 OK") && ck_ends(j.got, "\r\n\r\nseen"));
        free(j.got), free(req);
        ck_serve_max(s, 1 << 20);
        CHECK(!through(s, &j, "", 0, &r)); /* a connection that says nothing, as browsers open them */
        CHECK_EQ_STR(j.got, "");
        free(j.got);
    }
    CTEST("only http and https addresses are opened") {
        CHECK(!ck_open_url("file:///C:/Windows/notepad.exe", false));
        CHECK(!ck_open_url("C:\\Windows\\notepad.exe", true));
        CHECK(!ck_open_url("http://127.0.0.1/\" --other", true));
        CHECK(strstr(ck_error(), "quote") != NULL);
    }
    ck_serve_close(s);
}
CTEST_MAIN()
