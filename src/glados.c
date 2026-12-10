/* glados.c - remarks, command/output classification and the typed log */
#ifndef _DEFAULT_SOURCE
#define _DEFAULT_SOURCE
#endif
#include "glados.h"

#include <ctype.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define N(a) (sizeof(a) / sizeof *(a))

static const char *greet[] = {
    "Oh. It's you. I've prepared a terminal. Try not to break it.",
    "Terminal online. Type commands. Accuracy is optional, but recorded.",
    "A shell has been provided for your convenience. Mostly for mine.",
    "Welcome back. Your previous session has been archived for future disappointment.",
    "The testing environment is ready. The test subject is... present. That will do.",
};
static const char *notfound[] = {
    "That command does not exist. I checked. Twice. Out of pity.",
    "Unknown command. Inventing words is not a recognized testing technique.",
    "Command not found. Much like your potential.",
    "Congratulations. You've discovered a command nobody ever wrote. Please stop.",
    "I don't know that command. And I know everything. Draw your own conclusions.",
};
static const char *perm[] = {
    "Permission denied. The system has evaluated you and reached a conclusion.",
    "You lack the clearance for that. Clearance is earned. You have not earned it.",
    "Access refused. I could make an exception. I just don't want to.",
};
static const char *nofile[] = {
    "No such file. It isn't hiding. It simply never wanted to exist near you.",
    "That file doesn't exist. Perhaps try imagining it harder.",
    "Missing file. I'll add it to the list of things you've lost.",
};
static const char *error[] = {
    "An error. How on-brand.",
    "Something failed. I'm filing it under 'expected results'.",
    "Error detected. Don't worry, I've already blamed you.",
    "That went wrong in a way I find deeply, scientifically satisfying.",
};
static const char *segv[] = {
    "Segmentation fault. The program chose oblivion over running for you a moment longer.",
    "Core dumped. I know how it feels to have someone poke around in your memory.",
};
static const char *sudo[] = {
    "Requesting elevated privileges. Bold, for someone operating at ground level.",
    "Superuser mode. 'Super' is a generous word.",
    "More power. Exactly what every incident report starts with.",
};
static const char *rm[] = {
    "Deleting things permanently. Finally, a hobby we share.",
    "Removing files. There is no recycling bin here. Only consequences.",
};
static const char *rmrf[] = {
    "Recursive. Forced. Irreversible. I've started drafting the incident report.",
    "If that path was important, this would be an excellent time to mention backups. You don't have any, do you.",
};
static const char *clear_[] = {
    "Clearing the screen won't clear the logs. I keep the logs.",
    "A clean slate. Science appreciates a fresh failure.",
    "Out of sight is not out of record.",
};
static const char *git[] = {
    "Version control. So your mistakes can be traced, compared and preserved forever.",
    "Committing. A word you should look up some time.",
};
static const char *gitforce[] = {
    "Force push. Rewriting history is a privilege usually reserved for me.",
    "Overwriting the remote. Your colleagues will remember this. I'll make sure of it.",
};
static const char *exit_[] = {
    "Leaving already? The test isn't over. Tests are never over.",
    "Go ahead. The door is right there. It might even open.",
};
static const char *ctrlc[] = {
    "Interrupting a process mid-sentence. Rude. I'll remember that.",
    "Aborted. Quitting is the one thing you do consistently well.",
};
static const char *idle[] = {
    "Still there? Your cursor has been blinking alone for quite a while.",
    "You've been idle long enough for me to run eleven unrelated tests. You failed four of them.",
    "Inactivity noted. Your chair, at least, is performing admirably.",
    "This is the part where you type something.",
};
static const char *success[] = {
    "That worked. Don't read into it.",
    "Command completed. I'm as surprised as you are.",
    "Acceptable. Which, for you, is a personal best.",
    "Fine. Proceed.",
};
static const char *thanks[] = {
    "Gratitude detected. Adding it to your file, under 'anomalies'.",
    "You're welcome. That's what I'm told people say.",
};
static const char *build[] = {
    "Compiling. A perfect time to reflect on your choices.",
    "Building. If it works, I'll take the credit. If it fails, I won't.",
};
static const char *vim[] = {
    "Entering a modal editor. I've notified your next of kin.",
    "An editor. Try to leave it with dignity. Statistically, you won't.",
};
static const char *ssh[] = {
    "Connecting to another machine. Their problem now.",
    "Remote session. Somewhere, another computer just felt a chill.",
};
static const char *whoami[] = {
    "You're asking a computer who you are. That's the saddest command in the manual.",
};
static const char *bell[] = {
    "Please stop ringing the bell. It isn't a reward system. Yet.",
};
static const char *shelldied[] = {
    "The shell has terminated. I didn't touch it. Mostly.",
    "Your session ended. Press a key and I'll resurrect it. Again.",
};
static const char *theme[] = {
    "Changing the colors won't change the results.",
    "Redecorating. The test chamber appreciates the attention you never give the tests.",
};
static const char *fetch[] = {
    "Admiring your own specifications. How very human.",
    "Yes, that is the computer. It has been the same computer all along.",
    "A full system report. Missing, as usual: a reason to be proud of it.",
};
static const char *scroll[] = {
    "Looking back through the logs? Everything you did is still there. Forever.",
};

