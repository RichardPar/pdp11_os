10 ! LANDER - land the module softly; burn fuel to slow the fall
20 RANDOMIZE
30 PRINT "Lunar lander. Each second you may burn 0 to 30 units of fuel."
40 PRINT "Gravity pulls you down 5 ft/s every second; each unit burned pushes up"
50 PRINT "half a ft/s. Touch down at 5 ft/s or less to live."
60 A = 800 + INT(RND*400) : V = 20 + INT(RND*30) : F = 150 : T% = 0%
70 PRINT
80 PRINT "Time Altitude  Speed  Fuel"
90 PRINT USING "###   #####.#  ###.#  ###", T%, A, V, F
100 IF F <= 0 THEN B = 0 : PRINT "(out of fuel)" : GOTO 150
110 INPUT "Burn"; B
120 IF B < 0 OR B > 30 THEN PRINT "0 to 30." : GOTO 110
130 IF B > F THEN B = F
140 F = F - B
150 NV = V + 5 - B/2
160 A = A - (V + NV)/2 : V = NV : T% = T% + 1%
170 IF A > 0 THEN GOTO 90
180 PRINT
190 PRINT "Touchdown after"; T%; "seconds at"; ABS(V); "ft/s."
200 IF V <= 5 THEN PRINT "A perfect landing. Well done!" : GOTO 260
210 IF V <= 15 THEN PRINT "Rough landing. The module is damaged, but you walk away." : GOTO 260
220 PRINT "CRASH! You dig a crater"; INT(V/4); "feet deep."
260 END
