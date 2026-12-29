// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) RaringM
#pragma once

#include "menu_input.h"
#include "menu_item.h"

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

// Navigation over a tree of pages. The state is a stack of levels (root and submenus), each with
// its page, the selected row and the scroll position. One event moves the selection, adjusts a
// value, enters or leaves a submenu, or opens or closes the menu, and the result says what
// happened. Nothing here calls a feature; the core does that from the result. It writes no value
// except the parameter that an action proposes; gtavi_menu_item_set (menu_core.h) writes all
// others.

#define GTAVI_MENU_MAX_DEPTH \
  8  // root + up to 7 nested pages, including the saved-place catalog reached through Favorites

#define GTAVI_WHEEL_SLOTS 8

// gtavi_menu_state.held_files: a change on any page lasts this session only.
#define GTAVI_SESSION_EVERY_PAGE 0x80000000u

typedef struct {
  const gtavi_menu_page* page;
  int32_t selected;    // highlighted item index on this page
  int32_t scroll;      // index of the first visible item (maintained by the core)
  uint32_t from;       // id of the item that opened this level (0 = the root, or none)
  uint32_t order_rev;  // order of the rows when focus was last settled
  // The remembered row (its id) when the list still showed a placeholder in its place on return:
  // the core selects it once the list has loaded, unless the player acted first (0 = none).
  uint32_t pending_id;
} gtavi_menu_level;

// Where each page was left, by the page and the item that opened it, so one shared page (a
// catalog's entries) remembers each category by itself. Kept while the game runs, never stored.
// When it is full the oldest entry goes.
// remembered pages (with fewer, a long session forgets pages that are rarely used)
#define GTAVI_MENU_MEMO 64
typedef struct {
  const gtavi_menu_page* page;
  uint32_t from;
  int32_t selected;
  int32_t scroll;
  uint32_t row_id;  // id of the selected row when left (0 = none): a page that gained or lost a
                    // row next to it (a catalog's Recent row) still lands on the same row
} gtavi_menu_memo;

typedef struct gtavi_menu_state {
  int32_t open;   // 0 = closed (no levels active)
  int32_t depth;  // active levels (1 = root) while open
  gtavi_menu_level stack[GTAVI_MENU_MAX_DEPTH];
  const gtavi_menu_page* root;
  // The question before an action (items with .confirm or GTAVI_ITEM_DESTRUCTIVE):
  // GTAVI_CONFIRM_NONE, or which button has the focus. It opens with the focus on CANCEL, and only
  // Select on CONFIRM fires the action. Back, closing the menu or leaving the page cancels.
  int32_t confirm;
  int32_t capture;  // 1 while a GTAVI_ITEM_CAPTURE action owns the directional buttons
  void* user;       // the core's user context (provider pages build their rows with it)
  // The page a colour item opens (the shared picker); set by menu_color.c, NULL = none.
  const struct gtavi_menu_page* color_page;
  // Favourites (menu_favorites.h), owned by the core: rows show a star, and Square pins/unpins
  // when fav_button is mapped (0 = no favourites hint or handling).
  const struct gtavi_favorites* favs;
  uint32_t fav_button;
  // The card's page (R3, gtavi_menu_core_set_card_button): the page asked for and the list it was
  // asked on. Every row of that list opens on it, so a player who turned to the picture keeps it
  // while scrolling. Another list starts on page 0. card_button 0 = one page only.
  int32_t back_hold;  // the core's Circle hold towards closing, 0..255 (the scene shows it)
  uint32_t card_button;
  // The files whose changes last this session only: a bit per file that a page or row names with
  // GTAVI_PAGE_SAVED_IN / GTAVI_ITEM_SAVED_IN, or GTAVI_SESSION_EVERY_PAGE for every page. The
  // worker sets it each tick, and the scene marks those pages and rows. 0 = none.
  uint32_t held_files;
  const struct gtavi_menu_page* card_list;
  int32_t card_page;
  int32_t sections;  // 1 when L1 / R1 switch top-level sections (the footer then says so)
  const struct gtavi_toasts* toasts;    // notifications (menu_toast.h), owned by the core
  const struct gtavi_overlay* overlay;  // the gameplay hint (menu_overlay.h), owned by the core
  // Quick Wheel (gtavi_menu_core_wheel_*): open while the radial of favourites is shown (the list
  // menu is closed then); the selected slot and the resolved favourite in each of the 8 slots.
  int32_t accel;  // 1 while Left/Right has been held long: numeric values move by big_step
  int32_t wheel;
  int32_t wheel_sel;
  const gtavi_menu_item* wheel_items[GTAVI_WHEEL_SLOTS];
  gtavi_menu_memo memo[GTAVI_MENU_MEMO];
  uint32_t memo_next;
  uint8_t save_status;  // shared write, GTAVI_STATUS_WAITING, FAILED or NONE
  // Shown instead of the selected row's question while set (NULL = the row's own); the worker sets
  // it while a question stays open and clears it once none is.
  const char* confirm_text;
} gtavi_menu_state;

