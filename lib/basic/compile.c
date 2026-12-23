/* One pass over the program, a line at a time, into stack-machine code.
 * Types are known from the names, so conversions are decided here. */
#include "basic.h"

unsigned char *code;
int ncode;
static int codesize;
struct linepc *lines;
int *datapc;
unsigned *dataline;
int ndata;
static int datasize;
struct var *vars;
static int varcap;
int nvars;
struct fn fns[MAXFNS];
int nfns;

/* ---- tokens of the line being compiled ---- */
enum { K_EOL, K_NUM, K_ID, K_STR, K_OP };
struct tok { char kind; unsigned char len; const char *p; };
#define MAXTOK 128
static struct tok tk[MAXTOK];
static int ti;
static unsigned curline;

static void syntax(void) { fail(1, "Syntax error"); }

static void lex(const char *s)
{
	int n = 0, k;
	num dummy;
	static const char *const go[] = { "TO", "SUB", "BACK" }, *const goto_[] = { "GOTO", "GOSUB", "GOBACK" };

	while (*s) {
		struct tok *t = &tk[n];
		const char *start = s, *lit = 0;
		if (*s == ' ' || *s == '\t') {
			s++;
			continue;
		}
		if (*s == '!')
			break;
		if (n >= MAXTOK - 1)
			fail(2, "Line too complicated");
		t->p = s;
		if (isdigit(*s) || (*s == '.' && isdigit(s[1]))) {
			t->kind = K_NUM;
			s += n_parse(s, &dummy);
			if (*s == '%')
				s++;
		} else if (isalpha(*s)) {
			t->kind = K_ID;
			while (isalnum(*s))
				s++;
			if (*s == '$' || *s == '%')
				s++;
			/* CVT%$ and CVT$% and CVT$F have two */
			if (s - start == 4 && !strncasecmp(start, "CVT", 3) &&
			    (*s == '$' || *s == '%' || *s == 'F' || *s == 'f'))
				s++;
			/* a remark runs to the end of the line */
			/* REM, or REMARK and the like at the start of a statement */
			if (!strncasecmp(start, "REM", 3) && (s - start == 3 ||
			    !n || (tk[n - 1].kind == K_OP && (tk[n - 1].p[0] == ':' || tk[n - 1].p[0] == '\\'))))
				break;
			/* BASIC-PLUS writes GO TO, GO SUB and GO BACK in two words */
			if (s - start == 2 && !strncasecmp(start, "GO", 2)) {
				const char *q = s;
				while (*q == ' ' || *q == '\t')
					q++;
				for (k = 0; k < 3; k++) {
					size_t l = strlen(go[k]);
					if (!strncasecmp(q, go[k], l) && !isalnum(q[l])) {
						lit = goto_[k];
						s = q + l;
						break;
					}
				}
			}
		} else if (*s == '"' || *s == '\'') {
			char q = *s++;
			t->kind = K_STR;
			while (*s && *s != q)
				s++;
			t->p = start + 1;
			t->len = s - start - 1;
			if (*s)
				s++;
			n++;
			continue;
		} else {
			t->kind = K_OP;
			if ((*s == '<' && (s[1] == '=' || s[1] == '>')) || (*s == '>' && (s[1] == '=' || s[1] == '<')) ||
			    (*s == '=' && (s[1] == '<' || s[1] == '>')) || (*s == '*' && s[1] == '*')) {
				/* >< is <>, =< is <=, => is >= */
				lit = s[0] == '>' && s[1] == '<' ? "<>" : s[0] == '=' && s[1] == '<' ? "<=" :
				      s[0] == '=' && s[1] == '>' ? ">=" : 0;
				s += 2;
			} else
				s++;
		}
		if (s - start > 255)
			syntax();
		t->len = s - start;
		if (lit)
			t->p = lit, t->len = strlen(lit);
		n++;
	}
	tk[n].kind = K_EOL;
	tk[n].len = 0;
	tk[n].p = s;
	ti = 0;
}

static int is(int i, const char *w)
{
	return (tk[i].kind == K_ID || tk[i].kind == K_OP) && tk[i].len == strlen(w) &&
	       !strncasecmp(tk[i].p, w, tk[i].len);
}
static int accept(const char *w) { return is(ti, w) ? ti++, 1 : 0; }
static void expect(const char *w) { if (!accept(w)) syntax(); }
static int separator(int i) { return is(i, ":") || is(i, "\\"); }
static int modifier;		/* where the statement's modifiers start */
static int endstmt(void)
{
	return tk[ti].kind == K_EOL || separator(ti) || is(ti, "ELSE") || (modifier && ti == modifier);
}

/* ---- emitting ---- */
static void byte(int b)
{
	if (ncode >= codesize) {
		unsigned char *c = codesize < 24576 ? realloc(code, codesize + 1024) : 0;
		if (!c)
			fail(11, "Maximum memory exceeded");
		code = c;
		codesize += 1024;
	}
	code[ncode++] = b;
}
static void word(int w) { byte(w & 255); byte((unsigned)w >> 8); }
static void op(int o, int a) { byte(o); word(a); }
static int jump(int o) { op(o, 0); return ncode - 2; }	/* to be patched */
static void patch(int at, int to) { code[at] = to & 255; code[at + 1] = (unsigned)to >> 8; }

/* GOTO and friends name lines that may not be compiled yet */
static struct fix { int at; unsigned line, from; } *fix;
static int nfix, fixsize;

