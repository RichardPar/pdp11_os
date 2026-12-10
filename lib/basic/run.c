/* The stack machine. */
#include "basic.h"

#define STACK 48
#define FIELDS 12
#define FRAMES 12
#define LOOPS 32
static struct value stack[STACK];
static int sp;
static int returns[64];
static int nreturns;
/* a DEF FN being evaluated: where to go back to, and its parameters' old values */
static struct {
	int pc, fn, stmt, returns, loops, chan;
	unsigned line;
	union cell old[MAXPARAMS], result;
} frame[FRAMES];
static struct { int var, limit, step, body; } loop[LOOPS];	/* FOR ... NEXT */
static int nloops;
static int nframes;

static struct {
	FILE *f;
	int column, writing;		/* 2: records */
	char *rec;
	unsigned size, nfields, filled;
	long next;			/* record, from 1 */
	struct { int var; unsigned elem, width; } field[FIELDS];
} chan[CHANNELS + 1];
static int cur;			/* 0: the terminal */
int column;
static char *inbuf;
static size_t insize;
static char *inp;		/* the rest of the input line */
static int nextdata;
static int onerror, inhandler, stmtpc, errstmt;
static int fieldchan;
static int contpc;
static int pc;
volatile int interrupted;
int errcode;
unsigned errline;
static unsigned curline;

struct str *mkstr(const char *p, unsigned n)
{
	struct str *s = n < 8192 ? malloc(sizeof *s + n + 1) : 0;
	if (!s)
		fail(11, n < 8192 ? "Maximum memory exceeded" : "String too long");
	s->len = n;
	if (p)
		memcpy(s->s, p, n);
	s->s[n] = 0;
	return s;
}

static void drop(struct value *v)
{
	if (v->t == T_STR)
		free(v->u.s);
}

/* leave the innermost DEF FN: give back its parameters and result */
static void leave(void)
{
	struct fn *f = &fns[frame[--nframes].fn];
	int i;
	for (i = 0; i <= f->nparams; i++) {
		struct var *v;
		if (i == f->nparams && f->result < 0)
			break;
		v = &vars[i == f->nparams ? f->result : f->params[i]];
		if (v->type == T_STR)
			free(v->v.s);
		v->v = i == f->nparams ? frame[nframes].result : frame[nframes].old[i];
	}
	nreturns = frame[nframes].returns;
	nloops = frame[nframes].loops;
}

static void unwind(void)
{
	while (sp)
		drop(&stack[--sp]);
	while (nframes)
		leave();
}

static struct value *push(int t)
{
	if (sp == STACK)
		fail(11, "Expression too complicated");
	stack[sp].t = t;
	return &stack[sp++];
}
static void pushnum(num n) { push(T_NUM)->u.n = n; }
static void pushint(int i) { push(T_INT)->u.i = i; }
static void pushstr(struct str *s) { push(T_STR)->u.s = s; }
static struct value *pop(void) { return &stack[--sp]; }
num popnum(void) { return pop()->u.n; }
int popint(void) { return pop()->u.i; }

static int toint(num n)
{
	long v = n_fix(n);
	if (v < -32768L || v > 32767)
		fail(51, "Integer error");
	return v;
}
static void checked(long v)
{
	if (v < -32768L || v > 32767)
		fail(51, "Integer error");
	pushint(v);
}

/* ---- variables ---- */
static void clearvar(struct var *v)
{
	unsigned i, n;
	if (v->a) {
		n = (v->d1 + 1) * (v->d2 + 1);
		if (v->type == T_STR)
			for (i = 0; i < n; i++)
				free(v->a[i].s);
		free(v->a);
		v->a = 0;
	}
	if (!v->array && v->type == T_STR)
		free(v->v.s);
	memset(&v->v, 0, sizeof v->v);
}

void dim(struct var *v, long d1, long d2)
{
	long n = (d1 + 1) * (d2 + 1);
	if (d1 < 0 || d2 < 0 || n > 8000)
		fail(55, "Subscript out of range");
	clearvar(v);
	v->a = calloc(n, sizeof *v->a);
	if (!v->a)
		fail(11, "Maximum memory exceeded");
	v->d1 = d1;
	v->d2 = d2;
}

static union cell *element(struct var *v, int nsub)
{
	int j = nsub == 2 ? popint() : 0, i = popint();
	if (!v->a)
		dim(v, 10, nsub == 2 ? 10 : 0);
	if (i < 0 || (unsigned)i > v->d1 || j < 0 || (unsigned)j > v->d2 || (nsub == 2) != (v->d2 != 0))
		fail(55, "Subscript out of range");
	return &v->a[(unsigned)i * (v->d2 + 1) + j];
}

static void load(int type, const union cell *c)
{
	if (type == T_STR)
		pushstr(c->s ? mkstr(c->s->s, c->s->len) : mkstr("", 0));
	else
		push(type)->u = *c;
}

static void put(int type, union cell *c, struct value *v)
{
	if (type == T_STR)
		free(c->s);
	*c = v->u;		/* the string changes owner */
}

/* ---- output ---- */
static FILE *out(void)
{
	if (!cur)
		return stdout;
	if (!chan[cur].writing)
		fail(9, "File is not open for output");
	return chan[cur].f;
}
static int *col(void) { return cur ? &chan[cur].column : &column; }

