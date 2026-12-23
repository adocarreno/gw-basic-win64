/* screen.c - the text screen: lines, wrapping, scrolling. Port of SCNDRV.ASM and parts of GIOSCN.ASM
 * and GWSTS.ASM (Copyright (c) Microsoft Corporation, MIT License).
 *
 * A logical line can cover several screen lines. The terminator table says how each screen line ends:
 *   EOL  the logical line ends here          LF     a line feed is stored at column `col`
 *   WRAP it goes on in the next line         NWRAP  same, but the last column is unused
 * Line 25 holds the function keys and never scrolls. The routines that the PC makers had to supply
 * (SCROUT, SCROLL, CLREOL, FKYFMT ...) work on S.ch and S.at; hal_show paints them.
 */
#include "screen.h"
#include "../hal/hal.h"
#include <string.h>

struct screen S;
bool full;

/* ---- supplied by the maker of the PC in the original ---- */
static uint8_t attr(void) { return (uint8_t)((S.fg & 15) | (S.bg & 7) << 4 | (S.fg & 16) << 3); }
static bool on_screen(int x, int y) { return x >= 1 && x <= COLS && y >= 1 && y <= ROWS; }
void scr_raw(int c, uint8_t x, uint8_t y) {     /* SCROUT */
    if (!on_screen(x, y)) return;
    S.ch[y][x] = (uint8_t)c;
    S.at[y][x] = attr();
    if (V.mode) gfx_glyph(c, x, y, S.fg, S.bg);
    S.dirty = true;
}
int scr_in(uint8_t x, uint8_t y) { return on_screen(x, y) ? S.ch[y][x] : ' '; }     /* SCRINP */
static void clreol(uint8_t x, uint8_t y) { for (int i = x ? x : 1; i <= COLS; i++) scr_raw(' ', (uint8_t)i, y); }
void block(pos from, pos to, int cols, int lines) {     /* SCROLL */
    if (!on_screen(from.x, from.y) || !on_screen(to.x, to.y)) return;
    int m = from.x > to.x ? from.x : to.x;
    if (cols > COLS + 1 - m) cols = COLS + 1 - m;
    m = from.y > to.y ? from.y : to.y;
    if (lines > ROWS + 1 - m) lines = ROWS + 1 - m;
    if (cols <= 0) return;
    for (int i = 0; i < lines; i++) {
        int k = to.y > from.y ? lines - 1 - i : i;
        memmove(&S.ch[to.y + k][to.x], &S.ch[from.y + k][from.x], (size_t)cols);
        memmove(&S.at[to.y + k][to.x], &S.at[from.y + k][from.x], (size_t)cols);
    }
    if (V.mode && lines > 0) gfx_block(from, to, cols, lines);
    S.dirty = true;
}
void scr_show(void) {
    if (!full) return;
    int x = S.csrx > S.linlen ? S.linlen : S.csrx;
    int shape = S.editing ? (S.f_inst ? 1 : 2) : S.user_cursor ? 2 : 0;
    if (V.mode) {                   /* the cursor is part of the picture */
        uint8_t c[4];
        gfx_colors(c);
        for (int flip = 2; flip--;) {
            for (int i = shape == 1 ? 0 : 6; shape && i < 8; i++)
                for (int j = 0; j < 8; j++) V.px[S.csry * 8 - 8 + i][x * 8 - 8 + j] ^= (uint8_t)V.max;
            if (flip) hal_picture(&V.px[0][0], V.w, c, &S.ch[1][1], COLS + 1, S.linlen);
        }
    } else hal_show(&S.ch[0][0], &S.at[0][0], COLS + 1, x, S.csry, shape);
    S.dirty = false;
}
void scr_frame(void) {              /* called about 60 times a second */
    static int n;
    if (S.dirty && !(V.mode && ++n % 3)) scr_show();
}

/* ---- function key line ---- */
void key_line(void) {
    if (!S.keysw) { clreol(1, S.lincnt); return; }
    uint8_t x = 1;
    int key = S.fkfirst;
    for (int n = S.linlen / 8; n; n--, key = key % 10 + 1) {
        scr_raw('0' + key % 10, x++, S.lincnt);
        int fg = S.fg, bg = S.bg;
        S.fg = bg; S.bg = fg;
        const uint8_t *t = strtab[key - 1];
        for (int i = 0; i < 6; i++) {
            int c = *t ? *t++ : ' ';
            scr_raw(c == 13 ? 27 : c == 10 ? '<' : c, x++, S.lincnt);
        }
        S.fg = fg; S.bg = bg;
        scr_raw(' ', x++, S.lincnt);
    }
}
void key_line_on(bool on) {
    if (S.keysw == (on ? 255 : 0)) return;
    S.keysw = on ? 255 : 0;
    S.fkfirst = 1;
    key_line();
}