static void lineref(unsigned line)
{
	if (nfix >= fixsize) {
		struct fix *f = realloc(fix, (fixsize + 32) * sizeof *f);
		if (!f)
			fail(11, "Maximum memory exceeded");
		fix = f;
		fixsize += 32;
	}
	fix[nfix].at = ncode;
	fix[nfix].line = line;
	fix[nfix++].from = curline;
	word(0);
}

static unsigned linenumber(void)
{
	if (tk[ti].kind != K_NUM)
		syntax();
	return atol(tk[ti++].p);
}

static int linepc(unsigned num)
{
	int i;
	for (i = 0; i < nlines; i++)
		if (lines[i].num == num)
			return lines[i].pc;
	return -1;
}

static void fixup(void)
{
	int i, pc;
	for (i = 0; i < nfix; i++) {
		if ((pc = linepc(fix[i].line)) < 0) {
			errline = fix[i].from;
			fail(8, "Undefined line number");
		}
		patch(fix[i].at, pc);
	}
	nfix = 0;
}

/* ---- names ---- */
static void upper(char *out, const struct tok *t)
{
	int i, n = t->len < 15 ? t->len : 15;
	for (i = 0; i < n; i++)
		out[i] = toupper(t->p[i]);
	if (t->len > 15 && (t->p[t->len - 1] == '$' || t->p[t->len - 1] == '%'))
		out[n - 1] = t->p[t->len - 1];
	out[n] = 0;
}

static int nametype(const char *s)
{
	char c = s[strlen(s) - 1];
	return c == '$' ? T_STR : c == '%' ? T_INT : T_NUM;
}

static int variable(const char *name, int array)
{
	int i;
	for (i = 0; i < nvars; i++)
		if (vars[i].array == array && !strcmp(vars[i].name, name))
			return i;
	if (nvars == MAXVARS)
		fail(11, "Too many variables");
	if (nvars == varcap) {
		struct var *v = realloc(vars, (varcap + 16) * sizeof *vars);
		if (!v)
			fail(11, "Maximum memory exceeded");
		vars = v;
		varcap += 16;
	}
	memset(&vars[nvars], 0, sizeof vars[0]);
	strcpy(vars[nvars].name, name);
	vars[nvars].type = nametype(name);
	vars[nvars].array = array;
	return nvars++;
}

static int nhidden, proghidden;	/* reused by each immediate line */

/* an unnamed variable, for a FOR loop's limit and step */
static int hidden(int type)
{
	char name[16];
	sprintf(name, ".%d%s", ++nhidden, type == T_INT ? "%" : "");
	return variable(name, 0);
}

static const char *reserved[] = {
	"LET", "PRINT", "INPUT", "IF", "THEN", "ELSE", "FOR", "TO", "STEP", "NEXT",
	"WHILE", "UNTIL", "UNLESS", "GOTO", "GOSUB", "RETURN", "ON", "DIM", "READ",
	"DATA", "RESTORE", "DEF", "STOP", "END", "RANDOMIZE", "RESUME", "OPEN",
	"CLOSE", "AS", "FILE", "AND", "OR", "NOT", "XOR", "ERROR", "USING", "MAT",
	"FNEND", "FNEXIT", "FIELD", "LSET", "RSET", "GET", "PUT", "LINPUT", "KILL", "NAME",
	"SLEEP", "CHANGE", "EQV", "IMP", "EXTEND", "MARGIN", "COMMON", "MAP", "CHAIN",
};
static int isreserved(int i)
{
	unsigned k;
	for (k = 0; k < sizeof reserved / sizeof *reserved; k++)
		if (is(i, reserved[k]))
			return 1;
	return 0;
}

/* name, the arguments' types (n number, i integer, s string; capitals are
 * optional), and the result's */
static const struct { char name[8], args[4], type; } funcs[] = {
	{ "ABS", "n", T_NUM }, { "INT", "n", T_NUM }, { "FIX", "n", T_NUM },
	{ "SGN", "n", T_INT }, { "SQR", "n", T_NUM }, { "SIN", "n", T_NUM },
	{ "COS", "n", T_NUM }, { "ATN", "n", T_NUM }, { "EXP", "n", T_NUM },
	{ "LOG", "n", T_NUM }, { "LOG10", "n", T_NUM }, { "RND", "N", T_NUM },
	{ "LEN", "s", T_INT }, { "LEFT$", "si", T_STR }, { "RIGHT$", "si", T_STR },
	{ "MID$", "siI", T_STR }, { "INSTR", "iss", T_INT }, { "CHR$", "i", T_STR },
	{ "ASCII", "s", T_INT }, { "STR$", "n", T_STR }, { "VAL", "s", T_NUM },
	{ "SPACE$", "i", T_STR }, { "STRING$", "ii", T_STR }, { "NUM$", "n", T_STR },
	{ "PI", "", T_NUM }, { "ERR", "", T_INT }, { "ERL", "", T_INT },
	{ "CVT%$", "i", T_STR }, { "CVT$%", "s", T_INT }, { "CVTF$", "n", T_STR },
	{ "CVT$F", "s", T_NUM }, { "DET", "", T_NUM }, { "NUM", "", T_INT },
	{ "NUM2", "", T_INT }, { "SEG$", "sii", T_STR }, { "TAN", "n", T_NUM },
	{ "EDIT$", "si", T_STR }, { "TIME$", "i", T_STR }, { "DATE$", "i", T_STR },
	{ "TIME", "i", T_NUM }, { "ERT$", "i", T_STR }, { "RAD$", "i", T_STR },
	{ "SWAP%", "i", T_INT }, { "POS", "i", T_INT }, { "CCPOS", "i", T_INT },
	{ "SYS", "s", T_STR }, { "BUFSIZ", "i", T_INT }, { "NUM1$", "n", T_STR },
};

