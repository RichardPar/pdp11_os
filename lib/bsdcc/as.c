/* as: a PDP-11 assembler for the Unix syntax that c1 writes, producing the
 * a.out objects of our cross tools (2.11BSD layout).
 *
 *	as [-o file.o] file.s
 *
 * Numbers are octal unless they end in "."; "/" starts a comment.  The jXX
 * and jbr jumps become branches where they reach.  Names starting with "~"
 * (debugger symbols) are ignored.  Numeric labels (1:, 1f, 1b) are supported.
 *
 * Portable C, so it can also be built and tested on the build machine. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef unsigned short uw;

enum { UNDEF, ABS, TEXT, DATA, BSS, EXT = 8 };

struct sym {
	struct sym *next, *order;
	uw value, comm;
	char sec, global, used;
	int index;		/* in the output symbol table */
	char name[1];
};

struct val { uw v; int sec; struct sym *ext; };

#define NHASH 64
#define NJUMP 3000
static struct sym *hash[NHASH], *first, **last = &first;
static char jlong[NJUMP];
static int njump, pass, final, changed, lineno, errors;
static int sec;
static uw dot[5], size[5], base[5];
static unsigned char *image[5], *reloc[5];
static const char *p, *infile;
static int nlab[100];		/* numeric labels seen so far, by number */

/* the name behind numeric label n, its k-th definition; it never reaches the symbol table */
static char *numname(int n, int k)
{
	static char buf[24];
	sprintf(buf, "%d$%d", n, k);
	return buf;
}

static void err(const char *s)
{
	fprintf(stderr, "%s:%d: %s\n", infile, lineno, s);
	errors++;
}

static void *get(unsigned n)
{
	void *v = calloc(1, n ? n : 1);
	if (!v) {
		fprintf(stderr, "as: out of memory\n");
		exit(1);
	}
	return v;
}

static struct sym *lookup(const char *name, int len)
{
	unsigned h = 0;
	int i;
	struct sym *s;

	for (i = 0; i < len; i++)
		h = h * 31 + (unsigned char)name[i];
	for (s = hash[h % NHASH]; s; s = s->next)
		if (!strncmp(s->name, name, len) && !s->name[len])
			return s;
	s = get(sizeof *s + len);
	memcpy(s->name, name, len);
	s->next = hash[h % NHASH];
	hash[h % NHASH] = s;
	*last = s;
	last = &s->order;
	return s;
}

static int isname(int c)
{
	return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_' || c == '.' || c == '~';
}
static int isdig(int c) { return c >= '0' && c <= '9'; }
static void space(void) { while (*p == ' ' || *p == '\t' || *p == '\r') p++; }
static int eat(int c)
{
	space();
	if (*p != c)
		return 0;
	p++;
	return 1;
}
static int namelen(const char *s)
{
	int n = 0;
	if (isname(*s))
		while (isname(s[n]) || isdig(s[n]))
			n++;
	return n;
}

/* ---------- expressions ---------- */

static int escape(void)
{
	int c = *p ? *p++ : 0;
	if (c != '\\')
		return c;
	c = *p ? *p++ : 0;
	switch (c) {
	case 'n': return '\n';
	case 't': return '\t';
	case 'r': return '\r';
	case 'e': return 4;
	case '0': return 0;
	case 'p': return 033;
	}
	return c;
}

static struct val term(void)
{
	struct val r;
	int n;

