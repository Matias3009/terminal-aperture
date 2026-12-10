/* filetools.c - file tools for chatglad's AI (see filetools.h). */
#define _XOPEN_SOURCE 700   /* POSIX 2008 plus realpath */
#include "filetools.h"

#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <limits.h>
#include <regex.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

typedef struct { char *s; size_t n, cap; } Str;

static void add(Str *b, const char *s, size_t n) {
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

static void adds(Str *b, const char *s) { add(b, s, strlen(s)); }

static void addf(Str *b, const char *fmt, ...) {
    char tmp[1024];
    va_list ap;
    va_start(ap, fmt);
    int n = vsnprintf(tmp, sizeof tmp, fmt, ap);
    va_end(ap);
    if (n > 0) add(b, tmp, (size_t)n < sizeof tmp ? (size_t)n : sizeof tmp - 1);
}

static char *errtext(const char *what, const char *path) {
    Str b = { 0 };
    addf(&b, "Error: %s %s: %s\n", what, path, strerror(errno));
    return b.s;
}

void ft_expand(const char *path, char *out, size_t cap) {
    const char *home = getenv("HOME");
    while (*path == ' ') path++;
    if (path[0] == '~' && (path[1] == '/' || !path[1]) && home) snprintf(out, cap, "%s%s", home, path + 1);
    else snprintf(out, cap, "%s", *path ? path : ".");
}

char *ft_load(const char *path, size_t *len) {
    char p[PATH_MAX];
    ft_expand(path, p, sizeof p);
    FILE *f = fopen(p, "rb");
    if (!f) return NULL;
    Str b = { 0 };
    char chunk[16384];
    size_t n;
    while ((n = fread(chunk, 1, sizeof chunk, f)) > 0) add(&b, chunk, n);
    int bad = ferror(f);
    fclose(f);
    if (bad) { free(b.s); return NULL; }
    if (!b.s) { b.s = calloc(1, 1); b.n = 0; }
    if (len) *len = b.n;
    return b.s;
}

static int is_binary(const char *s, size_t n) { return memchr(s, 0, n < 8192 ? n : 8192) != NULL; }

static void human(char *out, size_t cap, long long size) {
    if (size < 1024) snprintf(out, cap, "%lld B", size);
    else if (size < 1024 * 1024) snprintf(out, cap, "%.1f KB", size / 1024.0);
    else if (size < 1024LL * 1024 * 1024) snprintf(out, cap, "%.1f MB", size / (1024.0 * 1024));
    else snprintf(out, cap, "%.1f GB", size / (1024.0 * 1024 * 1024));
}

/* ---- read ------------------------------------------------------------------- */

char *ft_read(const char *path, int start, size_t max) {
    char p[PATH_MAX];
    ft_expand(path, p, sizeof p);
    struct stat st;
    if (stat(p, &st) < 0) return errtext("cannot open", path);
    if (S_ISDIR(st.st_mode)) {
        Str b = { 0 };
        addf(&b, "%s is a folder; use list_files for it.\n", path);
        return b.s;
    }
    if (st.st_size > 32 * 1024 * 1024) {
        Str b = { 0 };
        char h[32];
        human(h, sizeof h, (long long)st.st_size);
        addf(&b, "%s is too big to read here (%s); search it with search_files instead.\n", path, h);
        return b.s;
    }
    size_t len;
    char *data = ft_load(path, &len);
    if (!data) return errtext("cannot read", path);
    Str b = { 0 };
    if (is_binary(data, len)) {
        char h[32];
        human(h, sizeof h, (long long)len);
        addf(&b, "%s is a binary file (%s), not text.\n", path, h);
        free(data);
        return b.s;
    }
    int total = 0;
    for (size_t i = 0; i < len; i++) if (data[i] == '\n') total++;
    if (len && data[len - 1] != '\n') total++;
    if (start < 1) start = 1;
    if (len == 0) { addf(&b, "%s is empty.\n", path); free(data); return b.s; }
    if (start > total) { addf(&b, "%s has only %d lines.\n", path, total); free(data); return b.s; }

    int line = 1, last = start - 1;
    const char *s = data, *end = data + len;
    while (line < start && s < end) { const char *nl = memchr(s, '\n', (size_t)(end - s)); s = nl ? nl + 1 : end; line++; }
    while (s < end) {
        const char *nl = memchr(s, '\n', (size_t)(end - s));
        size_t ll = nl ? (size_t)(nl - s) : (size_t)(end - s);
        if (b.n + ll + 16 > max && last >= start) break;
        addf(&b, "%5d| ", line);
        add(&b, s, ll > 400 ? 400 : ll);
        if (ll > 400) adds(&b, " [line cut]");
        adds(&b, "\n");
        last = line++;
        s = nl ? nl + 1 : end;
    }
    if (start > 1 || last < total)
        addf(&b, "[lines %d-%d of %d%s]\n", start, last, total,
             last < total ? "; read more with start_line" : "");
    free(data);
    return b.s;
}

/* ---- list -------------------------------------------------------------------- */

typedef struct { char *name; int dir; long long size; } Entry;

static int by_kind_name(const void *a, const void *b) {
    const Entry *x = a, *y = b;
    if (x->dir != y->dir) return y->dir - x->dir;
    return strcmp(x->name, y->name);
}

char *ft_list(const char *path) {
    char p[PATH_MAX];
    ft_expand(path, p, sizeof p);
    DIR *d = opendir(p);
    if (!d) return errtext("cannot list", path);
    Entry *e = NULL;
    size_t n = 0, cap = 0;
    struct dirent *de;
    while ((de = readdir(d))) {
        if (!strcmp(de->d_name, ".") || !strcmp(de->d_name, "..")) continue;
        if (n == cap) {
            cap = cap ? cap * 2 : 64;
            Entry *ne = realloc(e, cap * sizeof *e);
            if (!ne) break;
            e = ne;
        }
        char full[PATH_MAX * 2];
        snprintf(full, sizeof full, "%s/%s", p, de->d_name);
        struct stat st;
        int ok = stat(full, &st) == 0;
        e[n].name = strdup(de->d_name);
        e[n].dir = ok && S_ISDIR(st.st_mode);
        e[n].size = ok ? (long long)st.st_size : -1;
        if (e[n].name) n++;
    }
    closedir(d);
    qsort(e, n, sizeof *e, by_kind_name);
    Str b = { 0 };
    char cwd[PATH_MAX];
    if (!strcmp(p, ".") && getcwd(cwd, sizeof cwd)) addf(&b, "%s:\n", cwd);
    else addf(&b, "%s:\n", p);
    if (!n) adds(&b, "(empty)\n");
    for (size_t i = 0; i < n; i++) {
        if (i < 200) {
            if (e[i].dir) addf(&b, "%s/\n", e[i].name);
            else {
                char h[32];
                human(h, sizeof h, e[i].size);
                addf(&b, "%s  %s\n", e[i].name, e[i].size < 0 ? "?" : h);
            }
        }
        free(e[i].name);
    }
    if (n > 200) addf(&b, "[... %zu more]\n", n - 200);
    free(e);
    return b.s;
}

/* ---- search -------------------------------------------------------------------- */

typedef struct {
    regex_t re;
    int use_re;
    const char *plain;
    Str out;
    int hits, files;
} Search;

#define MAX_HITS 60
#define MAX_FILES 20000

static int matches(Search *s, const char *line) {
    if (s->use_re) return regexec(&s->re, line, 0, NULL, 0) == 0;
    size_t pl = strlen(s->plain);
    for (const char *p = line; *p; p++) if (!strncasecmp(p, s->plain, pl)) return 1;
    return 0;
}

static void search_file(Search *s, const char *path, const char *shown) {
    struct stat st;
    if (stat(path, &st) < 0 || st.st_size > 4 * 1024 * 1024) return;
    size_t len;
    char *data = ft_load(path, &len);
    if (!data) return;
    if (is_binary(data, len)) { free(data); return; }
    int line = 1;
    char *p = data, *end = data + len;
    while (p < end && s->hits < MAX_HITS) {
        char *nl = memchr(p, '\n', (size_t)(end - p));
        if (nl) *nl = 0;
        if (matches(s, p)) {
            while (*p == ' ' || *p == '\t') p++;
            addf(&s->out, "%s:%d: %.200s\n", shown, line, p);
            s->hits++;
        }
        line++;
        p = nl ? nl + 1 : end;
    }
    free(data);
}

static int skip_dir(const char *name) {
    static const char *skip[] = { ".git", ".hg", ".svn", "node_modules", ".cache", "__pycache__", ".venv", NULL };
    for (int i = 0; skip[i]; i++) if (!strcmp(name, skip[i])) return 1;
    return 0;
}

static void walk(Search *s, const char *dir, const char *shown, int depth) {
    if (depth > 12 || s->hits >= MAX_HITS) return;
    DIR *d = opendir(dir);
    if (!d) return;
    struct dirent *de;
    while ((de = readdir(d)) && s->hits < MAX_HITS && s->files < MAX_FILES) {
        if (de->d_name[0] == '.' && (!de->d_name[1] || (de->d_name[1] == '.' && !de->d_name[2]))) continue;
        char full[PATH_MAX], sh[PATH_MAX];
        snprintf(full, sizeof full, "%s/%s", dir, de->d_name);
        if (!strcmp(shown, ".")) snprintf(sh, sizeof sh, "%s", de->d_name);
        else snprintf(sh, sizeof sh, "%s/%s", shown, de->d_name);
        struct stat st;
        if (lstat(full, &st) < 0) continue;
        if (S_ISDIR(st.st_mode)) { if (!skip_dir(de->d_name)) walk(s, full, sh, depth + 1); }
        else if (S_ISREG(st.st_mode)) { s->files++; search_file(s, full, sh); }
    }
    closedir(d);
}

char *ft_search(const char *pattern, const char *path) {
    Search s;
    memset(&s, 0, sizeof s);
    s.plain = pattern;
    s.use_re = regcomp(&s.re, pattern, REG_EXTENDED | REG_ICASE | REG_NOSUB) == 0;
    char p[PATH_MAX];
    ft_expand(path && *path ? path : ".", p, sizeof p);
    struct stat st;
    if (stat(p, &st) < 0) { if (s.use_re) regfree(&s.re); return errtext("cannot search", p); }
    if (S_ISDIR(st.st_mode)) walk(&s, p, path && *path ? path : ".", 0);
    else search_file(&s, p, path);
    if (s.use_re) regfree(&s.re);
    if (!s.hits) addf(&s.out, "No matches for \"%s\" in %s (%d files searched).\n", pattern, path && *path ? path : ".", s.files);
    else if (s.hits >= MAX_HITS) adds(&s.out, "[stopped at 60 matches; search a narrower folder or pattern]\n");
    return s.out.s;
}

/* ---- edit, write, undo ------------------------------------------------------------- */

char *ft_edit_result(const char *path, const char *old_text, const char *new_text, const char **err) {
    size_t len;
    char *data = ft_load(path, &len);
    if (!data) { *err = errno == ENOENT ? "the file does not exist (use write_file to create it)" : "the file cannot be read"; return NULL; }
    if (!*old_text) { free(data); *err = "old_text is empty"; return NULL; }
    char *at = strstr(data, old_text);
    if (!at) { free(data); *err = "old_text was not found in the file; read the file and copy the text exactly"; return NULL; }
    if (strstr(at + 1, old_text)) { free(data); *err = "old_text occurs more than once; include more surrounding lines, or rewrite the whole file with write_file"; return NULL; }
    Str b = { 0 };
    add(&b, data, (size_t)(at - data));
    adds(&b, new_text);
    adds(&b, at + strlen(old_text));
    free(data);
    if (!b.s) b.s = calloc(1, 1);
    return b.s;
}

typedef struct { char *path; char *old; } Change;   /* old == NULL: the file was created */
static Change undo_stack[32];
static int undo_n;

static int mkdirs(const char *path) {               /* the folders leading to path */
    char tmp[PATH_MAX];
    snprintf(tmp, sizeof tmp, "%s", path);
    for (char *p = tmp + 1; *p; p++) {
        if (*p != '/') continue;
        *p = 0;
        if (mkdir(tmp, 0755) < 0 && errno != EEXIST) return -1;
        *p = '/';
    }
    return 0;
}

static int write_all(const char *p, const char *content, size_t len) {
    FILE *f = fopen(p, "wb");
    if (!f) return -1;
    size_t w = fwrite(content, 1, len, f);
    int bad = fclose(f) != 0 || w != len;
    return bad ? -1 : 0;
}

/* remember p's old content (NULL: it did not exist) for ft_undo */
static void push_undo(const char *p, char *old) {
    char abs[PATH_MAX];
    if (!realpath(p, abs)) {
        char cwd[PATH_MAX];
        if (p[0] != '/' && getcwd(cwd, sizeof cwd)) snprintf(abs, sizeof abs, "%.2047s/%.2047s", cwd, p);
        else snprintf(abs, sizeof abs, "%s", p);
    }
    if (undo_n == (int)(sizeof undo_stack / sizeof *undo_stack)) {
        free(undo_stack[0].path);
        free(undo_stack[0].old);
        memmove(undo_stack, undo_stack + 1, (size_t)(undo_n - 1) * sizeof *undo_stack);
        undo_n--;
    }
    undo_stack[undo_n].path = strdup(abs);
    undo_stack[undo_n].old = old;
    undo_n++;
}

int ft_write(const char *path, const char *content, const char **err) {
    char p[PATH_MAX];
    ft_expand(path, p, sizeof p);
    struct stat st;
    if (stat(p, &st) == 0 && S_ISDIR(st.st_mode)) { *err = "that is a folder"; return -1; }
    char *old = ft_load(path, NULL);                 /* NULL: new file */
    if (mkdirs(p) < 0) { free(old); *err = strerror(errno); return -1; }
    if (write_all(p, content, strlen(content)) < 0) { free(old); *err = strerror(errno); return -1; }
    push_undo(p, old);
    return 0;
}

int ft_snapshot(const char *path) {
    char p[PATH_MAX];
    ft_expand(path, p, sizeof p);
    struct stat st;
    if (stat(p, &st) == 0 && !S_ISREG(st.st_mode)) return -1;   /* a folder, a device: nothing to undo */
    push_undo(p, ft_load(path, NULL));
    return 0;
}

int ft_undo(char *msg, size_t cap) {
    if (!undo_n) { snprintf(msg, cap, "nothing to undo"); return 0; }
    Change *c = &undo_stack[--undo_n];
    if (!c->old) {
        if (unlink(c->path) == 0) snprintf(msg, cap, "removed %s (it was new)", c->path);
        else snprintf(msg, cap, "could not remove %s: %s", c->path, strerror(errno));
    } else if (write_all(c->path, c->old, strlen(c->old)) == 0) snprintf(msg, cap, "restored %s", c->path);
    else snprintf(msg, cap, "could not restore %s: %s", c->path, strerror(errno));
    free(c->path);
    free(c->old);
    return 1;
}

int ft_remember(const char *note) {
    char dir[PATH_MAX], path[PATH_MAX + 32];
    const char *xdg = getenv("XDG_CONFIG_HOME"), *home = getenv("HOME");
    if (xdg && *xdg) snprintf(dir, sizeof dir, "%s/aperture", xdg);
    else if (home && *home) snprintf(dir, sizeof dir, "%s/.config/aperture", home);
    else return -1;
    snprintf(path, sizeof path, "%s/knowledge.txt", dir);
    if (mkdirs(path) < 0) return -1;
    FILE *f = fopen(path, "a");
    if (!f) return -1;
    char date[32] = "";
    time_t t = time(NULL);
    strftime(date, sizeof date, "%Y-%m-%d", localtime(&t));
    fprintf(f, "- (%s) ", date);
    for (const char *p = note; *p; p++) fputc(*p == '\n' ? ' ' : *p, f);
    fputc('\n', f);
    return fclose(f) == 0 ? 0 : -1;
}
