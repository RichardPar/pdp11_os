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

# p256gw.h: the odd multiples G, 3G, ... 31G for the width-5 wNAF of a signature check (ecdsa verify's u1 * G), as Montgomery
# 15-bit limbs of the form BearSSL's i15 code takes (a header word of 0x0111, then 18 limbs), and the Montgomery 1
R = pow(2, 270, p)

def limbs(v):
    return ["0x%04X" % 0x0111] + ["0x%04X" % ((v >> (15 * i)) & 0x7FFF) for i in range(18)]

out = ["/* made by mkcomb.py: see there and ec_prime_i15.c */", "static const uint16_t p256_gw[16][2][19] = {"]
G2 = add(G, G)
S = G
for i in range(16):
    out.append("\t{ { " + ",".join(limbs(S[0] * R % p)) + " }, { " + ",".join(limbs(S[1] * R % p)) + " } },")
    S = add(S, G2)
out.append("};")
out.append("static const uint16_t p256_one[19] = { " + ",".join(limbs(R)) + " };")
open("p256gw.h", "w").write("\n".join(out) + "\n")