	r.v = 0;
	r.sec = ABS;
	r.ext = 0;
	space();
	if (isdig(*p)) {
		const char *q = p;
		int radix;
		while (isdig(*q))
			q++;
		if ((*q == 'f' || *q == 'b') && !isname(q[1]) && !isdig(q[1])) {
			int num = atoi(p);	/* 1f: the next 1:, 1b: the last one */
			char *nm;
			struct sym *s;
			if (num >= 100)
				err("numeric label too big");
			nm = numname(num % 100, nlab[num % 100] + (*q == 'f'));
			s = lookup(nm, strlen(nm));
			s->used = 1;
			if (s->sec == UNDEF) {
				r.sec = EXT;
				r.ext = s;
			} else {
				r.v = s->value;
				r.sec = s->sec;
			}
			p = q + 1;
			return r;
		}
		radix = *q == '.' ? 10 : 8;
		while (isdig(*p))
			r.v = r.v * radix + (*p++ - '0');
		if (radix == 10)
			p++;
	} else if (*p == '\'') {
		p++;
		r.v = escape();
	} else if (*p == '"') {
		p++;
		r.v = escape();
		r.v |= escape() << 8;
	} else if (*p == '+') {	/* c1 writes +2(r0) */
		p++;
		r = term();
	} else if (*p == '-') {
		p++;
		r = term();
		if (r.sec != ABS)
			err("cannot negate an address");
		r.v = -r.v;
	} else if (*p == '!') {		/* the old assembler's ones complement */
		p++;
		r = term();
		r.v = ~r.v;
	} else if (*p == '[') {
		struct val expr(void);
		p++;
		r = expr();
		if (!eat(']'))
			err("missing ]");
	} else if ((n = namelen(p)) != 0) {
		if (n == 1 && *p == '.') {
			r.v = dot[sec];
			r.sec = sec;
		} else {
			struct sym *s = lookup(p, n);
			s->used = 1;
			if (s->sec == UNDEF) {
				r.sec = EXT;
				r.ext = s;
			} else {
				r.v = s->value;
				r.sec = s->sec;
			}
		}
		p += n;
	} else
		err("syntax error in expression");
	return r;
}

struct val expr(void)
{
	struct val a = term(), b;

	for (;;) {
		int op;
		space();
		op = *p;
		if (op != '+' && op != '-' && op != '&' && op != '|')
			return a;
		p++;
		b = term();
		if (op == '+') {
			if (a.sec == ABS) {
				a.sec = b.sec;
				a.ext = b.ext;
			} else if (b.sec != ABS && final)
				err("cannot add two addresses");
			a.v += b.v;
		} else if (op == '-') {
			if (b.sec != ABS) {
				if (a.sec != b.sec || a.sec == EXT) {
					if (final)
						err("cannot subtract these addresses");
				}
				a.sec = ABS;
				a.ext = 0;
			}
			a.v -= b.v;
		} else {
			a.v = op == '&' ? a.v & b.v : a.v | b.v;
		}
	}
}

/* ---------- output ---------- */

static void byte(int b)
{
	if (final && sec != BSS)
		image[sec][dot[sec]] = b;
	else if (final && b)
		err("data in bss");
	dot[sec]++;
}

static void word(uw w)
{
	if (dot[sec] & 1)
		err("word at odd address");
	byte(w & 0377);
	byte(w >> 8);
}

/* a word holding an expression, relocated; pcrel: relative to the next word */
static void ref(struct val v, int pcrel)
{
	uw x = v.v, r = 0;

	if (v.sec == EXT) {
		r = 010;
		if (final)
			r |= v.ext->index << 4;
	} else if (v.sec != ABS) {
		x += base[v.sec];
		r = (v.sec - TEXT + 1) << 1;
	}
	if (pcrel) {
		x -= base[sec] + dot[sec] + 2;
		if (v.sec == sec)
			r = 0;		/* moves with us */
		else
			r |= 1;
	}
	if (final && sec != BSS) {
		reloc[sec][dot[sec]] = r & 0377;
		reloc[sec][dot[sec] + 1] = r >> 8;
	}
	word(x);
}

/* ---------- operands ---------- */

static int reg(void)
{
	static const char *names[] = { "r0", "r1", "r2", "r3", "r4", "r5", "sp", "pc",
		"fr0", "fr1", "fr2", "fr3" };
	int n, i;

	space();
	n = namelen(p);
	for (i = 0; i < 12; i++)
		if ((int)strlen(names[i]) == n && !strncmp(p, names[i], n)) {
			p += n;
			return i < 8 ? i : i - 8;
		}
	return -1;
}

struct operand { int mode, extra, pcrel; struct val v; };

static int needreg(void)
{
	int r = reg();
	if (r < 0) {
		err("register expected");
		r = 0;
	}
	return r;
}

static struct operand operand(void)
{
	struct operand o;
	int deferred, r;

