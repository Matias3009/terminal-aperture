/* quipnet-train.c - trains the quip network (src/quipnet.h) and writes src/quipnet_weights.h.
 *
 *   make quipnet          (or: cc -O2 -DQN_NO_WEIGHTS -Isrc tools/quipnet-train.c src/quipnet.c -lm)
 *
 * There is no recorded data of people's terminals to learn from, and there shouldn't be. So it
 * learns from generated sessions: random but plausible situations (a command typed, an error
 * printed, a build finishing, idleness...) with random context (time since her last remark,
 * streaks, the hour, the subject silencing her...). For each one a teacher says how likely a
 * remark should be and of which kind: errors and dangerous commands almost always, routine
 * commands rarely, never right after another remark, less when she has been talkative or told
 * to be quiet, the same failing command again gets its own remark, a build that finally passes
 * too. The network learns that whole distribution (soft cross-entropy), which it can then
 * interpolate, and in aperture it keeps adjusting to the subject. Deterministic: same seed,
 * same weights. */
#define _DEFAULT_SOURCE
#include "quipnet.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static unsigned long long rng = 0x9e3779b97f4a7c15ull;
static double rnd(void) {                            /* xorshift64*, [0,1) */
    rng ^= rng >> 12; rng ^= rng << 25; rng ^= rng >> 27;
    return (double)((rng * 2685821657736338717ull) >> 11) / 9007199254740992.0;
}
static int irnd(int n) { return (int)(rnd() * n); }
static double logu(double a, double b) { return exp(log(a) + rnd() * (log(b) - log(a))); }

static const int SUBMIT_HINTS[] = { Q_THANKS, Q_EXIT, Q_WHOAMI, Q_EGG, Q_RMRF, Q_GITFORCE, Q_DISK, Q_CHMOD,
    Q_SHUTDOWN, Q_SUDO, Q_RM, Q_KILL, Q_UPDATE, Q_INSTALL, Q_DOCKER, Q_VIM, Q_SSH, Q_FETCH, Q_MAN, Q_INTERP,
    Q_NETWORK, Q_MONITOR, Q_HISTORY, Q_NAV, Q_TEST, Q_BUILD, Q_GIT, Q_CLEAR };
static const int OUTPUT_HINTS[] = { Q_NOTFOUND, Q_TYPO, Q_PERM, Q_NOFILE, Q_SEGV, Q_ERROR };
#define NA(a) ((int)(sizeof(a) / sizeof *(a)))

/* how much a remark of this kind is wanted, before timing and mood */
static double base(const QnCtx *c, int q) {
    switch (q) {
    case Q_THANKS: return 0.95; case Q_EXIT: return 0.9; case Q_WHOAMI: return 0.95; case Q_EGG: return 0.9;
    case Q_RMRF: case Q_GITFORCE: case Q_DISK: return 0.95; case Q_CHMOD: return 0.9; case Q_SHUTDOWN: return 0.85;
    case Q_SUDO: return 0.45; case Q_RM: return 0.4; case Q_KILL: return 0.5; case Q_UPDATE: return 0.55;
    case Q_INSTALL: return 0.4; case Q_DOCKER: return 0.35; case Q_VIM: return 0.4; case Q_SSH: return 0.45;
    case Q_FETCH: return 0.6; case Q_MAN: return 0.4; case Q_INTERP: return 0.2; case Q_NETWORK: return 0.25;
    case Q_MONITOR: return 0.3; case Q_HISTORY: return 0.45; case Q_NAV: return 0.04; case Q_TEST: return 0.45;
    case Q_BUILD: return 0.25; case Q_GIT: return 0.2; case Q_CLEAR: return 0.25;
    case Q_NOTFOUND: return 0.85; case Q_TYPO: return 0.95; case Q_PERM: return 0.85; case Q_NOFILE: return 0.75;
    case Q_SEGV: return 0.97; case Q_ERROR: return c->event == QE_FIN_FAIL ? 0.3 : 0.6;
    case Q_SUCCESS: return 0.07;
    case Q_IDLE: return c->idle_count == 0 ? 0.9 : c->idle_count == 1 ? 0.6 : 0.3;
    case Q_CTRLC: return 0.4; case Q_BELL: return 0.3;
    case Q_REPEAT: return 0.85;
    case Q_FAILSTREAK: return fmin(0.9, 0.45 + 0.15 * (c->fail_streak - 2));
    case Q_STREAK: return 0.25 + 0.03 * (c->ok_streak - 7);
    case Q_LATE: return 0.3;
    case Q_LONGRUN: return c->duration > 180 ? 0.7 : 0.45;
    case Q_BUILDOK: return 0.85;
    case Q_BUILDFAIL: return 0.7;
    default: return 0;
    }
}

