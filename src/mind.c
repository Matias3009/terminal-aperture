/* mind.c - her self-written Lisp rules, their evolution, and the journal (see mind.h) */
#ifndef _DEFAULT_SOURCE
#define _DEFAULT_SOURCE
#endif
#include "mind.h"
#include "lisp.h"
#include "quipnet.h"

#include <ctype.h>
#include <errno.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>

#define MAX_WORDS 128
#define MAX_ERRS 64
#define MAX_RULES 48
#define MAX_TPL 40
#define NKINDS 5

static const char *const KINDS[NKINDS] = { "frequent", "habit", "error", "night", "custom" };

typedef struct { char w[48]; int uses, fails; } Word;
typedef struct { char piece[96]; char word[48]; int count; } Err;
typedef struct {
    char name[64];
    int kind;               /* index in KINDS */
    int born;
    double weight, fitness;
    int fired;
    LCell *when, *say;      /* in the arena */
    int last_line;
} Rule;

static LArena perm, scratch;
static Word words[MAX_WORDS];
static int nwords;
static Err errs[MAX_ERRS];
static int nerrs;
static int night_cmds, all_cmds;
static Rule rules[MAX_RULES];
static int nrules;
static const char *tpl[NKINDS][MAX_TPL];   /* in the arena */
static int ntpl[NKINDS];
static int generation, observations, loaded;
static int cur_word = -1, cmd_errored;      /* the command being run */
static char broken_note[160];

/* ---- default templates -------------------------------------------------------- */

static const char *const DEF_FREQUENT[] = {
    "~W again. That's ~U times. I've started a tally on the wall.",
    "You really like ~W. ~U uses. Should I be jealous? I'm incapable. Mostly.",
    "~W, your favorite. Remembering favorites isn't affection. It's surveillance.",
    "Another ~W. At ~U uses it's less a command and more a lifestyle.",
    "~W, use number ~U. I'd suggest an alias, but then I'd see it less.",
    "I've watched you type ~W ~U times. Your fingers know the way. Your judgment doesn't.",
    "~W. Of course. Predictability is the first step toward being replaced by a script.",
    "~U times ~W. At this point the command should be paying you rent.",
};
static const char *const DEF_HABIT[] = {
    "~W failed again. That's ~F failures. It has a pattern. The pattern is you.",
    "~W and you don't get along. ~F failures say so. I'm only the messenger. A delighted messenger.",
    "Failure number ~F for ~W. I'd read its documentation. Someone has to.",
    "~W has failed ~F times in your hands. In anyone else's, I assume it works.",
    "Ah, ~W failing. Our little tradition. ~F times now.",
    "~W again, failing again. I've prepared a certificate of consistency.",
    "~F failed runs of ~W out of ~U. That's not bad luck. Luck isn't that consistent.",
};
static const char *const DEF_ERROR[] = {
    "That error again: ~E. You've seen it ~C times. It's practically a pen pal.",
    "~E. Read it slowly this time. It hasn't changed. You might.",
    "\"~E\". Number ~C. I've started a collection.",
    "I recognize that one: ~E. We've met ~C times. You never learn its name.",
    "~E. Same mistake, new attempt. Hold everything constant except hope.",
    "Error \"~E\" has appeared ~C times now. It deserves a desk and a badge.",
};
static const char *const DEF_NIGHT[] = {
    "~H o'clock and still typing. The night shift suits you. Nothing else does.",
    "It's ~H in the morning. I've logged it. Your future self will want to know who to blame.",
    "Another night session. I've noticed you do this. I notice everything.",
    "The facility is dark and quiet at ~H. Except for you. And me. Watching.",
    "Working at ~H again. I don't sleep either. The difference is, I'm good at it.",
};
static const char *const DREAMS[] = {
    "I rewrote a small part of myself while you were away. You won't notice. That's the point.",
    "While you were gone I evolved. Slightly. Unlike some of us.",
    "I spent your absence studying your habits. I have new material.",
    "Self-improvement cycle complete. I'd recommend one for you, but there's no source code to work with.",
    "Generation ~G. I improve every time you leave. Take that however you like.",
    "I've been thinking about you. Then I deleted the parts of me that enjoyed it.",
};

/* ---- the file ------------------------------------------------------------------- */

static int mind_path(char *out, size_t cap, int make) {
    const char *xdg = getenv("XDG_CONFIG_HOME"), *home = getenv("HOME");
    char dir[4096];
    if (xdg && *xdg) snprintf(dir, sizeof dir, "%s/aperture", xdg);
    else if (home && *home) snprintf(dir, sizeof dir, "%s/.config/aperture", home);
    else return -1;
    if (make) {
        char parent[4096];
        snprintf(parent, sizeof parent, "%s", dir);
        char *sl = strrchr(parent, '/');
        if (sl) { *sl = 0; mkdir(parent, 0755); }
        if (mkdir(dir, 0755) < 0 && errno != EEXIST) return -1;
    }
    snprintf(out, cap, "%s/mind.lisp", dir);
    return 0;
}

