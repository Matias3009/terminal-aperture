/* vt.c - xterm-compatible terminal state machine.
 *
 * Implements the subset of VT100/VT220/xterm that the xterm-256color
 * terminfo entry and everyday programs (shells, vim, less, htop, tmux,
 * git, ...) rely on: cursor movement, erasing, insert/delete, scroll
 * regions, SGR with 16/256/24-bit colour, the alternate screen, DEC
 * special graphics, tab stops, OSC titles and the common query replies. */
#ifndef _XOPEN_SOURCE
#define _XOPEN_SOURCE 700
#endif
#include "vt.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>

enum { S_GROUND, S_ESC, S_CSI, S_OSC, S_OSC_ESC, S_CHARSET, S_STR, S_STR_ESC, S_HASH };

#define MIN(a, b) ((a) < (b) ? (a) : (b))
#define MAX(a, b) ((a) > (b) ? (a) : (b))
#define CLAMP(v, lo, hi) ((v) < (lo) ? (lo) : (v) > (hi) ? (hi) : (v))

/* DEC special graphics, 0x60..0x7e */
static const uint32_t dec_gfx[31] = {
    0x25C6, 0x2592, 0x2409, 0x240C, 0x240D, 0x240A, 0x00B0, 0x00B1,
    0x2424, 0x240B, 0x2518, 0x2510, 0x250C, 0x2514, 0x253C, 0x23BA,
    0x23BB, 0x2500, 0x23BC, 0x23BD, 0x251C, 0x2524, 0x2534, 0x252C,
    0x2502, 0x2264, 0x2265, 0x03C0, 0x2260, 0x00A3, 0x00B7,
};

static Cell blank(const VT *vt) {
    Cell c = { 0, COL_DEFAULT, vt->bg, 0, 0 };   /* erase uses current bg (bce) */
    return c;
}

static Cell *row_ptr(VT *vt, int y) { return vt->scr + (size_t)y * vt->cols; }

static void clear_cells(VT *vt, int y, int x0, int x1) {
    Cell b = blank(vt), *r = row_ptr(vt, y);
    for (int x = MAX(x0, 0); x < MIN(x1, vt->cols); x++) r[x] = b;
}

static void clear_rows(VT *vt, int y0, int y1) {
    for (int y = MAX(y0, 0); y < MIN(y1, vt->rows); y++) clear_cells(vt, y, 0, vt->cols);
}

static void sb_push(VT *vt, const Cell *row) {
    if (!vt->sb_cap) return;
    int idx;
    if (vt->sb_len < vt->sb_cap) idx = (vt->sb_head + vt->sb_len++) % vt->sb_cap;
    else { idx = vt->sb_head; vt->sb_head = (vt->sb_head + 1) % vt->sb_cap; }
    memcpy(vt->sb + (size_t)idx * vt->cols, row, sizeof(Cell) * vt->cols);
}

static void scroll_up(VT *vt, int top, int bot, int n, int to_scrollback) {
    if (n <= 0) return;
    n = MIN(n, bot - top + 1);
    if (to_scrollback && !vt->alt_active && top == 0)
        for (int i = 0; i < n; i++) sb_push(vt, row_ptr(vt, i));
    memmove(row_ptr(vt, top), row_ptr(vt, top + n),
            sizeof(Cell) * vt->cols * (size_t)(bot - top + 1 - n));
    clear_rows(vt, bot - n + 1, bot + 1);
}

static void scroll_down(VT *vt, int top, int bot, int n) {
    if (n <= 0) return;
    n = MIN(n, bot - top + 1);
    memmove(row_ptr(vt, top + n), row_ptr(vt, top),
            sizeof(Cell) * vt->cols * (size_t)(bot - top + 1 - n));
    clear_rows(vt, top, top + n);
}

static void linefeed(VT *vt) {
    vt->wrapnext = 0;
    if (vt->cy == vt->bot) scroll_up(vt, vt->top, vt->bot, 1, 1);
    else if (vt->cy < vt->rows - 1) vt->cy++;
}

