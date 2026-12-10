/* linuxdoc.c - the built-in Linux handbook (see linuxdoc.h). */
#define _POSIX_C_SOURCE 200809L
#include "linuxdoc.h"

#include <ctype.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

static const char BUILTIN[] =
#include "linuxdoc.inc"
;

#define MAX_TOPICS 96
#define MAX_KEYS 48

typedef struct {
    char id[32], title[96];
    char *keys[MAX_KEYS], *weak[MAX_KEYS];
    int nkeys, nweak;
    const char *body;
    size_t body_len;
} Topic;

static Topic topics[MAX_TOPICS];
static int ntopics;
static char *user_text;
static char ids[1024];

/* ---- parsing ---------------------------------------------------------------- */

static void split_words(const char *s, size_t n, char **out, int *count) {
    size_t i = 0;
    while (i < n && *count < MAX_KEYS) {
        while (i < n && isspace((unsigned char)s[i])) i++;
        size_t st = i;
        while (i < n && !isspace((unsigned char)s[i])) i++;
        if (i > st) {
            char *w = strndup(s + st, i - st);
            if (!w) return;
            for (char *p = w; *p; p++) *p = (char)tolower((unsigned char)*p);
            out[(*count)++] = w;
        }
    }
}

static int find_topic(const char *id) {
    for (int i = 0; i < ntopics; i++) if (!strcmp(topics[i].id, id)) return i;
    return -1;
}

static void parse(const char *text) {
    const char *p = !strncmp(text, "@@ ", 3) ? text : strstr(text, "\n@@ ");
    if (p && p != text) p++;
    while (p) {
        const char *eol = strchr(p, '\n');
        if (!eol) break;
        const char *next = strstr(eol, "\n@@ ");
        const char *end = next ? next + 1 : eol + strlen(eol);
        Topic t = { 0 };
        const char *bar = memchr(p, '|', (size_t)(eol - p));
        const char *idend = bar ? bar : eol;
        const char *ids_ = p + 3;
        while (ids_ < idend && *ids_ == ' ') ids_++;
        size_t idlen = (size_t)(idend - ids_);
        while (idlen && ids_[idlen - 1] == ' ') idlen--;
        snprintf(t.id, sizeof t.id, "%.*s", (int)idlen, ids_);
        for (char *c = t.id; *c; c++) *c = (char)tolower((unsigned char)*c);
        if (bar) {
            const char *ts = bar + 1;
            while (*ts == ' ') ts++;
            snprintf(t.title, sizeof t.title, "%.*s", (int)(eol - ts), ts);
        } else snprintf(t.title, sizeof t.title, "%s", t.id);
        const char *l = eol + 1;
        while (l < end) {
            const char *le = memchr(l, '\n', (size_t)(end - l));
            if (!le) le = end;
            if (!strncmp(l, "keys:", 5)) split_words(l + 5, (size_t)(le - l - 5), t.keys, &t.nkeys);
            else if (!strncmp(l, "weak:", 5)) split_words(l + 5, (size_t)(le - l - 5), t.weak, &t.nweak);
            else break;
            l = le + 1;
        }
        t.body = l < end ? l : end;
        t.body_len = (size_t)(end - t.body);
        while (t.body_len && (t.body[t.body_len - 1] == '\n')) t.body_len--;
        if (t.id[0]) {
            int at = find_topic(t.id);
            if (at >= 0) {                       /* the subject's version replaces ours */
                for (int k = 0; k < topics[at].nkeys; k++) free(topics[at].keys[k]);
                for (int k = 0; k < topics[at].nweak; k++) free(topics[at].weak[k]);
                topics[at] = t;
            } else if (ntopics < MAX_TOPICS) topics[ntopics++] = t;
            else {
                for (int k = 0; k < t.nkeys; k++) free(t.keys[k]);
                for (int k = 0; k < t.nweak; k++) free(t.weak[k]);
            }
        }
        p = next ? next + 1 : NULL;
    }
}

int linux_open(void) {
    if (ntopics) return ntopics;
    parse(BUILTIN);
    char path[PATH_MAX];
    const char *xdg = getenv("XDG_CONFIG_HOME"), *home = getenv("HOME");
    path[0] = 0;
    if (xdg && *xdg) snprintf(path, sizeof path, "%s/aperture/linux-handbook.txt", xdg);
    else if (home && *home) snprintf(path, sizeof path, "%s/.config/aperture/linux-handbook.txt", home);
    FILE *f = path[0] ? fopen(path, "r") : NULL;
    if (f) {
        size_t cap = 256 * 1024;
        user_text = malloc(cap + 1);
        if (user_text) {
            size_t n = fread(user_text, 1, cap, f);
            user_text[n] = 0;
            parse(user_text);
        }
        fclose(f);
    }
    size_t o = 0;
    ids[0] = 0;
    for (int i = 0; i < ntopics && o + 40 < sizeof ids; i++)
        o += (size_t)snprintf(ids + o, sizeof ids - o, "%s%s", i ? ", " : "", topics[i].id);
    return ntopics;
}

const char *linux_topic_ids(void) { return ids; }

/* ---- matching ----------------------------------------------------------------- */

/* the next word of s (lower case) into w; returns the position after it, NULL at the end.
 * Words keep the characters that appear in commands and paths: / . - _ @ + : */
static const char *next_word(const char *s, char *w, size_t cap) {
    while (*s && !(isalnum((unsigned char)*s) || *s == '/' || *s == '@' || *s == '.' || *s == '_')) s++;
    if (!*s) return NULL;
    size_t k = 0;
    while (*s && (isalnum((unsigned char)*s) || strchr("/.-_@+:", *s))) {
        if (k + 1 < cap) w[k++] = (char)tolower((unsigned char)*s);
        s++;
    }
    /* trailing punctuation from the sentence */
    while (k && strchr(".:-", w[k - 1])) k--;
    w[k] = 0;
    return s;
}

