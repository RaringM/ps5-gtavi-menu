// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) RaringM
// One frame of the menu (menu_core.h): buttons to an event, the event to navigation, and the result
// to the row's callback.

#include "menu_core.h"
#include "menu/core/menu_dcat.h"
#include "menu_format.h"

// The colour picker (menu_color.c). Weak in separate builds, so that one without it has no colour
// editing. In the blob menu_color.c stands above and has defined it.
#ifdef GTAVI_HAVE_COLOR_PICKER
extern const gtavi_menu_page gtavi_color_picker_page;
#else
extern const gtavi_menu_page gtavi_color_picker_page __attribute__((weak));
#endif

// Favourites page binding (menu_favorites.c); weak in builds without it.
#ifdef GTAVI_HAVE_FAVORITES
#define FAV_LINKED(fn) 1
#else
void gtavi_favorites_bind(gtavi_favorites* f, const gtavi_menu_page* root, gtavi_menu_state* nav)
    __attribute__((weak));
void gtavi_favorites_refresh(void) __attribute__((weak));
extern gtavi_menu_page gtavi_favorites_page __attribute__((weak));
int gtavi_fav_row(const gtavi_favorites* f, const gtavi_menu_item* it, int provider_page,
                  uint32_t* fid, int* entry, uint32_t* catalog_id, uint32_t* entry_id,
                  uint32_t* entry_hi) __attribute__((weak));
uint32_t gtavi_fav_pin_entry64(gtavi_favorites* f, uint32_t catalog_id, uint32_t entry_id,
                               uint32_t entry_hi) __attribute__((weak));
#define FAV_LINKED(fn) ((fn) != 0)
#endif

void gtavi_menu_core_set_fav_button(gtavi_menu_core* c, uint32_t mask) {
  if (c) {
    c->state.fav_button = mask;
  }
}

void gtavi_menu_core_set_card_button(gtavi_menu_core* c, uint32_t mask) {
  if (c) {
    c->state.card_button = mask;
    c->card_prev = 0;
  }
}

// The item at `row` of the level's page, or 0 when the page has no such row.
static const gtavi_menu_item* level_row(const gtavi_menu_level* lv, int32_t row, void* user) {
  if (!lv || !lv->page || row < 0 || row >= gtavi_page_count(lv->page, user)) {
    return 0;
  }
  return gtavi_page_row(lv->page, row, user);
}

// R3 on a row: the list's next card page (each card wraps it to the pages it has).
static void card_press(gtavi_menu_core* c, void* user) {
  const gtavi_menu_level* lv = gtavi_menu_cur(&c->state);
  const gtavi_menu_item* it = lv ? level_row(lv, lv->selected, user) : 0;
  if (!it || !it->detail) {
    return;
  }
  if (c->state.card_list != lv->page) {
    c->state.card_list = lv->page;
    c->state.card_page = 0;
  }
  c->state.card_page = (c->state.card_page + 1) & 0xff;
}

// Square on the selected row: pin or unpin it (on the Favourites page this removes the row, a
// missing option included). The Favourites page re-resolves and the selection stays in range.
static void fav_press(gtavi_menu_core* c, void* user) {
  gtavi_menu_level* lv = c->state.depth > 0 ? &c->state.stack[c->state.depth - 1] : 0;
  if (!lv || !lv->page || c->state.confirm || c->state.capture) {
    return;
  }
  if (lv->page->on_square) {
    lv->page->on_square(user);  // the page's own Square (the keyboard's Delete)
    return;
  }
  const int32_t n = gtavi_page_count(lv->page, user);
  if (lv->selected < 0 || lv->selected >= n) {
    return;
  }
  const gtavi_menu_item* it = gtavi_page_row(lv->page, lv->selected, user);
  uint32_t fid = it->id, cat = 0, ent = 0, hi = 0;
  int entry = 0;
  int pinnable;
  if (FAV_LINKED(gtavi_fav_row)) {
    pinnable = gtavi_fav_row(&c->favs, it, lv->page->row != 0, &fid, &entry, &cat, &ent, &hi);
  } else {
    pinnable = gtavi_fav_index(&c->favs, fid) >= 0 || (gtavi_fav_eligible(it) && !lv->page->row);
  }
  if (!pinnable) {
    return;  // not pinnable (read-only, capture, on-demand rows) and not already a favourite
  }
  // A catalog entry not pinned yet takes an entry slot; anything listed is unpinned by its id.
  const int r = (entry && !fid) ? (gtavi_fav_pin_entry64(&c->favs, cat, ent, hi) ? 1 : -1)
                                : gtavi_fav_toggle(&c->favs, fid);
  // "Pinned: God Mode" / "Unpinned: God Mode" (named, so different items never merge).
  if (r < 0) {
    gtavi_toast_push(&c->toasts, c->now_ms, GTAVI_TOAST_WARN,
                     entry && c->favs.count < GTAVI_FAV_MAX
                         ? "Catalog favorites full: unpin a catalog entry"
                         : "Favorites are full");
  } else {
    char msg[GTAVI_TOAST_TEXT];
    char label[GTAVI_TOAST_TEXT - 8];
    const char* name = gtavi_fav_label(it);
    if (!name) {
      name = "";
    }
    if (!(it->flags & GTAVI_ITEM_VERBATIM)) {
      name = gtavi_tr(name);
    }
    gtavi_str_copy(label, (int)sizeof(label) - (r == 0 ? 3 : 0), name);
    const gtavi_arg argument = gtavi_arg_raw(label, GTAVI_RAW_DISPLAY_NAME);
    gtavi_writer w;
    gtavi_writer_init(&w, msg, sizeof(msg));
    gtavi_put_fmt(&w, r > 0 ? "Pinned: {0}" : "Unpinned: {0}", &argument, 1);
    gtavi_toast_push_formatted(&c->toasts, c->now_ms, GTAVI_TOAST_INFO, msg);
  }
  if (FAV_LINKED(gtavi_favorites_refresh)) {
    gtavi_favorites_refresh();
  }
  // Removing from the Favourites page keeps the selection on a favourite (the one that took the
  // removed row's place, or the new last one), not on the Arrange row that follows them.
  const int32_t favs = c->favs.count;
  const int32_t m = (lv->page == &gtavi_favorites_page && r == 0 && favs > 0)
                        ? favs
                        : gtavi_page_count(lv->page, user);
  if (lv->selected >= m) {
    lv->selected = m > 0 ? m - 1 : 0;
  }
}

// --- Quick Wheel. -------------------------------------------------------------------------------

#ifndef GTAVI_HAVE_FAVORITES
const gtavi_menu_item* gtavi_fav_find_in(const gtavi_menu_page* root, uint32_t id, int32_t* src_row,
                                         const gtavi_menu_page** page) __attribute__((weak));
#endif

static int32_t s_wheel_rows[GTAVI_WHEEL_SLOTS];  // each slot item's declared row

static void wheel_resolve(gtavi_menu_core* c) {
  for (int i = 0; i < GTAVI_WHEEL_SLOTS; ++i) {
    c->state.wheel_items[i] = 0;
    s_wheel_rows[i] = 0;
    if (i < c->favs.count && FAV_LINKED(gtavi_fav_find_in)) {
      const gtavi_menu_page* pg = 0;
      const gtavi_menu_item* it =
          gtavi_fav_find_in(c->state.root, c->favs.ids[i], &s_wheel_rows[i], &pg);
      // An option this build leaves out stays off the wheel: its slot is empty, as for a
      // favourite that no longer resolves (Favorites names it and Square removes it there).
      const int self = it && it->child && it->child == &gtavi_favorites_page;
      c->state.wheel_items[i] = self || gtavi_page_row_hidden(pg, s_wheel_rows[i], c->state.user)
                                  ? 0
                                  : it;
    }
  }
}

static void wheel_step_sel(gtavi_menu_core* c, int dir) {
  for (int k = 1; k <= GTAVI_WHEEL_SLOTS; ++k) {
    const int i = ((c->state.wheel_sel + dir * k) % GTAVI_WHEEL_SLOTS + GTAVI_WHEEL_SLOTS) %
                  GTAVI_WHEEL_SLOTS;
    if (c->state.wheel_items[i]) {
      c->state.wheel_sel = i;
      return;
    }
  }
}

