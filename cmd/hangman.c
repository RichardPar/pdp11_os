/* hangman - guess the word a letter at a time; six wrong guesses lose.
 * ESC or ^C quits. */
#include <game.h>
static const char *words[] = {
	"abacus", "accumulator", "address", "algorithm", "assembler", "backplane", "bootstrap",
	"buffer", "cabinet", "carry", "channel", "clock", "compiler", "console", "controller",
	"cylinder", "daemon", "decimal", "descriptor", "directory", "disk", "divide", "driver",
	"ethernet", "exception", "filesystem", "floppy", "format", "function", "gateway",
	"hexadecimal", "indirect", "instruction", "interrupt", "kernel", "keyboard", "latch",
	"library", "linker", "machine", "memory", "monitor", "network", "octal", "operator",
	"overflow", "packet", "paper", "pointer", "printer", "process", "processor", "program",
	"register", "resistor", "scheduler", "segment", "semaphore", "signal", "simulator",
	"software", "stack", "storage", "switch", "symbol", "teletype", "terminal", "timesharing",
	"transistor", "trap", "unix", "vector", "virtual", "wumpus", "zero",
};
#define NWORDS (sizeof words / sizeof words[0])
static const char *man[7][4] = {
	{ "  +---+  ", "      |  ", "      |  ", "      |  " },
	{ "  +---+  ", "  O   |  ", "      |  ", "      |  " },
	{ "  +---+  ", "  O   |  ", "  |   |  ", "      |  " },
	{ "  +---+  ", "  O   |  ", " /|   |  ", "      |  " },
	{ "  +---+  ", "  O   |  ", " /|\\  |  ", "      |  " },
	{ "  +---+  ", "  O   |  ", " /|\\  |  ", " /    |  " },
	{ "  +---+  ", "  O   |  ", " /|\\  |  ", " / \\  |  " },
};
int main(void)
{
	const char *w;
	long guessed;
	int miss, k, i, done, c;

	if (!gm_begin())
		return 1;
	for (;;) {
		w = words[rnd(NWORDS)];
		guessed = 0;
		miss = 0;
		for (;;) {
			done = 1;
			CLS();
			fputs("\033[1mHANGMAN\033[0m" NL NL, stdout);
			for (i = 0; i < 4; i++)
				printf("%s" NL, man[miss][i]);
			fputs("========" NL NL "  ", stdout);
			for (i = 0; w[i]; i++)
				if (guessed >> (w[i] - 'a') & 1 || miss == 6)
					printf("%c ", w[i]);
				else
					fputs("_ ", stdout), done = 0;
			fputs(NL NL "tried: ", stdout);
			for (c = 0; c < 26; c++)
				if (guessed >> c & 1)
					putchar('a' + c), putchar(' ');
			fputs(NL NL, stdout);
			if (done) {
				fputs("\033[1mYou got it.\033[0m  Another? (y/n)" NL, stdout);
				break;
			}
			if (miss == 6) {
				fputs("\033[1mHanged.\033[0m  Another? (y/n)" NL, stdout);
				break;
			}
			printf("%d wrong so far; a letter?" NL, miss);
			k = gm_key();
			if (k == 033 || k == 3 || k < 0) {
				gm_end();
				puts("");
				return 0;
			}
			if (k >= 'A' && k <= 'Z')
				k += 'a' - 'A';
			if (k < 'a' || k > 'z' || guessed >> (k - 'a') & 1)
				continue;
			guessed |= 1L << (k - 'a');
			if (!strchr(w, k))
				miss++;
		}
		do
			k = gm_key();
		while (k != 'y' && k != 'n' && k != 'q' && k != 3 && k != 033 && k >= 0);
		if (k != 'y')
			break;
	}
	gm_end();
	puts("");
	return 0;
}
