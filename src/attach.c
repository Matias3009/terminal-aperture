/* attach.c - background chatglad sessions (see attach.h). */
#define _XOPEN_SOURCE 700
#define _DEFAULT_SOURCE            /* cfmakeraw, forkpty */
#include "attach.h"

#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <poll.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <sys/wait.h>
#include <termios.h>
#include <time.h>
#include <unistd.h>
#if defined(__APPLE__)
#include <util.h>
#else
#include <pty.h>
#endif

#define RING (64 * 1024)          /* output kept for replay on reattach */
#define REPLAY (12 * 1024)        /* how much of it is shown again */

/* client -> server frames: 'i' len16 data (keyboard input), 'w' rows16 cols16 (size) */

static int session_paths(char *sock, char *pid, size_t cap) {
    const char *dir = getenv("APERTURE_SESSION");
    if (!dir || !*dir) return -1;
    struct sockaddr_un a;
    if (strlen(dir) + 16 >= sizeof a.sun_path) return -1;
    snprintf(sock, cap, "%s/chatglad.sock", dir);
    snprintf(pid, cap, "%s/chatglad.pid", dir);
    return 0;
}

static int connect_to(const char *path) {
    int fd = socket(AF_UNIX, SOCK_STREAM, 0);
    if (fd < 0) return -1;
    struct sockaddr_un a;
    memset(&a, 0, sizeof a);
    a.sun_family = AF_UNIX;
    if (strlen(path) >= sizeof a.sun_path) { close(fd); return -1; }
    memcpy(a.sun_path, path, strlen(path) + 1);
    if (connect(fd, (struct sockaddr *)&a, sizeof a) < 0) { close(fd); return -1; }
    return fd;
}

static int write_all(int fd, const void *buf, size_t n) {
    const char *p = buf;
    while (n) {
        ssize_t w = write(fd, p, n);
        if (w < 0) { if (errno == EINTR) continue; return -1; }
        p += w;
        n -= (size_t)w;
    }
    return 0;
}

/* ---- the server ------------------------------------------------------------------- */

static volatile sig_atomic_t server_quit;
static void on_term(int sig) { (void)sig; server_quit = 1; }

static char ring[RING];
static size_t ring_len, ring_pos;     /* ring_pos: where the next byte goes */

static void ring_add(const char *s, size_t n) {
    for (size_t i = 0; i < n; i++) {
        ring[ring_pos] = s[i];
        ring_pos = (ring_pos + 1) % RING;
        if (ring_len < RING) ring_len++;
    }
}

/* the last REPLAY bytes, starting at a line */
static void ring_replay(int fd) {
    size_t n = ring_len < REPLAY ? ring_len : REPLAY;
    char *tmp = malloc(n + 1);
    if (!tmp) return;
    for (size_t i = 0; i < n; i++) tmp[i] = ring[(ring_pos + RING - n + i) % RING];
    size_t start = 0;
    if (n == REPLAY) { char *nl = memchr(tmp, '\n', n); if (nl) start = (size_t)(nl - tmp) + 1; }
    /* the detach request /bg printed is in there too: replayed, it would detach the client at once */
    static const char seq[] = ATTACH_DETACH_SEQ;
    size_t o = start, sl = sizeof seq - 1;
    for (size_t i = start; i < n;) {
        if (i + sl <= n && !memcmp(tmp + i, seq, sl)) { i += sl; continue; }
        tmp[o++] = tmp[i++];
    }
    write_all(fd, tmp + start, o - start);
    free(tmp);
}

