/* aperture - a terminal emulator for the enrichment center.
 *
 * Runs your shell in a pseudo-terminal, emulates an xterm inside an
 * ncurses window, and surrounds it with a typed commentary log and an
 * animated ASCII iris, in the style of an old end-credits computer. */
#ifndef _XOPEN_SOURCE_EXTENDED
#define _XOPEN_SOURCE_EXTENDED 1
#endif
#ifndef _DEFAULT_SOURCE
#define _DEFAULT_SOURCE 1
#endif
#include <ncursesw/curses.h>

#include <errno.h>
#include <fcntl.h>
#include <langinfo.h>
#include <locale.h>
#include <math.h>
#include <poll.h>
#include <pwd.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>
#include <wchar.h>
#if defined(__APPLE__) || defined(__FreeBSD__) || defined(__OpenBSD__) || defined(__NetBSD__)
#include <util.h>
#else
#include <pty.h>
#endif

#include "art.h"
#include "fetch.h"
#include "glados.h"
#include "voice.h"
#include "quipnet.h"
#include "mind.h"
#include "vt.h"

#define VERSION "1.0"
#define CTRL_RBRACKET 0x1d          /* ^]  : command prefix */
#define MIN(a, b) ((a) < (b) ? (a) : (b))
#define MAX(a, b) ((a) > (b) ? (a) : (b))
#define CLAMP(v, lo, hi) ((v) < (lo) ? (lo) : (v) > (hi) ? (hi) : (v))

/* ---- themes ---------------------------------------------------------------
 * Colours are xterm-256 indices, with an 8-colour fallback for terminals
 * that only have the basics (such as the Linux console).                   */
typedef struct {
    const char *name;
    int mono;                    /* fold every program colour into shades of fg */
    short bg, fg, bold, dim;
    short border_term, border_log, log_fg, log_sys, art_lo, art_hi, bar_fg, bar_bg;
    short shades[6];             /* dark -> bright, for mono mode */
    short ansi[16];              /* how the 16 basic colours look on this background */
    short bg8, fg8, log8, art8;  /* 8-colour fallback */
    short map8[8];               /* basic program colours on this background */
} Theme;

static const Theme THEMES[] = {
    { "amber", 1, 16, 214, 220, 136, 172, 172, 214, 136, 136, 220, 16, 214,
      { 94, 130, 136, 172, 214, 228 }, { 0 }, COLOR_BLACK, COLOR_YELLOW, COLOR_YELLOW, COLOR_YELLOW,
      { 0, 1, 2, 3, 4, 5, 6, 7 } },
    { "chamber", 0, 61, 221, 227, 186, 221, 211, 218, 183, 178, 227, 17, 221,
      { 0 }, { 17, 210, 157, 228, 153, 219, 159, 255, 60, 203, 121, 227, 117, 213, 123, 231 }, COLOR_BLUE, COLOR_YELLOW, COLOR_MAGENTA, COLOR_YELLOW,
      { 0, 1, 2, 3, 7, 5, 6, 7 } },
    { "lab", 0, 234, 254, 231, 245, 67, 81, 159, 245, 67, 81, 16, 81,
      { 0 }, { 238, 167, 114, 221, 75, 176, 80, 252, 244, 203, 120, 227, 111, 213, 87, 231 }, COLOR_BLACK, COLOR_WHITE, COLOR_CYAN, COLOR_CYAN,
      { 0, 1, 2, 3, 4, 5, 6, 7 } },
};
#define NTHEMES ((int)(sizeof THEMES / sizeof *THEMES))

/* ---- application state ------------------------------------------------- */
typedef struct {
    VT *vt;
    int master;
    pid_t child;
    int dead, exit_status;
    char **cmd;                    /* command to run, NULL = login shell */
    char shell[256];

    int theme, panel, quiet;
    int c256;                      /* host terminal has 256 colours */
    int c16;                       /* host has real bright colours 8-15 (else bright = bold) */

    /* layout */
    int H, W, side;
    int tx, ty, trows, tcols;      /* terminal area */
    int mw;                        /* main panel width */
    int sx, logh, arth, sw;        /* side panel */

    int prefix;                    /* ^] was pressed */
    int scroll_mode, offset;       /* scrollback view */
    int mouse_on;                  /* clicks captured (only while chatglad asks for them) */
    char *clip;                    /* chatglad's last copy, pasted with ^] v */

    Art art;
    ArtShape art_override;
    double art_until;
    double flash_until;            /* a build error: the art and the bar's corner flash red */
    int building;                  /* the last command compiles something */
    Log log;

    /* her voice for the remarks (^] s; make PROFILE=1 or make voice) */
    int voice_on, voice_tried;

    /* commentary bookkeeping */
    char inbuf[512];
    int inlen, in_uncertain;
    char outline[512];
    int outlen;
    double last_submit, last_quip, last_key, last_output;
    int cmd_commented, success_checked, idle_count, bells_seen;
    double next_idle;

    /* what the quip network knows about the session (quipnet.h) */
    char cmd_line[512], prev_line[512];
    int cmd_failed, cmd_build, out_event;        /* this command: errors seen, compiles, error remark tried */
    int fail_streak, ok_streak, prev_failed, prev_build_failed, late_said;
    double quip_times[8];                        /* her last remarks, for "talkative lately" */
    double dismissals, dismissed_at;             /* the subject silencing her, fading over ~10 minutes */
    int net_debug;                               /* APERTURE_QUIPNET_DEBUG=1: its choices in the log */

    /* her own rules (mind.h): the one behind her last remark, and when she last developed */
    int last_rule;
    double rule_at, last_dream, last_tick;

    /* boot */
    int booting, boot_i;
    double boot_next;

    char shim_dir[512];            /* session-only wrappers put first in PATH */
    int no_shims;

    char user[64], host[64];
    int subject;
    double t0;
    int running;
} App;

static App A;

static double now_s(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return ts.tv_sec + ts.tv_nsec / 1e9;
}

static double elapsed(void) { return now_s() - A.t0; }

/* ---- colour handling ---------------------------------------------------- */

static void xterm_rgb(int idx, int *r, int *g, int *b) {
    static const unsigned char base[16][3] = {
        {0,0,0},{205,0,0},{0,205,0},{205,205,0},{0,0,238},{205,0,205},{0,205,205},{229,229,229},
        {127,127,127},{255,0,0},{0,255,0},{255,255,0},{92,92,255},{255,0,255},{0,255,255},{255,255,255},
    };
    if (idx < 16) { *r = base[idx][0]; *g = base[idx][1]; *b = base[idx][2]; return; }
    if (idx < 232) {
        static const int lv[6] = { 0, 95, 135, 175, 215, 255 };
        idx -= 16; *r = lv[idx / 36]; *g = lv[(idx / 6) % 6]; *b = lv[idx % 6]; return;
    }
    *r = *g = *b = 8 + (idx - 232) * 10;
}

static void color_rgb(uint32_t c, int *r, int *g, int *b) {
    if (COL_KIND(c) == COL_RGB) { *r = (c >> 16) & 255; *g = (c >> 8) & 255; *b = c & 255; }
    else xterm_rgb((int)(c & 255), r, g, b);
}

static int nearest_256(int r, int g, int b) {
    int q[3] = { r, g, b }, idx[3];
    for (int i = 0; i < 3; i++) idx[i] = q[i] < 48 ? 0 : q[i] < 115 ? 1 : (q[i] - 35) / 40;
    int cube = 16 + idx[0] * 36 + idx[1] * 6 + idx[2];
    int gray = (r + g + b) / 3, gi = gray > 238 ? 23 : gray < 8 ? 0 : (gray - 8) / 10;
    int cr, cg, cb, gr, gg, gb;
    xterm_rgb(cube, &cr, &cg, &cb); xterm_rgb(232 + gi, &gr, &gg, &gb);
    int dc = (cr - r) * (cr - r) + (cg - g) * (cg - g) + (cb - b) * (cb - b);
    int dg = (gr - r) * (gr - r) + (gg - g) * (gg - g) + (gb - b) * (gb - b);
    return dg < dc ? 232 + gi : cube;
}

static int nearest_16(int r, int g, int b) {
    int best = 0, bd = 1 << 30;
    for (int i = 0; i < 16; i++) {
        int cr, cg, cb;
        xterm_rgb(i, &cr, &cg, &cb);
        int d = (cr - r) * (cr - r) + (cg - g) * (cg - g) + (cb - b) * (cb - b);
        if (d < bd) { bd = d; best = i; }
    }
    return best;
}

static int basic16(uint32_t c) {
    if (COL_KIND(c) == COL_PAL && (c & 255) < 16) return (int)(c & 255);
    int r, g, b;
    color_rgb(c, &r, &g, &b);
    return nearest_16(r, g, b);
}

static double luma(uint32_t c) {
    int r, g, b;
    color_rgb(c, &r, &g, &b);
    return (0.2126 * r + 0.7152 * g + 0.0722 * b) / 255.0;
}

static const Theme *T(void) { return &THEMES[A.theme]; }

/* theme colour (256 index) -> host colour */
static short tc(short c256, short c8) { return A.c256 ? c256 : c8; }

