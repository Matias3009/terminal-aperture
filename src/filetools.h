/* filetools.h - file tools chatglad's AI can use: read, list, search,
 * write, edit (with undo) and remember. Paths are relative to the chat's
 * working directory; "~/" means the home folder. Every function returns
 * malloc'd text meant for the model (or NULL with *err set). */
#ifndef APERTURE_FILETOOLS_H
#define APERTURE_FILETOOLS_H

#include <stddef.h>

/* "~/x" -> "$HOME/x"; out must hold PATH_MAX bytes */
void ft_expand(const char *path, char *out, size_t cap);

/* whole file in memory (NUL-terminated); NULL if missing or unreadable */
char *ft_load(const char *path, size_t *len);

/* numbered lines from start_line (1-based), at most max_bytes */
char *ft_read(const char *path, int start_line, size_t max_bytes);

/* one directory, folders first, with sizes */
char *ft_list(const char *path);

/* lines matching pattern (extended regex, case-insensitive; plain text if
 * it is not a valid regex) under path, recursively */
char *ft_search(const char *pattern, const char *path);

/* the file's content after replacing old_text (which must occur exactly
 * once) with new_text; NULL with *err explaining why not */
char *ft_edit_result(const char *path, const char *old_text, const char *new_text, const char **err);

/* write content to path (creating folders), remembering the old content
 * for ft_undo; returns 0 or -1 with *err */
int ft_write(const char *path, const char *content, const char **err);

/* remember path's content now (or that it does not exist), so ft_undo can bring it back
 * after a shell command changes it; 0, or -1 when it is not a regular file */
int ft_snapshot(const char *path);

/* undo the last ft_write; writes a description to msg; 0 if nothing to undo */
int ft_undo(char *msg, size_t cap);

/* append a note to ~/.config/aperture/knowledge.txt; 0 or -1 */
int ft_remember(const char *note);

#endif
