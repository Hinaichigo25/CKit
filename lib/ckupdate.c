/* ckupdate.c - see ckupdate.h.

   What the server is asked: https://api.github.com/repos/<repo>/releases/latest (with beta: .../releases, a list).
   An address of your own answers with the same JSON, of which this is read:
       { "tag_name": "v1.5.0", "prerelease": false, "body": "what is new",
         "assets": [ { "name": "program-win64.zip", "browser_download_url": "https://...", "size": 123,
                       "digest": "sha256:<64 hex digits>" } ] }

   In the work folder:
       check.json   what the last look at the server found, and when; and the version the user skipped
       <name>.zip   the download (<name>.zip.part while it runs)
       new\         the zip unpacked, ready to be moved in; ready.json names its version
       old\         the files the last update replaced, until ck_update_ok
       state.json   after an install: from which version to which, and how often the new one was started */
#define __USE_MINGW_ANSI_STDIO 1
#include "ckupdate.h"

#include <stdlib.h>
#include <string.h>
#include <windows.h>

#include "ckhttp.h"
#include "ckjson.h"
#include "ckpack.h"
#include "ckpath.h"
#include "ckthread.h"
#include "cktime.h"

/* ---- versions ---- */
/* The next part of a version: a number, or a word. False at the end. */
static bool part(const char **p, int64_t *number, const char **word, size_t *len) {
    while (**p == '.' || **p == '-' || **p == '+' || **p == '_') ++*p;
    if (!**p) return false;
    *word = *p, *number = -1;
    if (**p >= '0' && **p <= '9') {
        *number = 0;
        while (**p >= '0' && **p <= '9') *number = *number < INT64_MAX / 10 - 1 ? *number * 10 + (**p - '0') : *number, ++*p;
    } else
        while (**p && !strchr(".-+_", **p) && !(**p >= '0' && **p <= '9')) ++*p;
    *len = (size_t)(*p - *word);
    return true;
}
int ck_version_compare(const char *a, const char *b) {
    if (*a == 'v' || *a == 'V') a++;
    if (*b == 'v' || *b == 'V') b++;
    for (;;) {
        int64_t na, nb;
        const char *wa, *wb;
        size_t la, lb;
        bool ha = part(&a, &na, &wa, &la), hb = part(&b, &nb, &wb, &lb);
        if (!ha && !hb) return 0;
        /* what is missing counts as 0 ("1.5" is "1.5.0"); a word ("beta") makes a version older than having nothing there */
        if (!ha) return nb < 0 ? 1 : nb > 0 ? -1 : ck_version_compare(a, b);
        if (!hb) return na < 0 ? -1 : na > 0 ? 1 : ck_version_compare(a, b);
        if (na >= 0 && nb >= 0) {
            if (na != nb) return na < nb ? -1 : 1;
        } else if (na >= 0 || nb >= 0) return na >= 0 ? 1 : -1; /* a number is newer than a word in the same place */
        else {
            int c = _strnicmp(wa, wb, la < lb ? la : lb);
            if (c || la != lb) return c ? (c < 0 ? -1 : 1) : la < lb ? -1 : 1;
        }
    }
}

/* ---- where things are ---- */
typedef struct {
    char *version, *folder, *work, *run, *api, *asset;
    double every;
    bool beta, asked;
} plan;
static void plan_free(plan *p) { free(p->version), free(p->folder), free(p->work), free(p->run), free(p->api), free(p->asset); }
static bool plan_make(plan *p, const ck_update_how *how) {
    *p = (plan){0};
    if (!how->version || (!how->repo && !how->url)) return ck_fail("An update needs the running version, and a GitHub repo or an address");
    char *exe = ck_exe_folder();
    p->version = ck_strdup(how->version);
    p->folder = how->folder ? ck_full_path(how->folder) : exe ? ck_strdup(exe) : NULL;
    p->work = how->work ? ck_full_path(how->work) : p->folder ? ck_join(p->folder, "update") : NULL;
    p->run = how->run ? ck_strdup(how->run) : NULL;
    p->api = how->url ? ck_strdup(how->url) : ck_format("https://api.github.com/repos/%s/releases%s", how->repo, how->beta ? "?per_page=20" : "/latest");
    p->asset = how->asset ? ck_strdup(how->asset) : NULL;
    p->every = how->every > 0 ? how->every : 86400, p->beta = how->beta, p->asked = how->asked;
    free(exe);
    if (p->folder && p->work) return true;
    plan_free(p);
    return ck_fail("Can't tell where the program is");
}
static char *in_work(const plan *p, const char *name) { return ck_join(p->work, name); }

