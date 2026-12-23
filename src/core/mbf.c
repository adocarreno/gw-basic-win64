/* mbf.c - Microsoft Binary Format arithmetic.
 * Port of MATH1.ASM / MATH2.ASM (Copyright (c) Microsoft Corporation, MIT License).
 *
 * Integer operations only: no C floating point is used, so results do not depend
 * on compiler or CPU.  The guard/sticky handling below looks odd in places; it is
 * what the original does and it decides the last bit of many results.
 */
#include "gw.h"
#include <string.h>

typedef uint32_t u32;
typedef uint64_t u64;

#define EXP G.dfac[7]
#define MH  G.dfac[6]               /* sign and top mantissa bits */

/* ---- FAC access ---- */
void set_s(u32 v) { for (int i = 0; i < 4; i++) G.dfac[4 + i] = (uint8_t)(v >> 8 * i); }
u64 fac_d(void) { u64 v = 0; for (int i = 7; i >= 0; i--) v = v << 8 | G.dfac[i]; return v; }
void set_d(u64 v) { for (int i = 0; i < 8; i++) G.dfac[i] = (uint8_t)(v >> 8 * i); }
u64 arg_d(void) { u64 v = 0; for (int i = 7; i >= 0; i--) v = v << 8 | G.arg[i]; return v; }
void set_arg(u64 v) { for (int i = 0; i < 8; i++) G.arg[i] = (uint8_t)(v >> 8 * i); }
void set_i(int v) { G.valtyp = T_INT; G.dfac[4] = (uint8_t)v; G.dfac[5] = (uint8_t)(v >> 8); }
void set_str(bptr d) { G.valtyp = T_STR; G.dfac[4] = (uint8_t)d; G.dfac[5] = (uint8_t)(d >> 8); }

static u64 rdc(const uint8_t *p) { u64 v = 0; for (int i = 7; i >= 0; i--) v = v << 8 | p[i]; return v; }
static u32 rdcs(const uint8_t *p) { return p[0] | p[1] << 8 | p[2] << 16 | (u32)p[3] << 24; }
#define SE(v) ((v) >> 24)           /* exponent of a packed single */

/* ---- constants (octal bytes as in the source) ---- */
static const uint8_t DPM01[8] = {0315, 0314, 0314, 0314, 0314, 0314, 0114, 0175};
const uint8_t DP00[39][8] = {
    {0, 0, 0, 0, 0, 0, 0, 0201}, {0, 0, 0, 0, 0, 0, 040, 0204}, {0, 0, 0, 0, 0, 0, 0110, 0207},
    {0, 0, 0, 0, 0, 0, 0172, 0212}, {0, 0, 0, 0, 0, 0100, 034, 0216}, {0, 0, 0, 0, 0, 0120, 0103, 0221},
    {0, 0, 0, 0, 0, 044, 0164, 0224}, {0, 0, 0, 0, 0200, 0226, 030, 0230}, {0, 0, 0, 0, 040, 0274, 076, 0233},
    {0, 0, 0, 0, 050, 0153, 0156, 0236}, {0, 0, 0, 0, 0371, 02, 025, 0242}, {0, 0, 0, 0100, 0267, 0103, 072, 0245},
    {0, 0, 0, 020, 0245, 0324, 0150, 0250}, {0, 0, 0, 052, 0347, 0204, 021, 0254}, {0, 0, 0200, 0364, 040, 0346, 065, 0257},
    {0, 0, 0240, 061, 0251, 0137, 0143, 0262}, {0, 0, 04, 0277, 0311, 033, 016, 0266}, {0, 0, 0305, 056, 0274, 0242, 061, 0271},
    {0, 0100, 0166, 072, 0153, 013, 0136, 0274}, {0, 0350, 0211, 04, 043, 0307, 012, 0300}, {0, 0142, 0254, 0305, 0353, 0170, 055, 0303},
    {0200, 0172, 027, 0267, 046, 0327, 0130, 0306}, {0220, 0254, 0156, 062, 0170, 0206, 07, 0312}, {0264, 0127, 012, 077, 026, 0150, 051, 0315},
    {0241, 0355, 0314, 0316, 033, 0302, 0123, 0320}, {0205, 024, 0100, 0141, 0121, 0131, 04, 0324}, {0246, 031, 0220, 0271, 0245, 0157, 045, 0327},
    {017, 040, 0364, 047, 0217, 0313, 0116, 0332}, {012, 0224, 0370, 0170, 071, 077, 01, 0336}, {014, 0271, 066, 0327, 07, 0217, 041, 0341},
    {0117, 0147, 04, 0315, 0311, 0362, 0111, 0344}, {043, 0201, 0105, 0100, 0174, 0157, 0174, 0347}, {0266, 0160, 053, 0250, 0255, 0305, 035, 0353},
    {0343, 0114, 066, 022, 031, 067, 0105, 0356}, {034, 0340, 0303, 0126, 0337, 0204, 0166, 0361}, {021, 0154, 072, 0226, 013, 023, 032, 0365},
    {026, 07, 0311, 0173, 0316, 0227, 0100, 0370}, {0333, 0110, 0273, 032, 0302, 0275, 0160, 0373}, {0211, 015, 0265, 0120, 0231, 0166, 026, 0377},
};
static const uint8_t DHALF[8] = {0, 0, 0, 0, 0, 0, 0, 0200};
static const uint8_t IN2PI[8] = {013, 0104, 0116, 0156, 0203, 0371, 042, 0176};
/* polynomials: count, then packed singles from the highest power */
static const uint8_t LOGP[] = {4, 0232, 0367, 031, 0203, 044, 0143, 0103, 0203, 0165, 0315, 0215, 0204, 0251, 0177, 0203, 0202};
static const uint8_t LOGQ[] = {4, 0, 0, 0, 0201, 0342, 0260, 0115, 0203, 012, 0162, 021, 0203, 0364, 04, 065, 0177};
static const uint8_t EXPCN[] = {7, 0174, 0210, 0131, 0164, 0340, 0227, 046, 0167, 0304, 035, 036, 0172, 0136, 0120, 0143, 0174,
                                032, 0376, 0165, 0176, 030, 0162, 061, 0200, 0, 0, 0, 0201};
