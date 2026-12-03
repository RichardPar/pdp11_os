#ifndef SYS_IOCTL_H
#define SYS_IOCTL_H
#define FIONREAD 0x541b
#define FIONBIO 0x5421
int ioctl(int, unsigned long, ...);
#endif