// Reopening where the menu was left: notes the open levels (pages and the rows that opened them),
// and rebuilds them on the next open as navigation would. It stops at the first row that is gone or
// unusable and shows the deepest page it reached, on that row.
static void core_note_place(gtavi_menu_core* c) {
  c->last_depth = c->state.depth;
  for (int32_t d = 0; d < c->state.depth && d < GTAVI_MENU_MAX_DEPTH; ++d) {
    c->last_from[d] = c->state.stack[d].from;
  }
}
void gtavi_menu_core_wheel_open(gtavi_menu_core* c, int open) {
  if (!c) {
    return;
  }
  if (open && !c->state.wheel) {
    // A capture under way (Move Menu, Arrange Favorites) is cancelled, not dropped, so that the
    // item puts back what it changed, as it does on Circle or when the menu closes.
    if (c->state.capture && c->state.open && c->state.depth > 0) {
      const gtavi_menu_level* lv = &c->state.stack[c->state.depth - 1];
      void* user = c->state.user;
      const gtavi_menu_item* it = level_row(lv, lv->selected, user);
      if (it) {
        const int32_t row = gtavi_page_source_row(lv->page, lv->selected, user);
        if (it->on_change) {
          it->on_change((int)row, GTAVI_CAPTURE_CANCEL, user);
        }
      }
    }
    if (c->state.open) {
      core_note_place(c);
    }
    gtavi_menu_remember_all(&c->state);
    c->state.open = 0;  // one surface at a time: the list menu closes
    c->close_pending = 0;
    c->state.depth = 0;
    c->state.confirm = GTAVI_CONFIRM_NONE;
    c->state.capture = 0;
    wheel_resolve(c);
    if (!c->state.wheel_items[c->state.wheel_sel]) {
      wheel_step_sel(c, 1);
    }
  }
  if (open && !c->state.wheel) {
    c->wheel_opens++;
  }
  c->state.wheel = open != 0;
}

void gtavi_menu_core_set_section_buttons(gtavi_menu_core* c, uint32_t prev, uint32_t next) {
  if (c) {
    c->sect_prev = prev;
    c->sect_next = next;
    c->state.sections = (prev | next) != 0;
    c->sect_down = 0;
    c->sect_other = 0;
  }
}

// A section tap completed this step: -1 / +1, else 0. Tracks the held section button and whether
// anything else was pressed meanwhile.
// 1 / -1 for a tap of R1 / L1, 2 when both go down together (to the root), else 0.
static int section_tap(gtavi_menu_core* c, uint32_t buttons) {
  const uint32_t sect = c->sect_prev | c->sect_next;
  if (!sect) {
    return 0;
  }
  c->sect_spent &= buttons;
  if (c->sect_spent) {
    c->sect_spent |= buttons & sect;  // nor is the other one, pressed beside it
    return 0;
  }
  if (c->sect_prev && c->sect_next && (buttons & sect) == sect) {
    c->sect_spent = sect;
    c->sect_down = 0;
    c->sect_other = 0;
    return 2;
  }
  if (!c->sect_down) {
    const uint32_t pressed = buttons & sect;
    if (pressed == c->sect_prev || pressed == c->sect_next) {
      c->sect_down = pressed;
      c->sect_other = buttons & ~pressed;
    }
    return 0;
  }
  c->sect_other |= buttons & ~c->sect_down;
  if (buttons & c->sect_down) {
    return 0;  // still held
  }
  const int dir = c->sect_other ? 0 : (c->sect_down == c->sect_next ? 1 : -1);
  c->sect_down = 0;
  c->sect_other = 0;
  return dir;
}

void gtavi_menu_core_set_wheel_chord(gtavi_menu_core* c, uint32_t mask) {
  if (c) {
    c->wheel_chord = mask;
    c->wheel_prev = 0;
    c->eaten = 0;
    c->wheel_armed = 1;
  }
}

void gtavi_menu_core_wheel_aim(gtavi_menu_core* c, int32_t x, int32_t y) {
  if (!c || !c->state.wheel) {
    return;
  }
  const int64_t r2 = (int64_t)x * x + (int64_t)y * y;
  if (r2 < 350 * 350) {
    return;  // dead zone: keep the selection
  }
  // Slot 0 at the top, clockwise in 45 degree sectors: compare against the sector boundaries
  // (tan 22.5 = 0.4142) without trigonometry.
  const int32_t ax = x < 0 ? -x : x, ay = y < 0 ? -y : y;
  int s;
  if ((int64_t)ax * 10000 <= (int64_t)ay * 4142) {
    s = y > 0 ? 0 : 4;
  } else if ((int64_t)ay * 10000 <= (int64_t)ax * 4142) {
    s = x > 0 ? 2 : 6;
  } else {
    s = x > 0 ? (y > 0 ? 1 : 3) : (y > 0 ? 7 : 5);
  }
  if (c->state.wheel_items[s]) {
    c->state.wheel_sel = s;  // aiming at an empty slot keeps the current selection
  }
}

// The path from `pg` to the item with `id` over static pages (provider pages are skipped):
// pages[d] and rows[d] per level, the item being rows[n-1] on pages[n-1]. Returns n (0 = none).
// Same order as the favourites resolver: a page's own rows first, then its submenus.
static int item_path(const gtavi_menu_page* pg, uint32_t id, const gtavi_menu_page** pages,
                     int32_t* rows, int d) {
  if (!pg || pg->row || d >= GTAVI_MENU_MAX_DEPTH) {
    return 0;
  }
  pages[d] = pg;
  for (int32_t i = 0; i < pg->item_count; ++i) {
    if (pg->items[i].id == id) {
      rows[d] = i;
      return d + 1;
    }
  }
  for (int32_t i = 0; i < pg->item_count; ++i) {
    const gtavi_menu_item* sub = &pg->items[i];
    if (sub->kind == GTAVI_ITEM_SUBMENU && sub->child && sub->child != pg) {
      rows[d] = i;
      const int n = item_path(sub->child, id, pages, rows, d + 1);
      if (n) {
        return n;
      }
    }
  }
  return 0;
}

static void core_open_level(gtavi_menu_core* c, const gtavi_menu_level* lv,
                            const gtavi_menu_item* from, void* user) {
  if (lv && lv->page && lv->page->on_open && from) {
    if (lv->page->sync && lv->page->sync->prepare) {
      lv->page->sync->prepare(gtavi_menu_memo_row(&c->state, lv->page, lv->from), user);
    }
    lv->page->on_open(from, user);
  }
  gtavi_menu_restore(&c->state);
}

// The Favorites page on the favourite `id`: the static row of a pinned catalog entry, whose own
// page is built at run time.
static void open_favorite(gtavi_menu_core* c, uint32_t id, void* user) {
  const int32_t n = c->state.open ? gtavi_page_count(c->state.root, user) : 0;
  for (int32_t i = 0; i < n; ++i) {
    const gtavi_menu_item* from = gtavi_page_row(c->state.root, i, user);
    if (!from->child || from->child != &gtavi_favorites_page) {
      continue;
    }
    c->state.stack[0].selected = i;
    gtavi_menu_level* lv = &c->state.stack[c->state.depth++];
    lv->page = from->child;
    lv->selected = 0;
    lv->scroll = 0;
    lv->from = from->id;
    core_open_level(c, lv, from, user);
    lv->pending_id = 0;
    const int32_t at = gtavi_fav_index(&c->favs, id);
    const int32_t vis = c->theme.visible_rows > 0 ? c->theme.visible_rows : 1;
    lv->selected = at > 0 ? at : 0;
    lv->scroll = lv->selected >= vis ? lv->selected - vis + 1 : 0;
    return;
  }
}

static void anchor_note_at(gtavi_menu_core* c, int d, void* user) {
  gtavi_menu_level* lv = &c->state.stack[d];
  const int32_t n = lv->page ? gtavi_page_count(lv->page, user) : 0;
  lv->order_rev = lv->page ? lv->page->order_rev : 0;
  c->anchor[d].page = lv->page;
  c->anchor[d].from = lv->from;
  c->anchor[d].count = n;
  c->anchor[d].selected = lv->selected;
  c->anchor[d].id = (lv->selected >= 0 && lv->selected < n)
                        ? gtavi_page_row(lv->page, lv->selected, user)->id
                        : 0;
}

static void anchor_note(gtavi_menu_core* c, void* user) {
  if (c->state.open && c->state.depth > 0) {
    anchor_note_at(c, c->state.depth - 1, user);
  }
}

