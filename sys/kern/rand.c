/**
 * @file rand.c
 * @brief The random number generator behind /dev/urandom and /dev/random (minors 2 and 3, mem.c).
 *
 * Events stir a pool of 32 bytes (rndevent): each clock tick, with where the CPU was when it came, each
 * character typed, each disk transfer done and each frame received, every one with the tick it came on.
 * A read folds the pool into a ChaCha20 key, runs the block function and takes the first 256 bits of its
 * output as the next key (so what has been given out cannot be worked back to the key) and the rest as the
 * data.  A write stirs the pool with what is written: /bin/seed keeps the state across a boot that way.
 *
 * It never blocks and does not count how much entropy it holds.  That depends on how long the machine
 * has run and what it was doing: a machine that boots into the same state, without a seed, and with no
 * one at a terminal and no network, has little for a while.  Timing is all there is to stir with, and a
 * simulator's is coarse; see docs/commands.md.
 */
#include "kernel.h"
#include "chacha.h"

static u32 key[8] = { 0x2d4d7a1f, 0x9c3b0e55, 0x61a8c2d7, 0xf40b7e13, 0x58e1a96c, 0x03d7b24a, 0xbe6f1c88, 0x7a25d09e };
static u16 pool[16];
static u8 pi;
static u32 ctr;

/** @brief Stir the pool with an event: v and the tick it is on.  Safe at interrupt level. */
void rndevent(u16 v)
{
	u16 *p = &pool[pi++ & 15];

	*p = (*p << 5 | *p >> 11) + (v ^ ticks);
}

/** @brief Read n bytes of random data to physical address pa. */
int rndread(u32 pa, u16 n)
{
	static u32 s[16], o[16];
	u8 buf[32];
	u16 i, c, done = 0;
	u32 w;

	while (done < n) {
		c = n - done > sizeof buf ? sizeof buf : n - done;
		for (i = 0; i < 8; i++)
			key[i] ^= (u32)pool[2 * i] << 16 | pool[2 * i + 1];
		s[0] = 0x61707865;
		s[1] = 0x3320646e;
		s[2] = 0x79622d32;
		s[3] = 0x6b206574;
		for (i = 0; i < 8; i++)
			s[4 + i] = key[i];
		s[12] = ++ctr;
		s[13] = (u32)tickhi << 16 | ticks;
		s[14] = now;
		s[15] = uptime;
		chacha20_block(o, s);
		for (i = 0; i < 8; i++)
			key[i] = o[i];
		for (i = 0; i < 8; i++) {
			w = o[8 + i];
			buf[4 * i] = (u8)w;
			buf[4 * i + 1] = (u8)(w >> 8);
			buf[4 * i + 2] = (u8)(w >> 16);
			buf[4 * i + 3] = (u8)(w >> 24);
		}
		pcopy(pa + done, kpa(buf), c);
		done += c;
	}
	return n;
}

/** @brief Stir the pool with n bytes from physical address pa. */
int rndwrite(u32 pa, u16 n)
{
	u16 w[16], i, c, done = 0;

	while (done < n) {
		c = n - done > sizeof w ? sizeof w : n - done;
		w[c >> 1] = 0;
		pcopy(kpa(w), pa + done, c);
		for (i = 0; i < (c + 1) >> 1; i++)
			rndevent(w[i]);
		done += c;
	}
	return n;
}
