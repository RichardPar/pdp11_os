#ifndef KERNEL_H
#define KERNEL_H
#include <sys/types.h>
#include <sys/abi.h>
#include <errno.h>
#include <signal.h>

#define NPROC 64
#define NOFILE 32	/* for each process: see struct user */
#define NFILE 200
#define NINODE 180
#define NBUF 200
#define NTEXT 30
#define NKL 4		/* console + 3 KL11s */
#define NRL 4		/* RL11 drives */
#define NRK 8		/* RK11 drives */
#define NRP 8		/* RH70 drives */
#define NTU 2		/* TU58 cartridges, served by tu58d */
#define TU0 (NRL + NRK + NRP)	/* first TU58's disk device */
#define RP0 (TU0 + NTU)	/* RP unit 0 when it is not the root */
#define NRA 8		/* MSCP drives */
#define RA0 (RP0 + 1)
#define NDISK (RA0 + NRA)	/* disk devices: 0 rp0 as the root, 1-4 rl0-rl3, 5-12 rk0-rk7,
				 * 13-19 rp1-rp7, 20-21 tu0-tu1, 22 rp0 otherwise, 23-30 ra0-ra7 */
#define ISRA(dev) ((dev) >= RA0 && (dev) < NDISK)
#define ISTU(dev) ((dev) >= TU0 && (dev) < RP0)
#define NPTY (NPROC / 2)	/* each needs a process at both ends */
#define PTMX 0377	/* minor of /dev/ptmx: any free pty */
#define PTY0 12		/* minor of ttyp0 */
#define NTTY (PTY0 + NPTY)	/* 0 console, 1-8 DZ11, 9-11 KL11 units 1-3, ptys */
#define NPIPE 16
#define PIPSIZ 4096
#define BLK 512
#define FSBASE 256	/* disk block of filesystem block 0 */
#define FSB(dev) (ISTU(dev) ? 0 : FSBASE)	/* a cartridge's is its first block: tapes
					   from other systems are read as they are */
/* The rate the KW11-L interrupts at, the mains frequency, is mach.hz: this at
 * boot, and sethz() changes it (dnetd does, if a router's hellos say so). */
#ifndef LINE_HZ
#define LINE_HZ 60
#endif
#if LINE_HZ != 50 && LINE_HZ != 60
#error LINE_HZ must be 50 or 60
#endif

#define USTACK 0160000u	/* user stack page, 8 KB */
#define USTKSZ 8192u
#define CLICKS(n) ((u16)(((u32)(n) + 63) >> 6))
#define KSTKCL 64	/* 4 KB kernel stack */
#define PSW (*(volatile u16 *)0177776)
#define CPA(c) ((u32)(c) << 6)

struct frame { u16 no, usp, r5, r4, r3, r2, r1, r0, pc, ps; };

struct dinode {		/* 64 bytes on disk */
	u16 mode, nlink, uid, gid;
	u32 size, mtime;
	u32 addr[12];	/* 9 direct, indirect, double, triple; addr[0] = rdev */
};
/* In core: the dinode's first 20 bytes.  The other block addresses, which only
 * fs.c wants, are kept outside kernel data (see apa() there). */
struct inode { u16 ino, ref; u8 lock, valid, text, dev, mnt;	/* mnt: disk mounted here */
	 u8 dirty;	/* remote: written since taken */
	 struct {
		u16 mode, nlink, uid, gid;
		u32 size, mtime;
		u32 addr[1];
	 } d; };
#define NRFS 4		/* remote mounts: devices NDISK on */
#define REMOTE(dev) ((dev) >= NDISK)

/* An overlaid program (a.out 0431) has nov overlays, mapped from I page
 * ovpage after base clicks of its own; its last click holds where each
 * ends (see textget). */
struct text { struct inode *ip; u16 click, size, ref, base; u8 nov, ovpage; };

struct pipe { u16 click, rd, count; u8 readers, writers, used; };

struct file {
	u8 ref, gen;		/* gen: tty generation, network slot, or rfs */
	u16 mode;
	struct inode *ip;
	union { struct pipe *pipe; struct sock *sock; };
	u32 off;
};
/* file modes: 1 read, 2 write, 4 append, and */
#define F_NET 010
#define F_PTY 020	/* pty master */
#define F_NONBLOCK 040
#define F_SOCK 0100
#define F_SOCKCTL 0200
#define F_RFS 0400	/* a remote mount's server channel */
#define F_TU 01000	/* tu58d's channel, /dev/tuctl */

