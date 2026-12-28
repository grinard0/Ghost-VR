# DRIVECLUB 1.28's hooks (dc128_sites.h, dc128.c): the code the game's jumps land on.
#
# Every one keeps all of the game's registers and its flags in a struct dc_regs (dc128.h) on the stack, hands that to
# its C function, which may change them, puts them back, runs the instructions its jump took the place of and goes on
# after them. The game's code may keep data below its stack pointer (the red zone): that is stepped over first. The
# game is AVX code, so all 256 bits of its vector registers are kept, and the upper halves are clean for ours.
# SPDX-License-Identifier: GPL-3.0-or-later

	.set	DC_BACK_AT, 32
	.set	DC_BASE_AT, 16
	.set	DC_VRAM_AT, 0x753b40
	.set	DC_VRAM2_AT, 0x753bf0
	.set	DC_MIRRORED_GO, 0x43
	.set	DC_MIRRORED_NONE, 0x2c5

# the game's registers onto the stack as struct dc_regs, then `hook`(rdi: that), then back from it
	.macro	CALL_C hook
	lea	-128(%rsp), %rsp
	pushfq
	push	%rax
	push	%rcx
	push	%rdx
	push	%rsi
	push	%rdi
	push	%r8
	push	%r9
	push	%r10
	push	%r11
	push	%rbx
	push	%rbp
	push	%r12
	push	%r13
	push	%r14
	push	%r15
	mov	%rsp, %rbx
	sub	$512, %rsp
	and	$-32, %rsp
	vmovdqa	%ymm0, 0(%rsp)
	vmovdqa	%ymm1, 32(%rsp)
	vmovdqa	%ymm2, 64(%rsp)
	vmovdqa	%ymm3, 96(%rsp)
	vmovdqa	%ymm4, 128(%rsp)
	vmovdqa	%ymm5, 160(%rsp)
	vmovdqa	%ymm6, 192(%rsp)
	vmovdqa	%ymm7, 224(%rsp)
	vmovdqa	%ymm8, 256(%rsp)
	vmovdqa	%ymm9, 288(%rsp)
	vmovdqa	%ymm10, 320(%rsp)
	vmovdqa	%ymm11, 352(%rsp)
	vmovdqa	%ymm12, 384(%rsp)
	vmovdqa	%ymm13, 416(%rsp)
	vmovdqa	%ymm14, 448(%rsp)
	vmovdqa	%ymm15, 480(%rsp)
	vzeroupper
	cld
	mov	%rbx, %rdi
	call	\hook
	vmovdqa	0(%rsp), %ymm0
	vmovdqa	32(%rsp), %ymm1
	vmovdqa	64(%rsp), %ymm2
	vmovdqa	96(%rsp), %ymm3
	vmovdqa	128(%rsp), %ymm4
	vmovdqa	160(%rsp), %ymm5
	vmovdqa	192(%rsp), %ymm6
	vmovdqa	224(%rsp), %ymm7
	vmovdqa	256(%rsp), %ymm8
	vmovdqa	288(%rsp), %ymm9
	vmovdqa	320(%rsp), %ymm10
	vmovdqa	352(%rsp), %ymm11
	vmovdqa	384(%rsp), %ymm12
	vmovdqa	416(%rsp), %ymm13
	vmovdqa	448(%rsp), %ymm14
	vmovdqa	480(%rsp), %ymm15
	mov	%rbx, %rsp
	pop	%r15
	pop	%r14
	pop	%r13
	pop	%r12
	pop	%rbp
	pop	%rbx
	pop	%r11
	pop	%r10
	pop	%r9
	pop	%r8
	pop	%rdi
	pop	%rsi
	pop	%rdx
	pop	%rcx
	pop	%rax
	popfq
	lea	128(%rsp), %rsp
	.endm

	.macro	ENTRY name
	.p2align 5
	.globl	\name
	.hidden	\name
\name:
	.endm

	.macro	GO_ON site
	jmp	*g_dc+DC_BACK_AT+8*\site(%rip)
	.endm

	.text

	ENTRY	dc_head_tramp
	CALL_C	dc_head_hook
	vmovdqa	0x310(%r15), %xmm0
	vpshufd	$0, %xmm0, %xmm1
	GO_ON	0

	ENTRY	dc_scene_tramp
	CALL_C	dc_scene_hook
	push	%rbp
	mov	%rsp, %rbp
	push	%r15
	push	%r14
	push	%r13
	push	%r12
	push	%rbx
	GO_ON	1

	ENTRY	dc_cull_tramp
	CALL_C	dc_cull_hook
	push	%rbp
	mov	%rsp, %rbp
	push	%r15
	push	%r14
	push	%rbx
	push	%rax
	mov	%rdx, %r14
	GO_ON	2