/* ---- expressions: each returns the type it leaves on the stack ---- */
static int expr(void);

static void convert(int from, int to)
{
	if ((from == T_STR) != (to == T_STR))
		fail(52, "Type mismatch");
	if (from != to && to != T_STR)
		byte(to == T_INT ? OP_TOINT : OP_TONUM);
}
static void want(int type) { convert(expr(), type); }
static int number(int t) { if (t == T_STR) fail(52, "Type mismatch"); return t; }

/* two numbers on the stack: make them alike */
static int unify(int a, int b)
{
	number(a);
	number(b);
	if (a == b)
		return a;
	byte(a == T_INT ? OP_TONUM2 : OP_TONUM);
	return T_NUM;
}

static int subscripts(void)
{
	int n = 1;
	want(T_INT);
	if (accept(",")) {
		want(T_INT);
		n = 2;
	}
	expect(")");
	return n;
}

static int fnindex(const char *name)
{
	int i;
	for (i = 0; i < nfns; i++)
		if (!strcmp(fns[i].name, name))
			return i;
	return -1;
}

static const struct fn *defining;	/* the DEF whose body this is */

/* a scalar's name: inside a DEF, its parameters and result are its own */
static int scalar(const char *name)
{
	int k;
	size_t n = strlen(name);

	if (defining) {
		if (defining->result >= 0 && !strcmp(name, defining->name))
			return defining->result;
		for (k = 0; k < defining->nparams; k++) {
			const char *p = vars[defining->params[k]].name;
			if (!strncmp(p, name, n) && p[n] == '@')
				return defining->params[k];
		}
	}
	return variable(name, 0);
}

static int primary(void)
{
	char name[16];
	int i, k, n, t;

	if (tk[ti].kind == K_NUM) {
		const struct tok *q = &tk[ti++];
		num v;
		n_parse(q->p, &v);
		if (q->p[q->len - 1] == '%') {
			op(OP_INT, n_fix(v));
			return T_INT;
		}
		byte(OP_NUM);
		word(v.hi);
		word(v.lo);
		return T_NUM;
	}
	if (tk[ti].kind == K_STR) {
		const struct tok *q = &tk[ti++];
		byte(OP_STR);
		byte(q->len);
		for (i = 0; i < q->len; i++)
			byte(q->p[i]);
		return T_STR;
	}
	if (accept("(")) {
		t = expr();
		expect(")");
		return t;
	}
	if (tk[ti].kind != K_ID || isreserved(ti))
		syntax();
	upper(name, &tk[ti++]);
	if (is(ti, "(")) {	/* LEFT, MID and the others may leave out the $ */
		static const char *const alias[][2] = { { "LEFT", "LEFT$" }, { "RIGHT", "RIGHT$" },
			{ "MID", "MID$" }, { "SPACE", "SPACE$" }, { "CHR", "CHR$" }, { "STR", "STR$" },
			{ "SEG", "SEG$" }, { "ASC", "ASCII" }, { "NUM1", "NUM1$" }, { "EDIT", "EDIT$" } };
		for (k = 0; k < (int)(sizeof alias / sizeof *alias); k++)
			if (!strcmp(name, alias[k][0]))
				strcpy(name, alias[k][1]);
	}

	for (k = 0; k < (int)(sizeof funcs / sizeof *funcs); k++)
		if (!strcmp(name, funcs[k].name)) {
			const char *a = funcs[k].args;
			n = 0;
			if (*a && accept("(")) {
				/* INSTR's first argument may be left out */
				if (k == F_INSTR) {
					int commas = 0, depth = 0;
					for (i = ti; tk[i].kind != K_EOL; i++) {
						if (is(i, "("))
							depth++;
						else if (is(i, ")") && !depth--)
							break;
						else if (!depth && is(i, ","))
							commas++;
					}
					if (commas == 1) {
						op(OP_INT, 1);
						a++, n++;
					}
				}
				do {
					if (!*a)
						syntax();
					want(*a == 's' ? T_STR : tolower(*a) == 'i' ? T_INT : T_NUM);
					a++, n++;
				} while (accept(","));
				expect(")");
			}
			if (*a && islower(*a))
				syntax();
			byte(OP_FUNC);
			byte(k);
			byte(n);
			return funcs[k].type;
		}

	if (name[0] == 'F' && name[1] == 'N' && name[2] &&
	    !(defining && defining->result >= 0 && !strcmp(name, defining->name) && !is(ti, "("))) {
		const struct fn *f;
		if ((k = fnindex(name)) < 0)
			fail(5, "Undefined function");
		f = &fns[k];
		n = 0;
		if (accept("(")) {
			do {
				if (n >= f->nparams)
					syntax();
				want(vars[f->params[n]].type);
				n++;
			} while (accept(","));
			expect(")");
		}
		if (n != f->nparams)
			fail(6, "Wrong number of arguments");
		byte(OP_CALLFN);
		byte(k);
		return f->type;
	}

	if (accept("(")) {
		i = variable(name, 1);
		n = subscripts();
		op(OP_LOADA, i);
		byte(n);
		return vars[i].type;
	}
	i = scalar(name);
	op(OP_LOAD, i);
	return vars[i].type;
}

