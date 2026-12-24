/* config - a full-screen editor for the machine's setup: TCP/IP (/etc/net and the
 * network programs started from /etc/rc), DECnet (/etc/decnet and dnetd), and what
 * is attached to each serial line (a login, or the TU58 drive: /etc/ttys and tu58d), and
 * the remote directories mounted at boot (/etc/mounts, which mount -a reads), and the
 * cluster (clusterd at boot, /etc/cluster and /etc/hostname).
 *
 * Drawn with the tui library (docs/tui.md): up/down pick a setting, Enter changes it
 * (a list of choices, or a field to type in), space steps through the choices, Tab or
 * left/right change page, F2 or s saves, Alt-X or q quits; F10 opens the menu.  Root only.  The lines config makes in /etc/rc sit between two
 * marker comments; other lines of /etc/rc are kept as they are.  A line that holds
 * only commands config knows (modload of xu or xq, netd, telnetd, httpd, ftpd, dnetd, clusterd, tu58d
 * with -l and -b, mount -a) is taken over by it.  Changes take effect at the next boot. */
#include <libc.h>
#include <tui.h>
#include <ctype.h>
#include <strings.h>

enum { E_ETH, E_MODE, E_IP, E_MASK, E_GW, E_DNS, E_NETD, E_TELNETD, E_HTTPD, E_BBS, E_FTPD,
       E_DNETD, E_DNADDR, E_DNNAME,
       E_CON, E_TTY0, E_TTY7 = E_TTY0 + 7, E_S1, E_S3 = E_S1 + 2, E_BAUD,
       E_M0, E_MLAST = E_M0 + 3 * 4 - 1,
       E_CLUSTERD, E_HOST, E_CLNAME, E_CLKEY, E_CLROOT, NR };
#define NMOUNT 4		/* each: source, directory, options */
#define NPORT 12
enum { V_NONE, V_IP, V_IPOPT, V_DNADDR, V_DNNAME, V_BAUD, V_MSRC, V_MDIR, V_MOPT, V_HOST, V_CLNAME, V_CLKEY };
#define BEGIN "# --- config: written by config, edit with it ---"
#define END "# --- end config ---"

#define BBS "telnetd -b -u bbs -l /bin/bbs 2323"

static const char *const pname[NPORT] = {"console", "tty0", "tty1", "tty2", "tty3", "tty4",
	"tty5", "tty6", "tty7", "ttyS1", "ttyS2", "ttyS3"};

struct row {
	const char *label, *choices, *help;
	char v[48];
	char page, check;
};
static struct row r[NR];
static char tu58line[16] = "ttyS3";
static char out[2048];
static int nout, dirty, page, sel;
#define NPAGE 5
static const char *const pagename[NPAGE] = {"TCP/IP", "DECnet", "Serial lines", "Mounts", "Cluster"};
static const int plo[NPAGE] = {E_ETH, E_DNETD, E_CON, E_M0, E_CLUSTERD},
		 phi[NPAGE] = {E_FTPD, E_DNNAME, E_BAUD, E_MLAST, E_CLROOT};

static void def(int i, const char *label, const char *choices, const char *v, int pg, int chk,
		const char *help)
{
	r[i].label = label, r[i].choices = choices, r[i].page = pg, r[i].check = chk;
	r[i].help = help;
	strcpy(r[i].v, v);
}

static void ap(const char *fmt, ...)
{
	va_list a;
	va_start(a, fmt);
	if (nout < (int)sizeof out)
		nout += vsnprintf(out + nout, sizeof out - nout, fmt, a);
	va_end(a);
}

static int readfile(const char *path, char *buf, int max)
{
	int fd, n = 0, k;
	buf[0] = 0;
	if ((fd = open(path, O_RDONLY)) < 0)
		return -1;
	while (n < max - 1 && (k = read(fd, buf + n, max - 1 - n)) > 0)
		n += k;
	close(fd);
	buf[n] = 0;
	return n;
}

static int writefile_mode(const char *path, int mode)
{
	char t[40];
	int fd, ok;
	strcpy(t, path);
	strcat(t, ".new");
	if ((fd = open(t, O_WRONLY | O_CREAT | O_TRUNC, mode)) < 0)
		return -1;
	ok = write(fd, out, nout) == nout;
	if (close(fd) < 0 || !ok || rename(t, path) < 0) {
		unlink(t);
		return -1;
	}
	return 0;
}
static int writefile(const char *path) { return writefile_mode(path, 0644); }

/* The next line of buf from *p, without its newline; 0 at the end. */
static char *nextline(char **p)
{
	char *s = *p, *e;
	if (!*s)
		return 0;
	if ((e = strchr(s, '\n')) != NULL)
		*e++ = 0;
	else
		e = s + strlen(s);
	*p = e;
	return s;
}
static char *trim(char *s)
{
	char *e;
	while (*s == ' ' || *s == '\t')
		s++;
	e = s + strlen(s);
	while (e > s && (e[-1] == ' ' || e[-1] == '\t' || e[-1] == '\r'))
		*--e = 0;
	return s;
}
static void setv(int i, const char *s)
{
	strncpy(r[i].v, s, sizeof r[i].v - 1);
	r[i].v[sizeof r[i].v - 1] = 0;
}

