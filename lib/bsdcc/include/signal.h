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
#define SIGCHLD 17	/* not sent: signal() refuses it */
#define SIG_DFL ((int (*)())0)
#define SIG_IGN ((int (*)())1)
#define SIG_ERR ((int (*)())-1)
int (*signal())();
int kill(), raise();