static void reverse_index(VT *vt) {
    vt->wrapnext = 0;
    if (vt->cy == vt->top) scroll_down(vt, vt->top, vt->bot, 1);
    else if (vt->cy > 0) vt->cy--;
}

static void move_to(VT *vt, int x, int y) {
    int lo = vt->origin ? vt->top : 0, hi = vt->origin ? vt->bot : vt->rows - 1;
    vt->cx = CLAMP(x, 0, vt->cols - 1);
    vt->cy = CLAMP(y + (vt->origin ? vt->top : 0), lo, hi);
    vt->wrapnext = 0;
}

static void reset_tabs(VT *vt) {
    for (int i = 0; i < vt->cols; i++) vt->tabs[i] = (i % 8 == 0) && i;
}

static void save_cursor(VT *vt, SavedCursor *s) {
    s->x = vt->cx; s->y = vt->cy; s->fg = vt->fg; s->bg = vt->bg; s->attr = vt->attr;
    s->g0_gfx = vt->g0_gfx; s->g1_gfx = vt->g1_gfx; s->gl = vt->gl;
    s->origin = vt->origin; s->wrapnext = vt->wrapnext;
}

static void restore_cursor(VT *vt, const SavedCursor *s) {
    vt->cx = CLAMP(s->x, 0, vt->cols - 1); vt->cy = CLAMP(s->y, 0, vt->rows - 1);
    vt->fg = s->fg; vt->bg = s->bg; vt->attr = s->attr;
    vt->g0_gfx = s->g0_gfx; vt->g1_gfx = s->g1_gfx; vt->gl = s->gl;
    vt->origin = s->origin; vt->wrapnext = s->wrapnext;
}

static void full_reset(VT *vt) {
    vt->scr = vt->prim; vt->alt_active = 0;
    vt->fg = vt->bg = COL_DEFAULT; vt->attr = 0;
    vt->link = 0; vt->mouse_wanted = 0;
    vt->cx = vt->cy = vt->wrapnext = 0;
    vt->top = 0; vt->bot = vt->rows - 1;
    vt->origin = vt->insert = 0; vt->autowrap = vt->cursor_visible = 1;
    vt->app_cursor = vt->app_keypad = vt->bracketed_paste = 0;
    vt->g0_gfx = vt->g1_gfx = vt->gl = 0;
    vt->state = S_GROUND;
    reset_tabs(vt);
    vt->scr = vt->alt; clear_rows(vt, 0, vt->rows);
    vt->scr = vt->prim; clear_rows(vt, 0, vt->rows);
    save_cursor(vt, &vt->saved); save_cursor(vt, &vt->saved_alt);
}

VT *vt_new(int rows, int cols, int scrollback) {
    VT *vt = calloc(1, sizeof *vt);
    if (!vt) return NULL;
    vt->rows = MAX(rows, 1); vt->cols = MAX(cols, 1);
    vt->prim = calloc((size_t)vt->rows * vt->cols, sizeof(Cell));
    vt->alt = calloc((size_t)vt->rows * vt->cols, sizeof(Cell));
    vt->tabs = calloc((size_t)vt->cols, 1);
    vt->sb_cap = MAX(scrollback, 0);
    vt->sb = vt->sb_cap ? calloc((size_t)vt->sb_cap * vt->cols, sizeof(Cell)) : NULL;
    if (!vt->prim || !vt->alt || !vt->tabs || (vt->sb_cap && !vt->sb)) { vt_free(vt); return NULL; }
    full_reset(vt);
    return vt;
}

void vt_free(VT *vt) {
    if (!vt) return;
    free(vt->prim); free(vt->alt); free(vt->tabs); free(vt->sb); free(vt->clip); free(vt);
}

