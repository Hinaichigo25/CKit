/* ckserve.c - see ckserve.h. */
#include <winsock2.h>
#include <ws2tcpip.h>

#include "ckserve.h"

#include "ckpath.h"

#include <shellapi.h>
#include <stdlib.h>
#include <string.h>

enum { HEAD_MAX = 65536, LINES_MAX = 100 };

struct ck_serve {
    SOCKET listener, client; /* client: the request being answered, or INVALID_SOCKET */
    int port;
    size_t max;
    char address[40];
    ck_text in, path;        /* the request as it came, cut into texts in place; its path, decoded */
    char *lines[LINES_MAX];  /* its headers, "Name: value" */
    size_t nlines;
    const char *query, *body;
};

static void send_all(SOCKET c, const char *p, size_t n) {
    while (n) {
        int k = send(c, p, n > 65536 ? 65536 : (int)n, 0);
        if (k <= 0) return;
        p += k, n -= (size_t)k;
    }
}
static const char *words_of(int status) {
    switch (status) {
    case 200: return "OK";
    case 201: return "Created";
    case 204: return "No Content";
    case 400: return "Bad Request";
    case 403: return "Forbidden";
    case 404: return "Not Found";
    case 405: return "Method Not Allowed";
    case 409: return "Conflict";
    case 411: return "Length Required";
    case 413: return "Content Too Large";
    case 500: return "Internal Server Error";
    }
    return status < 400 ? "OK" : "Error";
}
static void answer(SOCKET c, int status, const char *type, const void *body, size_t len) {
    bool text = ck_starts(type, "text/") || !strcmp(type, "application/json") || ck_ends(type, "javascript");
    char *head = ck_format("HTTP/1.1 %d %s\r\nContent-Type: %s%s\r\nContent-Length: %zu\r\nConnection: close\r\nCache-Control: no-store\r\n"
                           "X-Content-Type-Options: nosniff\r\nReferrer-Policy: same-origin\r\nX-Frame-Options: DENY\r\n\r\n",
                           status, words_of(status), type, text && !strstr(type, "charset") ? "; charset=utf-8" : "", len);
    send_all(c, head, strlen(head)), send_all(c, body, len);
    free(head);
    shutdown(c, SD_SEND); /* then wait until the other side has it all, or closing could cut the answer off */
    char rest[512];
    for (int i = 0; i < 64 && recv(c, rest, sizeof rest, 0) > 0; i++) {}
    closesocket(c);
}
static void refuse(SOCKET c, int status) { answer(c, status, "text/plain", words_of(status), strlen(words_of(status))); }

ck_serve *ck_serve_open(int port) {
    WSADATA wsa;
    if (WSAStartup(MAKEWORD(2, 2), &wsa)) return ck_fail("Can't listen on this PC: Windows' network part did not start"), NULL;
    SOCKET l = socket(AF_INET, SOCK_STREAM, 0);
    struct sockaddr_in at = {.sin_family = AF_INET, .sin_addr.s_addr = htonl(INADDR_LOOPBACK), .sin_port = htons((u_short)port)};
    int size = sizeof at;
    if (l == INVALID_SOCKET || bind(l, (struct sockaddr *)&at, sizeof at) || listen(l, 16) || getsockname(l, (struct sockaddr *)&at, &size)) {
        unsigned long code = (unsigned long)WSAGetLastError();
        if (port) ck_fail_code(code, "Can't listen on port %d of this PC", port);
        else ck_fail_code(code, "Can't listen on this PC");
        if (l != INVALID_SOCKET) closesocket(l);
        WSACleanup();
        return NULL;
    }
    ck_serve *s = ck_calloc(1, sizeof *s);
    s->listener = l, s->client = INVALID_SOCKET, s->port = ntohs(at.sin_port), s->max = 1 << 20;
    CK_FMT(s->address, "http://127.0.0.1:%d", s->port);
    return s;
}
void ck_serve_close(ck_serve *s) {
    if (!s) return;
    if (s->client != INVALID_SOCKET) refuse(s->client, 500);
    closesocket(s->listener);
    WSACleanup();
    ck_text_free(&s->in), ck_text_free(&s->path);
    free(s);
}
int ck_serve_port(const ck_serve *s) { return s->port; }
const char *ck_serve_address(const ck_serve *s) { return s->address; }
void ck_serve_max(ck_serve *s, size_t bytes) { s->max = bytes; }

