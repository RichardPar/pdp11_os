# 2.11BSD make: macros, the .c.o suffix rule, a list of objects, a phony target
OBJ = main.o twice.o
CFLAGS = -O

prog: $(OBJ)
	$(CC) -o prog $(OBJ)

main.o: msg.h

clean:
	-rm -f prog $(OBJ)
