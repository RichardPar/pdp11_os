/* pet: talking pets that everyone on the machine shares.
 *
 *	pet				who is about, and how they are
 *	pet adopt name [kind]		an egg of your own: blorb snerk quill mossle
 *	pet look name			a good look, and what it has been up to
 *	pet feed name [food]		crumb berry soup cake
 *	pet play name, pet pat name
 *	pet teach name word		it says the words it knows
 *	pet note name [-to user] text	it carries a note to whoever it visits next
 *	pet call name			it comes to your terminal
 *	pet welcome, pet shoo		let the pets visit your terminal, or not
 *	pet release name		(its owner, or root) back to the wild
 *	pet tick			(root, from cron each minute) they live and wander
 *
 * The pets live in /lib/pets/pets.dir and .pag, an ndbm data base, and pet
 * is set-user-ID to uid 7, their owner, so that only pet changes them.
 * Time is counted from when each was last looked after, so they get hungry
 * and sleepy whether anyone runs pet or not.  pet tick, which cron runs as
 * root, lets them wander onto the terminals of the users who welcome them
 * and leaves them there a while; for that it writes to the terminals, as
 * root, after it is done with the data base.  What users write (names,
 * words, notes) is kept to printable characters before it is stored. */
#include <libc.h>
#include <ndbm.h>

#define DB	"/lib/pets/pets"
#define LOCK	"/lib/pets/lock"
#define NPET	20		/* in all */
#define NWORD	8
#define NDIARY	6
#define NAMELEN	12

enum { EGG, BABY, YOUNG, GROWN, ELDER };
#define F_ASLEEP 1
#define F_LOST	2

struct event { u32 t; char s[40]; };
struct pet {
	char name[NAMELEN + 1];
	u8 kind, flags;
	char owner[9];
	u32 born, last;		/* hatched; looked after to */
	u16 clock, starve;	/* minutes lived; spent starving */
	u8 hunger, happy, energy, hatched;	/* 0-100 */
	char with[9], line[9];	/* whose terminal it is at, and which */
	u32 since;		/* came there, or left the last */
	char words[NWORD][NAMELEN + 1];
	char note[61], from[9], to[9];
	struct event diary[NDIARY];
	u16 fed;
};
struct user { u32 visited; u8 welcome; };

static const struct kind {
	const char *name, *face, *moves, *sound, *art[3];
} kinds[] = {
	{ "blorb", "(%c.%c)", "wobbles", "blorp", { "  .---.", " ( %c.%c )", "  `~~~'" } },
	{ "snerk", "=%c.%c=", "slinks", "mrrp", { "  /\\_/\\", " = %c.%c =", "  (\")(\")" } },
	{ "quill", "{%cv%c}", "flutters", "pip", { "   ,_,", "  {%cv%c}", "  -\"-\"-" } },
	{ "mossle", "[%c_%c]", "trundles", "hmmm", { "  ,;;;,", "  [%c_%c]", "  d   b" } },
};
#define NKIND (int)(sizeof kinds / sizeof *kinds)

static const struct food { const char *name; int hunger, happy, energy; } foods[] = {
	{ "crumb", 10, 2, 0 }, { "berry", 20, 5, 0 }, { "soup", 25, 3, 15 }, { "cake", 35, 15, -10 },
};
#define NFOOD (int)(sizeof foods / sizeof *foods)

static DBM *db;
static int locked;
static u32 now;
static char me[9];

/* ---- small things ---- */

static void die(const char *s)
{
	if (db)
		dbm_close(db);
	if (locked)
		unlink(LOCK);
	fdprintf(2, "pet: %s\n", s);
	exit(1);
}

static int rnd(int n) { return n > 0 ? (int)((unsigned)rand() % (unsigned)n) : 0; }

static int add(int v, int d) { v += d; return v < 0 ? 0 : v > 100 ? 100 : v; }

