/* voice.c - GLaDOS reads her replies aloud (see voice.h).
 *
 * The pipeline, one process group so a single kill stops it all:
 *
 *   chatglad --text lines--> piper --output_raw --raw s16--> chatglad --voice-filter --> pw-play/paplay/aplay
 *
 * The filter runs as a fresh copy of this program (exec, not just fork), so it
 * does not share the language model's memory or threads. */
#define _XOPEN_SOURCE 700
#include "voice.h"

#include <ctype.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <math.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/resource.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

static char piper[PATH_MAX], model[PATH_MAX], self[PATH_MAX], player[PATH_MAX], name[96];
static int rate = 22050, available, enabled, fx = 3;   /* strong */
static pid_t pg, pid_piper, pid_filter;
static int text_fd = -1;
static char pend[1024];
static size_t pend_n;
static int line_is_code, at_line_start = 1, in_tick, lead;

/* ---- finding things -------------------------------------------------------- */

static int executable(const char *p) { struct stat st; return stat(p, &st) == 0 && S_ISREG(st.st_mode) && access(p, X_OK) == 0; }

static int in_path(const char *prog, char *out, size_t cap) {
    const char *path = getenv("PATH");
    if (!path) path = "/usr/local/bin:/usr/bin:/bin";
    while (*path) {
        const char *e = strchr(path, ':');
        size_t n = e ? (size_t)(e - path) : strlen(path);
        if (n && n + strlen(prog) + 2 < cap) {
            snprintf(out, cap, "%.*s/%s", (int)n, path, prog);
            if (executable(out)) return 1;
        }
        path += n + (e ? 1 : 0);
    }
    return 0;
}

/* run the player for raw mono s16 at rate on stdin; spec is "path" or "path|alsa-device" */
static void exec_player(const char *spec, int out_rate) {
    char play[PATH_MAX], r[32], r2[32];
    snprintf(play, sizeof play, "%s", spec);
    char *dev = strchr(play, '|');
    if (dev) *dev++ = 0;
    snprintf(r, sizeof r, "--rate=%d", out_rate);
    snprintf(r2, sizeof r2, "%d", out_rate);
    const char *b = strrchr(play, '/');
    b = b ? b + 1 : play;
    if (!strcmp(b, "pw-play") || !strcmp(b, "pw-cat"))
        execl(play, play, "--rate", r2, "--channels", "1", "--format", "s16", "-", (char *)NULL);
    else if (!strcmp(b, "paplay"))
        execl(play, play, "--raw", r, "--channels=1", "--format=s16le", (char *)NULL);
    else if (dev)
        execl(play, play, "-q", "-D", dev, "-t", "raw", "-f", "S16_LE", "-c", "1", "-r", r2, (char *)NULL);
    else
        execl(play, play, "-q", "-t", "raw", "-f", "S16_LE", "-c", "1", "-r", r2, (char *)NULL);
    _exit(127);
}

/* does it really play? A tenth of a second of silence through it. On a text console (a Linux
 * tty) there is often no PipeWire or PulseAudio running, so pw-play and paplay are installed
 * but fail, and only ALSA works. */
static int player_works(const char *spec) {
    int p[2];
    if (pipe(p)) return 0;
    pid_t pid = fork();
    if (pid < 0) { close(p[0]); close(p[1]); return 0; }
    if (pid == 0) {
        dup2(p[0], 0);
        int dn = open("/dev/null", O_WRONLY);
        if (dn >= 0) { dup2(dn, 1); dup2(dn, 2); }
        for (int fd = 3; fd < 256; fd++) close(fd);
        exec_player(spec, 22050);
    }
    close(p[0]);
    static const char silence[4410];
    signal(SIGPIPE, SIG_IGN);
    if (write(p[1], silence, sizeof silence) < 0) { /* it may have died already */ }
    close(p[1]);
    int st = 0;
    for (int i = 0; i < 150; i++) {                    /* up to 3 seconds */
        pid_t w = waitpid(pid, &st, WNOHANG);
        if (w == pid) return WIFEXITED(st) && WEXITSTATUS(st) == 0;
        struct timespec ts = { 0, 20 * 1000 * 1000 };
        nanosleep(&ts, NULL);
    }
    kill(pid, SIGKILL);
    waitpid(pid, NULL, 0);
    return 0;
}

