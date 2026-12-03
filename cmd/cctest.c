/* Compiler self-test.  Built for the host too (-DHOST); the outputs must
 * match.  Each line is a checksum of one operation over edge-case values. */
#ifdef HOST
#include <stdint.h>
#include <stdio.h>
typedef int16_t s16; typedef uint16_t u16; typedef int32_t s32; typedef uint32_t u32;
typedef uint8_t u8; typedef int8_t s8;
#define PRT(n, h) printf("%s %x %x\n", n, (unsigned)((h) >> 16), (unsigned)((h) & 0xffff))
#else
#include <libc.h>
typedef int s16; typedef long s32; typedef signed char s8;
#define PRT(n, h) printf("%s %x %x\n", n, (u16)((h) >> 16), (u16)(h))
#endif
#define NI __attribute__((noinline))

static u32 h;
static void NI mix(u32 v) { h = (h << 5 | h >> 27) ^ v; h += 0x9e3779b9UL; }

static const u32 V[] = { 0, 1, 2, 7, 0x7f, 0x80, 0xff, 0x100, 0x7fff, 0x8000UL, 0x8001UL,
	0xffffUL, 0x10000UL, 0x17fffUL, 0x18000UL, 0x12345678UL, 0x7fffffffUL, 0x80000000UL,
	0x80007fffUL, 0x80008000UL, 0xffff0000UL, 0xffff7fffUL, 0xffff8000UL, 0xfffffffeUL,
	0xffffffffUL, 0x9abcdef0UL };
#define N ((s16)(sizeof V / sizeof V[0]))

