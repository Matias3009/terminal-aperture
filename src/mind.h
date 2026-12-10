/* mind.h - GLaDOS develops herself: rules she writes in Lisp, about you, and evolves.
 *
 * She keeps a journal of the session (the commands you use most, the ones that keep failing,
 * the errors that keep coming back, how often you work at night), kept across sessions. While
 * you are away (three minutes without a key, at most every ten minutes, or ^] d) she "dreams":
 *
 *   - she invents new rules for what she noticed: a Lisp condition such as
 *       (and (eq event 'failed) (equal word "cargo"))
 *     and lines for it, written from her templates (~W the command, ~F its failures...);
 *   - each rule has a fitness: a remark you put up with raises it a little, "thanks" a lot,
 *     clearing the log, muting her or turning the voice off right after it lowers it;
 *   - unfit rules are retired; fit ones reproduce: the child's condition is mutated (genetic
 *     programming on the s-expression: a string made more general, a number moved, the event
 *     changed, a condition added or dropped) and so are its lines (a new one, or two good lines
 *     spliced together). Lines that proved themselves become templates for future rules;
 *   - her quip network replays its recent remarks and how they landed (quipnet_dream).
 *
 * All of it lives in ~/.config/aperture/mind.lisp, which she rewrites after each dream. You
 * can read it, and edit it: your rules are kept and evolve too. The Lisp is sandboxed (lisp.h):
 * no files, no commands, a step limit. */
#ifndef APERTURE_MIND_H
#define APERTURE_MIND_H

#include <stddef.h>

typedef struct {
    const char *event;      /* typed, output, done, failed, idle, ctrl-c, bell */
    const char *cmd;        /* the command line */
    const char *output;     /* the output line (output events) or "" */
    int fail_streak, ok_streak, repeat, hour;
    double duration;
} MindVars;

void mind_init(void);
void mind_observe_command(const char *line, int hour);
void mind_observe_result(int failed);
void mind_observe_error(const char *line);

/* a line from one of her own rules that matches the event, or NULL; *rule is its id for
 * mind_feedback, *weight how sure she is of it (about 0.2 to 3) */
const char *mind_line(const MindVars *v, int *rule, double *weight);
void mind_feedback(int rule, double reward);

int mind_new_observations(void);       /* since the last dream */
/* develop: returns how much changed; report gets a one-line summary, quip something to say */
int mind_dream(char *report, size_t cap, char *quip, size_t qcap);
void mind_save(void);
const char *mind_broken_note(void);   /* "" or why her mind.lisp was set aside */

#endif
