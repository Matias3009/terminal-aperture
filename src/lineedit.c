/* lineedit.c - the chat's input line (see lineedit.h). */
#define _XOPEN_SOURCE 700
#include "lineedit.h"

#include <errno.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/stat.h>
#include <termios.h>
#include <unistd.h>

#define HIST_MAX 500

static int clicks_on;          /* otherwise clicks are dropped (in games, for example) */
static char kept[4096];        /* the line being typed when a click came, given back next time */

void le_set_clicks(int on) { clicks_on = on; }

static char *hist[HIST_MAX];
static int nhist, loaded, dirty;

/* ---- history ----------------------------------------------------------------- */

static void hist_path(char *out, size_t cap) {
    const char *xdg = getenv("XDG_CONFIG_HOME"), *home = getenv("HOME");
    out[0] = 0;
    if (xdg && *xdg) snprintf(out, cap, "%s/aperture/chatglad_history", xdg);
    else if (home && *home) snprintf(out, cap, "%s/.config/aperture/chatglad_history", home);
}

static void hist_push(const char *line) {
    if (!*line || (nhist && !strcmp(hist[nhist - 1], line))) return;
    if (nhist == HIST_MAX) {
        free(hist[0]);
        memmove(hist, hist + 1, sizeof *hist * (HIST_MAX - 1));
        nhist--;
    }
    char *d = strdup(line);
    if (d) hist[nhist++] = d;
}

static void hist_load(void) {
    if (loaded) return;
    loaded = 1;
    char path[PATH_MAX];
    hist_path(path, sizeof path);
    FILE *f = path[0] ? fopen(path, "r") : NULL;
    if (!f) return;
    char line[4096];
    while (fgets(line, sizeof line, f)) {
        line[strcspn(line, "\r\n")] = 0;
        hist_push(line);
    }
    fclose(f);
}

void le_history_add(const char *line) {
    hist_load();
    if (!strncmp(line, "/click ", 7)) return;
    hist_push(line);
    dirty = 1;
    le_history_save();
}

void le_history_save(void) {
    if (!dirty) return;
    char path[PATH_MAX], tmp[PATH_MAX + 8];
    hist_path(path, sizeof path);
    if (!path[0]) return;
    for (char *p = path + 1; *p; p++)                  /* make the folders */
        if (*p == '/') { *p = 0; mkdir(path, 0755); *p = '/'; }
    snprintf(tmp, sizeof tmp, "%s.tmp", path);
    FILE *f = fopen(tmp, "w");
    if (!f) return;
    chmod(tmp, 0600);                                   /* what you typed is yours */
    for (int i = 0; i < nhist; i++) fprintf(f, "%s\n", hist[i]);
    if (fclose(f) == 0) rename(tmp, path);
    dirty = 0;
}

/* ---- editing ----------------------------------------------------------------- */

typedef struct {
    char *buf;
    size_t cap, len, pos;          /* bytes */
    const char *prompt;
    int pcols, cols;
    int cur_row, rows;             /* rows used last time, and the row the cursor is on */
} Ed;

static int is_cont(unsigned char c) { return (c & 0xc0) == 0x80; }

static int width(const char *s, size_t n) {          /* columns: one per character */
    int w = 0;
    for (size_t i = 0; i < n; i++) if (!is_cont((unsigned char)s[i])) w++;
    return w;
}