static const uint8_t SINCN[] = {5, 0373, 0327, 036, 0206, 0145, 046, 0231, 0207, 0130, 064, 043, 0207, 0341, 0135, 0245, 0206, 0333, 017, 0111, 0203};
static const uint8_t ATNC1[] = {2, 0327, 0263, 0135, 0201, 0, 0, 0200, 0201};
static const uint8_t ATNC2[] = {4, 0142, 065, 0203, 0176, 0120, 044, 0114, 0176, 0171, 0251, 0252, 0177, 0, 0, 0, 0201};

/* ---- overflow and division by zero ---- */
static void doinf(bool nz) {        /* nz: BH was not zero, so the sign counts */
    bool neg = nz && (G.fsgn & 0x80);
    int lo = (G.valtyp == T_DBL) ? 0 : 4;
    for (int i = lo; i < 8; i++) G.dfac[i] = 0xFF;
    if (!neg) MH = 0x7F;
}

static void complain(int code, const char *msg) {
    if (G.onelin) error(code);      /* ON ERROR is active: a real error */
    if (G.flgovc == 2) return;
    if (G.flgovc == 1) G.flgovc = 2;
    while (*msg) echo((uint8_t)*msg++);     /* on the screen, also during PRINT # */
    echo(13); echo(10);
}
void f_ovfls(bool nz) { doinf(nz); complain(ERROV, "Overflow"); }
void f_div0s(bool nz) { doinf(nz); complain(ERRDV0, "Division by zero"); }

/* ---- single precision core ---- */
/* v = BL:DX:AH, a 24-bit mantissa with 8 guard bits */
static void pack_s(u32 v) { set_s((u32)EXP << 24 | (G.fsgn & 0x80u) << 16 | (v >> 8 & 0x7FFFFF)); }

static void roundm(u32 v, bool nz) {/* $ROUNM: half to even on the guard byte */
    u32 g = (v & 255) + 0x80;
    u32 m = v >> 8;
    if (g > 255) {
        m++;
        if (m >> 24) {
            m >>= 1;
            if (++EXP == 0) { f_ovfls(nz); return; }
        } else if ((g & 255) == 0 && (m & 0xFFFF)) m &= ~1u;
    }
    pack_s(m << 8);
}
static void rounds(u32 v, bool nz) { roundm(v & 0xFFFFFFE0u, nz); }

