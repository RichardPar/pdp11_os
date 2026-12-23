/*
 * Copyright (c) 1983 Regents of the University of California.
 * All rights reserved.  The Berkeley software License Agreement
 * specifies the terms and conditions for redistribution.
 *
 *	@(#)ndbm.c	5.3 (Berkeley) 3/9/86, from 2.11BSD
 *
 * Hashed key data base: name.dir and name.pag, as 2.11BSD writes them.
 * Changed here: ANSI C, and shifts for the divisions by powers of two (a
 * 32-bit division is a call to libgcc).  The algorithm, the hash and the
 * layout of the files are 2.11BSD's.
 *
 * The native cc (2.11BSD's) returns a structure as the address of a static
 * copy in r0, where gcc passes the address of the caller's; dbm_kfetch,
 * dbm_kfirstkey and dbm_knextkey return a datum that way, and its <ndbm.h>
 * names them for dbm_fetch, dbm_firstkey and dbm_nextkey.  A datum passed
 * to a function is the same for both: its two words on the stack.
 */
#include <libc.h>
#include <ndbm.h>

#define BYTESIZ 8

static datum makdatum(char *buf, int n);
static int finddatum(char *buf, datum item);
static int delitem(char *buf, int n);
static int additem(char *buf, datum item, datum item1);
static long dcalchash(datum item);
static void dbm_access(DBM *db, long hash);
static int getbit(DBM *db);
static void setbit(DBM *db);

DBM *dbm_open(const char *file, int flags, int mode)
{
	struct stat statb;
	DBM *db;

	if (strlen(file) + 5 > PBLKSIZ) {
		errno = EINVAL;
		return 0;
	}
	if ((db = malloc(sizeof *db)) == 0) {
		errno = ENOMEM;
		return 0;
	}
	db->dbm_flags = (flags & 03) == O_RDONLY ? _DBM_RDONLY : 0;
	if ((flags & 03) == O_WRONLY)
		flags = (flags & ~03) | O_RDWR;
	strcpy(db->dbm_pagbuf, file);
	strcat(db->dbm_pagbuf, ".pag");
	db->dbm_pagf = open(db->dbm_pagbuf, flags, mode);
	if (db->dbm_pagf < 0)
		goto bad;
	strcpy(db->dbm_pagbuf, file);
	strcat(db->dbm_pagbuf, ".dir");
	db->dbm_dirf = open(db->dbm_pagbuf, flags, mode);
	if (db->dbm_dirf < 0)
		goto bad1;
	fstat(db->dbm_dirf, &statb);
	db->dbm_maxbno = statb.st_size * BYTESIZ - 1;
	db->dbm_pagbno = db->dbm_dirbno = -1;
	return db;
bad1:
	(void)close(db->dbm_pagf);
bad:
	free(db);
	return 0;
}

void dbm_close(DBM *db)
{
	(void)close(db->dbm_dirf);
	(void)close(db->dbm_pagf);
	free(db);
}

long dbm_forder(DBM *db, datum key)
{
	long hash;

	hash = dcalchash(key);
	for (db->dbm_hmask = 0;; db->dbm_hmask = (db->dbm_hmask << 1) + 1) {
		db->dbm_blkno = hash & db->dbm_hmask;
		db->dbm_bitno = db->dbm_blkno + db->dbm_hmask;
		if (getbit(db) == 0)
			break;
	}
	return db->dbm_blkno;
}

datum dbm_fetch(DBM *db, datum key)
{
	int i;
	datum item;

	if (dbm_error(db))
		goto err;
	dbm_access(db, dcalchash(key));
	if ((i = finddatum(db->dbm_pagbuf, key)) >= 0) {
		item = makdatum(db->dbm_pagbuf, i + 1);
		if (item.dptr != NULL)
			return item;
	}
err:
	item.dptr = NULL;
	item.dsize = 0;
	return item;
}

/* Write the page in dbm_pagbuf back as page dbm_blkno. */
static int putpag(DBM *db, long blkno, char *buf)
{
	(void)lseek(db->dbm_pagf, blkno << 10, SEEK_SET);	/* * PBLKSIZ */
	if (write(db->dbm_pagf, buf, PBLKSIZ) != PBLKSIZ) {
		db->dbm_flags |= _DBM_IOERR;
		return -1;
	}
	return 0;
}

int dbm_delete(DBM *db, datum key)
{
	int i;

	if (dbm_error(db))
		return -1;
	if (dbm_rdonly(db)) {
		errno = EPERM;
		return -1;
	}
	dbm_access(db, dcalchash(key));
	if ((i = finddatum(db->dbm_pagbuf, key)) < 0)
		return -1;
	if (!delitem(db->dbm_pagbuf, i)) {
		db->dbm_flags |= _DBM_IOERR;
		return -1;
	}
	db->dbm_pagbno = db->dbm_blkno;
	return putpag(db, db->dbm_blkno, db->dbm_pagbuf);
}