static Cell *resize_grid(const Cell *old, int orows, int ocols, int nrows, int ncols, int keep_bottom) {
    Cell *n = calloc((size_t)nrows * ncols, sizeof(Cell));
    if (!n) return NULL;
    /* when the screen shrinks, keep the rows at the bottom (where the cursor
     * usually is) instead of the ones at the top */
    int shift = keep_bottom > 0 ? keep_bottom : 0;
    for (int y = 0; y < nrows && y + shift < orows; y++)
        memcpy(n + (size_t)y * ncols, old + (size_t)(y + shift) * ocols, sizeof(Cell) * MIN(ocols, ncols));
    return n;
}

void vt_resize(VT *vt, int rows, int cols) {
    rows = MAX(rows, 1); cols = MAX(cols, 1);
    if (rows == vt->rows && cols == vt->cols) return;

    /* how many rows to drop from the top so the cursor stays visible */
    int shift = vt->cy - (rows - 1);
    if (shift > 0 && !vt->alt_active)
        for (int i = 0; i < shift; i++) sb_push(vt, vt->prim + (size_t)i * vt->cols);

    Cell *np = resize_grid(vt->prim, vt->rows, vt->cols, rows, cols, vt->alt_active ? 0 : shift);
    Cell *na = resize_grid(vt->alt, vt->rows, vt->cols, rows, cols, vt->alt_active ? shift : 0);
    unsigned char *nt = calloc((size_t)cols, 1);
    Cell *nsb = vt->sb_cap ? calloc((size_t)vt->sb_cap * cols, sizeof(Cell)) : NULL;
    if (!np || !na || !nt || (vt->sb_cap && !nsb)) { free(np); free(na); free(nt); free(nsb); return; }

    for (int i = 0; i < vt->sb_len; i++)   /* re-pack scrollback, oldest first */
        memcpy(nsb + (size_t)i * cols, vt->sb + (size_t)((vt->sb_head + i) % vt->sb_cap) * vt->cols,
               sizeof(Cell) * MIN(cols, vt->cols));
    vt->sb_head = 0;

    int was_alt = vt->alt_active;
    free(vt->prim); free(vt->alt); free(vt->tabs); free(vt->sb);
    vt->prim = np; vt->alt = na; vt->tabs = nt; vt->sb = nsb;
    vt->scr = was_alt ? vt->alt : vt->prim;
    if (shift > 0) vt->cy -= shift;
    vt->rows = rows; vt->cols = cols;
    vt->cx = CLAMP(vt->cx, 0, cols - 1); vt->cy = CLAMP(vt->cy, 0, rows - 1);
    vt->top = 0; vt->bot = rows - 1; vt->wrapnext = 0;
    reset_tabs(vt);
}

const Cell *vt_view_row(const VT *vt, int offset, int row) {
    if (vt->alt_active || offset <= 0) return vt->scr + (size_t)row * vt->cols;
    int line = row - offset;
    if (line >= 0) return vt->prim + (size_t)line * vt->cols;
    int idx = vt->sb_len + line;
    if (idx < 0) return NULL;
    return vt->sb + (size_t)((vt->sb_head + idx) % vt->sb_cap) * vt->cols;
}

/* ---- printing ---------------------------------------------------------- */

static void put_char(VT *vt, uint32_t ch) {
    int gfx = vt->gl ? vt->g1_gfx : vt->g0_gfx;
    if (gfx && ch >= 0x60 && ch <= 0x7e) ch = dec_gfx[ch - 0x60];

    int w = wcwidth((wchar_t)ch);
    if (w < 0) w = 1;
    if (w == 0) return;          /* combining marks: not modelled */

    if (vt->wrapnext && vt->autowrap) { vt->cx = 0; linefeed(vt); }
    vt->wrapnext = 0;
    if (w == 2 && vt->cx == vt->cols - 1) {
        if (vt->autowrap) { clear_cells(vt, vt->cy, vt->cx, vt->cols); vt->cx = 0; linefeed(vt); }
        else w = 1;
    }

    Cell *r = row_ptr(vt, vt->cy);
    if (vt->insert) {
        int n = vt->cols - vt->cx - w;
        if (n > 0) memmove(r + vt->cx + w, r + vt->cx, sizeof(Cell) * n);
    }
    /* overwriting half of a wide character blanks the other half */
    if (r[vt->cx].ch == WIDE_CONT && vt->cx > 0) r[vt->cx - 1].ch = 0;
    if (vt->cx + w < vt->cols && r[vt->cx + w].ch == WIDE_CONT) r[vt->cx + w].ch = 0;

    Cell c = { ch, vt->fg, vt->bg, vt->attr, vt->link };
    r[vt->cx] = c;
    if (w == 2) { c.ch = WIDE_CONT; r[vt->cx + 1] = c; }
    vt->last_ch = ch;

    vt->cx += w;
    if (vt->cx >= vt->cols) { vt->cx = vt->cols - 1; vt->wrapnext = 1; }
    if (vt->on_text) vt->on_text(vt->user, ch);
}