static int portidx(const char *name)
{
	int i;
	for (i = 0; i < NPORT; i++)
		if (!strcmp(name, pname[i]))
			return i;
	return -1;
}

/* ---- reading the setup ---- */

static void load_net(void)
{
	static char b[512];
	char *p = b, *l, *a[4];
	int n = 0;
	readfile("/etc/net", b, sizeof b);
	while ((l = nextline(&p)) != NULL && n < 4) {
		l = trim(l);
		if (*l && *l != '#')
			a[n++] = l;
	}
	if (n && !strcmp(a[0], "dhcp"))
		setv(E_MODE, "dhcp");
	else
		setv(E_MODE, "static");
	if (n && strcmp(a[0], "dhcp"))
		setv(E_IP, a[0]);
	setv(E_MASK, n > 1 ? a[1] : "");
	setv(E_GW, n > 2 ? a[2] : "");
	setv(E_DNS, n > 3 ? a[3] : "");
	if (!n)
		setv(E_IP, "10.0.2.15"), setv(E_MASK, "255.255.255.0"), setv(E_GW, "10.0.2.2"),
		setv(E_DNS, "10.0.2.3");
}

static void load_decnet(void)
{
	static char b[512];
	char *p = b, *l, *sp;
	readfile("/etc/decnet", b, sizeof b);
	while ((l = nextline(&p)) != NULL) {
		l = trim(l);
		if (!*l || *l == '#')
			continue;
		if ((sp = strpbrk(l, " \t")) != NULL) {
			*sp++ = 0;
			setv(E_DNNAME, trim(sp));
		}
		setv(E_DNADDR, l);
		break;
	}
}

/* The next word of a line of /etc/mounts, where spaces inside "" belong to it
 * (NODE"user password"::); 0 at the end of the line or at a #. */
static char *mword(char **p)
{
	char *s = *p, *w;
	int q = 0;
	while (*s == ' ' || *s == '\t' || *s == '\r')
		s++;
	if (!*s || *s == '#')
		return 0;
	for (w = s; *s && (q || (*s != ' ' && *s != '\t' && *s != '\r')); s++)
		if (*s == '"')
			q = !q;
	if (*s)
		*s++ = 0;
	*p = s;
	return w;
}

static void load_mounts(void)
{
	static char b[1024];
	char *p = b, *l, *w;
	int n = 0, k;
	readfile("/etc/mounts", b, sizeof b);
	while ((l = nextline(&p)) != NULL && n < NMOUNT) {
		for (k = 0; k < 3 && (w = mword(&l)) != NULL; k++)
			setv(E_M0 + 3 * n + k, w);
		if (k >= 2)
			n++;
		else if (k)
			setv(E_M0 + 3 * n, "");
	}
}

/* Is every command of this /etc/rc line one that config writes?  Apply it if so. */
static int rcline(char *line, int apply)
{
	char c[160], *seg, *s, *w;
	int known = 1, any = 0;
	strncpy(c, line, sizeof c - 1);
	c[sizeof c - 1] = 0;
	for (s = c; *s; s++)
		if (*s == '&' || *s == ';')
			*s = 0;
	for (seg = c; seg < c + strlen(line) && seg < c + sizeof c; seg += strlen(seg) + 1) {
		seg = trim(seg);
		if (!*seg)
			continue;
		any = 1;
		if (!strcmp(seg, "modload /lib/xu.mod")) {
			if (apply) setv(E_ETH, "xu");
		} else if (!strcmp(seg, "modload /lib/xq.mod")) {
			if (apply) setv(E_ETH, "xq");
		} else if (!strcmp(seg, "netd")) {
			if (apply) setv(E_NETD, "on");
		} else if (!strcmp(seg, "telnetd")) {
			if (apply) setv(E_TELNETD, "on");
		} else if (!strcmp(seg, BBS)) {
			if (apply) setv(E_BBS, "on");
		} else if (!strcmp(seg, "httpd")) {
			if (apply) setv(E_HTTPD, "on");
		} else if (!strcmp(seg, "ftpd")) {
			if (apply) setv(E_FTPD, "on");
		} else if (!strcmp(seg, "dnetd")) {
			if (apply) setv(E_DNETD, "on");
		} else if (!strcmp(seg, "clusterd")) {
			if (apply) setv(E_CLUSTERD, "on");
		} else if (!strcmp(seg, "mount -a")) {
			;		/* written when there are mounts */
		} else if (!strncmp(seg, "tu58d", 5) && (seg[5] == ' ' || !seg[5])) {
			char *tok, *sv, tmp[80];
			int ok = 1;
			strncpy(tmp, seg + 5, sizeof tmp - 1);
			tmp[sizeof tmp - 1] = 0;
			for (tok = strtok_r(tmp, " \t", &sv); tok; tok = strtok_r(NULL, " \t", &sv)) {
				if (!strcmp(tok, "-l") || !strcmp(tok, "-b")) {
					char o = tok[1];
					if (!(w = strtok_r(NULL, " \t", &sv))) { ok = 0; break; }
					if (apply && o == 'l' && !strncmp(w, "/dev/", 5))
						strncpy(tu58line, w + 5, sizeof tu58line - 1);
					else if (o == 'l' && strncmp(w, "/dev/", 5))
						ok = 0;
					else if (apply && o == 'b')
						setv(E_BAUD, w);
				} else
					ok = 0;
			}
			if (!ok) known = 0;
			else if (apply && portidx(tu58line) >= 0) setv(E_CON + portidx(tu58line), "tu58");
		} else
			known = 0;
	}
	return any && known;
}

