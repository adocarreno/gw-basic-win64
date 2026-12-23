/* strings.c - string space, temporaries and string functions.
 * Port of BISTRS.ASM (Copyright (c) Microsoft Corporation, MIT License).
 * A descriptor is length (1) and address (2). FAC holds the address of a descriptor.
 */
#include "gw.h"
#include <string.h>

void chkstr(void) { if (G.valtyp != T_STR) tmerr(); }

bptr getspa(int len) {
    for (int pass = 0;; pass++) {
        if (G.fretop - len >= G.strend) { G.fretop = (bptr)(G.fretop - len); return (bptr)(G.fretop + 1); }
        if (pass) error(ERRSO);
        garba2();
    }
}
bptr stradd(int len, bptr adr) { wr8(A_DSCTMP, (unsigned)len); wr16(A_DSCTMP + 1, adr); return A_DSCTMP; }
static void puttmp(bptr d) {
    bptr t = G.temppt;
    set_str(t);
    memmove(G.mem + t, G.mem + d, STRSIZ);
    if (t + STRSIZ == A_DSCTMP + 3) error(ERRST);
    G.temppt = (bptr)(t + STRSIZ);
}
void putnew(void) { puttmp(A_DSCTMP); }

void fretms(bptr d) { if (d == G.temppt - STRSIZ) G.temppt = d; }
bptr fretm2(bptr d) {               /* free a temporary, and its text if it is the lowest */
    if (d != G.temppt - STRSIZ) return d;
    G.temppt = d;
    if (rd16((bptr)(d + 1)) == (bptr)(G.fretop + 1)) G.fretop = (bptr)(G.fretop + rd8(d));
    return d;
}
bptr frefac(void) { return fretm2(fac_str()); }
bptr frestr(void) { chkstr(); return frefac(); }

bptr strcpy_heap(bptr d) {
    int len = rd8(d);
    bptr a = getspa(len);
    memmove(G.mem + a, G.mem + rd16((bptr)(d + 1)), (size_t)len);
    return stradd(len, a);
}

bptr strlt2(bptr p, int t1, int t2) {
    int len = 0, c;
    bptr start = (bptr)(p + 1);
    while (c = rd8(++p), c && c != t1 && c != t2) len++;
    if (c == '"') { scan s = {.p = p}; chrget(&s); p = s.p; }
    if (t2 == ',') while (len && rd8((bptr)(start + len - 1)) == ' ') len--;
    stradd(len & 255, start);
    putnew();
    return p;
}
bptr strlti(bptr p) { return strlt2(p, '"', '"'); }
void strlit(bptr p) { strlti((bptr)(p - 1)); }

void strprt(void) {
    bptr d = frefac();
    int len = rd8(d);
    for (bptr a = rd16((bptr)(d + 1)); len; len--) outdo(rd8(a++));
}

int strcmp_top(bptr d1) {           /* FAC compared with the string at d1 */
    bptr r = frestr();
    int n2 = rd8(r); bptr a2 = rd16((bptr)(r + 1));
    fretm2(d1);
    int n1 = rd8(d1); bptr a1 = rd16((bptr)(d1 + 1));
    for (;; n1--, n2--) {
        if (!n1 && !n2) return 0;
        if (!n2) return -1;
        if (!n1) return 1;
        int x = rd8(a1++), y = rd8(a2++);
        if (x != y) return x < y ? 1 : -1;
    }
}

void cat(void (*ev)(scan *), scan *s) {
    bptr l = fac_str();
    G.sp -= 6;
    ev(s);
    G.sp += 6;
    chkstr();
    bptr r = fac_str();
    int n = rd8(l) + rd8(r);
    if (n > 255) error(ERRLS);
    bptr a = getspa(n);
    fretm2(r);
    fretm2(l);
    int k = rd8(l);
    memmove(G.mem + a, G.mem + rd16((bptr)(l + 1)), (size_t)k);
    memmove(G.mem + (bptr)(a + k), G.mem + rd16((bptr)(r + 1)), rd8(r));
    stradd(n, a);
    putnew();
}

static void sngflt(int v) { set_i(v & 255); }
static void fill(int n, int c) {
    bptr a = getspa(n);
    memset(G.mem + a, c, (size_t)n);
    stradd(n, a);
    putnew();
}
static int asc(void) {
    bptr d = frestr();
    if (!rd8(d)) fcerr();
    return rd8(rd16((bptr)(d + 1)));
}
static void substr(bptr d, int from, int n) {   /* the source is freed after the copy */
    int len = rd8(d);
    if (len < n) { n = len; from = 0; }
    bptr a = getspa(n);
    memmove(G.mem + a, G.mem + (bptr)(rd16((bptr)(d + 1)) + from), (size_t)n);
    stradd(n, a);
    fretm2(d);
    putnew();
}
void left_of(bptr d, int n) { substr(d, 0, n); }