static int pair_for(short fg, short bg) {
    int p = alloc_pair(fg, bg);
    return p < 0 ? 0 : p;
}

/* Resolve a cell's colours/attributes into an ncurses pair and attrs. */
static void cell_style(const Cell *c, int *pair, attr_t *at) {
    const Theme *t = T();
    short fg, bg;
    attr_t a = 0;
    uint16_t ca = c->attr;

    if (ca & AT_BOLD) a |= A_BOLD;
    if (ca & AT_DIM) a |= A_DIM;
    if (ca & AT_UNDER) a |= A_UNDERLINE;
    if (ca & AT_REVERSE) a |= A_REVERSE;
    if (ca & AT_BLINK) a |= A_BLINK;
#ifdef A_ITALIC
    if (ca & AT_ITALIC) a |= A_ITALIC;
#endif

    if (!A.c256) {
        /* Basic terminals such as the Linux console (the Ctrl+Alt+F1..F6
         * ttys): only 8 colours, bright ones reached through bold, no dim.
         * Program colours are kept, even in mono themes, because 8 colours
         * leave no shades to tell things apart with. */
        int bright = 0;
        bg = c->bg == COL_DEFAULT ? t->bg8 : (short)(basic16(c->bg) % 8);
        if (c->fg == COL_DEFAULT) fg = t->fg8;
        else {
            int i = basic16(c->fg);
            bright = i >= 8;
            fg = t->map8[i % 8];
        }
        if (bright) { if (A.c16) fg += 8; else a |= A_BOLD; }
        /* never draw text in its own background colour; bold black is the
         * console's dark grey and stays visible on black */
        int boldblack = (fg % 8 == COLOR_BLACK) && (a & A_BOLD);
        if (fg % 8 == bg && !boldblack)
            fg = bg == t->bg8 ? t->fg8
               : (bg == COLOR_BLACK || bg == COLOR_BLUE || bg == COLOR_RED || bg == COLOR_MAGENTA) ? COLOR_WHITE
               : COLOR_BLACK;
        a &= ~(attr_t)A_DIM;
    } else if (t->mono) {
        if (c->fg == COL_DEFAULT) fg = (ca & AT_BOLD) ? t->bold : t->fg;
        else {
            double l = luma(c->fg);
            if (l < 0.08) fg = 16;
            else fg = t->shades[CLAMP((int)(l * 5.99), 0, 5)];
            if (ca & AT_BOLD) fg = t->bold;
        }
        if (c->bg == COL_DEFAULT) bg = t->bg;
        else {
            double l = luma(c->bg);
            if (l < 0.02) bg = t->bg;                 /* true black stays black */
            else if (l < 0.25) bg = t->shades[0];
            else if (l < 0.45) bg = t->shades[1];
            else { bg = t->shades[4]; fg = 16; }
        }
    } else {
        int r, g, b;
        if (c->fg == COL_DEFAULT) fg = (ca & AT_BOLD) ? t->bold : t->fg;
        else if (COL_KIND(c->fg) == COL_PAL) fg = (c->fg & 255) < 16 ? t->ansi[c->fg & 255] : (short)(c->fg & 255);
        else { color_rgb(c->fg, &r, &g, &b); fg = (short)nearest_256(r, g, b); }
        if (c->bg == COL_DEFAULT) bg = t->bg;
        else if (COL_KIND(c->bg) == COL_PAL) bg = (c->bg & 255) < 16 ? t->ansi[c->bg & 255] : (short)(c->bg & 255);
        else { color_rgb(c->bg, &r, &g, &b); bg = (short)nearest_256(r, g, b); }
    }
    *pair = pair_for(fg, bg);
    *at = a;
}

static void put_wc(int y, int x, wchar_t ch, attr_t at, int pair) {
    cchar_t cc;
    wchar_t s[2] = { ch, 0 };
    setcchar(&cc, s, at, 0, &pair);
    mvadd_wch(y, x, &cc);
}

static void put_str(int y, int x, int maxw, const char *s, attr_t at, int pair) {
    attr_set(at, 0, &pair);
    mvaddnstr(y, x, s, maxw);
    attr_set(A_NORMAL, 0, NULL);
}

/* ---- layout ------------------------------------------------------------- */

static void layout(void) {
    getmaxyx(stdscr, A.H, A.W);
    int content_h = MAX(A.H - 1, 3);
    A.side = A.panel && A.W >= 90 && A.H >= 14;
    if (A.side) {
        A.sw = CLAMP(A.W * 36 / 100, 34, 66);
        A.mw = A.W - A.sw - 1;
        A.sx = A.mw + 1;
        A.logh = MAX(content_h * 42 / 100, 6);
        A.arth = content_h - A.logh;
    } else {
        A.mw = A.W; A.sw = 0;
    }
    A.ty = 1; A.tx = 2;
    A.trows = MAX(content_h - 2, 1);
    A.tcols = MAX(A.mw - 4, 1);
}

static void apply_size(void) {
    layout();
    vt_resize(A.vt, A.trows, A.tcols);
    if (A.master >= 0) {
        struct winsize ws = { .ws_row = (unsigned short)A.trows, .ws_col = (unsigned short)A.tcols };
        ioctl(A.master, TIOCSWINSZ, &ws);
    }
    A.offset = MIN(A.offset, A.vt->sb_len);
    clear();
}

/* ---- pty ---------------------------------------------------------------- */

static void write_all(const char *s, size_t n) {
    if (A.master < 0 || A.dead) return;
    while (n) {
        ssize_t w = write(A.master, s, n);
        if (w < 0) {
            if (errno == EINTR) continue;
            if (errno == EAGAIN) { struct pollfd p = { A.master, POLLOUT, 0 }; poll(&p, 1, 50); continue; }
            return;
        }
        s += w; n -= (size_t)w;
    }
}

static void on_reply(void *u, const char *buf, size_t len) { (void)u; write_all(buf, len); }

static int say(Quip q);
static int net_say(int event, Quip hint);
static void command_finished(int remark);
static void dismissed(double t);

static void on_text(void *u, uint32_t ch) {
    (void)u;
    if (ch == '\n') {
        A.outline[A.outlen] = 0;
        double t = elapsed();
        /* a compile error: a quick red flash, like a flinch (at most every ~0.6 s) */
        if (A.building && !A.vt->alt_active && t > A.flash_until + 0.25 && glados_is_build_error(A.outline))
            A.flash_until = t + 0.35;
        if (!A.vt->alt_active && !A.success_checked) {
            Quip q = glados_classify_output(A.outline);
            if (q != Q_NONE || (A.cmd_build && glados_is_build_error(A.outline))) {
                A.cmd_failed = 1;
                mind_observe_error(A.outline);   /* her journal: errors that keep coming back */
            }
            if (q == Q_NOTFOUND) {            /* gti, sl, claer: a typo rather than a missing program */
                char w[64] = "";
                sscanf(A.cmd_line, "%63s", w);
                if (glados_is_typo(w)) q = Q_TYPO;
            }
            if (q != Q_NONE && !A.out_event && t - A.last_submit < 4.0) {   /* the first error line asks */
                A.out_event = 1;
                if (net_say(QE_OUTPUT, q)) A.cmd_commented = 1;
            }
        }
        A.outlen = 0;
    } else if (ch < 0x80 && A.outlen < (int)sizeof A.outline - 1) {
        A.outline[A.outlen++] = (char)ch;
    }
}

/* Inside aperture, fastfetch and neofetch are answered by aperture's own
 * fetch (`aperture --fetch`), which draws the aperture logo and always fits
 * the terminal pane. This is done with small wrapper scripts in a temporary
 * folder put first in the PATH of aperture's shell only; nothing on the
 * system is changed and the folder is removed on exit. */
static const char *SHIM_NAMES[] = { "fastfetch", "neofetch", "aperture-fetch", "chatglad" };
#define NSHIMS ((int)(sizeof SHIM_NAMES / sizeof *SHIM_NAMES))

static int self_path(const char *argv0, char *out, size_t cap) {
    ssize_t n = readlink("/proc/self/exe", out, cap - 1);
    if (n > 0) { out[n] = 0; return 1; }
    if (strchr(argv0, '/')) return realpath(argv0, out) != NULL;
    const char *path = getenv("PATH");
    if (!path) return 0;
    char dir[4096];
    for (const char *p = path; *p;) {
        size_t len = strcspn(p, ":");
        snprintf(dir, sizeof dir, "%.*s/%s", (int)len, p, argv0);
        if (len && access(dir, X_OK) == 0 && realpath(dir, out)) return 1;
        p += len;
        if (*p == ':') p++;
    }
    return 0;
}

static volatile sig_atomic_t hangup;   /* SIGHUP/SIGTERM: the window closed or we were asked to stop */
static void on_hangup(int sig) { (void)sig; hangup = 1; }