static void norms(u32 v) {          /* $NORMS, exponent in FAC */
    int e = EXP;
    int bytes = 4;
    while (!(v & 0x80000000u)) {
        if (v & 0xFF000000u) {
            v <<= 1;
            if (--e == 0) { set_s(0); return; }
        } else {
            e -= 8;
            if (e <= 0) { set_s(0); return; }
            v <<= 8;
            if (--bytes == 0) { set_s(0); return; }
        }
    }
    EXP = (uint8_t)e;
    rounds(v, e != 0);
}

void f_fadds(u32 b) {
    if (SE(b) == 0) return;
    u32 a = fac_s();
    if (SE(a) == 0) { set_s(b); return; }
    int d = (int)SE(a) - (int)SE(b);
    if (d < 0) { u32 t = a; a = b; b = t; d = -d; }
    G.fsgn = (uint8_t)(a >> 16);
    EXP = (uint8_t)SE(a);
    bool diff = ((a ^ b) & 0x800000) != 0;
    if (d >= 25) { set_s(a); return; }
    u32 big = ((a & 0xFFFFFF) | 0x800000) << 8;
    u32 sml = ((b & 0xFFFFFF) | 0x800000) << 8;
    while (d >= 8) {
        bool st = (sml & 255) != 0;
        sml >>= 8; d -= 8;
        if (st) sml |= 0x20;
        if (sml & 0x1F) sml |= 0x20;
    }
    while (d-- > 0) {
        sml >>= 1;
        if (sml & 0x10) sml |= 0x20;
    }
    if (!diff) {
        u64 s = (u64)big + sml;
        if (s >> 32) {
            if (++EXP == 0) { f_ovfls(false); return; }
            s >>= 1;
        }
        rounds((u32)s, false);
    } else {
        u32 r = big - sml;
        if (sml > big) { r = 0u - r; G.fsgn = (uint8_t)~G.fsgn; }
        norms(r);
    }
}
void f_fsubs(u32 b) {               /* FAC = b - FAC */
    if (EXP == 0) { set_s(b); return; }
    MH ^= 0x80;
    f_fadds(b);
}

/* exponent of a product; false: result already stored (overflow or zero) */
static bool aexps(int eb, uint8_t sb) {
    G.fsgn = MH ^ sb;
    int e = eb + EXP - 257;
    if (e < 0) {
        e += 128;
        if (e < 0) { set_s(0); return false; }
    } else {
        if (e >= 128) { f_ovfls(eb != 0); return false; }
        e += 128;
    }
    EXP = (uint8_t)e;
    MH |= 0x80;
    return true;
}

static int sign_s(void) { return EXP == 0 ? 0 : (MH & 0x80) ? -1 : 1; }

void f_fmuls(u32 b) {
    if (sign_s() == 0 || SE(b) == 0) { set_s(0); return; }
    if (!aexps((int)SE(b), (uint8_t)(b >> 16))) return;
    u32 ma = fac_s() & 0xFFFFFF, mb = (b & 0xFFFFFF) | 0x800000;
    u32 p = (u32)((u64)ma * mb >> 16);
    if (p & 0x80000000u) {
        if (++EXP == 0) { f_ovfls(true); return; }
    } else p <<= 1;
    rounds(p, true);
}

void f_fdivs(u32 b) {               /* FAC = b / FAC */
    if (sign_s() == 0) { G.fsgn = (uint8_t)(b >> 16); f_div0s(SE(b) != 0); return; }
    if (SE(b) == 0) { set_s(0); return; }
    u32 a = fac_s();
    G.fsgn = (uint8_t)((a ^ b) >> 16);
    int e = (int)SE(b) - (int)SE(a);
    if (e < -128) { set_s(0); return; }
    if (e > 127) { f_ovfls(true); return; }
    e += 128;
    u64 n = (u64)((b & 0xFFFFFF) | 0x800000) << 7;
    u64 d = (u64)((a & 0xFFFFFF) | 0x800000) << 8;
    u64 q = (n << 32) / d;
    u32 v = (u32)q;
    if ((n << 32) % d) v |= 1;
    if (v & 0x80000000u) {
        if (++e == 256) { f_ovfls(true); return; }
    } else {
        v <<= 1;
        if (e == 0) { set_s(0); return; }
    }
    u32 lo = v & 255, m = v >> 8;
    if (lo > 0x80 || (lo == 0x80 && (m & 1))) {
        m++;
        if (m >> 24) { m = 0; if (++e == 256) { f_ovfls(false); return; } }
    }
    EXP = (uint8_t)e;
    pack_s(m << 8);
}

