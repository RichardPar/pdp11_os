/* ld: link our a.out objects and GNU ar libraries into a split I and D
 * executable (magic 0411), as pdp11-aout-ld -z -Ttext 0 does.
 *
 *	ld [-o a.out] file.o ... library.a ...
 *	ld [-o a.out] base.o ... -Z ov1.o ... -Z ov2.o ... [-Y base.o ...] library.a ...
 *	ld -A [-o a.out] file.o ... library.a ...
 *
 * Text starts at 0 in I space, data at 0 in D space, bss follows data.
 * The entry point is 0, so crt0.o must come first.  No symbol table is
 * written.  Libraries are searched until they add nothing more.
 *
 * With -Z, an overlaid program (magic 0431, as 2.11BSD's): the text of the
 * objects after each -Z is an overlay, up to 15, all linked at the same
 * address, the first page boundary after the base; -Y goes back to the
 * base.  Libraries always go in the base.  Each global function of an
 * overlay gets a stub in the base, which every reference from outside the
 * overlay goes to; the stub maps the overlay (lib/libc/ovl.s).  A static
 * function of an overlay must not be called through a pointer from
 * outside it.  (The address of a global function, taken anywhere, is its stub.)  The data of every object is in the one data segment.
 *
 * With -A and no -Z, the overlays are made when they are needed: the text
 * is linked as one, and if it comes to more than 64 KB the libraries'
 * members and the first object (crt0) stay in the base and the other objects
 * are packed, in the order given, into as few overlays as will do, each as
 * big as the room above the base allows (an object is never divided, so
 * none may be bigger than that).  A program that fits is linked as ever.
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
	uw real;		/* a function in an overlay: its own address */
	uw off;			/* a function: its offset in its object's text */
	struct object *obj;	/* ... and its object */
	char def;		/* type once defined, else 0 */
	char ov;		/* the overlay of a function, 0 the base */
	char name[1];
};

struct object {			/* one that goes into the output */
	struct object *next;
	const char *file;
	long off;
	uw text, data, bss, syms;
	uw norel;		/* the file holds no relocation words */
	uw tbase, dbase, bbase;
	int ov;			/* its text's overlay, 0 the base */
	uw nfunc;		/* global functions it defines: each is a stub if it is in an overlay */
	char fixed;		/* stays in the base with -A: a library's, or the first */
};

#define NHASH 128
static struct global *hash[NHASH];
static struct object *objects, **lastobj = &objects;
static int errors, undefined;
static uw dsize, bsize;
#define NOVL 15
static unsigned long tsz[NOVL + 1];	/* text: the base's, each overlay's */
static int autoov, infixed;
static const char *libs[16];
static int nlibs;
static int cur, nov;		/* the part being read, the overlays */
static uw ovbase, nstub;	/* where the overlays go; stubs in the base */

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
	if ((!autoov && 0xffffL - tsz[cur] < n->text) || 0xffffL - dsize < n->data)
		die("program too big", o->file);
	n->ov = cur;
	n->fixed = infixed;
	n->tbase = tsz[cur];
	n->dbase = dsize;
	n->bbase = bsize;
	tsz[cur] += n->text;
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
		g->ov = cur;
		if (type == N_TEXT) {
			g->value = n->tbase + v;
			g->obj = n;
			g->off = v;
			n->nfunc++;
		}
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

	int was = cur, wasfixed = infixed;

	cur = 0;		/* into the base */
	infixed = 1;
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
	cur = was;
	infixed = wasfixed;
}

