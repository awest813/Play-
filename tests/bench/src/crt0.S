# Minimal start-up code for the benchmark programs: no C library, no SDK.
# Asks the kernel for a stack (SetupThread, as the PS2 SDK's crt0 does),
# clears .bss, then calls main() and exits.

	.set noreorder
	.set noat
	.section .text.start, "ax"
	.globl _start
	.ent _start
_start:
	# Clear .bss
	la	$8, _bss_start
	la	$9, _bss_end
1:	sltu	$10, $8, $9
	beqz	$10, 2f
	nop
	sw	$0, 0($8)
	b	1b
	addiu	$8, $8, 4
2:
	# SetupThread(gp, stack = -1 (top of RAM), stack size, args, root)
	la	$4, _gp
	li	$5, -1
	li	$6, 0x10000
	la	$7, _args
	move	$8, $0
	move	$28, $4
	li	$3, 0x3C
	syscall
	move	$29, $2

	jal	main
	nop

	# Exit(return value of main)
	move	$4, $2
	li	$3, 0x04
	syscall
3:	b	3b
	nop
	.end _start

	.bss
	.align 4
_args:
	.space 256