enum { GTAVI_CONFIRM_NONE = 0, GTAVI_CONFIRM_CANCEL = 1, GTAVI_CONFIRM_OK = 2 };

typedef enum {
  GTAVI_MENU_ACT_NONE = 0,
  GTAVI_MENU_ACT_OPENED,
  GTAVI_MENU_ACT_CLOSED,
  GTAVI_MENU_ACT_MOVED,      // selection moved
  GTAVI_MENU_ACT_CHANGED,    // a toggle/slider/stepper value proposed in .value; navigation does
                             // not write it (gtavi_menu_item_set does, after the row's checks)
  GTAVI_MENU_ACT_ACTIVATED,  // an action item was chosen -> fire on_change(row, 0)
  GTAVI_MENU_ACT_SUBMENU,    // descended into a submenu
  GTAVI_MENU_ACT_BACK,       // returned to the parent page
  GTAVI_MENU_ACT_CONFIRM,    // the selected action now asks for confirmation (focus Cancel)
  GTAVI_MENU_ACT_CANCELLED,  // a pending confirmation was cancelled (nothing fired)
  GTAVI_MENU_ACT_ADJUSTED,   // a parameterized action's value changed (nothing fired)
  GTAVI_MENU_ACT_CAPTURED,   // a capture action got a step: fire on_change(row, result.value)
  GTAVI_MENU_ACT_OP_CANCEL,  // Cross on a busy item that can cancel -> fire cancel(item)
  GTAVI_MENU_ACT_SIBLING,    // Left/Right moved to a sibling page (page.lr_hint): same depth, the
                             // parent's selection moved; the page is re-entered from it
} gtavi_menu_action;

typedef struct {
  gtavi_menu_action action;
  int32_t row;    // item affected by CHANGED/ACTIVATED/CAPTURED (-1 otherwise)
  int32_t value;  // CAPTURED: the GTAVI_CAPTURE_* code
} gtavi_menu_result;

// Bind the state to its root page (closed).
void gtavi_menu_state_init(gtavi_menu_state* st, const gtavi_menu_page* root);

// The current (deepest) level while open, or NULL when closed.
const gtavi_menu_level* gtavi_menu_cur(const gtavi_menu_state* st);

// Whether `it` must be confirmed before it fires.
int gtavi_menu_needs_confirm(const gtavi_menu_item* it);

// Apply one event; returns the resulting action (and the affected row for CHANGED/ACTIVATED).
gtavi_menu_result gtavi_menu_nav(gtavi_menu_state* st, gtavi_menu_event ev);

// Puts the selection where it belongs after a page was entered: on the row remembered for this page
// and opener, within the rows the page has now and moved to a selectable one, or else on the first
// selectable row. Calling it twice changes nothing more. Navigation calls it on entry; the core
// calls it again after on_open, when a provider page knows its real rows.
void gtavi_menu_restore(gtavi_menu_state* st);

// Remembered row id for (pg, from), or 0 when none.
uint32_t gtavi_menu_memo_row(gtavi_menu_state* st, const gtavi_menu_page* pg, uint32_t from);

// Reset this opener's memo to the first row if it remembers row_id (zero: unconditionally).
void gtavi_menu_reset_memo(gtavi_menu_state* st, const gtavi_menu_item* from, uint32_t row_id);

// Remember where every open level is (before the list menu closes by other means than an event).
void gtavi_menu_remember_all(gtavi_menu_state* st);

// L1 / R1 (gtavi_menu_core_set_section_buttons): from any depth, opens the previous (dir -1) or
// next (+1) section, which is the neighbouring usable submenu row of the root, wrapping. Every open
// level is remembered first, and the section opens on the row it was left on. ACT_SUBMENU when it
// moved (the core then runs the page's on_open), else ACT_NONE: the menu is closed, a question or a
// capture is open, or there is no other section.
gtavi_menu_result gtavi_menu_nav_section(gtavi_menu_state* st, int dir);

// The parent row of the sibling page Left/Right would move to (dir -1 / +1) on a page with
// lr_hint, or -1 when there is none: the nearest other usable parent row that opens this page.
int32_t gtavi_menu_sibling(const gtavi_menu_state* st, int dir);

#ifdef __cplusplus
}
#endif
