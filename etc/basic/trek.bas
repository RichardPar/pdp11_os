10 ! TREK - clear the sector of Klingons before they destroy the Enterprise
20 RANDOMIZE
30 DIM G%(8,8), DX%(8), DY%(8), KX%(5), KY%(5), KE(5)
40 FOR D% = 1% TO 8% : READ DX%(D%), DY%(D%) : NEXT D%
50 DATA 0,-1, 1,-1, 1,0, 1,1, 0,1, -1,1, -1,0, -1,-1
60 FOR I% = 1% TO 8% : G%(I%, I%) = 0% : NEXT I%
70 GOSUB 800 : G%(X%, Y%) = 4% : EX% = X% : EY% = Y%
80 GOSUB 800 : G%(X%, Y%) = 3%
90 FOR I% = 1% TO 7% : GOSUB 800 : G%(X%, Y%) = 1% : NEXT I%
100 K% = 3% + INT(RND*3) : L% = K%
110 FOR I% = 1% TO K% : GOSUB 800 : G%(X%, Y%) = 2% : KX%(I%) = X% : KY%(I%) = Y% : KE(I%) = 150 + INT(RND*150) : NEXT I%
120 E = 3000
130 PRINT "Sector 8 x 8:  E = Enterprise  K = Klingon  B = starbase  * = star"
140 PRINT "M moves (direction 1-8 from north, clockwise; 10 energy a sector),"
150 PRINT "F fires phasers, D docks beside the base for a refill, Q quits."
160 PRINT
170 PRINT "  1 2 3 4 5 6 7 8"
180 FOR Y% = 1% TO 8%
190   PRINT Y%;
200   FOR X% = 1% TO 8% : PRINT " "; MID$(".*KBE", G%(X%, Y%) + 1%, 1%); : NEXT X%
210   PRINT
220 NEXT Y%
230 PRINT "Klingons"; K%; " energy"; INT(E)
240 INPUT "Command"; C$
250 C$ = LEFT$(C$, 1%)
260 IF C$ = "Q" OR C$ = "q" THEN PRINT "You abandon the sector." : GOTO 900
270 IF C$ = "M" OR C$ = "m" THEN GOSUB 400 : GOTO 340
280 IF C$ = "F" OR C$ = "f" THEN GOSUB 500 : GOTO 340
290 IF C$ = "D" OR C$ = "d" THEN GOSUB 600 : GOTO 340
300 PRINT "M, F, D or Q." : GOTO 240
340 IF K% = 0% THEN PRINT "The last Klingon is destroyed. The sector is clear - well done!" : GOTO 900
350 GOSUB 700
360 IF E <= 0 THEN PRINT "The Enterprise is destroyed. "; K%; "Klingons remain." : GOTO 900
370 GOTO 160
400 INPUT "Direction (1-8)"; D%
410 IF D% < 1% OR D% > 8% THEN PRINT "1 to 8." : GOTO 400
420 INPUT "Sectors (1-7)"; N%
430 IF N% < 1% OR N% > 7% THEN PRINT "1 to 7." : GOTO 420
440 IF N%*10 > E THEN PRINT "Not enough energy." : RETURN
450 FOR I% = 1% TO N%
460   X% = EX% + DX%(D%) : Y% = EY% + DY%(D%)
470   IF X% < 1% OR X% > 8% OR Y% < 1% OR Y% > 8% THEN PRINT "The edge of the sector." : RETURN
480   IF G%(X%, Y%) <> 0% THEN PRINT "Something is in the way at"; X%; ","; Y%; "." : RETURN
485   G%(EX%, EY%) = 0% : EX% = X% : EY% = Y% : G%(EX%, EY%) = 4% : E = E - 10
490 NEXT I%
495 RETURN
500 INPUT "Energy to fire"; F
510 IF F < 1 OR F > E THEN PRINT "You have"; INT(E); "." : RETURN
520 E = E - F
530 FOR I% = 1% TO 5%
540   IF KE(I%) <= 0 THEN GOTO 590
550   D = SQR((KX%(I%) - EX%)^2 + (KY%(I%) - EY%)^2)
560   H = (F/K%) * (1 - D/20) : KE(I%) = KE(I%) - H
570   IF KE(I%) <= 0 THEN PRINT "Klingon at"; KX%(I%); ","; KY%(I%); "destroyed!" : G%(KX%(I%), KY%(I%)) = 0% : K% = K% - 1% : GOTO 590
580   PRINT "Hit the Klingon at"; KX%(I%); ","; KY%(I%); "for"; INT(H); ", it has"; INT(KE(I%)); "left."
590 NEXT I%
595 RETURN
600 FOR DY% = -1% TO 1% : FOR DX% = -1% TO 1%
610   X% = EX% + DX% : Y% = EY% + DY%
620   IF X% >= 1% AND X% <= 8% AND Y% >= 1% AND Y% <= 8% THEN IF G%(X%, Y%) = 3% THEN E = 3000 : PRINT "Docked. Energy restored." : RETURN
630 NEXT DX% : NEXT DY%
640 PRINT "There is no starbase next to you."
650 RETURN
700 FOR I% = 1% TO 5%
710   IF KE(I%) <= 0 THEN GOTO 740
720   D = SQR((KX%(I%) - EX%)^2 + (KY%(I%) - EY%)^2)
730   H = INT(KE(I%)/D*(.05 + RND*.1)) : E = E - H : PRINT "Klingon at"; KX%(I%); ","; KY%(I%); "hits you for"; H; "."
740 NEXT I%
750 RETURN
800 X% = 1% + INT(RND*8) : Y% = 1% + INT(RND*8)
810 IF G%(X%, Y%) <> 0% THEN GOTO 800
820 RETURN
900 END
