/* The BBS: what bbs, bbsadm and bbsxfer share.  See README.md here.
 *
 * Everything lives under BBSDIR, owned by the unprivileged user "bbs".  The
 * .dat files are arrays of the fixed-size records below, rewritten in place
 * under a lock (store.c).  The system has no file locks, so a lock is a file
 * made with link(), holding its owner's pid. */
#ifndef BBS_H
#define BBS_H
#include <libc.h>
#include <strings.h>

#define BBSDIR "/bbs"
#define STOCK "/lib/bbs"		/* the text as shipped */
#define BBSUSER "bbs"

#define NAMESZ 24
#define FNAME 64			/* a file's name here: 63 characters (the system's own disk keeps 14) */
#define PATHSZ 140			/* an area's path (63), a slash and a file's name */
#define MAXAREA 20			/* message areas; 0 is private mail */
#define MAXFAREA 200			/* a parent is a u8: up to 254 */
#define MAXDOOR 20
#define MAXNODE 32
#define SYSOP 200			/* this level and up manages the BBS */
#define MAXTEXT 6000			/* bytes in one message */

/* users.dat: 256 bytes each */
struct user {
	char name[NAMESZ], salt[10], hash[66], from[NAMESZ];
	u8 level, flags;
	u8 rows;
	u8 fails;			/* wrong passwords since the last right one */
	u16 calls, posts, ups, downs;
	u16 mins;			/* a day; 0: the BBS's setting */
	u16 used;			/* minutes used on day */
	u16 day;			/* days since 1970 */
	u32 first, last;
	u32 read[MAXAREA];		/* the last message read in each area */
	u8 spare[26];
};
#define U_USED 1
#define U_LOCK 2
#define U_PLAIN 4			/* no colour, whatever the terminal can do */

/* areas.dat: 64 bytes each */
struct area {
	char name[NAMESZ], desc[32];
	u8 rd, wr, used, pad;
	u16 max;			/* messages kept by bbsadm -m; 0: all */
	u16 pad2;
};

/* msg/NN.idx: a header, then one struct msg for each message, in order of
 * num.  The text is in msg/NN.tG, G being the header's gen. */
struct mhead { u32 next; u16 gen; u8 spare[122]; };
struct msg {				/* 128 bytes */
	u32 num, reply, date, off;
	u16 len, flags;
	char from[NAMESZ], to[NAMESZ], subj[56];
	u8 spare[4];
};
#define M_DEL 1
#define M_READ 2			/* mail: its addressee has read it */

/* fareas.dat: 96 bytes each */
struct farea {
	char name[NAMESZ], path[64];
	u8 rd, wr, used;
	u8 parent;			/* the area it is under, +1; 0: at the top */
	u16 nfiles;			/* approved, for the menu */
	u8 kind, pend;			/* FA_SECT: holds other areas, not files; uploads that wait */
};
#define FA_SECT 1
/* files/NN.fl: 144 bytes each (before names grew to 63 characters it was NN.dat, 96 bytes: store.c
 * makes those over once) */
struct fent {
	char name[FNAME], by[NAMESZ], desc[44];
	u32 size, date;
	u16 downs;
	u8 flags, pad;
};
#define F_USED 1
#define F_NEW 2				/* waits for the sysop, in hold/NN */

/* files/NN.ab: for the same entry in NN.fl, what FILES.BBS says when it is
 * more than fits there, or nothing; it is for a file of this name.  304 bytes. */
#define ABOUTSZ 240
struct about { char name[FNAME], text[ABOUTSZ]; };

/* doors.dat: 128 bytes each */
struct door { char name[32], cmd[88]; u8 level, used; u16 mins; u8 spare[4]; };

/* nodes.dat: 64 bytes each */
struct node {
	u16 pid;			/* 0: free */
	u16 uno;			/* the user's record number + 1; 0 until known */
	u8 flags, pad;
	char user[NAMESZ], line[8], what[22];
	u32 since;
};
#define N_KICK 1			/* leave now */
#define N_PAGE 2			/* node/NN.msg has something */
#define N_CHAT 4			/* come to the chat room */

struct cfg {
	char name[40], sysop[NAMESZ];
	int newusers, newlevel, mins, idle;
	int maxfail;			/* wrong passwords that close a name; 0: any number */
	long minfree, maxup;		/* KB */
};

_Static_assert(sizeof(struct user) == 256, "user");
_Static_assert(sizeof(struct area) == 64, "area");
_Static_assert(sizeof(struct msg) == 128 && sizeof(struct mhead) == 128, "msg");
_Static_assert(sizeof(struct farea) == 96 && sizeof(struct fent) == 144, "file");
_Static_assert(sizeof(struct about) == 304, "about");
_Static_assert(sizeof(struct door) == 128, "door");
_Static_assert(sizeof(struct node) == 64, "node");