static void teacher(const QnCtx *c, const unsigned char *allowed, float *t) {
    double w[QN_OUT] = { 0 }, keep = 1, sum = 0;
    int alarm = 0;
    for (int o = 0; o < Q_COUNT; o++) {
        if (!allowed[o]) continue;
        w[o] = fmin(0.97, base(c, o));
        if (glados_is_alarming((Quip)o) || o == Q_RMRF || o == Q_DISK) alarm = 1;
    }
    for (int o = 0; o < Q_COUNT; o++) { keep *= 1 - w[o]; sum += w[o]; }
    double speak = 1 - keep;
    double s = c->since_quip, damp;                  /* not on top of her last remark */
    if (s < 1.5) damp = 0;
    else if (s < 4) damp = alarm ? 0.45 : 0.03;
    else if (s < 10) damp = alarm ? 0.9 : 0.45;
    else if (s < 30) damp = alarm ? 1 : 0.85;
    else damp = 1;
    damp *= pow(alarm ? 0.95 : 0.87, c->recent_quips);   /* talkative lately: less (danger still gets said) */
    damp *= pow(0.5, c->dismissals);                 /* told to be quiet lately: much less */
    if (c->commented) damp *= alarm ? 0.3 : 0.08;    /* this command already got its remark */
    speak *= damp;
    memset(t, 0, sizeof(float) * QN_OUT);
    if (sum > 0) for (int o = 0; o < Q_COUNT; o++) t[o] = (float)(speak * w[o] / sum);
    t[QN_SILENT] = (float)(1 - speak);
}

static void sample(QnCtx *c) {
    memset(c, 0, sizeof *c);
    double e = rnd();
    c->event = e < 0.40 ? QE_SUBMIT : e < 0.55 ? QE_OUTPUT : e < 0.75 ? QE_FIN_OK : e < 0.87 ? QE_FIN_FAIL :
               e < 0.92 ? QE_IDLE : e < 0.97 ? QE_CTRLC : QE_BELL;
    switch (c->event) {
    case QE_SUBMIT: c->hint = rnd() < 0.45 ? Q_NONE : SUBMIT_HINTS[irnd(NA(SUBMIT_HINTS))]; break;
    case QE_OUTPUT: c->hint = OUTPUT_HINTS[irnd(NA(OUTPUT_HINTS))]; break;
    case QE_FIN_OK: c->hint = Q_SUCCESS; break;
    case QE_FIN_FAIL: c->hint = Q_ERROR; break;
    case QE_IDLE: c->hint = Q_IDLE; break;
    case QE_CTRLC: c->hint = Q_CTRLC; break;
    default: c->hint = Q_BELL; break;
    }
    c->since_quip = logu(0.3, 3600);
    c->recent_quips = rnd() < 0.5 ? 0 : irnd(7);
    c->fail_streak = rnd() < 0.6 ? 0 : irnd(7);
    c->ok_streak = rnd() < 0.4 ? 0 : irnd(16);
    c->repeat = rnd() < 0.2;
    c->prev_failed = rnd() < 0.35;
    c->duration = c->event == QE_FIN_OK || c->event == QE_FIN_FAIL ? logu(0.1, 900) : 0;
    c->hour = irnd(24);
    c->late_said = rnd() < 0.5;
    c->is_build = c->hint == Q_BUILD || c->hint == Q_TEST ? rnd() < 0.9 :
                  (c->event == QE_FIN_OK || c->event == QE_FIN_FAIL) ? rnd() < 0.3 : rnd() < 0.1;
    c->prev_build_failed = c->is_build && rnd() < 0.4;
    c->dismissals = rnd() < 0.7 ? 0 : rnd() * 4;
    c->idle_count = irnd(3);
    c->commented = (c->event == QE_OUTPUT || c->event == QE_FIN_OK || c->event == QE_FIN_FAIL) && rnd() < 0.3;
}

/* Adam on the whole parameter vector */
#define NP ((int)(sizeof(QuipNet) / sizeof(float)))
static float m1[NP], m2[NP];

static void grad(const QuipNet *n, const float *x, const unsigned char *al, const float *t, QuipNet *g, double *loss) {
    float h[QN_HID], p[QN_OUT], dh[QN_HID] = { 0 };
    qn_forward(n, x, al, h, p);
    for (int o = 0; o < QN_OUT; o++) {
        if (!al[o]) continue;
        if (t[o] > 0) *loss -= t[o] * log(p[o] + 1e-9) - t[o] * log(t[o]);   /* KL(t || p) */
        float d = p[o] - t[o];
        for (int j = 0; j < QN_HID; j++) { dh[j] += d * n->w2[o][j]; g->w2[o][j] += d * h[j]; }
        g->b2[o] += d;
    }
    for (int j = 0; j < QN_HID; j++) {
        float d = dh[j] * (1 - h[j] * h[j]);
        for (int i = 0; i < QN_IN; i++) if (x[i] != 0) g->w1[j][i] += d * x[i];
        g->b1[j] += d;
    }
}

