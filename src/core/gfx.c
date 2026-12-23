/* gfx.c - SCREEN 1 and 2, PSET, POINT, LINE, CIRCLE, PAINT, GET, PUT, DRAW. Port of GENGRP.ASM, ADVGRP.ASM and
 * parts of GWSTS.ASM (Copyright (c) Microsoft Corporation, MIT License).
 *
 * Coordinates and deltas are 16-bit registers in the original and wrap; `word` keeps that. The first section holds
 * the routines that the PC makers had to write: here a color graphics adapter with one byte per pixel.
 */
#include "screen.h"
#include "../hal/hal.h"
#include <string.h>

typedef uint16_t word;
struct gfx V;
static word cx, cy;                         /* the point being worked on, "C" in the original */
static uint8_t attr;                        /* color for setc */
static uint8_t font[256][8];

/* ---- supplied by the maker of the PC in the original ---- */
void gfx_mode(int mode) {                   /* 0 text, 1 320 x 200 with 4 colors, 2 640 x 200 with 2 */
    static bool have_font;
    V.mode = mode;
    V.w = mode == 1 ? 320 : mode ? 640 : 0;
    V.h = mode ? 200 : 0;
    V.max = mode == 1 ? 3 : 1;
    V.bits = mode == 1 ? 2 : mode ? 1 : 0;
    memset(V.px, 0, sizeof V.px);
    S.fg = mode ? V.max : 7;
    S.bg = 0;
    V.back = 0; V.palette = 1; V.bright = true;
    if (mode && !have_font) { hal_font(font); have_font = true; }
    gfx_center();
    attr = mode ? V.max : 0;
}
void gfx_colors(uint8_t c[4]) {             /* as IBM PC colors 0..15 */
    int i = V.bright ? 8 : 0, p = V.palette ? 3 : 2;
    c[0] = V.mode == 1 ? V.back : 0;
    c[1] = V.mode == 1 ? (uint8_t)(p | i) : 15;
    c[2] = (uint8_t)((p + 2) | i);
    c[3] = (uint8_t)((p + 4) | i);
}
void gfx_glyph(int c, int x, int y, int fg, int bg) {   /* a character in cell x, y from 1 */
    if (x * 8 > V.w) return;
    for (int i = 0; i < 8; i++)
        for (int j = 0; j < 8; j++) V.px[y * 8 - 8 + i][x * 8 - 8 + j] = (uint8_t)((font[c & 255][i] & 128 >> j ? fg : bg) & V.max);
}
void gfx_block(pos from, pos to, int cols, int lines) {
    int w = cols * 8, max = V.w - 8 * (from.x > to.x ? from.x : to.x) + 8;
    if (w > max) w = max;
    if (w <= 0) return;
    for (int i = 0; i < lines * 8; i++) {
        int k = to.y > from.y ? lines * 8 - 1 - i : i;
        memmove(&V.px[to.y * 8 - 8 + k][to.x * 8 - 8], &V.px[from.y * 8 - 8 + k][from.x * 8 - 8], (size_t)w);
    }
}
static bool scale(word *x, word *y) {       /* SCALXY: clip to the screen; true if it was inside */
    int16_t a = (int16_t)*x, b = (int16_t)*y;
    int i = a < 0 ? 0 : a >= V.w ? V.w - 1 : a, j = b < 0 ? 0 : b >= V.h ? V.h - 1 : b;
    *x = (word)i; *y = (word)j;
    return i == a && j == b && V.mode;
}
static void map(word x, word y) { cx = x; cy = y; }                     /* MAPXYC */
static uint8_t *at(void) { static uint8_t none; return cx < V.w && cy < V.h ? &V.px[cy][cx] : &none; }
static void setc(void) { *at() = attr; }
static bool setatr(int a) { if (a > V.max) return false; attr = (uint8_t)a; return true; }

