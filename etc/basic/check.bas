10 ! basic checks itself: each line should add nothing to F%
20 DEF FNC(A, B) = ABS(A - B) <= .00002 * (1 + ABS(B))
30 DEF FNS$(A$, N%) = A$ + STR$(N%)
100 T% = 1 : IF 2+3*4 <> 14 OR (2+3)*4 <> 20 OR 7%/2% <> 3% OR 7/2 <> 3.5 THEN GOSUB 9000
110 T% = 2 : IF 2^10 <> 1024 OR -2^2 <> -4 OR 100000*3 <> 300000 THEN GOSUB 9000
120 T% = 3 : IF NOT FNC(SQR(2), 1.41421356) OR NOT FNC(SQR(1E6), 1000) THEN GOSUB 9000
130 T% = 4 : IF NOT FNC(SIN(1), .84147098) OR NOT FNC(COS(10), -.83907153) THEN GOSUB 9000
140 T% = 5 : IF NOT FNC(ATN(1)*4, PI) OR NOT FNC(ATN(10), 1.4711277) THEN GOSUB 9000
150 T% = 6 : IF NOT FNC(EXP(1), 2.7182818) OR NOT FNC(EXP(-5), .0067379470) THEN GOSUB 9000
160 T% = 7 : IF NOT FNC(LOG(1000), 6.9077553) OR NOT FNC(LOG10(2), .30103) THEN GOSUB 9000
170 T% = 8 : IF INT(-2.5) <> -3 OR FIX(-2.5) <> -2 OR ABS(-3) <> 3 OR SGN(-9) <> -1 THEN GOSUB 9000
180 T% = 9 : IF NOT FNC(2^.5, SQR(2)) OR .1+.2 > .30001 OR 1/3*3 <> 1 THEN GOSUB 9000
200 A$ = "HELLO, WORLD"
210 T% = 10 : IF LEN(A$) <> 12 OR LEFT$(A$,5) <> "HELLO" OR RIGHT$(A$,8) <> "WORLD" THEN GOSUB 9000
220 T% = 11 : IF MID$(A$,8,3) <> "WOR" OR INSTR(A$,"WOR") <> 8 OR INSTR(6,A$,"O") <> 9 THEN GOSUB 9000
230 T% = 12 : IF CHR$(65) <> "A" OR ASCII("a") <> 97 OR VAL("-12.5") <> -12.5 THEN GOSUB 9000
240 T% = 13 : IF STR$(1.5) <> "1.5" OR NUM$(-2) <> "-2 " OR SPACE$(3) <> "   " OR STRING$(3,42) <> "***" THEN GOSUB 9000
250 T% = 14 : IF NOT ("ABC" < "ABD" AND "AB" < "ABC" AND "B" > "ABC") THEN GOSUB 9000
300 S% = 0 : S% = S% + I% FOR I% = 1% TO 100%
310 T% = 15 : IF S% <> 5050 THEN GOSUB 9000
320 S = 0 : FOR I = 10 TO 1 STEP -3 : FOR J = 1 TO 2 : S = S + I : NEXT J : NEXT I
330 T% = 16 : IF S <> 44 THEN GOSUB 9000
340 N% = 0 : N% = N% + 1 WHILE N% < 7 : T% = 17 : IF N% <> 7 THEN GOSUB 9000
350 N% = N% - 1 UNTIL N% = 2 : T% = 18 : IF N% <> 2 THEN GOSUB 9000
360 N% = 0 : WHILE N% < 5 : N% = N% + 2 : NEXT : T% = 19 : IF N% <> 6 THEN GOSUB 9000
370 N% = 0 : FOR I% = 1% UNTIL N% > 20 : N% = N% + I% : NEXT I% : T% = 20 : IF N% <> 21 THEN GOSUB 9000
380 N% = 5 : N% = 1 UNLESS N% = 5 : T% = 21 : IF N% <> 5 THEN GOSUB 9000 ELSE N% = 8
390 T% = 22 : IF N% <> 8 THEN GOSUB 9000
400 R% = 0 : FOR I% = 1 TO 3 : ON I% GOSUB 800, 810, 820 : NEXT I%
410 T% = 23 : IF R% <> 123 THEN GOSUB 9000
420 DIM Q(5), M%(3,4), W$(4)
430 Q(I%) = I% * 1.5 FOR I% = 0% TO 5%
440 M%(I%,J%) = 10*I% + J% FOR J% = 0% TO 4% FOR I% = 0% TO 3%
450 W$(2) = "two" : U(10) = 7
460 T% = 24 : IF Q(5) <> 7.5 OR M%(3,4) <> 34 OR M%(1,2) <> 12 OR W$(2) <> "two" OR W$(1) <> "" OR U(10) <> 7 THEN GOSUB 9000
470 T% = 25 : IF FNS$("x", 5) <> "x5" THEN GOSUB 9000
480 READ A, B$, C%, D$ : T% = 26 : IF A <> 3.25 OR B$ <> "bee" OR C% <> -4 OR D$ <> "d, e" THEN GOSUB 9000
490 RESTORE : READ A : T% = 27 : IF A <> 3.25 THEN GOSUB 9000
500 DATA 3.25, bee, -4, "d, e"
600 OPEN "/tmp/check.dat" FOR OUTPUT AS FILE #1
610 PRINT #1, I%*I% FOR I% = 1% TO 20%
620 PRINT #1, "alpha,beta" : PRINT #1, "a whole, line" : CLOSE #1
630 OPEN "/tmp/check.dat" FOR INPUT AS FILE #2
640 S = 0 : FOR I% = 1 TO 20 : INPUT #2, V : S = S + V : NEXT I%
650 INPUT #2, X$, Y$ : INPUT LINE #2, Z$
660 T% = 28 : IF S <> 2870 OR X$ <> "alpha" OR Y$ <> "beta" OR Z$ <> "a whole, line" THEN GOSUB 9000
700 E% = 0 : ON ERROR GOTO 900
710 INPUT #2, X$
720 Z = 1/0
730 Q(6) = 1
740 OPEN "/no/such" FOR INPUT AS FILE #3
750 Z = 1E30 * 1E30
760 K% = 30000% + 30000%
770 ON ERROR GOTO 0
780 CLOSE #2 : T% = 29 : IF E% <> 11+61+55+5+52+51 THEN GOSUB 9000
790 GOTO 950
800 R% = R% + 100 : RETURN
810 R% = R% + 20 : RETURN
820 R% = R% + 3 : RETURN
900 E% = E% + ERR : T% = 30 : IF ERL < 710 OR ERL > 760 THEN GOSUB 9000
910 RESUME 720 IF ERL = 710
920 RESUME 730 IF ERL = 720
930 RESUME 740 IF ERL = 730
940 RESUME 750 IF ERL = 740
945 RESUME 760 IF ERL = 750
948 RESUME 770
950 ON ERROR GOTO 0
1000 ! multi-line DEF, with a loop, recursion and its own variables
1010 DEF FNF(N%)
1020   IF N% < 2% THEN FNF = 1 : FNEXIT
1030   FNF = N% * FNF(N% - 1%)
1040 FNEND
1050 DEF FNR$(A$)
1060   FNR$ = ""
1070   FNR$ = MID$(A$, K%, 1) + FNR$ FOR K% = 1% TO LEN(A$)
1080 FNEND
1090 T% = 31 : N% = 42% : IF FNF(6%) <> 720 OR N% <> 42% OR FNR$("abc") <> "cba" THEN GOSUB 9000
1100 ! NEXT below its FOR in line order, a conditional NEXT, an empty loop
1110 S = 0 : GOTO 1140
1120 S = S + J : NEXT J
1130 GOTO 1160
1140 FOR J = 1 TO 4
1150 GOTO 1120
1160 T% = 32 : IF S <> 10 THEN GOSUB 9000
1170 S = 0 : Z = 0
1180 FOR I% = 1% TO 6%
1190   IF I% < 4% THEN S = S + 1 : NEXT I%
1200   S = S + 100
1210 NEXT I%
1220 Z = 1 FOR I% = 5% TO 1%
1230 FOR I% = 5% TO 1% : Z = 9 : NEXT I%
1240 T% = 33 : IF S <> 303 OR Z <> 0 THEN GOSUB 9000
1300 ! MAT
1310 DIM A(2,2), B(2,2), C(2,2), V(2), W(2), H%(2,3), G%(3,2)
1320 RESTORE 1320 : MAT READ A : DATA 4, 7, 2, 6
1330 MAT B = INV(A) : D = DET : MAT C = A * B
1340 T% = 34 : IF NOT FNC(D, 10) OR NOT FNC(B(1,1), .6) OR NOT FNC(B(1,2), -.7) THEN GOSUB 9000
1350 T% = 35 : IF NOT FNC(C(1,1), 1) OR ABS(C(1,2)) > .00001 OR NOT FNC(C(2,2), 1) THEN GOSUB 9000
1360 MAT C = A + A : MAT C = C - A : MAT C = (3) * C : MAT B = TRN(C)
1370 T% = 36 : IF B(1,2) <> 6 OR B(2,1) <> 21 OR B(2,2) <> 18 THEN GOSUB 9000
1380 MAT V = CON : MAT W = A * V : T% = 37 : IF W(1) <> 11 OR W(2) <> 8 THEN GOSUB 9000
1390 MAT A = IDN : MAT B = ZER : T% = 38 : IF A(1,1) <> 1 OR A(1,2) <> 0 OR B(2,2) <> 0 THEN GOSUB 9000
1400 MAT H% = CON : MAT G% = TRN(H%) : MAT H% = ZER(1,1) : T% = 39 : IF G%(3,2) <> 1% THEN GOSUB 9000
1410 OPEN "/tmp/check.dat" FOR OUTPUT AS FILE #1
1420 MAT PRINT #1, G%;
1430 CLOSE #1 : OPEN "/tmp/check.dat" FOR INPUT AS FILE #1
1440 INPUT LINE #1, L$ : CLOSE #1 : T% = 40 : IF L$ <> " 1  1 " THEN GOSUB 9000
1500 ! PRINT USING, written to a file and read back
1510 OPEN "/tmp/check.dat" FOR OUTPUT AS FILE #1
1520 PRINT #1, USING "###.##|", 3.14159, -2.5, .004, 1234.5
1530 PRINT #1, USING "#,###,###  **##.#  $$##.##  ##.##^^^^  ##-", 1234567, 3.5, 7, 12345, -4
1540 PRINT #1, USING "<!><\ \><'LLLL><'RRRR><'CCCC><'E>", "abc", "abcdef", "ab", "ab", "ab", "abcdef"
1550 PRINT #1, USING "N=## ", 1, 2;
1560 PRINT #1, "."
1570 CLOSE #1 : OPEN "/tmp/check.dat" FOR INPUT AS FILE #1
1580 INPUT LINE #1, L$ : T% = 41 : IF L$ <> "  3.14| -2.50|  0.00|%1234.50|" THEN GOSUB 9000 : PRINT L$
1590 INPUT LINE #1, L$ : T% = 42 : IF L$ <> "1,234,570  ***3.5    $7.00  12.35E+03   4-" THEN GOSUB 9000 : PRINT L$
1600 INPUT LINE #1, L$ : T% = 43 : IF L$ <> "<a><abc><ab   ><   ab>< ab  ><abcdef>" THEN GOSUB 9000 : PRINT L$
1610 INPUT LINE #1, L$ : T% = 44 : IF L$ <> "N= 1 N= 2 ." THEN GOSUB 9000 : PRINT L$
1620 CLOSE #1
1700 ! records
1710 OPEN "/tmp/check.rec" AS FILE #2, RECORDSIZE 20
1720 FIELD #2, 10 AS N$, 2 AS I$, 4 AS X$, 4 AS R$
1730 FOR K% = 1% TO 3%
1740   LSET N$ = "item" + STR$(K%) : LSET I$ = CVT%$(K% * 100%)
1750   LSET X$ = CVTF$(K% / 4) : RSET R$ = "r"
1760   PUT #2
1770 NEXT K%
1780 GET #2, RECORD 2
1790 T% = 45 : IF N$ <> "item2     " OR CVT$%(I$) <> 200% OR CVT$F(X$) <> .5 OR R$ <> "   r" THEN GOSUB 9000
1800 LSET N$ = "changed" : PUT #2, RECORD 2 : CLOSE #2
1810 OPEN "/tmp/check.rec" AS FILE #3, RECORDSIZE 20 : FIELD #3, 10 AS M$
1820 GET #3 : A$ = M$ : GET #3 : B$ = M$
1830 T% = 46 : IF A$ <> "item1     " OR B$ <> "changed   " THEN GOSUB 9000
1840 E% = 0 : ON ERROR GOTO 1880
1850 GET #3, RECORD 9
1860 T% = 47 : IF E% <> 11 THEN GOSUB 9000 : PRINT E%
1870 CLOSE #3 : GOTO 1900
1880 E% = ERR : RESUME 1860
1900 IF F% = 0 THEN PRINT "all checks passed" ELSE PRINT F%; "checks failed"
1910 END
9000 PRINT "FAILED check"; T% : F% = F% + 1 : RETURN
