// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) RaringM
#pragma once

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

// Turns the buttons held in this frame into at most one menu event, and repeats a held direction.
// Which bit is which button comes from the input parameters (the masks), not from here.
//
// The repeat counts frames, not time, because the worker ticks exactly once per game frame, and
// tests get the same result every time. So the repeat is faster at a higher frame rate. The default
// is a delay of 15 frames, then every 4th frame.

typedef enum {
  GTAVI_MENU_EV_NONE = 0,
  GTAVI_MENU_EV_UP,
  GTAVI_MENU_EV_DOWN,
  GTAVI_MENU_EV_LEFT,
  GTAVI_MENU_EV_RIGHT,
  GTAVI_MENU_EV_SELECT,
  GTAVI_MENU_EV_BACK,
  GTAVI_MENU_EV_TOGGLE,  // open when closed, close/back when open
} gtavi_menu_event;

// Button masks over the pad sample (each a bitmask; TOGGLE is a chord of all its bits).
typedef struct {
  uint32_t up;
  uint32_t down;
  uint32_t left;
  uint32_t right;
  uint32_t select;
  uint32_t back;
  uint32_t toggle;
} gtavi_menu_masks;

// A chord is complete when its modifier came first: every bit is held now, a direction was newly
// pressed, and every other bit (R1) was already held on the previous frame. So R1 then Left opens
// the menu. The reverse order is the game's character switcher and does not, nor does pressing both
// in the same frame. A chord without a direction or without a modifier needs all its bits held and
// any of them newly pressed.
static inline int gtavi_menu_chord_completes(uint32_t buttons, uint32_t prev, uint32_t chord,
                                             uint32_t dirs) {
  if (!chord || (buttons & chord) != chord) {
    return 0;
  }
  const uint32_t pressed = buttons & ~prev;
  const uint32_t mod = chord & ~dirs;
  const uint32_t dir = chord & dirs;
  if (!mod || !dir) {
    return (pressed & chord) != 0;
  }
  return (pressed & dir) != 0 && (prev & mod) == mod;
}

typedef struct {
  uint32_t prev;         // previous frame's buttons, for edge detection
  gtavi_menu_event dir;  // the directional currently repeating (NONE if none held)
  int32_t hold;          // frames `dir` has been held
  int32_t repeat_delay;  // frames before the first repeat
  int32_t repeat_rate;   // frames between repeats
} gtavi_menu_input;

void gtavi_menu_input_init(gtavi_menu_input* in, int32_t repeat_delay, int32_t repeat_rate);

// After a gap in which no tick ran (a pause, a stall) or the buttons were withheld (the system
// keyboard): `buttons` count as already held. Nothing held at that moment is a new press, a
// finished chord or a fresh direction. A held direction repeats again after the usual delay.
void gtavi_menu_input_resync(gtavi_menu_input* in, uint32_t buttons, const gtavi_menu_masks* m);

// One frame, at most one event (GTAVI_MENU_EV_NONE for none). Priority: TOGGLE (the menu chord) >
// BACK > SELECT > directions, with repeat. While the whole chord is held, its direction (Left in
// R1+Left) is not also navigation; the core withholds it until it is released
// (gtavi_menu_core.eaten).
gtavi_menu_event gtavi_menu_input_tick(gtavi_menu_input* in, uint32_t buttons,
                                       const gtavi_menu_masks* m);

#ifdef __cplusplus
}
#endif
