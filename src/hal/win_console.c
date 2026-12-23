/* win_console.c - hal.h on Windows: the terminal as screen and keyboard, redirected text, whole files, clock.
 *
 * With a console on both sides the 80 x 25 screen is drawn on the terminal's alternate buffer, so what was there
 * before comes back at the end. Text goes out as UTF-16; nothing depends on or changes the code page.
 * Redirected input and output are plain CP437 bytes.
 */
#include "win.h"
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>

#define VERSION "GW-BASIC for x64 Windows 1.0.0"

static HANDLE in, out, woken;
static bool in_con, out_con, screen;
static volatile LONG brk;
static WCHAR uni[256];
static char bbuf[4096];
static WCHAR wbuf[32768];
static DWORD n_out;
static ULONGLONG last_flush;
static DWORD in_mode, out_mode;
static void unread(const KEY_EVENT_RECORD *e);

static BOOL WINAPI on_ctrl(DWORD type) {
    if (type != CTRL_C_EVENT && type != CTRL_BREAK_EVENT) return FALSE;
    InterlockedExchange(&brk, 1);
    SetEvent(woken);
    return TRUE;
}

/* ---- output ---- */
void hal_flush(void) {
    DWORD done, at = 0;
    while (at < n_out) {
        BOOL ok = out_con ? WriteConsoleW(out, wbuf + at, n_out - at, &done, 0) : WriteFile(out, bbuf + at, n_out - at, &done, 0);
        if (!ok || !done) break;
        at += done;
    }
    n_out = 0;
    last_flush = GetTickCount64();
}
static void put(WCHAR c) {
    wbuf[n_out++] = c;
    if (n_out == sizeof wbuf / sizeof *wbuf) hal_flush();
}
static void esc(const WCHAR *format, ...) {
    WCHAR b[100];
    va_list a;
    va_start(a, format);
    _vsnwprintf(b, 100, format, a);
    va_end(a);
    for (const WCHAR *p = b; *p; p++) put(*p);
}
void hal_putc(int c) {
    if (out_con) { put(uni[c & 255]); if (c == 10) hal_flush(); return; }
    bbuf[n_out++] = (char)c;
    if (n_out == sizeof bbuf) hal_flush();
}
bool hal_wraps(void) { return out_con; }

/* ---- the screen ---- */
enum { ROWS = 25, COLS = 80 };
static uint8_t want[2][ROWS][COLS], have[2][ROWS][COLS];    /* characters and attributes */
static int cur_x = 1, cur_y = 1, cur_shape;
static bool all = true, small;                              /* repaint everything; the window is too small */

static const uint8_t RGB[16][3] = {{0, 0, 0}, {0, 0, 170}, {0, 170, 0}, {0, 170, 170}, {170, 0, 0}, {170, 0, 170}, {170, 85, 0},
    {170, 170, 170}, {85, 85, 85}, {85, 85, 255}, {85, 255, 85}, {85, 255, 255}, {255, 85, 85}, {255, 85, 255}, {255, 255, 85}, {255, 255, 255}};
static void color(int at) {
    const uint8_t *f = RGB[at & 15], *b = RGB[at >> 4 & 7];
    esc(L"\x1b[0%ls;38;2;%d;%d;%d;48;2;%d;%d;%dm", at & 128 ? L";5" : L"", f[0], f[1], f[2], b[0], b[1], b[2]);
}

/* ---- pictures ----
 * As Sixel images where the terminal can show them, in strips, and only strips that changed. Otherwise each cell of
 * 80 x 25 shows the text in it, or its upper and lower half in the average color. */
static bool picture;                                        /* the program is in SCREEN 1 or 2 */
static uint8_t points[200][640], shown[200][640], pcolor[4], shown_color[4], ptext[ROWS][COLS];
static int pw = 640, win_w, win_h;              /* points a line; the window */
static int cell_w = 10, cell_h = 20, sixel = -1;            /* Windows Terminal counts every cell as 10 x 20; -1: ask */

