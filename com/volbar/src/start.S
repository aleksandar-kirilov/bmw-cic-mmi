! Program entry on QNX: the kernel leaves argc at @r15, argv after it, then the environment and the auxiliary vector.
! r0 is the loader's
! function for the exit. libc is set up with _init_libc(argc, argv, environment, auxv, that function), then main runs with FPSCR as QNX's own crt1 sets it.
	.text
	.global	_start
_start:
	mov	r0, r8
	mov.l	.Lfpval, r4
	mov.l	.Lset, r0
	jsr	@r0
	nop
	mov.l	@r15, r9
	mov	r15, r10
	add	#4, r10
	mov	r9, r11
	add	#1, r11
	shll2	r11
	add	r10, r11
	mov	r11, r7
1:	mov.l	@r7+, r0
	tst	r0, r0
	bf	1b
	mov	r9, r4
	mov	r10, r5
	mov	r11, r6
	mov.l	r8, @-r15		! the fifth argument
	mov.l	.Linit, r0
	jsr	@r0
	nop
	add	#4, r15
	mov	r9, r4
	mov	r10, r5
	mov.l	.Lmain, r0
	jsr	@r0
	mov	r11, r6
	mov.l	.Lexit, r1
	jmp	@r1
	mov	r0, r4
	.align	2
.Lfpval:	.long	0x000C0000
.Lset:	.long	__set_fpscr
.Linit:	.long	_init_libc
.Lmain:	.long	main
.Lexit:	.long	exit
	.section .note.GNU-stack,"",@progbits