/* ---- small notes kept as JSON: a few named texts and numbers ---- */
static void note_text(ck_text *t, const char *name, const char *value) {
    ck_addf(t, "%s\"%s\": \"", t->len > 1 ? ",\n  " : "\n  ", name);
    for (const unsigned char *s = (const unsigned char *)(value ? value : ""); *s; s++) {
        if (*s == '"' || *s == '\\') ck_addc(t, '\\'), ck_addc(t, (char)*s);
        else if (*s < 0x20) ck_addf(t, "\\u%04x", *s);
        else ck_addc(t, (char)*s);
    }
    ck_addc(t, '"');
}
static void note_number(ck_text *t, const char *name, int64_t value) { ck_addf(t, "%s\"%s\": %lld", t->len > 1 ? ",\n  " : "\n  ", name, (long long)value); }
static bool note_save(ck_text *t, const char *path) {
    ck_add(t, "\n}\n");
    char *folder = ck_folder(path);
    bool ok = ck_make_dirs(folder) && ck_replace_file(path, t->p, t->len);
    free(folder);
    ck_text_free(t);
    return ok;
}
static char *text_of(const pyj_val *v, const char *name) {
    const char *s = ck_json_str(ck_json_get(v, name));
    return ck_strdup(s ? s : "");
}

/* ---- moving a version in and out ---- */
/* Every file under folder, as paths from folder on ("lib\\a.dll"), added to out. */
static bool tree(const char *folder, const char *under, ck_list *out) {
    char *here = *under ? ck_join(folder, under) : ck_strdup(folder);
    ck_files f = {0};
    bool ok = ck_list_folder(&f, here);
    for (size_t i = 0; ok && i < f.n; i++) {
        char *rel = *under ? ck_join(under, f.v[i].name) : ck_strdup(f.v[i].name);
        if (f.v[i].is_dir && !f.v[i].is_link) ok = tree(folder, rel, out), free(rel);
        else ck_list_give(out, rel);
    }
    ck_files_free(&f), free(here);
    return ok;
}
static bool move_into(const char *from_folder, const char *rel, const char *to_folder) {
    char *from = ck_join(from_folder, rel), *to = ck_join(to_folder, rel), *parent = ck_folder(to);
    bool ok = ck_make_dirs(parent) && ck_move(from, to, true);
    free(from), free(to), free(parent);
    return ok;
}
/* Every file in `from` takes its place in `folder`; what was there goes to `aside`. A running program can be moved,
   only not overwritten, which is why this works while it runs. If one file fails, all are put back. */
