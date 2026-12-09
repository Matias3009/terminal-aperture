/* art.h - procedural ASCII art drawn with a density ramp */
#ifndef APERTURE_ART_H
#define APERTURE_ART_H

typedef enum { ART_APERTURE, ART_EYE, ART_HAZARD, ART_HEART, ART_COUNT } ArtShape;

typedef struct {
    ArtShape cur, prev;
    double switched_at;      /* time of last shape change, for the dissolve */
} Art;

void art_init(Art *a);
void art_set(Art *a, ArtShape s, double now);

/* Render into `out` (rows lines of cols chars, row-major, no terminators).
 * `level` receives 0..3 brightness per cell so the caller can pick bold/dim. */
void art_render(const Art *a, double now, int rows, int cols, char *out, unsigned char *level);

#endif
