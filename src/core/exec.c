/* exec.c - main loop, statement execution, program editing.
 * Port of GWMAIN.ASM, NEXT86.ASM, FIVEO.ASM, BIMISC.ASM, GWLIST.ASM (DELETE)
 * (Copyright (c) Microsoft Corporation, MIT License).
 *
 * Frames in G.mem, lowest address first:
 *   FOR   (20): junk, FOR, variable 2, text after NEXT 2, sign, type flag, step 4, limit 4, line 2, text 2
 *   GOSUB  (8): junk, GOSUB, event 2, line 2, text 2
 *   WHILE  (8): WHILE, WHILE, text of WEND 2, text of WHILE 2, line 2
 */
#include "screen.h"
#include "../hal/hal.h"
#include <string.h>

struct machine G;

_Noreturn void leave(int why) { longjmp(G.restart, why); }
_Noreturn void error(int code) {
    G.errcode = code;
    G.errlin = G.curlin;
    if (G.curlin != DIRECT) G.dot = G.curlin;
    leave(J_ERROR);
}
_Noreturn void snerr(void) { error(ERRSN); }
_Noreturn void fcerr(void) { error(ERRFC); }
_Noreturn void tmerr(void) { error(ERRTM); }

void prochk(void) { if (G.proflg) fcerr(); }
void prodir(void) { if (G.curlin == DIRECT) prochk(); }
void eoschk(scan *s) { chrgt2(s); if (!s->end) snerr(); }

/* ---- lines ---- */
bool fndlin(uint16_t line, bptr *at, bptr *next) {
    bptr p = G.txttab;
    for (;;) {
        *at = p;
        *next = rd16(p);
        if (!*next) return false;
        uint16_t n = rd16((bptr)(p + 2));
        if (n == line) return true;
        if (n > line) return false;
        p = *next;
    }
}
static bptr find_line(uint16_t line) {
    bptr at, next;
    if (!fndlin(line, &at, &next)) error(ERRUS);
    return at;
}

/* rebuild the links; returns the address of the final zero link */
static bptr chead(bptr p) {
    while (rd16(p)) {
        bptr q = (bptr)(p + 4);
        for (int c; (c = rd8(q)) != 0;) {
            if (c >= OCTCON && c < 32) {
                scan s = {.p = q};
                chrgt2(&s);
                q = G.contxt;
            } else q++;
        }
        wr16(p, (bptr)(q + 1));
        p = (bptr)(q + 1);
    }
    return p;
}
void linker(void) { chead(G.txttab); }
bptr relink(void) { return chead(G.txttab); }

uint16_t linget(scan *s) {          /* a line number constant, or digits; 0 if there is none */
    s->p--;
    chrget(s);
    if (s->c == LINCON || s->c == PTRCON) {
        uint16_t v = (uint16_t)(G.conlo[0] | G.conlo[1] << 8);
        uint8_t kind = (uint8_t)s->c;
        chrget(s);
        G.consav = s->c >= 0 && s->p == A_NUMCON ? G.consav : kind;
        return v;
    }
    G.consav = 0;                   /* so any other constant now reads as the end of the statement */
    s->p--;
    chrget(s);
    unsigned v = 0;
    while (s->digit && v <= 6552) {
        v = v * 10 + (unsigned)(s->c - '0');
        chrget(s);
    }
    return (uint16_t)v;
}
uint16_t linspc(scan *s) {
    if (rd8(s->p) == '.') { uint16_t d = G.dot; chrget(s); return d; }
    return linget(s);
}

void scnlin(scan *s, uint16_t *from, uint16_t *to) {    /* [from][-[to]] */
    *from = 0; *to = 65530;
    if (s->end || s->c == ',') return;
    *from = linspc(s);
    if (s->end || s->c == ',') { *to = *from; return; }
    synchr(s, tMINU);
    if (s->end || s->c == ',') return;
    *to = linspc(s);
    if (!s->end && s->c != ',') snerr();
}

/* ---- line number constants <-> pointers ---- */
static void patch(int kind, unsigned v) {   /* rewrite the constant that ends at contxt */
    wr8((bptr)(G.contxt - 3), (unsigned)kind);
    wr16((bptr)(G.contxt - 2), v);
}
static void scnpgm(bool to_ptr) {
    G.ptrflg = to_ptr;
    for (bptr l = G.txttab; rd16(l); l = rd16(l)) {
        uint16_t line = rd16((bptr)(l + 2));
        scan s = {.p = (bptr)(l + 3)};
        chrget(&s);
        while (s.c) {
            if (to_ptr && s.c == tERROR) {      /* ON ERROR GOTO 0 is not a reference */
                chrget(&s);
                if (s.c != tGOTO) continue;
                chrget(&s);
                if (s.c != LINCON) continue;
                if (!(G.conlo[0] | G.conlo[1])) { chrget(&s); continue; }
            }
            if (s.c == (to_ptr ? LINCON : PTRCON) && s.p == A_NUMCON) {
                uint16_t v = (uint16_t)(G.conlo[0] | G.conlo[1] << 8);
                if (to_ptr) {
                    bptr at, next, cont = G.contxt;
                    if (fndlin(v, &at, &next)) patch(PTRCON, (bptr)(at - 1));
                    else {
                        crdonz();
                        outs("Undefined line ");
                        linprt(v);
                        inprt(line);
                        crdo();
                        G.contxt = cont;
                    }
                } else patch(LINCON, rd16((bptr)(v + 3)));
            }
            chrget(&s);
        }
    }
}
void deptr(void) { if (G.ptrflg) scnpgm(false); }

