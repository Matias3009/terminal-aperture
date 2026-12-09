/* refbuild - turn the offline cppreference HTML book into one plain-text
 * file that chatglad can search (make chat does this once).
 *
 *   refbuild <reference/en directory> <output file>
 *
 * Each page becomes a record: "\x1e<path>\t<title>\n<text>\n". Only the
 * article is kept (no navigation bars, tables of contents, "See also" or
 * references), with headings as "== Name ==" and code blocks verbatim. */
#define _XOPEN_SOURCE 700
#include <ctype.h>
#include <ftw.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#define MAX_TEXT 16000

static FILE *out;
static size_t root_len;
static int pages;

typedef struct { char *s; size_t n, cap; } Buf;

static void put(Buf *b, char ch) {
    if (b->n + 2 > b->cap) {
        b->cap = b->cap ? b->cap * 2 : 4096;
        b->s = realloc(b->s, b->cap);
        if (!b->s) { perror("refbuild"); exit(1); }
    }
    b->s[b->n++] = ch;
    b->s[b->n] = 0;
}

static void puts_b(Buf *b, const char *s) { while (*s) put(b, *s++); }

static void put_cp(Buf *b, unsigned cp) {
    if (cp == 0xa0) cp = ' ';
    if (cp < 0x80) put(b, (char)cp);
    else if (cp < 0x800) { put(b, (char)(0xc0 | cp >> 6)); put(b, (char)(0x80 | (cp & 0x3f))); }
    else if (cp < 0x10000) { put(b, (char)(0xe0 | cp >> 12)); put(b, (char)(0x80 | (cp >> 6 & 0x3f))); put(b, (char)(0x80 | (cp & 0x3f))); }
    else { put(b, (char)(0xf0 | cp >> 18)); put(b, (char)(0x80 | (cp >> 12 & 0x3f))); put(b, (char)(0x80 | (cp >> 6 & 0x3f))); put(b, (char)(0x80 | (cp & 0x3f))); }
}

/* decode the entity at s (just after '&'); returns characters consumed */
static size_t entity(const char *s, Buf *b) {
    static const struct { const char *name; unsigned cp; } E[] = {
        { "lt", '<' }, { "gt", '>' }, { "amp", '&' }, { "quot", '"' }, { "apos", '\'' },
        { "nbsp", ' ' }, { "ndash", 0x2013 }, { "mdash", 0x2014 }, { "hellip", 0x2026 },
        { "le", 0x2264 }, { "ge", 0x2265 }, { "ne", 0x2260 }, { "times", 0xd7 },
    };
    const char *semi = strchr(s, ';');
    if (!semi || semi - s > 10) { put(b, '&'); return 0; }
    if (*s == '#') {
        unsigned cp = (unsigned)(s[1] == 'x' || s[1] == 'X' ? strtoul(s + 2, NULL, 16) : strtoul(s + 1, NULL, 10));
        put_cp(b, cp ? cp : '?');
        return (size_t)(semi - s) + 1;
    }
    for (size_t i = 0; i < sizeof E / sizeof *E; i++)
        if ((size_t)(semi - s) == strlen(E[i].name) && !strncmp(s, E[i].name, (size_t)(semi - s))) {
            put_cp(b, E[i].cp);
            return (size_t)(semi - s) + 1;
        }
    put(b, '&');
    return 0;
}

static int attr_has(const char *tag, size_t len, const char *needle) {
    size_t nl = strlen(needle);
    for (size_t i = 0; i + nl <= len; i++) if (!strncmp(tag + i, needle, nl)) return 1;
    return 0;
}

/* text of the article between mw-content-text and printfooter */
static void extract(const char *html, Buf *b) {
    const char *p = strstr(html, "id=\"mw-content-text\"");
    if (!p) return;
    p = strchr(p, '>');
    if (!p) return;
    p++;
    const char *end = strstr(p, "class=\"printfooter\"");
    if (!end) end = p + strlen(p);

    char skip_name[16] = "";
    int skip_depth = 0, pre = 0, space = 0;
    int in_heading = 0;

    while (p < end) {
        if (*p == '<') {
            const char *gt = strchr(p, '>');
            if (!gt || gt > end) break;
            size_t len = (size_t)(gt - p) + 1;
            int closing = p[1] == '/';
            const char *nm = p + 1 + closing;
            char name[16];
            size_t k = 0;
            while (k < sizeof name - 1 && (isalnum((unsigned char)nm[k]))) { name[k] = (char)tolower((unsigned char)nm[k]); k++; }
            name[k] = 0;

            if (skip_depth) {
                if (!strcmp(name, skip_name)) skip_depth += closing ? -1 : (p[len - 2] == '/' ? 0 : 1);
                p = gt + 1;
                continue;
            }
            if (!closing && (((!strcmp(name, "div") || !strcmp(name, "table")) &&
                              (attr_has(p, len, "t-navbar") || attr_has(p, len, "id=\"toc\"") ||
                               attr_has(p, len, "t-page-template") || attr_has(p, len, "t-template-editlink") ||
                               attr_has(p, len, "coliru-btn"))) ||
                             !strcmp(name, "script") || !strcmp(name, "style"))) {
                snprintf(skip_name, sizeof skip_name, "%s", name);
                skip_depth = 1;
                p = gt + 1;
                continue;
            }
            /* stop at the sections that only point elsewhere */
            if (!closing && !strcmp(name, "span") && attr_has(p, len, "mw-headline") &&
                (attr_has(p, len, "id=\"See_also\"") || attr_has(p, len, "id=\"References\"") ||
                 attr_has(p, len, "id=\"Defect_reports\"") || attr_has(p, len, "id=\"External_links\""))) {
                if (in_heading && b->n >= 4 && !strcmp(b->s + b->n - 4, "\n== ")) b->n -= 3, b->s[b->n] = 0;
                break;
            }

            int block = !strcmp(name, "p") || !strcmp(name, "div") || !strcmp(name, "tr") || !strcmp(name, "li") ||
                        !strcmp(name, "table") || !strcmp(name, "dd") || !strcmp(name, "dt") || !strcmp(name, "dl") ||
                        !strcmp(name, "ul") || !strcmp(name, "ol") || !strcmp(name, "h1") || !strcmp(name, "h4") ||
                        !strcmp(name, "h5");
            int inline_tag = 0;
            if (!strcmp(name, "br")) put(b, '\n');
            else if (!strcmp(name, "pre")) { put(b, '\n'); pre = !closing; }
            else if (!strcmp(name, "h2") || !strcmp(name, "h3")) {
                if (!closing) { puts_b(b, "\n\n== "); in_heading = 1; }
                else { puts_b(b, " ==\n"); in_heading = 0; }
            } else if (block) {
                put(b, '\n');
                if (!closing && !strcmp(name, "li")) puts_b(b, "- ");
            } else if (!closing && (!strcmp(name, "td") || !strcmp(name, "th"))) {
                if (b->n && b->s[b->n - 1] != '\n') puts_b(b, "  ");
            } else inline_tag = 1;
            if (!inline_tag) space = 0;          /* keep the space around <code>, <span>... */
            p = gt + 1;
            continue;
        }
        if (skip_depth) { p++; continue; }
        if (*p == '&') {
            if (space && !pre) { put(b, ' '); space = 0; }
            p += 1 + entity(p + 1, b);
            continue;
        }
        if (!pre && isspace((unsigned char)*p)) { space = 1; p++; continue; }
        if (space && b->n && b->s[b->n - 1] != '\n') put(b, ' ');
        space = 0;
        put(b, *p++);
    }
}

