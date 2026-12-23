/*
 * Copyright (c) 1980 Regents of the University of California.
 * All rights reserved.  The Berkeley software License Agreement
 * specifies the terms and conditions for redistribution.
 *
 *	@(#)dbm.c	5.3 (Berkeley) 85/08/15, from 2.11BSD
 *
 * The old dbm calls, one data base at a time, on ndbm: /lib/libdbm.a, for
 * programs of the native cc (cc prog.c -ldbm).  Built with gcc, but called
 * as that cc calls: a datum argument is its two words, and a datum is
 * returned as the address of a static copy (see lib/libc/ndbm.c).
 */
#include <libc.h>
#include <ndbm.h>

static DBM *cur_db;

static char no_db[] = "dbm: no open database\n";

static datum mk(char *p, int n)
{
	datum d;
	d.dptr = p, d.dsize = n;
	return d;
}

static datum *none(void)
{
	static datum r;
	fdprintf(1, "%s", no_db);
	r.dptr = 0, r.dsize = 0;
	return &r;
}

int dbminit(char *file)
{
	if (cur_db)
		dbm_close(cur_db);
	cur_db = dbm_open(file, O_RDWR, 0);
	if (!cur_db) {
		cur_db = dbm_open(file, O_RDONLY, 0);
		if (!cur_db)
			return -1;
	}
	return 0;
}

void dbmclose(void)
{
	if (cur_db)
		dbm_close(cur_db);
	cur_db = 0;
}

long forder(char *p, int n)
{
	if (!cur_db) {
		fdprintf(1, "%s", no_db);
		return 0L;
	}
	return dbm_forder(cur_db, mk(p, n));
}

datum *fetch(char *p, int n)
{
	return cur_db ? dbm_kfetch(cur_db, p, n) : none();
}

int delete(char *p, int n)
{
	if (!cur_db) {
		fdprintf(1, "%s", no_db);
		return -1;
	}
	if (dbm_rdonly(cur_db))
		return -1;
	return dbm_delete(cur_db, mk(p, n));
}

int store(char *kp, int kn, char *dp, int dn)
{
	if (!cur_db) {
		fdprintf(1, "%s", no_db);
		return -1;
	}
	if (dbm_rdonly(cur_db))
		return -1;
	return dbm_store(cur_db, mk(kp, kn), mk(dp, dn), DBM_REPLACE);
}

datum *firstkey(void)
{
	return cur_db ? dbm_kfirstkey(cur_db) : none();
}

/* The key is not needed: ndbm remembers where it was. */
datum *nextkey(char *p, int n)
{
	(void)p, (void)n;
	return cur_db ? dbm_knextkey(cur_db) : none();
}
