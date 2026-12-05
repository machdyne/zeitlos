/* Zeitlos billiards -- rvbench's start: a stack, main, then a halt. */
	.section .text.start
	.globl _start
_start:
	li sp, 0x80400000
	call main
	ebreak
1:	j 1b