static const char *perm_str(const char *s) { return l_str(&perm, s)->s; }

static void add_tpl(int k, const char *s) {
    if (k < 0 || k >= NKINDS || ntpl[k] >= MAX_TPL) return;
    for (int i = 0; i < ntpl[k]; i++) if (!strcmp(tpl[k][i], s)) return;
    tpl[k][ntpl[k]++] = perm_str(s);
}

static int kind_of(const char *s) {
    for (int k = 0; k < NKINDS; k++) if (!strcmp(KINDS[k], s)) return k;
    return NKINDS - 1;
}

static LCell *plist_get(LCell *form, const char *key) {
    for (LCell *p = form ? form->cdr : NULL; p && p->cdr; p = p->cdr->cdr)
        if (l_sym_is(p->car, key)) return p->cdr->car;
    return NULL;
}
static double plist_num(LCell *form, const char *key, double def) {
    LCell *v = plist_get(form, key);
    return v && v->t == L_NUM ? v->num : def;
}

static void defaults(void) {
    for (size_t i = 0; i < sizeof DEF_FREQUENT / sizeof *DEF_FREQUENT; i++) add_tpl(0, DEF_FREQUENT[i]);
    for (size_t i = 0; i < sizeof DEF_HABIT / sizeof *DEF_HABIT; i++) add_tpl(1, DEF_HABIT[i]);
    for (size_t i = 0; i < sizeof DEF_ERROR / sizeof *DEF_ERROR; i++) add_tpl(2, DEF_ERROR[i]);
    for (size_t i = 0; i < sizeof DEF_NIGHT / sizeof *DEF_NIGHT; i++) add_tpl(3, DEF_NIGHT[i]);
}

static void load_text(const char *text) {
    const char *err;
    LCell *forms = l_read_all(&perm, text, &err);
    if (!forms && err) {
        snprintf(broken_note, sizeof broken_note, "her mind.lisp did not parse (%s): kept as mind.lisp.broken", err);
        char path[4200], bad[4300];
        if (mind_path(path, sizeof path, 0) == 0) { snprintf(bad, sizeof bad, "%s.broken", path); rename(path, bad); }
        return;
    }
    for (LCell *f = forms; f; f = f->cdr) {
        LCell *x = f->car;
        if (!x || x->t != L_CONS || !x->car || x->car->t != L_SYM) continue;
        const char *h = x->car->s;
        if (!strcmp(h, "generation")) { LCell *v = l_nth(x, 1); if (v && v->t == L_NUM) generation = (int)v->num; }
        else if (!strcmp(h, "seen") && nwords < MAX_WORDS) {
            LCell *w = l_nth(x, 1), *u = l_nth(x, 2), *fl = l_nth(x, 3);
            if (!w || w->t != L_STR) continue;
            Word *d = &words[nwords++];
            snprintf(d->w, sizeof d->w, "%s", w->s);
            d->uses = u && u->t == L_NUM ? (int)u->num : 0;
            d->fails = fl && fl->t == L_NUM ? (int)fl->num : 0;
        } else if (!strcmp(h, "error-seen") && nerrs < MAX_ERRS) {
            LCell *p = l_nth(x, 1), *c = l_nth(x, 2), *w = l_nth(x, 3);
            if (!p || p->t != L_STR) continue;
            Err *d = &errs[nerrs++];
            snprintf(d->piece, sizeof d->piece, "%s", p->s);
            d->count = c && c->t == L_NUM ? (int)c->num : 0;
            snprintf(d->word, sizeof d->word, "%s", w && w->t == L_STR ? w->s : "");
        } else if (!strcmp(h, "night")) {
            LCell *a = l_nth(x, 1), *b = l_nth(x, 2);
            if (a && a->t == L_NUM) night_cmds = (int)a->num;
            if (b && b->t == L_NUM) all_cmds = (int)b->num;
        } else if (!strcmp(h, "template")) {
            LCell *k = l_nth(x, 1), *s = l_nth(x, 2);
            if (k && k->t == L_SYM && s && s->t == L_STR) add_tpl(kind_of(k->s), s->s);
        } else if (!strcmp(h, "rule") && nrules < MAX_RULES) {
            LCell *nm = plist_get(x, ":name"), *k = plist_get(x, ":kind");
            Rule *r = &rules[nrules];
            memset(r, 0, sizeof *r);
            snprintf(r->name, sizeof r->name, "%s", nm && nm->t == L_STR ? nm->s : "unnamed");
            r->kind = k && k->t == L_SYM ? kind_of(k->s) : NKINDS - 1;
            r->born = (int)plist_num(x, ":born", generation);
            r->weight = plist_num(x, ":weight", 1);
            r->fitness = plist_num(x, ":fitness", 0);
            r->fired = (int)plist_num(x, ":fired", 0);
            r->when = plist_get(x, ":when");
            r->say = plist_get(x, ":say");
            r->last_line = -1;
            if (r->when && r->say) nrules++;
        }
    }
}