int dbm_store(DBM *db, datum key, datum dat, int replace)
{
	int i;
	datum item, item1;
	char ovfbuf[PBLKSIZ];

	if (dbm_error(db))
		return -1;
	if (dbm_rdonly(db)) {
		errno = EPERM;
		return -1;
	}
loop:
	dbm_access(db, dcalchash(key));
	if ((i = finddatum(db->dbm_pagbuf, key)) >= 0) {
		if (!replace)
			return 1;
		if (!delitem(db->dbm_pagbuf, i)) {
			db->dbm_flags |= _DBM_IOERR;
			return -1;
		}
	}
	if (!additem(db->dbm_pagbuf, key, dat))
		goto split;
	db->dbm_pagbno = db->dbm_blkno;
	return putpag(db, db->dbm_blkno, db->dbm_pagbuf);

split:
	if (key.dsize + dat.dsize + 3 * (int)sizeof(short) >= PBLKSIZ) {
		db->dbm_flags |= _DBM_IOERR;
		errno = ENOSPC;
		return -1;
	}
	memset(ovfbuf, 0, PBLKSIZ);
	for (i = 0;;) {
		item = makdatum(db->dbm_pagbuf, i);
		if (item.dptr == NULL)
			break;
		if (dcalchash(item) & (db->dbm_hmask + 1)) {
			item1 = makdatum(db->dbm_pagbuf, i + 1);
			if (item1.dptr == NULL) {
				fdprintf(2, "ndbm: split not paired\n");
				db->dbm_flags |= _DBM_IOERR;
				break;
			}
			if (!additem(ovfbuf, item, item1) ||
			    !delitem(db->dbm_pagbuf, i)) {
				db->dbm_flags |= _DBM_IOERR;
				return -1;
			}
			continue;
		}
		i += 2;
	}
	db->dbm_pagbno = db->dbm_blkno;
	if (putpag(db, db->dbm_blkno, db->dbm_pagbuf) < 0 ||
	    putpag(db, db->dbm_blkno + db->dbm_hmask + 1, ovfbuf) < 0)
		return -1;
	setbit(db);
	goto loop;
}

/* Read page blkno into dbm_pagbuf, if it is not there. */
static void getpag(DBM *db, long blkno)
{
	if (blkno != db->dbm_pagbno) {
		db->dbm_pagbno = blkno;
		(void)lseek(db->dbm_pagf, blkno << 10, SEEK_SET);
		if (read(db->dbm_pagf, db->dbm_pagbuf, PBLKSIZ) != PBLKSIZ)
			memset(db->dbm_pagbuf, 0, PBLKSIZ);
	}
}

datum dbm_firstkey(DBM *db)
{
	db->dbm_blkptr = 0L;
	db->dbm_keyptr = 0;
	return dbm_nextkey(db);
}

datum dbm_nextkey(DBM *db)
{
	struct stat statb;
	datum item;
	long npag;

	if (dbm_error(db) || fstat(db->dbm_pagf, &statb) < 0)
		goto err;
	npag = statb.st_size >> 10;		/* / PBLKSIZ */
	for (;;) {
		getpag(db, db->dbm_blkptr);
		if (((short *)db->dbm_pagbuf)[0] != 0) {
			item = makdatum(db->dbm_pagbuf, db->dbm_keyptr);
			if (item.dptr != NULL) {
				db->dbm_keyptr += 2;
				return item;
			}
			db->dbm_keyptr = 0;
		}
		if (++db->dbm_blkptr >= npag)
			break;
	}
err:
	item.dptr = NULL;
	item.dsize = 0;
	return item;
}

/* For the native cc: see above. */
datum *dbm_kfetch(DBM *db, char *dptr, int dsize)
{
	static datum r;
	datum k;
	k.dptr = dptr, k.dsize = dsize;
	r = dbm_fetch(db, k);
	return &r;
}

datum *dbm_kfirstkey(DBM *db)
{
	static datum r;
	r = dbm_firstkey(db);
	return &r;
}

datum *dbm_knextkey(DBM *db)
{
	static datum r;
	r = dbm_nextkey(db);
	return &r;
}

static void dbm_access(DBM *db, long hash)
{
	for (db->dbm_hmask = 0;; db->dbm_hmask = (db->dbm_hmask << 1) + 1) {
		db->dbm_blkno = hash & db->dbm_hmask;
		db->dbm_bitno = db->dbm_blkno + db->dbm_hmask;
		if (getbit(db) == 0)
			break;
	}
	getpag(db, db->dbm_blkno);
}

/* The block of the dir file holding bit dbm_bitno, read into dbm_dirbuf;
 * its byte there. */
static int getdir(DBM *db)
{
	long b = db->dbm_bitno >> 12;		/* / BYTESIZ / DBLKSIZ */
	if (b != db->dbm_dirbno) {
		db->dbm_dirbno = b;
		(void)lseek(db->dbm_dirf, b << 9, SEEK_SET);
		if (read(db->dbm_dirf, db->dbm_dirbuf, DBLKSIZ) != DBLKSIZ)
			memset(db->dbm_dirbuf, 0, DBLKSIZ);
	}
	return (int)(db->dbm_bitno >> 3) & (DBLKSIZ - 1);
}

