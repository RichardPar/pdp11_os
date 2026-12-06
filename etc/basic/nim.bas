10 ! NIM - take any number from one pile; whoever takes the last one wins
20 RANDOMIZE
30 DIM N%(3)
40 N%(1) = 3% + INT(RND*4) : N%(2) = 3% + INT(RND*4) : N%(3) = 3% + INT(RND*4)
50 DEF FNX%(A%, B%)
60   R% = 0% : P% = 1%
70   FOR K% = 1% TO 12%
80     IF (A%/P%) - 2%*(A%/(2%*P%)) <> (B%/P%) - 2%*(B%/(2%*P%)) THEN R% = R% + P%
90     P% = 2%*P%
100  NEXT K%
110  FNX% = R%
120 FNEND
130 PRINT "Three piles. You go first."
140 GOSUB 500
150 INPUT "Which pile (1-3)"; P%
160 IF P% < 1% OR P% > 3% THEN GOTO 150
170 IF N%(P%) = 0% THEN PRINT "That pile is empty." : GOTO 150
180 INPUT "How many"; K%
190 IF K% < 1% OR K% > N%(P%) THEN PRINT "Take 1 to"; N%(P%) : GOTO 180
200 N%(P%) = N%(P%) - K%
210 GOSUB 500
220 IF N%(1) + N%(2) + N%(3) = 0% THEN PRINT "You took the last one. You win!" : GOTO 900
230 S% = FNX%(FNX%(N%(1), N%(2)), N%(3))
240 IF S% = 0% THEN GOTO 300
250 FOR I% = 1% TO 3%
260   T% = FNX%(N%(I%), S%)
270   IF T% < N%(I%) THEN K% = N%(I%) - T% : P% = I% : GOTO 330
280 NEXT I%
300 P% = 1% : IF N%(2) > N%(P%) THEN P% = 2%
310 IF N%(3) > N%(P%) THEN P% = 3%
320 K% = 1%
330 N%(P%) = N%(P%) - K%
340 PRINT "I take"; K%; "from pile"; P%
350 GOSUB 500
360 IF N%(1) + N%(2) + N%(3) = 0% THEN PRINT "I took the last one. I win!" : GOTO 900
370 GOTO 150
500 PRINT "Piles:"; N%(1); N%(2); N%(3)
510 RETURN
900 END
