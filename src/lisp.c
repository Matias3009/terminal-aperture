/* lisp.c - a tiny, sandboxed Lisp (see lisp.h) */
#ifndef _DEFAULT_SOURCE
#define _DEFAULT_SOURCE
#endif
#include "lisp.h"

#include <ctype.h>
#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

/* ---- memory ----------------------------------------------------------------- */

struct LChunk { LChunk *next; size_t used, cap; max_align_t data[]; };

void *la_alloc(LArena *a, size_t n) {
    n = (n + sizeof(max_align_t) - 1) / sizeof(max_align_t) * sizeof(max_align_t);
    if (!a->head || a->head->used + n > a->head->cap) {
        size_t cap = n > 16384 ? n : 16384;
        LChunk *c = malloc(sizeof *c + cap);
        if (!c) { fputs("aperture: out of memory\n", stderr); exit(1); }
        c->next = a->head;
        c->used = 0;
        c->cap = cap;
        a->head = c;
    }
    void *p = (char *)a->head->data + a->head->used;
    a->head->used += n;
    return p;
}

void la_free(LArena *a) {
    while (a->head) { LChunk *n = a->head->next; free(a->head); a->head = n; }
}

static LCell T_CELL = { L_SYM, 0, "t", NULL, NULL };
LCell *const L_T = &T_CELL;

static LCell *cell(LArena *a, int t) {
    LCell *c = la_alloc(a, sizeof *c);
    memset(c, 0, sizeof *c);
    c->t = (unsigned char)t;
    return c;
}
static char *dup(LArena *a, const char *s, size_t n) {
    char *d = la_alloc(a, n + 1);
    memcpy(d, s, n);
    d[n] = 0;
    return d;
}
LCell *l_num(LArena *a, double v) { LCell *c = cell(a, L_NUM); c->num = v; return c; }
LCell *l_str(LArena *a, const char *s) { LCell *c = cell(a, L_STR); c->s = dup(a, s, strlen(s)); return c; }
LCell *l_sym(LArena *a, const char *s) { LCell *c = cell(a, L_SYM); c->s = dup(a, s, strlen(s)); return c; }
LCell *l_cons(LArena *a, LCell *car, LCell *cdr) { LCell *c = cell(a, L_CONS); c->car = car; c->cdr = cdr; return c; }

LCell *l_list(LArena *a, int n, ...) {
    LCell *items[32];
    va_list ap;
    va_start(ap, n);
    for (int i = 0; i < n && i < 32; i++) items[i] = va_arg(ap, LCell *);
    va_end(ap);
    LCell *r = NULL;
    for (int i = (n < 32 ? n : 32) - 1; i >= 0; i--) r = l_cons(a, items[i], r);
    return r;
}

int l_is_nil(const LCell *c) { return !c || c->t == L_NIL; }
int l_len(const LCell *l) { int n = 0; for (; l && l->t == L_CONS; l = l->cdr) n++; return n; }
LCell *l_nth(const LCell *l, int i) {
    for (; l && l->t == L_CONS; l = l->cdr) if (i-- == 0) return l->car;
    return NULL;
}
int l_sym_is(const LCell *c, const char *name) { return c && c->t == L_SYM && !strcmp(c->s, name); }

LCell *l_copy(LArena *a, const LCell *c) {
    if (!c) return NULL;
    switch (c->t) {
    case L_NUM: return l_num(a, c->num);
    case L_STR: return l_str(a, c->s);
    case L_SYM: return c == L_T ? L_T : l_sym(a, c->s);
    case L_CONS: return l_cons(a, l_copy(a, c->car), l_copy(a, c->cdr));
    default: return NULL;
    }
}

int l_equal(const LCell *x, const LCell *y) {
    if (l_is_nil(x) || l_is_nil(y)) return l_is_nil(x) && l_is_nil(y);
    if (x->t != y->t) return 0;
    switch (x->t) {
    case L_NUM: return x->num == y->num;
    case L_STR: case L_SYM: return !strcmp(x->s, y->s);
    case L_CONS: return l_equal(x->car, y->car) && l_equal(x->cdr, y->cdr);
    default: return 0;
    }
}

/* ---- reading ------------------------------------------------------------------ */

typedef struct { const char *p; LArena *a; const char *err; int depth; } Reader;

static void skip_ws(Reader *r) {
    for (;;) {
        while (isspace((unsigned char)*r->p)) r->p++;
        if (*r->p == ';') { while (*r->p && *r->p != '\n') r->p++; continue; }
        return;
    }
}

static LCell *read_form(Reader *r);

static LCell *read_list(Reader *r) {
    LCell *head = NULL, **tail = &head;
    for (;;) {
        skip_ws(r);
        if (!*r->p) { r->err = "a list is not closed"; return NULL; }
        if (*r->p == ')') { r->p++; return head; }
        LCell *x = read_form(r);
        if (r->err) return NULL;
        *tail = l_cons(r->a, x, NULL);
        tail = &(*tail)->cdr;
    }
}

