/* attach.h - keep chatglad running in the background (like dtach/tmux).
 *
 * The first `chatglad` starts a small server that runs the real chat in a
 * pseudo-terminal, then attaches to it. Ctrl+Z (or /bg in the chat) detaches
 * and returns to the shell with the model still loaded; running `chatglad`
 * again reattaches instantly. The server lives in the aperture session's
 * folder ($APERTURE_SESSION) and ends with the chat or with aperture. */
#ifndef APERTURE_ATTACH_H
#define APERTURE_ATTACH_H

/* the escape sequence the chat prints to ask its client to detach (/bg) */
#define ATTACH_DETACH_SEQ "\033]7770;9\007"

/* set in the environment of the chat that runs inside the server */
#define ATTACH_INNER_ENV "CHATGLAD_INNER"

/* attach to the background chat, starting it first if needed; returns the
 * exit status for main, or -1 if attaching is not possible here (then the
 * chat should simply run in the foreground) */
int attach_run(int argc, char **argv);

#endif