static int unary(void);

static int power(void)
{
	int t = primary(), u;
	while (accept("^") || accept("**")) {
		convert(number(t), T_NUM);
		u = unary();
		convert(number(u), T_NUM);
		byte(OP_POW);
		t = T_NUM;
	}
	return t;
}

static int unary(void)
{
	int t;
	if (accept("-")) {
		t = number(unary());
		byte(t == T_INT ? OP_INEG : OP_NEG);
		return t;
	}
	if (accept("+"))
		return number(unary());
	return power();
}

static int term(void)
{
	int t = unary(), o;
	for (;;) {
		if (accept("*"))
			o = OP_MUL;
		else if (accept("/"))
			o = OP_DIV;
		else
			return t;
		t = unify(t, unary());
		byte(t == T_INT ? o - OP_ADD + OP_IADD : o);
	}
}

static int sum(void)
{
	int t = term(), u, o;
	for (;;) {
		if (accept("+"))
			o = OP_ADD;
		else if (accept("-"))
			o = OP_SUB;
		else
			return t;
		u = term();
		if (o == OP_ADD && t == T_STR && u == T_STR)
			byte(OP_CAT);
		else {
			t = unify(t, u);
			byte(t == T_INT ? o - OP_ADD + OP_IADD : o);
		}
	}
}

static int relation(void)
{
	static const char *rel[] = { "=", "<>", "<", "<=", ">", ">=" };
	int t = sum(), u, k;
	for (k = 0; k < 6; k++)
		if (accept(rel[k])) {
			u = sum();
			if (t != T_STR || u != T_STR)
				unify(t, u);
			byte(OP_EQ + k);
			return T_INT;
		}
	return t;
}

static int negation(void)
{
	if (accept("NOT")) {
		convert(number(negation()), T_INT);
		byte(OP_NOT);
		return T_INT;
	}
	return relation();
}

static int conjunction(void)
{
	int t = negation();
	while (accept("AND")) {
		convert(number(t), T_INT);
		convert(number(negation()), T_INT);
		byte(OP_AND);
		t = T_INT;
	}
	return t;
}

static int expr(void)
{
	int t = conjunction(), o, k;
	for (;;) {
		k = 0;
		if (accept("OR"))
			o = OP_OR;
		else if (accept("XOR"))
			o = OP_XOR;
		else if (accept("EQV"))
			o = OP_XOR, k = 1;
		else if (accept("IMP"))
			o = OP_AND, k = 2;
		else
			return t;
		convert(number(t), T_INT);
		convert(number(conjunction()), T_INT);
		if (k == 2)
			byte(OP_NOT);		/* a IMP b is NOT (a AND NOT b) */
		byte(o);
		if (k)
			byte(OP_NOT);
		t = T_INT;
	}
}


/* a number is false only when zero: do not round .5 away */
static void truth(void)
{
	int t = number(expr());
	if (t == T_NUM) {
		byte(OP_NUM);
		word(0);
		word(0);
		byte(OP_NE);
	}
}

/* ---- statements ---- */
/* what can be assigned to: parsed first, stored once the value is there */
struct target { int var, nsub, at, len; };

static struct target target(void)
{
	struct target g;
	char name[16];

	if (tk[ti].kind != K_ID || isreserved(ti))
		syntax();
	upper(name, &tk[ti++]);
	g.nsub = 0;
	g.at = ncode;
	if (accept("(")) {
		g.var = variable(name, 1);
		g.nsub = subscripts();
	} else
		g.var = scalar(name);
	g.len = ncode - g.at;
	return g;
}

static void store(struct target g)
{
	if (g.nsub) {
		op(OP_STOREA, g.var);
		byte(g.nsub);
	} else
		op(OP_STORE, g.var);
}

/* The subscripts' code was emitted before the value's: it can stay there,
 * under the value on the stack. */

static struct block { char kind; int top, exit, var, step; unsigned line; } block[16];
static int conditional;	/* in an arm of IF */
static int nblock;

static void push(int kind, int top, int exit, int var, int step)
{
	struct block *b = &block[nblock];
	if (nblock == 16)
		fail(2, "Loops nested too deeply");
	b->kind = kind, b->top = top, b->exit = exit, b->var = var, b->step = step;
	b->line = curline;
	nblock++;
}

/* FOR v = a TO b [STEP c], or with WHILE/UNTIL in place of TO */
static void forhead(void)
{
	struct target g = target();
	int limit, step, top, out, type;

	if (g.nsub)
		syntax();
	type = vars[g.var].type;
	number(type);
	expect("=");
	want(type);
	store(g);
	if (accept("TO")) {
		limit = hidden(type);
		step = hidden(type);
		want(type);
		op(OP_STORE, limit);
		if (accept("STEP"))
			want(type);
		else {
			op(OP_INT, 1);
			convert(T_INT, type);
		}
		op(OP_STORE, step);
		op(OP_FOR, g.var);
		word(limit);
		word(step);
		out = ncode;
		word(0);
		push('F', 0, out, g.var, step);
		return;
	}
	step = hidden(type);
	if (accept("STEP"))
		want(type);
	else {
		op(OP_INT, 1);
		convert(T_INT, type);
	}
	op(OP_STORE, step);
	{
		int skip = jump(OP_JMP);
		top = ncode;		/* the step, then the test */
		op(OP_FORNEXT, g.var);
		word(step);
		patch(skip, ncode);
	}
	if (accept("WHILE"))
		truth();
	else if (accept("UNTIL")) {
		truth();
		byte(OP_NOT);
	} else
		syntax();
	push('W', top, jump(OP_JZ), g.var, 0);
}

