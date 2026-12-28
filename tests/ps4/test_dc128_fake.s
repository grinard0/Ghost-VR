# The game around DRIVECLUB's hooked places, for test_dc128.c (x86-64, macOS, run by Rosetta on Apple silicon).
# SPDX-License-Identifier: GPL-3.0-or-later
	.text

# game_run(rdi = struct run in, rsi = struct run out, rdx = where): every register, the flags and the stack pointer from
# `in`, then a jump to `where`, as the game's code comes to a place inside itself. game_back, where the code after the
# place leads, keeps all of them in `out`, touching neither the flags nor what is below the stack pointer.
	.globl	_game_run, _game_back
_game_run:
	push	%rbx
	push	%rbp
	push	%r12
	push	%r13
	push	%r14
	push	%r15
	mov	%rsp, host_sp(%rip)
	mov	%rsi, out_at(%rip)
	mov	%rdx, go_to(%rip)
	mov	%rdi, %rax
	vmovdqu	160(%rax), %ymm0
	vmovdqu	192(%rax), %ymm1
	vmovdqu	224(%rax), %ymm2
	vmovdqu	256(%rax), %ymm3
	vmovdqu	288(%rax), %ymm4
	vmovdqu	320(%rax), %ymm5
	vmovdqu	352(%rax), %ymm6
	vmovdqu	384(%rax), %ymm7
	vmovdqu	416(%rax), %ymm8
	vmovdqu	448(%rax), %ymm9
	vmovdqu	480(%rax), %ymm10
	vmovdqu	512(%rax), %ymm11
	vmovdqu	544(%rax), %ymm12
	vmovdqu	576(%rax), %ymm13
	vmovdqu	608(%rax), %ymm14
	vmovdqu	640(%rax), %ymm15
	mov	0(%rax), %r15
	mov	8(%rax), %r14
	mov	16(%rax), %r13
	mov	24(%rax), %r12
	mov	32(%rax), %rbp
	mov	40(%rax), %rbx
	mov	48(%rax), %r11
	mov	56(%rax), %r10
	mov	64(%rax), %r9
	mov	72(%rax), %r8
	mov	80(%rax), %rdi
	mov	88(%rax), %rsi
	mov	96(%rax), %rdx
	mov	104(%rax), %rcx
	pushq	120(%rax)
	popfq
	mov	128(%rax), %rsp
	mov	112(%rax), %rax
	jmp	*go_to(%rip)

_game_back:
	mov	%rax, was_ax(%rip)
	mov	%rsp, was_sp(%rip)
	lea	small_top(%rip), %rsp
	pushfq
	mov	out_at(%rip), %rax
	mov	%r15, 0(%rax)
	mov	%r14, 8(%rax)
	mov	%r13, 16(%rax)
	mov	%r12, 24(%rax)
	mov	%rbp, 32(%rax)
	mov	%rbx, 40(%rax)
	mov	%r11, 48(%rax)
	mov	%r10, 56(%rax)
	mov	%r9, 64(%rax)
	mov	%r8, 72(%rax)
	mov	%rdi, 80(%rax)
	mov	%rsi, 88(%rax)
	mov	%rdx, 96(%rax)
	mov	%rcx, 104(%rax)
	mov	was_ax(%rip), %rcx
	mov	%rcx, 112(%rax)
	pop	%rcx
	mov	%rcx, 120(%rax)
	mov	was_sp(%rip), %rcx
	mov	%rcx, 128(%rax)
	vmovdqu	%ymm0, 160(%rax)
	vmovdqu	%ymm1, 192(%rax)
	vmovdqu	%ymm2, 224(%rax)
	vmovdqu	%ymm3, 256(%rax)
	vmovdqu	%ymm4, 288(%rax)
	vmovdqu	%ymm5, 320(%rax)
	vmovdqu	%ymm6, 352(%rax)
	vmovdqu	%ymm7, 384(%rax)
	vmovdqu	%ymm8, 416(%rax)
	vmovdqu	%ymm9, 448(%rax)
	vmovdqu	%ymm10, 480(%rax)
	vmovdqu	%ymm11, 512(%rax)
	vmovdqu	%ymm12, 544(%rax)
	vmovdqu	%ymm13, 576(%rax)
	vmovdqu	%ymm14, 608(%rax)
	vmovdqu	%ymm15, 640(%rax)
	vzeroupper
	cld
	mov	host_sp(%rip), %rsp
	pop	%r15
	pop	%r14
	pop	%r13
	pop	%r12
	pop	%rbp
	pop	%rbx
	ret

	.data
	.p2align 4
host_sp: .quad	0
out_at:	.quad	0
go_to:	.quad	0
was_ax:	.quad	0
was_sp:	.quad	0
	.quad	0
	.space	256
small_top:
	.quad	0
