/* Linked after low.o in the test kernel: pushes the C code to high addresses
 * and the kernel far beyond 56 KB. */
	.text
	.space	24576
