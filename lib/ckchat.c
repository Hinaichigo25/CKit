/* ckchat.c - see ckchat.h. */
#define __USE_MINGW_ANSI_STDIO 1
#include "ckchat.h"

#include <stdlib.h>
#include <string.h>
#include <windows.h>

#include "ckjson.h"
#include "ckthread.h"
#include "cktime.h"
#include "pyjson.h"

/* What Claude's API is told it is spoken in; a newer one may change what comes back, so it is fixed here. */
#define CLAUDE_VERSION "anthropic-version: 2026-10-21"
/* When Claude declines, the service may hand the question to another of its models. It is asked to, for the model that
   is used when none is named; whether a model named by the app allows it is the app's to know (how.extra). */
#define CLAUDE_MODEL "claude-opus-5-6"
#define CLAUDE_FALLBACK "anthropic-beta: server-side-fallback-2026-07-01"

typedef struct {
    char *role, *text;
} said;

struct ck_chat {
    char *url, *key, *model, *system, *extra;
    ck_list headers;
    int max_tokens;
    double temperature, timeout;
    bool set_temperature, claude, bearer;
    said *v;
    size_t n, cap;
    ck_stream *s;  /* the answer on its way, or NULL */
    ck_text answer, event;
    bool ok;
    char *error, *why;
    int64_t in, out;
};

static char *dup_or_null(const char *s) { return s ? ck_strdup(s) : NULL; }
ck_chat *ck_chat_open(const ck_chat_how *how) {
    static const ck_chat_how plain;
    if (!how) how = &plain;
    ck_chat *c = ck_calloc(1, sizeof *c);
    c->claude = how->claude, c->bearer = how->bearer;
    c->url = ck_strdup(how->url ? how->url : c->claude ? "https://api.anthropic.com" : "http://127.0.0.1:8080");
    for (size_t n = strlen(c->url); n && c->url[n - 1] == '/'; n--) c->url[n - 1] = 0;
    c->key = dup_or_null(how->key), c->model = dup_or_null(how->model), c->system = dup_or_null(how->system), c->extra = dup_or_null(how->extra);
    for (const char *const *h = how->headers; h && *h; h++) ck_list_add(&c->headers, *h);
    c->max_tokens = how->max_tokens, c->temperature = how->temperature, c->set_temperature = how->set_temperature;
    c->timeout = how->timeout > 0 ? how->timeout : 120;
    ck_reserve(&c->answer, 0);
    c->ok = true;
    return c;
}
static void forget(ck_chat *c) {
    for (size_t i = 0; i < c->n; i++) free(c->v[i].role), free(c->v[i].text);
    c->n = 0;
}
static void end_stream(ck_chat *c) {
    ck_stream_close(c->s);
    c->s = NULL;
}
void ck_chat_close(ck_chat *c) {
    if (!c) return;
    end_stream(c), forget(c);
    if (c->key) SecureZeroMemory(c->key, strlen(c->key));
    free(c->url), free(c->key), free(c->model), free(c->system), free(c->extra), free(c->v), free(c->error), free(c->why);
    ck_list_free(&c->headers), ck_text_free(&c->answer), ck_text_free(&c->event);
    free(c);
}
void ck_chat_add(ck_chat *c, const char *role, const char *text) {
    said m = {ck_strdup(role), ck_strdup(text)};
    CK_PUSH(c->v, c->n, c->cap, m);
}
size_t ck_chat_count(ck_chat *c) { return c->n; }
const char *ck_chat_message(ck_chat *c, size_t i, const char **role) {
    if (i >= c->n) return NULL;
    if (role) *role = c->v[i].role;
    return c->v[i].text;
}
void ck_chat_forget(ck_chat *c) {
    end_stream(c), forget(c);
    ck_text_clear(&c->answer);
    c->ok = true;
}