// Open the list menu on the page where `it` is declared, with it selected (each page on the way is
// entered from its parent row, as navigation would). A submenu item also opens its own page.
static void open_menu_path(gtavi_menu_core* c, const gtavi_menu_item* it, void* user) {
  c->state.wheel = 0;
  gtavi_menu_nav(&c->state, GTAVI_MENU_EV_TOGGLE);  // opens at the root
  const gtavi_menu_page* pages[GTAVI_MENU_MAX_DEPTH];
  int32_t rows[GTAVI_MENU_MAX_DEPTH];
  int n = c->state.open ? item_path(c->state.root, it->id, pages, rows, 0) : 0;
  const int whole = n;
  // rows[] are declared rows; the stack holds visible ones. A level this build leaves out ends the
  // path there (the item is not offered: the menu stays on the last page that shows it).
  int32_t shown[GTAVI_MENU_MAX_DEPTH];
  for (int d = 0; d < n; ++d) {
    shown[d] = gtavi_page_visible(pages[d], rows[d], user);
    if (shown[d] < 0) {
      n = d;
      break;
    }
  }
  if (n <= 0) {
    if (!whole) {
      open_favorite(c, it->id, user);  // not on a static page
    }
    return;
  }
  const int32_t vis = c->theme.visible_rows > 0 ? c->theme.visible_rows : 1;
  c->state.stack[0].selected = shown[0];
  c->state.stack[0].scroll = shown[0] >= vis ? shown[0] - vis + 1 : 0;
  for (int d = 1; d < n && c->state.depth < GTAVI_MENU_MAX_DEPTH; ++d) {
    const gtavi_menu_item* from = &pages[d - 1]->items[rows[d - 1]];
    gtavi_menu_level* lv = &c->state.stack[c->state.depth++];
    lv->page = pages[d];
    lv->selected = shown[d];
    lv->scroll = shown[d] >= vis ? shown[d] - vis + 1 : 0;  // the item is on screen this frame
    lv->from = from->id;
    lv->pending_id = 0;
    if (pages[d]->on_open) {
      pages[d]->on_open(from, user);
    }
  }
  if (n == whole && it->kind == GTAVI_ITEM_SUBMENU && it->child &&
      c->state.depth < GTAVI_MENU_MAX_DEPTH) {
    gtavi_menu_level* lv = &c->state.stack[c->state.depth++];
    lv->page = it->child;
    lv->selected = 0;
    lv->scroll = 0;
    lv->from = it->id;
    lv->pending_id = 0;
    core_open_level(c, lv, it, user);
  }
}

// The rows it lands on are the player's choice: an earlier visit to these pages must not pull the
// selection back to its own row.
static void open_menu_at(gtavi_menu_core* c, const gtavi_menu_item* it, void* user) {
  open_menu_path(c, it, user);
  // A direction that was stepping the wheel does not go on to adjust the row.
  c->eaten |= c->sampled_buttons & (c->masks.up | c->masks.down | c->masks.left | c->masks.right);
  for (int d = 0; c->state.open && d < c->state.depth; ++d) {
    anchor_note_at(c, d, user);
  }
}

static void core_reopen(gtavi_menu_core* c, void* user) {
  for (int32_t d = 1; d < c->last_depth && c->state.depth < GTAVI_MENU_MAX_DEPTH; ++d) {
    gtavi_menu_level* up = &c->state.stack[c->state.depth - 1];
    const int32_t n = up->page ? gtavi_page_count(up->page, user) : 0;
    int32_t row = -1;
    for (int32_t i = 0; i < n && row < 0; ++i) {
      const gtavi_menu_item* it = gtavi_page_row(up->page, i, user);
      if (it->id && it->id == c->last_from[d] && it->kind == GTAVI_ITEM_SUBMENU && it->child) {
        row = i;
      }
    }
    if (row < 0) {
      return;  // gone: stay on the page above
    }
    up->selected = row;
    const gtavi_menu_item* it = gtavi_page_row(up->page, row, user);
    if (gtavi_item_unavailable(it, user)) {
      return;  // there, but not usable now: shown with its reason
    }
    gtavi_menu_level* lv = &c->state.stack[c->state.depth++];
    lv->page = it->child;
    lv->selected = 0;
    lv->scroll = 0;
    lv->from = it->id;
    lv->pending_id = 0;
    core_open_level(c, lv, lv->page->on_open ? gtavi_page_row(up->page, row, user) : 0, user);
  }
}

static void fire_note(gtavi_menu_core* c, const gtavi_menu_item* it, int32_t v, uint32_t src);
// "<row>: <text>" about a wheel row the player cannot see, or the text alone when both do not fit.
// The name is cut to leave room for a short word, so "God Mode: On" always names its row.
__attribute__((noinline)) static void wheel_say(gtavi_menu_core* c, const gtavi_menu_item* it,
                                                int kind, const char* text) {
  char msg[GTAVI_TOAST_TEXT], name[GTAVI_TOAST_TEXT - 5];
  const char* label = gtavi_fav_label(it);
  if (!label) {
    label = "";
  }
  gtavi_str_copy(name, sizeof(name), (it->flags & GTAVI_ITEM_VERBATIM) ? label : gtavi_tr(label));
  const gtavi_arg args[] = {gtavi_arg_raw(name, GTAVI_RAW_DISPLAY_NAME), GTAVI_ARG_WORD(text)};
  gtavi_writer w;
  gtavi_writer_init(&w, msg, sizeof(msg));
  gtavi_put_fmt(&w, "{0}: {1}", args, 2);
  gtavi_toast_push_(&c->toasts, c->now_ms, kind, w.truncated ? text : msg, !w.truncated, 0);
}
// An operation's text, or `word` when it has none (an empty text counts as none).
static const char* op_words(const char* text, const char* word) {
  return text && *text ? text : word;
}
// Operation text and a row's label are borrowed and may be rewritten in place (a pinned entry's
// name can be a reused text cache slot), so a press keeps a fingerprint of each.
__attribute__((noinline)) static uint32_t text_mark(const char* text) {
  uint32_t h = 2166136261u;
  for (int i = 0; text && i < GTAVI_TOAST_TEXT && text[i]; ++i) {
    h = (h ^ (uint8_t)text[i]) * 16777619u;
  }
  return h;
}
// The checks of gtavi_menu_item_set before anything is written. The Quick Wheel runs them on the
// rows it opens the menu for instead (a submenu, a slider, a capture).
static int item_gate(const gtavi_menu_item* it, int32_t value, uint32_t src, void* user) {
  const int turns_off = gtavi_item_turns_off(it, user) && !value;
  if (!turns_off && gtavi_item_unavailable(it, user)) {
    return GTAVI_SET_UNAVAILABLE;
  }
  const int value_row = it->kind == GTAVI_ITEM_SLIDER || it->kind == GTAVI_ITEM_STEPPER;
  gtavi_op_state op;
  if (!turns_off && !value_row && gtavi_op_busy(gtavi_item_op(it, &op, user))) {
    if ((src & GTAVI_FIRE_SRC_MASK) != GTAVI_FIRE_RESTORE && it->cancel) {
      it->cancel(it, user);
      return GTAVI_SET_CANCELLED;
    }
    return GTAVI_SET_BUSY;
  }
  if (gtavi_menu_needs_confirm(it) && !(src & GTAVI_FIRE_CONFIRMED)) {
    return GTAVI_SET_NEEDS_CONFIRM;
  }
  return GTAVI_SET_DONE;
}

GTAVI_SHARED void gtavi_item_fire(const gtavi_menu_item* it, int row, int32_t value, void* user) {
  if (it->on_change) {
    it->on_change(row, value, user);
    return;
  }
  if (!it->bind || !user) {
    return;
  }
  const int stepper = it->kind == GTAVI_ITEM_STEPPER;
  const int32_t lo = stepper ? 0 : it->min;
  const int32_t hi = stepper ? it->option_count - 1 : it->max;
  const int32_t v = it->bind_form == GTAVI_BIND_FORM_BOOL ? value != 0
                    : value >= lo && value <= hi          ? value
                                                          : 0;
  *(int32_t*)(void*)((uint8_t*)user + 4u * it->bind) = v;
  if (it->bind_mark) {
    *(int32_t*)(void*)((uint8_t*)user + 4u * it->bind_mark) = 1;
  }
}

