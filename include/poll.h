#ifndef POLL_H
#define POLL_H
#include <sys/abi.h>		/* struct pollfd, POLL* */
#define POLLRDNORM POLLIN
#define POLLWRNORM POLLOUT
typedef unsigned nfds_t;
int poll(struct pollfd *, nfds_t, int);
#endif