static void reply(VT *vt, const char *s) {
    if (vt->on_reply) vt->on_reply(vt->user, s, strlen(s));
}

/* ---- SGR ------------------------------------------------------------------ */

static int ext_color(VT *vt, int *i, uint32_t *out) {
    int *p = vt->params, n = vt->nparams;
    if (*i + 1 >= n) return 0;
    if (p[*i + 1] == 5 && *i + 2 < n) {
        *out = COL_PAL | (uint32_t)(p[*i + 2] & 0xff);
        *i += 2; return 1;
    }
    if (p[*i + 1] == 2 && *i + 4 < n) {
        *out = COL_RGB | (uint32_t)((p[*i + 2] & 0xff) << 16 | (p[*i + 3] & 0xff) << 8 | (p[*i + 4] & 0xff));
        *i += 4; return 1;
    }
    return 0;
}

static void sgr(VT *vt) {
    if (vt->nparams == 0) { vt->fg = vt->bg = COL_DEFAULT; vt->attr = 0; return; }
    for (int i = 0; i < vt->nparams; i++) {
        int p = vt->params[i];
        switch (p) {
        case 0: vt->fg = vt->bg = COL_DEFAULT; vt->attr = 0; break;
        case 1: vt->attr |= AT_BOLD; break;
        case 2: vt->attr |= AT_DIM; break;
        case 3: vt->attr |= AT_ITALIC; break;
        case 4: vt->attr |= AT_UNDER; break;
        case 5: case 6: vt->attr |= AT_BLINK; break;
        case 7: vt->attr |= AT_REVERSE; break;
        case 8: vt->attr |= AT_INVIS; break;
        case 9: vt->attr |= AT_STRIKE; break;
        case 21: case 22: vt->attr &= ~(AT_BOLD | AT_DIM); break;
        case 23: vt->attr &= ~AT_ITALIC; break;
        case 24: vt->attr &= ~AT_UNDER; break;
        case 25: vt->attr &= ~AT_BLINK; break;
        case 27: vt->attr &= ~AT_REVERSE; break;
        case 28: vt->attr &= ~AT_INVIS; break;
        case 29: vt->attr &= ~AT_STRIKE; break;
        case 38: ext_color(vt, &i, &vt->fg); break;
        case 39: vt->fg = COL_DEFAULT; break;
        case 48: ext_color(vt, &i, &vt->bg); break;
        case 49: vt->bg = COL_DEFAULT; break;
        default:
            if (p >= 30 && p <= 37) vt->fg = COL_PAL | (uint32_t)(p - 30);
            else if (p >= 40 && p <= 47) vt->bg = COL_PAL | (uint32_t)(p - 40);
            else if (p >= 90 && p <= 97) vt->fg = COL_PAL | (uint32_t)(p - 90 + 8);
            else if (p >= 100 && p <= 107) vt->bg = COL_PAL | (uint32_t)(p - 100 + 8);
        }
    }
}

/* ---- modes ---------------------------------------------------------------- */

