#ifndef NET_IF_H
#define NET_IF_H
#include <sys/socket.h>
/* One interface, eth0; ioctl reads it (SIOCGIF*), ifconfig sets it. */
#define IFNAMSIZ 16
#define IF_NAMESIZE IFNAMSIZ
#define IFF_UP 1
#define IFF_BROADCAST 2
#define IFF_LOOPBACK 8
#define IFF_RUNNING 0x40
struct ifreq {
	char ifr_name[IFNAMSIZ];
	union {
		struct sockaddr ifr_addr, ifr_netmask, ifr_broadaddr, ifr_hwaddr;
		short ifr_flags;
		int ifr_mtu;
	};
};
#define SIOCGIFFLAGS 0x8913
#define SIOCGIFADDR 0x8915
#define SIOCGIFBRDADDR 0x8919
#define SIOCGIFNETMASK 0x891b
#define SIOCGIFMTU 0x8921
#define SIOCGIFHWADDR 0x8927
#endif