static int getbit(DBM *db)
{
	if (db->dbm_bitno > db->dbm_maxbno)
		return 0;
	return db->dbm_dirbuf[getdir(db)] & (1 << ((int)db->dbm_bitno & 7));
}

static void setbit(DBM *db)
{
	int i;

	if (db->dbm_bitno > db->dbm_maxbno)
		db->dbm_maxbno = db->dbm_bitno;
	i = getdir(db);
	db->dbm_dirbuf[i] |= 1 << ((int)db->dbm_bitno & 7);
	(void)lseek(db->dbm_dirf, db->dbm_dirbno << 9, SEEK_SET);
	if (write(db->dbm_dirf, db->dbm_dirbuf, DBLKSIZ) != DBLKSIZ)
		db->dbm_flags |= _DBM_IOERR;
}

static datum makdatum(char *buf, int n)
{
	short *sp;
	int t;
	datum item;

	sp = (short *)buf;
	if ((unsigned)n >= (unsigned)sp[0]) {
		item.dptr = NULL;
		item.dsize = 0;
		return item;
	}
	t = PBLKSIZ;
	if (n > 0)
		t = sp[n];
	item.dptr = buf + sp[n + 1];
	item.dsize = t - sp[n + 1];
	return item;
}

static int finddatum(char *buf, datum item)
{
	short *sp;
	int i, n, j;

	sp = (short *)buf;
	n = PBLKSIZ;
	for (i = 0, j = sp[0]; i < j; i += 2, n = sp[i]) {
		n -= sp[i + 1];
		if (n != item.dsize)
			continue;
		if (n == 0 || memcmp(&buf[sp[i + 1]], item.dptr, n) == 0)
			return i;
	}
	return -1;
}

static const int hitab[16] = {
	61, 57, 53, 49, 45, 41, 37, 33,
	29, 25, 21, 17, 13,  9,  5,  1,
};
static const long hltab[64] = {
	06100151277L,06106161736L,06452611562L,05001724107L,
	02614772546L,04120731531L,04665262210L,07347467531L,
	06735253126L,06042345173L,03072226605L,01464164730L,
	03247435524L,07652510057L,01546775256L,05714532133L,
	06173260402L,07517101630L,02431460343L,01743245566L,
	00261675137L,02433103631L,03421772437L,04447707466L,
	04435620103L,03757017115L,03641531772L,06767633246L,
	02673230344L,00260612216L,04133454451L,00615531516L,
	06137717526L,02574116560L,02304023373L,07061702261L,
	05153031405L,05322056705L,07401116734L,06552375715L,
	06165233473L,05311063631L,01212221723L,01052267235L,
	06000615237L,01075222665L,06330216006L,04402355630L,
	01451177262L,02000133436L,06025467062L,07121076461L,
	03123433522L,01010635225L,01716177066L,05161746527L,
	01736635071L,06243505026L,03637211610L,01756474365L,
	04723077174L,03642763134L,05750130273L,03655541561L,
};

/* The hash, as 2.11BSD computes it: char is signed there and here. */
static long dcalchash(datum item)
{
	int s, c, j;
	char *cp;
	long hashl;
	int hashi;

	hashl = 0;
	hashi = 0;
	for (cp = item.dptr, s = item.dsize; --s >= 0;) {
		c = *cp++;
		for (j = 0; j < BYTESIZ; j += 4) {
			hashi += hitab[c & 017];
			hashl += hltab[hashi & 63];
			c >>= 4;
		}
	}
	return hashl;
}

/*
 * Delete pairs of items (n & n+1).
 */
static int delitem(char *buf, int n)
{
	short *sp, *sp1;
	int i1, i2;

	sp = (short *)buf;
	i2 = sp[0];
	if ((unsigned)n >= (unsigned)i2 || (n & 1))
		return 0;
	if (n == i2 - 2) {
		sp[0] -= 2;
		return 1;
	}
	i1 = PBLKSIZ;
	if (n > 0)
		i1 = sp[n];
	i1 -= sp[n + 2];
	if (i1 > 0) {
		i2 = sp[i2];
		memmove(&buf[i2 + i1], &buf[i2], sp[n + 2] - i2);
	}
	sp[0] -= 2;
	for (sp1 = sp + sp[0], sp += n + 1; sp <= sp1; sp++)
		sp[0] = sp[2] + i1;
	return 1;
}

/*
 * Add pairs of items (item & item1).
 */
static int additem(char *buf, datum item, datum item1)
{
	short *sp;
	int i1, i2;

	sp = (short *)buf;
	i1 = PBLKSIZ;
	i2 = sp[0];
	if (i2 > 0)
		i1 = sp[i2];
	i1 -= item.dsize + item1.dsize;
	if (i1 <= (int)((i2 + 3) * sizeof(short)))
		return 0;
	sp[0] += 2;
	sp[++i2] = i1 + item1.dsize;
	memcpy(&buf[i1 + item1.dsize], item.dptr, item.dsize);
	sp[++i2] = i1;
	memcpy(&buf[i1], item1.dptr, item1.dsize);
	return 1;
}
