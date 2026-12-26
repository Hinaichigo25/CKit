#define __USE_MINGW_ANSI_STDIO 1
#include "ctest.h"
#include "ckchat.h"
#include "ckjson.h"
#include "ckserve.h"
#include "ckthread.h"
#include "cktime.h"

#include <stdlib.h>
#include <string.h>

/* ---- a model's service, as far as the wire goes: it answers what a real one would send, and keeps what it was sent ---- */
static ck_serve *server;
static volatile bool closing;
static ck_lock seen_lock;
static char *seen_body, *seen_key, *seen_auth, *seen_version, *seen_beta, *seen_path, *seen_more;

static const char OPENAI[] = "data: {\"choices\":[{\"delta\":{\"role\":\"assistant\",\"content\":\"\"},\"finish_reason\":null}]}\n\n"
                             ": a comment, as some send to keep the line open\n\n"
                             "data: {\"choices\":[{\"delta\":{\"reasoning_content\":\"hmm\"},\"finish_reason\":null}]}\n\n"
                             "data: {\"choices\":[{\"delta\":{\"content\":\"Par\"},\"finish_reason\":null}]}\n\n"
                             "data: {\"choices\":[{\"delta\":{\"content\":\"is \\u2014 \\\"oui\\\"\"},\"finish_reason\":null}]}\n\n"
                             "data: {\"choices\":[{\"delta\":{},\"finish_reason\":\"stop\"}]}\n\n"
                             "data: {\"choices\":[],\"usage\":{\"prompt_tokens\":11,\"completion_tokens\":3}}\n\n"
                             "data: [DONE]\n\n";
static const char CLAUDE[] = "event: message_start\ndata: {\"type\":\"message_start\",\"message\":{\"id\":\"msg_1\",\"usage\":{\"input_tokens\":25,\"output_tokens\":1}}}\n\n"
                             "event: content_block_start\ndata: {\"type\":\"content_block_start\",\"index\":0,\"content_block\":{\"type\":\"thinking\",\"thinking\":\"\"}}\n\n"
                             "event: content_block_delta\ndata: {\"type\":\"content_block_delta\",\"index\":0,\"delta\":{\"type\":\"thinking_delta\",\"thinking\":\"let me see\"}}\n\n"
                             "event: ping\ndata: {\"type\": \"ping\"}\n\n"
                             "event: content_block_start\ndata: {\"type\":\"content_block_start\",\"index\":1,\"content_block\":{\"type\":\"text\",\"text\":\"\"}}\n\n"
                             "event: content_block_delta\ndata: {\"type\":\"content_block_delta\",\"index\":1,\"delta\":{\"type\":\"text_delta\",\"text\":\"Hel\"}}\n\n"
                             "event: content_block_delta\ndata: {\"type\":\"content_block_delta\",\"index\":1,\"delta\":{\"type\":\"text_delta\",\"text\":\"lo\"}}\n\n"
                             "event: content_block_stop\ndata: {\"type\":\"content_block_stop\",\"index\":1}\n\n"
                             "event: message_delta\ndata: {\"type\":\"message_delta\",\"delta\":{\"stop_reason\":\"end_turn\"},\"usage\":{\"output_tokens\":12}}\n\n"
                             "event: message_stop\ndata: {\"type\":\"message_stop\"}\n\n";
static const char REFUSED[] = "event: message_start\ndata: {\"type\":\"message_start\",\"message\":{\"usage\":{\"input_tokens\":9}}}\n\n"
                              "event: message_delta\ndata: {\"type\":\"message_delta\",\"delta\":{\"stop_reason\":\"refusal\"},\"usage\":{\"output_tokens\":0}}\n\n"
                              "event: message_stop\ndata: {\"type\":\"message_stop\"}\n\n";
static const char BROKE[] = "event: content_block_delta\ndata: {\"type\":\"content_block_delta\",\"index\":0,\"delta\":{\"type\":\"text_delta\",\"text\":\"So far\"}}\n\n"
                            "event: error\ndata: {\"type\":\"error\",\"error\":{\"type\":\"overloaded_error\",\"message\":\"Overloaded\"}}\n\n";

