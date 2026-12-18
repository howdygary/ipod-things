/* SPDX-License-Identifier: GPL-3.0-only */
/* GaryOS's stand-in for the eApp SDK header that game.c includes: game.c (the pinned copy, unchanged)
 * needs only eapp_random(). g2048.c defines it with a seedable xorshift. */
#ifndef EAPP_H
#define EAPP_H
#include <stdint.h>

uint32_t eapp_random(void);

#endif
