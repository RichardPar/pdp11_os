10 ! Sieve of Eratosthenes
20 DIM F%(1000)
30 FOR I% = 2% TO 1000%
40   IF F%(I%) = 0% THEN PRINT I%; : F%(J%) = -1% FOR J% = I%+I% TO 1000% STEP I%
50 NEXT I%
60 PRINT
