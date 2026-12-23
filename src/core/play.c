/* play.c - the macro language of PLAY and DRAW, PLAY, SOUND, BEEP. Port of MACLNG.ASM and parts of GWSTS.ASM
 * (Copyright (c) Microsoft Corporation, MIT License).
 */
#include "screen.h"
#include "../hal/hal.h"
#include <string.h>

/* ---- the macro language ---- */
static bptr ptr;                            /* MCLPTR, MCLLEN: what is left of the string */
static uint8_t len;

int mcl_next(void) {                        /* FETCHR: the next character in upper case, 0 at the end */
    while (len) {
        int c = rd8(ptr++);
        len--;
        if (c == ' ') continue;
        return c >= 96 ? c - 32 : c ? c : 256;      /* 256: a zero byte is not the end */
    }
    return 0;
}
int mcl_need(void) { int c = mcl_next(); if (!c) fcerr(); return c & 255; }
void mcl_back(void) { ptr--; len++; }

static void variable(void) {                /* SCNVAR: name; or the three bytes of VARPTR$ */
    int t = rd8(ptr);
    if (t < 9 && len >= 3) {
        G.valtyp = (uint8_t)t;
        vmovfm(rd16((bptr)(ptr + 1)));
        ptr += 3;
        len -= 3;
        return;
    }
    int c = mcl_need();
    if (c < 'A' || c > 'Z') fcerr();
    for (int i = 0; ; c = mcl_need()) {
        wr8((bptr)(A_BUF + i), (unsigned)c);
        if (c == ';') break;
        if (++i == 40) fcerr();
    }
    scan s = {.p = A_BUF};
    chrgt2(&s);
    eval_var(&s);
}
static uint16_t digits(int c) {             /* VALSC2: the number that starts with c */
    unsigned v = 0;
    while (c && c != ';') {
        if (c < '0' || c > '9') { mcl_back(); break; }
        v = v * 10 + (unsigned)(c - '0');
        if (v > 65535) fcerr();
        c = mcl_next();
    }
    return (uint16_t)v;
}
static uint16_t value(int c) {              /* VALSC3 */
    if (c == '=') { variable(); return (uint16_t)frcint(); }
    if (c == '+') return value(mcl_need());
    if (c == '-') return (uint16_t)-value(mcl_need());
    return digits(c);
}
uint16_t mcl_number(void) { return value(mcl_need()); }

/* commands: pairs of a letter and 1 if a number may follow. X, which runs another string, is always there. */
void macro(scan *s, const char *commands, int n, void (*run)(int c, uint16_t v, bool given)) {
    frmevl(s);
    push16(0); push16(0);
    for (;;) {
        bptr d = frestr();                  /* the string in FAC goes first */
        if (rd8(d) && rd16((bptr)(d + 1))) { push16(rd16((bptr)(d + 1))); push16(rd8(d)); }
        len = 0;                            /* so that it comes from the stack */
        for (;;) {
            int c = mcl_next();
            while (!c) {
                len = (uint8_t)pop16();
                ptr = pop16();
                if (!ptr) return;
                c = mcl_next();
            }
            c &= 127;
            if (c == 'X') break;
            int i = 0;
            while (i < n && commands[2 * i] != c) i++;
            if (i == n) fcerr();
            uint16_t v = 1;
            bool given = false;
            if (commands[2 * i + 1] && (i = mcl_next()) != 0) {
                if (i >= 'A' && i <= 'Z') mcl_back();
                else { v = value(i); given = true; }
            }
            run(c, v, given);
        }
        variable();
        push16(ptr); push16(len);
        getstk(2);
    }
}

/* ---- notes ---- */
static uint8_t beats, mscale, notelen, octave;
static bool background;