static void ask(void) {                                     /* what the terminal can do: CSI 16 t and CSI c */
    char b[100];
    int n = -1;
    ULONGLONG until = GetTickCount64() + 500;
    sixel = 0;
    esc(L"\x1b[16t\x1b[c");
    hal_flush();
    for (;;) {
        INPUT_RECORD r;
        DWORD got;
        ULONGLONG t = GetTickCount64();
        if (t >= until || WaitForSingleObject(in, (DWORD)(until - t)) != WAIT_OBJECT_0) return;
        if (!ReadConsoleInputW(in, &r, 1, &got) || !got) return;
        if (r.EventType != KEY_EVENT || !r.Event.KeyEvent.bKeyDown) continue;
        WCHAR c = r.Event.KeyEvent.uChar.UnicodeChar;
        if (c == 27) n = 0;
        else if (n < 0) unread(&r.Event.KeyEvent);          /* the user typed it */
        else if (c < 128 && c && n < 99) {
            b[n++] = (char)c;
            b[n] = 0;
            int h, w;
            if (c == 't') {
                if (sscanf(b, "[6;%d;%dt", &h, &w) == 2 && h > 3 && w > 1 && h < 200 && w < 200) { cell_h = h; cell_w = w; }
                n = -1;
            } else if (c == 'c') {
                sixel = strstr(b, ";4;") || strstr(b, ";4c");
                return;
            }
        }
    }
}
static int gcd(int a, int b) { return b ? gcd(b, a % b) : a; }
static void paint_sixel(void) {
    int m = 1;                                              /* a line of the picture is m high */
    while (m < 6 && 320 * (m + 1) <= win_w * cell_w && (200 * (m + 1) + 5) / 6 * 6 <= win_h * cell_h) m++;
    int w = 320 * m, h = 200 * m, strip = 6 * cell_h / gcd(6, cell_h);
    int left = (win_w - (w + cell_w - 1) / cell_w) / 2, top = (win_h - (h + cell_h - 1) / cell_h) / 2;
    for (int y0 = 0; y0 < h; y0 += strip) {
        int y1 = y0 + strip < h ? y0 + strip : h, a = y0 / m, b = (y1 - 1) / m + 1;
        if (!all && !memcmp(points[a], shown[a], (size_t)(b - a) * 640)) continue;
        esc(L"\x1b[%d;%dH\x1bP0;1;0q\"1;1;%d;%d", top + y0 / cell_h + 1, left + 1, w, y1 - y0);
        for (int i = 0; i < 4; i++) {
            const uint8_t *c = RGB[pcolor[i]];
            esc(L"#%d;2;%d;%d;%d", i, (c[0] * 100 + 127) / 255, (c[1] * 100 + 127) / 255, (c[2] * 100 + 127) / 255);
        }
        for (int y = y0; y < y1; y += 6) {
            uint8_t bits[4][1920];
            int used = 0;
            memset(bits, 0, sizeof bits);
            for (int k = 0; k < 6 && y + k < y1; k++) {
                const uint8_t *p = points[(y + k) / m];
                if (k && (y + k) / m == (y + k - 1) / m) {  /* the same line again */
                    for (int i = 0; i < 4; i++) for (int x = 0; x < w; x++) bits[i][x] |= (uint8_t)((bits[i][x] >> (k - 1) & 1) << k);
                    continue;
                }
                for (int x = 0; x < w; x++) { int c = p[x * pw / w] & 3; bits[c][x] |= (uint8_t)(1 << k); used |= 1 << c; }
            }
            for (int i = 0; i < 4; i++) {
                if (!(used >> i & 1)) continue;
                put('#'); put((WCHAR)('0' + i));
                int end = w;
                while (end && !bits[i][end - 1]) end--;
                for (int x = 0, n; x < end; x += n) {
                    for (n = 1; x + n < end && bits[i][x + n] == bits[i][x]; n++) {}
                    WCHAR c = (WCHAR)(63 + bits[i][x]);
                    if (n > 3) { esc(L"!%d", n); put(c); } else for (int j = 0; j < n; j++) put(c);
                }
                put('$');
            }
            put('-');
        }
        esc(L"\x1b\\");
    }
}
static bool letter(int y, int x, int *front, int *back) {   /* is it still what was written there, not drawn over? */
    static uint8_t font[256][8];
    if (!font['A'][3]) hal_font(font);
    const uint8_t *f = font[ptext[y][x]];
    *front = *back = -1;
    for (int i = 0; i < 8; i++) for (int j = 0; j < 8; j++) {
        int p = points[y * 8 + i][x * 8 + j], *c = f[i] >> (7 - j) & 1 ? front : back;
        if (*c < 0) *c = p; else if (*c != p) return false;
    }
    return *front >= 0 && *back >= 0 && *front != *back;
}
static void paint_blocks(void) {
    int cw = pw / COLS, text = 8 / cw;                      /* points a cell is wide; cells a character is wide */
    for (int y = 0; y < ROWS; y++) {
        if (!all && !memcmp(points[y * 8], shown[y * 8], 8 * 640)) continue;
        esc(L"\x1b[%d;1H", y + 1);
        int last[6] = {-1}, front = 0, back = 0;
        bool is_text = false;
        for (int x = 0; x < COLS; x++) {
            int c[6] = {0};
            WCHAR w = ' ';
            if (x % text == 0) is_text = letter(y, x / text, &front, &back);
            if (is_text) {
                if (x % text == 0) w = uni[ptext[y][x / text]];
                for (int k = 0; k < 3; k++) { c[k] = RGB[pcolor[front]][k]; c[3 + k] = RGB[pcolor[back]][k]; }
            } else {
                for (int i = 0; i < 8; i++) for (int j = 0; j < cw; j++)
                    for (int k = 0; k < 3; k++) c[i / 4 * 3 + k] += RGB[pcolor[points[y * 8 + i][x * cw + j]]][k];
                for (int k = 0; k < 6; k++) c[k] /= 4 * cw;
                if (memcmp(c, c + 3, 3 * sizeof *c)) w = 0x2580;
            }
            if (memcmp(c, last, sizeof c)) esc(L"\x1b[0;38;2;%d;%d;%d;48;2;%d;%d;%dm", c[0], c[1], c[2], c[3], c[4], c[5]);
            memcpy(last, c, sizeof c);
            put(w);
        }
    }
}
static void paint_picture(void) {
    if (sixel < 0) ask();
    if (memcmp(pcolor, shown_color, 4)) all = true;
    if (all) esc(L"\x1b[?25l\x1b[0m\x1b[2J");
    if (sixel) paint_sixel(); else paint_blocks();
    memcpy(shown, points, sizeof shown);
    memcpy(shown_color, pcolor, 4);
    all = false;
    hal_flush();
}
void hal_font(uint8_t f[256][8]) {                          /* the 8 x 8 font of the MS-DOS box, which Windows still has */
    HDC dc = CreateCompatibleDC(0);
    BITMAPINFO info = {.bmiHeader = {.biSize = sizeof info.bmiHeader, .biWidth = 32, .biHeight = -8, .biPlanes = 1, .biBitCount = 32}};
    uint32_t *b;
    HBITMAP bmp = CreateDIBSection(dc, &info, DIB_RGB_COLORS, (void **)&b, 0, 0);
    HFONT font = CreateFontW(8, 8, 0, 0, FW_NORMAL, 0, 0, 0, OEM_CHARSET, OUT_RASTER_PRECIS, CLIP_DEFAULT_PRECIS,
                             NONANTIALIASED_QUALITY, FIXED_PITCH | FF_MODERN, L"Terminal");
    memset(f, 0, 256 * 8);
    if (!bmp || !font) return;
    HGDIOBJ old_bmp = SelectObject(dc, bmp), old_font = SelectObject(dc, font);
    SetTextColor(dc, 0xFFFFFF);
    SetBkColor(dc, 0);
    for (int i = 1; i < 255; i++) {
        char c = (char)i;
        memset(b, 0, 32 * 8 * 4);
        TextOutA(dc, 0, 0, &c, 1);
        GdiFlush();
        for (int y = 0; y < 8; y++) for (int x = 0; x < 8; x++) if (b[y * 32 + x] & 0xFFFFFF) f[i][y] |= (uint8_t)(128 >> x);
    }
    SelectObject(dc, old_font);
    SelectObject(dc, old_bmp);
    DeleteObject(font);
    DeleteObject(bmp);
    DeleteDC(dc);
}