static LCell *read_form(Reader *r) {
    skip_ws(r);
    if (++r->depth > 200) { r->err = "nested too deeply"; return NULL; }
    LCell *x = NULL;
    char ch = *r->p;
    if (!ch) r->err = "unexpected end";
    else if (ch == '(') { r->p++; x = read_list(r); }
    else if (ch == ')') r->err = "unexpected )";
    else if (ch == '\'') { r->p++; LCell *q = read_form(r); x = l_list(r->a, 2, l_sym(r->a, "quote"), q); }
    else if (ch == '"') {
        r->p++;
        char buf[2048];
        size_t n = 0;
        while (*r->p && *r->p != '"') {
            char c = *r->p++;
            if (c == '\\' && *r->p) { c = *r->p++; if (c == 'n') c = '\n'; else if (c == 't') c = '\t'; }
            if (n < sizeof buf - 1) buf[n++] = c;
        }
        if (*r->p != '"') r->err = "a string is not closed";
        else r->p++;
        buf[n] = 0;
        x = l_str(r->a, buf);
    } else {
        const char *s = r->p;
        while (*r->p && !isspace((unsigned char)*r->p) && *r->p != '(' && *r->p != ')' && *r->p != '"' && *r->p != ';') r->p++;
        size_t n = (size_t)(r->p - s);
        char tok[256];
        snprintf(tok, sizeof tok, "%.*s", (int)(n < 255 ? n : 255), s);
        char *end;
        double v = strtod(tok, &end);
        if (*tok && !*end && (isdigit((unsigned char)tok[0]) || ((tok[0] == '-' || tok[0] == '.') && tok[1]))) x = l_num(r->a, v);
        else if (!strcmp(tok, "nil")) x = NULL;
        else if (!strcmp(tok, "t")) x = L_T;
        else x = l_sym(r->a, tok);
    }
    r->depth--;
    return x;
}

LCell *l_read_all(LArena *a, const char *text, const char **err) {
    Reader r = { text, a, NULL, 0 };
    LCell *head = NULL, **tail = &head;
    for (;;) {
        skip_ws(&r);
        if (!*r.p) break;
        LCell *x = read_form(&r);
        if (r.err) { *err = r.err; return NULL; }
        *tail = l_cons(a, x, NULL);
        tail = &(*tail)->cdr;
    }
    *err = NULL;
    return head;
}

/* ---- printing ------------------------------------------------------------------ */

typedef struct { char *o; size_t cap, n; } Out;
static void put(Out *w, const char *s, size_t k) {
    for (size_t i = 0; i < k; i++) { if (w->n + 1 < w->cap) w->o[w->n] = s[i]; w->n++; }
}

static void print_to(Out *w, const LCell *c) {
    char tmp[64];
    if (l_is_nil(c)) { put(w, "nil", 3); return; }
    switch (c->t) {
    case L_NUM:
        if (c->num == floor(c->num) && fabs(c->num) < 1e15) snprintf(tmp, sizeof tmp, "%.0f", c->num);
        else snprintf(tmp, sizeof tmp, "%.3g", c->num);
        put(w, tmp, strlen(tmp));
        break;
    case L_STR:
        put(w, "\"", 1);
        for (const char *p = c->s; *p; p++) {
            if (*p == '"' || *p == '\\') put(w, "\\", 1);
            if (*p == '\n') { put(w, "\\n", 2); continue; }
            put(w, p, 1);
        }
        put(w, "\"", 1);
        break;
    case L_SYM: put(w, c->s, strlen(c->s)); break;
    case L_CONS:
        if (l_sym_is(c->car, "quote") && l_len(c) == 2) { put(w, "'", 1); print_to(w, c->cdr->car); break; }
        put(w, "(", 1);
        for (const LCell *p = c; p && p->t == L_CONS; p = p->cdr) {
            print_to(w, p->car);
            if (p->cdr && p->cdr->t == L_CONS) put(w, " ", 1);
        }
        put(w, ")", 1);
        break;
    }
}

size_t l_print(const LCell *c, char *out, size_t cap) {
    Out w = { out, cap, 0 };
    print_to(&w, c);
    if (cap) out[w.n < cap ? w.n : cap - 1] = 0;
    return w.n;
}

/* ---- evaluation ------------------------------------------------------------------ */

int l_truthy(const LCell *c) { return !l_is_nil(c); }

static LCell *fail(LEnv *e, const char *why) { if (!e->error) e->error = why; return NULL; }
static double num(LEnv *e, LCell *c) {
    if (c && c->t == L_NUM) return c->num;
    fail(e, "a number was expected");
    return 0;
}
static const char *str(LCell *c) {
    if (c && (c->t == L_STR || c->t == L_SYM)) return c->s;
    return "";
}

static int contains_ci(const char *h, const char *n) {
    size_t k = strlen(n);
    if (!k) return 1;
    for (; *h; h++) if (!strncasecmp(h, n, k)) return 1;
    return 0;
}

