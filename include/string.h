#ifndef STRING_H
#define STRING_H
#include <sys/types.h>
#ifndef NULL
#define NULL ((void *)0)
#endif
void *memcpy(void *, const void *, size_t), *memmove(void *, const void *, size_t);
void *memset(void *, int, size_t), *memchr(const void *, int, size_t);
int memcmp(const void *, const void *, size_t);
size_t strlen(const char *), strnlen(const char *, size_t);
int strcmp(const char *, const char *), strncmp(const char *, const char *, size_t);
char *strcpy(char *, const char *), *strncpy(char *, const char *, size_t);
char *strcat(char *, const char *), *strncat(char *, const char *, size_t);
char *strchr(const char *, int), *strrchr(const char *, int);
char *strstr(const char *, const char *), *strdup(const char *), *strndup(const char *, size_t);
size_t strspn(const char *, const char *), strcspn(const char *, const char *);
char *strpbrk(const char *, const char *), *strtok(char *, const char *);
char *strtok_r(char *, const char *, char **);
char *strerror(int);
int strcoll(const char *, const char *);
#endif
