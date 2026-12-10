/* vt.h - a small xterm-compatible virtual terminal (screen model + parser) */
#ifndef APERTURE_VT_H
#define APERTURE_VT_H

#include <stddef.h>
#include <stdint.h>

/* Colour encoding inside a cell:
 *   COL_DEFAULT          the theme's default fg/bg
 *   COL_PAL | n          palette index 0..255
 *   COL_RGB | 0xRRGGBB   24-bit colour                                    */
#define COL_DEFAULT 0u
#define COL_PAL     0x01000000u
#define COL_RGB     0x02000000u
#define COL_KIND(c) ((c) & 0xff000000u)

enum {
    AT_BOLD = 1 << 0, AT_DIM = 1 << 1, AT_ITALIC = 1 << 2, AT_UNDER = 1 << 3,
    AT_BLINK = 1 << 4, AT_REVERSE = 1 << 5, AT_INVIS = 1 << 6, AT_STRIKE = 1 << 7,
};

#define WIDE_CONT 0xFFFFFFFFu   /* right half of a double-width character */

typedef struct {
    uint32_t ch;      /* unicode code point, 0 = blank */
    uint32_t fg, bg;
    uint16_t attr;
    uint16_t link;    /* clickable part of chatglad's output (OSC 7770;5;N), 0 = none */
} Cell;

typedef struct {
    int x, y;
    uint32_t fg, bg;
    uint16_t attr;
    int g0_gfx, g1_gfx, gl;
    int origin, wrapnext;
} SavedCursor;

typedef struct VT VT;

/* Called for each printable character and newline the program writes, so
 * the UI can watch output for things worth commenting on. */
typedef void (*vt_text_hook)(void *user, uint32_t ch);
/* Called when the terminal must answer the program (DA, DSR...). */
typedef void (*vt_reply_hook)(void *user, const char *buf, size_t len);

struct VT {
    int rows, cols;
    Cell *prim, *alt, *scr;     /* scr points to prim or alt */
    int alt_active;

    int cx, cy, wrapnext;
    uint32_t fg, bg;
    uint16_t attr;
    int top, bot;               /* scroll region, inclusive */
    int origin, autowrap, insert, cursor_visible;
    int app_cursor, app_keypad, bracketed_paste;
    int g0_gfx, g1_gfx, gl;     /* DEC special graphics in G0 / G1, active set */
    uint32_t last_ch;           /* for REP */
    unsigned char *tabs;
    SavedCursor saved, saved_alt;

    /* scrollback (primary screen only), ring buffer of rows */
    Cell *sb;
    int sb_cap, sb_len, sb_head;

    /* parser */
    int state;
    int params[32], nparams, param_started;
    char priv, inter;
    char osc[1 << 16];          /* large enough for an OSC 52 clipboard copy */
    int osc_len;
    uint32_t u8_cp;
    int u8_left;

    char title[256];
    int bell;                   /* incremented on BEL */
    int ai_speaking;            /* set by chatglad through OSC 7770 */
    uint16_t link;              /* current clickable id (OSC 7770;5;N) */
    int mouse_wanted;           /* chatglad wants clicks (OSC 7770;7;1) */
    char *clip;                 /* last OSC 52 copy, decoded */
    size_t clip_len;
    int clip_new;               /* a copy arrived: the UI passes it on */

    vt_text_hook on_text;
    vt_reply_hook on_reply;
    void *user;
};

VT  *vt_new(int rows, int cols, int scrollback);
void vt_free(VT *vt);
void vt_resize(VT *vt, int rows, int cols);
void vt_feed(VT *vt, const char *buf, size_t len);
void vt_feed_str(VT *vt, const char *s);

/* Row of the visible screen when the view is scrolled back by `offset`
 * lines (0 = live screen). Returns NULL for rows beyond what exists. */
const Cell *vt_view_row(const VT *vt, int offset, int row);

#endif
