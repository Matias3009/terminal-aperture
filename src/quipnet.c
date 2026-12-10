/* quipnet.c - the micro network that decides when and what she says (see quipnet.h) */
#ifndef _DEFAULT_SOURCE
#define _DEFAULT_SOURCE
#endif
#include "quipnet.h"

#include <errno.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <sys/stat.h>

static float squash(double v, double scale) { return (float)(1.0 - exp(-v / scale)); }   /* 0..1 */

void qn_features(const QnCtx *c, float *x) {
    memset(x, 0, sizeof(float) * QN_IN);
    if (c->event >= 0 && c->event < QE_EVENTS) x[c->event] = 1;
    if (c->hint >= 0 && c->hint < Q_COUNT) x[QE_EVENTS + c->hint] = 1;
    float *k = x + QE_EVENTS + Q_COUNT;
    double h = c->hour * (2 * M_PI / 24);
    k[0] = squash(c->since_quip, 20);
    k[1] = squash(c->since_quip, 180);
    k[2] = (float)(c->recent_quips > 6 ? 6 : c->recent_quips) / 6;
    k[3] = (float)(c->fail_streak > 5 ? 5 : c->fail_streak) / 5;
    k[4] = (float)(c->ok_streak > 12 ? 12 : c->ok_streak) / 12;
    k[5] = (float)c->repeat;
    k[6] = (float)c->prev_failed;
    k[7] = c->duration > 0 ? (float)(log1p(c->duration) / log1p(600.0)) : 0;
    if (k[7] > 1) k[7] = 1;
    k[8] = (float)sin(h);
    k[9] = (float)cos(h);
    k[10] = c->hour < 6 && !c->late_said ? 1 : 0;
    k[11] = (float)c->is_build;
    k[12] = (float)c->prev_build_failed;
    k[13] = (float)(c->dismissals > 4 ? 1 : c->dismissals / 4);
    k[14] = (float)(c->idle_count > 3 ? 3 : c->idle_count) / 3;
    k[15] = (float)c->commented;
}

static int fails_now(const QnCtx *c) {
    return c->event == QE_FIN_FAIL || (c->event == QE_OUTPUT && c->hint >= 0);
}

void qn_mask(const QnCtx *c, unsigned char *allowed) {
    memset(allowed, 0, QN_OUT);
    allowed[QN_SILENT] = 1;
    if (c->hint >= 0 && c->hint < Q_COUNT) allowed[c->hint] = 1;
    int fin = c->event == QE_FIN_OK || c->event == QE_FIN_FAIL;
    if (c->repeat && c->prev_failed && fails_now(c)) allowed[Q_REPEAT] = 1;
    if (c->fail_streak >= 2 && fails_now(c)) allowed[Q_FAILSTREAK] = 1;
    if (c->ok_streak >= 7 && c->event == QE_FIN_OK) allowed[Q_STREAK] = 1;
    if (c->hour < 6 && !c->late_said && (c->event == QE_SUBMIT || c->event == QE_FIN_OK)) allowed[Q_LATE] = 1;
    if (fin && c->duration > 45) allowed[Q_LONGRUN] = 1;
    if (c->is_build && c->event == QE_FIN_OK && c->prev_build_failed) allowed[Q_BUILDOK] = 1;
    if (c->is_build && c->event == QE_FIN_FAIL) allowed[Q_BUILDFAIL] = 1;
}

void qn_forward(const QuipNet *n, const float *x, const unsigned char *allowed, float *h, float *p) {
    for (int j = 0; j < QN_HID; j++) {
        float s = n->b1[j];
        for (int i = 0; i < QN_IN; i++) if (x[i] != 0) s += n->w1[j][i] * x[i];
        h[j] = tanhf(s);
    }
    float mx = -1e30f;
    for (int o = 0; o < QN_OUT; o++) {
        if (!allowed[o]) { p[o] = 0; continue; }
        float s = n->b2[o];
        for (int j = 0; j < QN_HID; j++) s += n->w2[o][j] * h[j];
        p[o] = s;
        if (s > mx) mx = s;
    }
    float sum = 0;
    for (int o = 0; o < QN_OUT; o++) if (allowed[o]) { p[o] = expf(p[o] - mx); sum += p[o]; }
    for (int o = 0; o < QN_OUT; o++) if (allowed[o]) p[o] /= sum;
}