static double evaluate(const QuipNet *n, int count, double *speak_err, double *kind_agree) {
    unsigned long long saved = rng;
    rng = 0x1234567887654321ull;                      /* the same held-out sessions every time */
    double loss = 0, se = 0;
    int agree = 0, spoken = 0;
    for (int k = 0; k < count; k++) {
        QnCtx c; float x[QN_IN], t[QN_OUT], h[QN_HID], p[QN_OUT]; unsigned char al[QN_OUT];
        sample(&c); qn_features(&c, x); qn_mask(&c, al); teacher(&c, al, t);
        qn_forward(n, x, al, h, p);
        for (int o = 0; o < QN_OUT; o++) if (al[o] && t[o] > 0) loss -= t[o] * log(p[o] + 1e-9) - t[o] * log(t[o]);
        se += fabs((1 - p[QN_SILENT]) - (1 - t[QN_SILENT]));
        if (t[QN_SILENT] < 0.9) {                      /* when a remark is likely: the right kind? */
            int bt = 0, bp = 0;
            for (int o = 0; o < Q_COUNT; o++) { if (t[o] > t[bt]) bt = o; if (p[o] > p[bp]) bp = o; }
            agree += bt == bp;
            spoken++;
        }
    }
    rng = saved;
    *speak_err = se / count;
    *kind_agree = spoken ? (double)agree / spoken : 1;
    return loss / count;
}

int main(int argc, char **argv) {
    const char *out = argc > 1 ? argv[1] : "src/quipnet_weights.h";
    static QuipNet n, g;
    float *pw = (float *)&n;
    for (int j = 0; j < QN_HID; j++) for (int i = 0; i < QN_IN; i++) n.w1[j][i] = (float)((rnd() * 2 - 1) * sqrt(6.0 / (QN_IN + QN_HID)));
    for (int o = 0; o < QN_OUT; o++) for (int j = 0; j < QN_HID; j++) n.w2[o][j] = (float)((rnd() * 2 - 1) * sqrt(6.0 / (QN_HID + QN_OUT)));

    const int steps = 30000, batch = 64;
    const double b1 = 0.9, b2 = 0.999;
    double run = 0;
    for (int s = 1; s <= steps; s++) {
        memset(&g, 0, sizeof g);
        double loss = 0;
        for (int k = 0; k < batch; k++) {
            QnCtx c; float x[QN_IN], t[QN_OUT]; unsigned char al[QN_OUT];
            sample(&c); qn_features(&c, x); qn_mask(&c, al); teacher(&c, al, t);
            grad(&n, x, al, t, &g, &loss);
        }
        double lr = 0.01 * (s < steps * 0.7 ? 1 : 0.2);
        float *gw = (float *)&g;
        for (int i = 0; i < NP; i++) {
            float gi = gw[i] / batch;
            m1[i] = (float)(b1 * m1[i] + (1 - b1) * gi);
            m2[i] = (float)(b2 * m2[i] + (1 - b2) * gi * gi);
            double mh = m1[i] / (1 - pow(b1, s)), vh = m2[i] / (1 - pow(b2, s));
            pw[i] -= (float)(lr * mh / (sqrt(vh) + 1e-8));
        }
        run = s == 1 ? loss / batch : 0.99 * run + 0.01 * loss / batch;
        if (s % 5000 == 0) {
            double se, ka, el = evaluate(&n, 20000, &se, &ka);
            printf("step %5d  train KL %.4f  held-out KL %.4f  speak-prob error %.3f  right kind %.1f%%\n",
                   s, run, el, se, ka * 100);
        }
    }

    FILE *f = fopen(out, "w");
    if (!f) { perror(out); return 1; }
    fprintf(f, "/* quipnet_weights.h - generated by tools/quipnet-train.c (make quipnet); do not edit */\n");
    fprintf(f, "#define QN_W_IN %d\n#define QN_W_HID %d\n#define QN_W_OUT %d\n", QN_IN, QN_HID, QN_OUT);
    fprintf(f, "static const float QN_WEIGHTS[%d] = {\n", NP);
    for (int i = 0; i < NP; i++) fprintf(f, "%.6g,%s", pw[i], i % 10 == 9 ? "\n" : " ");
    fprintf(f, "};\n");
    fclose(f);
    printf("%d weights written to %s\n", NP, out);
    return 0;
}
