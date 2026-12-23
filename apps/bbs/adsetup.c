/* bbsadm's overlay: setting up the BBS, and its upkeep. */
#include "bbsadm.h"

/* ---- upkeep ---- */

void upkeep(void)
{
	static struct dirent de[16];
	struct area a;
	struct stat st;
	char p[90];
	int i, n, k, fd, in, to, went = 0;
	for (i = 0; i < MAXAREA; i++)
		if (rget("areas.dat", i, &a, sizeof a) && a.used && (n = mpurge(i, a.max)) > 0)
			went += n;
	if (lock("log")) {		/* the last 32 KB of the log are enough */
		if (stat("log", &st) == 0 && st.st_size > 65536L && (in = open("log", O_RDONLY)) >= 0) {
			lseek(in, st.st_size - 32768L, SEEK_SET);
			if ((to = open("log.new", O_WRONLY | O_CREAT | O_TRUNC, 0600)) >= 0) {
				n = copyfd(in, to) >= 0;
				close(to);
				if (n) {
					unlink("log");
					link("log.new", "log");
				}
				unlink("log.new");
			}
			close(in);
		}
		unlock("log");
	}
	for (i = 0; i < MAXFAREA; i++)
		fcount(i);
	if ((fd = open("hold", O_RDONLY)) >= 0) {	/* what broken uploads left */
		while ((n = read(fd, de, sizeof de)) > 0)
			for (k = 0; k < n / (int)sizeof de[0]; k++)
				if (de[k].d_ino && !strncmp(de[k].d_name, "up", 2) && !alive(atoi(de[k].d_name + 2))) {
					sprintf(p, "hold/%.14s", de[k].d_name);
					unlink(p);
				}
		close(fd);
	}
	if ((fd = open("lock", O_RDONLY)) >= 0) {
		while ((n = read(fd, de, sizeof de)) > 0)
			for (k = 0; k < n / (int)sizeof de[0]; k++)
				if (de[k].d_ino && de[k].d_name[0] == 'p' && de[k].d_name[1] >= '0' &&
				    de[k].d_name[1] <= '9' && !alive(atoi(de[k].d_name + 1))) {
					sprintf(p, "lock/%.14s", de[k].d_name);
					unlink(p);
				}
		close(fd);
	}
	logmsg("upkeep: %d old messages removed", went);
}

/* ---- file areas from a list: bbsadm -a ----
 *
 * One to a line on the standard input, with | between:
 *	category | name | under | base path | level to see
 *	directory | name | under | path | level to see | level to upload
 * "under" is the name of a category that came before, or the way down to it, with > between the names
 * (the same name may be in several places); or nothing: the top.  The first letter of
 * the kind is enough; lines starting with # are left out.  An area of that name under that
 * category is changed, not added again.  A directory is read for its files, and its FILES.BBS. */

static char *field_(char **p)		/* the next field of a line, without blanks at its ends */
{
	char *s = *p, *e;
	if (!s)
		return "";
	e = strchr(s, '|');
	if (e)
		*e++ = 0;
	*p = e;
	while (*s == ' ' || *s == '\t')
		s++;
	for (e = s + strlen(s); e > s && (e[-1] == ' ' || e[-1] == '\t' || e[-1] == '\r'); )
		*--e = 0;
	return s;
}

