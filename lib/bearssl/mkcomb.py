#!/usr/bin/env python3
"""Writes p256comb.h: the table of the fixed-base comb of ec_prime_i15.c for P-256's generator G.

The 256-bit scalar is cut in six chunks of 43 bits; entry v (1..63) is the sum of G * 2^(43*j) for each bit j set in v,
as the plain big-endian affine x and y (64 bytes).  mulgen then does 43 doublings and 43 additions."""
p = 0xffffffff00000001000000000000000000000000ffffffffffffffffffffffff
Gx = 0x6b17d1f2e12c4247f8bce6e563a440f277037d812deb33a0f4a13945d898c296
Gy = 0x4fe342e2fe1a7f9b8ee7eb4a7c0f9e162bce33576b315ececbb6406837bf51f5

def add(P, Q):
    if P is None: return Q
    if Q is None: return P
    (x1, y1), (x2, y2) = P, Q
    if x1 == x2:
        if (y1 + y2) % p == 0: return None
        l = (3 * x1 * x1 - 3) * pow(2 * y1, -1, p) % p
    else:
        l = (y2 - y1) * pow(x2 - x1, -1, p) % p
    x3 = (l * l - x1 - x2) % p
    return (x3, (l * (x1 - x3) - y1) % p)

G = (Gx, Gy)
base = []
P = G
for j in range(6):
    base.append(P)
    for _ in range(43):
        P = add(P, P)
out = ["/* made by mkcomb.py: see there and ec_prime_i15.c */", "static const unsigned char p256_comb[63][64] = {"]
for v in range(1, 64):
    S = None
    for j in range(6):
        if v >> j & 1: S = add(S, base[j])
    out.append("\t{ " + ",".join("0x%02x" % b for b in S[0].to_bytes(32, "big") + S[1].to_bytes(32, "big")) + " },")
out.append("};")
open("p256comb.h", "w").write("\n".join(out) + "\n")
