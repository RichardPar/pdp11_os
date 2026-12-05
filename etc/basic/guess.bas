10 RANDOMIZE
20 N% = INT(RND*100) + 1
30 T% = 0
40 PRINT "I am thinking of a number from 1 to 100."
50 INPUT "Your guess"; G%
60 T% = T% + 1
70 IF G% < N% THEN PRINT "Too small." : GOTO 50
80 IF G% > N% THEN PRINT "Too big." : GOTO 50
90 PRINT "Right, in"; T%; "goes."
