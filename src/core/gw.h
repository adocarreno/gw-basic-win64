/* gw.h - shared definitions for the GW-BASIC core.
 *
 * Port of Microsoft GW-BASIC (1983), Copyright (c) Microsoft Corporation, MIT License.
 *
 * All BASIC-visible data (program, variables, strings, frames, buffers) lives in
 * G.mem and is addressed by 16-bit offsets (bptr), exactly as in the 8086 original.
 * No C pointer is ever stored in G.mem.
 */
#ifndef GW_H
#define GW_H
#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>
#include <setjmp.h>

typedef uint16_t bptr;

/* ---- fixed addresses below the program area (order matters, see let/strcpy) ---- */
enum {
    A_DSEGZ  = 0x0100,              /* a zero byte: value of undefined strings       */
    A_ENDPRG = 0x0104,              /* ":" 0 0 0 0, fake end of program              */
    A_NUMCON = 0x0110,              /* CONCON CONCN2: where the cursor rests on a constant */
    A_KBUF   = 0x0201, KBFLEN = 318,/* tokenized direct line; KBUF-1 holds ':'       */
    A_BUF    = 0x0400, BUFLEN = 255,/* typed line; BUFMIN = A_BUF-1 holds ','        */
    STRSIZ   = 3, NUMTMP = 10,
    A_TEMPST = 0x0520,              /* string temporaries                            */
    A_DSCTMP = A_TEMPST + STRSIZ * NUMTMP,
    A_SWPTMP = 0x0550,
    PRMSIZ   = 100,
    A_PRMSTK = 0x0560,              /* previous parameter block pointer              */
    A_PRMLEN = A_PRMSTK + 2,
    A_PARM1  = A_PRMSTK + 4,
    A_PRMPRV = 0x0600,
    A_PRMLN2 = A_PRMPRV + 2,
    A_PARM2  = A_PRMPRV + 4,
    A_FBUFF  = 0x0700,              /* number output buffer                          */
    A_TXTTAB = 0x1001,
    A_TOPMEM = 0xFFEE,
    STKSIZ   = 512,
    NUMLEV   = 110, CLMWID = 14, NAMLEN = 40
};

enum { BASIC_SEG = 0x1000 };        /* what DEF SEG without a value selects */
enum { DIRECT = 65535, T_INT = 2, T_STR = 3, T_SNG = 4, T_DBL = 8 };

/* ---- error codes ---- */
enum {
    ERRNF = 1, ERRSN, ERRRG, ERROD, ERRFC, ERROV, ERROM, ERRUS, ERRBS, ERRDD, ERRDV0, ERRID, ERRTM, ERRSO,
    ERRLS, ERRST, ERRCN, ERRUF, ERRNR, ERRRE, ERRUE, ERRMO, ERRLBO, ERRDTO, ERRDVF, ERRFN, ERROTP, ERR28,
    ERRWH, ERRWE,
    ERRFOV = 50, ERRIER, ERRBFN, ERRFNF, ERRBFM, ERRFAO, ERR56, ERRDIO, ERRFAE, ERR59, ERR60, ERRDFL, ERRRPE,
    ERRBRN, ERRNMF, ERR65, ERRFDR, ERRTMF, ERRDNA, ERRCBO, ERRDWP, ERRDNR, ERRDME, ERRADV, ERRRAD
};

