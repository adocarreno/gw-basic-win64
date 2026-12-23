/* eval.c - expressions. Port of GWEVAL.ASM (Copyright (c) Microsoft Corporation, MIT License).
 *
 * The original recursed on the 8086 stack. Here C recursion does that, while G.sp is moved by
 * the same amounts, so deep expressions still end in "Out of memory" and not in a crash.
 */
#include "screen.h"
#include "../hal/hal.h"
#include <string.h>

static const uint8_t PREC[LSTOPK] = {121, 121, 124, 124, 127, 80, 70, 60, 50, 40, 122, 123};

static int compare_result;
static void apply(int op, int ltype, const uint8_t *l) {    /* op: tPLUS..tDIV or 0 = compare; right is FAC */
    int rtype = G.valtyp;
    int16_t li = (int16_t)(l[4] | l[5] << 8);
    uint32_t ls = l[4] | l[5] << 8 | l[6] << 16 | (uint32_t)l[7] << 24;
    if (rtype == T_STR) tmerr();
    if (ltype == T_DBL || rtype == T_DBL) {
        frcdbl();
        uint64_t r = fac_d(), x;
        if (ltype == T_DBL) { memcpy(G.dfac, l, 8); G.valtyp = T_DBL; }
        else if (ltype == T_SNG) { set_s(ls); G.valtyp = T_SNG; }
        else set_i(li);
        frcdbl();
        x = fac_d();
        set_arg(r);
        switch (op) {
        case tPLUS: f_faddd(); break;
        case tMINU: set_arg(r ^ 0x80000000000000ull); f_faddd(); break;
        case tMULT: f_fmuld(); break;
        case tDIV: f_ddivfa(); break;
        default: set_d(r); compare_result = f_dcomp(x);
        }
        return;
    }
    if (ltype == T_INT && rtype == T_INT && op != tDIV) {
        int16_t r = fac_i();
        switch (op) {
        case tPLUS: i_add(li, r); break;
        case tMINU: i_sub(li, r); break;
        case tMULT: i_mul(li, r); break;
        default: compare_result = r > li ? 1 : r < li ? -1 : 0;
        }
        return;
    }
    frcsng();
    if (ltype == T_INT) {
        uint32_t r = fac_s();
        f_float(li);
        ls = fac_s();
        set_s(r);
    }
    switch (op) {
    case tPLUS: f_fadds(ls); break;
    case tMINU: f_fsubs(ls); break;
    case tMULT: f_fmuls(ls); break;
    case tDIV: f_fdivs(ls); break;
    default: compare_result = f_fcomp(ls);
    }
}

void lpoper(scan *s, int prec) {
    bptr keep = G.sp;
    G.sp = (bptr)(keep - 4);        /* return address and precedence */
    getstk(1);
    G.sp = (bptr)(keep - 6);
    eval(s);
    G.flgovc = 0;
    for (;;) {
        bptr after = s->p;          /* where an operator that belongs to the caller starts */
        int op = rd8(s->p);
        if (op < tGREAT) break;
        int type = G.valtyp;
        if (op <= tLESS) {
            int mask = 0;
            do {                    /* bits: 1 '>', 2 '=', 4 '<' */
                int m = mask ^ (1 << (op - tGREAT));
                if (m < mask) snerr();
                mask = m;
                chrget(s);
                op = s->c;
            } while (op >= tGREAT && op <= tLESS);
            if (prec >= 100) { s->p = after; break; }
            s->p--;                 /* LPOPER starts with CHRGTR */
            uint8_t l[8];
            memcpy(l, G.dfac, 8);
            bptr d = fac_str();
            G.sp = (bptr)(keep - 10 - (type == T_STR ? 0 : type));
            lpoper(s, 100);
            if (type == T_STR) compare_result = strcmp_top(d);
            else apply(0, type, l);
            set_i(mask & (compare_result < 0 ? 1 : compare_result == 0 ? 2 : 4) ? -1 : 0);
            continue;
        }
        if (op == tPLUS && type == T_STR) {
            G.sp = (bptr)(keep - 2);
            cat(eval, s);
            continue;
        }
        if (op - tPLUS >= LSTOPK) break;
        int pr = PREC[op - tPLUS];
        if (prec >= pr) break;
        if (op == tEXPT) {
            frcsng();
            uint32_t l = fac_s();
            G.sp = (bptr)(keep - 10);
            lpoper(s, 127);
            frcsng();
            f_pwr(l);
        } else if (pr < 81 || op == tMOD || op == tIDIV) {
            int16_t l = frcint();
            G.sp = (bptr)(keep - 8);
            lpoper(s, pr);
            int16_t r = frcint();
            switch (op) {
            case tMOD: i_mod(l, r); break;
            case tIDIV: i_div(l, r); break;
            case tOR: set_i(l | r); break;
            case tAND: set_i(l & r); break;
            case tXOR: set_i(l ^ r); break;
            case tEQV: set_i(~(l ^ r)); break;
            default: set_i(~l | r);
            }
        } else {
            if (type == T_STR) tmerr();
            uint8_t l[8];
            memcpy(l, G.dfac, 8);
            G.sp = (bptr)(keep - 8 - type);
            lpoper(s, pr);
            apply(op, type, l);
        }
    }
    G.sp = keep;
}

