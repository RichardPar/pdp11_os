/* System call numbers.  libc stubs are generated from this file. */
#define SYS_exit 1
#define SYS_fork 2
#define SYS_read 3
#define SYS_write 4
#define SYS_open 5
#define SYS_close 6
#define SYS_wait 7
#define SYS_link 8
#define SYS_unlink 9
#define SYS_exec 10		/* without an environment; old programs */
#define SYS_chdir 11
#define SYS_ktime 12
#define SYS_stime 13
#define SYS_mknod 14
#define SYS_chmod 15
#define SYS_chown 16
#define SYS_brk 17
#define SYS_stat 18
#define SYS_fstat 19
#define SYS_lseek 20
#define SYS_getpid 21
#define SYS_getppid 22
#define SYS_getuid 23
#define SYS_geteuid 24
#define SYS_getgid 25
#define SYS_setuid 26
#define SYS_setgid 27
#define SYS_alarm 28
#define SYS_pause 29
#define SYS_sleep 30
#define SYS_sync 31
#define SYS_kill 32
#define SYS_dup 33
#define SYS_dup2 34
#define SYS_pipe 35
#define SYS_ssig 36
#define SYS_gtty 37
#define SYS_stty 38
#define SYS_umask 39
#define SYS_mkdir 40
#define SYS_rmdir 41
#define SYS_setpgrp 42
#define SYS_getproc 43
#define SYS_halt 44
#define SYS_getmem 45
#define SYS_mount 46
#define SYS_umount 47
#define SYS_getmnt 48
#define SYS_execve 49
#define SYS_getdf 50
#define SYS_modload 51
#define SYS_modunload 52
#define SYS_getmod 53
#define SYS_kpoll 54	/* (fds, n, long ms): poll() and select() in libc */
#define SYS_fcntl 55
#define SYS_sock 56
#define SYS_clockget 57	/* (which, struct timespec *): 0 real time, 1 since boot */
#define SYS_machinfo 58	/* (struct machinfo *) */
#define SYS_rfsmount 59	/* (dir, from): the server's channel */
#define SYS_nice 60	/* (inc): returns the new value, 0 to 7 */
#define SYS_waitnb 61	/* (int *status): wait() that returns 0 at once if no child has exited */
#define SYS_sethz 62	/* (hz): the line clock's rate, 50 or 60 (root) */
#define SYS_reboot 63	/* as halt, but load the system again (root) */
#define SYS_utime 64	/* (path, long): sets when it was last modified (owner) */
#define NSYSCALL 65
