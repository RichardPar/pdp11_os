/* Linked after low.o in the test kernel: pushes the C code to high addresses,
 * its text on into I page 7 (past 57344), and the kernel well beyond 56 KB in
 * all, text and data.  The text may not pass 59392 bytes, so this cannot be
 * more than the room the real kernel leaves. */
	.text
	.space	1024