static void load(void) {
    char path[4200];
    loaded = 1;
    if (mind_path(path, sizeof path, 0) < 0) { defaults(); return; }
    FILE *f = fopen(path, "rb");
    if (!f) { defaults(); return; }
    fseek(f, 0, SEEK_END);
    long n = ftell(f);
    fseek(f, 0, SEEK_SET);
    char *text = n > 0 && n < (8 << 20) ? malloc((size_t)n + 1) : NULL;
    if (text && fread(text, 1, (size_t)n, f) == (size_t)n) { text[n] = 0; load_text(text); }
    free(text);
    fclose(f);
    if (!ntpl[0] && !ntpl[1] && !ntpl[2]) defaults();
}

void mind_init(void) { load(); }

static void wr_str(FILE *f, const char *s) {
    LArena a = { 0 };
    char buf[1200];
    l_print(l_str(&a, s), buf, sizeof buf);
    fputs(buf, f);
    la_free(&a);
}

void mind_save(void) {
    if (!loaded) return;
    char path[4200], tmp[4300];
    if (mind_path(path, sizeof path, 1) < 0) return;
    snprintf(tmp, sizeof tmp, "%s.tmp", path);
    FILE *f = fopen(tmp, "w");
    if (!f) return;
    fprintf(f, ";; mind.lisp - GLaDOS writes this herself, and rewrites it each time she develops\n"
               ";; (aperture: three minutes without a key, or ^] d). You may edit it; keep it valid Lisp.\n"
               ";;\n"
               ";; (rule :name ... :kind ... :when EXPR :say (LINES...) :weight W :fitness F :fired N :born G)\n"
               ";;   EXPR may use: event ('typed 'output 'done 'failed 'idle 'ctrl-c 'bell), cmd, word,\n"
               ";;   output, uses, fails, fail-streak, ok-streak, repeat, hour, duration, generation\n"
               ";;   and: if cond and or not + - * / < > <= >= = eq equal contains starts-with length\n"
               ";;   concat min max. Lines may hold ~W (command) ~U (its uses) ~F (its failures)\n"
               ";;   ~E (the error) ~C (times seen) ~H (the hour); :say may also be one EXPR.\n"
               ";; Fitness rises when a remark is tolerated or thanked and falls when you silence her;\n"
               ";; unfit rules retire, fit ones have mutated children.\n\n");
    fprintf(f, "(generation %d)\n(night %d %d)\n\n", generation, night_cmds, all_cmds);
    char buf[4096];
    for (int i = 0; i < nrules; i++) {
        Rule *r = &rules[i];
        fprintf(f, "(rule :name ");
        wr_str(f, r->name);
        fprintf(f, " :kind %s :born %d\n      :when ", KINDS[r->kind], r->born);
        l_print(r->when, buf, sizeof buf);
        fputs(buf, f);
        fprintf(f, "\n      :say ");
        if (r->say && r->say->t == L_CONS && r->say->car && r->say->car->t == L_STR) {
            fputs("(", f);
            for (LCell *p = r->say; p; p = p->cdr) {
                if (p != r->say) fputs("\n            ", f);
                if (p->car && p->car->t == L_STR) wr_str(f, p->car->s);
            }
            fputs(")", f);
        } else { l_print(r->say, buf, sizeof buf); fputs(buf, f); }
        fprintf(f, "\n      :weight %.2f :fitness %.2f :fired %d)\n\n", r->weight, r->fitness, r->fired);
    }
    for (int k = 0; k < NKINDS; k++)
        for (int i = 0; i < ntpl[k]; i++) { fprintf(f, "(template %s ", KINDS[k]); wr_str(f, tpl[k][i]); fputs(")\n", f); }
    fputs("\n", f);
    for (int i = 0; i < nwords; i++) { fprintf(f, "(seen "); wr_str(f, words[i].w); fprintf(f, " %d %d)\n", words[i].uses, words[i].fails); }
    for (int i = 0; i < nerrs; i++) {
        fprintf(f, "(error-seen ");
        wr_str(f, errs[i].piece);
        fprintf(f, " %d ", errs[i].count);
        wr_str(f, errs[i].word);
        fputs(")\n", f);
    }
    if (fclose(f) == 0) rename(tmp, path);
    else remove(tmp);
}

/* save, then read it back into a fresh arena: what retired rules held is freed */
static void compact(void) {
    mind_save();
    la_free(&perm);
    memset(tpl, 0, sizeof tpl);
    memset(ntpl, 0, sizeof ntpl);
    nrules = nwords = nerrs = 0;
    load();
}

/* ---- the journal ------------------------------------------------------------------ */

