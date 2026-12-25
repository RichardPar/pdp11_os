program records(output);
{ records, variants, sets, pointers and recursion }
type
	shape = (circle, rect);
	figure = record
		name: packed array [1..8] of char;
		case kind: shape of
			circle: (radius: integer);
			rect: (w, h: integer)
	end;
	link = ^node;
	node = record
		key: integer;
		next: link
	end;
	digits = set of 0..9;
var
	f: figure;
	head, p: link;
	i: integer;
	s: digits;

function fib(n: integer): integer;
begin
	if n < 2 then fib := n
	else fib := fib(n - 1) + fib(n - 2)
end;

begin
	f.name := 'triangle';
	f.kind := rect;
	f.w := 3;
	f.h := 4;
	writeln(f.name, ' area ', f.w * f.h:1);
	head := nil;
	for i := 1 to 5 do begin
		new(p);
		p^.key := i * i;
		p^.next := head;
		head := p
	end;
	p := head;
	while p <> nil do begin
		write(p^.key:4);
		p := p^.next
	end;
	writeln;
	s := [1, 3, 5, 7, 9];
	for i := 0 to 9 do
		if i in s then write(i:2);
	writeln;
	for i := 1 to 10 do
		write(fib(i):4);
	writeln
end.