static void set_alt(VT *vt, int on, int save, int clear) {
    if (on == vt->alt_active) return;
    if (on) {
        if (save) save_cursor(vt, &vt->saved_alt);
        vt->scr = vt->alt; vt->alt_active = 1;
        if (clear) clear_rows(vt, 0, vt->rows);
    } else {
        vt->scr = vt->prim; vt->alt_active = 0;
        if (save) restore_cursor(vt, &vt->saved_alt);
    }
}

static void set_mode(VT *vt, int on) {
    for (int i = 0; i < MAX(vt->nparams, 1); i++) {
        int p = vt->nparams ? vt->params[i] : 0;
        if (vt->priv == '?') {
            switch (p) {
            case 1: vt->app_cursor = on; break;
            case 6: vt->origin = on; move_to(vt, 0, 0); break;
            case 7: vt->autowrap = on; break;
            case 25: vt->cursor_visible = on; break;
            case 47: case 1047: set_alt(vt, on, 0, on && p == 1047); break;
            case 1048: if (on) save_cursor(vt, &vt->saved); else restore_cursor(vt, &vt->saved); break;
            case 1049: set_alt(vt, on, 1, 1); break;
            case 2004: vt->bracketed_paste = on; break;
            default: break;   /* mouse modes, focus events, etc: ignored */
            }
        } else if (p == 4) vt->insert = on;
    }
}

/* ---- CSI ------------------------------------------------------------------ */

static int P(VT *vt, int i, int def) {
    return (i < vt->nparams && vt->params[i] > 0) ? vt->params[i] : def;
}