static void shims_remove(void) {
    if (!A.shim_dir[0]) return;
    char path[700];
    /* a chatglad left in the background ends with the session */
    snprintf(path, sizeof path, "%s/chatglad.pid", A.shim_dir);
    FILE *pf = fopen(path, "r");
    if (pf) {
        long pid = 0;
        if (fscanf(pf, "%ld", &pid) == 1 && pid > 1) kill((pid_t)pid, SIGTERM);
        fclose(pf);
        unlink(path);
    }
    snprintf(path, sizeof path, "%s/chatglad.sock", A.shim_dir);
    unlink(path);
    for (int i = 0; i < NSHIMS; i++) {
        snprintf(path, sizeof path, "%s/%s", A.shim_dir, SHIM_NAMES[i]);
        unlink(path);
    }
    rmdir(A.shim_dir);
    A.shim_dir[0] = 0;
}

static void shims_create(const char *argv0) {
    char self[4096], quoted[8192];
    if (!self_path(argv0, self, sizeof self)) return;
    /* single-quote the path for sh */
    size_t q = 0;
    quoted[q++] = '\'';
    for (const char *p = self; *p && q < sizeof quoted - 6; p++) {
        if (*p == '\'') { memcpy(quoted + q, "'\\''", 4); q += 4; }
        else quoted[q++] = *p;
    }
    quoted[q++] = '\'';
    quoted[q] = 0;

    const char *tmp = getenv("TMPDIR");
    if (!tmp || !*tmp) tmp = "/tmp";
    snprintf(A.shim_dir, sizeof A.shim_dir, "%s/aperture-XXXXXX", tmp);
    if (!mkdtemp(A.shim_dir)) { A.shim_dir[0] = 0; return; }

    /* chatglad lives next to the aperture binary when it was built (make chat) */
    char chat[4200], chatq[8400];
    snprintf(chat, sizeof chat, "%s", self);
    char *slash = strrchr(chat, '/');
    if (slash) snprintf(slash + 1, sizeof chat - (size_t)(slash + 1 - chat), "chatglad");
    int have_chat = slash && access(chat, X_OK) == 0;
    q = 0;
    chatq[q++] = '\'';
    for (const char *p = chat; *p && q < sizeof chatq - 6; p++) {
        if (*p == '\'') { memcpy(chatq + q, "'\\''", 4); q += 4; }
        else chatq[q++] = *p;
    }
    chatq[q++] = '\'';
    chatq[q] = 0;

    char script[8600], path[700];
    for (int i = 0; i < NSHIMS; i++) {
        int len;
        if (!strcmp(SHIM_NAMES[i], "chatglad"))
            len = have_chat
                ? snprintf(script, sizeof script, "#!/bin/sh\n# Written by aperture for this session only.\nexec %s \"$@\"\n", chatq)
                : snprintf(script, sizeof script, "#!/bin/sh\n# Written by aperture for this session only.\n"
                           "echo \"chatglad is not built. Run 'make chat' (1.1 GB model) or 'make chat BIG=1' (2.5 GB, better) in the aperture source folder.\" >&2\n"
                           "exit 1\n");
        else
            len = snprintf(script, sizeof script, "#!/bin/sh\n# Written by aperture for this session only.\nexec %s --fetch \"$@\"\n", quoted);
        snprintf(path, sizeof path, "%s/%s", A.shim_dir, SHIM_NAMES[i]);
        int fd = open(path, O_WRONLY | O_CREAT | O_EXCL, 0755);
        int ok = fd >= 0 && write(fd, script, (size_t)len) == len;
        if (fd >= 0) close(fd);
        if (!ok) { shims_remove(); return; }
    }
}

static int spawn(void) {
    struct winsize ws = { .ws_row = (unsigned short)A.trows, .ws_col = (unsigned short)A.tcols };
    pid_t pid = forkpty(&A.master, NULL, NULL, &ws);
    if (pid < 0) { A.master = -1; return -1; }
    if (pid == 0) {
        setenv("TERM", "xterm-256color", 1);
        setenv("APERTURE_TERM", VERSION, 1);
        if (A.shim_dir[0]) setenv("APERTURE_SESSION", A.shim_dir, 1);   /* chatglad keeps its socket here */
        char ppid[24];
        snprintf(ppid, sizeof ppid, "%ld", (long)getppid());               /* aperture itself */
        setenv("APERTURE_PID", ppid, 1);
        unsetenv("COLUMNS"); unsetenv("LINES");
        if (A.shim_dir[0]) {
            const char *old = getenv("PATH");
            char *p = malloc(strlen(A.shim_dir) + (old ? strlen(old) : 0) + 2);
            if (p) { sprintf(p, "%s:%s", A.shim_dir, old ? old : "/usr/bin:/bin"); setenv("PATH", p, 1); }
        }
        signal(SIGPIPE, SIG_DFL);
        if (A.cmd) { execvp(A.cmd[0], A.cmd); }
        else {
            const char *base = strrchr(A.shell, '/');
            execl(A.shell, base ? base + 1 : A.shell, (char *)NULL);
        }
        fprintf(stderr, "aperture: cannot run %s: %s\r\n", A.cmd ? A.cmd[0] : A.shell, strerror(errno));
        _exit(127);
    }
    fcntl(A.master, F_SETFL, fcntl(A.master, F_GETFL) | O_NONBLOCK);
    A.child = pid; A.dead = 0;
    return 0;
}

static void child_died(void) {
    int st = 0;
    if (A.child > 0) waitpid(A.child, &st, 0);
    A.exit_status = WIFEXITED(st) ? WEXITSTATUS(st) : 128 + WTERMSIG(st);
    close(A.master);
    A.master = -1; A.child = 0; A.dead = 1;
    char msg[160];
    snprintf(msg, sizeof msg,
             "\r\n\033[0;1m[ session terminated, status %d. press q to leave aperture, r or Enter to respawn ]\033[0m\r\n",
             A.exit_status);
    vt_feed_str(A.vt, msg);
    say(Q_SHELLDIED);
}

static void read_pty(void) {
    char buf[65536];
    size_t total = 0;
    while (total < (1u << 20)) {
        ssize_t n = read(A.master, buf, sizeof buf);
        if (n > 0) { vt_feed(A.vt, buf, (size_t)n); total += (size_t)n; continue; }
        if (n < 0 && (errno == EAGAIN || errno == EINTR)) break;
        child_died();           /* EIO or EOF: the program has gone */
        break;
    }
    if (total) A.last_output = elapsed();
}

/* ---- commentary --------------------------------------------------------- */

/* ---- her voice ------------------------------------------------------------
 * The remarks can be read aloud with the same voice as chatglad's (Piper and the
 * GLaDOS filter). Piper and the voice live next to aperture (models/, from make
 * voice) or in PREFIX/share/aperture (make install). ^] s turns it on or off, and
 * the choice is kept in ~/.config/aperture/voice. */

static void voice_conf_path(char *out, size_t cap) {
    const char *x = getenv("XDG_CONFIG_HOME"), *h = getenv("HOME");
    if (x && *x) snprintf(out, cap, "%s/aperture/voice", x);
    else snprintf(out, cap, "%s/.config/aperture/voice", h ? h : ".");
}

static int voice_setup(char *why, size_t cap) {
    if (A.voice_tried) return voice_available();
    A.voice_tried = 1;
    char self[512] = "", dir[600];
    ssize_t n = readlink("/proc/self/exe", self, sizeof self - 1);
    if (n > 0) self[n] = 0;
    char *sl = strrchr(self, '/');
    if (sl) *sl = 0; else snprintf(self, sizeof self, ".");
    snprintf(dir, sizeof dir, "%s/models", self);                      /* the source tree */
    char probe[700];
    snprintf(probe, sizeof probe, "%s/voice.onnx", dir);
    if (access(probe, R_OK) != 0) snprintf(dir, sizeof dir, "%s/../share/aperture", self);   /* installed */
    int ok = voice_open(dir, why, cap);
    if (ok) voice_enable(1);
    return ok;
}

static void voice_save(int on) {
    char path[600], d[600];
    voice_conf_path(path, sizeof path);
    snprintf(d, sizeof d, "%s", path);
    char *sl = strrchr(d, '/');
    if (sl) { *sl = 0; char *p2 = strrchr(d, '/'); if (p2) { *p2 = 0; mkdir(d, 0755); *p2 = '/'; } mkdir(d, 0755); }
    FILE *f = fopen(path, "w");
    if (f) { fputs(on ? "on\n" : "off\n", f); fclose(f); }
}

static int voice_saved_on(void) {
    char path[600], v[8] = "";
    voice_conf_path(path, sizeof path);
    FILE *f = fopen(path, "r");
    if (!f) return 0;
    if (!fgets(v, sizeof v, f)) v[0] = 0;
    fclose(f);
    return !strncmp(v, "on", 2);
}

static void speak(const char *text) {
    /* chatglad open (it asks for clicks while it runs, until /exit or /bg): it has its own voice,
     * so the core log stays silent; its remarks are still written */
    if (!A.voice_on || A.vt->ai_speaking || A.vt->mouse_wanted) return;
    voice_begin();
    voice_feed(text, strlen(text));
    voice_feed("\n", 1);
    voice_end();
}

