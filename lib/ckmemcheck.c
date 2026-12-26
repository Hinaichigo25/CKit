/* ckmemcheck.c - finds memory mistakes in test builds (CMake option CKIT_CHECK_MEMORY, `runtests.ps1 -Mode memory`).

   The linker sends every malloc, calloc, realloc, free and strdup of the program here (--wrap), so no code changes. Reported,
   each with the functions and lines involved: pieces never freed, freed twice, or freed though malloc never gave them out;
   writing past the end or before the start of a piece; and writing to a piece after it was freed. Any of these makes the
   program end with code 86.

   New memory is filled with CD and freed memory with DD, so using either shows up as odd values instead of working by
   luck. Reading past the end is not noticed. "Never freed" leaves out what global variables still lead to at the end. */
#define __USE_MINGW_ANSI_STDIO 1
#ifndef _WIN32_WINNT
#define _WIN32_WINNT 0x0601
#endif
#include "ckpath.h"
#include "ckrun.h"

#include <malloc.h>
#include <stdlib.h>
#include <string.h>
#include <windows.h>

void *__real_malloc(size_t n);
void __real_free(void *p);

#define DEPTH 24
#define EDGE 16               /* guard bytes before and behind each piece */
#define GUARD 0xFB
#define NEW 0xCD
#define GONE 0xDD
#define HOLD_BYTES ((size_t)64 << 20) /* freed pieces are kept back this long, to see whether someone still uses them */
#define HOLD_COUNT 200000
#define MOST_REPORTS 20
#define EXIT_CODE 86

typedef struct {
    unsigned char *p;
    size_t n;
    uint32_t made, freed;   /* stacks; made is 0 for what C's startup made, freed is 0 while it is in use */
    uint32_t next;          /* in its bucket, or in the list of unused records */
} piece;

typedef struct {
    uint32_t n, hash;
    void *at[DEPTH];
} stack;

/* All of this lives in a heap of its own, and its pointers to pieces never count as "still in use". */
static HANDLE own;
static SRWLOCK lock = SRWLOCK_INIT, report_lock = SRWLOCK_INIT;
static volatile DWORD reporter;
static piece *pieces;         /* from 1 on */
static uint32_t *buckets, piece_n = 1, piece_cap, bucket_n, unused, in_table;
static stack *stacks;         /* from 1 on */
static uint32_t *stack_slots, stack_n = 1, stack_cap, stack_slot_n;
static uint32_t *held;        /* a ring of freed pieces, oldest first */
static size_t held_at, held_n, held_bytes;
static volatile LONG mistakes;

static void *own_grow(void *p, size_t n) {
    if (!own) own = HeapCreate(0, 0, 0);
    void *q = p ? HeapReAlloc(own, HEAP_ZERO_MEMORY, p, n) : HeapAlloc(own, HEAP_ZERO_MEMORY, n);
    if (!q) {
        fputs("memory: the check itself ran out of memory\n", stderr);
        ExitProcess(EXIT_CODE);
    }
    return q;
}

/* ---------------------------------------------------------------- the tables; all with the lock held */

static uint32_t keep_stack(const stack *s) {
    if (stack_n * 2 >= stack_slot_n) {
        stack_slot_n = stack_slot_n ? stack_slot_n * 2 : 4096;
        stack_slots = own_grow(stack_slots, stack_slot_n * sizeof *stack_slots);
        memset(stack_slots, 0, stack_slot_n * sizeof *stack_slots);
        for (uint32_t i = 1; i < stack_n; i++) {
            uint32_t h = stacks[i].hash & (stack_slot_n - 1);
            while (stack_slots[h]) h = (h + 1) & (stack_slot_n - 1);
            stack_slots[h] = i;
        }
    }
    uint32_t h = s->hash & (stack_slot_n - 1);
    for (uint32_t i; (i = stack_slots[h]) != 0; h = (h + 1) & (stack_slot_n - 1))
        if (stacks[i].hash == s->hash && stacks[i].n == s->n && memcmp(stacks[i].at, s->at, s->n * sizeof *s->at) == 0) return i;
    if (stack_n >= stack_cap) {
        stack_cap = stack_cap ? stack_cap * 2 : 1024;
        stacks = own_grow(stacks, stack_cap * sizeof *stacks);
    }
    stacks[stack_n] = *s;
    return stack_slots[h] = stack_n++;
}