/* "sample_rate": 22050 and "dataset": "kristin" from the voice's .json */
static void read_config(const char *onnx) {
    char path[PATH_MAX + 8];
    snprintf(path, sizeof path, "%s.json", onnx);
    FILE *f = fopen(path, "r");
    const char *b = strrchr(onnx, '/');
    snprintf(name, sizeof name, "%.80s", b ? b + 1 : onnx);
    if (!f) return;
    char buf[8192];
    size_t n = fread(buf, 1, sizeof buf - 1, f);
    fclose(f);
    buf[n] = 0;
    char *r = strstr(buf, "\"sample_rate\"");
    if (r && (r = strchr(r, ':'))) { int v = atoi(r + 1); if (v >= 8000 && v <= 48000) rate = v; }
    char *d = strstr(buf, "\"dataset\"");
    if (d && (d = strchr(d, ':')) && (d = strchr(d, '"'))) {
        char *e = strchr(d + 1, '"');
        if (e && e - d - 1 < 60) snprintf(name, sizeof name, "%.*s", (int)(e - d - 1), d + 1);
    }
}

int voice_open(const char *dir, char *why, size_t why_cap) {
    why[0] = 0;
    const char *env = getenv("APERTURE_VOICE");
    if (env && (!strcmp(env, "0") || !strcasecmp(env, "off") || !strcasecmp(env, "no"))) {
        snprintf(why, why_cap, "turned off by APERTURE_VOICE");
        return 0;
    }
    ssize_t k = readlink("/proc/self/exe", self, sizeof self - 1);
    if (k > 0) self[k] = 0; else self[0] = 0;
    char p[PATH_MAX];
    if (strlen(dir) > PATH_MAX - 32) { snprintf(why, why_cap, "path too long"); return 0; }
    snprintf(p, sizeof p, "%s/piper/piper", dir);
    if (executable(p)) snprintf(piper, sizeof piper, "%s", p);
    else if (!in_path("piper", piper, sizeof piper) && !in_path("piper-tts", piper, sizeof piper)) {
        snprintf(why, why_cap, "Piper is not installed (make voice)");
        return 0;
    }
    if (env && *env && access(env, R_OK) == 0) snprintf(model, sizeof model, "%s", env);
    else {
        snprintf(p, sizeof p, "%s/voice.onnx", dir);
        if (access(p, R_OK) != 0) { snprintf(why, why_cap, "no voice file (make voice)"); return 0; }
        snprintf(model, sizeof model, "%s", p);
    }
    read_config(model);
    const char *pl = getenv("APERTURE_PLAYER");
    if (pl && *pl) { if (!in_path(pl, player, sizeof player)) snprintf(player, sizeof player, "%s", pl); }
    else {
        /* the first that really plays: a sound server, else ALSA's default, else the card itself */
        static const char *const TRY[][2] = { { "pw-play", NULL }, { "paplay", NULL }, { "aplay", NULL },
                                              { "aplay", "sysdefault" }, { "aplay", "plughw:0,0" } };
        int found = 0, any = 0;
        char path[PATH_MAX];
        player[0] = 0;
        for (size_t i = 0; i < sizeof TRY / sizeof *TRY && !found; i++) {
            if (!in_path(TRY[i][0], path, sizeof path)) continue;
            any = 1;
            char spec[PATH_MAX + 32];
            if (TRY[i][1]) snprintf(spec, sizeof spec, "%.4000s|%s", path, TRY[i][1]);
            else snprintf(spec, sizeof spec, "%.4000s", path);
            if (player_works(spec)) { snprintf(player, sizeof player, "%.4000s", spec); found = 1; }
        }
        if (!found) {
            if (!any) snprintf(why, why_cap, "no audio player found (install alsa-utils, pipewire or pulseaudio)");
            else if (access("/dev/snd", F_OK) == 0 && access("/dev/snd", R_OK | X_OK) != 0)
                snprintf(why, why_cap, "this user may not use the sound card (on a text console: "
                                       "sudo usermod -aG audio $USER, then log in again)");
            else snprintf(why, why_cap, "no player could play sound (tried pw-play, paplay and aplay; "
                                        "is there a sound card, and is your user in the audio group?)");
            return 0;
        }
    }
    const char *f = getenv("APERTURE_VOICE_FX");
    if (f && isdigit((unsigned char)*f)) voice_set_fx(atoi(f));
    signal(SIGPIPE, SIG_IGN);
    available = enabled = 1;
    return 1;
}

int voice_available(void) { return available; }
void voice_enable(int on) { enabled = on && available; if (!enabled) voice_stop(); }
int voice_enabled(void) { return enabled; }
void voice_set_fx(int level) { fx = level < 0 ? 0 : level > 3 ? 3 : level; }
int voice_fx(void) { return fx; }

