/* reference.c - documentation lookups for chatglad (see reference.h). */
#define _POSIX_C_SOURCE 200809L
#include "reference.h"
#include "linuxdoc.h"

#include <ctype.h>
#include <dirent.h>
#include <fcntl.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>

/* memmem, which not every libc declares by default */
static const char *find_mem(const char *h, size_t hn, const char *n, size_t nn) {
    if (nn == 0) return h;
    for (size_t i = 0; i + nn <= hn; i++) if (h[i] == n[0] && !memcmp(h + i, n, nn)) return h + i;
    return NULL;
}

typedef struct {
    const char *path, *title, *text;
    size_t path_len, title_len, text_len;
    int cpp;                    /* page of the C++ half */
} Page;

typedef struct { char *name; int page, from_title; } Name;   /* normalised name -> page */

static Page *pages;
static int npages;
static Name *names;
static int nnames, names_cap;

/* ---- names --------------------------------------------------------------- */

/* "std::vector<T,Allocator>::push_back()" -> "vector::push_back"; lower case */
static void norm(const char *s, size_t n, char *out, size_t cap) {
    size_t o = 0;
    int angle = 0;
    for (size_t i = 0; i < n && o + 1 < cap; i++) {
        char ch = s[i];
        if (ch == '<') { angle++; continue; }
        if (ch == '>') { if (angle) angle--; continue; }
        if (angle) continue;
        if (ch == '(') break;                           /* "fork(2)", "f()" */
        if (!strncmp(s + i, "std::", 5) && (i == 0 || !isalnum((unsigned char)s[i - 1]))) { i += 4; continue; }
        if (ch == '.' || (ch == '-' && i + 1 < n && s[i + 1] == '>')) {   /* v.push_back, p->get */
            if (ch == '-') i++;
            if (o + 3 < cap) { out[o++] = ':'; out[o++] = ':'; }
            continue;
        }
        if (ch == ' ' || ch == '\t') {
            /* "vector push_back" -> "vector::push_back", but keep "for loop" */
            if (o && i + 1 < n && (isalnum((unsigned char)s[i + 1]) || s[i + 1] == '_')) {
                if (o + 1 < cap) out[o++] = ' ';
            }
            continue;
        }
        out[o++] = (char)tolower((unsigned char)ch);
    }
    while (o && (out[o - 1] == ' ' || out[o - 1] == ':')) o--;
    out[o] = 0;
}

static void add_name(const char *s, size_t n, int page, int from_title) {
    char buf[160];
    norm(s, n, buf, sizeof buf);
    if (!buf[0]) return;
    if (nnames == names_cap) {
        names_cap = names_cap ? names_cap * 2 : 8192;
        Name *p = realloc(names, (size_t)names_cap * sizeof *names);
        if (!p) return;
        names = p;
    }
    names[nnames].name = strdup(buf);
    names[nnames].page = page;
    names[nnames].from_title = from_title;
    if (names[nnames].name) nnames++;
}

int ref_open(const char *path) {
    if (!path) return 0;
    int fd = open(path, O_RDONLY);
    if (fd < 0) return 0;
    struct stat st;
    if (fstat(fd, &st) < 0 || st.st_size == 0) { close(fd); return 0; }
    size_t size = (size_t)st.st_size;
    const char *data = mmap(NULL, size, PROT_READ, MAP_PRIVATE, fd, 0);   /* file-backed: costs no RAM of its own */
    close(fd);
    if (data == MAP_FAILED) return 0;

    int cap = 0;
    const char *p = data, *end = data + size;
    while (p < end) {
        const char *rec = memchr(p, '\x1e', (size_t)(end - p));
        if (!rec) break;
        const char *tab = memchr(rec, '\t', (size_t)(end - rec));
        const char *nl = tab ? memchr(tab, '\n', (size_t)(end - tab)) : NULL;
        if (!tab || !nl) break;
        const char *next = memchr(nl, '\x1e', (size_t)(end - nl));
        if (!next) next = end;
        if (npages == cap) {
            cap = cap ? cap * 2 : 8192;
            Page *np = realloc(pages, (size_t)cap * sizeof *pages);
            if (!np) break;
            pages = np;
        }
        Page *pg = &pages[npages];
        pg->path = rec + 1;
        pg->path_len = (size_t)(tab - rec - 1);
        pg->title = tab + 1;
        pg->title_len = (size_t)(nl - tab - 1);
        pg->text = nl + 1;
        pg->text_len = (size_t)(next - nl - 1);
        pg->cpp = !strncmp(pg->path, "cpp", 3);
        /* every name in the title ("memcpy, memcpy_s"), and the file name */
        const char *t = pg->title, *te = pg->title + pg->title_len;
        int angle = 0;
        const char *start = t;
        for (const char *q = t; q <= te; q++) {
            if (q < te && *q == '<') angle++;
            else if (q < te && *q == '>' && angle) angle--;
            if (q == te || (*q == ',' && !angle)) {
                while (start < q && *start == ' ') start++;
                add_name(start, (size_t)(q - start), npages, 1);
                start = q + 1;
            }
        }
        const char *base = pg->path + pg->path_len;
        while (base > pg->path && base[-1] != '/') base--;
        add_name(base, (size_t)(pg->path + pg->path_len - base), npages, 0);
        npages++;
        p = next;
    }
    return npages;
}