static uint32_t bucket(const void *p) { return (uint32_t)(((uintptr_t)p >> 4) * 0x9E3779B97F4A7C15ull >> 32) & (bucket_n - 1); }

static uint32_t find(const void *p) {
    uint32_t i = bucket_n ? buckets[bucket(p)] : 0;
    while (i && pieces[i].p != p) i = pieces[i].next;
    return i;
}

static void put_in(uint32_t i) {
    uint32_t *b = &buckets[bucket(pieces[i].p)];
    pieces[i].next = *b;
    *b = i;
}

static void add_piece(unsigned char *p, size_t n, uint32_t made) {
    if (in_table >= bucket_n) {
        bucket_n = bucket_n ? bucket_n * 2 : 4096;
        buckets = own_grow(buckets, bucket_n * sizeof *buckets);
        memset(buckets, 0, bucket_n * sizeof *buckets);
        for (uint32_t i = 1; i < piece_n; i++)
            if (pieces[i].p) put_in(i);
    }
    uint32_t i = unused;
    if (i) {
        unused = pieces[i].next;
    } else {
        if (piece_n >= piece_cap) {
            piece_cap = piece_cap ? piece_cap * 2 : 4096;
            pieces = own_grow(pieces, piece_cap * sizeof *pieces);
        }
        i = piece_n++;
    }
    pieces[i] = (piece){.p = p, .n = n, .made = made};
    put_in(i);
    in_table++;
}

static void drop_piece(uint32_t i) {
    uint32_t *at = &buckets[bucket(pieces[i].p)];
    while (*at != i) at = &pieces[*at].next;
    *at = pieces[i].next;
    pieces[i] = (piece){.next = unused};
    unused = i;
    in_table--;
}

/* ---------------------------------------------------------------- saying what is wrong */

static __attribute__((noinline)) stack here(void) {
    stack s = {0};
    ULONG hash = 0;
    s.n = CaptureStackBackTrace(1, DEPTH, s.at, &hash);
    s.hash = hash;
    return s;
}

/* The program's addresses as the linker wrote them into the file, which Windows moves it away from. */
static int64_t moved_by(void) {
    static int64_t by = INT64_MIN;
    if (by != INT64_MIN) return by;
    by = 0;
    unsigned char b[4096];
    DWORD got = 0;
    wchar_t name[2048];
    HANDLE h = GetModuleFileNameW(NULL, name, 2048) ? CreateFileW(name, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_DELETE, NULL, OPEN_EXISTING, 0, NULL)
                                                    : INVALID_HANDLE_VALUE;
    if (h == INVALID_HANDLE_VALUE) return by;
    if (ReadFile(h, b, sizeof b, &got, NULL) && got == sizeof b) {
        LONG at = ((IMAGE_DOS_HEADER *)b)->e_lfanew;
        if (at > 0 && (size_t)at + sizeof(IMAGE_NT_HEADERS64) < sizeof b)
            by = (int64_t)(uintptr_t)GetModuleHandleW(NULL) - (int64_t)((IMAGE_NT_HEADERS64 *)(b + at))->OptionalHeader.ImageBase;
    }
    CloseHandle(h);
    return by;
}

static bool in_program(const void *at) {
    HMODULE m = NULL;
    GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, at, &m);
    return m == GetModuleHandleW(NULL);
}

/* Adds "function (file:line)" for each step, the innermost first. False if the piece belongs to the compiler's own
   helpers for threads, which keep theirs until the thread ends, and the main one never does. */
