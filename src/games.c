/* games.c - chess and battleship against GLaDOS (see games.h). */
#define _POSIX_C_SOURCE 200809L
#include "games.h"
#include "lineedit.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <time.h>

#define DIM "\033[2m"
#define BOLD "\033[1m"
#define OFF "\033[0m"
#define AMBER "\033[33m"
#define RED "\033[1;31m"
#define REV "\033[7m"

static int chance(int percent) { return rand() % 100 < percent; }

/* read a line (arrows and history work, see lineedit.c); 0 at end of input or Ctrl+C */
static int read_line(const char *prompt, char *buf, size_t cap) {
    char p[160];
    snprintf(p, sizeof p, "\n" BOLD "%s" OFF " ", prompt);
    printf("\n");
    int r = le_read(p + 1, (int)strlen(prompt) + 1, buf, cap);
    if (r <= 0) {
        if (r < 0 && !feof(stdin)) clearerr(stdin);    /* Ctrl+C: leave the game, keep the chat */
        return 0;
    }
    buf[strcspn(buf, "\r\n")] = 0;
    char *s = buf;
    while (*s == ' ' || *s == '\t') s++;
    memmove(buf, s, strlen(s) + 1);
    size_t n = strlen(buf);
    while (n && (buf[n - 1] == ' ' || buf[n - 1] == '\t')) buf[--n] = 0;
    return 1;
}

static int word_is(const char *s, const char *a, const char *b) {
    return !strcasecmp(s, a) || (b && !strcasecmp(s, b));
}

/* ============================================================================
 * chess: 0x88 board, legal move generation, alpha-beta search
 * ========================================================================== */

enum { EMPTY, PAWN, KNIGHT, BISHOP, ROOK, QUEEN, KING };
enum { F_DOUBLE = 1, F_EP = 2, F_CASTLE = 4 };

typedef struct {
    signed char b[128];         /* +piece white, -piece black */
    int side;                   /* 1 white to move, -1 black */
    int castle;                 /* 1 white O-O, 2 white O-O-O, 4 black O-O, 8 black O-O-O */
    int ep;                     /* en passant target square or -1 */
    int half, full;
    int king[2];                /* [0] white, [1] black */
} Pos;

typedef struct { unsigned char from, to; signed char promo; unsigned char flags; int order; } Move;

static const int VALUE[7] = { 0, 100, 320, 330, 500, 900, 20000 };
static const int D_KNIGHT[8] = { 33, 31, 18, 14, -33, -31, -18, -14 };
static const int D_KING[8] = { 1, -1, 16, -16, 17, 15, -17, -15 };
static const int D_BISHOP[4] = { 17, 15, -17, -15 };
static const int D_ROOK[4] = { 1, -1, 16, -16 };
static const char LETTER[7] = { ' ', 'P', 'N', 'B', 'R', 'Q', 'K' };
static const char *NAME[7] = { "", "pawn", "knight", "bishop", "rook", "queen", "king" };

#define ONBOARD(s) (!((s) & 0x88))
#define KI(side) ((side) == 1 ? 0 : 1)
#define MATE 100000

static void chess_start(Pos *p) {
    static const int back[8] = { ROOK, KNIGHT, BISHOP, QUEEN, KING, BISHOP, KNIGHT, ROOK };
    memset(p, 0, sizeof *p);
    for (int f = 0; f < 8; f++) {
        p->b[f] = (signed char)back[f];
        p->b[16 + f] = PAWN;
        p->b[96 + f] = -PAWN;
        p->b[112 + f] = (signed char)-back[f];
    }
    p->side = 1;
    p->castle = 15;
    p->ep = -1;
    p->full = 1;
    p->king[0] = 4;
    p->king[1] = 116;
}

static int attacked(const Pos *p, int sq, int by) {
    /* pawns */
    if (by == 1) {
        if (ONBOARD(sq - 15) && p->b[sq - 15] == PAWN) return 1;
        if (ONBOARD(sq - 17) && p->b[sq - 17] == PAWN) return 1;
    } else {
        if (ONBOARD(sq + 15) && p->b[sq + 15] == -PAWN) return 1;
        if (ONBOARD(sq + 17) && p->b[sq + 17] == -PAWN) return 1;
    }
    for (int i = 0; i < 8; i++) {
        int s = sq + D_KNIGHT[i];
        if (ONBOARD(s) && p->b[s] == by * KNIGHT) return 1;
        s = sq + D_KING[i];
        if (ONBOARD(s) && p->b[s] == by * KING) return 1;
    }
    for (int i = 0; i < 4; i++) {
        for (int s = sq + D_BISHOP[i]; ONBOARD(s); s += D_BISHOP[i]) {
            if (!p->b[s]) continue;
            if (p->b[s] == by * BISHOP || p->b[s] == by * QUEEN) return 1;
            break;
        }
        for (int s = sq + D_ROOK[i]; ONBOARD(s); s += D_ROOK[i]) {
            if (!p->b[s]) continue;
            if (p->b[s] == by * ROOK || p->b[s] == by * QUEEN) return 1;
            break;
        }
    }
    return 0;
}

static int in_check(const Pos *p, int side) { return attacked(p, p->king[KI(side)], -side); }

static void add_move(Move *m, int *n, int from, int to, int promo, int flags, const Pos *p) {
    Move *x = &m[(*n)++];
    x->from = (unsigned char)from;
    x->to = (unsigned char)to;
    x->promo = (signed char)promo;
    x->flags = (unsigned char)flags;
    int victim = (flags & F_EP) ? PAWN : abs(p->b[to]);
    int attacker = abs(p->b[from]);
    x->order = victim ? 10 * VALUE[victim] - VALUE[attacker] / 10 + 100000 : 0;
    if (promo) x->order += VALUE[promo] * 10;
}

static void add_pawn(Move *m, int *n, int from, int to, int flags, const Pos *p) {
    int r = to >> 4;
    if (r == 7 || r == 0) {
        add_move(m, n, from, to, QUEEN, flags, p);
        add_move(m, n, from, to, KNIGHT, flags, p);
        add_move(m, n, from, to, ROOK, flags, p);
        add_move(m, n, from, to, BISHOP, flags, p);
    } else add_move(m, n, from, to, 0, flags, p);
}