static void keep(char **to, const char *s) {
    free(*to);
    *to = s ? ck_strdup(s) : NULL;
}
static void serving(void *ctx) {
    (void)ctx;
    while (!closing) {
        ck_request r;
        if (!ck_serve_next(server, &r, 0.05)) continue;
        ck_lock_take(&seen_lock);
        keep(&seen_body, r.body), keep(&seen_path, r.path);
        keep(&seen_key, ck_serve_header(server, "x-api-key")), keep(&seen_auth, ck_serve_header(server, "Authorization"));
        keep(&seen_version, ck_serve_header(server, "anthropic-version")), keep(&seen_beta, ck_serve_header(server, "anthropic-beta"));
        keep(&seen_more, ck_serve_header(server, "X-More"));
        ck_lock_give(&seen_lock);
#define SEND(status, type, text) ck_serve_answer(server, status, type, text, strlen(text))
        if (ck_starts(r.path, "/openai/") || ck_starts(r.path, "/v1/")) SEND(200, "text/event-stream", OPENAI);
        else if (ck_starts(r.path, "/claude/")) SEND(200, "text/event-stream", CLAUDE);
        else if (ck_starts(r.path, "/refused/")) SEND(200, "text/event-stream", REFUSED);
        else if (ck_starts(r.path, "/broke/")) SEND(200, "text/event-stream", BROKE);
        else if (ck_starts(r.path, "/nokey/")) SEND(401, "application/json", "{\"type\":\"error\",\"error\":{\"type\":\"authentication_error\",\"message\":\"invalid x-api-key\"}}");
        else if (ck_starts(r.path, "/plainerr/")) SEND(500, "application/json", "{\"error\": \"model not loaded\"}");
        else if (ck_starts(r.path, "/empty/")) SEND(200, "text/event-stream", "data: [DONE]\n\n");
        else if (ck_starts(r.path, "/slow/")) ck_sleep(0.6), SEND(200, "text/event-stream", OPENAI);
        else SEND(404, "text/plain", "no such thing");
    }
}
static char *at(const char *path) { return ck_format("%s%s", ck_serve_address(server), path); } /* caller frees */
/* Everything of the answer, waiting for it. */
static void all(ck_chat *c, ck_text *out) {
    while (ck_chat_take(c, out, 5) != CK_ENDED) {}
}

