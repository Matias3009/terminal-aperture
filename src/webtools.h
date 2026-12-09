/* webtools.h - web search and page reading for chatglad's AI, through a
 * text browser (links / links2, else lynx, w3m or curl) and FrogFind
 * (https://frogfind.com), a search engine that serves plain, light HTML.
 * Every call goes over the network, so chatglad asks first. */
#ifndef APERTURE_WEBTOOLS_H
#define APERTURE_WEBTOOLS_H

#include <signal.h>
#include <stddef.h>

/* 0 when this computer certainly has no internet (no network route and no
 * proxy), 1 when it may have */
int web_online(void);

/* name of the browser that will be used, or NULL if none is installed */
const char *web_browser(void);

/* search results as numbered text for the model; NULL with *err on failure */
char *web_search(const char *query, const volatile sig_atomic_t *stop, const char **err);

/* a page as text: a result number from the last search ("2") or a URL;
 * at most max bytes. NULL with *err on failure */
char *web_read(const char *what, size_t max, const volatile sig_atomic_t *stop, const char **err);

#endif
