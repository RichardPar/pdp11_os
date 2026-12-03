#ifndef FCNTL_H
#define FCNTL_H
#include <sys/types.h>
#include <sys/abi.h>
int open(const char *, int, ...), creat(const char *, mode_t);
int fcntl(int, int, ...);
#endif
