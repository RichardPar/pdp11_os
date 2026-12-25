#!/usr/bin/env python3
"""gram.py: the ex script gram.ex of 2.11BSD's pi, as a program.

	gram.py y.tab.c y.tab.h

eyacc writes y.tab.c; this splits off the #defines into y.tab.h and turns the
actions into the two functions yyactr and yyEactr that pi's parser calls.
"""
import sys

src, hdr = sys.argv[1], sys.argv[2]
L = open(src).read().split('\n')
if L and L[-1] == '':
    L.pop()

def find(pat, start=0):
    for i in range(start, len(L)):
        if pat in L[i]:
            return i
    raise SystemExit("gram.py: no line has " + pat)

# /yyval/s//*&/
i = find('yyval')
L[i] = L[i].replace('yyval', '*yyval', 1)
# /\*yysterm\[]/,$d
del L[find('*yysterm[]'):]
# the action function: the parse stack is yyYpv there, and
a = find('yyactr')
L[a:] = [x.replace('yypv', 'yyYpv') for x in L[a:]]
L[a + 1:a + 1] = ['\tregister int **yyYpv;', '\tregister int *p, *q;', '\tyyYpv = yypv;']
# the constants go to y.tab.h
m = next(i for i, x in enumerate(L) if x.startswith('##'))
open(hdr, 'w').write('\n'.join(L[:m]) + '\n')
# /^int yylval = 0/d
del L[find('int yylval = 0')]
i = find('extern int yychar,')
L[i] = L[i].replace('extern int yychar,', 'extern', 1)
del L[find('yyclearin')]
del L[find('yyerrok')]
del L[:m + 1]       # 1;/^##/d  (m was before the deletions above, which came after it)
L += ['', 'yyEactr(__np__, var)', 'int __np__;', 'char *var;', '{', 'switch(__np__) {', 'default:', 'return (1);']
# the actions marked @@ move into yyEactr
tail = []
i = 0
while i < len(L):
    x = L[i]
    if '@@' not in x:
        i += 1
        continue
    if 'case' in x and x.index('case') < x.index('@@'):
        tail.append(x.replace('@@', ''))
        del L[i]
        continue
    j = i - 1
    while 'case' not in L[j]:
        j -= 1
    tail += [L[j], x, '}', 'break;']
    del L[i]
L += tail + ['}', '}']
L = [x.replace('@@', '') for x in L]
for pat in ('int nterms', 'int nnonter', 'int nstate', 'int yyerrval'):
    del L[find(pat)]
open(src, 'w').write('\n'.join(L) + '\n')