	memset(&o, 0, sizeof o);
	o.v.sec = ABS;
	deferred = eat('*') ? 010 : 0;
	space();
	if (eat('$')) {
		o.mode = 027 | deferred;
		o.extra = 1;
		o.v = expr();
		return o;
	}
	if (p[0] == '-' && p[1] == '(') {
		p += 2;
		o.mode = 040 | deferred | needreg();
		if (!eat(')'))
			err("missing )");
		return o;
	}
	if (eat('(')) {
		r = needreg();
		if (!eat(')'))
			err("missing )");
		if (eat('+'))
			o.mode = 020 | deferred | r;
		else if (deferred) {		/* *(r) is @0(r) */
			o.mode = 070 | r;
			o.extra = 1;
		} else
			o.mode = 010 | r;
		return o;
	}
	if ((r = reg()) >= 0) {
		o.mode = (deferred ? 010 : 0) | r;
		return o;
	}
	o.v = expr();
	o.extra = 1;
	if (eat('(')) {
		o.mode = 060 | deferred | needreg();
		if (!eat(')'))
			err("missing )");
	} else {
		o.mode = 067 | deferred;
		o.pcrel = 1;
	}
	return o;
}

static void extra(struct operand *o)
{
	if (o->extra)
		ref(o->v, o->pcrel);
}

static void comma(void)
{
	if (!eat(','))
		err("missing ,");
}

/* ---------- instructions ---------- */

enum { NONE, DOUBLE, SINGLE, BRANCH, JUMP, REGDST, SRCREG, RTS, SOB, TRAP,
	FSRCREG, FMOVF, REGFDST };

static const struct op { char name[6]; char kind; uw code; } ops[] = {
	{"mov", DOUBLE, 010000}, {"movb", DOUBLE, 0110000}, {"cmp", DOUBLE, 020000},
	{"cmpb", DOUBLE, 0120000}, {"bit", DOUBLE, 030000}, {"bitb", DOUBLE, 0130000},
	{"bic", DOUBLE, 040000}, {"bicb", DOUBLE, 0140000}, {"bis", DOUBLE, 050000},
	{"bisb", DOUBLE, 0150000}, {"add", DOUBLE, 060000}, {"sub", DOUBLE, 0160000},

	{"jmp", SINGLE, 0100}, {"swab", SINGLE, 0300},
	{"clr", SINGLE, 05000}, {"com", SINGLE, 05100}, {"inc", SINGLE, 05200},
	{"dec", SINGLE, 05300}, {"neg", SINGLE, 05400}, {"adc", SINGLE, 05500},
	{"sbc", SINGLE, 05600}, {"tst", SINGLE, 05700}, {"ror", SINGLE, 06000},
	{"rol", SINGLE, 06100}, {"asr", SINGLE, 06200}, {"asl", SINGLE, 06300},
	{"clrb", SINGLE, 0105000}, {"comb", SINGLE, 0105100}, {"incb", SINGLE, 0105200},
	{"decb", SINGLE, 0105300}, {"negb", SINGLE, 0105400}, {"adcb", SINGLE, 0105500},
	{"sbcb", SINGLE, 0105600}, {"tstb", SINGLE, 0105700}, {"rorb", SINGLE, 0106000},
	{"rolb", SINGLE, 0106100}, {"asrb", SINGLE, 0106200}, {"aslb", SINGLE, 0106300},
	{"mfpi", SINGLE, 06500}, {"mtpi", SINGLE, 06600}, {"sxt", SINGLE, 06700},
	{"mfpd", SINGLE, 0106500}, {"mtpd", SINGLE, 0106600},
	{"ldfps", SINGLE, 0170100}, {"stfps", SINGLE, 0170200},

	{"br", BRANCH, 0400}, {"bne", BRANCH, 01000}, {"beq", BRANCH, 01400},
	{"bge", BRANCH, 02000}, {"blt", BRANCH, 02400}, {"bgt", BRANCH, 03000},
	{"ble", BRANCH, 03400}, {"bpl", BRANCH, 0100000}, {"bmi", BRANCH, 0100400},
	{"bhi", BRANCH, 0101000}, {"blos", BRANCH, 0101400}, {"bvc", BRANCH, 0102000},
	{"bvs", BRANCH, 0102400}, {"bcc", BRANCH, 0103000}, {"bhis", BRANCH, 0103000},
	{"bec", BRANCH, 0103000}, {"bcs", BRANCH, 0103400}, {"blo", BRANCH, 0103400},
	{"bes", BRANCH, 0103400},

	{"jbr", JUMP, 0400}, {"jne", JUMP, 01000}, {"jeq", JUMP, 01400},
	{"jge", JUMP, 02000}, {"jlt", JUMP, 02400}, {"jgt", JUMP, 03000},
	{"jle", JUMP, 03400}, {"jpl", JUMP, 0100000}, {"jmi", JUMP, 0100400},
	{"jhi", JUMP, 0101000}, {"jlos", JUMP, 0101400}, {"jvc", JUMP, 0102000},
	{"jvs", JUMP, 0102400}, {"jhis", JUMP, 0103000}, {"jec", JUMP, 0103000},
	{"jcc", JUMP, 0103000}, {"jlo", JUMP, 0103400}, {"jcs", JUMP, 0103400},
	{"jes", JUMP, 0103400},

	{"jsr", REGDST, 04000}, {"xor", REGDST, 074000},
	{"mul", SRCREG, 070000}, {"div", SRCREG, 071000}, {"ash", SRCREG, 072000},
	{"ashc", SRCREG, 073000},
	{"rts", RTS, 0200}, {"sob", SOB, 077000},
	{"emt", TRAP, 0104000}, {"trap", TRAP, 0104400}, {"sys", TRAP, 0104400},

	{"halt", NONE, 0}, {"wait", NONE, 1}, {"rti", NONE, 2}, {"bpt", NONE, 3},
	{"iot", NONE, 4}, {"reset", NONE, 5}, {"rtt", NONE, 6}, {"nop", NONE, 0240},
	{"clc", NONE, 0241}, {"clv", NONE, 0242}, {"clz", NONE, 0244},
	{"cln", NONE, 0250}, {"sec", NONE, 0261}, {"sev", NONE, 0262},
	{"sez", NONE, 0264}, {"sen", NONE, 0270}, {"ccc", NONE, 0257},
	{"scc", NONE, 0277},

	{"cfcc", NONE, 0170000}, {"setf", NONE, 0170001}, {"seti", NONE, 0170002},
	{"setd", NONE, 0170011}, {"setl", NONE, 0170012},
	{"clrf", SINGLE, 0170400}, {"tstf", SINGLE, 0170500}, {"absf", SINGLE, 0170600},
	{"negf", SINGLE, 0170700},
	{"movf", FMOVF, 0}, {"mulf", FSRCREG, 0171000}, {"modf", FSRCREG, 0171400},
	{"addf", FSRCREG, 0172000}, {"subf", FSRCREG, 0173000},
	{"cmpf", FSRCREG, 0173400}, {"divf", FSRCREG, 0174400},
	{"movif", FSRCREG, 0177000}, {"movof", FSRCREG, 0177400},
	{"movfi", REGFDST, 0175400}, {"movei", REGFDST, 0175000}, {"movfo", REGFDST, 0176000},
};