/* keep what users write to plain printable characters, and short */
static void clean(char *d, const char *s, int max)
{
	int n = 0;
	for (; *s && n < max; s++)
		if (*s >= ' ' && *s <= '~')
			d[n++] = *s;
	d[n] = 0;
}

/* a pet's name or a word: letters (and digits after the first), lower case */
static int word(char *d, const char *s)
{
	int n;
	for (n = 0; s[n]; n++) {
		char c = s[n];
		if (c >= 'A' && c <= 'Z')
			c += 'a' - 'A';
		if (n >= NAMELEN || !((c >= 'a' && c <= 'z') || (n && c >= '0' && c <= '9')))
			return 0;
		d[n] = c;
	}
	d[n] = 0;
	return n > 0;
}

static const char *cap(const char *s)
{
	static char b[NAMELEN + 1];
	strcpy(b, s);
	if (b[0] >= 'a' && b[0] <= 'z')
		b[0] -= 'a' - 'A';
	return b;
}

static int stage(const struct pet *p)
{
	u32 age = now > p->born ? now - p->born : 0;
	return !p->hatched ? EGG : age < 2 * 3600L ? BABY : age < 86400L ? YOUNG :
	       age < 7 * 86400L ? GROWN : ELDER;
}

static const char *stagename[] = { "egg", "baby", "young", "grown", "elder" };

static char eye(const struct pet *p)
{
	if (p->flags & F_ASLEEP)
		return '-';
	if (p->hunger >= 70)
		return 'O';
	if (p->happy >= 70)
		return '^';
	if (p->happy < 30)
		return ';';
	return 'o';
}

static const char *face(const struct pet *p)
{
	static char b[16];
	char e = eye(p);
	if (stage(p) == EGG)
		return "( _ )";
	sprintf(b, kinds[p->kind].face, e, e);
	return b;
}

static const char *mood(const struct pet *p)
{
	if (p->flags & F_LOST)
		return "lost in the wild";
	if (stage(p) == EGG)
		return "an egg, wobbling";
	if (p->flags & F_ASLEEP)
		return "asleep";
	if (p->hunger >= 70)
		return "hungry";
	if (p->energy < 20)
		return "sleepy";
	if (p->happy >= 70)
		return "happy";
	if (p->happy < 30)
		return "glum";
	return "content";
}

static void diary(struct pet *p, const char *s)
{
	memmove(p->diary + 1, p->diary, sizeof p->diary - sizeof *p->diary);
	p->diary[0].t = now;
	clean(p->diary[0].s, s, sizeof p->diary[0].s - 1);
}

static void learn(struct pet *p, const char *w)
{
	int i;
	for (i = 0; i < NWORD; i++)
		if (!strcmp(p->words[i], w))
			return;
	memmove(p->words + 1, p->words, sizeof p->words - sizeof *p->words);
	strcpy(p->words[0], w);
}

/* what it says: the words it knows, said as its age and mood allow */
static void say(const struct pet *p, char *b)
{
	int n = 0, i, k, st = stage(p);
	const char *w[NWORD];

	for (i = 0; i < NWORD; i++)
		if (p->words[i][0])
			w[n++] = p->words[i];
	b[0] = 0;
	if (p->flags & F_ASLEEP) {
		strcpy(b, "zzz...");
		return;
	}
	if (!n) {
		sprintf(b, "%s %s!", kinds[p->kind].sound, kinds[p->kind].sound);
		return;
	}
	if (st == BABY) {	/* the start of it, then it again: "he-hello" */
		const char *s = w[rnd(n)];
		sprintf(b, "%.2s-%s!", s, s);
		return;
	}
	k = 1 + rnd(st >= GROWN ? 3 : 2);
	for (i = 0; i < k; i++) {
		if (i)
			strcat(b, " ");
		strcat(b, w[rnd(n)]);
	}
	if (p->hunger >= 70)
		strcat(b, "... berry?");
	else if (p->energy < 20)
		strcat(b, "... yawn");
	else
		strcat(b, p->happy >= 70 ? "!" : p->happy < 30 ? "..." : ".");
}