/* ---- scoring --------------------------------------------------------------- */

static const char *last_part(const char *s) {
    const char *p = s, *r = s;
    while ((p = strstr(p, "::"))) { p += 2; r = p; }
    return r;
}

/* best page for a normalised query; *score gets its score (0 = none) */
static int best_page(const char *q, int lang, int *score, int *others, int nothers) {
    int best = -1, bs = 0;
    int qlen = (int)strlen(q);
    int has_scope = strstr(q, "::") != NULL;
    int *scores = calloc((size_t)npages, sizeof *scores);
    if (!scores) { *score = 0; return -1; }
    for (int i = 0; i < nnames; i++) {
        const char *n = names[i].name;
        int s = 0;
        if (!strcmp(n, q)) s = 100;
        else if (!has_scope && !strcmp(last_part(n), q)) s = 70;
        else if (has_scope && strlen(n) > (size_t)qlen && !strcmp(n + strlen(n) - qlen, q) &&
                 n[strlen(n) - qlen - 1] == ':') s = 80;          /* "vector::push_back" in "x::vector::push_back" */
        else if (qlen >= 4 && strstr(n, q)) s = 30 - (int)(strlen(n) - (size_t)qlen) / 4;
        if (s <= 0) continue;
        const Page *pg = &pages[names[i].page];
        if (lang == 'p' && pg->cpp) s += 4;
        if (lang == 'c' && !pg->cpp) s += 4;
        if (!lang && !pg->cpp) s += 1;                          /* plain names: the C page is shorter */
        if (find_mem(pg->path, pg->path_len, "/vector/", 8) || find_mem(pg->path, pg->path_len, "/basic_string/", 14)) s += 2;
        if (s > scores[names[i].page]) scores[names[i].page] = s;
    }
    for (int i = 0; i < npages; i++)
        if (scores[i] > bs || (scores[i] == bs && bs && pages[i].path_len < pages[best].path_len)) { bs = scores[i]; best = i; }
    /* runners-up, for "other pages" */
    for (int k = 0; k < nothers; k++) {
        int o = -1, os = 0;
        for (int i = 0; i < npages; i++) {
            if (i == best || scores[i] < 60) continue;
            int used = 0;
            for (int j = 0; j < k; j++) if (others[j] == i) used = 1;
            if (!used && scores[i] > os) { os = scores[i]; o = i; }
        }
        others[k] = o;
    }
    free(scores);
    *score = bs;
    return best;
}

/* ---- excerpts ------------------------------------------------------------- */

typedef struct { char *s; size_t n, cap; } Buf;

static void add(Buf *b, const char *s, size_t n) {
    if (b->n + n + 1 > b->cap) {
        size_t cap = (b->cap + n + 1) * 2;
        char *p = realloc(b->s, cap);
        if (!p) return;
        b->s = p;
        b->cap = cap;
    }
    memcpy(b->s + b->n, s, n);
    b->n += n;
    b->s[b->n] = 0;
}

static void adds(Buf *b, const char *s) { add(b, s, strlen(s)); }