static void toggle_voice(double t) {
    char why[200] = "";
    if (!A.voice_on && !voice_setup(why, sizeof why)) {
        log_push(&A.log, t, 1, "no voice: %s. make PROFILE=1 (or make voice) gives her one.",
                 why[0] ? why : "Piper or the voice file is missing");
        return;
    }
    A.voice_on = !A.voice_on;
    voice_save(A.voice_on);
    if (A.voice_on) {
        log_push(&A.log, t, 1, "voice on: %s", voice_describe());
        const char *hello = "Oh good. Now I can say it out loud.";
        log_push(&A.log, t, 0, "%s", hello);
        speak(hello);
    } else {
        voice_stop();
        dismissed(t);
        log_push(&A.log, t, 1, "voice off. the silence is noted.");
    }
}

static int say(Quip q) {
    if (q == Q_NONE || A.quiet || A.log.muted) return 0;
    double t = elapsed();
    int alarm = glados_is_alarming(q);
    if (t - A.last_quip < (alarm ? 2.0 : 6.0)) return 0;
    A.last_quip = t;
    const char *quip = glados_quip(q);
    log_push(&A.log, t, 0, "%s", quip);
    speak(quip);
    if (alarm) { A.art_override = ART_HAZARD; A.art_until = t + 4.5; }
    if (q == Q_THANKS) { A.art_override = ART_HEART; A.art_until = t + 5; }
    return 1;
}

/* ---- the quip network decides when and what (quipnet.h) ------------------- */

static double faded_dismissals(double t) { return A.dismissals * exp(-(t - A.dismissed_at) / 600.0); }

/* ask the network about an event; a remark when it says so. 1 if she spoke */
static int net_say(int event, Quip hint) {
    if (A.quiet || A.log.muted || A.booting || A.vt->mouse_wanted) return 0;   /* chatglad open: she talks there */
    double t = elapsed();
    if (t - A.last_quip < 1.5) return 0;
    QnCtx c = { 0 };
    c.event = event;
    c.hint = hint;
    c.since_quip = t - A.last_quip;
    for (int i = 0; i < 8; i++) if (A.quip_times[i] > 0 && t - A.quip_times[i] < 300) c.recent_quips++;
    c.fail_streak = A.fail_streak;
    c.ok_streak = A.ok_streak;
    c.repeat = A.cmd_line[0] && !strcmp(A.cmd_line, A.prev_line);
    c.prev_failed = A.prev_failed;
    if (event == QE_FIN_OK || event == QE_FIN_FAIL)
        c.duration = (A.last_output > A.last_submit ? A.last_output : t) - A.last_submit;
    time_t now = time(NULL);
    struct tm *lt = localtime(&now);
    c.hour = lt ? lt->tm_hour : 12;
    c.late_said = A.late_said;
    c.is_build = A.cmd_build;
    c.prev_build_failed = A.prev_build_failed;
    c.dismissals = faded_dismissals(t);
    c.idle_count = A.idle_count;
    c.commented = A.cmd_commented;
    float p[QN_OUT];
    Quip q = quipnet_decide(&c, p);
    if (A.net_debug) {                        /* the three likeliest choices */
        static const char *const EV[] = { "typed", "output", "done", "failed", "idle", "ctrl-c", "bell" };
        int best[3] = { -1, -1, -1 };
        for (int o = 0; o < QN_OUT; o++)
            for (int k = 0; k < 3; k++)
                if (best[k] < 0 || p[o] > p[best[k]]) { memmove(best + k + 1, best + k, (size_t)(2 - k) * sizeof *best); best[k] = o; break; }
        char line[200];
        snprintf(line, sizeof line, "net %s: %s %.0f%% %s %.0f%% %s %.0f%% -> %s", EV[event],
                 quipnet_name(best[0]), p[best[0]] * 100, quipnet_name(best[1]), p[best[1]] * 100,
                 quipnet_name(best[2]), p[best[2]] * 100, q == Q_NONE ? "silent" : quipnet_name(q));
        const char *dbg = getenv("APERTURE_QUIPNET_DEBUG");
        FILE *f = dbg && dbg[0] == '/' ? fopen(dbg, "a") : NULL;   /* a path: to that file */
        if (f) { fprintf(f, "%s  [%s]\n", line, A.cmd_line); fclose(f); }
        else log_push(&A.log, t, 1, "%s", line);
    }
    /* her own rules: when the network wants a remark, one of hers may be the remark; when it
     * doesn't, a rule she is sure of may still speak, now and then */
    static const char *const MEV[] = { "typed", "output", "done", "failed", "idle", "ctrl-c", "bell" };
    MindVars mv = { MEV[event], A.cmd_line, event == QE_OUTPUT ? A.outline : "", A.fail_streak, A.ok_streak,
                    c.repeat, c.hour, c.duration };
    int rule = -1;
    double w = 0;
    const char *own = mind_line(&mv, &rule, &w);
    double r = (double)random() / ((double)RAND_MAX + 1.0);
    if (own && q != Q_NONE && !glados_is_alarming(q) && r < w / (1 + w)) { /* hers, then */ }
    else if (own && q == Q_NONE && t - A.last_quip > 10 && r < fmin(0.6, 0.3 * w) * exp(-c.dismissals)) { }
    else own = NULL;
    if (A.net_debug && own) {
        const char *dbg = getenv("APERTURE_QUIPNET_DEBUG");
        FILE *f = dbg && dbg[0] == '/' ? fopen(dbg, "a") : NULL;
        if (f) { fprintf(f, "  her rule %d (weight %.2f) speaks\n", rule, w); fclose(f); }
        else log_push(&A.log, t, 1, "her rule %d (weight %.2f) speaks", rule, w);
    }
    if (q == Q_NONE && !own) return 0;
    A.last_quip = t;
    memmove(A.quip_times + 1, A.quip_times, 7 * sizeof *A.quip_times);
    A.quip_times[0] = t;
    if (A.last_rule >= 0) mind_feedback(A.last_rule, 0.2);   /* the one before went unchallenged */
    A.last_rule = own ? rule : -1;
    A.rule_at = t;
    if (own) {
        log_push(&A.log, t, 0, "%s", own);
        speak(own);
        return 1;
    }
    if (q == Q_LATE) A.late_said = 1;
    const char *quip = glados_quip(q);
    log_push(&A.log, t, 0, "%s", quip);
    speak(quip);
    if (glados_is_alarming(q)) { A.art_override = ART_HAZARD; A.art_until = t + 4.5; }
    if (q == Q_THANKS) { A.art_override = ART_HEART; A.art_until = t + 5; }
    return 1;
}

/* the subject silenced her (cleared the log, muted her, turned off the voice): if it came soon
 * after a remark, that remark was unwelcome, and the network learns from it */
static void dismissed(double t) {
    if (t - A.last_quip > 20) return;
    quipnet_feedback(0);
    if (A.last_rule >= 0) { mind_feedback(A.last_rule, -1); A.last_rule = -1; }
    A.dismissals = faded_dismissals(t) + 1;
    A.dismissed_at = t;
}

/* a command came to an end (back at the prompt): its remark, then the streaks move on */
static void command_finished(int remark) {
    int failed = A.cmd_failed;
    if (remark && net_say(failed ? QE_FIN_FAIL : QE_FIN_OK, failed ? Q_ERROR : Q_SUCCESS)) A.cmd_commented = 1;
    if (failed) { A.fail_streak++; A.ok_streak = 0; }
    else { A.ok_streak++; A.fail_streak = 0; }
    A.prev_failed = failed;
    if (A.cmd_build) A.prev_build_failed = failed;
    mind_observe_result(failed);
    A.success_checked = 1;
}

/* Text on the cursor row after the last prompt marker, for when the typed
 * line is unknown (history recall, tab completion). */
static void screen_command(char *out, size_t cap) {
    const Cell *row = A.vt->scr + (size_t)A.vt->cy * A.vt->cols;
    char line[1024];
    int n = 0;
    for (int x = 0; x < A.vt->cols && n < (int)sizeof line - 1; x++)
        line[n++] = (row[x].ch && row[x].ch < 0x80) ? (char)row[x].ch : ' ';
    line[n] = 0;
    char *best = NULL;
    const char *marks[] = { "$ ", "# ", "% ", "> " };
    for (size_t i = 0; i < 4; i++) {
        char *p = line, *last = NULL;
        while ((p = strstr(p, marks[i]))) { last = p; p++; }
        if (last && (!best || last > best)) best = last;
    }
    snprintf(out, cap, "%.*s", (int)cap - 1, best ? best + 2 : line);
}

static int at_prompt(void) {
    const Cell *row = A.vt->scr + (size_t)A.vt->cy * A.vt->cols;
    int x = A.vt->cx;
    if (x < 2) return 0;
    uint32_t a = row[x - 2].ch, b = row[x - 1].ch;
    return (b == ' ' || b == 0) && (a == '$' || a == '#' || a == '%' || a == '>' || a == 0x276F);
}

