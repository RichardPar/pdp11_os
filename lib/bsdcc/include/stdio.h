/* Headers for the native C compiler: old-style declarations of our libc. */
#ifndef _STDIO_H
#define _STDIO_H
#ifndef NULL
#define NULL 0
#endif
#define EOF (-1)
#define BUFSIZ 512
#define SEEK_SET 0
#define SEEK_CUR 1
#define SEEK_END 2
struct _iobuf { int _opaque; };
typedef struct _iobuf FILE;
extern FILE *stdin, *stdout, *stderr;
FILE *fopen(), *fdopen(), *freopen();
char *fgets();
long ftell();
int fclose(), fflush(), fread(), fwrite(), fseek(), fgetc(), getc(), getchar();
int fputc(), putc(), putchar(), fputs(), puts(), ungetc(), feof(), ferror();
int printf(), fprintf(), sprintf(), sscanf(), remove(), rename();
void rewind(), setbuf(), perror(), clearerr();
#endif