/* pseudo-legal moves; captures_only for the quiescence search */
static int gen(const Pos *p, Move *m, int captures_only) {
    int n = 0, side = p->side;
    for (int sq = 0; sq < 128; sq++) {
        if (!ONBOARD(sq)) { sq += 7; continue; }
        int pc = p->b[sq];
        if (pc * side <= 0) continue;
        int t = abs(pc);
        if (t == PAWN) {
            int dir = side == 1 ? 16 : -16, r = sq >> 4;
            int to = sq + dir;
            if (ONBOARD(to) && !p->b[to]) {
                int promo = (to >> 4) == 7 || (to >> 4) == 0;
                if (!captures_only || promo) add_pawn(m, &n, sq, to, 0, p);
                if (!captures_only && r == (side == 1 ? 1 : 6) && !p->b[to + dir])
                    add_move(m, &n, sq, to + dir, 0, F_DOUBLE, p);
            }
            for (int k = -1; k <= 1; k += 2) {
                int c = sq + dir + k;
                if (!ONBOARD(c)) continue;
                if (p->b[c] * side < 0) add_pawn(m, &n, sq, c, 0, p);
                else if (c == p->ep) add_move(m, &n, sq, c, 0, F_EP, p);
            }
        } else if (t == KNIGHT || t == KING) {
            const int *d = t == KNIGHT ? D_KNIGHT : D_KING;
            for (int i = 0; i < 8; i++) {
                int to = sq + d[i];
                if (!ONBOARD(to) || p->b[to] * side > 0) continue;
                if (captures_only && !p->b[to]) continue;
                add_move(m, &n, sq, to, 0, 0, p);
            }
        } else {
            for (int i = 0; i < 8; i++) {
                int d = D_KING[i];
                int diag = i >= 4;
                if (t == BISHOP && !diag) continue;
                if (t == ROOK && diag) continue;
                for (int to = sq + d; ONBOARD(to); to += d) {
                    if (p->b[to] * side > 0) break;
                    if (!captures_only || p->b[to]) add_move(m, &n, sq, to, 0, 0, p);
                    if (p->b[to]) break;
                }
            }
        }
    }
    if (!captures_only) {
        if (side == 1 && p->king[0] == 4) {
            if ((p->castle & 1) && !p->b[5] && !p->b[6] && p->b[7] == ROOK &&
                !attacked(p, 4, -1) && !attacked(p, 5, -1) && !attacked(p, 6, -1)) add_move(m, &n, 4, 6, 0, F_CASTLE, p);
            if ((p->castle & 2) && !p->b[3] && !p->b[2] && !p->b[1] && p->b[0] == ROOK &&
                !attacked(p, 4, -1) && !attacked(p, 3, -1) && !attacked(p, 2, -1)) add_move(m, &n, 4, 2, 0, F_CASTLE, p);
        } else if (side == -1 && p->king[1] == 116) {
            if ((p->castle & 4) && !p->b[117] && !p->b[118] && p->b[119] == -ROOK &&
                !attacked(p, 116, 1) && !attacked(p, 117, 1) && !attacked(p, 118, 1)) add_move(m, &n, 116, 118, 0, F_CASTLE, p);
            if ((p->castle & 8) && !p->b[115] && !p->b[114] && !p->b[113] && p->b[112] == -ROOK &&
                !attacked(p, 116, 1) && !attacked(p, 115, 1) && !attacked(p, 114, 1)) add_move(m, &n, 116, 114, 0, F_CASTLE, p);
        }
    }
    return n;
}

static int castle_mask(int sq) {
    switch (sq) {
    case 4: return 12;
    case 7: return 14;
    case 0: return 13;
    case 116: return 3;
    case 119: return 11;
    case 112: return 7;
    default: return 15;
    }
}

/* the position after m; 0 when m leaves the mover's king in check */
static int make(const Pos *p, Move m, Pos *np) {
    *np = *p;
    int side = p->side, pc = np->b[m.from], cap = np->b[m.to];
    np->b[m.to] = (signed char)pc;
    np->b[m.from] = 0;
    if (m.flags & F_EP) np->b[m.to - 16 * side] = 0;
    if (m.promo) np->b[m.to] = (signed char)(m.promo * side);
    if (m.flags & F_CASTLE) {
        int rf = m.to > m.from ? m.to + 1 : m.to - 2, rt = m.to > m.from ? m.to - 1 : m.to + 1;
        np->b[rt] = np->b[rf];
        np->b[rf] = 0;
    }
    if (abs(pc) == KING) np->king[KI(side)] = m.to;
    np->castle &= castle_mask(m.from) & castle_mask(m.to);
    np->ep = (m.flags & F_DOUBLE) ? m.from + 16 * side : -1;
    np->half = (abs(pc) == PAWN || cap) ? 0 : p->half + 1;
    if (side == -1) np->full++;
    np->side = -side;
    return !attacked(np, np->king[KI(side)], -side);
}

static int legal_moves(const Pos *p, Move *out) {
    Move m[256];
    int n = gen(p, m, 0), k = 0;
    Pos np;
    for (int i = 0; i < n; i++) if (make(p, m[i], &np)) out[k++] = m[i];
    return k;
}

/* ---- evaluation, from the side to move's point of view */