/* ---- living: brought up to now, a minute at a time ---- */

static void minute(struct pet *p)
{
	u16 c = ++p->clock;

	if (p->flags & F_ASLEEP) {
		p->energy = add(p->energy, 2);
		if (c % 10 == 0)
			p->hunger = add(p->hunger, 1);
		if (p->energy >= 100) {
			p->flags &= ~F_ASLEEP;
			diary(p, "woke up");
		}
	} else {
		if (c % 3 == 0)
			p->energy = add(p->energy, -1);
		if (c % 6 == 0)
			p->hunger = add(p->hunger, 1);
		if (c % 8 == 0 || (p->hunger >= 80 && c % 4 == 0))
			p->happy = add(p->happy, -1);
		if (!p->energy) {
			p->flags |= F_ASLEEP;
			diary(p, "fell asleep");
		}
	}
	if (p->hunger < 100)
		p->starve = 0;
	else if (++p->starve >= 360 && !(p->flags & F_LOST)) {
		p->flags |= F_LOST;
		p->with[0] = 0;
		diary(p, "wandered off, hungry, into the wild");
	}
}

static void live(struct pet *p)
{
	u32 m;
	if (now < p->last)		/* the clock was set back */
		p->last = now;
	m = (now - p->last) / 60;
	p->last += m * 60;
	if (!p->hatched) {
		if (now - p->born >= 300) {
			p->hatched = 1;
			diary(p, "hatched!");
		}
		return;
	}
	if (m > 2000)			/* long enough to have settled */
		m = 2000;
	while (m--)
		minute(p);
}

/* ---- the data base ---- */

static void lock(void)
{
	int i, fd;
	struct stat s;
	for (i = 0; i < 20; i++) {
		if ((fd = open(LOCK, O_WRONLY | O_CREAT | O_EXCL, 0644)) >= 0) {
			close(fd);
			locked = 1;
			return;
		}
		if (stat(LOCK, &s) == 0 && (u32)time(0) - (u32)s.st_mtime > 60)
			unlink(LOCK);	/* left by one that was stopped */
		else
			sleep(1);
	}
	die("the pets are busy; try again");
}

static void opendb(int create)
{
	signal(SIGINT, SIG_IGN);
	signal(SIGQUIT, SIG_IGN);
	signal(SIGHUP, SIG_IGN);
	lock();
	if (!(db = dbm_open(DB, O_RDWR | (create ? O_CREAT : 0), 0644)) && create)
		die("cannot open " DB);
}

static void closedb(void)
{
	if (db)
		dbm_close(db);
	db = 0;
	if (locked)
		unlink(LOCK);
	locked = 0;
}

static datum key(const char *s)
{
	datum k;
	k.dptr = (char *)s;
	k.dsize = strlen(s);
	return k;
}

static int getpet(const char *name, struct pet *p)
{
	datum v;
	if (!db)
		return 0;
	v = dbm_fetch(db, key(name));
	if (!v.dptr || v.dsize != sizeof *p)
		return 0;
	memcpy(p, v.dptr, sizeof *p);
	p->kind %= NKIND;
	live(p);
	return 1;
}

static void putpet(const struct pet *p)
{
	datum v;
	v.dptr = (char *)p;
	v.dsize = sizeof *p;
	if (dbm_store(db, key(p->name), v, DBM_REPLACE) < 0)
		die("cannot write " DB);
}

static void getuser(const char *name, struct user *u)
{
	char k[12];
	datum v;
	memset(u, 0, sizeof *u);
	sprintf(k, "@%s", name);
	if (db && (v = dbm_fetch(db, key(k))).dptr && v.dsize == sizeof *u)
		memcpy(u, v.dptr, sizeof *u);
}

