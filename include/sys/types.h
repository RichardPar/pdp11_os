#ifndef SYS_TYPES_H
#define SYS_TYPES_H
typedef unsigned char  u8;
typedef unsigned int   u16;	/* int is 16 bits */
typedef unsigned long  u32;
_Static_assert(sizeof(u16) == 2 && sizeof(u32) == 4, "wrong target ABI");
typedef __SIZE_TYPE__ size_t;
typedef int ssize_t;
typedef long off_t;
typedef long time_t;
typedef long clock_t;
typedef long suseconds_t;
typedef unsigned long useconds_t;
typedef int pid_t;
typedef unsigned uid_t, gid_t, mode_t, dev_t, ino_t, nlink_t;
#endif
