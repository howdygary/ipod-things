/* SPDX-License-Identifier: GPL-3.0-only */
/* GaryOS's UI identifiers in Apple's string, element and settings ID spaces. Each is unused in package 13
 * (no resource, no View or Menu halfword, no literal word of the code has it; layout.mjs and menus.mjs
 * check this at every build) and differs from iPod5.5Firm's patch IDs. menus.mjs reads the values here. */
#ifndef UIIDS_H
#define UIIDS_H

#define UI_ID_PANE              0x7e60       /* the split main menu's pane label element (layout.mjs) */
#define UI_LABEL_COVER_FLOW     0x7e61       /* Music > "Cover Flow" */
#define UI_LABEL_SPLIT_MENU     0x7e62       /* Settings > "Split Menu" */
#define UI_KEY_SPLIT_MENU       0x60007e63u  /* its settings key; the hooks see the low half, 0x7e63 */

#endif