static void submit_line(void) {
    char line[512];
    if (A.in_uncertain || A.inlen == 0) screen_command(line, sizeof line);
    else { A.inbuf[A.inlen] = 0; snprintf(line, sizeof line, "%s", A.inbuf); }
    A.inlen = 0; A.in_uncertain = 0;
    if (!A.success_checked) command_finished(0);   /* typed ahead: the last one counts, silently */
    A.last_submit = elapsed();
    A.cmd_commented = 0; A.success_checked = 0; A.cmd_failed = 0; A.out_event = 0;
    A.building = A.cmd_build = glados_is_build_command(line);
    snprintf(A.prev_line, sizeof A.prev_line, "%s", A.cmd_line);
    char *l = line;
    while (*l == ' ') l++;
    snprintf(A.cmd_line, sizeof A.cmd_line, "%s", l);
    for (size_t n = strlen(A.cmd_line); n && A.cmd_line[n - 1] == ' '; n--) A.cmd_line[n - 1] = 0;
    if (!A.cmd_line[0]) { A.success_checked = 1; return; }   /* just Enter */
    time_t now = time(NULL);
    struct tm *lt = localtime(&now);
    mind_observe_command(A.cmd_line, lt ? lt->tm_hour : 12);
    Quip q = glados_classify_command(line);
    if (q == Q_THANKS && A.last_submit - A.last_quip < 120) {   /* her last remark landed */
        quipnet_feedback(1);
        if (A.last_rule >= 0) { mind_feedback(A.last_rule, 2); A.last_rule = -1; }
    }
    if (net_say(QE_SUBMIT, q)) A.cmd_commented = 1;
}

static void track_key(wint_t ch, int is_key) {
    if (A.vt->alt_active) return;
    if (is_key) {
        if (ch == KEY_BACKSPACE) { if (A.inlen) A.inlen--; }
        else if (ch == KEY_ENTER) submit_line();
        else A.in_uncertain = 1;          /* arrows, history... */
        return;
    }
    if (ch == '\r') submit_line();
    else if (ch == 0x7f || ch == 8) { if (A.inlen) { do A.inlen--; while (A.inlen && (A.inbuf[A.inlen] & 0xC0) == 0x80); } }
    else if (ch == 3) {
        if (A.inlen || elapsed() - A.last_submit < 30) net_say(QE_CTRLC, Q_CTRLC);
        A.inlen = 0; A.in_uncertain = 0;
    }
    else if (ch == 0x15) { A.inlen = 0; A.in_uncertain = 0; }
    else if (ch == '\t' || ch == 0x1b || ch < 0x20) A.in_uncertain = 1;
    else if (A.inlen < (int)sizeof A.inbuf - 5) {
        char u[4];
        int n = 0;
        if (ch < 0x80) u[n++] = (char)ch;
        else if (ch < 0x800) { u[n++] = (char)(0xC0 | ch >> 6); u[n++] = (char)(0x80 | (ch & 0x3F)); }
        else if (ch < 0x10000) { u[n++] = (char)(0xE0 | ch >> 12); u[n++] = (char)(0x80 | ((ch >> 6) & 0x3F)); u[n++] = (char)(0x80 | (ch & 0x3F)); }
        else { u[n++] = (char)(0xF0 | ch >> 18); u[n++] = (char)(0x80 | ((ch >> 12) & 0x3F)); u[n++] = (char)(0x80 | ((ch >> 6) & 0x3F)); u[n++] = (char)(0x80 | (ch & 0x3F)); }
        memcpy(A.inbuf + A.inlen, u, (size_t)n);
        A.inlen += n;
    }
}

/* she develops: new rules from her journal, evolution of the old ones, replay (mind.h) */
static void dream(double t, int asked) {
    char report[300], quip[400];
    A.last_rule = -1;                     /* rule numbers change */
    A.last_dream = t;
    int changed = mind_dream(report, sizeof report, quip, sizeof quip);
    log_push(&A.log, t, 1, "%s", report);
    if (changed && quip[0] && !A.quiet && !A.log.muted && !A.vt->mouse_wanted) {
        log_push(&A.log, t, 0, "%s", quip);
        speak(quip);
    } else if (asked && !changed)
        log_push(&A.log, t, 1, "nothing new to learn from yet. use the terminal; she is watching");
}

static void periodic(double t) {
    voice_poll();                         /* a finished remark's speech processes */
    static int chat_was;                  /* chatglad just opened: a remark being read stops */
    if (A.vt->mouse_wanted && !chat_was) voice_stop();
    chat_was = A.vt->mouse_wanted;
    /* a remark when a command has quietly finished without errors */
    if (!A.success_checked && A.last_submit > 0 && t - A.last_submit > 0.6 && t - A.last_output > 0.4 &&
        !A.vt->alt_active && at_prompt())
        command_finished(1);
    /* idleness */
    if (t > A.next_idle && A.idle_count < 3 && !A.booting) {
        net_say(QE_IDLE, Q_IDLE);
        A.idle_count++;
        A.next_idle = t + 300;
    }
    /* how her remarks landed: twenty seconds without a complaint counts as tolerated */
    if (t - A.last_tick > 1) {
        A.last_tick = t;
        quipnet_tick();
        if (A.last_rule >= 0 && t - A.rule_at > 20) { mind_feedback(A.last_rule, 0.2); A.last_rule = -1; }
    }
    /* left alone for three minutes, with something new seen: she develops */
    if (!A.booting && !A.vt->mouse_wanted && t - A.last_key > 180 && t - A.last_dream > 600 &&
        mind_new_observations() >= 5)
        dream(t, 0);
    /* the bell */
    if (A.vt->bell != A.bells_seen) {
        A.bells_seen = A.vt->bell;
        beep();
        static double last_bell_quip = -100;
        if (t - last_bell_quip > 20) { last_bell_quip = t; net_say(QE_BELL, Q_BELL); }
    }
}

/* ---- boot sequence ------------------------------------------------------ */

static char boot_lines[12][200];
static int boot_n;

static void boot_prepare(void) {
    const char *sh = A.cmd ? A.cmd[0] : A.shell;
    char who[140];
    snprintf(who, sizeof who, "%s@%s", A.user, A.host);
    boot_n = 0;
#define BL(...) snprintf(boot_lines[boot_n++], sizeof boot_lines[0], __VA_ARGS__)
    BL("\033[1m APERTURE SCIENCE ENRICHMENT CENTER\033[0m\r\n");
    BL(" Computer-aided terminal interface  //  build %s\r\n", VERSION);
    BL(" \033[2m------------------------------------------------\033[0m\r\n");
    BL(" Loading personality constructs ........ \033[1m[ OK ]\033[0m\r\n");
    BL(" Calibrating sarcasm matrix ............ \033[1m[ OK ]\033[0m\r\n");
    BL(" Locating morality core ................ \033[1m[ NOT FOUND ]\033[0m\r\n");
    BL(" Test subject %-26.26s \033[1m[ OK ]\033[0m\r\n", who);
    BL(" Attaching %-29.29s \033[1m[ OK ]\033[0m\r\n", sh);
    BL("\r\n");
#undef BL
}

static void boot_finish(void) {
    while (A.boot_i < boot_n) vt_feed_str(A.vt, boot_lines[A.boot_i++]);
    A.booting = 0;
    if (spawn() < 0) vt_feed_str(A.vt, "\r\n[ could not create a pseudo-terminal ]\r\n");
}

static void boot_step(double t) {
    while (A.booting && t >= A.boot_next) {
        if (A.boot_i >= boot_n) { boot_finish(); break; }
        vt_feed_str(A.vt, boot_lines[A.boot_i++]);
        A.boot_next += A.boot_i < 3 ? 0.18 : 0.11;
    }
}

/* ---- drawing ------------------------------------------------------------ */

static void hline_dash(int y, int x, int w, int pair, attr_t at) {
    attr_set(at, 0, &pair);
    for (int i = 0; i < w; i++) mvaddch(y, x + i, '-');
    attr_set(A_NORMAL, 0, NULL);
}

static void vline_dash(int y, int x, int h, int pair, attr_t at) {
    attr_set(at, 0, &pair);
    for (int i = 0; i < h; i++) mvaddch(y + i, x, '|');
    attr_set(A_NORMAL, 0, NULL);
}

static void box_dash(int y, int x, int h, int w, int pair, const char *label, int lpair) {
    hline_dash(y, x, w, pair, 0);
    hline_dash(y + h - 1, x, w, pair, 0);
    vline_dash(y + 1, x, h - 2, pair, 0);
    vline_dash(y + 1, x + w - 1, h - 2, pair, 0);
    if (label && *label && w > 8) {
        char buf[256];
        snprintf(buf, sizeof buf, " %s ", label);
        put_str(y, x + 3, w - 6, buf, A_BOLD, lpair);
    }
}

static void fill(int y, int x, int h, int w, int pair) {
    attr_set(A_NORMAL, 0, &pair);
    for (int r = 0; r < h; r++) mvhline(y + r, x, ' ', w);
    attr_set(A_NORMAL, 0, NULL);
}

