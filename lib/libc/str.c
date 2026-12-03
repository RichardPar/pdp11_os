/* The rest of <string.h>, <strings.h> and <ctype.h>. */
#include <libc.h>
#include <strings.h>
#include <ctype.h>

void *memchr(const void *s, int c, size_t n)
{
	const unsigned char *p = s;
	for (; n; n--, p++)
		if (*p == (unsigned char)c)
			return (void *)p;
	return 0;
}
size_t strnlen(const char *s, size_t n)
{
	size_t i;
	for (i = 0; i < n && s[i]; i++)
		;
	return i;
}
char *strncat(char *d, const char *s, size_t n)
{
	char *p = d + strlen(d);
	while (n-- && *s)
		*p++ = *s++;
	*p = 0;
	return d;
}
char *strndup(const char *s, size_t n)
{
	size_t k = strnlen(s, n);
	char *d = malloc(k + 1);
	if (d) {
		memcpy(d, s, k);
		d[k] = 0;
	}
	return d;
}
char *strdup(const char *s) { return strndup(s, 0xffffu); }
size_t strspn(const char *s, const char *a)
{
	size_t n = 0;
	while (s[n] && strchr(a, s[n]))
		n++;
	return n;
}
size_t strcspn(const char *s, const char *a)
{
	size_t n = 0;
	while (s[n] && !strchr(a, s[n]))
		n++;
	return n;
}
char *strpbrk(const char *s, const char *a)
{
	s += strcspn(s, a);
	return *s ? (char *)s : 0;
}
char *strtok_r(char *s, const char *d, char **save)
{
	char *e;
	if (!s)
		s = *save;
	s += strspn(s, d);
	if (!*s) {
		*save = s;
		return 0;
	}
	e = s + strcspn(s, d);
	if (*e)
		*e++ = 0;
	*save = e;
	return s;
}
char *strtok(char *s, const char *d)
{
	static char *save = "";
	return strtok_r(s, d, &save);
}
int strcoll(const char *a, const char *b) { return strcmp(a, b); }
int strncasecmp(const char *a, const char *b, size_t n)
{
	int c, d;
	for (; n; n--, a++, b++) {
		c = tolower((unsigned char)*a);
		d = tolower((unsigned char)*b);
		if (c != d || !c)
			return c - d;
	}
	return 0;
}
int strcasecmp(const char *a, const char *b) { return strncasecmp(a, b, 0xffffu); }
void bzero(void *p, size_t n) { memset(p, 0, n); }
void bcopy(const void *s, void *d, size_t n) { memmove(d, s, n); }

char *dirname(char *s)
{
	char *p;
	if (!s || !*s || !(p = strrchr(s, '/')))
		return ".";
	while (p > s && *p == '/')
		p--;
	if (p == s && *p == '/')
		return "/";
	p[1] = 0;
	return s;
}

