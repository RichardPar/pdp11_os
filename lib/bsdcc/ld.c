/* ld: link our a.out objects and GNU ar libraries into a split I and D
 * executable (magic 0411), as pdp11-aout-ld -z -Ttext 0 does.
 *
 *	ld [-o a.out] file.o ... library.a ...
 *
 * Text starts at 0 in I space, data at 0 in D space, bss follows data.
 * The entry point is 0, so crt0.o must come first.  No symbol table is
 * written.  Libraries are searched until they add nothing more.
 *
 * Portable C, so it can also be built and tested on the build machine. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

typedef unsigned short uw;

#define N_TYPE	037
#define N_UNDF	0
#define N_ABS	1
#define N_TEXT	2
#define N_DATA	3
#define N_BSS	4
#define N_EXT	040

struct global {
	struct global *next;
	uw value, comm;
	char def;		/* type once defined, else 0 */
	char name[1];
};

struct object {			/* one that goes into the output */
	struct object *next;
	const char *file;
	long off;
	uw text, data, bss, syms;
	uw norel;		/* the file holds no relocation words */
	uw tbase, dbase, bbase;
};

#define NHASH 128
static struct global *hash[NHASH];
static struct object *objects, **lastobj = &objects;
static int errors, undefined;
static uw tsize, dsize, bsize;

static void die(const char *s, const char *a)
{
	fprintf(stderr, "ld: %s%s%s\n", s, a ? ": " : "", a ? a : "");
	exit(1);
}

static void *get(unsigned n)
{
	void *v = calloc(1, n ? n : 1);
	if (!v)
		die("out of memory", 0);
	return v;
}

static struct global *lookup(const char *name)
{
	unsigned h = 0;
	const char *s;
	struct global *g;

	for (s = name; *s; s++)
		h = h * 31 + (unsigned char)*s;
	for (g = hash[h % NHASH]; g; g = g->next)
		if (!strcmp(g->name, name))
			return g;
	g = get(sizeof *g + strlen(name));
	strcpy(g->name, name);
	g->next = hash[h % NHASH];
	hash[h % NHASH] = g;
	return g;
}

static void seek(FILE *f, long off, const char *file)
{
	if (fseek(f, off, SEEK_SET))
		die("cannot seek", file);
}

static void readn(FILE *f, void *b, unsigned n, const char *file)
{
	if (n && fread(b, 1, n, f) != n)
		die("file is truncated", file);
}

static uw le16(const unsigned char *b) { return b[0] | b[1] << 8; }
/* a PDP-11 long: high word first */
static long le32(const unsigned char *b) { return (long)le16(b) << 16 | le16(b + 2); }

/* an object's symbol table and strings */
struct symtab { unsigned char *sym; char *str; unsigned n; long strsize; };

static int header(FILE *f, long off, const char *file, struct object *o)
{
	unsigned char h[16];

	seek(f, off, file);
	if (fread(h, 1, sizeof h, f) != sizeof h || le16(h) != 0407)
		return 0;
	o->file = file;
	o->off = off;
	o->text = le16(h + 2);
	o->data = le16(h + 4);
	o->bss = le16(h + 6);
	o->syms = le16(h + 8);
	o->norel = le16(h + 14) & 1;
	return 1;
}

static void symbols(FILE *f, struct object *o, struct symtab *t)
{
	unsigned char len[4];

	t->n = o->syms / 8;
	t->sym = get(o->syms);
	seek(f, o->off + 16 + (o->norel ? 1L : 2L) * ((long)o->text + o->data), o->file);
	readn(f, t->sym, o->syms, o->file);
	t->strsize = 4;
	if (t->n && fread(len, 1, 4, f) == 4)	/* no symbols, no strings */
		t->strsize = le32(len);
	if (t->strsize < 4 || t->strsize > 30000)
		die("bad string table", o->file);
	t->str = get((unsigned)t->strsize + 1);
	readn(f, t->str + 4, (unsigned)t->strsize - 4, o->file);
}

