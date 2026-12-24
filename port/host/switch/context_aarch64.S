/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
// The switch between execution contexts on the Switch (context_switch.c): the registers the
// aarch64 PCS keeps across a call -- x19-x28, x29 (fp), x30 (lr), sp, and d8-d15 -- on the
// context's own stack, the stack pointer kept in the context. There is no per-thread stack
// bounds record to switch (and no guard pages: the window is one flat mapping), so nothing
// else needs saving: FPCR/FPSR are process-wide on the Switch, as the x87 control word is not.
//
// The frame khdays_context_create builds for a new context pops to the trampoline with its
// KhdaysContext * in x19.

// void khdays_context_jump(void **save_sp, void *load_sp)
//   x0 = where this context's sp is saved, x1 = the sp the other context left
.section .text
.global khdays_context_jump
khdays_context_jump:
    stp x29, x30, [sp, #-16]!
    stp x27, x28, [sp, #-16]!
    stp x25, x26, [sp, #-16]!
    stp x23, x24, [sp, #-16]!
    stp x21, x22, [sp, #-16]!
    stp x19, x20, [sp, #-16]!
    stp d14, d15, [sp, #-16]!
    stp d12, d13, [sp, #-16]!
    stp d10, d11, [sp, #-16]!
    stp d8,  d9,  [sp, #-16]!
    mov x2, sp
    str x2, [x0]
    mov sp, x1
    ldp d8,  d9,  [sp], #16
    ldp d10, d11, [sp], #16
    ldp d12, d13, [sp], #16
    ldp d14, d15, [sp], #16
    ldp x19, x20, [sp], #16
    ldp x21, x22, [sp], #16
    ldp x23, x24, [sp], #16
    ldp x25, x26, [sp], #16
    ldp x27, x28, [sp], #16
    ldp x29, x30, [sp], #16
    ret

// A new context's first return lands here, its KhdaysContext * in x19. The stack is 16-byte
// aligned, as the frame khdays_context_create built ends exactly at the stack's top.
.section .text
.global khdays_context_trampoline
khdays_context_trampoline:
    mov x0, x19
    b khdays_context_started     // never returns (context.h)

.section .note.GNU-stack,"",%progbits
