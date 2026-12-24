/* The cluster: clusterd (cmd/clusterd.c) finds the other machines on the
 * network and keeps /tmp/cluster; rexec() starts a program on one of them.
 * See clusterd(8), and lib/libc/cluster.c. */
#ifndef CLUSTER_H
#define CLUSTER_H
#include <sys/types.h>

#define CL_FILE "/etc/cluster"
#define CL_TABLE "/tmp/cluster"		/* who is there, kept by clusterd */
#define CL_PORT 4711			/* UDP: the beacons */
#define CL_XPORT 4712			/* TCP: programs to run */
#define CL_MAX 16			/* members, this one among them */
#define CL_BEAT 5			/* seconds between beacons */
#define CL_DOWN 15			/* seconds of silence: down */
#define CL_GONE 60			/* seconds of silence: forgotten */
#define CL_NALLOW 4

enum { CL_DEAD, CL_UP, CL_SELF };

struct clconf {			/* /etc/cluster */
	char name[12];		/* name <cluster> */
	char key[32];		/* key <secret>: without one, no programs are run or sent */
	u16 keylen, port, xport;
	u8 root;		/* root yes: root may be run as */
	u8 nallow;
	char allow[CL_NALLOW][24];	/* allow <directory>: where programs are run from (/bin/) */
};

struct clmember {
	char name[16];
	u8 ip[4];
	u8 state;		/* CL_DEAD, CL_UP, CL_SELF */
	u8 exec;		/* it runs programs for us */
	u32 up;			/* its uptime, seconds */
	u16 freekb, procs, nproc, xport;
	u16 age;		/* seconds since it was last heard */
};

int cl_conf(struct clconf *);			/* reads /etc/cluster; -1 if there is none (defaults are set) */
void cl_hmac(u8 *tag16, const char *key, u16 klen, const u8 *m, u16 n);
int cl_members(struct clmember *t, int max);	/* /tmp/cluster; -1 if clusterd is not running */
struct clmember *cl_pick(struct clmember *t, int n, int remote);	/* the one with most room, or 0 */
struct clmember *cl_find(struct clmember *t, int n, const char *name);

/* cl_init: read /etc/cluster's key, then give up root if this program is set-user-ID root,
 * so what follows runs as the caller.  Called by rexec if it has not been. */
int cl_init(void);

/* rexec: run argv[0] (a full path) on node: a name from cluster(1), an address, "self",
 * or 0 or "any" for the member with most room, "other" for the one with most room but this.  What it reads from
 * fd in goes to its standard input, and its output and errors are written to out and err:
 * -1 for none.  Returns a process id that is the connection; wait for it for the program's
 * exit status (255: the connection or the machine was lost).  -1 and errno if not started:
 * ENOENT no such node, ECONNREFUSED, EACCES wrong key, EPERM not allowed, EAGAIN busy. */
int rexec(const char *node, char *const argv[], int in, int out, int err);
#endif
