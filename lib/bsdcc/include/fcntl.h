int open(), creat();
#define O_RDONLY 0
#define O_WRONLY 1
#define O_RDWR 2
#define O_NDELAY 04	/* terminals: do not wait for carrier */
#define O_APPEND 010
#define O_CREAT 0100
#define O_TRUNC 0200
#define O_EXCL 0400
#define O_NONBLOCK 04000	/* reads and writes that would wait fail with EAGAIN */
