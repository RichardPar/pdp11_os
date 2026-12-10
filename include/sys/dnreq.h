/* What libc asks dnetd, the DECnet socket server, through sock(SOCK_ASK):
 * the header of struct sockreq (op, a, b, c) and up to DNREQ bytes. */
#ifndef SYS_DNREQ_H
#define SYS_DNREQ_H
#include <sys/types.h>
#include <sys/sockreq.h>

#define DNREQ 112

/* An object and node, in requests and replies (Q_BIND, Q_CONNECT, Q_NAME,
 * Q_ACCEPT). */
struct dnsa {
	u16 node;		/* area << 10 | node; 0 for this one */
	u8 objnum, namel;
	char name[16];
};

struct dnreq {
	u16 op, a, b, c;
	union {
		struct dnsa sa;
		u8 data[DNREQ];
	} u;
};

/* Q_SETOPT and Q_GETOPT with a = SOL_DECNET carry their data:
 *   DSO_CONACCESS: user, password, account, as counted strings
 *   DSO_CONDATA, DSO_DISDATA: struct optdata_dn
 * Q_IFGET on a DECnet socket: struct dninfo.  Q_LINKS: struct dnlink[]. */
#define Q_LINKS 20
#define Q_NODES 21		/* the nodes heard: struct dnnode[], up to DN_MAXNODES */

struct dninfo {
	u16 addr, router;	/* this node; the designated router, 0 if none */
	char name[8];
	u8 mac[6], rmac[6];
	u16 hello, rtimer;	/* our hello timer; the router's */
	u16 links, maxlinks;
	u32 rx, tx, rxdata, txdata;	/* frames; NSP data messages */
	u16 rexmit, dropped;
	u8 rlevel, rprio;	/* router: 1 or 2, priority */
	u16 ondirect;		/* nodes heard straight over the Ethernet */
};

struct dnlink {
	u16 laddr, raddr, node;
	u8 state, sock;
	char obj[16];		/* the far end's object */
	u16 uid;
};
#define DL_CI 1		/* connecting */
#define DL_CR 2		/* connect received, not yet confirmed */
#define DL_RUN 3
#define DL_DI 4		/* disconnecting */

/* A node on the Ethernet, known by its hello or by data it sent us.  router:
 * 1 the designated one, 2 another router, 0 neither.  age is seconds since it
 * was last heard, up to 255. */
struct dnnode {
	u16 node;
	u8 router, age;
};
#define DN_MAXNODES 24

int dnet_nodes(struct dnnode *, int max);	/* libc, for ncp */
int dnet_info(struct dninfo *);		/* libc, for ncp */
int dnet_links(struct dnlink *, int max);
#endif