static int eval(const Pos *p) {
    int score = 0, heavy = 0;
    for (int sq = 0; sq < 128; sq++) {
        if (!ONBOARD(sq)) { sq += 7; continue; }
        int t = abs(p->b[sq]);
        if (t >= KNIGHT && t <= QUEEN) heavy += VALUE[t];
    }
    int endgame = heavy <= 1600;
    for (int sq = 0; sq < 128; sq++) {
        if (!ONBOARD(sq)) { sq += 7; continue; }
        int pc = p->b[sq];
        if (!pc) continue;
        int t = abs(pc), c = pc > 0 ? 1 : -1;
        int f = sq & 7, r = sq >> 4;
        if (c == -1) r = 7 - r;                       /* rank from its own side */
        int cd = abs(2 * f - 7) + abs(2 * r - 7);    /* 2 (centre) .. 14 (corner) */
        int s = VALUE[t];
        switch (t) {
        case PAWN: s += (r - 1) * (endgame ? 12 : 6) + ((f == 3 || f == 4) && r >= 3 ? 12 : 0); break;
        case KNIGHT: s += 24 - 3 * cd; break;
        case BISHOP: s += 12 - cd; break;
        case ROOK: s += r == 6 ? 15 : 0; break;
        case QUEEN: s += 6 - cd / 2; break;
        case KING:
            if (endgame) s += 24 - 3 * cd;
            else s += r == 0 ? ((f <= 2 || f >= 6) ? 20 : 0) : -12 * r;
            break;
        }
        score += c * s;
    }
    return score * p->side;
}

static long nodes;

static void sort_moves(Move *m, int n) {
    for (int i = 1; i < n; i++) {
        Move x = m[i];
        int j = i - 1;
        while (j >= 0 && m[j].order < x.order) { m[j + 1] = m[j]; j--; }
        m[j + 1] = x;
    }
}

static int quiesce(const Pos *p, int a, int b, int ply) {
    nodes++;
    int stand = eval(p);
    if (stand >= b) return b;
    if (stand > a) a = stand;
    if (ply > 24) return a;
    Move m[256];
    int n = gen(p, m, 1);
    sort_moves(m, n);
    Pos np;
    for (int i = 0; i < n; i++) {
        if (!make(p, m[i], &np)) continue;
        int s = -quiesce(&np, -b, -a, ply + 1);
        if (s >= b) return b;
        if (s > a) a = s;
    }
    return a;
}

static int search(const Pos *p, int depth, int a, int b, int ply, Move *best) {
    int check = in_check(p, p->side);
    if (check && ply < 12) depth++;
    if (depth <= 0) return quiesce(p, a, b, ply);
    nodes++;
    Move m[256];
    int n = gen(p, m, 0), legal = 0;
    sort_moves(m, n);
    Pos np;
    for (int i = 0; i < n; i++) {
        if (!make(p, m[i], &np)) continue;
        legal++;
        int s = -search(&np, depth - 1, -b, -a, ply + 1, NULL);
        if (s > a) {
            a = s;
            if (best) *best = m[i];
            if (a >= b) break;
        }
    }
    if (!legal) return check ? -MATE + ply : 0;
    if (p->half >= 100) return 0;
    return a;
}

/* the engine's move; level 1 easy, 2 normal, 3 hard */
static Move think(const Pos *p, int level) {
    Move legal[256];
    int n = legal_moves(p, legal);
    Move best = legal[0];
    if (level == 1) {
        /* look one move ahead (plus captures) and choose among the decent ones */
        int score[256], top = -MATE * 2;
        Pos np;
        for (int i = 0; i < n; i++) {
            make(p, legal[i], &np);
            Move reply_[256];
            if (!legal_moves(&np, reply_)) score[i] = in_check(&np, np.side) ? MATE : -50;   /* mate / stalemate */
            else score[i] = -quiesce(&np, -MATE, MATE, 1) + rand() % 90;
            if (score[i] > top) { top = score[i]; best = legal[i]; }
        }
        return best;
    }
    nodes = 0;
    int depth = level == 2 ? 3 : 5;
    /* shuffle equal moves a little so games differ */
    for (int i = n - 1; i > 0; i--) { int j = rand() % (i + 1); Move t = legal[i]; legal[i] = legal[j]; legal[j] = t; }
    search(p, depth, -MATE * 2, MATE * 2, 0, &best);
    return best;
}

/* ---- notation */

static void sq_name(int sq, char *out) { out[0] = (char)('a' + (sq & 7)); out[1] = (char)('1' + (sq >> 4)); out[2] = 0; }

static void san(const Pos *p, Move m, char *out) {
    char *o = out;
    int t = abs(p->b[m.from]);
    if (m.flags & F_CASTLE) o += sprintf(o, "%s", m.to > m.from ? "O-O" : "O-O-O");
    else {
        int cap = p->b[m.to] || (m.flags & F_EP);
        if (t != PAWN) {
            *o++ = LETTER[t];
            Move l[256];
            int n = legal_moves(p, l), same_file = 0, same_rank = 0, other = 0;
            for (int i = 0; i < n; i++) {
                if (l[i].to != m.to || l[i].from == m.from || abs(p->b[l[i].from]) != t) continue;
                other = 1;
                if ((l[i].from & 7) == (m.from & 7)) same_file = 1;
                if ((l[i].from >> 4) == (m.from >> 4)) same_rank = 1;
            }
            if (other) {
                if (!same_file) *o++ = (char)('a' + (m.from & 7));
                else if (!same_rank) *o++ = (char)('1' + (m.from >> 4));
                else { *o++ = (char)('a' + (m.from & 7)); *o++ = (char)('1' + (m.from >> 4)); }
            }
        } else if (cap) *o++ = (char)('a' + (m.from & 7));
        if (cap) *o++ = 'x';
        sq_name(m.to, o);
        o += 2;
        if (m.promo) { *o++ = '='; *o++ = LETTER[(int)m.promo]; }
    }
    Pos np;
    make(p, m, &np);
    if (in_check(&np, np.side)) {
        Move l[256];
        *o++ = legal_moves(&np, l) ? '+' : '#';
    }
    *o = 0;
}

