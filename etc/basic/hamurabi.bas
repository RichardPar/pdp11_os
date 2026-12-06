10 ! HAMURABI - rule the city of Sumer for ten years
20 RANDOMIZE
30 P = 100 : G = 2800 : A = 1000 : STARVED = 0 : IMM = 5
40 PRINT "Hamurabi: you rule Sumer for ten years."
50 PRINT "Each person eats 20 bushels a year and can work 10 acres; an acre takes"
60 PRINT "half a bushel of seed."
70 FOR Y% = 1% TO 10%
80   C = 17 + INT(RND*10)
90   PRINT
100  PRINT "Year"; Y%; ": last year"; STARVED; "starved,"; IMM; "came to the city."
110  PRINT "Population"; P; "  grain"; G; "bushels  land"; A; "acres"
120  PRINT "Land costs"; C; "bushels an acre."
130  INPUT "Acres to buy (negative sells)"; B
140  IF B*C > G THEN PRINT "You have only"; G; "bushels." : GOTO 130
150  IF B < -A THEN PRINT "You have only"; A; "acres." : GOTO 130
160  A = A + B : G = G - B*C
170  INPUT "Bushels to feed the people"; F
180  IF F < 0 OR F > G THEN PRINT "You have"; G; "bushels." : GOTO 170
190  G = G - F
200  INPUT "Acres to plant"; Q
210  IF Q < 0 OR Q > A THEN PRINT "You have"; A; "acres." : GOTO 200
220  IF Q > 10*P THEN PRINT "Only"; P; "people to work the land." : GOTO 200
230  IF Q/2 > G THEN PRINT "Not enough seed." : GOTO 200
240  G = G - Q/2
250  H = 1 + INT(RND*5) : G = G + Q*H
260  PRINT "A harvest of"; H; "bushels an acre."
270  IF INT(RND*3) = 0 THEN R = INT(G*(.1 + RND*.2)) : G = G - R : PRINT "Rats ate"; R; "bushels!"
280  FED = INT(F/20)
290  STARVED = 0 : IF FED < P THEN STARVED = P - FED
300  IF STARVED > .45*P THEN GOTO 520
310  P = P - STARVED
320  IMM = 0 : IF STARVED = 0 THEN IMM = 1 + INT(RND*10)
330  P = P + IMM
340  IF INT(RND*7) = 0 THEN P = INT(P/2) : PRINT "A plague kills half your people!"
350  DEAD% = DEAD% + STARVED
360 NEXT Y%
370 PRINT
380 PRINT "Your ten years are over. You rule"; P; "people and"; A; "acres,"
390 PRINT "and"; DEAD%; "starved in all."
400 L = A/P
410 IF L > 10 AND DEAD% < 20 THEN PRINT "A triumph! You are remembered with Gilgamesh." : GOTO 560
420 IF L > 7 AND DEAD% < 50 THEN PRINT "A fair reign. The people are content." : GOTO 560
430 IF L > 4 THEN PRINT "You did all right, but the scribes will not sing of you." : GOTO 560
440 PRINT "Sumer is poorer for you. The people want a new king."
450 GOTO 560
520 PRINT
530 PRINT "You starved"; STARVED; "of"; P; "people this year."
540 PRINT "The people have had enough. You are thrown out of the city!"
560 END
