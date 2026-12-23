/* keys.c - keyboard: queue, function keys, Alt words, INKEY$, INPUT$, KEY. Port of GIOKYB.ASM and
 * parts of GWSTS.ASM and DSKCOM.ASM (Copyright (c) Microsoft Corporation, MIT License).
 */
#include "screen.h"
#include "words.h"
#include "../hal/hal.h"
#include <string.h>

enum { QSIZE = 32 };
static uint8_t queue[QSIZE];
static int q_put, q_get;
static const uint8_t *typing;               /* the rest of a function key or Alt word (CMDOFF) */
static uint8_t alt_word[16];
static uint8_t savkey, savkyf;              /* second half of a two-byte key for INPUT$ */
uint8_t strtab[10][16];

static int q_free(void) { return (q_get - 1 - q_put + 2 * QSIZE) % QSIZE; }
static void put(int c) { if (q_free()) { queue[q_put] = (uint8_t)c; q_put = (q_put + 1) % QSIZE; } }

bool keys_waiting(void) { return q_put != q_get; }
int keys_queued(void) { return QSIZE - 1 - q_free(); }
void keys_clear(void) { q_put = q_get = 0; typing = 0; }
void keys_init(void) {
    static const char *const DEFAULT[10] = {"LIST", "RUN\r", "LOAD\"", "SAVE\"", "CONT\r", ",\"LPT1:\"", "TRON\r", "TROFF\r",
                                            "KEY", "SCREEN 0,0,0\r"};
    keys_clear();
    savkey = savkyf = 0;
    memset(strtab, 0, sizeof strtab);
    for (int i = 0; i < 10; i++) memcpy(strtab[i], DEFAULT[i], strlen(DEFAULT[i]));
}

static const char ALTSCAN[] = "\x1E\x30\x2E\x20\x12\x21\x22\x23\x17\x24\x25\x26\x32\x31\x18\x19\x10\x13\x1F\x14\x16\x2F\x11\x2D\x15\x2C";
static const char *alt(int letter) {
    static const char *const ALT[26] = {"AUTO", "BSAVE", "COLOR", "DELETE", "ELSE", "FOR", "GOTO", "HEX$", "INPUT", 0, "KEY", "LOCATE",
        "MOTOR", "NEXT", "OPEN", "PRINT", 0, "RUN", "SCREEN", "THEN", "USING", "VAL", "WIDTH", "XOR", 0, 0};
    return letter >= 'A' && letter <= 'Z' ? ALT[letter - 'A'] : 0;
}
static _Noreturn void user_break(void) {
    keys_clear();
    hal_quiet();
    edit_break();
    scr_break();
    stop_program(G.curlin != DIRECT, G.savtxt);
}
static bool trapped(int k) {                /* F1..F10, cursor up, left, right, down */
    int c = k & 255;
    if (!(k & KEY_TWO)) return false;
    if ((k >> 8 & 255) == 128) return c >= 32 && c < 32 + KEYS_TRAPPED && ev_signal(EV_KEY + c - 32);
    return (k >> 8 & 255) == 255 && c >= 28 && c <= 31 && ev_signal(EV_KEY + 10 + "\2\1\0\3"[c - 28]);
}
void poll_keys(void) {                      /* POLKEY: everything typed so far goes to the queue */
    for (int k; (k = hal_key(q_free() > 3)) != KEY_NONE;) {   /* the rest waits in the host: pasted text */
        if (k == KEY_END) leave(J_EXIT);
        if (k == KEY_PAUSE) {
            scr_show();
            while ((k = hal_key(true)) == KEY_NONE || k == KEY_PAUSE) hal_wait();
            if (k == KEY_END) leave(J_EXIT);
            if (k == KEY_BREAK) user_break();
            continue;
        }
        if (k == KEY_BREAK) user_break();
        if (trapped(k)) continue;
        if (k & KEY_EXT) {
            if (q_free() < 4) continue;
            put(254);
        }
        if (k & (KEY_TWO | KEY_EXT)) {
            if (q_free() < 3) continue;
            put(k >> 8 & 255);
        }
        put(k & 255);
    }
}
static int get_byte(void) {                 /* CONIN: -1 if there is none */
    if (typing) {
        int c = *typing++;
        if (!c || !*typing) typing = 0;
        if (c) return c;
    }
    poll_keys();
    if (q_get == q_put) return -1;
    int c = queue[q_get];
    q_get = (q_get + 1) % QSIZE;
    return c;
}