/* end of the last whole line within n bytes */
static size_t line_cut(const char *s, size_t n) {
    for (size_t i = n; i > n / 2; i--) if (s[i - 1] == '\n') return i;
    while (n && ((unsigned char)s[n] & 0xc0) == 0x80) n--;
    return n;
}

/* the start of the text, plus its example section when there is room */
static void excerpt(Buf *b, const char *text, size_t len, size_t max) {
    if (len <= max) { add(b, text, len); return; }
    const char *ex = NULL;
    ex = find_mem(text, len, "== Example", 10);
    size_t ex_len = ex ? (size_t)(text + len - ex) : 0;
    size_t head = ex ? max * 7 / 10 : max;
    if (ex && ex_len < max - head) head = max - ex_len;
    if (ex && (size_t)(ex - text) <= head) { add(b, text, line_cut(text, max)); return; }
    add(b, text, line_cut(text, head));
    adds(b, "\n[...]\n");
    if (ex) add(b, ex, line_cut(ex, ex_len < max - head ? ex_len : max - head));
}

/* ---- man pages -------------------------------------------------------------- */

static int safe_name(const char *s) {
    if (!*s || *s == '-') return 0;
    for (; *s; s++) if (!isalnum((unsigned char)*s) && !strchr("_.+-", *s)) return 0;
    return 1;
}

static char *man_page(const char *name, const char *section, size_t max, char *label, size_t label_cap) {
    char cmd[256];
    snprintf(cmd, sizeof cmd, "{ MANWIDTH=80 GROFF_NO_SGR=1 man -P cat %s %s; } 2>/dev/null </dev/null",
             section ? section : "", name);
    FILE *f = popen(cmd, "r");
    if (!f) return NULL;
    Buf raw = { 0 };
    char chunk[4096];
    size_t n;
    while ((n = fread(chunk, 1, sizeof chunk, f)) > 0) if (raw.n < 256 * 1024) add(&raw, chunk, n);
    pclose(f);
    /* a real page starts with its name and section, "FORK(2) ..." */
    const char *first = raw.s;
    while (raw.s && (*first == '\n' || *first == ' ')) first++;
    size_t nl = strlen(name);
    if (raw.n < 40 || strncasecmp(first, name, nl) || first[nl] != '(') { free(raw.s); return NULL; }
    /* undo overstrike (x\bx, _\bx) and drop colour codes */
    size_t o = 0;
    for (size_t i = 0; i < raw.n; i++) {
        if (raw.s[i] == '\b') { if (o) o--; continue; }
        if (raw.s[i] == 0x1b) { while (i < raw.n && !isalpha((unsigned char)raw.s[i])) i++; continue; }
        raw.s[o++] = raw.s[i];
    }
    raw.n = o;
    raw.s[o] = 0;
    Buf b = { 0 };
    char sec[16] = "";
    if (section) snprintf(sec, sizeof sec, "(%s)", section);
    /* the first line names the real section: "FORK(2)   Linux Programmer's Manual" */
    const char *lp = strchr(raw.s, '('), *rp = lp ? strchr(lp, ')') : NULL;
    if (lp && rp && rp - lp < 6 && memchr(raw.s, '\n', (size_t)(lp - raw.s)) == NULL)
        snprintf(sec, sizeof sec, "%.*s", (int)(rp - lp + 1), lp);
    char head[200];
    snprintf(head, sizeof head, "Source: the man page %s%s on this computer\n", name, sec);
    adds(&b, head);
    size_t keep = raw.n > max ? line_cut(raw.s, max) : raw.n;
    add(&b, raw.s, keep);
    if (keep < raw.n) adds(&b, "\n[...]\n");
    snprintf(label, label_cap, "man page %s%s", name, sec);
    free(raw.s);
    return b.s;
}

/* ---- the subject's notes ---------------------------------------------------- */

