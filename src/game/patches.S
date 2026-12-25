@ Small fixes inside the game's library (see patches.c and history.c for why each one exists).
    .syntax unified
    .arm
    .text

@ ScorpioDLCIndex::receiveFile (libscorpio 0x476d08) looks the received file up in its list of packages
@ and, at 0x476ee4, reads a flag from the entry it found without checking that it found one. This stub
@ replaces the two instructions there ("ldrb r0, [r6, #16]; cmp r0, #0"). With an entry it does the same
@ and goes on at 0x476eec; without one it logs the name and leaves through the function's own early
@ return at 0x47868c (unlock, return), as for a file that was already received. r0 is dead on both paths.
    .global patch_receivefile_entry
    .type patch_receivefile_entry, %function
patch_receivefile_entry:
    cmp     r6, #0
    beq     1f
    ldrb    r0, [r6, #16]
    cmp     r0, #0
    ldr     r0, =g_patch_rf_continue        @ flags are kept: the next instruction there is "bne"
    ldr     pc, [r0]
1:  ldr     r0, [sp, #52]                   @ the file name (receiveFile keeps its argument there)
    push    {r0-r3, r12, lr}                @ 24 bytes: the stack stays 8-byte aligned
    ldr     r3, =patch_receivefile_unknown
    blx     r3
    pop     {r0-r3, r12, lr}
    ldr     r0, =g_patch_rf_return
    ldr     pc, [r0]
    .ltorg
    .size patch_receivefile_entry, . - patch_receivefile_entry

@ history.c: the game counts something that was done (libscorpio 0xf736a0) and goes through its list to find the entry for it.
@ At 0xf73844, where that begins: r8 the lists, r4 which one, r6 what is looked for; sl is 1 from here on. The original leaves with the
@ entry in r5 at 0xf738ec, or without one at 0xf73888, with the last entry in r5 (0 for an empty list). history_find() does the search.
    .global history_find_entry
    .type history_find_entry, %function
history_find_entry:
    mov     sl, #1
    strb    sl, [r8, #3156]                 @ (the original's own next line)
    mov     r0, r8
    mov     r1, r4
    mov     r2, r6
    sub     sp, sp, #8                      @ history_find's answer: the last entry
    mov     r3, sp
    ldr     ip, =history_find
    blx     ip
    ldr     r5, [sp], #8
    cmp     r0, #0
    movne   r5, r0
    ldrne   r0, =g_history_found
    ldreq   r0, =g_history_not_found
    ldr     pc, [r0]
    .ltorg
    .size history_find_entry, . - history_find_entry

@ pace.c: the game's turn of the town (libscorpio 0x1001500) goes through all buildings at 0x1001a40. r4 the town, r8 the time that has passed (a float), s16 the same.
@ pace_buildings() does that instead, or not; then it goes on at 0x1001ac4 with the time it answers, or leaves at 0x10020fc: the rest comes in the next frame.
    .global town_buildings
    .type town_buildings, %function
town_buildings:
    mov     r0, r4
    mov     r1, r8
    ldr     r12, =pace_buildings
    blx     r12
    mov     r8, r0
    vmov    s16, r0
    cmp     r1, #0
    ldreq   r0, =g_town_goes_on
    ldrne   r0, =g_town_stops
    ldr     pc, [r0]
    .ltorg
    .size town_buildings, . - town_buildings

    .section .note.GNU-stack,"",%progbits