static void whilehead(int until)
{
	int top = ncode;
	truth();
	if (until)
		byte(OP_NOT);
	push('W', top, jump(OP_JZ), -1, 0);
}

/* NEXT, of var or of the innermost loop.  A FOR ... TO is run by a stack at
 * run time, so its NEXT may be anywhere; the compiler pairs them where it
 * can, to know where a loop that runs no times goes.  A WHILE or UNTIL loop
 * is closed by the next NEXT that is not a FOR's. */
static void closeloop(int var)
{
	struct block *b;
	int k = nblock - 1;

	if (var >= 0)
		while (k >= 0 && block[k].var != var)
			k--;
	if (k < 0) {
		if (var < 0)
			fail(3, "NEXT without FOR");
		op(OP_NEXT, var);
		return;
	}
	b = &block[k];
	if (b->kind == 'F') {
		op(OP_NEXT, b->var);
		if (conditional)	/* the loop goes on past it */
			return;
		patch(b->exit, ncode);
	} else {
		op(OP_JMP, b->top);
		patch(b->exit, ncode);
	}
	nblock = k;
}

static void channel(void)	/* after '#' */
{
	want(T_INT);
	byte(OP_CHAN);
}

static void printstmt(void)
{
	int newline = 1, chan = 0;

	if (accept("#")) {
		channel();
		chan = 1;
		if (!endstmt())
			expect(",");
	}
	if (accept("USING")) {
		want(T_STR);
		byte(OP_USING);
		while (accept(",") || accept(";")) {
			if (endstmt()) {	/* a trailing one keeps the line */
				newline = is(ti - 1, ",") || is(ti - 1, ";") ? 0 : 1;
				break;
			}
			expr();
			byte(OP_USINGVAL);
		}
		byte(OP_USINGEND);
		byte(newline);
		if (chan)
			byte(OP_NOCHAN);
		return;
	}
	while (!endstmt()) {
		if (accept(",")) {
			byte(OP_ZONE);
			newline = 0;
		} else if (accept(";"))
			newline = 0;
		else if (is(ti, "TAB") && is(ti + 1, "(")) {
			ti += 2;
			want(T_INT);
			expect(")");
			byte(OP_TAB);
			newline = 1;
		} else {
			expr();
			byte(OP_PRINT);
			newline = 1;
		}
	}
	if (newline)
		byte(OP_NL);
	if (chan)
		byte(OP_NOCHAN);
}

static void inputstmt(int linput)
{
	int line = accept("LINE") || linput, chan = 0, i;
	const struct tok *prompt = 0;

	if (accept("#")) {
		channel();
		chan = 1;
		if (!accept(","))
			expect(";");
	} else if (tk[ti].kind == K_STR) {
		prompt = &tk[ti++];
		if (!accept(";"))
			expect(",");
	}
	byte(OP_INPUT);
	byte(prompt ? prompt->len : 0);
	for (i = 0; prompt && i < prompt->len; i++)
		byte(prompt->p[i]);
	do {
		struct target g = target();
		if (line) {
			if (vars[g.var].type != T_STR)
				fail(52, "Type mismatch");
			byte(OP_LINEINPUT);
		} else {
			byte(OP_READITEM);
			byte(vars[g.var].type);
		}
		store(g);
	} while (accept(","));
	if (chan)
		byte(OP_NOCHAN);
}

static void statements(void);
static void statement(void);

/* the statements after THEN or ELSE: a line number means GOTO */
static void arm(void)
{
	if (tk[ti].kind == K_NUM) {
		byte(OP_JMP);
		lineref(linenumber());
	} else
		statements();
}

static void ifstmt(void)
{
	int no, end;
	truth();
	no = jump(OP_JZ);
	conditional++;
	if (is(ti, "GOTO")) {
		ti++;
		byte(OP_JMP);
		lineref(linenumber());
	} else {
		expect("THEN");
		arm();
	}
	if (accept("ELSE")) {
		end = jump(OP_JMP);
		patch(no, ncode);
		arm();
		patch(end, ncode);
	} else
		patch(no, ncode);
	conditional--;
}

static void onstmt(void)
{
	int sub, n = 0, at;

	if (accept("ERROR")) {
		if (accept("GOBACK")) {		/* no caller to go back to: as GOTO 0 */
			byte(OP_ONERROR);
			word(0);
			return;
		}
		expect("GOTO");
		byte(OP_ONERROR);
		if (tk[ti].kind == K_NUM && atol(tk[ti].p) != 0)
			lineref(linenumber());
		else {
			if (tk[ti].kind == K_NUM)
				ti++;
			word(0);
		}
		return;
	}
	want(T_INT);
	if (accept("GOSUB"))
		sub = 1;
	else {
		expect("GOTO");
		sub = 0;
	}
	byte(OP_ON);
	byte(sub);
	at = ncode;
	byte(0);
	do {
		lineref(linenumber());
		n++;
	} while (accept(","));
	code[at] = n;
}

static int fnover;		/* the jump round a multi-line DEF */

static void fnexit(void)
{
	if (!defining || defining->result < 0)
		fail(5, "No multi-line DEF");
	op(OP_LOAD, defining->result);
	byte(OP_FNRET);
}