static void paint(void) {
    static int shape = -1;
    CONSOLE_SCREEN_BUFFER_INFO w;
    if (GetConsoleScreenBufferInfo(out, &w)) {
        bool was = small;
        int c = w.srWindow.Right - w.srWindow.Left + 1, l = w.srWindow.Bottom - w.srWindow.Top + 1;
        small = c < COLS || l < ROWS;
        if (picture && (c != win_w || l != win_h)) all = true;
        win_w = c; win_h = l;
        if (small) {
            if (!was || all) esc(L"\x1b[?25l\x1b[0m\x1b[2J\x1b[HMake this window\r\nat least 80 x 25");
            all = false;
            hal_flush();
            return;
        }
        if (was) all = true;
    }
    if (picture) { shape = -1; paint_picture(); return; }
    esc(L"\x1b[?25l");
    if (all) { esc(L"\x1b[0m\x1b[2J"); shape = -1; }
    int at = -1;
    for (int y = 0; y < ROWS; y++) {
        int x = -1;                                         /* where the terminal's cursor is on this line */
        for (int i = 0; i < COLS; i++) {
            if (!all && want[0][y][i] == have[0][y][i] && want[1][y][i] == have[1][y][i]) continue;
            if (x != i) esc(L"\x1b[%d;%dH", y + 1, i + 1);
            if (at != want[1][y][i]) color(at = want[1][y][i]);
            WCHAR c = uni[want[0][y][i]];
            put(c);
            x = c < 0x2000 || (c >= 0x2500 && c < 0x25A0) ? i + 1 : -1;     /* some fonts draw symbols two cells wide */
        }
    }
    memcpy(have, want, sizeof have);
    all = false;
    if (cur_shape) {
        if (cur_shape != shape) esc(L"\x1b[%d q", (shape = cur_shape) == 1 ? 1 : 3);     /* insert: block, else underline */
        esc(L"\x1b[%d;%dH\x1b[?25h", cur_y, cur_x);
    }
    hal_flush();
}
void hal_show(const uint8_t *ch, const uint8_t *at, int stride, int x, int y, int shape) {
    for (int i = 0; i < ROWS; i++) {
        memcpy(want[0][i], ch + (i + 1) * stride + 1, COLS);
        memcpy(want[1][i], at + (i + 1) * stride + 1, COLS);
    }
    cur_x = x; cur_y = y; cur_shape = shape;
    if (picture) { picture = false; all = true; }
    paint();
}
void hal_picture(const uint8_t *px, int w, const uint8_t colors[4], const uint8_t *ch, int stride, int cols) {
    if (!picture || w != pw) all = true;
    picture = true;
    pw = w;
    memcpy(points, px, sizeof points);
    memcpy(pcolor, colors, 4);
    for (int y = 0; y < ROWS; y++) memcpy(ptext[y], ch + y * stride, (size_t)cols);
    paint();
}
bool hal_screen(void) { return screen; }

static void hal_term(void) {
    hal_flush();
    if (screen) { esc(L"\x1b[0m\x1b[0 q\x1b[?25h\x1b[?7h\x1b[?1049l"); hal_flush(); }
    if (in_con) SetConsoleMode(in, in_mode);
    if (out_con) SetConsoleMode(out, out_mode);
}
static LONG WINAPI on_crash(EXCEPTION_POINTERS *e) { (void)e; n_out = 0; hal_term(); return EXCEPTION_CONTINUE_SEARCH; }

