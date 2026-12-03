#ifndef SYS_WAIT_H
#define SYS_WAIT_H
#include <sys/types.h>
#define WNOHANG 1
#define WIFEXITED(s) (((s) & 0377) == 0)
#define WEXITSTATUS(s) (((s) >> 8) & 0377)
#define WIFSIGNALED(s) (((s) & 0177) != 0)
#define WTERMSIG(s) ((s) & 0177)
pid_t wait(int *), waitpid(pid_t, int *, int);
#endif
