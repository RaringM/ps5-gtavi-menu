// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) RaringM
#pragma once

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

// Decides which buttons the game may see, so that a press that drives the menu does not also act in
// the game. The pad hook owns the state and is its only writer.
//
// While the menu is open the game sees none of the menu's buttons. Two cases need more than that:
// - Closing. The button that closed the menu (Circle) is still held on the next frame and would
//   reach the game as a fresh press. So every hidden button stays hidden until it is released
//   ("latched").
// - Opening. R1+Left would reach the game as well. When a chord completes with R1 first
//   (gtavi_menu_chord_completes), its buttons are hidden and latched too. The game's character
//   switcher is the other order (hold Left, then R1) and passes through.
//
// What stays: a chord button held before the chord is complete (R1 for some frames before Left)
// reaches the game until then. Avoiding that would delay all input by a frame. scePadReadState must
// not be called from two threads at once; the pad hook has one reader.

typedef struct {
  uint32_t suppress_mask;  // menu-owned bits, hidden from the game while the menu is open
  uint32_t toggle_mask;    // the open chord, hidden while closed when the whole chord is held
  uint32_t latched;        // bits currently hidden; kept hidden until physically released
  uint32_t wheel_mask;     // the Quick Wheel chord, hidden while closed like toggle_mask (0 = none)
  uint32_t dir_mask;       // the D-pad bits: a chord's direction part (0 = plain rule)
  uint32_t prev;           // filter state: last physical word, for the modifier-first rule
} gtavi_pad_filter;

// The buttons the game should see. `physical` is what the pad reports (the worker gets it
// unfiltered elsewhere), `open` is nonzero while the menu is visible. Updates f->latched: a
// released button is no longer hidden.
uint32_t gtavi_pad_filter_apply(gtavi_pad_filter* f, uint32_t physical, int open);

#ifdef __cplusplus
}
#endif
