// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) RaringM
#pragma once

#include "platform/worker_platform.h"

// GTA VI PPSA38500 01.002.001 controller-input landmarks and menu button mapping. The pad's own
// layout and bits are the console's (platform/ps5/pad.h).
// The GOT-slot identity is read from the executable (JMPREL R_X86_64_JUMP_SLOT -> NID YndgXqQVV7c =
// scePadReadState). Live = linked + 0x400000 (fixed base, no ASLR).

// scePadReadState import GOT slot. It lives in PT_GNU_RELRO (read-only after relocation);
// the loader swaps it with a kernel write, which ignores the page protection.
#define GTAVI_PAD_READ_STATE_GOT_LIVE 0x0a7ea780ull  // linked 0x0a3ea780

// i32: the button layout chosen in the game's settings. 2 = left-handed, with the horn
// on R3, aim on R2 and fire on L2. The game writes it a moment before it applies the new layout.
#define GTAVI_PAD_LAYOUT_ADDR_LIVE 0x0dbb3074ull  // linked 0x0d7b3074
#define GTAVI_PAD_LAYOUT_LEFT_HANDED 2

// Buttons No-Clip owns while it is active and the menu is closed (masked out of the game's sample,
// and the L2/R2 analog values zeroed): altitude, the speed step and the exit (no aiming or firing).
#define GTAVI_NOCLIP_SUPPRESS_MASK (GTAVI_PAD_L2 | GTAVI_PAD_R2 | GTAVI_PAD_L3 | GTAVI_PAD_CIRCLE)

// Menu button mapping (events). TOGGLE is a chord: all its bits must be held together.
#define GTAVI_MENU_MASK_UP GTAVI_PAD_UP
#define GTAVI_MENU_MASK_DOWN GTAVI_PAD_DOWN
#define GTAVI_MENU_MASK_LEFT GTAVI_PAD_LEFT
#define GTAVI_MENU_MASK_RIGHT GTAVI_PAD_RIGHT
#define GTAVI_MENU_MASK_SELECT GTAVI_PAD_CROSS
#define GTAVI_MENU_MASK_BACK GTAVI_PAD_CIRCLE
#define GTAVI_MENU_MASK_TOGGLE (GTAVI_PAD_R1 | GTAVI_PAD_LEFT)
#define GTAVI_MENU_MASK_FAV GTAVI_PAD_SQUARE  // pin / unpin a favourite
// Detail card pages (as the game's own vehicle card): R3 while the list menu is open. R3 is already
// in the suppress mask below, so the game's look-behind never sees it then.
#define GTAVI_MENU_MASK_CARD GTAVI_PAD_R3
// Quick Wheel chord: the mirror of the menu chord (L1 is the game's weapon wheel).
#define GTAVI_MENU_MASK_WHEEL (GTAVI_PAD_R1 | GTAVI_PAD_RIGHT)
// Section switching while the menu is open: a tap of L1 / R1 alone (both are in the suppress mask
// below, so the game never sees them then). R1 held with a direction stays the chords above.
#define GTAVI_MENU_MASK_SECT_PREV GTAVI_PAD_L1
#define GTAVI_MENU_MASK_SECT_NEXT GTAVI_PAD_R1

// Buttons the menu owns (masked out of the game's sample while the menu is visible).
#define GTAVI_MENU_SUPPRESS_MASK                                                        \
  (GTAVI_PAD_UP | GTAVI_PAD_DOWN | GTAVI_PAD_LEFT | GTAVI_PAD_RIGHT | GTAVI_PAD_CROSS | \
   GTAVI_PAD_CIRCLE | GTAVI_PAD_SQUARE | GTAVI_PAD_L1 | GTAVI_PAD_R1 | GTAVI_PAD_R3)