/* PAINT: go right over up to *skip border points, then fill to the next one. Returns the number filled; `from` is
 * where that began, *fresh whether any of it had another color. The point ends up behind the last one filled. */
static word from_x, from_y;                 /* CSAVEA, CSAVEM */
static uint8_t border;
static word scan_right(word *skip, bool *fresh) {
    word n = 0;
    *fresh = false;
    while (cx < V.w && *at() == border) {
        cx++;
        if (--*skip == 0) return 0;
    }
    if (cx >= V.w) { *skip = 0; return 0; }
    from_x = cx; from_y = cy;
    for (; cx < V.w && *at() != border; cx++, n++) if (*at() != attr) { *at() = attr; *fresh = true; }
    return n;
}
static word scan_left(bool *fresh) {        /* fill what is left of the point, which ends up on the last one filled */
    word n = 0;
    *fresh = false;
    while (cx && V.px[cy][cx - 1] != border) {
        cx--; n++;
        if (*at() != attr) { *at() = attr; *fresh = true; }
    }
    return n;
}

/* ---- coordinates and attributes ---- */
static word grpacx, grpacy, gxpos, gypos;   /* the last point referenced; the second point of a pair */
static uint8_t atrbyt, drwscl, drwang;

void gfx_center(void) {                     /* GRPINI */
    grpacx = (word)(V.w / 2);
    grpacy = (word)(V.h / 2);
}
void gfx_reset(void) {                      /* GRPRST */
    drwscl = drwang = 0;
    gfx_center();
    setatr(S.fg & V.max);
}
static word getin2(scan *s) { frmevl(s); return (word)frcint(); }

static void scand(scan *s, bool same) {     /* [STEP](x,y); same: as if it were STEP(0,0) */
    word x = 0, y = 0;
    bool step = same;
    if (!same) {
        step = rd8(s->p) == tSTEP;
        if (step) chrget(s);
        synchr(s, '(');
        x = getin2(s);
        synchr(s, ',');
        y = getin2(s);
        synchr(s, ')');
    }
    gxpos = grpacx = (word)(x + (step ? grpacx : 0));
    gypos = grpacy = (word)(y + (step ? grpacy : 0));
}
static void scan1(scan *s) {
    if (rd8(s->p) == '@') chrget(s);
    scand(s, rd8(s->p) == tMINU);
}
static void set_atr_or_fail(int a) {
    if (!V.mode || !setatr(a)) fcerr();
    atrbyt = (uint8_t)a;
}
static void atrent(scan *s, int a) {        /* [,[attribute]]; a: the default */
    s->p--;
    chrget(s);
    if (!s->end) {
        synchr(s, ',');
        if (s->c != ',') a = getbyt(s);
    }
    set_atr_or_fail(a);
    chrgt2(s);
}

/* ---- points and lines ---- */
void st_pset(scan *s, bool preset) {
    scand(s, false);
    atrent(s, preset ? 0 : S.fg & V.max);
    word x = gxpos, y = gypos;
    if (scale(&x, &y)) { map(x, y); setc(); S.dirty = true; }
}
void fn_point(scan *s) {
    word keep[] = {grpacx, grpacy, gxpos, gypos};
    chrget(s);
    scand(s, false);
    word x = gxpos, y = gypos;
    set_i(scale(&x, &y) ? V.px[y][x] : -1);
    grpacx = keep[0]; grpacy = keep[1]; gxpos = keep[2]; gypos = keep[3];
}

