/* sixel_test.c - the pictures of win_console.c as a terminal gets them, for tests/sixel.py.
 * usage: sixel_test columns rows cell-width cell-height points < 200 x 640 bytes > output, twice: all, then one changed line
 */
#include "../../src/hal/win_console.c"
#include <fcntl.h>
#include <io.h>

int gw_main(const char *program, bool run, const char *banner) { (void)program; (void)run; (void)banner; return 0; }
bool port_option(const WCHAR *arg) { (void)arg; return false; }
static void dump(void) { for (DWORD i = 0; i < n_out; i++) putchar(wbuf[i]); n_out = 0; }
int main(int argc, char **argv) {
    if (argc < 6) return 1;
    _setmode(0, _O_BINARY); _setmode(1, _O_BINARY);
    win_w = atoi(argv[1]); win_h = atoi(argv[2]); cell_w = atoi(argv[3]); cell_h = atoi(argv[4]); pw = atoi(argv[5]);
    if (fread(points, 1, sizeof points, stdin) != sizeof points) return 1;
    pcolor[1] = 2; pcolor[2] = 4; pcolor[3] = 14;
    all = true; paint_sixel(); dump();
    printf("|||");
    memcpy(shown, points, sizeof shown);
    all = false;
    for (int x = 0; x < 640; x++) points[100][x] = (uint8_t)(x & 1);
    paint_sixel(); dump();
    return 0;
}