CTEST_SUITE("chat") {
    CTEST("the usual way: what is sent, and the words that come back") {
        char *url = at("/openai");
        ck_chat *c = ck_chat_open(&(ck_chat_how){.url = url, .key = "secret-key", .model = "tiny", .system = "Be brief.", .max_tokens = 99, .temperature = 0.5, .set_temperature = true,
                                                .extra = "{\"id_slot\": 2, \"stop\": [\"\\n\\n\"]}", .headers = (const char *[]){"X-More: yes", NULL}});
        ck_text t = {0};
        CHECK(!ck_chat_busy(c) && ck_chat_take(c, &t, 0) == CK_ENDED && !strcmp(ck_chat_answer(c), "") && ck_chat_ok(c));
        CHECK(ck_chat_ask(c, "Capital of \"France\"?\n"));
        CHECK(ck_chat_busy(c) && !ck_chat_ok(c));
        CHECK(!ck_chat_ask(c, "too soon") && ck_chat_count(c) == 1);
        int pieces = 0;
        for (ck_got g; (g = ck_chat_take(c, &t, 5)) != CK_ENDED;) pieces += g == CK_GOT;
        CHECK_EQ_STR(ck_cstr(&t), "Paris \xe2\x80\x94 \"oui\"");
        CHECK_EQ_STR(ck_chat_answer(c), ck_cstr(&t));
        CHECK(pieces >= 1 && ck_chat_ok(c) && !ck_chat_busy(c) && !ck_chat_error(c)[0]);
        CHECK_EQ_STR(ck_chat_why(c), "stop");
        int64_t in = 0, out = 0;
        ck_chat_tokens(c, &in, &out);
        CHECK(in == 11 && out == 3);
        ck_chat_tokens(c, NULL, NULL);
        ck_lock_take(&seen_lock);
        CHECK_EQ_STR(seen_path, "/openai/v1/chat/completions");
        CHECK_EQ_STR(seen_auth, "Bearer secret-key");
        CHECK(!seen_key && !seen_version && seen_more && !strcmp(seen_more, "yes"));
        ck_json d = {0};
        const pyj_val *v = ck_json_read(&d, seen_body, strlen(seen_body)), *m = ck_json_get(v, "messages");
        CHECK(v && ck_json_len(m) == 2 && ck_json_bool(ck_json_get(v, "stream"), false) && ck_json_int(ck_json_get(v, "max_tokens"), 0) == 99);
        CHECK(ck_json_num(ck_json_get(v, "temperature"), 0) == 0.5 && ck_json_int(ck_json_get(v, "id_slot"), 0) == 2 && ck_json_len(ck_json_get(v, "stop")) == 1);
        CHECK_EQ_STR(ck_json_str(ck_json_get(v, "model")), "tiny");
        CHECK_EQ_STR(ck_json_str(ck_json_get(ck_json_at(m, 0), "role")), "system");
        CHECK_EQ_STR(ck_json_str(ck_json_get(ck_json_at(m, 0), "content")), "Be brief.");
        CHECK_EQ_STR(ck_json_str(ck_json_get(ck_json_at(m, 1), "content")), "Capital of \"France\"?\n");
        CHECK(ck_json_bool(ck_json_get(ck_json_get(v, "stream_options"), "include_usage"), false));
        ck_json_free(&d);
        ck_lock_give(&seen_lock);

        /* the talk goes on: the next request carries all of it */
        CHECK(ck_chat_count(c) == 2 && ck_chat_ask(c, "And Spain?"));
        ck_text_clear(&t);
        all(c, &t);
        const char *role = NULL;
        CHECK(ck_chat_count(c) == 4 && !strcmp(ck_chat_message(c, 1, &role), "Paris \xe2\x80\x94 \"oui\"") && !strcmp(role, "assistant"));
        CHECK(!strcmp(ck_chat_message(c, 2, &role), "And Spain?") && !strcmp(role, "user") && !ck_chat_message(c, 4, NULL));
        ck_lock_take(&seen_lock);
        v = ck_json_read(&d, seen_body, strlen(seen_body));
        CHECK(ck_json_len(ck_json_get(v, "messages")) == 4);
        CHECK_EQ_STR(ck_json_str(ck_json_get(ck_json_at(ck_json_get(v, "messages"), 2), "role")), "assistant");
        ck_json_free(&d);
        ck_lock_give(&seen_lock);
        ck_chat_forget(c);
        CHECK(ck_chat_count(c) == 0 && !strcmp(ck_chat_answer(c), ""));
        ck_chat_close(c);
        ck_chat_close(NULL);
        ck_text_free(&t);
        free(url);
    }
    CTEST("a model on this PC needs neither key nor name, and an address may end in /v1 or a slash") {
        char *url = at("/v1/");
        ck_chat *c = ck_chat_open(&(ck_chat_how){.url = url});
        ck_text t = {0};
        ck_chat_add(c, "user", "Earlier question");
        ck_chat_add(c, "assistant", "Earlier answer");
        CHECK(ck_chat_ask(c, "hi"));
        all(c, &t);
        CHECK(ck_chat_ok(c) && t.len > 0);
        ck_lock_take(&seen_lock);
        CHECK_EQ_STR(seen_path, "/v1/chat/completions");
        CHECK(!seen_auth && !strstr(seen_body, "\"model\"") && !strstr(seen_body, "max_tokens") && !strstr(seen_body, "temperature") && strstr(seen_body, "Earlier answer"));
        ck_lock_give(&seen_lock);
        ck_chat_close(c);
        ck_text_free(&t);
        free(url);
    }
    CTEST("Claude: its own headers and request, and only the words of the answer") {
        char *url = at("/claude");
        ck_chat *c = ck_chat_open(&(ck_chat_how){.url = url, .claude = true, .key = "sk-test", .system = "Be brief.", .temperature = 0.2, .set_temperature = true});
        ck_text t = {0};
        CHECK(ck_chat_ask(c, "Say hello"));
        all(c, &t);
        CHECK_EQ_STR(ck_cstr(&t), "Hello");
        CHECK_EQ_STR(ck_chat_why(c), "end_turn");
        int64_t in, out;
        ck_chat_tokens(c, &in, &out);
        CHECK(ck_chat_ok(c) && in == 25 && out == 12);
        ck_lock_take(&seen_lock);
        CHECK_EQ_STR(seen_path, "/claude/v1/messages");
        CHECK_EQ_STR(seen_key, "sk-test");
        CHECK_EQ_STR(seen_version, "2026-10-21");
        CHECK_EQ_STR(seen_beta, "server-side-fallback-2026-07-01");
        CHECK(!seen_auth);
        ck_json d = {0};
        const pyj_val *v = ck_json_read(&d, seen_body, strlen(seen_body));
        CHECK_EQ_STR(ck_json_str(ck_json_get(v, "model")), "claude-opus-5-6");
        CHECK_EQ_STR(ck_json_str(ck_json_get(v, "system")), "Be brief.");
        CHECK_EQ_STR(ck_json_str(ck_json_get(v, "fallbacks")), "default");
        CHECK(ck_json_int(ck_json_get(v, "max_tokens"), 0) == 64000 && ck_json_len(ck_json_get(v, "messages")) == 1 && ck_json_bool(ck_json_get(v, "stream"), false));
        CHECK(!ck_json_get(v, "temperature") && !ck_json_get(v, "stream_options") && !ck_json_get(v, "thinking"));
        ck_json_free(&d);
        ck_lock_give(&seen_lock);
        ck_chat_close(c);

        /* a model named by the app, and a sign-in token in place of a key */
        c = ck_chat_open(&(ck_chat_how){.url = url, .claude = true, .key = "token-1", .bearer = true, .model = "claude-haiku-5-5", .max_tokens = 500});
        ck_text_clear(&t);
        CHECK(ck_chat_ask(c, "Say hello"));
        all(c, &t);
        CHECK(ck_chat_ok(c));
        ck_lock_take(&seen_lock);
        CHECK_EQ_STR(seen_auth, "Bearer token-1");
        CHECK(!seen_key && !seen_beta && strstr(seen_body, "claude-haiku-5-5") && !strstr(seen_body, "fallbacks") && strstr(seen_body, "500"));
        ck_lock_give(&seen_lock);
        ck_chat_close(c);
        ck_text_free(&t);
        free(url);
    }
    CTEST("what goes wrong is said in the service's words, and the talk can go on") {
        ck_text t = {0};
        char *url = at("/nokey");
        ck_chat *c = ck_chat_open(&(ck_chat_how){.url = url, .claude = true, .key = "wrong"});
        CHECK(ck_chat_ask(c, "hi"));
        all(c, &t);
        CHECK(!ck_chat_ok(c) && t.len == 0 && ck_chat_count(c) == 0); /* the question is taken back */
        CHECK_EQ_STR(ck_chat_error(c), "127.0.0.1/nokey/v1/messages answered: 401: invalid x-api-key");
        ck_chat_close(c), free(url);

        url = at("/plainerr");
        c = ck_chat_open(&(ck_chat_how){.url = url});
        CHECK(ck_chat_ask(c, "hi"));
        all(c, &t);
        CHECK_EQ_STR(ck_chat_error(c), "127.0.0.1/plainerr/v1/chat/completions answered: 500: model not loaded");
        ck_chat_close(c), free(url);

        url = at("/broke"); /* an error in the middle of the answer */
        c = ck_chat_open(&(ck_chat_how){.url = url, .claude = true});
        CHECK(ck_chat_ask(c, "hi"));
        all(c, &t);
        CHECK_EQ_STR(ck_cstr(&t), "So far");
        CHECK_EQ_STR(ck_chat_error(c), "The model's service reports: Overloaded (overloaded_error)");
        CHECK(!ck_chat_ok(c) && ck_chat_count(c) == 2); /* what came is kept */
        ck_chat_close(c), free(url);

        url = at("/refused");
        c = ck_chat_open(&(ck_chat_how){.url = url, .claude = true});
        ck_text_clear(&t);
        CHECK(ck_chat_ask(c, "hi"));
        all(c, &t);
        CHECK(ck_chat_ok(c) && t.len == 0 && ck_chat_count(c) == 1); /* no answer, and none is made up */
        CHECK_EQ_STR(ck_chat_why(c), "refusal");
        ck_chat_close(c), free(url);

        url = at("/empty");
        c = ck_chat_open(&(ck_chat_how){.url = url});
        CHECK(ck_chat_ask(c, "hi"));
        all(c, &t);
        CHECK_EQ_STR(ck_chat_error(c), "The model's service sent no answer");
        ck_chat_close(c), free(url);

        c = ck_chat_open(&(ck_chat_how){.url = "http://127.0.0.1:1"}); /* nothing listens there */
        CHECK(ck_chat_ask(c, "hi"));
        all(c, &t);
        CHECK(!ck_chat_ok(c) && ck_starts(ck_chat_error(c), "Can't reach 127.0.0.1") && ck_chat_count(c) == 0);
        ck_chat_close(c);

        url = at("/openai");
        c = ck_chat_open(&(ck_chat_how){.url = url, .extra = "[1, 2]"});
        CHECK(ck_chat_ask(c, "hi"));
        CHECK(ck_chat_take(c, &t, 0) == CK_ENDED && !ck_chat_ok(c) && ck_starts(ck_chat_error(c), "The chat's extra settings are not a JSON object") && ck_chat_count(c) == 0);
        ck_chat_close(c), free(url);
        ck_text_free(&t);
    }
    CTEST("asking never waits, an answer can be stopped, and one call does it all for a program without a window") {
        char *url = at("/slow");
        ck_chat *c = ck_chat_open(&(ck_chat_how){.url = url});
        ck_text t = {0};
        double t0 = ck_seconds();
        CHECK(ck_chat_ask(c, "hi") && ck_chat_take(c, &t, 0) == CK_NOTHING_YET && ck_chat_take(c, &t, 0.05) == CK_NOTHING_YET);
        CHECK(ck_seconds() - t0 < 0.3);
        ck_chat_stop(c);
        CHECK(ck_seconds() - t0 < 0.4 && !ck_chat_busy(c) && ck_chat_ok(c) && ck_chat_count(c) == 0);
        CHECK_EQ_STR(ck_chat_why(c), "stopped");
        ck_chat_stop(c);
        ck_sleep(0.7); /* until the service is free again */
        CHECK(ck_chat_ask(c, "hi again"));
        all(c, &t);
        CHECK(ck_chat_ok(c) && ck_chat_count(c) == 2);
        ck_chat_close(c), free(url);

        url = at("/openai");
        ck_text_clear(&t);
        CHECK(ck_chat_once(&(ck_chat_how){.url = url}, "hi", &t));
        CHECK_EQ_STR(ck_cstr(&t), "Paris \xe2\x80\x94 \"oui\"");
        free(url);
        url = at("/nowhere");
        CHECK(!ck_chat_once(&(ck_chat_how){.url = url}, "hi", &t) && strstr(ck_error(), "404"));
        free(url);
        ck_text_free(&t);
    }
}

int main(int argc, char **argv) {
    server = ck_serve_open(0);
    if (!server) return printf("no server: %s\n", ck_error()), 1;
    ck_thread *t = ck_thread_start(serving, NULL, 0);
    int failed = ctest_run_all(argc, argv);
    closing = true;
    ck_thread_join(t);
    ck_serve_close(server);
    free(seen_body), free(seen_key), free(seen_auth), free(seen_version), free(seen_beta), free(seen_path), free(seen_more);
    return failed;
}
