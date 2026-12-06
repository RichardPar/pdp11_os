#ifndef _POLL_H
#define _POLL_H
struct pollfd { int fd; short events, revents; };
#define POLLIN 1
#define POLLPRI 2
#define POLLOUT 4
#define POLLERR 010
#define POLLHUP 020
#define POLLNVAL 040
typedef unsigned nfds_t;
int poll();
#endif
