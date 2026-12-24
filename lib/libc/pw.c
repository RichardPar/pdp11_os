/* Password file and password hashing.
 * /etc/passwd: name:x:uid:gid:gecos:home:shell
 * /etc/shadow: name:salt:hash (mode 0600) */
#include <libc.h>

static char *field(char **p)
{
	char *s = *p, *e = s;
	while (*e && *e != ':')
		e++;
	*p = *e ? e + 1 : e;
	*e = 0;
	return s;
}

static int lookup(const char *name, unsigned uid, struct passwd *pw)
{
	char line[160], *p, *n;
	int fd = open("/etc/passwd", O_RDONLY), ok = 0;
	if (fd < 0)
		return 0;
	while (!ok && fdgetline(fd, line, sizeof line) >= 0) {
		p = line;
		n = field(&p);
		if (!*n)
			continue;
		field(&p);
		strncpy(pw->name, n, sizeof pw->name - 1);
		pw->name[sizeof pw->name - 1] = 0;
		n = field(&p);
		if (*n < '0' || *n > '9')	/* never default to uid 0 */
			continue;
		pw->uid = (unsigned)atol(n);
		pw->gid = (unsigned)atol(field(&p));
		field(&p);
		strncpy(pw->home, field(&p), sizeof pw->home - 1);
		pw->home[sizeof pw->home - 1] = 0;
		strncpy(pw->shell, field(&p), sizeof pw->shell - 1);
		pw->shell[sizeof pw->shell - 1] = 0;
		ok = name ? !strcmp(name, pw->name) : uid == pw->uid;
	}
	close(fd);
	return ok;
}
int getpwnam(const char *n, struct passwd *pw) { return lookup(n, 0, pw); }
int getpwuid(unsigned u, struct passwd *pw) { return lookup(NULL, u, pw); }

/* ---- SHA-256 ---- */
static const u32 K[64] = {
	0x428a2f98UL,0x71374491UL,0xb5c0fbcfUL,0xe9b5dba5UL,0x3956c25bUL,0x59f111f1UL,0x923f82a4UL,0xab1c5ed5UL,
	0xd807aa98UL,0x12835b01UL,0x243185beUL,0x550c7dc3UL,0x72be5d74UL,0x80deb1feUL,0x9bdc06a7UL,0xc19bf174UL,
	0xe49b69c1UL,0xefbe4786UL,0x0fc19dc6UL,0x240ca1ccUL,0x2de92c6fUL,0x4a7484aaUL,0x5cb0a9dcUL,0x76f988daUL,
	0x983e5152UL,0xa831c66dUL,0xb00327c8UL,0xbf597fc7UL,0xc6e00bf3UL,0xd5a79147UL,0x06ca6351UL,0x14292967UL,
	0x27b70a85UL,0x2e1b2138UL,0x4d2c6dfcUL,0x53380d13UL,0x650a7354UL,0x766a0abbUL,0x81c2c92eUL,0x92722c85UL,
	0xa2bfe8a1UL,0xa81a664bUL,0xc24b8b70UL,0xc76c51a3UL,0xd192e819UL,0xd6990624UL,0xf40e3585UL,0x106aa070UL,
	0x19a4c116UL,0x1e376c08UL,0x2748774cUL,0x34b0bcb5UL,0x391c0cb3UL,0x4ed8aa4aUL,0x5b9cca4fUL,0x682e6ff3UL,
	0x748f82eeUL,0x78a5636fUL,0x84c87814UL,0x8cc70208UL,0x90befffaUL,0xa4506cebUL,0xbef9a3f7UL,0xc67178f2UL,
};
void sha256block(u32 *h, const u8 *block, const u32 *K);	/* sha256.s */

/* Single-block message: n <= 55. */
static void sha(u8 *out, const u8 *m, int n)
{
	static const u32 iv[8] = { 0x6a09e667UL, 0xbb67ae85UL, 0x3c6ef372UL, 0xa54ff53aUL,
		0x510e527fUL, 0x9b05688cUL, 0x1f83d9abUL, 0x5be0cd19UL };
	u32 h[8];
	u8 b[64];
	int i;
	memcpy(h, iv, sizeof h);
	memset(b, 0, 64);
	memcpy(b, m, n);
	b[n] = 0200;
	b[62] = n >> 5;
	b[63] = n << 3;
	sha256block(h, b, K);
	for (i = 0; i < 8; i++) {
		out[i * 4] = h[i] >> 24;
		out[i * 4 + 1] = h[i] >> 16;
		out[i * 4 + 2] = h[i] >> 8;
		out[i * 4 + 3] = h[i];
	}
}

/* SHA-256 of any length (cluster.c's HMAC): the whole blocks, then the end. */
void sha256(u8 *out, const u8 *m, u16 n)
{
	static const u32 iv[8] = { 0x6a09e667UL, 0xbb67ae85UL, 0x3c6ef372UL, 0xa54ff53aUL,
		0x510e527fUL, 0x9b05688cUL, 0x1f83d9abUL, 0x5be0cd19UL };
	u32 h[8], bits = (u32)n << 3;
	u8 b[128];
	u16 r = n & 63;
	int i, len = r < 56 ? 64 : 128;
	memcpy(h, iv, sizeof h);
	for (; n >= 64; n -= 64, m += 64)
		sha256block(h, m, K);
	memset(b, 0, sizeof b);
	memcpy(b, m, n);
	b[n] = 0200;
	b[len - 4] = bits >> 24;
	b[len - 3] = bits >> 16;
	b[len - 2] = bits >> 8;
	b[len - 1] = bits;
	sha256block(h, b, K);
	if (len == 128)
		sha256block(h, b + 64, K);
	for (i = 0; i < 8; i++) {
		out[i * 4] = h[i] >> 24;
		out[i * 4 + 1] = h[i] >> 16;
		out[i * 4 + 2] = h[i] >> 8;
		out[i * 4 + 3] = h[i];
	}
}