/* ---- clearing ---- */
static void stkini(void) {
    G.sp = G.topmem;
    push16(0);
    G.savstk = G.sp;
}
static void stkerr(void) {          /* what every error resets */
    G.temppt = A_TEMPST;
    G.flgovc = 0;
    finprt();
    wr16(A_PRMLEN, 0); wr16(A_PRMLN2, 0); wr16(A_PRMSTK, 0);
    G.funact = 0; G.nofuns = 0;
}
static void clearc(void) {
    ev_reset();
    gfx_reset();
    sound_reset();
    G.optval = G.optflg = 0;
    memset(G.deftbl, T_SNG, 26);
    G.rndx[0] = 0122; G.rndx[1] = 0307; G.rndx[2] = 0117;
    G.oneflg = 0; G.onelin = 0; G.oldtxt = 0; G.errlin = 0;
    if (!G.chnflg) G.fretop = G.memsiz;
    G.datptr = (bptr)(G.txttab - 1);
    G.arytab = G.strend = G.vartab;
    if (!G.mrgflg) cls_all();
    stkini();
    stkerr();
}
void runc(void) { clearc(); }
void scrtch(void) {
    G.trcflg = G.proflg = G.autflg = G.ptrflg = 0;
    wr16(G.txttab, 0);
    G.vartab = (bptr)(G.txttab + 2);
    runc();
}

/* ---- skipping text ---- */
static int skip_ifs;
static void skip(scan *s, int stop) {   /* to `stop` or the end of the line, not inside quotes */
    int other = 0;
    s->p--;
    for (;;) {
        chrget(s);
        if (s->c == 0 || s->c == stop) { s->end = true; return; }
        bool constant = s->p == A_NUMCON;
        if (s->c == '"') { int t = stop; stop = other; other = t; }
        else if (s->c == 0xFF) s->p++;
        else if (s->c == tIF && !constant && stop) skip_ifs++;
    }
}
void data_skip(scan *s) { skip(s, ':'); }
static void rem_skip(scan *s) { skip(s, 0); }

/* find the NEXT or WEND that closes the block starting at s; sets nxtlin */
static void find_close(scan *s, int err) {
    int depth = 1;
    G.nxtlin = G.curlin;
    s->p--;
    for (;;) {
        /* to the next statement */
        for (;;) {
            chrget(s);
            if (s->end) break;
            if (s->c == '"') {
                do chrget(s); while (s->c && s->c != '"');
                if (!s->c) { s->end = true; break; }
            }
            if (s->c == tELSE || s->c == tTHEN) break;
        }
next_statement:
        if (s->c == 0) {
            bptr l = (bptr)(s->p + 1);
            if (!rd16(l)) error(err);
            G.nxtlin = rd16((bptr)(l + 2));
            s->p = (bptr)(l + 3);
        }
        chrget(s);
        if (s->c == tREM) { rem_skip(s); goto next_statement; }
        if (s->c == tDATA) { data_skip(s); goto next_statement; }
        if (err == ERRWH) {
            if (s->c == tWHILE) depth++;
            else if (s->c == tWEND && --depth == 0) return;
        } else if (s->c == tFOR) depth++;
        else if (s->c == tNEXT) {
            for (;;) {              /* NEXT J,I closes two loops */
                if (--depth == 0) return;
                chrget(s);
                if (s->end) goto next_statement;
                uint16_t line = G.curlin;
                G.curlin = G.nxtlin;
                ptrget(s);
                chrgt2(s);
                bool end = s->end;
                if (!end && s->c != ',') { synchr(s, ','); }
                G.curlin = line;
                if (end) goto next_statement;
            }
        }
        s->p--;
    }
}

/* ---- FOR / NEXT ---- */
static bptr find_for(bptr var) {    /* 0 if none */
    bptr f = G.sp;
    for (;;) {
        int t = rd8((bptr)(f + 1));
        if (t == tWHILE) { f += 8; continue; }
        if (t != tFOR) return 0;
        if (!var || rd16((bptr)(f + 2)) == var) return f;
        f += 20;
    }
}

static bool next_core(scan *s, bool first) {    /* true: go on in the loop body (s is set) */
    for (;; first = false) {
        bptr text = s->p, var = 0;
        if (!s->end) var = ptrget(s);
        bptr f = find_for(var);
        if (!f || rd16((bptr)(f + 4)) != text) error(ERRNF);
        G.sp = f;
        var = rd16((bptr)(f + 2));
        int sign = (int8_t)rd8((bptr)(f + 6)), r;
        if (rd8((bptr)(f + 7)) & 0x80) {
            int v = G.valtyp = T_INT;
            if (first) vmovfm(A_SWPTMP);
            else {
                v = (int16_t)rd16(var) + (int16_t)rd16((bptr)(f + 8));
                if (v != (int16_t)v) error(ERROV);
                set_i(v);
            }
            vmovmf(var);
            v = fac_i();
            int lim = (int16_t)rd16((bptr)(f + 12));
            r = v > lim ? 1 : v < lim ? -1 : 0;
        } else {
            G.valtyp = T_SNG;
            if (first) vmovfm(A_SWPTMP);
            else {
                vmovfm((bptr)(f + 8));
                f_fadds(rd16(var) | (uint32_t)rd16((bptr)(var + 2)) << 16);
            }
            vmovmf(var);
            r = f_fcomp(rd16((bptr)(f + 12)) | (uint32_t)rd16((bptr)(f + 14)) << 16);
        }
        if (r != sign) {
            G.curlin = rd16((bptr)(f + 16));
            s->p = rd16((bptr)(f + 18));
            return true;
        }
        G.sp = G.savstk = (bptr)(f + 20);
        if (rd8(s->p) != ',') return false;
        chrget(s);
    }
}

