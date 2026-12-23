/* print.c - output, PRINT and WRITE. Port of parts of GIO86.ASM and FIVEO.ASM
 * (Copyright (c) Microsoft Corporation, MIT License).
 */
#include "screen.h"
#include "../hal/hal.h"

void outdo(int c) {
    if (G.to_file) file_put(c);
    else if (G.ptrfil) file_out(c);
    else echo(c);
}
void echo(int c) {
    if (!full && c != 255 && !(c == 5 && S.f_edit)) {       /* those two are for the editor only */
        if (S.csrx > S.linlen && c >= 32 && hal_wraps()) { hal_putc(13); hal_putc(10); }
        hal_putc(c);
    }
    scr_putc(c);
}
void outs(const char *s) { while (*s) outdo((uint8_t)*s++); }
void strout(bptr p) { while (rd8(p)) outdo(rd8(p++)); }
void crdo(void) { outdo(13); outdo(10); }
void crdonz(void) { if (out_col()) crdo(); }
void linprt(uint16_t v) {
    char t[6];
    int n = 0;
    do t[n++] = (char)('0' + v % 10); while (v /= 10);
    while (n) outdo(t[--n]);
}
void inprt(uint16_t line) { outs(" in "); linprt(line); }
void finprt(void) { G.to_file = false; G.ptrfil = 0; }

static void spaces(int n) { while (n-- > 0) outdo(' '); }

static void print(scan *s) {            /* width 255: lines of any length; columns are bytes, as in 1983 */
    int w = out_width(), last = (w / CLMWID - 1) * CLMWID & 255;
    bool wide = w == 255;
    G.pend = 4;
    s->p--;
    for (;;) {
        chrget(s);
        if (s->end) { crdo(); return; }
        for (;;) {                      /* items that do not ask for a new line at the end */
            if (s->end) return;
            int c = s->c;
            if (c == tUSING) { chrget(s); prinus(s); return; }
            if (c == tTAB || c == tSPC) {
                chrget(s);
                G.pend = 10;
                frmevl(s);
                G.pend = 4;
                int n = (int16_t)frqint();
                if (n <= 0) n = 0;
                else if (c == tTAB) n--;
                if (wide) n &= 255; else n %= w;
                if (rd8(s->p) != ')') snerr();
                int pos = c == tTAB ? out_col() : 0;
                if (n >= pos) spaces(n - pos);
                else { crdo(); spaces(n); }
            } else if (c == ',') {
                if (!wide && out_col() >= last) crdo(); else spaces(CLMWID - out_col() % CLMWID);
            } else if (c != ';') break;
            chrget(s);
        }
        frmevl(s);
        if (G.valtyp != T_STR) {
            chrgt2(s);
            bool comma = rd8(s->p) == ',';
            strlit(fout());
            bptr d = fac_str();
            int n = rd8(d), at = (out_col() + n) & 255;
            wr8((bptr)(rd16((bptr)(d + 1)) + n), ' ');
            /* the space after a number is left out if a comma follows and the zone is just full */
            if (!comma || (!wide && at >= last) || (at + 1) % CLMWID) wr8(d, (unsigned)(n + 1));
        }
        int n = rd8(fac_str());
        if (!wide && out_col() && (out_col() + n > 255 || out_col() + n - 1 >= w)) crdo();
        strprt();
        s->p--;
    }
}

void st_print(scan *s) {
    file_output(s);
    print(s);
    flush_output();
    finprt();
}
void st_lprint(scan *s) { to_printer(); print(s); finprt(); }

void st_write(scan *s) {
    file_output(s);
    chrgt2(s);
    if (!s->end) for (;;) {
        frmevl(s);
        if (G.valtyp == T_STR) { outdo('"'); strprt(); outdo('"'); }
        else {
            bptr t = fout();
            if (rd8(t) == ' ') t++;
            strout(t);
        }
        chrgt2(s);
        if (s->end) break;
        if (s->c != ';') { synchr(s, ','); s->p--; }
        chrget(s);
        outdo(',');
    }
    /* A random record is filled with blanks. The count is the original's: exactly two bytes left overflow. */
    int room = record_room() - 2;
    if (room >= 0) do outdo(' '); while (--room);
    crdo();
    flush_output();
    finprt();
}
