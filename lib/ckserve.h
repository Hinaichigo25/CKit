/* ckserve.h - a very small web server that only this PC can reach: for a page of the app shown in the browser, or for
   the answer a sign-in page sends back. Target ckit::serve (it adds ws2_32 to the link).

       ck_serve *s = ck_serve_open(0);                          any free port; ck_serve_port says which
       char *key = ck_secret_text(32);                          ckhash.h: put it in the address you open
       ck_request r;
       while (!done) {
           if (!ck_serve_next(s, &r, 0.2)) continue;            nothing came in 0.2 seconds
           char got[64];
           if (!ck_serve_param(s, "k", got, sizeof got) || strcmp(got, key)) ck_serve_answer(s, 404, "text/plain", "Not found", 0);
           else if (!strcmp(r.path, "/")) ck_serve_answer(s, 200, "text/html", page, 0);
           else ck_serve_answer(s, 404, "text/plain", "Not found", 0);
       }
       ck_serve_close(s);

   No thread is started and nothing calls back: the app asks for the next request when it has time, one at a time.

   It listens on 127.0.0.1 only, so no other computer can connect. Other programs and web pages on this PC can, so:
   - a request whose Host is not this server's own address is refused here already (a page elsewhere that points a
     name at 127.0.0.1 gets nowhere);
   - check a secret of your own in every request, as above: a random key in the address or in a header.
   Requests are http, not https; that is what browsers expect from 127.0.0.1. */
#ifndef CKIT_CKSERVE_H
#define CKIT_CKSERVE_H

#include "base.h"

typedef struct ck_serve ck_serve;

typedef struct {
    const char *method; /* "GET", "POST" ... */
    const char *path;   /* "/save": without what follows a ?, and with %20 and the like turned back into characters */
    const char *query;  /* what follows the ?, as it came; "" for nothing. ck_serve_param reads it */
    const char *body;   /* always ends in a NUL; "" for none */
    size_t body_len;
} ck_request;

/* port 0: any that is free. NULL with the reason in ck_error() if that port is taken. */
ck_serve *ck_serve_open(int port);
void ck_serve_close(ck_serve *s);
int ck_serve_port(const ck_serve *s);
const char *ck_serve_address(const ck_serve *s); /* "http://127.0.0.1:50123" */
void ck_serve_max(ck_serve *s, size_t bytes);    /* the longest body taken; 1 MB unless set. A longer one gets a 413 */

/* Waits up to that many seconds for a request. True: *r describes it, good until the next call with this ck_serve, and
   it must be answered with ck_serve_answer (one left unanswered gets a 500). Requests that are cut off, too long or
   not for this server are answered here and never seen. */
bool ck_serve_next(ck_serve *s, ck_request *r, double seconds);
/* A header of the request, such as "X-Key" (capitals don't matter); NULL if it has none. */
const char *ck_serve_header(const ck_serve *s, const char *name);
/* A value from the address: "state" in /?state=abc&code=x%20y. False if it is missing or does not fit in out. */
bool ck_serve_param(const ck_serve *s, const char *name, char *out, size_t cap);
/* The same from the body of a form that a page posted (application/x-www-form-urlencoded). */
bool ck_serve_form(const ck_serve *s, const char *name, char *out, size_t cap);

/* status: 200, 404 ... type: "text/html", "application/json", "text/plain" (text is sent as UTF-8). len 0: body is a
   text and its length is counted. The browser is told not to keep the answer and not to show it inside another page. */
void ck_serve_answer(ck_serve *s, int status, const char *type, const void *body, size_t len);

/* Opens an http or https address in the user's browser. own_window: as a window without tabs or an address bar, which
   Edge can do; the usual browser if that fails. */
bool ck_open_url(const char *url, bool own_window);

#endif
