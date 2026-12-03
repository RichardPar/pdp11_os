/* more [file...]: a screen at a time.  Space: next screen, Return: next line,
 * q: quit.  Keys come from the terminal on descriptor 2. */
#include <libc.h>
#define ROWS 23
#define COLS 80

static int row, col, flags;

static void key(void)
{
	char c;
	flush();
	fdprintf(2, "--More--");
	stty(2, T_RAW);
	do
		if (read(2, &c, 1) != 1)
			c = 'q';
	while (c != ' ' && c != '\r' && c != '\n' && c != 'q' && c != 3);
	stty(2, flags);
	fdprintf(2, "\r        \r");
	if (c == 'q' || c == 3)
		exit(0);
	row = c == ' ' ? 0 : ROWS - 1;
}

static void show(int fd)
{
	char b[512];
	int n, i;
	while ((n = read(fd, b, sizeof b)) > 0)
		for (i = 0; i < n; i++) {
			if (row >= ROWS)
				key();
			if (b[i] == '\n')
				row++, col = 0;
			else if (b[i] == '\t')
				col = (col | 7) + 1;
			else if (++col > COLS)
				row++, col = 1;
			putchar(b[i]);
		}
	flush();
}

int main(int argc, char **argv)
{
	int i, fd, rc = 0;

	flags = gtty(2);
	if (gtty(1) < 0 || flags < 0) {		/* not to a terminal: copy */
		row = -32767;
		if (argc < 2)
			return copyfd(0, 1) < 0;
		for (i = 1; i < argc; i++) {
			if ((fd = open(argv[i], O_RDONLY)) < 0 || copyfd(fd, 1) < 0) {
				perror(argv[i]);
				rc = 1;
			}
			close(fd);
		}
		return rc;
	}
	if (argc < 2)
		show(0);
	for (i = 1; i < argc; i++) {
		if ((fd = open(argv[i], O_RDONLY)) < 0) {
			perror(argv[i]);
			rc = 1;
			continue;
		}
		if (argc > 2)
			printf("::: %s :::\n", argv[i]), row++;
		show(fd);
		close(fd);
	}
	return rc;
}
