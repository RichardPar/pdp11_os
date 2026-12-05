"""Enough of Unix as syntax to GNU as, for what c1 writes."""
import re, sys
for l in open(sys.argv[1]):
    l = l.rstrip('\n')
    l = re.sub(r'~~\w+:', '', l)
    if l.strip() in ('.globl', '#', ''): continue
    if '.byte' in l:
        head, vals = l.split('.byte')
        l = head + '.byte ' + ','.join('0' + v.strip() for v in vals.split(','))
    # jbr and jcc: always the long form, which reaches anywhere
    m = re.match(r'^((?:\w+:)*)\s*j(br|eq|ne|lt|ge|le|gt|los|hi|lo|his)\s+(\S+)$', l)
    if m:
        inv = dict(eq='bne', ne='beq', lt='bge', ge='blt', le='bgt', gt='ble',
                   los='bhi', hi='blos', lo='bhis', his='blo')
        skip = '' if m[2] == 'br' else '%s\t.+6\n\t' % inv[m[2]]
        l = '%s\t%sjmp\t%s' % (m[1], skip, m[3])
    print(l)