static void load_rc(void)
{
	static char b[2048];
	char *p = b, *l, t[200];
	readfile("/etc/rc", b, sizeof b);
	while ((l = nextline(&p)) != NULL) {
		strncpy(t, l, sizeof t - 1);
		t[sizeof t - 1] = 0;
		if (trim(t)[0] != '#' && rcline(l, 0))
			rcline(l, 1);
	}
}

static void load_ttys(void)
{
	static char b[1024];
	char *p = b, *l, *name;
	int i;
	readfile("/etc/ttys", b, sizeof b);
	for (i = 0; i < NPORT; i++)
		setv(E_CON + i, "off");
	while ((l = nextline(&p)) != NULL) {
		name = trim(l);
		i = portidx(*name == '#' ? trim(name + 1) : name);
		if (i >= 0 && *name != '#')
			setv(E_CON + i, "getty");
	}
	setv(E_CON, "getty");
}

static void load_cluster(void)
{
	static char b[1024];
	char *p = b, *l, *v;
	setv(E_CLNAME, "pdp11");
	setv(E_CLKEY, "");
	setv(E_CLROOT, "off");
	readfile("/etc/cluster", b, sizeof b);
	while ((l = nextline(&p)) != NULL) {
		l = trim(l);
		if (!*l || *l == '#')
			continue;
		if ((v = strpbrk(l, " \t")) != NULL)
			*v++ = 0, v = trim(v);
		else
			v = l + strlen(l);
		if (!strcmp(l, "name") && *v)
			setv(E_CLNAME, v);
		else if (!strcmp(l, "key"))
			setv(E_CLKEY, v);
		else if (!strcmp(l, "root"))
			setv(E_CLROOT, *v == 'y' ? "on" : "off");
	}
	p = b;
	b[0] = 0;
	readfile("/etc/hostname", b, sizeof b);
	l = nextline(&p);
	setv(E_HOST, l ? trim(l) : "");
}