static void putuser(const char *name, const struct user *u)
{
	char k[12];
	datum v;
	sprintf(k, "@%s", name);
	v.dptr = (char *)u;
	v.dsize = sizeof *u;
	if (dbm_store(db, key(k), v, DBM_REPLACE) < 0)
		die("cannot write " DB);
}

/* every pet's name, in no order; a pet's key never begins with @ */
static int names(char (*n)[NAMELEN + 1], int max)
{
	datum k;
	int c = 0;
	if (!db)
		return 0;
	for (k = dbm_firstkey(db); k.dptr && c < max; k = dbm_nextkey(db))
		if (k.dsize > 0 && k.dsize <= NAMELEN && k.dptr[0] != '@') {
			memcpy(n[c], k.dptr, k.dsize);
			n[c++][k.dsize] = 0;
		}
	return c;
}

static void need(const char *arg, struct pet *p)
{
	char n[NAMELEN + 1];
	char b[64];
	if (!arg || !word(n, arg) || !getpet(n, p)) {
		sprintf(b, "no pet called %.12s (pet: who is about)", arg ? arg : "that");
		die(b);
	}
}

/* ---- what users do ---- */

static void list(void)
{
	char n[NPET][NAMELEN + 1];
	struct pet p;
	int i, c = names(n, NPET);

	if (!c) {
		printf("No pets yet.  pet adopt name [blorb|snerk|quill|mossle] hatches one.\n");
		return;
	}
	for (i = 0; i < c; i++)
		if (getpet(n[i], &p)) {
			char where[32] = "";
			if (p.with[0])
				sprintf(where, "with %s on %s", p.with, p.line);
			printf("%-12s %-9s %-6s %-5s %-16s %s\n", cap(p.name), p.flags & F_LOST ? "" : face(&p),
			       kinds[p.kind].name, stagename[stage(&p)], mood(&p), where);
			putpet(&p);
		}
}

static void bar(const char *what, int v)
{
	int i;
	printf("  %-7s [", what);
	for (i = 0; i < 10; i++)
		putchar(i < (v + 5) / 10 ? '#' : '.');
	printf("]\n");
}

static void look(struct pet *p)
{
	const struct kind *k = &kinds[p->kind];
	char e = eye(p), b[80];
	int i, n = 0;
	u32 age = now - p->born;

	printf("\n");
	if (p->flags & F_LOST)
		printf("  (only footprints, going off into the wild)\n");
	else if (stage(p) == EGG)
		printf("   .-.\n  ( ~ )\n   `-'\n");
	else
		for (i = 0; i < 3; i++) {
			printf(k->art[i], e, e);
			printf("\n");
		}
	printf("\n%s the %s, %s, %s; owned by %s, %lu %s old.\n", cap(p->name), k->name,
	       stagename[stage(p)], mood(p), p->owner,
	       age >= 86400L ? age / 86400L : age >= 3600 ? age / 3600 : age / 60,
	       age >= 86400L ? "days" : age >= 3600 ? "hours" : "minutes");
	if (stage(p) != EGG) {
		bar("full", 100 - p->hunger);
		bar("happy", p->happy);
		bar("energy", p->energy);
	}
	if (p->with[0])
		printf("  It is with %s, on %s.\n", p->with, p->line);
	for (i = 0; i < NWORD; i++)
		if (p->words[i][0])
			n++;
	if (n) {
		printf("  It knows:");
		for (i = 0; i < NWORD; i++)
			if (p->words[i][0])
				printf(" %s", p->words[i]);
		say(p, b);
		printf(".  Just now: \"%s\"\n", b);
	}
	if (p->note[0])
		printf("  It is carrying a note from %s%s%s.\n", p->from, p->to[0] ? " for " : "", p->to);
	if (p->fed == 1)
		printf("  It has been fed once.\n");
	else if (p->fed)
		printf("  It has been fed %u times.\n", p->fed);
	for (i = 0; i < NDIARY && p->diary[i].t; i++)
		printf("  %.12s  %s\n", timestr(p->diary[i].t) + 4, p->diary[i].s);
	printf("\n");
}