static char *user_doc(const char *q, size_t max, char *label, size_t label_cap) {
    char dir[PATH_MAX];
    const char *xdg = getenv("XDG_CONFIG_HOME"), *home = getenv("HOME");
    if (xdg && *xdg) snprintf(dir, sizeof dir, "%s/aperture/docs", xdg);
    else if (home && *home) snprintf(dir, sizeof dir, "%s/.config/aperture/docs", home);
    else return NULL;
    DIR *d = opendir(dir);
    if (!d) return NULL;
    struct dirent *e;
    char found[NAME_MAX + 1] = "";
    while ((e = readdir(d))) {
        if (e->d_name[0] == '.') continue;
        char stem[NAME_MAX + 1];
        snprintf(stem, sizeof stem, "%s", e->d_name);
        char *dot = strrchr(stem, '.');
        if (dot && dot != stem) *dot = 0;
        for (char *p = stem; *p; p++) *p = (char)tolower((unsigned char)*p);
        if (!strcmp(stem, q)) { snprintf(found, sizeof found, "%s", e->d_name); break; }
    }
    closedir(d);
    if (!found[0]) return NULL;
    char path[PATH_MAX + NAME_MAX + 2];
    snprintf(path, sizeof path, "%s/%s", dir, found);
    FILE *f = fopen(path, "r");
    if (!f) return NULL;
    Buf b = { 0 };
    char head[NAME_MAX + 64];
    snprintf(head, sizeof head, "Source: the subject's notes, %s\n", found);
    adds(&b, head);
    char *text = malloc(max + 1);
    size_t n = text ? fread(text, 1, max, f) : 0;
    fclose(f);
    if (text) { add(&b, text, line_cut(text, n)); free(text); }
    snprintf(label, label_cap, "your notes: %s", found);
    return b.s;
}

/* ---- lookup -------------------------------------------------------------------- */

static char *cppref(int page, int score_others[4], size_t max, char *label, size_t label_cap) {
    const Page *pg = &pages[page];
    Buf b = { 0 };
    char head[512];
    snprintf(head, sizeof head, "Source: cppreference.com (%s), page \"%.*s\"\n",
             pg->cpp ? "C++" : "C", (int)pg->title_len, pg->title);
    adds(&b, head);
    excerpt(&b, pg->text, pg->text_len, max);
    int first = 1;
    for (int k = 0; k < 4; k++) {
        if (score_others[k] < 0) continue;
        const Page *o = &pages[score_others[k]];
        adds(&b, first ? "\nOther pages with that name: " : "; ");
        add(&b, o->title, o->title_len);
        first = 0;
    }
    if (!first) adds(&b, "\n");
    snprintf(label, label_cap, "cppreference: %.*s", (int)pg->title_len, pg->title);
    return b.s;
}

char *ref_lookup(const char *query, int lang, size_t max, char *label, size_t label_cap) {
    char q[160];
    while (*query == ' ') query++;
    if (!strncasecmp(query, "man ", 4)) query += 4;
    norm(query, strlen(query), q, sizeof q);
    if (!q[0]) return NULL;
    if (strstr(query, "std::")) lang = 'p';

    /* "fork(2)" asks for a man page section */
    char section[8] = "";
    const char *lp = strchr(query, '(');
    if (lp && isdigit((unsigned char)lp[1])) {
        size_t k = 0;
        for (const char *s = lp + 1; *s && *s != ')' && k < sizeof section - 1; s++)
            if (isalnum((unsigned char)*s)) section[k++] = *s;
        section[k] = 0;
    }

    char *r = user_doc(q, max, label, label_cap);
    if (r) return r;
    if (!strncasecmp(query, "linux:", 6) || !strncasecmp(query, "linux ", 6))
        if ((r = linux_lookup(query, 0, max, label, label_cap))) return r;

    int others[4] = { -1, -1, -1, -1 }, score = 0;
    int page = (!section[0] && npages) ? best_page(q, lang, &score, others, 4) : -1;
    if (score < 60 && npages && strchr(q, ' ')) {      /* "vector push_back" */
        char q2[160];
        size_t o = 0;
        for (const char *c = q; *c && o + 3 < sizeof q2; c++) {
            if (*c == ' ') { q2[o++] = ':'; q2[o++] = ':'; } else q2[o++] = *c;
        }
        q2[o] = 0;
        int others2[4] = { -1, -1, -1, -1 }, score2 = 0;
        int page2 = best_page(q2, lang, &score2, others2, 4);
        if (page2 >= 0 && score2 >= 60) return cppref(page2, others2, max, label, label_cap);
    }
    if (page >= 0 && score >= 60) return cppref(page, others, max, label, label_cap);
    if (!section[0] && (r = linux_lookup(query, 1, max, label, label_cap))) return r;   /* emerge, chmod 640 */

    char name[160];
    snprintf(name, sizeof name, "%s", q);
    char *sp = strchr(name, ' ');
    if (sp) *sp = 0;
    if (safe_name(name)) {
        if (section[0]) r = man_page(name, section, max, label, label_cap);
        else {
            r = man_page(name, "3", max, label, label_cap);
            if (!r) r = man_page(name, "2", max, label, label_cap);
            if (!r) r = man_page(name, NULL, max, label, label_cap);
        }
        if (r) return r;
    }
    if (!section[0] && (r = linux_lookup(query, 0, max, label, label_cap))) return r;   /* "disk space" */
    if (page >= 0 && score >= 20) {
        others[0] = others[1] = others[2] = others[3] = -1;
        return cppref(page, others, max, label, label_cap);
    }
    return NULL;
}

