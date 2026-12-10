/* linuxdoc.h - the built-in Linux handbook chatglad can read.
 *
 * The topics come from data/linux-handbook.txt, which the Makefile turns
 * into src/linuxdoc.inc and compiles in, so both models have them without
 * any download. Topics from ~/.config/aperture/linux-handbook.txt (same
 * format) are added on top, and win when they use the same id. */
#ifndef APERTURE_LINUXDOC_H
#define APERTURE_LINUXDOC_H

#include <stddef.h>

/* parse the built-in topics and the subject's own file; returns the topic count */
int linux_open(void);

/* "linux:portage", "portage", "emerge", "chmod 640", "openrc services"...
 * Returns malloc'd text (a "Source:" line, then the topic, cut to about
 * max_bytes) or NULL. label gets a short description for the screen.
 * strict: only an id or a strong keyword counts (used before man pages). */
char *linux_lookup(const char *query, int strict, size_t max_bytes, char *label, size_t label_cap);

/* topics worth reading for this message, as "linux:<id>" queries; at most max.
 * Strong keywords count alone; weak ones only when the message is clearly
 * about the computer. */
int linux_auto_queries(const char *msg, char out[][96], int max);

/* "fhs, permissions, users, ..." for the tool description */
const char *linux_topic_ids(void);

#endif
