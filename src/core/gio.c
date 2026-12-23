/* gio.c - open files and their statements: OPEN, CLOSE, FIELD, GET, PUT, LSET, RSET, INPUT#, EOF, LOC, LOF, FILES,
 * KILL, NAME, and the printer and serial ports. Port of GIO86.ASM, GIODSK.ASM, GIOLPT.ASM, GIOCOM.ASM and parts of
 * DSKCOM.ASM, GIOKYB.ASM, GIOSCN.ASM, GIOCON.ASM
 * (Copyright (c) Microsoft Corporation, MIT License).
 *
 * As in the original every open file has a block above string space in G.mem; opening or closing one moves the
 * strings and the blocks below it. Only the two buffers in a block are used from there. The rest of the state is
 * in F[], where a POKE cannot damage it, and is copied into the block for programs that look (VARPTR(#n)).
 */
#include "screen.h"
#include "../hal/hal.h"
#include <string.h>

enum { SQI = 1, SQO = 2, RND = 4, APP = 8 };            /* file modes */
enum { ERRFNO = ERRBFM };               /* "File not open" has no message of its own */
enum { DISK, KYBD, SCRN, CONS, LPT, COM = LPT + 3, DEVICES = COM + COM_PORTS };       /* LPT1..3, COM1..2 */
enum { FILE0 = 256, PRINTER = 257, FILES = 258 };    /* LOAD, SAVE, LIST on a device; LPRINT, LLIST */
enum { SECTOR = 128, EOFCH = 26,
       B_NUM = 1, B_NEXT = 4, B_MODE = 6, B_CLOC = 45, B_ORCT = 47, B_BREM = 48, B_WID = 53, B_POS = 56, FDBSIZ = 57,
       B_SECT = 57, B_SIZ = 185, B_LOG = 189, B_OPS = 192, B_DAT = 194 };       /* offsets in a block */

static struct file {
    hal_file *h;
    uint64_t len;                       /* LOF */
    uint32_t rn;                        /* sector to read or write next */
    bptr at;
    uint16_t size;                      /* of the block */
    uint16_t cloc;                      /* sectors read or written so far */
    uint16_t recl, log, ops;            /* random: record length, record number, position in the record */
    uint8_t mode, dev;                  /* mode 0: not open */
    uint8_t orct, brem;                 /* bytes in the sector buffer (0 also means end of file), bytes left in it */
    uint8_t wid, pos, bakc;
    bool backed;                        /* bakc is read again */
    bool bin;                           /* a device: bytes as they are, Ctrl-Z is not the end */
} F[FILES] = {[PRINTER] = {.mode = SQO, .dev = LPT}};
static uint16_t chain[FILES];              /* open files; the last one has the lowest block */
static int n_open;
uint8_t scrn_width = 80;                /* of files opened on SCRN:; WIDTH "SCRN:" changes it, WIDTH does not */
struct column { uint8_t wid, pos; bool cr; };   /* width for files opened later, column, the last byte was a CR */
static struct column lpt[3] = {{80, 0, false}, {80, 0, false}, {80, 0, false}};
static struct { struct column col; bool cod, lf; struct file *f; } com[COM_PORTS] = {{.col.wid = 255}, {.col.wid = 255}};

static struct file *get_open(int n) { if (!F[n].mode) error(ERRFNO); return &F[n]; }
static uint8_t *sector(struct file *f) { return G.mem + f->at + B_SECT; }

static void show(struct file *f) {      /* the block, for PEEK */
    int i = 0;
    while (&F[chain[i]] != f) i++;
    wr8((bptr)(f->at + B_NUM), chain[i] & 255u);
    wr16((bptr)(f->at + B_NEXT), i ? F[chain[i - 1]].at : G.stklow);
    wr8((bptr)(f->at + B_MODE), f->mode);
    wr16((bptr)(f->at + B_CLOC), f->cloc);
    wr8((bptr)(f->at + B_ORCT), f->orct);
    wr8((bptr)(f->at + B_BREM), f->brem);
    wr8((bptr)(f->at + B_WID), f->wid);
    wr8((bptr)(f->at + B_POS), f->pos);
    if (f->dev && !f->recl) return;
    wr16((bptr)(f->at + B_SIZ), f->recl);
    wr16((bptr)(f->at + B_LOG), f->log);
    wr16((bptr)(f->at + B_OPS), f->ops);
}

/* ---- blocks ---- */
static bptr filtab(void) { return n_open ? F[chain[n_open - 1]].at : G.stklow; }

