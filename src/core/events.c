/* events.c - ON KEY(n), PEN, STRIG(n), COM(n) GOSUB and the ON, OFF and STOP of each. Port of parts of BIMISC.ASM,
 * GWSTS.ASM and GWMAIN.ASM (Copyright (c) Microsoft Corporation, MIT License).
 */
#include "gw.h"
#include <string.h>

enum { ON = 1, STOP = 2, REQ = 4 };
static struct { uint8_t flag; bptr line; } ev[EVENTS];     /* TRPTBL */
int ev_waiting;                             /* ONGSBF: how many are on and have happened */

void ev_reset(void) { memset(ev, 0, sizeof ev); ev_waiting = 0; }

static void change(int i, uint8_t to) {     /* what ONTRP, OFFTRP, STPTRP, RSTTRP, REQTRP and FRETRP come to */
    ev_waiting += (to == (ON | REQ)) - (ev[i].flag == (ON | REQ));
    ev[i].flag = to;
}
bool ev_signal(int i) {                     /* EVTRP */
    if (G.curlin == DIRECT || !(ev[i].flag & ON)) return false;
    change(i, ev[i].flag | REQ);
    return true;
}
int ev_take(int i) {                        /* TSTCEV */
    int r = ev[i].flag & REQ ? -1 : 0;
    change(i, ev[i].flag & (ON | STOP));
    return r;
}
void ev_return(unsigned id) {
    if (id && ev[id - 1].flag & ON) change((int)id - 1, ev[id - 1].flag & (ON | REQ));
}

static void set(int i, int token) {         /* EVSET */
    if (token == tON) change(i, (ev[i].flag & REQ) | ON);
    else if (token == tOFF) change(i, 0);
    else if (token == tSTOP) change(i, ev[i].flag | STOP);
    else snerr();
}
static int status(scan *s) {
    if (s->end) snerr();
    int t = s->c;
    chrget(s);
    if (!s->end) snerr();
    return t;
}
void ev_one(scan *s, int id) { set(id, status(s)); }
static int number(scan *s) {
    synchr(s, '(');
    int n = getbyt(s);
    synchr(s, ')');
    return n;
}
void ev_status(scan *s, int first, int count) {     /* SEVSTT; 0 stands for all, but for STRIG 0, 2, 4, 6 are single */
    int n = number(s), t = status(s);
    if (first == EV_STRIG) n = n & 1 ? 256 : n / 2 + 1;
    if (n > count) fcerr();
    if (n) set(first + n - 1, t);
    else for (int i = 0; i < count; i++) set(first + i, t);
}

bool ev_on(scan *s) {                       /* ONGOTP */
    int x = rd8((bptr)(s->p + 1)), first, n = 1, count = 1;
    if (s->c == tKEY) { first = EV_KEY; count = KEYS_TRAPPED; }
    else if (s->c == 0xFE && x == xCOM) { first = EV_COM; count = COM_PORTS; }
    else if (s->c == 0xFF && x == fPEN) first = EV_PEN;
    else if (s->c == 0xFF && x == fSTRIG) { first = EV_STRIG; count = JOY_BUTTONS; }
    else return false;
    if (s->c != tKEY) s->p++;
    chrget(s);
    if (first != EV_PEN) {
        n = number(s);
        if (first == EV_STRIG) n = n & 1 ? 0 : n / 2 + 1;
        if (n < 1 || n > count) fcerr();
    }
    synchr(s, tGOSUB);
    uint16_t line = linget(s);
    bptr at = 0, next;
    if (line && !fndlin(line, &at, &next)) error(ERRUS);
    ev[first + n - 1].line = at;
    s->p--;
    chrget(s);
    if (!s->end) { synchr(s, ','); snerr(); }       /* a list of lines is only for other machines */
    return true;
}

bool ev_trap(scan *s) {                     /* GOTRP and GOSUB2 */
    if (G.oneflg || G.curlin == DIRECT) return false;
    for (int i = 0; i < EVENTS; i++) {
        if (ev[i].flag != (ON | REQ) || !ev[i].line) continue;
        change(i, ON | STOP);
        getstk(3);
        push16(s->p); push16(G.curlin); push16((unsigned)i + 1); push16(tGOSUB << 8);
        s->p = ev[i].line;
        G.savtxt = (bptr)(s->p - 1);
        return true;
    }
    return false;
}