static void swap(word *a, word *b) { word t = *a; *a = *b; *b = t; }
static void line(word x, word y) {          /* DOGRPH: from x, y to gxpos, gypos */
    scale(&x, &y);
    scale(&gxpos, &gypos);
    if (gypos < y) { swap(&x, &gxpos); swap(&y, &gypos); }
    int dy = gypos - y, dx = gxpos - x, right = dx < 0 ? -1 : 1;
    if (dx < 0) dx = -dx;
    int major = dy >= dx ? dy : dx, minor = dy >= dx ? dx : dy, sum = major / 2;
    map(x, y);
    for (int n = major + 1; n; n--) {
        setc();
        if ((sum += minor) >= major) {
            sum -= major;
            if (dy >= dx) cx = (word)(cx + right); else cy++;
        }
        if (dy >= dx) cy++; else cx = (word)(cx + right);
    }
    S.dirty = true;
}
void st_gline(scan *s) {                    /* LINE [(x1,y1)]-(x2,y2)[,[attribute][,B[F]]] */
    scan1(s);
    word x = grpacx, y = grpacy;
    synchr(s, tMINU);
    scand(s, false);
    atrent(s, S.fg & V.max);
    if (s->end) { line(x, y); return; }
    synchr(s, ',');
    synchr(s, 'B');
    word x2 = grpacx, y2 = grpacy;
    if (s->end) {
        const word E[4][4] = {{x, y2, x2, y2}, {x, y, x2, y}, {x2, y, x2, y2}, {x, y, x, y2}};
        for (int i = 0; i < 4; i++) { gxpos = E[i][2]; gypos = E[i][3]; line(E[i][0], E[i][1]); }
        return;
    }
    synchr(s, 'F');
    scale(&x, &y);
    scale(&x2, &y2);
    if (x2 < x) swap(&x, &x2);
    if (y2 < y) swap(&y, &y2);
    for (; y <= y2; y++) memset(&V.px[y][x], attr, (size_t)(x2 - x + 1));
    S.dirty = true;
}

/* ---- PAINT (x,y)[,[fill][,border]] ----
 * Runs of points still to be looked at wait in a queue in free memory: address 2, mask 1, direction 1, length 2.
 * In place of address and mask stand x and y. */
static word quelen, psnlen;
static bptr queinp, queout;
enum { UP = 192, DOWN = 64 };

static void queue_init(void) {
    if ((word)(G.fretop - G.strend) < 1000) garba2();
    quelen = (word)(G.fretop - G.strend);
    if (quelen < 12) omerr();
    psnlen = 0;
    queinp = queout = G.strend;
}
static bptr queue_wrap(bptr p) { return p + 6 >= G.fretop ? G.strend : p; }
static void put_run(word x, word y, int dir, word n) {
    psnlen += 6;
    if (psnlen >= quelen) omerr();
    bptr p = queue_wrap(queinp);
    wr16(p, x); wr8((bptr)(p + 2), y); wr8((bptr)(p + 3), (unsigned)dir); wr16((bptr)(p + 4), n);
    queinp = (bptr)(p + 6);
}
static word skpcnt, movcnt;
static bool lfprog, rtprog;
static bool right(word skip) {              /* SCANR1 */
    movcnt = scan_right(&skip, &rtprog);
    skpcnt = skip;
    return movcnt != 0;
}
static word left(void) {                    /* SCANL1: from where the scan to the right began */
    word x = cx, y = cy;
    map(from_x, from_y);
    from_x = x; from_y = y;
    return scan_left(&lfprog);
}
void st_paint(scan *s) {
    queue_init();
    scan1(s);
    word x = gxpos, y = gypos;
    atrent(s, S.fg & V.max);
    int b = atrbyt;
    if (!s->end) { synchr(s, ','); b = getbyt(s); }
    if (b > V.max) fcerr();
    border = (uint8_t)b;
    if (!scale(&x, &y)) fcerr();
    map(x, y);
    S.dirty = true;
    if (!right(1)) return;
    word n = movcnt;
    n = (word)(n + left());
    put_run(cx, cy, DOWN, n);
    int dir = UP;
    for (bool first = true; ; first = false) {
        if (!first) {
            check_break();
next:
            if (!psnlen) return;
            psnlen -= 6;
            bptr p = queue_wrap(queout);
            map(rd16(p), rd8((bptr)(p + 2)));
            dir = rd8((bptr)(p + 3));
            n = rd16((bptr)(p + 4));
            queout = (bptr)(p + 6);
        }
        if (dir & 128) { if (!cy) goto next; cy--; }
        else { if (cy == V.h - 1) goto next; cy++; }
        if (!right(n)) goto next;
        n = left();
        if (lfprog && (int16_t)(n - 2) >= 0) put_run(cx, cy, ~dir & 255, n);    /* overhang to the left */
        n = (word)(n + movcnt);
        if (lfprog || rtprog) put_run(cx, cy, dir, n);
        map(from_x, from_y);
        while ((n = (word)(skpcnt - movcnt)) != 0) {
            if (skpcnt < movcnt) {
                n = (word)(movcnt - skpcnt - 2);
                if ((int16_t)n < 0) break;                      /* overhang to the right */
                n++;
                cx = (word)(cx - n);
                put_run(cx, cy, ~dir & 255, n);
                break;
            }
            if (!right(n)) break;
            if (rtprog) put_run(from_x, from_y, dir, movcnt);
        }
    }
}

