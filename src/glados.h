/* glados.h - the facility's resident personality: remarks and the typed log */
#ifndef APERTURE_GLADOS_H
#define APERTURE_GLADOS_H

typedef enum {
    Q_GREET, Q_NOTFOUND, Q_PERM, Q_NOFILE, Q_ERROR, Q_SEGV, Q_SUDO, Q_RM, Q_RMRF,
    Q_CLEAR, Q_GIT, Q_GITFORCE, Q_EXIT, Q_CTRLC, Q_IDLE, Q_SUCCESS, Q_THANKS,
    Q_BUILD, Q_VIM, Q_SSH, Q_WHOAMI, Q_BELL, Q_SHELLDIED, Q_THEME, Q_SCROLL, Q_FETCH,
    /* what a command is about */
    Q_TYPO, Q_INSTALL, Q_UPDATE, Q_DOCKER, Q_KILL, Q_CHMOD, Q_MAN, Q_INTERP, Q_NETWORK,
    Q_MONITOR, Q_HISTORY, Q_NAV, Q_TEST, Q_DISK, Q_SHUTDOWN, Q_EGG,
    /* what the session is like: chosen by the quip network from context, not from one line */
    Q_REPEAT, Q_FAILSTREAK, Q_STREAK, Q_LATE, Q_LONGRUN, Q_BUILDOK, Q_BUILDFAIL,
    Q_COUNT,
    Q_NONE = -1
} Quip;

const char *glados_quip(Quip q);
int glados_quip_count(void);          /* lines in all the pools */

/* What a submitted command line deserves a remark about (or Q_NONE). */
Quip glados_classify_command(const char *line);
/* What a line of program output deserves a remark about (or Q_NONE). */
Quip glados_classify_output(const char *line);
/* The first word of a command that was not found looks like a typo of a real command (gti, sl, claer). */
int  glados_is_typo(const char *word);
/* A command line that compiles or builds something (make, cmake, gcc, cargo build...),
 * also inside "cd x && make". */
int  glados_is_build_command(const char *line);
/* A line of build output that reports an error. */
int  glados_is_build_error(const char *line);
/* Errors get the hazard symbol in the art panel. */
int  glados_is_alarming(Quip q);

#define LOG_MAX 48
#define LOG_LEN 320

typedef struct {
    char text[LOG_LEN];
    int sys;           /* system line (dim, fast) vs. spoken remark */
    double start;      /* when typing of this line begins */
    double cps;        /* characters per second */
} LogMsg;

typedef struct {
    LogMsg msg[LOG_MAX];
    int head, count;   /* ring buffer, head = oldest */
    int muted;
} Log;

void log_init(Log *l);
void log_push(Log *l, double now, int sys, const char *fmt, ...);
void log_clear(Log *l);
const LogMsg *log_get(const Log *l, int i);      /* 0 = oldest */
int  log_typed(const LogMsg *m, double now);     /* chars revealed so far */
int  log_speaking(const Log *l, double now);     /* a remark is being typed */

#endif
