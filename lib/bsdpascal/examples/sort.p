program sort(input, output);
{ reads integers, one to a line, from the input and sorts them: var parameters, nested procedures,
  case, repeat, a typed file and string output }
const
	max = 100;
type
	list = array [1..max] of integer;
var
	a: list;
	n, i: integer;
	f: file of integer;

procedure swap(var x, y: integer);
var t: integer;
begin
	t := x; x := y; y := t
end;

procedure quicksort(var v: list; lo, hi: integer);
var i, j, pivot: integer;
	procedure partition;
	begin
		i := lo; j := hi;
		pivot := v[(lo + hi) div 2];
		repeat
			while v[i] < pivot do i := i + 1;
			while v[j] > pivot do j := j - 1;
			if i <= j then begin
				swap(v[i], v[j]);
				i := i + 1;
				j := j - 1
			end
		until i > j
	end;
begin
	partition;
	if lo < j then quicksort(v, lo, j);
	if i < hi then quicksort(v, i, hi)
end;

function sum(var v: list; n: integer): integer;
var i, s: integer;
begin
	s := 0;
	for i := 1 to n do s := s + v[i];
	sum := s
end;

begin
	n := 0;
	while not eof do begin
		n := n + 1;
		readln(a[n])
	end;
	quicksort(a, 1, n);
	for i := 1 to n do
		write(a[i]:5);
	writeln;
	writeln('sum ', sum(a, n):1);
	rewrite(f, '/tmp/sort.dat');
	for i := 1 to n do
		write(f, a[i]);
	reset(f, '/tmp/sort.dat');
	i := 0;
	while not eof(f) do begin
		i := i + 1;
		read(f, a[i])
	end;
	case n of
		0: writeln('nothing');
		1, 2, 3, 4, 5, 6, 7, 8, 9, 10: writeln('a few: ', n:1)
	end;
	writeln('read back ', i:1, ', largest ', a[i]:1)
end.