/* store.c */
extern struct cfg cfg;
int lock(const char *name);		/* waits; 0 if it cannot be had */
void unlock(const char *name);
int rget(const char *file, unsigned n, void *rec, unsigned size);	/* 1 if there is one */
int rput(const char *file, unsigned n, const void *rec, unsigned size);
void cfgload(void);
int cfgsave(void);
void logmsg(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
void clean(char *s);			/* printable ASCII only, no blanks at the ends */
int finduser(const char *name, struct user *u);		/* record number or -1 */
int shut(const struct user *u);		/* closed by wrong passwords? */
int adduser(struct user *u);
void setpass(struct user *u, const char *pw);
int chkpass(const struct user *u, const char *pw);
void deluser(int n);
u16 today(void);
int canread(const struct area *a, int area, const struct user *u);
int mget(int area, u32 num, int dir, struct msg *m, const char *who);
int mtext(int area, const struct msg *m, char *buf);
int mpost(int area, struct msg *m, const char *text, int len);
int mflag(int area, u32 num, int flag);
u32 mlast(int area);
int mpurge(int area, unsigned keep);	/* how many went; -1 failed */
void mdrop(int area);
int alive(u16 pid);
int nodeget(int n, struct node *);	/* 1 if somebody is on it */
int nodeflag(int n, int flag);
int nodepage(int n, const char *from, const char *text);
int fileok(const char *name);		/* a name an upload may have */
int copy(const char *from, const char *to);	/* 1 if it worked */
char *holdpath(int area, const char *name);	/* where an upload waits; name "": the directory */
const char *release(int area, const char *dir, const char *name);	/* from there to dir; 0 or what is wrong */
int special(const char *name);		/* FILE_ID.DIZ or FILES.BBS, which are about files */
int infile(char *path, const char *dir, const char *name);	/* name in capitals or small letters */
void plain(char *s, int max);		/* no control characters or escape sequences */
char *fbdesc(char *l);		/* a FILES.BBS line: the name ended, the description returned */
char *aboutdat(int area);
char *fdat(int area);			/* files/NN.fl: the records of an area's files */
int longnames(const char *dir);	/* does the disk dir is on keep long names? */
int aboutget(int area, int n, const struct fent *f, char *text);	/* text: ABOUTSZ */
void aboutput(int area, int n, const struct fent *f, const char *text);	/* "": none */
int fadd(int area, struct fent *f);	/* new entry: its number or -1 */
void fcount(int area);
long diskfree(const char *path);	/* KB */

/* term.c */
#define K_UP 0x101
#define K_DOWN 0x102
#define K_RIGHT 0x103
#define K_LEFT 0x104
#define K_NONE 0x1ff			/* the time given has passed */
extern int color, rows, nlines;
void pcline(const char *s);		/* print it, in the PC's characters */
/* The PC's line drawing, for out()'s format and the text files: what the
 * terminal has instead (or + - | on one with no such characters) goes out. */
#define LH "\304"		/* single: horizontal, vertical, corners, tees */
#define LV "\263"
#define LTL "\332"
#define LTR "\277"
#define LBL "\300"
#define LBR "\331"
#define LLT "\303"
#define LRT "\264"
#define DH "\315"		/* double */
#define DV "\272"
#define DTL "\311"
#define DTR "\273"
#define DBL "\310"
#define DBR "\274"
extern volatile int gone;		/* hung up, or told to go */
extern void (*ontick)(void);		/* each second spent waiting for a key */
extern void (*onbye)(void);		/* clean up before leaving */
extern const char *(*onvar)(const char *);
extern char *inprompt, *inbuf;		/* what is being typed, to show again */
extern u32 lastkey;
void termbegin(void), termraw(void), termend(void);
void bye(int status) __attribute__((noreturn));
int key(long ms);			/* -1: for ever.  Never returns once gone */
void out(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
void interrupt(void), resume(void);	/* round output in the middle of typing */
int ask(const char *prompt, char *buf, int max, int flags);
#define A_HIDE 1			/* show stars */
#define A_KEEP 2			/* start with what is in buf */
#define A_WRAP 4			/* full: return the length, with the last word kept */
int yes(const char *prompt, int def);
int more(void);				/* after each line: 0 if enough was seen */
int show(const char *file);		/* text/file, with its codes */
void anykey(void);
void drain(int failed);			/* after a file transfer */
int termcharset(void);			/* what detect found: 0 ASCII, 1 the PC's, 2 UTF-8, 3 7-bit with DEC line drawing */
void detect(void);			/* ask the terminal its size, and so if it knows ANSI */
u32 secs(void);				/* since boot: the clock may be set */
#define clear() out("\033[2J\033[H")
#define at(r, c) out("\033[%d;%dH", (r), (c))
char *dstr(u32 t, char *b);		/* "12 Dec 26 14:05" */

/* chat.c */
extern const char *chatname;
void chat(void);
#endif
