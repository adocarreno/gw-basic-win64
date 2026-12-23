/* fmt.c - numbers to and from text.
 * Port of $FIN, $FOUT, $PUFOT and helpers from MATH1.ASM / MATH2.ASM
 * (Copyright (c) Microsoft Corporation, MIT License).
 *
 * The formatter keeps the original's register names (bx, ch, cl): the digit
 * writer foted() counts down ch to the decimal point and cl to the next comma.
 */
#include "gw.h"

void f_addhalf(void);

static bptr bx;
static int8_t ch, cl;

/* ---- text to number ---- */
static int cur, isdig;
static void next(bptr *p) {         /* CHRGET on plain text: skips blanks */
    do { cur = rd8(++*p); } while (cur == ' ' || cur == 9 || cur == 10);
    isdig = cur >= '0' && cur <= '9';
}

static void fidig(int d) {
    if (G.valtyp == T_INT) {
        int v = fac_i();
        if ((uint16_t)v < 3277) {
            int r = v * 10 + d;
            if (r < 32768) { set_i(r); return; }
        }
        f_float(v);
        goto single;
    }
    if (G.valtyp == T_SNG) {
        if (f_fcomp(0x94742400u) < 0) goto single;     /* < 1E6: still exact */
        frcdbl();
    }
    f_mul10();
    set_arg(fac_d());
    f_float(d);
    frcdbl();
    f_faddd();
    return;
single:
    f_mul10();
    uint32_t x = fac_s();
    f_float(d);
    f_fadds(x);
}

static void fine(int neg, int dx, int di) {
    if (neg) dx = -dx;
    dx -= di;
    if (dx < -32768) set_s(0);
    else if (dx) f_mdpten(dx);
}

static bptr conerr(bptr p, int code) {  /* INPUT and READ report bad constants themselves */
    if (!G.flgscn) error(code);
    if (code == ERROV) { outs("Overflow"); crdo(); }
    G.flgovc++;
    return p;
}
bptr octcns(bptr p) {               /* p is at '&' */
    unsigned v = 0;
    next(&p);
    if (makupl(cur) == 'H') {       /* no blanks inside; a fifth digit is an overflow */
        for (int n = 5; n; n--) {
            int c = makupl(rd8(++p)), d;
            if (c >= '0' && c <= '9') d = c - '0';
            else if (c >= 'A' && c <= 'F') d = c - 'A' + 10;
            else { set_i((int)v); return p; }
            v = (v << 4 | (unsigned)d) & 0xFFFF;
        }
        return conerr(p, ERROV);
    }
    if (makupl(cur) != 'O') p--;
    for (;;) {
        next(&p);
        if (!isdig) break;
        if (cur > '7') return conerr(p, ERRSN);
        if (v & 0xE000) return conerr(p, ERROV);
        v = v << 3 | (unsigned)(cur - '0');
    }
    set_i((int)v);
    return p;
}

bptr fin(bptr p, bool dbl) {
    G.flgovc = 1;
    int di = 0, dx = 0;
    bool point = false, xneg = false;
    set_s(0);
    G.valtyp = dbl ? T_DBL : T_INT;
    if (dbl) set_d(0);
    int c = rd8(p);
    if (c == '&') { p = octcns(p); G.ovcstr = G.flgovc; G.flgovc = 0; return p; }
    bool neg = c == '-';
    if (!neg && c != '+') p--;
    for (;;) {
        next(&p);
        if (isdig) { if (point) di++; fidig(cur - '0'); continue; }
        if (cur == '.' && !point) {
            point = true;
            if (G.valtyp == T_INT) f_float(fac_i());
            continue;
        }
        break;
    }
    switch (cur) {
    case 'E': case 'e': {
        bptr q = p;
        next(&q);
        int u = cur & 0xDF;
        if (u == 'L' || u == 'Q') break;            /* ELSE, EQV */
        if (G.valtyp != T_DBL) frcsng();
        goto exponent;
    }
    case 'D': case 'd':
        frcdbl();
    exponent:
        next(&p);
        if (!isdig) {
            if (cur == '-') xneg = true;
            else if (cur != '+') break;
            next(&p);
        }
        while (isdig) {
            dx = dx < 3276 ? dx * 10 + cur - '0' : 32767;
            next(&p);
        }
        break;
    case '%': p++; break;
    case '#': frcdbl(); p++; break;
    case '!': frcsng(); p++; break;
    }
    fine(xneg, dx, di);
    if (neg) {
        f_neg();
        if (G.valtyp == T_SNG && f_fcomp(0x90800000u) == 0) set_i(-32768);
    }
    G.ovcstr = G.flgovc;            /* INPUT looks here: 1 means no trouble */
    G.flgovc = 0;
    return p;
}

