/* What c1 needs and our libc lacks: atof, for floating constants.  GCC's
 * double is the PDP-11's D format here, so the value is ready to emit. */
double atof(const char *s)
{
	double v = 0, scale = 1;
	int exp = 0, e = 0, neg = 0, eneg = 0;

	while (*s == ' ' || *s == '\t')
		s++;
	if (*s == '-' || *s == '+')
		neg = *s++ == '-';
	for (; *s >= '0' && *s <= '9'; s++)
		v = v * 10 + (*s - '0');
	if (*s == '.')
		for (s++; *s >= '0' && *s <= '9'; s++, exp--)
			v = v * 10 + (*s - '0');
	if (*s == 'e' || *s == 'E') {
		s++;
		if (*s == '-' || *s == '+')
			eneg = *s++ == '-';
		for (; *s >= '0' && *s <= '9'; s++)
			if (e < 100)
				e = e * 10 + (*s - '0');
		exp += eneg ? -e : e;
	}
	/* D format reaches only 10 to the 38th, for scale too */
	for (e = exp < 0 ? -exp : exp; e > 0 && v != 0; e--) {
		scale *= 10;
		if (scale >= 1e19 || e == 1) {
			v = exp < 0 ? v / scale : v * scale;
			scale = 1;
		}
	}
	return neg ? -v : v;
}