static bool add_stack(ck_text *t, uint32_t id) {
    AcquireSRWLockShared(&lock);
    stack s = stacks[id];
    ReleaseSRWLockShared(&lock);
    ck_ran r = {0};
    ck_text args = {0};
    const char *v[DEPTH + 8];
    size_t n = 0, at[DEPTH], asked = 0;
    wchar_t wname[2048];
    char *name = GetModuleFileNameW(NULL, wname, 2048) ? ck_narrow(wname) : ck_strdup("");
    v[n++] = ck_is_file(CKIT_ADDR2LINE) ? CKIT_ADDR2LINE : "addr2line", v[n++] = "-fisC", v[n++] = "-e", v[n++] = name;
    for (uint32_t i = 0; i < s.n; i++) {
        if (!in_program(s.at[i])) continue;
        at[asked++] = args.len;
        ck_addf(&args, "0x%llx", (unsigned long long)((int64_t)(uintptr_t)s.at[i] - moved_by() - 1)); /* the call, not what follows it */
        ck_addn(&args, "", 1);
    }
    for (size_t i = 0; i < asked; i++) v[n++] = args.p + at[i];
    v[n] = NULL;
    bool ours = true, first = true;
    if (asked && ck_run(&r, v, NULL)) {
        for (char *f = r.out.p, *where, *next; f && *f; f = next) { /* two lines each: function, file:line */
            if (!(where = strchr(f, '\n'))) break;
            *where++ = '\0';
            next = strchr(where, '\n');
            if (next) *next++ = '\0';
            f[strcspn(f, "\r")] = '\0';
            where[strcspn(where, "\r ")] = '\0';
            if (ck_starts(where, "ckmemcheck.c") || f[0] == '?') continue;
            if (first && (ck_starts(f, "__emutls") || ck_starts(f, "emutls") || strstr(f, "pthread"))) ours = false;
            first = false;
            if (where[0] == '?') ck_addf(t, "memory:     %s\n", f);
            else ck_addf(t, "memory:     %s (%s)\n", f, where);
            if (strcmp(f, "main") == 0 || strcmp(f, "WinMain") == 0 || strcmp(f, "wWinMain") == 0) break;
        }
    } else {
        for (size_t i = 0; i < asked; i++) ck_addf(t, "memory:     %s (no addr2line to say where that is)\n", args.p + at[i]);
    }
    ck_ran_free(&r);
    ck_text_free(&args);
    free(name);
    return ours;
}

typedef struct {
    const char *what;
    uint32_t id;
} part;

/* Without the lock. One call prints one mistake, so reports of several threads don't mix. */
static void report(const char *what, size_t n, const part *parts, int count) {
    LONG nth = InterlockedIncrement(&mistakes);
    if (nth > MOST_REPORTS || reporter == GetCurrentThreadId()) return;
    AcquireSRWLockExclusive(&report_lock);
    reporter = GetCurrentThreadId();
    ck_text t = {0};
    if (n == SIZE_MAX) ck_addf(&t, "memory: %s\n", what);
    else ck_addf(&t, "memory: a piece of %llu bytes %s\n", (unsigned long long)n, what);
    for (int i = 0; i < count; i++) {
        if (!parts[i].id) continue;
        ck_addf(&t, "memory:   %s\n", parts[i].what);
        add_stack(&t, parts[i].id);
    }
    if (nth == MOST_REPORTS) ck_add(&t, "memory: more mistakes are only counted\n");
    fflush(stdout);
    fwrite(t.p, 1, t.len, stderr);
    fflush(stderr);
    ck_text_free(&t);
    reporter = 0;
    ReleaseSRWLockExclusive(&report_lock);
}

/* Which side was written over, or NULL. */
static const char *damage(const piece *q) {
    const unsigned char *before = q->p - EDGE, *behind = q->p + q->n;
    for (int i = 0; i < EDGE; i++)
        if (behind[i] != GUARD) return "was written past its end";
    for (int i = 0; i < EDGE; i++)
        if (before[i] != GUARD) return "was written before its start";
    return NULL;
}

