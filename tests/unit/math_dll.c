/* Exposes the math package to tests/ref/mathcmp.py. */
#include "../../src/core/gw.h"
#include <string.h>
struct machine G;
static jmp_buf jb;
static int msgs;
_Noreturn void error(int c) { longjmp(jb, c); }
_Noreturn void snerr(void) { error(ERRSN); }
_Noreturn void fcerr(void) { error(ERRFC); }
_Noreturn void tmerr(void) { error(ERRTM); }
void outs(const char *s) { (void)s; msgs++; }
void echo(int c) { msgs += c == 10; }
void outdo(int c) { (void)c; }
void crdo(void) {}
int makupl(int c) { return c >= 'a' && c <= 'z' ? c - 32 : c; }

/* returns error code; fac and arg are updated in place */
__declspec(dllexport) int mathop(int op, uint8_t *fac, uint8_t *arg, uint8_t *type, uint32_t b, int *res, char *text, int p1, int p2, int p3) {
    int e = setjmp(jb);
    if (e) return e;
    msgs = 0;
    memcpy(G.dfac, fac, 8); memcpy(G.arg, arg, 8);
    G.valtyp = *type; G.flgovc = 0; G.fsgn = 0;
    *res = 0;
    switch (op) {
    case 0: f_fadds(b); break;  case 1: f_fsubs(b); break;  case 2: f_fmuls(b); break;  case 3: f_fdivs(b); break;
    case 4: f_faddd(); break;   case 5: f_fsubd(); break;   case 6: f_fmuld(); break;   case 7: f_fdivd(); break;
    case 8: *res = f_fcomp(b); break;
    case 9: *res = f_dcomp(arg_d()); break;
    case 10: f_sqr(); break; case 11: f_log(); break; case 12: f_exp(); break; case 13: f_sin(); break;
    case 14: f_cos(); break; case 15: f_tan(); break; case 16: f_atn(); break; case 17: f_pwr(b); break;
    case 18: f_vint(); break; case 19: f_fix(); break; case 20: frcsng(); break; case 21: frcdbl(); break;
    case 22: *res = frcint(); break;
    case 23: strcpy(text, (char *)G.mem + fout()); break;
    case 24: memcpy(G.mem + A_BUF, text, strlen(text) + 1); *res = fin(A_BUF, p1) - A_BUF; break;
    case 25: strcpy(text, (char *)G.mem + pufout(p1, p2, p3)); break;
    case 26: i_add((int16_t)p1, (int16_t)p2); break; case 27: i_sub((int16_t)p1, (int16_t)p2); break;
    case 28: i_mul((int16_t)p1, (int16_t)p2); break; case 29: i_div((int16_t)p1, (int16_t)p2); break;
    case 30: i_mod((int16_t)p1, (int16_t)p2); break;
    }
    memcpy(fac, G.dfac, 8); *type = G.valtyp;
    return msgs ? 100 : 0;
}
