/* snake - eat, grow, and do not bump into anything.  Arrows or wasd; q quits. */
#include <game.h>
#define W 40
#define H 20
static char occ[H][W];
static int sx[W * H], sy[W * H], head, tail, len;
static int fx, fy;
static long score;

static void cell(int x, int y, char c)
{
	AT(y + 2, x + 2);
	putchar(c);
}
static void food(void)
{
	do {
		fx = rnd(W);
		fy = rnd(H);
	} while (occ[fy][fx]);
	fputs("\033[31m", stdout);
	cell(fx, fy, '@');
	fputs("\033[0m", stdout);
}
static void game(void)
{
	int dx = 1, dy = 0, nx, ny, k, turned = 0;
	long delay, t0, left;
	int x, y;

	memset(occ, 0, sizeof occ);
	CLS();
	fputs("+", stdout);
	for (x = 0; x < W; x++)
		putchar('-');
	fputs("+", stdout);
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
	head = tail = 0;
	sx[0] = W / 2, sy[0] = H / 2;
	occ[H / 2][W / 2] = 1;
	len = 1;
	score = 0;
	cell(W / 2, H / 2, 'o');
	food();
	for (;;) {
		AT(H + 4, 1);
		printf("score %ld   length %d   arrows or wasd, q quits   ", score, len);
		delay = 160 - len * 3;
		if (delay < 60)
			delay = 60;
		t0 = gm_ms();
		turned = 0;
		for (;;) {
			left = delay - (gm_ms() - t0);
			if (left <= 0)
				break;
			flush();
			if (!gm_ready(left))
				break;
			k = gm_key();
			if (k == 'q' || k == 3 || k < 0)
				exit(0);
			if (turned)
				continue;		/* one turn a step */
			if ((k == K_UP || k == 'w') && dy == 0)
				dx = 0, dy = -1, turned = 1;
			else if ((k == K_DOWN || k == 's') && dy == 0)
				dx = 0, dy = 1, turned = 1;
			else if ((k == K_LEFT || k == 'a') && dx == 0)
				dx = -1, dy = 0, turned = 1;
			else if ((k == K_RIGHT || k == 'd') && dx == 0)
				dx = 1, dy = 0, turned = 1;
		}
		nx = sx[head] + dx;
		ny = sy[head] + dy;
		if (nx < 0 || ny < 0 || nx >= W || ny >= H)
			return;
		if (occ[ny][nx] && !(nx == sx[tail] && ny == sy[tail] && len > 1 && !(nx == fx && ny == fy)))
			return;
		if (nx == fx && ny == fy) {
			score += 10;
			len++;
		} else {
			occ[sy[tail]][sx[tail]] = 0;
			cell(sx[tail], sy[tail], ' ');
			tail = (tail + 1) % (W * H);
		}
		cell(sx[head], sy[head], 'o');
		head = (head + 1) % (W * H);
		sx[head] = nx, sy[head] = ny;
		occ[ny][nx] = 1;
		cell(nx, ny, 'O');
		if (nx == fx && ny == fy) {
			if (len == W * H)
				return;
			food();
		}
	}
}
int main(void)
{
	int k;
	if (!gm_begin())
		return 1;
	for (;;) {
		game();
		AT(H / 2 + 2, W / 2 - 8);
		printf("\033[1m GAME OVER: %ld \033[0m", score);
		AT(H + 5, 1);
		fputs("again? (y/n) ", stdout);
		do
			k = gm_key();
		while (k != 'y' && k != 'n' && k != 'q' && k != 3 && k >= 0);
		if (k != 'y')
			break;
	}
	gm_end();
	puts("");
	return 0;
}