static void emit(const char *s, unsigned n)
{
	FILE *f = out();
	for (; n; n--, s++) {
		putc(*s, f);
		*col() = *s == '\n' ? 0 : *col() + 1;
	}
}

static struct str *numtext(num n)
{
	char b[24];
	n_format(n, b);
	return mkstr(b, strlen(b));
}

static void print(struct value *v)
{
	char b[24], *p = b;
	if (v->t == T_STR) {
		emit(v->u.s->s, v->u.s->len);
		return;
	}
	if (v->t == T_INT)
		sprintf(b + 1, "%d", v->u.i);
	else
		n_format(v->u.n, b + 1);
	if (b[1] == '-')
		p++;
	else
		b[0] = ' ';
	strcat(p, " ");
	emit(p, strlen(p));
}

/* ---- input ---- */
static void readline(void)
{
	FILE *f = cur ? chan[cur].f : stdin;
	ssize_t n;

	if (cur && chan[cur].writing)
		fail(9, "File is not open for input");
	fflush(stdout);
	n = getline(&inbuf, &insize, f);
	if (n < 0) {
		clearerr(f);
		if (interrupted)
			fail(28, "Stop");
		fail(11, "End of file on device");
	}
	if (n && inbuf[n - 1] == '\n')
		inbuf[n - 1] = 0;
	if (!cur)
		column = 0;
	inp = inbuf;
}

/* the next comma-separated item of p; quotes keep commas */
static struct str *field(char **pp)
{
	char *p = *pp, *e, q;
	struct str *s;

	while (*p == ' ' || *p == '\t')
		p++;
	if (*p == '"' || *p == '\'') {
		q = *p++;
		for (e = p; *e && *e != q; e++)
			;
		s = mkstr(p, e - p);
		if (*e)
			e++;
		while (*e && *e != ',')
			e++;
	} else {
		for (e = p; *e && *e != ','; e++)
			;
		*pp = e;
		while (e > p && (e[-1] == ' ' || e[-1] == '\t'))
			e--;
		s = mkstr(p, e - p);
		e = *pp;
	}
	*pp = *e ? e + 1 : 0;
	return s;
}

static int parsenum(const char *s, num *out)
{
	int neg = 0, n;
	while (*s == ' ')
		s++;
	if (*s == '-' || *s == '+')
		neg = *s++ == '-';
	n = n_parse(s, out);
	if (!n)
		return 0;
	for (s += n; *s == ' ' || *s == '%'; s++)
		;
	if (neg)
		*out = n_neg(*out);
	return !*s;
}

/* push s, converted for a variable of this type; frees s */
static void typed(int type, struct str *s, int err, const char *msg)
{
	num n;
	int ok;
	if (type == T_STR) {
		pushstr(s);
		return;
	}
	ok = !s->len || parsenum(s->s, &n);
	if (!s->len)
		n = n_long(0);
	free(s);
	if (!ok)
		fail(err, msg);
	if (type == T_INT)
		pushint(toint(n));
	else
		pushnum(n);
}

/* ---- files ---- */
/* A RSTS/E file name's device and [project,programmer] are not used here */
static const char *unixname(const char *n)
{
	const char *c = strchr(n, ':'), *b;
	if (c && c - n <= 4 && n[0] != '/')
		n = c + 1;
	if (*n == '[' && (b = strchr(n, ']')))
		n = b + 1;
	return n;
}

static void shut(int c)
{
	free(chan[c].rec);
	chan[c].rec = 0;
	chan[c].nfields = 0;
	if (chan[c].f && fclose(chan[c].f) < 0 && chan[c].writing) {
		chan[c].f = 0;
		fail(12, "Device hung or write locked");
	}
	chan[c].f = 0;
}

static int channel(int c)
{
	if (c < 1 || c > CHANNELS)
		fail(46, "Illegal I/O channel");
	return c;
}

/* ---- functions ---- */
/* ERT$: the texts of BASIC-PLUS's error numbers */
static const char *const ertext[] = {
	"", "Bad directory for device", "Illegal file name", "Account or device in use",
	"No room for user on device", "Can't find file or account", "Not a valid device",
	"I/O channel already open", "Device not available", "I/O channel not open",
	"Protection violation", "End of file on device", "Fatal system I/O failure",
	"User data error on device", "Device not ready", "Device hung or write locked",
	"Keyboard wait exhausted", "Name or account now exists", "Too many open files on unit",
	"Illegal SYS() usage", "Disk block is interlocked", "Pack IDs don't match",
	"Disk pack is not mounted", "Disk pack is locked out", "Illegal cluster size",
	"Disk pack is private", "Disk pack needs 'cleaning'", "Fatal disk pack mount error",
	"I/O to detached keyboard", "Programmable ^C trap", "Corrupted file structure",
	"Device not file-structured", "Illegal byte count for I/O", "No buffer space available",
	"Odd address trap", "Reserved instruction trap", "Memory management violation",
	"SP stack overflow", "Disk error during swap", "Memory parity (or ECC) failure",
	"Magtape select error", "Magtape record length error", "Non-res run-time system",
	"Virtual buffer too large", "Virtual array not on disk", "Matrix or array too big",
	"Virtual array not yet created", "Illegal I/O channel", "Line too long",
	"Floating point error or overflow", "Data format error", "Integer error", "Illegal number",
	"Illegal argument in LOG", "Imaginary square roots", "Subscript out of range",
	"Can't invert matrix", "Out of data", "ON statement out of range",
	"Not enough data in record", "Integer overflow, FOR loop", "Division by 0",
	"No run-time system", "FIELD overflows buffer",
};

