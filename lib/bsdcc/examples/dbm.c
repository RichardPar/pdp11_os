/*
 * dbm.c: the hashed key data base, ndbm (in libc) and the old dbm calls.
 *
 *	cc -o dbm dbm.c -ldbm
 *	./dbm [name]		makes name.dir and name.pag (default /tmp/dbmx)
 *
 * Stores N keys, fetches them, replaces and deletes some, lists them all,
 * opens it again read-only, then reads it with dbminit and fetch.
 */
#include <stdio.h>
#include <string.h>
#include <fcntl.h>
#include <dbm.h>

#define N 600

int wrong, checks;

ok(c, what, i)
char *what;
{
	checks++;
	if (!c) {
		wrong++;
		printf("wrong: %s %d\n", what, i);
	}
}

char kb[32], vb[64];

datum
key(i)
{
	datum d;
	sprintf(kb, "key%d", i);
	d.dptr = kb;
	d.dsize = strlen(kb);
	return (d);
}

datum
val(i, r)
{
	datum d;
	sprintf(vb, "%s value of %d", r ? "replaced" : "the", i);
	d.dptr = vb;
	d.dsize = strlen(vb);
	return (d);
}

same(a, b)
datum a, b;
{
	return (a.dptr && a.dsize == b.dsize && !memcmp(a.dptr, b.dptr, a.dsize));
}

main(argc, argv)
char **argv;
{
	DBM *db;
	datum k, v;
	char name[64], *base;
	int i, n, seen[N];

	base = argc > 1 ? argv[1] : "/tmp/dbmx";
	sprintf(name, "%s.dir", base);
	unlink(name);
	sprintf(name, "%s.pag", base);
	unlink(name);

	db = dbm_open(base, O_RDWR | O_CREAT, 0644);
	ok(db != 0, "dbm_open", 0);
	if (db == 0)
		return (1);
	for (i = 0; i < N; i++)
		ok(dbm_store(db, key(i), val(i, 0), DBM_INSERT) == 0, "store", i);
	for (i = 0; i < N; i++)
		ok(same(dbm_fetch(db, key(i)), val(i, 0)), "fetch", i);
	ok(dbm_store(db, key(7), val(7, 1), DBM_INSERT) == 1, "insert over", 7);
	for (i = 0; i < N; i += 2)
		ok(dbm_store(db, key(i), val(i, 1), DBM_REPLACE) == 0, "replace", i);
	for (i = 0; i < N; i += 3)
		ok(dbm_delete(db, key(i)) == 0, "delete", i);
	ok(dbm_delete(db, key(0)) < 0, "delete again", 0);
	ok(dbm_fetch(db, key(N)).dptr == 0, "fetch missing", N);

	for (i = 0; i < N; i++)
		seen[i] = 0;
	n = 0;
	for (k = dbm_firstkey(db); k.dptr; k = dbm_nextkey(db)) {
		memcpy(kb, k.dptr, k.dsize);
		kb[k.dsize] = 0;
		i = atoi(kb + 3);
		ok(i >= 0 && i < N && !seen[i] && i % 3, "listed", i);
		if (i >= 0 && i < N)
			seen[i]++;
		n++;
	}
	ok(n == N - (N + 2) / 3, "count", n);
	ok(!dbm_error(db), "dbm_error", 0);
	dbm_close(db);

	db = dbm_open(base, O_RDONLY, 0);
	ok(db != 0 && dbm_rdonly(db), "read-only", 0);
	if (db) {
		ok(dbm_store(db, key(1), val(1, 0), DBM_REPLACE) < 0, "store refused", 1);
		for (i = 0; i < N; i++) {
			v = dbm_fetch(db, key(i));
			if (i % 3 == 0)
				ok(v.dptr == 0, "deleted", i);
			else
				ok(same(v, val(i, i % 2 == 0)), "kept", i);
		}
		dbm_close(db);
	}

	ok(dbminit(base) == 0, "dbminit", 0);
	ok(same(fetch(key(5)), val(5, 0)), "dbm fetch", 5);
	ok(store(key(N), val(N, 0)) == 0, "dbm store", N);
	ok(same(fetch(key(N)), val(N, 0)), "dbm fetch", N);
	ok(delete(key(N)) == 0, "dbm delete", N);
	n = 0;
	for (k = firstkey(); k.dptr; k = nextkey(k))
		n++;
	ok(n == N - (N + 2) / 3, "dbm count", n);
	dbmclose();

	printf("%d checks, %d wrong\n", checks, wrong);
	return (wrong != 0);
}
