/* life - Conway's game of life on a wrapped 60 x 20 board.
 * space runs/pauses, s steps, r random, g glider, c clear, + - speed, q quits. */
#include <game.h>
#define W 60
#define H 20
static char g[H][W], n[H][W], shown[H][W];
static long gen;

static void show(void)
{
	int x, y;
	for (y = 0; y < H; y++)
		for (x = 0; x < W; x++)
			if (g[y][x] != shown[y][x]) {
				AT(y + 2, x + 2);
				putchar(g[y][x] ? 'O' : ' ');
				shown[y][x] = g[y][x];
			}
}
static void step(void)
{
	int x, y, i, j, c;
	for (y = 0; y < H; y++)
		for (x = 0; x < W; x++) {
			for (c = 0, i = -1; i <= 1; i++)
				for (j = -1; j <= 1; j++)
					c += (i || j) && g[(y + i + H) % H][(x + j + W) % W];
			n[y][x] = c == 3 || (c == 2 && g[y][x]);
		}
	memcpy(g, n, sizeof g);
	gen++;
}
static void fill(void)
{
	int x, y;
	for (y = 0; y < H; y++)
		for (x = 0; x < W; x++)
			g[y][x] = rnd(4) == 0;
	gen = 0;
}
static void glider(void)
{
	static const char s[5][2] = { {1,0}, {2,1}, {0,2}, {1,2}, {2,2} };
	int x = rnd(W), y = rnd(H), i;
	for (i = 0; i < 5; i++)
		g[(y + s[i][1]) % H][(x + s[i][0]) % W] = 1;
}
int main(void)
{
	int k, run = 1, x, y;
	long delay = 120;
	if (!gm_begin())
		return 1;
	CLS();
	putchar('+');
	for (x = 0; x < W; x++)
		putchar('-');
	putchar('+');
	for (y = 0; y < H; y++) {
		AT(y + 2, 1);
		putchar('|');
		AT(y + 2, W + 2);
		putchar('|');
	}
	AT(H + 2, 1);
	putchar('+');
	for (x = 0; x < W; x++)
		putchar('-');
	putchar('+');
	fill();
	for (;;) {
		show();
		AT(H + 4, 1);
		printf("generation %ld  %s  delay %ld ms   space, s, r, g, c, + -, q   ", gen, run ? "running" : "paused ", delay);
		flush();
		if (run && !gm_ready(delay)) {
			step();
			continue;
		}
		k = gm_key();
		switch (k) {
		case ' ': run = !run; break;
		case 's': step(); break;
		case 'r': fill(); break;
		case 'g': glider(); break;
		case 'c': memset(g, 0, sizeof g); gen = 0; break;
		case '+': case '=': if (delay > 20) delay -= delay / 4 + 1; break;
		case '-': delay += delay / 3 + 1; break;
		case 'q': case 3: case -1: gm_end(); puts(""); return 0;
		}
	}
}