static void st_for(scan *s) {
    bptr var = ptrget_flags(s, 100);
    synchr(s, tEQUL);
    int type = G.valtyp;
    G.pend = 6;
    frmevl(s);
    docnvf(type);
    G.temp = fac_i();
    uint8_t start[4];
    memcpy(start, G.dfac + 4, 4);
    scan e = *s;
    data_skip(&e);
    bptr text = e.p, f;
    for (bptr p = G.sp; ; p = (bptr)(f + 20)) {     /* the same FOR again: drop the old loop */
        bptr keep = G.sp;
        G.sp = p;
        f = find_for(var);
        G.sp = keep;
        if (!f) break;
        if (rd16((bptr)(f + 18)) == text) { G.sp = G.savstk = (bptr)(f + 20); break; }
    }
    G.pend = 0;
    getstk(8);
    synchr(s, tTO);
    if (type == T_STR || type == T_DBL) tmerr();
    uint8_t lim[4], step[4] = {0, 0, 0, 0x81};
    int sign = 1;
    bptr base = G.sp;
    G.sp -= 6;
    frmevl(s);
    G.sp -= 2;
    if (type == T_INT) {
        int l = frcint(), st = 1;
        if (rd8(s->p) == tSTEP) st = getint(s);
        lim[0] = (uint8_t)l; lim[1] = (uint8_t)(l >> 8); lim[2] = lim[3] = 0;
        step[0] = (uint8_t)st; step[1] = (uint8_t)(st >> 8); step[2] = step[3] = 0;
        sign = st < 0 ? -1 : st > 0;
    } else {
        frcsng();
        memcpy(lim, G.dfac + 4, 4);
        if (rd8(s->p) == tSTEP) {
            chrget(s);
            frmevl(s);
            frcsng();
            memcpy(step, G.dfac + 4, 4);
            sign = f_sign();
        }
    }
    if (sign == 0) sign = 2;
    chrgt2(s);
    if (!s->end) snerr();
    find_close(s, ERRFN);
    chrget(s);
    f = (bptr)(base - 20);
    G.sp = f;
    wr8((bptr)(f + 1), tFOR);
    wr16((bptr)(f + 2), var);
    wr16((bptr)(f + 4), s->p);
    wr8((bptr)(f + 6), (unsigned)sign);
    wr8((bptr)(f + 7), type == T_INT ? 0xFF : 1);
    for (int i = 0; i < 4; i++) {
        wr8((bptr)(f + 8 + i), step[i]);
        wr8((bptr)(f + 12 + i), lim[i]);
        wr8((bptr)(A_SWPTMP + i), start[i]);
    }
    wr16((bptr)(f + 16), G.curlin);
    wr16((bptr)(f + 18), text);
    G.curlin = G.nxtlin;
    next_core(s, true);
}

/* ---- WHILE / WEND ---- */
static bptr find_while(bptr wend) {
    bptr f = G.sp;
    for (;;) {
        int t = rd8((bptr)(f + 1));
        if (t == tFOR) f += 20;
        else if (t != tWHILE) return 0;
        else if (rd16((bptr)(f + 2)) == wend) return f;
        else f += 8;
    }
}
static void while_test(scan *s) {   /* the frame is on the stack, s is on the condition */
    bptr f = G.sp;
    G.pend = -2;                    /* the token goes on the stack after the test */
    frmevl(s);
    if (f_sign()) return;
    G.curlin = G.nxtlin;
    s->p = rd16((bptr)(f + 2));
    G.sp = (bptr)(f + 8);
}
static void st_while(scan *s) {
    bptr text = s->p;
    if (text == A_NUMCON) text = (bptr)(G.contxt - 3);  /* cannot happen: see chrget */
    scan e = *s;
    find_close(&e, ERRWH);
    chrget(&e);
    bptr f = find_while(e.p);
    if (f) G.sp = (bptr)(f + 8);
    push16(G.curlin); push16(text); push16(e.p); push16(tWHILE << 8 | tWHILE);
    while_test(s);
}
static void st_wend(scan *s) {
    if (!s->end) snerr();
    bptr f = find_while(s->p);
    if (!f) error(ERRWE);
    G.sp = f;
    G.nxtlin = G.curlin;
    G.curlin = rd16((bptr)(f + 6));
    s->p = rd16((bptr)(f + 4));
    while_test(s);
}

/* ---- GOTO and friends ---- */
static void go_to(scan *s, uint16_t v) {    /* after linget; ends on the zero before the line */
    if (G.consav == PTRCON) { s->p = v; return; }
    if (G.consav != LINCON) snerr();
    bptr con = G.contxt;
    bptr at = find_line(v);
    G.contxt = con;
    patch(PTRCON, (bptr)(at - 1));
    G.ptrflg = 1;
    s->p = (bptr)(at - 1);
}
/* line number at the cursor; keeps consav/contxt of that constant although the cursor moves on */
static uint16_t jump_target(scan *s) {
    s->p--;
    chrget(s);
    if (s->c != LINCON && s->c != PTRCON) { linget(s); G.consav = 0; return 0; }
    uint8_t kind = G.consav;
    bptr con = G.contxt;
    uint16_t v = (uint16_t)(G.conlo[0] | G.conlo[1] << 8);
    s->p = con;
    chrgt2(s);
    G.consav = kind;
    G.contxt = con;
    return v;
}
static void st_goto(scan *s) { uint16_t v = jump_target(s); go_to(s, v); }

static void st_gosub(scan *s) {
    getstk(3);
    uint16_t v = jump_target(s);
    bptr back = s->p == A_NUMCON ? (bptr)(G.contxt) : s->p;
    push16(back); push16(G.curlin); push16(0); push16(tGOSUB << 8);
    go_to(s, v);
}
static void st_return(scan *s) {
    scan arg = *s;
    bptr f = G.sp;
    for (int t; (t = rd8((bptr)(f + 1))) == tFOR || t == tWHILE;) f += t == tFOR ? 20 : 8;
    G.sp = G.savstk = f;
    if (rd8((bptr)(f + 1)) != tGOSUB) error(ERRRG);
    G.savstk = (bptr)(f + 2);       /* an error in RETURN n leaves the GOSUB used up */
    G.sp = (bptr)(f + 8);
    ev_return(rd16((bptr)(f + 2)));
    if (!arg.end) { st_goto(&arg); *s = arg; return; }
    G.curlin = rd16((bptr)(f + 4));
    s->p = rd16((bptr)(f + 6));
    data_skip(s);
}