/* ---- CIRCLE (x,y),r[,[attribute][,[start][,[end][,aspect]]]] ---- */
static word aspect;                         /* times 256 */
static uint8_t clinef;                      /* bit 0: line from the center to the start, bit 7: to the end */
static bool cplotf, csclxy;                 /* draw outside of start..end; scale x, not y */
static word cstcnt, cencnt, cnpnts, cpcnt, cpcnt8, cxoff, cyoff;

static void screen_aspect(word *y_by_x, word *x_by_y) {     /* GTASPC */
    *y_by_x = V.mode == 1 ? 213 : 107;
    *x_by_y = V.mode == 1 ? 307 : 614;
}
static word mul256(int a, word b) { return (word)(((uint32_t)a * b + 128) >> 8); }
static word scale_by(word a, word v) {      /* SCALEY */
    if (a & 255) return mul256(a & 255, v);
    return a ? v : 0;
}
static word angle(scan *s, uint8_t bit, word def) {     /* CGTCNT: an angle as a number of points */
    s->p--;
    chrget(s);
    if (s->end) return def;
    synchr(s, ',');
    if (s->c == ',') return def;
    frmevl(s);
    frcsng();
    if (G.dfac[7] && G.dfac[6] & 128) { G.dfac[6] &= 127; clinef |= bit; }
    f_fmuls(0x7E22F983);                    /* 1 / 2 pi */
    if (f_fcomp(0x81000000) > 0) fcerr();
    uint32_t part = fac_s();
    set_i((int16_t)(word)(cnpnts * 8));
    frcsng();
    f_fmuls(part);
    return (word)frcint();
}
static void cplot4(word *xp, word *yp) {   /* four quarter turns; ends on the last */
    word x = *xp, y = *yp;
    for (int i = 0; ; i++) {
        word n = (word)(cpcnt + cpcnt8);
        cpcnt8 = (word)(cpcnt8 + 2 * cnpnts);
        bool to_center = false, plot;
        if (cstcnt == n) { plot = true; to_center = clinef & 1; }
        else if (cstcnt > n) plot = cplotf;
        else if (cencnt == n) { plot = true; to_center = clinef & 128; }
        else plot = cencnt > n ? !cplotf : cplotf;
        word px = (word)(grpacx + x), py = (word)(grpacy + y);
        if (to_center) { gxpos = grpacx; gypos = grpacy; line(px, py); }
        else if (plot && scale(&px, &py)) { map(px, py); setc(); }
        if (i == 3) break;
        word t = x;
        x = (word)-cxoff; cxoff = t;
        t = y;
        y = (word)-cyoff; cyoff = t;
    }
    *xp = x; *yp = y;
}
static void cplot8(word x, word y) {
    cpcnt = y;
    cpcnt8 = 0;
    word sy = scale_by(aspect, y), sx = scale_by(aspect, x), y0, x0;
    cxoff = csclxy ? sy : y;  y0 = csclxy ? y : sy;
    x0 = csclxy ? sx : x;     cyoff = csclxy ? x : sx;
    y0 = (word)-y0;
    cplot4(&x0, &y0);
    /* the other four octants run backwards */
    cpcnt8 = cnpnts;
    cpcnt = (word)(cnpnts - cpcnt);
    cxoff = (word)-cxoff;
    y0 = (word)-y0;
    cplot4(&x0, &y0);
}
void st_circle(scan *s) {
    scan1(s);
    synchr(s, ',');
    word r = getin2(s);
    set_i((int16_t)r);
    frcsng();
    f_fmuls(0x803504F3);                    /* half the square root of 2 */
    cnpnts = (word)frcint();
    clinef = 0;
    csclxy = false;
    atrent(s, S.fg & V.max);
    word start = angle(s, 1, 0), end = angle(s, 128, 65535);
    cplotf = end < start;
    if (cplotf) { swap(&start, &end); clinef = (uint8_t)(clinef << 7 | clinef >> 7); }
    cstcnt = start; cencnt = end;
    s->p--;
    chrget(s);
    if (s->end) {
        word inverse;
        screen_aspect(&aspect, &inverse);
    } else {
        synchr(s, ',');
        frmevl(s);
        frcsng();
        if (f_fcomp(0x81000000) > 0) { csclxy = true; f_fdivs(0x81000000); }
        G.dfac[7] = (uint8_t)(G.dfac[7] + 8);
        aspect = (word)frcint();
    }
    S.dirty = true;
    word x = (word)(r * 2), y = 0, sum = 0;
    for (;; y++) {
        if (!(y & 1)) {
            cplot8((word)((word)(x + 1) >> 1), (word)((word)(y + 1) >> 1));
            if (y >= x) return;
        }
        sum = (word)(sum + 1 + 2 * y);
        if (!(sum & 0x8000)) { sum = (word)(sum - (2 * x - 1)); x--; }
    }
}

