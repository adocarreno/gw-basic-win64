/* vars.c - variables, arrays and the memory between program and strings.
 * Port of BIPTRG.ASM and parts of MATH1.ASM, BIMISC.ASM (Copyright (c) Microsoft Corporation, MIT License).
 *
 * Simple variable: type, first char, second char, extra count, extra chars | 0x80, value.
 * Array: the same name part, size of the rest (2), number of dimensions (1), dimensions (2 each,
 * last one first), data.
 */
#include "gw.h"
#include <string.h>

/* ---- moving values ---- */
void vmovfm(bptr a) {
    int n = G.valtyp, lo = n == T_DBL ? 0 : 4;
    for (int i = 0; i < n; i++) G.dfac[lo + i] = rd8((bptr)(a + i));
}
void vmovmf(bptr a) {
    int n = G.valtyp, lo = n == T_DBL ? 0 : 4;
    for (int i = 0; i < n; i++) wr8((bptr)(a + i), G.dfac[lo + i]);
}
void docnvf(int type) {
    switch (type) {
    case T_INT: frcint(); break;
    case T_STR: chkstr(); break;
    case T_SNG: frcsng(); break;
    default: frcdbl();
    }
}

/* ---- memory ---- */
_Noreturn void omerr(void) {
    linker();
    G.savstk = (bptr)(G.topmem - 2);
    error(ERROM);
}
void getstk(int words) {            /* room for that many words plus NUMLEV spare ones */
    if (G.sp - G.pend - 4 - G.stklow - 2 * words < 2 * NUMLEV) omerr();
}
void push16(unsigned v) { G.sp -= 2; wr16(G.sp, v); }
uint16_t pop16(void) { uint16_t v = rd16(G.sp); G.sp += 2; return v; }
void reason(bptr top) {
    if (top < G.fretop) return;
    if (G.chnflg) omerr();
    garba2();
    if (top >= G.fretop) omerr();
}
void bltu(bptr to, bptr from_end, bptr from) {  /* move [from, from_end] so that it ends at `to` */
    reason(to);
    memmove(G.mem + (bptr)(to - (from_end - from)), G.mem + from, (size_t)(bptr)(from_end - from) + 1);
}

/* ---- names ---- */
typedef struct { uint8_t type, c1, c2, n, ext[NAMLEN]; } name;

static void parse_name(scan *s, name *v, int c1) {
    int c = rd8(s->p);
    if (!islet(c)) snerr();
    v->c1 = (uint8_t)(c1 ? c1 : c);
    v->c2 = 0; v->n = 0;
    c = rd8(++s->p);
    if (c == '.' || tstanm(c)) {
        int n = -1;
        do {
            if (n < 0) v->c2 = (uint8_t)c;
            else if (n < NAMLEN - 1) v->ext[n] = (uint8_t)(c | 128);
            n++;
            c = rd8(++s->p);
        } while (c == '.' || tstanm(c));
        if (n >= NAMLEN - 1) snerr();
        v->n = (uint8_t)n;
    }
    switch (c) {
    case '%': v->type = T_INT; break;
    case '$': v->type = T_STR; break;
    case '!': v->type = T_SNG; break;
    case '#': v->type = T_DBL; break;
    default: v->type = G.deftbl[(v->c1 & 127) - 'A']; s->p--;
    }
    G.valtyp = v->type;
    chrget(s);
}

static bptr match(bptr p, const name *v) {  /* address after the name, or 0 */
    if (rd8(p) != v->type || rd8((bptr)(p + 1)) != v->c1 || rd8((bptr)(p + 2)) != v->c2 || rd8((bptr)(p + 3)) != v->n) return 0;
    for (int i = 0; i < v->n; i++) if (rd8((bptr)(p + 4 + i)) != v->ext[i]) return 0;
    return (bptr)(p + 4 + v->n);
}
static bptr find_in(bptr p, bptr end, const name *v) {
    while (p != end) {
        bptr a = match(p, v);
        if (a) return a;
        p = (bptr)(p + 4 + rd8((bptr)(p + 3)) + rd8(p));
    }
    return 0;
}
static bptr put_name(bptr p, const name *v) {
    wr8(p++, v->type); wr8(p++, v->c1); wr8(p++, v->c2); wr8(p++, v->n);
    for (int i = 0; i < v->n; i++) wr8(p++, v->ext[i]);
    return p;
}

