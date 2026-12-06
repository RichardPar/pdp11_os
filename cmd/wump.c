/* wump - Hunt the Wumpus, after Gregory Yob's 1973 game.
 * Twenty caves joined like a dodecahedron: two with bottomless pits, two with
 * bats, and a wumpus.  Shoot it with a crooked arrow before it eats you. */
#include <libc.h>
static const char tun[21][3] = {
	{0,0,0}, {2,5,8}, {1,3,10}, {2,4,12}, {3,5,14}, {1,4,6}, {5,7,15}, {6,8,17},
	{1,7,9}, {8,10,18}, {2,9,11}, {10,12,19}, {3,11,13}, {12,14,20}, {4,13,15},
	{6,14,16}, {15,17,20}, {7,16,18}, {9,17,19}, {11,18,20}, {13,16,19},
};
static int me, wumpus, pit[2], bat[2], arrows;

static int rnd(int n) { return (int)((unsigned)rand() % (unsigned)n); }
static int next(int r) { return tun[r][rnd(3)]; }
static int adjacent(int a, int b) { return tun[a][0] == b || tun[a][1] == b || tun[a][2] == b; }
static int ask(const char *prompt, char *buf, int n)
{
	fputs(prompt, stdout);
	flush();
	if (!fgets(buf, n, stdin))
		exit(0);
	return buf[0];
}
static void look(void)
{
	int i, r;
	printf("\nYou are in cave %d.  Tunnels lead to %d, %d and %d.\n", me, tun[me][0], tun[me][1], tun[me][2]);
	for (i = 0; i < 3; i++) {
		r = tun[me][i];
		if (r == wumpus)
			puts("I smell a wumpus!");
		if (r == pit[0] || r == pit[1])
			puts("I feel a draft.");
		if (r == bat[0] || r == bat[1])
			puts("Bats nearby!");
	}
}
/* Walk into cave r; 0 if the game goes on. */
static int enter(int r)
{
	me = r;
	for (;;) {
		if (me == wumpus) {
			puts("...Oops!  You bumped a wumpus.");
			if (rnd(4)) {
				wumpus = next(wumpus);
				if (wumpus == me) {
					puts("The wumpus eats you.  Better luck next time.");
					return 1;
				}
			} else {
				puts("The wumpus eats you.  Better luck next time.");
				return 1;
			}
		}
		if (me == pit[0] || me == pit[1]) {
			puts("You fall into a bottomless pit.  AAAaaaah...");
			return 1;
		}
		if (me == bat[0] || me == bat[1]) {
			puts("Zap!  Super bats carry you off to another cave.");
			me = 1 + rnd(20);
			continue;
		}
		return 0;
	}
}
static int shoot(void)
{
	char b[40];
	int path[5], n = 0, i, at, r;
	long v;

	ask("How many caves (1-5)? ", b, sizeof b);
	v = atol(b);
	if (v < 1 || v > 5) {
		puts("Between one and five.");
		return 0;
	}
	for (i = 0; i < v; i++) {
		ask("Cave? ", b, sizeof b);
		r = atoi(b);
		if (r < 1 || r > 20) {
			puts("There is no such cave.");
			i--;
			continue;
		}
		path[n++] = r;
	}
	arrows--;
	at = me;
	for (i = 0; i < n; i++) {
		at = adjacent(at, path[i]) ? path[i] : next(at);	/* it is crooked */
		if (at == wumpus) {
			puts("\nAha!  You got the wumpus!  Hee hee hee - next time he will get you.");
			return 1;
		}
		if (at == me) {
			puts("\nOuch!  The arrow came back and got you.");
			return -1;
		}
	}
	puts("\nMissed.");
	if (rnd(4)) {
		wumpus = next(wumpus);
		if (wumpus == me) {
			puts("You hear a roar...  the wumpus has come to your cave and eats you.");
			return -1;
		}
	}
	if (!arrows) {
		puts("That was your last arrow.  The wumpus will find you in the end.");
		return -1;
	}
	return 0;
}
static int distinct(int *a, int n)
{
	int i, j;
	for (i = 0; i < n; i++)
		for (j = i + 1; j < n; j++)
			if (a[i] == a[j])
				return 0;
	return 1;
}
int main(void)
{
	char b[40];
	int c, r[6], won, i;

	srand((unsigned)time(NULL));
	puts("HUNT THE WUMPUS\n");
	puts("Twenty caves, three tunnels from each.  Hazards: two bottomless pits, two");
	puts("colonies of super bats (they carry you to a random cave), and the wumpus,");
	puts("which is not bothered by either.  You have five crooked arrows: m <cave>");
	puts("moves, s shoots (up to five caves; an arrow that is not aimed along a");
	puts("tunnel flies somewhere else), q quits.");
	for (;;) {
		do
			for (i = 0; i < 6; i++)
				r[i] = 1 + rnd(20);
		while (!distinct(r, 6));
		me = r[0], wumpus = r[1], pit[0] = r[2], pit[1] = r[3], bat[0] = r[4], bat[1] = r[5];
		arrows = 5;
		won = 0;
		for (;;) {
			look();
			printf("%d arrows.\n", arrows);
			c = ask("Move, Shoot or Quit? ", b, sizeof b);
			if (c == 'q' || c == 'Q')
				return 0;
			if (c == 'm' || c == 'M') {
				char *p = b + 1;
				while (*p == ' ')
					p++;
				if (!*p || *p == '\n')
					ask("Which cave? ", p = b, sizeof b);
				i = atoi(p);
				if (!adjacent(me, i)) {
					puts("There is no tunnel that way.");
					continue;
				}
				if (enter(i))
					break;
			} else if (c == 's' || c == 'S') {
				if ((i = shoot()) != 0) {
					won = i > 0;
					break;
				}
			} else
				puts("m <cave>, s, or q.");
		}
		puts(won ? "\nYou win!" : "\nYou lose.");
		c = ask("Play again? (y/n) ", b, sizeof b);
		if (c != 'y' && c != 'Y')
			return 0;
	}
}