static void fix_string(bptr d, bptr si, bptr di, int by) {      /* UPDSTD */
    bptr a = rd16((bptr)(d + 1));
    if (a <= G.fretop) return;
    if (a > si) {
        if (a > di) return;
        wr8(d, 0);                      /* a FIELD variable of the closed file */
    }
    wr16((bptr)(d + 1), (unsigned)(a + by));
}
static void move_strings(bptr top, int by) {                    /* XFRSTR: everything from FRETOP up to top */
    bptr si = (bptr)(top - 1), di = (bptr)(si + by);
    size_t n = (size_t)(si - G.fretop);
    if (n) {
        memmove(G.mem + G.fretop + 1 + by, G.mem + G.fretop + 1, n);
        for (bptr p = G.vartab; p < G.arytab;) {
            int t = rd8(p);
            p = (bptr)(p + 4 + rd8((bptr)(p + 3)));
            if (t == T_STR) fix_string(p, si, di, by);
            p = (bptr)(p + t);
        }
        for (bptr p = G.arytab; p < G.strend;) {
            int t = rd8(p);
            p = (bptr)(p + 4 + rd8((bptr)(p + 3)));
            bptr next = (bptr)(p + 2 + rd16(p));
            if (t == T_STR) for (p = (bptr)(p + 3 + 2 * rd8((bptr)(p + 2))); p < next; p += STRSIZ) fix_string(p, si, di, by);
            p = next;
        }
    }
    G.fretop = (bptr)(G.fretop + by);
    G.memsiz = (bptr)(G.memsiz + by);
}
static struct file *new_file(int num, int dev, int mode, int extra, int width) {        /* INIFDB, FALLOC */
    int size = FDBSIZ + extra;
    if (size >= G.fretop - G.strend) {
        garba2();
        if (size >= G.fretop - G.strend) error(ERROM);
    }
    bptr top = filtab();
    move_strings(top, -size);
    struct file *f = &F[num];
    *f = (struct file){.at = (bptr)(top - size), .size = (uint16_t)size, .mode = (uint8_t)mode, .dev = (uint8_t)dev,
                       .orct = 1, .wid = (uint8_t)width};
    memset(G.mem + f->at, 0, (size_t)size);
    chain[n_open++] = (uint16_t)num;
    return f;
}
static void free_file(struct file *f) {                         /* FFREE */
    int i = 0;
    while (&F[chain[i]] != f) i++;
    if (G.ptrfil == chain[i]) G.ptrfil = 0;
    move_strings(f->at, f->size);
    f->mode = 0;
    for (n_open--; i < n_open; i++) { chain[i] = chain[i + 1]; F[chain[i]].at = (bptr)(F[chain[i]].at + f->size); }
}

/* ---- sectors; the results are error codes ---- */
static int read_sector(struct file *f) {
    unsigned got = 0;
    f->cloc++;
    memset(sector(f), 0, SECTOR);
    int e = hal_read(f->h, (uint64_t)f->rn++ * SECTOR, sector(f), SECTOR, &got);
    f->orct = f->brem = (uint8_t)got;
    return e;
}
static int write_sector(struct file *f, int n) {
    uint64_t at = (uint64_t)f->rn * SECTOR;
    f->orct = 0;
    int e = hal_write(f->h, at, sector(f), (unsigned)n);
    if (e) {
        if (f->mode == SQO) f->mode = SQI;                      /* so CLOSE does not run into it again */
        return e;
    }
    f->rn++;
    f->cloc++;
    if (at + (unsigned)n > f->len) f->len = at + (unsigned)n;
    return 0;
}
static int put_seq(struct file *f, int c) {
    int e = f->orct == SECTOR ? write_sector(f, SECTOR) : 0;
    if (!e) sector(f)[f->orct++] = (uint8_t)c;
    return e;
}

/* ---- printers and serial ports ---- */
static void check(int e) { if (e) error(e); }
static void lpt_raw(struct file *f, int c) {
    int e = hal_print(f->dev - LPT, c);
    if (e) lpt[f->dev - LPT].pos = 0;   /* or the end of the line would be tried again at Ok */
    check(e);
}
static void com_raw(struct file *f, int c) { check(hal_com_put(f->dev - COM, c)); }

