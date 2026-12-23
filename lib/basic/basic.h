/* basic: a BASIC in the style of DEC's BASIC-PLUS.  cmd/basic.c keeps the
 * program text, compile.c turns it into code for the stack machine in run.c. */
#include <libc.h>
#include <ctype.h>
#include <strings.h>
#include <setjmp.h>
#include "num.h"

enum { T_NUM, T_INT, T_STR };

struct str { unsigned len; char s[]; };		/* NUL kept after s[len] */
union cell { num n; int i; struct str *s; };	/* a stored value */
struct value { char t; union cell u; };

struct var {
	char name[16];		/* upper case, with its % or $ */
	char type, array;
	unsigned d1, d2;	/* highest subscripts; d2 0 for one dimension */
	union cell v, *a;
};

#define MAXVARS 200
#define MAXFNS 16
#define MAXPARAMS 5
#define CHANNELS 8

/* result: the variable a multi-line DEF assigns, or -1 */
struct fn { char name[16]; int entry, nparams, params[MAXPARAMS], result; char type; };

extern struct var *vars;		/* nvars of them, up to MAXVARS: grown as the program names them */
extern int nvars;
extern struct fn fns[MAXFNS];
extern int nfns;

struct line { unsigned num; char *text; };
extern struct line *prog;
extern int nlines;

/* the compiled program */
struct linepc { unsigned num; int pc; };
extern unsigned char *code;
extern int ncode;
extern struct linepc *lines;		/* nlines of them */
extern int *datapc;			/* each DATA item, in order */
extern unsigned *dataline;
extern int ndata;

extern jmp_buf failed;
extern int errcode;
extern unsigned errline;
void fail(int, const char *) __attribute__((noreturn));
void *alloc(unsigned);
struct str *mkstr(const char *, unsigned);

void compile_program(void);		/* prog[] into code[] */
int compile_immediate(const char *);	/* appended; returns its pc */
void run_reset(void);			/* variables, files, stacks */
void run_from(int pc);			/* until it stops */
void run_immediate(int pc);		/* leaves CONT as it was */
int can_continue(void);
void run_continue(void);
void forget_continue(void);
extern volatile int interrupted;

/* print column of channel 0 */
extern int column;

enum {
	/* ints follow some of these, two bytes each, low first */
	OP_END, OP_STOP, OP_STMT /* line */, OP_NUM /* 4 bytes */, OP_INT /* v */,
	OP_STR /* len, bytes */, OP_LOAD /* var */, OP_STORE /* var */,
	OP_LOADA /* var, subscripts */, OP_STOREA /* var, subscripts */,
	OP_DIM /* var, subscripts */,
	OP_TONUM, OP_TOINT, OP_TONUM2 /* the one below the top */,
	OP_ADD, OP_SUB, OP_MUL, OP_DIV, OP_POW, OP_NEG,
	OP_IADD, OP_ISUB, OP_IMUL, OP_IDIV, OP_INEG, OP_CAT,
	OP_EQ, OP_NE, OP_LT, OP_LE, OP_GT, OP_GE,	/* any two of a type */
	OP_NOT, OP_AND, OP_OR, OP_XOR,
	OP_JMP /* pc */, OP_JZ /* pc */, OP_GOSUB /* pc */, OP_RETURN,
	OP_ON /* gosub, n, n pcs */,
	OP_FOR /* var, limit, step, past NEXT */, OP_NEXT /* var, or -1 */,
	OP_FORNEXT /* var, step: FOR ... WHILE */,
	OP_USING, OP_USINGVAL, OP_USINGEND /* newline */,
	OP_MAT /* which, dims, dest, a, b */,
	OP_FIELDCHAN, OP_FIELD /* var, nsub */, OP_LSET /* right, var, nsub */,
	OP_GET, OP_PUT,
	OP_CHAN, OP_NOCHAN, OP_PRINT, OP_ZONE, OP_NL, OP_TAB,
	OP_INPUT /* prompt */, OP_READITEM /* type: next input item */,
	OP_LINEINPUT, OP_READ /* type */, OP_RESTORE /* line */,
	OP_OPEN /* mode: 0 input, 1 output, 2 records */, OP_CLOSE, OP_RANDOMIZE,
	OP_ONERROR /* pc */, OP_RESUME /* pc, 0 to retry */,
	OP_CALLFN /* fn */, OP_FNRET, OP_FUNC /* which, nargs */,
	OP_KILL, OP_NAME, OP_SLEEP, OP_CHAIN, OP_CHANGE /* array, 0: string to array */,
};

/* built-in functions: compile.c's table is in this order */
enum {
	F_ABS, F_INT, F_FIX, F_SGN, F_SQR, F_SIN, F_COS, F_ATN, F_EXP, F_LOG,
	F_LOG10, F_RND, F_LEN, F_LEFT, F_RIGHT, F_MID, F_INSTR, F_CHR, F_ASCII,
	F_STR, F_VAL, F_SPACE, F_STRING, F_NUM1, F_PI, F_ERR, F_ERL,
	F_CVTIS, F_CVTSI, F_CVTFS, F_CVTSF, F_DET, F_NUM, F_NUM2,
	F_SEG, F_TAN, F_EDIT, F_TIMES, F_DATES, F_TIME, F_ERT, F_RAD, F_SWAP, F_POS,
	F_CCPOS, F_SYS, F_BUFSIZ, F_NUM1S,
};

enum {
	M_READ, M_PRINT, M_INPUT, M_ZER, M_CON, M_IDN, M_COPY, M_ADD, M_SUB,
	M_MUL, M_SCALE, M_TRN, M_INV,
};

/* mat.c; returns after doing one MAT statement */
void mat(int which, int ndims, int dest, int a, int b);
extern num matdet;
extern int matrows, matcols;		/* what MAT INPUT read */
void dim(struct var *, long, long);
/* for MAT: the machine's stack, input and output */
int popint(void);
num popnum(void);
void mat_read(struct var *, union cell *);
void mat_print(struct var *, const union cell *, int sep);
void mat_newline(void);
int mat_input(struct var *, union cell *, int first);	/* 0: no more */

/* using.c: PRINT USING */
void using_start(struct str *);		/* takes the string */
void using_value(struct value *, void (*emit)(const char *, unsigned));
void using_end(void (*emit)(const char *, unsigned));