/* The FP11's registers, for a process.  Used only if there is one. */
struct fpregs {
	u16 fps;
	u16 ac[6][4];
};

/* What is wanted of a process only while it runs: at the bottom of its kernel
 * stack, so that it takes no kernel data.  U is the current process's; the
 * scheduler and interrupt handlers must not use it. */
struct user {
	struct fpregs fp;	/* first: low.s knows its address */
	struct file *of[NOFILE];
};
#define U (*(struct user *)(0160000u - KSTKCL * 64u))

struct proc {
	u8 state;
	u8 intr:1;		/* sleep may be broken by a signal */
	u8 pri:2;		/* 0 just woke .. 3 uses its whole slices */
	u8 nice:3;		/* 0 .. 7, set by nice(2); adds to pri */
	u8 poll:1;		/* asleep in kpoll: chan is a mask of SELBITs, not an address */
	u16 pid, ppid, pgrp, uid, euid, gid, egid, umask;
	const void *chan;
	u16 sigpend, sighand[NSIG], status;
	u16 ksp, kstk;		/* saved sp, kernel stack click */
	struct text *text;
	u16 dclick, dsize, sclick;	/* dsize in clicks */
	u16 ovclick, ovsize;	/* the overlay mapped: overlay() */
	u16 alarm, tty;		/* tty: minor + 1 */
	u32 ticks;
	struct inode *cwd;
	char comm[DIRSIZ];
};
extern struct proc proc[NPROC], *cur;
extern u8 nproc_hi;	/* slots at or above this have never been used */
extern u32 now, uptime;	/* uptime: seconds since boot */
extern volatile u16 ticks, tickhi;
extern volatile u8 subsec;
extern u8 resched;
/* A process in kpoll sleeps on a mask of the channels its files wake, one bit
 * for each (a hash, so two channels may share a bit: that only costs a
 * wasted wakeup).  Everything it does not name leaves it asleep. */
#define SELBIT(c) (1u << ((((u16)(c) >> 1) ^ ((u16)(c) >> 6)) & 15))
#define SELALL 0xffffu
u16 pollmask(struct file *f);
u16 ttymask(int m);
u16 sockctlmask(struct file *f);

/* blk counts from FSBASE; earlier blocks of a disk wrap below zero. */
struct buf { u32 blk; u16 click; u8 flags, dev; struct buf *hash, *qnext; };
#define B_BUSY 1
#define B_VALID 2
#define B_DIRTY 4
#define B_WRITE 8	/* I/O in progress is a write */
#define B_IO 020
#define B_ERR 040
#define B_REF 0100	/* used recently */
#define B_WANT 0200	/* a process sleeps until it is released */