/* the date and time (UTC) as DATE$(0%) and TIME$(0%) give them */
static struct str *clocktext(int date)
{
	long t = ktime(), d = t / 86400L, secs = t % 86400L, z = d + 719468L, era = z / 146097L;
	long doe = z - era * 146097L, yoe = (doe - doe / 1460 + doe / 36524L - doe / 146096L) / 365;
	long doy = doe - (365 * yoe + yoe / 4 - yoe / 100), mp = (5 * doy + 2) / 153;
	long day = doy - (153 * mp + 2) / 5 + 1, m = mp < 10 ? mp + 3 : mp - 9, y = yoe + era * 400 + (m <= 2);
	char b[16];
	if (date)
		sprintf(b, "%2d-%.3s-%02d", (int)day, "JANFEBMARAPRMAYJUNJULAUGSEPOCTNOVDEC" + (m - 1) * 3, (int)(y % 100));
	else
		sprintf(b, "%2d:%02d %cM", (int)(secs / 3600 % 12 ? secs / 3600 % 12 : 12), (int)(secs / 60 % 60),
			secs < 43200L ? 'A' : 'P');
	return mkstr(b, strlen(b));
}

/* EDIT$'s string: m's bits say what to take out or change */
static struct str *edit(struct str *s, int m)
{
	struct str *r = mkstr(0, s->len);
	unsigned i, k = 0;
	for (i = 0; i < s->len; i++) {
		int c = (unsigned char)s->s[i], w = c == ' ' || c == '\t';
		if (m & 1)
			c &= 127;
		if (((m & 2) && w) || ((m & 4) && (c == '\r' || c == '\n' || c == '\f' || c == 27 || c == 127 || !c)) ||
		    ((m & 8) && !k && w) || ((m & 16) && w && k && r->s[k - 1] == ' '))
			continue;
		if ((m & 16) && w)
			c = ' ';
		if ((m & 32) && c >= 'a' && c <= 'z')
			c -= 32;
		if (m & 64)
			c = c == '[' ? '(' : c == ']' ? ')' : c;
		r->s[k++] = c;
	}
	if (m & 128)
		while (k && (r->s[k - 1] == ' ' || r->s[k - 1] == '\t'))
			k--;
	r->len = k;
	r->s[k] = 0;
	return r;
}