void qn_learn(QuipNet *n, const float *x, const unsigned char *allowed, const float *target, float lr) {
    float h[QN_HID], p[QN_OUT], dh[QN_HID] = { 0 };
    qn_forward(n, x, allowed, h, p);
    for (int o = 0; o < QN_OUT; o++) {
        if (!allowed[o]) continue;
        float g = p[o] - target[o];              /* softmax + cross-entropy */
        for (int j = 0; j < QN_HID; j++) { dh[j] += g * n->w2[o][j]; n->w2[o][j] -= lr * g * h[j]; }
        n->b2[o] -= lr * g;
    }
    for (int j = 0; j < QN_HID; j++) {
        float g = dh[j] * (1 - h[j] * h[j]);
        for (int i = 0; i < QN_IN; i++) if (x[i] != 0) n->w1[j][i] -= lr * g * x[i];
        n->b1[j] -= lr * g;
    }
}

static const char *const NAMES[QN_OUT] = {
    "greet", "notfound", "perm", "nofile", "error", "segv", "sudo", "rm", "rmrf", "clear", "git", "gitforce",
    "exit", "ctrlc", "idle", "success", "thanks", "build", "vim", "ssh", "whoami", "bell", "shelldied", "theme",
    "scroll", "fetch", "typo", "install", "update", "docker", "kill", "chmod", "man", "interp", "network",
    "monitor", "history", "nav", "test", "disk", "shutdown", "egg", "repeat", "failstreak", "streak", "late",
    "longrun", "buildok", "buildfail", "silent",
};
const char *quipnet_name(int out) { return out >= 0 && out < QN_OUT ? NAMES[out] : "?"; }

#ifndef QN_NO_WEIGHTS
#include "quipnet_weights.h"
_Static_assert(QN_W_IN == QN_IN && QN_W_HID == QN_HID && QN_W_OUT == QN_OUT,
               "quipnet_weights.h is out of date: run make quipnet");
_Static_assert(sizeof QN_WEIGHTS == sizeof(QuipNet), "quipnet_weights.h has the wrong size");

static QuipNet net;
static int learned;                  /* updates since the last save */
static struct { int valid; float x[QN_IN]; unsigned char allowed[QN_OUT]; int out; } last;

/* her recent remarks and how they landed, replayed when she dreams */
#define QN_MEM 128
static struct { float x[QN_IN]; unsigned char allowed[QN_OUT]; int out; float reward; time_t t; int settled; } mem[QN_MEM];
static int mem_n, mem_last = -1;

static int net_path(char *out, size_t cap, int make_dir) {
    const char *xdg = getenv("XDG_CONFIG_HOME"), *home = getenv("HOME");
    char dir[4096];
    if (xdg && *xdg) snprintf(dir, sizeof dir, "%s/aperture", xdg);
    else if (home && *home) snprintf(dir, sizeof dir, "%s/.config/aperture", home);
    else return -1;
    if (make_dir) {
        char parent[4096];
        snprintf(parent, sizeof parent, "%s", dir);
        char *sl = strrchr(parent, '/');
        if (sl) { *sl = 0; mkdir(parent, 0755); }
        if (mkdir(dir, 0755) < 0 && errno != EEXIST) return -1;
    }
    snprintf(out, cap, "%s/quipnet.bin", dir);
    return 0;
}

static const char MAGIC[8] = "QNET1\0\0";

void quipnet_init(void) {
    memcpy(&net, QN_WEIGHTS, sizeof net);
    char path[4200];
    if (net_path(path, sizeof path, 0) < 0) return;
    FILE *f = fopen(path, "rb");
    if (!f) return;
    char m[8];
    int dims[3];
    QuipNet tmp;
    if (fread(m, 1, 8, f) == 8 && !memcmp(m, MAGIC, 8) && fread(dims, sizeof dims, 1, f) == 1 &&
        dims[0] == QN_IN && dims[1] == QN_HID && dims[2] == QN_OUT && fread(&tmp, sizeof tmp, 1, f) == 1)
        net = tmp;                    /* a different shape (an older aperture): start from the built-in one */
    fclose(f);
}