/* h0 = sha(salt pw); then 100 times h = sha(h pw).  Salt is 8 characters,
 * the password at most 23.  Must match tools/mkfs.py. */
void pwhash(char *out, const char *salt, const char *pw)
{
	u8 m[56], h[32];
	int n = strlen(pw), sn = strlen(salt), i;
	if (n > 23)
		n = 23;
	if (sn > 8)
		sn = 8;
	memcpy(m, salt, sn);
	memcpy(m + sn, pw, n);
	sha(h, m, sn + n);
	for (i = 0; i < 100; i++) {
		memcpy(m, h, 32);
		memcpy(m + 32, pw, n);
		sha(h, m, 32 + n);
	}
	for (i = 0; i < 32; i++) {
		*out++ = "0123456789abcdef"[h[i] >> 4];
		*out++ = "0123456789abcdef"[h[i] & 15];
	}
	*out = 0;
}

int pwcheck(const char *user, const char *pw)
{
	char line[120], out[65], *p, *salt, *hash;
	int fd = open("/etc/shadow", O_RDONLY), ok = 0, found = 0, i;
	if (fd >= 0) {
		while (!found && fdgetline(fd, line, sizeof line) >= 0) {
			p = line;
			if (strcmp(field(&p), user))
				continue;
			found = 1;
			salt = field(&p);
			hash = field(&p);
			pwhash(out, salt, pw);
			if (strlen(hash) == 64) {
				for (ok = 1, i = 0; i < 64; i++)
					ok &= out[i] == hash[i];
			}
		}
		close(fd);
	}
	if (!found)	/* same work for unknown users */
		pwhash(out, "xxxxxxxx", pw);
	return ok;
}

/* Does user log in without a password?  Only if the hash in /etc/shadow is the
 * word "open" (bbsadm -i does that for the user bbs, whose shell asks for
 * itself).  pwcheck() refuses such a user: the word is no hash. */
int pwopen(const char *user)
{
	char line[120], *p;
	int fd = open("/etc/shadow", O_RDONLY), ok = 0;
	if (fd < 0)
		return 0;
	while (fdgetline(fd, line, sizeof line) >= 0) {
		p = line;
		if (strcmp(field(&p), user))
			continue;
		field(&p);
		ok = !strcmp(field(&p), "open");
		break;
	}
	close(fd);
	return ok;
}

int getpass(const char *prompt, char *b, int max)
{
	int f = gtty(0), n;
	fdprintf(1, "%s", prompt);
	if (f >= 0)
		stty(0, f & ~T_ECHO);
	n = fdgetline(0, b, max);
	if (f >= 0)
		stty(0, f);
	fdprintf(1, "\n");
	return n;
}

/* Replace user's line in path (append if absent; delete if line is NULL).
 * path.new is both the lock and the new copy; path.old covers the moment
 * when path does not exist (init recovers it after a crash). */
int pwedit(const char *path, int mode, const char *user, const char *line)
{
	char l[200], new[32], old[32];
	int in, out, i, bad = 0, n = strlen(user), m;

	strcpy(new, path);
	strcat(new, ".new");
	strcpy(old, path);
	strcat(old, ".old");
	for (i = 1; i < NSIG; i++)	/* do not die half way */
		signal(i, SIG_IGN);
	m = umask(0);
	out = open(new, O_WRONLY | O_CREAT | O_EXCL, mode);
	umask(m);
	if (out < 0)
		return -1;
	if ((in = open(path, O_RDONLY)) < 0)
		bad = 1;
	while (!bad && fdgetline(in, l, sizeof l) >= 0)
		if (strncmp(l, user, n) || l[n] != ':')
			bad = putline(out, l) < 0;
		else if (line) {
			bad = putline(out, line) < 0;
			line = NULL;
		}
	if (!bad && line)
		bad = putline(out, line) < 0;
	close(in);
	close(out);
	if (!bad) {
		unlink(old);
		bad = link(path, old) < 0 || unlink(path) < 0 || link(new, path) < 0;
		if (bad)
			link(old, path);	/* fails harmlessly if path is there */
	}
	unlink(new);
	if (!bad)
		unlink(old);
	sync();
	return bad ? -1 : 0;
}

int newpass(const char *user)
{
	char pw[64], pw2[64], line[100], salt[9];
	int n, i;
	u32 r;

	if ((n = getpass("New password: ", pw, sizeof pw)) < 4 || n > 23) {
		fdprintf(2, "use 4 to 23 characters\n");
		return -1;
	}
	if (getpass("Again: ", pw2, sizeof pw2) < 0 || strcmp(pw, pw2)) {
		fdprintf(2, "passwords do not match\n");
		return -1;
	}
	r = time(0) * 69069UL + getpid();
	for (i = 0; i < 8; i++) {
		r = r * 69069UL + 1;
		salt[i] = "0123456789abcdefghijklmnopqrstuv"[(int)(r >> 27)];
	}
	salt[8] = 0;
	strcpy(line, user);
	strcat(line, ":");
	strcat(line, salt);
	strcat(line, ":");
	pwhash(line + strlen(line), salt, pw);
	if (pwedit("/etc/shadow", 0600, user, line) < 0) {
		fdprintf(2, "password file busy or disk full, unchanged\n");
		return -1;
	}
	return 0;
}
