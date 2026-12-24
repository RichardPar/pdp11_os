/* cpar [-j jobs] [-r] command [argument ...]: run many commands at once,
 * spread over the machines of the cluster.
 *
 * Each line of the input is one job: it is put where the argument {} is, or
 * at the end.  `ls *.txt | cpar gzip {}`.  Up to -j jobs run at a time
 * (default 4), each on the machine with fewest of ours and most room (-r: not
 * this one).  What they print comes out whole, in the order of the lines.
 * A job whose machine is lost is run again elsewhere, twice at most.  The exit
 * status is how many failed.  Set-user-ID root: see crun(1). */
#include <libc.h>
#include <cluster.h>
#include <arpa/inet.h>

#define WIN 16

static struct job {
	int used, pid, tries, status, fd, done;
	char arg[100], file[24];
	u8 ip[4];
} job[WIN];

static char *cmd[32];
static int ncmd, hole = -1, remote, failed;
static u8 avoid[4];		/* the machine just lost: not that one again */

static void argv_for(struct job *j, char **av)
{
	int i, k = 0;
	for (i = 0; i < ncmd; i++)
		av[k++] = hole == i ? j->arg : cmd[i];
	if (hole < 0)
		av[k++] = j->arg;
	av[k] = 0;
}

/* The machine of ours with fewest jobs, then most free: its name for rexec. */
static const char *place(u8 *ip)
{
	static char name[16];
	struct clmember t[CL_MAX], *m, *best = 0;
	int n, k, load, bl = 0;
	if ((n = cl_members(t, CL_MAX)) <= 0)
		return 0;
	for (m = t; m < t + n; m++) {
		if (m->state == CL_DEAD || !m->exec || m->nproc < m->procs + 3 || (remote && m->state == CL_SELF) ||
		    !memcmp(avoid, m->ip, 4))
			continue;
		for (load = 0, k = 0; k < WIN; k++)
			if (job[k].used && job[k].pid > 0 && !memcmp(job[k].ip, m->ip, 4))
				load++;
		if (!best || load < bl || (load == bl && m->freekb > best->freekb))
			best = m, bl = load;
	}
	if (!best)
		return 0;
	memcpy(ip, best->ip, 4);
	if (best->state == CL_SELF)
		return "self";
	sprintf(name, "%d.%d.%d.%d", best->ip[0], best->ip[1], best->ip[2], best->ip[3]);
	return name;
}

static int start(struct job *j, int id)
{
	char *av[40];
	const char *where;
	int fd;
	if (!(where = place(j->ip))) {
		errno = ENOENT;
		return -1;
	}
	argv_for(j, av);
	sprintf(j->file, "/tmp/cpar.%d.%d", getpid(), id);
	if ((fd = open(j->file, O_RDWR | O_CREAT | O_TRUNC, 0600)) < 0)
		return -1;
	if ((j->pid = rexec(where, av, -1, fd, fd)) < 0) {
		close(fd);
		unlink(j->file);
		return -1;
	}
	j->fd = fd;
	return 0;
}

/* The output of a job that is over, whole. */
static void flush_out(struct job *j)
{
	char b[256];
	int n;
	lseek(j->fd, 0L, SEEK_SET);
	while ((n = read(j->fd, b, sizeof b)) > 0)
		write(1, b, n);
	close(j->fd);
	unlink(j->file);
}

int main(int argc, char **argv)
{
	char line[100];
	int i = 1, jobs = 4, next = 0, show = 0, running = 0, eof = 0, st, pid, id, k;
	char path[64];

	while (i < argc && argv[i][0] == '-' && argv[i][1]) {
		if (!strcmp(argv[i], "-j") && i + 1 < argc)
			jobs = atoi(argv[++i]);
		else if (!strcmp(argv[i], "-r"))
			remote = 1;
		else
			break;
		i++;
	}
	if (i >= argc || argc - i > 30 || jobs < 1) {
		dprintf(2, "usage: cpar [-j jobs] [-r] command [argument ...]\n");
		return 2;
	}
	if (jobs > WIN)
		jobs = WIN;
	for (ncmd = 0; i < argc; i++, ncmd++) {
		cmd[ncmd] = argv[i];
		if (!strcmp(argv[i], "{}"))
			hole = ncmd;
	}
	if (!strchr(cmd[0], '/')) {
		snprintf(path, sizeof path, "/bin/%s", cmd[0]);
		cmd[0] = path;
	}
	signal(SIGPIPE, SIG_IGN);
	if (cl_init() < 0) {
		dprintf(2, "cpar: no key in %s\n", CL_FILE);
		return 255;
	}
	for (;;) {
		/* start what there is room for */
		while (!eof && running < jobs && next - show < WIN) {
			struct job *j = &job[next % WIN];
			if (!fgets(line, sizeof line, stdin)) {
				eof = 1;
				break;
			}
			line[strcspn(line, "\n")] = 0;
			memset(j, 0, sizeof *j);
			strcpy(j->arg, line);
			j->used = 1;
			j->tries = 1;
			if (start(j, next) < 0) {
				dprintf(2, "cpar: %s: %s\n", line, strerror(errno));
				j->pid = 0, j->done = 1, j->status = 255;
				failed++;
			} else
				running++;
			next++;
		}
		/* print what is over, in order */
		while (show < next && job[show % WIN].done) {
			struct job *j = &job[show % WIN];
			if (j->fd > 0)
				flush_out(j);
			j->used = 0;
			show++;
		}
		if (!running && eof && show == next)
			break;
		if (!running)
			continue;
		if ((pid = wait(&st)) < 0) {
			if (errno == EINTR)
				continue;
			break;
		}
		for (id = show; id < next; id++) {
			struct job *j = &job[id % WIN];
			if (j->used && j->pid == pid && !j->done) {
				running--;
				j->status = WIFEXITED(st) ? WEXITSTATUS(st) : 255;
				if (j->status == 255 && j->tries < 3) {	/* the machine was lost: elsewhere */
					close(j->fd);
					unlink(j->file);
					j->tries++;
					memcpy(avoid, j->ip, 4);
					j->pid = 0;
					k = start(j, id);
					memset(avoid, 0, 4);
					if (k == 0) {
						running++;
						break;
					}
				}
				if (j->status)
					failed++;
				j->done = 1;
				break;
			}
		}
	}
	return failed > 255 ? 255 : failed;
}
