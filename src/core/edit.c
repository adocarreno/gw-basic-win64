/* edit.c - the full-screen editor. Port of SCNEDT.ASM and the control functions of SCNDRV.ASM
 * (Copyright (c) Microsoft Corporation, MIT License).
 *
 * Every key is echoed by scr_putc; Enter reads the logical line under the cursor back from the screen.
 * fstlin/fstcol..lstlin/lstcol is the part of the screen that belongs to an INPUT statement.
 * The odd comparisons are the original's; tests/ref/edit.py checks this file against it.
 */
#include "screen.h"
#include "../hal/hal.h"
#include <string.h>

/* ---- moving inside a logical line ---- */
enum { MOVED, AT_END, AT_LIMIT };           /* AT_LIMIT: stopped by fst.. or lst..   */

static int adv(pos *p, term *t) {           /* LCSADV */
    bool limit = p->y == S.lstlin && p->x >= S.lstcol;
    *t = rdt(p->y);
    if (limit) return AT_LIMIT;
    if (is_eol(*t) && t->col <= p->x) return AT_END;
    if (csr_adv(p)) return AT_END;
    if (t->col < p->x) { p->y++; p->x = S.lft; }
    return MOVED;
}
static int reg(pos *p) {                    /* LCSREG */
    if (p->y == S.fstlin && p->x <= S.fstcol) return p->x == S.fstcol ? AT_LIMIT : AT_END;
    uint8_t y = p->y;
    if (csr_reg(p)) return AT_END;
    if (y == p->y || !is_eol(rdt(p->y))) return MOVED;
    *p = (pos){S.lft, y};
    return AT_END;
}
static pos line_start(pos p) {              /* LSTART */
    for (;;) {
        if (p.y == S.fstlin) { p.x = S.fstcol; return p; }
        if (csr_up(&p.y)) break;
        if (is_eol(rdt(p.y))) { p.y++; break; }
    }
    p.x = S.lft;
    return p;
}
static void update(pos p) {                 /* UPDPOS: the input grows with the cursor */
    uint8_t left = (uint8_t)(p.x - 1);
    if (p.y > S.lstlin && line_start(p).y <= S.lstlin) { S.lstlin = p.y; S.lstcol = left; }
    if (p.y == S.lstlin && left > S.lstcol) S.lstcol = left;
    if (p.y == S.fstlin && p.x < S.fstcol) S.fstcol = p.x;
}
static pos updated(pos p) { update(p); return p; }
static pos inside(pos p) { return rdt(p.y).col >= p.x ? updated(p) : p; }  /* WCSRET */
static pos right(pos p) { return csr_adv(&p) ? p : updated(p); }

static pos tab(pos p) {
    if (S.f_inst) {
        for (;;) {
            scr_putc(' ');
            p = (pos){S.csrx, S.csry};
            if (p.x > S.linlen || !((p.x - 1) & 7)) return p;
        }
    }
    while (p.x < S.linlen) if (!(++p.x & 7)) { p.x++; return updated(p); }
    if (p.y >= S.bot) return p;
    return updated((pos){S.lft, (uint8_t)(p.y + 1)});
}