/* ---- digits ---- */
static void put(int c) { wr8(bx++, (unsigned)c); }
static void savecx(void) { G.fmtch = (uint8_t)ch; G.fmtcl = (uint8_t)cl; }
static void foted(void) {
    if (--ch == 0) { G.dpadr = bx; put('.'); ch = cl = 0; }
    else if (--cl == 0) { put(','); cl = 3; }
    savecx();
}
static bool fotan(void) {
    if (--ch < 0) {
        G.dpadr = bx;
        put('.');
        do put('0'); while (++ch);
        cl = 0;
        savecx();
        return true;
    }
    if (ch == 0) { G.dpadr = bx; put('.'); cl = 0; savecx(); return true; }
    if (--cl == 0) { put(','); cl = 3; savecx(); return false; }
    savecx();
    return false;
}
static void digits(uint64_t v, uint64_t unit) {
    for (; unit; unit /= 10) {
        foted();
        put('0' + (int)(v / unit));
        v %= unit;
    }
    foted();
    wr8(bx, 0);
}
static void fotci(void) { digits((uint16_t)fac_i(), 10000); }
static void fotcv(void) {           /* 7 or 16 digits of the rounded FAC */
    if (G.valtyp == T_DBL) {
        uint64_t x = fac_d();
        f_dint();
        bool same = f_dcomp(x) == 0;
        set_d(x);
        if (!same) f_addhalf();
        int sh = 0270 - G.dfac[7];
        uint64_t m = (fac_d() & 0xFFFFFFFFFFFFFFull) | 0x80000000000000ull;
        digits(G.dfac[7] == 0 || sh > 63 ? 0 : m >> sh, 1000000000000000ull);
    } else {
        uint32_t x = fac_s();
        f_int();
        bool same = f_fcomp(x) == 0;
        set_s(x);
        if (!same) f_addhalf();
        digits((uint32_t)f_qint(), 1000000);
    }
}
static void fotz(int8_t n) { while (n) { put('0'); n--; } }
static void fotzc(int8_t n) { for (;;) { put('0'); if (--n == 0) return; foted(); } }