static void col_byte(struct file *f, struct column *d, uint8_t *pos, int c) {  /* LPOUT1, CMOUT1 */
    void (*raw)(struct file *, int) = f->dev < COM ? lpt_raw : com_raw;
    if (c >= 32) ++*pos;
    else if (c == 13) *pos = 0;
    else if (c == 8 && *pos) --*pos;
    if (c != 10 || !d->cr) raw(f, c);           /* a LF after CR: it is there already */
    d->cr = c == 13;
    if (c == 13 && (f->dev >= COM ? com[f->dev - COM].lf : f == &F[PRINTER] || f->wid != 255 || f->mode != RND)) raw(f, 10);
}
static void col_out(struct file *f, struct column *d, int wid, int c) {        /* CRIFEL */
    uint8_t pos = d->pos;                       /* stays as it was if there is an error */
    if (c >= 32 && wid != 255 && pos >= wid) { col_byte(f, d, &pos, 13); col_byte(f, d, &pos, 10); }
    col_byte(f, d, &pos, c);
    d->pos = pos;
}
static void lpt_out(struct file *f, int c) {
    struct column *d = &lpt[f->dev - LPT];
    if (f->bin) lpt_raw(f, c); else col_out(f, d, f == &F[PRINTER] ? d->wid : f->wid, c);
}
static void com_out(struct file *f, int c) {
    int u = f->dev - COM;
    if (com[u].cod && f->bin) com_raw(f, c); else col_out(f, &com[u].col, f->wid, c);
}
void finlpt(void) {                     /* finish the line on LPT1 */
    if (lpt[0].pos) {
        G.ptrfil = PRINTER;
        lpt[0].pos = 0;                 /* now, or an error here would come again and again */
        crdo();
    }
    finprt();
    hal_print_flush();
}
void to_printer(void) { G.ptrfil = PRINTER; }
int printer_col(int n) { return lpt[n == 2 || n == 3 ? n - 1 : 0].pos; }       /* LPOS */
void flush_output(void) {               /* the end of a statement: what it wrote to a serial port has to go now */
    struct file *f = &F[G.ptrfil];
    if (G.ptrfil && f->dev >= COM) check(hal_com_flush(f->dev - COM));
}

static unsigned com_waiting(struct file *f, unsigned *room) {                   /* COMLOC */
    unsigned n = 0, r = 0;
    check(hal_com_state(f->dev - COM, &n, &r));
    if (room) *room = r;
    return n + f->backed;
}
void poll_com(void) {                   /* POLCOM: before every statement */
    for (int u = 0; u < COM_PORTS; u++) if (com[u].f && com_waiting(com[u].f, 0)) ev_signal(EV_COM + u);
}
static int com_get(struct file *f) {    /* COMSIN; waits */
    int c = -1;
    for (;;) {
        check(hal_com_get(f->dev - COM, &c));
        if (c >= 0) return c;
        if (full) { if (hal_tick()) scr_show(); poll_keys(); } else check_break();
        hal_idle();
    }
}

/* The options after "COMn:" - speed,parity,data,stop,RS,CSn,DSn,CDn,LF,BIN,ASC. As in PCOMOP, o[i] is the character
 * looked at last and c its value; blanks do not count. */
struct opts { const char *o; int i, c; bool end, comma; };
static void skip_to(struct opts *p) {   /* GETPR0: from o[i] on */
    p->end = p->comma = false;
    while (p->o[p->i] == ' ') p->i++;
    int c = p->c = (uint8_t)p->o[p->i];
    if (c == ',') p->comma = true;
    else if (c >= 'a') p->c = c ^ 32;
    p->end = !c;
}
static void next_opt(struct opts *p) {  /* GETPRM */
    if (p->i >= 0 && !p->o[p->i]) { p->end = true; p->comma = false; return; }
    p->i++;
    skip_to(p);
}
static void comma_opt(struct opts *p) { if (p->o[p->i] != ',') error(ERRNMF); next_opt(p); }    /* SYNPRM */
static int number_opt(struct opts *p) { /* VALGET */
    unsigned v = 0;
    for (int n = 0;; n++) {
        next_opt(p);
        if (p->c < '0' || p->c > '9' || p->end) { p->i--; return (uint16_t)v; }
        if (n == 5) error(ERRNMF);
        v = v * 10 + (unsigned)(p->c - '0');
    }
}
static void word_opt(struct opts *p, const char *rest) { for (; *rest; rest++) { next_opt(p); if (p->c != *rest) error(ERRNMF); } }
static void com_options(const char *o, struct hal_port *h, bool *bin, bool *cod, bool *lf) {
    struct opts p = {.o = o};
    bool cts = false;
    *h = (struct hal_port){.speed = 300, .bits = 7, .parity = 2, .stop = -1, .cts = 1000, .dsr = 1000};
    *bin = true;
    *cod = *lf = false;
    skip_to(&p);
    if (p.end) goto done;
    if (!p.comma) {
        p.i--;
        h->speed = number_opt(&p);
        next_opt(&p);
        if (p.end) goto done;
    }
    comma_opt(&p);
    if (p.comma) p.i--;
    else {
        const char *all = "NOEMS", *q = p.c ? strchr(all, p.c) : 0;
        if (!q) error(ERRNMF);
        h->parity = (int)(q - all);
    }
    next_opt(&p);
    if (p.end) goto done;
    comma_opt(&p);
    if (!p.comma) {
        if (p.c < '4' || p.c > '8') error(ERRNMF);
        h->bits = p.c - '0';
        next_opt(&p);
        if (p.end) goto done;
    }
    comma_opt(&p);
    if (p.comma) p.i--;
    else {
        if (p.c != '1' && p.c != '2') error(ERRNMF);
        h->stop = p.c == '2' ? 2 : 0;
        if (!h->stop) {
            next_opt(&p);
            if (p.end) goto done;
            if (p.c == '.') { next_opt(&p); if (p.c != '5') error(ERRNMF); h->stop = 1; }
            else p.i--;
        }
    }
    for (;;) {
        next_opt(&p);
        if (p.end) break;
        comma_opt(&p);
        switch (p.c) {
        case 'R': word_opt(&p, "S"); h->no_rts = true; break;
        case 'D': word_opt(&p, "S"); h->dsr = number_opt(&p); break;
        case 'C':
            next_opt(&p);
            if (p.c == 'S') { h->cts = number_opt(&p); cts = true; }
            else if (p.c == 'D') h->cd = number_opt(&p);
            else error(ERRNMF);
            break;
        case 'L': word_opt(&p, "F"); *lf = true; break;
        case 'B': case 'A':
            *bin = p.c == 'B';
            word_opt(&p, *bin ? "IN" : "SC");
            if (*cod) error(ERRNMF);
            *cod = true;
            break;
        default: error(ERRNMF);
        }
    }
done:
    if (h->no_rts && !cts) h->cts = 0;
    if (h->stop < 0) h->stop = h->speed > 110 ? 0 : h->bits <= 5 ? 1 : 2;
}

