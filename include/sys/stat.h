#ifndef SYS_STAT_H
#define SYS_STAT_H
#include <sys/types.h>
#include <sys/abi.h>
#define S_ISDIR(m) (((m) & S_IFMT) == S_IFDIR)
#define S_ISREG(m) (((m) & S_IFMT) == S_IFREG)
#define S_ISCHR(m) (((m) & S_IFMT) == S_IFCHR)
#define S_IFSOCK 0140000
#define S_ISSOCK(m) (((m) & S_IFMT) == S_IFSOCK)
int stat(const char *, struct stat *), fstat(int, struct stat *);
int chmod(const char *, mode_t), mkdir(const char *, mode_t), mknod(const char *, mode_t, dev_t);
mode_t umask(mode_t);
#endif
