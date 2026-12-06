/* The long arithmetic that c1 calls by name.  Its arguments and results are
 * passed as GCC passes them, so these are plain functions.  The a- forms take
 * a pointer to the left operand: "*p /= v". */
#define AS(name) __asm__(name)
typedef unsigned long ulong;

long lmul(long, long) AS("lmul");
long ldiv_(long, long) AS("ldiv");
long lrem(long, long) AS("lrem");
long uldiv(ulong, ulong) AS("uldiv");
long ulrem(ulong, ulong) AS("ulrem");
long almul(long *, long) AS("almul");
long aldiv(long *, long) AS("aldiv");
long alrem(long *, long) AS("alrem");
long ualdiv(ulong *, ulong) AS("ualdiv");
long ualrem(ulong *, ulong) AS("ualrem");

long lmul(long a, long b) { return a * b; }
long ldiv_(long a, long b) { return a / b; }
long lrem(long a, long b) { return a % b; }
long uldiv(ulong a, ulong b) { return a / b; }
long ulrem(ulong a, ulong b) { return a % b; }
long almul(long *p, long v) { return *p *= v; }
long aldiv(long *p, long v) { return *p /= v; }
long alrem(long *p, long v) { return *p %= v; }
long ualdiv(ulong *p, ulong v) { return *p /= v; }
long ualrem(ulong *p, ulong v) { return *p %= v; }

/* c1 refers to this from any file that uses floating point */
int fltused AS("fltused") = 1;