const char *voice_describe(void) {
    static char d[256];
    char pl[PATH_MAX];
    snprintf(pl, sizeof pl, "%s", player);
    char *dev = strchr(pl, '|');
    if (dev) *dev++ = 0;
    const char *b = strrchr(pl, '/');
    snprintf(d, sizeof d, "%s through %.40s%s%.40s", name, b ? b + 1 : pl, dev ? " on " : "", dev ? dev : "");
    return d;
}

/* ---- the pipeline ---------------------------------------------------------- */

static double pitch(void) { return 1.0 + 0.04 * fx; }

static void child_setup(void) {
    struct rlimit rl;                              /* the chat's memory cap is for the model, not these */
    if (getrlimit(RLIMIT_DATA, &rl) == 0) { rl.rlim_cur = rl.rlim_max; setrlimit(RLIMIT_DATA, &rl); }
    signal(SIGPIPE, SIG_DFL);
    signal(SIGINT, SIG_IGN);                       /* Ctrl+C goes to the chat, which stops us */
    signal(SIGTERM, SIG_DFL);
}

/* start piper and the filter; wav: write there instead of playing. 0 on success */
static int start(const char *wav) {
    int t[2], a[2];
    if (pipe(t) || pipe(a)) return -1;
    char ls[32], ns[16], nw[16];
    snprintf(ls, sizeof ls, "%.3f", pitch() * 1.04);      /* slower, so the higher pitch keeps the tempo */
    snprintf(ns, sizeof ns, "%.3f", fx ? 0.40 : 0.667);   /* flatter, more machine-like delivery */
    snprintf(nw, sizeof nw, "%.3f", fx ? 0.50 : 0.8);
    pid_piper = fork();
    if (pid_piper < 0) return -1;
    if (pid_piper == 0) {
        setpgid(0, 0);
        child_setup();
        if (nice(4) == -1) { /* fine */ }
        dup2(t[0], 0);
        dup2(a[1], 1);
        int dn = open("/dev/null", O_WRONLY);
        if (dn >= 0) dup2(dn, 2);
        for (int fd = 3; fd < 256; fd++) close(fd);
        execl(piper, piper, "-q", "-m", model, "--output_raw", "--length_scale", ls, "--noise_scale", ns,
              "--noise_w", nw, "--sentence_silence", "0.3", (char *)NULL);
        _exit(127);
    }
    setpgid(pid_piper, pid_piper);
    pg = pid_piper;
    char r[16], f[8];
    snprintf(r, sizeof r, "%d", rate);
    snprintf(f, sizeof f, "%d", fx);
    pid_filter = fork();
    if (pid_filter < 0) { kill(-pg, SIGTERM); return -1; }
    if (pid_filter == 0) {
        setpgid(0, pg);
        child_setup();
        dup2(a[0], 0);
        for (int fd = 3; fd < 256; fd++) close(fd);
        const char *exe = self[0] ? self : "/proc/self/exe";
        execl(exe, exe, "--voice-filter", r, f, player, wav ? wav : "", (char *)NULL);
        _exit(127);
    }
    setpgid(pid_filter, pg);
    close(t[0]);
    close(a[0]);
    close(a[1]);
    text_fd = t[1];
    fcntl(text_fd, F_SETFD, FD_CLOEXEC);
    return 0;
}

static void reap(int block) {
    if (pid_piper > 0 && waitpid(pid_piper, NULL, block ? 0 : WNOHANG) == pid_piper) pid_piper = 0;
    if (pid_filter > 0 && waitpid(pid_filter, NULL, block ? 0 : WNOHANG) == pid_filter) pid_filter = 0;
    if (!pid_piper && !pid_filter) pg = 0;
}

void voice_poll(void) { if (pg > 0 && text_fd < 0) reap(0); }

void voice_stop(void) {
    if (text_fd >= 0) { close(text_fd); text_fd = -1; }
    if (pg > 0) {
        kill(-pg, SIGTERM);
        reap(1);
    }
    pend_n = 0;
}

void voice_begin(void) {
    pend_n = 0;
    line_is_code = in_tick = lead = 0;
    at_line_start = 1;
    if (!enabled) return;
    if (pg > 0) {
        reap(0);
        if (pg > 0) voice_stop();          /* still talking about the last thing: stop */
    }
    if (start(NULL) != 0) { voice_stop(); return; }
}

/* ---- what is worth saying -------------------------------------------------- */

