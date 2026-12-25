/* The C library: the standard headers, and calls of this system's own. */
#ifndef LIBC_H
#define LIBC_H
#include <sys/types.h>
#include <sys/abi.h>
#include <errno.h>
#include <signal.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <fcntl.h>
#include <time.h>
#include <sys/stat.h>
#include <sys/wait.h>

/* system calls of this system */
int execv(const char *, char *const *);	/* passes environ */
int stime(long);
int rndsave(void);				/* a new seed for the random number generator: /etc/random-seed */
int rndload(void);				/* and the seed into the generator */
int sethz(int), linehz(void);				/* the line clock's rate: 50 or 60 */
int gtty(int), stty(int, int);
int getproc(int, struct pinfo *), getmem(struct minfo *), machinfo(struct machinfo *);
int mount(const char *dev, const char *dir), umount(int unit), getmnt(int unit, struct mnt *);
int rfsmount(const char *dir, const char *from);
int nice(int inc);
int waitnb(int *status);
int modload(const char *), modunload(void), getmod(struct modinfo *);
int utime(const char *, long mtime);	/* sets a file's time of modification */
int getdf(int disk, struct dfree *);
int halt(void), reboot(void);
long ktime(void);			/* time() */
int ssig(int, unsigned);
int kpoll(struct pollfd *, unsigned n, long ms);	/* ms -1: for ever */
int sock(int op, ...);
struct ifinfo;
int ifget(struct ifinfo *), ifset(const struct ifinfo *);	/* <sys/sockreq.h> */
int clockget(int which, struct timespec *);	/* clock_gettime */

/* library */
extern char **environ;
extern void (*__stdio_flush)(void);
void flush(void);			/* fflush(stdout) */
int fdprintf(int fd, const char *, ...) __attribute__((format(printf, 2, 3)));
int octal(const char *);
char *basename(char *);
int fdgetline(int fd, char *, int max);	/* length, or -1 at EOF; strips \n */
struct rd { int fd, n, i; char b[512]; };	/* buffered input */
int rdopen(struct rd *, const char *), rdline(struct rd *, char *, int max);
void rdclose(struct rd *);
int copyfd(int from, int to);
char *timestr(long);			/* UTC, no newline */
char *ttyline(unsigned minor, char *buf);	/* terminal name in /dev */
char *cpuname(const struct machinfo *m, char *b);	/* "PDP-11/83"; "PDP-11" if not known */
int fsbase(int fd);		/* block of a disk's file system: 256, 0 for a tape */
int readpart(int fd, int n, long *start, long *len);	/* MBR partition n, 1-4, in blocks */
int partopen(const char *name, int flags, long *start);	/* a disk, or devicepN; its first block */
long fsend(int fd);		/* block after the native filesystem's room: partition 1's end, or the disk's */
char *diskname(unsigned minor, char *buf);	/* rl0-3, rk0-7, rp0-7, tu0-1 */
int putline(int fd, const char *);	/* adds \n; -1 unless all written */

/* Directories by name, whatever holds them (lib/libc/dir.c) */
struct direct { unsigned d_ino, d_namlen; char d_name[NAME_MAX + 1]; };
typedef struct { int fd, n, i; char first, lng; struct direct e; char b[272]; } DIR;	/* b: 17 entries, or a long one */
DIR *opendir(const char *);
struct direct *readdir(DIR *);
void rewinddir(DIR *);
int closedir(DIR *);
int namemax(const char *dir);	/* DIRSIZ, or NAME_MAX on an ext mount */
int namefits(const char *path);	/* its last part not cut by its directory */

struct passwd { char name[16], home[40], shell[40]; unsigned uid, gid; };
int getpwnam(const char *, struct passwd *), getpwuid(unsigned, struct passwd *);
void pwhash(char *out, const char *salt, const char *pw);
void sha256(u8 *out, const u8 *m, u16 n);	/* 32 bytes */
/* The crypto accelerator of kek, through /dev/crypto (lib/libc/cry.c; root).  -1 and errno, ENODEV
 * when there is none.  The device is given physical addresses, so a buffer is the memory at its address
 * on to its length, and in the data or the stack. */
int cryprobe(void);	/* the algorithms it has: bit 1 SHA-256, bit 2 AES-CBC */
int crysha256(u8 *out, const void *m, u16 n);
int cryaes(void *out, const void *in, u16 n, const u8 *key, int keybits, u8 *iv, int decrypt);	/* n % 16 == 0; iv becomes the chaining value */
int cryaead(int alg, int decrypt, void *dst, const void *src, u16 n, const u8 *key, int keylen, const u8 *nonce,
	    const void *aad, u16 aadlen, u8 *tag);	/* alg 4 AES-GCM, 5 ChaCha20-Poly1305: a bad tag is EACCES */
int crymodexp(u8 *out, const u8 *n, int nlen, const u8 *e, int elen, const u8 *b);	/* algorithm 8: b ^ e mod n, nlen bytes */
int cryec(int curve, u8 *out, int flen, const u8 *A, const u8 *B, const u8 *x, int xlen, const u8 *y, int ylen);	/* 9: x*A + y*B */
int cryecdsa(int curve, int flen, const u8 *Q, const u8 *hash, int hlen, const u8 *r, const u8 *s, int rlen);	/* 10: 0 if it verifies */
int pwcheck(const char *user, const char *pw);		/* needs root */
int pwopen(const char *user);	/* logs in without a password; needs root */
int pwedit(const char *path, int mode, const char *user, const char *line);
int newpass(const char *user);				/* prompt and store */
int getpass(const char *prompt, char *buf, int max);
#endif