/* ---- terminator table ---- */
term rdt(uint8_t y) {               /* SCNRDT */
    S.cur = y;
    term t = S.lt[y];
    t.type &= 127;
    return t;
}
term rtl(uint8_t y) {               /* SCNRTL: the last column with data */
    term t = rdt(y);
    if (t.type == T_NWRAP) t.col--;
    return t;
}
void wtt(uint8_t col, uint8_t type) {   /* SCNWTT */
    S.lt[S.cur].col = col;
    S.lt[S.cur].type = (uint8_t)((S.lt[S.cur].type & T_MARK) | type);
}

/* ---- size, clear ---- */
void scr_clear(void) {              /* CLRSCN and SCNCLR */
    for (uint8_t y = 1; y < ROWS; y++) clreol(1, y);
    if (S.linlen < COLS) for (uint8_t y = 1; y <= ROWS; y++) for (int x = S.linlen + 1; x <= COLS; x++) S.ch[y][x] = ' ', S.at[y][x] = 0;
    for (int i = 0; i < 256; i++) S.lt[i] = (term){0, T_EOL};
    S.lt[0] = (term){S.linlen, 80};
    S.csrx = S.lft; S.csry = S.top;
    key_line();
}
void scr_size(int width) {          /* SCNSWI */
    S.linlen = (uint8_t)width;
    S.lincnt = ROWS;
    S.top = 1; S.bot = ROWS - 1; S.lft = 1;
    S.fkfirst = 1;
    scr_clear();
}
void scr_break(void) { S.fstlin = 0; S.lstlin = 255; S.f_cret = 255; }
void scr_init(void) {
    memset(&S, 0, sizeof S);
    gfx_mode(0);
    S.cur_start = S.cur_stop = 7;
    scr_break();
    scr_size(80);
}

/* ---- position ---- */
int cur_col(void) { return (S.csrx > S.linlen ? S.linlen : S.csrx) - 1; }
int cur_line(void) { return S.csrx > S.linlen && S.csry < S.lincnt - 1 ? S.csry + 1 : S.csry; }

bool csr_up(uint8_t *y) {
    if (S.bot < *y || *y <= S.top) return true;
    --*y;
    return false;
}
bool csr_down(uint8_t *y) {
    if (*y < S.top || S.bot <= *y) return true;
    ++*y;
    return false;
}
bool csr_adv(pos *p) {
    if (++p->x <= S.linlen) return false;
    p->x--;
    if (csr_down(&p->y)) return true;
    p->x = S.lft;
    return false;
}
bool csr_reg(pos *p) {
    if (--p->x >= S.lft) return false;
    p->x++;
    if (csr_up(&p->y)) return true;
    p->x = S.linlen;
    return false;
}

/* ---- scrolling ---- */
void plinit(pos p) {                /* PLINIT: empty from p to the end of the line */
    rdt(p.y);
    S.lt[p.y] = (term){(uint8_t)(p.x - 1), T_EOL};
    clreol(p.x, p.y);
}
static void moved(uint8_t *line, int top, int bottom, int by) { if (*line >= top && *line <= bottom) *line = (uint8_t)(*line + by); }
static void adjust(int top, int bottom, int by) {   /* TSTSCR: line numbers inside the scroll move along */
    moved(&S.csry, top, bottom, by);
    if (S.csry < S.top) S.csry = S.top;
    if (S.csry > S.bot) S.csry = S.bot;
    moved(&S.fstlin, top, bottom, by);
    moved(&S.lstlin, top, bottom, by);
}
static void scroll_up_to(uint8_t top, uint8_t bottom, uint8_t x) {  /* SCRLU1 */
    if (bottom > top) {
        int n = bottom - top;
        block((pos){S.lft, (uint8_t)(top + 1)}, (pos){S.lft, top}, S.linlen, n);
        adjust(top, bottom, -1);
        S.cur = top;
        for (int i = top; i < bottom; i++) S.lt[i] = S.lt[i + 1];
        S.lt[bottom] = (term){0, T_EOL};
        plinit((pos){S.lft, bottom});
    } else plinit((pos){bottom == top ? S.lft : x, top});
}
void scroll_up(uint8_t y) { scroll_up_to(y, S.bot, S.lft); }
static void scroll_down_by(uint8_t y, int n) {      /* SCRLD1: n lines from y on move down */
    if (n > 0) {
        block((pos){S.lft, y}, (pos){S.lft, (uint8_t)(y + 1)}, S.linlen, n);
        adjust(y + 1, y + n - 1, 1);
        for (int i = y + n - 1; i >= y; i--) S.lt[(uint8_t)(i + 1)] = S.lt[i];
        S.lt[y] = (term){0, T_EOL};
        term t = rtl(S.bot);
        if (is_lf(t)) t.col--;
        wtt(t.col, T_EOL);          /* the last line of the window cannot go on */
    }
    plinit((pos){S.lft, y});
}
void scroll_down_one(uint8_t y) { scroll_down_by(y, 1); }

