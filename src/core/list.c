/* list.c - tokens back to text. Port of GWLIST.ASM (Copyright (c) Microsoft Corporation, MIT License). */
#include "screen.h"
#include "words.h"
#include "../hal/hal.h"

static bptr cx;
static int room;
static bool put(int c) { wr8(cx++, (unsigned)c); return --room != 0; }

static const struct word *find(const struct word *w, int t) {
    for (; w->name; w++) if (w->token == t) return w;
    return 0;
}

void buflin(bptr p) {
    enum { QUOTE = 1, DATA = 2, REM = 4 };
    int mode = 0;
    int gap = 0;                    /* TEMPA: 0 none, 1 after a letter or digit, 255 after a word */
    cx = A_BUF; room = BUFLEN;
    prochk();
    for (;;) {
        int c = rd8(p);
        if (c == 0) break;
        if (c == '"') mode ^= QUOTE;
        else if (c == ':' && !(mode & QUOTE)) mode &= ~DATA;
        if (c < 128) {
            bool constant = c >= OCTCON && c < 32;
            if (constant || c == '.' || tstanm(c)) {
                if (gap == 255 && !put(' ')) break;
                gap = 1;
            } else gap = 0;
            if (!constant) {
                if (!put(c)) break;
                p++;
                continue;
            }
            scan s = {.p = p};
            chrgt2(&s);
            bptr t;
            if (c == OCTCON || c == HEXCON) {
                uint16_t v = (uint16_t)(G.conlo[0] | G.conlo[1] << 8);
                t = c == OCTCON ? fout_oct(v) : fout_hex(v);
                if (!put('&') || !put(c == OCTCON ? 'O' : 'H')) break;
            } else {
                if (c <= LINCON) {      /* line numbers are unsigned */
                    uint16_t v = (uint16_t)(G.conlo[0] | G.conlo[1] << 8);
                    f_float(c == PTRCON ? rd16((bptr)(v + 3)) : v);
                } else {
                    G.valtyp = G.contyp;
                    for (int i = 0; i < 8; i++) G.dfac[i] = G.conlo[G.contyp == T_DBL ? i : (i + 4) & 7];
                }
                t = fout();
            }
            int suffix = G.contyp < 4 ? 0 : G.contyp == 4 ? '!' : '#';
            if (rd8(t) == ' ') t++;
            for (int d; (d = rd8(t)) != 0; t++) {
                if (!put(d)) goto full;
                if (d == 'D' || d == 'E' || (d == '.' && G.contyp == 4)) suffix = 0;
            }
            if (suffix && !put(suffix)) break;
            p = G.contxt;
            continue;
        }
        /* a token */
        if (mode & (QUOTE | DATA) || (mode & REM && c != tSNGQ)) {
            if (!put(c)) break;
            p++;
            continue;
        }
        if (mode & REM) {               /* ":REM'" shows as "'" */
            if (!(cx >= A_BUF + 4 && rd8(cx - 1) == 'M' && rd8(cx - 2) == 'E' && rd8(cx - 3) == 'R' && rd8(cx - 4) == ':')) {
                if (!put(c)) break;
                p++;
                continue;
            }
            cx -= 4; room += 4;
        } else if (c == tDATA) mode |= DATA;
        else if (c == tREM) mode |= REM;
        const struct word *w;
        p++;
        if (c == 0xFE || c == 0xFD) {
            int t = rd8(p++);
            w = find(WORDSX, c == 0xFE ? t : F(t));
        } else {
            if (c == 0xFF) c = F(rd8(p++) | 128);
            if (c == tELSE && cx > A_BUF) { cx--; room++; }
            if (c == tWHILE && rd8(p) == tPLUS) p++;
            w = find(WORDS, c);
            if (!w && (w = find(SPECIAL, c)) != 0) {
                gap = 0;
                if (!put(w->name[0])) break;
                continue;
            }
        }
        if (!w) continue;               /* not a token of this version */
        if (gap && !put(' ')) break;
        gap = (c == tFN || c == tUSR) ? 0 : 255;
        const char *n = w->name;
        for (; *n; n++) if (!put(*n)) goto full;
        if (n[-1] == '(') gap = 0;
    }
full:
    wr8(cx, 0);
}

/* LIST: one program line after another through the output routine */
void list_range(uint16_t from, uint16_t to) {
    bptr at, next;
    fndlin(from, &at, &next);
    G.curlin = DIRECT;
    while (rd16(at)) {
        uint16_t line = rd16((bptr)(at + 2));
        if (line > to) break;
        if (full) { if (hal_tick()) scr_show(); poll_keys(); } else check_break();
        G.dot = line;
        linprt(line);
        if (rd8((bptr)(at + 4)) != 9) outdo(' ');
        next = rd16(at);
        buflin((bptr)(at + 4));
        list_text();
        crdo();
        at = next;
    }
}