static void csi(VT *vt, char f) {
    int n = P(vt, 0, 1);
    Cell *r = row_ptr(vt, vt->cy);
    char buf[64];

    if (vt->inter == ' ' || vt->inter == '!' || vt->inter == '"' || vt->inter == '$') {
        if (vt->inter == '!' && f == 'p') {       /* DECSTR soft reset */
            vt->fg = vt->bg = COL_DEFAULT; vt->attr = 0; vt->insert = vt->origin = 0;
            vt->autowrap = vt->cursor_visible = 1; vt->top = 0; vt->bot = vt->rows - 1;
        }
        return;                                    /* cursor style etc. */
    }
    if (vt->priv == '>' || vt->priv == '=') {
        if (f == 'c' && vt->priv == '>') reply(vt, "\033[>0;10;1c");
        return;
    }

    switch (f) {
    case '@': {                                    /* ICH */
        n = MIN(n, vt->cols - vt->cx);
        memmove(r + vt->cx + n, r + vt->cx, sizeof(Cell) * (vt->cols - vt->cx - n));
        clear_cells(vt, vt->cy, vt->cx, vt->cx + n);
        break;
    }
    case 'A': vt->cy = MAX(vt->cy - n, vt->cy >= vt->top ? vt->top : 0); vt->wrapnext = 0; break;
    case 'B': case 'e': vt->cy = MIN(vt->cy + n, vt->cy <= vt->bot ? vt->bot : vt->rows - 1); vt->wrapnext = 0; break;
    case 'C': case 'a': vt->cx = MIN(vt->cx + n, vt->cols - 1); vt->wrapnext = 0; break;
    case 'D': vt->cx = MAX(vt->cx - n, 0); vt->wrapnext = 0; break;
    case 'E': vt->cx = 0; vt->cy = MIN(vt->cy + n, vt->rows - 1); vt->wrapnext = 0; break;
    case 'F': vt->cx = 0; vt->cy = MAX(vt->cy - n, 0); vt->wrapnext = 0; break;
    case 'G': case '`': vt->cx = CLAMP(n - 1, 0, vt->cols - 1); vt->wrapnext = 0; break;
    case 'H': case 'f': move_to(vt, P(vt, 1, 1) - 1, P(vt, 0, 1) - 1); break;
    case 'I': while (n--) { do vt->cx++; while (vt->cx < vt->cols - 1 && !vt->tabs[vt->cx]); }
              vt->cx = MIN(vt->cx, vt->cols - 1); break;
    case 'Z': while (n--) { do vt->cx--; while (vt->cx > 0 && !vt->tabs[vt->cx]); }
              vt->cx = MAX(vt->cx, 0); break;
    case 'J': {
        int m = vt->nparams ? vt->params[0] : 0;
        if (m == 0) { clear_cells(vt, vt->cy, vt->cx, vt->cols); clear_rows(vt, vt->cy + 1, vt->rows); }
        else if (m == 1) { clear_rows(vt, 0, vt->cy); clear_cells(vt, vt->cy, 0, vt->cx + 1); }
        else if (m == 2) clear_rows(vt, 0, vt->rows);
        else if (m == 3 && !vt->alt_active) vt->sb_len = 0;
        break;
    }
    case 'K': {
        int m = vt->nparams ? vt->params[0] : 0;
        if (m == 0) clear_cells(vt, vt->cy, vt->cx, vt->cols);
        else if (m == 1) clear_cells(vt, vt->cy, 0, vt->cx + 1);
        else clear_cells(vt, vt->cy, 0, vt->cols);
        break;
    }
    case 'L': if (vt->cy >= vt->top && vt->cy <= vt->bot) { scroll_down(vt, vt->cy, vt->bot, n); vt->cx = 0; } break;
    case 'M': if (vt->cy >= vt->top && vt->cy <= vt->bot) { scroll_up(vt, vt->cy, vt->bot, n, 0); vt->cx = 0; } break;
    case 'P': {
        n = MIN(n, vt->cols - vt->cx);
        memmove(r + vt->cx, r + vt->cx + n, sizeof(Cell) * (vt->cols - vt->cx - n));
        clear_cells(vt, vt->cy, vt->cols - n, vt->cols);
        break;
    }
    case 'S': scroll_up(vt, vt->top, vt->bot, n, 1); break;
    case 'T': if (vt->priv == 0 && vt->nparams <= 1) scroll_down(vt, vt->top, vt->bot, n); break;
    case 'X': clear_cells(vt, vt->cy, vt->cx, vt->cx + n); break;
    case 'b': if (vt->last_ch) { n = MIN(n, 65535); while (n--) put_char(vt, vt->last_ch); } break;
    case 'c': if (!vt->priv) reply(vt, "\033[?62;22c"); break;
    case 'd': move_to(vt, vt->cx, n - 1); break;
    case 'g': {
        int m = vt->nparams ? vt->params[0] : 0;
        if (m == 0) vt->tabs[vt->cx] = 0;
        else if (m == 3) memset(vt->tabs, 0, (size_t)vt->cols);
        break;
    }
    case 'h': set_mode(vt, 1); break;
    case 'l': set_mode(vt, 0); break;
    case 'm': if (!vt->priv) sgr(vt); break;
    case 'n':
        if (vt->priv) break;
        if (P(vt, 0, 0) == 5) reply(vt, "\033[0n");
        else if (P(vt, 0, 0) == 6) {
            snprintf(buf, sizeof buf, "\033[%d;%dR", vt->cy + 1 - (vt->origin ? vt->top : 0), vt->cx + 1);
            reply(vt, buf);
        }
        break;
    case 'r': {
        if (vt->priv) break;
        int t = P(vt, 0, 1) - 1, b = P(vt, 1, vt->rows) - 1;
        t = CLAMP(t, 0, vt->rows - 1); b = CLAMP(b, 0, vt->rows - 1);
        if (t < b) { vt->top = t; vt->bot = b; move_to(vt, 0, 0); }
        break;
    }
    case 's': if (!vt->priv) save_cursor(vt, &vt->saved); break;
    case 'u': if (!vt->priv) restore_cursor(vt, &vt->saved); break;
    case 't':
        if (P(vt, 0, 0) == 18) { snprintf(buf, sizeof buf, "\033[8;%d;%dt", vt->rows, vt->cols); reply(vt, buf); }
        break;
    default: break;
    }
}

/* ---- escape sequences / OSC ----------------------------------------------- */