static void refresh(Ed *e) {
    struct winsize ws;
    e->cols = ioctl(1, TIOCGWINSZ, &ws) == 0 && ws.ws_col > 0 ? ws.ws_col : 80;
    char out[16384];
    size_t o = 0;
    /* back to the first row of the input, clear it all */
    if (e->cur_row > 0) o += (size_t)snprintf(out + o, sizeof out - o, "\033[%dA", e->cur_row);
    o += (size_t)snprintf(out + o, sizeof out - o, "\r\033[J%s", e->prompt);
    size_t n = e->len < sizeof out - o - 64 ? e->len : sizeof out - o - 64;
    memcpy(out + o, e->buf, n);
    o += n;
    int total = e->pcols + width(e->buf, e->len);
    int end_row = total / e->cols;
    if (total > 0 && total % e->cols == 0) {           /* the terminal waits to wrap: make it */
        o += (size_t)snprintf(out + o, sizeof out - o, "\n");
    }
    int at = e->pcols + width(e->buf, e->pos);
    int row = at / e->cols, col = at % e->cols;
    if (end_row > row) o += (size_t)snprintf(out + o, sizeof out - o, "\033[%dA", end_row - row);
    o += (size_t)snprintf(out + o, sizeof out - o, "\r");
    if (col) o += (size_t)snprintf(out + o, sizeof out - o, "\033[%dC", col);
    if (write(1, out, o) < 0) { /* nothing to do */ }
    e->cur_row = row;
    e->rows = end_row + 1;
}

static void insert(Ed *e, const char *s, size_t n) {
    if (e->len + n + 1 > e->cap) return;
    memmove(e->buf + e->pos + n, e->buf + e->pos, e->len - e->pos);
    memcpy(e->buf + e->pos, s, n);
    e->len += n;
    e->pos += n;
    e->buf[e->len] = 0;
}

static size_t prev_char(Ed *e, size_t p) { while (p > 0) { p--; if (!is_cont((unsigned char)e->buf[p])) break; } return p; }
static size_t next_char(Ed *e, size_t p) { if (p < e->len) p++; while (p < e->len && is_cont((unsigned char)e->buf[p])) p++; return p; }

static void erase(Ed *e, size_t from, size_t to) {
    if (to <= from) return;
    memmove(e->buf + from, e->buf + to, e->len - to);
    e->len -= to - from;
    e->buf[e->len] = 0;
    e->pos = from;
}

static void set_line(Ed *e, const char *s) {
    size_t n = strlen(s);
    if (n >= e->cap) n = e->cap - 1;
    memcpy(e->buf, s, n);
    e->buf[n] = 0;
    e->len = e->pos = n;
}

static int read_byte(unsigned char *c) {
    for (;;) {
        ssize_t r = read(0, c, 1);
        if (r == 1) return 1;
        if (r < 0 && errno == EINTR) return -1;       /* Ctrl+C (SIGINT, no restart) */
        return 0;
    }
}

