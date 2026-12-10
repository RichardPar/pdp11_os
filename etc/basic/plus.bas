10 ! BASIC-PLUS compatibility checks: the words and forms of RSTS/E programs
20 DEF FNC(A, B) = ABS(A - B) <= .00002 * (1 + ABS(B))
100 T% = 1 : GO TO 110
105 GOSUB 9000
110 GO SUB 800 \ T% = 2 : IF R% <> 7% THEN GOSUB 9000
120 T% = 3 : IF NOT ("A" >< "B" AND 1 =< 2 AND 3 => 2) THEN GOSUB 9000
130 T% = 4 : IF NOT (5 EQV 5) OR (5 IMP 3) <> -5 OR (6 XOR 3) <> 5 THEN GOSUB 9000
200 T% = 5 : IF SEG$("HELLO", 2%, 4%) <> "ELL" OR SEG$("HELLO", 4%, 9%) <> "LO" THEN GOSUB 9000
210 T% = 6 : IF LEFT("HELLO", 2%) <> "HE" OR MID("HELLO", 2%, 2%) <> "EL" OR RIGHT("HELLO", 4%) <> "LO" THEN GOSUB 9000
220 T% = 7 : IF EDIT$("  A  b  ", 8% + 16% + 128% + 32%) <> "A B" OR EDIT$("a b", 2%) <> "ab" OR EDIT$("ab", 32%) <> "AB" THEN GOSUB 9000
230 T% = 8 : IF EDIT$("[x]", 64%) <> "(x)" OR EDIT$(" a ", 8%) <> "a " OR EDIT$(" a ", 128%) <> " a" THEN GOSUB 9000
240 T% = 9 : IF NOT FNC(TAN(PI / 4), 1) OR NOT FNC(TAN(1), 1.5574077) THEN GOSUB 9000
250 T% = 10 : IF SWAP%(258%) <> 513% OR RAD$(1600% + 80% + 3%) <> "ABC" OR RAD$(0%) <> "   " THEN GOSUB 9000
260 T% = 11 : IF NUM1$(3) <> "3" OR STR(3) <> "3" OR SPACE(2%) <> "  " OR CHR(65%) <> "A" THEN GOSUB 9000
300 CHANGE "ABC" TO X%
310 T% = 12 : IF X%(0%) <> 3% OR X%(1%) <> 65% OR X%(3%) <> 67% THEN GOSUB 9000
320 X%(2%) = 90% : CHANGE X% TO B$
330 T% = 13 : IF B$ <> "AZC" THEN GOSUB 9000
340 CHANGE "HI" TO Y : T% = 14 : IF Y(0) <> 2 OR Y(2) <> 73 THEN GOSUB 9000
400 T% = 15 : IF ERT$(5%) <> "Can't find file or account" OR ERT$(11%) <> "End of file on device" THEN GOSUB 9000
410 T% = 16 : IF ERT$(61%) <> "Division by 0" OR ERT$(55%) <> "Subscript out of range" OR ERT$(0%) <> "" THEN GOSUB 9000
500 OPEN "/tmp/plus.a" FOR OUTPUT AS FILE 1%
510 PRINT #1%, "one" \ PRINT #1%, "two" \ CLOSE 1%
520 NAME "/tmp/plus.a" AS "/tmp/plus.b"
530 OPEN "/tmp/plus.b" FOR INPUT AS FILE 2%, ACCESS READ, MODE 0%
540 LINPUT #2%, A$ \ LINPUT #2%, C$ \ CLOSE 2%
550 T% = 17 : IF A$ <> "one" OR C$ <> "two" THEN GOSUB 9000
560 KILL "/tmp/plus.b"
570 E% = 0 \ ON ERROR GOTO 900
580 OPEN "/tmp/plus.b" FOR INPUT AS FILE 3%
590 T% = 18 : IF E% <> 5% THEN GOSUB 9000
600 E% = 0 \ KILL "/tmp/plus.nothere"
610 T% = 19 : IF E% <> 5% THEN GOSUB 9000
620 ON ERROR GOTO 0 \ ON ERROR GO BACK
700 T% = 20 : IF LEN(DATE$(0%)) <> 9% OR LEN(TIME$(0%)) <> 8% OR TIME(0%) < 0 THEN GOSUB 9000
710 T% = 21 : IF SYS(CHR$(6%) + CHR$(-7%)) <> "" THEN GOSUB 9000
720 SLEEP 0%
730 T% = 22 : IF 1 + 2 + &
      3 <> 6 THEN GOSUB 9000
740 EXTEND \ MARGIN 80%
750 IF F% = 0 THEN PRINT "all checks passed" ELSE PRINT F%; "checks failed"
760 END
800 R% = 7% \ RETURN
900 E% = ERR : RESUME 590 IF ERL = 580
910 RESUME 610
9000 PRINT "FAILED check"; T% : F% = F% + 1 : RETURN