static void load(void)
{
	int i;
	def(E_ETH, "Ethernet driver", "xu|xq|none", "none", 0, 0,
	    "xu: DELUA/DEUNA (Unibus); xq: DEQNA/DELQA (Q-bus); none: no network card");
	def(E_MODE, "Address mode", "static|dhcp", "static", 0, 0, "dhcp asks the network; static uses the lines below");
	def(E_IP, "Address", 0, "", 0, V_IP, "this machine's IP address, such as 192.168.1.20");
	def(E_MASK, "Netmask", 0, "", 0, V_IP, "such as 255.255.255.0");
	def(E_GW, "Gateway", 0, "", 0, V_IP, "the router, such as 192.168.1.1");
	def(E_DNS, "Name server", 0, "", 0, V_IPOPT, "optional");
	def(E_NETD, "netd", "on|off", "off", 0, 0, "the TCP/IP stack; the others need it");
	def(E_TELNETD, "telnetd", "on|off", "off", 0, 0, "logins over the network");
	def(E_HTTPD, "httpd", "on|off", "off", 0, 0, "the web server");
	def(E_BBS, "BBS (port 2323)", "on|off", "off", 0, 0, "the bulletin board; set it up first with bbsadm -i");
	def(E_FTPD, "ftpd", "on|off", "off", 0, 0, "the file transfer server");
	def(E_DNETD, "dnetd", "on|off", "off", 1, 0, "DECnet; needs an Ethernet driver");
	def(E_DNADDR, "Address", 0, "", 1, V_DNADDR, "area.node as 63.152, or AUTO: ask a MOP load server for it");
	def(E_DNNAME, "Node name", 0, "", 1, V_DNNAME, "1-6 letters and digits, with a letter, as PDPOS");
	for (i = 0; i < NPORT; i++)
		def(E_CON + i, pname[i], i ? "getty|off|tu58" : "getty", "off", 2, 0,
		    "getty: a login here; off: nothing; tu58: the TU58 drive, served by tu58d");
	def(E_BAUD, "TU58 timeout speed", 0, "38400", 2, V_BAUD,
	    "tu58d -b: baud for its waits; the line's own speed is set by the hardware");
	for (i = 0; i < NMOUNT; i++) {
		static char lab[NMOUNT][12];
		snprintf(lab[i], sizeof lab[i], "Mount %d", i + 1);
		def(E_M0 + 3 * i, lab[i], 0, "", 3, V_MSRC,
		    "host:/path (NFS), ftp://host/path or NODE\"user password\"::dir (DECnet); empty: none");
		def(E_M0 + 3 * i + 1, "  on directory", 0, "", 3, V_MDIR,
		    "where it appears, a full path such as /mnt/files; made if not there");
		def(E_M0 + 3 * i + 2, "  Mount options", 0, "", 3, V_MOPT,
		    "optional, as uid=1000,gid=1000 (who to be on the server)");
	}
	def(E_CLUSTERD, "clusterd", "on|off", "off", 4, 0,
	    "finds the other machines on the network; crun and cpar then run programs on them");
	def(E_HOST, "Host name", 0, "", 4, V_HOST,
	    "this machine's name in the cluster, in /etc/hostname: each needs its own (empty: unchanged)");
	def(E_CLNAME, "Cluster name", 0, "pdp11", 4, V_CLNAME, "only machines with the same name join; up to 11 letters, digits, - and _");
	def(E_CLKEY, "Key", 0, "", 4, V_CLKEY,
	    "the same on every machine; with it they run programs for each other. Empty: only seen");
	def(E_CLROOT, "Run as root", "on|off", "off", 4, 0, "let root on another machine run programs here as root; needs a key");
	load_net();
	load_decnet();
	load_rc();
	load_ttys();
	load_mounts();
	load_cluster();
}

/* ---- checking and writing ---- */

static int ipok(const char *s)
{
	int i, v, d;
	for (i = 0; i < 4; i++) {
		if (!isdigit((unsigned char)*s))
			return 0;
		for (v = d = 0; isdigit((unsigned char)*s); s++, d++)
			v = v * 10 + *s - '0', v = v > 999 ? 999 : v;
		if (v > 255 || d > 3 || (i < 3 && *s++ != '.'))
			return 0;
	}
	return !*s;
}
static int dnok(const char *s)
{
	long a = 0, n = 0;
	if (!isdigit((unsigned char)*s))
		return 0;
	for (; isdigit((unsigned char)*s); s++)
		a = a * 10 + *s - '0', a = a > 999 ? 999 : a;
	if (*s++ != '.' || !isdigit((unsigned char)*s))
		return 0;
	for (; isdigit((unsigned char)*s); s++)
		n = n * 10 + *s - '0', n = n > 9999 ? 9999 : n;
	return !*s && a >= 1 && a <= 63 && n >= 1 && n <= 1023;
}
static int isauto(const char *s) { return !strcasecmp(s, "AUTO"); }
static int nameok(const char *s)
{
	int i, al = 0;
	for (i = 0; s[i]; i++) {
		if (!isalnum((unsigned char)s[i]))
			return 0;
		al |= isalpha((unsigned char)s[i]);
	}
	return i >= 1 && i <= 6 && al;
}
static int namechars(const char *s, int min, int max)
{
	int i;
	for (i = 0; s[i]; i++)
		if (!isalnum((unsigned char)s[i]) && s[i] != '-' && s[i] != '_')
			return 0;
	return i >= min && i <= max;
}
static int keyok(const char *s)
{
	int i;
	for (i = 0; s[i]; i++)
		if (s[i] <= ' ' || s[i] >= 127 || s[i] == '#')
			return 0;
	return i <= 32;
}
static int valid(int i)
{
	const char *v = r[i].v;
	switch (r[i].check) {
	case V_IP: return ipok(v);
	case V_IPOPT: return !*v || ipok(v);
	case V_DNADDR: return !*v || isauto(v) || dnok(v);
	case V_DNNAME: return !*v || nameok(v);
	case V_BAUD: return atol(v) >= 300 && atol(v) <= 38400;
	case V_MSRC: return !*v || strstr(v, "::") || (strstr(v, ":/") && !strpbrk(v, " \t\""));
	case V_MDIR: return !*v || (*v == '/' && v[1] && !strpbrk(v, " \t\"#"));
	case V_MOPT: return !strpbrk(v, " \t\"#");
	case V_HOST: return namechars(v, 0, 15);
	case V_CLNAME: return namechars(v, 1, 11);
	case V_CLKEY: return keyok(v);
	}
	return 1;
}
static const char *on(int i) { return !strcmp(r[i].v, "on") ? "" : 0; }