static void defstmt(void)
{
	char name[16];
	struct fn *f;
	int k, over;

	if (tk[ti].kind != K_ID)
		syntax();
	upper(name, &tk[ti++]);
	if ((k = fnindex(name)) < 0 || !curline)
		fail(104, "Illegal in immediate mode");
	f = &fns[k];
	if (accept("(")) {
		while (!accept(")")) {
			if (tk[ti].kind == K_EOL)
				syntax();
			ti++;
		}
	}
	if (defining)
		fail(5, "DEF inside DEF");
	if (!accept("=")) {	/* lines up to FNEND */
		if (!endstmt() || nblock)
			syntax();
		fnover = jump(OP_JMP);
		f->entry = ncode;
		defining = f;
		return;
	}
	over = jump(OP_JMP);
	f->entry = ncode;
	defining = f;
	want(f->type);
	defining = 0;
	byte(OP_FNRET);
	patch(over, ncode);
}

/* note every DEF FN before compiling, so that calls may come first */
static void declare(const char *text)
{
	char name[16], param[16];
	struct fn *f;
	int k;

	lex(text);
	for (; tk[ti].kind != K_EOL; ti++) {
		if (!is(ti, "DEF") || tk[ti + 1].kind != K_ID)
			continue;
		upper(name, &tk[ti + 1]);
		if (name[0] != 'F' || name[1] != 'N' || !name[2])
			syntax();
		if (fnindex(name) >= 0)
			fail(5, "Function defined twice");
		if (nfns == MAXFNS)
			fail(11, "Too many functions");
		f = &fns[nfns++];
		strcpy(f->name, name);
		f->type = nametype(name);
		f->nparams = 0;
		f->entry = 0;
		f->result = -1;
		k = ti + 2;
		if (is(k, "(")) {
			while (tk[++k].kind == K_ID) {
				char full[16];
				if (f->nparams == MAXPARAMS)
					syntax();
				upper(param, &tk[k]);
				/* X@FNA%: not a name a program can write */
				snprintf(full, sizeof full, "%.8s@%.5s%s", param, name + 2,
					 nametype(param) == T_STR ? "$" : nametype(param) == T_INT ? "%" : "");
				f->params[f->nparams++] = variable(full, 0);
				if (!is(++k, ","))
					break;
			}
			if (!is(k, ")"))
				syntax();
			k++;
		}
		if (!is(k, "=")) {
			char full[16];
			snprintf(full, sizeof full, "=%.12s%s", name + 2,
				 f->type == T_STR ? "$" : f->type == T_INT ? "%" : "");
			f->result = variable(full, 0);
		}
	}
}

static void item(void)		/* one DATA item: its text, as a string */
{
	const char *p, *end;
	int quoted = 0;

	p = tk[ti].p;
	if (tk[ti].kind == K_STR) {
		end = p + tk[ti].len;
		ti++;
		quoted = 1;
	} else {
		end = p;
		while (tk[ti].kind != K_EOL && !is(ti, ",") && !separator(ti)) {
			end = tk[ti].p + tk[ti].len;
			ti++;
		}
	}
	(void)quoted;
	if (ndata >= datasize) {
		int *a = realloc(datapc, (datasize + 32) * sizeof *a);
		unsigned *b;
		if (a)
			datapc = a;
		b = a ? realloc(dataline, (datasize + 32) * sizeof *b) : 0;
		if (!b)
			fail(11, "Maximum memory exceeded");
		dataline = b;
		datasize += 32;
	}
	datapc[ndata] = ncode;
	dataline[ndata++] = curline;
	byte(end - p);
	while (p < end)
		byte(*p++);
}

/* an array named without subscripts, for MAT */
static int array(void)
{
	char name[16];
	if (tk[ti].kind != K_ID || isreserved(ti))
		syntax();
	upper(name, &tk[ti++]);
	return variable(name, 1);
}

/* "(m)" or "(m,n)" if it is there */
static int dims(void)
{
	return accept("(") ? subscripts() : 0;
}

static void matop(int which, int ndims, int dest, int a, int b)
{
	byte(OP_MAT);
	byte(which);
	byte(ndims);
	word(dest);
	word(a);
	word(b);
}

static void matstmt(void)
{
	int d, a, n, which;

	if (accept("READ") || accept("INPUT")) {
		which = is(ti - 1, "READ") ? M_READ : M_INPUT;
		do {
			d = array();
			n = dims();
			matop(which, n, d, 0, 0);
		} while (accept(","));
		return;
	}
	if (accept("PRINT")) {
		int chan = 0;
		if (accept("#")) {
			channel();
			chan = 1;
			expect(",");
		}
		do {
			d = array();
			/* the separator: , in zones, ; close, none one to a line */
			a = accept(";") ? 2 : accept(",") ? 1 : 0;
			matop(M_PRINT, 0, d, a, 0);
		} while (!endstmt());
		if (chan)
			byte(OP_NOCHAN);
		return;
	}
	d = array();
	expect("=");
	if (is(ti, "ZER") || is(ti, "CON") || is(ti, "IDN")) {
		which = is(ti, "ZER") ? M_ZER : is(ti, "CON") ? M_CON : M_IDN;
		ti++;
		n = dims();
		matop(which, n, d, 0, 0);
	} else if (is(ti, "TRN") || is(ti, "INV")) {
		which = is(ti, "TRN") ? M_TRN : M_INV;
		ti++;
		expect("(");
		a = array();
		expect(")");
		matop(which, 0, d, a, 0);
	} else if (accept("(")) {
		want(T_NUM);
		expect(")");
		expect("*");
		a = array();
		matop(M_SCALE, 0, d, a, 0);
	} else {
		a = array();
		which = accept("+") ? M_ADD : accept("-") ? M_SUB : accept("*") ? M_MUL : M_COPY;
		matop(which, 0, d, a, which == M_COPY ? 0 : array());
	}
}

