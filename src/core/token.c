/* token.c - program text to tokens, and the scanner that reads tokens back.
 * Port of CRUNCH (GWMAIN.ASM), CRUNCX and the reserved word tables (IBMRES.ASM), CHRGTR.
 * Copyright (c) Microsoft Corporation, MIT License.
 */
#include "gw.h"
#include "words.h"

/* Search order inside a letter matters: the first word that matches the text decides. */
const struct word WORDS[] = {
    {"AUTO", tAUTO}, {"AND", tAND}, {"ABS", F(fABS)}, {"ATN", F(fATN)}, {"ASC", F(fASC)},
    {"BSAVE", tBSAVE}, {"BLOAD", tBLOAD}, {"BEEP", tBEEP},
    {"COLOR", tCOLOR}, {"CLOSE", tCLOSE}, {"CONT", tCONT}, {"CLEAR", tCLEAR}, {"CSRLIN", tCSRLIN}, {"CINT", F(fCINT)},
    {"CSNG", F(fCSNG)}, {"CDBL", F(fCDBL)}, {"COS", F(fCOS)}, {"CHR$", F(fCHR)}, {"CALL", tCALL}, {"CLS", tCLS},
    {"DELETE", tDELETE}, {"DATA", tDATA}, {"DIM", tDIM}, {"DEFSTR", tDEFSTR}, {"DEFINT", tDEFINT}, {"DEFSNG", tDEFSNG},
    {"DEFDBL", tDEFDBL}, {"DEF", tDEF},
    {"ELSE", tELSE}, {"END", tEND}, {"ERASE", tERASE}, {"EDIT", tEDIT}, {"ERROR", tERROR}, {"ERL", tERL}, {"ERR", tERR},
    {"EXP", F(fEXP)}, {"EOF", F(fEOF)}, {"EQV", tEQV},
    {"FOR", tFOR}, {"FN", tFN}, {"FRE", F(fFRE)}, {"FIX", F(fFIX)},
    {"GOTO", tGOTO}, {"GO TO", tGOTO}, {"GOSUB", tGOSUB},
    {"HEX$", F(fHEX)},
    {"INPUT", tINPUT}, {"IF", tIF}, {"INSTR", tINSTR}, {"INT", F(fINT)}, {"INP", F(fINP)}, {"IMP", tIMP}, {"INKEY$", tINKEYS},
    {"KEY", tKEY},
    {"LOCATE", tLOCATE}, {"LPRINT", tLPRINT}, {"LLIST", tLLIST}, {"LPOS", F(fLPOS)}, {"LET", tLET}, {"LINE", tLINE},
    {"LOAD", tLOAD}, {"LIST", tLIST}, {"LOG", F(fLOG)}, {"LOC", F(fLOC)}, {"LEN", F(fLEN)}, {"LEFT$", F(fLEFT)}, {"LOF", F(fLOF)},
    {"MOTOR", tMOTOR}, {"MERGE", tMERGE}, {"MOD", tMOD}, {"MID$", F(fMID)},
    {"NEXT", tNEXT}, {"NEW", tNEW}, {"NOT", tNOT},
    {"OPEN", tOPEN}, {"OUT", tOUT}, {"ON", tON}, {"OR", tOR}, {"OCT$", F(fOCT)}, {"OPTION", tOPTION}, {"OFF", tOFF},
    {"PRINT", tPRINT}, {"POKE", tPOKE}, {"POS", F(fPOS)}, {"PEEK", F(fPEEK)}, {"PSET", tPSET}, {"PRESET", tPRESET},
    {"POINT", tPOINT}, {"PEN", F(fPEN)},
    {"RUN", tRUN}, {"RETURN", tRETURN}, {"READ", tREAD}, {"RESTORE", tRESTORE}, {"REM", tREM}, {"RESUME", tRESUME},
    {"RIGHT$", F(fRIGHT)}, {"RND", F(fRND)}, {"RENUM", tRENUM}, {"RANDOMIZE", tRANDOMIZE},
    {"SCREEN", tSCREEN}, {"STOP", tSTOP}, {"SWAP", tSWAP}, {"SAVE", tSAVE}, {"SPC(", tSPC}, {"STEP", tSTEP}, {"SGN", F(fSGN)},
    {"SQR", F(fSQR)}, {"SIN", F(fSIN)}, {"STR$", F(fSTR)}, {"STRING$", tSTRINGS}, {"SPACE$", F(fSPACE)}, {"SOUND", tSOUND},
    {"STICK", F(fSTICK)}, {"STRIG", F(fSTRIG)},
    {"THEN", tTHEN}, {"TRON", tTRON}, {"TROFF", tTROFF}, {"TAB(", tTAB}, {"TO", tTO}, {"TAN", F(fTAN)},
    {"USING", tUSING}, {"USR", tUSR},
    {"VAL", F(fVAL)}, {"VARPTR", tVARPTR},
    {"WIDTH", tWIDTH}, {"WAIT", tWAIT}, {"WHILE", tWHILE}, {"WEND", tWEND}, {"WRITE", tWRITE},
    {"XOR", tXOR},
    {0, 0}};