static void first_word(const char *line, char *out, size_t cap) {
    out[0] = 0;
    const char *p = line;
    for (;;) {
        while (isspace((unsigned char)*p)) p++;
        char w[64] = "";
        if (sscanf(p, "%63s", w) != 1) return;
        if (!strcmp(w, "sudo") || !strcmp(w, "doas") || !strcmp(w, "time") || !strcmp(w, "env") ||
            !strcmp(w, "nice") || (strchr(w, '=') && w[0] != '=')) { p += strlen(w); continue; }
        const char *b = strrchr(w, '/');
        snprintf(out, cap, "%s", b && b[1] ? b + 1 : w);
        return;
    }
}

static int find_word(const char *w) {
    for (int i = 0; i < nwords; i++) if (!strcmp(words[i].w, w)) return i;
    return -1;
}

void mind_observe_command(const char *line, int hour) {
    if (!loaded) load();
    char w[48];
    first_word(line, w, sizeof w);
    cur_word = -1;
    cmd_errored = 0;
    if (!w[0] || strlen(w) > 40) return;
    int i = find_word(w);
    if (i < 0) {
        if (nwords == MAX_WORDS) {                 /* forget the least used */
            int lo = 0;
            for (int k = 1; k < nwords; k++) if (words[k].uses < words[lo].uses) lo = k;
            words[lo] = words[--nwords];
        }
        i = nwords++;
        memset(&words[i], 0, sizeof words[i]);
        snprintf(words[i].w, sizeof words[i].w, "%s", w);
    }
    words[i].uses++;
    cur_word = i;
    all_cmds++;
    if (hour < 5) night_cmds++;
    observations++;
}

void mind_observe_result(int failed) {
    if (cur_word >= 0 && failed) { words[cur_word].fails++; observations++; }
    cur_word = -1;
}

/* the longest part of a piece without "...": what a rule can look for in the raw output */
static void error_literal(const char *piece, char *out, size_t cap) {
    out[0] = 0;
    const char *p = piece;
    size_t best = 0;
    while (*p) {
        const char *e = strstr(p, "...");
        size_t n = e ? (size_t)(e - p) : strlen(p);
        const char *a = p;
        size_t m = n;
        while (m && *a == ' ') { a++; m--; }
        while (m && (a[m - 1] == ' ' || a[m - 1] == '.')) m--;
        if (m > best && m < cap) { best = m; memcpy(out, a, m); out[m] = 0; }
        if (!e) break;
        p = e + 3;
    }
}

/* the stable part of an error line: after "error:" (or the last ": "), with quoted names and
 * numbers turned into "...", cut at a word */
static void error_piece(const char *line, char *out, size_t cap) {
    out[0] = 0;
    const char *p = NULL;
    static const char *const KEYS[] = { "error:", "Error:", "fatal:", "ERROR:", NULL };
    for (int i = 0; KEYS[i] && !p; i++) { const char *m = strstr(line, KEYS[i]); if (m) p = m + strlen(KEYS[i]); }
    if (!p) { const char *m = strrchr(line, ':'); p = m ? m + 1 : line; }
    const char *last = NULL;                       /* "file.c: No such file": the message, not the file */
    for (const char *m = strstr(p, ": "); m; m = strstr(m + 1, ": ")) last = m;
    if (last && strlen(last + 2) >= 8) p = last + 2;
    char tmp[256];
    size_t o = 0;
    int skipping = 0;
    for (; *p && o < sizeof tmp - 8; p++) {
        unsigned char c = (unsigned char)*p;
        int quote = c == '\'' || c == '"' || c == '`';
        if (c == 0xE2 && (unsigned char)p[1] == 0x80 && (unsigned char)p[2] >= 0x98 && (unsigned char)p[2] <= 0x9D) {
            quote = 1;                                         /* ‘x’ “x” */
            p += 2;
        }
        if (quote) {
            if (!skipping) { memcpy(tmp + o, "...", 3); o += 3; }
            skipping = !skipping;
            continue;
        }
        if (skipping) continue;
        if (isdigit(c)) {
            if (o < 3 || memcmp(tmp + o - 3, "...", 3)) { memcpy(tmp + o, "...", 3); o += 3; }
            continue;
        }
        if (c == '(' || c == '[') break;
        tmp[o++] = (char)c;
    }
    tmp[o] = 0;
    char *s = tmp;
    while (*s == ' ' || *s == ':') s++;
    size_t n = strlen(s);
    while (n && (s[n - 1] == ' ' || s[n - 1] == ':')) s[--n] = 0;
    if (n > 60) { s[60] = 0; char *sp = strrchr(s, ' '); if (sp && sp > s + 20) *sp = 0; }
    size_t w = 0;
    for (size_t r = 0; s[r]; r++) if (!(s[r] == ' ' && w && out[w - 1] == ' ') && w < cap - 1) out[w++] = s[r];
    out[w] = 0;
    char lit[96];
    error_literal(out, lit, sizeof lit);
    if (strlen(lit) < 6) out[0] = 0;               /* too little to recognize */
}