static void input(const char *file)
{
	FILE *f = fopen(file, "r");
	char magic[8];
	struct object o;
	struct symtab t;

	if (!f)
		die("cannot open", file);
	if (fread(magic, 1, 8, f) == 8 && !memcmp(magic, "!<arch>\n", 8)) {
		if (nlibs < 16)
			libs[nlibs++] = file;
		library(f, file);
	}
	else if (header(f, 0L, file, &o)) {
		symbols(f, &o, &t);
		infixed = !objects;	/* crt0 */
		include(&o, &t);
		infixed = 0;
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

#define STUB 12			/* bytes: mov $n, r0; mov $f, r1; jmp *$__ovcall */
#define CLICK(n) (((n) + 63L) & ~63L)

/* The overlays after the base and its stubs, from a page boundary; each
 * global function of an overlay is reached by its stub. */
static void overlays(void)
{
	struct object *o;
	struct global *g;
	long base, end = 0;
	int i;

	for (i = 0; i < NHASH; i++)
		for (g = hash[i]; g; g = g->next)
			if (g->def == N_TEXT && g->ov)
				nstub++;
	base = CLICK(tsz[0] + (long)STUB * nstub);
	ovbase = (base + 017777) & ~017777L;
	for (i = 1; i <= nov; i++)
		if (ovbase + CLICK((long)tsz[i]) > end)
			end = ovbase + CLICK((long)tsz[i]);
	if (base > 0xffffL || end > 0x10000L)
		die("program too big: base and the biggest overlay pass 64 KB", 0);
	for (o = objects; o; o = o->next)
		if (o->ov)
			o->tbase += ovbase;
	nstub = 0;
	for (i = 0; i < NHASH; i++)
		for (g = hash[i]; g; g = g->next)
			if (g->def == N_TEXT && g->ov) {
				g->real = g->value + ovbase;
				g->value = tsz[0] + STUB * nstub++;
			}
}

/* -A: if the text is over 64 KB, divide it into overlays (see the top). */
static void autooverlay(void)
{
	struct object *o;
	struct global *g;
	unsigned long fixed = 0, room;
	unsigned nfuncs = 0;
	long base;
	int i, b;
	FILE *f;

	if (tsz[0] <= 0xffffL)
		return;
	lookup("__ovcall")->value |= !lookup("__ovcall")->def;	/* wanted from libc */
	for (i = 0; i < nlibs; i++) {
		if (!(f = fopen(libs[i], "r")))
			die("cannot open", libs[i]);
		library(f, libs[i]);
		fclose(f);
	}
	for (o = objects; o; o = o->next)
		if (o->fixed)
			fixed += o->text;
		else
			nfuncs += o->nfunc;
	base = CLICK(fixed + (long)STUB * nfuncs);
	base = (base + 017777) & ~017777L;
	room = 0x10000L - base;
	if (base >= 0x10000L - 017777L)
		die("program too big: the libraries and stubs leave no room for overlays", 0);
	memset(tsz, 0, sizeof tsz);
	tsz[0] = fixed;
	for (o = objects; o; o = o->next) {
		if (o->fixed) {
			o->ov = 0;
			continue;
		}
		if (o->text > room) {
			fprintf(stderr, "ld: %s: %u bytes of code, but an overlay holds %lu\n", o->file, o->text, room);
			die("program too big: divide that file's source", 0);
		}
		for (b = 1; b <= nov && tsz[b] + o->text > room; b++)
			;
		if (b > NOVL)
			die("program too big: it needs more than 15 overlays", 0);
		if (b > nov)
			nov = b;
		o->ov = b;
		tsz[b] += o->text;
	}
	/* each object's place: in the order given, in its part */
	memset(tsz, 0, sizeof tsz);
	for (o = objects; o; o = o->next) {
		o->tbase = tsz[o->ov];
		tsz[o->ov] += o->text;
	}
	for (i = 0; i < NHASH; i++)
		for (g = hash[i]; g; g = g->next)
			if (g->def == N_TEXT && g->obj) {
				g->ov = g->obj->ov;
				g->value = g->obj->tbase + g->off;
			}
}

static void layout(void)
{
	struct global *g;
	long total;
	int i;

	if (nov)
		overlays();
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
	linker_symbol("_etext", N_TEXT, tsz[0]);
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

/* The function of overlay object o that starts at offset off of its text, if any: the assembler has
 * already settled a reference to it from the same object, so no symbol is left to put the stub in. */
static struct global *entry_at(struct object *o, uw off)
{
	struct global *g;
	int i;

	for (i = 0; i < NHASH; i++)
		for (g = hash[i]; g; g = g->next)
			if (g->def == N_TEXT && g->ov && g->obj == o && g->off == off)
				return g;
	return 0;
}

/* write one object's text (isdata 0) or data (1), relocated, a block at a
 * time (an object may be most of 64 KB, and ld has 56 KB) */
#define BLK 512
static void segment(FILE *out, struct object *o, int isdata)
{
	FILE *f = fopen(o->file, "r");
	struct symtab t;
	unsigned size = isdata ? o->data : o->text, i, at, n;
	unsigned char code[BLK], rel[BLK];
	long start = o->off + 16 + (isdata ? o->text : 0);
	uw dt = o->tbase;			/* how far each section moved */
	uw dd = o->dbase - o->text;
	uw db = dsize + o->bbase - o->text - o->data;

	if (!f)
		die("cannot open", o->file);
	symbols(f, o, &t);
	for (at = 0; at < size; at += n) {
		n = size - at < BLK ? size - at : BLK;
		seek(f, start + at, o->file);
		readn(f, code, n, o->file);
		memset(rel, 0, n);
		if (!o->norel) {
			seek(f, start + (long)o->text + o->data + at, o->file);
			readn(f, rel, n, o->file);
		}
		for (i = 0; i + 1 < n; i += 2) {
			uw r = le16(rel + i), v = le16(code + i);

			switch (r & 016) {
			case 0: break;
			case 2: {
				struct global *g;

				/* the address of a function of this overlay, taken here (not a call: that is PC
				 * relative and may go direct): it may be called from any overlay, so by its stub */
				if (o->ov && !(r & 1) && (g = entry_at(o, v)))
					v = g->value;
				else
					v += dt;
				break;
			}
			case 4: v += dd; break;
			case 6: v += db; break;
			case 010: {
				struct global *g;
				if ((r >> 4) >= t.n)
					die("bad relocation", o->file);
				g = lookup(symname(&t, r >> 4, o->file));
				/* within its own overlay a function is called directly; but an
				 * address, in data or taken in code, may be called from anywhere, so by its stub */
				v += !isdata && (r & 1) && g->def == N_TEXT && g->ov && g->ov == o->ov ? g->real : g->value;
				break;
			}
			default:
				die("bad relocation", o->file);
			}
			if (r & 1)		/* PC relative: the word itself moved */
				v -= isdata ? dd : dt;
			code[i] = v & 0377;
			code[i + 1] = v >> 8;
		}
		fwrite(code, 1, n, out);
	}
	release(&t);
	fclose(f);
}

/* the stubs, in the order overlays() numbered them */
static void stubs(FILE *out)
{
	struct global *g, **v = get(sizeof *v * (nstub + 1));
	uw call = lookup("__ovcall")->value, k;
	int i;

	for (i = 0; i < NHASH; i++)
		for (g = hash[i]; g; g = g->next)
			if (g->def == N_TEXT && g->ov)
				v[(g->value - tsz[0]) / STUB] = g;
	for (k = 0; k < nstub; k++) {
		put16(out, 012700);		/* mov $n, r0 */
		put16(out, v[k]->ov);
		put16(out, 012701);		/* mov $f, r1 */
		put16(out, v[k]->real);
		put16(out, 000137);		/* jmp *$__ovcall */
		put16(out, call);
	}
	free(v);
}

static void pad(FILE *out, long n)
{
	while (n-- > 0)
		putc(0, out);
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
		else if (!strcmp(argv[i], "-A"))
			autoov = 1;
		else if (!strcmp(argv[i], "-Z")) {
			if (++nov > NOVL)
				die("more than 15 overlays", 0);
			cur = nov;
			if (!lookup("__ovcall")->def)
				lookup("__ovcall")->value = 1;	/* wanted from libc */
		} else if (!strcmp(argv[i], "-Y"))
			cur = 0;
		else {
			input(argv[i]);
			n++;
		}
	if (!n) {
		fprintf(stderr, "usage: ld [-A] [-o a.out] file.o ... [-Z file.o ... [-Y file.o ...]] library.a ...\n");
		return 1;
	}
	if (autoov && !nov)
		autooverlay();
	layout();
	if (errors || undefined)
		return 1;
	if (!(out = fopen(name, "w")))
		die("cannot create", name);
	put16(out, nov ? 0431 : 0411);
	put16(out, nov ? CLICK(tsz[0] + (long)STUB * nstub) : tsz[0]);
	put16(out, dsize);
	put16(out, bsize);
	put16(out, 0);
	put16(out, 0);		/* entry */
	put16(out, 0);
	put16(out, 1);		/* no relocation */
	if (nov) {		/* struct ovlhdr: how many, and their sizes */
		put16(out, nov);
		for (i = 1; i <= NOVL; i++)
			put16(out, i <= nov ? CLICK(tsz[i]) : 0);
	}
	for (i = 0; i <= nov; i++) {	/* each part a whole number of clicks */
		for (o = objects; o; o = o->next)
			if (o->ov == i)
				segment(out, o, 0);
		if (!i && nov)
			stubs(out);
		if (nov)
			pad(out, CLICK(tsz[i] + (i ? 0L : (long)STUB * nstub)) - tsz[i] - (i ? 0L : (long)STUB * nstub));
	}
	for (o = objects; o; o = o->next)
		segment(out, o, 1);
	if (ferror(out) | fclose(out)) {
		remove(name);
		die("write error", name);
	}
	chmod(name, 0755);
	return 0;
}
