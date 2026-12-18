/* SPDX-License-Identifier: GPL-3.0-only */
.syntax unified
.cpu arm7tdmi
.arm
.section .text.flac_classify_registers, "ax", %progbits
.global flac_classify_registers
flac_classify_registers:
    push {r4-r8, lr}
    mov r8, r1
    mov r1, #0x11
    mov r2, #0x22
    mov r3, #0x33
    mov r4, #0x44
    mov r5, #0x55
    mov r6, #0x66
    mov r7, #0x77
    bl flac_source_classify
    stmia r8, {r1-r7}
    pop {r4-r8, pc}
