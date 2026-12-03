#ifndef NETINET_IN_H
#define NETINET_IN_H
#include <sys/types.h>
#include <sys/socket.h>
typedef u16 in_port_t;
typedef u32 in_addr_t;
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
#define IPPROTO_RAW 255
/* A PDP-11 long keeps its high word first: network order swaps the bytes
 * of each word. */
#define __bswap16(x) ((u16)((((u16)(x) & 0xff) << 8) | ((u16)(x) >> 8)))
#define __bswap32(x) ((((u32)(x) & 0x00ff00ffUL) << 8) | (((u32)(x) >> 8) & 0x00ff00ffUL))
#define htons(x) __bswap16(x)
#define ntohs(x) __bswap16(x)
#define htonl(x) __bswap32(x)
#define ntohl(x) __bswap32(x)
#define INADDR_ANY ((in_addr_t)0)
#define INADDR_BROADCAST ((in_addr_t)0xffffffffUL)
#define INADDR_NONE ((in_addr_t)0xffffffffUL)
#define INADDR_LOOPBACK 0x7f000001UL	/* host order */
#define INET_ADDRSTRLEN 16
#define IP_TOS 1
#define IP_TTL 2
#define IP_MULTICAST_TTL 33
#define IP_ADD_MEMBERSHIP 35
#endif