/* ---- automatic lookups ---------------------------------------------------------- */

/* ordinary words that are also library names: only looked up as std::x or x() */
static const char *COMMON[] = {
    "exit", "time", "free", "remove", "rename", "signal", "clock", "system", "string", "vector", "array",
    "list", "map", "set", "pair", "tuple", "function", "thread", "mutex", "any", "optional", "variant",
    "copy", "move", "find", "sort", "swap", "min", "max", "count", "fill", "size", "begin", "end", "data",
    "get", "error", "errno", "file", "stack", "queue", "deque", "bitset", "complex", "random", "regex",
    "chrono", "format", "print", "span", "ranges", "atomic", "memory", "iterator", "algorithm", "numeric",
    "limits", "locale", "new", "delete", "this", "class", "struct", "union", "enum", "static", "const",
    "volatile", "inline", "void", "char", "int", "long", "short", "float", "double", "bool", "true", "false",
    "if", "else", "for", "while", "do", "switch", "case", "default", "break", "continue", "return", "goto",
    "sizeof", "typedef", "auto", "register", "extern", "main", "abort", "assert", "include", "define",
    "path", "filesystem", "duration", "ratio", "hash", "less", "greater", "plus", "minus", "negate", "not",
    "and", "or", "xor", "ref", "bind", "invoke", "apply", "visit", "launder", "unreachable", "expected",
    "generator", "barrier", "latch", "rand", "exp", "log", "pow", "sqrt", "abs", "floor", "ceil", "round",
    "accumulate", "reduce", "transform", "merge", "partition", "rotate", "reverse", "unique", "replace",
    "search", "equal", "mismatch", "shuffle", "sample", "clamp", "lerp", "midpoint", "gcd", "lcm", "byte",
    "condition", "future", "promise", "async", "lock", "once", "call", "terminate", "exception", "type",
    "ios", "cin", "cout", "cerr", "endl", "flush", "ws", "boolalpha", "hex", "dec", "oct", "fixed",
    "raise", "remainder", "trunc", "puts", "gets", "what", "program", "reference", "value", "result",
    NULL,
};

static int common_word(const char *w) {
    for (int i = 0; COMMON[i]; i++) if (!strcmp(COMMON[i], w)) return 1;
    return 0;
}

/* q is the name of a library entry in a page title; c_only: a C page */
static int title_name(const char *q, int c_only) {
    for (int i = 0; i < nnames; i++)
        if (names[i].from_title && !strcmp(names[i].name, q)) {
            const Page *pg = &pages[names[i].page];
            if (!c_only) return 1;
            if (!pg->cpp && strncmp(pg->path, "c/language", 10) && strncmp(pg->path, "c/keyword", 9) &&
                strncmp(pg->path, "c/preprocessor", 14) && strncmp(pg->path, "c/comment", 9)) return 1;   /* library */
        }
    return 0;
}