static const char *symname(struct symtab *t, unsigned i, const char *file)
{
	long x = le32(t->sym + 8 * i);
	if (x < 4 || x >= t->strsize)
		die("bad symbol name", file);
	return t->str + x;
}

static void release(struct symtab *t)
{
	free(t->sym);
	free(t->str);
}

/* does this member define something still wanted? */
static int wanted(struct symtab *t, const char *file)
{
	unsigned i;

	for (i = 0; i < t->n; i++) {
		unsigned char *s = t->sym + 8 * i;
		struct global *g;
		if (!(s[4] & N_EXT) || (s[4] & N_TYPE) == N_UNDF)
			continue;
		g = lookup(symname(t, i, file));
		if (!g->def && !g->comm && g->value)	/* value: referenced */
			return 1;
	}
	return 0;
}

static void include(struct object *o, struct symtab *t)
{
	struct object *n = get(sizeof *n);
	unsigned i;

	*n = *o;
	n->next = 0;
	if (0xffffL - tsize < n->text || 0xffffL - dsize < n->data)
		die("program too big", o->file);
	n->tbase = tsize;
	n->dbase = dsize;
	n->bbase = bsize;
	tsize += n->text;
	dsize += n->data;
	bsize += n->bss;
	*lastobj = n;
	lastobj = &n->next;
	for (i = 0; i < t->n; i++) {
		unsigned char *s = t->sym + 8 * i;
		int type = s[4] & N_TYPE;
		uw v = le16(s + 6);
		struct global *g;

		if (!(s[4] & N_EXT))
			continue;
		g = lookup(symname(t, i, o->file));
		if (type == N_UNDF) {
			if (v > g->comm)
				g->comm = v;
			else if (!v)
				g->value |= !g->def;	/* mark as referenced */
			continue;
		}
		if (g->def) {
			fprintf(stderr, "ld: %s: %s defined twice\n", o->file, g->name);
			errors++;
			continue;
		}
		/* keep the offset in its section for now */
		g->def = type;
		if (type == N_TEXT)
			g->value = n->tbase + v;
		else if (type == N_DATA)
			g->value = n->dbase + (v - n->text);
		else if (type == N_BSS)
			g->value = n->bbase + (v - n->text - n->data);
		else
			g->value = v;
	}
}

static void library(FILE *f, const char *file)
{
	/* members already taken, one bit each */
	static unsigned char taken[128];
	int more, member;

	memset(taken, 0, sizeof taken);
	do {
		long off = 8;
		more = 0;
		for (member = 0; ; member++) {
			char h[60];
			struct object o;
			struct symtab t;
			long size;

			seek(f, off, file);
			if (fread(h, 1, sizeof h, f) != sizeof h)
				break;
			if (h[58] != '`' || h[59] != '\n')
				die("bad library", file);
			size = atol(h + 48);
			if (member >= (int)sizeof taken * 8)
				die("too many members", file);
			if (!(taken[member / 8] & 1 << member % 8) &&
			    header(f, off + 60, file, &o)) {
				symbols(f, &o, &t);
				if (wanted(&t, file)) {
					include(&o, &t);
					taken[member / 8] |= 1 << member % 8;
					more = 1;
				}
				release(&t);
			}
			off += 60 + size + (size & 1);
		}
	} while (more);
}

static void input(const char *file)
{
	FILE *f = fopen(file, "r");
	char magic[8];
	struct object o;
	struct symtab t;

	if (!f)
		die("cannot open", file);
	if (fread(magic, 1, 8, f) == 8 && !memcmp(magic, "!<arch>\n", 8))
		library(f, file);
	else if (header(f, 0L, file, &o)) {
		symbols(f, &o, &t);
		include(&o, &t);
		release(&t);
	} else
		die("not an object or library", file);
	fclose(f);
}

static void linker_symbol(const char *name, int type, uw value)
{
	struct global *g = lookup(name);

	if (!g->def) {
		g->def = type;
		g->value = value;
	}
}

