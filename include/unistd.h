#ifndef UNISTD_H
#define UNISTD_H
#include <sys/types.h>
#ifndef NULL
#define NULL ((void *)0)
#endif
#define STDIN_FILENO 0
#define STDOUT_FILENO 1
#define STDERR_FILENO 2
#define F_OK 0
#define X_OK 1
#define W_OK 2
#define R_OK 4
#define SEEK_SET 0
#define SEEK_CUR 1
#define SEEK_END 2
ssize_t read(int, void *, size_t), write(int, const void *, size_t);
int close(int), dup(int), dup2(int, int), pipe(int *);
off_t lseek(int, off_t, int);
pid_t fork(void), getpid(void), getppid(void), setpgrp(void), setsid(void);
int execve(const char *, char *const *, char *const *);
int execv(const char *, char *const *), execvp(const char *, char *const *);
int execl(const char *, const char *, ...), execlp(const char *, const char *, ...);
void _exit(int) __attribute__((noreturn));
uid_t getuid(void), geteuid(void);
gid_t getgid(void), getegid(void);
int setuid(uid_t), setgid(gid_t);
int link(const char *, const char *), unlink(const char *), rmdir(const char *);
int chdir(const char *), chown(const char *, uid_t, gid_t);
char *getcwd(char *, size_t);
int access(const char *, int);
unsigned alarm(unsigned), sleep(unsigned);
int usleep(useconds_t);
int pause(void);
void sync(void);
int isatty(int);
char *ttyname(int);
int brk(void *);
void *sbrk(int);
int gethostname(char *, size_t);
extern char *optarg;
extern int optind, opterr, optopt;
int getopt(int, char *const *, const char *);
#endif
