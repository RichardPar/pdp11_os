#ifndef _STDLIB_H
#define _STDLIB_H
#ifndef NULL
#define NULL 0
#endif
char *malloc(), *calloc(), *realloc(), *getenv();
long atol(), strtol();
int atoi(), abs(), rand(), system(), atexit();
void free(), exit(), abort(), srand(), qsort();
#endif
