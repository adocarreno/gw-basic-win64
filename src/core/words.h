/* words.h - reserved word tables shared by the tokenizer and LIST */
#ifndef WORDS_H
#define WORDS_H
struct word { const char *name; int token; };   /* token > 255: a function */
#define F(t) ((t) | 256)
extern const struct word WORDS[], WORDSX[], SPECIAL[];
#endif
