/* quipnet.h - a micro neural network that decides when GLaDOS comments in the terminal, and
 * on what.
 *
 * Every event (a command typed, an error printed, a command finished, idleness...) becomes a
 * small vector: what happened, what the line looks like (the classifier's hint), and how the
 * session is going (time since her last remark, failures or successes in a row, the same
 * command again, how long it ran, the hour, whether the subject silenced her lately). A
 * two-layer network (72 inputs, 24 hidden units, 50 outputs, 3002 weights) gives a probability for each kind
 * of remark and for staying silent; she samples from it. Kinds that make no sense for the event
 * are masked out, so she can't call a successful build a segfault.
 *
 * The weights in quipnet_weights.h come from tools/quipnet-train.c (make quipnet), trained on
 * generated terminal scenarios. Then it keeps learning from the subject: clearing the log,
 * muting her or turning the voice off soon after a remark teaches it to stay quiet in that
 * situation; "thanks" teaches the opposite. What it learned is kept in
 * ~/.config/aperture/quipnet.bin (delete it to start over). */
#ifndef APERTURE_QUIPNET_H
#define APERTURE_QUIPNET_H

#include "glados.h"

enum { QE_SUBMIT, QE_OUTPUT, QE_FIN_OK, QE_FIN_FAIL, QE_IDLE, QE_CTRLC, QE_BELL, QE_EVENTS };

typedef struct {
    int event;              /* QE_* */
    int hint;               /* what the classifier says the line is about, or Q_NONE */
    double since_quip;      /* seconds since her last remark */
    int recent_quips;       /* her remarks in the last five minutes */
    int fail_streak;        /* commands in a row that failed, before this one */
    int ok_streak;          /* ... that worked */
    int repeat;             /* the same command line as the one before */
    int prev_failed;        /* the one before failed */
    double duration;        /* seconds this command ran (finish events) */
    int hour;               /* 0..23 */
    int late_said;          /* she already remarked on the hour this session */
    int is_build;           /* this command compiles something */
    int prev_build_failed;  /* the last build failed */
    double dismissals;      /* times the subject silenced her lately (decays) */
    int idle_count;         /* idle remarks since the last key */
    int commented;          /* she already remarked on this command */
} QnCtx;

#define QN_CTX 16
#define QN_IN (QE_EVENTS + Q_COUNT + QN_CTX)
#define QN_HID 24
#define QN_OUT (Q_COUNT + 1)
#define QN_SILENT Q_COUNT           /* the last output: say nothing */

typedef struct {
    float w1[QN_HID][QN_IN], b1[QN_HID];
    float w2[QN_OUT][QN_HID], b2[QN_OUT];
} QuipNet;

/* the parts the trainer shares */
void qn_features(const QnCtx *c, float *x);
void qn_mask(const QnCtx *c, unsigned char *allowed);
void qn_forward(const QuipNet *n, const float *x, const unsigned char *allowed, float *h, float *p);
/* one gradient step of cross-entropy towards the distribution target */
void qn_learn(QuipNet *n, const float *x, const unsigned char *allowed, const float *target, float lr);

/* aperture's side */
void quipnet_init(void);                   /* the built-in weights, then what it learned */
Quip quipnet_decide(const QnCtx *c, float *p_out);   /* Q_NONE: stay silent; p_out[QN_OUT] if not NULL */
void quipnet_feedback(int good);           /* about her last remark: 0 unwelcome, 1 welcome */
void quipnet_save(void);
void quipnet_tick(void);                   /* remarks nobody complained about for 20 s count as tolerated */
int quipnet_dream(void);                   /* replay recent remarks and how they landed; returns how many */
const char *quipnet_name(int out);         /* short name of an output, for debugging */

#endif