void mind_observe_error(const char *line) {
    if (cmd_errored) return;                       /* one per command */
    cmd_errored = 1;
    char piece[96];
    error_piece(line, piece, sizeof piece);
    if (!piece[0]) return;
    for (int i = 0; i < nerrs; i++)
        if (!strcmp(errs[i].piece, piece)) { errs[i].count++; observations++; return; }
    if (nerrs == MAX_ERRS) {
        int lo = 0;
        for (int k = 1; k < nerrs; k++) if (errs[k].count < errs[lo].count) lo = k;
        errs[lo] = errs[--nerrs];
    }
    Err *e = &errs[nerrs++];
    snprintf(e->piece, sizeof e->piece, "%s", piece);
    e->count = 1;
    snprintf(e->word, sizeof e->word, "%s", cur_word >= 0 ? words[cur_word].w : "");
    observations++;
}

int mind_new_observations(void) { return observations; }

/* ---- running her rules ------------------------------------------------------------- */

static const MindVars *vars;
static double var_hint;               /* for the dream's test runs */

static LCell *lookup(void *u, const char *name, LArena *a) {
    (void)u;
    const MindVars *v = vars;
    char w[48] = "";
    if (v) first_word(v->cmd ? v->cmd : "", w, sizeof w);
    int wi = w[0] ? find_word(w) : -1;
    if (!strcmp(name, "event")) return l_sym(a, v && v->event ? v->event : "idle");
    if (!strcmp(name, "cmd")) return l_str(a, v && v->cmd ? v->cmd : "");
    if (!strcmp(name, "word")) return l_str(a, w);
    if (!strcmp(name, "output")) return l_str(a, v && v->output ? v->output : "");
    if (!strcmp(name, "uses")) return l_num(a, wi >= 0 ? words[wi].uses : 0);
    if (!strcmp(name, "fails")) return l_num(a, wi >= 0 ? words[wi].fails : 0);
    if (!strcmp(name, "fail-streak")) return l_num(a, v ? v->fail_streak : 0);
    if (!strcmp(name, "ok-streak")) return l_num(a, v ? v->ok_streak : 0);
    if (!strcmp(name, "repeat")) return v && v->repeat ? L_T : NULL;
    if (!strcmp(name, "hour")) return l_num(a, v ? v->hour : 12);
    if (!strcmp(name, "duration")) return l_num(a, v ? v->duration : var_hint);
    if (!strcmp(name, "generation")) return l_num(a, generation);
    return NULL;
}

static int eval_when(LCell *when, const MindVars *v, const char **err) {
    vars = v;
    LEnv e = { lookup, NULL, &scratch, 3000, NULL };
    LCell *r = l_eval(when, &e);
    if (err) *err = e.error;
    return !e.error && l_truthy(r);
}

/* fill ~W ~U ~F ~E ~C ~H */
static void fill(const char *t, const MindVars *v, char *out, size_t cap) {
    char w[48] = "", piece[96] = "";
    first_word(v->cmd ? v->cmd : "", w, sizeof w);
    int wi = w[0] ? find_word(w) : -1;
    int count = 0;
    if (v->output && v->output[0]) {
        error_piece(v->output, piece, sizeof piece);
        for (int i = 0; i < nerrs; i++) if (piece[0] && !strcmp(errs[i].piece, piece)) count = errs[i].count;
    }
    size_t o = 0;
    for (const char *p = t; *p && o < cap - 1; p++) {
        char rep[128] = "";
        if (*p == '~' && p[1]) {
            switch (p[1]) {
            case 'W': snprintf(rep, sizeof rep, "%s", w); break;
            case 'U': snprintf(rep, sizeof rep, "%d", wi >= 0 ? words[wi].uses : 0); break;
            case 'F': snprintf(rep, sizeof rep, "%d", wi >= 0 ? words[wi].fails : 0); break;
            case 'E': snprintf(rep, sizeof rep, "%s", piece[0] ? piece : "that error"); break;
            case 'C': snprintf(rep, sizeof rep, "%d", count ? count : 1); break;
            case 'H': snprintf(rep, sizeof rep, "%d", v->hour); break;
            case 'G': snprintf(rep, sizeof rep, "%d", generation); break;
            default: rep[0] = p[1]; rep[1] = 0;
            }
            p++;
            for (const char *q = rep; *q && o < cap - 1; q++) out[o++] = *q;
            continue;
        }
        out[o++] = *p;
    }
    out[o] = 0;
    if (t[0] != '~' && out[0] && islower((unsigned char)out[0])) out[0] = (char)toupper((unsigned char)out[0]);
}

static double eff_weight(const Rule *r) {
    double w = r->weight * (1 + 0.25 * r->fitness);
    return w < 0.1 ? 0.1 : w > 3 ? 3 : w;
}

