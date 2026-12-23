/* files.c - LOAD, SAVE, MERGE, RUN "file". Port of DSKCOM.ASM and GIODSK.ASM
 * (Copyright (c) Microsoft Corporation, MIT License).
 *
 * A file is read or written as a whole through hal.h, so an error in between leaves no open
 * handle behind and never a half-written program.
 */
#include "gw.h"
#include "../hal/hal.h"
#include <stdlib.h>
#include <string.h>

bool file_reading, file_run;
static uint8_t *text;
static size_t text_len, text_pos;
static bool lf_only;

static uint8_t *out;
static size_t out_len, out_cap;
static bool out_failed;
static char save_name[262];

void file_close(void) {
    dev_close();
    if (text) hal_free(text);
    text = 0;
    file_reading = file_run = false;
    free(out);
    out = 0;
    out_len = out_cap = 0;
    G.to_file = false;
}

/* ---- names ---- */
static void full_name(char *to, const char *from, size_t n) {
    if (!n) error(ERRNMF);
    if (n > 255) error(ERRNMF);
    bool dot = false;
    for (size_t i = 0; i < n; i++) {
        char c = from[i];
        if (c == '*' || c == '?' || (uint8_t)c < 32) error(ERRNMF);
        if (c == '.') dot = true;
        if (c == '\\' || c == '/' || c == ':') dot = false;
        to[i] = c;
    }
    memcpy(to + n, dot ? "" : ".BAS", dot ? 1 : 5);
}
int file_name(scan *s, char *to) {  /* returns the device; then `to` is what follows its name */
    frmevl(s);
    bptr d = frestr();
    int dev = parse_device((const char *)G.mem + rd16((bptr)(d + 1)), rd8(d));
    if (dev) device_options(to, (const char *)G.mem + rd16((bptr)(d + 1)), rd8(d));
    else full_name(to, (const char *)G.mem + rd16((bptr)(d + 1)), rd8(d));
    chrgt2(s);
    return dev;
}

/* ---- protected programs ---- */
static const uint8_t K11[12] = {0, 0x7C, 0x88, 0x59, 0x74, 0xE0, 0x97, 0x26, 0x77, 0xC4, 0x1D, 0x1E};
static const uint8_t K13[14] = {0, 0x9A, 0xF7, 0x19, 0x83, 0x24, 0x63, 0x43, 0x83, 0x75, 0xCD, 0x8D, 0x84, 0xA9};
static void code(uint8_t *p, size_t n, bool enc) {
    int a = 11, b = 13;
    for (size_t i = 0; i < n; i++) {
        p[i] = enc ? (uint8_t)(((uint8_t)(p[i] - b) ^ K11[a] ^ K13[b]) + a) : (uint8_t)(((uint8_t)(p[i] - a) ^ K13[b] ^ K11[a]) + b);
        if (--a == 0) a = 11;
        if (--b == 0) b = 13;
    }
}

/* ---- reading ---- */
static void read_file(const char *name) {
    uint8_t *data;
    size_t n;
    file_close();
    int e = hal_load(name, &data, &n);
    if (e) error(e);
    text = data;                    /* freed by file_close, also after an error */
    text_len = n; text_pos = 0;
}
static void read_device(const char *options, int dev) {     /* a program: all of it, up to a Ctrl-Z */
    int c;
    file_close();
    out_failed = false;
    dev_open(options, dev, false, false);
    if (dev_get(&c)) {
        bool binary = c >= 0xFE;                /* has no end mark: memory fills up unless the sender stops */
        dev_binary(binary);
        do {
            file_put(c);
            if (out_failed || (binary && out_len > (size_t)(G.fretop - 86 - G.txttab))) break;
        } while (dev_get(&c));
    }
    text = out; text_len = out_len; text_pos = 0;
    out = 0; out_len = out_cap = 0;
    dev_close();
    if (out_failed) error(ERROM);
}
void read_program(scan *s, char *name) {
    int dev = file_name(s, name);
    if (dev) read_device(name, dev); else read_file(name);
}
bool start_program(bool merge) {
    uint8_t *data = text;
    size_t n = text_len;
    if (!merge) scrtch();
    int kind = n ? data[0] : 0;
    if (merge && kind >= 0xFE) error(ERRBFM);
    if (kind < 0xFE) {
        uint8_t *eof = n ? memchr(data, 0x1A, n) : 0;
        if (eof) text_len = (size_t)(eof - data);
        lf_only = !text_len || !memchr(data, 13, text_len);
        file_reading = true;
        return false;
    }
    size_t room = (size_t)(G.fretop - 86 - G.txttab);
    if (--n >= room) { scrtch(); omerr(); }
    memcpy(G.mem + G.txttab, data + 1, n);
    if (kind == 0xFE) { code(G.mem + G.txttab, n, false); G.proflg = 0xFE; }
    /* zeros behind the program end every line and the chain of links, even in a damaged file */
    memset(G.mem + G.txttab + n, 0, G.fretop - (G.txttab + n));
    G.vartab = (bptr)(relink() + 2);
    runc();
    file_close();
    G.nlonly = false;
    return true;
}