/* ---- double precision core: 56-bit mantissa with an 8-bit guard below ---- */
static void dzero(void) { set_d(0); }
static void roundx(u64 v) {         /* store mantissa v (guard dropped) with sign */
    int e = EXP;
    for (int i = 0; i < 7; i++) G.dfac[i] = (uint8_t)(v >> (8 + 8 * i));
    EXP = (uint8_t)e;
    MH = (uint8_t)((MH & 0x7F) | (G.fsgn & 0x80));
}
static void roundd(u64 v) {
    u64 r = v + 0x80;
    if (r < v) {
        r = (r >> 1) | 0x8000000000000000ull;
        if (++EXP == 0) { f_ovfls(true); return; }
    }
    if ((r & 255) == 0) r &= ~0x1FFull;
    roundx(r);
}
static void normd(u64 v) {
    int left = 57, e = EXP;
    while (!(v >> 63)) {
        if (v >> 56) {
            v <<= 1;
            if (--e == 0 || --left == 0) { dzero(); return; }
        } else {
            e -= 8; left -= 8;
            if (e <= 0 || left <= 0) { dzero(); return; }
            v <<= 8;
        }
    }
    EXP = (uint8_t)e;
    roundd(v);
}
#define DMAN(x) ((((x) & 0xFFFFFFFFFFFFFFull) | 0x80000000000000ull) << 8)
#define DEXP(x) ((int)((x) >> 56))

void f_faddd(void) {
    u64 b = arg_d(), a = fac_d();
    if (DEXP(b) == 0) return;
    if (DEXP(a) == 0) { set_d(b); return; }
    int d = DEXP(a) - DEXP(b);
    if (d < 0) { u64 t = a; a = b; b = t; d = -d; }
    G.fsgn = (uint8_t)(a >> 48);
    if (d >= 57) { set_d(a); return; }
    EXP = (uint8_t)DEXP(a);
    u64 big = DMAN(a), sml = DMAN(b);
    while (d >= 8) {
        u64 st = sml & 0x20;
        sml = sml >> 8 | st; d -= 8;
    }
    while (d-- > 0) {
        sml >>= 1;
        if (sml & 0x10) sml |= 0x20;
    }
    if (!((a ^ b) >> 55 & 1)) {
        u64 s = big + sml;
        if (s < big) {
            s = s >> 1 | 0x8000000000000000ull;
            if (++EXP == 0) { f_ovfls(true); return; }
        }
        roundd(s);
    } else {
        u64 r = big - sml;
        if (sml > big) { r = 0 - r; G.fsgn = (uint8_t)~G.fsgn; }
        normd(r);
    }
}
void f_fsubd(void) {                /* FAC = ARG - FAC */
    if (EXP == 0) { set_d(arg_d()); return; }
    MH ^= 0x80;
    f_faddd();
}

static void mul64(u64 a, u64 b, u64 *hi, u64 *lo) {
    u64 al = (u32)a, ah = a >> 32, bl = (u32)b, bh = b >> 32;
    u64 p0 = al * bl, p1 = al * bh, p2 = ah * bl, p3 = ah * bh;
    u64 mid = (p0 >> 32) + (u32)p1 + (u32)p2;
    *lo = mid << 32 | (u32)p0;
    *hi = p3 + (p1 >> 32) + (p2 >> 32) + (mid >> 32);
}

void f_fmuld(void) {
    if (EXP == 0) return;
    u64 b = arg_d();
    if (DEXP(b) == 0) { dzero(); return; }
    if (!aexps(DEXP(b), (uint8_t)(b >> 48))) return;
    u64 hi, lo;
    mul64(fac_d() & 0xFFFFFFFFFFFFFFull, (b & 0xFFFFFFFFFFFFFFull) | 0x80000000000000ull, &hi, &lo);
    /* 112-bit product; keep 56 bits, one guard byte, and a sticky bit */
    u64 v = hi << 16 | lo >> 48;
    if (lo & 0xFFFFFFFFFFFFull) v |= 0x20;
    if (v >> 63) {
        if (++EXP == 0) { f_ovfls(true); return; }
    } else v <<= 1;
    roundd(v);
}