/* low.s */
u16 spl(u16);
u16 div32(u16 hi, u16 lo, u16 d, u16 *rem);
void swtch(u16 *save, u16 sp, u16 kdsa6);
void trapret(void);
void cpuwait(void);
void cpuhalt(void);
void cpuboot(u16 click, u16 dev);	/* start the loader staged at click */
/* mem.c */
u32 kpa(const void *);
void pcopy(u32 dst, u32 src, u16 n);
void pzero(u32 dst, u16 n);
int devmem(u16 minor, u32 pa, u16 n);	/* read /dev/zero (1), /dev/urandom (2), /dev/random (3) */
/* rand.c */
void rndevent(u16 v);				/* an event to stir the pool with */
int rndread(u32 pa, u16 n);
int rndwrite(u32 pa, u16 n);
u16 memalloc(u16 clicks);
void memfree(u16 click, u16 clicks);
void meminfo(struct minfo *);
extern u16 kclicks, topclick;
u16 memavail(void);
u32 upa(u16 va, u16 n);
int copyin(void *k, u16 va, u16 n);
void ufetch6(u16 *dst, u16 va);
int copyout(u16 va, const void *k, u16 n);
int ustrlen(u16 va, u16 max);
int ustr(char *k, u16 va, u16 max);
void usegs(struct proc *);
extern struct proc *segown;	/* whose segmentation registers are loaded */
/* proc.c */
int sleep(const void *chan, int intr);
void wakeup(const void *chan);
void wakeup_io(const void *chan);
void sched(void);
void scheduler(void);
void psignal(struct proc *, int);
void pgsignal(u16 pgrp, int);
int issig(void);
void dosig(struct frame *);
int fork(struct frame *);
int overlay(u16 n);
void exit(u16 status) __attribute__((noreturn));
int wait(u16 ustatus, int nohang);
int exec(struct frame *, u16 path, u16 argv, u16 envp);
int setbrk(u16);
void procinfo(struct minfo *);
void proc0(void);
int nlive(void);
int quiesce(void);
extern u8 halting;
/* trap.c, syscall.c */
void syscall(struct frame *);
void clock(struct frame *);
/* bio.c */
void binit(void);
struct buf *getblk(int dev, u32);
struct buf *bread(int dev, u32);
int badbuf(struct buf *);
int bflush(int dev);
void binval(int dev);
int rawio(int dev, u32 pa, u32 off, u16 n, int write);
int raraw(int dev, u32 blk, u32 pa, u16 n, int write);	/* ra.c: one command for n bytes */
void brelse(struct buf *);
void biodone(struct buf *);
void binfo(struct minfo *);
/* fs.c */
extern u8 rootdev;	/* disk booted from */
void iinit(void);
void fsinit(void);
void inodeinfo(struct minfo *);
int fsbusy(int dev);
u32 fsguard(int dev);
int diskno(u16 minor);
u32 disksize(int dev);
int fixable(int dev);
void fsreload(void);
void fsclean(void);
int fsmount(int dev, struct inode *on, const char *name);
int fsumount(int dev);
int mntinfo(int dev, struct mnt *);
int dfinfo(int dev, struct dfree *);
struct inode *cross(struct inode *);
int inuse(int dev);
struct inode *rfson(int dev);
void rfsgetattr(struct inode *);
int rfssetattr(struct inode *);
int rfsio(struct inode *, int op, u32 pa, u32 off, u16 n);
u16 rfslookup(struct inode *, const char *);
u16 rfsalloc(int dev);
int rfslink(struct inode *, const char *, u16 ino, u16 mode);
int rfsunlink(struct inode *, const char *, u16 mode);
void rfsrelease(struct inode *);
int rfsread(struct file *, u32 pa, u16 n);
int rfswrite(struct file *, u32 pa, u16 n);
void rfsclose(struct file *);
int rfsmount(struct inode *on, const char *dir, const char *from, struct file **);
int rfsumount(int dev);
int rfsinfo(int dev, struct mnt *);
struct inode *iget(int dev, u16);
struct inode *idup(struct inode *);
void ilock(struct inode *);
void iunlock(struct inode *);
void iput(struct inode *);
void iupdate(struct inode *);
void itrunc(struct inode *);
struct inode *ialloc(int dev, int *err);
int readi(struct inode *, u32 pa, u32 off, u16 n);
int writei(struct inode *, u32 pa, u32 off, u16 n);
int access(struct inode *, int mode);
struct inode *namei(const char *path, int *err);
struct inode *nameiparent(const char *path, char *name, int *err);
u16 dirlookup(struct inode *, const char *, u32 *off);
int dirlink(struct inode *, const char *, u16 ino);
int dirempty(struct inode *);
/* file.c */
void fileinfo(struct minfo *);
struct file *falloc(void);
void fclose(struct file *);
int fileread(struct file *, u16 va, u16 n);
int filewrite(struct file *, u16 va, u16 n);
int mkpipe(struct file **, struct file **);
int filepoll(struct file *);
extern u8 selwait;	/* pollers sleep here; any wakeup wakes them */
extern u8 seltimed;	/* a poller has a deadline: seldue, in ticks */
extern u16 seldue;
/* sock.c */
struct sock;
void sockclose(struct sock *);
extern u16 sockpend;
void sockflush(void);
extern u32 nswitch;
void sockserverclose(struct file *);
int sockread(struct file *, u32 pa, u16 n, u32 apa);
int sockwrite(struct file *, u32 pa, u16 n, u32 apa);
int sockpoll(struct file *);
int sockctlpoll(struct file *);
long s_sock(u16 *);
/* tty.c */
int ttypoll(int m, struct file *);
int ptypoll(int u);
/* auto.c */
u16 memsize(void);	/* mem.c: clicks fitted */
u32 dmamap(int, u32);	/* mem.c: bus address for DMA */
int probe(volatile void *);	/* low.s: 1 if the address responds */
void fpsave(struct fpregs *), fprestore(const struct fpregs *);
void forkret(void);
int fpprobe(void);		/* low.s: 1 if there is an FP11 */
extern struct machinfo mach;
/* No Unibus map: a Q-bus machine.  One kernel runs on both; what differs is
 * chosen by this, found out at boot, and not by the model number. */