const struct word WORDSX[] = {      /* stored after 0xFE, functions after 0xFD */
    {"CHAIN", xCHAIN}, {"CVI", F(dCVI)}, {"CVS", F(dCVS)}, {"CVD", F(dCVD)}, {"COMMON", xCOMMON}, {"COM", xCOM},
    {"CIRCLE", xCIRCLE}, {"CALLS", xCALLS}, {"DATE$", xDATE}, {"DRAW", xDRAW}, {"FIELD", xFIELD}, {"FILES", xFILES},
    {"GET", xGET}, {"IOCTL", xIOCTL}, {"KILL", xKILL}, {"LSET", xLSET}, {"LCOPY", xLCOPY}, {"MKI$", F(dMKI)},
    {"MKS$", F(dMKS)}, {"MKD$", F(dMKD)}, {"NAME", xNAME}, {"PUT", xPUT}, {"PAINT", xPAINT}, {"PLAY", xPLAY},
    {"RSET", xRSET}, {"RESET", xRESET}, {"SYSTEM", xSYSTEM}, {"TIME$", xTIME}, {0, 0}};
const struct word SPECIAL[] = {
    {"+", tPLUS}, {"-", tMINU}, {"*", tMULT}, {"/", tDIV}, {"^", tEXPT}, {"\\", tIDIV}, {"'", tSNGQ},
    {">", tGREAT}, {"=", tEQUL}, {"<", tLESS}, {0, 0}};

int makupl(int c) { return c >= 'a' && c <= 'z' ? c - 32 : c; }
bool islet(int c) { return c >= 'A' && c <= 'Z'; }
bool tstanm(int c) { return islet(c) || (c >= '0' && c <= '9'); }

/* ---- the scanner ---- */
void chrgt2(scan *s) {
    for (;; s->p++) {
        int c = rd8(s->p);
        if (c == ' ' || c == 9 || c == 10) continue;
        if (c == CONCN2 && s->p == A_NUMCON + 1) { s->p = (bptr)(G.contxt - 1); continue; }     /* step over a constant */
        if (c == CONCON && s->p == A_NUMCON) c = G.consav;
        else if (c >= OCTCON && c < ' ') {
            bptr p = (bptr)(s->p + 1);
            G.consav = (uint8_t)c;
            for (int i = 0; i < 8; i++) G.conlo[i] = 0;
            if (c >= INTCON) {
                G.contyp = (uint8_t)((c - INTCON + 1) * 2);
                for (int i = 0; i < G.contyp; i++) G.conlo[i] = rd8(p++);
            } else {
                G.contyp = T_INT;
                if (c >= ONECON) G.conlo[0] = (uint8_t)(c - ONECON);
                else {
                    G.conlo[0] = rd8(p++);
                    if (c != IN2CON) G.conlo[1] = rd8(p++);
                }
            }
            G.contxt = p;
            s->p = A_NUMCON;
        }
        s->c = c;
        s->end = c == 0 || c == ':';
        s->digit = c >= '0' && c <= '9';
        return;
    }
}
void chrget(scan *s) { s->p++; chrgt2(s); }
void synchr(scan *s, int c) {
    if (rd8(s->p) != c) snerr();
    chrget(s);
}

/* ---- CRUNCH ---- */
static bptr in, out;
static int left_;
static uint8_t donum, dores;

static void emit(int c) {
    wr8(out++, (unsigned)c);
    if (--left_ == 0) error(ERRLBO);
}
static bptr baksp(bptr p) {
    int c;
    do c = rd8(--p); while (c == ' ' || c == 9 || c == 10);
    return (bptr)(p + 1);
}
static int textget(bptr *p) {
    int c;
    do c = rd8(++*p); while (c == ' ' || c == 9 || c == 10);
    return c;
}

/* store the character or token at `in`; REM and quotes copy ahead. False at end of line */
static bool stuff(int c) {
    in++;
    for (;;) {
        emit(c);
        if (c == ':') dores = donum = 0;
        else if (c == tDATA) dores = donum = 1;
        else if (c == tREM) {
            while (rd8(in)) emit(rd8(in++));
            return false;
        }
        return true;
    }
}
static bool copy_quoted(void) {
    do {
        emit(rd8(in++));
        if (rd8(in) == 0) return false;
    } while (rd8(in) != '"');
    return stuff('"');
}

static const uint8_t LINRES[] = {tRESTORE, tAUTO, tRENUM, tDELETE, tEDIT, tRESUME, tERL, tELSE, tRUN, tLIST, tLLIST,
                                 tGOTO, tRETURN, tTHEN, tGOSUB};

