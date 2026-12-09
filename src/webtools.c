/* webtools.c - web search and page reading for chatglad (see webtools.h). */
#define _XOPEN_SOURCE 700
#include "webtools.h"

#include <ctype.h>
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#define FROGFIND "https://frogfind.com"
#define WEB_TIMEOUT 30
#define UA "Links (2.29; Linux; text)"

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

/* ---- connectivity ----------------------------------------------------------------- */

/* any default route? (/proc/net/route: destination 00000000; ipv6_route: ::/0) */
static int has_default_route(void) {
    FILE *f = fopen("/proc/net/route", "r");
    if (!f) return 1;                               /* not Linux: cannot tell, assume yes */
    char line[512];
    int found = 0;
    if (fgets(line, sizeof line, f))                /* header */
        while (fgets(line, sizeof line, f)) {
            char ifc[64], dest[16];
            if (sscanf(line, "%63s %15s", ifc, dest) == 2 && !strcmp(dest, "00000000") && strcmp(ifc, "lo")) { found = 1; break; }
        }
    fclose(f);
    if (found) return 1;
    f = fopen("/proc/net/ipv6_route", "r");
    if (!f) return 0;
    while (fgets(line, sizeof line, f)) {
        char dest[40], plen[8], ifc[64] = "";
        if (sscanf(line, "%39s %7s %*s %*s %*s %*s %*s %*s %*s %63s", dest, plen, ifc) >= 2 &&
            !strcmp(dest, "00000000000000000000000000000000") && !strcmp(plen, "00") && strcmp(ifc, "lo")) { found = 1; break; }
    }
    fclose(f);
    return found;
}

int web_online(void) {
    const char *px = getenv("https_proxy");
    if (!px || !*px) px = getenv("HTTPS_PROXY");
    if (px && *px) return 1;                        /* a proxy may be the way out */
    return has_default_route();
}

/* ---- browsers ------------------------------------------------------------------ */

static int in_path(const char *name) {
    const char *path = getenv("PATH");
    if (!path) path = "/usr/bin:/bin";
    char buf[4096];
    for (const char *p = path; *p;) {
        const char *c = strchr(p, ':');
        size_t n = c ? (size_t)(c - p) : strlen(p);
        snprintf(buf, sizeof buf, "%.*s/%s", (int)n, p, name);
        if (access(buf, X_OK) == 0) return 1;
        if (!c) break;
        p = c + 1;
    }
    return 0;
}

const char *web_browser(void) {
    static const char *order[] = { "links", "links2", "lynx", "w3m", "curl", NULL };
    for (int i = 0; order[i]; i++) if (in_path(order[i])) return order[i];
    return NULL;
}

/* run argv, collect stdout (max 4 MB), stop after WEB_TIMEOUT or when *stop is set */
static char *capture(char *const argv[], const volatile sig_atomic_t *stop, const char **err) {
    int fd[2];
    if (pipe(fd) < 0) { *err = strerror(errno); return NULL; }
    pid_t pid = fork();
    if (pid < 0) { close(fd[0]); close(fd[1]); *err = strerror(errno); return NULL; }
    if (pid == 0) {
        setsid();
        int null = open("/dev/null", O_RDWR);
        dup2(null, 0);
        dup2(fd[1], 1);
        dup2(null, 2);
        close(fd[0]);
        close(fd[1]);
        if (null > 2) close(null);
        signal(SIGINT, SIG_DFL);
        execvp(argv[0], argv);
        _exit(127);
    }
    close(fd[1]);
    Str b = { 0 };
    char chunk[8192];
    time_t deadline = time(NULL) + WEB_TIMEOUT;
    int killed = 0;
    for (;;) {
        struct pollfd pf = { fd[0], POLLIN, 0 };
        int r = poll(&pf, 1, 200);
        if (r > 0) {
            ssize_t n = read(fd[0], chunk, sizeof chunk);
            if (n <= 0) break;
            if (b.n < 4u << 20) add(&b, chunk, (size_t)n);
        }
        if ((stop && *stop) || time(NULL) > deadline) { kill(-pid, SIGKILL); killed = 1; break; }
    }
    close(fd[0]);
    int status = 0;
    waitpid(pid, &status, 0);
    if (killed) { free(b.s); *err = stop && *stop ? "stopped" : "the site took too long to answer"; return NULL; }
    if (!WIFEXITED(status) || WEXITSTATUS(status) != 0 || !b.n) {
        free(b.s);
        *err = WIFEXITED(status) && WEXITSTATUS(status) == 127 ? "the browser could not be started" : "the page could not be loaded";
        return NULL;
    }
    return b.s;
}