static void statement(scan *s);

static void st_on(scan *s) {
    if (s->c == tERROR) {
        chrget(s);
        synchr(s, tGOTO);
        uint16_t v = jump_target(s);
        bptr l = 0;
        if (G.consav == PTRCON) l = (bptr)(v + 1);
        else if (v) l = find_line(v);
        G.onelin = l;
        if (!l && G.oneflg) { G.errcode = G.errflg; leave(J_RERAISE); }
        return;
    }
    if (ev_on(s)) return;
    G.pend = 4;
    int n = getbyt(s);
    G.pend = 2;
    int what = s->c;
    if (what != tGOSUB && what != tGOTO) snerr();
    scan at = *s;
    for (;;) {                      /* `at` stands before the n-th number */
        if (--n == 0) {
            if (what == tGOSUB) { chrget(&at); st_gosub(&at); }
            else { chrget(&at); st_goto(&at); }
            *s = at;
            return;
        }
        chrget(&at);
        jump_target(&at);
        if (at.c != ',') { *s = at; return; }
    }
}

static void st_if(scan *s) {
    frmevl(s);
    chrgt2(s);
    if (s->c == ',') chrget(s);
    if (s->c != tGOTO) {
        if (s->c != tTHEN) snerr();
    }
    bool yes = f_sign() != 0;
    if (!yes) {
        for (int depth = 1;;) {     /* the ELSE of this IF; inner IFs take theirs first */
            skip_ifs = 0;
            data_skip(s);
            depth += skip_ifs;
            if (s->c == 0) return;
            chrget(s);
            if (s->c == tELSE && --depth == 0) break;
        }
    }
    chrget(s);
    if (s->end) return;
    if (s->p == A_NUMCON && (s->c == LINCON || s->c == PTRCON)) { st_goto(s); return; }
    s->p--;
    chrget(s);
    statement(s);
}

/* ---- assignment ---- */
static void assign(scan *s, bptr var, int type) {
    G.pend = 6;
    frmevl(s);
    if (G.valtyp != type) docnvf(type);
    let_store(var);
}
static void st_let(scan *s) {
    bptr var = ptrget(s);
    int type = G.valtyp;
    synchr(s, tEQUL);
    assign(s, var, type);
}
static void st_swap(scan *s) {
    bptr a = ptrget(s), ary = G.arytab;
    int t = G.valtyp;
    synchr(s, ',');
    bptr b = ptrget(s);
    if (G.valtyp != t) tmerr();
    if (G.arytab != ary) fcerr();   /* the second one did not exist */
    for (int i = 0; i < t; i++) { uint8_t x = rd8((bptr)(a + i)); wr8((bptr)(a + i), rd8((bptr)(b + i))); wr8((bptr)(b + i), x); }
}

/* ---- INPUT, LINE INPUT, READ ---- */
_Noreturn void stop_program(bool message, bptr text) {
    G.savtxt = text;
    G.temppt = A_TEMPST;
    if (G.curlin != DIRECT) { G.oldlin = G.curlin; G.oldtxt = G.savtxt; }
    G.cntofl = 0;
    finlpt();
    crdonz();
    if (message) {
        outs("Break");
        if (G.curlin != DIRECT) inprt(G.curlin);
        outdo(255);                 /* not typed by the user */
    }
    leave(J_READY);
}
static int stream_line(int at) {    /* redirected input: a line into BUF, and echo it; <0 as hal_getline */
    hal_flush();
    int n = hal_getline(G.mem + A_BUF + at, BUFLEN - 1 - at);
    S.f_edit = S.semflg = 0;
    if (n < 0) return n;
    for (int i = 0; i < n; i++) echo(rd8((bptr)(A_BUF + at + i)));
    echo(13); echo(10);
    wr8((bptr)(A_BUF + at + n), 0);
    return n;
}
static void read_line(void) {       /* for INPUT: a line into BUF */
    if (full) { inlin(false); return; }
    int n = stream_line(0);
    if (n == -2) stop_program(true, G.savtxt);
    if (n < 0) leave(J_EXIT);
}
static void semicolon(scan *s) {    /* INPUT; leaves the cursor on the line (SCNSEM) */
    if (s->c != ';') return;
    S.semflg = ';';
    chrget(s);
}
static bool prompt(scan *s) {       /* optional "text"; true if a question mark is wanted */
    bool q = true;
    G.cntofl = 0;
    if (s->c != '"') return q;
    s->p = strlti(s->p);
    if (rd8(s->p) == ',') { q = false; chrget(s); }
    else synchr(s, ';');
    strprt();
    return q;
}
static void redo(scan *s) { outs("?Redo from start\r\n"); s->p = G.savtxt; }

static bool input_value(bptr *d, int type, bool reading) {  /* one item after *d into FAC */
    scan v = {.p = *d};
    G.valtyp = (uint8_t)type;
    if (type == T_STR) {
        chrget(&v);
        if (v.c == '"') v.p = strlti(v.p);
        else v.p = strlt2((bptr)(v.p - 1), reading ? ':' : 0, ',');
    } else {
        chrget(&v);
        G.ovcstr = 1;
        v.p = fin(v.p, type != T_SNG);
    }
    chrgt2(&v);
    *d = v.p;
    return v.end || v.c == ',';
}