static int awake(struct pet *p, const char *doing)
{
	if (p->flags & F_LOST) {
		printf("%s is lost in the wild.  Leave out some food: pet feed %s\n", cap(p->name), p->name);
		return 0;
	}
	if (stage(p) == EGG) {
		printf("%s is still an egg.  It wobbles.\n", cap(p->name));
		return 0;
	}
	if (p->flags & F_ASLEEP) {
		printf("%s is fast asleep, and does not want to %s.\n", cap(p->name), doing);
		return 0;
	}
	return 1;
}

static void feed(struct pet *p, const char *what)
{
	const struct food *f = &foods[1];
	char b[48];
	int i;

	if (what) {
		for (i = 0; i < NFOOD && strcmp(foods[i].name, what); i++)
			;
		if (i == NFOOD)
			die("foods: crumb berry soup cake");
		f = &foods[i];
	}
	if (p->flags & F_LOST) {
		p->flags &= ~F_LOST;
		p->starve = 0;
		p->hunger = add(p->hunger, -f->hunger);
		printf("A rustle... %s creeps back out of the wild and gobbles the %s!\n", cap(p->name), f->name);
		sprintf(b, "came back for %s's %s", me, f->name);
		diary(p, b);
		return;
	}
	if (stage(p) == EGG) {
		printf("Eggs do not eat.  %s will hatch soon.\n", cap(p->name));
		return;
	}
	if (p->flags & F_ASLEEP) {
		printf("%s is asleep.  You leave the %s beside it for later.\n", cap(p->name), f->name);
		p->hunger = add(p->hunger, -f->hunger / 2);
		return;
	}
	if (p->hunger < 10) {
		printf("%s is full, and pushes the %s away.\n", cap(p->name), f->name);
		p->happy = add(p->happy, -2);
		return;
	}
	p->hunger = add(p->hunger, -f->hunger);
	p->happy = add(p->happy, f->happy);
	p->energy = add(p->energy, f->energy);
	p->fed++;
	printf("%s %s %s the %s.\n", cap(p->name), face(p),
	       f->hunger >= 30 ? "wolfs down" : "nibbles", f->name);
	if (!strcmp(f->name, "cake") && p->energy < 30)
		printf("All that cake makes it drowsy.\n");
	sprintf(b, "had a %s from %s", f->name, me);
	diary(p, b);
}

static void play(struct pet *p)
{
	static const char *games[] = { "chases its tail", "plays hide and seek behind the terminal",
		"bounces around the room", "pounces on your cursor", "rolls about, giggling" };
	char b[48];
	if (!awake(p, "play"))
		return;
	if (p->energy < 20) {
		printf("%s is too tired to play.\n", cap(p->name));
		return;
	}
	p->energy = add(p->energy, -15);
	p->happy = add(p->happy, 20);
	p->hunger = add(p->hunger, 5);
	printf("%s %s %s.\n", cap(p->name), face(p), games[rnd(5)]);
	sprintf(b, "played with %s", me);
	diary(p, b);
}

static void pat(struct pet *p)
{
	if (p->flags & F_LOST) {
		printf("There is nobody to pat: %s is lost in the wild.\n", cap(p->name));
		return;
	}
	if (stage(p) == EGG) {
		printf("The egg feels warm.\n");
		return;
	}
	p->happy = add(p->happy, p->flags & F_ASLEEP ? 2 : 5);
	printf(p->flags & F_ASLEEP ? "%s %s purrs in its sleep.\n" : "%s %s leans into your hand.\n",
	       cap(p->name), face(p));
}