static void instruction(const struct op *op)
{
	struct operand a, b;
	struct val v;
	int r, off;

	switch (op->kind) {
	case NONE:
		word(op->code);
		break;
	case DOUBLE:
		a = operand();
		comma();
		b = operand();
		word(op->code | a.mode << 6 | b.mode);
		extra(&a);
		extra(&b);
		break;
	case SINGLE:
		a = operand();
		word(op->code | a.mode);
		extra(&a);
		break;
	case BRANCH:
	case SOB:
		r = 0;
		if (op->kind == SOB) {
			r = needreg();
			comma();
		}
		v = expr();
		off = (short)(v.v - (dot[sec] + 2)) / 2;
		if (op->kind == SOB)
			off = -off;
		if (final && (v.sec != sec ||
		    (op->kind == SOB ? off < 0 || off > 63 : off < -128 || off > 127)))
			err("branch out of range");
		word(op->code | r << 6 | (off & (op->kind == SOB ? 077 : 0377)));
		break;
	case JUMP:
		v = expr();
		if (njump >= NJUMP) {
			err("too many jumps");
			break;
		}
		off = (short)(v.v - (dot[sec] + 2)) / 2;
		/* a jump only ever grows, so the passes settle */
		if (pass && !jlong[njump] &&
		    (v.sec != sec || off < -128 || off > 127)) {
			jlong[njump] = 1;
			changed = 1;
		}
		if (!jlong[njump])
			word(op->code | (off & 0377));
		else {
			if (op->code != 0400)	/* inverse branch over a jmp */
				word((op->code ^ 0400) | 2);
			word(0167);
			ref(v, 1);
		}
		njump++;
		break;
	case REGDST:
		r = needreg();
		comma();
		a = operand();
		word(op->code | r << 6 | a.mode);
		extra(&a);
		break;
	case SRCREG:
	case FSRCREG:
		a = operand();
		comma();
		r = needreg();
		word(op->code | r << 6 | a.mode);
		extra(&a);
		break;
	case REGFDST:
		r = needreg();
		comma();
		a = operand();
		word(op->code | r << 6 | a.mode);
		extra(&a);
		break;
	case FMOVF:
		a = operand();
		comma();
		b = operand();
		if (b.mode < 4)			/* to a register: load */
			word(0172400 | b.mode << 6 | a.mode);
		else if (a.mode < 4)
			word(0174000 | a.mode << 6 | b.mode);
		else
			err("movf needs a floating register");
		extra(&a);
		extra(&b);
		break;
	case RTS:
		word(op->code | needreg());
		break;
	case TRAP:
		space();
		v.v = 0;
		if (*p && *p != ';' && *p != '/' && *p != '\n')
			v = expr();
		word(op->code | (v.v & 0377));
		break;
	}
}