static int hex(char c) { return c >= '0' && c <= '9' ? c - '0' : (c | 32) >= 'a' && (c | 32) <= 'f' ? (c | 32) - 'a' + 10 : -1; }
/* %41 back to A, up to `end`. plus: a + is a space, as in forms. False for a %00 or half a %. */
static bool decode(ck_text *out, const char *p, const char *end, bool plus) {
    for (; p < end; p++) {
        if (*p == '%') {
            int a = p + 2 < end ? hex(p[1]) : -1, b = a >= 0 ? hex(p[2]) : -1;
            if (b < 0 || !(a | b)) return false;
            ck_addc(out, (char)(a * 16 + b)), p += 2;
        } else ck_addc(out, plus && *p == '+' ? ' ' : *p);
    }
    return true;
}
const char *ck_serve_header(const ck_serve *s, const char *name) {
    size_t n = strlen(name);
    for (size_t i = 0; i < s->nlines; i++) {
        const char *l = s->lines[i];
        if (_strnicmp(l, name, n) || l[n] != ':') continue;
        for (l += n + 1; *l == ' ' || *l == '\t'; l++) {}
        return l;
    }
    return NULL;
}
static bool value_in(const char *list, const char *name, char *out, size_t cap) {
    size_t n = strlen(name);
    for (const char *p = list; *p; p += *p == '&') {
        const char *end = p + strcspn(p, "&");
        if (!strncmp(p, name, n) && p[n] == '=') {
            ck_text t = {0};
            bool ok = decode(&t, p + n + 1, end, true) && ck_copy(out, cap, ck_cstr(&t));
            ck_text_free(&t);
            return ok;
        }
        p = end;
    }
    return false;
}
bool ck_serve_param(const ck_serve *s, const char *name, char *out, size_t cap) { return value_in(s->query, name, out, cap); }
bool ck_serve_form(const ck_serve *s, const char *name, char *out, size_t cap) { return value_in(s->body, name, out, cap); }

