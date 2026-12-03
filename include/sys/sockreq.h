/* What the socket calls in libc ask netd, through sock(SOCK_ASK) or
 * sock(SOCK_NEW).  A request is struct sockreq; the reply is an int (an
 * error if negative) and, for some, data.  Addresses travel as struct sa:
 * the first 8 bytes of a struct sockaddr_in, port and address in network
 * order.  Datagram records carry the same 8 bytes. */
#ifndef SYS_SOCKREQ_H
#define SYS_SOCKREQ_H
#include <sys/types.h>

struct sa { u16 family; u8 port[2], addr[4]; };

#define Q_SOCKET 1	/* a: domain, b: type, c: protocol */
#define Q_BIND 2	/* sa */
#define Q_LISTEN 3	/* a: backlog */
#define Q_ACCEPT 4	/* a: nonblocking -> a new socket; reply: sa of the peer */
#define Q_CONNECT 5	/* a: nonblocking, sa */
#define Q_SHUTDOWN 6	/* a: SHUT_RD, SHUT_WR or SHUT_RDWR */
#define Q_NAME 7	/* a: 0 own, 1 peer -> sa */
#define Q_SETOPT 8	/* a: level, b: name, c: value */
#define Q_GETOPT 9	/* a: level, b: name -> value */
#define Q_RESOLVE 10	/* name -> up to 4 addresses of 4 bytes */
#define Q_IFGET 11	/* -> struct ifinfo */
#define Q_IFSET 12	/* struct ifinfo; root only */

struct sockreq {
	u16 op, a, b, c;
	union { struct sa sa; char name[64]; u8 data[64]; } u;
};

struct ifinfo {
	u8 addr[4], mask[4], gw[4], dns[4], mac[6];
	u16 flags;
	u32 rx, tx;
};
#define IF_UP 1
#define IF_DHCP 2	/* addresses come from DHCP */
#define IF_BOUND 4	/* DHCP has given us an address */
#define IF_LINK 010	/* a network card */

#endif