static pyj_val *message(const char *role, const char *text) {
    pyj_val *m = pyj_object();
    pyj_object_set(m, "role", pyj_str(role)), pyj_object_set(m, "content", pyj_str(text));
    return m;
}
/* The request, or NULL with the reason set if how.extra is no JSON object. */
static char *request_body(ck_chat *c) {
    pyj_val *o = pyj_object(), *list = pyj_array();
    if (c->model || c->claude) pyj_object_set(o, "model", pyj_str(c->model ? c->model : CLAUDE_MODEL));
    if (c->claude && c->system) pyj_object_set(o, "system", pyj_str(c->system));
    if (!c->claude && c->system) pyj_array_push(list, message("system", c->system));
    for (size_t i = 0; i < c->n; i++) pyj_array_push(list, message(c->v[i].role, c->v[i].text));
    pyj_object_set(o, "messages", list);
    if (c->max_tokens > 0 || c->claude) pyj_object_set(o, "max_tokens", pyj_int(c->max_tokens > 0 ? c->max_tokens : 64000));
    if (c->set_temperature && !c->claude) pyj_object_set(o, "temperature", pyj_float(c->temperature));
    pyj_object_set(o, "stream", pyj_bool(true));
    if (!c->claude) { /* so that the last piece tells the tokens */
        pyj_val *so = pyj_object();
        pyj_object_set(so, "include_usage", pyj_bool(true)), pyj_object_set(o, "stream_options", so);
    }
    if (c->claude && !c->model) pyj_object_set(o, "fallbacks", pyj_str("default"));
    bool ok = true;
    if (c->extra) {
        ck_json d = {0};
        const pyj_val *e = ck_json_read(&d, c->extra, strlen(c->extra));
        ok = e && e->kind == PYJ_OBJECT;
        for (size_t i = 0; ok && i < ck_json_len(e); i++) pyj_object_set(o, ck_json_key(e, i), ck_json_copy(ck_json_at(e, i)));
        ck_json_free(&d);
        if (!ok) ck_fail("The chat's extra settings are not a JSON object: %.80s", c->extra);
    }
    char *body = ok ? pyj_dumps(o, -1) : NULL;
    pyj_free(o);
    return body;
}
static void set_error(ck_chat *c, const char *text) {
    free(c->error);
    c->error = ck_strdup(text), c->ok = false;
}
static void set_why(ck_chat *c, const char *why) {
    free(c->why);
    c->why = dup_or_null(why);
}
bool ck_chat_ask(ck_chat *c, const char *text) {
    if (ck_chat_busy(c)) return ck_fail("The model is still answering");
    end_stream(c);
    ck_chat_add(c, "user", text);
    ck_text_clear(&c->answer), ck_text_free(&c->event);
    free(c->error), c->error = NULL, set_why(c, NULL);
    c->ok = true, c->in = c->out = 0;
    char *body = request_body(c);
    if (!body) { /* shows at the first take, like everything that goes wrong */
        set_error(c, ck_error());
        c->n--, free(c->v[c->n].role), free(c->v[c->n].text);
        return true;
    }
    ck_list h = {0};
    char *auth = NULL;
    ck_list_add(&h, "Accept: text/event-stream");
    if (c->claude) {
        ck_list_add(&h, CLAUDE_VERSION);
        if (!c->model) ck_list_add(&h, CLAUDE_FALLBACK);
        if (c->key && !c->bearer) ck_list_add(&h, auth = ck_format("x-api-key: %s", c->key));
    }
    for (size_t i = 0; i < c->headers.n; i++) ck_list_add(&h, c->headers.v[i]);
    CK_PUSH(h.v, h.n, h.cap, NULL);
    char *url = ck_format("%s%s", c->url, c->claude ? "/v1/messages" : ck_ends(c->url, "/v1") ? "/chat/completions" : "/v1/chat/completions");
    ck_http_how how = {.method = "POST", .body = body, .type = "application/json", .headers = (const char *const *)h.v, .timeout = c->timeout,
                       .token = c->key && (!c->claude || c->bearer) ? c->key : NULL, .stay = true, .max = (size_t)1 << 30};
    c->s = ck_http_start(url, &how);
    if (auth) SecureZeroMemory(auth, strlen(auth));
    free(auth), free(url), free(body);
    h.n--, ck_list_free(&h);
    return true;
}