/* Reads one request from c into s. 0 if it is whole and for us, else the status to refuse it with; -1: nothing to answer. */
static int read_request(ck_serve *s, SOCKET c, ck_request *r) {
    ck_text *in = &s->in;
    ck_text_clear(in), ck_reserve(in, 0);
    size_t head = 0, length = 0;
    char buf[16384];
    for (;;) {
        if (!head) {
            const char *end = strstr(in->p, "\r\n\r\n");
            if (end) {
                head = (size_t)(end - in->p) + 4;
                in->p[head - 2] = 0; /* the headers end here, so that looking for one never reads into the body */
                const char *l = ck_find_nocase(in->p, "\r\ncontent-length:");
                int64_t v = 0;
                if (ck_find_nocase(in->p, "\r\ntransfer-encoding:")) return 411;
                if (l) {
                    char number[32];
                    ck_copy(number, sizeof number, l + 17), number[strcspn(number, "\r")] = 0;
                    if (!ck_parse_int(number, 0, INT64_MAX, &v)) return 400;
                }
                if ((uint64_t)v > s->max) return 413;
                length = (size_t)v;
            } else if (in->len > HEAD_MAX || strlen(in->p) < in->len) return 400; /* too long, or a NUL where only text belongs */
        }
        if (head && in->len >= head + length) break;
        int k = recv(c, buf, sizeof buf, 0);
        if (k <= 0) return in->len ? 400 : -1; /* browsers open spare connections and send nothing on them */
        ck_addn(in, buf, (size_t)k);
    }
    in->p[head + length] = 0;
    s->body = in->p + head;
    /* "GET /path?query HTTP/1.1", then a header a line */
    char *line = in->p, *sp1 = strchr(line, ' '), *sp2 = sp1 ? strchr(sp1 + 1, ' ') : NULL, *eol = strstr(line, "\r\n");
    if (!sp2 || sp2 > eol || sp1[1] != '/' || strncmp(sp2 + 1, "HTTP/1.", 7)) return 400;
    *sp1 = *sp2 = 0;
    char *q = strchr(sp1 + 1, '?');
    if (q) *q = 0;
    s->query = q ? q + 1 : "";
    ck_text_clear(&s->path);
    if (!decode(&s->path, sp1 + 1, sp1 + 1 + strlen(sp1 + 1), false)) return 400;
    s->nlines = 0;
    for (char *l = eol + 2; *l && s->nlines < LINES_MAX;) {
        char *e = strstr(l, "\r\n");
        if (e) *e = 0;
        s->lines[s->nlines++] = l;
        if (!e) break;
        l = e + 2;
    }
    const char *host = ck_serve_header(s, "Host"); /* only by our own name: a page elsewhere must not reach us under its own */
    char local[40];
    CK_FMT(local, "localhost:%d", s->port);
    if (!host || (strcmp(host, s->address + 7) && _stricmp(host, local))) return 403;
    *r = (ck_request){.method = line, .path = ck_cstr(&s->path), .query = s->query, .body = s->body, .body_len = length};
    return 0;
}
bool ck_serve_next(ck_serve *s, ck_request *r, double seconds) {
    if (s->client != INVALID_SOCKET) refuse(s->client, 500), s->client = INVALID_SOCKET;
    double until = ck_seconds() + (seconds > 0 ? seconds : 0);
    for (;;) {
        double left = until - ck_seconds();
        if (left < 0) left = 0;
        fd_set f;
        FD_ZERO(&f);
        FD_SET(s->listener, &f);
        struct timeval wait = {.tv_sec = (long)left, .tv_usec = (long)((left - (long)left) * 1e6)};
        if (select(0, &f, NULL, NULL, &wait) != 1) return false;
        SOCKET c = accept(s->listener, NULL, NULL);
        if (c == INVALID_SOCKET) continue;
        DWORD ms = 1500;
        setsockopt(c, SOL_SOCKET, SO_RCVTIMEO, (const char *)&ms, sizeof ms);
        setsockopt(c, SOL_SOCKET, SO_SNDTIMEO, (const char *)&ms, sizeof ms);
        int status = read_request(s, c, r);
        if (!status) {
            s->client = c;
            return true;
        }
        if (status > 0) refuse(c, status);
        else closesocket(c);
    }
}
void ck_serve_answer(ck_serve *s, int status, const char *type, const void *body, size_t len) {
    if (s->client == INVALID_SOCKET) return;
    answer(s->client, status, type ? type : "text/plain", body ? body : "", len || !body ? len : strlen(body));
    s->client = INVALID_SOCKET;
}

bool ck_open_url(const char *url, bool own_window) {
    if (!ck_starts(url, "http://") && !ck_starts(url, "https://")) return ck_fail("Only http and https addresses are opened, not %s", url);
    if (strchr(url, '"')) return ck_fail("An address can't have a quote in it");
    wchar_t *w = ck_wide(url);
    bool ok = false;
    if (own_window) {
        char *args = ck_format("\"--app=%s\"", url);
        wchar_t *wa = ck_wide(args);
        ok = (INT_PTR)ShellExecuteW(NULL, L"open", L"msedge.exe", wa, NULL, SW_SHOWNORMAL) > 32;
        free(args), free(wa);
    }
    if (!ok) ok = (INT_PTR)ShellExecuteW(NULL, L"open", w, NULL, NULL, SW_SHOWNORMAL) > 32;
    free(w);
    return ok || ck_fail("Can't open %s in the browser", url);
}