/* FAC = n / d */
static void ddiv(u64 n, u64 d) {
    G.fsgn = (uint8_t)((n ^ d) >> 48);
    if (DEXP(d) == 0) { f_div0s(true); return; }
    if (DEXP(n) == 0) { dzero(); return; }
    int e = DEXP(n) - DEXP(d);
    if (e < -128) { dzero(); return; }
    if (e > 127) { f_ovfls(true); return; }
    e += 128;
    u64 r = DMAN(n) >> 1, m = DMAN(d), q = 0;
    for (int i = 0; i < 64; i++) {  /* r < m always holds here */
        bool c = r >> 63;
        r <<= 1; q <<= 1;
        if (c || r >= m) { r -= m; q |= 1; }
    }
    if (r) q |= 1;
    if (q >> 63) {
        if (++e == 256) { f_ovfls((q >> 40 & 255) != 0); return; }
    } else {
        q <<= 1;
        if (e == 0) { dzero(); return; }
    }
    int lo = (int)(q & 255);
    u64 v = q >> 8;
    if (lo > 0x80 || (lo == 0x80 && (v & 1))) {
        v++;
        if (v >> 56) { v = 0; if (++e == 256) { f_ovfls(false); return; } }
    }
    EXP = (uint8_t)e;
    roundx(v << 8);
}
void f_fdivd(void) { ddiv(arg_d(), fac_d()); }
void f_ddivfa(void) { ddiv(fac_d(), arg_d()); }

/* ---- comparison and sign ---- */
int f_fcomp(u32 b) {
    if (SE(b) == 0) return sign_s();
    if (EXP == 0) return (b & 0x800000) ? 1 : -1;
    u32 a = fac_s();
    if ((a ^ b) & 0x800000) return (a & 0x800000) ? -1 : 1;
    int r = a < b ? -1 : a > b;
    return (a & 0x800000) ? -r : r;
}
int f_dcomp(u64 b) {
    if (DEXP(b) == 0) return sign_s();
    if (EXP == 0) return (b >> 55 & 1) ? 1 : -1;
    u64 a = fac_d();
    if ((a ^ b) >> 55 & 1) return (a >> 55 & 1) ? -1 : 1;
    int r = a < b ? -1 : a > b;
    return (a >> 55 & 1) ? -r : r;
}
int f_vcompm(const uint8_t *c) { return G.valtyp == T_DBL ? f_dcomp(rdc(c)) : f_fcomp(rdcs(c + 4)); }
int f_sign(void) {
    if (G.valtyp == T_STR) tmerr();
    if (G.valtyp == T_INT) { int v = fac_i(); return v < 0 ? -1 : v > 0; }
    return sign_s();
}

/* ---- conversions ---- */
void f_float(int v) {
    G.fsgn = v < 0 ? 0x80 : 0;
    if (v < 0) v = -v;
    EXP = 0220; G.valtyp = T_SNG;
    norms((u32)(v & 0xFFFF) << 16);
}
static void csd(void) {             /* double -> single */
    G.valtyp = T_SNG;
    G.fsgn = MH;
    roundm(((fac_s() & 0xFFFFFF) | 0x800000) << 8 | G.dfac[3] | 0x40, true);
}
static void cds(void) { G.valtyp = T_DBL; memset(G.dfac, 0, 4); }
void frcsng(void) {
    if (G.valtyp == T_SNG) return;
    if (G.valtyp == T_STR) tmerr();
    if (G.valtyp == T_DBL) csd(); else f_float(fac_i());
}
void frcdbl(void) {
    if (G.valtyp == T_DBL) return;
    if (G.valtyp == T_STR) tmerr();
    if (G.valtyp == T_INT) f_float(fac_i());
    cds();
}
int16_t frcint(void) {
    if (G.valtyp == T_INT) return fac_i();
    if (G.valtyp == T_STR) tmerr();
    int n = EXP - 128;
    int r = 0;
    if (n >= 0) {
        bool neg = MH & 0x80;
        unsigned v = (unsigned)(MH << 8 | G.dfac[5]);
        if (n > 16) error(ERROV);
        if (n == 16) {
            if (v != 0x8000 || (G.dfac[4] & 0x80)) error(ERROV);
            r = -32768;
        } else {
            v |= 0x8000;
            int sh = 16 - n;
            r = (int)((v >> sh) + (v >> (sh - 1) & 1));
            if (r == 0x8000 && !neg) error(ERROV);
            if (neg) r = -r;
        }
    }
    set_i(r);
    return (int16_t)r;
}
uint16_t frqint(void) {             /* accepts -32768..65535 */
    if (G.valtyp != T_INT) {
        if (G.valtyp == T_STR) tmerr();
        if (EXP == 0220 && sign_s() >= 0) {
            frcsng();
            f_fadds(0x91800000u);   /* - 65536 */
        }
    }
    return (uint16_t)frcint();
}