/* decimal exponent estimate for each binary exponent ($FOTB) */
static const int8_t FOTB[256] = {
    38, 38, 38, 38, 38, 38, 38, 38, 38, 38, 38, 38, 38, 38, 38, 38, 38, 38, 38, 38, 38, 38, 38, 38, 38, 37, 37, 37, 36, 36, 36, 35,
    35, 35, 34, 34, 34, 34, 33, 33, 33, 32, 32, 32, 31, 31, 31, 31, 30, 30, 30, 29, 29, 29, 29, 28, 28, 28, 27, 27, 27, 26, 26, 26,
    25, 25, 25, 25, 24, 24, 24, 23, 23, 23, 23, 22, 22, 22, 22, 21, 21, 21, 20, 20, 20, 19, 19, 19, 19, 18, 18, 18, 17, 17, 17, 16,
    16, 16, 16, 15, 15, 15, 14, 14, 14, 13, 13, 13, 13, 12, 12, 12, 11, 11, 11, 10, 10, 10, 10, 9, 9, 9, 8, 8, 8, 7, 7, 7,
    6, 6, 6, 6, 5, 5, 5, 4, 4, 4, 3, 3, 3, 3, 2, 2, 2, 1, 1, 1, 0, 0, 0, 0, -1, -1, -1, -2, -2, -2, -3, -3,
    -3, -3, -4, -4, -4, -5, -5, -5, -6, -6, -6, -6, -7, -7, -7, -8, -8, -8, -9, -9, -9, -9, -10, -10, -10, -11, -11, -11, -12, -12, -12, -12,
    -13, -13, -13, -14, -14, -14, -15, -15, -15, -15, -16, -16, -16, -17, -17, -17, -18, -18, -18, -18, -19, -19, -19, -20, -20, -20, -21, -21, -21, -21, -22, -22,
    -22, -23, -23, -23, -24, -24, -24, -25, -25, -25, -25, -26, -26, -26, -27, -27, -27, -28, -28, -28, -28, -29, -29, -29, -30, -30, -30, -31, -31, -31, -31, -32};
static const uint8_t HIDBL[8] = {0375, 0377, 03, 0277, 0311, 033, 016, 0266};

static int8_t fotnv(void) {         /* scale FAC to 7 (16) digits; returns the exponent */
    int e = 0, t;
    while ((t = FOTB[G.dfac[7]]) != 0) { e -= t; f_mdpten(t); }
    if (f_fcomp(0x94742400u) < 0) { f_mul10(); e--; }
    if (G.valtyp == T_DBL) {
        uint64_t p9 = 0;
        for (int i = 7; i >= 0; i--) p9 = p9 << 8 | DP00[9][i];
        set_arg(p9);
        f_fmuld();
        e -= 9;
        if (f_vcompm(HIDBL) > 0) { f_div10(); e++; }
    }
    return (int8_t)e;
}

static void putexp(int8_t e) {
    put(G.valtyp == T_SNG ? 'E' : 'D');
    put(e < 0 ? '-' : '+');
    int v = e < 0 ? -e : e;
    put('0' + v / 10);
    put('0' + v % 10);
}

static uint64_t getv(void) { return G.valtyp == T_DBL ? fac_d() : fac_s(); }
static void setv(uint64_t v) { if (G.valtyp == T_DBL) set_d(v); else set_s((uint32_t)v); }
static int sigd(int n) {            /* add trailing zeros of the integer value to n */
    uint64_t keep = getv();
    if (G.dfac[7] < (G.valtyp == T_DBL ? 0270 : 0230)) { f_addhalf(); f_vint(); }
    for (;;) {
        uint64_t z1 = getv();
        f_div10(); f_vint();
        uint64_t z = getv();
        f_mul10();
        int c = G.valtyp == T_DBL ? f_dcomp(z1) : f_fcomp((uint32_t)z1);
        if (c) break;
        n++;
        setv(z);
    }
    setv(keep);
    return n;
}

static void fofmt(void) {
    bool dbl = G.valtyp == T_DBL;
    int8_t n = dbl ? 17 : 8;
    bptr start = bx;
    int8_t al = fotnv();
    ch = n;
    if (al <= 0) {
        if (al + (dbl ? 16 : 7) < 0) {
            int sig = sigd(n);
            if (al + sig <= 0) goto expform;
            ch = (int8_t)(ch + al + 1);
            al = 2;
        } else {
            al = (int8_t)(al + n);
            if ((uint8_t)(n + 1) < (uint8_t)al) ch = 3;
            else { ch = (int8_t)(al + 1); al = 2; }
        }
    } else {
expform:
        al = (int8_t)(al + n);
        ch = 3;
    }
    al = (int8_t)(al - 2);
    bx = start;
    cl = 0;
    if (fotan()) put('0'); else wr8(bx, '0');
    fotcv();
    do bx--; while (rd8(bx) == '0');
    if (rd8(bx) != '.') bx++;
    if (al) putexp(al);
    wr8(bx, 0);
}

