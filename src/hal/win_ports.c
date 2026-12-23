/* win_ports.c - LPT1: to LPT3: as text files, COM1: and COM2: as Windows serial ports */
#include "win.h"
#include <stdlib.h>
#include <wchar.h>

enum { NO_PAPER = 27, TIMEOUT = 24, IO_ERROR = 57, BAD_NAME = 64, UNAVAILABLE = 68, OVERFLOWED = 69 };     /* GW-BASIC's error codes */
static const WCHAR *after(const WCHAR *arg, const WCHAR *name, int units, int *unit) {     /* --nameN=value */
    size_t n = wcslen(name);
    if (_wcsnicmp(arg, name, n) || arg[n] < L'1' || arg[n] >= L'1' + units || arg[n + 1] != '=' || !arg[n + 2]) return 0;
    *unit = arg[n] - L'1';
    return arg + n + 2;
}

/* ---- printers. The files are not called LPT1.TXT: Windows takes that for the device. ---- */
static const WCHAR *lpt_name[3] = {L"printer.txt", L"printer2.txt", L"printer3.txt"};
static struct { HANDLE h; DWORD n; uint8_t b[4096]; } lpt[3];

static int lpt_error(DWORD e) { return e == ERROR_OUT_OF_PAPER ? NO_PAPER : e == ERROR_SEM_TIMEOUT ? TIMEOUT : IO_ERROR; }
static int lpt_write(int u) {
    DWORD n = lpt[u].n, done;
    lpt[u].n = 0;
    if (!n) return 0;
    if (!lpt[u].h) {
        HANDLE h = CreateFileW(lpt_name[u], FILE_APPEND_DATA, FILE_SHARE_READ | FILE_SHARE_WRITE, 0, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, 0);
        if (h == INVALID_HANDLE_VALUE) return UNAVAILABLE;
        lpt[u].h = h;
    }
    return !WriteFile(lpt[u].h, lpt[u].b, n, &done, 0) ? lpt_error(GetLastError()) : done < n ? IO_ERROR : 0;
}
int hal_print(int u, int c) {
    char ch = (char)c;
    WCHAR w;
    if (win_utf8 && c >= 128 && MultiByteToWideChar(437, 0, &ch, 1, &w, 1) == 1)
        lpt[u].n += (DWORD)WideCharToMultiByte(CP_UTF8, 0, &w, 1, (char *)lpt[u].b + lpt[u].n, 4, 0, 0);
    else lpt[u].b[lpt[u].n++] = (uint8_t)c;
    return c == 10 || lpt[u].n > sizeof lpt[u].b - 4 ? lpt_write(u) : 0;
}
void hal_print_flush(void) {                /* closing also lets a shared printer start */
    for (int u = 0; u < 3; u++) {
        lpt_write(u);
        if (lpt[u].h) CloseHandle(lpt[u].h);
        lpt[u].h = 0;
    }
}

/* ---- serial ports ---- */
enum { QUEUE = 255 };                       /* so that INPUT$(LOC(1),#1) always works; Windows keeps up to 16 KB more */
static const WCHAR *com_name[2] = {L"COM1", L"COM2"};
static long com_speed[2];                   /* --com1=COM7,115200: more than the 1983 syntax can say */
static struct port {
    HANDLE h;
    bool loop, test, pipe;                  /* loop: what is sent comes back */
    uint8_t q[QUEUE], out[512];
    unsigned at, n, n_out;
    int bad;                                /* an error of the receiver, reported with the next call */
} com[2];