void frmevl(scan *s) { s->p--; lpoper(s, 0); }
void frmeql(scan *s) { synchr(s, tEQUL); frmevl(s); }
void parchk(scan *s) {
    synchr(s, '(');
    frmevl(s);
    synchr(s, ')');
}

int16_t getint(scan *s) { chrget(s); frmevl(s); return frcint(); }
int conint(void) {
    int v = frcint();
    if (v & 0xFF00) fcerr();
    return v;
}
int getbyt(scan *s) { frmevl(s); int v = conint(); chrgt2(s); return v; }
uint16_t frmqnt(scan *s) { frmevl(s); return frqint(); }

static void advanced(void) { error(ERRADV); }

/* ---- user defined functions ---- */
static bptr getfnm(scan *s) {
    synchr(s, tFN);
    return ptrget_named(s, 128 | rd8(s->p), 0);
}

static uint16_t *scnusr(scan *s) {
    chrget(s);
    int n = 0;
    if (s->c >= ONECON && s->c < ONECON + 10) { n = G.conlo[0]; chrget(s); }
    return &G.usrtab[n];
}

void st_def(scan *s) {
    if (s->c == tUSR) {
        uint16_t *u = scnusr(s);
        synchr(s, tEQUL);
        *u = frmqnt(s);
        return;
    }
    if (s->c != tFN) {              /* DEF SEG [= n] */
        synchr(s, 'S'); synchr(s, 'E'); synchr(s, 'G');
        G.savseg = BASIC_SEG;
        if (!s->end) { synchr(s, tEQUL); G.savseg = frmqnt(s); }
        return;
    }
    bptr f = getfnm(s);
    if (G.curlin == DIRECT) error(ERRID);
    wr16(f, s->p);
    if (rd8(s->p) == '(') {
        chrget(s);
        for (;;) {
            ptrget(s);
            if (rd8(s->p) == ')') break;
            synchr(s, ',');
        }
    }
    data_skip(s);
}

void let_store(bptr var) {          /* store FAC, already of the right type; strings are copied if needed */
    if (G.valtyp == T_STR) {
        bptr d = fac_str(), a = rd16((bptr)(d + 1));
        bool in_program = a > G.txttab && a <= G.strend;
        bool is_temp = d >= A_TEMPST && d < A_DSCTMP;
        if (a <= G.txttab || (!in_program && !is_temp)) {
            fretms(d);
            d = strcpy_heap(d);
        }
        fretms(d);
        memmove(G.mem + var, G.mem + d, STRSIZ);
        return;
    }
    vmovmf(var);
}