#define OP(name, RT, A, B, e) static RT NI name(A a, B b) { return (RT)(e); }
#define CMP(p, T) OP(p##lt, s16, T, T, a < b) OP(p##le, s16, T, T, a <= b) OP(p##gt, s16, T, T, a > b) \
	OP(p##ge, s16, T, T, a >= b) OP(p##eq, s16, T, T, a == b) OP(p##lz, s16, T, T, (a < 0) + 2 * (b >= 0)) \
	OP(p##k, s16, T, T, (a > 5) + 2 * (b <= 100) + 4 * (a != 0) + 8 * (b > 0)) \
	static s16 NI p##br(T a, T b) { s16 r = 0; while (a < b && r < 9) { r++; b >>= 1; } if (a >= b) r += 16; return r; }
CMP(c8_, s8) CMP(cu8_, u8) CMP(c16_, s16) CMP(cu16_, u16) CMP(c32_, s32) CMP(cu32_, u32)
#define SHF(p, T, U) OP(p##l, U, U, s16, a << b) OP(p##r, T, T, s16, a >> b) OP(p##ur, U, U, s16, a >> b) \
	OP(p##r1, T, T, s16, a >> 1) OP(p##r3, T, T, s16, a >> 3) OP(p##r7, T, T, s16, a >> 7) \
	OP(p##u1, U, U, s16, a >> 1) OP(p##u4, U, U, s16, a >> 4) OP(p##u7, U, U, s16, a >> 7) \
	OP(p##l1, U, U, s16, a << 1) OP(p##l5, U, U, s16, a << 5) OP(p##bit, s16, U, s16, a >> b & 1) \
	OP(p##set, U, U, s16, a | (U)1 << b) OP(p##clr, U, U, s16, a & ~((U)1 << b))
SHF(s8_, s8, u8) SHF(s16_, s16, u16) SHF(s32_, s32, u32)
#define ARI(p, T, S) OP(p##add, T, T, T, a + b) OP(p##sub, T, T, T, a - b) OP(p##mul, T, T, T, (T)(a * (u32)b)) \
	OP(p##and, T, T, T, a & b) OP(p##or, T, T, T, a | b) OP(p##xor, T, T, T, a ^ b) OP(p##nt, T, T, T, ~a + -b) \
	OP(p##div, T, T, T, b ? a / b : 1) OP(p##mod, T, T, T, b ? a % b : 1) \
	OP(p##d10, T, T, T, a / 10 + b % 10) OP(p##d8, T, T, T, a / 8 + b % 8) \
	OP(p##sdiv, S, S, S, b && b != -1 ? a / b : 1) OP(p##smod, S, S, S, b && b != -1 ? a % b : 1) \
	OP(p##sd8, S, S, S, a / 8 - b % 8)
ARI(a8_, u8, s8) ARI(a16_, u16, s16) ARI(a32_, u32, s32)
OP(x1, s32, s16, s8, (s32)a + b) OP(x2, u32, u16, u8, (u32)a * b) OP(x3, s32, s16, u16, (s32)a * b)
OP(x4, u32, u32, u16, a + b) OP(x5, u32, u32, s16, a - (u32)(s32)b) OP(x6, u16, u32, u32, (a >> 16) ^ b)
OP(x7, u32, u8, u8, (u32)a << 24 | (u32)b << 8) OP(x8, u32, u16, u16, (u32)a << 16 | b)
OP(rot, u32, u32, s16, a >> (b & 15) | a << (16 - (b & 15)))

#define DO(f, A, B) do { h = 0; for (i = 0; i < N; i++) for (j = 0; j < N; j++) \
	mix((u32)(s32)f((A)V[i], (B)V[j])); PRT(#f, h); } while (0)
#define DOS(f, A, n) do { h = 0; for (i = 0; i < N; i++) for (j = 0; j < n; j++) \
	mix((u32)(s32)f((A)V[i], j)); PRT(#f, h); } while (0)
#define DC(p, T) DO(p##lt, T, T); DO(p##le, T, T); DO(p##gt, T, T); DO(p##ge, T, T); DO(p##eq, T, T); \
	DO(p##lz, T, T); DO(p##k, T, T); DO(p##br, T, T)
#define DS(p, T, U, n) DOS(p##l, U, n); DOS(p##r, T, n); DOS(p##ur, U, n); DOS(p##r1, T, 1); DOS(p##r3, T, 1); \
	DOS(p##r7, T, 1); DOS(p##u1, U, 1); DOS(p##u4, U, 1); DOS(p##u7, U, 1); DOS(p##l1, U, 1); DOS(p##l5, U, 1); \
	DOS(p##bit, U, n); DOS(p##set, U, n); DOS(p##clr, U, n)
#define DA(p, T, S) DO(p##add, T, T); DO(p##sub, T, T); DO(p##mul, T, T); DO(p##and, T, T); DO(p##or, T, T); \
	DO(p##xor, T, T); DO(p##nt, T, T); DO(p##div, T, T); DO(p##mod, T, T); DO(p##d10, T, T); DO(p##d8, T, T); \
	DO(p##sdiv, S, S); DO(p##smod, S, S); DO(p##sd8, S, S)

static void NI t1(void) { s16 i, j; DC(c8_, s8); DC(cu8_, u8); DC(c16_, s16); }
static void NI t2(void) { s16 i, j; DC(cu16_, u16); DC(c32_, s32); DC(cu32_, u32); }
static void NI t3(void) { s16 i, j; DS(s8_, s8, u8, 8); DS(s16_, s16, u16, 16); DS(s32_, s32, u32, 32); }
static void NI t4(void) { s16 i, j; DA(a8_, u8, s8); DA(a16_, u16, s16); DA(a32_, u32, s32); }
static void NI t5(void)
{
	s16 i, j;
	DO(x1, s16, s8); DO(x2, u16, u8); DO(x3, s16, u16); DO(x4, u32, u16); DO(x5, u32, s16);
	DO(x6, u32, u32); DO(x7, u8, u8); DO(x8, u16, u16); DOS(rot, u32, 16);
}
/* long loads whose destination holds the address */
static u32 tab[N];
struct ll { u32 v; struct ll *n; };
static struct ll lls[N];
static u32 NI ld(s16 i) { return tab[i]; }
static u32 NI ld2(struct ll *p) { return p->n->v; }
static void NI t6(void)
{
	s16 i, j;
	for (i = 0; i < N; i++) {
		tab[i] = lls[i].v = V[i] + i;
		lls[i].n = &lls[N - 1 - i];
	}
	h = 0;
	for (i = 0; i < N; i++)
		for (j = 0; j < 2; j++)
			mix(j ? ld(i) : ld2(&lls[i]));
	PRT("load", h);
}
int main(void) { t1(); t2(); t3(); t4(); t5(); t6(); return 0; }