LCell *l_eval(LCell *x, LEnv *e) {
    if (e->error) return NULL;
    if (--e->steps < 0) return fail(e, "out of steps");
    if (l_is_nil(x) || x->t == L_NUM || x->t == L_STR) return x;
    if (x->t == L_SYM) {
        if (x == L_T || x->s[0] == ':') return x;            /* t and keywords stand for themselves */
        LCell *v = e->var ? e->var(e->user, x->s, e->scratch) : NULL;
        if (!v && strcmp(x->s, "nil")) {
            static const char *const KNOWN_NIL[] = { "output", "repeat", NULL };
            for (int i = 0; KNOWN_NIL[i]; i++) if (!strcmp(x->s, KNOWN_NIL[i])) return NULL;
        }
        return v;
    }
    LCell *op = x->car;
    LCell *args = x->cdr;
    if (!op || op->t != L_SYM) return fail(e, "the head of a form must be a name");
    const char *f = op->s;
    int n = l_len(args);

    /* special forms */
    if (!strcmp(f, "quote")) return args ? args->car : NULL;
    if (!strcmp(f, "if")) {
        LCell *c = l_eval(l_nth(args, 0), e);
        return l_eval(l_nth(args, l_truthy(c) ? 1 : 2), e);
    }
    if (!strcmp(f, "cond")) {
        for (LCell *p = args; p; p = p->cdr) {
            LCell *clause = p->car;
            if (l_truthy(l_eval(l_nth(clause, 0), e))) return l_eval(l_nth(clause, 1), e);
        }
        return NULL;
    }
    if (!strcmp(f, "and")) {
        LCell *v = L_T;
        for (LCell *p = args; p; p = p->cdr) if (!l_truthy(v = l_eval(p->car, e))) return NULL;
        return v;
    }
    if (!strcmp(f, "or")) {
        for (LCell *p = args; p; p = p->cdr) { LCell *v = l_eval(p->car, e); if (l_truthy(v)) return v; }
        return NULL;
    }

    /* functions: arguments first */
    LCell *v[8] = { 0 };
    int k = 0;
    for (LCell *p = args; p && k < 8; p = p->cdr) v[k++] = l_eval(p->car, e);
    if (e->error) return NULL;
    LArena *a = e->scratch;

    if (!strcmp(f, "not")) return l_truthy(v[0]) ? NULL : L_T;
    if (!strcmp(f, "+") || !strcmp(f, "*") || !strcmp(f, "-") || !strcmp(f, "/") || !strcmp(f, "min") || !strcmp(f, "max")) {
        if (!k) return l_num(a, !strcmp(f, "*") ? 1 : 0);
        double r = num(e, v[0]);
        if (k == 1 && !strcmp(f, "-")) r = -r;
        for (int i = 1; i < k; i++) {
            double y = num(e, v[i]);
            switch (f[0]) {
            case '+': r += y; break;
            case '*': r *= y; break;
            case '-': r -= y; break;
            case '/': r = y != 0 ? r / y : 0; break;
            default: r = f[1] == 'i' ? fmin(r, y) : fmax(r, y);
            }
        }
        return e->error ? NULL : l_num(a, r);
    }
    if (!strcmp(f, "<") || !strcmp(f, ">") || !strcmp(f, "<=") || !strcmp(f, ">=") || !strcmp(f, "=")) {
        if (k < 2) return fail(e, "a comparison needs two values");
        double x0 = num(e, v[0]), x1 = num(e, v[1]);
        if (e->error) return NULL;
        int r = !strcmp(f, "<") ? x0 < x1 : !strcmp(f, ">") ? x0 > x1 : !strcmp(f, "<=") ? x0 <= x1 :
                !strcmp(f, ">=") ? x0 >= x1 : x0 == x1;
        return r ? L_T : NULL;
    }
    if (!strcmp(f, "eq") || !strcmp(f, "equal")) return l_equal(v[0], v[1]) ? L_T : NULL;
    if (!strcmp(f, "contains")) return n >= 2 && contains_ci(str(v[0]), str(v[1])) ? L_T : NULL;
    if (!strcmp(f, "starts-with")) return n >= 2 && !strncasecmp(str(v[0]), str(v[1]), strlen(str(v[1]))) ? L_T : NULL;
    if (!strcmp(f, "length")) return l_num(a, v[0] && v[0]->t == L_CONS ? l_len(v[0]) : (double)strlen(str(v[0])));
    if (!strcmp(f, "concat")) {
        char buf[1024] = "";
        size_t o = 0;
        for (int i = 0; i < k; i++) {
            char t[512];
            if (v[i] && v[i]->t == L_NUM) l_print(v[i], t, sizeof t);
            else snprintf(t, sizeof t, "%s", str(v[i]));
            o += (size_t)snprintf(buf + o, o < sizeof buf ? sizeof buf - o : 0, "%s", t);
            if (o >= sizeof buf) break;
        }
        return l_str(a, buf);
    }
    return fail(e, "unknown function");
}
