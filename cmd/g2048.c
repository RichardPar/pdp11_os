/* 2048 - slide the tiles; equal ones merge.  Arrows or wasd; r restarts, q quits. */
#include <game.h>
static char b[4][4];		/* tile = 1 << b, 0 empty */
static long score;
static int won;

static char *tile(int r, int d, int k)	/* the k-th square of line r, going d */
{
	switch (d) {
	case K_LEFT: return &b[r][k];
	case K_RIGHT: return &b[r][3 - k];
	case K_UP: return &b[k][r];
	}
	return &b[3 - k][r];
}
static int slide(int d)
{
	int r, k, n, moved = 0;
	char t[4], o[4];
	for (r = 0; r < 4; r++) {
		for (k = 0, n = 0; k < 4; k++) {
			o[k] = *tile(r, d, k);
			if (o[k])
				t[n++] = o[k];
		}
		for (k = 0; k + 1 < n; k++)
			if (t[k] == t[k + 1]) {
				t[k]++;
				score += 1L << t[k];
				if (t[k] == 11)
					won = 1;
				for (n--; k + 1 < n; k++)
					t[k + 1] = t[k + 2];
				break;
			}
		for (; n < 4; n++)
			t[n] = 0;
		for (k = 0; k < 4; k++) {
			*tile(r, d, k) = t[k];
			if (t[k] != o[k])
				moved = 1;
		}
	}
	return moved;
}
static void spawn(void)
{
	int n = 0, i, k = 0;
	for (i = 0; i < 16; i++)
		n += !b[i / 4][i % 4];
	if (!n)
		return;
	n = rnd(n);
	for (i = 0; i < 16; i++)
		if (!b[i / 4][i % 4] && k++ == n) {
			b[i / 4][i % 4] = rnd(10) ? 1 : 2;
			return;
		}
}
static int stuck(void)
{
	int r, c;
	for (r = 0; r < 4; r++)
		for (c = 0; c < 4; c++)
			if (!b[r][c] || (c < 3 && b[r][c] == b[r][c + 1]) || (r < 3 && b[r][c] == b[r + 1][c]))
				return 0;
	return 1;
}
static void draw(void)
{
	int r, c;
	AT(1, 1);
	printf("\033[1m2048\033[0m   score %ld" NL NL, score);
	for (r = 0; r < 4; r++) {
		for (c = 0; c < 4; c++) {
			if (b[r][c])
				printf("\033[%dm%5ld \033[0m", 31 + (b[r][c] - 1) % 6, 1L << b[r][c]);
			else
				fputs("    . ", stdout);
		}
		fputs(NL NL, stdout);
	}
	fputs("arrows or wasd, r restarts, q quits   " NL, stdout);
}
int main(void)
{
	int k, d;
	if (!gm_begin())
		return 1;
	CLS();
	for (;;) {
		memset(b, 0, sizeof b);
		score = won = 0;
		spawn();
		spawn();
		for (;;) {
			draw();
			if (stuck()) {
				fputs(NL "\033[1mno moves left.\033[0m  r to play again, q to quit" NL, stdout);
				do
					k = gm_key();
				while (k != 'r' && k != 'q' && k != 3 && k >= 0);
				break;
			}
			k = gm_key();
			d = k == 'a' ? K_LEFT : k == 'd' ? K_RIGHT : k == 'w' ? K_UP : k == 's' ? K_DOWN : k;
			if (d >= K_UP && d <= K_LEFT) {
				if (slide(d))
					spawn();
				if (won == 1) {
					won = 2;
					fputs(NL "\033[1m2048! keep going if you like.\033[0m" NL, stdout);
				}
			} else if (k == 'r' || k == 'q' || k == 3 || k < 0)
				break;
		}
		if (k != 'r')
			break;
	}
	gm_end();
	puts("");
	return 0;
}