/* ---- closing ---- */
static void close_file(int num) {
    struct file *f = &F[num];
    if (!f->mode) return;
    int e = 0;
    if (f->dev == DISK) {
        int64_t cut = -1;
        if (f->mode == SQO && !(e = put_seq(f, EOFCH)) && !(e = write_sector(f, f->orct))) cut = (int64_t)f->len;
        int e2 = hal_close(f->h, cut);
        if (!e) e = e2;
    } else if (f->dev >= COM) {
        int u = f->dev - COM;
        com[u].f = 0;
        if (!f->bin && f->mode != SQI) hal_com_put(u, EOFCH);   /* an error here does not count */
        e = hal_com_close(u);
    } else if (f->dev >= LPT) hal_print_flush();
    free_file(f);
    if (e) error(e);
}
void cls_all(void) {
    if (G.nlonly) return;
    while (n_open) close_file(chain[n_open - 1]);
}
void st_close(scan *s) {
    if (s->end) { cls_all(); return; }
    for (;;) {
        if (s->c == '#') chrget(s);
        close_file(getbyt(s));
        chrgt2(s);
        if (s->c != ',') return;
        chrget(s);
    }
}

/* ---- one byte ---- */
static int next_pos(struct file *f) {   /* the next place in a random record */
    if (f->ops == f->recl) error(ERRFOV);
    return f->at + B_DAT + f->ops++;
}
static bool file_in(struct file *f, int *c) {                   /* INCHSI; false at the end of the file */
    if (f->mode == SQO) error(ERRBFM);
    if (!f->orct) return false;
    if (f->backed) { f->backed = false; *c = f->bakc; return true; }
    if (f->dev == KYBD) *c = input_byte();
    else if (f->dev >= COM) { *c = com_get(f); if (f->bin) return true; }
    else if (f->dev) error(ERRBFM);
    else if (f->mode == RND) *c = rd8((bptr)next_pos(f));
    else {
        if (!f->brem) {
            int e = read_sector(f);
            if (e) error(e);
        }
        if (!f->orct) return false;
        *c = sector(f)[f->orct - f->brem--];
    }
    if (*c != EOFCH) return true;
    f->orct = f->brem = 0;
    return false;
}
void file_out(int c) {                                          /* DSKSOT, for the file of a PRINT# */
    struct file *f = &F[G.ptrfil];
    if (f->dev >= COM) { com_out(f, c); return; }
    if (f->dev >= LPT) { lpt_out(f, c); return; }
    if (f->dev == CONS) { if (full) echo(c); else if (c != 255) hal_putc(c); return; }
    if (f->dev) { echo(c); return; }
    if (f->mode == SQI) return;                                 /* messages during INPUT# */
    if (f->mode == RND) wr8((bptr)next_pos(f), (unsigned)c);
    else {
        int e = put_seq(f, c);
        if (e) error(e);
    }
    if (c == 13) f->pos = 0;
    else if (c >= 32) f->pos++;
}
int out_col(void) {
    int dev = F[G.ptrfil].dev;
    if (!G.ptrfil || dev == SCRN || dev == KYBD) return cur_col();
    return dev >= COM ? com[dev - COM].col.pos : dev >= LPT ? lpt[dev - LPT].pos : dev ? 0 : F[G.ptrfil].pos;
}
int out_width(void) { return G.ptrfil == PRINTER ? lpt[0].wid : G.ptrfil ? F[G.ptrfil].wid : S.linlen; }
int record_room(void) {                                         /* left in the record of a WRITE#; -1: not random */
    struct file *f = &F[G.ptrfil];
    return G.ptrfil && !f->dev && f->mode == RND ? f->recl - f->ops : -1;
}

