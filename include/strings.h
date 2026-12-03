#ifndef STRINGS_H
#define STRINGS_H
#include <string.h>
int strcasecmp(const char *, const char *), strncasecmp(const char *, const char *, size_t);
void bzero(void *, size_t);
void bcopy(const void *, void *, size_t);
#endif
