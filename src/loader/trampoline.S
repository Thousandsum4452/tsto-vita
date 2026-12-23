@ Where the "missing import" thunks jump (see so_loader.c): r12 holds the import's number.
@ Logs it once (so_missing_called) and returns 0 to the game.
    .syntax unified
    .arm
    .text
    .global so_missing_trampoline
    .type so_missing_trampoline, %function
so_missing_trampoline:
    push {r4, lr}
    mov r0, r12
    bl so_missing_called
    mov r0, #0
    mov r1, #0
    pop {r4, pc}
    .size so_missing_trampoline, . - so_missing_trampoline

    .section .note.GNU-stack,"",%progbits
