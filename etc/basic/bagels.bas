10 ! BAGELS - find the secret three digit number
20 RANDOMIZE
30 PRINT "I am thinking of a three digit number, no digit repeated."
40 PRINT "Clues: PICO - a right digit in the wrong place,"
50 PRINT "       FERMI - a right digit in the right place,"
60 PRINT "       BAGELS - nothing right."
70 DIM D%(3), G%(3)
80 D%(1) = INT(RND*10)
90 D%(2) = INT(RND*10) : IF D%(2) = D%(1) THEN GOTO 90
100 D%(3) = INT(RND*10) : IF D%(3) = D%(1) OR D%(3) = D%(2) THEN GOTO 100
110 FOR T% = 1% TO 20%
120   INPUT LINE S$
130   IF LEN(S$) <> 3 THEN PRINT "Three digits, please." : GOTO 120
140   OK% = -1%
150   FOR I% = 1% TO 3%
160     C$ = MID$(S$, I%, 1%)
170     IF C$ < "0" OR C$ > "9" THEN OK% = 0%
180     G%(I%) = VAL(C$)
190   NEXT I%
200   IF OK% = 0% THEN PRINT "Digits only." : GOTO 120
210   IF G%(1) = G%(2) OR G%(1) = G%(3) OR G%(2) = G%(3) THEN PRINT "No digit twice." : GOTO 120
220   F% = 0% : P% = 0%
230   FOR I% = 1% TO 3%
240     FOR J% = 1% TO 3%
250       IF G%(I%) = D%(J%) AND I% = J% THEN F% = F% + 1%
260       IF G%(I%) = D%(J%) AND I% <> J% THEN P% = P% + 1%
270     NEXT J%
280   NEXT I%
290   IF F% = 3% THEN PRINT "You got it in"; T%; "guesses!" : GOTO 360
300   IF F% + P% = 0% THEN PRINT "BAGELS" : GOTO 340
310   FOR I% = 1% TO P% : PRINT "PICO ";  : NEXT I%
320   FOR I% = 1% TO F% : PRINT "FERMI "; : NEXT I%
330   PRINT
340 NEXT T%
350 PRINT "Out of guesses. It was "; CHR$(48% + D%(1)); CHR$(48% + D%(2)); CHR$(48% + D%(3))
360 END