static void hal_init(void) {
    static const WCHAR LOW[33] = L"\0\x263A\x263B\x2665\x2666\x2663\x2660\x2022\x25D8\x25CB\x25D9\x2642\x2640\x266A\x266B\x263C"
                                 L"\x25BA\x25C4\x2195\x203C\x00B6\x00A7\x25AC\x21A8\x2191\x2193\x2192\x2190\x221F\x2194\x25B2\x25BC";
    in = GetStdHandle(STD_INPUT_HANDLE);
    out = GetStdHandle(STD_OUTPUT_HANDLE);
    woken = CreateEventW(0, FALSE, FALSE, 0);
    in_con = GetConsoleMode(in, &in_mode);
    out_con = GetConsoleMode(out, &out_mode);
    for (int i = 0; i < 256; i++) {
        char c = (char)i;
        if (i < 32) uni[i] = LOW[i];
        else MultiByteToWideChar(437, 0, &c, 1, &uni[i], 1);
    }
    uni[127] = 0x2302;
    screen = in_con && out_con &&
             SetConsoleMode(out, ENABLE_PROCESSED_OUTPUT | ENABLE_WRAP_AT_EOL_OUTPUT | ENABLE_VIRTUAL_TERMINAL_PROCESSING | DISABLE_NEWLINE_AUTO_RETURN);
    if (screen) {
        uni[0] = uni[255] = ' ';
        SetConsoleMode(in, ENABLE_WINDOW_INPUT | (in_mode & (ENABLE_EXTENDED_FLAGS | ENABLE_QUICK_EDIT_MODE)));
        esc(L"\x1b[?1049h\x1b[?7l");
    } else {
        for (const char *p = "\7\b\t\n\r"; *p; p++) uni[(int)*p] = (WCHAR)*p;
        if (in_con) SetConsoleMode(in, in_mode | ENABLE_LINE_INPUT | ENABLE_ECHO_INPUT | ENABLE_PROCESSED_INPUT);
    }
    SetConsoleCtrlHandler(0, FALSE);        /* a parent may have left Ctrl-C ignored */
    SetConsoleCtrlHandler(on_ctrl, TRUE);
    SetUnhandledExceptionFilter(on_crash);
}

/* ---- the keyboard ---- */
enum { WAITING = 1 << 16 };                 /* keys; pasted text waits here until the program reads it */
static int keys[WAITING];
static unsigned k_put, k_get;

static int map_key(const KEY_EVENT_RECORD *e) {
    static const struct { WORD vk; int plain, ctrl; } MAP[] = {
        {VK_UP, KEY_FUNC + 30, KEY_NONE}, {VK_DOWN, KEY_FUNC + 31, KEY_NONE}, {VK_LEFT, KEY_FUNC + 29, KEY_FUNC + 2},
        {VK_RIGHT, KEY_FUNC + 28, KEY_FUNC + 6}, {VK_HOME, KEY_FUNC + 11, KEY_FUNC + 12}, {VK_END, KEY_FUNC + 14, KEY_FUNC + 5},
        {VK_INSERT, KEY_FUNC + 18, KEY_NONE}, {VK_DELETE, KEY_FUNC + 127, KEY_NONE}, {VK_ESCAPE, KEY_FUNC + 21, KEY_FUNC + 21},
        {VK_PRIOR, KEY_EXT + 73, KEY_EXT + 132}, {VK_NEXT, KEY_EXT + 81, KEY_EXT + 118}};
    DWORD s = e->dwControlKeyState;
    WORD vk = e->wVirtualKeyCode;
    WCHAR c = e->uChar.UnicodeChar;
    bool shift = s & SHIFT_PRESSED, ctrl = s & (LEFT_CTRL_PRESSED | RIGHT_CTRL_PRESSED), alt = s & (LEFT_ALT_PRESSED | RIGHT_ALT_PRESSED);
    if (!e->bKeyDown && !(vk == VK_MENU && c)) return KEY_NONE;     /* Alt + digits on the keypad arrive with Alt going up */
    if (vk == VK_CANCEL || (vk == 'C' && ctrl && !alt)) return KEY_BREAK;
    if (vk == VK_PAUSE || (vk == 'S' && ctrl && !alt)) return ctrl && vk == VK_PAUSE ? KEY_BREAK : KEY_PAUSE;
    if (vk >= VK_F1 && vk <= VK_F10) {
        int n = vk - VK_F1;
        return alt ? KEY_EXT + 104 + n : ctrl ? KEY_EXT + 94 + n : shift ? KEY_EXT + 84 + n : KEY_TWO + (128 << 8) + 32 + n;
    }
    if (!(alt && c)) for (size_t i = 0; i < sizeof MAP / sizeof *MAP; i++) if (vk == MAP[i].vk) return ctrl ? MAP[i].ctrl : MAP[i].plain;
    if (alt && !ctrl && e->bKeyDown) {
        if (vk >= 'A' && vk <= 'Z') return KEY_TWO + (128 << 8) + vk;
        if (vk >= '0' && vk <= '9') return KEY_EXT + (vk == '0' ? 129 : 119 + vk - '0');
    }
    if (vk == VK_TAB && shift) return KEY_EXT + 15;
    if (!c) return KEY_NONE;
    char b;
    BOOL bad = FALSE;
    if (c < 128) return c;
    if (WideCharToMultiByte(437, WC_NO_BEST_FIT_CHARS, &c, 1, &b, 1, 0, &bad) != 1 || bad) return KEY_NONE;
    int k = (uint8_t)b;
    return k == 128 ? KEY_TWO + 0x8080 : k >= 254 ? KEY_NONE : k;   /* 254 and 255 start key codes in the core */
}
static void unread(const KEY_EVENT_RECORD *e) {
    int k = map_key(e);
    if (k == KEY_BREAK) InterlockedExchange(&brk, 1);
    else if (k != KEY_NONE && k_put - k_get < WAITING) keys[k_put++ % WAITING] = k;
}
static void pump(void) {                    /* everything the console has goes to `keys` */
    INPUT_RECORD r[128];
    DWORD n;
    while (GetNumberOfConsoleInputEvents(in, &n) && n && ReadConsoleInputW(in, r, 128, &n) && n) {
        for (DWORD i = 0; i < n; i++) {
            if (r[i].EventType == WINDOW_BUFFER_SIZE_EVENT) { all = true; paint(); }
            if (r[i].EventType != KEY_EVENT) continue;
            int k = map_key(&r[i].Event.KeyEvent);
            if (k == KEY_BREAK) InterlockedExchange(&brk, 1);
            else if (k != KEY_NONE)
                for (int j = r[i].Event.KeyEvent.wRepeatCount; j > 0 && k_put - k_get < WAITING; j--) keys[k_put++ % WAITING] = k;
        }
    }
}
int hal_key(bool room) {
    pump();
    if (InterlockedExchange(&brk, 0)) { k_get = k_put; return KEY_BREAK; }
    return room && k_get != k_put ? keys[k_get++ % WAITING] : KEY_NONE;
}
void hal_wait(void) {
    HANDLE h[2] = {in, woken};
    if (k_get == k_put && !brk) WaitForMultipleObjects(2, h, FALSE, INFINITE);
}
bool hal_break(void) {
    if (!screen) {
        if (n_out && out_con && GetTickCount64() - last_flush > 15) hal_flush();
        return brk && InterlockedExchange(&brk, 0);
    }
    pump();
    return brk || k_get != k_put;
}
bool hal_tick(void) {
    static ULONGLONG last;
    ULONGLONG t = GetTickCount64();
    if (t == last) return false;            /* it moves about 64 times a second */
    last = t;
    return true;
}
void hal_idle(void) {                       /* a loop that only waits for a key need not use a whole processor */
    static LARGE_INTEGER last, hz;
    LARGE_INTEGER t;
    if (!hz.QuadPart) QueryPerformanceFrequency(&hz);
    QueryPerformanceCounter(&t);
    if ((t.QuadPart - last.QuadPart) * 20000 < hz.QuadPart) WaitForSingleObject(screen ? in : woken, 1);
    QueryPerformanceCounter(&last);
}