/* links ignores the https_proxy variable: pass it on as -https-proxy host:port */
static const char *links_proxy(void) {
    static char hp[256];
    const char *v = getenv("https_proxy");
    if (!v || !*v) v = getenv("HTTPS_PROXY");
    if (!v || !*v) return NULL;
    const char *p = strstr(v, "://");
    p = p ? p + 3 : v;
    const char *at = strrchr(p, '@');            /* links cannot send proxy passwords */
    if (at) return NULL;
    snprintf(hp, sizeof hp, "%s", p);
    size_t n = strlen(hp);
    if (n && hp[n - 1] == '/') hp[n - 1] = 0;
    return hp;
}

/* argv for links: br <args...> [-https-proxy host:port] url */
static void links_argv(char **argv, const char *br, char **args, const char *url) {
    int k = 0;
    argv[k++] = (char *)br;
    for (int i = 0; args[i]; i++) argv[k++] = args[i];
    const char *px = links_proxy();
    if (px) { argv[k++] = "-https-proxy"; argv[k++] = (char *)px; }
    argv[k++] = (char *)url;
    argv[k] = NULL;
}

/* the page's HTML */
static char *fetch_source(const char *url, const volatile sig_atomic_t *stop, const char **err) {
    const char *br = web_browser();
    if (!br) { *err = "no text browser is installed (install links)"; return NULL; }
    if (!strcmp(br, "links") || !strcmp(br, "links2")) {
        char *args[] = { "-source", NULL }, *argv[12];
        links_argv(argv, br, args, url);
        char *r = capture(argv, stop, err);
        if (r || !in_path("curl")) return r;
    } else if (!strcmp(br, "lynx")) {
        char *argv[] = { "lynx", "-source", "-useragent=" UA, (char *)url, NULL };
        char *r = capture(argv, stop, err);
        if (r || !in_path("curl")) return r;
    }
    if (!in_path("curl")) { *err = "cannot fetch pages: install links or curl"; return NULL; }
    char *argv[] = { "curl", "-sL", "--max-time", "30", "-A", UA, (char *)url, NULL };
    return capture(argv, stop, err);
}

/* ---- HTML helpers ---------------------------------------------------------------- */

static void put_cp(Str *b, unsigned cp) {
    char u[4];
    if (cp == 0xa0) cp = ' ';
    if (cp < 0x80) { u[0] = (char)cp; add(b, u, 1); }
    else if (cp < 0x800) { u[0] = (char)(0xc0 | cp >> 6); u[1] = (char)(0x80 | (cp & 0x3f)); add(b, u, 2); }
    else { u[0] = (char)(0xe0 | cp >> 12); u[1] = (char)(0x80 | (cp >> 6 & 0x3f)); u[2] = (char)(0x80 | (cp & 0x3f)); add(b, u, 3); }
}