static void layout(void)
{
	struct global *g;
	long total;
	int i;

	/* text and data offsets are final addresses; bss follows data */
	for (i = 0; i < NHASH; i++)
		for (g = hash[i]; g; g = g->next)
			if (g->def == N_BSS)
				g->value += dsize;
	for (i = 0; i < NHASH; i++)
		for (g = hash[i]; g; g = g->next)
			if (!g->def && g->comm) {
				g->def = N_BSS;
				g->value = dsize + bsize;
				bsize += (g->comm + 1) & ~1;
			}
	linker_symbol("_etext", N_TEXT, tsize);
	linker_symbol("_edata", N_DATA, dsize);
	linker_symbol("_end", N_BSS, dsize + bsize);
	for (i = 0; i < NHASH; i++)
		for (g = hash[i]; g; g = g->next)
			if (!g->def && g->value) {
				fprintf(stderr, "ld: undefined: %s\n", g->name);
				undefined++;
			}
	total = (long)dsize + bsize;
	if (total > 0160000L)
		die("data too big", 0);
}

static void put16(FILE *f, unsigned v)
{
	putc(v & 0377, f);
	putc(v >> 8 & 0377, f);
}

/* write one object's text (isdata 0) or data (1), relocated */
static void segment(FILE *out, struct object *o, int isdata)
{
	FILE *f = fopen(o->file, "r");
	struct symtab t;
	unsigned size = isdata ? o->data : o->text, i;
	unsigned char *code, *rel;
	long start = o->off + 16 + (isdata ? o->text : 0);
	uw dt = o->tbase;			/* how far each section moved */
	uw dd = o->dbase - o->text;
	uw db = dsize + o->bbase - o->text - o->data;

	if (!f)
		die("cannot open", o->file);
	symbols(f, o, &t);
	code = get(size);
	rel = get(size);
	seek(f, start, o->file);
	readn(f, code, size, o->file);
	if (!o->norel) {
		seek(f, start + (long)o->text + o->data, o->file);
		readn(f, rel, size, o->file);
	}
	for (i = 0; i + 1 < size; i += 2) {
		uw r = le16(rel + i), v = le16(code + i);

		switch (r & 016) {
		case 0: break;
		case 2: v += dt; break;
		case 4: v += dd; break;
		case 6: v += db; break;
		case 010:
			if ((r >> 4) >= t.n)
				die("bad relocation", o->file);
			v += lookup(symname(&t, r >> 4, o->file))->value;
			break;
		default:
			die("bad relocation", o->file);
		}
		if (r & 1)		/* PC relative: the word itself moved */
			v -= isdata ? dd : dt;
		code[i] = v & 0377;
		code[i + 1] = v >> 8;
	}
	fwrite(code, 1, size, out);
	free(code);
	free(rel);
	release(&t);
	fclose(f);
}

int main(int argc, char **argv)
{
	const char *name = "a.out";
	struct object *o;
	FILE *out;
	int i, n = 0;

	for (i = 1; i < argc; i++)
		if (!strcmp(argv[i], "-o") && i + 1 < argc)
			name = argv[++i];
		else {
			input(argv[i]);
			n++;
		}
	if (!n) {
		fprintf(stderr, "usage: ld [-o a.out] file.o ... library.a ...\n");
		return 1;
	}
	layout();
	if (errors || undefined)
		return 1;
	if (!(out = fopen(name, "w")))
		die("cannot create", name);
	put16(out, 0411);
	put16(out, tsize);
	put16(out, dsize);
	put16(out, bsize);
	put16(out, 0);
	put16(out, 0);		/* entry */
	put16(out, 0);
	put16(out, 1);		/* no relocation */
	for (o = objects; o; o = o->next)
		segment(out, o, 0);
	for (o = objects; o; o = o->next)
		segment(out, o, 1);
	if (ferror(out) | fclose(out)) {
		remove(name);
		die("write error", name);
	}
	chmod(name, 0755);
	return 0;
}