static bool still_gone(const piece *q) {
    for (size_t i = 0; i < q->n; i++)
        if (q->p[i] != GONE) return false;
    return !damage(q);
}

static void report_late_write(const piece *q) {
    report("was written to after it was freed", q->n, (part[]){{"made in", q->made}, {"freed in", q->freed}}, 2);
}

/* ---------------------------------------------------------------- what the program calls */

static void *make(size_t n, int fill, const stack *s) {
    if (n > SIZE_MAX - 2 * EDGE) return NULL;
    unsigned char *p = __real_malloc(n + 2 * EDGE);
    if (!p) return NULL;
    p += EDGE;
    memset(p - EDGE, GUARD, EDGE);
    memset(p, fill, n);
    memset(p + n, GUARD, EDGE);
    AcquireSRWLockExclusive(&lock);
    add_piece(p, n, keep_stack(s));
    ReleaseSRWLockExclusive(&lock);
    return p;
}

static void wrong_free(void *p, const stack *s) {
    AcquireSRWLockExclusive(&lock);
    uint32_t id = keep_stack(s), i = 1;
    while (i < piece_n && !(pieces[i].p && (unsigned char *)p >= pieces[i].p && (unsigned char *)p <= pieces[i].p + pieces[i].n)) i++;
    piece q = i < piece_n ? pieces[i] : (piece){0};
    ReleaseSRWLockExclusive(&lock);
    if (q.p) {
        report("was freed by a pointer to somewhere inside it", q.n, (part[]){{"in", id}, {"made in", q.made}}, 2);
    } else if (HeapValidate((HANDLE)_get_heap_handle(), 0, p)) {
        __real_free(p); /* from a function inside Windows' C library, such as _getcwd */
    } else {
        report("something was freed that malloc did not give out, or that was freed long ago", SIZE_MAX, (part[]){{"in", id}}, 1);
    }
}

static void let_go(void *p, const stack *s) {
    if (!p) return;
    AcquireSRWLockExclusive(&lock);
    uint32_t i = find(p);
    if (!i || pieces[i].freed) {
        uint32_t id = i ? keep_stack(s) : 0;
        piece q = i ? pieces[i] : (piece){0};
        ReleaseSRWLockExclusive(&lock);
        if (!i) wrong_free(p, s);
        else report("was freed twice", q.n, (part[]){{"again in", id}, {"first in", q.freed}, {"made in", q.made}}, 3);
        return;
    }
    pieces[i].freed = keep_stack(s);
    piece now = pieces[i], late[8];
    int late_n = 0;
    const char *bad = damage(&now);
    if (bad) memset(now.p - EDGE, GUARD, EDGE), memset(now.p + now.n, GUARD, EDGE); /* said once */
    memset(now.p, GONE, now.n);
    if (!held) held = own_grow(NULL, HOLD_COUNT * sizeof *held);
    held[(held_at + held_n++) % HOLD_COUNT] = i;
    held_bytes += now.n;
    while (held_n == HOLD_COUNT || (held_bytes > HOLD_BYTES && held_n > 1)) {
        uint32_t old = held[held_at];
        held_at = (held_at + 1) % HOLD_COUNT;
        held_n--;
        piece q = pieces[old];
        held_bytes -= q.n;
        if (!still_gone(&q) && late_n < 8) late[late_n++] = q;
        drop_piece(old);
        __real_free(q.p - EDGE);
    }
    ReleaseSRWLockExclusive(&lock);
    if (bad) report(bad, now.n, (part[]){{"made in", now.made}, {"noticed when it was freed in", now.freed}}, 2);
    for (int k = 0; k < late_n; k++) report_late_write(&late[k]);
}

void *__wrap_malloc(size_t n) {
    stack s = here();
    return make(n, NEW, &s);
}

