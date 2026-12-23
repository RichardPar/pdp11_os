/*
 * Copyright (c) 1980 Regents of the University of California.
 * All rights reserved.  The Berkeley software License Agreement
 * specifies the terms and conditions for redistribution.
 *
 *	@(#)dbm.h	5.1 (Berkeley) 3/27/86
 *
 * The old dbm calls, one data base at a time: cc prog.c -ldbm.
 */
#ifndef _DBM_H
#define _DBM_H
#ifndef NULL
#define	NULL	0
#endif

#include <ndbm.h>

int	dbminit(), store(), delete();
void	dbmclose();
long	forder();
datum	fetch();
datum	firstkey();
datum	nextkey();
#endif