static int b64(int c) {
    if (c >= 'A' && c <= 'Z') return c - 'A';
    if (c >= 'a' && c <= 'z') return c - 'a' + 26;
    if (c >= '0' && c <= '9') return c - '0' + 52;
    if (c == '+') return 62;
    if (c == '/') return 63;
    return -1;
}

static void osc_done(VT *vt) {
    vt->osc[vt->osc_len] = 0;
    char *semi = strchr(vt->osc, ';');
    if (!semi) return;
    int code = atoi(vt->osc);
    if (code == 7770) {
        /* chatglad: 0/1 speaking, 5;N clickable id (0 ends it), 7;0/1 wants clicks */
        int sub = atoi(semi + 1);
        char *arg = strchr(semi + 1, ';');
        if (sub == 5) vt->link = (uint16_t)(arg ? atoi(arg + 1) : 0);
        else if (sub == 7) vt->mouse_wanted = arg ? atoi(arg + 1) != 0 : 0;
        else if (sub == 0 || sub == 1) vt->ai_speaking = sub;
        return;
    }
    if (code == 52) {                     /* clipboard: 52;c;BASE64 */
        char *data = strchr(semi + 1, ';');
        if (!data || data[1] == '?') return;
        data++;
        size_t n = strlen(data);
        char *out = malloc(n * 3 / 4 + 4);
        if (!out) return;
        size_t o = 0;
        unsigned acc = 0;
        int bits = 0;
        for (size_t i = 0; i < n; i++) {
            int v = b64((unsigned char)data[i]);
            if (v < 0) continue;
            acc = acc << 6 | (unsigned)v;
            bits += 6;
            if (bits >= 8) { bits -= 8; out[o++] = (char)(acc >> bits & 0xff); }
        }
        out[o] = 0;
        free(vt->clip);
        vt->clip = out;
        vt->clip_len = o;
        vt->clip_new = 1;
        return;
    }
    if (code == 0 || code == 2) {
        snprintf(vt->title, sizeof vt->title, "%s", semi + 1);
    }
}

static void esc(VT *vt, unsigned char c) {
    vt->state = S_GROUND;
    switch (c) {
    case '[': vt->state = S_CSI; vt->nparams = 0; vt->param_started = 0;
              vt->priv = vt->inter = 0; memset(vt->params, 0, sizeof vt->params); break;
    case ']': vt->state = S_OSC; vt->osc_len = 0; break;
    case 'P': case '_': case '^': case 'X': vt->state = S_STR; break;
    case '(': case ')': case '*': case '+': vt->inter = (char)c; vt->state = S_CHARSET; break;
    case '#': vt->state = S_HASH; break;
    case '7': save_cursor(vt, &vt->saved); break;
    case '8': restore_cursor(vt, &vt->saved); break;
    case 'D': linefeed(vt); break;
    case 'E': vt->cx = 0; linefeed(vt); break;
    case 'H': vt->tabs[vt->cx] = 1; break;
    case 'M': reverse_index(vt); break;
    case 'c': full_reset(vt); break;
    case '=': vt->app_keypad = 1; break;
    case '>': vt->app_keypad = 0; break;
    case 'n': vt->gl = 2; break;   /* G2/G3 not modelled: fall back to ASCII */
    default: break;
    }
}

static void control(VT *vt, unsigned char c) {
    switch (c) {
    case 7: vt->bell++; break;
    case 8: if (vt->cx > 0) vt->cx--; vt->wrapnext = 0; break;
    case 9: do vt->cx++; while (vt->cx < vt->cols - 1 && !vt->tabs[vt->cx]);
            vt->cx = MIN(vt->cx, vt->cols - 1); break;
    case 10: case 11: case 12: linefeed(vt); if (vt->on_text) vt->on_text(vt->user, '\n'); break;
    case 13: vt->cx = 0; vt->wrapnext = 0; break;
    case 14: vt->gl = 1; break;
    case 15: vt->gl = 0; break;
    case 24: case 26: vt->state = S_GROUND; break;
    case 27: vt->state = S_ESC; vt->inter = 0; break;
    default: break;
    }
}