static void skip_subscripts(scan *s) {
    int c = rd8(s->p);
    if (c != '(' && c != '[') return;
    int depth = 0;
    for (;; chrget(s)) {
        if (s->end && s->c == 0) snerr();
        if (s->c == '"') { while (rd8(++s->p) != '"') if (!rd8(s->p)) snerr(); }
        else if (s->c == '(') depth++;
        else if (s->c == '[' && depth == 0) depth++;
        else if (s->c == ')' || s->c == ']') { if (--depth == 0) { chrget(s); return; } }
    }
}

static void st_input(scan *s) {
    if (s->c == '#') { file_input(s); return; }
    semicolon(s);
    if (prompt(s)) { outdo('?'); outdo(' '); }
    read_line();
    /* first pass: count and check everything before any variable changes */
    scan t = *s;
    bptr d = A_BUF - 1;
    bool ok = true;
    wr8(d, ',');
    for (;;) {
        ptrgtn_simple(&t);
        int type = G.valtyp;
        chrgt2(&t);
        skip_subscripts(&t);
        if (!t.end && t.c != ',') snerr();
        if (rd8(d) != ',') { ok = false; break; }
        G.ovcstr = 1; G.flgscn = 1;
        input_value(&d, type, false);
        G.flgscn = 0;
        if (G.ovcstr != 1) { ok = false; break; }
        if (G.valtyp == T_STR) frefac();
        if (t.end) break;
        chrget(&t);
    }
    if (!ok || rd8(d) != 0) { redo(s); return; }
    d = A_BUF - 1;
    for (;;) {
        bptr var = ptrget(s);
        int type = G.valtyp;
        bool ok = input_value(&d, type, false);
        if (G.valtyp != type) docnvf(type);
        let_store(var);
        if (!ok) { redo(s); return; }
        chrgt2(s);
        if (s->end) return;
        synchr(s, ',');
    }
}
static void st_line(scan *s) {
    if (s->c != tINPUT) { st_gline(s); return; }
    chrget(s);
    if (s->c == '#') { file_line_input(s); return; }
    semicolon(s);
    prompt(s);
    bptr var = ptrget(s);
    chkstr();
    read_line();
    strlt2(A_BUF - 1, 0, 0);
    let_store(var);
}
static void st_read(scan *s) {
    bptr d = G.datptr;
    for (;;) {
        bptr var = ptrget(s);
        int type = G.valtyp;
        if (rd8(d) != ',') {        /* look for the next DATA */
            scan t = {.p = d};
            do {
                data_skip(&t);
                if (t.c == 0) {
                    if (!rd16((bptr)(t.p + 1))) error(ERROD);
                    G.datlin = rd16((bptr)(t.p + 3));
                    t.p += 4;
                }
                chrget(&t);
            } while (t.c != tDATA);
            d = t.p;
        }
        bool ok = input_value(&d, type, true);
        if (G.valtyp != type) docnvf(type);
        let_store(var);
        if (!ok) { G.curlin = G.datlin; snerr(); }
        chrgt2(s);
        if (s->end) break;
        synchr(s, ',');
    }
    G.datptr = d;
}
static void st_restore(scan *s) {
    if (s->end) { G.datptr = (bptr)(G.txttab - 1); return; }
    G.datptr = (bptr)(find_line(linget(s)) - 1);
}

/* ---- smaller statements ---- */
static void st_resume(scan *s) {
    if (!G.oneflg) error(ERRRE);
    G.errflg = 0;
    if (s->c == tNEXT) {
        chrget(s);
        if (!s->end) return;
        s->p = G.errtxt;
        G.curlin = G.errlin;
        if (rd8(s->p) == 0) s->p += 4;
        s->p++;
        G.oneflg = 0;
        data_skip(s);
        return;
    }
    uint16_t v = 0;
    if (!s->end) {
        v = jump_target(s);
        if (!s->end) return;
    }
    if (v) go_to(s, v);
    else { s->p = G.errtxt; G.curlin = G.errlin; }
    G.oneflg = 0;
}
static void st_clear(scan *s) {
    cls_all();
    if (!s->end && s->c != ',') {
        if (frmevl(s), frcint() < 0) fcerr();   /* string space: accepted, not needed */
        chrgt2(s);
    }
    if (!s->end) {
        synchr(s, ',');
        unsigned top = G.topmem, stk = (unsigned)(G.topmem - G.stklow);
        if (!s->end) {
            if (s->c != ',') {
                top = frmqnt(s);
                if (!top || top > A_TOPMEM) fcerr();
                chrgt2(s);
            }
            if (!s->end) {
                synchr(s, ',');
                if (!s->end) {
                    stk = frmqnt(s);
                    if (!stk) fcerr();
                    eoschk(s);
                }
            }
            if (stk <= 2 * NUMLEV + 20 || top < stk || top - stk <= G.vartab + 20u) omerr();
            G.stklow = (bptr)(top - stk);
            G.topmem = (bptr)top;
            wr8((bptr)(G.stklow - 1), 0);
            G.memsiz = (bptr)(G.stklow - 2);
        }
    }
    bptr keep = s->p;
    clearc();
    s->p = keep;
}
static void st_defxxx(scan *s, int type) {
    for (;;) {
        if (!islet(rd8(s->p))) snerr();
        int a = rd8(s->p) - 'A', b = a;
        chrget(s);
        if (s->c == tMINU) {
            chrget(s);
            if (!islet(s->c)) snerr();
            b = s->c - 'A';
            chrget(s);
        }
        if (b < a) snerr();
        while (a <= b) G.deftbl[a++] = (uint8_t)type;
        if (s->c != ',') return;
        chrget(s);
    }
}
static void st_option(scan *s) {
    synchr(s, 'B'); synchr(s, 'A'); synchr(s, 'S'); synchr(s, 'E');
    /* the digit is stored as a constant */
    int v = s->c >= ONECON && s->c <= ONECON + 1 ? s->c - ONECON : s->c - '0';
    if (v < 0 || v > 1) snerr();
    if (v != G.optval) {
        if (G.optflg || G.arytab != G.strend) error(ERRDD);
        G.optval = (uint8_t)v;
        G.optflg = (uint8_t)(v + 1);
    }
    chrget(s);
}
static void st_randomize(scan *s) {
    int v;
    if (s->end) {
        do {
            outs("Random number seed (-32768 to 32767)? ");
            read_line();
        } while (rd8(fin(A_BUF, false)) != 0);
        v = frcint();
    } else { frmevl(s); v = frcint(); }
    G.rndx[1] = (uint8_t)v; G.rndx[2] = (uint8_t)(v >> 8);
    f_rnd_next();
}
static void st_poke(scan *s) {
    uint16_t a = frmqnt(s);
    prodir();
    synchr(s, ',');
    int v = getbyt(s);
    poke(G.savseg, a, v);
}