static void server(int lfd, const char *sock_path, const char *pid_path, char **argv, struct winsize ws) {
    int master;
    pid_t child = forkpty(&master, NULL, NULL, &ws);
    if (child < 0) _exit(1);
    if (child == 0) {
        close(lfd);
        setenv(ATTACH_INNER_ENV, "1", 1);
        char self[PATH_MAX];
        ssize_t n = readlink("/proc/self/exe", self, sizeof self - 1);
        if (n > 0) { self[n] = 0; execv(self, argv); }
        execvp(argv[0], argv);
        _exit(127);
    }
    signal(SIGTERM, on_term);
    signal(SIGHUP, SIG_IGN);
    signal(SIGINT, SIG_IGN);
    signal(SIGPIPE, SIG_IGN);

    int client = -1, attaches = 0;
    char in[4096];
    unsigned char frame[5];
    size_t have = 0;               /* bytes of the current frame header read */
    size_t want_data = 0;          /* input bytes still to forward */
    time_t last_check = time(NULL);
    struct stat st;
    const char *ap = getenv("APERTURE_PID");
    pid_t aperture = ap ? (pid_t)atol(ap) : 0;

    while (!server_quit) {
        struct pollfd pf[3] = { { master, POLLIN, 0 }, { lfd, POLLIN, 0 }, { client, POLLIN, 0 } };
        int r = poll(pf, client >= 0 ? 3 : 2, 2000);
        if (r < 0 && errno != EINTR) break;
        /* aperture gone (its session folder removed our socket): stop */
        if (time(NULL) - last_check >= 2) {
            last_check = time(NULL);
            if (stat(sock_path, &st) < 0) break;
            if (aperture > 1 && kill(aperture, 0) < 0 && errno == ESRCH) break;   /* aperture died */
        }
        if (r <= 0) continue;
        if (pf[0].revents & (POLLIN | POLLHUP | POLLERR)) {
            ssize_t n = read(master, in, sizeof in);
            if (n <= 0) break;                         /* the chat ended */
            ring_add(in, (size_t)n);
            if (client >= 0 && write_all(client, in, (size_t)n) < 0) { close(client); client = -1; }
        }
        if (pf[1].revents & POLLIN) {
            int c = accept(lfd, NULL, NULL);
            if (c >= 0) {
                if (client >= 0) {
                    static const char moved[] = "\r\n[ chatglad was resumed in another terminal ]\r\n";
                    write_all(client, moved, sizeof moved - 1);
                    close(client);
                }
                client = c;
                have = want_data = 0;
                if (attaches++) {                  /* resuming: show where the chat was */
                    static const char sep[] = "\r\n\033[2m------------- chatglad resumed -------------\033[0m\r\n";
                    write_all(client, sep, sizeof sep - 1);
                    ring_replay(client);
                }
            }
        }
        if (client >= 0 && (pf[2].revents & (POLLIN | POLLHUP | POLLERR))) {
            ssize_t n = read(client, in, sizeof in);
            if (n <= 0) { close(client); client = -1; continue; }   /* detached */
            for (ssize_t i = 0; i < n;) {
                if (want_data) {
                    size_t k = (size_t)(n - i) < want_data ? (size_t)(n - i) : want_data;
                    write_all(master, in + i, k);
                    i += (ssize_t)k;
                    want_data -= k;
                    continue;
                }
                frame[have++] = (unsigned char)in[i++];
                if (frame[0] == 'i' && have == 3) { want_data = (size_t)frame[1] << 8 | frame[2]; have = 0; }
                else if (frame[0] == 'w' && have == 5) {
                    struct winsize w = { 0 };
                    w.ws_row = (unsigned short)(frame[1] << 8 | frame[2]);
                    w.ws_col = (unsigned short)(frame[3] << 8 | frame[4]);
                    if (w.ws_row && w.ws_col) ioctl(master, TIOCSWINSZ, &w);   /* the chat gets SIGWINCH */
                    have = 0;
                } else if (frame[0] != 'i' && frame[0] != 'w') have = 0;     /* garbage: resync */
            }
        }
    }
    if (client >= 0) close(client);
    kill(child, SIGHUP);
    close(master);
    for (int i = 0; i < 20 && waitpid(child, NULL, WNOHANG) == 0; i++) {
        struct timespec ts = { 0, 100 * 1000 * 1000 };
        nanosleep(&ts, NULL);
    }
    if (waitpid(child, NULL, WNOHANG) == 0) { kill(child, SIGKILL); waitpid(child, NULL, 0); }
    unlink(sock_path);
    unlink(pid_path);
    _exit(0);
}

/* start the server, detached from this terminal; returns 0 when its socket is listening */
static int start_server(const char *sock_path, const char *pid_path, char **argv) {
    struct winsize ws = { 24, 80, 0, 0 };
    ioctl(STDIN_FILENO, TIOCGWINSZ, &ws);
    unlink(sock_path);
    int lfd = socket(AF_UNIX, SOCK_STREAM, 0);
    if (lfd < 0) return -1;
    struct sockaddr_un a;
    memset(&a, 0, sizeof a);
    a.sun_family = AF_UNIX;
    if (strlen(sock_path) >= sizeof a.sun_path) { close(lfd); return -1; }
    memcpy(a.sun_path, sock_path, strlen(sock_path) + 1);
    mode_t old = umask(077);                          /* only this user may attach */
    int ok = bind(lfd, (struct sockaddr *)&a, sizeof a) == 0 && listen(lfd, 4) == 0;
    umask(old);
    if (!ok) { close(lfd); return -1; }

    pid_t p = fork();
    if (p < 0) { close(lfd); return -1; }
    if (p == 0) {
        setsid();
        if (fork() != 0) _exit(0);                    /* the server is reparented, not our child */
        int null = open("/dev/null", O_RDWR);
        dup2(null, 0);
        dup2(null, 1);
        dup2(null, 2);
        if (null > 2) close(null);
        FILE *f = fopen(pid_path, "w");
        if (f) { fprintf(f, "%ld\n", (long)getpid()); fclose(f); }
        server(lfd, sock_path, pid_path, argv, ws);
    }
    close(lfd);
    waitpid(p, NULL, 0);
    return 0;
}

/* ---- the client ----------------------------------------------------------------------- */

