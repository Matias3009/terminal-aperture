/* fetch.h - system information with the aperture logo, sized to the terminal */
#ifndef APERTURE_FETCH_H
#define APERTURE_FETCH_H

/* Entry point for `aperture --fetch`. Returns the process exit status. */
int fetch_main(int argc, char **argv);

/* "Label: value" lines describing this machine (for chatglad's knowledge). */
#include <stddef.h>
void fetch_facts(char *out, size_t cap);        /* facts that stay the same (OS, CPU, init...) */
void fetch_live_facts(char *out, size_t cap);   /* date, uptime, memory and disk in use, packages */

#endif