void sound_reset(void) {                    /* SNDINI */
    beats = 120; mscale = 3; notelen = 4; octave = 4;
    background = false;
    hal_quiet();
}
static void note(bool back, uint16_t hz, uint16_t time) {   /* DONOTE; time in 1/400 seconds, hz 0: silence */
    while (!hal_note(back, hz, time)) {     /* earlier notes still sound */
        if (full) {
            if (hal_tick() && S.dirty) scr_show();
            poll_keys();
        } else if (hal_break()) stop_program(true, G.savtxt);
        hal_idle();
    }
    if (full) poll_keys();
}
void beep(void) { note(false, 800, 100); }

void st_sound(scan *s) {                    /* SOUND hertz,ticks */
    frmevl(s);
    uint16_t hz = (uint16_t)frcint();
    if (hz < 37) fcerr();
    synchr(s, ',');
    frmevl(s);
    eoschk(s);
    frcsng();
    if (!G.dfac[7]) { hal_quiet(); return; }
    if (G.dfac[7] >= 0221) fcerr();
    uint32_t t = fac_s();
    f_float(22);
    f_fmuls(t);
    if (G.dfac[7] >= 0221) set_s(0x907FFF00);
    note(background, hz, frqint());
}

static void play_note(uint16_t hz, unsigned length) {       /* PPAUS2 */
    uint32_t time = 96000u / ((unsigned)beats * length);
    if (!time) return;
    int c;
    while ((c = mcl_next()) == '.') {
        time *= 3;
        if (time >> 17) fcerr();
        time = (time & 0xFFFF) >> 1;
    }
    if (c) mcl_back();
    if (!hz || mscale == 1) { note(background, hz, (uint16_t)time); return; }
    uint16_t on = (uint16_t)((time * (mscale == 2 ? 3 : 7) & 0xFFFF) >> mscale), off = (uint16_t)(time >> mscale);
    note(background, hz, on ? on : 1);
    if (off) note(background, 0, off);
}
static void play_index(int i, int oct) {    /* i: 0 a pause, 1..12 C..B; an own length may follow */
    static const uint16_t HZ[12] = {4186, 4435, 4699, 4978, 5274, 5588, 5920, 6272, 6645, 7040, 7459, 7902};
    unsigned length = notelen;
    int c = mcl_next();
    if (c) {
        unsigned v = digits(c) & 255;
        if (v > 64) fcerr();
        if (v) length = v;
    }
    unsigned hz = i ? HZ[i - 1] : 0, shift = (unsigned)(6 - oct);
    if (shift) hz = (hz >> shift) + (hz >> (shift - 1) & 1);
    play_note((uint16_t)hz, length);
}
static void play_command(int c, uint16_t v, bool given) {
    static const uint8_t XLT[15] = {9, 10, 11, 12, 255, 1, 2, 3, 4, 5, 255, 6, 7, 8, 9};
    unsigned n = v & 255;
    if (c >= 'A' && c <= 'G') {
        int i = 2 * (c - 'A') + 1, t = mcl_next();
        if (t == '#' || t == '+') i++;
        else if (t == '-') i--;
        else if (t) mcl_back();
        if (XLT[i] == 255) fcerr();
        play_index(XLT[i], octave);
        return;
    }
    if (c == 'M') {
        switch (mcl_need()) {
        case 'L': mscale = 1; break;
        case 'S': mscale = 2; break;
        case 'N': mscale = 3; break;
        case 'F': background = false; break;
        case 'B': background = true; break;
        default: fcerr();
        }
        return;
    }
    if (!given && c != 'T') fcerr();
    switch (c) {
    case 'N':
        if (n > 84) fcerr();
        if (n) play_index((int)(n - 1) % 12 + 1, (int)(n - 1) / 12); else play_index(0, octave);
        break;
    case 'O': if (n > 6) fcerr(); octave = (uint8_t)n; break;
    case 'P': if (n > 64) fcerr(); if (n) play_note(0, n); break;
    case 'T': if (n < 32) fcerr(); beats = (uint8_t)n; break;
    case 'L': if (!n || n > 64) fcerr(); notelen = (uint8_t)n; break;
    }
}
void st_play(scan *s) {
    macro(s, "A\0B\0C\0D\0E\0F\0G\0M\0N\1O\1P\1T\1L\1", 13, play_command);
}
