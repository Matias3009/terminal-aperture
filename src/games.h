/* games.h - games to play against GLaDOS inside chatglad: chess and battleship.
 *
 * The moves come from small engines in games.c, not from the language model
 * (models this size cannot play legal chess). The model only talks: each
 * game reports events through remark(), which the chat turns into a short
 * in-character comment. Battleship's engine never sees the subject's fleet:
 * it is only told whether each of its shots hit, and which ship sank, and the
 * events given to the model never contain the subject's ship positions. */
#ifndef APERTURE_GAMES_H
#define APERTURE_GAMES_H

typedef struct {
    /* event: what just happened, written for GLaDOS ("You played Nxe4, ...").
     * talk: 1 when it is the subject talking to her during the game (the
     * event then holds their words and the game state). */
    void (*remark)(void *ud, const char *event, int talk);
    void *ud;
    int quiet;          /* no remarks except at the start, the end and when spoken to */
} GameHooks;

/* args: the rest of the command line ("black hard", "easy"...). Return when the game ends. */
void game_chess(const char *args, GameHooks *g);
void game_battleship(const char *args, GameHooks *g);

#endif