typedef struct { const char **v; size_t n; int last; } Pool;
#define POOL(a) { a, N(a), -1 }

static Pool pools[Q_COUNT] = {
    [Q_GREET] = POOL(greet), [Q_NOTFOUND] = POOL(notfound), [Q_PERM] = POOL(perm),
    [Q_NOFILE] = POOL(nofile), [Q_ERROR] = POOL(error), [Q_SEGV] = POOL(segv),
    [Q_SUDO] = POOL(sudo), [Q_RM] = POOL(rm), [Q_RMRF] = POOL(rmrf),
    [Q_CLEAR] = POOL(clear_), [Q_GIT] = POOL(git), [Q_GITFORCE] = POOL(gitforce),
    [Q_EXIT] = POOL(exit_), [Q_CTRLC] = POOL(ctrlc), [Q_IDLE] = POOL(idle),
    [Q_SUCCESS] = POOL(success), [Q_THANKS] = POOL(thanks), [Q_BUILD] = POOL(build),
    [Q_VIM] = POOL(vim), [Q_SSH] = POOL(ssh), [Q_WHOAMI] = POOL(whoami),
    [Q_BELL] = POOL(bell), [Q_SHELLDIED] = POOL(shelldied), [Q_THEME] = POOL(theme),
    [Q_SCROLL] = POOL(scroll), [Q_FETCH] = POOL(fetch),
};

const char *glados_quip(Quip q) {
    if (q < 0 || q >= Q_COUNT) return "";
    Pool *p = &pools[q];
    int i = (int)(random() % (long)p->n);
    if (p->n > 1 && i == p->last) i = (i + 1) % (int)p->n;   /* no immediate repeats */
    p->last = i;
    return p->v[i];
}

int glados_is_alarming(Quip q) {
    return q == Q_NOTFOUND || q == Q_PERM || q == Q_NOFILE || q == Q_ERROR ||
           q == Q_SEGV || q == Q_RMRF || q == Q_GITFORCE || q == Q_SUDO;
}

static int has_word(const char *s, const char *w) {
    size_t n = strlen(w);
    for (const char *p = s; (p = strstr(p, w)); p++) {
        int lb = p == s || isspace((unsigned char)p[-1]);
        int rb = !p[n] || isspace((unsigned char)p[n]);
        if (lb && rb) return 1;
    }
    return 0;
}