/* Why this setup cannot be saved, or 0. */
static const char *problem(int *where)
{
	int i, tu = 0, dhcp = !strcmp(r[E_MODE].v, "dhcp");
	for (i = 0; i < NR; i++) {
		*where = i;
		if (i >= E_IP && i <= E_GW && dhcp)
			continue;
		if (!valid(i))
			return "that setting is not valid; see the line at the bottom";
	}
	*where = E_ETH;
	if (!strcmp(r[E_ETH].v, "none") && (on(E_NETD) || on(E_TELNETD) || on(E_HTTPD) || on(E_BBS) ||
					    on(E_FTPD) || on(E_DNETD) || on(E_CLUSTERD)))
		return "netd, telnetd, httpd, the BBS, ftpd, dnetd and clusterd need an Ethernet driver";
	*where = E_NETD;
	if ((on(E_TELNETD) || on(E_HTTPD) || on(E_BBS) || on(E_FTPD)) && !on(E_NETD))
		return "telnetd, httpd, the BBS and ftpd need netd";
	*where = E_CLUSTERD;
	if (on(E_CLUSTERD) && !on(E_NETD))
		return "clusterd needs netd (on the TCP/IP page)";
	*where = E_CLROOT;
	if (on(E_CLROOT) && !*r[E_CLKEY].v)
		return "running as root needs a key";
	*where = E_BBS;
	if (on(E_BBS) && access("/bbs/users.dat", F_OK) < 0)
		return "the BBS is not set up yet: run bbsadm -i first";
	*where = E_DNADDR;
	if (on(E_DNETD) && (!*r[E_DNADDR].v || (!*r[E_DNNAME].v && !isauto(r[E_DNADDR].v))))
		return "dnetd needs a DECnet address and a node name";
	for (i = 0; i < NPORT; i++)
		tu += !strcmp(r[E_CON + i].v, "tu58");
	*where = E_CON;
	if (tu > 1)
		return "only one line can have the TU58";
	for (i = 0; i < NMOUNT; i++) {
		const char *s = r[E_M0 + 3 * i].v, *d = r[E_M0 + 3 * i + 1].v;
		int j;
		*where = E_M0 + 3 * i;
		if (!*s && !*d && !*r[E_M0 + 3 * i + 2].v)
			continue;
		if (!*s || !*d)
			return "a mount needs a source and a directory";
		if (strstr(s, "::") && !on(E_DNETD))
			return "a DECnet mount needs dnetd (on the DECnet page)";
		if (!strstr(s, "::") && !on(E_NETD))
			return "an NFS or FTP mount needs netd (on the TCP/IP page)";
		if (strstr(s, "::") && *r[E_M0 + 3 * i + 2].v)
			return "options are for NFS and FTP mounts only";
		for (j = 0; j < i; j++)
			if (!strcmp(d, r[E_M0 + 3 * j + 1].v))
				return "two mounts on the same directory";
	}
	return 0;
}

/* The files are edited where they stand: each is read again just before it is written,
 * so what a person has put in them since config started, comments and all, stays.
 * Only the lines config manages are replaced. */

/* Replace the data lines (not blank, not #) of a file in turn by vals; more lines than
 * values are dropped, more values are added at the end. */
static int edit_data(const char *path, const char *const *vals, int nv, const char *header)
{
	static char b[2048];
	char *p = b, *l, *t;
	int k = 0;
	nout = 0;
	if (readfile(path, b, sizeof b) <= 0)
		ap("%s", header);
	while ((l = nextline(&p)) != NULL) {
		t = trim(l);
		if (!*t || *t == '#')
			ap("%s\n", l);
		else if (k < nv)
			ap("%s\n", vals[k++]);
	}
	while (k < nv)
		ap("%s\n", vals[k++]);
	return writefile(path);
}

/* /etc/ttys: a port's line becomes its name, or #name; other lines stay. */
static int edit_ttys(void)
{
	static char b[1024];
	char *p = b, *l, *t;
	int i, done[NPORT];
	nout = 0;
	memset(done, 0, sizeof done);
	if (readfile("/etc/ttys", b, sizeof b) <= 0)
		ap("# One line for each line init starts a login on; a # keeps a line out.\n");
	while ((l = nextline(&p)) != NULL) {
		t = trim(l);
		i = portidx(*t == '#' ? trim(t + 1) : t);
		if (i < 0)
			ap("%s\n", l);
		else if (!done[i]) {
			done[i] = 1;
			ap("%s%s\n", strcmp(r[E_CON + i].v, "getty") ? "#" : "", pname[i]);
		}
	}
	for (i = 0; i < NPORT; i++)
		if (!done[i])
			ap("%s%s\n", strcmp(r[E_CON + i].v, "getty") ? "#" : "", pname[i]);
	return writefile("/etc/ttys");
}

/* /etc/mounts: its lines in turn, as edit_data; root only, for the passwords.
 * Not made if there are no mounts. */