/* ---- arrays ---- */
static bptr find_array(const name *v, bptr *entry) {    /* address of the size word */
    bptr p = G.arytab;
    while (p != G.strend) {
        bptr a = match(p, v);
        if (a) { if (entry) *entry = p; return a; }
        a = (bptr)(p + 4 + rd8((bptr)(p + 3)));
        p = (bptr)(a + 2 + rd16(a));
    }
    return 0;
}

static bptr array(scan *s, const name *v, int dimflg) {
    int nd = 0;
    uint16_t sub[128];
    bptr keep = G.sp;
    do {
        G.sp = (bptr)(keep - 8 - 2 * nd);
        if (v->n) { getstk((v->n + 2) / 2); G.sp -= (bptr)((v->n + 2) / 2 * 2 + 4); }
        G.sp -= 4;
        int16_t i = getint(s);
        if (i < 0) fcerr();
        if (G.optval && i-- == 0) error(ERRBS);
        if (nd == 128) omerr();     /* a line cannot hold more */
        sub[nd++] = (uint16_t)i;
    } while (rd8(s->p) == ',');
    G.sp = keep;
    int c = rd8(s->p);
    if (c != ')' && c != ']') snerr();
    chrget(s);
    G.valtyp = v->type;
    bptr a = find_array(v, 0);
    if (a) {
        if (dimflg) error(ERRDD);
        a += 2;
        if (rd8(a) != nd) error(ERRBS);
    } else {
        a = (bptr)(G.strend + 4 + v->n);
        getstk(nd);
        uint32_t size = v->type;
        for (int i = nd - 1; i >= 0; i--) {
            size *= dimflg ? sub[i] + 1u : 11u - G.optval;
            if (size > 65535) error(ERRBS);
        }
        uint32_t end = a + 3u + 2u * (unsigned)nd + size;
        if (end > 65535) omerr();
        reason((bptr)end);
        a = put_name(G.strend, v);
        memset(G.mem + a, 0, end - a);
        G.strend = (bptr)end;
        wr16(a, 1u + 2u * (unsigned)nd + size);
        a += 2;
        wr8(a, (unsigned)nd);
        for (int i = nd - 1, k = 1; i >= 0; i--, k += 2) wr16((bptr)(a + k), dimflg ? sub[i] + 1u : 11u - G.optval);
        if (dimflg) return a;
    }
    a++;
    uint32_t ix = 0;
    for (int i = nd - 1; i >= 0; i--) {
        uint16_t d = rd16(a);
        a += 2;
        if (sub[i] >= d) error(ERRBS);
        ix = ix * d + sub[i];
    }
    return (bptr)(a + ix * v->type);
}

/* ---- PTRGET ---- */
enum { CREATE, FIND, EVAL };
static bptr simple(const name *v, int mode) {
    bptr a;
    if (G.nofuns && (a = find_in(A_PARM1, (bptr)(A_PARM1 + rd16(A_PRMLEN)), v)) != 0) return a;
    if ((a = find_in(G.vartab, G.arytab, v)) != 0) return a;
    if (mode != CREATE) return 0;
    int size = 4 + v->n + v->type;
    if (G.strend + size > 65535) omerr();
    bltu((bptr)(G.strend + size), G.strend, G.arytab);
    G.strend = (bptr)(G.strend + size);
    a = put_name(G.arytab, v);
    memset(G.mem + a, 0, v->type);
    G.arytab = (bptr)(a + v->type);
    return a;
}