/* ---- tokens (IBMRES.ASM) ---- */
enum {
    OCTCON = 11, HEXCON, PTRCON, LINCON, IN2CON, CONCN2, ONECON, INTCON = 28, SNGCON, CONCON, DBLCON,
    tEND = 129, tFOR, tNEXT, tDATA, tINPUT, tDIM, tREAD, tLET, tGOTO, tRUN, tIF, tRESTORE, tGOSUB, tRETURN, tREM,
    tSTOP, tPRINT, tCLEAR, tLIST, tNEW, tON, tWAIT, tDEF, tPOKE, tCONT, tOUT = 156, tLPRINT, tLLIST, tWIDTH = 160,
    tELSE, tTRON, tTROFF, tSWAP, tERASE, tEDIT, tERROR, tRESUME, tDELETE, tAUTO, tRENUM, tDEFSTR, tDEFINT,
    tDEFSNG, tDEFDBL, tLINE, tWHILE, tWEND, tCALL, tWRITE = 183, tOPTION, tRANDOMIZE, tOPEN, tCLOSE, tLOAD, tMERGE,
    tSAVE, tCOLOR, tCLS, tMOTOR, tBSAVE, tBLOAD, tSOUND, tBEEP, tPSET, tPRESET, tSCREEN, tKEY, tLOCATE,
    tTO = 204, tTHEN, tTAB, tSTEP, tUSR, tFN, tSPC, tNOT, tERL, tERR, tSTRINGS, tUSING, tINSTR, tSNGQ, tVARPTR,
    tCSRLIN, tPOINT, tOFF, tINKEYS,
    tGREAT = 230, tEQUL, tLESS, tPLUS, tMINU, tMULT, tDIV, tEXPT, tAND, tOR, tXOR, tEQV, tIMP, tMOD, tIDIV,
    LSTOPK = tIDIV + 1 - tPLUS,
    /* after the 0xFF prefix */
    fLEFT = 129, fRIGHT, fMID, fSGN, fINT, fABS, fSQR, fRND, fSIN, fLOG, fEXP, fCOS, fTAN, fATN, fFRE, fINP, fPOS,
    fLEN, fSTR, fVAL, fASC, fCHR, fPEEK, fSPACE, fOCT, fHEX, fLPOS, fCINT, fCSNG, fCDBL, fFIX, fPEN, fSTICK,
    fSTRIG, fEOF, fLOC, fLOF,
    /* after the 0xFE prefix */
    xFILES = 129, xFIELD, xSYSTEM, xNAME, xLSET, xRSET, xKILL, xPUT, xGET, xRESET, xCOMMON, xCHAIN, xDATE, xTIME,
    xPAINT, xCOM, xCIRCLE, xDRAW, xPLAY, xTIMER, xERDEV, xIOCTL, xCHDIR, xMKDIR, xRMDIR, xSHELL, xENVIRON, xVIEW,
    xWINDOW, xPMAP, xPALETTE, xLCOPY, xCALLS, xLAST = xCALLS,
    /* after the 0xFD prefix */
    dCVI = 129, dCVS, dCVD, dMKI, dMKS, dMKD
};

struct machine {
    uint8_t mem[2 * 65536 + 256];   /* 64K plus slack, so that a block copy with a damaged length stays inside */

    /* memory map */
    bptr txttab, vartab, arytab, strend, fretop, memsiz, stklow, topmem;
    bptr sp, savstk, savtxt;
    int pend;                       /* bytes a statement of the original keeps on the stack    */

    /* floating accumulator: DFACLO..FAC, as in GWDATA */
    uint8_t valtyp;
    uint8_t dfac[8];                /* low byte first; dfac[7] = exponent            */
    uint8_t guard;                  /* the byte below DFACLO                         */
    uint8_t fsgn;                   /* FAC+1: working sign                           */
    uint8_t arg[8];
    uint8_t flgovc, ovcstr;         /* overflow message control                      */
    uint8_t rndx[3];
    bptr dpadr;                     /* decimal point position in FBUFF               */
    uint8_t fmtcl, fmtch, fmtal, fmtah;

    /* text scanning */
    uint8_t consav, contyp;
    bptr contxt;
    uint8_t conlo[8];

    /* execution */
    uint16_t curlin, errlin, oldlin, nxtlin, datlin, dot;
    bptr errtxt, oldtxt, onelin, datptr, temp, endfor;
    uint8_t errflg, oneflg, trcflg, ptrflg, autflg, proflg;
    uint16_t autlin, autinc;
    uint8_t deftbl[26];
    uint8_t optval, optflg;
    uint8_t dimflg, subflg, sarray;
    uint8_t namcnt, nambuf[NAMLEN];
    bptr temppt, aryta2;
    uint8_t nofuns, prmflg;
    uint16_t funact;
    uint8_t donum, dores;
    uint8_t flginp, flgscn, tempa1, usflg;
    uint16_t usrtab[10], savseg;
    bool notdel;

