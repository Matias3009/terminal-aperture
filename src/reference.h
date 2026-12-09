/* reference.h - documentation lookups for chatglad.
 *
 * Sources, in order: the subject's own notes (~/.config/aperture/docs/),
 * the offline cppreference text built by `make chat` (refbuild), and the
 * man pages installed on this computer. */
#ifndef APERTURE_REFERENCE_H
#define APERTURE_REFERENCE_H

#include <stddef.h>

/* load the cppreference text (NULL or a missing file: man pages and notes only);
 * returns the number of cppreference pages available */
int ref_open(const char *path);

/* look up a name ("std::vector::push_back", "memcpy", "fork(2)", "lambda").
 * lang_hint: 'c', 'p' (C++) or 0. Returns malloc'd text of at most about
 * max_bytes, starting with a "Source:" line, or NULL when nothing matched.
 * label gets a short description for the screen. */
char *ref_lookup(const char *query, int lang_hint, size_t max_bytes, char *label, size_t label_cap);

/* names in a message that are worth looking up without being asked:
 * std:: names, calls like fork(), and exact C/C++ library names.
 * Returns how many were written to out (max entries of 96 bytes). */
int ref_auto_queries(const char *msg, char out[][96], int max, int *lang_hint);

#endif