/* {"error": {"message": "..."}} or {"error": "..."}: what the service says went wrong, or NULL. */
static const char *error_words(const pyj_val *v) {
    const pyj_val *e = ck_json_get(v, "error");
    const char *m = ck_json_str(e);
    return m ? m : ck_json_str(ck_json_get(e, "message"));
}
/* One event of the answer. Adds its words to out; false when it says the answer failed. */
static bool one_event(ck_chat *c, const char *data, ck_text *out) {
    if (!strcmp(data, "[DONE]")) return true;
    ck_json d = {0};
    const pyj_val *v = ck_json_read(&d, data, strlen(data));
    bool ok = true;
    const char *words = NULL, *why = NULL;
    if (!v) { /* not ours to understand: a service may send what it likes between the events that matter */
    } else if (error_words(v)) {
        const char *kind = ck_json_str(ck_json_get(ck_json_get(v, "error"), "type"));
        char *e = kind ? ck_format("The model's service reports: %s (%s)", error_words(v), kind) : ck_format("The model's service reports: %s", error_words(v));
        set_error(c, e), free(e);
        ok = false;
    } else if (c->claude) {
        const char *type = ck_json_str(ck_json_get(v, "type"));
        const pyj_val *delta = ck_json_get(v, "delta"), *usage = ck_json_get(v, "usage");
        if (type && !strcmp(type, "content_block_delta")) words = ck_json_str(ck_json_get(delta, "text")); /* thinking and tool input have other names */
        else if (type && !strcmp(type, "message_start")) usage = ck_json_get(ck_json_get(v, "message"), "usage");
        else if (type && !strcmp(type, "message_delta")) why = ck_json_str(ck_json_get(delta, "stop_reason"));
        c->in = ck_json_int(ck_json_get(usage, "input_tokens"), c->in), c->out = ck_json_int(ck_json_get(usage, "output_tokens"), c->out);
    } else {
        const pyj_val *choice = ck_json_at(ck_json_get(v, "choices"), 0), *usage = ck_json_get(v, "usage");
        words = ck_json_str(ck_json_get(ck_json_get(choice, "delta"), "content"));
        why = ck_json_str(ck_json_get(choice, "finish_reason"));
        c->in = ck_json_int(ck_json_get(usage, "prompt_tokens"), c->in), c->out = ck_json_int(ck_json_get(usage, "completion_tokens"), c->out);
    }
    if (words && *words) ck_add(&c->answer, words), ck_add(out, words);
    if (why) set_why(c, why);
    ck_json_free(&d);
    return ok;
}
/* The answer is over: it joins the conversation, and what went wrong is put into words. */
static void finish(ck_chat *c) {
    if (c->ok && !ck_stream_ok(c->s)) {
        /* "host/path answered: 401: {"error": {"message": "..."}}": the service's own words are the useful part */
        const char *e = ck_stream_error(c->s), *json = strchr(e, '{');
        ck_json d = {0};
        const char *words = json ? error_words(ck_json_read(&d, json, strlen(json))) : NULL;
        char *said = words ? ck_format("%.*s%s", (int)(json - e), e, words) : NULL;
        set_error(c, said ? said : e);
        free(said), ck_json_free(&d);
    } else if (c->ok && !c->answer.len && !c->why) set_error(c, "The model's service sent no answer");
    end_stream(c);
    if (c->answer.len) ck_chat_add(c, "assistant", ck_cstr(&c->answer)); /* an empty one would be refused when sent back */
    else if (!c->ok && c->n && !strcmp(c->v[c->n - 1].role, "user")) { /* nothing came of it: the question is taken back, to be asked again */
        c->n--;
        free(c->v[c->n].role), free(c->v[c->n].text);
    }
}
ck_got ck_chat_take(ck_chat *c, ck_text *out, double seconds) {
    if (!c->s) return CK_ENDED;
    size_t before = out->len;
    double until = ck_seconds() + (seconds > 0 ? seconds : 0);
    for (;;) {
        double left = seconds < 0 ? CK_FOREVER : out->len > before ? 0 : until - ck_seconds();
        ck_got g = ck_stream_event(c->s, &c->event, left > 0 || seconds < 0 ? left : 0);
        if (g == CK_GOT && !one_event(c, ck_cstr(&c->event), out)) g = CK_ENDED;
        if (g == CK_ENDED) {
            finish(c);
            return out->len > before ? CK_GOT : CK_ENDED;
        }
        if (g == CK_NOTHING_YET) return out->len > before ? CK_GOT : CK_NOTHING_YET;
        /* an event without words (a role, a ping): on to the next; with words: take what else is there already */
    }
}
const char *ck_chat_answer(ck_chat *c) { return ck_cstr(&c->answer); }
bool ck_chat_busy(ck_chat *c) { return c->s != NULL; }
void ck_chat_stop(ck_chat *c) {
    if (!c->s) return;
    ck_text rest = {0};
    while (ck_stream_event(c->s, &c->event, 0) == CK_GOT && one_event(c, ck_cstr(&c->event), &rest)) {} /* what had arrived already counts */
    ck_text_free(&rest);
    ck_stream_close(c->s), c->s = NULL;
    if (c->answer.len) ck_chat_add(c, "assistant", ck_cstr(&c->answer));
    else if (c->n) c->n--, free(c->v[c->n].role), free(c->v[c->n].text);
    free(c->error), c->error = NULL, c->ok = true;
    set_why(c, "stopped");
}
bool ck_chat_ok(ck_chat *c) { return c->ok && !c->s; }
const char *ck_chat_error(ck_chat *c) { return c->error ? c->error : ""; }
const char *ck_chat_why(ck_chat *c) { return c->why ? c->why : ""; }
void ck_chat_tokens(ck_chat *c, int64_t *in, int64_t *out) {
    if (in) *in = c->in;
    if (out) *out = c->out;
}
bool ck_chat_once(const ck_chat_how *how, const char *question, ck_text *out) {
    ck_chat *c = ck_chat_open(how);
    ck_chat_ask(c, question);
    while (ck_chat_take(c, out, CK_FOREVER) != CK_ENDED) {}
    bool ok = ck_chat_ok(c);
    if (!ok) ck_fail("%s", ck_chat_error(c));
    ck_chat_close(c);
    return ok;
}
