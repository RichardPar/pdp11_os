#ifndef SIGNAL_H
#define SIGNAL_H
#define NSIG 16
#define SIGHUP 1
#define SIGINT 2
#define SIGQUIT 3
#define SIGILL 4
#define SIGTRAP 5
#define SIGFPE 8
#define SIGKILL 9
#define SIGBUS 10
#define SIGSEGV 11
#define SIGSYS 12
#define SIGPIPE 13
#define SIGABRT 6
#define SIGALRM 14
#define SIGTERM 15
typedef void (*sig_t)(int);
#define SIG_DFL ((sig_t)0)
#define SIG_IGN ((sig_t)1)
#define SIG_ERR ((sig_t)-1)
#define SIGCHLD 17	/* not sent: signal() refuses it */
typedef sig_t sighandler_t;
typedef int sig_atomic_t;
sig_t signal(int sig, sig_t f);
int kill(int, int), raise(int);
#endif