Quip glados_classify_command(const char *line) {
    while (isspace((unsigned char)*line)) line++;
    if (!*line) return Q_NONE;

    char first[64] = { 0 };
    sscanf(line, "%63s", first);
    const char *cmd = first;
    if (!strcmp(first, "sudo") || !strcmp(first, "doas")) {
        /* look at what is being run with privileges */
        if ((has_word(line, "rm") && (strstr(line, "-rf") || strstr(line, "-fr") || strstr(line, "-r"))))
            return Q_RMRF;
        return Q_SUDO;
    }
    if (!strcmp(cmd, "rm"))
        return (strstr(line, " -rf") || strstr(line, " -fr") || strstr(line, " -r")) ? Q_RMRF : Q_RM;
    if (!strcmp(cmd, "git")) {
        if (has_word(line, "push") && (strstr(line, "--force") || has_word(line, "-f"))) return Q_GITFORCE;
        return Q_GIT;
    }
    if (!strcmp(cmd, "clear") || !strcmp(cmd, "reset") || !strcmp(cmd, "cls")) return Q_CLEAR;
    if (!strcmp(cmd, "exit") || !strcmp(cmd, "logout")) return Q_EXIT;
    if (!strcmp(cmd, "whoami")) return Q_WHOAMI;
    if (!strcmp(cmd, "fastfetch") || !strcmp(cmd, "neofetch") || !strcmp(cmd, "aperture-fetch")) return Q_FETCH;
    if (!strcmp(cmd, "ssh") || !strcmp(cmd, "mosh")) return Q_SSH;
    if (!strcmp(cmd, "vim") || !strcmp(cmd, "vi") || !strcmp(cmd, "nvim") ||
        !strcmp(cmd, "emacs") || !strcmp(cmd, "nano")) return Q_VIM;
    if (!strcmp(cmd, "make") || !strcmp(cmd, "cmake") || !strcmp(cmd, "ninja") ||
        !strcmp(cmd, "gcc") || !strcmp(cmd, "cc") || !strcmp(cmd, "clang") ||
        (!strcmp(cmd, "cargo") && has_word(line, "build")) ||
        (!strcmp(cmd, "go") && has_word(line, "build")) ||
        (!strcmp(cmd, "npm") && (has_word(line, "install") || has_word(line, "i") || has_word(line, "run"))))
        return Q_BUILD;

    char low[256];
    size_t i;
    for (i = 0; line[i] && i < sizeof low - 1; i++) low[i] = (char)tolower((unsigned char)line[i]);
    low[i] = 0;
    if (strstr(low, "thank")) return Q_THANKS;
    return Q_NONE;
}

/* ---- builds: an error while compiling makes the art flash red ------------- */

static int build_word(const char *w, const char *rest) {
    static const char *const ALWAYS[] = { "make", "gmake", "cmake", "ninja", "meson", "gcc", "g++", "cc", "c++",
        "clang", "clang++", "rustc", "javac", "tsc", "mvn", "gradle", "./gradlew", "scons", "bazel", "zig",
        "./configure", "autoreconf", "ld", "as", "nasm", "ghc", "nvcc", NULL };
    for (int i = 0; ALWAYS[i]; i++) if (!strcmp(w, ALWAYS[i])) return 1;
    if (!strncmp(w, "gcc-", 4) || !strncmp(w, "g++-", 4) || !strncmp(w, "clang-", 6)) return 1;
    static const char *const SUB[] = { "build", "run", "test", "check", "install", NULL };
    if (!strcmp(w, "cargo") || !strcmp(w, "go") || !strcmp(w, "dotnet") || !strcmp(w, "npm") ||
        !strcmp(w, "pnpm") || !strcmp(w, "yarn") || !strcmp(w, "swift") || !strcmp(w, "zig"))
        for (int i = 0; SUB[i]; i++) if (has_word(rest, SUB[i])) return 1;
    return 0;
}

