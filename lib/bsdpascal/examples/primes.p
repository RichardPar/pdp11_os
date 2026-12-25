program primes(output);
{ the sieve of Eratosthenes, and 32-bit arithmetic }
const
	n = 500;
var
	sieve: array [2..n] of boolean;
	i, j, count: integer;
	f: integer;
begin
	for i := 2 to n do
		sieve[i] := true;
	for i := 2 to n do
		if sieve[i] then begin
			j := i + i;
			while j <= n do begin
				sieve[j] := false;
				j := j + i
			end
		end;
	count := 0;
	for i := 2 to n do
		if sieve[i] then begin
			count := count + 1;
			write(i:4)
		end;
	writeln;
	writeln(count:1, ' primes up to ', n:1);
	f := 1;
	for i := 1 to 12 do
		f := f * i;
	writeln('12! = ', f:1)
end.
