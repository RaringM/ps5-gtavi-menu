// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) RaringM
// From the pad's buttons to one menu event (menu_input.h).

#include "menu_input.h"

void gtavi_menu_input_init(gtavi_menu_input* in, int32_t repeat_delay, int32_t repeat_rate) {
  if (!in) {
    return;
  }
  in->prev = 0;
  in->dir = GTAVI_MENU_EV_NONE;
  in->hold = 0;
  in->repeat_delay = repeat_delay > 0 ? repeat_delay : 1;
  in->repeat_rate = repeat_rate > 0 ? repeat_rate : 1;
}

// The single directional held this frame, by priority (up > down > left > right).
static gtavi_menu_event dir_event(uint32_t b, const gtavi_menu_masks* m) {
  if (b & m->up) {
    return GTAVI_MENU_EV_UP;
  }
  if (b & m->down) {
    return GTAVI_MENU_EV_DOWN;
  }
  if (b & m->left) {
    return GTAVI_MENU_EV_LEFT;
  }
  if (b & m->right) {
    return GTAVI_MENU_EV_RIGHT;
  }
  return GTAVI_MENU_EV_NONE;
}

static uint32_t dir_mask(gtavi_menu_event d, const gtavi_menu_masks* m) {
  switch (d) {
    case GTAVI_MENU_EV_UP:
      return m->up;
    case GTAVI_MENU_EV_DOWN:
      return m->down;
    case GTAVI_MENU_EV_LEFT:
      return m->left;
    case GTAVI_MENU_EV_RIGHT:
      return m->right;
    default:
      return 0;
  }
}

void gtavi_menu_input_resync(gtavi_menu_input* in, uint32_t buttons, const gtavi_menu_masks* m) {
  if (!in || !m) {
    return;
  }
  in->prev = buttons;
  in->dir = dir_event(buttons, m);
  in->hold = 0;
}

gtavi_menu_event gtavi_menu_input_tick(gtavi_menu_input* in, uint32_t buttons,
                                       const gtavi_menu_masks* m) {
  if (!in || !m) {
    return GTAVI_MENU_EV_NONE;
  }

  const uint32_t pressed = buttons & ~in->prev;  // rising edges this frame
  const uint32_t dirs = m->up | m->down | m->left | m->right;
  const int toggle = gtavi_menu_chord_completes(buttons, in->prev, m->toggle, dirs);
  in->prev = buttons;

  // The full chord cancels directional repeat. Only its first press, modifier first,
  // toggles the menu. Holding R1+Left never also moves left.
  if (m->toggle && (buttons & m->toggle) == m->toggle) {
    in->dir = GTAVI_MENU_EV_NONE;
    in->hold = 0;
    return toggle ? GTAVI_MENU_EV_TOGGLE : GTAVI_MENU_EV_NONE;
  }

  // Edge-only events.
  if (pressed & m->back) {
    return GTAVI_MENU_EV_BACK;
  }
  if (pressed & m->select) {
    return GTAVI_MENU_EV_SELECT;
  }

  // Directional with auto-repeat.
  const gtavi_menu_event d = dir_event(buttons, m);
  if (d == GTAVI_MENU_EV_NONE) {
    in->dir = GTAVI_MENU_EV_NONE;
    in->hold = 0;
    return GTAVI_MENU_EV_NONE;
  }
  // A Select or Back frame returns before dir is refreshed, so a direction released on that
  // frame and pressed again still matches dir; its own rising edge marks it fresh.
  if (d != in->dir || (pressed & dir_mask(d, m))) {
    // Fresh direction: fire immediately and start the hold timer.
    in->dir = d;
    in->hold = 0;
    return d;
  }
  // Same direction held: fire again after repeat_delay, then every repeat_rate frames.
  in->hold++;
  if (in->hold < in->repeat_delay) {
    return GTAVI_MENU_EV_NONE;
  }
  const int32_t since = in->hold - in->repeat_delay;
  return (since % in->repeat_rate == 0) ? d : GTAVI_MENU_EV_NONE;
}