static void function(int f, int nargs)
{
	struct value *a = &stack[sp - nargs];
	num n = nargs && a->t == T_NUM ? a->u.n : n_long(0);
	struct str *s = nargs && a->t == T_STR ? a->u.s : 0, *r;
	long from, len, i;

	switch (f) {
	case F_ABS: n = n_abs(n); break;
	case F_INT: n = n_int(n); break;
	case F_FIX: n = n_trunc(n); break;
	case F_SQR: n = n_sqr(n); break;
	case F_SIN: n = n_sin(n); break;
	case F_COS: n = n_cos(n); break;
	case F_ATN: n = n_atn(n); break;
	case F_EXP: n = n_exp(n); break;
	case F_LOG: n = n_log(n); break;
	case F_LOG10: n = n_log10(n); break;
	case F_RND: n = n_rnd(); break;
	case F_PI: n_parse("3.14159265", &n); break;
	case F_TAN: n = n_div(n_sin(n), n_cos(n)); break;
	case F_DET: n = matdet; break;
	case F_NUM: pushint(matrows); return;
	case F_NUM2: pushint(matcols); return;
	case F_CVTIS:
		i = a->u.i;
		sp--;
		{
			int k = i;
			pushstr(mkstr((char *)&k, 2));
		}
		return;
	case F_CVTFS:
		sp--;
		pushstr(mkstr((char *)&n, 4));
		return;
	case F_CVTSI:
	case F_CVTSF: {
		num v;
		int k = 0;
		memset(&v, 0, sizeof v);
		memcpy(&v, s->s, s->len < 4 ? s->len : 4);
		memcpy(&k, s->s, s->len < 2 ? s->len : 2);
		free(s);
		sp--;
		if (f == F_CVTSI)
			pushint(k);
		else
			pushnum(v);
		return;
	}
	case F_VAL:
		if (!parsenum(s->s, &n))
			fail(52, "Illegal number");
		break;
	case F_SGN: sp -= nargs; pushint(n_sign(n)); return;
	case F_ERR: pushint(errcode); return;
	case F_ERL: pushint(errline); return;
	case F_LEN: i = s->len; sp--; free(s); pushint(i); return;
	case F_ASCII: i = s->len ? (unsigned char)s->s[0] : 0; sp--; free(s); pushint(i); return;
	case F_STR:
	case F_NUM1S:
	case F_NUM1:
		sp--;
		if (f != F_NUM1)
			pushstr(numtext(n));
		else {		/* NUM$: as PRINT writes it */
			char b[24];
			n_format(n, b + 1);
			b[0] = ' ';
			strcat(b, " ");
			i = b[1] == '-';
			pushstr(mkstr(b + i, strlen(b + i)));
		}
		return;
	case F_CHR: {
		char c = a->u.i;
		sp--;
		pushstr(mkstr(&c, 1));
		return;
	}
	case F_SPACE:
		i = a->u.i < 0 ? 0 : a->u.i;
		sp--;
		r = mkstr(0, i);
		memset(r->s, ' ', i);
		pushstr(r);
		return;
	case F_STRING:
		i = a[0].u.i < 0 ? 0 : a[0].u.i;
		r = mkstr(0, i);
		memset(r->s, a[1].u.i, i);
		sp -= 2;
		pushstr(r);
		return;
	case F_LEFT:
	case F_RIGHT:
	case F_MID:
	case F_SEG:
		len = s->len;
		if (f == F_LEFT) {
			from = 1;
			len = a[1].u.i;
		} else if (f == F_RIGHT) {
			from = a[1].u.i;
		} else if (f == F_SEG) {
			from = a[1].u.i;
			len = a[2].u.i - from + 1;
		} else {
			from = a[1].u.i;
			if (nargs > 2)
				len = a[2].u.i;
		}
		if (from < 1)
			from = 1;
		if (from > (long)s->len + 1)
			from = s->len + 1;
		if (len > (long)s->len - from + 1)
			len = s->len - from + 1;
		if (len < 0)
			len = 0;
		r = mkstr(s->s + from - 1, len);
		sp -= nargs;
		free(s);
		pushstr(r);
		return;
	case F_EDIT:
		r = edit(s, a[1].u.i);
		sp -= 2;
		free(s);
		pushstr(r);
		return;
	case F_TIMES:
	case F_DATES:
		sp--;
		pushstr(clocktext(f == F_DATES));
		return;
	case F_TIME:
		i = a->u.i;
		sp--;
		pushnum(n_long(i == 0 ? ktime() % 86400L : 0));
		return;
	case F_ERT:
		i = a->u.i;
		sp--;
		{
			const char *t = i > 0 && i < (int)(sizeof ertext / sizeof *ertext) ? ertext[i] : "";
			pushstr(mkstr(t, strlen(t)));
		}
		return;
	case F_RAD: {
		static const char r50[] = " ABCDEFGHIJKLMNOPQRSTUVWXYZ$.%0123456789";
		unsigned u = a->u.i;
		char b[3];
		sp--;
		b[0] = r50[u / 1600 % 40], b[1] = r50[u / 40 % 40], b[2] = r50[u % 40];
		pushstr(mkstr(b, 3));
		return;
	}
	case F_SWAP:
		i = a->u.i;
		sp--;
		pushint((short)((unsigned)i << 8 | ((unsigned)i >> 8 & 255)));
		return;
	case F_POS:
	case F_CCPOS:
		i = a->u.i;
		sp--;
		pushint(i ? chan[channel(i)].column : column);
		return;
	case F_SYS:		/* no system calls here: all return nothing */
		sp--;
		free(s);
		pushstr(mkstr("", 0));
		return;
	case F_BUFSIZ:
		sp--;
		pushint(512);
		return;
	case F_INSTR: {
		struct str *in = a[1].u.s, *what = a[2].u.s;
		from = a[0].u.i < 1 ? 1 : a[0].u.i;
		for (i = from; i + what->len <= (long)in->len + 1; i++)
			if (!memcmp(in->s + i - 1, what->s, what->len))
				break;
		if (i + what->len > (long)in->len + 1)
			i = 0;
		sp -= 3;
		free(in);
		free(what);
		pushint(i);
		return;
	}
	}
	if (s)
		free(s);
	sp -= nargs;
	pushnum(n);
}

static int compare(void)
{
	struct value *b = pop(), *a = pop();
	int r;
	if (a->t == T_NUM)
		r = n_cmp(a->u.n, b->u.n);
	else if (a->t == T_INT)
		r = (a->u.i > b->u.i) - (a->u.i < b->u.i);
	else {
		unsigned n = a->u.s->len < b->u.s->len ? a->u.s->len : b->u.s->len;
		r = memcmp(a->u.s->s, b->u.s->s, n);
		if (!r)
			r = (a->u.s->len > b->u.s->len) - (a->u.s->len < b->u.s->len);
		free(a->u.s);
		free(b->u.s);
	}
	return r;
}

static int byte(void) { return code[pc++]; }
static int word(void)
{
	int w = code[pc] | code[pc + 1] << 8;
	pc += 2;
	return w;
}

static void go(int to)
{
	if (interrupted)
		fail(28, "Stop");
	pc = to;
}

/* ---- MAT ---- */
void mat_read(struct var *v, union cell *c)
{
	char *p, text[256];
	if (nextdata >= ndata)
		fail(57, "Out of data");
	p = (char *)code + datapc[nextdata++];
	memcpy(text, p + 1, (unsigned char)*p);
	text[(unsigned char)*p] = 0;
	typed(v->type, mkstr(text, strlen(text)), 50, "Data format error");
	put(v->type, c, pop());
}

void mat_print(struct var *v, const union cell *c, int sep)
{
	load(v->type, c);
	print(&stack[sp - 1]);
	drop(&stack[--sp]);
	if (sep == 1)
		do
			emit(" ", 1);
		while (*col() % 14);
	else if (!sep)
		emit("\n", 1);
}