#define QBUS (!(mach.dev & D_UBMAP))
extern u16 nofault;
void floatint(u16 vec);
u16 findvec(volatile u16 *csr, u16 on);
int setvec(u16 vec, void (*fn)(int), int arg);
/* tty.c, dz.c, kl.c, rp.c */
int ttyopen(int minor, struct file *, int nowait);
int ttyread(int minor, struct file *, u32 pa, u16 n);
int ttywrite(int minor, struct file *, u32 pa, u16 n);
int ttyctl(int minor, int set, u16 flags);
void ttyinput(int minor, int c);
void ttywake(void);
int ttynext(int minor);
void ttycarrier(int minor, int on);
void ttyhup(int minor);
void ttyrelease(struct proc *);
extern u8 ptyout;	/* counts when a pty has output: wakes network reads */
int ptyopen(int u);
void ptyclose(int u);
int ptyread(int u, u32 pa, u16 n);
int ptywrite(int u, u32 pa, u16 n);
void ptyinit(void);
void dzinit(void);
void dzstart(int line);
void dzrint(int);
void dzxint(int);
void dzpoll(void);
void cninit(void);
void klinit(void);
int crywrite(u32 pa, u16 n);		/* cry.c: /dev/crypto, kek's crypto accelerator's registers */
void klstart(int unit);
void klrint(int unit);
void klsoft(void);
void klkick(void);
void kltick(void);
void klflush(int unit);
int ttyroom(int minor);
int ttyfill(int minor, const volatile u8 *p, int n);
void klxint(int unit);
void cnputc(int);
void rpinit(void);
void rpstart(struct buf *);
void rpintr(void);
void rpwait(void);
void rlinit(void);
void rlstart(struct buf *);
void rlintr(void);
void rainit(void);
void raintr(void);
void rastart(struct buf *);
void rawait(void);
int raopen(int unit, int write);
u32 rasize(int unit);
void rlwait(void);
int rlopen(int unit, int write);
u32 rlsize(int unit);
void rkinit(void);
void rkintr(void);
void rkwait(void);
int rpopen(int unit, int write);
u32 rpsize(int unit);
int rpunit(int dev);
int tuattach(struct file *);
int tuopen(int dev);
u32 tusize(void);
void tustart(struct buf *);
void tuwait(void);
int turead(struct file *, u32 pa, u16 n);
int tuwrite(struct file *, u32 pa, u16 n);
void tuclose(struct file *);
int packopen(int dev, int write);	/* RL or RK, by disk device */
u32 packsize(int dev);
void packstart(struct buf *);
/* mod.c */
struct module {
	const char *name;
	int (*start)(void);	/* find the hardware */
	void (*stop)(void), (*intr)(void);
	int (*open)(void);		/* a slot number, or an error */
	void (*close)(int slot);
	/* read: sleep on &ptyout; return 0 if it changed since this slot looked */
	int (*read)(int slot, u32 pa, u16 n), (*write)(u32 pa, u16 n);
	int (*ready)(int slot);		/* a frame waits */
	void (*info)(struct modinfo *);
	int (*setmac)(const u8 *mac);	/* the card's address; 0 is the default */
};
int modload(const char *path);
int modunload(void);
int modstat(struct modinfo *);
void modintr(void);
int netopen(struct file *);
void netclose(struct file *);
int netread(struct file *, u32 pa, u16 n);
int netready(struct file *);
int netsetmac(const u8 *);
int netwrite(u32 pa, u16 n);
/* printf.c */
void printf(const char *, ...);
void panic(const char *) __attribute__((noreturn));
void *memcpy(void *, const void *, u16);
void *memset(void *, int, u16);
#endif