void f_neg(void) {                  /* as in 1983, -"A" is no error and leaves the string alone */
    if (G.valtyp == T_STR) return;
    if (G.valtyp == T_INT) {
        int v = fac_i();
        if (v == -32768) { f_float(v); MH ^= 0x80; return; }
        v = -v; G.dfac[4] = (uint8_t)v; G.dfac[5] = (uint8_t)(v >> 8);
        return;
    }
    MH ^= 0x80;
}

/* ---- INT and friends ---- */
static u32 qintx(int sh, bool *neg) {   /* |floor| of the 24-bit mantissa >> sh */
    u32 m = (fac_s() & 0xFFFFFF) | 0x800000;
    *neg = MH & 0x80;
    G.fsgn = MH;
    EXP = 0230;
    if (*neg) m--;
    m = sh > 31 ? 0 : m >> sh;
    if (*neg) m++;
    return m;
}
void f_int(void) {
    if (EXP >= 0230 || EXP == 0) { if (EXP == 0) return; return; }
    bool neg;
    u32 m = qintx(0230 - EXP, &neg);
    norms(m << 8);
}
int32_t f_qint(void) {
    if (EXP == 0) return 0;
    int sh = (0230 - EXP) & 255;
    bool neg;
    u32 m = qintx(sh, &neg);
    return neg ? -(int32_t)m : (int32_t)m;
}
void f_dint(void) {
    if (EXP >= 0270 || EXP == 0) return;
    int sh = 0270 - EXP;
    u64 m = (fac_d() & 0xFFFFFFFFFFFFFFull) | 0x80000000000000ull;
    bool neg = MH & 0x80;
    G.fsgn = MH;
    EXP = 0270;
    if (neg) m--;
    m = sh > 63 ? 0 : m >> sh;
    if (neg) m++;
    normd(m << 8);
}
void f_vint(void) {
    if (G.valtyp == T_STR) return;
    if (G.valtyp == T_DBL) f_dint();
    else if (G.valtyp == T_SNG) f_int();
}
void f_fix(void) {
    if (G.valtyp == T_INT) return;
    if (f_sign() < 0) { f_neg(); f_vint(); f_neg(); } else f_vint();
}

/* ---- powers of ten ---- */
static u32 to_sng(const uint8_t *c) {   /* a table constant rounded by $CSD */
    u32 keep = fac_s();
    set_d(rdc(c)); csd();
    u32 r = fac_s();
    set_s(keep);
    return r;
}
static void scale(const uint8_t *c) {
    if (G.valtyp == T_DBL) { set_arg(rdc(c)); f_fmuld(); }
    else {                              /* clobbers the low FAC bytes, as $MLSP does */
        u32 x = fac_s(), k = to_sng(c);
        set_s(k);
        f_fmuls(x);
    }
}
void f_mul10(void) { scale(DP00[1]); }
void f_div10(void) { scale(DPM01); }

static void mdp10(int p) {
    set_arg(rdc(DP00[p < 0 ? -p : p]));
    if (p < 0) f_ddivfa(); else f_fmuld();
}
void f_mdpten(int p) {
    bool sng = G.valtyp != T_DBL;
    if (sng) frcdbl();
    if (p >= 0) {
        if (EXP == 0) { set_s(0); goto done; }
        if (p >= 39) { if (sng) csd(); f_ovfls(true); return; }
    } else if (p < -38) {
        p += 38;
        if (p < -38) { set_s(0); goto done; }
        mdp10(p);
        p = -38;
    }
    mdp10(p);
done:
    if (sng) csd();
}

/* ---- polynomials ---- */
static void poly(const uint8_t *c) {
    int n = *c++;
    u32 x = fac_s();
    set_s(rdcs(c));
    while (--n) { c += 4; f_fmuls(x); f_fadds(rdcs(c)); }
}
static void polyx(const uint8_t *c) {   /* x * P(x*x) */
    u32 x = fac_s();
    f_fmuls(x);
    poly(c);
    f_fmuls(x);
}

