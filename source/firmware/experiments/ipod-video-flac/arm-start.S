/* SPDX-License-Identifier: GPL-3.0-only */
.syntax unified
.cpu arm7tdmi
.arm
.section .text.start, "ax", %progbits
.global _start
_start:
    msr cpsr_c, #0xd3
    ldr sp, =0x11e00000
    bl vflac_probe
.global vflac_probe_done
vflac_probe_done:
    b vflac_probe_done