/* "Nf3", "nf3", "e2e4", "e7e8q", "0-0", "exd5" -> index into legal, or -1 (-2 ambiguous) */
static int parse_move(const Pos *p, const char *in, Move *legal, int n) {
    char s[32];
    size_t k = 0;
    for (const char *c = in; *c && k < sizeof s - 1; c++) {
        if (strchr("+#!? =-", *c) && !(*c == '-' && (c[1] == 'O' || c[1] == 'o' || c[1] == '0'))) continue;
        s[k++] = *c == '0' ? 'O' : *c;
    }
    s[k] = 0;
    if (!k) return -1;
    /* castling written with dashes kept above: normalise */
    if (!strcasecmp(s, "O-O") || !strcasecmp(s, "OO")) strcpy(s, "O-O");
    if (!strcasecmp(s, "O-O-O") || !strcasecmp(s, "OOO")) strcpy(s, "O-O-O");
    /* coordinates */
    if ((k == 4 || k == 5) && isalpha((unsigned char)s[0]) && isdigit((unsigned char)s[1]) &&
        isalpha((unsigned char)s[2]) && isdigit((unsigned char)s[3])) {
        int from = (s[1] - '1') * 16 + (tolower((unsigned char)s[0]) - 'a');
        int to = (s[3] - '1') * 16 + (tolower((unsigned char)s[2]) - 'a');
        int promo = 0;
        if (k == 5) {
            const char *pp = strchr("pnbrqk", tolower((unsigned char)s[4]));
            promo = pp ? (int)(pp - "pnbrqk") + 1 : 0;
        }
        for (int i = 0; i < n; i++)
            if (legal[i].from == from && legal[i].to == to && (!legal[i].promo || legal[i].promo == (promo ? promo : QUEEN))) return i;
    }
    int found = -1, count = 0;
    for (int pass = 0; pass < 2 && found < 0; pass++) {
        count = 0;
        for (int i = 0; i < n; i++) {
            char a[16], b[16];
            san(p, legal[i], a);
            size_t j = 0;
            for (char *c = a; *c; c++) if (!strchr("+#=", *c)) b[j++] = *c;
            b[j] = 0;
            /* a pawn move may also be written with its promotion but no '=' */
            if (pass == 0 ? !strcmp(b, s) : !strcasecmp(b, s)) { found = i; count++; }
        }
        if (count > 1) return -2;
    }
    return found;
}

/* ---- the game */

typedef struct {
    Pos pos[600];
    char san[600][12];
    int n;                  /* positions: pos[0] start .. pos[n] now */
} Game;

static int material(const Pos *p, int side) {
    int s = 0;
    for (int sq = 0; sq < 128; sq++) {
        if (!ONBOARD(sq)) { sq += 7; continue; }
        int pc = p->b[sq];
        if (pc && abs(pc) != KING) s += (pc > 0 ? 1 : -1) * VALUE[abs(pc)];
    }
    return s * side;
}

static void draw_board(const Game *g, int me) {
    const Pos *p = &g->pos[g->n];
    int lf = -1, lt = -1;
    if (g->n > 0) {
        /* find the last move's squares by comparing positions */
        const Pos *q = &g->pos[g->n - 1];
        for (int sq = 0; sq < 128; sq++) {
            if (!ONBOARD(sq) || q->b[sq] == p->b[sq]) continue;
            if (p->b[sq] == 0 && q->b[sq] * q->side > 0 && abs(q->b[sq]) != ROOK) lf = sq;
            else if (p->b[sq] * q->side > 0 && abs(p->b[sq]) != ROOK) lt = sq;
        }
        if (lf < 0 || lt < 0) {   /* a rook move */
            for (int sq = 0; sq < 128; sq++) {
                if (!ONBOARD(sq) || q->b[sq] == p->b[sq]) continue;
                if (p->b[sq] == 0) lf = sq; else lt = sq;
            }
        }
    }
    printf("\n" DIM "     a  b  c  d  e  f  g  h" OFF "\n");
    for (int i = 0; i < 8; i++) {
        int r = me == 1 ? 7 - i : i;
        printf(DIM "  %d " OFF, r + 1);
        for (int j = 0; j < 8; j++) {
            int f = me == 1 ? j : 7 - j;
            int sq = r * 16 + f, pc = p->b[sq];
            int mark = sq == lf || sq == lt;
            if (mark) printf(REV);
            if (!pc) printf("%s . " OFF, mark ? "" : DIM);
            else if (pc > 0) printf(BOLD " %c " OFF, LETTER[pc]);
            else printf(AMBER " %c " OFF, tolower((unsigned char)LETTER[-pc]));
        }
        printf(DIM " %d" OFF, r + 1);
        if (i == 0) printf("   you: %s", me == 1 ? BOLD "WHITE (capitals)" OFF : AMBER "black (small letters)" OFF);
        if (i == 1) printf("   GLaDOS: %s", me == 1 ? AMBER "black (small letters)" OFF : BOLD "WHITE (capitals)" OFF);
        if (i == 3) {
            int m = material(p, me);
            printf("   material: %s", m == 0 ? "even" : m > 0 ? "you lead" : "she leads");
            if (m) printf(" by %d", abs(m) / 100);
        }
        if (i == 5 && g->n) {
            printf("   last: ");
            int from = g->n >= 4 ? g->n - 4 : 0;
            for (int k = from; k < g->n; k++) {
                if (g->pos[k].side == 1) printf("%d.", g->pos[k].full);
                else if (k == from) printf("%d...", g->pos[k].full);
                printf("%s ", g->san[k]);
            }
        }
        printf("\n");
    }
    printf(DIM "     a  b  c  d  e  f  g  h" OFF "\n");
    if (in_check(p, p->side) && p->side == me) printf(RED "  check!" OFF "\n");
}

static int same_position(const Pos *a, const Pos *b) {
    return a->side == b->side && a->castle == b->castle && a->ep == b->ep && !memcmp(a->b, b->b, sizeof a->b);
}

/* "" while the game goes on, else why it ended (winner: 1 white, -1 black, 0 draw) */
static const char *game_over(const Game *g, int *winner) {
    const Pos *p = &g->pos[g->n];
    Move l[256];
    *winner = 0;
    if (!legal_moves(p, l)) {
        if (in_check(p, p->side)) { *winner = -p->side; return "checkmate"; }
        return "stalemate";
    }
    if (p->half >= 100) return "the fifty-move rule";
    int reps = 0;
    for (int k = g->n; k >= 0; k--) if (same_position(&g->pos[k], p)) reps++;
    if (reps >= 3) return "threefold repetition";
    int minors = 0, other = 0;
    for (int sq = 0; sq < 128; sq++) {
        if (!ONBOARD(sq)) { sq += 7; continue; }
        int t = abs(p->b[sq]);
        if (t == KNIGHT || t == BISHOP) minors++;
        else if (t && t != KING) other++;
    }
    if (!other && minors <= 1) return "insufficient material";
    return "";
}

