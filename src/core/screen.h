/* screen.h - the text screen, its editor and the keyboard */
#ifndef SCREEN_H
#define SCREEN_H
#include "gw.h"

typedef struct { uint8_t x, y; } pos;           /* DH, DL: column and line, from 1            */
typedef struct { uint8_t col, type; } term;     /* how a screen line ends                     */
enum { T_WRAP = 0, T_NWRAP = 1, T_LF = 10, T_EOL = 127, T_MARK = 128 };
enum { ROWS = 25, COLS = 80 };

struct screen {
    uint8_t ch[ROWS + 1][COLS + 1], at[ROWS + 1][COLS + 1];
    uint8_t linlen, lincnt;                     /* 80 or 40, 25                               */
    uint8_t top, bot, lft;                      /* the window: lines 1..24                    */
    term lt[256];                               /* line terminators                           */
    uint8_t cur;                                /* TRMCUR: line of the terminator last read   */
    uint8_t fstlin, fstcol, lstlin, lstcol;     /* extent of the input to an INPUT statement  */
    uint8_t csrx, csry;
    uint8_t f_cret, f_edit, f_inst, f_edpg, semflg;
    uint8_t twobyt, lstchr;
    uint8_t keysw, fkfirst;                     /* key line: 0 off, 255 on; its first key     */
    int fg, bg;
    bool user_cursor, editing;                  /* LOCATE ,,1; waiting for editor input       */
    uint8_t cur_start, cur_stop;
    bool dirty;
};
extern struct screen S;
extern bool full;                               /* a real screen; false: plain text streams   */

struct gfx {                                    /* the graphics screen                        */
    int mode, w, h, max, bits;                  /* 0 text, 1, 2; highest color, bits a point  */
    uint8_t back;                               /* COLOR in SCREEN 1                          */
    bool palette, bright;
    uint8_t px[200][640];
};
extern struct gfx V;

/* ---- gfx.c ---- */
void gfx_mode(int mode);
void gfx_colors(uint8_t c[4]);
void gfx_glyph(int c, int x, int y, int fg, int bg);
void gfx_block(pos from, pos to, int cols, int lines);
void gfx_center(void);
void gfx_reset(void);
void st_pset(scan *s, bool preset);
void st_gline(scan *s);
void st_circle(scan *s);
void st_paint(scan *s);
void st_draw(scan *s);
void st_ggetput(scan *s, bool put);
void fn_point(scan *s);

/* ---- screen.c ---- */
void scr_init(void);
void scr_putc(int c);                           /* SCNSOT                                     */
void scr_show(void);
void scr_frame(void);                           /* the same while a program runs, but not too often */
void scr_size(int width);                       /* SWIDTH: also clears                        */
void scr_clear(void);
void scr_break(void);                           /* SCNBRK                                     */
void key_line(void);                            /* KEYDSP                                     */
void key_line_on(bool on);
int cur_col(void);                              /* 0..width-1                                 */
int cur_line(void);                             /* where the next character goes              */

term rdt(uint8_t y);
term rtl(uint8_t y);
void wtt(uint8_t col, uint8_t type);
static inline bool is_eol(term t) { return t.type == T_EOL; }
static inline bool is_lf(term t) { return t.type == T_LF; }
int scr_in(uint8_t x, uint8_t y);
void scr_raw(int c, uint8_t x, uint8_t y);
void block(pos from, pos to, int cols, int lines);
void scroll_up(uint8_t y);                      /* SCRLU0: line y disappears                  */
void scroll_down_one(uint8_t y);                /* SCRDLN                                     */
void plinit(pos p);
bool open_line(uint8_t *y);                     /* MKRMNL; true: no room                      */
bool open_space(int n, pos *p);                 /* MKRMCH                                     */
bool lf_wrap(uint8_t *y);
bool csr_up(uint8_t *y);                        /* these return true if they cannot move      */
bool csr_down(uint8_t *y);
bool csr_adv(pos *p);
bool csr_reg(pos *p);

/* ---- edit.c ---- */
pos control(int f, pos p);                      /* control functions 0..32 of the editor      */
void line_mark(bool input, int edit);           /* SCNMRK                                     */
void inlin(bool program);                       /* a line from the screen into BUF            */
void edit_break(void);                          /* EDTBRK                                     */
void list_text(void);                           /* LISPRT: BUF to the screen or file          */
_Noreturn void edit_line(uint16_t line);        /* EDIT                                       */

/* ---- keys.c ---- */
void keys_init(void);
void keys_clear(void);
bool keys_waiting(void);
int keys_queued(void);
int input_byte(void);                           /* INCHRI: waits for a key                    */
void poll_keys(void);
int keyin(void);                                /* waits; codes as in hal.h                   */
void beep(void);                                /* play.c */
void st_key(scan *s);
void fn_inkey(scan *s);
void fn_inputs(scan *s);
extern uint8_t strtab[10][16];

/* ---- console.c ---- */
void st_locate(scan *s);
void st_color(scan *s);
void st_cls(scan *s);
void st_screen(scan *s);
void st_width(scan *s);
void fn_screen(scan *s);
void fn_csrlin(scan *s);
#endif
