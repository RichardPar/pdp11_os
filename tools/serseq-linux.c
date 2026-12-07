/* serseq send|recv line count [speed]: the Linux end of cmd/serseq.c.
 * Build:  arm-linux-gnueabihf-gcc -O2 -Wall -static -o serseq tools/serseq-linux.c
 * The line is put in raw mode, 8 bits, no flow control, and at speed if given
 * (else left as it is: a UART of fixed rate has no other). */
#include <fcntl.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <termios.h>
#include <unistd.h>

#define SHOW 8

static int usage(void)
{
	fprintf(stderr, "usage: serseq send|recv line count [speed]\n");
	return 2;
}

static void sendseq(int fd, long count)
{
	unsigned char b[256], v = 1;
	long done = 0;
	int i, n;

	while (done < count) {
		n = count - done > (long)sizeof b ? (int)sizeof b : (int)(count - done);
		for (i = 0; i < n; i++)
			b[i] = v++;
		if (write(fd, b, n) != n) {
			perror("serseq: write");
			exit(1);
		}
		done += n;
	}
	tcdrain(fd);
	sleep(1);
	printf("sent %ld\n", done);
}

static void recvseq(int fd, long count)
{
	unsigned char b[4096], v = 1, want[SHOW], had[SHOW];
	long got = 0, breaks = 0, at[SHOW];
	struct pollfd p = { fd, POLLIN, 0 };
	int i, n, ms = 30000;

	tcflush(fd, TCIFLUSH);
	printf("ready\n");
	fflush(stdout);
	while (poll(&p, 1, ms) > 0 && (n = read(fd, b, sizeof b)) > 0) {
		for (i = 0; i < n; i++, got++) {
			if (b[i] != v) {
				if (breaks < SHOW) {
					at[breaks] = got;
					want[breaks] = v;
					had[breaks] = b[i];
				}
				breaks++;
			}
			v = b[i] + 1;
		}
		ms = 3000;	/* the end is 3 s of silence */
	}
	printf("received %ld of %ld, %ld missing, %ld breaks in the sequence\n",
	       got, count, count - got, breaks);
	for (i = 0; i < breaks && i < SHOW; i++)
		printf("  after %ld bytes: expected %d, got %d\n", at[i], want[i], had[i]);
}

static speed_t code(long baud)
{
	return baud == 9600 ? B9600 : baud == 19200 ? B19200 : baud == 38400 ? B38400 :
	       baud == 57600 ? B57600 : baud == 115200 ? B115200 : B0;
}

int main(int argc, char **argv)
{
	struct termios t;
	long count;
	int fd;

	if (argc < 4 || argc > 5 || (count = atol(argv[3])) <= 0 ||
	    (argc == 5 && code(atol(argv[4])) == B0))
		return usage();
	if ((fd = open(argv[2], O_RDWR | O_NOCTTY)) < 0 || tcgetattr(fd, &t) < 0) {
		perror(argv[2]);
		return 1;
	}
	cfmakeraw(&t);
	t.c_cflag &= ~(CSTOPB | PARENB | CRTSCTS);
	t.c_cflag |= CLOCAL | CREAD;
	if (argc == 5) {
		cfsetispeed(&t, code(atol(argv[4])));
		cfsetospeed(&t, code(atol(argv[4])));
	}
	tcsetattr(fd, TCSANOW, &t);
	if (!strcmp(argv[1], "send"))
		sendseq(fd, count);
	else if (!strcmp(argv[1], "recv"))
		recvseq(fd, count);
	else
		return usage();
	return 0;
}
