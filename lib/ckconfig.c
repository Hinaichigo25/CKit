/* ckconfig.c - see ckconfig.h. The format: https://toml.io/en/v1.0.0 */
#define __USE_MINGW_ANSI_STDIO 1
#include "ckconfig.h"

#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "ckmap.h"
#include "ckpath.h"
#include "cksearch.h"
#include "cksort.h"
#include "cktime.h"

typedef enum { TEXT, WHOLE, NUMBER, YESNO, DATE, LIST, TABLE } kind;
static const char *const kind_words[] = {"text", "a whole number", "a number", "true or false", "a date", "a list", "a section"};
typedef struct node node;
struct node {
    kind k;
    int line;
    const char *name; /* in a section; NULL in a list */
    union {
        const char *s; /* TEXT, and DATE as it was written */
        int64_t i;
        double d;
        bool b;
    } v;
    node *first, *last, *next, *parent;
    size_t n;
    /* how it came to be, which decides what may still be added to it */
    bool said;   /* a section with a [header] of its own */
    bool dotted; /* a section made on the way by a key like a.b = 1 */
    bool closed; /* written out in one piece as a value: { ... } or [ ... ] */
    bool tables; /* a list made by [[headers]] */
    /* what the program did with it */
    bool used, counted, allowed, complained;
};
typedef struct {
    int line;
    char *text;
} problem;
struct ck_config {
    ck_arena a;
    node *root, *cur;
    char *name, *path, *where, *err;
    const char *p;
    int line;
    problem *problems;
    size_t n, cap;
    ck_map missed; /* keys asked for that are not in the file: 1, or 2 once it was said that one is needed */
    int64_t time, size;
};