static void fndoer(scan *s) {
    bptr keep = G.sp;
    bptr f = getfnm(s);
    int ftype = G.valtyp;
    scan def = {.p = rd16(f)};
    if (!def.p) error(ERRUF);
    if (rd8(def.p) == '(') {
        int n = 0;
        chrget(&def);
        synchr(s, '(');
        G.sp -= 4;
        for (;;) {                  /* evaluate every argument before any parameter is set */
            bptr v = ptrget_flags(&def, 128);
            int t = G.valtyp;
            G.sp -= 6;
            frmevl(s);
            docnvf(t);
            G.sp += 4;
            getstk(4);
            G.sp -= 6;
            vmovmf(G.sp);
            push16(v);
            push16((unsigned)t);
            n++;
            if (rd8(s->p) == ')') break;
            synchr(s, ',');
            synchr(&def, ',');
        }
        while (n--) {
            int t = pop16();
            bptr v = pop16();
            G.valtyp = (uint8_t)t;
            vmovfm(G.sp);
            G.sp += 8;
            bptr b = (bptr)(v - 1);     /* back over the extra characters to the name */
            int k = 4;
            while (rd8(b) & 128) { b--; k++; }
            b -= 3;
            int at = rd16(A_PRMLN2);
            if (at + k + t >= PRMSIZ) fcerr();
            memcpy(G.mem + A_PARM2 + at, G.mem + b, (size_t)k);
            let_store((bptr)(A_PARM2 + at + k));
            wr16(A_PRMLN2, (unsigned)(at + k + t));
        }
        chrget(s);
        synchr(&def, ')');
    }
    /* save the active parameter block on the stack and make the new one current */
    int size = rd16(A_PRMLEN) + 4;
    G.sp = (bptr)(keep - 6);
    getstk(size / 2);
    G.sp = (bptr)(keep - 4);
    G.sp = (bptr)(G.sp - size);
    memcpy(G.mem + G.sp, G.mem + A_PRMSTK, (size_t)size);
    wr16(A_PRMSTK, G.sp);
    memcpy(G.mem + A_PRMLEN, G.mem + A_PRMLN2, 2u + rd16(A_PRMLN2));
    wr16(A_PRMLN2, 0);
    G.funact++;
    G.nofuns = 1;
    frmeql(&def);
    chrgt2(&def);
    if (!def.end) snerr();
    if (G.valtyp == T_STR && fac_str() >= A_DSCTMP) copy_result();
    bptr b = rd16(A_PRMSTK);
    memcpy(G.mem + A_PRMSTK, G.mem + b, 4u + rd16((bptr)(b + 2)));
    G.nofuns = --G.funact != 0;
    G.sp = keep;
    docnvf(ftype);
}

/* ---- functions ---- */
static void sng_function(int f) {
    frcsng();
    G.flgovc = 1;
    switch (f) {
    case fSQR: f_sqr(); break; case fRND: f_rnd(); break; case fSIN: f_sin(); break; case fLOG: f_log(); break;
    case fEXP: f_exp(); break; case fCOS: f_cos(); break; case fTAN: f_tan(); break; case fATN: f_atn(); break;
    }
}

static void function(scan *s) {
    int f = rd8(++s->p);
    if (f == fRND) {
        scan t = *s;
        chrget(&t);
        if (t.c != '(') { *s = t; f_rnd_next(); return; }
    }
    chrget(s);
    if (f <= fMID) {
        synchr(s, '(');
        G.sp -= 2;
        frmevl(s);
        G.sp += 2;
        str_function(f, s);
        return;
    }
    if (f > fLOF) snerr();
    G.sp -= 4;
    parchk(s);
    G.sp += 4;
    if (f >= fSQR && f <= fATN) { sng_function(f); return; }
    G.flgovc = 1;
    switch (f) {
    case fSGN: set_i(f_sign()); break;
    case fINT: f_vint(); break;
    case fABS: if (G.valtyp != T_STR && f_sign() < 0) f_neg(); break;
    case fFRE:
        if (G.valtyp == T_STR) { frefac(); garba2(); }
        f_float((uint16_t)(G.fretop - G.strend));
        break;
    case fPOS: set_i(S.csrx > S.linlen ? 1 : S.csrx); break;
    case fLPOS: set_i((uint8_t)(printer_col(conint()) + 1)); break;
    case fPEEK: {
        uint16_t a = frqint();
        prodir();
        set_i(peek(G.savseg, a));
        break;
    }
    case fCINT: frcint(); break;
    case fCSNG: frcsng(); break;
    case fCDBL: frcdbl(); break;
    case fFIX: f_fix(); break;
    case fEOF: case fLOC: case fLOF: fn_file(f); break;
    case fINP: advanced(); break;
    case fPEN: { int n = conint(); if (n > 9) fcerr(); set_i(n ? 0 : ev_take(EV_PEN)); break; }     /* there is no pen */
    case fSTICK: if (conint() > 3) fcerr(); set_i(0); break;                                        /* nor a joystick */
    case fSTRIG: if (conint() >= 2 * JOY_BUTTONS) fcerr(); set_i(0); break;
    default: str_function(f, s);
    }
}