/* text of html[0..n) without tags, entities decoded, spaces collapsed */
static void plain(Str *b, const char *s, size_t n) {
    int space = 0;
    for (size_t i = 0; i < n; i++) {
        if (s[i] == '<') { const char *gt = memchr(s + i, '>', n - i); if (!gt) break; i = (size_t)(gt - s); space = 1; continue; }
        if (isspace((unsigned char)s[i])) { space = 1; continue; }
        if (space && b->n && b->s[b->n - 1] != ' ' && b->s[b->n - 1] != '\n') add(b, " ", 1);
        space = 0;
        if (s[i] == '&') {
            const char *semi = memchr(s + i, ';', n - i < 10 ? n - i : 10);
            if (semi) {
                size_t len = (size_t)(semi - s - i - 1);
                const char *e = s + i + 1;
                unsigned cp = 0;
                if (*e == '#') cp = (unsigned)(e[1] == 'x' ? strtoul(e + 2, NULL, 16) : strtoul(e + 1, NULL, 10));
                else if (len == 3 && !strncmp(e, "amp", 3)) cp = '&';
                else if (len == 2 && !strncmp(e, "lt", 2)) cp = '<';
                else if (len == 2 && !strncmp(e, "gt", 2)) cp = '>';
                else if (len == 4 && !strncmp(e, "quot", 4)) cp = '"';
                else if (len == 4 && !strncmp(e, "nbsp", 4)) cp = ' ';
                else if (len == 4 && !strncmp(e, "apos", 4)) cp = '\'';
                if (cp) { put_cp(b, cp); i = (size_t)(semi - s); continue; }
            }
        }
        add(b, s + i, 1);
    }
}

static char *url_encode(const char *s) {
    Str b = { 0 };
    for (; *s; s++) {
        unsigned char ch = (unsigned char)*s;
        if (isalnum(ch) || strchr("-_.~", ch)) add(&b, (const char *)&ch, 1);
        else if (ch == ' ') add(&b, "+", 1);
        else { char h[4]; snprintf(h, sizeof h, "%%%02X", ch); add(&b, h, 3); }
    }
    if (!b.s) b.s = calloc(1, 1);
    return b.s;
}

/* ---- search ------------------------------------------------------------------------ */

typedef struct { char *title, *url, *read; } Result;   /* read: FrogFind's own link, kept only to spot results */
static Result results[10];
static int nresults;

static void clear_results(void) {
    for (int i = 0; i < nresults; i++) { free(results[i].title); free(results[i].url); free(results[i].read); }
    nresults = 0;
}

static char *attr_href(const char *a, const char *end) {
    const char *h = strstr(a, "href=\"");
    if (!h || h > end) return NULL;
    h += 6;
    const char *q = strchr(h, '"');
    if (!q || q > end) return NULL;
    Str b = { 0 };
    plain(&b, h, (size_t)(q - h));                       /* decodes &amp; */
    return b.s;
}

char *web_search(const char *query, const volatile sig_atomic_t *stop, const char **err) {
    char *q = url_encode(query);
    Str url = { 0 };
    adds(&url, FROGFIND "/?q=");
    adds(&url, q);
    free(q);
    char *html = fetch_source(url.s, stop, err);
    free(url.s);
    if (!html) return NULL;

    clear_results();
    Str out = { 0 };
    const char *p = html;
    /* each result: <a href="/read?a=..."><font><b>Title</b></font></a><br>
     * <a ...><font>https://real.url</font></a><br>snippet<br> */
    while (nresults < 8 && (p = strstr(p, "<a href=\"/read?a="))) {
        const char *aend = strstr(p, "</a>");
        if (!aend) break;
        const char *bold = strstr(p, "<b>");
        if (!bold || bold > aend) { p = aend; continue; }
        Result *r = &results[nresults];
        memset(r, 0, sizeof *r);
        Str t = { 0 };
        plain(&t, bold, (size_t)(aend - bold));
        r->title = t.s;
        r->read = attr_href(p, aend);
        /* the second link shows the real URL */
        const char *a2 = strstr(aend, "<a ");
        const char *a2end = a2 ? strstr(a2, "</a>") : NULL;
        if (a2 && a2end) {
            const char *gt = strchr(a2, '>');
            Str u = { 0 };
            if (gt && gt < a2end) plain(&u, gt + 1, (size_t)(a2end - gt - 1));
            r->url = u.s;
            p = a2end + 4;
        } else p = aend + 4;
        /* snippet: up to the next <br> after the url link */
        const char *sn = strstr(p, "<br>");
        const char *sn_end = sn ? strstr(sn + 4, "<br>") : NULL;
        Str snip = { 0 };
        if (sn && sn_end && sn_end - sn < 2000) plain(&snip, sn + 4, (size_t)(sn_end - sn - 4));
        if (!r->title || !r->read) { free(r->title); free(r->read); free(r->url); free(snip.s); continue; }
        nresults++;
        char head[64];
        snprintf(head, sizeof head, "%d. ", nresults);
        adds(&out, head);
        adds(&out, r->title);
        adds(&out, "\n   ");
        adds(&out, r->url ? r->url : "(no address)");
        adds(&out, "\n");
        if (snip.s && *snip.s) { adds(&out, "   "); adds(&out, snip.s); adds(&out, "\n"); }
        free(snip.s);
    }
    free(html);
    if (!nresults) {
        free(out.s);
        *err = "no results (or the search site did not answer)";
        return NULL;
    }
    adds(&out, "(read_webpage with a result number or address shows the page)\n");
    return out.s;
}

