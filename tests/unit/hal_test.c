/* hal_test.c - a screen without a screen: keys come from a file, and before each key everything visible goes to
 * another file. tests/ref/edit.py compares that with Microsoft's code.
 * Usage: edit_test keys.bin snaps.bin program.bin [ahead] */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../../src/core/screen.h"
#include "../../src/hal/hal.h"

static FILE *keys, *snaps;
static bool ready_key = true, ahead;
static uint32_t table[256], sounds = 0xFFFFFFFF;

static uint32_t crc(uint32_t r, const uint8_t *p, size_t n) { while (n--) r = r >> 8 ^ table[(r ^ *p++) & 255]; return r; }

static void snap(void) {
    uint8_t h[10] = {S.csrx, S.csry, S.f_inst, S.f_edit, S.fstlin, S.fstcol, S.lstlin, S.lstcol, S.linlen, S.keysw};
    fwrite(h, 1, 10, snaps);
    fwrite(&S.lt[1], 1, 48, snaps);
    for (int y = 1; y <= ROWS; y++) fwrite(&S.ch[y][1], 1, COLS, snaps);
    for (int y = 1; y <= ROWS; y++) fwrite(&S.at[y][1], 1, COLS, snaps);
    uint32_t sum[2] = {~crc(0xFFFFFFFF, V.px[0], sizeof V.px), ~sounds};
    uint8_t g[4] = {(uint8_t)V.mode, V.back, V.palette, V.bright};
    fwrite(sum, 4, 2, snaps);
    fwrite(g, 1, 4, snaps);
}
bool hal_screen(void) { return true; }
void hal_show(const uint8_t *ch, const uint8_t *at, int stride, int x, int y, int shape) {
    (void)ch; (void)at; (void)stride; (void)x; (void)y; (void)shape;
}
void hal_picture(const uint8_t *px, int w, const uint8_t colors[4], const uint8_t *ch, int stride, int cols) {
    (void)px; (void)w; (void)colors; (void)ch; (void)stride; (void)cols;
}
void hal_font(uint8_t f[256][8]) {              /* not letters, but the same in refrun.py */
    for (int c = 0; c < 256; c++) for (int i = 0; i < 8; i++) f[c][i] = c == ' ' ? 0 : (uint8_t)(c * 37 + i * 91);
}
bool hal_note(bool back, int hz, int time) {
    uint8_t b[5] = {back, (uint8_t)hz, (uint8_t)(hz >> 8), (uint8_t)time, (uint8_t)(time >> 8)};
    sounds = crc(sounds, b, 5);
    return true;
}
void hal_quiet(void) { sounds = crc(sounds, (const uint8_t *)"\377", 1); }
int hal_key(bool room) {
    (void)room;                             /* the original drops what does not fit */
    int32_t k;
    if (!ahead && keys_waiting()) return KEY_NONE;
    ready_key = !ready_key;
    if (ready_key) return KEY_NONE;
    snap();
    return fread(&k, 4, 1, keys) == 1 ? k : KEY_END;
}
void hal_wait(void) {}
bool hal_break(void) { return true; }          /* so that every statement looks for keys, as in 1983 */
bool hal_tick(void) { return true; }
void hal_idle(void) {}
void hal_putc(int c) { (void)c; }
void hal_flush(void) {}
int hal_getline(uint8_t *b, int n) { (void)b; (void)n; return -1; }
int hal_getc(void) { return -1; }
bool hal_wraps(void) { return false; }
int hal_load(const char *n, uint8_t **d, size_t *s) { (void)n; (void)d; (void)s; return 53; }
void hal_free(void *p) { free(p); }
int hal_save(const char *n, const uint8_t *d, size_t s) { (void)n; (void)d; (void)s; return 70; }
int hal_open(const char *n, int h, hal_file **f, uint64_t *s) { (void)n; (void)h; (void)f; (void)s; return 53; }
int hal_read(hal_file *f, uint64_t a, void *t, unsigned n, unsigned *g) { (void)f; (void)a; (void)t; (void)n; *g = 0; return 57; }
int hal_write(hal_file *f, uint64_t a, const void *s, unsigned n) { (void)f; (void)a; (void)s; (void)n; return 57; }
int hal_close(hal_file *f, int64_t c) { (void)f; (void)c; return 0; }
int hal_exists(const char *n) { (void)n; return 53; }
int hal_rename(const char *a, const char *b) { (void)a; (void)b; return 53; }
int hal_delete(const char *n) { (void)n; return 53; }
int hal_find(const char *n, const char **p) { (void)n; (void)p; return 53; }
int hal_print(int u, int c) { (void)u; (void)c; return 68; }
void hal_print_flush(void) {}
int hal_com_open(int u, const struct hal_port *p) { (void)u; (void)p; return 68; }
int hal_com_get(int u, int *c) { (void)u; *c = -1; return 57; }
int hal_com_put(int u, int c) { (void)u; (void)c; return 57; }
int hal_com_flush(int u) { (void)u; return 0; }
int hal_com_state(int u, unsigned *n, unsigned *r) { (void)u; *n = *r = 0; return 0; }
int hal_com_close(int u) { (void)u; return 0; }
void hal_pace(void) {}
void hal_clock(int t[6]) { memset(t, 0, 6 * sizeof *t); }

int main(int argc, char **argv) {
    if (argc < 4 || !(keys = fopen(argv[1], "rb")) || !(snaps = fopen(argv[2], "wb"))) return 2;
    for (uint32_t i = 0; i < 256; i++) {
        table[i] = i;
        for (int k = 0; k < 8; k++) table[i] = table[i] >> 1 ^ (table[i] & 1 ? 0xEDB88320 : 0);
    }
    ahead = argc > 4;                       /* see keysession() in tests/ref/refrun.py */
    gw_main(0, false, 0);
    fclose(snaps);
    FILE *p = fopen(argv[3], "wb");
    if (!p) return 2;
    fwrite(G.mem + G.txttab, 1, (size_t)(G.vartab - G.txttab), p);
    fclose(p);
    return 0;
}