void *__wrap_calloc(size_t count, size_t size) {
    size_t n;
    stack s = here();
    return __builtin_mul_overflow(count, size, &n) ? NULL : make(n, 0, &s);
}

void __wrap_free(void *p) {
    stack s = here();
    let_go(p, &s);
}

/* Always somewhere else, so a pointer kept from before shows up. */
void *__wrap_realloc(void *p, size_t n) {
    stack s = here();
    if (!p) return make(n, NEW, &s);
    if (!n) return let_go(p, &s), NULL;
    AcquireSRWLockShared(&lock);
    uint32_t i = find(p);
    size_t old = i && !pieces[i].freed ? pieces[i].n : 0;
    bool known = i && !pieces[i].freed;
    ReleaseSRWLockShared(&lock);
    if (!known && !i && HeapValidate((HANDLE)_get_heap_handle(), 0, p)) old = _msize(p);
    void *q = make(n, NEW, &s);
    if (!q) return NULL;
    memcpy(q, p, old < n ? old : n);
    let_go(p, &s);
    return q;
}

static void *copy_of(const void *from, size_t n, const stack *s) {
    void *p = make(n, NEW, s);
    if (p) memcpy(p, from, n);
    return p;
}

char *__wrap_strdup(const char *t) {
    stack s = here();
    return copy_of(t, strlen(t) + 1, &s);
}

wchar_t *__wrap_wcsdup(const wchar_t *t) {
    stack s = here();
    return copy_of(t, (wcslen(t) + 1) * sizeof *t, &s);
}

char *__wrap__strdup(const char *t) {
    stack s = here();
    return copy_of(t, strlen(t) + 1, &s);
}

wchar_t *__wrap__wcsdup(const wchar_t *t) {
    stack s = here();
    return copy_of(t, (wcslen(t) + 1) * sizeof *t, &s);
}

/* MinGW's headers call these two through the import table. */
char *(*__wrap___imp__strdup)(const char *) = __wrap__strdup;
wchar_t *(*__wrap___imp__wcsdup)(const wchar_t *) = __wrap__wcsdup;

/* ---------------------------------------------------------------- at the end: never freed */

typedef struct {
    piece q;
    uint8_t reached; /* from a global variable */
    uint8_t inside;  /* from another lost piece */
} block;

static int by_place(const void *a, const void *b) {
    const block *x = a, *y = b;
    return (x->q.p > y->q.p) - (x->q.p < y->q.p);
}

static block *holding(block *v, size_t n, uintptr_t at) {
    size_t lo = 0, hi = n;
    while (lo < hi) {
        size_t mid = (lo + hi) / 2;
        if ((uintptr_t)v[mid].q.p <= at) lo = mid + 1;
        else hi = mid;
    }
    return lo && at <= (uintptr_t)v[lo - 1].q.p + v[lo - 1].q.n ? &v[lo - 1] : NULL;
}

static size_t *todo, todo_n;

/* Marks every piece that the words from p on lead to. */
static void reach(block *v, size_t n, const void *p, size_t bytes) {
    const uintptr_t *w = p;
    for (size_t i = 0; i < bytes / sizeof *w; i++) {
        block *b = holding(v, n, w[i]);
        if (!b || b->reached) continue;
        b->reached = 1;
        todo[todo_n++] = (size_t)(b - v);
    }
}

static void reach_from_globals(block *v, size_t n) {
    unsigned char *base = (unsigned char *)GetModuleHandleW(NULL);
    IMAGE_NT_HEADERS64 *nt = (IMAGE_NT_HEADERS64 *)(base + ((IMAGE_DOS_HEADER *)base)->e_lfanew);
    IMAGE_SECTION_HEADER *s = IMAGE_FIRST_SECTION(nt);
    for (int i = 0; i < nt->FileHeader.NumberOfSections; i++)
        if (s[i].Characteristics & IMAGE_SCN_MEM_WRITE) reach(v, n, base + s[i].VirtualAddress, s[i].Misc.VirtualSize);
    while (todo_n) {
        block *b = &v[todo[--todo_n]];
        reach(v, n, b->q.p, b->q.n);
    }
}

