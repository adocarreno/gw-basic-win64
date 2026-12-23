/* memory.c - PEEK, POKE, BSAVE and BLOAD: BASIC's own 64 KB, the video memory of a color graphics adapter and a few
 * bytes that the BIOS of the IBM PC keeps. BSAVE and BLOAD are a port of parts of GIO86.ASM (Copyright (c) Microsoft
 * Corporation, MIT License).
 */
#include "screen.h"
#include "../hal/hal.h"
#include <stdlib.h>

/* the byte of the picture at `at`: even lines first, the odd ones from 8192 */
static uint8_t *points(unsigned at) {
    unsigned y = at % 8192 / 80 * 2 + at / 8192;
    return at < 16384 && y < 200 ? &V.px[y][at % 8192 % 80 * (8u / (unsigned)V.bits)] : 0;
}
static uint8_t *cell(unsigned at) {
    unsigned x = at / 2 % S.linlen + 1, y = at / 2 / S.linlen + 1;
    return y > ROWS ? 0 : at & 1 ? &S.at[y][x] : &S.ch[y][x];
}
int peek(uint16_t seg, uint16_t off) {
    if (seg == BASIC_SEG) return rd8(off);
    uint32_t a = (uint32_t)seg * 16 + off;
    if (a >= BASIC_SEG * 16 && a < BASIC_SEG * 16 + 65536) return rd8((bptr)a);
    if (a >= 0xB8000 && a < 0xC0000) {
        a = (a - 0xB8000) % 16384;
        if (!V.mode) { uint8_t *c = cell(a); return c ? *c : 0; }
        uint8_t *p = points(a);
        int b = 0;
        if (p) for (int i = 0; i < 8 / V.bits; i++) b = b << V.bits | p[i];
        return b;
    }
    switch (a) {
    case 0x410: return 0x2D;                /* equipment: a color display */
    case 0x449: return V.mode == 1 ? 4 : V.mode ? 6 : S.linlen == 40 ? 1 : 3;
    case 0x44A: return S.linlen;
    case 0x41A: case 0x41C: if (full) poll_keys(); return a == 0x41C && keys_waiting() ? 32 : 30;     /* equal: no key waits */
    case 0x46C: case 0x46D: case 0x46E: {   /* 18.2 a second since midnight */
        int t[6];
        hal_clock(t);
        uint32_t n = (uint32_t)((t[3] * 3600.0 + t[4] * 60 + t[5]) * 1193180 / 65536);
        return n >> 8 * (a - 0x46C) & 255;
    }
    }
    return 0;
}
void poke(uint16_t seg, uint16_t off, int v) {
    if (seg == BASIC_SEG) { wr8(off, (unsigned)v); return; }
    uint32_t a = (uint32_t)seg * 16 + off;
    if (a >= BASIC_SEG * 16 && a < BASIC_SEG * 16 + 65536) wr8((bptr)a, (unsigned)v);
    else if (a >= 0xB8000 && a < 0xC0000) {
        a = (a - 0xB8000) % 16384;
        uint8_t *p = V.mode ? points(a) : cell(a);
        if (p && !V.mode) *p = (uint8_t)v;
        else if (p) for (int i = 8 / V.bits; i--; v >>= V.bits) p[i] = (uint8_t)(v & V.max);
        S.dirty = true;
    } else if (a == 0x41A && keys_waiting()) keys_clear();     /* POKE 1050,PEEK(1052) drops waiting keys */
}

/* name[,start[,length]]; returns how many numbers there are */
static int params(scan *s, uint16_t *start, uint16_t *length) {
    s->p--;
    chrget(s);
    if (s->end) return 0;
    synchr(s, ',');
    *start = frmqnt(s);
    s->p--;
    chrget(s);
    if (s->end) return 1;
    synchr(s, ',');
    *length = frmqnt(s);
    s->p--;
    chrget(s);
    if (!s->end) snerr();
    return 2;
}
enum { MARK = 0xFD, HEAD = 7 };             /* FDH, segment 2, address 2, length 2, data, Ctrl-Z */

void st_bsave(scan *s) {
    char name[262];
    uint16_t start, n;
    prodir();
    int dev = file_name(s, name);
    if (params(s, &start, &n) != 2) snerr();
    static uint8_t b[HEAD + 65536 + 1];
    b[0] = MARK;
    b[1] = (uint8_t)G.savseg; b[2] = (uint8_t)(G.savseg >> 8);
    b[3] = (uint8_t)start; b[4] = (uint8_t)(start >> 8);
    b[5] = (uint8_t)n; b[6] = (uint8_t)(n >> 8);
    for (unsigned i = 0; i < n; i++) b[HEAD + i] = (uint8_t)peek(G.savseg, (uint16_t)(start + i));
    if (dev) {
        dev_open(name, dev, true, true);
        for (unsigned i = 0; i < HEAD + n; i++) outdo(b[i]);
        finprt();
        dev_close();
        return;
    }
    b[HEAD + n] = 26;
    int e = hal_save(name, b, HEAD + n + 1u);
    if (e) error(e);
}
static int need(void) { int c; if (!dev_get(&c)) error(ERRRPE); return c; }
static void bload_device(const char *options, int dev, int given, uint16_t seg, uint16_t start) {
    int c;
    dev_open(options, dev, false, true);
    if (need() != MARK) error(ERRBFM);
    int h[HEAD - 1];
    for (int i = 0; i < HEAD - 1; i++) h[i] = need();
    if (!given) { seg = (uint16_t)(h[0] | h[1] << 8); start = (uint16_t)(h[2] | h[3] << 8); }
    for (int i = 0, n = h[4] | h[5] << 8; i < n && dev_get(&c); i++) poke(seg, (uint16_t)(start + i), c);
    dev_close();
}
void st_bload(scan *s) {
    char name[262];
    uint16_t start = 0, n = 0, seg = G.savseg;
    prodir();
    int dev = file_name(s, name);
    int given = params(s, &start, &n);
    if (given == 2) snerr();
    if (dev) { bload_device(name, dev, given, seg, start); return; }
    uint8_t *b;
    size_t size;
    int e = hal_load(name, &b, &size);
    if (e) error(e);
    if (size < HEAD || b[0] != MARK) { hal_free(b); error(size ? ERRBFM : ERRRPE); }
    if (!given) { seg = (uint16_t)(b[1] | b[2] << 8); start = (uint16_t)(b[3] | b[4] << 8); }
    n = (uint16_t)(b[5] | b[6] << 8);
    for (unsigned i = 0; i < n && HEAD + i < size; i++) poke(seg, (uint16_t)(start + i), b[HEAD + i]);
    hal_free(b);
}