static bptr fotzs(int *sign) {      /* suppress leading zeros, place sign and '$' */
    bptr b = A_FBUFF + 1;
    int s = rd8(b), fill = ' ', al = G.fmtal;
    if (al & 32) {
        if (s == ' ' && !(al & 4)) s = '*';
        fill = '*';
    }
    for (;;) {
        wr8(b, (unsigned)fill);
        next(&b);
        if (cur == ',' || cur == '0') continue;
        break;
    }
    if (cur == 0 || cur == ':' || cur == '.' || cur == 'e' || cur == 'D') wr8(--b, '0');
    if (al & 16) wr8(--b, '$');
    if (al & 4) { *sign = s; return b; }
    wr8(--b, (unsigned)s);
    *sign = 0;
    return b;
}

static bool signs(void) {           /* start the buffer; false if FAC is zero */
    bx = A_FBUFF + 1;
    wr8(bx, ' ');
    int s = f_sign();
    if (s < 0) { wr8(bx, '-'); f_neg(); }
    bx++;
    wr8(bx, '0');
    return s != 0;
}

bptr fout(void) {
    if (!signs()) { wr8((bptr)(bx + 1), 0); return A_FBUFF + 1; }
    if (G.valtyp == T_INT) {
        int s;
        G.fmtal = G.fmtah = 0;
        ch = 7; cl = 0;
        savecx();
        fotci();
        return fotzs(&s);
    }
    fofmt();
    return A_FBUFF + 1;
}

/* ---- PRINT USING ---- */
static bptr pufxe(void) {           /* final sign, then check the field width */
    int s;
    bptr end = bx;
    fotzs(&s);
    if (G.fmtal & 4) wr8(end++, (unsigned)s);
    wr8(end, 0);
    bptr b = A_FBUFF + 1;
    for (;;) {
        if ((bptr)(G.dpadr - b) == G.fmtch) return b;
        int c = rd8(b);
        if (c == ' ' || c == '*') { b++; continue; }
        bptr mark = (bptr)(b - 1), p = mark;
        int st[8], n = 0;
        for (;;) {                  /* try to drop a zero before the point */
            next(&p);
            if (cur != '-' && cur != '+' && cur != '$') break;
            if (n < 8) st[n++] = cur;
        }
        if (cur == '0') {
            p++;
            next(&p);
            if (isdig) {
                p--;
                while (n) wr8(--p, (unsigned)st[--n]);
                b = p;
                continue;
            }
        }
        wr8(mark, '%');
        return mark;
    }
}

static bptr puiz(int8_t al) {
    int8_t h = (int8_t)G.fmtch, l = al;
    if (al == 0) bx--;
    if (--al >= 0) { fotz(al); wr8(bx, 0); }
    G.fmtch = (uint8_t)h; G.fmtcl = (uint8_t)l;
    return pufxe();
}

static bptr pufe(void) {            /* exponential format */
    int8_t nd = G.valtyp == T_DBL ? 16 : 7, e = 0;
    bptr b = bx;
    bool zero = f_sign() == 0;
    if (!zero) e = fotnv();
    int8_t fh = (int8_t)G.fmtch, fl = (int8_t)G.fmtcl;
    bool lead = fh != 0 && !(G.fmtal & 4);      /* one position is for the sign */
    int8_t d = (int8_t)(fh + (fl ? fl - 1 : 0) - (lead ? 1 : 0) - nd);
    int8_t t = 0;
    if (d < 0) {
        for (int i = d; i; i++) f_div10();
        f_addhalf();
        f_vint();
        t = d;
        int k = (G.valtyp == T_DBL ? 16 : 7) + d;
        if (k < 0) k = 0;
        if (f_vcompm(DP00[k]) >= 0) { e++; f_div10(); }
    }
    ch = (int8_t)(fh - t + 1 - (lead ? 1 : 0));
    cl = 0;
    G.fmtch = (uint8_t)ch;
    bx = b;
    fotcv();
    if (d > 0) { fotzc(d); foted(); }
    G.fmtch = (uint8_t)fh; G.fmtcl = (uint8_t)fl;
    if (fl == 0) {
        if (rd8((bptr)(bx - 1)) == '.') bx--;
        G.dpadr = bx;
    }
    if (!zero) e = (int8_t)(e + nd - fh + (lead ? 1 : 0));
    putexp(e);
    wr8(bx, 0);
    return pufxe();
}