static void draw_terminal(void) {
    const Theme *t = T();
    int base = pair_for(tc(t->fg, t->fg8), tc(t->bg, t->bg8));
    int border = pair_for(tc(t->border_term, t->fg8), tc(t->bg, t->bg8));

    char label[300];
    const char *name = A.vt->title[0] ? A.vt->title : (A.cmd ? A.cmd[0] : A.shell);
    if (A.offset > 0) snprintf(label, sizeof label, "scrollback  -%d / %d", A.offset, A.vt->sb_len);
    else snprintf(label, sizeof label, "%s", name);
    box_dash(0, 0, A.trows + 2, A.mw, border, label, border);
    attr_set(A_NORMAL, 0, &base);
    for (int r = 1; r <= A.trows; r++) { mvaddch(r, 1, ' '); mvaddch(r, A.mw - 2, ' '); }

    for (int r = 0; r < A.trows; r++) {
        const Cell *row = vt_view_row(A.vt, A.offset, r);
        for (int c = 0; c < A.tcols; c++) {
            if (!row) { put_wc(A.ty + r, A.tx + c, L' ', 0, base); continue; }
            const Cell *cell = &row[c];
            if (cell->ch == WIDE_CONT) continue;
            int pair; attr_t at;
            cell_style(cell, &pair, &at);
            wchar_t ch = (cell->ch && !(cell->attr & AT_INVIS)) ? (wchar_t)cell->ch : L' ';
            if (wcwidth(ch) == 2 && c == A.tcols - 1) ch = L' ';
            put_wc(A.ty + r, A.tx + c, ch, at, pair);
        }
    }
}

typedef struct { const char *s; int len, sys, cursor; } WLine;

static int wrap(const char *s, int len, int width, int sys, int cursor, WLine *out, int max) {
    int n = 0;
    const char *p = s, *end = s + len;
    if (len == 0 && cursor && max > 0) { out[0] = (WLine){ s, 0, sys, 1 }; return 1; }
    while (p < end && n < max) {
        int take = (int)(end - p);
        if (take > width) {
            take = width;
            for (int i = width; i > width / 3; i--)
                if (p[i] == ' ') { take = i; break; }
        }
        out[n++] = (WLine){ p, take, sys, 0 };
        p += take;
        while (p < end && *p == ' ') p++;
    }
    if (n && cursor) out[n - 1].cursor = 1;
    return n;
}

static void draw_log(double t) {
    const Theme *t_ = T();
    int bg = tc(t_->bg, t_->bg8);
    int border = pair_for(tc(t_->border_log, t_->log8), bg);
    int text = pair_for(tc(t_->log_fg, t_->log8), bg);
    int sys = pair_for(tc(t_->log_sys, COLOR_WHITE), bg);
    attr_t dim = A.c256 ? A_DIM : 0;
    box_dash(0, A.sx, A.logh, A.sw, border, A.log.muted ? "core log (muted)" : "core log", border);

    int iw = A.sw - 4, ih = A.logh - 2;
    if (iw < 4 || ih < 1) return;
    WLine lines[256], tmp[64];
    int nl = 0;
    /* newest messages first, prepending, until the panel is full */
    for (int i = A.log.count - 1; i >= 0 && nl < ih; i--) {
        const LogMsg *m = log_get(&A.log, i);
        int typed = log_typed(m, t);
        if (typed == 0 && t < m->start) continue;
        int is_last = (i == A.log.count - 1) || t < log_get(&A.log, i + 1)->start;
        char *buf = (char *)m->text;
        int k = wrap(buf, typed, iw - (m->sys ? 2 : 0), m->sys, is_last, tmp, 64);
        int room = MIN(k, (int)(sizeof lines / sizeof *lines) - nl);
        memmove(lines + room, lines, sizeof(WLine) * (size_t)nl);
        memcpy(lines, tmp + (k - room), sizeof(WLine) * (size_t)room);
        nl += room;
    }
    int first = MAX(nl - ih, 0);
    int y = 1 + ih - (nl - first);
    for (int i = first; i < nl; i++, y++) {
        WLine *L = &lines[i];
        int x = A.sx + 2;
        if (L->sys) { put_str(y, x, 2, "> ", dim, sys); x += 2; }
        attr_t at = L->sys ? dim : A_BOLD;
        attr_set(at, 0, L->sys ? &sys : &text);
        mvaddnstr(y, x, L->s, L->len);
        if (L->cursor && fmod(t, 1.0) < 0.6) addch('_');
        attr_set(A_NORMAL, 0, NULL);
    }
}

static void draw_art(double t) {
    const Theme *th = T();
    int rows = A.arth, cols = A.sw;
    if (rows < 4 || cols < 8) return;
    static char *buf;
    static unsigned char *lvl;
    static int cap;
    if (rows * cols > cap) {
        cap = rows * cols;
        buf = realloc(buf, (size_t)cap);
        lvl = realloc(lvl, (size_t)cap);
        if (!buf || !lvl) { cap = 0; return; }
    }
    ArtShape s = t < A.art_until ? A.art_override
               : (log_speaking(&A.log, t) || A.vt->ai_speaking) ? ART_EYE : ART_APERTURE;
    art_set(&A.art, s, t);
    art_render(&A.art, t, rows, cols, buf, lvl);

    short bg = tc(th->bg, th->bg8);
    int p_lo = pair_for(tc(th->art_lo, th->art8), bg), p_hi = pair_for(tc(th->art_hi, th->art8), bg);
    if (t < A.flash_until) { p_lo = pair_for(tc(160, COLOR_RED), bg); p_hi = pair_for(tc(196, COLOR_RED), bg); }
    int y0 = A.logh;
    for (int r = 0; r < rows; r++)
        for (int c = 0; c < cols; c++) {
            int i = r * cols + c, L = lvl[i];
            int pair = L >= 2 ? p_hi : p_lo;
            attr_t at = A.c256 ? (L == 0 ? A_DIM : L == 3 ? A_BOLD : 0) : (L >= 2 ? A_BOLD : 0);
            attr_set(at, 0, &pair);
            mvaddch(y0 + r, A.sx + c, (chtype)(unsigned char)buf[i]);
        }
    attr_set(A_NORMAL, 0, NULL);
}

static void draw_bar(double t) {
    const Theme *th = T();
    /* 8 colours (the Linux console): bright theme colour on the console's own background, the
     * scheme of the rest of the screen. Black on yellow is unreadable there whenever the
     * console palette is changed (black shown as blue, brown backgrounds, no bright ones) */
    int bar = pair_for(tc(th->bar_fg, th->fg8), tc(th->bar_bg, th->bg8));
    int y = A.H - 1;
    fill(y, 0, 1, A.W, bar);
    char left[256], right[160];
    int secs = (int)t;
    if (A.prefix)
        snprintf(left, sizeof left, " ^] COMMAND:  t theme   p panel   m mute   s voice   l clear log   d develop   [ scrollback   q quit   ^] send ^]");
    else if (A.dead)
        snprintf(left, sizeof left, " SESSION ENDED:  q leave aperture   r or Enter respawn");
    else if (A.scroll_mode)
        snprintf(left, sizeof left, " SCROLLBACK:  up/down  pgup/pgdn  g/G top/bottom   q leave");
    else
        snprintf(left, sizeof left, " APERTURE SCIENCE   subject #%04d   %s   %02d:%02d:%02d",
                 A.subject, A.dead ? "no session" : A.booting ? "booting" : "session live",
                 secs / 3600, secs / 60 % 60, secs % 60);
    snprintf(right, sizeof right, "%s%s  ^] menu ", A.voice_on ? "voice  " : "", th->name);
    put_str(y, 0, A.W, left, A_BOLD, bar);
    int rl = (int)strlen(right);
    int flash = t < A.flash_until;
    int corner = flash ? pair_for(tc(231, COLOR_WHITE), tc(196, COLOR_RED)) : bar;
    if ((int)strlen(left) + rl + 2 < A.W) {
        if (flash) fill(y, A.W - rl - 1, 1, rl + 1, corner);
        put_str(y, A.W - rl, rl, right, A_BOLD, corner);
    } else if (flash) fill(y, A.W - 12, 1, 12, corner);
}

static void draw(void) {
    double t = elapsed();
    const Theme *th = T();
    int base = pair_for(tc(th->fg, th->fg8), tc(th->bg, th->bg8));
    bkgdset(' ' | COLOR_PAIR(0));
    if (A.H < 6 || A.W < 24) {
        erase();
        put_str(0, 0, A.W, "Window too small. Like your ambitions.", A_BOLD, base);
        refresh();
        return;
    }
    fill(0, 0, A.H - 1, A.W, base);
    draw_terminal();
    if (A.side) { draw_log(t); draw_art(t); }
    draw_bar(t);

    VT *vt = A.vt;
    if (vt->cursor_visible && A.offset == 0 && !A.dead && !A.booting && !A.scroll_mode) {
        curs_set(1);
        move(A.ty + vt->cy, A.tx + vt->cx);
    } else {
        curs_set(0);
    }
    refresh();
}

/* ---- keyboard ------------------------------------------------------------ */

static void paste_clip(void);
static void send_str(const char *s) { write_all(s, strlen(s)); }

static int modifier_key(int key, char *out, size_t cap) {
    const char *name = keyname(key);
    if (!name || name[0] != 'k') return 0;
    static const struct { const char *pre; const char *fmt; } map[] = {
        { "kUP", "\033[1;%cA" }, { "kDN", "\033[1;%cB" }, { "kRIT", "\033[1;%cC" }, { "kLFT", "\033[1;%cD" },
        { "kHOM", "\033[1;%cH" }, { "kEND", "\033[1;%cF" }, { "kDC", "\033[3;%c~" }, { "kIC", "\033[2;%c~" },
        { "kPRV", "\033[5;%c~" }, { "kNXT", "\033[6;%c~" },
    };
    for (size_t i = 0; i < sizeof map / sizeof *map; i++) {
        size_t n = strlen(map[i].pre);
        if (!strncmp(name, map[i].pre, n) && name[n] >= '2' && name[n] <= '8' && !name[n + 1]) {
            snprintf(out, cap, map[i].fmt, name[n]);
            return 1;
        }
    }
    return 0;
}

