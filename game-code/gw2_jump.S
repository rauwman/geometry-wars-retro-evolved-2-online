// setjmp and longjmp for the game module, which has no C library. The slot holds the registers a function has to
// keep (kJumpSlotSize bytes, 16 byte aligned).
        .text
        .intel_syntax noprefix

#if defined(_WIN32)
#define SLOT rcx
#define VALUE edx
#else
#define SLOT rdi
#define VALUE esi
#endif

        .globl gw2_setjmp
        .p2align 4
gw2_setjmp:
        mov rax, [rsp]
        lea r8, [rsp + 8]
        mov [SLOT], rax
        mov [SLOT + 8], r8
        mov [SLOT + 16], rbx
        mov [SLOT + 24], rbp
        mov [SLOT + 32], r12
        mov [SLOT + 40], r13
        mov [SLOT + 48], r14
        mov [SLOT + 56], r15
#if defined(_WIN32)
        mov [SLOT + 64], rsi
        mov [SLOT + 72], rdi
        movaps [SLOT + 80], xmm6
        movaps [SLOT + 96], xmm7
        movaps [SLOT + 112], xmm8
        movaps [SLOT + 128], xmm9
        movaps [SLOT + 144], xmm10
        movaps [SLOT + 160], xmm11
        movaps [SLOT + 176], xmm12
        movaps [SLOT + 192], xmm13
        movaps [SLOT + 208], xmm14
        movaps [SLOT + 224], xmm15
#endif
        xor eax, eax
        ret

        .globl gw2_longjmp
        .p2align 4
gw2_longjmp:
        mov eax, VALUE
        test eax, eax
        jnz 1f
        inc eax
1:      mov r9, SLOT
        mov rbx, [r9 + 16]
        mov rbp, [r9 + 24]
        mov r12, [r9 + 32]
        mov r13, [r9 + 40]
        mov r14, [r9 + 48]
        mov r15, [r9 + 56]
#if defined(_WIN32)
        mov rsi, [r9 + 64]
        mov rdi, [r9 + 72]
        movaps xmm6, [r9 + 80]
        movaps xmm7, [r9 + 96]
        movaps xmm8, [r9 + 112]
        movaps xmm9, [r9 + 128]
        movaps xmm10, [r9 + 144]
        movaps xmm11, [r9 + 160]
        movaps xmm12, [r9 + 176]
        movaps xmm13, [r9 + 192]
        movaps xmm14, [r9 + 208]
        movaps xmm15, [r9 + 224]
#endif
        mov rsp, [r9 + 8]
        jmp qword ptr [r9]
#if defined(__ELF__)
        .section .note.GNU-stack,"",@progbits
#endif