/* ---- reading ---- */
static bool bad(ck_config *c, const char *fmt, ...) __attribute__((format(gnu_printf, 2, 3)));
static bool bad(ck_config *c, const char *fmt, ...) {
    if (c->err) return false; /* the first mistake is the one to tell */
    char msg[400];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(msg, sizeof msg, fmt, ap);
    va_end(ap);
    c->err = ck_format("%s, line %d: %s", c->name, c->line, msg);
    return false;
}
static node *new_node(ck_config *c, kind k) {
    node *n = ck_arena_alloc(&c->a, sizeof *n);
    memset(n, 0, sizeof *n);
    n->k = k, n->line = c->line;
    return n;
}
static void append(node *to, node *n, const char *name) {
    n->name = name, n->parent = to, n->next = NULL;
    if (to->last) to->last->next = n;
    else to->first = n;
    to->last = n, to->n++;
}
static node *child(const node *t, const char *name) {
    for (node *n = t->first; n; n = n->next)
        if (!strcmp(n->name, name)) return n;
    return NULL;
}
static void blanks(ck_config *c) {
    while (*c->p == ' ' || *c->p == '\t') c->p++;
}
static bool at_line_end(const ck_config *c) { return !*c->p || *c->p == '\n' || (*c->p == '\r' && c->p[1] == '\n'); }
static void comment(ck_config *c) {
    if (*c->p == '#')
        while (!at_line_end(c)) c->p++;
}
/* Blanks, comments and line ends, as between the items of a list. */
static void anything_blank(ck_config *c) {
    for (;;) {
        blanks(c), comment(c);
        if (*c->p == '\r' && c->p[1] == '\n') c->p++;
        if (*c->p != '\n') return;
        c->p++, c->line++;
    }
}
static int hex(char ch) { return ch >= '0' && ch <= '9' ? ch - '0' : ch >= 'a' && ch <= 'f' ? ch - 'a' + 10 : ch >= 'A' && ch <= 'F' ? ch - 'A' + 10 : -1; }
static const char *kept(ck_config *c, ck_text *t) { /* the text that was gathered, to stay as long as the config */
    const char *s = ck_arena_strdup(&c->a, ck_cstr(t));
    ck_text_free(t);
    return s;
}
/* A text in quotes, c->p at the first one. NULL after bad(). */
static const char *quoted(ck_config *c, bool in_key) {
    char q = *c->p;
    bool plain = q == '\'', many = !in_key && c->p[1] == q && c->p[2] == q;
    int started = c->line;
    ck_text t = {0};
    c->p += many ? 3 : 1;
    if (many) { /* a line end right after the opening does not count */
        if (*c->p == '\r' && c->p[1] == '\n') c->p++;
        if (*c->p == '\n') c->p++, c->line++;
    }
    for (;;) {
        unsigned char ch = (unsigned char)*c->p;
        if (!ch || (!many && (ch == '\n' || ch == '\r'))) {
            c->line = started;
            bad(c, "the text that starts with %s is never closed", many ? (plain ? "three '" : "three \"") : (plain ? "'" : "\""));
            break;
        }
        if (ch == (unsigned char)q) {
            if (!many) {
                c->p++;
                return kept(c, &t);
            }
            int run = 0;
            while (c->p[run] == q && run < 5) run++;
            if (run >= 3) { /* up to two quotes may sit right before the closing three */
                for (int i = 0; i < run - 3; i++) ck_addc(&t, q);
                c->p += run;
                return kept(c, &t);
            }
            ck_addn(&t, c->p, (size_t)run), c->p += run;
            continue;
        }
        if (ch == '\n') {
            ck_addc(&t, '\n'), c->p++, c->line++;
            continue;
        }
        if (ch == '\r' && c->p[1] == '\n') {
            c->p++;
            continue;
        }
        if (ch < 0x20 && ch != '\t') {
            bad(c, "there is a character in the text that can't be typed (number %d); write it as \\u%04X", ch, ch);
            break;
        }
        if (ch != '\\' || plain) {
            ck_addc(&t, (char)ch), c->p++;
            continue;
        }
        char e = c->p[1];
        c->p += 2;
        if (many && (e == ' ' || e == '\t' || e == '\n' || e == '\r')) { /* a \ at the end of a line joins it to the next */
            const char *look = c->p - 1;
            while (*look == ' ' || *look == '\t') look++;
            if (*look != '\n' && *look != '\r') {
                bad(c, "a \\ in a text must be followed by a letter that says what it stands for");
                break;
            }
            c->p = look;
            while (*c->p == ' ' || *c->p == '\t' || *c->p == '\n' || *c->p == '\r') c->line += *c->p++ == '\n';
            continue;
        }
        int digits = e == 'u' ? 4 : e == 'U' ? 8 : e == 'x' ? 2 : 0;
        if (digits) {
            uint32_t cp = 0;
            bool ok = true;
            for (int i = 0; i < digits && ok; i++) ok = hex(c->p[i]) >= 0, cp = cp << 4 | (uint32_t)(ok ? hex(c->p[i]) : 0);
            if (!ok || cp > 0x10FFFF || (cp >= 0xD800 && cp <= 0xDFFF)) {
                bad(c, "\\%c must be followed by %d digits (0-9, a-f) that name a character", e, digits);
                break;
            }
            ck_add_cp(&t, cp), c->p += digits;
            continue;
        }
        const char *from = "btnfr\"\\e", *to = "\b\t\n\f\r\"\\\x1b", *hit = e ? strchr(from, e) : NULL;
        if (!hit) {
            if (!e) c->p--;
            bad(c, "\\%c in a text means nothing. For a \\ itself write \\\\, or put the text in '...', where a \\ is just a \\", e ? e : ' ');
            break;
        }
        ck_addc(&t, to[hit - from]);
    }
    ck_text_free(&t);
    return NULL;
}
static bool key_char(unsigned char ch) { return (ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') || (ch >= '0' && ch <= '9') || ch == '_' || ch == '-' || ch >= 0x80; }
enum { PARTS = 32 };
/* A key, which may have dots: its parts. 0 after bad(). */
static int key_parts(ck_config *c, const char *parts[PARTS]) {
    int n = 0;
    for (;;) {
        blanks(c);
        if (n == PARTS) return bad(c, "the name has too many parts"), 0;
        if (*c->p == '"' || *c->p == '\'') {
            if (!(parts[n] = quoted(c, true))) return 0;
        } else {
            const char *from = c->p;
            while (key_char((unsigned char)*c->p)) c->p++;
            if (c->p == from) {
                if (*c->p == '=') return bad(c, "there is no name before the ="), 0;
                return bad(c, "a name is expected here, made of letters, digits, - and _ (others go in quotes)"), 0;
            }
            parts[n] = ck_arena_strndup(&c->a, from, (size_t)(c->p - from));
        }
        n++;
        blanks(c);
        if (*c->p != '.') return n;
        c->p++;
    }
}
static node *value(ck_config *c);
/* Puts v under the key in table t, making the sections a dotted key passes through. */
static bool set(ck_config *c, node *t, const char **parts, int n, node *v) {
    for (int i = 0; i < n - 1; i++) {
        node *next = child(t, parts[i]);
        if (!next) {
            next = new_node(c, TABLE), next->dotted = true;
            append(t, next, parts[i]);
        } else if (next->k != TABLE) return bad(c, "\"%s\" already has a value (line %d), so nothing can be put inside it", parts[i], next->line);
        else if (next->closed) return bad(c, "\"%s\" was written out whole in { } (line %d): add to it there", parts[i], next->line);
        else if (next->said && !next->dotted) return bad(c, "\"%s\" has a [section] of its own (line %d): put this there", parts[i], next->line);
        t = next;
    }
    node *was = child(t, parts[n - 1]);
    if (was) return bad(c, "\"%s\" is there twice: the first time in line %d", parts[n - 1], was->line);
    append(t, v, parts[n - 1]);
    return true;
}
static bool word(ck_config *c, const char *w) {
    size_t n = strlen(w);
    if (strncmp(c->p, w, n) || key_char((unsigned char)c->p[n])) return false;
    c->p += n;
    return true;
}
static bool value_end(char ch) { return !ch || strchr(" \t\r\n,]}#", ch); }
/* A number or a date: everything up to what can't belong to one. */
static node *plain_value(ck_config *c) {
    const char *from = c->p;
    if (!key_char((unsigned char)*from) && !strchr("+-.", *from)) {
        if (at_line_end(c)) return bad(c, "a value is expected here, not the end of the line"), NULL;
        return bad(c, "a value is expected here, not %c", *from), NULL;
    }
    while (!value_end(*c->p)) c->p++;
    size_t len = (size_t)(c->p - from);
    /* a date may have its time after a space */
    if (len == 10 && from[4] == '-' && *c->p == ' ' && c->p[1] >= '0' && c->p[1] <= '9' && c->p[2] >= '0' && c->p[2] <= '9' && c->p[3] == ':') {
        c->p++;
        while (!value_end(*c->p)) c->p++;
        len = (size_t)(c->p - from);
    }
    char raw[80], tidy[80];
    if (len >= sizeof raw) {
        char got[24];
        ck_copy(got, sizeof got, from);
        got[strcspn(got, "\r\n")] = 0;
        return bad(c, "\"%s...\" is no value. Text goes in quotes", got), NULL;
    }
    memcpy(raw, from, len), raw[len] = 0;
    bool digit0 = raw[0] >= '0' && raw[0] <= '9';
    if (digit0 && ((len >= 10 && raw[4] == '-') || (len >= 5 && raw[2] == ':'))) { /* a date, a moment, or a time of day */
        node *n = new_node(c, DATE);
        for (char *q = raw; *q; q++) *q = *q == 't' ? 'T' : *q == 'z' ? 'Z' : *q;
        int64_t t;
        int h = 0, m = 0, s = 0, used = 0;
        bool ok = raw[2] == ':' ? sscanf(raw, "%2d:%2d%n:%2d%n", &h, &m, &used, &s, &used) >= 2 && h < 24 && m < 60 && s < 61 && (!raw[used] || raw[used] == '.')
                                : ck_parse_local(raw, &t);
        if (!ok) return bad(c, "\"%s\" is no date: write 2026-12-24, or 2026-12-24 18:30:00, or with Z or +01:00 behind it", raw), NULL;
        n->v.s = ck_arena_strdup(&c->a, raw);
        return n;
    }
    /* underscores may sit between digits, to make long numbers readable */
    size_t k = 0;
    for (size_t i = 0; i < len && k < sizeof tidy - 1; i++) { /* k never passes i; gcc 16 warns if it is not told */
        if (raw[i] != '_') {
            tidy[k++] = raw[i];
            continue;
        }
        if (!digit0 && raw[0] != '+' && raw[0] != '-') break; /* a word: said below */
        if (!i || hex(raw[i - 1]) < 0 || hex(raw[i + 1]) < 0) return bad(c, "\"%s\": an _ in a number belongs between two digits", raw), NULL;
    }
    tidy[k] = 0;
    const char *d = tidy + (tidy[0] == '+' || tidy[0] == '-');
    bool minus = tidy[0] == '-';
    if (!strcmp(d, "inf") || !strcmp(d, "nan")) {
        node *n = new_node(c, NUMBER);
        n->v.d = d[0] == 'i' ? (minus ? -INFINITY : INFINITY) : NAN;
        return n;
    }
    if (d == tidy && d[0] == '0' && (d[1] == 'x' || d[1] == 'o' || d[1] == 'b') && d[2]) {
        int base = d[1] == 'x' ? 16 : d[1] == 'o' ? 8 : 2;
        uint64_t v = 0;
        bool ok = true;
        for (const char *q = d + 2; *q && ok; q++) {
            int digit = hex(*q);
            ok = digit >= 0 && digit < base && v <= (uint64_t)INT64_MAX / (unsigned)base;
            v = v * (unsigned)base + (unsigned)(ok ? digit : 0);
        }
        if (!ok || v > (uint64_t)INT64_MAX) return bad(c, "\"%s\" is no number, or too large", raw), NULL;
        node *n = new_node(c, WHOLE);
        n->v.i = (int64_t)v;
        return n;
    }
    /* digits, then maybe .digits, then maybe e and digits */
    const char *q = d;
    size_t whole = 0, frac = 0, power = 0;
    bool point = false, e = false;
    while (*q >= '0' && *q <= '9') q++, whole++;
    if (*q == '.') {
        point = true, q++;
        while (*q >= '0' && *q <= '9') q++, frac++;
    }
    if (*q == 'e' || *q == 'E') {
        e = true, q++;
        if (*q == '+' || *q == '-') q++;
        while (*q >= '0' && *q <= '9') q++, power++;
    }
    if (*q || !whole || (point && !frac) || (e && !power)) {
        if (!digit0 && raw[0] != '+' && raw[0] != '-' && raw[0] != '.') return bad(c, "text goes in quotes: \"%s\"", raw), NULL;
        return bad(c, "\"%s\" is no number", raw), NULL;
    }
    if (whole > 1 && d[0] == '0') return bad(c, "\"%s\": a number does not start with 0 (for other bases there are 0x, 0o and 0b)", raw), NULL;
    if (!point && !e) {
        node *n = new_node(c, WHOLE);
        if (!ck_parse_int(tidy + (tidy[0] == '+'), INT64_MIN, INT64_MAX, &n->v.i)) return bad(c, "\"%s\" is too large for a whole number", raw), NULL;
        return n;
    }
    node *n = new_node(c, NUMBER);
    n->v.d = ck_strtod(tidy + (tidy[0] == '+'), NULL);
    return n;
}
static node *value(ck_config *c) {
    blanks(c);
    char ch = *c->p;
    if (ch == '"' || ch == '\'') {
        node *n = new_node(c, TEXT);
        return (n->v.s = quoted(c, false)) ? n : NULL;
    }
    if (ch == '[') {
        node *list = new_node(c, LIST);
        int started = c->line;
        list->closed = true, c->p++;
        for (;;) {
            anything_blank(c);
            if (*c->p == ']') break;
            if (!*c->p) return c->line = started, bad(c, "the list that starts with [ is never closed with ]"), NULL;
            node *item = value(c);
            if (!item) return NULL;
            append(list, item, NULL);
            anything_blank(c);
            if (*c->p == ',') c->p++;
            else if (!*c->p) return c->line = started, bad(c, "the list that starts with [ is never closed with ]"), NULL;
            else if (*c->p != ']') return bad(c, "a , is missing between two items of the list"), NULL;
        }
        c->p++;
        return list;
    }
    if (ch == '{') {
        node *t = new_node(c, TABLE);
        int started = c->line;
        c->p++;
        for (;;) {
            anything_blank(c);
            if (*c->p == '}') break;
            if (!*c->p) return c->line = started, bad(c, "the { is never closed with }"), NULL;
            const char *parts[PARTS];
            int n = key_parts(c, parts);
            if (!n) return NULL;
            if (*c->p != '=') return bad(c, "an = is missing after \"%s\"", parts[n - 1]), NULL;
            c->p++;
            node *v = value(c);
            if (!v || !set(c, t, parts, n, v)) return NULL;
            anything_blank(c);
            if (*c->p == ',') c->p++;
            else if (!*c->p) return c->line = started, bad(c, "the { is never closed with }"), NULL;
            else if (*c->p != '}') return bad(c, "a , is missing between two settings in { }"), NULL;
        }
        c->p++;
        t->closed = true;
        for (node *k = t->first; k; k = k->next) /* and so is every section the dotted keys in it made */
            if (k->k == TABLE) k->closed = true;
        return t;
    }
    if (word(c, "true")) {
        node *n = new_node(c, YESNO);
        n->v.b = true;
        return n;
    }
    if (word(c, "false")) return new_node(c, YESNO);
    return plain_value(c);
}
/* [a.b.c] and [[a.b.c]]: the section that what follows goes into. */
static node *header(ck_config *c, const char **parts, int n, bool list) {
    node *t = c->root;
    for (int i = 0; i < n; i++) {
        bool last = i == n - 1;
        node *next = child(t, parts[i]);
        if (!next) {
            if (last && list) {
                next = new_node(c, LIST), next->tables = true;
                append(t, next, parts[i]);
            } else {
                next = new_node(c, TABLE), next->said = last;
                append(t, next, parts[i]);
                t = next;
                continue;
            }
        }
        if (next->k == LIST && next->tables && (!last || list)) { /* [[x]] again adds one; [x.y] goes into the newest */
            if (last) {
                node *one = new_node(c, TABLE);
                one->said = true;
                append(next, one, NULL);
                return one;
            }
            t = next->last;
            continue;
        }
        if (next->k == LIST && !next->tables) return bad(c, "\"%s\" is a list written out in [ ] (line %d): add to it there", parts[i], next->line), NULL;
        if (next->k == LIST) return bad(c, "\"%s\" is a list of sections (line %d): write [[%s]] for one more", parts[i], next->line, parts[i]), NULL;
        if (next->k != TABLE) return bad(c, "\"%s\" already has a value (line %d), so it can't be a section", parts[i], next->line), NULL;
        if (next->closed) return bad(c, "\"%s\" was written out whole in { } (line %d): add to it there", parts[i], next->line), NULL;
        if (last) {
            if (list) return bad(c, "\"%s\" is a section (line %d), so it can't be a list of sections too", parts[i], next->line), NULL;
            if (next->said || next->dotted) return bad(c, "the section [%s] is there twice: the first time in line %d", parts[i], next->line), NULL;
            next->said = true, next->line = c->line;
        }
        t = next;
    }
    return t;
}
static bool rest_of_line(ck_config *c, const char *after) {
    blanks(c), comment(c);
    if (*c->p == '\r' && c->p[1] == '\n') c->p++;
    if (*c->p == '\n') return c->p++, c->line++, true;
    if (!*c->p) return true;
    char got[24];
    ck_copy(got, sizeof got, c->p);
    got[strcspn(got, "\r\n")] = 0;
    return bad(c, "after %s comes \"%s\", which does not belong there. One setting to a line; text with spaces goes in quotes", after, got);
}
static void read_toml(ck_config *c) {
    while (!c->err) {
        anything_blank(c);
        if (!*c->p) return;
        const char *parts[PARTS];
        if (*c->p == '[') {
            bool list = c->p[1] == '[';
            c->p += list ? 2 : 1;
            int n = key_parts(c, parts);
            if (!n) return;
            if (*c->p != ']' || (list && c->p[1] != ']')) {
                bad(c, "the [ of the section name is never closed with %s", list ? "]]" : "]");
                return;
            }
            c->p += list ? 2 : 1;
            node *t = header(c, parts, n, list);
            if (!t) return;
            c->cur = t;
            rest_of_line(c, "the section name");
            continue;
        }
        int n = key_parts(c, parts);
        if (!n) return;
        if (*c->p != '=') {
            if (at_line_end(c)) bad(c, "\"%s\" has no = and no value", parts[n - 1]);
            else bad(c, "an = is missing after \"%s\"", parts[n - 1]);
            return;
        }
        c->p++, blanks(c);
        if (at_line_end(c) || *c->p == '#') {
            bad(c, "\"%s = \" has nothing after the =", parts[n - 1]);
            return;
        }
        node *v = value(c);
        if (!v || !set(c, c->cur, parts, n, v)) return;
        rest_of_line(c, "the value");
    }
}
/* The older kind: a line is a comment, a [section], or name = value with the value as it stands. */
static void read_ini(ck_config *c) {
    for (const char *line = c->p; *line && !c->err; c->line++) {
        const char *end = line + strcspn(line, "\n"), *next = *end ? end + 1 : end, *from = line;
        while (from < end && (*from == ' ' || *from == '\t')) from++;
        while (end > from && (end[-1] == ' ' || end[-1] == '\t' || end[-1] == '\r')) end--;
        line = next;
        if (from == end || *from == ';' || *from == '#') continue;
        if (*from == '[') {
            if (end[-1] != ']' || end - from < 3) {
                bad(c, "the [ of the section name is never closed with ]");
                return;
            }
            const char *name = ck_arena_strndup(&c->a, from + 1, (size_t)(end - from - 2));
            node *t = child(c->root, name);
            if (t && t->k != TABLE) {
                bad(c, "\"%s\" already has a value (line %d), so it can't be a section", name, t->line);
                return;
            }
            if (!t) t = new_node(c, TABLE), t->said = true, append(c->root, t, name); /* a section named twice goes on */
            c->cur = t;
            continue;
        }
        const char *eq = memchr(from, '=', (size_t)(end - from)), *name_end = eq;
        if (!eq) {
            bad(c, "\"%.*s\" has no = and no value", (int)(end - from > 40 ? 40 : end - from), from);
            return;
        }
        while (name_end > from && (name_end[-1] == ' ' || name_end[-1] == '\t')) name_end--;
        if (name_end == from) {
            bad(c, "there is no name before the =");
            return;
        }
        const char *name = ck_arena_strndup(&c->a, from, (size_t)(name_end - from)), *v = eq + 1;
        while (v < end && (*v == ' ' || *v == '\t')) v++;
        bool quotes = end - v >= 2 && (*v == '"' || *v == '\'') && end[-1] == *v;
        char *text = ck_arena_strndup(&c->a, v + quotes, (size_t)(end - v) - (quotes ? 2 : 0));
        node *n = new_node(c, TEXT), *was = child(c->cur, name);
        if (was) {
            bad(c, "\"%s\" is there twice: the first time in line %d", name, was->line);
            return;
        }
        n->v.s = text;
        static const char *const yes[] = {"true", "yes", "on"}, *const no[] = {"false", "no", "off"};
        for (int i = 0; i < 3 && !quotes; i++) {
            if (!ck_compare_nocase(text, yes[i])) n->k = YESNO, n->v.b = true;
            if (!ck_compare_nocase(text, no[i])) n->k = YESNO, n->v.b = false;
        }
        if (n->k == TEXT && !quotes) {
            int64_t i;
            double d;
            if (ck_parse_int(text, INT64_MIN, INT64_MAX, &i)) n->k = WHOLE, n->v.i = i;
            else if (ck_parse_num(text, &d)) n->k = NUMBER, n->v.d = d;
        }
        append(c->cur, n, name);
    }
}
static ck_config *read_text(const char *text, const char *name, const char *path, bool ini) {
    ck_config *c = ck_calloc(1, sizeof *c);
    c->name = ck_strdup(name), c->path = path ? ck_strdup(path) : NULL, c->line = 1;
    c->root = c->cur = new_node(c, TABLE);
    c->p = text;
    if (!strncmp(c->p, "\xef\xbb\xbf", 3)) c->p += 3; /* the mark Notepad puts in front */
    if (ini) read_ini(c);
    else read_toml(c);
    if (!c->err) return c;
    ck_fail("%s", c->err);
    ck_config_free(c);
    return NULL;
}
static ck_config *load(const char *path, bool ini) {
    size_t len;
    char *text = ck_read_file(path, &len);
    if (!text) return NULL;
    ck_config *c = NULL;
    if (strlen(text) != len) ck_fail("%s is not a text file: there is a zero byte in it", path);
    else c = read_text(text, ck_name(path), path, ini);
    free(text);
    if (c) c->time = ck_file_time(path), c->size = ck_file_size(path);
    return c;
}
ck_config *ck_config_load(const char *path) { return load(path, false); }
ck_config *ck_config_load_ini(const char *path) { return load(path, true); }
ck_config *ck_config_read(const char *text, const char *name) { return read_text(text, name, NULL, false); }
ck_config *ck_config_read_ini(const char *text, const char *name) { return read_text(text, name, NULL, true); }
void ck_config_free(ck_config *c) {
    if (!c) return;
    for (size_t i = 0; i < c->n; i++) free(c->problems[i].text);
    ck_arena_free(&c->a), ck_map_free(&c->missed);
    free(c->problems), free(c->name), free(c->path), free(c->where), free(c->err), free(c);
}
bool ck_config_changed(const ck_config *c) { return c->path && (ck_file_time(c->path) != c->time || ck_file_size(c->path) != c->size); }

/* ---- asking ---- */
/* The node a key leads to, or NULL. Keys asked for and not there are kept, to say "did you mean" later. */
static node *find(ck_config *c, const char *key) {
    node *n = c->root;
    const char *p = key;
    char part[256];
    while (n && *p) {
        if (*p == '.') p++;
        if (*p == '[') { /* [3]: the item of a list */
            char *end;
            unsigned long at = strtoul(p + 1, &end, 10);
            if (end == p + 1 || *end != ']') return NULL;
            p = end + 1;
            if (n->k != LIST || at >= n->n) n = NULL;
            else
                for (n = n->first; at; at--) n = n->next;
            continue;
        }
        size_t len = 0;
        if (*p == '"') { /* a name with dots in it */
            for (p++; *p && *p != '"' && len < sizeof part - 1; p++) part[len++] = *p;
            if (*p == '"') p++;
        } else
            for (; *p && *p != '.' && *p != '[' && len < sizeof part - 1; p++) part[len++] = *p;
        part[len] = 0;
        n = n->k == TABLE ? child(n, part) : NULL;
    }
    if (!n && !ck_map_find(&c->missed, key)) ck_map_set(&c->missed, key, 1);
    return n;
}
static void path_of(const node *n, ck_text *t) {
    if (!n->parent) return;
    path_of(n->parent, t);
    if (!n->name) {
        size_t at = 0;
        for (const node *k = n->parent->first; k != n; k = k->next) at++;
        ck_addf(t, "[%zu]", at);
    } else if (strchr(n->name, '.') || !*n->name) ck_addf(t, "%s\"%s\"", t->len ? "." : "", n->name);
    else ck_addf(t, "%s%s", t->len ? "." : "", n->name);
}
static void note(ck_config *c, int line, const char *fmt, ...) __attribute__((format(gnu_printf, 3, 4)));
static void note(ck_config *c, int line, const char *fmt, ...) {
    char msg[600];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(msg, sizeof msg, fmt, ap);
    va_end(ap);
    problem p = {line, line ? ck_format("%s, line %d: %s", c->name, line, msg) : ck_format("%s: %s", c->name, msg)};
    CK_PUSH(c->problems, c->n, c->cap, p);
}
/* Says once what is wrong with a value: `"window.width" should be a whole number, but is text`. */
static void wrong(ck_config *c, node *n, const char *fmt, ...) __attribute__((format(gnu_printf, 3, 4)));
static void wrong(ck_config *c, node *n, const char *fmt, ...) {
    if (n->complained) return;
    n->complained = true;
    char msg[400];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(msg, sizeof msg, fmt, ap);
    va_end(ap);
    ck_text path = {0};
    path_of(n, &path);
    note(c, n->line, "\"%s\" %s", ck_cstr(&path), msg);
    ck_text_free(&path);
}
static void shown(const node *n, char out[64]) { /* the value, short, for a message */
    switch (n->k) {
    case TEXT: snprintf(out, 64, "\"%.40s%s\"", n->v.s, strlen(n->v.s) > 40 ? "..." : ""); break;
    case WHOLE: snprintf(out, 64, "%lld", (long long)n->v.i); break;
    case NUMBER: snprintf(out, 64, "%g", n->v.d); break;
    case YESNO: snprintf(out, 64, "%s", n->v.b ? "true" : "false"); break;
    case DATE: snprintf(out, 64, "%s", n->v.s); break;
    default: snprintf(out, 64, "%s", kind_words[n->k]);
    }
}
/* The value under key if it is of that kind (or one of two); otherwise NULL, and noted if it is another kind. */
static node *get(ck_config *c, const char *key, kind want, kind also) {
    node *n = find(c, key);
    if (!n) return NULL;
    n->used = true;
    if (n->k == want || n->k == also) return n;
    char is[64];
    shown(n, is);
    if (n->k >= LIST) wrong(c, n, "should be %s, but is %s", kind_words[want], kind_words[n->k]);
    else if (n->k == TEXT) wrong(c, n, "should be %s, but is the text %s", kind_words[want], is);
    else wrong(c, n, "should be %s, but is %s", kind_words[want], is);
    return NULL;
}
const char *ck_config_text(ck_config *c, const char *key, const char *otherwise) {
    node *n = get(c, key, TEXT, DATE);
    return n ? n->v.s : otherwise;
}
int64_t ck_config_int(ck_config *c, const char *key, int64_t otherwise) {
    node *n = get(c, key, WHOLE, WHOLE);
    return n ? n->v.i : otherwise;
}
double ck_config_num(ck_config *c, const char *key, double otherwise) {
    node *n = get(c, key, NUMBER, WHOLE);
    return !n ? otherwise : n->k == WHOLE ? (double)n->v.i : n->v.d;
}
bool ck_config_bool(ck_config *c, const char *key, bool otherwise) {
    node *n = get(c, key, YESNO, YESNO);
    return n ? n->v.b : otherwise;
}
int64_t ck_config_int_in(ck_config *c, const char *key, int64_t min, int64_t max, int64_t otherwise) {
    node *n = get(c, key, WHOLE, WHOLE);
    if (!n) return otherwise;
    if (n->v.i >= min && n->v.i <= max) return n->v.i;
    wrong(c, n, "should be from %lld to %lld, but is %lld", (long long)min, (long long)max, (long long)n->v.i);
    return otherwise;
}
double ck_config_num_in(ck_config *c, const char *key, double min, double max, double otherwise) {
    node *n = get(c, key, NUMBER, WHOLE);
    if (!n) return otherwise;
    double v = n->k == WHOLE ? (double)n->v.i : n->v.d;
    if (v >= min && v <= max) return v;
    wrong(c, n, "should be from %g to %g, but is %g", min, max, v);
    return otherwise;
}
int ck_config_choice(ck_config *c, const char *key, const char *among, int otherwise) {
    node *n = get(c, key, TEXT, TEXT);
    if (!n) return otherwise;
    ck_list words = {0};
    ck_split(&words, among, " ");
    int at = -1;
    for (size_t i = 0; i < words.n && at < 0; i++)
        if (!ck_compare_nocase(words.v[i], n->v.s)) at = (int)i;
    if (at < 0) {
        char *all = ck_join_list(&words, ", "), is[64];
        shown(n, is);
        wrong(c, n, "should be one of %s, but is %s", all, is);
        free(all);
    }
    ck_list_free(&words);
    return at < 0 ? otherwise : at;
}
int64_t ck_config_moment(ck_config *c, const char *key, int64_t otherwise) {
    node *n = get(c, key, DATE, DATE);
    int64_t t;
    if (!n) return otherwise;
    if (n->v.s[2] != ':' && ck_parse_local(n->v.s, &t)) return t;
    wrong(c, n, "should be a date, but is only a time of day (%s)", n->v.s);
    return otherwise;
}
#define KEY_FROM_FMT                     \
    char key[512];                       \
    va_list ap;                          \
    va_start(ap, fmt);                   \
    vsnprintf(key, sizeof key, fmt, ap); \
    va_end(ap)
const char *ck_config_textf(ck_config *c, const char *otherwise, const char *fmt, ...) {
    KEY_FROM_FMT;
    return ck_config_text(c, key, otherwise);
}
int64_t ck_config_intf(ck_config *c, int64_t otherwise, const char *fmt, ...) {
    KEY_FROM_FMT;
    return ck_config_int(c, key, otherwise);
}
double ck_config_numf(ck_config *c, double otherwise, const char *fmt, ...) {
    KEY_FROM_FMT;
    return ck_config_num(c, key, otherwise);
}
bool ck_config_boolf(ck_config *c, bool otherwise, const char *fmt, ...) {
    KEY_FROM_FMT;
    return ck_config_bool(c, key, otherwise);
}
bool ck_config_has(ck_config *c, const char *key) {
    node *n = find(c, key);
    if (n) n->used = true;
    return n != NULL;
}
size_t ck_config_count(ck_config *c, const char *key) {
    node *n = find(c, key);
    if (!n || n->k < LIST) return 0;
    n->used = n->counted = true;
    return n->n;
}
const char *ck_config_name(ck_config *c, const char *key, size_t i) {
    node *n = find(c, key);
    if (!n || n->k != TABLE || i >= n->n) return NULL;
    n->used = true;
    for (n = n->first; i; i--) n = n->next;
    return n->name;
}
bool ck_config_need(ck_config *c, const char *key) {
    if (find(c, key)) return true;
    int64_t *told = ck_map_find(&c->missed, key);
    if (told && *told == 1) *told = 2, note(c, 0, "\"%s\" is missing", key);
    return false;
}
void ck_config_allow(ck_config *c, const char *key) {
    node *n = find(c, key);
    if (n) n->allowed = n->used = true;
}
const char *ck_config_where(ck_config *c, const char *key) {
    node *n = find(c, key);
    free(c->where);
    return c->where = n ? ck_format("%s, line %d", c->name, n->line) : ck_strdup(c->name);
}
void ck_config_complain(ck_config *c, const char *key, const char *fmt, ...) {
    char msg[400];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(msg, sizeof msg, fmt, ap);
    va_end(ap);
    node *n = find(c, key);
    if (n) n->used = true;
    note(c, n ? n->line : 0, "\"%s\" %s", key, msg);
}

/* ---- what the program never asked for ---- */
static bool touched(const node *n) {
    if (n->used || n->counted || n->allowed) return true;
    for (const node *k = n->first; k; k = k->next)
        if (touched(k)) return true;
    return false;
}
/* A key that was asked for, is not in the file, sits in the same section and is spelt nearly the same. */
static char *meant(ck_config *c, const node *n) {
    if (!n->name) return NULL;
    ck_text parent = {0};
    ck_reserve(&parent, 0);
    path_of(n->parent, &parent);
    char *mine = ck_search_key(n->name), *best = NULL;
    int least = 3;
    const char *key;
    for (size_t at = 0; ck_map_next(&c->missed, &at, &key, NULL);) {
        const char *last = strrchr(key, '.');
        size_t head = last ? (size_t)(last - key) : 0;
        last = last ? last + 1 : key;
        if (head != parent.len || strncmp(key, parent.p, head) || strchr(last, '[')) continue;
        char *theirs = ck_search_key(last);
        int most = strlen(mine) >= 8 ? 2 : strlen(mine) >= 4 ? 1 : 0, slips = ck_slips(mine, theirs, most);
        if (slips <= most && slips < least) least = slips, free(best), best = ck_strdup(last);
        free(theirs);
    }
    free(mine), ck_text_free(&parent);
    return best;
}
static void unknown(ck_config *c, node *n) {
    if (n->allowed || n->complained) return; /* of the wrong kind as a whole: what is in it is beside the point */
    bool counted_item = n->parent && !n->name && n->k >= LIST && n->parent->counted; /* one of a list the program went through: look inside */
    if (n->parent && !touched(n) && !counted_item) {
        ck_text path = {0};
        path_of(n, &path);
        char *guess = meant(c, n);
        if (guess) note(c, n->line, "\"%s\" is not a setting here. Did you mean \"%s\"?", ck_cstr(&path), guess);
        else if (n->k == TABLE) note(c, n->line, "the section \"%s\" is not one this program knows", ck_cstr(&path));
        else note(c, n->line, "\"%s\" is not a setting this program knows", ck_cstr(&path));
        free(guess), ck_text_free(&path);
        return;
    }
    if (n->k == LIST && n->counted && (!n->first || n->first->k < LIST)) return; /* a list of plain values that was counted: read as a whole */
    for (node *k = n->first; k; k = k->next) unknown(c, k);
}
CK_SORT_FN(sort_problems, problem, a->line < b->line)
char *ck_config_problems(ck_config *c) {
    size_t before = c->n;
    unknown(c, c->root);
    if (!c->n) return NULL;
    problem *all = ck_alloc(c->n * sizeof *all);
    memcpy(all, c->problems, c->n * sizeof *all);
    sort_problems(all, c->n);
    ck_text out = {0};
    for (size_t i = 0; i < c->n; i++) ck_addf(&out, "%s%s", i ? "\n" : "", all[i].text);
    free(all);
    while (c->n > before) free(c->problems[--c->n].text); /* the unknown ones are worked out afresh each time */
    return ck_take(&out);
}
