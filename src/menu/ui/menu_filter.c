// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) RaringM
// Hides the menu's button presses from the game (menu_filter.h).

#include "menu_filter.h"

#include "menu_input.h"

uint32_t gtavi_pad_filter_apply(gtavi_pad_filter* f, uint32_t physical, int open) {
  if (!f) {
    return physical;
  }

  // Drop latched bits that are no longer physically held: hiding ends on release.
  f->latched &= physical;

  uint32_t hide = f->latched;
  const uint32_t prev = f->prev;
  f->prev = physical;
  if (open) {
    // Hide every menu-owned bit while the menu is visible.
    hide |= (physical & f->suppress_mask);
  } else {
    // Closed: hides a chord that opens the menu or the Quick Wheel when it completes with R1 first,
    // as the menu reads it, so its buttons do not also act in the game. The other order, the game's
    // own character switcher, reaches the game.
    if (gtavi_menu_chord_completes(physical, prev, f->toggle_mask, f->dir_mask)) {
      hide |= (physical & f->toggle_mask);
    }
    if (gtavi_menu_chord_completes(physical, prev, f->wheel_mask, f->dir_mask)) {
      hide |= (physical & f->wheel_mask);
    }
  }

  // Keep hiding these until they are released (fixes the close/release leak).
  f->latched = hide;
  return physical & ~hide;
}