/* ---- functions ---- */
void f_sqr(void) {
    if (MH & 0x80) fcerr();
    if (EXP == 0) return;
    u32 bx = (u32)G.dfac[4] << 8, dx = (u32)(MH << 8 | G.dfac[5]) | 0x8000;
    u32 rad = dx << 16 | bx;
    int odd = EXP & 1;
    if (odd) rad >>= 1;
    EXP = (uint8_t)((EXP >> 1) + 0100 + odd);
    u32 root = 0;
    int64_t rem = 0;
    for (int i = 0; i < 25; i++) {      /* root holds 2*r+1 style partial roots */
        rem = rem << 2 | rad >> 30;
        rad <<= 2;
        root = root << 1 | 1;
        rem -= root;
        if (rem < 0) { rem += root; root--; } else root++;
    }
    u32 c = root >> 1 & 1;
    root = (root >> 2) + c;
    G.dfac[4] = (uint8_t)root; G.dfac[5] = (uint8_t)(root >> 8);
    MH = (uint8_t)(root >> 16 & 0x7F);
}

void f_log(void) {
    if (f_sign() <= 0) fcerr();
    if (fac_s() == 0x81000000u) { set_s(0); return; }
    int n = EXP - 128;
    EXP = 128;
    u32 x = fac_s();
    poly(LOGP);
    u32 p = fac_s();
    set_s(x);
    poly(LOGQ);
    f_fdivs(p);
    u32 q = fac_s();
    f_float(n);
    f_fadds(q);
    f_fmuls(0x80317218u);
}

void f_exp(void) {
    f_fmuls(0x8138AA3Bu);
    if (EXP >= 0210) goto big;
    if (EXP < 0150) { set_s(0x81000000u); return; }
    u32 x = fac_s();
    int32_t n = f_qint();
    int e = (int)(((u32)n & 255) + 0201) & 255;
    if (e == 0) goto big;
    norms((u32)(n < 0 ? -n : n) << 8);
    f_fsubs(x);
    poly(EXPCN);
    f_fmuls((u32)e << 24);
    return;
big:
    if (MH & 0x80) { MH = 0x80; set_s(0); return; }
    MH = 0; G.fsgn = 0;
    f_ovfls(true);
}

/* range reduction works in double precision, in units of a full turn */
static void rr3(void) {                 /* ARG = int(FAC) */
    u64 x = fac_d();
    f_dint();
    set_arg(fac_d());
    set_d(x);
}
static void rr2(void) { f_fsubd(); MH ^= 0x80; }
static void rr1(void) { rr3(); rr2(); }
static void rr(void) { set_arg(rdc(IN2PI)); cds(); f_fmuld(); rr1(); }

static void sin30(void) {
    if (EXP) EXP += 2;
    rr3();
    int ah = G.arg[7], al = G.arg[6];
    bool half = ah == 0202;             /* quadrant 2 or 3: negative */
    bool odd = (ah & 1) || (al & 0100);
    rr2();
    if (odd) { set_arg(rdc(DP00[0])); f_fsubd(); }
    if (EXP >= 2) EXP -= 2; else dzero();
    csd();
    if (EXP < 0164) f_fmuls(0x83490FDBu); else polyx(SINCN);
    if (half) MH ^= 0x80;
}
void f_sin(void) {
    if (EXP < 0167) return;
    bool neg = MH & 0x80;
    MH &= 0x7F;
    rr();
    sin30();
    if (neg) MH ^= 0x80;
}
void f_cos(void) {
    MH &= 0x7F;
    rr();
    set_arg(rdc(DP00[0]));
    G.arg[7] = 0177;                    /* a quarter turn */
    f_faddd();
    rr1();
    sin30();
}
void f_tan(void) {
    u32 x = fac_s();
    f_sin();
    u32 s = fac_s();
    set_s(x);
    f_cos();
    f_fdivs(s);
}
void f_atn(void) {
    bool neg = MH & 0x80, inv = false, red = false;
    MH &= 0x7F;
    if (EXP >= 0201) { inv = true; f_fdivs(0x81000000u); }
    if (f_fcomp(0x7F0930A2u) >= 0) {    /* tan(pi/12) */
        red = true;
        u32 x = fac_s();
        f_fadds(0x815DB3D7u);           /* sqr(3) */
        u32 d = fac_s();
        set_s(x);
        poly(ATNC1);
        u32 n = fac_s();
        set_s(d);
        f_fdivs(n);
    }
    polyx(ATNC2);
    if (red) f_fadds(0x80060A92u);      /* pi/6 */
    if (inv) f_fsubs(0x81490FDBu);      /* pi/2 */
    if (neg) MH ^= 0x80;
}