    /* console */
    uint8_t cntofl;
    bool to_file;                   /* output goes to an ASCII SAVE                  */
    uint16_t ptrfil;                /* output goes to this file; 0: the screen       */
    bool nlonly;                    /* LOAD ,R and CHAIN: leave files open           */
    bool chnflg, mrgflg;            /* CHAIN, CHAIN MERGE in progress                */
    int errcode;
    jmp_buf restart;
};
extern struct machine G;

/* ---- memory access ---- */
static inline uint8_t rd8(bptr a) { return G.mem[a]; }
static inline void wr8(bptr a, unsigned v) { G.mem[a] = (uint8_t)v; }
static inline uint16_t rd16(bptr a) { return (uint16_t)(G.mem[a] | G.mem[(bptr)(a + 1)] << 8); }
static inline void wr16(bptr a, unsigned v) { G.mem[a] = (uint8_t)v; G.mem[(bptr)(a + 1)] = (uint8_t)(v >> 8); }

_Noreturn void error(int code);
_Noreturn void snerr(void);
_Noreturn void fcerr(void);
_Noreturn void tmerr(void);

/* ---- text scanning: a cursor over G.mem (the BX register of the original) ---- */
typedef struct { bptr p; int c; bool digit, end; } scan;   /* end = the Z flag */
void chrget(scan *s);               /* advance, skip blanks                          */
void chrgt2(scan *s);               /* re-read the current character                 */
void synchr(scan *s, int c);

/* ---- mbf.c ---- */
static inline uint32_t fac_s(void) { return G.dfac[4] | G.dfac[5] << 8 | G.dfac[6] << 16 | (uint32_t)G.dfac[7] << 24; }
void set_s(uint32_t v);
uint64_t fac_d(void);
void set_d(uint64_t v);
static inline int16_t fac_i(void) { return (int16_t)(G.dfac[4] | G.dfac[5] << 8); }
void set_i(int v);                  /* MAKINT                                        */
static inline bptr fac_str(void) { return (bptr)(G.dfac[4] | G.dfac[5] << 8); }
void set_str(bptr d);
uint64_t arg_d(void);
void set_arg(uint64_t v);

void f_fadds(uint32_t b);           /* FAC = b + FAC                                 */
void f_fsubs(uint32_t b);           /* FAC = b - FAC                                 */
void f_fmuls(uint32_t b);           /* FAC = b * FAC                                 */
void f_fdivs(uint32_t b);           /* FAC = b / FAC                                 */
void f_faddd(void);                 /* FAC = ARG + FAC                               */
void f_fsubd(void);                 /* FAC = ARG - FAC                               */
void f_fmuld(void);
void f_fdivd(void);                 /* FAC = ARG / FAC                               */
void f_ddivfa(void);                /* FAC = FAC / ARG                               */
int f_fcomp(uint32_t b);            /* sign of FAC - b                               */
int f_dcomp(uint64_t b);
int f_sign(void);                   /* sign of FAC, any numeric type                 */
void f_neg(void);                   /* VNEG                                          */
void f_int(void);                   /* INT single, floor                             */
void f_dint(void);
void f_vint(void);
int32_t f_qint(void);               /* floor as an integer; clobbers FAC             */
void f_float(int v);                /* $FLT                                          */
void f_fix(void);
void frcsng(void);
void frcdbl(void);
int16_t frcint(void);
uint16_t frqint(void);              /* -32768..65535 as 16 bits                      */
void f_mul10(void);
void f_div10(void);
void f_mdpten(int p);               /* FAC *= 10^p                                   */
void f_sqr(void); void f_log(void); void f_exp(void);
void f_sin(void); void f_cos(void); void f_tan(void); void f_atn(void);
void f_pwr(uint32_t base);          /* FAC = base ^ FAC                              */
void f_rnd(void);
void f_rnd_next(void);              /* RND without argument                          */
void i_add(int16_t a, int16_t b); void i_sub(int16_t a, int16_t b); void i_mul(int16_t a, int16_t b);
void i_div(int16_t a, int16_t b); void i_mod(int16_t a, int16_t b);
void f_ovfls(bool nz);
void f_div0s(bool nz);
int f_vcompm(const uint8_t *c);     /* compare FAC with a double constant            */
extern const uint8_t DP00[39][8];