/* ---- reading -------------------------------------------------------------------------- */

static char *dump(const char *url, const volatile sig_atomic_t *stop, const char **err) {
    const char *br = web_browser();
    if (!br) { *err = "no text browser is installed (install links)"; return NULL; }
    if (!strcmp(br, "links") || !strcmp(br, "links2")) {
        char *args[] = { "-dump", "-width", "100", "-codepage", "utf-8", NULL }, *argv[16];
        links_argv(argv, br, args, url);
        return capture(argv, stop, err);
    }
    if (!strcmp(br, "lynx")) {
        char *argv[] = { "lynx", "-dump", "-nolist", "-width=100", "-display_charset=utf-8", "-useragent=" UA, (char *)url, NULL };
        return capture(argv, stop, err);
    }
    if (!strcmp(br, "w3m")) {
        char *argv[] = { "w3m", "-dump", "-cols", "100", "-O", "UTF-8", (char *)url, NULL };
        return capture(argv, stop, err);
    }
    /* curl only: strip the tags ourselves */
    char *html = fetch_source(url, stop, err);
    if (!html) return NULL;
    Str b = { 0 };
    plain(&b, html, strlen(html));
    free(html);
    return b.s;
}

/* tidy browser output: no trailing spaces, at most one blank line */
static void tidy(char *s) {
    char *o = s;
    int blank = 0;
    for (char *line = s; *line;) {
        char *nl = strchr(line, '\n');
        size_t n = nl ? (size_t)(nl - line) : strlen(line);
        while (n && (line[n - 1] == ' ' || line[n - 1] == '\t' || line[n - 1] == '\r')) n--;
        if (!n) { if (!blank && o != s) *o++ = '\n'; blank = 1; }
        else { memmove(o, line, n); o += n; *o++ = '\n'; blank = 0; }
        if (!nl) break;
        line = nl + 1;
    }
    *o = 0;
}

char *web_read(const char *what, size_t max, const volatile sig_atomic_t *stop, const char **err) {
    while (*what == ' ' || *what == '#') what++;
    char *made = NULL;
    const char *target = what;
    int n = atoi(what);
    int numeric = *what && strspn(what, "0123456789 ") == strlen(what);
    if (numeric) {
        /* a result of the last search: open the site itself (FrogFind's own
         * reader asks for a click, which is how it keeps scrapers away) */
        if (n < 1 || n > nresults || !results[n - 1].url) { *err = "there is no search result with that number; search first"; return NULL; }
        target = results[n - 1].url;
    } else if (strncmp(what, "http://", 7) && strncmp(what, "https://", 8)) {
        made = malloc(strlen(what) + 9);
        if (!made) { *err = "out of memory"; return NULL; }
        strcpy(made, "https://");
        strcat(made, what);
        target = made;
    }
    char *text = dump(target, stop, err);
    free(made);
    if (!text) return NULL;
    tidy(text);
    char *body = text;
    size_t len = strlen(body);
    Str out = { 0 };
    if (len > max) {
        size_t cut = max;
        while (cut > max / 2 && body[cut - 1] != '\n') cut--;
        add(&out, body, cut);
        adds(&out, "\n[... page cut; it is longer]\n");
    } else add(&out, body, len);
    free(text);
    if (!out.s || !*out.s) { free(out.s); *err = "the page has no text"; return NULL; }
    return out.s;
}