/* ---- redirected input ---- */
static int in_byte(void) {
    static uint8_t b[4096];
    static DWORD n, at;
    if (at == n) {
        at = 0;
        if (!ReadFile(in, b, sizeof b, &n, 0)) n = 0;
        if (!n) return -1;
    }
    return b[at++];
}

int hal_getc(void) { hal_flush(); return in_byte(); }
int hal_getline(uint8_t *buf, int max) {
    int n = 0;
    hal_flush();
    if (InterlockedExchange(&brk, 0)) return -2;
    if (!in_con) {
        int c = in_byte();
        if (c < 0) return -1;
        for (; c >= 0 && c != '\n'; c = in_byte()) if (c != '\r' && n < max) buf[n++] = (uint8_t)c;
        return n;
    }
    for (;;) {
        WCHAR w[512];
        DWORD got = 0;
        SetLastError(0);
        BOOL ok = ReadConsoleW(in, w, 512, &got, 0);
        if (!got) {
            bool stop = GetLastError() == ERROR_OPERATION_ABORTED;
            for (int i = 0; stop && !brk && i < 20; i++) Sleep(5);  /* the handler runs in its own thread */
            if (InterlockedExchange(&brk, 0) || (ok && stop)) return -2;
            return -1;
        }
        for (DWORD i = 0; i < got; i++) {
            if (w[i] == '\n') return n;
            if (w[i] == '\r') continue;
            char c;
            BOOL bad = FALSE;
            if (w[i] < 128) c = (char)w[i];
            else if (WideCharToMultiByte(437, WC_NO_BEST_FIT_CHARS, &w[i], 1, &c, 1, 0, &bad) != 1 || bad) c = '?';
            if (n < max) buf[n++] = (uint8_t)c;
        }
    }
}

/* ---- files; the numbers are GW-BASIC error codes ---- */
static int code(DWORD e, bool save) {
    switch (e) {
    case ERROR_FILE_NOT_FOUND: return 53;
    case ERROR_PATH_NOT_FOUND: return save ? 64 : 53;
    case ERROR_INVALID_NAME: case ERROR_BAD_PATHNAME: case ERROR_FILENAME_EXCED_RANGE: return 64;
    case ERROR_DISK_FULL: case ERROR_HANDLE_DISK_FULL: return 61;
    case ERROR_WRITE_PROTECT: return 70;
    case ERROR_ACCESS_DENIED: return save ? 70 : 57;
    case ERROR_NOT_READY: return 71;
    case ERROR_SHARING_VIOLATION: case ERROR_LOCK_VIOLATION: return 55;
    case ERROR_ALREADY_EXISTS: case ERROR_FILE_EXISTS: return 58;
    case ERROR_NOT_SAME_DEVICE: return 74;
    default: return 57;
    }
}
bool win_utf8;
/* Text programs start with a byte below 253. In UTF-8 they are translated on the way; other characters become "?". */
static uint8_t *recode(const uint8_t *p, size_t *n, UINT from, UINT to) {
    int len = (int)*n, chars;
    WCHAR *w = malloc((*n + 1) * sizeof *w);
    uint8_t *q = malloc(*n * 3 + 1);
    if (!w || !q) { free(w); free(q); return 0; }
    chars = MultiByteToWideChar(from, 0, (const char *)p, len, w, len);
    int skip = chars && w[0] == 0xFEFF;
    *n = (size_t)WideCharToMultiByte(to, to == CP_UTF8 ? 0 : WC_NO_BEST_FIT_CHARS, w + skip, chars - skip, (char *)q, len * 3 + 1, 0, 0);
    free(w);
    return q;
}
static bool wide(const char *name, WCHAR *w, int n) { return MultiByteToWideChar(437, 0, name, -1, w, n) != 0; }

