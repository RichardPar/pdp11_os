/* Change a password.  Set-uid root. */
#include <libc.h>

int main(int argc, char **argv)
{
	struct passwd me;
	char user[16], pw[64], pw2[64], salt[9], hash[65], line[160];
	int in, out, i, n, found = 0;
	u32 r;

	if (!getpwuid(getuid(), &me)) {
		fprintf(2, "passwd: who are you?\n");
		return 1;
	}
	strcpy(user, me.name);
	if (argc > 1) {
		if (getuid() && strcmp(argv[1], user)) {
			fprintf(2, "passwd: not permitted\n");
			return 1;
		}
		if (strlen(argv[1]) > 15 || !getpwnam(argv[1], &me)) {
			fprintf(2, "passwd: no such user\n");
			return 1;
		}
		strcpy(user, argv[1]);
	}
	if (getuid()) {
		if (getpass("Old password: ", pw, sizeof pw) < 0 || !pwcheck(user, pw)) {
			fprintf(2, "passwd: incorrect\n");
			return 1;
		}
	}
	if ((n = getpass("New password: ", pw, sizeof pw)) < 4 || n > 23) {
		fprintf(2, "passwd: use 4 to 23 characters\n");
		return 1;
	}
	if (getpass("Again: ", pw2, sizeof pw2) < 0 || strcmp(pw, pw2)) {
		fprintf(2, "passwd: no match\n");
		return 1;
	}
	for (i = 1; i < NSIG; i++)	/* do not die half way */
		signal(i, SIG_IGN);
	umask(077);
	r = time() * 69069UL + getpid();
	for (i = 0; i < 8; i++) {
		r = r * 69069UL + 1;
		salt[i] = "0123456789abcdefghijklmnopqrstuv"[(int)(r >> 27)];
	}
	salt[8] = 0;
	pwhash(hash, salt, pw);
	if ((in = open("/etc/shadow", O_RDONLY)) < 0 ||
	    (out = open("/etc/shadow.new", O_WRONLY | O_CREAT | O_EXCL, 0600)) < 0) {
		fprintf(2, "passwd: busy, try again\n");
		return 1;
	}
	n = strlen(user);
	while (getline(in, line, sizeof line) >= 0) {
		if (!strncmp(line, user, n) && line[n] == ':') {
			found = 1;
			fprintf(out, "%s:%s:%s\n", user, salt, hash);
		} else
			fprintf(out, "%s\n", line);
	}
	if (!found)
		fprintf(out, "%s:%s:%s\n", user, salt, hash);
	/* keep the old file under another name until the new one is in place */
	unlink("/etc/shadow.old");
	if (link("/etc/shadow", "/etc/shadow.old") < 0 || unlink("/etc/shadow") < 0 ||
	    link("/etc/shadow.new", "/etc/shadow") < 0) {
		link("/etc/shadow.old", "/etc/shadow");
		unlink("/etc/shadow.new");
		fprintf(2, "passwd: failed, unchanged\n");
		return 1;
	}
	unlink("/etc/shadow.new");
	unlink("/etc/shadow.old");
	sync();
	printf("password changed\n");
	return 0;
}
