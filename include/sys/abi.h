/* Structures and constants shared by kernel, libc and commands. */
#ifndef SYS_ABI_H
#define SYS_ABI_H
#include <sys/types.h>

#define O_RDONLY 0
#define O_WRONLY 1
#define O_RDWR 2
#define O_NDELAY 04	/* terminals: do not wait for carrier */
#define O_APPEND 010
#define O_CREAT 0100
#define O_TRUNC 0200
#define O_EXCL 0400

#define S_IFMT 0170000
#define S_IFREG 0100000
#define S_IFDIR 0040000
#define S_IFCHR 0020000
#define S_ISUID 04000
#define S_ISGID 02000
#define S_ISVTX 01000

struct stat {
	u16 st_ino, st_mode, st_nlink, st_uid, st_gid, st_rdev;
	u32 st_size, st_mtime;
	u16 st_dev;	/* disk: 0 rp0, 1-4 rl0-rl3 */
};

#define DIRSIZ 14
struct dirent { u16 d_ino; char d_name[DIRSIZ]; };

/* gtty/stty flags */
#define T_ECHO 1
#define T_RAW 2		/* no line editing, signals or flow control */
#define T_CRMOD 4	/* CR->NL on input, NL->CRNL on output */
#define T_DEFAULT (T_ECHO | T_CRMOD)

/* process states */
#define P_FREE 0
#define P_RUN 1
#define P_SLEEP 2
#define P_ZOMBIE 3
#define P_NEW 4
struct pinfo {
	u16 pid, ppid, pgrp, uid, state, tty;	/* tty: minor+1, 0 none */
	u16 kbytes, tkb, dkb, skb;	/* total; text (shared), data, stack */
	u32 ticks;
	char comm[DIRSIZ];
};

struct minfo {		/* sizes in KB */
	u16 total, kernel, cache, free, largest;
	u16 bufs, valid, dirty;
	u16 procs, nproc, texts, ntext, files, nfile, inodes, ninode;
};

struct modinfo {		/* the loaded network driver */
	char name[DIRSIZ];
	u16 text, data, open;	/* open: how many opens of /dev/eth0 */
	u8 mac[6];
	u32 rx, tx, err;	/* frames */
};

struct mnt { u32 nblocks; char on[32]; };	/* on is empty: not mounted */

struct dfree { u32 nblocks, nfree; char on[32]; };	/* 512-byte blocks */

struct utmp { char name[8], line[8]; u32 time; };	/* slot = tty minor */
#endif