/* ---- GET (x1,y1)-(x2,y2),array   PUT (x,y),array[,action] ---- */
static void on_screen(word x, word y) { if (!scale(&x, &y)) fcerr(); }

void st_ggetput(scan *s, bool put) {
    if (!V.mode) fcerr();
    scan1(s);
    on_screen(gxpos, gypos);
    word x = gxpos, y = gypos, w = 0, h = 0, end;
    if (!put) {
        synchr(s, tMINU);
        scand(s, false);
        on_screen(gxpos, gypos);
        if (gxpos < x) swap(&x, &gxpos);
        if (gypos < y) swap(&y, &gypos);
        w = (word)(gxpos - x + 1);
        h = (word)(gypos - y + 1);
    }
    synchr(s, ',');
    bptr a = array_data(s, &end);
    if (!a) fcerr();
    if (!put) {
        unsigned bits = (unsigned)w * V.bits, row = (bits + 7) / 8, last = a + 4 + row * h;
        if (last > end || last > 65535) fcerr();
        wr16(a, bits);
        wr16((bptr)(a + 2), h);
        for (a += 4; h; h--, y++)
            for (unsigned i = 0; i < row; i++) {
                int b = 0;
                for (int k = 0, n = 8 / V.bits; k < n; k++) {
                    unsigned c = i * (unsigned)n + (unsigned)k;
                    b = b << V.bits | (c < w ? V.px[y][x + c] : 0);
                }
                wr8(a++, (unsigned)b);
            }
        return;
    }
    int action = tXOR;
    s->p--;
    chrget(s);
    if (!s->end) {
        synchr(s, ',');
        action = s->c;
        if (action != tOR && action != tAND && action != tPRESET && action != tPSET && action != tXOR) return;     /* a syntax error, unless at the end */
        chrget(s);
    }
    unsigned bits = rd16(a), row = (bits + 7) / 8;
    w = (word)(bits / (unsigned)V.bits);
    h = rd16((bptr)(a + 2));
    unsigned x2 = x + (word)(w - 1u), y2 = y + (word)(h - 1u);
    if (x2 > 65535 || y2 > 65535) fcerr();
    on_screen((word)x2, (word)y2);
    for (a += 4; h; h--, y++, a = (bptr)(a + row))
        for (unsigned c = 0; c < w; c++) {
            unsigned n = 8u / (unsigned)V.bits, v = rd8((bptr)(a + c / n)) >> (8 - (int)(c % n + 1) * V.bits) & V.max;
            uint8_t *p = &V.px[y][x + c];
            *p = (uint8_t)(action == tOR ? *p | v : action == tAND ? *p & v : action == tXOR ? *p ^ v : action == tPSET ? v : ~v & V.max);
        }
    S.dirty = true;
}