/* ---------- statements ---------- */

static void define(struct sym *s, int where, uw value)
{
	if (s->sec != UNDEF && pass == 0)
		err("symbol defined twice");
	if (s->value != value || s->sec != where) {
		if (final)
			err("phase error");
		changed = 1;
	}
	s->sec = where;
	s->value = value;
}

static void directive(const char *name, int n)
{
	struct val v;

	if (n == 5 && !strncmp(name, ".text", 5))
		sec = TEXT;
	else if (n == 5 && !strncmp(name, ".data", 5))
		sec = DATA;
	else if (n == 4 && !strncmp(name, ".bss", 4))
		sec = BSS;
	else if (n == 5 && !strncmp(name, ".even", 5)) {
		if (dot[sec] & 1)
			byte(0);
	} else if (n == 5 && !strncmp(name, ".byte", 5)) {
		do {
			v = expr();
			if (v.sec != ABS)
				err("a byte cannot hold an address");
			byte(v.v & 0377);
		} while (eat(','));
	} else if (n == 6 && !strncmp(name, ".globl", 6)) {
		space();
		while ((n = namelen(p)) != 0) {
			lookup(p, n)->global = 1;
			p += n;
			eat(',');
			space();
		}
	} else if (n == 5 && !strncmp(name, ".comm", 5)) {
		struct sym *s;
		space();
		if (!(n = namelen(p))) {
			err(".comm needs a name");
			return;
		}
		s = lookup(p, n);
		p += n;
		comma();
		v = expr();
		s->global = 1;
		if (v.v > s->comm)
			s->comm = v.v;
	} else
		err("unknown directive");
}

static void statement(void)
{
	int n, i;
	const char *name;

	for (;;) {
		space();
		if (*p == '<') {		/* <string> */
			p++;
			while (*p && *p != '>' && *p != '\n')
				byte(escape());
			if (!eat('>'))
				err("missing >");
			return;
		}
		n = namelen(p);
		if (!n && isdig(*p)) {		/* a numeric label? */
			const char *q = p;
			while (isdig(*q))
				q++;
			if (*q == ':') {
				int num = atoi(p);
				char *nm;
				if (num >= 100)
					err("numeric label too big");
				nm = numname(num % 100, ++nlab[num % 100]);
				define(lookup(nm, strlen(nm)), sec, dot[sec]);
				p = q + 1;
				continue;
			}
		}
		if (!n)
			break;
		name = p;
		p += n;
		space();
		if (*p == ':') {
			p++;
			if (*name != '~') {
				struct sym *s = lookup(name, n);
				define(s, sec, dot[sec]);
			}
			continue;
		}
		if (*p == '=') {
			struct val v;
			p++;
			if (*name == '~') {	/* a debugger's: ~i=r4 */
				while (*p && *p != ';' && *p != '/' && *p != '\n')
					p++;
				return;
			}
			v = expr();
			if (n == 1 && *name == '.') {
				if (v.sec != sec || v.v < dot[sec])
					err("bad .=");
				else
					while (dot[sec] < v.v)
						byte(0);
			} else {
				struct sym *s = lookup(name, n);
				if (v.sec == EXT) {
					if (final)
						err("undefined value");
				} else {
					s->sec = v.sec;
					s->value = v.v;
				}
			}
			return;
		}
		if (*name == '.' && n > 1) {
			directive(name, n);
			return;
		}
		for (i = 0; i < (int)(sizeof ops / sizeof ops[0]); i++)
			if (n < 6 && !strncmp(ops[i].name, name, n) && !ops[i].name[n]) {
				instruction(&ops[i]);
				return;
			}
		p = name;
		break;
	}
	/* a bare expression is a word */
	if (*p && *p != ';' && *p != '/' && *p != '\n')
		do
			ref(expr(), 0);
		while (eat(','));
}