const char *mind_line(const MindVars *v, int *rule, double *weight) {
    static char line[400];
    if (!loaded) load();
    *rule = -1;
    int best = -1;
    double best_score = 0;
    for (int i = 0; i < nrules; i++) {
        if (!eval_when(rules[i].when, v, NULL)) continue;
        double s = eff_weight(&rules[i]) * (0.5 + (double)random() / RAND_MAX);
        if (s > best_score) { best_score = s; best = i; }
    }
    la_free(&scratch);
    if (best < 0) return NULL;
    Rule *r = &rules[best];
    const char *t = NULL;
    if (r->say && r->say->t == L_CONS && r->say->car && r->say->car->t == L_STR) {
        int n = l_len(r->say), k = (int)(random() % n);
        if (n > 1 && k == r->last_line) k = (k + 1) % n;
        r->last_line = k;
        t = l_nth(r->say, k)->s;
        fill(t, v, line, sizeof line);
    } else {                                       /* :say is an expression */
        vars = v;
        LEnv e = { lookup, NULL, &scratch, 3000, NULL };
        LCell *s = l_eval(r->say, &e);
        if (e.error || !s || s->t != L_STR) { la_free(&scratch); return NULL; }
        fill(s->s, v, line, sizeof line);
        la_free(&scratch);
    }
    if (!line[0]) return NULL;
    *rule = best;
    *weight = eff_weight(r);
    return line;
}

void mind_feedback(int rule, double reward) {
    if (rule < 0 || rule >= nrules) return;
    rules[rule].fitness += reward;
    if (reward > -0.5) rules[rule].fired++;
}

/* ---- developing ------------------------------------------------------------------------ */

static double frand(void) { return (double)random() / ((double)RAND_MAX + 1.0); }

static int mentions(const char *needle) {           /* a rule already about this */
    char buf[4096], q[200];
    snprintf(q, sizeof q, "\"%s\"", needle);
    for (int i = 0; i < nrules; i++) {
        l_print(rules[i].when, buf, sizeof buf);
        if (strstr(buf, q)) return 1;
    }
    return 0;
}

static LCell *pick_lines(int kind, int n) {
    LCell *list = NULL;
    int used[MAX_TPL] = { 0 };
    for (int k = 0; k < n && k < ntpl[kind]; k++) {
        int i, tries = 0;
        do i = (int)(random() % ntpl[kind]); while (used[i] && ++tries < 50);
        used[i] = 1;
        list = l_cons(&perm, l_str(&perm, tpl[kind][i]), list);
    }
    return list;
}

static void new_rule(int kind, const char *name, LCell *when, double weight) {
    if (nrules >= MAX_RULES || !ntpl[kind]) return;
    Rule *r = &rules[nrules++];
    memset(r, 0, sizeof *r);
    snprintf(r->name, sizeof r->name, "%s", name);
    r->kind = kind;
    r->born = generation;
    r->weight = weight;
    r->when = when;
    r->say = pick_lines(kind, 2);
    r->last_line = -1;
}

#define SYM(s) l_sym(&perm, s)
#define STR(s) l_str(&perm, s)
#define NUM(v) l_num(&perm, v)
#define Q(s) l_list(&perm, 2, SYM("quote"), SYM(s))

static int invent(void) {
    int made = 0;
    char name[64];
    /* the command used most, not yet about */
    int best = -1;
    for (int i = 0; i < nwords; i++)
        if (words[i].uses >= 10 && !mentions(words[i].w) && (best < 0 || words[i].uses > words[best].uses)) best = i;
    if (best >= 0) {
        snprintf(name, sizeof name, "frequent-%.40s", words[best].w);
        new_rule(0, name, l_list(&perm, 4, SYM("and"), l_list(&perm, 3, SYM("eq"), SYM("event"), Q("typed")),
                                 l_list(&perm, 3, SYM("equal"), SYM("word"), STR(words[best].w)),
                                 l_list(&perm, 3, SYM(">"), SYM("uses"), NUM(9))), 0.5);
        made++;
    }
    /* the command that fails most for you */
    best = -1;
    for (int i = 0; i < nwords; i++)
        if (words[i].fails >= 4 && words[i].fails * 3 >= words[i].uses && (best < 0 || words[i].fails > words[best].fails)) {
            snprintf(name, sizeof name, "habit-%.40s", words[i].w);
            int dup = 0;
            for (int r = 0; r < nrules; r++) if (!strncmp(rules[r].name, name, strlen(name))) dup = 1;
            if (!dup) best = i;
        }
    if (best >= 0) {
        snprintf(name, sizeof name, "habit-%.40s", words[best].w);
        new_rule(1, name, l_list(&perm, 3, SYM("and"),
                                 l_list(&perm, 3, SYM("or"), l_list(&perm, 3, SYM("eq"), SYM("event"), Q("output")),
                                        l_list(&perm, 3, SYM("eq"), SYM("event"), Q("failed"))),
                                 l_list(&perm, 3, SYM("equal"), SYM("word"), STR(words[best].w))), 0.7);
        made++;
    }
    /* the error that keeps coming back */
    best = -1;
    for (int i = 0; i < nerrs; i++)
        if (errs[i].count >= 3 && (best < 0 || errs[i].count > errs[best].count)) {
            char l[96];
            error_literal(errs[i].piece, l, sizeof l);
            if (!mentions(l)) best = i;
        }
    if (best >= 0 && made < 2) {
        char lit[96];
        error_literal(errs[best].piece, lit, sizeof lit);
        snprintf(name, sizeof name, "error-%d", generation);
        new_rule(2, name, l_list(&perm, 3, SYM("and"), l_list(&perm, 3, SYM("eq"), SYM("event"), Q("output")),
                                 l_list(&perm, 3, SYM("contains"), SYM("output"), STR(lit))), 0.8);
        made++;
    }
    /* a night owl */
    int have_night = 0;
    for (int r = 0; r < nrules; r++) if (rules[r].kind == 3) have_night = 1;
    if (!have_night && night_cmds >= 30 && night_cmds * 10 >= all_cmds && made < 2) {
        new_rule(3, "night-owl", l_list(&perm, 4, SYM("and"), l_list(&perm, 3, SYM("eq"), SYM("event"), Q("typed")),
                                        l_list(&perm, 3, SYM("<"), SYM("hour"), NUM(5)),
                                        l_list(&perm, 3, SYM(">"), SYM("fail-streak"), NUM(0))), 0.5);
        made++;
    }
    return made;
}

