/* DECnet Phase IV sockets, as in Linux's <netdnet/dn.h>.  dnetd does the
 * work.  A socket is SOCK_SEQPACKET (each read is one whole message) or
 * SOCK_STREAM.  Addresses: area.node, kept as area << 10 | node. */
#ifndef NETDNET_DN_H
#define NETDNET_DN_H
#include <sys/types.h>
#include <sys/socket.h>

#define DNPROTO_NSP 2
#define DN_MAXADDL 20
#define DN_MAXOBJL 16
#define DN_MAXACCL 39
#define DN_MAXOPTL 16

struct dn_naddr {
	u16 a_len;			/* 2 */
	u8 a_addr[DN_MAXADDL];		/* the address, low byte first */
};

struct sockaddr_dn {
	u16 sdn_family;			/* AF_DECnet */
	u8 sdn_flags;
	u8 sdn_objnum;			/* object number, or 0 and a name */
	u16 sdn_objnamel;
	u8 sdn_objname[DN_MAXOBJL];
	struct dn_naddr sdn_add;
};
#define sdn_nodeaddrl sdn_add.a_len
#define sdn_nodeaddr sdn_add.a_addr

/* access control: user, password and account for the other end */
struct accessdata_dn {
	u8 acc_accl;
	u8 acc_acc[DN_MAXACCL + 1];
	u16 acc_passl;
	u8 acc_pass[DN_MAXACCL + 1];
	u16 acc_userl;
	u8 acc_user[DN_MAXACCL + 1];
};

/* connect or disconnect data; opt_status: the disconnect reason */
struct optdata_dn {
	u16 opt_status;
	u16 opt_optl;
	u8 opt_data[DN_MAXOPTL];
};

#define SOL_DECNET 261
#define DSO_CONDATA 1		/* struct optdata_dn: sent with a connect, or received */
#define DSO_DISDATA 10		/* struct optdata_dn: why the link went (opt_status) */
#define DSO_CONACCESS 2		/* struct accessdata_dn: to send, or as received */
#define DSO_ACCEPTMODE 4	/* int: ACC_IMMED, or ACC_DEFER to look first */
#define DSO_CONACCEPT 5		/* accept a deferred connection */
#define DSO_CONREJECT 6		/* int reason: refuse it */
#define DSO_LINKINFO 7		/* struct linkinfo_dn */
#define DSO_SEQPACKET 8
#define DSO_MAXWINDOW 11
#define DSO_NODELAY 12
#define DSO_CORK 13
#define DSO_SERVICES 14
#define DSO_INFO 15
#define ACC_IMMED 0
#define ACC_DEFER 1

#define LL_INACTIVE 0
#define LL_CONNECTING 1
#define LL_RUNNING 2
#define LL_DISCONNECTING 3
struct linkinfo_dn {
	u16 idn_segsize;
	u8 idn_linkstate;
};

/* disconnect and reject reasons (session control) */
#define DNR_NORMAL 0
#define DNR_RESOURCES 1
#define DNR_NODENAME 2
#define DNR_SHUTDOWN 3
#define DNR_OBJECT 4
#define DNR_OBJNAME 5
#define DNR_BUSY 6
#define DNR_ABORT 9
#define DNR_NODES 32
#define DNR_PROCS 33
#define DNR_ACCESS 34
#define DNR_SERVICES 35
#define DNR_ACCOUNT 36
#define DNR_TIMEOUT 38
#define DNR_UNREACH 39
#define DNR_NOLINK 41
#define DNR_COMPLETE 42

/* node names: /etc/decnet (this node) and /etc/dnnodes */
struct nodeent {
	char *n_name;
	u16 n_addrtype;		/* AF_DECnet */
	u16 n_length;		/* 2 */
	u8 *n_addr;
};
struct dn_naddr *dnet_addr(const char *);	/* name or area.node */
char *dnet_ntoa(struct dn_naddr *);
char *dnet_htoa(struct dn_naddr *);		/* its name if known */
struct nodeent *getnodebyname(const char *), *getnodebyaddr(const char *, int, int);
const char *dnet_reason(int);			/* a disconnect reason, in words */
int dnet_conn(char *node, char *object, int type, u8 *opt_out, int opt_outl, u8 *opt_in, int *opt_inl);
/* dnet_conn: connect to an object (a number or a name) on a node, which
 * may be written node"user password account"::, VMS style.  -1, errno set,
 * on failure; dnet_lastreason() then tells why in DECnet's terms. */
int dnet_lastreason(void);
#endif