static void assemble(FILE *f)
{
	static char line[512];

	rewind(f);
	sec = TEXT;
	memset(dot, 0, sizeof dot);
	memset(nlab, 0, sizeof nlab);
	njump = 0;
	lineno = 0;
	while (fgets(line, sizeof line, f)) {
		lineno++;
		if (!strchr(line, '\n') && !feof(f))
			err("line too long");
		p = line;
		for (;;) {
			statement();
			space();
			if (*p == ';') {
				p++;
				continue;
			}
			if (*p && *p != '\n' && *p != '/')
				err("syntax error");
			break;
		}
		if (errors > 10)
			exit(1);
	}
}

static void put16(FILE *f, unsigned v)
{
	putc(v & 0377, f);
	putc(v >> 8 & 0377, f);
}

static void output(const char *name)
{
	FILE *f = fopen(name, "w");
	struct sym *s;
	unsigned nsym = 0;
	long strsize = 4;
	int i;

	if (!f) {
		fprintf(stderr, "as: cannot create %s\n", name);
		exit(1);
	}
	for (s = first; s; s = s->order)
		if (s->index >= 0)
			nsym++;
	put16(f, 0407);
	put16(f, size[TEXT]);
	put16(f, size[DATA]);
	put16(f, size[BSS]);
	put16(f, nsym * 8);
	put16(f, 0);
	put16(f, 0);
	put16(f, 0);
	for (i = TEXT; i <= DATA; i++)
		fwrite(image[i], 1, size[i], f);
	for (i = TEXT; i <= DATA; i++)
		fwrite(reloc[i], 1, size[i], f);
	for (s = first; s; s = s->order) {
		if (s->index < 0)
			continue;
		put16(f, strsize >> 16);	/* a PDP-11 long */
		put16(f, (unsigned)(strsize & 0177777));
		strsize += strlen(s->name) + 1;
		if (s->sec == UNDEF) {
			putc(040, f);
			putc(0, f);
			put16(f, s->comm);
		} else {
			putc(s->sec | 040, f);
			putc(0, f);
			put16(f, base[(int)s->sec] + s->value);
		}
	}
	put16(f, strsize >> 16);
	put16(f, (unsigned)(strsize & 0177777));
	for (s = first; s; s = s->order)
		if (s->index >= 0)
			fwrite(s->name, 1, strlen(s->name) + 1, f);
	if (ferror(f) | fclose(f)) {
		fprintf(stderr, "as: write error on %s\n", name);
		remove(name);
		exit(1);
	}
}

int main(int argc, char **argv)
{
	const char *out = "a.out";
	FILE *f;
	struct sym *s;
	int i, n = 0;

	for (i = 1; i < argc; i++)
		if (!strcmp(argv[i], "-o") && i + 1 < argc)
			out = argv[++i];
		else if (argv[i][0] != '-' && !infile)
			infile = argv[i];
		else
			infile = 0, i = argc;
	if (!infile) {
		fprintf(stderr, "usage: as [-o file.o] file.s\n");
		return 1;
	}
	if (!(f = fopen(infile, "r"))) {
		fprintf(stderr, "as: cannot open %s\n", infile);
		return 1;
	}
	/* until jumps and labels stop moving */
	do {
		changed = 0;
		assemble(f);
		pass++;
	} while ((changed || pass < 2) && !errors && pass < 50);
	for (i = TEXT; i <= BSS; i++)
		size[i] = (dot[i] + 1) & ~1;
	base[TEXT] = 0;
	base[DATA] = size[TEXT];
	base[BSS] = size[TEXT] + size[DATA];
	for (i = TEXT; i <= DATA; i++) {
		image[i] = get(size[i]);
		reloc[i] = get(size[i]);
	}
	/* globals, and whatever is used but not defined, go in the table */
	for (s = first; s; s = s->order)
		s->index = s->global || (s->used && s->sec == UNDEF) ? n++ : -1;
	final = 1;
	if (!errors)
		assemble(f);
	fclose(f);
	if (errors)
		return 1;
	output(out);
	return 0;
}
