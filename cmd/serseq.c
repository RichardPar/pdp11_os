/* serseq send|recv line count [delay]: test a serial line for lost characters.
 * send writes count bytes running 1, 2, ... 255, 0, 1 ...; recv reads them and
 * reports what is missing and where, then bytes and reads in each half second.
 * Start recv first, and take the line out
 * of /etc/ttys unless it is your own.  With delay, recv waits that many seconds
 * before it reads, as a busy system would.  tools/serseq-linux.c is the other
 * end. */
#include <libc.h>
#include <poll.h>
#include <time.h>

#define SHOW 40

static int usage(void)
{
	fdprintf(2, "usage: serseq send|recv line count [delay]\n");
	return 2;
}

static void sendseq(int fd, long count)
{
	static u8 b[256];
	long done = 0;
	int i, n;
	u8 v = 1;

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
	sleep(2);		/* let the last of it leave */
	printf("sent %ld\n", done);
}

static long msec(void)
{
	struct timespec t;
	clock_gettime(CLOCK_MONOTONIC, &t);
	return t.tv_sec * 1000L + t.tv_nsec / 1000000L;
}

static void recvseq(int fd, long count, int delay)
{
	static u8 b[256];
	static long at[SHOW];
	static u8 want[SHOW], had[SHOW];
	static int wait[SHOW], size[SHOW];
	long last = 0, t, w, longest = 0;
	struct pollfd p;
	long got = 0, breaks = 0;
	int i, n, ms = 30000;
	u8 v = 1;
	static int half[40], reads[40];
	long first = 0;

	p.fd = fd;
	p.events = POLLIN;
	while (poll(&p, 1, 200) > 0 && read(fd, b, sizeof b) > 0)
		;		/* what was already waiting */
	printf("ready\n");
	fflush(stdout);
	sleep(delay);
	while (poll(&p, 1, ms) > 0 && (n = read(fd, b, sizeof b)) > 0) {
		t = msec();	/* how long since the last read returned */
		w = last ? t - last : 0;
		last = t;
		if (!first)
			first = t;
		if ((t - first) / 500 < 40) {
			half[(t - first) / 500] += n;
			reads[(t - first) / 500]++;
		}
		if (w > longest)
			longest = w;
		for (i = 0; i < n; i++, got++) {
			if (b[i] != v) {
				if (breaks < SHOW) {
					at[breaks] = got;
					want[breaks] = v;
					had[breaks] = b[i];
					wait[breaks] = (int)w;
					size[breaks] = n;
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
		printf("  after %ld bytes: expected %d, got %d; read of %d came %d ms after the one before\n",
		       at[i], want[i], had[i], size[i], wait[i]);
	printf("longest time between reads %ld ms\n", longest);
	printf("bytes/reads per half second:");
	for (i = 0; i < 24; i++)
		printf(" %d/%d", half[i], reads[i]);
	printf("\n");
}

int main(int argc, char **argv)
{
	long count;
	int fd, mode;

	if (argc < 4 || argc > 5 || (count = atol(argv[3])) <= 0)
		return usage();
	if ((fd = open(argv[2], O_RDWR)) < 0) {
		perror(argv[2]);
		return 1;
	}
	mode = gtty(fd);
	stty(fd, T_RAW);
	if (!strcmp(argv[1], "send"))
		sendseq(fd, count);
	else if (!strcmp(argv[1], "recv"))
		recvseq(fd, count, argc == 5 ? atoi(argv[4]) : 0);
	else
		return usage();
	stty(fd, mode);
	return 0;
}
