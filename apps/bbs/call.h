/* The caller's program, bbs: what its parts share. */
#include "bbs.h"

extern struct user u;			/* who is calling */
extern int uno, node;			/* their record, and this node */

void doing(const char *what);		/* for the list of who is on */
void usave(void);			/* write the caller's record */
long left(void);			/* minutes left; -1: no limit */
int menu(const char *prompt);		/* a key, as a capital */
int number(const char *prompt);		/* -1: none */
int run(char **av, long limit);		/* a program on the caller's terminal: its
					   status, or -1 if it was stopped */
void compose(int area, const char *to, const char *subj, const struct msg *re);
void mail(void), messages(void), files(void);
