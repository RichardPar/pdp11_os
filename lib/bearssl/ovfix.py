#!/usr/bin/env python3
"""ovfix.py in.c out.c: for linking BearSSL in overlays (ld -Z).

A static function of an overlay must not be called through a pointer from outside it, and BearSSL's tables
(br_hash_class, br_block_ctr_class, br_ec_impl, ...) are pointers to static functions that the engine calls
from another overlay.  This copies a source file making each static function whose address is taken a
global one, named after the file so that no two are alike.  Nothing else changes; BearSSL's own files
stay as released."""
import os, re, sys

src = open(sys.argv[1]).read()
stem = re.sub(r'\W', '_', os.path.splitext(os.path.basename(sys.argv[1]))[0])
# "static <type words>\nname(" at the start of a line: a function, defined or declared
decl = re.compile(r'^static\b(?!\s+inline)([^;{}()=]*?\b)(\w+)\s*\(', re.M)
names = {}
for m in decl.finditer(src):
    names.setdefault(m.group(2), []).append(m)
taken = [n for n in names if re.search(r'\b%s\b(?!\s*\()' % n, src.replace(' ', ' ')) and
         len(re.findall(r'\b%s\b(?!\s*\()' % n, src)) > 0]
out = src
for n in taken:
    new = 'ov_%s__%s' % (stem, n)
    # drop "static" from its declarations first (by position, back to front), then rename every use
    def undecl(text):
        return re.sub(r'^static\b([^;{}()=]*?\b)%s(\s*\()' % n, r'\1%s\2' % n, text, flags=re.M)
    out = undecl(out)
    out = re.sub(r'\b%s\b' % n, new, out)
open(sys.argv[2], 'w').write(out)
if taken:
    print('ovfix %s: %s' % (os.path.basename(sys.argv[1]), ' '.join(sorted(taken))), file=sys.stderr)