static void setstmt(int right)
{
	struct target g = target();
	if (vars[g.var].type != T_STR)
		fail(52, "Type mismatch");
	expect("=");
	want(T_STR);
	byte(OP_LSET);
	byte(right);
	word(g.var);
	byte(g.nsub);
}

static void recordstmt(int o)
{
	accept("#");
	want(T_INT);
	if (accept(",")) {
		expect("RECORD");
		want(T_INT);
	} else
		op(OP_INT, 0);
	byte(o);
}

static void simple(void)
{
	char name[16];

	if (accept("PRINT") || accept("?"))
		printstmt();
	else if (accept("INPUT"))
		inputstmt(0);
	else if (accept("LINPUT"))
		inputstmt(1);
	else if (accept("IF"))
		ifstmt();
	else if (accept("FOR"))
		forhead();
	else if (accept("WHILE"))
		whilehead(0);
	else if (accept("UNTIL"))
		whilehead(1);
	else if (accept("NEXT")) {
		if (endstmt())
			closeloop(-1);
		else
			closeloop(target().var);
	} else if (accept("GOTO")) {
		byte(OP_JMP);
		lineref(linenumber());
	} else if (accept("GOSUB")) {
		byte(OP_GOSUB);
		lineref(linenumber());
	} else if (accept("RETURN"))
		byte(OP_RETURN);
	else if (accept("MAT"))
		matstmt();
	else if (accept("FNEND")) {
		fnexit();
		defining = 0;
		if (nblock)
			fail(4, "Loop open at FNEND");
		patch(fnover, ncode);
	} else if (accept("FNEXIT"))
		fnexit();
	else if (accept("FIELD")) {
		accept("#");
		want(T_INT);
		byte(OP_FIELDCHAN);
		while (accept(",")) {
			struct target g;
			want(T_INT);
			expect("AS");
			g = target();
			if (vars[g.var].type != T_STR)
				fail(52, "Type mismatch");
			op(OP_FIELD, g.var);
			byte(g.nsub);
		}
	} else if (accept("LSET"))
		setstmt(0);
	else if (accept("RSET"))
		setstmt(1);
	else if (accept("GET"))
		recordstmt(OP_GET);
	else if (accept("PUT"))
		recordstmt(OP_PUT);
	else if (accept("ON"))
		onstmt();
	else if (accept("RESUME")) {
		byte(OP_RESUME);
		if (tk[ti].kind == K_NUM && atol(tk[ti].p) != 0)
			lineref(linenumber());
		else {
			if (tk[ti].kind == K_NUM)
				ti++;
			word(0);
		}
	} else if (accept("DIM")) {
		do {
			int v, n;
			if (tk[ti].kind != K_ID)
				syntax();
			upper(name, &tk[ti++]);
			v = variable(name, 1);
			expect("(");
			n = subscripts();
			op(OP_DIM, v);
			byte(n);
		} while (accept(","));
	} else if (accept("READ")) {
		do {
			struct target g = target();
			byte(OP_READ);
			byte(vars[g.var].type);
			store(g);
		} while (accept(","));
	} else if (accept("DATA")) {
		int over = jump(OP_JMP);
		do
			item();
		while (accept(","));
		patch(over, ncode);
	} else if (accept("RESTORE")) {
		op(OP_RESTORE, tk[ti].kind == K_NUM ? linenumber() : 0);
	} else if (accept("DEF"))
		defstmt();
	else if (accept("STOP"))
		byte(OP_STOP);
	else if (accept("END"))
		byte(OP_END);
	else if (accept("RANDOMIZE"))
		byte(OP_RANDOMIZE);
	else if (accept("OPEN")) {
		int mode = 2, got = 0;	/* no FOR: records */
		want(T_STR);
		if (accept("FOR")) {
			if (accept("OUTPUT"))
				mode = 1;
			else {
				expect("INPUT");
				mode = 0;
			}
		}
		expect("AS");
		expect("FILE");
		accept("#");
		want(T_INT);
		while (accept(",")) {
			if (!got && accept("RECORDSIZE")) {
				want(T_INT);
				got = 1;
			} else			/* ACCESS, MODE, ALLOW...: not used */
				while (!endstmt() && !is(ti, ","))
					ti++;
		}
		if (!got)
			op(OP_INT, 0);
		byte(OP_OPEN);
		byte(mode);
	} else if (accept("KILL")) {
		want(T_STR);
		byte(OP_KILL);
	} else if (accept("NAME")) {
		want(T_STR);
		expect("AS");
		want(T_STR);
		byte(OP_NAME);
	} else if (accept("SLEEP")) {
		want(T_INT);
		byte(OP_SLEEP);
	} else if (accept("CHANGE")) {
		/* CHANGE A$ TO X%: the characters into X%(1)..., their number into X%(0);
		 * CHANGE X% TO A$ is the other way */
		char name[16];
		if (tk[ti].kind == K_ID && (upper(name, &tk[ti]), nametype(name)) != T_STR && is(ti + 1, "TO")) {
			int v = variable(name, 1);
			struct target g;
			ti += 2;
			g = target();
			if (vars[g.var].type != T_STR)
				fail(52, "Type mismatch");
			op(OP_CHANGE, v);
			byte(1);
			store(g);
		} else {
			int v;
			want(T_STR);
			expect("TO");
			if (tk[ti].kind != K_ID)
				syntax();
			upper(name, &tk[ti++]);
			v = variable(name, 1);
			if (vars[v].type == T_STR)
				fail(52, "Type mismatch");
			op(OP_CHANGE, v);
			byte(0);
		}
	} else if (accept("CHAIN")) {
		want(T_STR);
		byte(OP_CHAIN);
		while (!endstmt())		/* LINE n: starts at the top */
			ti++;
	} else if (accept("EXTEND") || accept("MARGIN") || accept("COMMON") || accept("MAP")) {
		while (!endstmt())
			ti++;
	} else if (accept("CLOSE")) {
		do {
			accept("#");
			want(T_INT);
			byte(OP_CLOSE);
		} while (accept(","));
	} else {
		struct target g;
		accept("LET");
		g = target();
		expect("=");
		want(vars[g.var].type);
		store(g);
	}
}

