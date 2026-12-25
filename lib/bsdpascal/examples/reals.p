program reals(output);
{ real arithmetic needs an FP11 }
var
	x, sum: real;
	i: integer;
begin
	sum := 0;
	for i := 1 to 10 do
		sum := sum + 1 / i;
	writeln('H(10) = ', sum:10:6);
	x := 2;
	writeln('sqrt 2 = ', sqrt(x):10:6);
	writeln('exp 1  = ', exp(1.0):10:6);
	writeln('ln 10  = ', ln(10.0):10:6);
	writeln('sin 1  = ', sin(1.0):10:6);
	writeln('cos 1  = ', cos(1.0):10:6);
	writeln('atan 1 * 4 = ', arctan(1.0) * 4:10:6);
	writeln(x)
end.