/* mine: GLaDOS's move (pieces she takes are the subject's), else the subject's */
static void describe(const Pos *before, Move m, const char *s, char *out, size_t cap, int mine) {
    int cap_t = (m.flags & F_EP) ? PAWN : abs(before->b[m.to]);
    size_t o = (size_t)snprintf(out, cap, mine ? "Your move (you are GLaDOS): %s" : "The subject's move: %s", s);
    if (cap_t) o += (size_t)snprintf(out + o, cap - o, mine ? ", you captured the subject's %s" : ", they captured your %s", NAME[cap_t]);
    if (m.promo) o += (size_t)snprintf(out + o, cap - o, ", promoting a pawn to a %s", NAME[(int)m.promo]);
    if (m.flags & F_CASTLE) o += (size_t)snprintf(out + o, cap - o, ", castling");
    if (strchr(s, '#')) snprintf(out + o, cap - o, mine ? ", checkmating the subject" : ", checkmating you");
    else if (strchr(s, '+')) snprintf(out + o, cap - o, mine ? ", putting the subject in check" : ", putting you in check");
}

static int notable(const Pos *before, Move m, const char *s) {
    int cap_t = abs(before->b[m.to]);
    return cap_t >= KNIGHT || m.promo || strchr(s, '+') || strchr(s, '#');
}

static void chess_help(void) {
    printf(DIM "  Moves: e4, Nf3, exd5, O-O, e8=Q, or squares like e2e4.\n"
           "  board, moves (list them), hint, undo (take back your last move), resign, help.\n"
           "  Anything else is said to GLaDOS." OFF "\n");
}

void game_chess(const char *args, GameHooks *h) {
    int me = 1, level = 2;
    char a[128];
    snprintf(a, sizeof a, "%s", args ? args : "");
    for (char *w = strtok(a, " "); w; w = strtok(NULL, " ")) {
        if (word_is(w, "black", "b")) me = -1;
        else if (word_is(w, "white", "w")) me = 1;
        else if (word_is(w, "easy", "1")) level = 1;
        else if (word_is(w, "normal", "2")) level = 2;
        else if (word_is(w, "hard", "3")) level = 3;
        else if (word_is(w, "quiet", NULL)) h->quiet = 1;
    }
    static const char *LEVEL[4] = { "", "easy", "normal", "hard" };
    srand((unsigned)time(NULL));
    Game *g = calloc(1, sizeof *g);
    if (!g) return;
    chess_start(&g->pos[0]);
    printf(AMBER "  ── chess against GLaDOS (%s) ──" OFF "\n", LEVEL[level]);
    chess_help();
    char ev[1024];
    snprintf(ev, sizeof ev, "A chess game against the subject starts now. They play %s, you play %s (difficulty: %s). "
             "Taunt them before the first move.", me == 1 ? "white" : "black", me == 1 ? "black" : "white", LEVEL[level]);
    h->remark(h->ud, ev, 0);
    draw_board(g, me);

    char line[512], result[256] = "", told[256] = "";
    for (;;) {
        Pos *p = &g->pos[g->n];
        int winner;
        const char *over = game_over(g, &winner);
        if (*over) {
            const char *who = winner == 0 ? "a draw" : winner == me ? "you won" : "GLaDOS won";
            snprintf(result, sizeof result, "%s by %s", who, over);
            if (winner == 0) snprintf(told, sizeof told, "It is a draw by %s", over);
            else if (winner == me) snprintf(told, sizeof told, "The subject BEAT YOU by %s. You lost", over);
            else snprintf(told, sizeof told, "YOU WON by %s: the subject lost", over);
            break;
        }
        if (g->n >= 590) {
            snprintf(result, sizeof result, "a draw: the game was too long");
            snprintf(told, sizeof told, "It is a draw: the game went on too long");
            break;
        }
        Move legal[256];
        int n = legal_moves(p, legal);
        if (p->side != me) {
            printf(DIM "  GLaDOS is thinking..." OFF);
            fflush(stdout);
            Move m = think(p, level);
            printf("\r\033[K");
            san(p, m, g->san[g->n]);
            make(p, m, &g->pos[g->n + 1]);
            g->n++;
            draw_board(g, me);
            char mine[256];
            describe(p, m, g->san[g->n - 1], mine, sizeof mine, 1);
            int lead = material(&g->pos[g->n], -me) / 100;      /* her lead, in pawns */
            int important = notable(p, m, g->san[g->n - 1]) ||
                            (g->n >= 2 && (strchr(g->san[g->n - 2], 'x') || strchr(g->san[g->n - 2], '+')));
            int dummy;
            if (!*game_over(g, &dummy) && !h->quiet && (important || chance(25))) {
                /* the subject's move, described from the position before it */
                char sub[256] = "";
                if (g->n >= 2) {
                    const Pos *pb = &g->pos[g->n - 2];
                    Move l2[256];
                    int n2 = legal_moves(pb, l2);
                    for (int i = 0; i < n2; i++) {
                        char s2[16];
                        san(pb, l2[i], s2);
                        if (!strcmp(s2, g->san[g->n - 2])) { describe(pb, l2[i], s2, sub, sizeof sub, 0); break; }
                    }
                }
                char mat[64];
                if (!lead) snprintf(mat, sizeof mat, "even");
                else snprintf(mat, sizeof mat, "%s by %d pawn%s", lead > 0 ? "you lead" : "the subject leads",
                              abs(lead), abs(lead) == 1 ? "" : "s");
                snprintf(ev, sizeof ev, "Chess, move %d. %s%s%s. Material: %s.",
                         g->pos[g->n - 1].full, sub, *sub ? ". " : "", mine, mat);
                h->remark(h->ud, ev, 0);
            }
            continue;
        }
        if (!read_line("your move>", line, sizeof line)) {
            snprintf(result, sizeof result, "you walked away");
            snprintf(told, sizeof told, "The subject walked away from the board before the end, so YOU WON");
            break;
        }
        if (!*line) continue;
        if (word_is(line, "help", "?")) { chess_help(); continue; }
        if (word_is(line, "board", NULL)) { draw_board(g, me); continue; }
        if (word_is(line, "quit", "resign") || word_is(line, "/exit", "exit")) {
            snprintf(result, sizeof result, "you resigned: GLaDOS wins");
            snprintf(told, sizeof told, "The subject RESIGNED, so YOU WON");
            break;
        }
        if (word_is(line, "moves", NULL)) {
            printf(DIM "  ");
            for (int i = 0; i < n; i++) { char s[16]; san(p, legal[i], s); printf("%s ", s); }
            printf(OFF "\n");
            continue;
        }
        if (word_is(line, "hint", NULL)) {
            Move m = think(p, 2);
            char s[16];
            san(p, m, s);
            printf(DIM "  The engine would play %s." OFF "\n", s);
            snprintf(ev, sizeof ev, "In your chess game the subject asked for a hint, and was told %s. Mock them for needing help.", s);
            if (!h->quiet) h->remark(h->ud, ev, 0);
            continue;
        }
        if (word_is(line, "undo", "takeback")) {
            int back = g->n >= 2 ? 2 : 0;
            if (g->pos[g->n - back].side != me) back = g->n >= 1 ? 1 : 0;
            if (!back) { printf(DIM "  Nothing to take back." OFF "\n"); continue; }
            g->n -= back;
            draw_board(g, me);
            continue;
        }
        int k = parse_move(p, line, legal, n);
        if (k == -2) { printf(DIM "  That could be more than one move: add the file or rank (Nbd2, R1e1)." OFF "\n"); continue; }
        if (k < 0) {
            /* not a move: words for GLaDOS */
            int looks_like_move = strlen(line) <= 6 && (isdigit((unsigned char)line[strlen(line) - 1]) || strchr(line, '-'));
            if (looks_like_move) { printf(DIM "  That is not a legal move here. Type moves to list them." OFF "\n"); continue; }
            int m = material(p, -me) / 100;
            snprintf(ev, sizeof ev, "During your chess game (move %d, you play %s, material %s%d), the subject says: \"%.300s\"",
                     p->full, me == 1 ? "black" : "white", m >= 0 ? "+" : "", m, line);
            h->remark(h->ud, ev, 1);
            continue;
        }
        san(p, legal[k], g->san[g->n]);
        make(p, legal[k], &g->pos[g->n + 1]);
        g->n++;
        int w2;
        if (*game_over(g, &w2)) draw_board(g, me);   /* otherwise her reply's board shows both moves */
    }
    printf(AMBER "  ── game over: %s ──" OFF "\n", result);
    char moves[512] = "";
    size_t o = 0;
    for (int k = 0; k < g->n && o < sizeof moves - 16; k++) {
        if (g->pos[k].side == 1) o += (size_t)snprintf(moves + o, sizeof moves - o, "%d.", g->pos[k].full);
        o += (size_t)snprintf(moves + o, sizeof moves - o, "%s ", g->san[k]);
    }
    if (g->n) printf(DIM "  %s" OFF "\n", moves);
    snprintf(ev, sizeof ev, "The chess game is over after %d moves. %s. React to that result in character.", g->pos[g->n].full, told);
    h->remark(h->ud, ev, 0);
    free(g);
}