static bool swap_in(const char *from, const char *folder, const char *aside) {
    ck_list files = {0};
    bool ok = tree(from, "", &files);
    size_t done = 0;
    char *why = NULL;
    if (ok && !files.n) ok = ck_fail("There is nothing in %s to install", from);
    ck_remove_tree(aside);
    for (; ok && done < files.n; done++) {
        char *there = ck_join(folder, files.v[done]);
        bool was = ck_file_size(there) >= 0;
        ok = (!was || move_into(folder, files.v[done], aside)) && move_into(from, files.v[done], folder);
        if (!ok) {
            why = ck_strdup(ck_error());
            if (was && ck_file_size(there) < 0) move_into(aside, files.v[done], folder); /* this one was half done */
        }
        free(there);
    }
    if (!ok && why) { /* back to how it was */
        while (done-- > 0) {
            char *old = ck_join(aside, files.v[done]);
            bool was = ck_file_size(old) >= 0;
            move_into(folder, files.v[done], from);
            if (was) move_into(aside, files.v[done], folder);
            free(old);
        }
        ck_fail("%s", why);
    }
    free(why);
    ck_list_free(&files);
    return ok;
}
static void start_program(const plan *p) {
    if (p->run && !*p->run) return;
    wchar_t self[32768];
    wchar_t *given = p->run ? ck_wide_path(p->run) : NULL;
    if (!given && !GetModuleFileNameW(NULL, self, 32768)) return;
    const wchar_t *exe = given ? given : self;
    size_t len = wcslen(exe) + 3;
    wchar_t *line = ck_alloc(len * sizeof *line);
    swprintf(line, len, L"\"%ls\"", exe);
    STARTUPINFOW si = {.cb = sizeof si};
    PROCESS_INFORMATION pi;
    wchar_t *folder = ck_wide_path(p->folder);
    if (CreateProcessW(exe, line, NULL, NULL, FALSE, 0, NULL, folder, &si, &pi)) CloseHandle(pi.hThread), CloseHandle(pi.hProcess);
    free(line), free(given), free(folder);
}
/* Puts the unpacked version in place and notes what happened. */
static bool install(const plan *p) {
    char *fresh = in_work(p, "new"), *old = in_work(p, "old"), *ready = in_work(p, "ready.json"), *state = in_work(p, "state.json");
    ck_json d = {0};
    const pyj_val *v = ck_json_read_file(&d, ready);
    const char *to = v ? ck_json_str(ck_json_get(v, "version")) : NULL;
    bool ok = to != NULL || ck_fail("There is no update ready to install");
    if (ok) ok = swap_in(fresh, p->folder, old);
    if (ok) {
        ck_text t = {0};
        ck_add(&t, "{");
        note_text(&t, "from", p->version), note_text(&t, "to", to), note_number(&t, "starts", 0);
        note_save(&t, state);
        ck_remove(ready), ck_remove_tree(fresh);
    }
    ck_json_free(&d);
    free(fresh), free(old), free(ready), free(state);
    return ok;
}
/* The version before comes back; the one that failed is not offered again. */
static bool go_back(const plan *p, const char *failed, const char *before) {
    char *old = in_work(p, "old"), *bad = in_work(p, "bad"), *state = in_work(p, "state.json"), *check = in_work(p, "check.json");
    bool ok = swap_in(old, p->folder, bad);
    if (ok) {
        ck_text t = {0}, c = {0};
        ck_add(&t, "{"), ck_add(&c, "{");
        note_text(&t, "from", failed), note_text(&t, "to", before), note_number(&t, "went_back", 1);
        note_save(&t, state);
        note_text(&c, "skip", failed), note_number(&c, "at", 0);
        note_save(&c, check);
        ck_remove_tree(old);
    }
    free(old), free(bad), free(state), free(check);
    return ok;
}
ck_start ck_update_startup(const ck_update_how *how) {
    plan p;
    if (!plan_make(&p, how)) return CK_START_PLAIN;
    char *state = in_work(&p, "state.json"), *ready = in_work(&p, "ready.json"), *bad = in_work(&p, "bad");
    ck_start result = CK_START_PLAIN;
    ck_json d = {0};
    const pyj_val *v = ck_file_size(state) >= 0 ? ck_json_read_file(&d, state) : NULL;
    if (v) {
        char *from = text_of(v, "from"), *to = text_of(v, "to");
        int64_t starts = ck_json_int(ck_json_get(v, "starts"), 0);
        if (ck_json_int(ck_json_get(v, "went_back"), 0)) { /* said once */
            result = CK_START_WENT_BACK;
            ck_remove(state), ck_remove_tree(bad);
        } else if (ck_version_compare(p.version, to)) ck_remove(state); /* some other version runs here: the note is not about it */
        else if (starts >= 2) { /* twice it was started and never said it works: this is the third time */
            if (go_back(&p, to, from)) start_program(&p), result = CK_START_LEAVE;
        } else {
            ck_text t = {0};
            ck_add(&t, "{");
            note_text(&t, "from", from), note_text(&t, "to", to), note_number(&t, "starts", starts + 1);
            note_save(&t, state);
            if (!starts) result = CK_START_UPDATED;
        }
        free(from), free(to);
    } else if (ck_file_size(ready) >= 0 && install(&p)) start_program(&p), result = CK_START_LEAVE; /* fetched last time, not yet installed */
    ck_json_free(&d);
    free(state), free(ready), free(bad);
    plan_free(&p);
    return result;
}
void ck_update_ok(const ck_update_how *how) {
    plan p;
    if (!plan_make(&p, how)) return;
    char *state = in_work(&p, "state.json"), *old = in_work(&p, "old");
    if (ck_file_size(state) >= 0) ck_remove(state), ck_remove_tree(old);
    free(state), free(old);
    plan_free(&p);
}