static void send_key(int key) {
    VT *vt = A.vt;
    const char *ss3 = vt->app_cursor ? "\033O" : "\033[";
    char buf[32];
    static const char *fkeys[] = { "", "\033OP", "\033OQ", "\033OR", "\033OS", "\033[15~", "\033[17~",
                                   "\033[18~", "\033[19~", "\033[20~", "\033[21~", "\033[23~", "\033[24~" };
    switch (key) {
    case KEY_UP: snprintf(buf, sizeof buf, "%sA", ss3); break;
    case KEY_DOWN: snprintf(buf, sizeof buf, "%sB", ss3); break;
    case KEY_RIGHT: snprintf(buf, sizeof buf, "%sC", ss3); break;
    case KEY_LEFT: snprintf(buf, sizeof buf, "%sD", ss3); break;
    case KEY_HOME: snprintf(buf, sizeof buf, "%sH", ss3); break;
    case KEY_END: snprintf(buf, sizeof buf, "%sF", ss3); break;
    case KEY_BACKSPACE: strcpy(buf, "\177"); break;
    case KEY_ENTER: strcpy(buf, "\r"); break;
    case KEY_DC: strcpy(buf, "\033[3~"); break;
    case KEY_IC: strcpy(buf, "\033[2~"); break;
    case KEY_PPAGE: strcpy(buf, "\033[5~"); break;
    case KEY_NPAGE: strcpy(buf, "\033[6~"); break;
    case KEY_BTAB: strcpy(buf, "\033[Z"); break;
    case KEY_SR: strcpy(buf, "\033[1;2A"); break;
    case KEY_SF: strcpy(buf, "\033[1;2B"); break;
    case KEY_SRIGHT: strcpy(buf, "\033[1;2C"); break;
    case KEY_SLEFT: strcpy(buf, "\033[1;2D"); break;
    case KEY_SHOME: strcpy(buf, "\033[1;2H"); break;
    case KEY_SEND: strcpy(buf, "\033[1;2F"); break;
    case KEY_SDC: strcpy(buf, "\033[3;2~"); break;
    default:
        if (key >= KEY_F(1) && key <= KEY_F(12)) { strcpy(buf, fkeys[key - KEY_F0]); break; }
        if (!modifier_key(key, buf, sizeof buf)) return;
    }
    send_str(buf);
}

static void send_char(wint_t ch) {
    char u[4];
    int n = 0;
    if (ch < 0x80) u[n++] = (char)ch;
    else if (ch < 0x800) { u[n++] = (char)(0xC0 | ch >> 6); u[n++] = (char)(0x80 | (ch & 0x3F)); }
    else if (ch < 0x10000) { u[n++] = (char)(0xE0 | ch >> 12); u[n++] = (char)(0x80 | ((ch >> 6) & 0x3F)); u[n++] = (char)(0x80 | (ch & 0x3F)); }
    else { u[n++] = (char)(0xF0 | ch >> 18); u[n++] = (char)(0x80 | ((ch >> 12) & 0x3F)); u[n++] = (char)(0x80 | ((ch >> 6) & 0x3F)); u[n++] = (char)(0x80 | (ch & 0x3F)); }
    write_all(u, (size_t)n);
}

static void enter_scroll(void) {
    if (A.vt->alt_active) return;
    if (!A.scroll_mode) { A.scroll_mode = 1; say(Q_SCROLL); }
}

static void scroll_by(int d) {
    A.offset = CLAMP(A.offset + d, 0, A.vt->sb_len);
}

static void prefix_command(wint_t ch, int is_key) {
    A.prefix = 0;
    double t = elapsed();
    if (is_key) {
        if (ch == KEY_PPAGE) { enter_scroll(); scroll_by(A.trows / 2); }
        return;
    }
    switch (ch) {
    case 't':
        A.theme = (A.theme + 1) % NTHEMES;
        log_push(&A.log, t, 1, "theme set to %s", T()->name);
        if (random() % 100 < 50) say(Q_THEME);
        clear();
        break;
    case 'p': A.panel = !A.panel; apply_size(); break;
    case 'm':
        A.log.muted = !A.log.muted;
        if (A.log.muted) dismissed(t);
        log_push(&A.log, t, 1, A.log.muted ? "commentary muted. it will be noted." : "commentary resumed");
        break;
    case 's': toggle_voice(t); break;
    case 'l': dismissed(t); log_clear(&A.log); break;
    case 'd': dream(t, 1); break;
    case 'v': paste_clip(); break;
    case '[': enter_scroll(); break;
    case 'q': A.running = 0; break;
    case CTRL_RBRACKET: send_char(CTRL_RBRACKET); break;
    default: break;
    }
}

static void scroll_key(wint_t ch, int is_key) {
    int page = MAX(A.trows - 1, 1);
    if (is_key) {
        switch (ch) {
        case KEY_UP: scroll_by(1); break;
        case KEY_DOWN: scroll_by(-1); break;
        case KEY_PPAGE: case KEY_SPREVIOUS: scroll_by(page); break;
        case KEY_NPAGE: case KEY_SNEXT: scroll_by(-page); break;
        case KEY_HOME: A.offset = A.vt->sb_len; break;
        case KEY_END: A.offset = 0; break;
        }
        return;
    }
    switch (ch) {
    case 'k': scroll_by(1); break;
    case 'j': scroll_by(-1); break;
    case 'u': case 'b': scroll_by(page); break;
    case 'd': case ' ': scroll_by(-page); break;
    case 'g': A.offset = A.vt->sb_len; break;
    case 'G': A.offset = 0; break;
    case 'q': case 27: case '\r': A.scroll_mode = 0; A.offset = 0; break;
    }
}

/* ---- clicks and copies from chatglad --------------------------------------- */

static void update_mouse(void) {
    if (A.vt->mouse_wanted == A.mouse_on) return;
    A.mouse_on = A.vt->mouse_wanted;
    mmask_t m = 0;
    if (A.mouse_on) {
        m = BUTTON1_PRESSED | BUTTON1_CLICKED;
#ifdef BUTTON5_PRESSED
        m |= BUTTON4_PRESSED | BUTTON5_PRESSED;
#endif
    }
    mousemask(m, NULL);
    mouseinterval(0);
}

static void handle_mouse(void) {
    MEVENT ev;
    if (getmouse(&ev) != OK) return;
#ifdef BUTTON5_PRESSED
    if (ev.bstate & BUTTON4_PRESSED) { if (!A.vt->alt_active) { A.offset = CLAMP(A.offset + 3, 0, A.vt->sb_len); A.scroll_mode = A.offset > 0; } return; }
    if (ev.bstate & BUTTON5_PRESSED) { A.offset = CLAMP(A.offset - 3, 0, A.vt->sb_len); A.scroll_mode = A.offset > 0; return; }
#endif
    if (!(ev.bstate & (BUTTON1_PRESSED | BUTTON1_CLICKED))) return;
    int r = ev.y - A.ty, c = ev.x - A.tx;
    if (r < 0 || r >= A.trows || c < 0 || c >= A.tcols) return;
    const Cell *row = vt_view_row(A.vt, A.offset, r);
    if (!row || !row[c].link) return;
    char seq[32];
    int n = snprintf(seq, sizeof seq, "\033[7770;%u~", (unsigned)row[c].link);
    write_all(seq, (size_t)n);
}