static void into(struct port *p, int c) {
    if (p->n < QUEUE) p->q[(p->at + p->n++) % QUEUE] = (uint8_t)c;
    else p->bad = OVERFLOWED;
}
static int take_bad(struct port *p) { int e = p->bad; p->bad = 0; return e; }
static void fill(struct port *p) {          /* what has arrived, as far as there is room */
    uint8_t b[QUEUE];
    DWORD n = 0, e = 0;
    if (p->loop) return;
    if (p->pipe) { if (!PeekNamedPipe(p->h, 0, 0, 0, &n, 0)) return; }
    else {
        COMSTAT st;
        if (!ClearCommError(p->h, &e, &st)) { p->bad = IO_ERROR; return; }
        if (e & (CE_RXPARITY | CE_FRAME)) p->bad = IO_ERROR;
        if (e & (CE_RXOVER | CE_OVERRUN)) p->bad = OVERFLOWED;
        n = st.cbInQue;
    }
    if (n > QUEUE - p->n) n = QUEUE - p->n;
    if (n && ReadFile(p->h, b, n, &n, 0)) for (DWORD i = 0; i < n; i++) into(p, b[i]);
}
int hal_com_open(int u, const struct hal_port *s) {
    struct port *p = &com[u];
    const WCHAR *name = com_name[u];
    *p = (struct port){0};
    if (!s->speed) return BAD_NAME;
    p->test = !_wcsicmp(name, L"test");
    p->loop = p->test || !_wcsicmp(name, L"loop");
    if (p->loop) {
        char t[80];
        if (p->test) {                      /* for tests/ref: the settings can be read back */
            wsprintfA(t, "%d,%d,%d,%d,%d,%d,%d,%d\r\n", s->speed, s->parity, s->bits, s->stop, s->no_rts, s->cts, s->dsr, s->cd);
            for (const char *c = t; *c; c++) into(p, *c);
        }
        return 0;
    }
    WCHAR path[300];
    _snwprintf(path, 299, name[0] == '\\' ? L"%ls" : L"\\\\.\\%ls", name);
    path[299] = 0;
    p->h = CreateFileW(path, GENERIC_READ | GENERIC_WRITE, 0, 0, OPEN_EXISTING, 0, 0);
    if (p->h == INVALID_HANDLE_VALUE) return UNAVAILABLE;
    p->pipe = GetFileType(p->h) == FILE_TYPE_PIPE;      /* a virtual machine's port, for example */
    if (p->pipe) return 0;
    DCB d = {.DCBlength = sizeof d};
    int e = UNAVAILABLE;
    if (GetCommState(p->h, &d)) {
        long speed = com_speed[u] ? com_speed[u] : s->speed;
        d.BaudRate = (DWORD)speed;
        d.ByteSize = (BYTE)s->bits; d.Parity = (BYTE)s->parity; d.StopBits = (BYTE)s->stop;
        d.fBinary = TRUE; d.fParity = s->parity != 0;
        d.fOutxCtsFlow = s->cts != 0; d.fOutxDsrFlow = s->dsr != 0;
        d.fDtrControl = DTR_CONTROL_ENABLE; d.fRtsControl = s->no_rts ? RTS_CONTROL_DISABLE : RTS_CONTROL_ENABLE;
        d.fDsrSensitivity = d.fOutX = d.fInX = d.fErrorChar = d.fNull = d.fAbortOnError = FALSE;
        /* reads return at once; a write fails when CTS or DSR stay off for the longer of their times */
        COMMTIMEOUTS t = {MAXDWORD, 0, 0, (DWORD)(12000 / speed + 1), (DWORD)max(max(s->cts, s->dsr), 1000)};
        SetupComm(p->h, 16384, 4096);
        e = !SetCommState(p->h, &d) ? BAD_NAME : !SetCommTimeouts(p->h, &t) ? UNAVAILABLE : 0;
        for (int ms = 0; !e && s->cd; ms += 10) {       /* CDn: wait for a carrier */
            DWORD m = 0;
            GetCommModemStatus(p->h, &m);
            if (m & MS_RLSD_ON) break;
            if (ms >= s->cd) e = TIMEOUT;
            Sleep(10);
        }
        if (!e) PurgeComm(p->h, PURGE_RXCLEAR | PURGE_TXCLEAR);
    }
    if (e) CloseHandle(p->h);
    return e;
}
int hal_com_flush(int u) {
    struct port *p = &com[u];
    DWORD n = p->n_out, done = 0;
    p->n_out = 0;
    if (!n) return 0;
    if (!WriteFile(p->h, p->out, n, &done, 0)) return GetLastError() == ERROR_SEM_TIMEOUT ? TIMEOUT : IO_ERROR;
    if (done == n) return 0;
    PurgeComm(p->h, PURGE_TXCLEAR);
    return TIMEOUT;
}
int hal_com_put(int u, int c) {
    struct port *p = &com[u];
    if (p->loop) { into(p, c); return take_bad(p); }
    p->out[p->n_out++] = (uint8_t)c;
    return p->n_out == sizeof p->out ? hal_com_flush(u) : 0;
}
int hal_com_get(int u, int *c) {
    struct port *p = &com[u];
    int e = hal_com_flush(u);
    *c = -1;
    if (e) return e;
    if (!p->n) fill(p);
    if ((e = take_bad(p))) return e;
    if (!p->n) return p->test ? TIMEOUT : 0;
    *c = p->q[p->at];
    p->at = (p->at + 1) % QUEUE;
    p->n--;
    return 0;
}
int hal_com_state(int u, unsigned *waiting, unsigned *room) {
    struct port *p = &com[u];
    fill(p);
    *waiting = p->n;
    *room = QUEUE - p->n;
    return take_bad(p);
}
int hal_com_close(int u) {
    struct port *p = &com[u];
    int e = hal_com_flush(u);
    if (p->h) {
        if (!p->pipe) FlushFileBuffers(p->h);
        CloseHandle(p->h);
        p->h = 0;
    }
    return e;
}

bool port_option(const WCHAR *arg) {
    int u;
    const WCHAR *v = after(arg, L"--lpt", 3, &u);
    if (v) { lpt_name[u] = v; return true; }
    if (!(v = after(arg, L"--com", 2, &u))) return false;
    WCHAR *comma = wcsrchr(v, ',');
    if (comma) { *comma = 0; com_speed[u] = _wtol(comma + 1); if (com_speed[u] <= 0) return false; }
    com_name[u] = v;
    return true;
}
