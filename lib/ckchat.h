/* ckchat.h - talking with a language model, its answer arriving word by word. Target ckit::chat.

       ck_chat *c = ck_chat_open(&(ck_chat_how){.url = "http://127.0.0.1:8080"});    a model on this PC
       ck_chat_ask(c, "What is the capital of France?");                             returns at once
       ...
       ck_got g = ck_chat_take(c, &shown, 0);        every frame: the words that came since are added to shown
       if (g == CK_ENDED && !ck_chat_ok(c)) show(ck_chat_error(c));
       ...
       ck_chat_ask(c, "And of Spain?");              it remembers what was said
       ck_chat_close(c);

   It speaks two ways. The usual one is what llama-server, Ollama, LM Studio and most services understand
   ("/v1/chat/completions"). With .claude it speaks to Claude: give "https://api.anthropic.com" as url, or leave url
   NULL for that. Nothing waits: the asking happens on a thread of ckhttp's, and ck_chat_take with 0 never blocks. */
#ifndef CKIT_CKCHAT_H
#define CKIT_CKCHAT_H

#include "ckhttp.h"

typedef struct ck_chat ck_chat;
typedef struct {
    const char *url;    /* where the model is, without the path: "http://127.0.0.1:8080", "https://api.openai.com" */
    const char *key;    /* the service's key; NULL for a model on this PC. Keep it with cksecret.h, not in a file */
    const char *model;  /* its name there; NULL: whatever the server has loaded. For Claude NULL means "claude-opus-5-6" */
    const char *system; /* what it is told about its task before anything else; NULL for nothing */
    int max_tokens;     /* the longest answer, in tokens; 0: the server's own limit, and 64000 for Claude, which needs one */
    double temperature; /* how freely it picks words, used only if set_temperature. Claude's models take none */
    bool set_temperature;
    bool claude;        /* speak Anthropic's Messages API */
    bool bearer;        /* Claude only: key is a sign-in token (sent as "Authorization: Bearer"), not an API key */
    const char *extra;  /* a JSON object whose members go into each request as they are: "{\"id_slot\": 0}"; NULL for none */
    const char *const *headers; /* more header lines, ending in NULL; NULL for none */
    double timeout;     /* seconds to wait for the next word before giving up; 0 for 120. A model may think for long */
} ck_chat_how;

ck_chat *ck_chat_open(const ck_chat_how *how); /* never NULL; everything in how is copied */
void ck_chat_close(ck_chat *c);                /* stops an answer that still runs. Nothing happens for NULL */

/* Says something and asks for the answer. False, and nothing is sent, while an answer still runs. */
bool ck_chat_ask(ck_chat *c, const char *text);
/* Puts something into the conversation without asking: role is "user" or "assistant". For a talk that was saved. */
void ck_chat_add(ck_chat *c, const char *role, const char *text);
/* The words that came since the last call, added to out. CK_ENDED once the answer is complete, or failed, and all of
   it was given; also when nothing was asked. The answer then is part of the conversation. */
ck_got ck_chat_take(ck_chat *c, ck_text *out, double seconds);
const char *ck_chat_answer(ck_chat *c); /* the whole answer so far; "" before the first. Good until the next ask */
bool ck_chat_busy(ck_chat *c);          /* an answer is still on its way */
/* Ends the answer that is on its way. What came of it stays in the conversation, so the talk can go on. */
void ck_chat_stop(ck_chat *c);
bool ck_chat_ok(ck_chat *c);            /* the last answer ended as it should */
const char *ck_chat_error(ck_chat *c);  /* "" if it did; else what went wrong, in the service's own words where it gave any */
/* Why the last answer ended, as the service says it: "stop" or "end_turn" when it was done, "length" or "max_tokens"
   when it ran out of room, "refusal" when Claude declined, "stopped" after ck_chat_stop; "" when it gave no reason. */
const char *ck_chat_why(ck_chat *c);
/* Tokens the last answer took in and gave out, where the service tells; 0 where it doesn't. */
void ck_chat_tokens(ck_chat *c, int64_t *in, int64_t *out);
size_t ck_chat_count(ck_chat *c);                                       /* messages in the conversation */
const char *ck_chat_message(ck_chat *c, size_t i, const char **role);   /* the i-th, oldest first; NULL past the end */
void ck_chat_forget(ck_chat *c);                                        /* an empty conversation again; the task stays */

/* One question, one answer, waiting for it: for a program without a window. The answer is added to out. */
bool ck_chat_once(const ck_chat_how *how, const char *question, ck_text *out);

#endif
