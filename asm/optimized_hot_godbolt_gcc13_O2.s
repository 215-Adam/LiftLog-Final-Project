# x86-64 gcc 13.2 -O2 (Intel syntax), from Compiler Explorer for asm/optimized_hot.c
dense_loop:
        push    r15
        push    r14
        push    r13
        push    r12
        push    rbp
        push    rbx
        mov     r12, QWORD PTR [rsp+56]
        test    rsi, rsi
        je      .L1
        movsx   rbx, edx
        lea     rdx, [rsi+rsi*2]
        mov     rax, rdi
        mov     rbp, rcx
        movsd   xmm1, QWORD PTR .LC0[rip]
        lea     r13, [rdi+rdx*4]
.L8:
        mov     r15d, DWORD PTR [rax+4]
        pxor    xmm0, xmm0
        mov     ecx, DWORD PTR [rax]
        movzx   edx, BYTE PTR [rax+10]
        movzx   r14d, WORD PTR [rax+8]
        cvtsi2sd        xmm0, r15
        mov     rsi, rcx
        mov     r11, rcx
        mov     r10, r15
        imul    rsi, rbx
        sal     r11, 9
        mov     rdi, r15
        imul    r10, r14
        divsd   xmm0, xmm1
        add     rdx, rsi
        movzx   esi, BYTE PTR [rax+11]
        lea     rdx, [rdx+rdx*2]
        lea     rdx, [r8+rdx*8]
        mulsd   xmm0, QWORD PTR [rbp+0+r14*8]
        comisd  xmm0, QWORD PTR [rdx]
        jbe     .L5
        movsd   QWORD PTR [rdx], xmm0
.L5:
        cmp     DWORD PTR [rdx+16], edi
        jnb     .L7
        mov     DWORD PTR [rdx+16], edi
.L7:
        add     QWORD PTR [rdx+8], r10
        add     rax, 12
        add     DWORD PTR [rdx+20], 1
        lea     rdx, [r11+rsi*8]
        add     QWORD PTR [r9+rdx], r10
        mov     DWORD PTR [r12+rcx*4], 1
        cmp     r13, rax
        jne     .L8
.L1:
        pop     rbx
        pop     rbp
        pop     r12
        pop     r13
        pop     r14
        pop     r15
        ret
sorted_run:
        lea     rax, [rsi+rsi*2]
        push    r13
        mov     r11, rdx
        movsd   xmm1, QWORD PTR .LC0[rip]
        sal     rax, 2
        push    r12
        lea     rdx, [rdi+4+rax]
        push    rbp
        push    rbx
        mov     rbx, rcx
        mov     ebp, DWORD PTR [rdi+rax]
        jmp     .L21
.L25:
        add     rdx, 12
        cmp     DWORD PTR [rdx-4], ebp
        jne     .L20
.L21:
        mov     r13d, DWORD PTR [rdx]
        pxor    xmm0, xmm0
        movzx   eax, BYTE PTR [rdx+6]
        movzx   r12d, WORD PTR [rdx+4]
        movzx   ecx, BYTE PTR [rdx+7]
        cvtsi2sd        xmm0, r13
        lea     rax, [rax+rax*2]
        mov     r10, r13
        mov     rdi, r13
        imul    r10, r12
        lea     rax, [r8+rax*8]
        divsd   xmm0, xmm1
        mulsd   xmm0, QWORD PTR [rbx+r12*8]
        comisd  xmm0, QWORD PTR [rax]
        jbe     .L17
        movsd   QWORD PTR [rax], xmm0
.L17:
        cmp     DWORD PTR [rax+16], edi
        jnb     .L19
        mov     DWORD PTR [rax+16], edi
.L19:
        add     QWORD PTR [rax+8], r10
        add     rsi, 1
        add     DWORD PTR [rax+20], 1
        movzx   eax, cl
        add     QWORD PTR [r9+rax*8], r10
        cmp     rsi, r11
        jb      .L25
.L20:
        pop     rbx
        mov     rax, rsi
        pop     rbp
        pop     r12
        pop     r13
        ret
.LC0:
        .long   0
        .long   1079574528