/* ============================================================================
 * battleship
 * ========================================================================== */

#define BS 10
#define SHIPS 5
static const int SHIP_LEN[SHIPS] = { 5, 4, 3, 3, 2 };
static const char *SHIP_NAME[SHIPS] = { "carrier", "battleship", "cruiser", "submarine", "destroyer" };

typedef struct {
    signed char ship[BS][BS];       /* -1 water, else ship index */
    unsigned char shot[BS][BS];     /* 1 when fired at */
    int hits[SHIPS];
} Fleet;

enum { K_UNKNOWN, K_MISS, K_HIT, K_SUNK };

typedef struct {
    unsigned char k[BS][BS];        /* everything a shooter knows about the enemy waters */
    int sunk[SHIPS];
} Knowledge;

static void fleet_random(Fleet *f) {
    memset(f, 0, sizeof *f);
    memset(f->ship, -1, sizeof f->ship);
    for (int s = 0; s < SHIPS; s++) {
        for (;;) {
            int horiz = rand() % 2, len = SHIP_LEN[s];
            int x = rand() % (horiz ? BS - len + 1 : BS), y = rand() % (horiz ? BS : BS - len + 1);
            int ok = 1;
            for (int i = 0; i < len && ok; i++) if (f->ship[y + (horiz ? 0 : i)][x + (horiz ? i : 0)] >= 0) ok = 0;
            if (!ok) continue;
            for (int i = 0; i < len; i++) f->ship[y + (horiz ? 0 : i)][x + (horiz ? i : 0)] = (signed char)s;
            break;
        }
    }
}

static int fleet_left(const Fleet *f) {
    int n = 0;
    for (int s = 0; s < SHIPS; s++) if (f->hits[s] < SHIP_LEN[s]) n++;
    return n;
}

/* fire at (x, y): the only way a shooter learns about a fleet. Updates the
 * shooter's knowledge; when a ship sinks, its cells are revealed (as in the
 * board game, where the owner announces it). Returns -1 already shot, 0 miss,
 * 1 hit, 2 sunk; *which gets the sunk ship. */
