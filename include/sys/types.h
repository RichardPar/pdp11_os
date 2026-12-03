#ifndef SYS_TYPES_H
#define SYS_TYPES_H
typedef unsigned char  u8;
typedef unsigned int   u16;	/* int is 16 bits */
typedef unsigned long  u32;
_Static_assert(sizeof(u16) == 2 && sizeof(u32) == 4, "wrong target ABI");
#endif