/* ---- editing the program ---- */
void del(bptr from, bptr to) {
    memmove(G.mem + from, G.mem + to, (size_t)(bptr)(G.vartab - to) + 1);
    G.vartab = G.arytab = G.strend = (bptr)(G.vartab - (to - from));
}
static void st_delete(scan *s) {
    uint16_t from, to;
    bptr a, b, next;
    scnlin(s, &from, &to);
    deptr();
    fndlin(from, &a, &next);
    if (!fndlin(to, &b, &next) || a >= next) fcerr();
    eoschk(s);
    outs("Ok\377\r\n");
    del(a, next);
    linker();
    runc();
    leave(J_MAIN);
}
static void st_renum(scan *s) {     /* [new][,[old][,step]] */
    uint16_t new_ = 10, old = 0, step = 10;
    if (!s->end) {
        if (s->c != ',') new_ = linspc(s);
        if (!s->end) {
            synchr(s, ',');
            if (!s->end && s->c != ',') old = linspc(s);
            if (!s->end) {
                synchr(s, ',');
                step = linget(s);
                if (!s->end) snerr();
                if (!step) fcerr();
            }
        }
    }
    bptr first, clash, next;
    fndlin(old, &first, &next);
    fndlin(new_, &clash, &next);
    if (clash < first) fcerr();     /* would change the order of the lines */
    uint32_t n = new_;
    for (bptr l = first; rd16(l); l = rd16(l), n += step) if (n > 65529) fcerr();
    scnpgm(true);
    n = new_;
    for (bptr l = first; rd16(l); l = rd16(l), n += step) wr16((bptr)(l + 2), n);
    scnpgm(false);
    leave(J_READY);
}
static void st_auto(scan *s) {      /* [line][,[step]] */
    uint16_t line = 10, step = 10;
    if (!s->end) {
        line = linspc(s);
        if (!s->end) {
            synchr(s, ',');
            step = G.autinc;
            if (!s->end) { step = linget(s); if (!s->end) snerr(); }
        }
    }
    if (!step) fcerr();
    G.autlin = line; G.autinc = step; G.autflg = 1;
    leave(J_MAIN);
}

static void enter_line(uint16_t line, int size) {   /* the tokens are in KBUF */
    bptr at, next;
    prochk();
    scan t = {.p = A_KBUF - 1};
    chrget(&t);
    bool empty = t.c == 0;
    G.dot = line;
    unsigned a = (unsigned)G.autinc + line;
    if (a < 65530) G.autlin = (uint16_t)a; else G.autflg = 0;
    bool found = fndlin(line, &at, &next);
    if (empty && G.autflg) { linker(); runc(); return; }
    if (empty && !found) error(ERRUS);
    deptr();
    if (found) del(at, next);
    if (!empty) {
        if (!G.chnflg) G.fretop = G.memsiz;
        G.onelin = 0;
        if (G.vartab + size > 65535) omerr();
        bltu((bptr)(G.vartab + size), G.vartab, at);
        G.vartab = (bptr)(G.vartab + size);
        wr16(at, 0xFFFF);
        wr16((bptr)(at + 2), line);
        memcpy(G.mem + (bptr)(at + 4), G.mem + A_KBUF, (size_t)(size - 4));
    }
    linker();
    runc();
}

/* ---- dispatch ---- */
void check_break(void) {            /* CHKINT; also while something waits */
    if (full) {
        if (!hal_tick()) return;
        scr_frame();
        if (hal_break()) poll_keys();
    } else if (hal_break()) stop_program(true, G.savtxt);
}