static int edit_mounts(void)
{
	static char b[1024], v[NMOUNT][150];
	char *p = b, *l, *t;
	int i, k = 0, n = 0;
	for (i = 0; i < NMOUNT; i++)
		if (*r[E_M0 + 3 * i].v)
			snprintf(v[n++], sizeof v[0], "%s %s%s%s", r[E_M0 + 3 * i].v, r[E_M0 + 3 * i + 1].v,
				 *r[E_M0 + 3 * i + 2].v ? " " : "", r[E_M0 + 3 * i + 2].v);
	nout = 0;
	if (readfile("/etc/mounts", b, sizeof b) < 0) {
		if (!n)
			return 0;
		ap("# Mounted at boot by mount -a: source directory [options]\n");
	}
	while ((l = nextline(&p)) != NULL) {
		t = trim(l);
		if (!*t || *t == '#')
			ap("%s\n", l);
		else if (k < n)
			ap("%s\n", v[k++]);
	}
	while (k < n)
		ap("%s\n", v[k++]);
	if (writefile_mode("/etc/mounts", 0600) < 0)
		return -1;
	return chmod("/etc/mounts", 0600);
}

/* The block of /etc/rc that config owns. */
static void rcblock(void)
{
	char chain[160];
	int i, tu = -1, first = 1;
	static const int svc[7] = {E_NETD, E_TELNETD, E_HTTPD, E_BBS, E_FTPD, E_DNETD, E_CLUSTERD};
	static const char *const sn[7] = {"netd", "telnetd", "httpd", BBS, "ftpd", "dnetd", "clusterd"};
	ap("%s\n", BEGIN);
	chain[0] = 0;
	if (strcmp(r[E_ETH].v, "none"))
		snprintf(chain, sizeof chain, "modload /lib/%s.mod", r[E_ETH].v), first = 0;
	for (i = 0; i < 7; i++)
		if (on(svc[i])) {
			strcat(chain, first ? "" : " && ");
			strcat(chain, sn[i]);
			first = 0;
		}
	if (chain[0])
		ap("%s\n", chain);
	for (i = 0; i < NPORT; i++)
		if (!strcmp(r[E_CON + i].v, "tu58"))
			tu = i;
	if (tu >= 0)
		ap("tu58d -l /dev/%s -b %s\n", pname[tu], r[E_BAUD].v);
	for (i = 0; i < NMOUNT; i++)
		if (*r[E_M0 + 3 * i].v) {
			ap("mount -a &\n");
			break;
		}
	ap("%s\n", END);
}

/* /etc/rc: the old block, or the first line made only of commands config writes, is
 * replaced by the new block; the other lines stay where they are. */
static int edit_rc(void)
{
	static char b[2048];
	char *p = b, *l, *t, c[200];
	int inblock = 0, wrote = 0;
	nout = 0;
	readfile("/etc/rc", b, sizeof b);
	while ((l = nextline(&p)) != NULL) {
		strncpy(c, l, sizeof c - 1);
		c[sizeof c - 1] = 0;
		t = trim(c);
		if (!strcmp(t, BEGIN)) {
			inblock = 1;
			if (!wrote)
				rcblock(), wrote = 1;
		} else if (inblock) {
			if (!strcmp(t, END))
				inblock = 0;
		} else if (*t != '#' && rcline(l, 0)) {
			if (!wrote)
				rcblock(), wrote = 1;
		} else
			ap("%s\n", l);
	}
	if (!wrote)
		rcblock();
	return writefile("/etc/rc");
}

/* /etc/cluster: the name, key and root lines are replaced (no key: no line); the others,
 * and the comments, stay.  Mode 0600: the key is in it. */
static int edit_cluster(void)
{
	static char b[1024];
	char *p = b, *l, c[120], *t, *e;
	int hn = 0, hk = 0, hr = 0;
	nout = 0;
	if (readfile("/etc/cluster", b, sizeof b) <= 0)
		ap("# The cluster, for clusterd, crun and cpar.\n");
	while ((l = nextline(&p)) != NULL) {
		strncpy(c, l, sizeof c - 1);
		c[sizeof c - 1] = 0;
		t = trim(c);
		e = strpbrk(t, " \t");
		if (e)
			*e = 0;
		if (!strcmp(t, "name"))
			ap("name %s\n", r[E_CLNAME].v), hn = 1;
		else if (!strcmp(t, "key")) {
			if (*r[E_CLKEY].v)
				ap("key %s\n", r[E_CLKEY].v);
			hk = 1;
		} else if (!strcmp(t, "root"))
			ap("root %s\n", on(E_CLROOT) ? "yes" : "no"), hr = 1;
		else
			ap("%s\n", l);
	}
	if (!hn)
		ap("name %s\n", r[E_CLNAME].v);
	if (!hk && *r[E_CLKEY].v)
		ap("key %s\n", r[E_CLKEY].v);
	if (!hr)
		ap("root %s\n", on(E_CLROOT) ? "yes" : "no");
	if (writefile_mode("/etc/cluster", 0600) < 0)
		return -1;
	return chmod("/etc/cluster", 0600);
}

