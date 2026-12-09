/* sysinfo: the machine and the system on it. */
#include <libc.h>
#include <sys/utsname.h>
#include <sys/sockreq.h>

static void row(const char *what) { printf("%-10s ", what); }

int main(void)
{
	struct machinfo m;
	struct minfo k;
	struct modinfo d;
	struct utsname u;
	struct timespec t;
	struct ifinfo f;
	char n[16];
	long up;
	int any = 0;

	if (machinfo(&m) < 0 || getmem(&k) < 0) {
		perror("sysinfo");
		return 1;
	}
	uname(&u);
	row("system");
	printf("%s release %s on %s, host %s\n", u.sysname, u.release, u.machine, u.nodename);
	row("cpu");
	if (m.model)
		printf("%s", cpuname(&m, n) + 4);
	else
		printf("PDP-11 with 22-bit memory management");
	printf(", split I/D\n");
	if (m.board) {
		static const char *const kdj[] = { "", "KDJ11-A", "KDJ11-B", "", "KDJ11-D", "KDJ11-E" };
		row("board");
		printf("%s\n", m.board < 6 && kdj[m.board][0] ? kdj[m.board] : "a J-11 board");
	}
	row("bus");
	printf("%s\n", m.dev & D_UBMAP ? "Unibus" : "Q-bus");
	row("fpu");
	printf("%s\n", m.fpu ? "FP11 floating point" : "none (floating point in software)");
	row("cache");
	printf("%s\n", m.dev & D_CACHE ? "yes" : "no");
	row("memory");
	printf("%u KB: kernel %u KB, cache %u KB, programs %u KB, free %u KB\n", m.mem,
	       k.kernel, k.cache, k.total - k.kernel - k.cache - k.free, k.free);
	row("kernel");
	printf("text %u bytes, data %u bytes\n", m.ktext, m.kdata);
	row("clock");
	printf("%s, %u Hz\n", m.dev & D_CLOCK ? "KW11-L line clock" : "none", m.hz);
	row("disks");
	if (m.dev & D_RP)
		printf("RH70/RP"), any = 1;
	if (m.dev & D_RL)
		printf("%sRL11", any ? ", " : ""), any = 1;
	if (m.dev & D_RK)
		printf("%sRK11", any ? ", " : ""), any = 1;
	if (m.dev & D_RA)
		printf("%sMSCP (UDA50)", any ? ", " : ""), any = 1;
	printf("%s\n", any ? "" : "none");
	row("terminals");
	printf("console");
	if (m.dz)
		printf(", DZ11 (%u lines)", m.dz);
	if (m.kl)
		printf(", %u more KL11%s", m.kl, m.kl > 1 ? "s" : "");
	printf(", up to %u pseudo-terminals\n", m.npty);
	row("network");
	if (!(m.dev & (D_XU | D_XQ)))
		printf("none\n");
	else {
		printf(m.dev & D_XQ ? "DELQA/DEQNA" : "DELUA/DEUNA");
		if (getmod(&d) == 0)
			printf(", driver %s loaded", d.name);
		if (ifget(&f) == 0)
			printf(", %u.%u.%u.%u%s", f.addr[0], f.addr[1], f.addr[2], f.addr[3],
			       f.flags & IF_UP ? "" : " (down)");
		printf("\n");
	}
	row("processes");
	printf("%u of %u, %u programs of %u, %u open files of %u\n", k.procs, k.nproc, k.texts, k.ntext, k.files, k.nfile);
	clock_gettime(CLOCK_MONOTONIC, &t);
	up = t.tv_sec;
	row("up");
	if (up >= 86400L)
		printf("%ld day%s, ", up / 86400, up >= 172800L ? "s" : "");
	printf("%ld:%02ld:%02ld\n", up / 3600 % 24, up / 60 % 60, up % 60);
	return 0;
}