int hal_load(const char *name, uint8_t **data, size_t *size) {
    WCHAR w[300];
    if (!wide(name, w, 300)) return 64;
    HANDLE f = CreateFileW(w, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, 0, OPEN_EXISTING, 0, 0);
    if (f == INVALID_HANDLE_VALUE) return code(GetLastError(), false);
    int e = 0;
    LARGE_INTEGER n;
    uint8_t *p = 0;
    if (GetFileType(f) != FILE_TYPE_DISK) e = 68;
    else if (!GetFileSizeEx(f, &n)) e = 57;
    else if (n.QuadPart > 16 << 20 || !(p = malloc((size_t)n.QuadPart + 1))) e = 7;
    else {
        DWORD got = 0;
        if (!ReadFile(f, p, (DWORD)n.QuadPart, &got, 0)) { e = code(GetLastError(), false); free(p); }
        else {
            *data = p; *size = got;
            if (win_utf8 && got && p[0] < 0xFD) {
                *data = recode(p, size, CP_UTF8, 437);
                free(p);
                if (!*data) e = 7;
            }
        }
    }
    CloseHandle(f);
    return e;
}
void hal_free(void *p) { free(p); }

static bool is_open(const WCHAR *w);
int hal_save(const char *name, const uint8_t *data, size_t size) {
    WCHAR w[300], tmp[310];
    if (!wide(name, w, 300)) return 64;
    if (is_open(w)) return 55;
    DWORD attr = GetFileAttributesW(w);
    if (attr != INVALID_FILE_ATTRIBUTES && attr & (FILE_ATTRIBUTE_READONLY | FILE_ATTRIBUTE_DIRECTORY)) return 70;
    lstrcpyW(tmp, w);
    lstrcatW(tmp, L".~tmp");
    HANDLE f = CreateFileW(tmp, GENERIC_WRITE, 0, 0, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, 0);
    if (f == INVALID_HANDLE_VALUE) return code(GetLastError(), true);
    DWORD done = 0;
    int e = 0;
    uint8_t *text = win_utf8 && size && data[0] < 0xFD ? recode(data, &size, 437, CP_UTF8) : 0;
    if (!WriteFile(f, text ? text : data, (DWORD)size, &done, 0) || !FlushFileBuffers(f)) e = code(GetLastError(), true);
    else if (done != size) e = 61;
    free(text);
    CloseHandle(f);
    if (!e && !MoveFileExW(tmp, w, MOVEFILE_REPLACE_EXISTING)) e = code(GetLastError(), true);
    if (e) DeleteFileW(tmp);
    return e;
}

/* ---- data files ---- */
struct hal_file { HANDLE h; hal_file *next; WCHAR path[600]; };
static hal_file *open_files;

static bool full_path(const WCHAR *w, WCHAR *path) { DWORD n = GetFullPathNameW(w, 600, path, 0); return n && n < 600; }
static bool is_open(const WCHAR *w) {
    WCHAR path[600];
    if (!full_path(w, path)) return false;
    for (hal_file *f = open_files; f; f = f->next) if (!_wcsicmp(f->path, path)) return true;
    return false;
}
int hal_open(const char *name, int how, hal_file **to, uint64_t *size) {
    WCHAR w[300];
    if (!wide(name, w, 300)) return 64;
    if ((how == HAL_CREATE || how == HAL_APPEND) && is_open(w)) return 55;
    hal_file *f = malloc(sizeof *f);
    if (!f) return 7;
    if (!full_path(w, f->path)) { free(f); return 64; }
    DWORD access = how == HAL_READ ? GENERIC_READ : GENERIC_READ | GENERIC_WRITE, share = FILE_SHARE_READ | FILE_SHARE_WRITE;
    DWORD create = how == HAL_READ ? OPEN_EXISTING : how == HAL_CREATE ? CREATE_ALWAYS : OPEN_ALWAYS;
    f->h = CreateFileW(w, access, share, 0, create, FILE_ATTRIBUTE_NORMAL, 0);
    if (f->h == INVALID_HANDLE_VALUE && how == HAL_UPDATE && GetLastError() == ERROR_ACCESS_DENIED)
        f->h = CreateFileW(w, GENERIC_READ, share, 0, OPEN_EXISTING, 0, 0);     /* read-only: PUT will fail */
    LARGE_INTEGER n;
    int e = 0;
    if (f->h == INVALID_HANDLE_VALUE) { e = code(GetLastError(), how != HAL_READ); free(f); return e; }
    if (GetFileType(f->h) != FILE_TYPE_DISK) e = 68;
    else if (!GetFileSizeEx(f->h, &n)) e = 57;
    if (e) { CloseHandle(f->h); free(f); return e; }
    *size = (uint64_t)n.QuadPart;
    f->next = open_files;
    open_files = f;
    *to = f;
    return 0;
}
static OVERLAPPED place(uint64_t at) { OVERLAPPED o = {0}; o.Offset = (DWORD)at; o.OffsetHigh = (DWORD)(at >> 32); return o; }
int hal_read(hal_file *f, uint64_t at, void *to, unsigned n, unsigned *got) {
    OVERLAPPED o = place(at);
    DWORD done = 0;
    *got = 0;
    if (!ReadFile(f->h, to, n, &done, &o)) return GetLastError() == ERROR_HANDLE_EOF ? 0 : code(GetLastError(), false);
    *got = done;
    return 0;
}
int hal_write(hal_file *f, uint64_t at, const void *from, unsigned n) {
    OVERLAPPED o = place(at);
    DWORD done = 0;
    if (!WriteFile(f->h, from, n, &done, &o)) return code(GetLastError(), true);
    return done == n ? 0 : 61;
}
int hal_close(hal_file *f, int64_t cut) {
    int e = 0;
    if (cut >= 0) {
        LARGE_INTEGER n = {.QuadPart = cut};
        if (!SetFilePointerEx(f->h, n, 0, FILE_BEGIN) || !SetEndOfFile(f->h)) e = code(GetLastError(), true);
    }
    if (!CloseHandle(f->h) && !e) e = 57;
    for (hal_file **p = &open_files; *p; p = &(*p)->next) if (*p == f) { *p = f->next; break; }
    free(f);
    return e;
}

