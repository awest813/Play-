# Calls main(), then waits forever.
	.set noreorder
	.section .text.start, "ax"
	.globl _start
_start:
	jal	main
	nop
1:	b	1b
	nop