/* ---- file numbers ---- */
static int number(scan *s) {            /* POFNUM: [#]n */
    if (s->c == '#') chrget(s);
    int n = getbyt(s);
    chrgt2(s);
    if (!n) error(ERRBFN);
    return n;
}
static void select_file(scan *s, int mode) {                    /* FILGET, at a # */
    int n = number(s);
    struct file *f = get_open(n);
    if (f->mode != mode && f->mode != RND) error(ERRBFM);
    synchr(s, ',');
    G.ptrfil = (uint16_t)n;
}
void file_output(scan *s) { if (s->c == '#') select_file(s, SQO); }
void file_width(scan *s) {              /* WIDTH #n,w */
    struct file *f = get_open(number(s));
    synchr(s, ',');
    int w = getbyt(s);
    if (!w) fcerr();
    f->wid = (uint8_t)w;
}

/* ---- names ---- */
int parse_device(const char *name, int n) {     /* PARDEV: 0 for a disk file, a drive letter is part of its name */
    static const char *const NAME[] = {"KYBD", "SCRN", "CONS", "LPT1", "LPT2", "LPT3", "COM1", "COM2"};
    int k = 0;
    while (k < n && name[k] != ':') k++;
    if (k == n) return DISK;
    if (k == 1 && islet(makupl((uint8_t)name[0]))) return DISK;
    for (int i = 0; k == 4 && i < DEVICES - KYBD; i++) {
        int j = 0;
        while (j < 4 && makupl((uint8_t)name[j]) == NAME[i][j]) j++;
        if (j == 4) return KYBD + i;
    }
    error(ERRNMF);
}
bool is_screen(int dev) { return dev == SCRN; }
void device_width(int dev, int w) {     /* WIDTH "dev:",w */
    if (!dev) error(ERRNMF);
    if (dev == CONS) error(ERRBFM);
    if (dev >= COM) com[dev - COM].col.wid = (uint8_t)w;
    else if (dev >= LPT) lpt[dev - LPT].wid = (uint8_t)w;
    else scrn_width = (uint8_t)w;
}
void printer_width(int w) { device_width(LPT, w); }
int device_options(char *to, const char *name, int n) {     /* the device, and what is behind its name */
    int dev = parse_device(name, n);
    if (dev) {
        if (n - 5 >= 64) error(ERRNMF);
        memcpy(to, name + 5, (size_t)(n - 5));
        to[n - 5] = 0;
    }
    return dev;
}
static int take_name(char *to, bool pattern) {  /* the string in FAC; returns the device */
    bptr d = frestr();
    int n = rd8(d), dev = device_options(to, (const char *)G.mem + rd16((bptr)(d + 1)), n);
    if (dev) return dev;
    memcpy(to, G.mem + rd16((bptr)(d + 1)), (size_t)n);
    to[n] = 0;
    if (!n) error(ERRNMF);
    for (int i = 0; i < n; i++)
        if ((uint8_t)to[i] < 32 || (!pattern && (to[i] == '*' || to[i] == '?'))) error(ERRNMF);
    return DISK;
}
static void disk_name(scan *s, char *to, bool pattern) {        /* NAMFIL */
    frmevl(s);
    if (take_name(to, pattern) != DISK) error(ERRNMF);
    chrgt2(s);
}