static void teach(struct pet *p, const char *w)
{
	char n[NAMELEN + 1], b[48];
	if (!w || !word(n, w))
		die("a word is letters, up to 12");
	if (!awake(p, "learn words"))
		return;
	learn(p, n);
	printf("%s %s tilts its head... \"%s!\"\n", cap(p->name), face(p), n);
	sprintf(b, "learned \"%s\" from %s", n, me);
	diary(p, b);
}

static void note(struct pet *p, int argc, char **argv)
{
	char text[200] = "", to[9] = "";
	int i = 0;
	if (argc > 1 && !strcmp(argv[0], "-to")) {
		clean(to, argv[1], 8);
		i = 2;
	}
	for (; i < argc; i++) {
		if (strlen(text) + strlen(argv[i]) + 2 > sizeof text)
			break;
		if (text[0])
			strcat(text, " ");
		strcat(text, argv[i]);
	}
	clean(text, text, 60);
	if (!text[0])
		die("pet note name [-to user] text");
	if (p->flags & F_LOST || stage(p) == EGG) {
		printf("%s cannot carry a note now.\n", cap(p->name));
		return;
	}
	if (p->note[0]) {
		printf("%s is already carrying a note from %s.\n", cap(p->name), p->from);
		return;
	}
	strcpy(p->note, text);
	strcpy(p->from, me);
	strcpy(p->to, to);
	printf("%s takes the note in its mouth%s%s.\n", cap(p->name), to[0] ? ", for " : "", to);
	diary(p, "was given a note to carry");
}

/* a note it carries, given to user; the words in it it may pick up */
static int deliver(struct pet *p, const char *user, char *out)
{
	char w[NAMELEN + 1], b[48], *s, *t;
	if (!p->note[0] || !strcmp(p->from, user) || (p->to[0] && strcmp(p->to, user)))
		return 0;
	sprintf(out, "%s drops a note from %s: \"%s\"\r\n", cap(p->name), p->from, p->note);
	for (s = p->note; *s;) {	/* a word of 3 letters or more, now and then */
		while (*s && !((*s | 040) >= 'a' && (*s | 040) <= 'z'))
			s++;
		for (t = s; (*t | 040) >= 'a' && (*t | 040) <= 'z'; t++)
			;
		if (t - s >= 3 && t - s <= NAMELEN && !rnd(3)) {
			memcpy(w, s, t - s);
			w[t - s] = 0;
			if (word(w, w))
				learn(p, w);
		}
		s = t;
	}
	sprintf(b, "took %s's note to %s", p->from, user);
	diary(p, b);
	p->note[0] = 0;
	return 1;
}

static void call(struct pet *p)
{
	char *tty = ttyname(0), b[200];
	if (!awake(p, "come"))
		return;
	if (!tty)
		die("call it from a terminal");
	printf("%s %s %s over to you.  %s says: \"", cap(p->name), face(p), kinds[p->kind].moves,
	       cap(p->name));
	say(p, b);
	printf("%s\"\n", b);
	strcpy(p->with, me);
	clean(p->line, tty + 5, 8);
	p->since = now;
	if (deliver(p, me, b))
		printf("%s", b);
	sprintf(b, "was called by %s", me);
	diary(p, b);
}

static void adopt(const char *name, const char *kind)
{
	char n[NAMELEN + 1], all[NPET][NAMELEN + 1], b[48];
	struct pet p, q;
	int i, c, k = rnd(NKIND);

	if (!name || !word(n, name))
		die("pet adopt name [blorb|snerk|quill|mossle]: a name is letters, up to 12");
	if (kind) {
		for (k = 0; k < NKIND && strcmp(kinds[k].name, kind); k++)
			;
		if (k == NKIND)
			die("kinds: blorb snerk quill mossle");
	}
	if (getpet(n, &p))
		die("there is a pet of that name already");
	c = names(all, NPET);
	if (c >= NPET)
		die("there are as many pets as there is room for");
	for (i = 0; i < c; i++)
		if (getpet(all[i], &q) && !strcmp(q.owner, me) && !(q.flags & F_LOST))
			die("you have a pet already: look after it");
	memset(&p, 0, sizeof p);
	strcpy(p.name, n);
	p.kind = k;
	strcpy(p.owner, me);
	p.born = p.last = now;
	p.hunger = 30;
	p.happy = 60;
	p.energy = 80;
	sprintf(b, "laid as an egg for %s", me);
	diary(&p, b);
	putpet(&p);
	printf("An egg appears, speckled like a %s.  It will hatch in five minutes.\n", kinds[k].name);
}