/* ---- directories ---- */
static bool glob(const WCHAR *p, const WCHAR *pe, const WCHAR *s, const WCHAR *se) {   /* ? also matches the end */
    const WCHAR *star = 0, *mark = 0;
    for (;;) {
        if (p < pe && *p == '*') { star = ++p; mark = s; }
        else if (s < se && p < pe && (*p == '?' || towupper(*p) == towupper(*s))) { p++; s++; }
        else if (s == se && p < pe && *p == '?') p++;
        else if (s == se && p == pe) return true;
        else if (star && mark < se) { p = star; s = ++mark; }
        else return false;
    }
}
static bool matches(const WCHAR *pattern, const WCHAR *name) {  /* name and extension apart, as in DOS */
    const WCHAR *pe = pattern + wcslen(pattern), *ne = name + wcslen(name);
    const WCHAR *pd = wcsrchr(pattern, '.'), *nd = wcsrchr(name, '.');
    if (!pd) pd = pe;
    if (!nd) nd = ne;
    return glob(pattern, pd, name, nd) && glob(pd == pe ? pe : pd + 1, pe, nd == ne ? ne : nd + 1, ne);
}
static int find(const char *pattern, WCHAR *dir, WCHAR **names, size_t *len) {    /* the last part of the name may hold * and ? */
    WCHAR w[300], all[310];
    if (!wide(pattern, w, 300)) return 64;
    size_t cut = wcslen(w), cap = 0;
    while (cut && w[cut - 1] != '\\' && w[cut - 1] != '/' && w[cut - 1] != ':') cut--;
    if (wcspbrk(w, L"*?") && wcspbrk(w, L"*?") < w + cut) return 64;
    memcpy(dir, w, cut * sizeof *w);
    dir[cut] = 0;
    wcscpy(all, dir);
    wcscat(all, L"*");
    *names = 0;
    *len = 0;
    WIN32_FIND_DATAW d;
    HANDLE h = FindFirstFileW(all, &d);
    if (h == INVALID_HANDLE_VALUE) return code(GetLastError(), false);
    int e = 0;
    do {
        if (d.dwFileAttributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_HIDDEN | FILE_ATTRIBUTE_SYSTEM)) continue;
        if (!matches(w + cut, d.cFileName)) continue;
        size_t n = wcslen(d.cFileName) + 1;
        if (*len + n + 1 > cap) {
            WCHAR *p = realloc(*names, (cap = cap * 2 + n + 1000) * sizeof *p);
            if (!p) { e = 7; break; }
            *names = p;
        }
        memcpy(*names + *len, d.cFileName, n * sizeof(WCHAR));
        *len += n;
        (*names)[*len] = 0;
    } while (FindNextFileW(h, &d));
    FindClose(h);
    if (!e && !*len) e = 53;
    if (e) { free(*names); *names = 0; }
    return e;
}
int hal_find(const char *pattern, const char **to) {
    static char *list;                          /* kept until the next call */
    WCHAR dir[300], *names;
    size_t n;
    free(list);
    list = 0;
    int e = find(pattern, dir, &names, &n);
    if (e) return e;
    list = malloc(n * 2 + 2);
    if (!list) { free(names); return 7; }
    int len = WideCharToMultiByte(437, WC_NO_BEST_FIT_CHARS, names, (int)n + 1, list, (int)n * 2 + 2, "?", 0);
    free(names);
    if (len <= 0) return 57;
    *to = list;
    return 0;
}
int hal_delete(const char *pattern) {
    WCHAR dir[300], path[600], *names;
    size_t n;
    int e = find(pattern, dir, &names, &n);
    if (e) return e;
    for (int pass = 0; !e && pass < 2; pass++)  /* first see that none of them is open */
        for (WCHAR *p = names; !e && *p; p += wcslen(p) + 1) {
            wcscpy(path, dir);
            wcscat(path, p);
            if (!pass) e = is_open(path) ? 55 : 0;
            else if (!DeleteFileW(path)) e = code(GetLastError(), true);
        }
    free(names);
    return e;
}
int hal_exists(const char *name) {
    WCHAR w[300];
    if (!wide(name, w, 300)) return 64;
    DWORD a = GetFileAttributesW(w);
    if (a == INVALID_FILE_ATTRIBUTES) return code(GetLastError(), false);
    if (a & FILE_ATTRIBUTE_DIRECTORY) return 53;
    return is_open(w) ? 55 : 0;
}
int hal_rename(const char *from, const char *to) {
    WCHAR a[300], b[300];
    if (!wide(from, a, 300) || !wide(to, b, 300)) return 64;
    WCHAR pa[600], pb[600];
    if (full_path(a, pa) && full_path(b, pb) && !wcscmp(pa, pb)) return 58;     /* only a change of case is new */
    return MoveFileExW(a, b, 0) ? 0 : code(GetLastError(), true);
}

