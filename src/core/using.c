/* using.c - PRINT USING. Port of BIPRTU.ASM (Copyright (c) Microsoft Corporation, MIT License). */
#include "gw.h"

enum { F_EXP = 1, F_TRAIL = 4, F_PLUS = 8, F_DOLLAR = 16, F_STAR = 32, F_COMMA = 64, F_ON = 128 };

static bptr desc;                   /* the format string */
static int left_;                   /* characters of it not yet used */
static int at(int i) {              /* i characters ahead; -1 behind the end */
    if (i >= left_) return -1;
    return rd8((bptr)(rd16((bptr)(desc + 1)) + rd8(desc) - left_ + i));
}

void prinus(scan *s) {
    G.pend = 2;
    frmevl(s);
    chkstr();
    synchr(s, ';');
    desc = fac_str();
    bool last = false, newline = false;     /* no more values; the statement had no trailing ; or , */
    for (;;) {
        bool used = false;
        left_ = rd8(desc);
        if (!left_) fcerr();
        while (left_) {
            int c = at(0), flags = 0, nl = 0, nr = 0, width = -1;   /* width >= 0: a string field */
            if (c == '+' && left_ > 1) {
                /* a sign only counts in front of a number field */
                while (c == '+' && left_ > 1) {
                    if (flags) outdo('+');
                    flags = F_PLUS;
                    left_--;
                    c = at(0);
                }
            }
            bool number = false;
            if (c == '!') { width = 1; left_--; }
            else if (c == '&') { width = 0; left_--; }
            else if (c == '#') number = true;
            else if (left_ == 1) ;                  /* a last character is always a literal */
            else if (c == '.') number = at(1) == '#';
            else if (c == '_') {
                if (flags) outdo('+');
                outdo(at(1));
                left_ -= 2;
                continue;
            } else if (c == '\\') {
                int n = 1;
                while (at(n) == ' ') n++;
                if (at(n) == '\\') { width = n + 1; left_ -= width; }
            } else if ((c == '$' || c == '*') && at(1) == c) {
                if (c == '$') { flags |= F_DOLLAR; nl++; }
                else {
                    flags |= F_STAR;
                    nl++;
                    if (at(2) == '$') { flags |= F_DOLLAR; nl++; left_--; }
                }
                left_--;
                number = true;
            }
            if (!number && width < 0) {
                if (flags) outdo('+');
                outdo(c);
                left_--;
                continue;
            }
            if (number) {
                bool dot = c == '.';
                if (!dot) {
                    nl++; left_--;
                    while ((c = at(0)) == '#' || c == ',') {
                        if (c == ',') flags |= F_COMMA;
                        nl++; left_--;
                    }
                    dot = c == '.';
                }
                if (dot) do { nr++; left_--; } while (at(0) == '#');
                if (at(0) == '^' && at(1) == '^' && at(2) == '^' && at(3) == '^') { flags |= F_EXP; left_ -= 4; }
                if (flags & F_PLUS) nl++;
                else if (at(0) == '-') { flags |= F_TRAIL; left_--; }
                else if (at(0) == '+') { flags |= F_TRAIL | F_PLUS; left_--; }
                if (last) goto done;
                bptr keep = desc;
                int keep_left = left_;
                G.pend = 8;
                frmevl(s);
                desc = keep; left_ = keep_left;
                if (nl + nr >= 25) fcerr();
                strout(pufout(flags | F_ON, nl, nr));
            } else {
                if (flags) outdo('+');
                if (last) goto done;
                bptr keep = desc;
                int keep_left = left_;
                G.pend = 6;
                frmevl(s);
                desc = keep; left_ = keep_left;
                chkstr();
                if (width) left_of(fac_str(), width);
                int n = rd8(fac_str());
                strprt();
                while (n++ < width) outdo(' ');
            }
            chrgt2(s);
            used = true;
            if (s->end) last = newline = true;
            else {
                if (s->c != ';' && s->c != ',') snerr();
                chrget(s);
                last = s->end;
            }
        }
        if (last) break;
        if (!used) fcerr();         /* a format without any field */
    }
done:
    if (newline) crdo();
    fretm2(desc);
}
