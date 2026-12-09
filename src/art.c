/* art.c - procedural ASCII art.
 *
 * Every shape is a brightness function f(x, y, t) -> 0..1 over the unit
 * square [-1, 1]^2. Each character cell is supersampled and the average is
 * mapped onto a density ramp, which gives the grainy "@M#H$%" look of old
 * line-printer art. Shape changes dissolve cell by cell. */
#include "art.h"

#include <math.h>
#include <string.h>

static const char RAMP[] = " .,-:;/=+%$XH#M@";
#define RAMP_N ((int)sizeof RAMP - 1)
#define PI 3.14159265358979323846

static double clamp01(double v) { return v < 0 ? 0 : v > 1 ? 1 : v; }

static double smooth(double e0, double e1, double x) {
    double t = clamp01((x - e0) / (e1 - e0));
    return t * t * (3 - 2 * t);
}

static unsigned hash(unsigned x) {
    x ^= x >> 16; x *= 0x7feb352dU; x ^= x >> 15; x *= 0x846ca68bU; x ^= x >> 16;
    return x;
}

static double rnd(unsigned a, unsigned b) { return (hash(a * 7919u + hash(b)) & 0xffff) / 65535.0; }

/* The iris logo: a ring cut by eight blades tangent to the inner hole. */
static double f_aperture(double x, double y, double t) {
    double r = hypot(x, y);
    double R = 0.96, rin = 0.40 + 0.07 * sin(t * 0.6);
    if (r > R || r < rin) return 0;
    double rot = t * 0.15, w = 0.085;
    for (int i = 0; i < 8; i++) {
        double a = rot + i * PI / 4, ca = cos(a), sa = sin(a);
        double along = -(x - rin * ca) * sa + (y - rin * sa) * ca;   /* along the tangent */
        double dist = fabs(x * ca + y * sa - rin);                    /* off the tangent */
        if (along > -0.02 && dist < w / 2) return 0;
    }
    /* shade each blade from bright to dim across its width */
    double ang = atan2(y, x) - rot;
    double sector = fmod(ang / (PI / 4) + 64.0, 1.0);
    double shade = 0.55 + 0.45 * sector;
    double edge = smooth(R, R - 0.08, r) * smooth(rin, rin + 0.06, r);
    return shade * (0.55 + 0.45 * edge);
}

/* A watching lens: outer housing, dark plate, glowing pupil that drifts and
 * occasionally blinks. */
static double f_eye(double x, double y, double t) {
    double r = hypot(x, y);
    double blink = fmod(t, 7.0);
    double open = blink < 0.18 ? fabs(blink - 0.09) / 0.09 : 1.0;
    if (fabs(y) > open * 0.98 * sqrt(fmax(0, 1 - x * x * 0.9))) return r < 0.98 ? 0.08 : 0;
    if (r > 0.98) return 0;
    if (r > 0.84) return 0.55 + 0.25 * sin(atan2(y, x) * 3 + t);
    double ox = 0.16 * sin(t * 0.45), oy = 0.08 * sin(t * 0.31 + 1);
    double ri = hypot(x - ox, y - oy);
    if (ri < 0.13) return 1.0;
    if (ri < 0.19) return 0.12;
    if (ri < 0.55) {
        double spokes = 0.08 * sin(atan2(y - oy, x - ox) * 14);
        return 0.95 - 0.55 * (ri - 0.19) / 0.36 + spokes + 0.06 * sin(t * 3);
    }
    return 0.04;
}

/* Hazard trefoil, pulsing. */
static double f_hazard(double x, double y, double t) {
    double r = hypot(x, y);
    double pulse = 0.75 + 0.25 * sin(t * 5);
    if (r < 0.15) return pulse;
    if (r < 0.25 || r > 0.96) return 0;
    double a = atan2(-y, x) * 180 / PI;                 /* degrees, y up */
    for (int k = 0; k < 3; k++) {
        double c = 90 + 120 * k, d = fmod(fabs(a - c) + 360, 360);
        if (d > 180) d = 360 - d;
        if (d < 30) return pulse * (0.55 + 0.45 * (1 - r)) * smooth(30, 26, d);
    }
    return 0;
}

/* A beating heart. */
static double f_heart(double x, double y, double t) {
    double beat = pow(fmax(0, sin(t * 6)), 6);
    double s = 0.78 * (1 + 0.08 * beat);
    double X = x / s * 1.15, Y = -y / s * 1.15 + 0.25;
    double v = pow(X * X + Y * Y - 1, 3) - X * X * Y * Y * Y;
    if (v > 0) return 0;
    double hl = hypot(X + 0.45, Y - 0.45);
    return clamp01(0.5 + 0.5 * (1 - hl / 1.6) + 0.15 * beat);
}

typedef double (*shape_fn)(double, double, double);
static const shape_fn SHAPES[ART_COUNT] = { f_aperture, f_eye, f_hazard, f_heart };

void art_init(Art *a) { memset(a, 0, sizeof *a); a->cur = a->prev = ART_APERTURE; a->switched_at = -10; }

void art_set(Art *a, ArtShape s, double now) {
    if (s == a->cur) return;
    a->prev = a->cur; a->cur = s; a->switched_at = now;
}

static double sample(shape_fn f, int row, int col, int rows, int cols, double t) {
    /* character cells are about twice as tall as wide */
    double unit_y = fmin(rows / 2.0, cols / 4.0), unit_x = unit_y * 2;
    double acc = 0;
    for (int sy = 0; sy < 3; sy++)
        for (int sx = 0; sx < 2; sx++) {
            double x = (col + (sx + 0.5) / 2 - cols / 2.0) / unit_x;
            double y = (row + (sy + 0.5) / 3 - rows / 2.0) / unit_y;
            acc += f(x, y, t);
        }
    return acc / 6;
}

void art_render(const Art *a, double now, int rows, int cols, char *out, unsigned char *level) {
    double progress = clamp01((now - a->switched_at) / 0.7);
    unsigned tick = (unsigned)(now * 6);
    for (int r = 0; r < rows; r++)
        for (int c = 0; c < cols; c++) {
            unsigned id = (unsigned)(r * 4099 + c);
            double gate = rnd(id, (unsigned)(a->switched_at * 1000));
            int use_new = gate < progress;
            double b = sample(SHAPES[use_new ? a->cur : a->prev], r, c, rows, cols, now);
            if (b > 0.02) b += (rnd(id, tick) - 0.5) * 0.16;   /* phosphor grain */
            b = clamp01(b);
            int i = (int)(b * (RAMP_N - 1) + 0.5);
            char ch = RAMP[i];
            /* cells right at the dissolve front flicker with noise */
            if (progress < 1 && fabs(gate - progress) < 0.05)
                ch = RAMP[1 + (int)(rnd(id, tick + 1) * (RAMP_N - 2))];
            out[r * cols + c] = ch;
            level[r * cols + c] = (unsigned char)(b < 0.3 ? 0 : b < 0.6 ? 1 : b < 0.85 ? 2 : 3);
        }
}
