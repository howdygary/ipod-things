/* SPDX-License-Identifier: GPL-3.0-only */
#include <stdint.h>

/* ARM7TDMI has no CLZ instruction. Keep the decoder's Rice fast path freestanding. */
int __clzsi2(uint32_t value)
{
    int n = 0;
    if (!value) return 32;
    if (!(value & 0xffff0000u)) { value <<= 16; n += 16; }
    if (!(value & 0xff000000u)) { value <<= 8; n += 8; }
    if (!(value & 0xf0000000u)) { value <<= 4; n += 4; }
    if (!(value & 0xc0000000u)) { value <<= 2; n += 2; }
    return n + !(value & 0x80000000u);
}
