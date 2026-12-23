/* chain.c - CHAIN and COMMON. Port of FIVEO.ASM (Copyright (c) Microsoft Corporation, MIT License).
 *
 * The variables to keep are squeezed together, moved up under string space while the next program loads, and moved
 * back behind it. String space itself stays where it is.
 */
#include "gw.h"
#include <string.h>

static uint8_t marks[8192];             /* one bit per address: variables named in COMMON */
static uint16_t to_line;
static bptr simple_size, old_fretop;
static uint8_t base[2];                 /* OPTION BASE */

static void common(scan *s) {           /* one COMMON statement, at the word after it */
    while (!s->end) {
        bptr a = common_var(s);
        if (a) marks[a >> 3] |= (uint8_t)(1 << (a & 7));
        chrgt2(s);
        if (s->end) return;
        if (s->c == '(') {              /* A() or, as in the compiler, A(number of dimensions) */
            scan t = *s;
            chrget(&t);
            if (t.c == ')') *s = t;
            else {
                eval(s);
                if (G.valtyp == T_STR) fcerr();
                chrgt2(s);
            }
            synchr(s, ')');
            if (s->end) return;
        }
        synchr(s, ',');
        if (s->end) snerr();
    }
}
static void find_common(void) {
    uint16_t line = G.curlin;
    for (bptr l = G.txttab; rd16(l); l = rd16(l)) {
        G.curlin = rd16((bptr)(l + 2));
        scan s = {.p = (bptr)(l + 3)};
        do {
            chrget(&s);
            if (s.c == 0) break;
            if (s.c == ':') continue;
            if (s.c == 0xFE && rd8((bptr)(s.p + 1)) == xCOMMON) {
                s.p++;
                chrget(&s);
                common(&s);
            } else {
                chrget(&s);
                data_skip(&s);
            }
            s.p--;
            chrget(&s);
        } while (s.c == ':');
    }
    G.curlin = line;
}
static bptr entry_end(bptr p, bool array) {
    int t = rd8(p);
    p = (bptr)(p + 4 + rd8((bptr)(p + 3)));
    return (bptr)(array ? p + 2 + rd16(p) : p + t);
}
static void squeeze(void) {             /* remove everything that is not marked */
    bptr to = G.vartab, arrays = G.arytab;
    for (bptr p = G.vartab, next; p < G.strend; p = next) {
        if (p == arrays) G.arytab = to;
        next = entry_end(p, p >= arrays);
        if (!(marks[p >> 3] >> (p & 7) & 1)) continue;
        memmove(G.mem + to, G.mem + p, (size_t)(next - p));
        to = (bptr)(to + (next - p));
    }
    if (arrays == G.strend) G.arytab = to;
    G.strend = to;
}
static void keep_string(bptr d) {       /* literals would disappear with the program */
    bptr a = rd16((bptr)(d + 1));
    if (!rd8(d) || a > G.vartab || a <= G.txttab) return;
    strcpy_heap(d);
    memcpy(G.mem + d, G.mem + A_DSCTMP, STRSIZ);
}

void st_chain(scan *s) {                /* CHAIN [MERGE] name$[,[line][,ALL][,DELETE from-to]] */
    char name[262];
    bool merge = s->c == tMERGE, all = false;
    bptr from = 0, to = 0;
    if (merge) chrget(s);
    base[0] = G.optval; base[1] = G.optflg;
    read_program(s, name);
    to_line = 0;
    if (!s->end) {
        synchr(s, ',');
        if (s->c != ',') { to_line = frmqnt(s); chrgt2(s); }
        if (!s->end) {
            synchr(s, ',');
            if (s->c != tDELETE) {
                synchr(s, 'A'); synchr(s, 'L'); synchr(s, 'L');
                all = true;
                if (!s->end) { synchr(s, ','); if (s->c != tDELETE) snerr(); }
            }
            if (s->c == tDELETE) {
                uint16_t a, b;
                bptr last;
                chrget(s);
                scnlin(s, &a, &b);
                deptr();
                fndlin(a, &from, &to);
                if (!fndlin(b, &last, &to) || from >= to) fcerr();
            }
        }
    }
    if (!all) {
        memset(marks, 0, sizeof marks);
        find_common();
        squeeze();
    }
    for (bptr p = G.vartab; p < G.arytab; p = entry_end(p, false))
        if (rd8(p) == T_STR) keep_string((bptr)(p + 4 + rd8((bptr)(p + 3))));
    for (bptr p = G.arytab; p < G.strend; p = entry_end(p, true)) {
        if (rd8(p) != T_STR) continue;
        bptr q = (bptr)(p + 4 + rd8((bptr)(p + 3)));
        for (q = (bptr)(q + 3 + 2 * rd8((bptr)(q + 2))); q < entry_end(p, true); q += STRSIZ) keep_string(q);
    }
    garba2();
    simple_size = (bptr)(G.arytab - G.vartab);
    old_fretop = G.fretop;
    bptr size = (bptr)(G.strend - G.vartab);
    memmove(G.mem + (bptr)(G.fretop - size), G.mem + G.vartab, size + 1u);
    G.fretop = (bptr)(G.fretop - size - 1);
    G.chnflg = true;
    if (to) {
        del(from, to);
        linker();
    }
    G.mrgflg = merge;
    if (!merge) G.nlonly = true;
    if (!start_program(merge)) leave(J_MAIN);
    s->p = chain_return();
}
void chain_abort(void) {
    /* FRETOP stays below the moved variables, as in the original, until strings are next collected */
    G.chnflg = G.mrgflg = false;
}
bptr chain_return(void) {               /* the new program is there: put the variables behind it */
    G.optval = base[0]; G.optflg = base[1];
    G.chnflg = G.mrgflg = G.nlonly = false;
    bptr size = (bptr)(old_fretop - G.fretop - 1);
    memmove(G.mem + G.vartab, G.mem + G.fretop + 1, size + 1u);
    G.arytab = (bptr)(G.vartab + simple_size);
    G.strend = (bptr)(G.vartab + size);
    G.fretop = old_fretop;
    G.datptr = (bptr)(G.txttab - 1);
    if (!to_line) return (bptr)(G.txttab - 1);
    bptr at, next;
    if (!fndlin(to_line, &at, &next)) error(ERRUS);
    return (bptr)(at - 1);
}
