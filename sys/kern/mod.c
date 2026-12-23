/* One loadable module: a network driver, reached through /dev/eth0 (4,0).
 * Its text is mapped at kernel I page 7, after the last KTAIL bytes of the
 * kernel's own text, which may run on into that page (0160000-0163777): the
 * module's memory starts with a copy of them.  Its data goes at MODDATA.  It
 * is linked against one particular kernel, which the checksum identifies. */
#include "kernel.h"

#define KISA7 (*(volatile u16 *)0172356)
#define MODMAGIC 0x4b4d
#define KTAIL 2048u		/* kernel text in page 7: mkdisk.py's KTEXT_MAX */
#define MODTEXT (8192u - KTAIL)	/* linked at 0160000 + KTAIL: the Makefile */
#define MODDATA 0x7400u		/* must match the Makefile and mkdisk.py */
#define MODDMAX (32768u - MODDATA)

extern char etext[], end[];

static const struct module *mod;
static u8 busy, isopen;		/* isopen: how many opens */
static u16 click, tclicks, oldpage, tsize, dsize;

/* Fletcher sum of the kernel text: tools/mkmod.py does the same. */
static void ksum(u16 *a, u16 *b)
{
	u16 w[32], n = (u16)etext, o, i;
	*a = n;
	*b = (u16)end;
	for (o = 0; o < n; o += sizeof w) {
		pcopy(kpa(w), o, sizeof w);
		for (i = 0; i < 32 && o + 2 * i < n; i++) {
			*a += w[i];
			*b += *a;
		}
	}
}

int modload(const char *path)
{
	u16 h[8], a, b;
	struct inode *ip;
	const struct module *m;
	int err;

	if (busy || mod)
		return -EBUSY;
	if (!(ip = namei(path, &err)))
		return err;
	busy = 1;
	click = 0;
	ilock(ip);
	err = -ENOEXEC;
	if ((ip->d.mode & S_IFMT) != S_IFREG || readi(ip, kpa(h), 0, 16) != 16 ||
	    h[0] != MODMAGIC || !h[3] || h[3] > MODTEXT || h[4] > MODDMAX ||
	    h[5] > MODDMAX - h[4] || h[6] < MODDATA || h[6] & 1 ||
	    h[6] + sizeof *m > MODDATA + h[4])
		goto out;
	ksum(&a, &b);
	if (a != h[1] || b != h[2])
		goto out;
	tclicks = CLICKS(KTAIL + h[3]);
	err = -ENOMEM;
	if (!(click = memalloc(tclicks)))
		goto out;
	err = -ENOEXEC;
	memset((void *)MODDATA, 0, MODDMAX);
	pcopy(CPA(click), 0160000UL, KTAIL);	/* the kernel's, mapped 1:1 */
	if (readi(ip, CPA(click) + KTAIL, 16, h[3]) != (int)h[3] ||
	    readi(ip, kpa((void *)MODDATA), 16 + (u32)h[3], h[4]) != (int)h[4])
		goto out;
	tsize = h[3];
	dsize = h[4] + h[5];
	oldpage = KISA7;
	KISA7 = click;
	m = (const struct module *)h[6];
	mod = m;			/* it may interrupt while starting */
	if ((err = m->start())) {
		mod = 0;
		KISA7 = oldpage;
	}
out:
	if (err && click)
		memfree(click, tclicks);
	iunlock(ip);
	iput(ip);
	busy = 0;
	return err;
}

int modunload(void)
{
	if (busy || isopen)
		return -EBUSY;
	if (!mod)
		return -ENODEV;
	busy = 1;
	mod->stop();
	mod = 0;
	KISA7 = oldpage;
	memfree(click, tclicks);
	busy = 0;
	return 0;
}

int modstat(struct modinfo *m)
{
	int i;

	if (!mod || busy)
		return -ENODEV;
	memset(m, 0, sizeof *m);
	for (i = 0; i < DIRSIZ - 1 && mod->name[i]; i++)
		m->name[i] = mod->name[i];
	m->text = tsize;
	m->data = dsize;
	mod->info(m);
	m->open = isopen;
	return 0;
}

void modintr(void)
{
	if (mod)
		mod->intr();
	else
		printf("stray interrupt, vector 120\n");
}

/* ---- /dev/eth0: each opener gets its own copy of every frame received;
 * a read or write is one frame ---- */

int netopen(struct file *f)
{
	int r;
	if (!mod)
		return -ENODEV;
	if (busy)
		return -EBUSY;
	busy = 1;			/* the module may sleep starting the card */
	if ((r = mod->open()) >= 0) {
		f->gen = r;
		isopen++;
	}
	busy = 0;
	return r < 0 ? r : 0;
}
void netclose(struct file *f)
{
	mod->close(f->gen);
	isopen--;
}
int netread(struct file *f, u32 pa, u16 n) { return mod->read(f->gen, pa, n); }
int netwrite(u32 pa, u16 n) { return mod->write(pa, n); }
int netready(struct file *f) { return mod->ready(f->gen); }
int netsetmac(const u8 *m) { return mod && mod->setmac ? mod->setmac(m) : -ENODEV; }
