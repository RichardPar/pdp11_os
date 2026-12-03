#ifndef SYS_SELECT_H
#define SYS_SELECT_H
#include <sys/types.h>
#include <time.h>
#ifndef TIMEVAL_DEFINED
#define TIMEVAL_DEFINED
struct timeval { time_t tv_sec; suseconds_t tv_usec; };
#endif
#define FD_SETSIZE 32
typedef struct { unsigned fds_bits[FD_SETSIZE / 16]; } fd_set;
#define FD_ZERO(s) ((s)->fds_bits[0] = (s)->fds_bits[1] = 0)
#define FD_SET(d, s) ((s)->fds_bits[(d) >> 4] |= 1u << ((d) & 15))
#define FD_CLR(d, s) ((s)->fds_bits[(d) >> 4] &= ~(1u << ((d) & 15)))
#define FD_ISSET(d, s) (((s)->fds_bits[(d) >> 4] >> ((d) & 15)) & 1)
int select(int, fd_set *, fd_set *, fd_set *, struct timeval *);
#endif