/* ---- OPEN ---- */
static int start_append(struct file *f) {       /* to the end of the file, or to a Ctrl-Z in its last sector */
    if (!f->len) return 0;
    uint32_t last = (uint32_t)((f->len - 1) / SECTOR);
    f->rn = last;
    int e = read_sector(f), n = 0;
    if (e) return e;
    while (n < f->orct && sector(f)[n] != EOFCH) n++;
    f->rn = n == SECTOR ? last + 1 : last;
    f->orct = n == SECTOR ? 0 : (uint8_t)n;
    f->brem = 0;
    f->cloc = 0;
    return 0;
}
static void open_lpt(int num, const char *o, int dev, int mode, int recl) {
    bool bin = o[0] & 0xDF;
    if (bin && ((o[0] & 0xDF) != 'B' || (o[1] & 0xDF) != 'I' || (o[2] & 0xDF) != 'N' || o[3])) error(ERRNMF);
    if (mode != SQO && mode != RND) error(ERRBFM);
    new_file(num, dev, mode, recl, lpt[dev - LPT].wid)->bin = bin;
}
static void open_com(int num, const char *o, int dev, int mode, int recl) {
    struct hal_port h;
    bool bin, cod, lf;
    int u = dev - COM;
    if (com[u].f) error(ERRFAO);
    com_options(o, &h, &bin, &cod, &lf);
    com[u].cod = cod; com[u].lf = lf;
    com[u].col.pos = 0; com[u].col.cr = false;
    if (mode == RND && !recl) recl = SECTOR;
    struct file *f = new_file(num, dev, mode, mode == RND ? B_DAT - FDBSIZ + recl : 0, com[u].col.wid);
    f->recl = (uint16_t)recl;
    f->bin = bin;
    int e = hal_com_open(u, &h);
    if (e) { free_file(f); error(e); }
    com[u].f = f;
}
static void open_file(int num, const char *name, int dev, int mode, int recl) {
    if (F[num].mode) error(ERRFAO);
    if (dev == KYBD) {
        if (mode == RND) mode = SQI;
        if (mode != SQI) error(ERRBFM);
        new_file(num, dev, mode, recl, S.linlen);
        return;
    }
    if (dev == SCRN) {
        if (mode != SQO) error(ERRBFM);
        new_file(num, dev, mode, recl, scrn_width);
        return;
    }
    if (dev == CONS) {
        if (mode != SQO) error(ERRBFM);
        new_file(num, dev, mode, recl, 255);
        return;
    }
    if (dev >= COM) { open_com(num, name, dev, mode, recl); return; }
    if (dev) { open_lpt(num, name, dev, mode, recl); return; }
    if (mode == RND && !recl) recl = SECTOR;
    struct file *f = new_file(num, dev, mode, B_DAT - FDBSIZ + recl, 255);
    f->recl = (uint16_t)recl;
    f->orct = 0;                                /* also for a random file: EOF is true until the first GET */
    int e = hal_open(name, mode == SQI ? HAL_READ : mode == SQO ? HAL_CREATE : mode == APP ? HAL_APPEND : HAL_UPDATE, &f->h, &f->len);
    if (!e && (mode == SQI || mode == APP)) {
        e = mode == SQI ? read_sector(f) : start_append(f);
        if (e) hal_close(f->h, -1);
    }
    if (e) { free_file(f); error(e); }
    if (mode == APP) f->mode = SQO;
}
/* a whole program or memory image from or to a device */
void dev_open(const char *options, int dev, bool write, int bin) {
    open_file(FILE0, options, dev, write ? SQO : SQI, 0);
    if (bin >= 0) F[FILE0].bin = bin;       /* -1: as the options say */
    if (write) G.ptrfil = FILE0;
}
bool dev_get(int *c) { return file_in(&F[FILE0], c); }
void dev_binary(bool bin) { F[FILE0].bin = bin; }
void dev_close(void) { close_file(FILE0); }

static int record_length(scan *s, int mode, bool old) {
    chrgt2(s);
    if (mode != RND || s->end) return 0;
    if (old) synchr(s, ',');
    else { synchr(s, 0xFF); synchr(s, fLEN); synchr(s, tEQUL); }
    frmevl(s);
    int n = frcint();
    if (n <= 0) fcerr();
    chrgt2(s);
    return n;
}
void st_open(scan *s) {
    char name[256];
    int mode = RND, num, dev, recl;
    frmevl(s);
    chrgt2(s);
    if (s->c == ',') {                          /* OPEN mode$,[#]n,name$[,length] */
        bptr d = frestr();
        int c = rd8(d) ? rd8(rd16((bptr)(d + 1))) & 0xDF : 0;
        mode = c == 'O' ? SQO : c == 'I' ? SQI : c == 'A' ? APP : c == 'R' ? RND : 0;
        if (!mode) error(ERRBFM);
        chrget(s);
        num = number(s);
        synchr(s, ',');
        frmevl(s);
        dev = take_name(name, false);
        recl = record_length(s, mode, true);
    } else {                                    /* OPEN name$ [FOR INPUT|OUTPUT|APPEND] AS [#]n [LEN=length] */
        dev = take_name(name, false);
        if (s->c == tFOR) {
            chrget(s);
            const char *w = 0;
            if (s->c == tINPUT) { mode = SQI; chrget(s); }
            else if (s->c == 'A') { mode = APP; w = "APPEND"; }
            else { mode = SQO; w = "OUTPUT"; }
            while (w && *w) synchr(s, *w++);
        }
        synchr(s, 'A');
        synchr(s, 'S');
        num = number(s);
        recl = record_length(s, mode, false);
    }
    if (!s->end) snerr();
    open_file(num, name, dev, mode, recl);
}