/* ---- power ---- */
static void pwr_pos(u32 b) {            /* exponent (FAC) is not negative */
    u32 y = fac_s();
    f_int();
    bool whole = f_fcomp(y) == 0;
    if (whole && f_fcomp(0x90000000u) < 0) {    /* repeated multiplication */
        unsigned n = (unsigned)f_qint() & 0xFFFF;
        set_s(0x81000000u);
        for (;;) {
            bool c = n & 1;
            n >>= 1;
            if (c) f_fmuls(b);
            if (!n) return;
            u32 r = fac_s();
            set_s(b);
            f_fmuls(b);
            b = fac_s();
            set_s(r);
        }
    }
    bool neg = false;
    if (b & 0x800000) neg = f_qint() & 1;
    set_s(b & 0xFF7FFFFFu);
    f_log();
    f_fmuls(y);
    f_exp();
    if (neg) MH ^= 0x80;
}
void f_pwr(u32 b) {
    G.flgovc = 1;
    int s = f_sign();
    if (s == 0) { f_exp(); goto out; }
    if (SE(b) == 0) {
        if (s < 0) f_div0s(false); else set_s(0);
        goto out;
    }
    if (b & 0x800000) {
        if (EXP >= 0231) fcerr();
        u32 y = fac_s();
        f_int();
        int c = f_fcomp(y);
        set_s(y);
        if (c) fcerr();
    }
    if (s > 0) { pwr_pos(b); goto out; }
    MH &= 0x7F;
    u32 y = fac_s();
    pwr_pos(b);
    if (EXP) f_fdivs(0x81000000u);
    else {                              /* underflow: the inverse overflows */
        set_s(y);
        int odd = f_qint() & 1;
        G.fsgn = (uint8_t)((b >> 16 & 0xFF) & (odd ? 0x80 : 0));
        f_ovfls(true);
    }
out:
    G.flgovc = 0;
}

/* ---- random numbers ---- */
static void rnd_out(u32 s) {
    EXP = 128; G.fsgn = 0; G.valtyp = T_SNG;
    norms(s << 8);
}
static void rnd_step(void) {
    u32 s = G.rndx[0] | G.rndx[1] << 8 | G.rndx[2] << 16;
    s = (s * 214013u + 2531011u) & 0xFFFFFF;
    for (int i = 0; i < 3; i++) G.rndx[i] = (uint8_t)(s >> 8 * i);
    rnd_out(s);
}
void f_rnd(void) {
    int s = f_sign();
    if (s == 0) { rnd_out(G.rndx[0] | G.rndx[1] << 8 | G.rndx[2] << 16); return; }
    if (s < 0) memcpy(G.rndx, G.dfac + 4, 3);
    rnd_step();
}
void f_rnd_next(void) { rnd_step(); }

/* ---- integers: overflow goes to single precision ---- */
void i_add(int16_t a, int16_t b) {
    int r = a + b;
    if (r == (int16_t)r) { set_i(r); return; }
    f_float(b);
    u32 x = fac_s();
    f_float(a);
    f_fadds(x);
}
void i_sub(int16_t a, int16_t b) {      /* a - b */
    if (b == -32768) {                  /* a + 32768, back to integer if it fits */
        f_float(a);
        f_fsubs(0x90800000u);
        f_neg();
        frcint();
        return;
    }
    i_add(a, (int16_t)-b);
}
void i_mul(int16_t a, int16_t b) {
    int r = a * b;
    if (r == (int16_t)r) { set_i(r); return; }
    f_float(a);
    u32 x = fac_s();
    f_float(b);
    f_fmuls(x);
}
void i_div(int16_t a, int16_t b) {      /* a \ b */
    if (b == 0) { G.fsgn = (uint8_t)((uint16_t)a >> 8); G.valtyp = T_SNG; f_div0s(true); return; }
    if (a == -32768 && b == -1) { f_float(a); MH ^= 0x80; return; }
    set_i(a / b);
}
void i_mod(int16_t a, int16_t b) {
    if (b == 0 && a != 0) { G.fsgn = (uint8_t)((uint16_t)a >> 8); G.valtyp = T_SNG; f_div0s(true); return; }
    if (b == 0 || a == b || (a == -32768 && (b == -1 || b == 1))) { set_i(0); return; }
    set_i(a % b);
}

/* used by the formatter: half unit for rounding */
void f_addhalf(void) {
    if (G.valtyp == T_DBL) { set_arg(rdc(DHALF)); f_faddd(); }
    else f_fadds(0x80000000u);
}
