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
#define O_NONBLOCK 04000	/* reads and writes that would wait fail with EAGAIN */
#define O_PASTFS 01000	/* a disk: for writing while its filesystem is mounted, past its end only */

struct timespec { u32 tv_sec; long tv_nsec; };
#define CLOCK_REALTIME 0
#define CLOCK_MONOTONIC 1

/* fcntl */
#define F_DUPFD 0
#define F_GETFD 1
#define F_SETFD 2
#define F_GETFL 3
#define F_SETFL 4
#define F_PTYUNIT 100	/* which pty a master descriptor holds */
#define F_SETMAC 101	/* /dev/eth0: the card's address, 6 bytes (all 0: its own) */
#define FD_CLOEXEC 1

/* poll */
struct pollfd { int fd; short events, revents; };
#define POLLIN 1
#define POLLPRI 2
#define POLLOUT 4
#define POLLERR 010
#define POLLHUP 020
#define POLLNVAL 040

/* sock(op, ...): the socket calls, and the socket server's (netd) */
#define SOCK_NEW 0	/* (op, SF_DGRAM | server << 8, request, n) -> fd */
#define SOCK_ASK 1	/* (op, fd, buf, n, 0, room): request in, reply out */
#define SOCK_RECV 2	/* (op, fd, buf, n, address or 0) */
#define SOCK_SEND 3
#define SOCK_NREAD 4	/* (op, fd): bytes, or the next datagram's length */
#define SOCK_SERVE 10	/* (op, 0, 0, 0, server) -> the server's control fd */
#define NSRV 2		/* servers: */
#define SRV_INET 0	/* netd */
#define SRV_DECNET 1	/* dnetd */
#define SOCK_EVENTS 11	/* (op, ctl) -> mask of sockets wanting attention */
#define SOCK_SPARE 12	/* (op, ctl, 0, 0, SF_DGRAM or 0) -> socket, for accept */
#define SOCK_STAT 13	/* (op, ctl, struct sockstat *, n, socket) */
#define SOCK_TAKE 14	/* (op, ctl, buf, n, socket): op, uid, length, data */
#define SOCK_REPLY 15	/* (op, ctl, buf, n, socket): rval, socket + 1 or 0, length, data */
#define SOCK_PULL 16	/* (op, ctl, buf, n, socket, 1 look / 2 drop): outgoing data, or one record */
#define SOCK_PUSH 17	/* (op, ctl, buf, n, socket): incoming data, or one record */
#define SOCK_FLAGS 18	/* (op, ctl, 0, clear, socket, set | error << 8) */
#define SOCK_FREE 19	/* (op, ctl, 0, 0, socket) */
/* socket flags, set by the server */
#define SF_DGRAM 1	/* records: length, 8 bytes of address, data */
#define SF_CONN 2	/* may write */
#define SF_EOF 4	/* nothing more will come */
#define SF_WSHUT 010	/* writing is over */
#define SF_ACCEPT 020	/* a connection waits */
struct sockstat {
	u8 state, req;	/* state: 1 open, 2 spare, 3 closed by its owner; req: 1 posted */
	u16 ocnt, iroom, flags, next;	/* next: bytes to pull, or the next record's */
};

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

#define DIRSIZ 14	/* a name in this system's own filesystem */
struct dirent { u16 d_ino; char d_name[DIRSIZ]; };
#define NAME_MAX 255	/* a name anywhere: a remote mount's may be longer than DIRSIZ */
#define PATH_MAX 512	/* with its 0 */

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
	u32 nswitch;	/* context switches since boot */
};

struct machinfo {	/* what the kernel found at boot: sysinfo */
	u8 cpu;		/* M_* */
	u8 fpu;		/* an FP11 */
	u16 sysid;	/* the system ID register, if any */
	u8 model;	/* 44, 53, 70, 73, 83, 84, 93, 94: the 11/xx, or 0 if not known */
	u8 board;	/* a J-11 board: 1 KDJ11-A, 2 KDJ11-B, 4 KDJ11-D, 5 KDJ11-E; else 0 */
	u16 mem;	/* KB */
	u16 ktext, kdata;	/* kernel, bytes */
	u16 dev;	/* D_* */
	u8 kl, dz;	/* KL11s besides the console; DZ11 lines */
	u8 nproc, npty;
	u16 hz;
};
#define M_1170 1	/* system ID and memory system error registers */
#define M_J11 2		/* a maintenance register only: a J-11 board */
#define M_OTHER 3
#define M_1144 4	/* a maintenance register with no board type, and 0177754 */
#define D_CACHE 1	/* cache control register */
#define D_UBMAP 2	/* UNIBUS map */
#define D_RP 4		/* RH70 and RP disks */
#define D_RL 010	/* RL11 */
#define D_DZ 020	/* DZ11 */
#define D_XU 040	/* DELUA/DEUNA Ethernet */
#define D_CLOCK 0100	/* KW11-L */
#define D_RK 0200	/* RK11 */
#define D_XQ 0400	/* DELQA/DEQNA Ethernet */
#define D_RA 01000	/* MSCP disk controller */

struct modinfo {		/* the loaded network driver */
	char name[DIRSIZ];
	u16 text, data, open;	/* open: how many opens of /dev/eth0 */
	u8 mac[6];
	u32 rx, tx, err;	/* frames */
};

struct mnt { u32 nblocks; char on[32], from[48]; };	/* on is empty: not mounted;
					   from: a remote mount's source */

/* rfsmount's channel: a file server's requests from the kernel, and its
 * replies.  Each is this header, then data: a request's for RFS_WRITE, a
 * reply's for RFS_READ.  Reading the channel waits for a request; writing
 * it replies.  End of file: unmounted. */
/* /dev/tuctl, the channel through which tu58d serves the TU58 cartridges: a
 * request is this header (then a block, for TU_WRITE); the reply is the header
 * with err set (then a block, for TU_READ).  blk is the cartridge's block. */
#define TU_READ 1
#define TU_WRITE 2
struct tumsg { u16 op, unit, err, pad; u32 blk; };

struct rfsmsg {
	u16 op, ino;		/* reply: the inode found or made, LOOKUP and ALLOC */
	u32 off;		/* LINK: the inode linked */
	u16 n, err;		/* bytes of data; reply: 0 or an errno */
	u16 mode, uid, gid, nlink;
	u32 size, mtime;
	char name[DIRSIZ];	/* LOOKUP, LINK, UNLINK */
};
#define RFS_GETATTR 1		/* ino: its attributes */
#define RFS_SETATTR 2		/* ino, mode, uid, gid, size (a truncation), mtime */
#define RFS_READ 3		/* ino, off, n: data; size in the reply */
#define RFS_WRITE 4		/* ino, off, n, data: n written; size */
#define RFS_LOOKUP 5		/* ino (a directory), name: ino, 0 if none */
#define RFS_ALLOC 6		/* a new inode, not yet named */
#define RFS_LINK 7		/* ino (a directory), name, off (the inode), mode */
#define RFS_UNLINK 8		/* ino (a directory), name, mode (directory or not) */
#define RFS_RELEASE 9		/* ino, written since it was taken: no longer in use */
#define RFS_ROOT 1		/* the root directory's inode */
#define RFSMAX 1024		/* data in one request or reply, at most */

struct dfree { u32 nblocks, nfree; char on[32]; };	/* 512-byte blocks */

struct utmp { char name[8], line[8]; u32 time; };	/* slot = tty minor */
#endif
