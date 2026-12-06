/* Sockets for the native C compiler: old-style declarations of our libc.
 * Calls are to netd (modload /lib/xu.mod && netd); see docs/commands.md. */
#ifndef _SYS_SOCKET_H
#define _SYS_SOCKET_H
#include <sys/types.h>
typedef unsigned socklen_t;
typedef unsigned sa_family_t;
struct sockaddr { sa_family_t sa_family; char sa_data[14]; };
struct linger { int l_onoff, l_linger; };
#define AF_UNSPEC 0
#define AF_INET 2
#define PF_UNSPEC AF_UNSPEC
#define PF_INET AF_INET
#define SOCK_STREAM 1
#define SOCK_DGRAM 2
#define SOCK_NONBLOCK 04000
#define SOL_SOCKET 1
#define SO_DEBUG 1
#define SO_REUSEADDR 2
#define SO_TYPE 3
#define SO_ERROR 4
#define SO_BROADCAST 6
#define SO_SNDBUF 7
#define SO_RCVBUF 8
#define SO_KEEPALIVE 9
#define SO_LINGER 13
#define SO_RCVTIMEO 20
#define SO_SNDTIMEO 21
#define SOMAXCONN 4
#define MSG_PEEK 2
#define MSG_DONTWAIT 0100
#define MSG_WAITALL 0400
#define SHUT_RD 0
#define SHUT_WR 1
#define SHUT_RDWR 2
int socket(), bind(), listen(), accept(), connect(), shutdown();
int send(), recv(), sendto(), recvfrom();
int getsockname(), getpeername(), setsockopt(), getsockopt();
#endif
