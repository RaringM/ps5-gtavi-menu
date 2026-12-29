// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) RaringM
#pragma once

#include "menu_favorites.h"
#include "menu_input.h"
#include "menu_nav.h"
#include "menu_overlay.h"
#include "menu_theme.h"
#include "menu_toast.h"

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

// The menu core: the menu's whole logic for one frame. From the buttons held now it finds one
// event, moves through the pages, calls the row's callback when a value changed or an action was
// chosen, and keeps the selection on screen. The worker owns one core and steps it each frame, then
// builds the scene that the presenter draws (menu_scene.h). It knows neither the pad nor the
// drawing, so it runs in tests on a PC.

typedef struct gtavi_menu_core {
  gtavi_menu_state state;
  gtavi_menu_input input;
  gtavi_menu_theme theme;
  gtavi_menu_masks masks;
  gtavi_favorites favs;   // the user's pinned options (persistable words; menu_favorites.h)
  uint32_t sampled_buttons;  // this step before filtering, also used by player controls
  gtavi_toasts toasts;    // notifications (menu_toast.h)
  uint32_t log_seen;      // notification history revision at the last focus snapshot
  gtavi_overlay overlay;  // the gameplay hint outside the menu (menu_overlay.h)
  uint32_t now_ms;        // the worker's clock (gtavi_menu_core_set_time); toasts expire by it
  uint32_t wheel_chord;   // pad bits that open/close the Quick Wheel together (0 = none)
  uint32_t wheel_prev;    // pad bits last frame (wheel chord edge)
  uint32_t eaten;         // buttons held since a surface opened: not pressed until released
  int32_t wheel_armed;    // 1 once the chord's modifier (R1) was released since it last fired
  // The last row a press fired (gtavi_menu_core_step), for the readout: which surface, which item.
  uint32_t fire_count;   // rows fired by a press since init (list menu and Quick Wheel)
  uint32_t fire_id;      // the item's id
  int32_t fire_value;    // the value its callback received
  uint32_t fire_src;     // GTAVI_FIRE_MENU / GTAVI_FIRE_WHEEL / GTAVI_FIRE_RESTORE
  uint32_t wheel_opens;  // times the Quick Wheel opened
  // The played character's generation (the worker sets it before each step). A result bound to a
  // press is reported only while it is still the press's generation, never to a replacement.
  uint32_t session;
  // The last action the Quick Wheel fired and closed on, followed until its operation ends. The
  // closed wheel cannot show the row, so a failure that arrives later is told once in a toast. An
  // edit of the favourites also drops it, because it can fill the same slot with another entry.
  struct {
    const gtavi_menu_item* it;  // 0 = nothing followed
    uint32_t session, favs, t0;
    uint32_t text;   // a fingerprint of the row's text before the press (the buffer may be reused)
    uint32_t label;  // and of its label, which may be rewritten too
    int32_t status;  // the row's status before the press, PENDING once seen in flight
    uint32_t tick;   // the row's outcome_tick before the press (fixed baseline through PENDING)
  } wheel_follow;
  // Each level's selected row as of the last step (by id, with the row count then), so rows that
  // appear or go above it keep the selection on its row (gtavi_menu_core_step).
  struct {
    const gtavi_menu_page* page;
    uint32_t from;
    uint32_t id;
    int32_t count;
    int32_t selected;
  } anchor[GTAVI_MENU_MAX_DEPTH];
  // Section buttons (gtavi_menu_core_set_section_buttons): a tap of one, with nothing else pressed
  // while it is held, opens the previous / next top-level section.
  uint32_t sect_prev, sect_next;  // pad bits (L1, R1); 0 = off
  uint32_t sect_down;             // the section button being held (0 = none)
  uint32_t sect_other;            // any other bit seen while it was held (then it is not a tap)
  // Section buttons that are no tap until released: L1 and R1 down together (to the root), or held
  // through a gap.
  uint32_t sect_spent;
  uint32_t card_prev;  // pad bits last frame (card button edge)
  // Circle: a tap goes back on release, a hold of GTAVI_MENU_HOLD_CLOSE_MS closes the
  // menu from any depth (never both). In a confirmation or a capture the hold cancels it first,
  // then closes on the next step. The Quick Wheel keeps closing on the press.
  uint32_t back_t0;       // now_ms when Circle went down
  // This press of Circle belongs to whatever had it first, until it is released
  int32_t back_held;
  int32_t back_fired;     // release must not send Back (held to close or resynced)
  int32_t close_pending;  // close on the next step (after cancelling a confirmation / capture)
  // Reopening where the menu was left (theme.reopen): for each level that was open, the id of the
  // row that opened it (the page is that row's child). On the next open the levels are rebuilt as
  // long as every row on the way is still there and usable. Only ids, no pointers, because this
  // struct lives in worker memory.
  uint32_t last_from[GTAVI_MENU_MAX_DEPTH];
  int32_t last_depth;
  uint32_t lost_adjust;  // directions held when the selected row disappeared, until released
} gtavi_menu_core;
#define GTAVI_MENU_HOLD_CLOSE_MS 500u
#define GTAVI_MENU_HOLD_RING_MS 120u  // a hold shows its ring after this (a tap never does)

