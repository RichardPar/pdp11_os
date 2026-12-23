/* ovtest: a program of more code than 64 KB, in three overlays (part.c,
 * built as ov1, ov2 and ov3) and the base (main.c).  Built on the host
 * (-DHOST) it has no overlays, and prints the same numbers. */
#ifdef HOST
#include <stdint.h>
typedef uint16_t u16;
typedef uint32_t u32;
#else
typedef unsigned u16;
typedef unsigned long u32;
#endif
#include <setjmp.h>

extern jmp_buf jb;
extern volatile int sigs;
extern u32 (*const mix[4])(u32, int);	/* mix[1]..mix[3]: ov1_mix.. */

u32 ov1_mix(u32, int), ov2_mix(u32, int), ov3_mix(u32, int);
u16 ov1_grind(u16), ov2_grind(u16), ov3_grind(u16);
u32 ov1_viaptr(u32), ov2_viaptr(u32), ov3_viaptr(u32);
u32 ov1_try(int), ov2_try(int), ov3_try(int);
void ov1_dive(int), ov2_dive(int), ov3_dive(int);
void ov1_sig(int), ov2_sig(int), ov3_sig(int);