/* ---- random files ---- */
void st_field(scan *s) {
    struct file *f = get_open(number(s));
    if (f->mode != RND) error(ERRBFM);
    int used = 0;
    while (rd8(s->p) == ',') {
        chrget(s);
        int n = getbyt(s);
        synchr(s, 'A');
        synchr(s, 'S');
        bptr v = ptrget(s);
        chkstr();
        if (used + n > f->recl) error(ERRFOV);
        wr8(v, (unsigned)n);
        wr16((bptr)(v + 1), (unsigned)(f->at + B_DAT + used));
        used += n;
    }
}
void st_getput(scan *s, bool put) {
    if (s->c == '(' || s->c == '@' || s->c == tSTEP || s->c == tMINU) { st_ggetput(s, put); return; }
    struct file *f = get_open(number(s));
    if (f->mode != RND) error(ERRBFM);
    bool given = !s->end;
    uint16_t n = 0;
    if (given) { synchr(s, ','); n = frmqnt(s); }
    if (f->dev) {                               /* COMRND: that many bytes from or to the port */
        if (f->dev < COM) error(ERRBFM);
        if (!given) n = f->recl;
        if (!n || n > f->recl) error(ERRFOV);   /* the original overwrites what is behind the record */
        uint8_t *rec = G.mem + f->at + B_DAT;
        for (int i = 0; i < n; i++) if (put) com_raw(f, rec[i]); else rec[i] = (uint8_t)com_get(f);
        if (put) check(hal_com_flush(f->dev - COM));
        return;
    }
    if (!given) f->log++;
    else {
        if (!n || n > 32767) error(ERRBRN);
        f->log = n;
    }
    f->ops = 0;
    uint32_t from = (uint32_t)(uint16_t)(f->log - 1) * f->recl;
    if (f->recl != SECTOR && from >= 1u << 23) fcerr();
    uint16_t sect = (uint16_t)(from / SECTOR);
    unsigned off = from % SECTOR, left = f->recl;
    uint8_t *rec = G.mem + f->at + B_DAT;
    while (left) {                              /* whole sectors are read and written, as in 1983 */
        unsigned n = SECTOR - off < left ? SECTOR - off : left;
        int e = 0;
        f->rn = f->cloc = sect;
        if (!put || n < SECTOR) e = read_sector(f);
        if (e) error(e);
        if (put) {
            memcpy(sector(f) + off, rec, n);
            f->rn = f->cloc = sect;
            e = write_sector(f, SECTOR);
            if (e) error(e);
        } else memcpy(rec, sector(f) + off, n);
        rec += n;
        left -= n;
        off = 0;
        sect++;
    }
}
void st_lset(scan *s, bool left) {
    bptr v = ptrget(s);
    chkstr();
    frmeql(s);
    bptr x = frestr();
    int n = rd8(v), nx = rd8(x);
    if (!n) return;
    bptr to = rd16((bptr)(v + 1));
    const uint8_t *from = G.mem + rd16((bptr)(x + 1));
    uint8_t copy[255];
    if (to > G.txttab && to <= G.vartab) {      /* the text is a literal in the program: leave that alone */
        memcpy(copy, from, (size_t)nx);
        from = copy;
        to = getspa(n);
        wr16((bptr)(v + 1), to);
    }
    if (nx > n) nx = n;
    if (!left) for (int i = n - nx; i > 0; i--) wr8(to++, ' ');
    for (int i = 0; i < nx; i++) wr8(to++, from[i]);
    if (left) for (int i = n - nx; i > 0; i--) wr8(to++, ' ');
}

/* ---- INPUT#, LINE INPUT#, INPUT$ ---- */
static void read_item(int one, int two) {       /* FILIND: up to one of two characters, into BUF; result in FAC */
    struct file *f = &F[G.ptrfil];
    int c, n = 0;
    bool more;
    do if (!file_in(f, &c)) error(ERRRPE); while (c == ' ' && two);
    more = true;
    if (c == '"' && one == ',') { one = two = '"'; more = file_in(f, &c); }
    while (more) {
        if (two != '"') {
            if (c == 13) { more = file_in(f, &c); if (more && c != 10) goto back; goto done; }
            bool lf = c == 10;
            while (more && c == 10) {
                if (one != ',') { wr8((bptr)(A_BUF + n++), 10); if (n == BUFLEN) goto done; }
                more = file_in(f, &c);
            }
            if (!more) break;
            if (lf && c == 13 && one) { more = file_in(f, &c); continue; }
        }
        if (c && (c == one || c == two)) break;
        if (c) { wr8((bptr)(A_BUF + n++), (unsigned)c); if (n == BUFLEN) goto done; }
        more = file_in(f, &c);
    }
    if (more && (c == '"' || c == ' ')) {       /* also skip blanks and one comma or end of line after the item */
        do more = file_in(f, &c); while (more && c == ' ');
        if (!more || c == ',') goto done;
        if (c == 13) { more = file_in(f, &c); if (!more || c == 10) goto done; }
back:
        f->bakc = (uint8_t)c;
        f->backed = true;
    }
done:
    wr8((bptr)(A_BUF + n), 0);
    if (one == ' ') {
        scan v = {.p = A_BUF - 1};
        chrget(&v);
        fin(v.p, G.valtyp == T_DBL);
    } else strlt2(A_BUF - 1, 0, two);
}
void file_input(scan *s) {
    select_file(s, SQI);
    for (;;) {
        bptr var = ptrget(s);
        int type = G.valtyp;
        if (type == T_STR) read_item(',', ',');
        else read_item(' ', ',');
        if (G.valtyp != type) docnvf(type);
        let_store(var);
        chrgt2(s);
        if (s->end) break;
        synchr(s, ',');
    }
    finprt();
}
void file_line_input(scan *s) {
    select_file(s, SQI);
    bptr var = ptrget(s);
    chkstr();
    read_item(0, 0);
    let_store(var);
    finprt();
}
int file_inputs(scan *s) {              /* the file of INPUT$(n,#f), after the comma */
    int n = number(s);
    if (get_open(n)->mode == SQO) error(ERRBFM);
    return n;
}
int file_byte(int n) {
    int c;
    if (!file_in(&F[n], &c)) error(ERRRPE);
    return c;
}