/* ---- words ---- */
static bool gap(pos p) {                    /* ANCHK: not a letter or digit */
    int c = scr_in(p.x, p.y);
    return !((c >= '0' && c <= '9') || (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z'));
}
static bool next_word(pos *p, bool in_gap) {    /* FWDWDL: false at the end of the logical line */
    term t;
    int r;
    if (!in_gap) {
        while (!gap(*p)) if ((r = adv(p, &t)) != MOVED) goto stopped;
        goto skip;
    }
    while (gap(*p)) {
skip:   r = adv(p, &t);
        if (r != MOVED) {
stopped:    if (r != AT_LIMIT || t.col <= p->x) return false;
            S.lstlin = 255;
            goto skip;
        }
    }
    return true;
}
static pos forward_word(pos p) {
    pos old = p;
    uint8_t line = S.lstlin, col = S.lstcol;
    if (p.y == S.lstlin && p.x >= S.lstcol) S.lstlin = 255;
    bool in_gap = false, found;
    while (!(found = next_word(&p, in_gap)) && !csr_down(&p.y)) { p.x = S.lft; in_gap = true; }
    S.lstlin = line; S.lstcol = col;
    return found ? updated(p) : old;
}
static pos back_word(pos p) {
    uint8_t first = S.fstcol, last = S.lstlin;
    pos old = p;
    int r;
    if (p.x == S.fstlin && p.x <= S.fstcol) S.fstlin = 0;
    do {
        while ((r = reg(&p)) != MOVED) {
            if (r == AT_LIMIT) { S.fstlin = 0; continue; }
            do if (csr_up(&p.y)) goto done; while (!rdt(p.y).col);
            p.x = rdt(p.y).col;
            break;
        }
    } while (gap(p));
    while (reg(&p) == MOVED) if (gap(p)) { csr_adv(&p); break; }
    old = p;
done:
    S.fstcol = first; S.lstlin = last;
    return updated(old);
}

/* ---- deleting ---- */
static bool clear_part(pos p, bool keep) {  /* LCLEAR: true at the end of the input */
    if (p.y == S.lstlin) { plinit(p); return true; }
    if (p.x > S.linlen) return false;
    if (keep) plinit(p); else scroll_up(p.y);
    return false;
}
static pos truncate(pos p) {                /* LTRUNC */
    uint8_t y = p.y;
    term t = rtl(y);
    if (clear_part(p, true)) return p;
    y++;
    while (!is_eol(t)) {
        t = rtl(y);
        if (clear_part((pos){S.lft, y}, false)) break;
    }
    return p;
}

/* delete n columns at p in one screen line that ends as t says; returns its new last column */
static uint8_t delete_part(int n, pos p, term t) {      /* CDELPH */
    uint8_t end = t.col, last = t.col;
    if (p.y == S.lstlin && last > S.lstcol) last = S.lstcol;
    if (p.x > last) {
        if (t.type != T_LF) return end;
        end--;
    } else {
        uint8_t from = (uint8_t)(p.x + n);
        if (from > t.col) from = (uint8_t)(t.col + 1);
        int left = last - from;
        if (left >= 0) block((pos){from, p.y}, p, left + 1, 1);
        uint8_t blank = (uint8_t)(p.x + left + 1);
        for (int x = blank; x <= last; x++) scr_raw(' ', (uint8_t)x, p.y);
        if (p.y == S.lstlin && last >= S.lstcol) S.lstcol = (uint8_t)(S.lstcol > n ? S.lstcol - n : 0);
        else end = (uint8_t)(blank - 1);
    }
    if (p.x > end && p.x == 1 && t.type != T_EOL) {     /* nothing left: the screen line goes */
        uint8_t cur = S.cur;
        if (p.y == S.lstlin) { S.lstlin--; S.lstcol = S.lft; }
        scroll_up(p.y);
        S.cur = cur;
    }
    return end;
}
/* fill line y from column `at` with the start of the next line; returns how y ends now */
static term unwrap(uint8_t at, uint8_t y, int *count) { /* CDUNWP */
    uint8_t cur = S.cur;
    *count = 0;
    if (at > S.linlen) return (term){at, T_WRAP};
    if (y == S.lstlin && !S.lstcol) return (term){S.linlen, T_WRAP};
    int n = S.linlen - at + 1;
    y++;
    term t = rtl(y);
    if (n > t.col) n = t.col;
    if (n) {
        block((pos){S.lft, y}, (pos){at, (uint8_t)(y - 1)}, n, 1);
        if (y == S.lstlin && S.lft + n > S.lstcol) {
            S.lstcol = (uint8_t)((S.lstcol ? S.lstcol - 1 : 0) + at);
            S.lstlin--;
        }
    } else if (!is_lf(t) && !is_eol(t)) scroll_up(y);
    S.cur = cur;
    *count = n;
    uint8_t end = (uint8_t)(at + n - 1);
    if ((is_eol(t) && (!t.col || t.col == n)) || (is_lf(t) && t.col == n)) return (term){end, t.type};
    return (term){S.linlen, end == S.linlen ? T_WRAP : T_NWRAP};
}
static pos delete_chars(int n, pos p) {     /* CDELLG: n columns of the logical line */
    pos old = p;
    int moved = 0;
    term t = rtl(p.y);
    uint8_t end = delete_part(n, p, t);
    if (is_lf(t)) {
        if (end > p.x) goto finish;
        if (!end) goto out;
        end = p.x;
    } else if (is_eol(t)) goto finish;
    else {
        if (!end) goto out;
        end++;
    }
    for (;;) {
        if (p.y == S.lstlin) goto out;
        uint8_t line = S.lstlin, col = S.lstcol;
        int count;
        term u = unwrap(end, p.y, &count);
        wtt(u.col, u.type);
        if (!count) goto out;
        p.x = S.lft; p.y++; moved--;
        t = rtl(p.y);
        uint8_t line2 = S.lstlin, col2 = S.lstcol;
        S.lstlin = line; S.lstcol = col;
        end = delete_part(count, p, t);
        if (line2 != line) { S.lstlin = line2; S.lstcol = col2; }
        if (!end) {
            if (!is_eol(t)) goto out;
            u = rtl((uint8_t)(p.y - 1));
            if (is_lf(u)) { p.y--; moved++; goto out; }
            if (!is_eol(u)) wtt(u.col, T_EOL);
            scroll_up(p.y);
            goto out;
        }
        if (is_eol(t) || is_lf(t)) goto finish;
        end++;
    }
finish:
    wtt(end, t.type);
out:
    return (pos){old.x, (uint8_t)(p.y + moved)};
}
static pos delete_char(pos p) { return p.x > S.linlen ? p : delete_chars(1, p); }
static pos backspace(pos p) {
    reg(&p);
    term t = rtl(p.y);
    if (p.x > t.col) p.x = t.col < S.lft ? S.lft : t.col;
    return delete_char(p);
}
static pos delete_word(pos p) {             /* WDELET */
    if (p.x > S.linlen && csr_adv(&p)) return p;
    if (p.y == S.lstlin && p.x >= S.lstcol) return p;
    pos to = p, at = p;
    uint8_t line = S.lstlin, col = S.lstcol;
    bool found = next_word(&to, false);
    S.lstlin = line; S.lstcol = col;
    if (!found) to.x++;
    if (to.y > S.lstlin || (to.y == S.lstlin && to.x >= S.lstcol)) to = (pos){(uint8_t)(S.lstcol + 1), S.lstlin};
    if (to.y != at.y) {
        for (at.y++; at.y != to.y; to.y--) {
            term t = rtl(at.y);
            delete_part(t.col, (pos){S.lft, at.y}, t);
        }
        if (to.x > S.lft) delete_chars(to.x - 1, (pos){S.lft, at.y});
        at.y--;
        to.x = (uint8_t)(S.linlen + 1);
    }
    if (to.x > at.x) delete_chars(to.x - at.x, at);
    return p;
}

/* ---- line ends ---- */
static pos end_of_line(pos p) {             /* LAPPND */
    term t;
    while (!is_eol(t = rdt(p.y))) p.y++;
    p.x = t.col;
    if (t.col < S.linlen) return right(p);
    p.x++;
    return p;
}
static pos carriage_return(pos p) {
    term t = rdt(p.y);
    if (is_lf(t) || t.type == T_NWRAP) t.col--;
    wtt(t.col, T_EOL);
    p.x = S.lft;
    return p;
}
static pos beep_here(void) { beep(); return (pos){(uint8_t)(cur_col() + 1), S.csry}; }
static pos line_feed(pos p) {
    int moved = 0;                          /* the character that moves to the new line */
    if (!S.f_cret) { if (open_line(&p.y)) goto done; goto down; }
    if (S.f_inst && rtl(p.y).col >= p.x) {
        if (p.y == S.lstlin) return beep_here();
        moved = scr_in(p.x, p.y);
        scr_raw(' ', p.x, p.y);
        uint8_t x = p.x;
        do open_space(1, &p); while (++p.x <= S.linlen);
        p.x = x;
        plinit(p);
        if (p.y == S.bot) goto done;
    } else {
        term t = rtl(p.y);
        if (!is_lf(t)) t.col++;
        if (t.col > S.linlen) {
            if (lf_wrap(&p.y)) goto done;
            if (is_eol(t)) { rdt(p.y); wtt(S.linlen, T_WRAP); }
            p.x = S.lft;
            if (p.y == S.lstlin) { S.lstlin++; S.lstcol = p.x; }
            p.y++;
        } else {
            if (is_eol(t) && open_line(&p.y)) goto done;
            p.x = t.col;
            scr_raw(' ', p.x, p.y);
        }
    }
    rdt(p.y);
    wtt(p.x, T_LF);
    if (p.y == S.lstlin) { S.lstcol = 0; S.lstlin++; }
down:
    csr_down(&p.y);
    p.x = S.lft;
    if (moved) scr_raw(moved, p.x, p.y);
done:
    if (p.y > S.bot) p.y = S.bot;
    return p;
}
static void label_key(void) {               /* LABELK: Ctrl-T shows the next keys, then none */
    if (!S.keysw) { S.keysw = 255; S.fkfirst = 1; }
    else if (S.linlen == 40 && S.fkfirst == 1) S.fkfirst = 6;
    else S.keysw = 0;
    key_line();
}

pos control(int f, pos p) {
    if (f && f < 32 && strchr("\1\2\5\6\7\13\14\16\25\34\35\36\37", f)) S.f_inst = 0;
    switch (f) {
    case 2: return back_word(p);
    case 5: return truncate(p);
    case 6: return forward_word(p);
    case 7: return beep_here();
    case 8: return backspace(p);
    case 9: return tab(p);
    case 10: return line_feed(p);
    case 12: scr_clear();                   /* and home */ /* fall through */
    case 11: return (pos){S.lft, S.top};
    case 13: return carriage_return(p);
    case 14: return end_of_line(p);
    case 18: S.f_inst ^= 255; return p;
    case 20: label_key(); return p;
    case 21: return truncate(line_start(p));
    case 23: return delete_word(p);
    case 26:
        plinit(p);
        for (int y = p.y + 1; y <= S.bot; y++) plinit((pos){S.lft, (uint8_t)y});
        return p;
    case 28: return right(p);
    case 29: return csr_reg(&p) ? p : inside(p);
    case 30: return csr_up(&p.y) ? p : inside(p);
    case 31: return csr_down(&p.y) ? p : inside(p);
    case 32: return delete_char(p);
    default: return p;
    }
}

/* ---- reading a line ---- */
static void start_line(bool input, bool at_edit) {      /* SCNMRK */
    pos p = {S.csrx, S.csry};
    if (at_edit) p = line_start(p);
    else {
        if (!csr_up(&p.y)) {                /* what is above does not belong to this line */
            wtt(rtl(p.y).col, T_EOL);
            p.y++;
        }
        rdt(p.y);
        if (S.lt[p.y].type & T_MARK)        /* "Ok", error messages: typing over them removes them */
            for (uint8_t x = S.lft; x <= S.linlen; x++)
                if (scr_in(x, p.y) == 255) { p = truncate(line_start(p)); break; }
    }
    S.csry = p.y; S.csrx = p.x;
    if (input) {
        S.lstlin = S.fstlin = p.y;
        S.lstcol = (uint8_t)(p.x - 1);
        S.fstcol = p.x;
    } else { S.lstlin = 255; S.fstlin = 0; }
}
static int read_screen(bool input, bptr to, int max) {  /* SCNRDL: the logical line under the cursor */
    pos p = {S.csrx, S.csry};
    int n = 0;
    while (p.y != S.fstlin) {
        if (csr_up(&p.y)) break;
        if (is_eol(rdt(p.y))) { p.y++; break; }
    }
    p.x = input && p.y == S.fstlin ? S.fstcol : S.lft;
    for (;;) {
        if (input && (p.y > S.lstlin || (p.y == S.lstlin && p.x > S.lstcol))) break;
        term t = rdt(p.y);
        if (t.col < p.x || (t.col == p.x && t.type == T_NWRAP)) {
            if (is_eol(t)) break;
            p.y++; p.x = S.lft;
            continue;
        }
        wr8((bptr)(to + n++), is_lf(t) && t.col == p.x ? 10u : (unsigned)scr_in(p.x, p.y));
        if (n == max || (is_eol(t) && t.col <= p.x) || csr_adv(&p)) break;
    }
    scr_break();
    return n;
}
static int strip(int n) {                   /* blanks and line feeds at the end; keeps one, as the original does */
    int at = n - 1, count = n, c = ' ';
    if (!n) return 0;
    for (;;) {
        for (;;) {
            bool same = rd8((bptr)(A_BUF + at)) == c;
            count--;
            if (!same || !count) break;
            at--;
        }
        c = ' ';
        if (rd8((bptr)(A_BUF + at)) != ' ') {
            c = 10;
            if (rd8((bptr)(A_BUF + at)) != 10) break;
        }
        if (!(count & 255)) break;
    }
    return at + 1;
}
static void clear_flags(void) { S.f_edit = S.f_edpg = S.f_inst = S.semflg = 0; }

void inlin(bool program) {
    bool at_edit = S.f_edit == 1;
    S.f_edpg = program ? 255 : 0;
    S.f_edit = 255;
    start_line(!program, at_edit);
    for (;;) {
        S.editing = true;
        int k = keyin();
        S.editing = false;
        if (k == 13 || k == KEY_FUNC + 13) break;
        if (k & KEY_EXT) continue;
        if (k & KEY_TWO) scr_putc(k >> 8 & 255);
        scr_putc(k & 255);
    }
    int n = read_screen(!program, A_BUF, 255);
    if (program) n = strip(n);
    wr8((bptr)(A_BUF + n), 0);
    if (!S.semflg) {
        scr_putc(14);
        S.f_edit = 0;
        crdo();
    }
    clear_flags();
}
void edit_break(void) {
    clear_flags();
    S.f_edit = 14;
    scr_putc(14);
    S.f_edit = 0;
    crdo();
    G.autflg = 0;
}

/* ---- EDIT ---- */
static void clear_rest(void) {              /* LISEOL */
    if (G.to_file || G.ptrfil) return;
    uint8_t keep = S.f_edit;
    S.f_edit = 5;
    outdo(5);
    S.f_edit = keep;
}
void list_text(void) {
    for (bptr p = A_BUF; rd8(p); p++) {
        if (rd8(p) == 10) clear_rest();
        outdo(rd8(p));
    }
    clear_rest();
}
_Noreturn void edit_line(uint16_t line) {
    bptr at, next;
    G.dot = line;
    if (!fndlin(line, &at, &next)) error(ERRUS);
    S.f_edit = 1;                           /* room below for the whole line; the cursor starts at its left */
    linprt(line);
    if (rd8((bptr)(at + 4)) != 9) outdo(' ');
    buflin((bptr)(at + 4));
    list_text();
    leave(J_MAIN);
}
