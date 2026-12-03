/* The whole C library interface. */
#ifndef LIBC_H
#define LIBC_H
#include <sys/types.h>
#include <sys/abi.h>
#include <errno.h>
#include <signal.h>
#include <stdarg.h>

#define NULL ((void *)0)

/* system calls */
void _exit(int) __attribute__((noreturn));
int fork(void), wait(int *);
int execve(const char *, char *const *argv, char *const *envp);
int read(int, void *, unsigned), write(int, const void *, unsigned);
int open(const char *, int, ...), close(int), dup(int), dup2(int, int), pipe(int *);
int link(const char *, const char *), unlink(const char *);
int mkdir(const char *, int), rmdir(const char *), chdir(const char *);
int mknod(const char *, int, int), chmod(const char *, int), chown(const char *, int, int);
int stat(const char *, struct stat *), fstat(int, struct stat *);
long lseek(int, long, int);
long time(void);
int stime(long), brk(void *);
int getpid(void), getppid(void), setpgrp(void), kill(int, int);
unsigned getuid(void), geteuid(void), getgid(void);
int setuid(unsigned), setgid(unsigned), umask(int);
unsigned alarm(unsigned);
int pause(void), sleep(unsigned), sync(void), halt(void);
int gtty(int), stty(int, int);
int getproc(int, struct pinfo *), getmem(struct minfo *);
int mount(const char *dev, const char *dir), umount(int unit), getmnt(int unit, struct mnt *);
int modload(const char *), modunload(void), getmod(struct modinfo *);
int getdf(int disk, struct dfree *);

/* library */
extern char **environ;
int execv(const char *, char *const *);	/* passes environ */
char *getenv(const char *);
void exit(int) __attribute__((noreturn));
void *memcpy(void *, const void *, unsigned), *memset(void *, int, unsigned);
unsigned strlen(const char *);
int strcmp(const char *, const char *), strncmp(const char *, const char *, unsigned);
char *strcpy(char *, const char *), *strncpy(char *, const char *, unsigned);
char *strcat(char *, const char *), *strchr(const char *, int);
long atol(const char *);
int atoi(const char *), octal(const char *);
void putchar(int), flush(void);
int printf(const char *, ...) __attribute__((format(printf, 1, 2)));
int fprintf(int fd, const char *, ...) __attribute__((format(printf, 2, 3)));
const char *strerror(int);
void perror(const char *);
int getline(int fd, char *, int max);	/* length, or -1 at EOF; strips \n */
struct rd { int fd, n, i; char b[512]; };	/* buffered input */
int rdopen(struct rd *, const char *), rdline(struct rd *, char *, int max);
void rdclose(struct rd *);
int copyfd(int from, int to);
char *ctime(long);			/* UTC, no newline */
char *basename(char *);
int putline(int fd, const char *);	/* adds \n; -1 unless all written */

struct passwd { char name[16], home[40], shell[40]; unsigned uid, gid; };
int getpwnam(const char *, struct passwd *), getpwuid(unsigned, struct passwd *);
void pwhash(char *out, const char *salt, const char *pw);
int pwcheck(const char *user, const char *pw);		/* needs root */
int pwedit(const char *path, int mode, const char *user, const char *line);
int newpass(const char *user);				/* prompt and store */
int getpass(const char *prompt, char *buf, int max);
#endif