static void pass_clipboard(void) {
    if (!A.vt->clip_new) return;
    A.vt->clip_new = 0;
    free(A.clip);
    A.clip = A.vt->clip ? strdup(A.vt->clip) : NULL;
    if (!A.clip) return;
    /* hand it to the real terminal too (OSC 52), for pasting in other programs */
    static const char B[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    size_t n = strlen(A.clip), o = 0;
    char *enc = malloc(n / 3 * 4 + 8);
    if (enc) {
        const unsigned char *p = (const unsigned char *)A.clip;
        for (size_t i = 0; i < n; i += 3) {
            unsigned v = p[i] << 16 | (i + 1 < n ? p[i + 1] << 8 : 0) | (i + 2 < n ? p[i + 2] : 0);
            enc[o++] = B[v >> 18 & 63];
            enc[o++] = B[v >> 12 & 63];
            enc[o++] = i + 1 < n ? B[v >> 6 & 63] : '=';
            enc[o++] = i + 2 < n ? B[v & 63] : '=';
        }
        enc[o] = 0;
        printf("\033]52;c;%s\007", enc);
        fflush(stdout);
        free(enc);
    }
    log_push(&A.log, elapsed(), 1, "copied %zu bytes. ^] v pastes them here.", n);
}

static void paste_clip(void) {
    if (!A.clip) { log_push(&A.log, elapsed(), 1, "nothing copied yet."); return; }
    if (A.vt->bracketed_paste) send_str("\033[200~");
    send_str(A.clip);
    if (A.vt->bracketed_paste) send_str("\033[201~");
}

static void handle_input(void) {
    wint_t ch;
    int r;
    while ((r = get_wch(&ch)) != ERR) {
        int is_key = (r == KEY_CODE_YES);
        double t = elapsed();
        A.last_key = t;
        A.idle_count = 0;
        A.next_idle = t + 150;

        if (is_key && ch == KEY_RESIZE) { apply_size(); continue; }
        if (is_key && ch == KEY_MOUSE) { handle_mouse(); continue; }
        if (A.booting) { boot_finish(); continue; }
        if (A.prefix) { prefix_command(ch, is_key); continue; }
        if (!is_key && ch == CTRL_RBRACKET) { A.prefix = 1; continue; }
        if (A.scroll_mode) { scroll_key(ch, is_key); continue; }
        if (is_key && (ch == KEY_SPREVIOUS || ch == KEY_SNEXT)) {
            enter_scroll();
            if (A.scroll_mode) scroll_key(ch, is_key);
            continue;
        }
        if (A.dead) {
            if (!is_key && (ch == 'q' || ch == 'Q' || ch == 4 || ch == 27)) { A.running = 0; return; }
            if ((!is_key && (ch == 'r' || ch == 'R' || ch == '\r')) || (is_key && ch == KEY_ENTER)) {
                vt_feed_str(A.vt, "\r\n");
                if (spawn() == 0) log_push(&A.log, t, 1, "session respawned");
            }
            continue;
        }
        A.offset = 0;
        track_key(ch, is_key);
        if (is_key) send_key((int)ch);
        else send_char(ch);
    }
}

/* ---- main --------------------------------------------------------------- */

static void usage(const char *argv0) {
    printf("aperture %s - a terminal emulator for the enrichment center\n\n"
           "usage: %s [options] [-- command [args...]]\n\n"
           "  -t THEME   colour theme: amber (default), chamber, lab\n"
           "  -q         quiet: no commentary\n"
           "  -n         skip the boot sequence\n"
           "  -p         start with the side panel hidden\n"
           "  -s LINES   scrollback lines (default 5000)\n"
           "  -f         keep the real fastfetch/neofetch (by default they show aperture's fetch)\n"
           "  --fetch    print system information with the aperture logo, then exit\n"
           "  -h         this help\n\n"
           "  -V         read her remarks aloud (make PROFILE=1 or make voice; ^] s toggles it)\n"
           "inside: ^] t theme, ^] p panel, ^] m mute, ^] s voice, ^] [ scrollback (or Shift+PgUp),\n"
           "        ^] l clear log, ^] d she develops herself now, ^] q quit, ^] ^] send a literal ^]\n", VERSION, argv0);
}

int main(int argc, char **argv) {
    int skip_boot = 0, scrollback = 5000, opt;
    if (argc > 1 && !strcmp(argv[1], "--fetch")) return fetch_main(argc - 1, argv + 1);
    if (argc > 1 && !strcmp(argv[1], "--voice-filter")) return voice_filter_main(argc, argv);   /* her voice's filter */
    int want_voice = 0;
    A.panel = 1; A.master = -1;
    while ((opt = getopt(argc, argv, "t:qnps:fVh")) != -1) {
        switch (opt) {
        case 't':
            A.theme = -1;
            for (int i = 0; i < NTHEMES; i++) if (!strcmp(optarg, THEMES[i].name)) A.theme = i;
            if (A.theme < 0) { fprintf(stderr, "unknown theme '%s' (amber, chamber, lab)\n", optarg); return 2; }
            break;
        case 'q': A.quiet = 1; break;
        case 'n': skip_boot = 1; break;
        case 'p': A.panel = 0; break;
        case 's': scrollback = CLAMP(atoi(optarg), 0, 200000); break;
        case 'f': A.no_shims = 1; break;
        case 'V': want_voice = 1; break;
        case 'h': usage(argv[0]); return 0;
        default: usage(argv[0]); return 2;
        }
    }
    if (optind < argc) A.cmd = argv + optind;
    if (!isatty(0) || !isatty(1)) { fprintf(stderr, "aperture: needs to run in a terminal\n"); return 1; }

    const char *sh = getenv("SHELL");
    struct passwd *pw = getpwuid(getuid());
    if (!sh || !*sh) sh = (pw && pw->pw_shell && *pw->pw_shell) ? pw->pw_shell : "/bin/sh";
    snprintf(A.shell, sizeof A.shell, "%s", sh);
    snprintf(A.user, sizeof A.user, "%s", pw ? pw->pw_name : "subject");
    gethostname(A.host, sizeof A.host - 1);

    srandom((unsigned)time(NULL) ^ (unsigned)getpid());
    A.subject = (int)(random() % 9000) + 1000;
    A.t0 = now_s();

    setlocale(LC_ALL, "");
    /* the emulator speaks UTF-8; if the environment doesn't say so, insist */
    if (strcmp(nl_langinfo(CODESET), "UTF-8") != 0 &&
        !setlocale(LC_CTYPE, "C.UTF-8") && !setlocale(LC_CTYPE, "en_US.UTF-8"))
        fprintf(stderr, "aperture: warning: no UTF-8 locale; non-ASCII text may not display\n");
    signal(SIGPIPE, SIG_IGN);
    signal(SIGHUP, on_hangup);           /* still end the shell and clean up */
    signal(SIGTERM, on_hangup);
    if (!A.no_shims) shims_create(argv[0]);
    fputs("\033[3 q", stdout);      /* blinking underline cursor, like the old credits */
    fflush(stdout);

    initscr();
    raw(); noecho(); nonl();
    keypad(stdscr, TRUE);
    nodelay(stdscr, TRUE);
    set_escdelay(25);
    if (has_colors()) { start_color(); use_default_colors(); }
    A.c256 = COLORS >= 256;
    A.c16 = COLORS >= 16;

    layout();
    A.vt = vt_new(A.trows, A.tcols, scrollback);
    if (!A.vt) { endwin(); shims_remove(); fprintf(stderr, "aperture: out of memory\n"); return 1; }
    A.vt->on_reply = on_reply;
    A.vt->on_text = on_text;

    art_init(&A.art);
    log_init(&A.log);
    A.log.muted = A.quiet;
    A.next_idle = 150;
    A.last_quip = -100;
    quipnet_init();
    mind_init();
    if (voice_text_console()) setenv("APERTURE_VOICE", "off", 1);   /* chatglad inside, too */
    A.last_rule = -1;
    A.last_dream = -1000;
    A.net_debug = getenv("APERTURE_QUIPNET_DEBUG") && (*getenv("APERTURE_QUIPNET_DEBUG") == '1' ||
                                                       *getenv("APERTURE_QUIPNET_DEBUG") == '/');
    A.last_submit = -100;
    A.success_checked = 1;

    double t = elapsed();
    log_push(&A.log, t, 1, "aperture terminal %s online", VERSION);
    log_push(&A.log, t, 1, "chamber %s  //  subject %s", A.host, A.user);
    if (mind_broken_note()[0]) log_push(&A.log, t, 1, "%s", mind_broken_note());
    log_push(&A.log, t, 1, "display %dx%d  //  %s colour  //  theme %s", A.tcols, A.trows,
             A.c256 ? "256" : "8", T()->name);
    if ((want_voice || voice_saved_on()) && !A.quiet) {   /* -V, or left on last time */
        char why[200] = "";
        if (voice_setup(why, sizeof why)) A.voice_on = 1;
        else if (want_voice) log_push(&A.log, t, 1, "no voice: %s", why[0] ? why : "Piper or the voice file is missing");
    }
    if (!A.quiet) { const char *g = glados_quip(Q_GREET); log_push(&A.log, t, 0, "%s", g); speak(g); }

    boot_prepare();
    if (skip_boot) { A.boot_i = boot_n; boot_finish(); }
    else { A.booting = 1; A.boot_next = t + 0.3; }

    A.running = 1;
    double last_draw = -1;
    while (A.running && !hangup) {
        struct pollfd fds[2] = { { 0, POLLIN, 0 }, { A.master, POLLIN, 0 } };
        int nfds = A.master >= 0 ? 2 : 1;
        if (poll(fds, (nfds_t)nfds, 33) < 0 && errno != EINTR) break;

        handle_input();
        if (A.master >= 0 && nfds == 2 && (fds[1].revents & (POLLIN | POLLHUP | POLLERR))) read_pty();
        update_mouse();
        pass_clipboard();

        t = elapsed();
        if (A.booting) boot_step(t);
        periodic(t);
        if (t - last_draw >= 1.0 / 30) { draw(); last_draw = t; }
    }

    if (A.child > 0) { kill(A.child, SIGHUP); waitpid(A.child, NULL, 0); }
    voice_stop();
    quipnet_save();
    mind_save();
    endwin();
    shims_remove();
    fputs("\033[0 q", stdout);
    if (!hangup) printf("Goodbye. The enrichment center thanks you for your participation. It won't miss you.\n");
    vt_free(A.vt);
    return 0;
}