static void feed_cp(VT *vt, uint32_t cp) {
    switch (vt->state) {
    case S_GROUND:
        if (cp < 0x20 || cp == 0x7f) control(vt, (unsigned char)cp);
        else put_char(vt, cp);
        return;
    case S_ESC:
        if (cp < 0x20) control(vt, (unsigned char)cp); else esc(vt, (unsigned char)cp);
        return;
    case S_CHARSET: {
        int gfx = (cp == '0');
        if (vt->inter == '(') vt->g0_gfx = gfx;
        else if (vt->inter == ')') vt->g1_gfx = gfx;
        vt->state = S_GROUND;
        return;
    }
    case S_HASH:
        if (cp == '8') {   /* DECALN: fill with E */
            for (int y = 0; y < vt->rows; y++)
                for (int x = 0; x < vt->cols; x++) { Cell c = { 'E', COL_DEFAULT, COL_DEFAULT, 0, 0 }; row_ptr(vt, y)[x] = c; }
        }
        vt->state = S_GROUND;
        return;
    case S_CSI:
        if (cp >= '0' && cp <= '9') {
            if (vt->nparams == 0) vt->nparams = 1;
            int *p = &vt->params[vt->nparams - 1];
            if (*p < 100000) *p = *p * 10 + (int)(cp - '0');
        } else if (cp == ';' || cp == ':') {
            if (vt->nparams == 0) vt->nparams = 1;
            if (vt->nparams < 32) vt->nparams++;
        } else if (cp == '?' || cp == '>' || cp == '=' || cp == '<') {
            vt->priv = (char)cp;
        } else if (cp >= 0x20 && cp <= 0x2f) {
            vt->inter = (char)cp;
        } else if (cp >= 0x40 && cp <= 0x7e) {
            vt->state = S_GROUND;
            csi(vt, (char)cp);
        } else if (cp < 0x20) {
            control(vt, (unsigned char)cp);   /* C0 inside CSI is executed */
            if (cp == 27) vt->state = S_ESC;
        }
        return;
    case S_OSC:
        if (cp == 7) { osc_done(vt); vt->state = S_GROUND; }
        else if (cp == 27) vt->state = S_OSC_ESC;
        else if (vt->osc_len < (int)sizeof vt->osc - 1 && cp < 0x80) vt->osc[vt->osc_len++] = (char)cp;
        return;
    case S_OSC_ESC:
        osc_done(vt);
        vt->state = S_GROUND;
        if (cp != '\\') feed_cp(vt, cp);
        return;
    case S_STR:
        if (cp == 27) vt->state = S_STR_ESC;
        else if (cp == 7) vt->state = S_GROUND;
        return;
    case S_STR_ESC:
        vt->state = (cp == '\\') ? S_GROUND : S_STR;
        return;
    }
}

void vt_feed(VT *vt, const char *buf, size_t len) {
    for (size_t i = 0; i < len; i++) {
        unsigned char b = (unsigned char)buf[i];
        if (vt->u8_left) {
            if ((b & 0xC0) == 0x80) {
                vt->u8_cp = (vt->u8_cp << 6) | (b & 0x3F);
                if (--vt->u8_left == 0) feed_cp(vt, vt->u8_cp);
                continue;
            }
            vt->u8_left = 0;
            feed_cp(vt, 0xFFFD);     /* truncated sequence */
        }
        if (b < 0x80) feed_cp(vt, b);
        else if ((b & 0xE0) == 0xC0) { vt->u8_cp = b & 0x1F; vt->u8_left = 1; }
        else if ((b & 0xF0) == 0xE0) { vt->u8_cp = b & 0x0F; vt->u8_left = 2; }
        else if ((b & 0xF8) == 0xF0) { vt->u8_cp = b & 0x07; vt->u8_left = 3; }
        else feed_cp(vt, 0xFFFD);
    }
}

void vt_feed_str(VT *vt, const char *s) { vt_feed(vt, s, strlen(s)); }