static void release(struct pet *p)
{
	if (strcmp(p->owner, me) && getuid())
		die("only its owner may let it go");
	dbm_delete(db, key(p->name));
	printf("%s %s looks back once, then %s off into the wild.\n", cap(p->name),
	       p->flags & F_LOST ? "" : face(p), kinds[p->kind].moves);
}

/* ---- pet tick: from cron, each minute ---- */

#define NMSG 16
static struct msg { char line[9], text[400]; } msgs[NMSG];
static int nmsg;

static void tell(const char *line, const char *text)
{
	if (nmsg < NMSG) {
		strcpy(msgs[nmsg].line, line);
		strcpy(msgs[nmsg++].text, text);
	}
}

/* who is logged in on which line: from /etc/utmp */
#define NLOG 24
static struct utmp on[NLOG];
static int non;

static void logins(void)
{
	int fd = open("/etc/utmp", O_RDONLY);
	struct utmp u;
	if (fd < 0)
		return;
	while (non < NLOG && read(fd, &u, sizeof u) == sizeof u)
		if (u.name[0] && u.line[0]) {
			on[non] = u;
			on[non].name[7] = on[non].line[7] = 0;
			non++;
		}
	close(fd);
}

static int loggedon(const char *user, const char *line)
{
	int i;
	for (i = 0; i < non; i++)
		if (!strncmp(on[i].name, user, 8) && !strncmp(on[i].line, line, 8))
			return 1;
	return 0;
}

static void wander(struct pet *p)
{
	struct user u;
	char b[400], s[120];
	int i, pick = -1, n = 0;

	if (p->with[0]) {		/* stays a few minutes, then goes */
		if (!loggedon(p->with, p->line)) {
			p->with[0] = 0;
		} else if (now - p->since > 120 + (u32)rnd(240) || (p->flags & F_ASLEEP)) {
			sprintf(b, "\r\n%s %s %s away%s.\r\n", cap(p->name), face(p), kinds[p->kind].moves,
				p->flags & F_ASLEEP ? " to find somewhere to sleep" : "");
			tell(p->line, b);
			p->with[0] = 0;
			p->since = now;
		}
		return;
	}
	if (p->flags & (F_ASLEEP | F_LOST) || stage(p) == EGG || now - p->since < 120 || rnd(4))
		return;
	for (i = 0; i < non; i++) {	/* someone who welcomes them, not visited lately */
		getuser(on[i].name, &u);
		if (!u.welcome || now - u.visited < 600)
			continue;
		if (p->note[0] && p->to[0] && !strcmp(p->to, on[i].name)) {
			pick = i;	/* the one its note is for */
			break;
		}
		if (!rnd(++n))
			pick = i;
	}
	if (pick < 0)
		return;
	getuser(on[pick].name, &u);
	u.visited = now;
	putuser(on[pick].name, &u);
	strcpy(p->with, on[pick].name);
	strcpy(p->line, on[pick].line);
	p->since = now;
	say(p, s);
	sprintf(b, "\r\n*** %s the %s %s %s onto your terminal.  %s says: \"%s\"\r\n", cap(p->name),
		kinds[p->kind].name, face(p), kinds[p->kind].moves, cap(p->name), s);
	if (deliver(p, p->with, s))
		strcat(b, s);
	if (p->hunger >= 70)
		sprintf(b + strlen(b), "%s looks at you hopefully.  (pet feed %s)\r\n", cap(p->name), p->name);
	tell(p->line, b);
	sprintf(s, "visited %s", p->with);
	diary(p, s);
}