static int midrst(scan *s) {        /* optional third argument of MID$ */
    int n = 255;
    if (rd8(s->p) != ')') { synchr(s, ','); n = getbyt(s); }
    synchr(s, ')');
    return n;
}

void str_function(int f, scan *s) { /* the argument is in FAC; LEFT$ RIGHT$ MID$ parse the rest */
    bptr d;
    switch (f) {
    case fLEFT: case fRIGHT: case fMID: {
        synchr(s, ',');
        chkstr();
        d = fac_str();
        G.sp -= 6;
        int n = getbyt(s);
        if (f == fMID) {
            if (n == 0) fcerr();
            int m = midrst(s), len = rd8(d);
            if (n - 1 >= len) m = 0;
            else if (len - (n - 1) < m) m = len - (n - 1);
            substr(d, m ? n - 1 : 0, m);
        } else {
            synchr(s, ')');
            substr(d, f == fLEFT ? 0 : rd8(d) - n, n);
        }
        G.sp += 6;
        return;
    }
    case fLEN: d = frestr(); sngflt(rd8(d)); return;
    case fASC: sngflt(asc()); return;
    case fSTR: case fOCT: case fHEX: {
        bptr t = f == fSTR ? fout() : f == fOCT ? fout_oct(frqint()) : fout_hex(frqint());
        strlit(t);
        strcpy_heap(frefac());
        putnew();
        return;
    }
    case fCHR: {
        bptr a = getspa(1);
        stradd(1, a);
        int c = conint();
        wr8(a, (unsigned)c);
        stradd(1, a);
        putnew();
        return;
    }
    case fSPACE: fill(conint(), ' '); return;
    case fVAL: {
        d = frestr();
        int n = rd8(d);
        if (!n) { sngflt(0); return; }
        bptr a = rd16((bptr)(d + 1)), e = (bptr)(a + n);
        int c = rd8(e);
        wr8(e, 0);
        scan v = {.p = a};
        chrgt2(&v);
        fin(v.p, true);
        wr8(e, (unsigned)c);
        return;
    }
    }
}

void fn_string(scan *s) {           /* STRING$( */
    chrget(s);
    synchr(s, '(');
    int n = getbyt(s);
    synchr(s, ',');
    G.sp -= 2;
    frmevl(s);
    G.sp += 2;
    synchr(s, ')');
    fill(n, G.valtyp == T_STR ? asc() : conint());
}

void fn_instr(scan *s) {
    chrget(s);
    synchr(s, '(');
    frmevl(s);
    int start = 1;
    if (G.valtyp != T_STR) {
        start = conint();
        if (!start) fcerr();
        synchr(s, ',');
        frmevl(s);
        chkstr();
    }
    synchr(s, ',');
    bptr x = fac_str();
    G.sp -= 4;
    frmevl(s);
    G.sp += 4;
    synchr(s, ')');
    bptr y = frestr();
    fretm2(x);
    int nx = rd8(x), ny = rd8(y), r = 0;
    if (start - 1 < nx) {
        const uint8_t *px = G.mem + rd16((bptr)(x + 1)), *py = G.mem + rd16((bptr)(y + 1));
        if (!ny) r = start;
        else for (int i = start - 1; i + ny <= nx; i++) if (!memcmp(px + i, py, (size_t)ny)) { r = i + 1; break; }
    }
    sngflt(r);
}

bool in_heap(bptr a) { return a >= G.strend; }

void fn_mid_assign(scan *s) {       /* MID$(v$,n[,m]) = x$ */
    synchr(s, '(');
    bptr v = ptrget(s);
    chkstr();
    bptr a = rd16((bptr)(v + 1));
    if (a > G.txttab && a <= G.strend) {    /* still points into the program: copy it first */
        strcpy_heap(v);
        memcpy(G.mem + v, G.mem + A_DSCTMP, STRSIZ);
    }
    synchr(s, ',');
    int n = getbyt(s);
    if (!n) fcerr();
    int m = midrst(s);
    frmeql(s);
    bptr x = frestr();
    if (!m) return;
    int len = rd8(v);
    if (len < n) fcerr();
    if (len - n + 1 < m) m = len - n + 1;
    if (rd8(x) < m) m = rd8(x);
    bptr to = (bptr)(rd16((bptr)(v + 1)) + n - 1), from = rd16((bptr)(x + 1));
    while (m--) wr8(to++, rd8(from++));
}

void copy_result(void) {            /* a function result must not live in a parameter */
    strcpy_heap(fac_str());
    putnew();
}