static int fire(Fleet *f, Knowledge *kn, int x, int y, int *which) {
    if (f->shot[y][x]) return -1;
    f->shot[y][x] = 1;
    int s = f->ship[y][x];
    if (s < 0) { kn->k[y][x] = K_MISS; return 0; }
    kn->k[y][x] = K_HIT;
    if (++f->hits[s] < SHIP_LEN[s]) return 1;
    for (int yy = 0; yy < BS; yy++)
        for (int xx = 0; xx < BS; xx++) if (f->ship[yy][xx] == s) kn->k[yy][xx] = K_SUNK;
    kn->sunk[s] = 1;
    *which = s;
    return 2;
}

/* GLaDOS's shot, from her knowledge alone: count how many placements of the
 * ships still afloat cover each unknown square, strongly preferring
 * placements through squares already hit. easy: random, finishing hits. */
static void ai_aim(const Knowledge *kn, int level, int *ox, int *oy) {
    int any_hit = 0;
    for (int y = 0; y < BS; y++) for (int x = 0; x < BS; x++) if (kn->k[y][x] == K_HIT) any_hit = 1;
    long weight[BS][BS] = { { 0 } };
    if (level == 1 && !any_hit) {
        for (;;) {
            int x = rand() % BS, y = rand() % BS;
            if (kn->k[y][x] == K_UNKNOWN) { *ox = x; *oy = y; return; }
        }
    }
    for (int s = 0; s < SHIPS; s++) {
        if (kn->sunk[s]) continue;
        int len = SHIP_LEN[s];
        for (int horiz = 0; horiz < 2; horiz++)
            for (int y = 0; y < (horiz ? BS : BS - len + 1); y++)
                for (int x = 0; x < (horiz ? BS - len + 1 : BS); x++) {
                    int hits = 0, ok = 1;
                    for (int i = 0; i < len && ok; i++) {
                        int c = kn->k[y + (horiz ? 0 : i)][x + (horiz ? i : 0)];
                        if (c == K_MISS || c == K_SUNK) ok = 0;
                        else if (c == K_HIT) hits++;
                    }
                    if (!ok || (any_hit && !hits)) continue;
                    long w = any_hit ? 1 + hits * 50L : 1;
                    for (int i = 0; i < len; i++) {
                        int yy = y + (horiz ? 0 : i), xx = x + (horiz ? i : 0);
                        if (kn->k[yy][xx] == K_UNKNOWN) weight[yy][xx] += w;
                    }
                }
    }
    long best = -1;
    int n = 0;
    for (int y = 0; y < BS; y++)
        for (int x = 0; x < BS; x++) {
            if (kn->k[y][x] != K_UNKNOWN) continue;
            long w = weight[y][x] * 8 + (level == 1 ? rand() % 40 : rand() % 3);
            if (w > best) { best = w; n = 1; *ox = x; *oy = y; }
            else if (w == best && rand() % ++n == 0) { *ox = x; *oy = y; }
        }
}

static void bs_draw(const Fleet *mine, const Knowledge *theirs_on_me, const Knowledge *my_view, int lx, int ly, int hx, int hy) {
    printf("\n   " BOLD "YOUR FLEET" OFF "                  " AMBER "HER WATERS" OFF "\n");
    printf(DIM "    A B C D E F G H I J        A B C D E F G H I J" OFF "\n");
    for (int y = 0; y < BS; y++) {
        printf(DIM " %2d " OFF, y + 1);
        for (int x = 0; x < BS; x++) {
            int mark = x == hx && y == hy;
            int c = theirs_on_me->k[y][x];
            if (mark) printf(REV);
            if (c == K_HIT || c == K_SUNK) printf(RED "X" OFF);
            else if (c == K_MISS) printf(DIM "o" OFF);
            else if (mine->ship[y][x] >= 0) printf(BOLD "#" OFF);
            else printf(DIM "." OFF);
            printf(" ");
        }
        printf(DIM "    %2d " OFF, y + 1);
        for (int x = 0; x < BS; x++) {
            int mark = x == lx && y == ly;
            int c = my_view->k[y][x];
            if (mark) printf(REV);
            if (c == K_SUNK) printf(RED "#" OFF);
            else if (c == K_HIT) printf(RED "X" OFF);
            else if (c == K_MISS) printf(DIM "o" OFF);
            else printf(DIM "." OFF);
            printf(" ");
        }
        printf("\n");
    }
    printf(DIM "    # ship  X hit  o miss          X hit  # sunk  o miss" OFF "\n");
}

/* "B7", "b7", "J10", "7b" */
static int parse_square(const char *s, int *x, int *y) {
    char c;
    int n;
    char rest[8];
    if (sscanf(s, " %c%d%7s", &c, &n, rest) == 2 && isalpha((unsigned char)c)) { /* letter first */ }
    else if (sscanf(s, " %d%c%7s", &n, &c, rest) == 2 && isalpha((unsigned char)c)) { /* number first */ }
    else return 0;
    c = (char)toupper((unsigned char)c);
    if (c < 'A' || c > 'J' || n < 1 || n > 10) return 0;
    *x = c - 'A';
    *y = n - 1;
    return 1;
}

static void bs_help(void) {
    printf(DIM "  Fire with a square like B7 or j10. board, help, resign.\n"
           "  Anything else is said to GLaDOS. She never sees your fleet: she only hears hit or miss." OFF "\n");
}

