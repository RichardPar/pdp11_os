/* blackjack - beat the dealer to 21.  h hit, s stand, d double down, q quits. */
#include <game.h>
static int deck[52], top;
static long cash = 200;

static void shuffle(void)
{
	int i, j, t;
	for (i = 0; i < 52; i++)
		deck[i] = i;
	for (i = 51; i > 0; i--)
		j = rnd(i + 1), t = deck[i], deck[i] = deck[j], deck[j] = t;
	top = 0;
}
static int draw(void)
{
	if (top >= 52)
		shuffle();
	return deck[top++];
}
static int value(const int *h, int n, int *soft)
{
	int i, t = 0, a = 0, r;
	for (i = 0; i < n; i++) {
		r = h[i] % 13;
		t += r == 0 ? 11 : r > 9 ? 10 : r + 1;
		a += r == 0;
	}
	for (; t > 21 && a; a--)
		t -= 10;
	*soft = a > 0;
	return t;
}
static void hand(const char *who, const int *h, int n, int hide)
{
	static const char *rank[] = { "A", "2", "3", "4", "5", "6", "7", "8", "9", "10", "J", "Q", "K" };
	int i, soft;
	printf("%-7s", who);
	for (i = 0; i < n; i++)
		if (hide && i == 1)
			fputs(" [??]", stdout);
		else
			printf(" [%s%c]", rank[h[i] % 13], "SHDC"[h[i] / 13]);
	if (!hide)
		printf("  = %d", value(h, n, &soft));
	fputs("\033[K" NL, stdout);
}
static int ask(const char *keys)
{
	int k;
	for (;;) {
		k = gm_key();
		if (k == 3 || k < 0 || k == 'q')
			return 'q';
		if (k && strchr(keys, k))
			return k;
	}
}
int main(void)
{
	int p[12], d[12], np, nd, k, soft, pv, dv, nat;
	long bet;

	if (!gm_begin())
		return 1;
	shuffle();
	while (cash > 0) {
		CLS();
		printf("\033[1mBLACKJACK\033[0m   you have $%ld" NL NL, cash);
		fputs("bet: 1 = $5  2 = $10  3 = $25  4 = $50  5 = $100  q = quit" NL, stdout);
		k = ask("12345");
		if (k == 'q')
			break;
		bet = "\005\012\031\062\144"[k - '1'];
		if (bet > cash)
			bet = cash;
		if (top > 36)
			shuffle();
		np = nd = 0;
		p[np++] = draw(), d[nd++] = draw(), p[np++] = draw(), d[nd++] = draw();
		nat = value(p, np, &soft) == 21;
		CLS();
		printf("\033[1mBLACKJACK\033[0m   bet $%ld" NL NL, bet);
		while (!nat && (pv = value(p, np, &soft)) < 21) {
			AT(3, 1);
			hand("dealer", d, nd, 1);
			hand("you", p, np, 0);
			fputs(NL "h hit  s stand", stdout);
			if (np == 2 && cash >= 2 * bet)
				fputs("  d double down", stdout);
			fputs("  q quit\033[K", stdout);
			k = ask(np == 2 && cash >= 2 * bet ? "hsd" : "hs");
			if (k == 'q')
				goto out;
			if (k == 's')
				break;
			p[np++] = draw();
			if (k == 'd') {
				bet *= 2;
				break;
			}
		}
		pv = value(p, np, &soft);
		dv = value(d, nd, &soft);
		while (pv <= 21 && !nat && dv < 17)
			d[nd++] = draw(), dv = value(d, nd, &soft);
		AT(3, 1);
		hand("dealer", d, nd, 0);
		hand("you", p, np, 0);
		fputs(NL, stdout);
		if (nat && dv != 21) {
			bet = bet * 3 / 2;
			fputs("\033[1mBlackjack!\033[0m", stdout);
			cash += bet;
		} else if (pv > 21) {
			fputs("Bust.", stdout);
			cash -= bet;
		} else if (dv > 21 || pv > dv) {
			fputs("\033[1mYou win.\033[0m", stdout);
			cash += bet;
		} else if (pv == dv) {
			fputs("Push.", stdout);
		} else {
			fputs("Dealer wins.", stdout);
			cash -= bet;
		}
		fputs(NL NL "any key for the next hand" NL, stdout);
		if (gm_key() == 'q')
			break;
	}
out:
	gm_end();
	printf(NL "You leave with $%ld.\n", cash);
	return 0;
}
