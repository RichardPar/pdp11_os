/* lwIP on the PDP-11: 16-bit int; a long keeps its high word first. */
#ifndef LWIP_ARCH_CC_H
#define LWIP_ARCH_CC_H
#define BYTE_ORDER LITTLE_ENDIAN	/* within a word, which is what lwIP sums */
#define LWIP_NO_INTTYPES_H 1
#define LWIP_NO_CTYPE_H 1
#define X8_F "02x"
#define U16_F "u"
#define S16_F "d"
#define X16_F "x"
#define U32_F "lu"
#define S32_F "ld"
#define X32_F "lx"
#define SZT_F "u"
/* Bytes a b c d in memory read as a long (b << 24 | a << 16 | d << 8 | c):
 * swapping the bytes of each word gives network order. */
#define PP_HTONL(x) ((((x) & 0x00ff00ffUL) << 8) | (((x) >> 8) & 0x00ff00ffUL))
#define lwip_htonl(x) PP_HTONL((u32_t)(x))
#define LWIP_PLATFORM_DIAG(x) do { } while (0)
#define LWIP_PLATFORM_ASSERT(x) do { } while (0)
int rand(void);
#define LWIP_RAND() ((u32_t)rand() << 16 ^ (u32_t)rand())
#endif
