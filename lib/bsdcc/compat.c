/* c1 wants atof for floating constants: not done yet */
#include <libc.h>
float atof(const char *s) { (void)s; write(2, "c1: no floating constants yet\n", 30); exit(1); }