int addareas(void)
{
	char l[220], *p, *kind, *name, *above, *path, *rd, *wr;
	struct farea a, x;
	struct stat st;
	int i, j, up, found, line = 0, n = 0, added, described, bad = 0;

	while (fdgetline(0, l, sizeof l) >= 0) {
		line++;
		if (!l[0] || l[0] == '#')
			continue;
		p = l;
		kind = field_(&p), name = field_(&p), above = field_(&p), path = field_(&p), rd = field_(&p), wr = field_(&p);
		clean(name);
		if (!(*kind | 040) || strlen(name) < 1 || strlen(name) >= NAMESZ || path[0] != '/' || strlen(path) >= sizeof a.path ||
		    ((*kind | 040) != 'c' && (*kind | 040) != 'd')) {
			printf("line %d: not a category or directory with a name and a path\n", line);
			bad++;
			continue;
		}
		up = 0;
		if (*above) {			/* a category's name, or a way down: Games > Old > Adventure */
			char *w = above, *nx;
			int first = 1;
			while (w && *w) {
				nx = strchr(w, '>');
				if (nx)
					*nx++ = 0;
				while (*w == ' ')
					w++;
				for (j = strlen(w); j > 0 && w[j - 1] == ' '; )
					w[--j] = 0;
				for (j = 0, i = 0; j < MAXFAREA; j++)
					if (rget("fareas.dat", j, &x, sizeof x) && x.used && x.parent == up &&
					    !strcasecmp(x.name, w))
						i = j + 1;
				if (!i && first)		/* the name alone, if it is somewhere */
					for (j = 0; j < MAXFAREA; j++)
						if (rget("fareas.dat", j, &x, sizeof x) && x.used && !strcasecmp(x.name, w))
							i = j + 1;
				if (!i)
					break;
				up = i;
				first = 0;
				w = nx;
			}
			if (w && *w) {
				printf("line %d: no category %s\n", line, above);
				bad++;
				continue;
			}
		}
		found = -1;
		for (i = 0; i < MAXFAREA; i++)
			if (rget("fareas.dat", i, &x, sizeof x) && x.used && x.parent == up && !strcasecmp(x.name, name))
				found = i;
		if (found < 0)
			for (i = 0; i < MAXFAREA && rget("fareas.dat", i, &x, sizeof x) && x.used; i++)
				;
		else
			i = found;
		if (i == MAXFAREA) {
			printf("line %d: there is no room for another area\n", line);
			bad++;
			continue;
		}
		memset(&a, 0, sizeof a);
		if (found >= 0)
			rget("fareas.dat", i, &a, sizeof a);
		strcpy(a.name, name), strcpy(a.path, path);
		a.kind = (*kind | 040) == 'c' ? FA_SECT : 0;
		a.parent = up;
		a.rd = *rd ? atoi(rd) : 0;
		a.wr = a.kind ? 0 : *wr ? atoi(wr) : 200;
		a.used = 1;
		if (stat(path, &st) < 0 && mkdir(path, 0700) < 0)
			printf("line %d: %s: %s\n", line, path, strerror(errno));
		if (!rput("fareas.dat", i, &a, sizeof a)) {
			printf("line %d: %s could not be saved\n", line, name);
			bad++;
			continue;
		}
		n++;
		printf("%s %s: %s", found >= 0 ? "changed" : "added", a.kind ? "category" : "area", name);
		if (!a.kind) {
			added = scanarea(i, path, &described);
			if (added < 0)
				printf(" (%s cannot be read)", path);
			else
				printf(": %d files added, %d described", added, described);
		}
		printf("\n");
	}
	printf("%d areas set up, %d lines were wrong\n", n, bad);
	return bad != 0;
}

/* ---- setting up ---- */

int tobbs(void)			/* become the user bbs */
{
	struct passwd p;
	if (geteuid())
		return 1;
	if (!getpwnam(BBSUSER, &p) || !p.uid) {
		fdprintf(2, "bbsadm: no user " BBSUSER ": run bbsadm -i first\n");
		return 0;
	}
	return setgid(p.gid) == 0 && setuid(p.uid) == 0;
}