bool file_line(void) {
    int n = 0;
    if (text_pos >= text_len) return false;
    while (text_pos < text_len) {
        int c = text[text_pos++];
        if (c == 13 || (lf_only && c == 10)) {
            if (c == 13 && text_pos < text_len && text[text_pos] == 10) text_pos++;
            break;
        }
        if (c == 0 || (c == 10 && n == 0)) continue;
        if (n == BUFLEN - 1) error(ERRLBO);
        wr8((bptr)(A_BUF + n++), (unsigned)c);
    }
    wr8((bptr)(A_BUF + n), 0);
    return true;
}

void load_program(const char *name, bool run) {
    char full[262];
    int dev = device_options(full, name, (int)strlen(name));
    if (dev) read_device(full, dev);
    else {
        full_name(full, name, strlen(name));
        read_file(full);
    }
    if (!start_program(false)) file_run = run;
}

void st_load(scan *s, bool run) {
    char name[262];
    read_program(s, name);
    if (!s->end) {
        synchr(s, ',');
        synchr(s, 'R');
        if (!s->end) snerr();
        run = G.nlonly = true;
    }
    bool binary = start_program(false);
    if (!binary) { file_run = run; leave(J_MAIN); }
    if (!run) leave(J_READY);
    s->p = (bptr)(G.txttab - 1);
}
void st_merge(scan *s) {
    char name[262];
    read_program(s, name);
    if (!s->end) snerr();
    start_program(true);
    leave(J_MAIN);
}

/* ---- writing ---- */
void file_put(int c) {
    if (out_len == out_cap) {
        size_t cap = out_cap ? out_cap * 2 : 65536;
        uint8_t *p = realloc(out, cap);
        if (!p) { out_failed = true; return; }
        out = p; out_cap = cap;
    }
    out[out_len++] = (uint8_t)c;
}
void file_commit(void) {
    G.to_file = false;
    file_put(0x1A);
    int e = out_failed ? ERROM : hal_save(save_name, out, out_len);
    file_close();
    if (e) error(e);
}

void st_list_file(scan *s, uint16_t from, uint16_t to) {    /* LIST a-b,"file" */
    char name[262];
    synchr(s, ',');
    int dev = file_name(s, name);
    if (!s->end) snerr();
    if (is_screen(dev)) { list_range(from, to); return; }
    if (dev) { file_close(); dev_open(name, dev, true, -1); list_range(from, to); return; }  /* closed at Ok */
    file_close();
    out_failed = false;
    memcpy(save_name, name, sizeof save_name);
    G.to_file = true;
    list_range(from, to);
    file_commit();
}

void st_save(scan *s) {
    char name[262];
    int kind = 0;
    int dev = file_name(s, name);
    if (!s->end) {
        synchr(s, ',');
        kind = s->c;
        if (kind != 'A' && kind != 'P') snerr();
        chrget(s);
        if (!s->end) snerr();
    }
    if (kind != 'P') prochk();
    if (is_screen(dev) && kind == 'A') { list_range(0, 65530); leave(J_READY); }
    if (dev && kind == 'A') { file_close(); dev_open(name, dev, true, false); list_range(0, 65530); leave(J_READY); }
    memcpy(save_name, name, sizeof save_name);
    file_close();
    out_failed = false;
    if (kind == 'A') {
        G.to_file = true;
        list_range(0, 65530);
        file_commit();
        leave(J_READY);
    }
    deptr();
    size_t n = (bptr)(G.vartab - G.txttab);
    file_put(kind == 'P' ? 0xFE : 0xFF);
    for (size_t i = 0; i < n; i++) file_put(G.mem[G.txttab + i]);
    if (kind == 'P' && !out_failed) code(out + 1, n, true);
    if (dev && !out_failed) {
        dev_open(name, dev, true, true);
        for (size_t i = 0; i <= n; i++) outdo(out[i]);
        G.ptrfil = 0;
        file_close();
        return;
    }
    file_commit();
}
