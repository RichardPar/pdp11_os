10 ! A table of values: the same with an FP11 and with the software
20 FOR I = 1 TO 40
30   X = I * .37 - 5 : Y = I / 7
40   PRINT SIN(X); EXP(X/3); SQR(Y); LOG(Y); ATN(X); X*Y; X/Y; X+Y*1000; INT(X*10)
50 NEXT I
