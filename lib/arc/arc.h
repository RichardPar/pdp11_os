/* What gzip, zip, lha and tar share.  A process has 56 KB of data, so the
 * compressor's window and tables and the expander's window are the same
 * memory (arcmem): a program does one or the other at a time. */
#ifndef ARC_H
#define ARC_H
#include <libc.h>

#define WSIZE 8192		/* the compressor's window; lh5's, too */
#define HSIZE 2048
#define NTOK 2048		/* literals and matches in a block */
#define MAXPATH 128

/* The expander's window, or the compressor's with its hash chains.  32 KB is
 * one byte too big for an array in C: lz.c asks the assembler for it. */
#define WIN 32768U
extern u8 arcmem[];
#define WBUF (WSIZE + WSIZE / 2)
#define HEAD ((u16 *)(arcmem + WBUF))
#define PREV (HEAD + HSIZE)
/* The expander's tables, or the compressor's block. */
extern u16 arctab[NTOK / 2 * 3];
#define tok_d arctab				/* a match's distance; 0 for a literal */
#define tok_c ((u8 *)(arctab + NTOK))		/* a literal, or a match's length - 3 */

/* ---- util.c: compressed input ---- */
extern u16 arc_short;		/* bytes asked for past the end */
void inopen(int fd);		/* from here to the end of the file */
void inlimit(u32 n);		/* only n more */
void inseek(u32 off);
int inb(void);			/* 0, and arc_short counts, past the end */
u16 inbuf(u8 *, u16 n);		/* how many there were */

/* ---- plain data, in and out, with its check and length ---- */
extern int arc_ifd, arc_ofd;	/* ofd -1: only check it */
extern u8 arc_bad;		/* a read or a write has failed (and been reported) */
extern u32 arc_size;
extern u16 crc_hi, crc_lo;	/* CRC-32, inverted; or CRC-16 in crc_lo */
void crcinit(int bits);		/* 32 or 16 */
void crcstart(void);
void crcupdate(const u8 *, u16);
u32 crcvalue(void);
u16 rdata(u8 *, u16 n);
void wdata(const u8 *, u16 n);
int copyin(void);		/* inb() to wdata(): a stored member */

/* ---- compressed output ---- */
extern u32 arc_packed;
void putstart(void);
void putb(u8);
void putflush(void);
int wrall(int fd, const void *, u16);

/* ---- lz.c, deflate.c, inflate.c, lzh.c ---- */
extern u16 ntok;		/* in tok_c and tok_d */
void lz(int level, int maxlen, void (*block)(int last));
void hufflen(const u16 *freq, int n, int maxbits, u8 *len);
void deflate(int level);	/* rdata() to putb() */
const char *inflate(void);	/* inb() to wdata(); 0 or what is wrong */
void lh5(void);
const char *unlh(int method, u32 size);	/* 4, 5 or 6 */

/* ---- names and files ---- */
u16 get2(const u8 *);
u32 get4(const u8 *);
void set2(u8 *, u16);
void set4(u8 *, u32);
u32 dostime(u32 t);		/* to MS-DOS's date and time, and back */
u32 untime(u32 d);
int globbed(const char *pat, const char *name);
int wanted(char **pats, const char *name);	/* a pattern, or under a name given */
char *cleanname(char *);	/* a name as an archive has it: relative; 0 if it has ".." */
int outfile(char *path, int force);	/* makes it and its directories; -1 if not */
void outdone(const char *path, int fd, unsigned mode, u32 mtime);
int outdir(char *path, unsigned mode);
int walk(char *path, int recurse, int (*)(const char *, struct stat *));	/* path: MAXPATH */

/* ---- a list of files to go in, and the new archive, kept on disk ---- */
int liststart(const char *archive);	/* makes both: the new archive's descriptor */
int listfile(const char *path, struct stat *);	/* for walk() */
int listhas(const char *name);
int listnext(char *path);	/* 0 at the end */
void listrewind(void);
int listend(const char *archive, int ok);	/* puts the new archive in place, or removes it */
int spool(void);		/* another work file */
int copybytes(int from, int to, u32 n);
extern int junkpaths;
extern const char *prog;
extern int arc_rc;
void oops(const char *name, const char *why);	/* why 0: errno's */
#endif