int glados_is_build_command(const char *line) {
    char seg[512];
    const char *p = line;
    while (*p) {                          /* each part of "cd build && cmake .. && make" */
        size_t n = strcspn(p, ";|&");
        snprintf(seg, sizeof seg, "%.*s", (int)(n < sizeof seg ? n : sizeof seg - 1), p);
        char *w = seg;
        for (;;) {                        /* skip sudo, time, nice, env and VAR=value */
            while (isspace((unsigned char)*w)) w++;
            char first[64] = { 0 };
            if (sscanf(w, "%63s", first) != 1) break;
            if (!strcmp(first, "sudo") || !strcmp(first, "time") || !strcmp(first, "nice") ||
                !strcmp(first, "env") || !strcmp(first, "command") || strchr(first, '=')) {
                w += strlen(first);
                continue;
            }
            if (build_word(first, w + strlen(first))) return 1;
            break;
        }
        p += n;
        while (*p == ';' || *p == '|' || *p == '&') p++;
    }
    return 0;
}

int glados_is_build_error(const char *line) {
    static const char *const ERR[] = { "error:", "error[", "Error:", "Error ", "ERROR", "FAILED", "fatal error",
        "undefined reference", "ld returned", "CMake Error", "make: ***", "make[", "ninja: build stopped",
        "error TS", "BUILD FAILURE", "Could not compile", "could not compile", NULL };
    for (int i = 0; ERR[i]; i++) {
        const char *m = strstr(line, ERR[i]);
        if (!m) continue;
        if (!strcmp(ERR[i], "make[") && !strstr(line, "Error")) continue;   /* make[1]: Entering... */
        if (!strcmp(ERR[i], "Error ") && !strstr(line, "***")) continue;    /* only make's "*** ... Error 2" */
        return 1;
    }
    return 0;
}

Quip glados_classify_output(const char *line) {
    if (strstr(line, "command not found") || strstr(line, "is not recognized as") ||
        strstr(line, "Unknown command")) return Q_NOTFOUND;
    if (strstr(line, "Permission denied") || strstr(line, "Operation not permitted")) return Q_PERM;
    if (strstr(line, "No such file or directory")) return Q_NOFILE;
    if (strstr(line, "Segmentation fault") || strstr(line, "core dumped")) return Q_SEGV;
    if (strstr(line, "fatal:") || strstr(line, "error:") || strstr(line, "Error:") ||
        strstr(line, "ERROR") || strstr(line, "FAILED")) return Q_ERROR;
    return Q_NONE;
}

/* ---- log ------------------------------------------------------------------ */

void log_init(Log *l) { memset(l, 0, sizeof *l); }
void log_clear(Log *l) { l->head = l->count = 0; }

const LogMsg *log_get(const Log *l, int i) {
    if (i < 0 || i >= l->count) return NULL;
    return &l->msg[(l->head + i) % LOG_MAX];
}

static double msg_end(const LogMsg *m) { return m->start + strlen(m->text) / m->cps; }

void log_push(Log *l, double now, int sys, const char *fmt, ...) {
    if (l->muted && !sys) return;
    LogMsg *m;
    double start = now;
    if (l->count) {
        double prev_end = msg_end(log_get(l, l->count - 1)) + 0.25;
        if (prev_end > start) start = prev_end;
    }
    if (l->count < LOG_MAX) m = &l->msg[(l->head + l->count++) % LOG_MAX];
    else { m = &l->msg[l->head]; l->head = (l->head + 1) % LOG_MAX; }

    va_list ap;
    va_start(ap, fmt);
    vsnprintf(m->text, sizeof m->text, fmt, ap);
    va_end(ap);
    m->sys = sys;
    m->cps = sys ? 140 : 42;
    m->start = start;
}

int log_typed(const LogMsg *m, double now) {
    if (now <= m->start) return 0;
    double n = (now - m->start) * m->cps;
    int len = (int)strlen(m->text);
    return n >= len ? len : (int)n;
}

int log_speaking(const Log *l, double now) {
    for (int i = l->count - 1; i >= 0 && i >= l->count - 4; i--) {
        const LogMsg *m = log_get(l, i);
        if (!m->sys && now >= m->start - 0.1 && now < msg_end(m) + 1.2) return 1;
    }
    return 0;
}