static int next_key(void) {                 /* CHSNS: KEY_NONE if there is none */
    for (;;) {
        int c = get_byte(), first;
        if (c < 0) return KEY_NONE;
        if (c == 254) {
            int hi = get_byte();
            return KEY_EXT | (hi & 255) << 8 | (get_byte() & 255);
        }
        if (c != 128 && c != 255) return c;
        first = c;
        while ((c = get_byte()) < 0) {}
        if (first == 128 && c == 128) return c;
        if (first == 128 && c >= 32 && c < 42 && strtab[c - 32][0]) { typing = strtab[c - 32]; continue; }
        if (first == 128 && alt(c) && G.curlin == DIRECT) {
            const char *w = alt(c) + 1;
            size_t n = strlen(w);
            memcpy(alt_word, w, n);
            alt_word[n] = ' '; alt_word[n + 1] = 0;
            typing = alt_word;
            return c;
        }
        if (first == 128 && c >= 'A' && c <= 'Z') return KEY_EXT | ALTSCAN[c - 'A'];    /* the original shows two characters */
        return KEY_TWO | first << 8 | c;
    }
}
static int wait_key(void) {                 /* KEYSIN */
    int k = next_key();
    if (k != KEY_NONE) return k;
    scr_show();
    while ((k = next_key()) == KEY_NONE) hal_wait();
    return k;
}
int keyin(void) {
    int k;
    do k = wait_key(); while (k >= (KEY_TWO | 128 << 8 | 32) && k < (KEY_TWO | 128 << 8 | 65));    /* empty function keys */
    return k;
}

/* What a program sees: IBM PC codes, extended keys as KEY_TWO with a zero first byte (INKMAP, INFMAP) */
static int for_program(int k) {
    static const uint8_t SCAN[32] = {[2] = 115, [5] = 117, [6] = 116, [11] = 71, [12] = 119, [14] = 79, [18] = 82, [28] = 77, [29] = 75,
                                     [30] = 72, [31] = 80};
    int c = k & 255;
    if (k & KEY_EXT) return KEY_TWO | (k & 0xFFFF);
    if (!(k & KEY_TWO)) return k;
    if ((k >> 8 & 255) == 128) {
        if (c >= 32 && c < 42) return KEY_TWO | (59 + c - 32);
        if (c >= 'A' && c <= 'Z') return KEY_TWO | ALTSCAN[c - 'A'];
        return k;
    }
    if (c == 127) return KEY_TWO | 83;
    if (c == 21) return 27;
    return c < 32 && SCAN[c] ? KEY_TWO | SCAN[c] : c;
}

static int stream_key(void) {               /* redirected input: the next byte */
    int c;
    do c = hal_getc(); while (c == '\r');
    if (c < 0) leave(J_EXIT);
    return c == '\n' ? 13 : c;
}
void fn_inkey(scan *s) {
    chrget(s);
    int k = full ? next_key() : stream_key();
    if (k == KEY_NONE) {
        if (hal_tick()) scr_frame();
        hal_idle();
        set_str(A_DSEGZ);
        return;
    }
    if (full) k = for_program(k);
    int n = k & KEY_TWO ? 2 : 1;
    bptr a = getspa(n);
    if (n == 2) wr8(a, (unsigned)k >> 8 & 255);
    wr8((bptr)(a + n - 1), (unsigned)k & 255);
    stradd(n, a);
    putnew();
}
int input_byte(void) {                      /* INCHRI */
    if (!full) return stream_key();
    bool second = savkyf;
    savkyf = 0;
    if (second) return savkey;
    int k = for_program(wait_key());
    if (!(k & KEY_TWO)) return k;
    savkey = (uint8_t)k; savkyf = 255;
    return k >> 8 & 255;
}
void fn_inputs(scan *s) {                   /* INPUT$(n[,[#]f]) */
    chrget(s);
    synchr(s, '$');
    synchr(s, '(');
    int n = getbyt(s), file = 0;
    chrgt2(s);
    if (s->c == ',') {
        chrget(s);
        file = file_inputs(s);
    }
    synchr(s, ')');
    if (!n) fcerr();
    bptr a = getspa(n);
    stradd(n, a);
    for (int i = 0; i < n; i++) wr8((bptr)(a + i), (unsigned)(file ? file_byte(file) : input_byte()));
    savkey = 0;
    putnew();
}

void st_key(scan *s) {
    if (s->c == '(') { ev_status(s, EV_KEY, KEYS_TRAPPED); return; }
    if (s->c == tON || s->c == tOFF) key_line_on(s->c == tON);
    else if (s->c == tLIST) {
        for (int i = 0; i < 10; i++) {
            outdo('F'); linprt((uint16_t)(i + 1)); outdo(' ');
            for (const uint8_t *t = strtab[i]; *t; t++) outdo(*t == 13 ? 27 : *t);
            crdo();
        }
    } else {
        int key = getbyt(s);
        if (key < 1 || key > 10) fcerr();
        synchr(s, ',');
        frmevl(s);
        bptr d = frestr();
        int n = rd8(d);
        if (n > 15) n = 15;
        for (int i = 0; i < n; i++) strtab[key - 1][i] = rd8((bptr)(rd16((bptr)(d + 1)) + i));
        strtab[key - 1][n] = 0;
        if (S.keysw) key_line();
        return;
    }
    chrget(s);
}
