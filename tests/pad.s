/* Linked after low.o in the test kernel: pushes the C code to high addresses
 * and the kernel well beyond 56 KB in all, text and data.  The text may not
 * pass 57344 bytes, so this cannot be more than the room the real kernel leaves. */
	.text
	.space	4096