static int save(void)
{
	const char *v[4];
	char dn[40];
	int i, n = 0;

	if (!strcmp(r[E_MODE].v, "dhcp"))
		v[n++] = "dhcp";
	else {
		v[n++] = r[E_IP].v, v[n++] = r[E_MASK].v, v[n++] = r[E_GW].v;
		if (*r[E_DNS].v)
			v[n++] = r[E_DNS].v;
	}
	if (edit_data("/etc/net", v, n, "# This machine: address (or \"dhcp\"), netmask, gateway, DNS server.\n") < 0)
		return -1;
	if (*r[E_DNADDR].v) {
		for (i = 0; r[E_DNNAME].v[i]; i++)
			r[E_DNNAME].v[i] = toupper((unsigned char)r[E_DNNAME].v[i]);
		if (isauto(r[E_DNADDR].v))
			strcpy(r[E_DNADDR].v, "AUTO");
		snprintf(dn, sizeof dn, "%s%s%s", r[E_DNADDR].v, *r[E_DNNAME].v ? " " : "",
			 r[E_DNNAME].v);
		v[0] = dn;
		if (edit_data("/etc/decnet", v, 1, "# This node's DECnet address and name, for dnetd: area.node NAME\n") < 0)
			return -1;
	}
	if (edit_ttys() < 0)
		return -1;
	if (edit_mounts() < 0)
		return -1;
	if (edit_cluster() < 0)
		return -1;
	if (*r[E_HOST].v) {
		v[0] = r[E_HOST].v;
		if (edit_data("/etc/hostname", v, 1, "") < 0)
			return -1;
	}
	return edit_rc();
}

/* ---- the screen ---- */

enum { CMD_SAVE = 1, CMD_QUIT, CMD_PAGE };	/* CMD_PAGE + n: page n */

static const struct tui_item filem[] = {
	{"~S~ave", CMD_SAVE, TK_F(2), 0},
	TUI_SEP,
	{"~Q~uit", CMD_QUIT, TK_ALT('x'), 0},
};
static const struct tui_item pagem[] = {
	{"~1~ TCP/IP", CMD_PAGE, TK_F(3), 0},
	{"~2~ DECnet", CMD_PAGE + 1, TK_F(4), 0},
	{"~3~ Serial lines", CMD_PAGE + 2, TK_F(5), 0},
	{"~4~ Mounts", CMD_PAGE + 3, TK_F(6), 0},
	{"~5~ Cluster", CMD_PAGE + 4, TK_F(7), 0},
};
static const struct tui_menu bar[] = {{"~F~ile", filem, 3}, {"~P~age", pagem, NPAGE}};

static const char *const note[NPAGE] = {
	0,
	0,
	"Serial lines: init starts a login on the lines marked getty.\n"
	"The TU58 line must not have one: tu58d serves it instead.",
	"Mounts: made at boot, once the network is up, by mount -a.\n"
	"Kept in /etc/mounts, which only root can read.",
	"Cluster: machines with the same name find each other by broadcast on\n"
	"this network (cluster lists them). With a key, crun and cpar run programs\n"
	"on them. Kept in /etc/cluster, which only root can read.",
};

static tui_win *win;

static void draw(void)
{
	int i, x, y, w = tui_width(win), h = tui_height(win), a;
	char t[48];
	const char *p, *e;

	sprintf(t, "config - %s%s", pagename[page], dirty ? " (changed)" : "");
	tui_retitle(win, t);
	tui_clear(win);
	for (i = x = 0; i < NPAGE; i++) {
		tui_printf(win, x + 1, 0, i == page ? tui_colors.buttonsel : tui_colors.button, " %s ", pagename[i]);
		x += strlen(pagename[i]) + 3;
	}
	for (i = plo[page]; i <= phi[page]; i++) {
		a = i == sel ? tui_colors.inputsel : tui_colors.text;
		y = 2 + i - plo[page];
		tui_fill(win, 1, y, w - 2, 1, ' ', a);
		tui_printf(win, 1, y, a, " %-22s %s", r[i].label, r[i].v[0] ? r[i].v : "-");
	}
	for (p = note[page], y = h - 5; p && *p; p = e + (*e != 0), y++) {
		char l[80];
		int n;
		e = strchr(p, '\n');
		if (!e)
			e = p + strlen(p);
		n = e - p < (int)sizeof l - 1 ? e - p : (int)sizeof l - 1;
		memcpy(l, p, n), l[n] = 0;
		tui_puts(win, 1, y, l, tui_colors.menudim);
	}
	tui_puts(win, 1, h - 1, r[sel].help, tui_colors.hot);
}

