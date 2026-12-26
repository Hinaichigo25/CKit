/* ckargs.c - see ckargs.h. */
#include "ckargs.h"

#include <stdlib.h>
#include <string.h>

/* Which of the list `word` names, up to its "=" if it has one. */
static const char *in_list(const char *const *list, const char *word, size_t len) {
    for (; list && *list; list++)
        if (!strncmp(*list, word, len) && !(*list)[len]) return *list;
    return NULL;
}
bool ck_cmd_read(ck_cmd *c, const char *const *args, size_t n, const char *const *flags, const char *const *options) {
    ck_cmd_free(c);
    bool only_plain = false;
    for (size_t i = 0; i < n; i++) {
        const char *a = args[i], *eq = strchr(a, '='), *name;
        size_t len = eq ? (size_t)(eq - a) : strlen(a);
        if (only_plain || a[0] != '-' || !a[1]) CK_PUSH(c->plain, c->nplain, c->plain_cap, a);
        else if (!strcmp(a, "--")) only_plain = true;
        else if ((name = in_list(flags, a, len))) {
            if (eq) return ck_cmd_free(c), ck_fail("%s takes nothing after it", name);
            CK_PUSH(c->given, c->ngiven, c->given_cap, name);
            CK_PUSH(c->given, c->ngiven, c->given_cap, NULL);
        } else if ((name = in_list(options, a, len))) {
            if (!eq && i + 1 == n) return ck_cmd_free(c), ck_fail("%s wants something after it", name);
            CK_PUSH(c->given, c->ngiven, c->given_cap, name);
            CK_PUSH(c->given, c->ngiven, c->given_cap, eq ? eq + 1 : args[++i]);
        } else if (a[1] == '-') return ck_cmd_free(c), ck_fail("There is no option %.*s", (int)len, a);
        else CK_PUSH(c->plain, c->nplain, c->plain_cap, a);
    }
    return true;
}
void ck_cmd_free(ck_cmd *c) {
    free(c->plain), free(c->given);
    *c = (ck_cmd){0};
}
const char *ck_cmd_plain(const ck_cmd *c, size_t i) { return i < c->nplain ? c->plain[i] : NULL; }
static bool find(const ck_cmd *c, const char *name, const char **value) {
    for (size_t i = c->ngiven; i >= 2; i -= 2)
        if (!strcmp(c->given[i - 2], name)) return *value = c->given[i - 1], true;
    return false;
}
bool ck_cmd_flag(const ck_cmd *c, const char *name) {
    const char *v;
    return find(c, name, &v);
}
const char *ck_cmd_text(const ck_cmd *c, const char *name) {
    const char *v = NULL;
    find(c, name, &v);
    return v;
}
bool ck_cmd_num(const ck_cmd *c, const char *name, double *out) {
    const char *v = ck_cmd_text(c, name);
    return !v || ck_parse_num(v, out) || ck_fail("%s wants a number, not \"%s\"", name, v);
}
bool ck_cmd_int(const ck_cmd *c, const char *name, int64_t min, int64_t max, int64_t *out) {
    const char *v = ck_cmd_text(c, name);
    return !v || ck_parse_int(v, min, max, out) ||
           ck_fail("%s wants a whole number from %lld to %lld, not \"%s\"", name, (long long)min, (long long)max, v);
}