static void extended(scan *s) {     /* DATE$, TIME$ after 0xFE; CVI..MKD$ after 0xFD */
    int prefix = s->c, t = rd8((bptr)(s->p + 1));
    if (prefix == 0xFE) {
        if (t != xDATE && t != xTIME) { parchk(s); return; }
        s->p++;
        chrget(s);
        int k[6];
        hal_clock(k);
        int v[3] = {t == xDATE ? k[1] : k[3], t == xDATE ? k[2] : k[4], t == xDATE ? k[0] : k[5]};
        bptr p = A_FBUFF;
        for (int i = 0; i < 3; i++) {
            if (i) wr8(p++, t == xDATE ? '-' : ':');
            if (v[i] > 99) { wr8(p++, (unsigned)('0' + v[i] / 1000 % 10)); wr8(p++, (unsigned)('0' + v[i] / 100 % 10)); }
            wr8(p++, (unsigned)('0' + v[i] / 10 % 10)); wr8(p++, (unsigned)('0' + v[i] % 10));
        }
        wr8(p, 0);
        strlit(A_FBUFF);
        strcpy_heap(frefac());
        putnew();
        return;
    }
    s->p++;
    chrget(s);
    parchk(s);
    static const uint8_t SIZE[3] = {T_INT, T_SNG, T_DBL};
    if (t < dCVI || t > dMKD) snerr();
    int n = SIZE[(t - dCVI) % 3];
    if (t <= dCVD) {
        bptr d = frestr();
        if (rd8(d) < n) fcerr();
        G.valtyp = (uint8_t)n;
        vmovfm(rd16((bptr)(d + 1)));
    } else {
        docnvf(n);
        bptr a = getspa(n);
        vmovmf(a);
        stradd(n, a);
        putnew();
    }
}

static void varptr(scan *s) {
    chrget(s);
    bool str = s->c == '$';
    if (str) chrget(s);
    synchr(s, '(');
    bptr a = s->c == '#' && !str ? file_block(s) : ptrgtn(s);
    int t = G.valtyp;
    synchr(s, ')');
    if (!a) fcerr();
    if (!str) { set_i(a); return; }
    bptr d = getspa(3);
    wr8(d, (unsigned)t);
    wr16((bptr)(d + 1), a);
    stradd(3, d);
    putnew();
}

void eval(scan *s) {
    do {
        chrget(s);
        if (s->end) error(ERRMO);
        if (s->digit) { s->p = fin(s->p, false); return; }
        if (islet(s->c)) { eval_var(s); return; }
    } while (s->c == tPLUS);
    int c = s->c;
    if (c < 32) {                   /* a constant */
        if (c == LINCON || c == PTRCON) {
            uint16_t v = (uint16_t)(G.conlo[0] | G.conlo[1] << 8);
            f_float(c == PTRCON ? rd16((bptr)(v + 3)) : v);
        } else {
            G.valtyp = G.contyp;
            for (int i = 0; i < G.contyp; i++) G.dfac[(G.contyp == T_DBL ? 0 : 4) + i] = G.conlo[i];
        }
        chrget(s);
        return;
    }
    switch (c) {
    case 0xFF: function(s); return;
    case 0xFE: case 0xFD: extended(s); return;
    case tMINU: lpoper(s, 125); f_neg(); return;
    case '"': s->p = strlti(s->p); return;
    case tNOT: lpoper(s, 90); set_i(~frcint()); return;
    case '&': s->p = octcns(s->p); return;
    case tERR: chrget(s); set_i(G.errflg); return;
    case tERL: chrget(s); f_float(G.errlin); return;
    case tVARPTR: varptr(s); return;
    case tINSTR: fn_instr(s); return;
    case tSTRINGS: fn_string(s); return;
    case tFN: fndoer(s); return;
    case tUSR: {
        prodir();
        uint16_t u = *scnusr(s);
        parchk(s);
        if (u == 65535) fcerr();
        advanced();
        return;
    }
    case tSCREEN: fn_screen(s); return;
    case tINKEYS: fn_inkey(s); return;
    case tCSRLIN: fn_csrlin(s); return;
    case tINPUT: fn_inputs(s); return;
    case tPOINT: fn_point(s); return;
    default: parchk(s);
    }
}
