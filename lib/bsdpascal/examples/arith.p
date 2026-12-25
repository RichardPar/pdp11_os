program arith(output);
{ integers are 32 bits: div, mod, and a division by zero at the end }
var
	a, b, z: integer;
begin
	a := 123456789;
	b := 1000;
	writeln(a div b:1, ' ', a mod b:1);
	a := -100;
	b := 7;
	writeln(a div b:1, ' ', a mod b:1);
	a := 100;
	b := -7;
	writeln(a div b:1, ' ', a mod b:1);
	a := 2000000000;
	b := 70000;
	writeln(a div b:1, ' ', a mod b:1, ' ', a * 1 + b:1);
	z := 0;
	writeln(a div z:1)
end.