void mat_newline(void) { emit("\n", 1); }

/* the elements typed on one line; a line ending in & goes on */
int mat_input(struct var *v, union cell *c, int first)
{
	static int more;
	char *end;
	int fresh = first;

	if (first)
		more = 1;
	while (fresh || !inp) {
		if (!fresh && !more)
			return 0;
		if (!cur)
			emit("? ", 2);
		readline();
		fresh = 0;
		end = inp + strlen(inp);
		while (end > inp && end[-1] == ' ')
			end--;
		more = end > inp && end[-1] == '&';
		if (more) {		/* drop the &, and a comma before it */
			for (*--end = 0; end > inp && end[-1] == ' '; )
				*--end = 0;
			if (end > inp && end[-1] == ',')
				*--end = 0;
		}
		if (!*inp)
			inp = 0;
	}
	typed(v->type, field(&inp), 52, "Illegal number");
	put(v->type, c, pop());
	return 1;
}

/* ---- records ---- */
static union cell *fieldcell(int c, int i)
{
	struct var *v = &vars[chan[c].field[i].var];
	if (!v->array)
		return &v->v;
	if (!v->a || chan[c].field[i].elem >= (v->d1 + 1) * (v->d2 + 1))
		fail(55, "Subscript out of range");
	return &v->a[chan[c].field[i].elem];
}

static void record(int c)
{
	if (!chan[c].f || chan[c].writing != 2)
		fail(9, "Channel is not open for records");
}

static void getput(int writing)
{
	int rec = popint(), c = channel(popint()), i;
	unsigned off = 0, size;
	long n;

	record(c);
	size = chan[c].size;
	n = rec ? rec : chan[c].next;
	if (n < 1)
		fail(52, "Illegal record number");
	if (writing) {		/* the fielded strings make the record */
		for (i = 0; i < (int)chan[c].nfields; i++) {
			struct str *s = fieldcell(c, i)->s;
			unsigned w = chan[c].field[i].width, len = s ? s->len : 0;
			memset(chan[c].rec + off, ' ', w);
			if (len)
				memcpy(chan[c].rec + off, s->s, len < w ? len : w);
			off += w;
		}
	}
	/* whole records at their own places: no use for stdio's buffer */
	if (lseek(fileno(chan[c].f), (n - 1) * (long)size, SEEK_SET) < 0)
		fail(12, "Device hung or write locked");
	if (writing) {
		if (write(fileno(chan[c].f), chan[c].rec, size) != (int)size)
			fail(14, "Device full or write locked");
	} else {
		int got = read(fileno(chan[c].f), chan[c].rec, size);
		if (got <= 0)
			fail(11, "End of file on device");
		memset(chan[c].rec + got, 0, size - got);
		for (i = 0; i < (int)chan[c].nfields; i++) {
			union cell *cell = fieldcell(c, i);
			unsigned w = chan[c].field[i].width;
			struct str *s = mkstr(chan[c].rec + off, w);
			free(cell->s);
			cell->s = s;
			off += w;
		}
	}
	chan[c].next = n + 1;
}