static void statement(scan *s) {
    int t = s->c;
    G.pend = 2;
    if (t < tEND) { st_let(s); return; }
    if (t >= 0xFD) {
        int x = rd8(++s->p);
        if (t == 0xFF && x == fMID) { chrget(s); fn_mid_assign(s); return; }
        if (t == 0xFF && (x == fPEN || x == fSTRIG)) {
            chrget(s);
            if (x == fPEN) { ev_one(s, EV_PEN); return; }
            if (s->c == '(') { ev_status(s, EV_STRIG, JOY_BUTTONS); return; }
            if (s->c != tON && s->c != tOFF) snerr();
            chrget(s);
            eoschk(s);
            return;
        }
        if (t != 0xFE) snerr();
        chrget(s);
        switch (x) {
        case xSYSTEM: if (s->end) leave(J_EXIT); return;
        case xRESET: if (s->end) cls_all(); return;
        case xCOMMON: data_skip(s); return;
        case xCHAIN: st_chain(s); return;
        case xFIELD: st_field(s); return;
        case xGET: case xPUT: st_getput(s, x == xPUT); return;
        case xLSET: case xRSET: st_lset(s, x == xLSET); return;
        case xFILES: st_files(s); return;
        case xKILL: st_kill(s); return;
        case xNAME: st_name(s); return;
        case xCOM: ev_status(s, EV_COM, COM_PORTS); return;
        case xCIRCLE: st_circle(s); return;
        case xPAINT: st_paint(s); return;
        case xDRAW: st_draw(s); return;
        case xPLAY: st_play(s); return;
        default: error(ERRADV);
        }
    }
    chrget(s);
    switch (t) {
    case tEND: if (s->end) { G.oneflg = 0; cls_all(); stop_program(false, s->p); } return;
    case tFOR: st_for(s); return;
    case tNEXT: next_core(s, false); return;
    case tDATA: data_skip(s); return;
    case tINPUT: st_input(s); return;
    case tDIM: st_dim(s); return;
    case tREAD: st_read(s); return;
    case tLET: st_let(s); return;
    case tGOTO: st_goto(s); return;
    case tRUN:
        if (s->end) { runc(); s->p = (bptr)(G.txttab - 1); return; }
        if (s->c == LINCON || s->c == PTRCON) {
            uint16_t v = jump_target(s);
            uint8_t kind = G.consav;
            runc();
            G.consav = kind;
            go_to(s, v);
            return;
        }
        st_load(s, true);
        return;
    case tIF: st_if(s); return;
    case tRESTORE: st_restore(s); return;
    case tGOSUB: st_gosub(s); return;
    case tRETURN: st_return(s); return;
    case tREM: case tELSE: rem_skip(s); return;
    case tSTOP: if (s->end) stop_program(true, s->p); return;
    case tPRINT: st_print(s); return;
    case tCLEAR: st_clear(s); return;
    case tLLIST: to_printer(); /* fall through */
    case tLIST: {
        uint16_t from, to;
        scnlin(s, &from, &to);
        prochk();
        if (s->end) list_range(from, to);
        else st_list_file(s, from, to);
        leave(J_READY);
    }
    case tNEW: if (s->end) { scrtch(); s->p = (bptr)(G.txttab - 1); } return;
    case tON: st_on(s); return;
    case tDEF: st_def(s); return;
    case tPOKE: st_poke(s); return;
    case tCONT:
        if (!G.oldtxt) error(ERRCN);
        s->p = G.oldtxt;
        G.curlin = G.oldlin;
        return;
    case tLPRINT: st_lprint(s); return;
    case tWIDTH: st_width(s); return;
    case tTRON: G.trcflg = 1; return;
    case tTROFF: G.trcflg = 0; return;
    case tSWAP: st_swap(s); return;
    case tERASE: st_erase(s); return;
    case tERROR: {
        int n = getbyt(s);
        if (!s->end) return;
        if (!n) fcerr();
        error(n);
    }
    case tRESUME: st_resume(s); return;
    case tDELETE: st_delete(s); return;
    case tAUTO: st_auto(s); return;
    case tRENUM: st_renum(s); return;
    case tDEFSTR: st_defxxx(s, T_STR); return;
    case tDEFINT: st_defxxx(s, T_INT); return;
    case tDEFSNG: st_defxxx(s, T_SNG); return;
    case tDEFDBL: st_defxxx(s, T_DBL); return;
    case tLINE: st_line(s); return;
    case tWHILE: st_while(s); return;
    case tWEND: st_wend(s); return;
    case tWRITE: st_write(s); return;
    case tOPTION: st_option(s); return;
    case tRANDOMIZE: st_randomize(s); return;
    case tOPEN: st_open(s); return;
    case tCLOSE: st_close(s); return;
    case tLOAD: st_load(s, false); return;
    case tMERGE: st_merge(s); return;
    case tSAVE: st_save(s); return;
    case tBEEP: if (full) beep(); else hal_putc(7); return;
    case tEDIT: {
        uint16_t line = linspc(s);
        if (!s->end) fcerr();
        edit_line(line);
    }
    case tKEY: st_key(s); return;
    case tCLS: st_cls(s); return;
    case tLOCATE: st_locate(s); return;
    case tCOLOR: st_color(s); return;
    case tSCREEN: st_screen(s); return;
    case tBSAVE: st_bsave(s); return;
    case tBLOAD: st_bload(s); return;
    case tSOUND: st_sound(s); return;
    case tPSET: case tPRESET: st_pset(s, t == tPRESET); return;
    case tOUT: case tWAIT: case tCALL: case tMOTOR:
        error(ERRADV);                  /* not in this milestone */
    default: snerr();
    }
}

enum { AT_END, AT_LINE, TYPED };            /* s: end of a statement; start of a line; a line without a number */
static _Noreturn void run(scan s, int where) {      /* NEWSTT */
    if (where == AT_LINE) goto line;
    for (;; where = AT_END) {
        if (ev_waiting && ev_trap(&s)) goto line;
        G.savstk = G.sp;
        G.savtxt = s.p;
        if (where != TYPED) { hal_pace(); check_break(); poll_com(); }
        int c = rd8(s.p);
        if (c != ':') {
            if (c) snerr();
            s.p++;
line:
            if (!rd16(s.p)) {           /* end of the program */
                if (G.curlin != DIRECT && G.oneflg) error(ERRNR);
                stop_program(false, G.savtxt);
            }
            G.curlin = rd16((bptr)(s.p + 2));
            s.p += 3;
            if (G.trcflg) { outdo('['); linprt(G.curlin); outdo(']'); }
        }
        chrget(&s);
        if (!s.end) statement(&s);
    }
}

/* ---- messages ---- */
static const char *const MSG[] = {
    0, "NEXT without FOR", "Syntax error", "RETURN without GOSUB", "Out of DATA", "Illegal function call", "Overflow",
    "Out of memory", "Undefined line number", "Subscript out of range", "Duplicate Definition", "Division by zero",
    "Illegal direct", "Type mismatch", "Out of string space", "String too long", "String formula too complex",
    "Can't continue", "Undefined user function", "No RESUME", "RESUME without error", "Unprintable error",
    "Missing operand", "Line buffer overflow", "Device Timeout", "Device Fault", "FOR Without NEXT", "Out of Paper", 0,
    "WHILE without WEND", "WEND without WHILE"};