int gtavi_menu_item_set(gtavi_menu_core* c, const gtavi_menu_item* it, int32_t row, int32_t value,
                        uint32_t src, void* user) {
  if (!c || !it) {
    return GTAVI_SET_NOT_SETTABLE;
  }
  switch (it->kind) {
    case GTAVI_ITEM_TOGGLE:
      if (value != 0 && value != 1) {
        return GTAVI_SET_OUT_OF_RANGE;
      }
      break;
    case GTAVI_ITEM_SLIDER:
      if (!it->value || value < it->min || value > it->max) {
        return it->value ? GTAVI_SET_OUT_OF_RANGE : GTAVI_SET_NOT_SETTABLE;
      }
      break;
    case GTAVI_ITEM_STEPPER:
      if (!it->value || value < 0 || value >= it->option_count) {
        return it->value ? GTAVI_SET_OUT_OF_RANGE : GTAVI_SET_NOT_SETTABLE;
      }
      break;
    case GTAVI_ITEM_ACTION:
      if (it->flags & GTAVI_ITEM_CAPTURE) {
        return GTAVI_SET_NOT_SETTABLE;
      }
      break;
    default:
      return GTAVI_SET_NOT_SETTABLE;
  }
  const int gate = item_gate(it, value, src, user);
  if (gate != GTAVI_SET_DONE) {
    return gate;
  }
  const uint32_t from = src & GTAVI_FIRE_SRC_MASK;
  if (it->value) {
    *it->value = value;
  }
  if (gtavi_item_fires(it)) {
    fire_note(c, it, value, from);
    gtavi_item_fire(it, (int)row, value, user);
  }
  return GTAVI_SET_DONE;
}

static void wheel_use(gtavi_menu_core* c, void* user) {
  const int i = c->state.wheel_sel;
  const gtavi_menu_item* it = (i >= 0 && i < GTAVI_WHEEL_SLOTS) ? c->state.wheel_items[i] : 0;
  if (!it) {
    return;
  }
  const int32_t row = s_wheel_rows[i];
  const int32_t cur = gtavi_item_value(it, user);
  const int opens = it->kind == GTAVI_ITEM_SUBMENU || it->kind == GTAVI_ITEM_SLIDER ||
                    it->kind == GTAVI_ITEM_COLOR ||
                    (it->kind == GTAVI_ITEM_ACTION && (it->flags & GTAVI_ITEM_CAPTURE));
  int set = GTAVI_SET_NOT_SETTABLE;
  if (opens) {
    // A slider or colour needs the full control, and a capture (Move Menu, Reorder) the directional
    // buttons the wheel is using: open the menu on the row instead (not on the root).
    set = item_gate(it, cur, GTAVI_FIRE_WHEEL, user);
    if (set == GTAVI_SET_DONE) {
      open_menu_at(c, it, user);
    }
  } else if (it->kind == GTAVI_ITEM_TOGGLE) {
    set = gtavi_menu_item_set(c, it, row, cur ? 0 : 1, GTAVI_FIRE_WHEEL, user);
    if (set == GTAVI_SET_DONE && it->value && !(it->flags & GTAVI_ITEM_WHEEL_RECEIPT)) {
      // It names the menu's new setting, not an outcome: the row's own state and toasts report
      // what the game did.
      wheel_say(c, it, GTAVI_TOAST_INFO, gtavi_item_value(it, user) ? "On" : "Off");
    }
  } else if (it->kind == GTAVI_ITEM_ACTION) {
    gtavi_op_state before;  // a result already shown is not this press's
    const int32_t status = gtavi_item_op(it, &before, user);
    const uint32_t tick = gtavi_item_outcome_tick(it, user);
    set = gtavi_menu_item_set(c, it, row, cur, GTAVI_FIRE_WHEEL, user);
    if (set == GTAVI_SET_DONE) {
      c->state.wheel = 0;
      c->wheel_follow.it = (it->flags & GTAVI_ITEM_WHEEL_RECEIPT) ? 0 : it;
      c->wheel_follow.session = c->session;
      c->wheel_follow.favs = c->favs.generation;
      c->wheel_follow.t0 = c->now_ms;
      c->wheel_follow.text = text_mark(before.text);
      c->wheel_follow.label = text_mark(gtavi_fav_label(it));
      c->wheel_follow.status = status;
      c->wheel_follow.tick = tick;
    }
  } else if (it->kind == GTAVI_ITEM_STEPPER && it->option_count > 0) {
    set = gtavi_menu_item_set(c, it, row, (cur + 1) % it->option_count,  // Cross cycles it
                              GTAVI_FIRE_WHEEL, user);
  }
  if (set == GTAVI_SET_NEEDS_CONFIRM) {
    open_menu_at(c, it, user);  // the next Cross asks there; this one confirms nothing
  } else if (set == GTAVI_SET_BUSY) {
    gtavi_op_state op;
    gtavi_item_op(it, &op, user);
    wheel_say(c, it, GTAVI_TOAST_WARN, op_words(op.text, "Working"));
  }
  // UNAVAILABLE: the centre shows the reason.
}

static void wheel_input(gtavi_menu_core* c, gtavi_menu_event ev, void* user) {
  switch (ev) {
    case GTAVI_MENU_EV_LEFT:
      wheel_step_sel(c, -1);
      break;
    case GTAVI_MENU_EV_RIGHT:
      wheel_step_sel(c, 1);
      break;
    case GTAVI_MENU_EV_UP:
      gtavi_menu_core_wheel_aim(c, 0, 1000);
      break;
    case GTAVI_MENU_EV_DOWN:
      gtavi_menu_core_wheel_aim(c, 0, -1000);
      break;
    case GTAVI_MENU_EV_SELECT:
      wheel_use(c, user);
      break;
    case GTAVI_MENU_EV_BACK:
    case GTAVI_MENU_EV_TOGGLE:
      c->state.wheel = 0;
      break;
    default:
      break;
  }
}

void gtavi_menu_core_set_time(gtavi_menu_core* c, uint32_t now_ms) {
  if (c) {
    c->now_ms = now_ms;
  }
}

__attribute__((noinline)) int gtavi_menu_core_toast(gtavi_menu_core* c, int kind,
                                                    const char* text) {
  return c ? gtavi_toast_push(&c->toasts, c->now_ms, kind, text) : -1;
}

void gtavi_menu_core_set_favorites(gtavi_menu_core* c, const uint32_t* ids, int32_t n) {
  if (!c) {
    return;
  }
  c->favs.count = 0;
  for (int32_t i = 0; ids && i < n && c->favs.count < GTAVI_FAV_MAX; ++i) {
    if (ids[i] && gtavi_fav_index(&c->favs, ids[i]) < 0) {
      c->favs.ids[c->favs.count++] = ids[i];
    }
  }
  c->favs.generation++;
  if (FAV_LINKED(gtavi_favorites_refresh)) {
    gtavi_favorites_refresh();
  }
}

void gtavi_menu_core_init(gtavi_menu_core* c, const gtavi_menu_page* root,
                          const gtavi_menu_masks* masks) {
  if (!c) {
    return;
  }
  gtavi_menu_theme_defaults(&c->theme);
  gtavi_menu_state_init(&c->state, root);
  c->state.color_page = &gtavi_color_picker_page;
  for (unsigned i = 0; i < sizeof(c->favs) / sizeof(uint32_t); ++i) {
    ((uint32_t*)&c->favs)[i] = 0;
  }
  c->sampled_buttons = 0;
  for (unsigned i = 0; i < sizeof(c->toasts); ++i) {
    ((volatile uint8_t*)&c->toasts)[i] = 0;
  }
  c->log_seen = 0;
  c->now_ms = 0;
  c->wheel_chord = 0;
  c->wheel_prev = 0;
  c->eaten = 0;
  c->wheel_armed = 1;
  c->fire_count = c->fire_id = c->fire_src = c->wheel_opens = 0;
  c->fire_value = 0;
  c->session = 0;
  c->wheel_follow.it = 0;
  c->wheel_follow.tick = 0;
  c->lost_adjust = 0;
  for (unsigned i = 0; i < sizeof(c->anchor); ++i) {
    ((volatile uint8_t*)c->anchor)[i] = 0;
  }
  c->sect_prev = c->sect_next = c->sect_down = c->sect_other = 0;
  c->sect_spent = 0;
  c->card_prev = 0;
  c->back_t0 = 0;
  c->back_held = c->back_fired = c->close_pending = 0;
  for (int i = 0; i < GTAVI_MENU_MAX_DEPTH; ++i) {
    c->last_from[i] = 0;
  }
  c->last_depth = 0;
  c->state.toasts = &c->toasts;
  c->state.overlay = &c->overlay;
  for (unsigned i = 0; i < sizeof(c->overlay); ++i) {
    ((volatile uint8_t*)&c->overlay)[i] = 0;
  }
  c->state.favs = &c->favs;
  c->state.fav_button = 0;
  c->state.sections = 0;
  if (FAV_LINKED(gtavi_favorites_bind)) {
    gtavi_favorites_bind(&c->favs, root, &c->state);
  }
  gtavi_menu_input_init(&c->input, c->theme.repeat_delay, c->theme.repeat_rate);
  if (masks) {
    c->masks = *masks;
  } else {
    c->masks.up = 0;
    c->masks.down = 0;
    c->masks.left = 0;
    c->masks.right = 0;
    c->masks.select = 0;
    c->masks.back = 0;
    c->masks.toggle = 0;
  }
}

