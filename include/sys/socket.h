#ifndef SYS_SOCKET_H
#define SYS_SOCKET_H
#include <sys/types.h>
typedef unsigned socklen_t;
typedef u16 sa_family_t;
struct sockaddr { sa_family_t sa_family; char sa_data[14]; };
struct sockaddr_storage { sa_family_t ss_family; char ss_data[14]; };
struct linger { int l_onoff, l_linger; };
#define AF_UNSPEC 0
#define AF_INET 2
#define AF_DECnet 12
#define PF_UNSPEC AF_UNSPEC
#define PF_INET AF_INET
#define PF_DECnet AF_DECnet
#define SOCK_STREAM 1
#define SOCK_DGRAM 2
#define SOCK_RAW 3
#define SOCK_SEQPACKET 5		/* DECnet: messages kept whole */
#define SOCK_NONBLOCK 04000
#define SOCK_CLOEXEC 010000
#define SOL_SOCKET 1
#define SO_DEBUG 1
#define SO_REUSEADDR 2
#define SO_TYPE 3
#define SO_ERROR 4
#define SO_DONTROUTE 5
#define SO_BROADCAST 6
#define SO_SNDBUF 7
#define SO_RCVBUF 8
#define SO_KEEPALIVE 9
#define SO_OOBINLINE 10
#define SO_LINGER 13
#define SO_REUSEPORT 15
#define SO_RCVTIMEO 20
#define SO_SNDTIMEO 21
#define SOMAXCONN 4
#define MSG_OOB 1
#define MSG_PEEK 2
#define MSG_DONTROUTE 4
#define MSG_TRUNC 040
#define MSG_DONTWAIT 0100
#define MSG_WAITALL 0400
#define MSG_NOSIGNAL 040000
#define SHUT_RD 0
#define SHUT_WR 1
#define SHUT_RDWR 2
int socket(int, int, int), socketpair(int, int, int, int *);
int bind(int, const struct sockaddr *, socklen_t), listen(int, int);
int accept(int, struct sockaddr *, socklen_t *), accept4(int, struct sockaddr *, socklen_t *, int);
int connect(int, const struct sockaddr *, socklen_t), shutdown(int, int);
ssize_t send(int, const void *, size_t, int), recv(int, void *, size_t, int);
ssize_t sendto(int, const void *, size_t, int, const struct sockaddr *, socklen_t);
ssize_t recvfrom(int, void *, size_t, int, struct sockaddr *, socklen_t *);
int getsockname(int, struct sockaddr *, socklen_t *), getpeername(int, struct sockaddr *, socklen_t *);
int setsockopt(int, int, int, const void *, socklen_t), getsockopt(int, int, int, void *, socklen_t *);
#endif
