10 ! The Mandelbrot set in characters
20 C$ = " .:-=+*#%@"
30 FOR Y = -1.1 TO 1.15 STEP .1
40   FOR X% = 0% TO 70%
50     A = X% * .04 - 2.1 : R = 0 : I = 0
60     FOR K% = 0% TO 17%
70       T = R*R - I*I + A : I = 2*R*I + Y : R = T
80       IF R*R + I*I > 4 THEN GOTO 100
90     NEXT K%
100    PRINT MID$(C$, K%/2% + 1%, 1%);
110  NEXT X%
120  PRINT
130 NEXT Y