bool open_line(uint8_t *y) {        /* an empty line after the logical line at *y */
    uint8_t d = *y;
    bool at_bottom = false, past = false;
    while (!is_eol(rdt(d))) {
        if (d == S.bot) { at_bottom = true; break; }
        if (d < S.bot) d++; else d = S.bot;
    }
    if (d == S.bot) at_bottom = true; else past = d > S.bot;
    if (!at_bottom) {
        if (past || *y < S.top) return true;
        if (S.f_edit) scroll_down_by((uint8_t)(*y + 1), S.bot - (*y + 1));
        return false;
    }
    if (S.f_edit) {                 /* the line being edited must not leave the window at the top */
        d = *y;
        do if (csr_up(&d)) return true; while (!is_eol(rdt(d)));
    }
    if (*y >= S.bot) scroll_up_to(S.top, S.bot, S.lft); else scroll_up_to(S.top, *y, S.lft);
    csr_up(y);
    return false;
}

/* ---- room for inserted characters ---- */
bool lf_wrap(uint8_t *y) {          /* LFWRAP: the line feed of *y moves to a new line */
    uint8_t n = (uint8_t)(*y + 1);
    bool no = open_line(&n);
    if (!no) {
        scroll_down_one(n);
        uint8_t keep = S.cur;
        rdt(n);
        wtt(S.lft, T_LF);
        S.cur = keep;
    }
    *y = (uint8_t)(n - 1);
    return no;
}

static int open_part(int n, pos p, uint8_t *over) { /* MVCHLN: n columns at p in one screen line; returns the overflow */
    int len = S.linlen, last = S.lstcol, lost = 0;
    term t = rtl(p.y);
    int end = t.col, stop;          /* stop: BH, the new last column */
    if (end >= p.x) {
        if (p.y == S.lstlin && last < end) end = last;
        lost = end + n > len ? end + n - len : 0;
        for (int i = 0; i < lost; i++) over[i] = (uint8_t)scr_in((uint8_t)(end - lost + 1 + i), p.y);
        int count = (uint8_t)(end - lost - p.x + 1);
        if (count) {
            block(p, (pos){(uint8_t)(p.x + n), p.y}, count, 1);
            stop = p.x + n + count - 1;
        } else stop = p.x;
    } else {
        stop = p.x + n - (is_lf(t) ? 0 : 1);
        if (stop > len) {
            lost = stop - len;
            memset(over, ' ', (size_t)lost);
            stop = len;
        }
    }
    t = rdt(p.y);
    uint8_t type = t.type;
    if (type == T_WRAP || type == T_NWRAP || lost) {
        type = T_WRAP;
        if (stop != len && lost) {
            type = T_NWRAP;
            stop = len;
            scr_raw(' ', (uint8_t)len, p.y);
        }
    }
    if (t.col <= stop) wtt((uint8_t)stop, type);
    if (p.y == S.lstlin && stop > S.lstcol) S.lstcol = (uint8_t)stop;
    return lost;
}
bool open_space(int n, pos *p) {    /* true if the text moved on to another line (the carry of MKRMCH) */
    uint8_t a[256], b[256], *in = a, *out = b, x = p->x;
    int depth = 0;
    term t = rdt(p->y);
    int over = open_part(n, *p, out);
    while (over) {
        bool no = false;
        if (is_eol(t)) no = open_line(&p->y);
        else if (is_lf(t)) { no = lf_wrap(&p->y); if (!no && --over == 0) break; }
        if (no) { term u = rdt(p->y); wtt(u.col, T_EOL); break; }
        if (p->y == S.lstlin) {
            uint8_t first = (uint8_t)(t.col - over - (t.type == T_NWRAP));
            if (first < S.lstcol) { S.lstcol = 0; S.lstlin++; }
        }
        p->y++; p->x = S.lft; depth++;
        uint8_t *u = in; in = out; out = u;
        t = rdt(p->y);
        int next = open_part(over, *p, out);
        for (int i = 0; i < over; i++) scr_raw(in[i], p->x++, p->y);
        over = next;
    }
    p->y = (uint8_t)(p->y - depth);
    p->x = x;
    return depth > 0;
}