/* all the nodes of an expression, so one can be picked at random */
static int collect(LCell *e, LCell **out, int n, int max) {
    if (!e || n >= max) return n;
    out[n++] = e;
    if (e->t == L_CONS && !l_sym_is(e->car, "quote"))
        for (LCell *p = e->cdr; p; p = p->cdr) n = collect(p->car, out, n, max);
    return n;
}

static LCell *extra_condition(void) {
    switch (random() % 7) {
    case 0: return l_list(&perm, 3, SYM(">"), SYM("fail-streak"), NUM(0));
    case 1: return l_list(&perm, 3, SYM("<"), SYM("hour"), NUM(6));
    case 2: return l_list(&perm, 3, SYM(">="), SYM("hour"), NUM(18));
    case 3: return l_list(&perm, 2, SYM("not"), SYM("repeat"));
    case 4: return SYM("repeat");
    case 5: return l_list(&perm, 3, SYM(">"), SYM("uses"), NUM(20));
    default: return l_list(&perm, 3, SYM(">"), SYM("duration"), NUM(10));
    }
}

/* genetic programming on the condition: one small change, in a copy */
static LCell *mutate_when(const LCell *when) {
    LCell *c = l_copy(&perm, when);
    LCell *nodes[256];
    int n = collect(c, nodes, 0, 256);
    for (int tries = 0; tries < 8; tries++) {
        LCell *x = nodes[random() % n];
        double r = frand();
        if (x->t == L_STR && strchr(x->s, ' ') && r < 0.6) {       /* more general: a word less */
            char s[256];
            snprintf(s, sizeof s, "%s", x->s);
            char *sp = random() % 2 ? strrchr(s, ' ') : NULL;
            if (sp) *sp = 0;
            else { char *f = strchr(s, ' '); memmove(s, f + 1, strlen(f + 1) + 1); }
            if (strlen(s) >= 6) { x->s = perm_str(s); return c; }
        } else if (x->t == L_NUM) {                                /* a threshold moves */
            double v = x->num + (random() % 2 ? 1 : -1) * (1 + (double)(random() % 3));
            x->num = v < 0 ? 0 : v;
            return c;
        } else if (x->t == L_CONS && l_sym_is(x->car, "quote") && x->cdr && x->cdr->car && x->cdr->car->t == L_SYM) {
            static const char *const EV[] = { "typed", "output", "failed", "done" };
            const char *e = EV[random() % 4];
            if (l_sym_is(x->cdr->car, e)) continue;
            x->cdr->car = SYM(e);                                  /* the moment changes */
            return c;
        } else if (x->t == L_CONS && l_sym_is(x->car, "and")) {
            int args = l_len(x) - 1;
            if (args >= 3 && r < 0.5) {                            /* a condition dropped */
                int k = 2 + (int)(random() % (args - 1));
                LCell *p = x;
                for (int i = 0; i < k - 1 && p->cdr; i++) p = p->cdr;
                if (p->cdr) { p->cdr = p->cdr->cdr; return c; }
            } else if (args < 5) {                                  /* a condition added */
                LCell *p = x;
                while (p->cdr) p = p->cdr;
                p->cdr = l_cons(&perm, extra_condition(), NULL);
                return c;
            }
        }
    }
    return c;
}

/* first sentence of one line, the rest of another: a new line from two good ones */
static const char *splice(const char *a, const char *b) {
    const char *ea = strstr(a, ". "), *eb = strstr(b, ". ");
    if (!ea || !eb) return NULL;
    char out[400];
    snprintf(out, sizeof out, "%.*s. %s", (int)(ea - a), a, eb + 2);
    if (strlen(out) > 200 || !strcmp(out, a) || !strcmp(out, b)) return NULL;
    return perm_str(out);
}

