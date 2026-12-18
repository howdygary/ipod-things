/* SPDX-License-Identifier: GPL-3.0-only */
.syntax unified
.cpu arm7tdmi
.arm
.section .text.flac_source_classify, "ax", %progbits
.global flac_source_classify
flac_source_classify:
    /* Apple preserves r1-r7 here, including the C ABI's volatile r1-r3. */
    push {r1-r7, lr}
    bl flac_source_classify_impl
    pop {r1-r7, pc}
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