static const char *const DMSG[] = {
    "FIELD overflow", "Internal error", "Bad file number", "File not found", "Bad file mode", "File already open", 0,
    "Device I/O Error", "File already exists", 0, 0, "Disk full", "Input past end", "Bad record number", "Bad file name",
    0, "Direct statement in file", "Too many files", "Device Unavailable", "Communication buffer overflow",
    "Disk write protected", "Disk not Ready", "Disk media error", "Advanced Feature", "Rename across disks"};

static void report(void) {          /* ERRMOR: trap the error or print it and stop */
    int code = G.errcode;
    G.sp = G.savstk;
    file_close();
    G.nlonly = false;
    chain_abort();
    G.flgscn = 0;
    stkerr();
    G.errflg = (uint8_t)code;
    G.errtxt = G.savtxt;
    if (G.errlin != DIRECT) { G.oldlin = G.errlin; G.oldtxt = G.errtxt; }
    if (G.onelin && !G.oneflg) {
        G.oneflg = 255;
        scan s = {.p = G.onelin};
        run(s, AT_LINE);
    }
    G.oneflg = 0;
    G.cntofl = 0;
    crdonz();
    const char *m = 0;
    if (code >= 1 && code <= ERRWE) m = MSG[code];
    else if (code >= ERRFOV && code <= ERRRAD) m = DMSG[code - ERRFOV];
    outs(m ? m : MSG[ERRUE]);
    if (G.errlin == 65534) { crdo(); leave(J_EXIT); }
    if (G.errlin != DIRECT) inprt(G.errlin);
    outdo(255);                     /* not typed by the user */
}

static void ready(bool loaded) {
    finlpt();
    G.cntofl = 0;
    file_close();
    if (!loaded) crdonz();
    outs("Ok\377\r\n");
    if (full && G.errflg == ERRSN) {    /* put the bad line up for editing */
        G.errflg = 0;
        if (G.errlin && G.errlin != DIRECT) edit_line(G.errlin);
    }
}

static void main_loop(void) {       /* MAIN: read a line, store it or run it */
    for (;;) {
        G.curlin = DIRECT;
        G.savtxt = A_ENDPRG;
        if (file_reading) {
            if (!file_line()) {
                bool go = file_run;
                file_close();
                if (G.chnflg) { scan s = {.p = chain_return()}; run(s, AT_END); }
                if (go) runc();             /* LOAD ,R leaves data files open */
                G.nlonly = false;
                if (go) { scan s = {.p = (bptr)(G.txttab - 1)}; run(s, AT_END); }
                ready(true);        /* the original looks at the column of the file, not of the screen */
                continue;
            }
        } else {
            int have = 0;
            if (G.autflg) {         /* the prompt is part of the line, as it was on the screen */
                bptr at, next;
                linprt(G.autlin);
                G.autflg = fndlin(G.autlin, &at, &next) ? '*' : ' ';
                outdo(G.autflg);
                for (int div = 10000; div; div /= 10)
                    if (G.autlin >= div || div == 1) wr8((bptr)(A_BUF + have++), (unsigned)('0' + G.autlin / div % 10));
                wr8((bptr)(A_BUF + have++), G.autflg);
            }
            if (full) inlin(true);
            else {
                int n = stream_line(have);
                if (n == -1) return;
                if (n == -2) { G.autflg = 0; crdo(); continue; }
            }
        }
        scan s = {.p = A_BUF - 1};
        chrget(&s);
        if (s.c == 0) continue;
        bool numbered = s.digit;
        uint16_t line = linget(&s);
        if (s.digit && !file_reading) snerr();
        do s.p--; while (rd8(s.p) == ' ' || rd8(s.p) == 9 || rd8(s.p) == 10);
        s.p++;
        if (G.autflg == '*' && rd8(s.p) == '*') s.p++;
        if (line && rd8(s.p) == ' ') s.p++;
        int size = crunch(s.p);
        G.savtxt = A_KBUF - 1;
        if (numbered) { enter_line(line, size); continue; }
        if (file_reading) error(ERRFDR);
        s.p = A_KBUF - 1;
        run(s, TYPED);
    }
}

int gw_main(const char *program, bool run_it, const char *banner) {
    memset(&G, 0, sizeof G);
    G.topmem = A_TOPMEM;
    G.stklow = A_TOPMEM - STKSIZ;
    G.memsiz = (bptr)(G.stklow - 2);
    G.txttab = A_TXTTAB;
    G.savseg = BASIC_SEG;
    G.curlin = DIRECT;
    G.autinc = 10;
    wr8(A_KBUF - 1, ':');
    wr8(A_BUF - 1, ',');
    wr8(A_ENDPRG, ':');
    wr8(A_NUMCON, CONCON); wr8(A_NUMCON + 1, CONCN2);
    wr16(A_PRMPRV, A_PRMSTK);
    for (int i = 0; i < 10; i++) G.usrtab[i] = 65535;
    volatile bool first = true;
    full = hal_screen();
    scr_init();
    keys_init();
    scrtch();
    switch (setjmp(G.restart)) {
    case 0: break;
    case J_ERROR: case J_RERAISE: report(); break;
    case J_MAIN: main_loop(); goto leave;
    case J_EXIT: goto leave;
    default: break;
    }
    if (first && program) {
        first = false;
        load_program(program, run_it);
        scan s = {.p = (bptr)(G.txttab - 1)};
        if (!file_reading && run_it) run(s, AT_END);
        if (file_reading) { main_loop(); goto leave; }
    }
    if (first && banner) outs(banner);
    if (first && full) key_line_on(true);
    first = false;
    ready(false);
    main_loop();
leave:
    file_close();
    cls_all();
    hal_print_flush();
    return 0;
}
