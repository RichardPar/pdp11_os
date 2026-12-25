# The compiler puts a global with no initialiser in .data, where old C meant a common symbol (pi's 0.h
# defines its variables in every file).  Turn   .globl _x / _x: .=.+ N   into   .comm _x,N
/^[ \t]*\.globl[ \t]/ { g[$2] = 1 }
{
	if (match($0, /^[A-Za-z_][A-Za-z_0-9]*:[ \t]+\.=\.\+[ \t]*[0-7]+[ \t]*$/)) {
		name = $0; sub(/:.*/, "", name)
		if (name in g) {
			n = $0; sub(/.*\+[ \t]*/, "", n)
			print "\t.comm\t" name "," n
			next
		}
	}
	print
}