# the place is stored first: the camera's world is whole when the hook looks at it
	ENTRY	dc_base_tramp
	vmovaps	%xmm0, 0x40(%r12)
	CALL_C	dc_base_hook
	mov	(%r12), %rax
	mov	%r12, %rdi
	GO_ON	3

# the hook makes the call itself. The game was making a call there, so nothing of it is below its stack pointer and
# the registers a call may change hold nothing.
	ENTRY	dc_shake_tramp
	CALL_C	dc_shake_hook
	GO_ON	4

	ENTRY	dc_car_tramp
	CALL_C	dc_car_hook
	push	%rbp
	mov	%rsp, %rbp
	push	%r15
	push	%r14
	push	%r13
	push	%r12
	push	%rbx
	GO_ON	5

	ENTRY	dc_exposure_tramp
	vmovss	%xmm0, 0x6c(%r13)
	CALL_C	dc_exposure_hook
	vmovss	0x6c(%r13), %xmm0
	vmovss	0x68(%r13), %xmm1
	vmovss	%xmm1, -0x5c(%rbp)
	GO_ON	6

# none of the flags are looked at after it, and rax and rdi are set anew at both places it goes on at
	ENTRY	dc_sampler_tramp
	CALL_C	dc_sampler_hook
	cmp	$2, %bl
	jb	1f
	mov	$3, %esi
	mov	$3, %edx
	GO_ON	7
1:	mov	g_dc+DC_BACK_AT+8*7(%rip), %rax
	add	$0x27, %rax
	jmp	*%rax

	ENTRY	dc_limits_tramp
	CALL_C	dc_limits_hook
	vmovss	0x40(%r14), %xmm0
	vmovss	%xmm0, 0x14(%rbx)
	vmovss	0x44(%r14), %xmm0
	GO_ON	8

# the hook leaves in rax whether there is nothing to do; the game sets rdx, rcx and the flags anew at both places, and
# rax at the second
	ENTRY	dc_mirrored_tramp
	CALL_C	dc_mirrored_hook
	mov	g_dc+DC_BACK_AT+8*9(%rip), %rdx
	test	%eax, %eax
	jne	1f
	add	$DC_MIRRORED_GO, %rdx
	xor	%eax, %eax
	jmp	*%rdx
1:	add	$DC_MIRRORED_NONE, %rdx
	jmp	*%rdx

# ---- only as on a PS4 Pro (DC_PRO_TABLE) ----

# the hook does all of it, and the game's caller goes on
	ENTRY	dc_unpack_tramp
	CALL_C	dc_unpack_hook
	ret

# the function itself first (its caller: us), then the hook with its answer in rax and the name in rsi
	ENTRY	dc_heaps_tramp
	push	%rsi
	call	1f
	pop	%rsi
	CALL_C	dc_heaps_hook
	ret
1:	push	%rbp
	mov	%rsp, %rbp
	push	%r15
	push	%r14
	push	%r13
	push	%r12
	push	%rbx
	GO_ON	11

	ENTRY	dc_vram_tramp
	CALL_C	dc_vram_hook
	mov	%esi, %edi
	mov	%edx, %esi
	mov	%ecx, %edx
	mov	g_dc+DC_BASE_AT(%rip), %rax
	add	$DC_VRAM_AT, %rax
	jmp	*%rax

	ENTRY	dc_targets_tramp
	CALL_C	dc_vram_hook
	mov	%esi, %edi
	mov	%edx, %esi
	mov	%ecx, %edx
	mov	%r8d, %ecx
	mov	g_dc+DC_BASE_AT(%rip), %rax
	add	$DC_VRAM2_AT, %rax
	jmp	*%rax

	ENTRY	dc_screen_tramp
	CALL_C	dc_screen_hook
	mov	0x10(%rbp), %eax
	mov	%eax, 0x180(%rbx)
	mov	%r12d, (%rsp)
	lea	-0x68(%rbp), %r15
	GO_ON	14