static void tick(void)
{
	char n[NPET][NAMELEN + 1], dev[16];
	struct pet p;
	int i, c, fd;

	if (getuid())
		die("pet tick is for cron, as root");
	opendb(0);
	if (!db) {
		closedb();
		return;		/* no pets yet */
	}
	logins();
	c = names(n, NPET);
	for (i = 0; i < c; i++)
		if (getpet(n[i], &p)) {
			wander(&p);
			putpet(&p);
		}
	closedb();
	if (!nmsg || setuid(0) < 0)	/* root again, for the terminals */
		return;
	for (i = 0; i < nmsg; i++) {
		sprintf(dev, "/dev/%s", msgs[i].line);
		if ((fd = open(dev, O_WRONLY | O_NONBLOCK)) >= 0) {
			write(fd, msgs[i].text, strlen(msgs[i].text));
			close(fd);
		}
	}
}

static void usage(void)
{
	printf("pet                       who is about\n"
	       "pet adopt name [kind]     an egg: blorb snerk quill mossle\n"
	       "pet look name             a good look at it\n"
	       "pet feed name [food]      crumb berry soup cake\n"
	       "pet play name, pet pat name\n"
	       "pet teach name word       a word for it to say\n"
	       "pet note name [-to user] text   it carries it to someone\n"
	       "pet call name             it comes to you\n"
	       "pet welcome, pet shoo     let pets visit your terminal, or not\n"
	       "pet release name          let yours go\n");
}

int main(int argc, char **argv)
{
	struct passwd pw;
	struct pet p;
	struct user u;
	const char *cmd = argc > 1 ? argv[1] : "";

	now = time(0);
	srand((unsigned)now ^ (unsigned)getpid());
	if (!getpwuid(getuid(), &pw))
		die("who are you?");
	clean(me, pw.name, 8);

	if (!strcmp(cmd, "tick")) {
		tick();
		return 0;
	}
	if (!strcmp(cmd, "help") || !strcmp(cmd, "-h")) {
		usage();
		return 0;
	}
	opendb(!strcmp(cmd, "adopt") || !strcmp(cmd, "welcome") || !strcmp(cmd, "shoo"));
	if (!*cmd)
		list();
	else if (!strcmp(cmd, "adopt"))
		adopt(argv[2], argc > 3 ? argv[3] : 0);
	else if (!strcmp(cmd, "welcome") || !strcmp(cmd, "shoo")) {
		getuser(me, &u);
		u.welcome = cmd[0] == 'w';
		putuser(me, &u);
		printf(u.welcome ? "The pets may visit your terminal now (pet shoo to stop them).\n" :
				   "The pets will leave your terminal alone.\n");
	} else if (!db)
		die("no pets yet: pet adopt name");
	else {
		need(argc > 2 ? argv[2] : 0, &p);
		if (!strcmp(cmd, "look"))
			look(&p);
		else if (!strcmp(cmd, "feed"))
			feed(&p, argc > 3 ? argv[3] : 0);
		else if (!strcmp(cmd, "play"))
			play(&p);
		else if (!strcmp(cmd, "pat"))
			pat(&p);
		else if (!strcmp(cmd, "teach"))
			teach(&p, argc > 3 ? argv[3] : 0);
		else if (!strcmp(cmd, "note"))
			note(&p, argc - 3, argv + 3);
		else if (!strcmp(cmd, "call"))
			call(&p);
		else if (!strcmp(cmd, "release")) {
			release(&p);
			closedb();
			return 0;
		} else {
			usage();
			closedb();
			return 1;
		}
		putpet(&p);
	}
	closedb();
	return 0;
}