static void say(const char *title, const char *text)
{
	tui_msgbox(title, text, TB_OK);
}

/* Edit a text setting; 1 if it changed. */
static int edit(int i)
{
	char b[sizeof r[0].v], old[sizeof r[0].v], p[40];
	sprintf(p, "%s:", r[i].label);
	strcpy(b, r[i].v);
	if (!tui_input("Change setting", p, b, sizeof b) || !strcmp(b, r[i].v))
		return 0;
	strcpy(old, r[i].v);
	strcpy(r[i].v, b);
	if (!valid(i)) {
		strcpy(r[i].v, old);
		say("Not valid", "That value is not valid; the old one is kept.");
		return 0;
	}
	return 1;
}

/* Give a setting a choice; only one serial line may be the TU58's. */
static void choose(int i, const char *v)
{
	setv(i, v);
	if (!strcmp(v, "tu58")) {
		int j;
		for (j = 0; j < NPORT; j++)
			if (E_CON + j != i && !strcmp(r[E_CON + j].v, "tu58"))
				setv(E_CON + j, "getty");
	}
}

/* The choices of a setting, "a|b|c", one at a time: 0 to 7. */
static int choices(int i, char c[8][16])
{
	const char *p = r[i].choices;
	int n = 0;
	while (*p && n < 8) {
		const char *e = strchr(p, '|');
		int l = e ? e - p : (int)strlen(p);
		if (l > 15)
			l = 15;
		memcpy(c[n], p, l), c[n++][l] = 0;
		if (!e)
			break;
		p = e + 1;
	}
	return n;
}

/* Space: the next choice.  Enter: a list to pick from. */
static int change(int i, int step)
{
	char c[8][16];
	const char *v[8];
	int n = choices(i, c), k, cur = 0;

	for (k = 0; k < n; k++) {
		v[k] = c[k];
		if (!strcmp(c[k], r[i].v))
			cur = k;
	}
	if (step)
		k = (cur + 1) % n;
	else if ((k = tui_pick(r[i].label, v, n, cur)) < 0)
		return 0;
	if (k == cur && !step && !strcmp(c[k], r[i].v))
		return 0;
	choose(i, c[k]);
	return 1;
}

/* Check and write; 1 if saved. */
static int dosave(void)
{
	int where;
	const char *why = problem(&where);

	if (why) {
		for (page = 0; where > phi[page]; page++)
			;
		sel = where;
		draw();
		say("Cannot save yet", why);
		return 0;
	}
	if (save() < 0) {
		say("Not saved", "Could not write the files (is the disk full or read-only?)");
		return 0;
	}
	dirty = 0;
	say("Saved", "The changes take effect at the next boot.");
	return 1;
}

int main(void)
{
	int k;

	if (getuid() != 0) {
		fdprintf(2, "config: only root can change the setup\n");
		return 1;
	}
	if (tui_init(0) < 0) {
		fdprintf(2, "config: this needs a terminal\n");
		return 1;
	}
	load();
	sel = plo[0];
	tui_menubar(bar, 2);
	tui_status(" ~Enter~ Change  ~Space~ Next choice  ~Tab~ Page  ~F2~ Save  ~Alt-X~ Quit  ~F10~ Menu");
	win = tui_window(0, 1, tui_cols, tui_rows - 2, "config", TW_SINGLE);
	for (;;) {
		draw();
		k = tui_event(-1);
		if (k >= TK_CMD) {
			k -= TK_CMD;
			if (k == CMD_SAVE)
				k = 's';
			else if (k == CMD_QUIT)
				k = 'q';
			else {
				page = k - CMD_PAGE;
				sel = plo[page];
				continue;
			}
		}
		if (k < 0)		/* hang-up: nothing to ask */
			break;
		if (k == TK_UP && sel > plo[page])
			sel--;
		else if (k == TK_DOWN && sel < phi[page])
			sel++;
		else if (k == TK_HOME)
			sel = plo[page];
		else if (k == TK_END)
			sel = phi[page];
		else if (k == '\t' || k == TK_RIGHT || k == TK_LEFT || k == TK_BTAB) {
			page = (page + (k == TK_LEFT || k == TK_BTAB ? NPAGE - 1 : 1)) % NPAGE;
			sel = plo[page];
		} else if (k == '\n' || k == ' ') {
			if (r[sel].choices ? change(sel, k == ' ') : edit(sel))
				dirty = 1;
		} else if (k == 's' || k == 'S')
			dosave();
		else if (k == 'q' || k == 'Q' || k == TK_ESC) {
			if (dirty) {
				int a = tui_msgbox("Quit", "There are unsaved changes.\nSave them before quitting?", TB_YESNOCANCEL);
				if (a == TR_CANCEL || (a == TR_YES && !dosave()))
					continue;
			}
			break;
		}
	}
	tui_end();
	return 0;
}