/* ---- EOF, LOC, LOF, VARPTR(#n) ---- */
static void float_of(uint64_t v) {      /* a whole number as double */
    if (v >> 56) v = (1ull << 56) - 1;
    int bits = 0;
    while (v >> bits) bits++;
    set_d(v ? (uint64_t)(128 + bits) << 56 | ((v << (56 - bits)) & ~(1ull << 55)) : 0);
    G.valtyp = T_DBL;
}
void fn_file(int fn) {
    int n = conint();
    if (!n && fn != fEOF) error(ERRBFN);
    struct file *f = get_open(n);
    if (fn == fEOF) {
        if (f->backed || !f->orct) { set_i(f->backed ? 0 : -1); return; }
        if (f->dev >= COM && f->bin) { set_i(com_waiting(f, 0) ? 0 : -1); return; }
        if (f->mode == SQO) error(ERRBFM);
        if (f->dev && f->dev != KYBD && f->dev < COM) error(ERRBFM);
        if (f->mode == RND && !f->dev) { set_i(0); return; }
        if (f->dev) {                           /* read a byte ahead, however long it takes */
            int c;
            bool more = file_in(f, &c);
            if (more) { f->bakc = (uint8_t)c; f->backed = true; }
            set_i(more ? 0 : -1);
            return;
        }
        if (!f->brem) {
            int e = read_sector(f);
            if (e) error(e);
        }
        set_i(!f->orct || sector(f)[f->orct - f->brem] == EOFCH ? -1 : 0);
        return;
    }
    if (f->dev >= COM) {
        unsigned room, n = com_waiting(f, &room);
        set_i((int)(fn == fLOC ? n : room));
        return;
    }
    if (f->dev && f->dev != KYBD) error(ERRBFM);
    if (f->dev == KYBD) set_i(fn == fLOC ? keys_queued() + f->backed : 31 - keys_queued());
    else if (fn == fLOC) set_i((int16_t)(f->mode == RND ? f->log : f->cloc));
    else float_of(f->len);
}
bptr file_block(scan *s) {
    chrget(s);
    int n = getbyt(s);
    struct file *f = get_open(n);
    show(f);
    return (bptr)(f->at + B_MODE);
}

/* ---- FILES, KILL, NAME ---- */
void st_files(scan *s) {
    char name[260] = "";
    if (!s->end) disk_name(s, name, true);
    size_t n = strlen(name);
    if (!n || name[n - 1] == ':' || name[n - 1] == '\\' || name[n - 1] == '/') memcpy(name + n, "*.*", 4);
    const char *p;
    int e = hal_find(name, &p);
    if (e) error(e);
    for (; *p; p += strlen(p) + 1) {
        if (full) { if (hal_tick()) scr_show(); poll_keys(); } else check_break();
        const char *dot = strrchr(p, '.');
        int len = (int)strlen(p), base = dot ? (int)(dot - p) : len, w = S.linlen;
        if (base && base <= 8 && len - base <= 4) {     /* NAME    .EXT */
            for (int i = 0; i < 8; i++) outdo(i < base ? (uint8_t)p[i] : ' ');
            for (int i = 0; i < 4; i++) outdo(base + i < len ? (uint8_t)p[base + i] : ' ');
        } else {                                        /* long names take more columns of 13 */
            if (cur_col() && cur_col() + len > w) crdo();
            outs(p);
            while (cur_col() % 13 != 12) outdo(' ');
        }
        if (cur_col() + 14 >= w) crdo(); else outdo(' ');
    }
    crdonz();
}
void st_kill(scan *s) {
    char name[256];
    disk_name(s, name, true);
    int e = hal_delete(name);
    if (e) error(e);
}
void st_name(scan *s) {
    char from[256], to[256];
    disk_name(s, from, false);
    int e = hal_exists(from);
    if (e) error(e);
    synchr(s, 'A');
    synchr(s, 'S');
    disk_name(s, to, false);
    e = hal_rename(from, to);
    if (e) error(e);
}
