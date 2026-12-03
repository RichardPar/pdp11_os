/* malloc: first fit from a circular free list (Kernighan and Ritchie's), grown with sbrk. */
#include <libc.h>


extern char end;
static char *top;

void *sbrk(int n)
{
	char *o;
	if (!top)
		top = &end;
	o = top;
	n = (n + 1) & ~1;
	if (n && brk(top + n) < 0) {
		errno = ENOMEM;
		return (void *)-1;
	}
	top += n;
	return o;
}

typedef struct hdr { struct hdr *next; size_t size; } Hdr;	/* size in Hdrs */
static Hdr base, *freep;

void free(void *v)
{
	Hdr *b, *p;
	if (!v)
		return;
	b = (Hdr *)v - 1;
	for (p = freep; !(b > p && b < p->next); p = p->next)
		if (p >= p->next && (b > p || b < p->next))
			break;
	if (b + b->size == p->next) {
		b->size += p->next->size;
		b->next = p->next->next;
	} else
		b->next = p->next;
	if (p + p->size == b) {
		p->size += b->size;
		p->next = b->next;
	} else
		p->next = b;
	freep = p;
}

static Hdr *more(size_t n)
{
	char *c;
	Hdr *u;
	size_t k = n < 256 ? 256 : n;
	if ((c = sbrk(k * sizeof(Hdr))) == (char *)-1) {
		k = n;
		if ((c = sbrk(k * sizeof(Hdr))) == (char *)-1)
			return 0;
	}
	u = (Hdr *)c;
	u->size = k;
	free(u + 1);
	return freep;
}

void *malloc(size_t n)
{
	Hdr *p, *prev;
	size_t units;
	if (n > 0xfff0u) {
		errno = ENOMEM;
		return 0;
	}
	units = (n + sizeof(Hdr) - 1) / sizeof(Hdr) + 1;
	if (!(prev = freep)) {
		base.next = freep = prev = &base;
		base.size = 0;
	}
	for (p = prev->next;; prev = p, p = p->next) {
		if (p->size >= units) {
			if (p->size == units)
				prev->next = p->next;
			else {
				p->size -= units;
				p += p->size;
				p->size = units;
			}
			freep = prev;
			return p + 1;
		}
		if (p == freep && !(p = more(units))) {
			errno = ENOMEM;
			return 0;
		}
	}
}

void *calloc(size_t n, size_t size)
{
	void *p;
	if (size && n > 0xfff0u / size)
		return 0;
	if ((p = malloc(n * size)))
		memset(p, 0, n * size);
	return p;
}

void *realloc(void *v, size_t n)
{
	size_t have;
	void *p;
	if (!v)
		return malloc(n);
	if (!n) {
		free(v);
		return 0;
	}
	have = (((Hdr *)v - 1)->size - 1) * sizeof(Hdr);
	if (n <= have)
		return v;
	if ((p = malloc(n))) {
		memcpy(p, v, have);
		free(v);
	}
	return p;
}

