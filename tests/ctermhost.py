#!/usr/bin/env python3
"""A program for cppdecnet's CTERM gate (chost) to run for tests/login.py:
it greets, reads lines and answers, and ends at "bye"."""
import sys
print('Welcome to CPPNOD over CTERM.', flush=True)
while True:
    sys.stdout.write('> ')
    sys.stdout.flush()
    line = sys.stdin.readline()
    if not line or line.strip() == 'bye':
        print('Goodbye.', flush=True)
        break
    print(f'got {line.strip()!r}, {len(line.strip())} characters', flush=True)