/* run until END or STOP; errors and ^C leave by fail() */
static void execute(void)
{
	for (;;) {
		int o = byte(), i, j, k;
		struct value *v;
		struct var *r;
		num a, b;

		switch (o) {
		case OP_END:
			contpc = 0;
			return;
		case OP_STOP:
			contpc = pc;
			if (column)
				putchar('\n'), column = 0;
			if (curline)
				printf("Stop at line %u\n", curline);
			return;
		case OP_STMT:
			stmtpc = pc - 1;
			curline = word();
			if (interrupted) {
				contpc = stmtpc;
				fail(28, "Stop");
			}
			break;
		case OP_NUM:
			a.hi = word();
			a.lo = word();
			pushnum(a);
			break;
		case OP_INT: pushint(word()); break;
		case OP_STR:
			i = byte();
			pushstr(mkstr((char *)code + pc, i));
			pc += i;
			break;
		case OP_LOAD:
			r = &vars[word()];
			load(r->type, &r->v);
			break;
		case OP_STORE:
			r = &vars[word()];
			put(r->type, &r->v, pop());
			break;
		case OP_LOADA:
			r = &vars[word()];
			load(r->type, element(r, byte()));
			break;
		case OP_STOREA: {
			struct value val;
			r = &vars[word()];
			i = byte();
			val = *pop();
			{
				union cell *c = element(r, i);
				put(r->type, c, &val);
			}
			break;
		}
		case OP_DIM: {
			long d2 = 0, d1;
			r = &vars[word()];
			if (byte() == 2)
				d2 = popint();
			d1 = popint();
			dim(r, d1, d2);
			break;
		}
		case OP_TONUM:
			v = &stack[sp - 1];
			if (v->t == T_INT)
				v->u.n = n_long(v->u.i), v->t = T_NUM;
			break;
		case OP_TONUM2:
			v = &stack[sp - 2];
			if (v->t == T_INT)
				v->u.n = n_long(v->u.i), v->t = T_NUM;
			break;
		case OP_TOINT:
			v = &stack[sp - 1];
			if (v->t == T_NUM)
				v->u.i = toint(v->u.n), v->t = T_INT;
			break;
		case OP_ADD: case OP_SUB: case OP_MUL: case OP_DIV: case OP_POW:
			b = popnum();
			a = popnum();
			pushnum(o == OP_ADD ? n_add(a, b) : o == OP_SUB ? n_sub(a, b) :
				o == OP_MUL ? n_mul(a, b) : o == OP_DIV ? n_div(a, b) : n_pow(a, b));
			break;
		case OP_NEG: pushnum(n_neg(popnum())); break;
		case OP_IADD: case OP_ISUB: case OP_IMUL: case OP_IDIV:
			j = popint();
			i = popint();
			if (o == OP_IDIV && !j)
				fail(61, "Division by 0");
			checked(o == OP_IADD ? (long)i + j : o == OP_ISUB ? (long)i - j :
				o == OP_IMUL ? (long)i * j : (long)i / j);
			break;
		case OP_INEG: checked(-(long)popint()); break;
		case OP_CAT: {
			struct str *y = pop()->u.s, *x = pop()->u.s, *s;
			s = mkstr(0, x->len + y->len);
			memcpy(s->s, x->s, x->len);
			memcpy(s->s + x->len, y->s, y->len);
			free(x);
			free(y);
			pushstr(s);
			break;
		}
		case OP_EQ: pushint(compare() == 0 ? -1 : 0); break;
		case OP_NE: pushint(compare() != 0 ? -1 : 0); break;
		case OP_LT: pushint(compare() < 0 ? -1 : 0); break;
		case OP_LE: pushint(compare() <= 0 ? -1 : 0); break;
		case OP_GT: pushint(compare() > 0 ? -1 : 0); break;
		case OP_GE: pushint(compare() >= 0 ? -1 : 0); break;
		case OP_NOT: pushint(~popint()); break;
		case OP_AND: i = popint(); pushint(popint() & i); break;
		case OP_OR: i = popint(); pushint(popint() | i); break;
		case OP_XOR: i = popint(); pushint(popint() ^ i); break;
		case OP_JMP: go(word()); break;
		case OP_JZ:
			i = word();
			if (!popint())
				go(i);
			break;
		case OP_GOSUB:
			i = word();
			if (nreturns == 64)
				fail(11, "GOSUB nested too deeply");
			returns[nreturns++] = pc;
			go(i);
			break;
		case OP_RETURN:
			if (!nreturns)
				fail(72, "RETURN without GOSUB");
			go(returns[--nreturns]);
			break;
		case OP_ON: {
			int sub = byte(), n = byte();
			i = popint();
			if (i < 1 || i > n)
				fail(58, "ON statement out of range");
			j = pc + 2 * n;
			pc += 2 * (i - 1);
			k = word();
			if (sub) {
				if (nreturns == 64)
					fail(11, "GOSUB nested too deeply");
				returns[nreturns++] = j;
			}
			go(k);
			break;
		}
		case OP_FOR: {
			int x = word(), lim = word(), st = word(), past;
			i = word();
			/* a loop begun again, and any inside it, are over */
			for (k = nframes ? frame[nframes - 1].loops : 0; k < nloops; k++)
				if (loop[k].var == x) {
					nloops = k;
					break;
				}
			if (vars[x].type == T_INT)
				past = vars[st].v.i < 0 ? vars[x].v.i < vars[lim].v.i : vars[x].v.i > vars[lim].v.i;
			else
				past = n_cmp(vars[x].v.n, vars[lim].v.n) == (n_sign(vars[st].v.n) < 0 ? -1 : 1);
			if (past) {
				if (!i)
					fail(4, "FOR without NEXT");
				go(i);
				break;
			}
			if (nloops == LOOPS)
				fail(11, "Loops nested too deeply");
			loop[nloops].var = x;
			loop[nloops].limit = lim;
			loop[nloops].step = st;
			loop[nloops++].body = pc;
			break;
		}
		case OP_NEXT: {
			struct var *x, *lim, *st;
			int past;
			i = word();
			for (k = nloops - 1; k >= 0 && loop[k].var != i; k--)
				;
			if (k < 0)
				fail(3, "NEXT without FOR");
			nloops = k + 1;
			x = &vars[i];
			lim = &vars[loop[k].limit];
			st = &vars[loop[k].step];
			if (x->type == T_INT) {
				long n = (long)x->v.i + st->v.i;
				past = st->v.i < 0 ? n < lim->v.i : n > lim->v.i;
				if (n >= -32768L && n <= 32767)
					x->v.i = n;
				else if (!past)
					fail(51, "Integer error");
			} else {
				x->v.n = n_add(x->v.n, st->v.n);
				past = n_cmp(x->v.n, lim->v.n) == (n_sign(st->v.n) < 0 ? -1 : 1);
			}
			if (past)
				nloops = k;
			else
				go(loop[k].body);
			break;
		}
		case OP_USING: using_start(pop()->u.s); break;
		case OP_USINGVAL:
			using_value(&stack[sp - 1], emit);
			drop(&stack[--sp]);
			break;
		case OP_USINGEND:
			using_end(emit);
			if (byte())
				emit("\n", 1);
			break;
		case OP_MAT: {
			int which = byte(), nd = byte(), d = word(), x = word();
			mat(which, nd, d, x, word());
			break;
		}
		case OP_FIELDCHAN:
			fieldchan = channel(popint());
			record(fieldchan);
			chan[fieldchan].nfields = 0;
			chan[fieldchan].filled = 0;
			break;
		case OP_FIELD: {
			union cell *c;
			unsigned elem = 0;
			int width;
			k = word();
			j = byte();
			r = &vars[k];
			if (j) {
				c = element(r, j);
				elem = c - r->a;
			} else
				c = &r->v;
			width = popint();
			i = chan[fieldchan].nfields;
			if (i == FIELDS || width < 0 || width > (int)(chan[fieldchan].size - chan[fieldchan].filled))
				fail(63, "FIELD overflows buffer");
			chan[fieldchan].field[i].var = k;
			chan[fieldchan].field[i].elem = elem;
			chan[fieldchan].field[i].width = width;
			chan[fieldchan].nfields++;
			chan[fieldchan].filled += width;
			/* its length is what LSET and RSET keep to */
			free(c->s);
			c->s = 0;
			c->s = mkstr(0, width);
			memset(c->s->s, ' ', width);
			break;
		}
		case OP_LSET: {
			int right = byte();
			struct str *from, *to;
			union cell *c;
			unsigned n;
			r = &vars[word()];
			j = byte();
			from = pop()->u.s;
			c = j ? element(r, j) : &r->v;
			to = c->s;
			if (to) {
				n = from->len < to->len ? from->len : to->len;
				memset(to->s, ' ', to->len);
				memcpy(to->s + (right ? to->len - n : 0), from->s, n);
			}
			free(from);
			break;
		}
		case OP_GET: getput(0); break;
		case OP_PUT: getput(1); break;
		case OP_FORNEXT: {
			struct var *x = &vars[word()], *st = &vars[word()];
			if (x->type == T_INT) {
				long n = (long)x->v.i + st->v.i;
				if (n < -32768L || n > 32767)
					fail(51, "Integer error");
				x->v.i = n;
			} else
				x->v.n = n_add(x->v.n, st->v.n);
			break;
		}
		case OP_CHAN:
			i = channel(popint());
			if (!chan[i].f || chan[i].writing == 2)
				fail(9, "I/O channel not open");
			cur = i;
			break;
		case OP_NOCHAN: cur = 0; break;
		case OP_PRINT:
			v = &stack[sp - 1];
			print(v);
			drop(v);
			sp--;
			break;
		case OP_ZONE:
			do
				emit(" ", 1);
			while (*col() % 14);
			break;
		case OP_NL: emit("\n", 1); break;
		case OP_TAB:
			i = popint();
			while (*col() < i)
				emit(" ", 1);
			break;
		case OP_INPUT:
			i = byte();
			if (!cur) {
				if (i)
					emit((char *)code + pc, i);
				emit("? ", 2);
			}
			pc += i;
			readline();
			break;
		case OP_READITEM:
			i = byte();
			while (!inp) {		/* the line ran out */
				if (!cur)
					emit("? ", 2);
				readline();
			}
			typed(i, field(&inp), 52, "Illegal number");
			break;
		case OP_LINEINPUT:
			if (!inp)
				readline();
			pushstr(mkstr(inp, strlen(inp)));
			inp = 0;
			break;
		case OP_READ: {
			char *p, text[256];
			i = byte();
			if (nextdata >= ndata)
				fail(57, "Out of data");
			p = (char *)code + datapc[nextdata++];
			memcpy(text, p + 1, (unsigned char)*p);
			text[(unsigned char)*p] = 0;
			typed(i, mkstr(text, strlen(text)), 50, "Data format error");
			break;
		}
		case OP_RESTORE:
			i = word();
			for (nextdata = 0; i && nextdata < ndata && dataline[nextdata] < (unsigned)i; )
				nextdata++;
			break;
		case OP_OPEN: {
			int writing = byte(), size = popint();
			struct str *name;
			i = channel(popint());
			name = stack[sp - 1].u.s;
			memmove(name->s, unixname(name->s), strlen(unixname(name->s)) + 1);
			shut(i);
			if (writing == 2) {
				if (!(chan[i].f = fopen(name->s, "r+")) && access(name->s, F_OK))
					chan[i].f = fopen(name->s, "w+");
				chan[i].size = size > 0 ? size : 512;
				chan[i].next = 1;
				chan[i].filled = 0;
				if (chan[i].size > 4096 || !(chan[i].rec = calloc(1, chan[i].size)))
					fail(11, "Maximum memory exceeded");
			} else
				chan[i].f = fopen(name->s, writing ? "w" : "r");
			chan[i].writing = writing;
			chan[i].column = 0;
			if (!chan[i].f)
				fail(5, "Can't find file or account");
			free(name);
			sp--;
			break;
		}
		case OP_CLOSE: shut(channel(popint())); break;
		case OP_KILL: {
			struct str *name = pop()->u.s;
			i = unlink(unixname(name->s));
			free(name);
			if (i < 0)
				fail(5, "Can't find file or account");
			break;
		}
		case OP_NAME: {
			struct str *to = pop()->u.s, *from = pop()->u.s;
			i = rename(unixname(from->s), unixname(to->s));
			free(to);
			free(from);
			if (i < 0)
				fail(5, "Can't find file or account");
			break;
		}
		case OP_CHAIN: {
			char *av[3];
			struct str *name = pop()->u.s;
			for (i = 1; i <= CHANNELS; i++)
				if (chan[i].f)
					fclose(chan[i].f);
			flush();
			av[0] = "basic", av[1] = name->s, av[2] = 0;
			execv("/bin/basic", av);
			fail(5, "Can't find file or account");
		}
		case OP_SLEEP:
			for (i = popint(); i > 0 && !interrupted; i--)
				sleep(1);
			break;
		case OP_CHANGE: {
			struct var *av = &vars[word()];
			struct str *cs;
			unsigned u;
			if (!av->a)
				dim(av, 10, 0);
			if (av->d2)
				fail(55, "Subscript out of range");
			if (!byte()) {		/* string to array */
				cs = pop()->u.s;
				if (cs->len > av->d1)
					fail(55, "Subscript out of range");
				for (u = 0; u <= cs->len; u++) {
					int c = u ? (unsigned char)cs->s[u - 1] : (int)cs->len;
					if (av->type == T_INT)
						av->a[u].i = c;
					else
						av->a[u].n = n_long(c);
				}
				free(cs);
			} else {
				u = av->type == T_INT ? av->a[0].i : n_fix(av->a[0].n);
				if (u > av->d1)
					fail(55, "Subscript out of range");
				cs = mkstr(0, u);
				while (u--)
					cs->s[u] = av->type == T_INT ? av->a[u + 1].i : n_fix(av->a[u + 1].n);
				pushstr(cs);
			}
			break;
		}
		case OP_RANDOMIZE: n_seed(ktime() ^ (unsigned long)getpid() << 16); break;
		case OP_ONERROR:
			onerror = word();
			if (!onerror && inhandler) {	/* ON ERROR GOTO 0 there: report it */
				inhandler = 0;
				curline = errline;
				fail(errcode, "Error not handled");
			}
			break;
		case OP_RESUME:
			i = word();
			if (!inhandler)
				fail(104, "RESUME and no error");
			inhandler = 0;
			go(i ? i : errstmt);
			break;
		case OP_CALLFN: {
			struct fn *f = &fns[k = byte()];
			if (nframes == FRAMES)
				fail(11, "Functions nested too deeply");
			if (!f->entry)
				fail(5, "Undefined function");
			frame[nframes].pc = pc;
			frame[nframes].fn = k;
			frame[nframes].stmt = stmtpc;
			frame[nframes].line = curline;
			frame[nframes].returns = nreturns;
			frame[nframes].loops = nloops;
			frame[nframes].chan = cur;
			for (i = f->nparams - 1; i >= 0; i--) {
				r = &vars[f->params[i]];
				frame[nframes].old[i] = r->v;
				r->v = pop()->u;
			}
			if (f->result >= 0) {
				r = &vars[f->result];
				frame[nframes].result = r->v;
				memset(&r->v, 0, sizeof r->v);
			}
			nframes++;
			cur = 0;
			go(f->entry);
			break;
		}
		case OP_FNRET:
			if (!nframes)
				fail(104, "RESUME into a function");
			pc = frame[nframes - 1].pc;
			stmtpc = frame[nframes - 1].stmt;
			curline = frame[nframes - 1].line;
			cur = frame[nframes - 1].chan;
			leave();
			break;
		case OP_FUNC:
			i = byte();
			function(i, byte());
			break;
		default:
			fail(104, "Internal error");
		}
	}
}