static int by_stack(const void *a, const void *b) {
    const block *x = a, *y = b;
    return (x->q.made > y->q.made) - (x->q.made < y->q.made);
}

static void at_the_end(void) {
    AcquireSRWLockExclusive(&lock);
    block *v = own_grow(NULL, (in_table + 1) * sizeof *v);
    piece *late = own_grow(NULL, (held_n + 1) * sizeof *late);
    size_t n = 0, late_n = 0;
    for (uint32_t i = 1; i < piece_n; i++) {
        if (!pieces[i].p) continue;
        if (!pieces[i].freed) v[n++].q = pieces[i];
        else if (!still_gone(&pieces[i])) late[late_n++] = pieces[i];
    }
    qsort(v, n, sizeof *v, by_place);
    todo = own_grow(NULL, (n + 1) * sizeof *todo);
    for (size_t i = 0; i < n; i++)
        if (!v[i].q.made) v[i].reached = 1, todo[todo_n++] = i;
    reach_from_globals(v, n);
    size_t lost = 0;
    for (size_t i = 0; i < n; i++) {
        if (v[i].reached) continue;
        lost++;
        const uintptr_t *w = (const uintptr_t *)v[i].q.p;
        for (size_t k = 0; k < v[i].q.n / sizeof *w; k++) {
            block *b = holding(v, n, w[k]);
            if (b && b != &v[i]) b->inside = 1;
        }
    }
    ReleaseSRWLockExclusive(&lock);

    for (size_t i = 0; i < late_n; i++) report_late_write(&late[i]);
    for (size_t i = 0; i < n; i++) {
        const char *bad = damage(&v[i].q);
        if (bad) report(bad, v[i].q.n, (part[]){{"made in", v[i].q.made}}, 1);
    }

    /* One report for each place that loses pieces, and only for the outermost: a list, not each text in it. Pieces that
       only lead to each other have no outermost, so without any, all are shown. */
    size_t outer = 0;
    for (size_t i = 0; i < n; i++) outer += !v[i].reached && !v[i].inside;
    qsort(v, n, sizeof *v, by_stack);
    int shown = 0;
    for (size_t i = 0, next; i < n; i = next) {
        size_t count = 0, bytes = 0;
        for (next = i; next < n && v[next].q.made == v[i].q.made; next++)
            if (!v[next].reached && (!v[next].inside || !outer)) count++, bytes += v[next].q.n;
        if (!count) continue;
        ck_text t = {0}, steps = {0};
        bool ours = add_stack(&steps, v[i].q.made);
        if (!ours) lost -= count;
        if (ours && shown < MOST_REPORTS) {
            ck_addf(&t, "memory: %llu piece%s never freed, %llu bytes, made in\n", (unsigned long long)count, count == 1 ? "" : "s", (unsigned long long)bytes);
            ck_addn(&t, ck_cstr(&steps), steps.len);
            fflush(stdout);
            fwrite(t.p, 1, t.len, stderr);
        }
        shown += ours;
        ck_text_free(&t);
        ck_text_free(&steps);
        if (shown > MOST_REPORTS) break;
    }
    if (!shown && !mistakes) return;
    if (shown) fprintf(stderr, "memory: never freed: %llu in all, with what is inside them\n", (unsigned long long)lost);
    if (mistakes) fprintf(stderr, "memory: other mistakes: %ld\n", mistakes);
    fflush(NULL);
    _exit(EXIT_CODE); /* atexit functions registered later have already run */
}

__attribute__((constructor(101))) static void begin(void) {
    AcquireSRWLockExclusive(&lock);
    for (uint32_t i = 1; i < piece_n; i++)
        pieces[i].made = 0; /* its own business, if it never frees them */
    ReleaseSRWLockExclusive(&lock);
    atexit(at_the_end);
}
