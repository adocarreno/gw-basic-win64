/* hal.h - everything the core needs from the host. The core includes no system headers. */
#ifndef HAL_H
#define HAL_H
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* ---- a real screen and keyboard ---- */
bool hal_screen(void);                      /* true: use the calls of this section, false: the streams */
/* Paint the 25 x 80 grid: chars and attributes (IBM PC text attributes) as [line][column] from 1, `stride` bytes
 * a line, and the cursor. shape: 0 no cursor, 1 insert, 2 overwrite. */
void hal_show(const uint8_t *ch, const uint8_t *at, int stride, int x, int y, int shape);
/* The same for a picture of w x 200 points: px has 640 bytes a line, each an index into colors, which holds IBM PC
 * colors 0..15. ch is the text in it, `cols` characters a line, for terminals that cannot show pictures. */
void hal_picture(const uint8_t *px, int w, const uint8_t colors[4], const uint8_t *ch, int stride, int cols);
void hal_font(uint8_t f[256][8]);           /* 8 x 8 points, highest bit left */
/* Keys: 0..255 a character; KEY_TWO + 2 bytes: 80H 20H.. = F1.., 80H 'A'.. = Alt-A.., 8080H = character 80H,
 * FFxxH = editor function xx; KEY_EXT + scan code: other keys */
enum { KEY_NONE = -1, KEY_END = -2, KEY_TWO = 0x10000, KEY_EXT = 0x20000, KEY_FUNC = 0x1FF00,
       KEY_BREAK = KEY_FUNC + 3, KEY_PAUSE = KEY_FUNC + 19 };
int hal_key(bool room);                     /* the next key; does not wait. !room: only break and end  */
void hal_wait(void);                        /* until something may have been typed                     */
bool hal_break(void);                       /* cheap: may a key be waiting? In stream mode: Ctrl-C     */
bool hal_tick(void);                        /* true about 60 times a second: time to paint and poll    */
void hal_idle(void);                        /* a program asked for a key and there was none            */

/* ---- sound ---- */
bool hal_note(bool back, int hz, int time); /* a tone, or a pause if hz is 0, of time/400 seconds, after those that
                                             * still sound; false: not yet, try again. !back: only when they are done */
void hal_quiet(void);                       /* stop at once and forget the rest */

/* ---- redirected input or output ---- */
void hal_putc(int c);                       /* one CP437 byte, or CR / LF */
void hal_flush(void);
int hal_getline(uint8_t *buf, int max);     /* a line, not echoed; -1 end of input, -2 Ctrl-C */
int hal_getc(void);                         /* one byte, -1 end of input */
bool hal_wraps(void);                       /* the core must start a new line itself after `width` columns */

/* ---- files. The result is 0 or a GW-BASIC error code. ---- */
int hal_load(const char *name, uint8_t **data, size_t *size);   /* free with hal_free */
void hal_free(void *p);
int hal_save(const char *name, const uint8_t *data, size_t size);
/* Data files. Nothing here may be written, deleted or renamed while it is open (error 55). */
typedef struct hal_file hal_file;
enum { HAL_READ, HAL_CREATE, HAL_APPEND, HAL_UPDATE };          /* the last two create a missing file, empty */
int hal_open(const char *name, int how, hal_file **f, uint64_t *size);
int hal_read(hal_file *f, uint64_t at, void *to, unsigned n, unsigned *got);    /* got < n at the end of the file */
int hal_write(hal_file *f, uint64_t at, const void *from, unsigned n);
int hal_close(hal_file *f, int64_t cut);                        /* cut >= 0: the file ends there */
int hal_exists(const char *name);
int hal_rename(const char *from, const char *to);
int hal_delete(const char *pattern);                            /* * and ? in the last part of the name */
int hal_find(const char *pattern, const char **names);          /* names, each with a zero, then an empty one */
/* ---- printers (unit 0..2) and serial ports (unit 0..1). The result is 0 or a GW-BASIC error code. ---- */
int hal_print(int unit, int c);
void hal_print_flush(void);                 /* the printed text can be looked at now */
struct hal_port {
    int speed, bits, parity, stop;          /* parity: none, odd, even, mark, space; stop: 1, 1.5, 2 */
    int cts, dsr, cd;                       /* wait so many ms for these lines, 0: ignore them */
    bool no_rts;
};
int hal_com_open(int unit, const struct hal_port *p);
int hal_com_get(int unit, int *c);          /* *c = -1: nothing there */
int hal_com_put(int unit, int c);           /* may keep it until hal_com_flush */
int hal_com_flush(int unit);
int hal_com_state(int unit, unsigned *waiting, unsigned *room);     /* bytes in the receive buffer, 255 at most */
int hal_com_close(int unit);

void hal_pace(void);                        /* a statement starts: be slow if asked to */
void hal_clock(int t[6]);                   /* year month day hour minute second */
#endif