int install(void)
{
	static const struct { const char *name, *desc; u8 rd, wr; } ar[] = {
		{"Mail", "private", 0, 0}, {"General", "anything at all", 0, 10},
		{"PDP-11", "the machines and their systems", 0, 10}, {"DECnet", "nodes and networks", 0, 10},
		{"Sysops", "running this BBS", 200, 200}};
	static const struct { const char *name, *cmd; } dr[] = {
		{"Snake", "snake"}, {"2048", "g2048"}, {"Blackjack", "blackjack"}, {"Hangman", "hangman"},
		{"Hunt the Wumpus", "wump"}, {"Life", "life"}, {"Star Trek (BASIC)", "basic /lib/basic/trek.bas"},
		{"Hamurabi (BASIC)", "basic /lib/basic/hamurabi.bas"}, {"Lunar lander (BASIC)", "basic /lib/basic/lander.bas"}};
	static const char *const dirs[] = {"", "/lock", "/msg", "/node", "/files", "/files/area1", "/text"};
	static struct user u;
	struct passwd p;
	struct area a;
	struct farea f;
	struct door d;
	char b[80], pw[24], pw2[24];
	unsigned uid;
	int i;

	if (getuid()) {
		fdprintf(2, "bbsadm: only root can set the BBS up\n");
		return 1;
	}
	umask(077);
	if (!getpwnam(BBSUSER, &p)) {
		for (uid = 5; uid < 60000u && getpwuid(uid, &p); uid++)
			;
		sprintf(b, BBSUSER ":x:%u:%u:BBS callers:" BBSDIR ":/bin/bbs", uid, uid);
		/* "open": login asks for no password; the BBS does that itself */
		if (pwedit("/etc/shadow", 0600, BBSUSER, BBSUSER ":-:open") < 0 ||
		    pwedit("/etc/passwd", 0644, BBSUSER, b) < 0 || !getpwnam(BBSUSER, &p)) {
			fdprintf(2, "bbsadm: the password file is busy or the disk full\n");
			return 1;
		}
		printf("Added the user " BBSUSER ", uid %u: that name logs in to the BBS without a password.\n", uid);
	}
	if (strcmp(p.shell, "/bin/bbs") || !p.uid) {
		fdprintf(2, "bbsadm: there is another user called " BBSUSER "\n");
		return 1;
	}
	for (i = 0; i < (int)(sizeof dirs / sizeof dirs[0]); i++) {
		sprintf(b, BBSDIR "%s", dirs[i]);
		if (mkdir(b, 0700) < 0 && errno != EEXIST) {
			perror(b);
			return 1;
		}
		chown(b, p.uid, p.gid);
		chmod(b, 0700);
	}
	flush();
	if (!tobbs() || chdir(BBSDIR) < 0)
		return 1;
	cfgload();
	if (access("areas.dat", F_OK) < 0)
		for (i = 0; i < (int)(sizeof ar / sizeof ar[0]); i++) {
			memset(&a, 0, sizeof a);
			strcpy(a.name, ar[i].name), strcpy(a.desc, ar[i].desc);
			a.rd = ar[i].rd, a.wr = ar[i].wr, a.used = 1, a.max = i ? 500 : 0;
			rput("areas.dat", i, &a, sizeof a);
		}
	if (access("doors.dat", F_OK) < 0)
		for (i = 0; i < (int)(sizeof dr / sizeof dr[0]); i++) {
			memset(&d, 0, sizeof d);
			strcpy(d.name, dr[i].name), strcpy(d.cmd, dr[i].cmd);
			d.mins = 20, d.used = 1;
			rput("doors.dat", i, &d, sizeof d);
		}
	if (access("fareas.dat", F_OK) < 0) {
		memset(&f, 0, sizeof f);
		strcpy(f.name, "General"), strcpy(f.path, BBSDIR "/files/area1");
		f.wr = 10, f.used = 1;
		rput("fareas.dat", 0, &f, sizeof f);
	}
	if (access("users.dat", F_OK) < 0) {
		printf("The sysop's name on the BBS: ");
		flush();
		if (fdgetline(0, b, NAMESZ) < 0)
			return 1;
		clean(b);
		if (strlen(b) < 2 || strchr(b, '|') || !strcasecmp(b, "new") || !strcasecmp(b, "all")) {
			fdprintf(2, "bbsadm: that will not do for a name; run bbsadm -i again\n");
			return 1;
		}
		strcpy(u.name, b);
		if (getpass("Password, 4 to 23 characters: ", pw, sizeof pw) < 4 ||
		    getpass("Again: ", pw2, sizeof pw2) < 0 || strcmp(pw, pw2)) {
			fdprintf(2, "bbsadm: too short, or not the same; run bbsadm -i again\n");
			return 1;
		}
		setpass(&u, pw);
		strcpy(u.from, "the console");
		u.level = 255;
		u.rows = 24;
		strcpy(cfg.sysop, u.name);
		if (adduser(&u) < 0 || !cfgsave()) {
			fdprintf(2, "bbsadm: the disk may be full\n");
			return 1;
		}
	}
	printf("The BBS is ready in " BBSDIR ".\n"
	       "  DECnet and serial lines: log in as " BBSUSER ".\n"
	       "  Telnet: telnetd -b -u " BBSUSER " -l /bin/bbs 2323, after netd; config puts it in /etc/rc.\n"
	       "  For /etc/crontab: 30 4 * * * root bbsadm -m\n");
	return 0;
}