/* ---- DRAW ---- */
enum { NO_PLOT = 128, NO_MOVE = 64 };
static uint8_t drwflg;

static word draw_scale(word v) {            /* DSCLDE */
    if (!drwscl) return v;
    v = (word)(v * drwscl);
    if (!(v & 0x8000)) return v >> 2;
    return (word)(((word)(v - 1) >> 2 | 0xC000) + 1);
}
static word gosc(int a, word v) {           /* GOSCAL: signed */
    return v & 0x8000 ? (word)-mul256(a, (word)-v) : mul256(a, v);
}
static void draw_to(word x, word y) {       /* DRWABS */
    if (!(drwflg & NO_PLOT)) {
        word a = x, b = y;
        scale(&a, &b);
        gxpos = grpacx; gypos = grpacy;
        line(a, b);
    }
    if (!(drwflg & NO_MOVE)) { grpacx = x; grpacy = y; }
    drwflg = 0;
}
static void draw_by(word x, word y) {       /* DOMOVR */
    y = draw_scale(y);
    x = draw_scale(x);
    if (drwang & 1) {                       /* a quarter turn, on points that are not square */
        word yx, xy;
        screen_aspect(&yx, &xy);
        word nx = (word)(y * (xy >> 8) + gosc(xy & 255, y)), ny = gosc(yx & 255, x);
        x = nx;
        y = (word)-ny;
    }
    if (drwang & 2) { x = (word)-x; y = (word)-y; }
    draw_to((word)(grpacx + x), (word)(grpacy + y));
}
static void draw_command(int c, word n, bool given) {
    word m = (word)-n;
    switch (c) {
    case 'U': draw_by(0, m); break;
    case 'D': draw_by(0, n); break;
    case 'L': draw_by(m, 0); break;
    case 'R': draw_by(n, 0); break;
    case 'E': draw_by(n, m); break;
    case 'F': draw_by(n, n); break;
    case 'G': draw_by(m, n); break;
    case 'H': draw_by(m, m); break;
    case 'M': {
        int sign = mcl_need();
        mcl_back();
        word x = mcl_number();
        if (mcl_need() != ',') fcerr();
        word y = mcl_number();
        if (sign == '+' || sign == '-') draw_by(x, y); else draw_to(x, y);
        break;
    }
    case 'B': drwflg |= NO_PLOT; break;
    case 'N': drwflg |= NO_MOVE; break;
    case 'A': if (!given || (n & 255) > 3) fcerr(); drwang = (uint8_t)n; break;
    case 'S': if (!given || n > 255) fcerr(); drwscl = (uint8_t)n; break;
    case 'C': if (!given) fcerr(); set_atr_or_fail(n & 255); break;
    }
}
void st_draw(scan *s) {
    if (!V.mode) fcerr();
    drwflg = 0;
    macro(s, "U\1D\1L\1R\1M\0E\1F\1G\1H\1A\1B\0N\0C\1S\1", 14, draw_command);
}
