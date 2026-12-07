	.file	"optimized_hot.c"
	.intel_syntax noprefix
	.text
	.p2align 4
	.globl	dense_loop
	.def	dense_loop;	.scl	2;	.type	32;	.endef
dense_loop:
	push	r15
	push	r14
	push	r13
	push	r12
	push	rbp
	push	rdi
	push	rsi
	push	rbx
	mov	rbp, QWORD PTR 104[rsp]
	mov	rbx, QWORD PTR 112[rsp]
	mov	r12, QWORD PTR 120[rsp]
	test	rdx, rdx
	je	.L1
	lea	rax, [rdx+rdx*2]
	movsd	xmm1, QWORD PTR .LC0[rip]
	movsx	rdi, r8d
	lea	r13, [rcx+rax*4]
	.p2align 4,,10
	.p2align 3
.L8:
	mov	r15d, DWORD PTR 4[rcx]
	pxor	xmm0, xmm0
	mov	edx, DWORD PTR [rcx]
	movzx	r8d, BYTE PTR 10[rcx]
	movzx	r14d, WORD PTR 8[rcx]
	cvtsi2sd	xmm0, r15
	mov	rax, rdx
	mov	rsi, rdx
	mov	r11, r15
	imul	rax, rdi
	sal	rsi, 9
	mov	r10, r15
	imul	r11, r14
	divsd	xmm0, xmm1
	add	rax, r8
	movzx	r8d, BYTE PTR 11[rcx]
	lea	rax, [rax+rax*2]
	lea	rax, 0[rbp+rax*8]
	mulsd	xmm0, QWORD PTR [r9+r14*8]
	comisd	xmm0, QWORD PTR [rax]
	jbe	.L5
	movsd	QWORD PTR [rax], xmm0
.L5:
	cmp	r10d, DWORD PTR 16[rax]
	jbe	.L7
	mov	DWORD PTR 16[rax], r10d
.L7:
	add	QWORD PTR 8[rax], r11
	add	rcx, 12
	add	DWORD PTR 20[rax], 1
	lea	rax, [rsi+r8*8]
	add	QWORD PTR [rbx+rax], r11
	mov	DWORD PTR [r12+rdx*4], 1
	cmp	r13, rcx
	jne	.L8
.L1:
	pop	rbx
	pop	rsi
	pop	rdi
	pop	rbp
	pop	r12
	pop	r13
	pop	r14
	pop	r15
	ret
	.p2align 4
	.globl	sorted_run
	.def	sorted_run;	.scl	2;	.type	32;	.endef
sorted_run:
	lea	rax, [rdx+rdx*2]
	push	r13
	mov	r10, rdx
	movsd	xmm1, QWORD PTR .LC0[rip]
	sal	rax, 2
	push	r12
	lea	rdx, 4[rcx+rax]
	push	rbp
	push	rdi
	push	rsi
	push	rbx
	mov	rdi, QWORD PTR 88[rsp]
	mov	rsi, QWORD PTR 96[rsp]
	mov	ebp, DWORD PTR [rcx+rax]
	jmp	.L21
	.p2align 4,,10
	.p2align 3
.L25:
	add	rdx, 12
	cmp	DWORD PTR -4[rdx], ebp
	jne	.L20
.L21:
	mov	r13d, DWORD PTR [rdx]
	pxor	xmm0, xmm0
	movzx	eax, BYTE PTR 6[rdx]
	movzx	r12d, WORD PTR 4[rdx]
	movzx	ecx, BYTE PTR 7[rdx]
	cvtsi2sd	xmm0, r13
	lea	rax, [rax+rax*2]
	mov	rbx, r13
	mov	r11, r13
	imul	rbx, r12
	lea	rax, [rdi+rax*8]
	divsd	xmm0, xmm1
	mulsd	xmm0, QWORD PTR [r9+r12*8]
	comisd	xmm0, QWORD PTR [rax]
	jbe	.L17
	movsd	QWORD PTR [rax], xmm0
.L17:
	cmp	r11d, DWORD PTR 16[rax]
	jbe	.L19
	mov	DWORD PTR 16[rax], r11d
.L19:
	add	QWORD PTR 8[rax], rbx
	add	r10, 1
	add	DWORD PTR 20[rax], 1
	movzx	eax, cl
	add	QWORD PTR [rsi+rax*8], rbx
	cmp	r10, r8
	jb	.L25
.L20:
	pop	rbx
	mov	rax, r10
	pop	rsi
	pop	rdi
	pop	rbp
	pop	r12
	pop	r13
	ret
	.section .rdata,"dr"
	.align 8
.LC0:
	.long	0
	.long	1079574528
	.ident	"GCC: (tdm64-1) 10.3.0"