static bool put_token(int t, int num) { /* `in` is on the last character of the word */
    donum = (uint8_t)num;
    if (t == tELSE) emit(':');
    if (t == tWHILE) { emit(tWHILE); t = tPLUS; }
    if (t == tSNGQ) {
        emit(':'); emit(tREM); emit(t);
        in++;
        while (rd8(in)) emit(rd8(in++));
        return false;
    }
    if (t == '&') {
        bptr p = in;
        int h = makupl(textget(&p)) == 'H';
        emit(h ? HEXCON : OCTCON);
        in = octcns(in);
        int v = fac_i();
        emit(v & 255); emit(v >> 8 & 255);
        return true;
    }
    return stuff(t);
}
static bool put_word(int t) {
    int num = 0;
    for (size_t i = 0; i < sizeof LINRES; i++) if (LINRES[i] == t) num = 1;
    return put_token(t, num);
}

static bool textmatch(bptr *p, const char *w) {
    for (; *w; w++, ++*p) if (makupl(rd8(*p)) != *w) return false;
    return true;
}

/* 1: word found and stored, 0: not reserved, -1: found and the line ended */
static int reserved(const struct word *w, bool ext) {
    int first = makupl(rd8(in));
    for (; w->name; w++) {
        if (w->name[0] != first) continue;
        bptr p = in;
        if (!textmatch(&p, w->name)) continue;
        int t = w->token & 255;
        const char *e = w->name;
        while (e[1]) e++;
        if (ext || !(*e == '(' || t == tFN || t == tUSR)) {
            int c = makupl(rd8(p));
            if (c == '.' || tstanm(c)) return 0;
        }
        in = p;
        if (ext || w->token > 255) {
            emit(ext ? (w->token > 255 ? 0xFD : 0xFE) : 0xFF);
            donum = 0;
            emit(t);
            return 1;
        }
        in--;
        return put_word(t) ? 1 : -1;
    }
    return 0;
}

static void savint(int v) { emit(v & 255); emit(v >> 8 & 255); }

static void number(int c) {
    if (donum == 1) {               /* a line number */
        if (c == '.') { stuff(c); return; }
        scan s = {.p = in};
        chrgt2(&s);
        int v = linget(&s);
        emit(LINCON);
        in = baksp(s.p);
        savint(v);
        return;
    }
    in = baksp(fin(in, false));
    int v = fac_i();
    if (G.valtyp == T_INT && (v & 0xFF00) == 0) {
        if (v < 10) emit(ONECON + v);
        else { emit(IN2CON); emit(v); }
        return;
    }
    emit(G.valtyp == T_INT ? INTCON : G.valtyp == T_SNG ? SNGCON : DBLCON);
    uint8_t *f = G.dfac + (G.valtyp == T_DBL ? 0 : 4);
    for (int i = 0; i < G.valtyp; i++) emit(f[i]);
}

int crunch(bptr src) {
    in = src; out = A_KBUF; left_ = KBFLEN - 3;
    donum = dores = 0;
    for (;;) {
        int c = rd8(in);
        if (c == 0) break;
        if (c == '"') { if (!copy_quoted()) break; continue; }
        if (c == ' ' || dores) { if (!stuff(c)) break; continue; }
        if (c >= 128) { in++; continue; }
        if (c == '?') { if (!put_word(tPRINT)) break; continue; }
        c = makupl(c);
        if (islet(c)) {
            bptr p = in;
            if (textmatch(&p, "GO ")) {     /* "GO  TO" and "GO SUB"; the odd offsets are Microsoft's */
                textget(&p);
                bptr q = p;
                int t = 0;
                if (textmatch(&q, "TO")) t = tGOTO;
                else if (q = p, textmatch(&q, "UB")) t = tGOSUB;
                if (t) { in = q; put_word(t); continue; }
            }
            int r = reserved(WORDS, false);
            if (r < 0) break;
            if (r > 0) continue;
            if (reserved(WORDSX, true)) continue;
            donum = 255;
            do { emit(c); c = makupl(rd8(++in)); } while (tstanm(c) || c == '.');
            continue;
        }
        if (c == '.' || (c >= '0' && c <= '9')) {
            if (donum == 255) stuff(c); else number(c);
            continue;
        }
        int t = c;
        const struct word *w = SPECIAL;
        while (w->name && w->name[0] != c) w++;
        if (w->name) t = w->token;
        else if (c < 32 && c != 9 && c != 10) t = 32;
        if (!put_token(t, donum == 255 ? 0 : donum)) break;
    }
    int size = KBFLEN + 2 - left_;
    wr8(out, 0); wr8((bptr)(out + 1), 0); wr8((bptr)(out + 2), 0);
    return size;
}
