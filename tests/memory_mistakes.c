/* Makes the memory mistake named by its argument, for t_ckmemcheck.c. Built only with CKIT_CHECK_MEMORY. */
#include <direct.h>
#include <process.h>
#include <stdlib.h>
#include <string.h>
#include <windows.h>

#include "base.h"

#define AWAY __attribute__((noinline))

static char *global;
static struct node { struct node *next; char *text; } *global_list;
static _Thread_local int per_thread;

AWAY static char *make_piece(size_t n) { return malloc(n); }
AWAY static void let_go(char *p) { free(p); }
AWAY static void hide(void *p) { __asm__ volatile("" : : "r"(p) : "memory"); }

AWAY static struct node *make_list(int n) {
    struct node *first = NULL;
    for (int i = 0; i < n; i++) {
        struct node *e = ck_alloc(sizeof *e);
        *e = (struct node){first, ck_strdup("text")};
        first = e;
    }
    return first;
}

static unsigned __stdcall other(void *p) {
    per_thread = 1;
    free(p);
    for (int i = 0; i < 20000; i++) {
        char *a = malloc((size_t)(i % 100)), *b = ck_strdup("x");
        a = realloc(a, 200);
        free(b), free(a);
    }
    return 0;
}

static void fine(void) {
    free(NULL);
    free(malloc(0));
    char *p = strdup("a"), *q = _strdup("b");
    wchar_t *w = wcsdup(L"c"), *v = _wcsdup(L"d");
    p = realloc(p, 5000), strcpy(p + 4000, q);
    free(p), free(q), free(w), free(v);
    free(_getcwd(NULL, 0)); /* made inside Windows' C library */
    p = calloc(1000, 3);
    for (int i = 0; i < 3000; i++)
        if (p[i]) exit(1);
    free(p);
    if (malloc(SIZE_MAX - 3) || calloc(SIZE_MAX, 2)) exit(1);
    ck_arena a = {0};
    for (int k = 0; k < 3; k++) {
        for (size_t i = 0; i < 500; i++) memset(ck_arena_alloc(&a, i), 1, i);
        ck_arena_reset(&a);
    }
    ck_arena_free(&a);
    global = malloc(10);        /* kept to the end on purpose */
    global_list = make_list(5); /* also what it leads to */
    per_thread = 1;
    HANDLE t[8];
    for (int i = 0; i < 8; i++) t[i] = (HANDLE)_beginthreadex(NULL, 0, other, malloc(100), 0, NULL);
    for (int i = 0; i < 8; i++) WaitForSingleObject(t[i], INFINITE), CloseHandle(t[i]);
    for (int i = 0; i < 300000; i++) free(malloc(50)); /* more than are kept back */
    for (int i = 0; i < 20; i++) free(malloc(10 << 20));
}

int main(int n, char **arg) {
    const char *what = n > 1 ? arg[1] : "";
    char *p;
    if (!strcmp(what, "fine")) fine();
    if (!strcmp(what, "lost")) for (int i = 0; i < 3; i++) hide(make_piece(24));
    if (!strcmp(what, "lost list")) hide(make_list(4));
    if (!strcmp(what, "lost ring")) {
        struct node *l = make_list(2);
        l->next->next = l;
        hide(l);
        l = NULL;
    }
    if (!strcmp(what, "twice")) p = make_piece(30), let_go(p), hide(p), let_go(p);
    if (!strcmp(what, "past")) p = make_piece(30), hide(p), p[30] = 0, let_go(p);
    if (!strcmp(what, "past and kept")) global = make_piece(30), hide(global), global[33] = 0;
    if (!strcmp(what, "before")) p = make_piece(30), hide(p), p[-1] = 0, let_go(p);
    if (!strcmp(what, "late")) p = make_piece(30), let_go(p), hide(p), p[5] = 0, hide(p);
    if (!strcmp(what, "late, long ago")) {
        p = make_piece(30), let_go(p), hide(p), p[5] = 0, hide(p);
        for (int i = 0; i < 250000; i++) free(malloc(1));
    }
    if (!strcmp(what, "inside")) global = make_piece(30), let_go(global + 4);
    if (!strcmp(what, "wild")) p = (char *)&global_list, hide(p), let_go(p);
    if (!strcmp(what, "arena")) {
        ck_arena a = {0};
        p = ck_arena_alloc(&a, 5);
        hide(p), p[5] = 1;
        ck_arena_free(&a);
    }
    if (!strcmp(what, "old after realloc")) {
        p = make_piece(30);
        global = realloc(p, 31);
        hide(p), p[0] = 1, hide(p);
    }
    if (!strcmp(what, "new is not zero")) return p = make_piece(8), hide(p), !((unsigned char)p[0] == 0xCD && (unsigned char)p[7] == 0xCD);
    if (!strcmp(what, "many")) for (int i = 0; i < 50; i++) p = make_piece(8), let_go(p), hide(p), let_go(p);
    return 0;
}