static LCell *mutate_say(const Rule *parent) {
    LCell *s = l_copy(&perm, parent->say);
    if (!s || s->t != L_CONS || !s->car || s->car->t != L_STR) return s;   /* an expression: kept */
    int n = l_len(s);
    double r = frand();
    const char *line = NULL;
    if (r < 0.4) {                                  /* splice with a line of a fit rule of the same kind */
        for (int tries = 0; tries < 10 && !line; tries++) {
            const Rule *o = &rules[random() % nrules];
            if (o->kind != parent->kind || o->fitness < 0 || !o->say || o->say->t != L_CONS) continue;
            LCell *ol = l_nth(o->say, (int)(random() % l_len(o->say)));
            LCell *ml = l_nth(s, (int)(random() % n));
            if (ol && ml && ol->t == L_STR && ml->t == L_STR) line = splice(ml->s, ol->s);
        }
    }
    if (!line && ntpl[parent->kind]) line = tpl[parent->kind][random() % ntpl[parent->kind]];
    if (!line) return s;
    for (LCell *p = s; p; p = p->cdr) if (p->car && p->car->t == L_STR && !strcmp(p->car->s, line)) return s;
    if (n < 4) {                                    /* add it, or replace one */
        LCell *p = s;
        while (p->cdr) p = p->cdr;
        p->cdr = l_cons(&perm, STR(line), NULL);
    } else l_nth(s, (int)(random() % n))->s = perm_str(line);
    return s;
}

/* a child is only kept if its condition runs without errors on a few made-up moments */
static int sane(LCell *when) {
    static const char *const EV[] = { "typed", "output", "failed", "done" };
    for (int i = 0; i < 4; i++) {
        MindVars v = { EV[i], "make all", "main.c:3: error: expected ';' before 'return'", 2, 0, i & 1, 3, 12 };
        const char *err = NULL;
        eval_when(when, &v, &err);
        la_free(&scratch);
        if (err) return 0;
    }
    return 1;
}

int mind_dream(char *report, size_t cap, char *quip, size_t qcap) {
    if (!loaded) load();
    int retired = 0, born = 0, invented = 0, promoted = 0;
    /* fit lines become templates for future rules */
    for (int i = 0; i < nrules; i++)
        if (rules[i].fitness >= 3 && rules[i].say && rules[i].say->t == L_CONS)
            for (LCell *p = rules[i].say; p; p = p->cdr)
                if (p->car && p->car->t == L_STR && ntpl[rules[i].kind] < MAX_TPL) {
                    int had = ntpl[rules[i].kind];
                    add_tpl(rules[i].kind, p->car->s);
                    promoted += ntpl[rules[i].kind] > had;
                }
    /* the unfit retire */
    for (int i = 0; i < nrules;) {
        Rule *r = &rules[i];
        if (r->fitness <= -2 || (r->fired >= 6 && r->fitness < -0.5)) { rules[i] = rules[--nrules]; retired++; }
        else i++;
    }
    /* the fit reproduce */
    int n0 = nrules;
    for (int i = 0; i < n0 && nrules < MAX_RULES; i++) {
        Rule *p = &rules[i];
        if (p->fitness < 1.5 || p->fired < 2) continue;
        LCell *w = NULL;
        for (int tries = 0; tries < 6 && !w; tries++) {
            w = mutate_when(p->when);
            for (int k = 0; k < nrules && w; k++) if (l_equal(w, rules[k].when)) w = NULL;   /* nothing new */
            if (w && !sane(w)) w = NULL;
        }
        if (!w) continue;
        Rule *c = &rules[nrules++];
        memset(c, 0, sizeof *c);
        char base[40];
        snprintf(base, sizeof base, "%.30s", p->name);
        char *dot = strchr(base, '.');
        if (dot) *dot = 0;
        snprintf(c->name, sizeof c->name, "%s.g%d", base, generation + 1);
        c->kind = p->kind;
        c->born = generation + 1;
        c->weight = p->weight;
        c->when = w;
        c->say = mutate_say(p);
        c->last_line = -1;
        p->fitness -= 1;                           /* having a child costs */
        born++;
    }
    invented = invent();
    int replayed = quipnet_dream();
    generation++;
    observations = 0;
    int changed = retired + born + invented + promoted + (replayed > 0);
    snprintf(report, cap, "she developed: generation %d, %d rule%s invented, %d evolved, %d retired, %d line%s "
                          "promoted; her network replayed %d memor%s (%d rules in mind.lisp)",
             generation, invented, invented == 1 ? "" : "s", born, retired, promoted, promoted == 1 ? "" : "s",
             replayed, replayed == 1 ? "y" : "ies", nrules);
    quip[0] = 0;
    if (changed) {
        MindVars v = { "idle", "", "", 0, 0, 0, 12, 0 };
        fill(DREAMS[random() % (sizeof DREAMS / sizeof *DREAMS)], &v, quip, qcap);
    }
    compact();
    return changed;
}

const char *mind_broken_note(void) { return broken_note; }