static void speak_line(const char *s, size_t n) {
    if (text_fd < 0) return;
    char out[1100];
    size_t o = 0;
    int alnum = 0, symbols = 0, letters = 0;
    for (size_t i = 0; i < n && o < sizeof out - 16; i++) {
        unsigned char c = (unsigned char)s[i];
        if (!strncmp(s + i, "http://", 7) || !strncmp(s + i, "https://", 8)) {   /* links: not spelled out */
            while (i < n && s[i] != ' ') i++;
            o += (size_t)snprintf(out + o, sizeof out - o, "a link ");
            continue;
        }
        if (strchr("*_>|`~", c)) continue;
        if (strchr("{}[]();=<>&$\\", c)) symbols++;
        if (isalnum(c)) alnum++;
        if (isalpha(c)) letters++;
        if (c == '\n' || c == '\t') c = ' ';
        out[o++] = (char)c;
    }
    while (o && out[o - 1] == ' ') o--;
    out[o] = 0;
    if (letters < 2 || symbols * 4 > alnum) return;       /* code, a path or punctuation */
    const char *t = out;
    while (*t == ' ') t++;
    char last = o ? out[o - 1] : 0;
    if (*t == '#' || *t == '$' || last == ';' || last == '{' || last == '}' || strstr(t, "#include") ||
        !strncmp(t, "//", 2) || !strncmp(t, "/*", 2)) return;          /* code that was not indented */
    if (getenv("CHATGLAD_VOICE_DEBUG")) fprintf(stderr, "[voice] %s\n", out);
    out[o++] = '\n';
    if (write(text_fd, out, o) < 0) { /* piper is gone: stay quiet */ }
}

void voice_feed(const char *s, size_t n) {
    if (text_fd < 0) return;
    for (size_t i = 0; i < n; i++) {
        char c = s[i];
        if (at_line_start) {
            /* an indented line is code: the screen shows it, she does not read it */
            if (c == ' ') { if (++lead >= 4) line_is_code = 1; continue; }
            if (c == '\t') { line_is_code = 1; continue; }
            at_line_start = 0;
        }
        if (c == '\n') {
            if (!line_is_code && pend_n) speak_line(pend, pend_n);
            pend_n = 0;
            line_is_code = in_tick = lead = 0;
            at_line_start = 1;
            continue;
        }
        if (line_is_code) continue;
        if (c == '`') { in_tick = !in_tick; continue; }   /* `code` is skipped */
        if (in_tick) continue;
        if (pend_n < sizeof pend - 1) pend[pend_n++] = c;
        /* a finished sentence starts speaking while the rest is still being written */
        if (pend_n > 24 && c == ' ' && pend_n >= 2 && strchr(".!?", pend[pend_n - 2])) {
            speak_line(pend, pend_n);
            pend_n = 0;
        }
    }
}

void voice_end(void) {
    if (text_fd < 0) return;
    if (!line_is_code && pend_n) speak_line(pend, pend_n);
    pend_n = 0;
    close(text_fd);                    /* piper says what it has, then everything exits by itself */
    text_fd = -1;
}

int voice_say(const char *text, const char *wav) {
    if (!available && !(wav && piper[0] && model[0])) return -1;
    if (start(wav) != 0) return -1;
    voice_feed(text, strlen(text));
    voice_feed("\n", 1);
    voice_end();
    reap(1);
    return 0;
}

/* ---- the filter (chatglad --voice-filter RATE FX PLAYER [WAV]) ------------- */

typedef struct {
    int rate, fx;
    float hp_x, hp_y, hp_a;
    float comb[2048];
    int comb_i, comb_d;
    float cg, cm;
    float chorus[4096];
    int ch_i;
    double ch_phase, ring_phase;
    float chm;
} Fx;

static void fx_init(Fx *f, int rate, int level) {
    memset(f, 0, sizeof *f);
    f->rate = rate;
    f->fx = level;
    double rc = 1.0 / (2 * M_PI * 110.0), dt = 1.0 / rate;
    f->hp_a = (float)(rc / (rc + dt));
    f->comb_d = (int)(0.0032 * rate);                 /* 3.2 ms: a hollow, metallic ring */
    static const float CG[4] = { 0, 0.25f, 0.35f, 0.45f }, CM[4] = { 0, 0.25f, 0.35f, 0.45f }, CH[4] = { 0, 0.15f, 0.22f, 0.30f };
    f->cg = CG[level];
    f->cm = CM[level];
    f->chm = CH[level];
}