/* ---- fmt.c ---- */
bptr fin(bptr p, bool dbl);         /* text at p -> FAC; returns the stop position   */
bptr fout(void);                    /* FAC -> text in FBUFF; returns its address     */
bptr pufout(int al, int ch, int cl);/* PRINT USING conversion                        */
bptr fout_oct(uint16_t v);
bptr fout_hex(uint16_t v);
bptr octcns(bptr p);                /* &H / &O constant at p ('&')                   */

/* ---- token.c / list.c ---- */
int makupl(int c);
bool islet(int c);
bool tstanm(int c);
int crunch(bptr src);               /* BUF text -> KBUF tokens; returns line size    */
void buflin(bptr p);                /* tokens at p -> text in BUF                    */
void list_range(uint16_t from, uint16_t to);
bptr relink(void);                  /* rebuild the line links; returns the final zero link */

/* ---- vars.c ---- */
bptr ptrget(scan *s);               /* find or create; returns address of the value  */
bptr ptrget_flags(scan *s, int subflg);
bptr ptrget_named(scan *s, int c1, int dimflg);
bptr ptrgtn(scan *s);               /* find only: 0 if it does not exist             */
void st_dim(scan *s);
void st_erase(scan *s);
bptr array_data(scan *s, uint16_t *end);
void vmovfm(bptr a);                /* FAC = value at a, by valtyp                   */
void vmovmf(bptr a);                /* value at a = FAC                              */
void bltu(bptr to_end, bptr from_end, bptr from);   /* move a block up               */
void reason(bptr top);
void getstk(int words);
void push16(unsigned v);
uint16_t pop16(void);
void let_store(bptr var);           /* LET, with the string copy rules (eval.c) */
void docnvf(int type);              /* force FAC to a type                           */

bptr ptrgtn_simple(scan *s);
bptr common_var(scan *s);           /* start of the entry of a variable or array, or 0 */
void eval_var(scan *s);
_Noreturn void omerr(void);

/* ---- strings.c ---- */
void chkstr(void);
bptr getspa(int len);
bptr stradd(int len, bptr adr);     /* build DSCTMP                                  */
void putnew(void);                  /* DSCTMP -> new temporary, FAC points at it     */
bptr frefac(void);                  /* free FAC's temporary; returns descriptor      */
bptr frestr(void);
bptr fretm2(bptr d);
void fretms(bptr d);
bptr strlt2(bptr p, int t1, int t2);/* literal after p, ends at t1 or t2             */
bptr strlti(bptr p);                /* quoted literal at p                           */
bptr strcpy_heap(bptr d);           /* copy string to heap, DSCTMP describes it      */
void strlit(bptr p);                /* 0-terminated text to a string temporary       */
void strprt(void);
void garba2(void);
int strcmp_top(bptr d1);
void cat(void (*eval)(scan *), scan *s);
void fn_mid_assign(scan *s);
void fn_string(scan *s);
void fn_instr(scan *s);
void copy_result(void);
void left_of(bptr d, int n);
void str_function(int f, scan *s);

/* ---- eval.c ---- */
void frmevl(scan *s);
void eval(scan *s);
void lpoper(scan *s, int prec);
void frmeql(scan *s);
void frmprn(scan *s);
void parchk(scan *s);
int getbyt(scan *s);
int16_t getint(scan *s);            /* evaluates at the cursor                       */
uint16_t frmqnt(scan *s);
void st_def(scan *s);
int conint(void);

/* ---- exec.c ---- */
enum { J_ERROR = 1, J_RERAISE, J_READY, J_MAIN, J_RUN, J_EXIT };   /* reasons to return to the main loop */
_Noreturn void leave(int why);
int gw_main(const char *program, bool run, const char *banner);
void check_break(void);
_Noreturn void stop_program(bool message, bptr text);
bool fndlin(uint16_t line, bptr *at, bptr *next);   /* at: the line, or the next higher one */
void linker(void);
void del(bptr from, bptr to);       /* remove program text                           */
void runc(void);
void scrtch(void);
void scnlin(scan *s, uint16_t *from, uint16_t *to);
uint16_t linget(scan *s);
uint16_t linspc(scan *s);
void deptr(void);
void data_skip(scan *s);
void prochk(void);
void prodir(void);
void eoschk(scan *s);