// A replacement record must not inherit a child path (such as the previous owner's keyboard).
static inline void gtavi_menu_saved_focus(gtavi_menu_core* c, const gtavi_menu_item* from,
                                          uint32_t delete_id, int shifted) {
  gtavi_menu_reset_memo(&c->state, from, shifted ? 0 : delete_id);
  if (shifted && c->last_depth > c->state.depth) {
    c->last_depth = c->state.depth;
  }
}

// A subject can disappear while its row remains selectable, including in Favorites.
static inline void gtavi_menu_cancel_confirm(gtavi_menu_core* c, uint32_t id) {
  const int32_t d = c->state.depth;
  if (c->state.confirm && d > 0 && c->anchor[d - 1].id == id) {
    c->state.confirm = GTAVI_CONFIRM_NONE;
  }
}

// Initialize with the root page and the pad button masks (the theme is defaulted; override its
// fields afterwards to retheme).
void gtavi_menu_core_init(gtavi_menu_core* c, const gtavi_menu_page* root,
                          const gtavi_menu_masks* masks);

// Map the favourites button (the pad's Square bit; 0 disables pinning and its hint).
void gtavi_menu_core_set_fav_button(gtavi_menu_core* c, uint32_t mask);
// The button that turns the selected row's detail card to its next page (R3, as the game's own
// cards; 0 = cards do not page). Pressed while the list menu shows a row (not in a confirmation,
// a capture or the Quick Wheel).
void gtavi_menu_core_set_card_button(gtavi_menu_core* c, uint32_t mask);

// Replaces the favourites, for example with those from the preferences before the first tick. Zeros
// and duplicates are skipped, at most GTAVI_FAV_MAX are kept, and the Favourites page finds its
// rows again. Changes made in the menu bump c->favs.generation: whoever stores the list copies
// c->favs.ids / count when it moves.
void gtavi_menu_core_set_favorites(gtavi_menu_core* c, const uint32_t* ids, int32_t n);

// The gameplay hint (menu_overlay.h): set it every tick while the feature is active (title, up to
// GTAVI_OVERLAY_HINTS glyph + label pairs); it goes GTAVI_OVERLAY_TTL steps after the last call, or
// at once with clear (retirement).
void gtavi_menu_core_set_overlay(gtavi_menu_core* c, const char* text,
                                 const gtavi_overlay_hint* hints, int n);
void gtavi_menu_core_clear_overlay(gtavi_menu_core* c);
// The info readout's lines (menu_info.h gtavi_info_compose): set every tick while any part is on;
// it goes GTAVI_INFO_TTL steps after the last call, or at once with clear (retirement).
void gtavi_menu_core_set_info(gtavi_menu_core* c, const char lines[][GTAVI_INFO_LINE], int n);
void gtavi_menu_core_clear_info(gtavi_menu_core* c);
// The speedometer's reading (menu_overlay.h gtavi_speedo_reading): set every tick while the gauge
// is on; it goes GTAVI_INFO_TTL steps after the last call, or at once with clear (retirement).
void gtavi_menu_core_set_speedo(gtavi_menu_core* c, const gtavi_speedo_reading* r);
void gtavi_menu_core_clear_speedo(gtavi_menu_core* c);

// The clock toasts are stamped and expired by (the game timer in ms). Call before each step.
void gtavi_menu_core_set_time(gtavi_menu_core* c, uint32_t now_ms);
// Show a result notification (menu_toast.h: report success only on a real result).
int gtavi_menu_core_toast(gtavi_menu_core* c, int kind, const char* text);