/* ---- output of one character ---- */
static term insert_room(pos *p, term t) {   /* MKRMCI */
    if (!S.f_inst) return t;
    open_space(1, p);
    return rdt(p->y);
}
static bool wrap_lf(uint8_t *y) {           /* WRAPLF */
    uint8_t keep = S.cur;
    pos p = {S.linlen, *y};
    bool r = open_space(1, &p);
    S.cur = keep;
    *y = p.y;
    return r;
}
static pos place(pos p) {                   /* CHWRAP: where the character goes; moves the cursor behind it */
    uint8_t len = S.linlen, at = p.x;       /* at: AH, the column it will occupy */
    term t = rdt(p.y);
    bool done = false;                      /* the terminator is already right */
    if (at <= len) {
        t = insert_room(&p, t);
        if (is_lf(t)) {
            if (at < len) {
                if (t.col <= at + 1) wtt((uint8_t)(at + 1), t.type);
                done = true;
            } else if (!wrap_lf(&p.y)) done = true;
        } else if (t.type == T_NWRAP && at >= len) t.type = T_WRAP;
    } else {
        bool no = false;
        if (is_eol(t)) {
            no = open_line(&p.y);
            if (!no) t = rdt(p.y);
        } else if (is_lf(t)) {
            wrap_lf(&p.y);
            wtt(len, T_NWRAP);
        }
        if (no) { at = len; p.x = at; }
        else {
            wtt(len, T_WRAP);
            if (p.y == S.lstlin) { S.lstlin++; S.lstcol = 0; }
            p.y++;
            t = rdt(p.y);
            p.x = at = S.lft;
            t = insert_room(&p, t);
            if (is_lf(t)) {
                if (t.col <= at + 1) wtt((uint8_t)(at + 1), t.type);
                t.col = (uint8_t)(at + 1);
            }
        }
    }
    if (!done && t.col <= at) { rdt(p.y); wtt(at, t.type); }
    if (p.y == S.lstlin && at >= S.lstcol) S.lstcol = at;
    if (p.y == S.fstlin && p.x < S.fstcol) S.fstcol = p.x;
    S.csry = p.y;
    S.csrx = (uint8_t)(at + 1);
    if (S.csrx > len && !is_eol(rdt(p.y))) { S.csry++; S.csrx = S.lft; }
    return p;
}

enum { IGNORE = -1, FUNC = 0x100 };
static int map(int c) {                     /* EDTMAP and PRTMAP: a glyph or a control function */
    if (c >= 0xFF00) return FUNC | (c & 255);
    if (S.f_edit) return c == 127 || (c < 32 && c != 27) ? FUNC | c : c;
    return c == 7 || (c >= 9 && c <= 13) || (c >= 28 && c < 32) || c == 255 ? FUNC | c : c;
}
static void out(int c) {                    /* SCNOUT */
    pos p = {S.csrx, S.csry};
    c = map(c);
    if (c & FUNC) {
        c &= 255;
        if (c == 127) c = 32;               /* DEL */
        if (c == 255) { rdt(p.y); S.lt[p.y].type |= T_MARK; }   /* not user input: prints as a blank */
        else {
            if (c > 32) return;
            p = control(c, p);
            S.csry = p.y; S.csrx = p.x;
            S.f_cret = (uint8_t)(c - 13);
            S.dirty = true;
            return;
        }
    }
    p = place(p);
    scr_raw(c, p.x, p.y);
    S.f_cret = 255;
}
void scr_putc(int c) {
    if (S.twobyt) { c |= S.twobyt << 8; S.twobyt = 0; }
    else if (S.f_edit && c == 255) { S.twobyt = 255; return; }
    bool cr = S.lstchr == 13;
    S.lstchr = (uint8_t)c;
    if (cr && (c & 255) == 10) return;      /* CR always brings its own LF */
    out(c);
    if ((c & 255) == 13) out(10);
}
