#ifndef STDIO_H
#define STDIO_H
#include <sys/types.h>
#include <stdarg.h>
#ifndef NULL
#define NULL ((void *)0)
#endif
typedef struct FILE FILE;
extern FILE *stdin, *stdout, *stderr;
#define EOF (-1)
#define BUFSIZ 512
#define FOPEN_MAX 16
#define FILENAME_MAX 128
#define _IOFBF 0
#define _IOLBF 1
#define _IONBF 2
#define SEEK_SET 0
#define SEEK_CUR 1
#define SEEK_END 2
FILE *fopen(const char *, const char *), *fdopen(int, const char *);
FILE *freopen(const char *, const char *, FILE *);
int fclose(FILE *), fflush(FILE *), fileno(FILE *);
int feof(FILE *), ferror(FILE *);
void clearerr(FILE *);
int setvbuf(FILE *, char *, int, size_t);
void setbuf(FILE *, char *);
size_t fread(void *, size_t, size_t, FILE *), fwrite(const void *, size_t, size_t, FILE *);
int fgetc(FILE *), getc(FILE *), getchar(void), ungetc(int, FILE *);
char *fgets(char *, int, FILE *);
int fputc(int, FILE *), putc(int, FILE *), putchar(int);
int fputs(const char *, FILE *), puts(const char *);
ssize_t getline(char **, size_t *, FILE *), getdelim(char **, size_t *, int, FILE *);
int fseek(FILE *, long, int);
long ftell(FILE *);
void rewind(FILE *);
int printf(const char *, ...) __attribute__((format(printf, 1, 2)));
int fprintf(FILE *, const char *, ...) __attribute__((format(printf, 2, 3)));
int dprintf(int, const char *, ...) __attribute__((format(printf, 2, 3)));
int sprintf(char *, const char *, ...) __attribute__((format(printf, 2, 3)));
int snprintf(char *, size_t, const char *, ...) __attribute__((format(printf, 3, 4)));
int vprintf(const char *, va_list), vfprintf(FILE *, const char *, va_list);
int vdprintf(int, const char *, va_list);
int vsprintf(char *, const char *, va_list), vsnprintf(char *, size_t, const char *, va_list);
int sscanf(const char *, const char *, ...);
void perror(const char *);
int remove(const char *), rename(const char *, const char *);
#endif
