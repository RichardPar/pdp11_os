# 2.11BSD's px assembler source into what our as takes: see lib/bsdpascal/README
# "error N" was an EMT: the run-time error code is already in _perrno, so go to the handler
s/^\([ 	]*\)error[ 	].*/\1jbr	onemt/
/^error *=/d
/^ldfps *=/d
/^stfps *=/d
/^lp *=/d
/^lc *=/d
s/\blc\b/r4/g
s/\blp\b/r5/g
