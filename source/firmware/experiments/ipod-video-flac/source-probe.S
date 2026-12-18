/* SPDX-License-Identifier: GPL-3.0-only */
.syntax unified
.cpu arm7tdmi
.arm
.section .text.native_factory_original, "ax", %progbits
.global native_factory_original
native_factory_original:
    push {r4-r8, lr}
    ldr pc, =0x1287cc
.section .text.native_classify_original, "ax", %progbits
.global native_classify_original
native_classify_original:
    push {r1-r7, lr}
    ldr pc, =0xdc8b4