/* ---- print.c / using.c ---- */
void outdo(int c);
void echo(int c);                   /* to the screen, even during a SAVE             */
void outs(const char *s);
void strout(bptr p);
void crdo(void);
void crdonz(void);
void linprt(uint16_t v);
void inprt(uint16_t line);
void st_print(scan *s);
void st_lprint(scan *s);
void st_write(scan *s);
void prinus(scan *s);
void finprt(void);

/* ---- files.c ---- */
void read_program(scan *s, char *name);     /* file name, and the file into the buffer */
bool start_program(bool merge);     /* true: tokenized, now in memory; false: text for file_line */
void st_load(scan *s, bool run);    /* LOAD, and RUN "file" */
void st_merge(scan *s);
void st_save(scan *s);
int file_name(scan *s, char *to);   /* a name on disk, .BAS if it has no extension, or a device */
void st_list_file(scan *s, uint16_t from, uint16_t to);
void load_program(const char *name, bool run);
bool file_line(void);               /* next line of an ASCII program into BUF */
void file_close(void);
void file_put(int c);               /* one character of an ASCII SAVE */
void file_commit(void);
extern bool file_reading, file_run;

/* ---- gio.c ---- */
void cls_all(void);
void file_out(int c);
int out_col(void);
int out_width(void);
int record_room(void);
void file_output(scan *s);          /* optional #n, for PRINT and WRITE */
void file_width(scan *s);
void file_input(scan *s);
void file_line_input(scan *s);
int file_inputs(scan *s);
int file_byte(int n);
bptr file_block(scan *s);
void fn_file(int fn);
int parse_device(const char *name, int n);
bool is_screen(int dev);
int device_options(char *to, const char *name, int n);
void device_width(int dev, int w);
void printer_width(int w);
void to_printer(void);              /* LPRINT, LLIST: until finprt */
int printer_col(int n);
void finlpt(void);
void flush_output(void);
void poll_com(void);
void dev_open(const char *options, int dev, bool write, int bin);
bool dev_get(int *c);
void dev_binary(bool bin);
void dev_close(void);
extern uint8_t scrn_width;
void st_open(scan *s);
void st_close(scan *s);
void st_field(scan *s);
void st_getput(scan *s, bool put);
void st_lset(scan *s, bool left);
void st_files(scan *s);
void st_kill(scan *s);
void st_name(scan *s);

/* ---- events.c ---- */
enum { EV_PEN = 0, EV_KEY = 1, EV_COM = 15, EV_STRIG = 17, EVENTS = 21,
       KEYS_TRAPPED = 14, COM_PORTS = 2, JOY_BUTTONS = 4 };
void ev_reset(void);
bool ev_signal(int id);             /* it happened; true if the program traps it     */
int ev_take(int id);                /* -1 if it happened, and forget it              */
void ev_status(scan *s, int first, int count);  /* (n) ON | OFF | STOP              */
void ev_one(scan *s, int id);       /* ON | OFF | STOP                               */
void ev_return(unsigned id);        /* RETURN from the subroutine of an event        */
bool ev_on(scan *s);                /* ON event GOSUB; false: something else         */
bool ev_trap(scan *s);              /* go to the subroutine of an event, if one waits */
extern int ev_waiting;

/* ---- memory.c ---- */
int peek(uint16_t seg, uint16_t at);
void poke(uint16_t seg, uint16_t at, int v);
void st_bsave(scan *s);
void st_bload(scan *s);

/* ---- play.c ---- */
void macro(scan *s, const char *commands, int n, void (*run)(int c, uint16_t v, bool given));
int mcl_next(void);
int mcl_need(void);
void mcl_back(void);
uint16_t mcl_number(void);
void sound_reset(void);
void st_play(scan *s);
void st_sound(scan *s);

/* ---- chain.c ---- */
void st_chain(scan *s);
bptr chain_return(void);            /* text position to go on */
void chain_abort(void);

#endif