static int in_list(char *const *list, int n, const char *w) {
    for (int i = 0; i < n; i++) if (!strcmp(list[i], w)) return 1;
    return 0;
}

/* words that say the message is about the computer */
static int linux_context(const char *msg) {
    static const char *marks[] = { "linux", "gentoo", "debian", "ubuntu", "arch ", "fedora", "mint", "distro",
                                   "terminal", "command", "shell", "sudo", "root", "install", "openrc", "systemd",
                                   "kernel", "boot", "my pc", "my computer", "this computer", "laptop", "server",
                                   "package", "console", "tty", "desktop", "partition", "/etc/", "/dev/", "/home",
                                   "how do i", "how to", "how can i", NULL };
    char low[2048];
    size_t n = strlen(msg);
    if (n >= sizeof low) n = sizeof low - 1;
    for (size_t i = 0; i < n; i++) low[i] = (char)tolower((unsigned char)msg[i]);
    low[n] = 0;
    for (int i = 0; marks[i]; i++) if (strstr(low, marks[i])) return 1;
    return 0;
}

/* how well topic t matches the words of text */
static void score_words(const Topic *t, const char *text, int *strong, int *weak) {
    *strong = *weak = 0;
    char w[96];
    const char *s = text;
    char seen[64][96];
    int nseen = 0;
    while ((s = next_word(s, w, sizeof w))) {
        if (!w[0]) continue;
        int dup = 0;
        for (int i = 0; i < nseen; i++) if (!strcmp(seen[i], w)) dup = 1;
        if (dup) continue;
        if (nseen < 64) snprintf(seen[nseen++], 96, "%s", w);
        if (in_list(t->keys, t->nkeys, w)) (*strong)++;
        else if (in_list(t->weak, t->nweak, w)) (*weak)++;
        else {
            /* "emerge's", "fstab," or "/etc/fstab" against "fstab" */
            const char *base = strrchr(w, '/');
            if (base && base[1] && in_list(t->keys, t->nkeys, base + 1)) (*strong)++;
        }
    }
}

static char *render(int i, size_t max, char *label, size_t label_cap) {
    const Topic *t = &topics[i];
    char head[192];
    int hn = snprintf(head, sizeof head, "Source: aperture's Linux handbook, topic \"%s\" (%s)\n", t->id, t->title);
    size_t len = t->body_len;
    if (len > max) {                      /* cut at a line end */
        len = max;
        while (len > max / 2 && t->body[len] != '\n') len--;
    }
    char *r = malloc((size_t)hn + len + 2);
    if (!r) return NULL;
    memcpy(r, head, (size_t)hn);
    memcpy(r + hn, t->body, len);
    r[hn + len] = '\n';
    r[hn + len + 1] = 0;
    snprintf(label, label_cap, "Linux handbook: %s", t->title);
    return r;
}

char *linux_lookup(const char *query, int strict, size_t max, char *label, size_t label_cap) {
    if (!ntopics) linux_open();
    while (*query == ' ') query++;
    char q[160];
    snprintf(q, sizeof q, "%s", query);
    for (char *c = q; *c; c++) *c = (char)tolower((unsigned char)*c);
    size_t n = strlen(q);
    while (n && q[n - 1] == ' ') q[--n] = 0;
    int forced = 0;
    char *id = q;
    if (!strncmp(q, "linux:", 6)) { id = q + 6; forced = 1; }
    else if (!strncmp(q, "linux ", 6)) id = q + 6;
    int at = find_topic(id);
    if (at >= 0) return render(at, max, label, label_cap);
    if (forced && !*id) return NULL;

    int best = -1, best_score = 0;
    for (int i = 0; i < ntopics; i++) {
        int st, wk;
        score_words(&topics[i], id, &st, &wk);
        int score = st * 3 + (strict ? 0 : wk);
        /* words of the title count a little when not strict */
        if (!strict) {
            char tl[96];
            snprintf(tl, sizeof tl, "%s", topics[i].title);
            for (char *c = tl; *c; c++) *c = (char)tolower((unsigned char)*c);
            char w[96];
            const char *s = id;
            while ((s = next_word(s, w, sizeof w))) if (strlen(w) >= 4 && strstr(tl, w)) score++;
        }
        if (score > best_score) { best_score = score; best = i; }
    }
    if (best < 0 || best_score < (strict ? 3 : 1)) return NULL;   /* a deliberate lookup: one weak word will do */
    return render(best, max, label, label_cap);
}

int linux_auto_queries(const char *msg, char out[][96], int max) {
    if (!ntopics) linux_open();
    int ctx = linux_context(msg);
    int score[MAX_TOPICS], n = 0;
    for (int i = 0; i < ntopics; i++) {
        int st, wk;
        score_words(&topics[i], msg, &st, &wk);
        score[i] = 0;
        if (st) score[i] = st * 3 + (ctx ? wk : 0);
        else if (ctx && wk) score[i] = wk;   /* only enough for the first slot when it is one word */
    }
    while (n < max) {
        int best = -1;
        for (int i = 0; i < ntopics; i++) if (score[i] > 0 && (best < 0 || score[i] > score[best])) best = i;
        if (best < 0) break;
        /* a second topic must be about as relevant as the first */
        if (n > 0 && score[best] < 3) break;
        snprintf(out[n++], 96, "linux:%s", topics[best].id);
        score[best] = 0;
    }
    return n;
}