void gtavi_menu_core_set_overlay(gtavi_menu_core* c, const char* text,
                                 const gtavi_overlay_hint* hints, int n) {
  if (!c) {
    return;
  }
  gtavi_str_copy(c->overlay.text, GTAVI_OVERLAY_TEXT, text);
  n = n < 0 ? 0 : (n > GTAVI_OVERLAY_HINTS ? GTAVI_OVERLAY_HINTS : n);
  for (int i = 0; i < n; ++i) {
    c->overlay.hints[i].glyph = hints[i].glyph;
    gtavi_str_copy(c->overlay.hints[i].label, GTAVI_OVERLAY_LABEL, hints[i].label);
  }
  c->overlay.hint_count = (uint32_t)n;
  c->overlay.ttl = GTAVI_OVERLAY_TTL;
}

void gtavi_menu_core_clear_overlay(gtavi_menu_core* c) {
  if (c) {
    c->overlay.ttl = 0;
  }
}

void gtavi_menu_core_set_info(gtavi_menu_core* c, const char lines[][GTAVI_INFO_LINE], int n) {
  if (!c) {
    return;
  }
  n = n < 0 ? 0 : (n > GTAVI_INFO_LINES ? GTAVI_INFO_LINES : n);
  for (int i = 0; i < n; ++i) {
    gtavi_str_copy(c->overlay.info[i], GTAVI_INFO_LINE, lines[i]);
  }
  c->overlay.info_count = (uint32_t)n;
  c->overlay.info_ttl = n ? GTAVI_INFO_TTL : 0u;
}

void gtavi_menu_core_clear_info(gtavi_menu_core* c) {
  if (c) {
    c->overlay.info_ttl = 0;
  }
}

void gtavi_menu_core_set_speedo(gtavi_menu_core* c, const gtavi_speedo_reading* r) {
  if (!c || !r) {
    return;
  }
  c->overlay.speedo = *r;
  c->overlay.speedo_ttl = r->state != GTAVI_SPEEDO_HIDDEN ? GTAVI_INFO_TTL : 0u;
}

void gtavi_menu_core_clear_speedo(gtavi_menu_core* c) {
  if (c) {
    c->overlay.speedo_ttl = 0;
    c->overlay.speedo.state = GTAVI_SPEEDO_HIDDEN;
  }
}

// Rows can appear or go above the selection while a page is shown (a build saved from the row below
// the list, a removed favourite) or while a page above it was open (Delete Builds). Another row
// would then slide under the selection, and under the next Cross. So each step notes, per level,
// the selected row's id and the row count, and on a small page the selection follows its id, even
// when a replacement kept the count the same. A large catalog is never searched for it.
#define CORE_ANCHOR_ROWS 64
static int anchor_lost(gtavi_menu_core* c, void* user, int using_row) {
  if (!c->state.open || c->state.depth < 1) {
    return 0;
  }
  const int d = c->state.depth - 1;
  gtavi_menu_level* lv = &c->state.stack[d];
  const int32_t n = lv->page ? gtavi_page_count(lv->page, user) : 0;
  if (!lv->page || c->anchor[d].page != lv->page || c->anchor[d].from != lv->from) {
    return 0;
  }
  // Use the old size. The new order may show just Loading, or already have the same count.
  const int reordered = lv->order_rev != lv->page->order_rev;
  if (reordered && c->anchor[d].count > CORE_ANCHOR_ROWS) {
    gtavi_menu_restore(&c->state);
    return 1;  // a press for the old row must not act on the new one
  }
  if (!c->anchor[d].id || c->anchor[d].selected != lv->selected ||
      (n == c->anchor[d].count && !using_row && !reordered &&
       (c->log_seen == c->toasts.log_rev || !(lv->page->flags & GTAVI_PAGE_TOAST_LOG)))) {
    return 0;
  }
  if (lv->selected >= 0 && lv->selected < n &&
      gtavi_page_row(lv->page, lv->selected, user)->id == c->anchor[d].id) {
    return 0;
  }
  for (int32_t i = 0; n <= CORE_ANCHOR_ROWS && i < n; ++i) {
    if (gtavi_page_row(lv->page, i, user)->id == c->anchor[d].id) {
      lv->selected = i;
      return 0;
    }
  }
  return 1;
}
// A row that a list could not show again on return (gtavi_menu_level.pending_id). It is selected
// once the placeholder under the selection has become a real row, at the end of the step that took
// the new data: the scene then shows it, and the next press acts on it. A move or a press before
// that drops it (gtavi_menu_nav).
static void pending_follow(gtavi_menu_core* c, void* user) {
  gtavi_menu_level* lv =
      c->state.open && c->state.depth > 0 ? &c->state.stack[c->state.depth - 1] : 0;
  if (!lv || !lv->page || !lv->pending_id) {
    return;
  }
  const int32_t n = gtavi_page_count(lv->page, user);
  if (lv->selected < 0 || lv->selected >= n) {
    lv->pending_id = 0;
    return;
  }
  if (!gtavi_page_row(lv->page, lv->selected, user)->id ||
      (lv->page->sync && lv->page->sync->miss_row && lv->page->sync->stale &&
       lv->page->sync->stale(user))) {
    return;  // still loading
  }
  const int refresh = lv->page->flags & GTAVI_PAGE_RESTART_ON_MISS;
  for (int32_t i = 0; n <= (refresh ? CORE_ANCHOR_ROWS : 2048) && i < n; ++i) {
    if (gtavi_page_row(lv->page, i, user)->id == lv->pending_id) {
      lv->selected = i;  // the window follows (settle_selection)
      lv->pending_id = 0;
      return;
    }
  }
  // A refreshed Search can put an unrelated entry in the old slot. Return to its controls.
  if (refresh) {
    gtavi_menu_restore(&c->state);
  }
  lv->pending_id = 0;
}
void gtavi_menu_core_resync(gtavi_menu_core* c, uint32_t buttons) {
  if (!c) {
    return;
  }
  gtavi_menu_input_resync(&c->input, buttons, &c->masks);
  // Back also has a tap-on-release path. Neither a hold nor its release belongs to the menu.
  c->back_held = c->back_fired = (buttons & c->masks.back) != 0;
  c->sampled_buttons = buttons;
  c->card_prev = buttons;
  c->wheel_prev = buttons;
  // Nor does the release of a shoulder button held through the gap: no section tap.
  c->sect_down = 0;
  c->sect_spent = buttons & (c->sect_prev | c->sect_next);
}

static void fire_note(gtavi_menu_core* c, const gtavi_menu_item* it, int32_t v, uint32_t src) {
  c->fire_count++;
  c->fire_id = it->id;
  c->fire_value = v;
  c->fire_src = src;
}

static void settle_selection(gtavi_menu_core* c, void* user);
static void sync_pages(gtavi_menu_core* c, void* user);

// The wheel's last action, once its operation has ended: a failed, partial or cancelled result is
// told once. Where the action can report by itself, a matching toast is looked for first. The
// action is dropped without a word when another row has its id, another character is played, the
// favourites were edited, or nothing new came within the long toast time (unless it was seen under
// way). This runs before the step's input, because an open wheel returns early.
static void wheel_follow_step(gtavi_menu_core* c, void* user) {
  const gtavi_menu_item* it = c->wheel_follow.it;
  if (!it || c->wheel_follow.t0 == c->now_ms) {
    return;  // nothing followed, or no time since the press: the worker has not run yet
  }
  gtavi_op_state op;
  const int32_t s =
      c->session == c->wheel_follow.session && c->favs.generation == c->wheel_follow.favs
          ? gtavi_item_op(it, &op, user)
          : -1;
  if (gtavi_op_busy(s)) {
    c->wheel_follow.status = GTAVI_STATUS_PENDING;  // keep following through a long operation
    return;
  }
  const int tracked = s >= 0 && it->outcome_tick && user;
  const uint32_t tick = tracked ? gtavi_item_outcome_tick(it, user) : 0;
  const int changed =
      s >= 0 &&
      (tracked ? (tick != 0 && tick != c->wheel_follow.tick)
               : (s != c->wheel_follow.status || text_mark(op.text) != c->wheel_follow.text));
  const int live = c->wheel_follow.status == GTAVI_STATUS_PENDING ||
                   c->now_ms - c->wheel_follow.t0 < GTAVI_TOAST_MS_LONG;
  if (s >= 0 && !tracked && !changed && live) {
    return;
  }
  c->wheel_follow.it = 0;
  c->wheel_follow.tick = 0;
  if (!changed || !live ||
      (s != GTAVI_STATUS_FAILED && s != GTAVI_STATUS_PARTIAL && s != GTAVI_STATUS_CANCELLED)) {
    return;
  }
  const char* text = op.text && *op.text         ? op.text
                     : s == GTAVI_STATUS_FAILED  ? "FAILED"
                     : s == GTAVI_STATUS_PARTIAL ? "PARTIAL"
                                                 : "CANCELED";
  if (!(it->flags & GTAVI_ITEM_WHEEL_REPORT)) {
    const char* plain = gtavi_tr(text);
    for (uint32_t i = 0;; ++i) {
      const gtavi_toast_entry* e = gtavi_toast_log_at(&c->toasts, i);
      if (!e || e->ms - c->wheel_follow.t0 > c->now_ms - c->wheel_follow.t0) {
        break;  // newest first: from here on, notices from before the press
      }
      if (gtavi_toast_eq_(e->formatted ? e->text : gtavi_tr(e->text), plain)) {
        return;
      }
    }
  }
  const int kind = s == GTAVI_STATUS_FAILED ? GTAVI_TOAST_ERROR : GTAVI_TOAST_WARN;
  if (text_mark(gtavi_fav_label(it)) != c->wheel_follow.label) {
    gtavi_menu_core_toast(c, kind, text);  // the label may name another entry now: the text alone
  } else {
    wheel_say(c, it, kind, text);
  }
}

