/* console.c - LOCATE, COLOR, CLS, SCREEN, WIDTH, CSRLIN. Port of parts of GWSTS.ASM
 * (Copyright (c) Microsoft Corporation, MIT License).
 */
#include "screen.h"

enum { FOUND, OMITTED, END };               /* a value; only a comma; the end of the statement */
struct param { int v, sep; bool last; };    /* sep: what ended it */

static int param(scan *s, struct param *a) {    /* SCNINT */
    s->p--;
    chrget(s);
    *a = (struct param){0, s->c, s->end};
    if (s->end) return END;
    if (s->c == ',') { s->p++; return OMITTED; }
    a->v = getbyt(s);
    s->p--;
    chrget(s);
    a->sep = s->c; a->last = s->end;
    if (s->end) return FOUND;
    if (s->c != ',' && s->c != ')') fcerr();
    s->p++;
    return FOUND;
}
static void at_end(scan *s) { s->p--; chrget(s); if (!s->end) snerr(); }

struct list { int n; int v[8]; bool given[8]; };
static struct list params(scan *s) {        /* GTPRMS */
    struct list l = {0};
    struct param a;
    for (;;) {
        int r = param(s, &a);
        if (r == END) return l;
        if (l.n < 8) { l.v[l.n] = a.v; l.given[l.n] = r == FOUND; }
        l.n++;
        if (r == FOUND && a.last) return l;
    }
}

void st_cls(scan *s) {
    struct param a;
    param(s, &a);
    at_end(s);
    if (a.v > 2) fcerr();
    scr_clear();
    gfx_center();
}
void st_locate(scan *s) {
    struct param y, x, cur, start, stop;
    if (param(s, &y) != FOUND) y.v = cur_line();
    if (!y.v || y.v + (S.keysw ? 1 : 0) > S.lincnt) fcerr();
    if (param(s, &x) != FOUND) x.v = cur_col() + 1;
    if (!x.v || x.v > S.linlen) fcerr();
    int has_cur = param(s, &cur), has_start = param(s, &start), has_stop = param(s, &stop);
    at_end(s);
    if (cur.v > 1 || start.v > 31 || stop.v > 31) fcerr();
    if (has_cur == FOUND) S.user_cursor = cur.v != 0;
    if (has_start == FOUND) S.cur_start = S.cur_stop = (uint8_t)start.v;
    if (has_stop == FOUND) S.cur_stop = (uint8_t)stop.v;
    S.csry = (uint8_t)y.v;
    S.csrx = (uint8_t)x.v;
    S.dirty = true;
}
static void set_width(int w) {              /* graphics: the mode that has this many columns */
    if (V.mode && w != S.linlen) gfx_mode(w == 40 ? 1 : 2);
    scr_size(w);
}
void st_width(scan *s) {
    if (s->c == '#') { file_width(s); return; }
    if (s->c == tLPRINT) {
        chrget(s);
        int w = getbyt(s);
        if (!w) fcerr();
        printer_width(w);
        return;
    }
    if (s->c != ',') {                      /* a device name? */
        scan t = *s;
        frmevl(&t);
        if (G.valtyp == T_STR) {
            bptr d = frestr(), a = rd16((bptr)(d + 1));
            int dev = parse_device((const char *)G.mem + a, rd8(d));
            *s = t;
            synchr(s, ',');
            int w = getbyt(s);
            if (!w) fcerr();
            device_width(dev, w);
            if (is_screen(dev) && (w == 40 || w == 80)) set_width(w);
            return;
        }
    }
    struct param w, h;
    if (param(s, &w) != FOUND) w.v = S.linlen;
    if (param(s, &h) != FOUND) h.v = S.lincnt;
    at_end(s);
    if (w.v == S.linlen && h.v == S.lincnt) return;
    if ((w.v != 40 && w.v != 80) || h.v != ROWS) fcerr();
    set_width(w.v);
}
void st_color(scan *s) {                    /* COLOR [foreground][,[background][,border]] */
    struct list l = params(s);
    if (V.mode) {                           /* COLOR [background][,palette], SCREEN 1 only */
        if (V.mode == 2 || !l.n || l.n > 2) fcerr();
        if (l.given[0]) { V.back = l.v[0] & 15; V.bright = l.v[0] & 16; }
        if (l.given[1]) V.palette = l.v[1] & 1;
        S.dirty = true;
        return;
    }
    if (!l.n || l.n > 3 || l.v[0] > 31 || l.v[1] > 15 || l.v[2] > 15) fcerr();
    if (l.given[0]) S.fg = l.v[0];
    if (l.given[1]) S.bg = l.v[1] & 7;
}
void st_screen(scan *s) {                   /* SCREEN [mode][,[burst][,[active page][,visible page]]] */
    static int burst;
    struct list l = params(s);
    if (!l.n || l.n > 4 || l.v[0] > 2 || l.v[2] || l.v[3]) fcerr();
    if (l.given[0] && l.v[0] != V.mode) {
        burst = l.v[1] != 0;
        gfx_mode(l.v[0]);
        scr_size(V.mode ? V.w / 8 : S.linlen);
        return;
    }
    if (!l.given[1] || (l.v[1] != 0) == burst) return;
    burst = l.v[1] != 0;
    gfx_mode(V.mode);
    scr_clear();
}
void fn_screen(scan *s) {                   /* SCREEN(line,column[,what]) */
    struct param y, x, z = {0};
    chrget(s);
    synchr(s, '(');
    if (param(s, &y) != FOUND || !y.v || y.v > S.lincnt) fcerr();
    if (param(s, &x) != FOUND || !x.v || x.v > S.linlen) fcerr();
    if (x.sep != ')' && (param(s, &z) != FOUND || z.sep != ')')) fcerr();
    set_i(z.v ? S.at[y.v][x.v] : S.ch[y.v][x.v]);
    s->p--;
    chrget(s);
}
void fn_csrlin(scan *s) { set_i(cur_line()); chrget(s); }
