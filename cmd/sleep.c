#include <libc.h>
int main(int argc, char **argv) { return argc > 1 ? sleep(atoi(argv[1])) < 0 : 1; }
