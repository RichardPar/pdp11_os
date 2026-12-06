%{
#include <stdio.h>
%}
%token NUM
%left '+' '-'
%left '*' '/'
%%
list:	| list e '\n'	{ printf("= %d\n", $2); }
	;
e:	e '+' e		{ $$ = $1 + $3; }
	| e '-' e	{ $$ = $1 - $3; }
	| e '*' e	{ $$ = $1 * $3; }
	| e '/' e	{ $$ = $1 / $3; }
	| '(' e ')'	{ $$ = $2; }
	| NUM
	;
%%
yylex()
{
	int c;

	while ((c = getchar()) == ' ')
		;
	if (c >= '0' && c <= '9') {
		for (yylval = 0; c >= '0' && c <= '9'; c = getchar())
			yylval = yylval * 10 + c - '0';
		ungetc(c, stdin);
		return NUM;
	}
	return c == EOF ? 0 : c;
}
yyerror(s) char *s; { printf("%s\n", s); }
main() { return yyparse(); }