int le_read(const char *prompt, int prompt_cols, char *buf, size_t cap) {
    if (!isatty(0) || !isatty(1)) {
        fputs(prompt, stdout);
        fflush(stdout);
        if (!fgets(buf, (int)cap, stdin)) return feof(stdin) ? 0 : -1;
        buf[strcspn(buf, "\r\n")] = 0;
        return 1;
    }
    hist_load();
    struct termios old, raw;
    if (tcgetattr(0, &old) != 0) {
        fputs(prompt, stdout);
        fflush(stdout);
        if (!fgets(buf, (int)cap, stdin)) return 0;
        buf[strcspn(buf, "\r\n")] = 0;
        return 1;
    }
    raw = old;
    raw.c_lflag &= ~(tcflag_t)(ICANON | ECHO | IEXTEN);   /* signals stay: Ctrl+C and Ctrl+Z work as usual */
    raw.c_iflag &= ~(tcflag_t)(IXON | ICRNL);
    raw.c_cc[VMIN] = 1;
    raw.c_cc[VTIME] = 0;
    tcsetattr(0, TCSADRAIN, &raw);

    Ed e = { buf, cap, 0, 0, prompt, prompt_cols, 80, 0, 1 };
    buf[0] = 0;
    if (kept[0]) {                             /* what was typed before a click */
        snprintf(buf, cap, "%s", kept);
        e.len = e.pos = strlen(buf);
        kept[0] = 0;
    }
    char saved[4096] = "";                     /* the line being typed, while browsing history */
    int hi = nhist;
    int result = 1, click = -1;
    refresh(&e);
    for (;;) {
        unsigned char c;
        int r = read_byte(&c);
        if (r <= 0) { result = r < 0 ? -1 : 0; break; }
        if (c == '\r' || c == '\n') break;
        if (c == 4) {                          /* Ctrl+D */
            if (!e.len) { result = 0; break; }
            erase(&e, e.pos, next_char(&e, e.pos));
        } else if (c == 1) e.pos = 0;          /* Ctrl+A */
        else if (c == 5) e.pos = e.len;        /* Ctrl+E */
        else if (c == 21) erase(&e, 0, e.pos); /* Ctrl+U */
        else if (c == 11) erase(&e, e.pos, e.len);   /* Ctrl+K */
        else if (c == 23) {                    /* Ctrl+W: the word before the cursor */
            size_t p = e.pos;
            while (p > 0 && e.buf[p - 1] == ' ') p--;
            while (p > 0 && e.buf[p - 1] != ' ') p--;
            erase(&e, p, e.pos);
        } else if (c == 127 || c == 8) {       /* Backspace */
            if (e.pos) erase(&e, prev_char(&e, e.pos), e.pos);
        } else if (c == 12) {                  /* Ctrl+L */
            if (write(1, "\033[H\033[2J", 7) < 0) { /* */ }
            e.cur_row = 0;
        } else if (c == 27) {                  /* escape sequences */
            unsigned char a, b;
            if (read_byte(&a) <= 0) continue;
            if (a != '[' && a != 'O') continue;
            if (read_byte(&b) <= 0) continue;
            if (a == 'O' || (b >= 'A' && b <= 'Z')) {
                if (b == 'C') e.pos = next_char(&e, e.pos);
                else if (b == 'D') e.pos = prev_char(&e, e.pos);
                else if (b == 'H') e.pos = 0;
                else if (b == 'F') e.pos = e.len;
                else if (b == 'A' || b == 'B') {
                    if (hi == nhist) snprintf(saved, sizeof saved, "%s", e.buf);
                    if (b == 'A' && hi > 0) hi--;
                    else if (b == 'B' && hi < nhist) hi++;
                    else continue;
                    set_line(&e, hi == nhist ? saved : hist[hi]);
                }
            } else if (b >= '0' && b <= '9') {
                /* ESC [ number (; number) ~ : Home, End, Delete, or a click from aperture */
                int n1 = b - '0', n2 = -1;
                unsigned char d;
                int ok = 1;
                for (;;) {
                    if (read_byte(&d) <= 0) { ok = 0; break; }
                    if (d >= '0' && d <= '9') { if (n2 < 0) n1 = n1 * 10 + (d - '0'); else n2 = n2 * 10 + (d - '0'); }
                    else if (d == ';' && n2 < 0) n2 = 0;
                    else break;
                }
                if (!ok || d != '~') continue;
                if (n1 == 7770 && n2 >= 0) {          /* a click */
                    if (!clicks_on) continue;
                    click = n2;
                    break;
                }
                if (n1 == 1 || n1 == 7) e.pos = 0;
                else if (n1 == 4 || n1 == 8) e.pos = e.len;
                else if (n1 == 3) erase(&e, e.pos, next_char(&e, e.pos));
            }
        } else if (c >= 32 || c == '\t') {
            char ch = c == '\t' ? ' ' : (char)c;
            insert(&e, &ch, 1);
        }
        refresh(&e);
    }
    /* leave the cursor after the line */
    e.pos = e.len;
    if (click >= 0) { snprintf(kept, sizeof kept, "%s", buf); e.len = e.pos = 0; buf[0] = 0; }
    refresh(&e);
    if (click >= 0) snprintf(buf, cap, "/click %d", click);
    if (write(1, "\r\n", 2) < 0) { /* */ }
    tcsetattr(0, TCSADRAIN, &old);
    return result;
}
