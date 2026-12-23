/* bbsadm: what its parts share.  The base (bbsadm.c) has the screen; the rest
 * is in overlays, which take turns in the program's code space:
 *	adpages.c	nodes, users, messages, doors, texts, settings
 *	adfiles.c	the file areas and the files in them
 *	adsetup.c	-i and -m, and becoming the user bbs
 * What they use of each other is here, and not static. */
#ifndef BBSADM_H
#define BBSADM_H
#include "bbs.h"
#include <tui.h>

enum { P_NODES, P_USERS, P_MSGS, P_FILES, P_DOORS, P_TEXT, P_SET, P_LOG, NPAGE };
#define ON(fg) ((fg) | (tui_colors.window & 0xf0))	/* a colour on the window's background */
#define NROW (tui_rows - 9)		/* rows of the list: the window is 4 less than the screen, and 5 are headings */
#define NTEXTS 12

extern int inarea;			/* the files page shows this area's files */
extern struct farea fa;
extern int page, sel, top, count;
extern int idx[512];			/* the record behind each row */
extern char note[80];
extern int esc, want;
extern u8 collapsed[MAXFAREA], fpar[MAXFAREA], fuse[MAXFAREA], fkind[MAXFAREA];
extern const char *const texts[NTEXTS], *const sname[9];

void status(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
const char *pagetitle(void);
int field(const char *label, char *v, int max);	/* 1 if changed */
long numfield(const char *label, long v, long lo, long hi);
int sure(const char *q);
char *fdat(int a);
int pending(int area);
int nch(int i);

/* the overlays' */
void nodes(int c), users(int c), msgs(int c), doors(int c), edtext(int c), settings(int c);
void fareas(int c);
int scanarea(int area, const char *dir, int *described);
int tobbs(void);
int install(void);
void upkeep(void);
int addareas(void);
#endif