int gtavi_menu_core_step(gtavi_menu_core* c, uint32_t buttons, void* user) {
  if (!c) {
    return -1;
  }
  if (c->overlay.ttl) {
    c->overlay.ttl--;  // a feature refreshes it every tick while active
  }
  if (c->overlay.info_ttl) {
    c->overlay.info_ttl--;  // the worker refreshes the info readout every tick while it is on
  }
  if (c->overlay.speedo_ttl) {
    c->overlay.speedo_ttl--;  // ... and the speedometer's reading while the gauge is on
  }
  c->state.user = user;
  const uint32_t adjust = c->masks.left | c->masks.right;
  const uint32_t use = adjust | c->masks.select | c->state.fav_button | c->state.card_button;
  // The same row id can now act on another subject. Reject that press even if the anchor survives.
  const gtavi_menu_level* top = gtavi_menu_cur(&c->state);
  const gtavi_menu_page* page = top ? top->page : 0;
  // Once the player moves off a pending selection the controls are usable again.
  const int stale = page && page->sync &&
      (top->order_rev != page->order_rev ||
       ((!page->sync->miss_row || top->pending_id) && page->sync->stale && page->sync->stale(user)));
  const int lost =
      anchor_lost(c, user, (buttons & use) || c->state.confirm || c->state.capture) || stale;
  if (lost) {
    c->state.confirm = GTAVI_CONFIRM_NONE;
    c->state.capture = 0;
    c->lost_adjust = buttons & adjust;
  }
  c->lost_adjust &= buttons;
  gtavi_toast_expire(&c->toasts, c->now_ms);
  wheel_follow_step(c, user);
  const uint32_t fav_down = c->state.fav_button & buttons & ~c->sampled_buttons;
  c->sampled_buttons = buttons;
  if (fav_down && c->state.open && !lost) {
    fav_press(c, user);
  }
  const uint32_t card_down = c->state.card_button & buttons & ~c->card_prev;
  c->card_prev = buttons;
  if (card_down && !lost && c->state.open && !c->state.wheel && !c->state.confirm &&
      !c->state.capture) {
    card_press(c, user);
  }

  // The Quick Wheel's chord (R1 first, like the menu's) opens or closes the wheel when it is
  // complete, and works again only once R1 was released. The direction press that completed it is
  // withheld until it is released, so opening does not also step. While R1 is still held from
  // opening it counts for no chord, so Left/Right step and the menu chord (R1+Left) does nothing.
  const uint32_t dirs = c->masks.up | c->masks.down | c->masks.left | c->masks.right;
  if (c->wheel_chord) {
    const uint32_t ch = c->wheel_chord;
    const uint32_t mod = ch & ~dirs;
    if (!(buttons & mod)) {
      c->wheel_armed = 1;
    }
    const int completed =
        gtavi_menu_chord_completes(buttons, c->wheel_prev, ch, dirs) && c->wheel_armed;
    c->wheel_prev = buttons;
    if (completed) {
      gtavi_menu_core_wheel_open(c, !c->state.wheel);
      c->wheel_armed = 0;
      // Nor may a Cross or another direction held through opening use or choose a slot.
      c->eaten |= dirs | c->masks.select;
    }
    // After the chord fired, R1 counts for no chord until it is released. Inside the wheel,
    // Left/Right then step with R1 held. After the wheel closed (Circle, an action, a pause),
    // R1+Left still held does not open the menu by itself.
    if (!c->wheel_armed) {
      buttons &= ~(mod | (c->masks.toggle & ~dirs));
    }
  }
  const int sect_dir = section_tap(c, buttons);  // a direction eaten below still makes it no tap
  c->eaten &= c->sampled_buttons;                // until released
  buttons &= ~c->eaten;
  // A direction held under the whole menu chord is not a press on the row the menu opens on, also
  // when the modifier is released first.
  const uint32_t chord = c->masks.toggle;
  if (chord && (buttons & chord) == chord) {
    c->eaten |= buttons & dirs;  // from the next step: this one may complete the chord
  }
  // Circle while the list menu is open: decided here on real time, so a tap is Back (on release)
  // and a hold closes the menu (once), never both.
  gtavi_menu_event back_ev = GTAVI_MENU_EV_NONE;
  if (c->masks.back && c->state.open && !c->state.wheel) {
    const int down = (buttons & c->masks.back) != 0;
    buttons &= ~c->masks.back;
    if (c->close_pending) {
      c->close_pending = 0;
      c->back_held = down;
      back_ev = GTAVI_MENU_EV_TOGGLE;
    } else if (down && !c->back_held) {
      c->back_held = 1;
      c->back_fired = 0;
      c->back_t0 = c->now_ms;
    } else if (down && !c->back_fired && c->now_ms - c->back_t0 >= GTAVI_MENU_HOLD_CLOSE_MS) {
      c->back_fired = 1;
      if (c->state.confirm || c->state.capture) {
        back_ev = GTAVI_MENU_EV_BACK;  // cancel it as Circle would, then close
        c->close_pending = 1;
      } else {
        back_ev = GTAVI_MENU_EV_TOGGLE;
      }
    } else if (!down && c->back_held) {
      c->back_held = 0;
      back_ev = c->back_fired ? GTAVI_MENU_EV_NONE : GTAVI_MENU_EV_BACK;
    }
  } else if (!(buttons & c->masks.back)) {
    c->back_held = 0;  // (a hold that closed the menu ends with its release)
  } else if (c->back_held) {
    buttons &= ~c->masks.back;  // still held from the press that closed it: not a new Back
  }
  const uint32_t rose = buttons & ~c->input.prev;  // before the tick moves prev on
  gtavi_menu_event ev = gtavi_menu_input_tick(&c->input, buttons, &c->masks);
  if (back_ev != GTAVI_MENU_EV_NONE) {
    ev = back_ev;
  }
  // How far the hold is, for the ring around the Circle glyph. Shown only once the press is clearly
  // no tap, so a tap does not make it flicker.
  c->state.back_hold = 0;
  if (c->back_held && !c->back_fired && c->state.open) {
    const uint32_t held = c->now_ms - c->back_t0;
    if (held > GTAVI_MENU_HOLD_RING_MS) {
      const uint32_t span = GTAVI_MENU_HOLD_CLOSE_MS - GTAVI_MENU_HOLD_RING_MS;
      const uint32_t v = (held - GTAVI_MENU_HOLD_RING_MS) * 255u / span;
      c->state.back_hold = v > 255u ? 255 : (int32_t)v;
    }
  }
  // Held acceleration: after about eight repeats of the same Left/Right, numbers take big steps.
  c->state.accel = (ev == GTAVI_MENU_EV_LEFT || ev == GTAVI_MENU_EV_RIGHT) &&
                   c->input.hold >= c->input.repeat_delay + 8 * c->input.repeat_rate;
  if (c->state.wheel) {
    // Neither a power nor a list opened from this slot may inherit the wheel's Back press.
    if (c->sampled_buttons & c->masks.back) {
      gtavi_menu_core_claim_back(c);
    }
    wheel_resolve(c);  // favourites may change underneath (prefs restore)
    wheel_input(c, ev, user);
    return 0;
  }
  if ((lost && ev == GTAVI_MENU_EV_SELECT) ||
      (ev == GTAVI_MENU_EV_LEFT && (c->lost_adjust & c->masks.left)) ||
      (ev == GTAVI_MENU_EV_RIGHT && (c->lost_adjust & c->masks.right))) {
    ev = GTAVI_MENU_EV_NONE;
  }
  // Dynamic availability: an item whose reason callback reports a reason cannot be used now
  // (navigation still lands on it so the reason can be shown).
  if (ev == GTAVI_MENU_EV_SELECT || ev == GTAVI_MENU_EV_LEFT || ev == GTAVI_MENU_EV_RIGHT) {
    const gtavi_menu_level* cur = gtavi_menu_cur(&c->state);
    const gtavi_menu_item* it = cur ? level_row(cur, cur->selected, user) : 0;
    if (it) {
      if (ev != GTAVI_MENU_EV_SELECT && (it->flags & GTAVI_ITEM_REAPPLY) &&
          !(rose & (ev == GTAVI_MENU_EV_LEFT ? c->masks.left : c->masks.right))) {
        // A step needs that direction's own press. The repeat counter is not enough: it restarts
        // when Cross or another direction lets go, while this one was held all along.
        ev = GTAVI_MENU_EV_NONE;
      } else if (!(ev == GTAVI_MENU_EV_SELECT && gtavi_item_turns_off(it, user)) &&
          gtavi_item_unavailable(it, user)) {
        // Let arrows leave a refused proposal. Only Cross can apply it. A static lock is
        // handled by navigation, which can still switch sibling pages.
        const int adjusting_proposal = ev != GTAVI_MENU_EV_SELECT && gtavi_item_is_param(it);
        if (c->state.confirm) {
          ev = GTAVI_MENU_EV_BACK;
        } else if (!(it->flags & GTAVI_ITEM_UNAVAILABLE) && !adjusting_proposal) {
          ev = GTAVI_MENU_EV_NONE;
        }
      }
    }
  }
  // Long lists (more than three windows of rows): a held Up/Down speeds up in stages, counted in
  // repeats of the same direction. It moves one row, after 8 repeats four, after 20 a window, after
  // 40 a thirty-second of the list (at least a window), so about 32 more repeats cross any list. It
  // stops at the end instead of wrapping. Single presses and short pages move one row and wrap.
  const int vertical = ev == GTAVI_MENU_EV_UP || ev == GTAVI_MENU_EV_DOWN;
  const int was_confirming = c->state.confirm != GTAVI_CONFIRM_NONE;
  const int held_long = c->input.hold >= c->input.repeat_delay + 8 * c->input.repeat_rate;
  const gtavi_menu_level* vl = gtavi_menu_cur(&c->state);
  const int32_t vis_rows = c->theme.visible_rows > 0 ? c->theme.visible_rows : 1;
  const int long_list = vertical && vl && vl->page && !c->state.confirm && !c->state.capture &&
                        gtavi_page_count(vl->page, user) > 3 * vis_rows;
  gtavi_menu_result res;
  if (long_list && c->input.hold > 0 && c->input.hold >= c->input.repeat_delay) {  // a repeat
    res.action = GTAVI_MENU_ACT_NONE;
    res.row = -1;
    res.value = 0;
    const int32_t rate = c->input.repeat_rate > 0 ? c->input.repeat_rate : 1;
    const int32_t repeats = (c->input.hold - c->input.repeat_delay) / rate;
    const int32_t count = gtavi_page_count(vl->page, user);
    const int32_t steps = repeats >= 40   ? (count / 32 > vis_rows ? count / 32 : vis_rows)
                          : repeats >= 20 ? vis_rows
                          : held_long     ? 4
                                          : 1;
    if (steps > 4) {
      // A big step jumps, then one navigation step lands on the next row that can be selected;
      // going row by row would build every row passed, thousands in a large catalog. At an end it
      // lands on the last selectable row, by one wrapping step from the other end.
      gtavi_menu_level* lv = &c->state.stack[c->state.depth - 1];
      const int down = ev == GTAVI_MENU_EV_DOWN;
      const int32_t to = lv->selected + (down ? steps - 1 : 1 - steps);
      const int at_end = down ? to >= count - 1 : to <= 0;
      lv->selected = at_end ? (down ? 0 : count - 1) : to;
      res = gtavi_menu_nav(&c->state, at_end ? (down ? GTAVI_MENU_EV_UP : GTAVI_MENU_EV_DOWN) : ev);
      if (!at_end && (down ? lv->selected < to : lv->selected > to)) {  // only headings left
        lv->selected = down ? 0 : count - 1;
        res = gtavi_menu_nav(&c->state, down ? GTAVI_MENU_EV_UP : GTAVI_MENU_EV_DOWN);
      }
    }
    for (int st = 0; st < (steps > 4 ? 0 : steps); ++st) {
      const int32_t before = gtavi_menu_cur(&c->state)->selected;
      const gtavi_menu_result r1 = gtavi_menu_nav(&c->state, ev);
      const int32_t after = gtavi_menu_cur(&c->state)->selected;
      if ((ev == GTAVI_MENU_EV_DOWN && after < before) ||
          (ev == GTAVI_MENU_EV_UP && after > before)) {
        c->state.stack[c->state.depth - 1].selected = before;  // would wrap: hold at the end
        break;
      }
      res = r1;
    }
  } else if (sect_dir == 2 && ev == GTAVI_MENU_EV_NONE && c->state.open && !c->state.confirm &&
             !c->state.capture) {
    gtavi_menu_remember_all(&c->state);  // L1 + R1: the root, every level remembered
    c->state.depth = 1;
    res.action = GTAVI_MENU_ACT_MOVED;
    res.row = -1;
    res.value = 0;
  } else if (sect_dir && sect_dir != 2 && ev == GTAVI_MENU_EV_NONE) {
    res = gtavi_menu_nav_section(&c->state, sect_dir);  // L1 / R1 tap: another section
  } else {
    const int was_open = c->state.open;
    if (was_open && (ev == GTAVI_MENU_EV_TOGGLE || ev == GTAVI_MENU_EV_BACK)) {
      core_note_place(c);  // the place to reopen on, should this close the menu
    }
    res = gtavi_menu_nav(&c->state, ev);
    if (!was_open && c->state.open) {
      if (c->sampled_buttons & c->masks.back) {
        gtavi_menu_core_claim_back(c);
      }
      if (c->theme.reopen) {
        core_reopen(c, user);
      }
    }
  }

  // Apply what navigation proposed (it writes no value of its own). A capture step carries its code
  // instead of a value and goes straight to the item; a capture cancelled by closing the menu
  // reports on the page it started on (the level is still on the stack).
  if (res.action == GTAVI_MENU_ACT_CHANGED || res.action == GTAVI_MENU_ACT_ACTIVATED ||
      res.action == GTAVI_MENU_ACT_CAPTURED) {
    const gtavi_menu_level* lv =
        c->state.depth > 0 ? &c->state.stack[c->state.depth - 1] : gtavi_menu_cur(&c->state);
    const gtavi_menu_item* it = level_row(lv, res.row, user);
    if (it) {
      // Callbacks get the row the item was declared at, even when shown on Favourites.
      const int32_t row = gtavi_page_source_row(lv->page, res.row, user);
      if (res.action == GTAVI_MENU_ACT_CAPTURED) {
        if (it->on_change) {
          // Reordering borrows a favorite's id for focus; it never fires that favorite.
          if (!(it->flags & GTAVI_ITEM_CAPTURE_VERTICAL)) {
            fire_note(c, it, res.value, GTAVI_FIRE_MENU);
          }
          it->on_change((int)row, res.value, user);
        }
      } else {
        // Fetching a row again may refresh its value. Use the navigation result for a proposed edit.
        const int32_t v =
            res.action == GTAVI_MENU_ACT_CHANGED ? res.value : gtavi_item_value(it, user);
        gtavi_menu_item_set(c, it, row, v,
                            GTAVI_FIRE_MENU | (was_confirming ? GTAVI_FIRE_CONFIRMED : 0u), user);
      }
    }
  }
  // A page that asks to close goes back as Circle would (gtavi_menu_page.close_now).
  if (res.action == GTAVI_MENU_ACT_NONE && c->state.open && c->state.depth > 1) {
    const gtavi_menu_level* lv = &c->state.stack[c->state.depth - 1];
    if (lv->page && lv->page->close_now && lv->page->close_now(user)) {
      res = gtavi_menu_nav(&c->state, GTAVI_MENU_EV_BACK);
    }
  }
  // A picker row (GTAVI_ITEM_RETURN) goes back to the page that opened it once it has fired.
  if (res.action == GTAVI_MENU_ACT_ACTIVATED && c->state.depth > 1) {
    const gtavi_menu_level* lv = &c->state.stack[c->state.depth - 1];
    const gtavi_menu_item* it = level_row(lv, res.row, user);
    if (it && (it->flags & GTAVI_ITEM_RETURN)) {
      res = gtavi_menu_nav(&c->state, GTAVI_MENU_EV_BACK);
    }
  }
  // Back on a page that can move its selection on return (a picker's choice).
  if (res.action == GTAVI_MENU_ACT_BACK && c->state.depth > 0) {
    gtavi_menu_level* lv = &c->state.stack[c->state.depth - 1];
    if (lv->page && lv->page->on_return) {
      const int32_t r = lv->page->on_return(user);
      if (r >= 0 && r < gtavi_page_count(lv->page, user)) {
        // At the top of the window (the window logic below adds the heading above it), but never
        // past the last full window.
        const int32_t vis = c->theme.visible_rows > 0 ? c->theme.visible_rows : 1;
        const int32_t last = gtavi_page_count(lv->page, user) - vis;
        lv->selected = r;
        lv->scroll = r < last ? r : (last > 0 ? last : 0);
      }
    }
  }
  if (res.action == GTAVI_MENU_ACT_OP_CANCEL) {
    const gtavi_menu_item* it = level_row(gtavi_menu_cur(&c->state), res.row, user);
    if (it && it->cancel) {
      it->cancel(it, user);
    }
  }
  // A page that was just entered (or re-entered from a sibling row) may bind or refresh itself
  // from the item that opened it; then its selection settles on the rows it now has.
  if ((res.action == GTAVI_MENU_ACT_SUBMENU || res.action == GTAVI_MENU_ACT_SIBLING) &&
      c->state.depth >= 2) {
    const gtavi_menu_level* lv = &c->state.stack[c->state.depth - 1];
    const gtavi_menu_level* up = &c->state.stack[c->state.depth - 2];
    const gtavi_menu_item* from =
        (lv->page && lv->page->on_open) ? level_row(up, up->selected, user) : 0;
    core_open_level(c, lv, from, user);
  }

  sync_pages(c, user);
  pending_follow(c, user);
  settle_selection(c, user);
  c->log_seen = c->toasts.log_rev;
  return c->state.open ? 1 : 0;
}
// Data that arrived for the open pages (gtavi_menu_page.sync) is taken only after this step's input
// has acted on the list the player saw. The scene then shows the new list, and the next step's
// input acts on it. A row that the new data moved is followed, as between steps. One that a new
// order left behind "Loading" is selected once that order is in (gtavi_menu_level.pending_id).
static void sync_pages(gtavi_menu_core* c, void* user) {
  int any = 0;
  for (int32_t d = 0; d < c->state.depth && d < GTAVI_MENU_MAX_DEPTH; ++d) {
    any |= c->state.stack[d].page && c->state.stack[d].page->sync;
  }
  if (!any) {
    return;
  }
  anchor_note(c, user);
  for (int32_t d = 0; d < c->state.depth && d < GTAVI_MENU_MAX_DEPTH; ++d) {
    const gtavi_menu_page* pg = c->state.stack[d].page;
    if (pg && pg->sync) {
      pg->sync->take(user);
    }
  }
  gtavi_menu_level* lv =
      c->state.open && c->state.depth > 0 ? &c->state.stack[c->state.depth - 1] : 0;
  const uint32_t id = lv ? c->anchor[c->state.depth - 1].id : 0;
  const int reordered = lv && lv->page && lv->order_rev != lv->page->order_rev;
  anchor_lost(c, user, 0);
#if GTAVI_WITH_NAMES_RT
  // A move onto Loading after a refresh started has no anchor to follow. Do not let the first
  // answer put an action under the next press. Rows read while scrolling keep the selection.
  const uint32_t first = GTAVI_PAGE_RESTART_ON_MISS | GTAVI_PAGE_FIRST_ANSWER;
  if (lv && lv->page && (lv->page->flags & first) == first && !id &&
      !lv->pending_id && lv->selected >= 0 && lv->selected < gtavi_page_count(lv->page, user) &&
      gtavi_page_row(lv->page, lv->selected, user)->kind == GTAVI_ITEM_ACTION) {
    gtavi_menu_restore(&c->state);
  }
#endif
  // A long list has already restarted. Its first row may itself be Loading.
  if (reordered && id && c->anchor[c->state.depth - 1].count <= CORE_ANCHOR_ROWS) {
    const int32_t n = gtavi_page_count(lv->page, user);
    const int32_t at = lv->selected < n ? lv->selected : n - 1;
    if (at >= 0 && !gtavi_page_row(lv->page, at, user)->id) {
      lv->selected = at;
      lv->scroll = 0;
      lv->pending_id = id;
    }
  }
}