/* tidy: trim line ends, at most one blank line, no leading blank lines */
static void tidy(Buf *b) {
    size_t o = 0;
    int blank = 0, nl = 2;
    for (size_t i = 0; i < b->n; i++) {
        char ch = b->s[i];
        if (ch == '\n') {
            while (o && (b->s[o - 1] == ' ' || b->s[o - 1] == '\t')) o--;
            if (nl) { if (nl == 1 && !blank) { b->s[o++] = '\n'; blank = 1; } nl++; continue; }
            b->s[o++] = '\n';
            nl = 1;
            continue;
        }
        if (ch == '\x1e') ch = ' ';
        b->s[o++] = ch;
        nl = 0;
        blank = 0;
    }
    while (o && b->s[o - 1] == '\n') o--;
    b->n = o;
    b->s[o] = 0;
}

static int visit(const char *path, const struct stat *st, int type, struct FTW *ftw) {
    (void)ftw;
    size_t len = strlen(path);
    if (type != FTW_F || len < 6 || strcmp(path + len - 5, ".html")) return 0;
    const char *rel = path + root_len;
    while (*rel == '/') rel++;
    if (strncmp(rel, "c/", 2) && strncmp(rel, "cpp/", 4) && strcmp(rel, "c.html") && strcmp(rel, "cpp.html")) return 0;

    FILE *f = fopen(path, "rb");
    if (!f) return 0;
    char *html = malloc((size_t)st->st_size + 1);
    if (!html) { fclose(f); return 0; }
    size_t n = fread(html, 1, (size_t)st->st_size, f);
    html[n] = 0;
    fclose(f);

    Buf title = { 0 }, text = { 0 };
    const char *t = strstr(html, "<title>");
    if (t) {
        t += 7;
        const char *te = strstr(t, "</title>");
        for (; t && te && t < te; t++) {
            if (*t == '&') t += entity(t + 1, &title);
            else put(&title, *t == '\t' || *t == '\n' ? ' ' : *t);
        }
        if (title.s) {
            char *suffix = strstr(title.s, " - cppreference.com");
            if (suffix) *suffix = 0, title.n = (size_t)(suffix - title.s);
        }
    }
    extract(html, &text);
    free(html);
    if (text.s) tidy(&text);
    if (title.s && text.n > 40) {
        if (text.n > MAX_TEXT) {
            size_t cut = MAX_TEXT;
            while (cut && ((unsigned char)text.s[cut] & 0xc0) == 0x80) cut--;
            text.n = cut;
            text.s[cut] = 0;
        }
        fprintf(out, "\x1e%.*s\t%s\n%s\n", (int)(len - 5 - (size_t)(rel - path)), rel, title.s, text.s);
        pages++;
    }
    free(title.s);
    free(text.s);
    return 0;
}

int main(int argc, char **argv) {
    if (argc != 3) { fprintf(stderr, "usage: refbuild <reference/en dir> <output>\n"); return 2; }
    root_len = strlen(argv[1]);
    char tmp[4096];
    snprintf(tmp, sizeof tmp, "%s.part", argv[2]);
    out = fopen(tmp, "w");
    if (!out) { perror(tmp); return 1; }
    if (nftw(argv[1], visit, 32, FTW_PHYS) != 0) { perror("refbuild"); return 1; }
    if (fclose(out) != 0 || pages == 0 || rename(tmp, argv[2]) != 0) {
        fprintf(stderr, "refbuild: no pages written\n");
        remove(tmp);
        return 1;
    }
    printf("refbuild: %d pages -> %s\n", pages, argv[2]);
    return 0;
}