/* does the message look like it is about code? (gates lookups of bare names) */
static int code_context(const char *msg) {
    static const char *marks[] = { "#include", ";", "{", "::", "->", "()", "error:", "compil", "code", "program",
                                   "function", "pointer", "struct", "header", "segfault", "undefined", "library",
                                   "c++", "C++", "cpp", "gcc", "clang", "g++", NULL };
    for (int i = 0; marks[i]; i++) if (strstr(msg, marks[i])) return 1;
    return 0;
}

static int code_queries(const char *msg, char out[][96], int max, int *lang) {
    int n = 0;
    *lang = 0;
    int code = code_context(msg);
    /* language hint from the wording */
    for (const char *p = msg; *p; p++) {
        if (!strncasecmp(p, "c++", 3) || !strncasecmp(p, "cpp", 3) || !strncmp(p, "std::", 5)) { *lang = 'p'; break; }
        if ((p == msg || !isalnum((unsigned char)p[-1])) && (*p == 'C' || *p == 'c') &&
            (p[1] == ' ' || p[1] == '?' || p[1] == '.' || p[1] == ',' || !p[1]) && (p == msg || p[-1] == ' ')) *lang = 'c';
    }
    const char *p = msg;
    while (*p && n < max) {
        if (!(isalpha((unsigned char)*p) || *p == '_') || (p > msg && (isalnum((unsigned char)p[-1]) || p[-1] == '_'))) { p++; continue; }
        const char *s = p;
        while (isalnum((unsigned char)*p) || *p == '_' || (p[0] == ':' && p[1] == ':' && (p += 1))) p++;
        size_t len = (size_t)(p - s);
        if (len < 3 || len > 80) continue;
        char word[96];
        snprintf(word, sizeof word, "%.*s", (int)len, s);
        int is_std = !strncmp(word, "std::", 5) && len > 5;
        int is_call = *p == '(';
        char q[160];
        norm(word, len, q, sizeof q);
        int take = 0;
        if (is_std || is_call) take = 1;
        else if (len >= 4 && !strstr(word, "::") && !common_word(q)) {
            int code_like = strchr(word, '_') || isdigit((unsigned char)word[len - 1]);
            if (title_name(q, 1)) take = 1;                            /* memcpy, strlen, printf */
            else if (code_like && (code || *lang || title_name(q, 0))) take = 1;   /* unique_ptr, pthread_create */
            else if ((code || *lang) && title_name(q, 0)) take = 1;    /* C++ names, in code questions */
        }
        if (!take) continue;
        if (is_std && !is_call && npages) {        /* "std::vector reserve" means std::vector::reserve */
            const char *nx = p;
            while (*nx == ' ') nx++;
            size_t nl = 0;
            while (isalnum((unsigned char)nx[nl]) || nx[nl] == '_') nl++;
            if (nl >= 3 && len + 2 + nl < sizeof word) {
                char longer[96], lq[160];
                snprintf(longer, sizeof longer, "%.60s::%.*s", word, (int)(nl > 30 ? 30 : nl), nx);
                norm(longer, strlen(longer), lq, sizeof lq);
                int sc = 0, oth[1] = { -1 };
                if (best_page(lq, 'p', &sc, oth, 0) >= 0 && sc >= 80) snprintf(word, sizeof word, "%s", longer);
            }
        }
        if (is_call && !is_std && common_word(q) && !*lang) continue;   /* print( in Python is not std::print */
        int dup = 0;
        for (int i = 0; i < n; i++) if (!strcmp(out[i], word)) dup = 1;
        if (dup) continue;
        snprintf(out[n++], 96, "%s", word);
    }
    return n;
}

int ref_auto_queries(const char *msg, char out[][96], int max, int *lang) {
    char code[8][96], lin[8][96];
    if (max > 8) max = 8;
    int nc = code_queries(msg, code, max, lang);
    int nl = linux_auto_queries(msg, lin, max);
    /* code questions read the C/C++ pages first, everything else the handbook */
    int code_first = code_context(msg) || *lang;
    int n = 0, ic = 0, il = 0, turn = code_first;
    while (n < max && (ic < nc || il < nl)) {        /* alternate, preferred list first */
        if ((turn && ic < nc) || il >= nl) snprintf(out[n++], 96, "%s", code[ic++]);
        else snprintf(out[n++], 96, "%s", lin[il++]);
        turn = !turn;
    }
    return n;
}