void hal_clock(int t[6]) {
    SYSTEMTIME s;
    GetLocalTime(&s);
    t[0] = s.wYear; t[1] = s.wMonth; t[2] = s.wDay; t[3] = s.wHour; t[4] = s.wMinute; t[5] = s.wSecond;
}

static int per_second;                      /* --speed: statements; 0: as many as possible */
void hal_pace(void) {
    static LARGE_INTEGER hz;
    static double due;                      /* when the statements so far should be done, in seconds */
    if (!per_second) return;
    LARGE_INTEGER t;
    if (!hz.QuadPart) QueryPerformanceFrequency(&hz);
    QueryPerformanceCounter(&t);
    double now = (double)t.QuadPart / (double)hz.QuadPart;
    if (due < now - 0.1) due = now;         /* it waited for something: do not catch up */
    due += 1.0 / per_second;
    if (due - now < 0.015) return;
    if (screen) hal_flush();
    WaitForSingleObject(woken, (DWORD)((due - now) * 1000));
}

int gw_main(const char *program, bool run, const char *banner);

static const char HELP[] =
    "usage: gwbasic [program] [options]\n"
    "  program           a file to load and run (.BAS if it has no extension)\n"
    "  --lpt1=NAME       where LPRINT and LLIST go: a file (printer.txt if not given),\n"
    "                    or a printer that takes plain text, such as \\\\server\\name.\n"
    "                    --lpt2 and --lpt3 are the same for LPT2: and LPT3:\n"
    "  --com1=COM7       the port behind COM1:, or --com1=COM7,115200 with a fixed speed.\n"
    "                    A pipe \\\\.\\pipe\\name works too; \"loop\" returns what is sent\n"
    "  --speed=pc        run about as fast as a PC of 1983; --speed=N: N statements a second\n"
    "  --utf8            text programs and printed text are UTF-8 instead of code page 437\n"
    "  --version, --license, --help\n"
    "The options /F: /S: /C: /M: of old batch files are accepted and have no effect.\n";
static int say(const char *s, size_t n, int result) {
    DWORD done;
    HANDLE h = GetStdHandle(result ? STD_ERROR_HANDLE : STD_OUTPUT_HANDLE);
    for (size_t i = 0, k; i < n; i = k + 1) {
        for (k = i; k < n && s[k] != '\n'; k++) {}
        size_t end = k > i && s[k - 1] == '\r' ? k - 1 : k;
        WriteFile(h, s + i, (DWORD)(end - i), &done, 0);
        WriteFile(h, "\r\n", 2, &done, 0);
    }
    return result;
}
static int resource(int id) {               /* the text of gwbasic.rc: RCDATA, type 10 */
    HRSRC r = FindResourceW(0, MAKEINTRESOURCEW(id), MAKEINTRESOURCEW(10));
    return r ? say(LockResource(LoadResource(0, r)), SizeofResource(0, r), 0) : 1;
}

int wmain(int argc, WCHAR **argv) {
    char name[256];
    const char *program = 0;
    for (int i = 1; i < argc; i++) {
        const WCHAR *a = argv[i];
        if (!_wcsicmp(a, L"--help") || !_wcsicmp(a, L"-h") || !wcscmp(a, L"/?")) return say(HELP, sizeof HELP - 1, 0);
        if (!_wcsicmp(a, L"--version")) return say(VERSION, sizeof VERSION - 1, 0);
        if (!_wcsicmp(a, L"--license")) return resource(2);
        if (!_wcsicmp(a, L"--utf8")) win_utf8 = true;
        else if (!_wcsicmp(a, L"--speed=pc")) per_second = 1100;    /* FOR I=1 TO 1000:NEXT took about a second */
        else if (!_wcsnicmp(a, L"--speed=", 8) && _wtol(a + 8) > 0) per_second = _wtol(a + 8);
        else if (a[0] == '/' && a[1] && wcschr(L"FSCMfscm", a[1]) && a[2] == ':') continue;
        else if (port_option(a)) continue;
        else if (a[0] == '-' || a[0] == '/' || program) return say(HELP, sizeof HELP - 1, 2);
        else {
            BOOL bad = FALSE;
            if (!WideCharToMultiByte(437, WC_NO_BEST_FIT_CHARS, a, -1, name, sizeof name, 0, &bad) || bad) name[0] = '*', name[1] = 0;
            program = name;
        }
    }
    hal_init();
    gw_main(program, true, screen && !program ? "GW-BASIC for x64 Windows, ported from Microsoft's 1983 source\r\n"
                                                "(C) Copyright Microsoft 1983. MIT License. SYSTEM leaves.\r\n" : 0);
    hal_term();
    return 0;
}