static void dpcom(int8_t dl) {
    int8_t al = (int8_t)(ch + dl - cl + 1);
    ch = al;
    do al = (int8_t)(al - 3); while (al > 0);
    cl = (G.fmtal & 64) ? (int8_t)(al + 3) : 0;
}

static bptr puf(void) {
    if (f_vcompm(DP00[16]) >= 0) {
        bptr b = fout();
        wr8(--b, '%');
        return b;
    }
    bptr b = bx;
    int8_t nd = G.valtyp == T_DBL ? 16 : 7, dl = 0;
    int8_t fh = (int8_t)G.fmtch, fl = (int8_t)G.fmtcl;
    if (f_sign()) dl = fotnv();
    bx = b;
    ch = nd;
    if (dl >= 0) {
        int8_t z = (int8_t)(dl + ch - fh);
        if (z < 0) fotz((int8_t)-z);
        cl = 0;
        dpcom(dl);
        fotcv();
        if (dl) { fotzc(dl); foted(); }
        G.fmtch = (uint8_t)fh; G.fmtcl = (uint8_t)fl;
        return puiz(fl);
    }
    int8_t dh = fl ? (int8_t)(fl - 1) : 0;
    cl = (int8_t)(dh + dl);
    if (cl < 0) { for (int i = cl; i; i++) f_div10(); } else cl = 0;
    if ((int8_t)(dl - cl + ch) < 0) {
        fotz(fh);
        G.dpadr = bx;
        put('.');
        fotz((int8_t)(dh - ch));
        ch = cl = 0;
    } else {
        int8_t z = (int8_t)(fh - ch - dl + cl);
        if (z >= 0) fotz(z);
        dpcom(dl);
    }
    fotcv();
    G.fmtch = (uint8_t)fh; G.fmtcl = (uint8_t)fl;
    if (fl == 0) bx = G.dpadr;
    else if ((int8_t)(fl + dl - 1) >= 0) fotz((int8_t)(fl + dl - 1));
    return pufxe();
}

bptr pufout(int al, int nh, int nl) {
    G.fmtal = (uint8_t)al;
    G.fmtah = (al & 64) ? 3 : 0;
    G.fmtch = (uint8_t)nh; G.fmtcl = (uint8_t)nl;
    signs();
    if (al & 8 && rd8(A_FBUFF + 1) == ' ') wr8(A_FBUFF + 1, '+');
    if (G.valtyp != T_INT) return (al & 1) ? pufe() : puf();
    if (al & 1) { f_float(fac_i()); return pufe(); }
    int8_t z = (int8_t)(nh - 5);
    if (z >= 0) fotz(z);
    ch = 6; cl = (int8_t)G.fmtah;
    fotci();
    G.fmtch = (uint8_t)nh; G.fmtcl = (uint8_t)nl;
    return puiz((int8_t)nl);
}

static bptr radix(uint16_t v, int bits, int n) {
    bptr p = A_FBUFF;
    for (int i = n - 1; i >= 0; i--) wr8(p++, (unsigned)"0123456789ABCDEF"[v >> bits * i & ((1 << bits) - 1)]);
    wr8(p, 0);
    p = A_FBUFF;
    while (--n && rd8(p) == '0') p++;
    return p;
}
bptr fout_oct(uint16_t v) { return radix(v, 3, 6); }
bptr fout_hex(uint16_t v) { return radix(v, 4, 4); }