static void settle_selection(gtavi_menu_core* c, void* user) {
  // Keep the selection within the visible window of the current level.
  if (c->state.open && c->state.depth > 0) {
    gtavi_menu_level* lv = &c->state.stack[c->state.depth - 1];
    const int32_t vis = c->theme.visible_rows > 0 ? c->theme.visible_rows : 1;
    // A list can become shorter under the selection at any time (an action deleted its own row, a
    // page lost entries), and the selected row can stop being selectable (it became a heading or a
    // plain reading). The selection then moves to the nearest usable row above, else below, so
    // something is always highlighted.
    if (lv->page) {
      const gtavi_menu_page* lp = lv->page;
      const int32_t n = gtavi_page_count(lp, user);
      if (n <= 0) {
        lv->selected = 0;
      } else if (lv->selected >= n || lv->selected < 0 ||
                 !gtavi_item_selectable(gtavi_page_row(lp, lv->selected, user))) {
        const int32_t from = lv->selected >= n ? n - 1 : (lv->selected < 0 ? 0 : lv->selected);
        int32_t i = from;
        while (i >= 0 && !gtavi_item_selectable(gtavi_page_row(lp, i, user))) {
          --i;
        }
        if (i < 0) {
          for (i = from + 1; i < n && !gtavi_item_selectable(gtavi_page_row(lp, i, user)); ++i) {
          }
        }
        lv->selected = i < n ? i : from;  // nothing usable: stay in range
      }
    }
    // A read-only page (Status: readings only) has no selection to follow: the window scrolls on
    // its own (Up/Down in the nav) within the page, and nothing is highlighted.
    const int read_only = lv->page && gtavi_page_count(lv->page, user) > 0 &&
                          !gtavi_item_selectable(gtavi_page_row(lv->page, lv->selected, user));
    if (read_only) {
      const int32_t last = gtavi_page_count(lv->page, user) - vis;
      lv->scroll = lv->scroll > last ? last : lv->scroll;
      lv->scroll = lv->scroll < 0 ? 0 : lv->scroll;
    } else if (lv->selected < lv->scroll) {
      lv->scroll = lv->selected;
    } else if (lv->selected >= lv->scroll + vis) {
      lv->scroll = lv->selected - vis + 1;
    }
    // A group's heading and readings belong to the row below them. So when only rows that cannot be
    // selected stand directly above the visible part, they are brought into view too: going back to
    // the first selectable row of a page shows them again (Player > Status). The selection always
    // stays visible.
    const gtavi_menu_page* pg = lv->page;
    if (pg && !read_only && lv->selected < gtavi_page_count(pg, user)) {
      int context_only = 1;
      for (int32_t r = lv->scroll; r < lv->selected; ++r) {
        if (gtavi_item_selectable(gtavi_page_row(pg, r, user))) {
          context_only = 0;
          break;
        }
      }
      while (context_only && lv->scroll > 0 &&
             !gtavi_item_selectable(gtavi_page_row(pg, lv->scroll - 1, user)) &&
             lv->selected - (lv->scroll - 1) < vis) {
        lv->scroll--;
      }
    }
    if (lv->scroll < 0) {
      lv->scroll = 0;
    }
  }
  anchor_note(c, user);
}

void gtavi_menu_core_sync_history(gtavi_menu_core* c, void* user) {
  if (c->log_seen == c->toasts.log_rev || !c->state.open || c->state.depth < 1) {
    return;
  }
  const gtavi_menu_page* pg = gtavi_menu_cur(&c->state)->page;
  if (pg && (pg->flags & GTAVI_PAGE_TOAST_LOG)) {
    // Refresh the anchor and viewport, not log_seen: the next Clear edge can still be stale.
    anchor_lost(c, user, 1);
    settle_selection(c, user);
  }
}
