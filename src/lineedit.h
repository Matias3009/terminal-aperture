/* lineedit.h - the chat's input line: arrows move the cursor, up and down walk
 * the history (kept in ~/.config/aperture/chatglad_history), Home/End,
 * Ctrl+A/E/U/K/W, Delete. Not a terminal: plain fgets.
 *
 * A click on a clickable part of the chat arrives from aperture as
 * ESC [ 7770 ; N ~ and is returned as the line "/click N" (only after
 * le_set_clicks(1); otherwise it is ignored). What was typed comes back
 * at the next le_read. */
#ifndef APERTURE_LINEEDIT_H
#define APERTURE_LINEEDIT_H

#include <stddef.h>

/* prompt is printed as is; prompt_cols is how many columns it takes.
 * Returns 1 with a line in buf, 0 at end of input (Ctrl+D on an empty line),
 * -1 when Ctrl+C was pressed. */
int le_read(const char *prompt, int prompt_cols, char *buf, size_t cap);

void le_set_clicks(int on);

/* history: loaded on first use; le_history_add skips empty lines and repeats */
void le_history_add(const char *line);
void le_history_save(void);

#endif