void game_battleship(const char *args, GameHooks *h) {
    int level = 2;
    char a[128];
    snprintf(a, sizeof a, "%s", args ? args : "");
    for (char *w = strtok(a, " "); w; w = strtok(NULL, " ")) {
        if (word_is(w, "easy", "1")) level = 1;
        else if (word_is(w, "normal", "2") || word_is(w, "hard", "3")) level = 2;
        else if (word_is(w, "quiet", NULL)) h->quiet = 1;
    }
    srand((unsigned)time(NULL));
    Fleet *mine = calloc(1, sizeof *mine), *hers = calloc(1, sizeof *hers);
    Knowledge *her_view = calloc(1, sizeof *her_view), *my_view = calloc(1, sizeof *my_view);
    if (!mine || !hers || !her_view || !my_view) { free(mine); free(hers); free(her_view); free(my_view); return; }
    fleet_random(hers);
    printf(AMBER "  ── battleship against GLaDOS (%s) ──" OFF "\n", level == 1 ? "easy" : "normal");
    char line[512], ev[1024], result[128] = "", told[128] = "";
    /* place the subject's fleet */
    for (;;) {
        fleet_random(mine);
        bs_draw(mine, her_view, my_view, -1, -1, -1, -1);
        printf(DIM "  Your ships: carrier 5, battleship 4, cruiser 3, submarine 3, destroyer 2." OFF "\n");
        if (!read_line("Enter to keep this fleet, r to shuffle it>", line, sizeof line)) goto out_quiet;
        if (word_is(line, "r", "shuffle")) continue;
        if (word_is(line, "quit", "resign")) goto out_quiet;
        break;
    }
    bs_help();
    snprintf(ev, sizeof ev, "A game of battleship against the subject starts now (difficulty: %s). Each side has a carrier, "
             "a battleship, a cruiser, a submarine and a destroyer. You cannot see their fleet. They fire first. Taunt them.",
             level == 1 ? "easy" : "normal");
    h->remark(h->ud, ev, 0);

    int round = 0, lx = -1, ly = -1, hx = -1, hy = -1;
    bs_draw(mine, her_view, my_view, lx, ly, hx, hy);
    for (;;) {
        if (!read_line("fire at>", line, sizeof line)) { snprintf(result, sizeof result, "you walked away: GLaDOS wins"); snprintf(told, sizeof told, "The subject walked away, so YOU WON"); break; }
        if (!*line) continue;
        if (word_is(line, "help", "?")) { bs_help(); continue; }
        if (word_is(line, "board", NULL)) { bs_draw(mine, her_view, my_view, lx, ly, hx, hy); continue; }
        if (word_is(line, "quit", "resign") || word_is(line, "/exit", "exit")) { snprintf(result, sizeof result, "you resigned: GLaDOS wins"); snprintf(told, sizeof told, "The subject RESIGNED, so YOU WON"); break; }
        int x, y;
        if (!parse_square(line, &x, &y)) {
            if (strlen(line) <= 3 && isalpha((unsigned char)line[0]) && isdigit((unsigned char)line[strlen(line) - 1])) {
                printf(DIM "  Squares go from A1 to J10." OFF "\n");
                continue;
            }
            snprintf(ev, sizeof ev, "During your battleship game (round %d; ships afloat: yours %d, theirs %d), the subject says: \"%.300s\"",
                     round, fleet_left(hers), fleet_left(mine), line);
            h->remark(h->ud, ev, 1);
            continue;
        }
        int which = -1;
        int r = fire(hers, my_view, x, y, &which);
        if (r < 0) { printf(DIM "  You already fired at %c%d." OFF "\n", 'A' + x, y + 1); continue; }
        round++;
        lx = x; ly = y;
        char mine_s[192], hers_s[192] = "";
        if (r == 0) snprintf(mine_s, sizeof mine_s, "The subject fired at %c%d and missed your ships", 'A' + x, y + 1);
        else if (r == 1) snprintf(mine_s, sizeof mine_s, "The subject fired at %c%d and hit one of YOUR ships", 'A' + x, y + 1);
        else snprintf(mine_s, sizeof mine_s, "The subject fired at %c%d and SANK YOUR %s", 'A' + x, y + 1, SHIP_NAME[which]);
        printf("  you fire at %c%d: %s\n", 'A' + x, y + 1,
               r == 0 ? "miss" : r == 1 ? RED "hit!" OFF : (snprintf(ev, sizeof ev, RED "you sank her %s!" OFF, SHIP_NAME[which]), ev));
        int important = r > 0;
        if (!fleet_left(hers)) {
            bs_draw(mine, her_view, my_view, lx, ly, hx, hy);
            snprintf(result, sizeof result, "you won: all of GLaDOS's ships are sunk");
            snprintf(told, sizeof told, "The subject sank all your ships: they BEAT YOU, you lost");
            break;
        }
        /* her turn: she aims using only her knowledge of the subject's waters */
        ai_aim(her_view, level, &hx, &hy);
        int hw = -1;
        int hr = fire(mine, her_view, hx, hy, &hw);
        if (hr == 0) snprintf(hers_s, sizeof hers_s, "You, GLaDOS, fired at %c%d and missed", 'A' + hx, hy + 1);
        else if (hr == 1) snprintf(hers_s, sizeof hers_s, "You, GLaDOS, fired at %c%d and HIT one of the subject's ships (not sunk yet)", 'A' + hx, hy + 1);
        else snprintf(hers_s, sizeof hers_s, "You, GLaDOS, fired at %c%d and SANK THE SUBJECT'S %s", 'A' + hx, hy + 1, SHIP_NAME[hw]);
        bs_draw(mine, her_view, my_view, lx, ly, hx, hy);
        printf("  GLaDOS fires at %c%d: %s\n", 'A' + hx, hy + 1,
               hr == 0 ? "miss" : hr == 1 ? RED "hit!" OFF : (snprintf(ev, sizeof ev, RED "she sank your %s!" OFF, SHIP_NAME[hw]), ev));
        if (hr > 0) important = 1;
        if (!fleet_left(mine)) { snprintf(result, sizeof result, "GLaDOS won: she sank your whole fleet"); snprintf(told, sizeof told, "YOU WON: you sank the subject's whole fleet"); break; }
        if (!h->quiet && (important || chance(20))) {
            snprintf(ev, sizeof ev, "Battleship, round %d. %s. %s. Ships still afloat: yours %d of 5, the subject's %d of 5.",
                     round, mine_s, hers_s, fleet_left(hers), fleet_left(mine));
            h->remark(h->ud, ev, 0);
        }
    }
    printf(AMBER "  ── game over: %s ──" OFF "\n", result);
    snprintf(ev, sizeof ev, "The battleship game is over after %d rounds. %s. React to that result in character.", round, told);
    h->remark(h->ud, ev, 0);
out_quiet:
    free(mine);
    free(hers);
    free(her_view);
    free(my_view);
}