/* ---- looking, fetching, unpacking: one thread, which waits to be told to go on ---- */
struct ck_update {
    plan p;
    ck_lock lock;
    ck_thread *thread;
    ck_update_step step;
    char *version, *notes, *error, *link, *name, *sha;
    char *shown[3]; /* what the last ck_update_look handed out */
    int64_t got, all, size;
    volatile LONG stop, fetch;
    ck_download *download;
};
static void put(ck_update *u, ck_update_step step, const char *error) {
    ck_lock_take(&u->lock);
    u->step = step;
    free(u->error), u->error = ck_strdup(error ? error : "");
    ck_lock_give(&u->lock);
}
/* The release to offer out of what the server said: the newest that has a zip for us. */
static bool pick(ck_update *u, const pyj_val *v) {
    const pyj_val *best = NULL, *best_asset = NULL;
    bool list = !ck_json_get(v, "tag_name") && ck_json_len(v) && !ck_json_key(v, 0);
    for (size_t i = 0, n = list ? ck_json_len(v) : 1; i < n; i++) {
        const pyj_val *r = list ? ck_json_at(v, i) : v, *assets = ck_json_get(r, "assets"), *zip = NULL;
        const char *tag = ck_json_str(ck_json_get(r, "tag_name"));
        if (!tag || ck_json_bool(ck_json_get(r, "draft"), false) || (!u->p.beta && ck_json_bool(ck_json_get(r, "prerelease"), false))) continue;
        for (size_t k = 0; !zip && k < ck_json_len(assets); k++) {
            const char *name = ck_json_str(ck_json_get(ck_json_at(assets, k), "name"));
            if (name && ck_has_ext(name, ".zip") && (!u->p.asset || ck_find_nocase(name, u->p.asset))) zip = ck_json_at(assets, k);
        }
        if (zip && (!best || ck_version_compare(tag, ck_json_str(ck_json_get(best, "tag_name"))) > 0)) best = r, best_asset = zip;
    }
    if (!best) return false;
    const char *tag = ck_json_str(ck_json_get(best, "tag_name")), *digest = ck_json_str(ck_json_get(best_asset, "digest"));
    ck_lock_take(&u->lock);
    free(u->version), free(u->notes), free(u->link), free(u->name), free(u->sha);
    u->version = ck_strdup(tag + (*tag == 'v' || *tag == 'V')), u->notes = text_of(best, "body");
    u->link = text_of(best_asset, "browser_download_url"), u->name = text_of(best_asset, "name");
    u->sha = ck_strdup(digest && ck_starts(digest, "sha256:") && strlen(digest) == 7 + 64 ? digest + 7 : "");
    u->size = ck_json_int(ck_json_get(best_asset, "size"), -1);
    ck_lock_give(&u->lock);
    return true;
}
static void save_check(ck_update *u, const char *answer, const char *skip) {
    char *path = in_work(&u->p, "check.json");
    ck_text t = {0};
    ck_add(&t, "{");
    note_number(&t, "at", ck_now()), note_text(&t, "for", u->p.version), note_text(&t, "skip", skip), note_text(&t, "answer", answer);
    note_save(&t, path);
    free(path);
}
static bool safe_name(const char *name) { return *name && !strpbrk(name, "/\\:*?\"<>|") && strcmp(name, ".") && strcmp(name, ".."); }
static void update_thread(void *ctx) {
    ck_update *u = ctx;
    /* what the last look found, if it is young enough: a server is not asked at every start */
    char *check = in_work(&u->p, "check.json"), *skip = NULL, *answer = NULL;
    ck_json d = {0}, r = {0};
    const pyj_val *last = ck_file_size(check) >= 0 ? ck_json_read_file(&d, check) : NULL;
    if (last) {
        skip = text_of(last, "skip");
        const char *of = ck_json_str(ck_json_get(last, "for"));
        bool young = ck_now() - ck_json_int(ck_json_get(last, "at"), 0) < (int64_t)u->p.every && of && !strcmp(of, u->p.version);
        if (young && !u->p.asked) answer = text_of(last, "answer");
    }
    free(check);
    if (!answer || !*answer) {
        ck_answer a = {0};
        static const char *const headers[] = {"Accept: application/vnd.github+json", NULL};
        free(answer), answer = NULL;
        if (!ck_http(&a, u->p.api, &(ck_http_how){.headers = headers, .max = 4u << 20})) {
            /* no release yet is no failure, and neither is having no internet a reason to bother anyone twice a day */
            if (a.status == 404) save_check(u, "{}", skip ? skip : ""), put(u, CK_UPDATE_CURRENT, NULL);
            else put(u, CK_UPDATE_FAILED, ck_error());
            ck_answer_free(&a);
            goto done;
        }
        answer = ck_strdup(ck_cstr(&a.body));
        ck_answer_free(&a);
        save_check(u, answer, skip ? skip : "");
    }
    const pyj_val *v = ck_json_read(&r, answer, strlen(answer));
    if (!v) {
        put(u, CK_UPDATE_FAILED, "The server's answer about updates can't be read");
        goto done;
    }
    if (!pick(u, v) || ck_version_compare(u->version, u->p.version) <= 0 || (skip && !u->p.asked && !strcmp(skip, u->version)) || !safe_name(u->name)) {
        put(u, CK_UPDATE_CURRENT, NULL);
        goto done;
    }
    put(u, CK_UPDATE_FOUND, NULL);
    while (!u->stop && !u->fetch) ck_sleep(0.02);
    if (u->stop) goto done;

    /* fetch */
    char *zip = in_work(&u->p, u->name), *fresh = in_work(&u->p, "new"), *ready = in_work(&u->p, "ready.json");
    bool ok = ck_make_dirs(u->p.work);
    ck_remove(ready), ck_remove_tree(fresh);
    if (ok) {
        ck_lock_take(&u->lock);
        u->step = CK_UPDATE_FETCHING, u->got = 0, u->all = u->size;
        u->download = ck_download_start(u->link, zip, &(ck_download_how){.sha256 = *u->sha ? u->sha : NULL});
        ck_lock_give(&u->lock);
        while (!u->stop && !ck_download_wait(u->download, 0.05)) {}
        ck_download_state s = ck_download_look(u->download);
        ok = s.done && s.ok;
        if (!ok && !u->stop) ck_fail("%s", ck_download_error(u->download));
        ck_lock_take(&u->lock);
        ck_download *dl = u->download;
        u->download = NULL;
        ck_lock_give(&u->lock);
        ck_download_close(dl);
    }
    if (ok && !u->stop) { /* unpack; a zip with one folder around everything gives what is in that folder */
        ck_zip *z = ck_zip_open(zip);
        ok = z && ck_zip_unpack(z, fresh, 0);
        ck_zip_close(z);
        ck_files top = {0};
        if (ok && ck_list_folder(&top, fresh) && top.n == 1 && top.v[0].is_dir) {
            char *inner = ck_strdup(top.v[0].path), *tmp = in_work(&u->p, "new.tmp");
            ck_remove_tree(tmp);
            ok = ck_move(inner, tmp, true) && ck_remove_tree(fresh) && ck_move(tmp, fresh, true);
            free(inner), free(tmp);
        }
        ck_files_free(&top);
        if (ok) {
            ck_text t = {0};
            ck_add(&t, "{");
            note_text(&t, "version", u->version);
            ok = note_save(&t, ready);
        }
        if (ok) ck_remove(zip);
    }
    if (u->stop) {
    } else if (ok) put(u, CK_UPDATE_READY, NULL);
    else {
        char *why = ck_strdup(ck_error());
        ck_remove_tree(fresh), ck_remove(zip); /* a zip that failed its check is of no use the next time either */
        put(u, CK_UPDATE_FAILED, why);
        free(why);
    }
    free(zip), free(fresh), free(ready);
done:
    ck_json_free(&d), ck_json_free(&r);
    free(skip), free(answer);
}
ck_update *ck_update_start(const ck_update_how *how) {
    ck_update *u = ck_calloc(1, sizeof *u);
    u->version = ck_strdup(""), u->notes = ck_strdup(""), u->error = ck_strdup(""), u->link = ck_strdup(""), u->name = ck_strdup(""), u->sha = ck_strdup("");
    u->all = -1;
    if (!plan_make(&u->p, how)) {
        u->step = CK_UPDATE_FAILED;
        free(u->error), u->error = ck_strdup(ck_error());
        return u;
    }
    u->thread = ck_thread_start(update_thread, u, 0);
    return u;
}
ck_update_state ck_update_look(ck_update *u) {
    ck_lock_take(&u->lock);
    if (u->download) {
        ck_download_state s = ck_download_look(u->download);
        u->got = s.got;
        if (s.all >= 0) u->all = s.all;
    }
    for (int i = 0; i < 3; i++) free(u->shown[i]);
    u->shown[0] = ck_strdup(u->version), u->shown[1] = ck_strdup(u->notes), u->shown[2] = ck_strdup(u->error);
    ck_update_state s = {u->step, u->shown[0], u->shown[1], u->shown[2], u->got, u->all};
    if (s.step == CK_UPDATE_READY) s.got = s.all = u->all > 0 ? u->all : u->got;
    ck_lock_give(&u->lock);
    return s;
}
void ck_update_fetch(ck_update *u) {
    ck_lock_take(&u->lock);
    if (u->step == CK_UPDATE_FOUND) u->fetch = 1, u->step = CK_UPDATE_FETCHING;
    ck_lock_give(&u->lock);
}
void ck_update_skip(ck_update *u) {
    ck_lock_take(&u->lock);
    bool found = u->step == CK_UPDATE_FOUND;
    char *version = ck_strdup(u->version);
    if (found) u->step = CK_UPDATE_CURRENT, u->stop = 1;
    ck_lock_give(&u->lock);
    if (found) { /* the note of the last look, with this version marked */
        char *path = in_work(&u->p, "check.json");
        ck_json d = {0};
        const pyj_val *v = ck_json_read_file(&d, path);
        char *answer = v ? text_of(v, "answer") : ck_strdup("");
        ck_text t = {0};
        ck_add(&t, "{");
        note_number(&t, "at", v ? ck_json_int(ck_json_get(v, "at"), 0) : 0), note_text(&t, "for", u->p.version), note_text(&t, "skip", version), note_text(&t, "answer", answer);
        note_save(&t, path);
        ck_json_free(&d);
        free(answer), free(path);
    }
    free(version);
}
bool ck_update_install(ck_update *u, bool restart) {
    ck_lock_take(&u->lock);
    bool ready = u->step == CK_UPDATE_READY;
    ck_lock_give(&u->lock);
    if (!ready) return ck_fail("There is no update ready to install");
    if (!install(&u->p)) return false;
    ck_lock_take(&u->lock);
    u->step = CK_UPDATE_CURRENT;
    ck_lock_give(&u->lock);
    if (restart) start_program(&u->p);
    return true;
}
void ck_update_close(ck_update *u) {
    if (!u) return;
    u->stop = 1;
    ck_thread_join(u->thread);
    ck_download_close(u->download);
    for (int i = 0; i < 3; i++) free(u->shown[i]);
    free(u->version), free(u->notes), free(u->error), free(u->link), free(u->name), free(u->sha);
    plan_free(&u->p);
    free(u);
}