/* A statement and its modifiers: "PRINT I IF I>2 FOR I=1 TO 9" is compiled
 * as the FOR, then the IF, then the PRINT, then their ends. */
static void statement(void)
{
	int mods[4], nmods = 0, i, depth = nblock, open[4], start = ti, end, base;

	op(OP_STMT, curline);
	if (!is(ti, "IF") && !is(ti, "DATA"))
		for (i = ti + 1; tk[i].kind != K_EOL && !separator(i) && !is(i, "ELSE"); i++) {
			if (is(i, "FOR") && is(start, "OPEN"))
				continue;
			if (is(i, "IF") || is(i, "UNLESS") || is(i, "WHILE") ||
			    is(i, "UNTIL") || is(i, "FOR")) {
				/* FOR I=1 WHILE ... is a loop, not a modifier */
				if (is(start, "FOR") && (is(i, "WHILE") || is(i, "UNTIL")))
					break;
				if (nmods == 4)
					syntax();
				mods[nmods++] = i;
				if (is(i, "FOR"))	/* its own WHILE or UNTIL */
					while (tk[i + 1].kind != K_EOL && !separator(i + 1) &&
					       !is(i + 1, "IF") && !is(i + 1, "UNLESS") && !is(i + 1, "FOR"))
						i++;
			}
		}
	if (!nmods) {
		simple();
		return;
	}
	base = 0;
	for (i = nmods - 1; i >= 0; i--) {	/* the last is outermost */
		ti = mods[i];
		open[i] = -1;
		if (accept("IF")) {
			truth();
			open[i] = jump(OP_JZ);
		} else if (accept("UNLESS")) {
			truth();
			byte(OP_NOT);
			open[i] = jump(OP_JZ);
		} else if (accept("WHILE"))
			whilehead(0);
		else if (accept("UNTIL"))
			whilehead(1);
		else {
			expect("FOR");
			forhead();
		}
		if (i == nmods - 1) {
			base = ti;
			if (!endstmt())
				syntax();
		}
	}
	end = base;
	ti = start;
	modifier = mods[0];
	simple();
	modifier = 0;
	if (ti != mods[0] || nblock < depth)
		syntax();
	for (i = 0; i < nmods; i++) {
		if (open[i] >= 0)
			patch(open[i], ncode);
		else
			closeloop(-1);
	}
	ti = end;
}

static void statements(void)
{
	for (;;) {
		if (tk[ti].kind == K_EOL || is(ti, "ELSE"))
			return;
		if (!separator(ti)) {
			statement();
			if (!endstmt())
				syntax();
		}
		if (!separator(ti))
			return;
		ti++;
	}
}

static void compile_line(const char *text)
{
	lex(text);
	modifier = 0;
	statements();
	if (tk[ti].kind != K_EOL)
		syntax();
}

static int progend;		/* where immediate statements go */

void compile_program(void)
{
	int i;

	ncode = 0;
	ndata = 0;
	conditional = 0;
	nfix = nblock = nfns = nvars = 0;
	defining = 0;
	progend = 0;
	nhidden = 0;
	free(lines);
	lines = alloc((nlines + 1) * sizeof *lines);
	for (i = 0; i < nlines; i++) {
		errline = prog[i].num;
		declare(prog[i].text);
	}
	byte(OP_END);		/* no jump goes to 0: it means "none" */
	for (i = 0; i < nlines; i++) {
		errline = curline = lines[i].num = prog[i].num;
		lines[i].pc = ncode;
		compile_line(prog[i].text);
	}
	for (i = 0; i < nblock; i++)
		if (block[i].kind != 'F') {
			errline = block[i].line;
			fail(4, "WHILE without NEXT");
		}
	if (defining)
		fail(5, "DEF without FNEND");
	byte(OP_END);
	fixup();
	progend = ncode;
	proghidden = nhidden;
	errline = 0;
}

int compile_immediate(const char *text)
{
	int start = ncode = progend;
	nfix = nblock = 0;
	nhidden = proghidden;
	conditional = 0;
	defining = 0;
	errline = curline = 0;
	compile_line(text);
	if (nblock || defining)
		fail(4, "FOR without NEXT");
	byte(OP_END);
	fixup();
	return start;
}
