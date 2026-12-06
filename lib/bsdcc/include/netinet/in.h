#ifndef _NETINET_IN_H
#define _NETINET_IN_H
#include <sys/types.h>
#include <sys/socket.h>
typedef unsigned in_port_t;
typedef unsigned long in_addr_t;
struct in_addr { in_addr_t s_addr; };
struct sockaddr_in {
	sa_family_t sin_family;
	in_port_t sin_port;		/* network order */
	struct in_addr sin_addr;	/* network order */
	char sin_zero[8];
};
#define IPPROTO_IP 0
#define IPPROTO_ICMP 1
#define IPPROTO_TCP 6
#define IPPROTO_UDP 17
/* A PDP-11 long keeps its high word first: network order swaps the bytes
 * of each word. */
#define htons(x) ((unsigned)((((unsigned)(x) & 0xff) << 8) | (((unsigned)(x) >> 8) & 0xff)))
#define ntohs(x) htons(x)
#define htonl(x) ((((unsigned long)(x) & 0xff00ffL) << 8) | (((unsigned long)(x) >> 8) & 0xff00ffL))
#define ntohl(x) htonl(x)
#define INADDR_ANY ((in_addr_t)0)
#define INADDR_NONE ((in_addr_t)0xffffffffL)
#define INADDR_LOOPBACK 0x7f000001L	/* host order */
#endif
