/* lisp.h - a tiny, sandboxed Lisp for GLaDOS's self-written rules (see mind.h).
 *
 * Values: nil, numbers, strings, symbols (keywords start with ':'), and lists. It reads and
 * prints s-expressions and evaluates the small expression language her rules are made of:
 *   quote ' if cond and or not  + - * /  < > <= >= =  eq equal  contains starts-with
 *   length concat min max
 * plus the variables the host gives it (event, cmd, word, output...). It cannot touch files,
 * run programs or loop forever: every evaluation has a step budget. Memory comes from arenas:
 * a rule's code lives in one, the temporaries of an evaluation in another that is emptied
 * after each use. */
#ifndef APERTURE_LISP_H
#define APERTURE_LISP_H

#include <stddef.h>

enum { L_NIL, L_NUM, L_STR, L_SYM, L_CONS };

typedef struct LCell {
    unsigned char t;
    double num;
    const char *s;               /* string or symbol name */
    struct LCell *car, *cdr;
} LCell;

typedef struct LChunk LChunk;
typedef struct { LChunk *head; } LArena;

void *la_alloc(LArena *a, size_t n);
void la_free(LArena *a);                 /* everything in it */

LCell *l_num(LArena *a, double v);
LCell *l_str(LArena *a, const char *s);
LCell *l_sym(LArena *a, const char *s);
LCell *l_cons(LArena *a, LCell *car, LCell *cdr);
LCell *l_list(LArena *a, int n, ...);    /* n cells */
extern LCell *const L_T;                 /* the symbol t */

int l_is_nil(const LCell *c);
int l_len(const LCell *list);
LCell *l_nth(const LCell *list, int i);
int l_sym_is(const LCell *c, const char *name);
LCell *l_copy(LArena *a, const LCell *c); /* deep copy into a */
int l_equal(const LCell *x, const LCell *y);

/* read every top-level form of text into a list (NULL and *err set on a syntax error) */
LCell *l_read_all(LArena *a, const char *text, const char **err);

/* print as s-expression text; returns the length (like snprintf, truncated to cap) */
size_t l_print(const LCell *c, char *out, size_t cap);

typedef struct {
    LCell *(*var)(void *user, const char *name, LArena *scratch);   /* NULL: unbound */
    void *user;
    LArena *scratch;             /* where results and temporaries go */
    int steps;                   /* budget left; the evaluation stops at 0 */
    const char *error;           /* set when it failed */
} LEnv;

LCell *l_eval(LCell *e, LEnv *env);
int l_truthy(const LCell *c);

#endif