static volatile sig_atomic_t resized;
static void on_winch(int sig) { (void)sig; resized = 1; }

static void send_size(int fd) {
    struct winsize ws;
    if (ioctl(STDIN_FILENO, TIOCGWINSZ, &ws) < 0) return;
    unsigned char f[5] = { 'w', (unsigned char)(ws.ws_row >> 8), (unsigned char)ws.ws_row,
                           (unsigned char)(ws.ws_col >> 8), (unsigned char)ws.ws_col };
    write_all(fd, f, sizeof f);
}

static void send_input(int fd, const char *s, size_t n) {
    while (n) {
        size_t k = n > 4096 ? 4096 : n;
        unsigned char h[3] = { 'i', (unsigned char)(k >> 8), (unsigned char)k };
        if (write_all(fd, h, 3) < 0 || write_all(fd, s, k) < 0) return;
        s += k;
        n -= k;
    }
}

int attach_run(int argc, char **argv) {
    char sock_path[PATH_MAX], pid_path[PATH_MAX];
    if (getenv(ATTACH_INNER_ENV) || session_paths(sock_path, pid_path, sizeof sock_path) < 0) return -1;
    if (!isatty(STDIN_FILENO) || !isatty(STDOUT_FILENO)) return -1;

    int fd = connect_to(sock_path);
    if (fd >= 0) {
        if (argc > 1) fprintf(stderr, "chatglad is already running in the background; options are ignored "
                                      "(/exit it first to restart with them)\n");
    } else {
        if (start_server(sock_path, pid_path, argv) < 0) return -1;
        for (int i = 0; i < 100 && fd < 0; i++) {     /* up to 5 s for it to listen */
            fd = connect_to(sock_path);
            if (fd < 0) { struct timespec ts = { 0, 50 * 1000 * 1000 }; nanosleep(&ts, NULL); }
        }
        if (fd < 0) return -1;
    }

    struct termios saved, raw;
    tcgetattr(STDIN_FILENO, &saved);
    raw = saved;
    cfmakeraw(&raw);
    tcsetattr(STDIN_FILENO, TCSANOW, &raw);
    struct sigaction sa;
    memset(&sa, 0, sizeof sa);
    sa.sa_handler = on_winch;
    sigaction(SIGWINCH, &sa, NULL);
    signal(SIGPIPE, SIG_IGN);
    send_size(fd);
    if (getenv("APERTURE_TERM")) { printf("\033]7770;7;1\007"); fflush(stdout); }   /* clicks back on (see vt.c) */

    static const char seq[] = ATTACH_DETACH_SEQ;
    const size_t seql = sizeof seq - 1;
    char buf[8192 + sizeof seq];
    size_t keep = 0;                 /* bytes held back: maybe the start of the detach sequence */
    int detached = 0;
    for (;;) {
        if (resized) { resized = 0; send_size(fd); }
        struct pollfd pf[2] = { { STDIN_FILENO, POLLIN, 0 }, { fd, POLLIN, 0 } };
        if (poll(pf, 2, -1) < 0) { if (errno == EINTR) continue; break; }
        if (pf[0].revents & POLLIN) {
            char in[4096];
            ssize_t n = read(STDIN_FILENO, in, sizeof in);
            if (n <= 0) break;
            char *z = memchr(in, 0x1a, (size_t)n);              /* Ctrl+Z */
            if (z) { send_input(fd, in, (size_t)(z - in)); detached = 1; break; }
            send_input(fd, in, (size_t)n);
        }
        if (pf[1].revents & (POLLIN | POLLHUP | POLLERR)) {
            ssize_t n = read(fd, buf + keep, sizeof buf - keep - 1);
            if (n <= 0) {                                      /* the chat ended */
                if (keep) write_all(STDOUT_FILENO, buf, keep);
                break;
            }
            size_t len = keep + (size_t)n;
            buf[len] = 0;
            char *hit = NULL;
            for (size_t i = 0; i + seql <= len; i++) if (!memcmp(buf + i, seq, seql)) { hit = buf + i; break; }
            if (hit) {
                write_all(STDOUT_FILENO, buf, (size_t)(hit - buf));
                detached = 1;
                break;
            }
            /* hold back a tail that could be the start of the sequence */
            keep = 0;
            for (size_t k = seql - 1; k > 0; k--)
                if (len >= k && !memcmp(buf + len - k, seq, k)) { keep = k; break; }
            write_all(STDOUT_FILENO, buf, len - keep);
            memmove(buf, buf + len - keep, keep);
        }
    }
    tcsetattr(STDIN_FILENO, TCSANOW, &saved);
    close(fd);
    if (detached)
        printf("\033]7770;0\007\033]7770;7;0\007\r\n\033[2m[ chatglad is waiting in the background, model loaded: "
               "type chatglad to resume ]\033[0m\n");
    fflush(stdout);
    return 0;
}