static float fx_sample(Fx *f, float x) {
    if (!f->fx) return x;
    /* high-pass: a thinner, speaker-like sound */
    float y = f->hp_a * (f->hp_y + x - f->hp_x);
    f->hp_x = x;
    f->hp_y = y;
    x = y;
    /* comb filter */
    int d = (f->comb_i - f->comb_d) & 2047;
    float c = x + f->cg * f->comb[d];
    f->comb[f->comb_i] = c;
    f->comb_i = (f->comb_i + 1) & 2047;
    /* chorus: a second voice, 6 +- 1.5 ms behind, slowly drifting */
    f->chorus[f->ch_i] = x;
    double delay = (0.006 + 0.0015 * sin(f->ch_phase)) * f->rate;
    f->ch_phase += 2 * M_PI * 0.35 / f->rate;
    double pos = f->ch_i - delay;
    while (pos < 0) pos += 4096;
    int i0 = (int)pos;
    float fr = (float)(pos - i0);
    float ch = f->chorus[i0 & 4095] * (1 - fr) + f->chorus[(i0 + 1) & 4095] * fr;
    f->ch_i = (f->ch_i + 1) & 4095;
    float out = x * (1 - f->cm - f->chm) + c * f->cm * 0.8f + ch * f->chm;
    if (f->fx >= 3) {                                   /* strong: a touch of ring modulation */
        out = out * 0.88f + out * 0.12f * (float)sin(f->ring_phase);
        f->ring_phase += 2 * M_PI * 48.0 / f->rate;
    }
    out *= 1.6f;
    return out / (1 + fabsf(out) * 0.25f);              /* gentle limiter */
}

static void put_le(unsigned char *p, unsigned v, int n) { for (int i = 0; i < n; i++) p[i] = (unsigned char)(v >> (8 * i)); }

int voice_filter_main(int argc, char **argv) {
    if (argc < 5) return 2;
    int in_rate = atoi(argv[2]), level = atoi(argv[3]);
    const char *play = argv[4], *wav = argc > 5 && argv[5][0] ? argv[5] : NULL;
    if (in_rate < 8000) in_rate = 22050;
    if (level < 0 || level > 3) level = 2;
    int out_rate = (int)(in_rate * (1.0 + 0.04 * level) + 0.5);   /* played faster = higher pitch */
    int out = -1;
    pid_t pp = -1;
    if (wav) {
        out = open(wav, O_WRONLY | O_CREAT | O_TRUNC, 0644);
        if (out < 0) return 1;
        unsigned char h[44] = { 0 };
        if (write(out, h, 44) != 44) return 1;            /* the header is filled in at the end */
    } else {
        int p[2];
        if (pipe(p)) return 1;
        pp = fork();
        if (pp == 0) {
            dup2(p[0], 0);
            close(p[0]);
            close(p[1]);
            int dn = open("/dev/null", O_WRONLY);
            if (dn >= 0) { dup2(dn, 1); dup2(dn, 2); }
            exec_player(play, out_rate);
        }
        close(p[0]);
        out = p[1];
    }
    Fx f;
    fx_init(&f, in_rate, level);
    unsigned char buf[8192], ob[8192];
    size_t keep = 0;
    unsigned long total = 0;
    for (;;) {
        ssize_t n = read(0, buf + keep, sizeof buf - keep);
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) break;
        size_t have = keep + (size_t)n, samples = have / 2;
        for (size_t i = 0; i < samples; i++) {
            short s = (short)(buf[2 * i] | buf[2 * i + 1] << 8);
            float y = fx_sample(&f, s / 32768.0f) * 32767.0f;
            if (y > 32767) y = 32767;
            if (y < -32768) y = -32768;
            short o = (short)lrintf(y);
            ob[2 * i] = (unsigned char)(o & 0xff);
            ob[2 * i + 1] = (unsigned char)((unsigned short)o >> 8);
        }
        size_t bytes = samples * 2, done = 0;
        while (done < bytes) {
            ssize_t w = write(out, ob + done, bytes - done);
            if (w < 0 && errno == EINTR) continue;
            if (w <= 0) return 0;
            done += (size_t)w;
        }
        total += bytes;
        keep = have - bytes;
        if (keep) buf[0] = buf[have - 1];
    }
    if (wav) {
        unsigned char h[44];
        memcpy(h, "RIFF", 4); put_le(h + 4, (unsigned)(36 + total), 4); memcpy(h + 8, "WAVEfmt ", 8);
        put_le(h + 16, 16, 4); put_le(h + 20, 1, 2); put_le(h + 22, 1, 2); put_le(h + 24, (unsigned)out_rate, 4);
        put_le(h + 28, (unsigned)out_rate * 2, 4); put_le(h + 32, 2, 2); put_le(h + 34, 16, 2);
        memcpy(h + 36, "data", 4); put_le(h + 40, (unsigned)total, 4);
        if (lseek(out, 0, SEEK_SET) == 0 && write(out, h, 44) != 44) return 1;
    }
    close(out);
    if (pp > 0) waitpid(pp, NULL, 0);
    return 0;
}