static bptr ptr_core(scan *s, int c1, int dimflg, int subflg, int mode) {
    name v;
    parse_name(s, &v, c1);
    if (subflg == 0) {
        int c = rd8(s->p);
        if (c == '(' || c == '[') return array(s, &v, dimflg);
    }
    return simple(&v, mode);
}
bptr ptrget(scan *s) { return ptr_core(s, 0, 0, 0, CREATE); }
bptr ptrget_flags(scan *s, int subflg) { return ptr_core(s, 0, 0, subflg, CREATE); }
bptr ptrget_named(scan *s, int c1, int dimflg) { return ptr_core(s, c1, dimflg, 128, CREATE); }
bptr ptrgtn(scan *s) { return ptr_core(s, 0, 0, 0, FIND); }
bptr ptrgtn_simple(scan *s) { return ptr_core(s, 0, 0, 128, FIND); }

bptr common_var(scan *s) {
    name v;
    bptr a, entry = 0;
    parse_name(s, &v, 0);
    if (rd8(s->p) == '(') { find_array(&v, &entry); return entry; }
    a = find_in(G.vartab, G.arytab, &v);
    return a ? (bptr)(a - 4 - v.n) : 0;
}

void eval_var(scan *s) {            /* an undefined variable reads as zero and is not created */
    bptr a = ptr_core(s, 0, 0, 0, EVAL);
    if (G.valtyp == T_STR) { set_str(a ? a : A_DSEGZ); return; }
    if (a) vmovfm(a); else set_d(0);
}

void st_dim(scan *s) {
    for (;;) {
        ptr_core(s, 0, 128, 0, CREATE);
        chrgt2(s);
        if (s->end) return;
        synchr(s, ',');
    }
}

void st_erase(scan *s) {
    for (;;) {
        name v;
        bptr entry;
        parse_name(s, &v, 0);
        bptr a = find_array(&v, &entry);
        if (!a) fcerr();
        bptr next = (bptr)(a + 2 + rd16(a));
        memmove(G.mem + entry, G.mem + next, (size_t)(bptr)(G.strend - next) + 1);
        G.strend = (bptr)(G.strend - (next - entry));
        if (rd8(s->p) != ',') return;
        chrget(s);
    }
}

bptr array_data(scan *s, uint16_t *end) {   /* the elements of an existing array; 0 if there is none */
    name v;
    bptr entry;
    parse_name(s, &v, 0);
    bptr a = find_array(&v, &entry);
    if (!a) return 0;
    *end = (uint16_t)(a + 2 + rd16(a));
    return (bptr)(a + 3 + 2 * rd8((bptr)(a + 2)));
}

/* ---- FRE and string space ---- */
static bptr best, best_desc;
static void visit(bptr d) {         /* DVARS: the highest string not yet moved */
    if (rd8(d) == 0) return;
    bptr a = rd16((bptr)(d + 1));
    if (G.fretop < a || best >= a) return;
    best = a; best_desc = d;
}
static void visit_vars(bptr p, bptr end) {
    while (p < end) {
        int t = rd8(p);
        p = (bptr)(p + 4 + rd8((bptr)(p + 3)));
        if (t == T_STR) visit(p);
        p = (bptr)(p + t);
    }
}
void garba2(void) {
    G.fretop = G.memsiz;
    for (;;) {
        best = G.strend; best_desc = 0;
        for (bptr p = A_TEMPST; p < G.temppt; p += STRSIZ) visit(p);
        visit_vars(G.vartab, G.arytab);
        for (bptr b = rd16(A_PRMPRV); b; b = rd16(b)) visit_vars((bptr)(b + 4), (bptr)(b + 4 + rd16((bptr)(b + 2))));
        for (bptr p = G.arytab; p < G.strend;) {
            int t = rd8(p);
            p = (bptr)(p + 4 + rd8((bptr)(p + 3)));
            bptr next = (bptr)(p + 2 + rd16(p));
            if (t == T_STR) for (p = (bptr)(p + 3 + 2 * rd8((bptr)(p + 2))); p < next; p += STRSIZ) visit(p);
            p = next;
        }
        if (!best_desc) return;
        int len = rd8(best_desc);
        bptr to = (bptr)(G.fretop - len + 1);
        memmove(G.mem + to, G.mem + best, (size_t)len);
        wr16((bptr)(best_desc + 1), to);
        G.fretop = (bptr)(to - 1);
    }
}