static jmp_buf *outer;

/* run from pc, giving errors to ON ERROR GOTO if there is one */
static void protect(int start)
{
	jmp_buf mine, save;

	pc = start;
	cur = 0;
	inp = 0;
	memcpy(save, failed, sizeof save);
	outer = &mine;
	if (setjmp(failed)) {
		errline = curline;
		if (nframes)		/* RESUME retries the caller */
			stmtpc = frame[0].stmt;
		unwind();
		cur = 0;
		if (errcode != 28 && onerror && !inhandler && curline) {
			inhandler = 1;
			errstmt = stmtpc;
			pc = onerror;
		} else {
			if (errcode == 28)
				contpc = stmtpc;
			memcpy(failed, save, sizeof save);
			longjmp(failed, 1);
		}
	}
	execute();
	memcpy(failed, save, sizeof save);
}

void run_reset(void)
{
	int i;
	unwind();
	for (i = 0; i < nvars; i++)
		clearvar(&vars[i]);
	for (i = 1; i <= CHANNELS; i++) {
		if (chan[i].f)
			fclose(chan[i].f);
		chan[i].f = 0;
		free(chan[i].rec);
		chan[i].rec = 0;
	}
	nreturns = 0;
	nloops = 0;
	nextdata = 0;
	onerror = inhandler = contpc = errcode = 0;
}

void run_from(int start)
{
	int i;
	curline = 0;
	interrupted = 0;
	protect(start);
	if (!contpc)
		for (i = 1; i <= CHANNELS; i++)
			if (chan[i].f)
				fflush(chan[i].f);
}

void run_immediate(int start)
{
	int was = contpc;
	run_from(start);
	contpc = was;
}

int can_continue(void) { return contpc != 0; }
void forget_continue(void) { contpc = 0; }

void run_continue(void)
{
	int at = contpc;
	contpc = 0;
	interrupted = 0;
	protect(at);
}