// The Quick Wheel: the first eight favourites in a ring, with the items, callbacks and state of the
// menu. Opening it closes the list menu. Inside:
// - Left/Right step around the ring, Up/Down jump to the top or bottom slot.
// - wheel_aim selects by direction (x right, y up, each -1000..1000); inside the dead zone the
//   selection stays.
// - Cross uses the item. A toggle flips and the wheel stays open. An action fires and the wheel
//   closes. A submenu, or an item that asks first, opens the menu there without confirming. A busy
//   item says why.
// - Circle or the menu chord closes without acting.
//
// Nothing happens on release; the shortcut that opens the wheel belongs to the worker. When an
// action fails, ends in part or is cancelled later, one toast says so (wheel_follow).
void gtavi_menu_core_wheel_open(gtavi_menu_core* c, int open);
// The Quick Wheel's shortcut, a chord like the menu's: all its buttons held, R1 first. It opens the
// wheel (and closes the list menu), or closes the wheel. It works again only after R1 was released:
// while R1 is still held from opening, Left and Right step around the ring, and the menu chord does
// nothing. The direction press that completed the chord does not also step, and nothing happens on
// release. 0 (the default) leaves the wheel to gtavi_menu_core_wheel_open.
void gtavi_menu_core_set_wheel_chord(gtavi_menu_core* c, uint32_t mask);
// L1 / R1 section switching (gtavi_menu_nav_section): `prev` and `next` are single pad bits. A tap
// counts only when no other button was pressed while it was held, so R1 as the modifier of the
// menu and Quick Wheel chords (R1 + Left / Right) never switches sections. 0 disables.
void gtavi_menu_core_set_section_buttons(gtavi_menu_core* c, uint32_t prev, uint32_t next);
void gtavi_menu_core_wheel_aim(gtavi_menu_core* c, int32_t x, int32_t y);

// A later control can become active in the same tick. It needs a fresh press.
static inline void gtavi_menu_core_claim_back(gtavi_menu_core* c) {
  c->back_held = c->back_fired = 1;
}

// Buttons held now are not new presses (gtavi_menu_input_resync): for the rows, the menu and wheel
// chords, the favourite and the card button. The worker calls it on the first tick after a pause or
// stall, and when the system keyboard hands the buttons back.
void gtavi_menu_core_resync(gtavi_menu_core* c, uint32_t buttons);
enum { GTAVI_FIRE_NONE = 0, GTAVI_FIRE_MENU = 1, GTAVI_FIRE_WHEEL = 2, GTAVI_FIRE_RESTORE = 3 };
// OR'd into a source once the player accepted the row's confirmation; never recorded.
#define GTAVI_FIRE_CONFIRMED 0x100u
#define GTAVI_FIRE_SRC_MASK 0xffu
enum {
  GTAVI_SET_DONE = 0,       // value written, callback run
  GTAVI_SET_UNAVAILABLE,    // the row has a reason now
  GTAVI_SET_BUSY,           // in flight and not cancelled (no cancel, or a restore)
  GTAVI_SET_CANCELLED,      // in flight: a press cancelled it instead
  GTAVI_SET_NEEDS_CONFIRM,  // asks first; the caller opens the question or refuses
  GTAVI_SET_NOT_SETTABLE,   // not a toggle, slider, stepper or action
  GTAVI_SET_OUT_OF_RANGE,   // outside the row's own range
};
// The one way a row is set to `value`. A press on its page, the Quick Wheel and a restore all come
// here, so that all run the same checks, in this order:
// - A toggle being switched off skips the next two checks.
// - A reason why the row is unavailable refuses.
// - An action or a toggle being switched on, while its operation is still under way: a press
//   cancels it when the row can cancel; a restore never does. (A slider or stepper takes a new
//   value while its last one applies.)
// - A row that asks first is refused unless `src` carries GTAVI_FIRE_CONFIRMED. Nothing here opens
//   the question.
//
// Then the value is written, the press is recorded, and `on_change` runs with `row`, the row the
// item was declared at.
int gtavi_menu_item_set(gtavi_menu_core* c, const gtavi_menu_item* it, int32_t row, int32_t value,
                        uint32_t src, void* user);

// One frame. `buttons` is the current pad bitmask; `user` is passed to any fired callback.
// Returns 1 while the menu is open, 0 when closed, -1 on bad input.
int gtavi_menu_core_step(gtavi_menu_core* c, uint32_t buttons, void* user);
// Reconcile results posted after input, before reading or publishing the selected row.
void gtavi_menu_core_sync_history(gtavi_menu_core* c, void* user);

#ifdef __cplusplus
}
#endif
