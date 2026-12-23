@ setjmp/longjmp for the game's code.
@ Android's jmp_buf is 256 bytes; we use the first 104: r4-r11, sp, lr, then d8-d15 (the registers
@ a called function must preserve, in both the game's and our calling convention).
@ sigsetjmp/siglongjmp: the signal mask doesn't exist here, so they are the same as setjmp/longjmp.

    .syntax unified
    .arm
    .text

    .global bx_setjmp
    .global bx_sigsetjmp
    .type bx_setjmp, %function
    .type bx_sigsetjmp, %function
bx_setjmp:
bx_sigsetjmp:
    mov     r12, sp
    stmia   r0!, {r4-r12, lr}       @ 10 words
    vstmia  r0, {d8-d15}            @ 8 doublewords
    mov     r0, #0
    bx      lr

    .global bx_longjmp
    .global bx_siglongjmp
    .type bx_longjmp, %function
    .type bx_siglongjmp, %function
bx_longjmp:
bx_siglongjmp:
    add     r2, r0, #40
    vldmia  r2, {d8-d15}
    ldmia   r0, {r4-r12, lr}
    mov     sp, r12
    movs    r0, r1                  @ longjmp(env, 0) makes setjmp return 1
    moveq   r0, #1
    bx      lr

    .section .note.GNU-stack,"",%progbits
