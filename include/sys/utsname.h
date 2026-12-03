#ifndef SYS_UTSNAME_H
#define SYS_UTSNAME_H
struct utsname { char sysname[16], nodename[32], release[16], version[16], machine[16]; };
int uname(struct utsname *);
#endif