void quipnet_save(void) {
    if (!learned) return;
    char path[4200], tmp[4300];
    if (net_path(path, sizeof path, 1) < 0) return;
    snprintf(tmp, sizeof tmp, "%s.tmp", path);
    FILE *f = fopen(tmp, "wb");
    if (!f) return;
    int dims[3] = { QN_IN, QN_HID, QN_OUT };
    int ok = fwrite(MAGIC, 1, 8, f) == 8 && fwrite(dims, sizeof dims, 1, f) == 1 && fwrite(&net, sizeof net, 1, f) == 1;
    if (fclose(f) != 0) ok = 0;
    if (ok && rename(tmp, path) == 0) learned = 0;
    else remove(tmp);
}

Quip quipnet_decide(const QnCtx *c, float *p_out) {
    float x[QN_IN], h[QN_HID], p[QN_OUT];
    unsigned char allowed[QN_OUT];
    qn_features(c, x);
    qn_mask(c, allowed);
    qn_forward(&net, x, allowed, h, p);
    if (p_out) memcpy(p_out, p, sizeof p);
    double r = (double)random() / ((double)RAND_MAX + 1.0), acc = 0;
    int out = QN_SILENT;
    for (int o = 0; o < QN_OUT; o++) {
        if (!allowed[o]) continue;
        acc += p[o];
        if (r < acc) { out = o; break; }
    }
    if (out == QN_SILENT) return Q_NONE;
    last.valid = 1;
    memcpy(last.x, x, sizeof x);
    memcpy(last.allowed, allowed, sizeof allowed);
    last.out = out;
    int slot = mem_n < QN_MEM ? mem_n++ : (int)(random() % QN_MEM);
    memcpy(mem[slot].x, x, sizeof x);
    memcpy(mem[slot].allowed, allowed, sizeof allowed);
    mem[slot].out = out;
    mem[slot].reward = 0;
    mem[slot].t = time(NULL);
    mem[slot].settled = 0;
    mem_last = slot;
    return (Quip)out;
}

void quipnet_feedback(int good) {
    if (mem_last >= 0) { mem[mem_last].reward = good ? 1.0f : -1.0f; mem[mem_last].settled = 1; }
    if (!last.valid) return;
    float target[QN_OUT] = { 0 };
    target[good ? last.out : QN_SILENT] = 1;
    qn_learn(&net, last.x, last.allowed, target, good ? 0.03f : 0.05f);   /* a nudge, not a verdict */
    last.valid = 0;                   /* one lesson per remark */
    learned++;
    quipnet_save();
}

void quipnet_tick(void) {
    time_t now = time(NULL);
    for (int i = 0; i < mem_n; i++)
        if (!mem[i].settled && now - mem[i].t >= 20) { mem[i].reward = 0.1f; mem[i].settled = 1; }   /* put up with */
}

int quipnet_dream(void) {
    quipnet_tick();
    int n = 0;
    for (int pass = 0; pass < 3; pass++)
        for (int i = 0; i < mem_n; i++) {
            if (!mem[i].settled || mem[i].reward == 0) continue;
            float target[QN_OUT] = { 0 };
            float r = mem[i].reward;
            target[r > 0 ? mem[i].out : QN_SILENT] = 1;
            qn_learn(&net, mem[i].x, mem[i].allowed, target, r > 0 ? 0.01f * r : 0.02f * -r);
            if (pass == 0) n++;
        }
    /* and a little pull back towards what she was born with, so she doesn't drift too far */
    float *w = (float *)&net;
    const float *w0 = (const float *)QN_WEIGHTS;
    for (size_t k = 0; k < sizeof net / sizeof(float); k++) w[k] += 0.005f * (w0[k] - w[k]);
    int keep = 0;                     /* what is still waiting for a verdict stays */
    for (int i = 0; i < mem_n; i++) if (!mem[i].settled) mem[keep++] = mem[i];
    mem_n = keep;
    mem_last = -1;
    learned++;
    quipnet_save();
    return n;
}
#endif
