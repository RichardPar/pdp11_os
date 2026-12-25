program files(output);
{ a text file written, then read back }
var
	f: text;
	n, total: integer;
begin
	rewrite(f, '/tmp/pas.txt');
	for n := 1 to 5 do
		writeln(f, n * 10);
	reset(f, '/tmp/pas.txt');
	total := 0;
	while not eof(f) do begin
		read(f, n);
		readln(f);
		total := total + n
	end;
	writeln('total ', total:1)
end.
