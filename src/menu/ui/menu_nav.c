// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) RaringM
// Moves through the menu's pages (menu_nav.h).

#include "menu_nav.h"

static int32_t clampi(int32_t v, int32_t lo, int32_t hi) {
  if (v < lo) {
    return lo;
  }
  if (v > hi) {
    return hi;
  }
  return v;
}

static gtavi_menu_level* cur_mut(gtavi_menu_state* st) {
  if (!st->open || st->depth <= 0) {
    return 0;
  }
  return &st->stack[st->depth - 1];
}

void gtavi_menu_state_init(gtavi_menu_state* st, const gtavi_menu_page* root) {
  if (!st) {
    return;
  }
  st->open = 0;
  st->depth = 0;
  st->root = root;
  st->confirm = GTAVI_CONFIRM_NONE;
  st->confirm_text = 0;
  st->capture = 0;
  st->user = 0;
  st->color_page = 0;  // the core binds these (a bare state has no picker, favourites or toasts)
  st->favs = 0;
  st->fav_button = 0;
  st->back_hold = 0;
  st->card_button = 0;
  st->held_files = 0;
  st->card_list = 0;
  st->card_page = 0;
  st->sections = 0;
  st->toasts = 0;
  st->overlay = 0;  // (was left unset: a bare state's scene read stack garbage as the overlay)
  st->accel = 0;
  st->wheel = 0;
  st->wheel_sel = 0;
  for (int i = 0; i < GTAVI_WHEEL_SLOTS; ++i) {
    st->wheel_items[i] = 0;
  }
  for (int i = 0; i < GTAVI_MENU_MAX_DEPTH; ++i) {
    st->stack[i].page = 0;
    st->stack[i].selected = 0;
    st->stack[i].scroll = 0;
    st->stack[i].from = 0;
    st->stack[i].order_rev = 0;
    st->stack[i].pending_id = 0;
  }
  for (int i = 0; i < GTAVI_MENU_MEMO; ++i) {
    st->memo[i].page = 0;
    st->memo[i].from = 0;
    st->memo[i].selected = 0;
    st->memo[i].scroll = 0;
    st->memo[i].row_id = 0;
  }
  st->memo_next = 0;
}

const gtavi_menu_level* gtavi_menu_cur(const gtavi_menu_state* st) {
  if (!st || !st->open || st->depth <= 0) {
    return 0;
  }
  return &st->stack[st->depth - 1];
}

// The next row from `from` in direction `dir` (+1/-1) that navigation can land on, wrapping;
// `from` itself when no other row is selectable.
static int32_t step_sel(const gtavi_menu_page* pg, int32_t from, int dir, void* user) {
  const int32_t n = gtavi_page_count(pg, user);
  int32_t i = from;
  for (int32_t k = 0; k < n; ++k) {
    i = (i + dir + n) % n;
    if (gtavi_item_selectable(gtavi_page_row(pg, i, user))) {
      return i;
    }
  }
  return from;
}

int gtavi_menu_needs_confirm(const gtavi_menu_item* it) {
  return it && it->kind == GTAVI_ITEM_ACTION &&
         (it->confirm || (it->flags & GTAVI_ITEM_DESTRUCTIVE));
}

static gtavi_menu_result close_menu(gtavi_menu_state* st) {
  gtavi_menu_remember_all(st);
  st->open = 0;
  st->depth = 0;
  return (gtavi_menu_result){GTAVI_MENU_ACT_CLOSED, -1, 0};
}

// Events while a confirmation is pending: a two-button choice (Cancel focused first).
static gtavi_menu_result confirm_nav(gtavi_menu_state* st, gtavi_menu_level* lv,
                                     gtavi_menu_event ev) {
  gtavi_menu_result r = {GTAVI_MENU_ACT_NONE, -1, 0};
  switch (ev) {
    case GTAVI_MENU_EV_TOGGLE:
      st->confirm = GTAVI_CONFIRM_NONE;
      return close_menu(st);
    case GTAVI_MENU_EV_BACK:
      st->confirm = GTAVI_CONFIRM_NONE;
      r.action = GTAVI_MENU_ACT_CANCELLED;
      return r;
    case GTAVI_MENU_EV_UP:
    case GTAVI_MENU_EV_DOWN:
    case GTAVI_MENU_EV_LEFT:
    case GTAVI_MENU_EV_RIGHT:
      st->confirm = st->confirm == GTAVI_CONFIRM_OK ? GTAVI_CONFIRM_CANCEL : GTAVI_CONFIRM_OK;
      r.action = GTAVI_MENU_ACT_MOVED;
      return r;
    case GTAVI_MENU_EV_SELECT: {
      const int ok = st->confirm == GTAVI_CONFIRM_OK;
      const gtavi_menu_item* it = gtavi_page_row(lv->page, lv->selected, st->user);
      const int accept = ok && !(it->flags & GTAVI_ITEM_UNAVAILABLE) && gtavi_menu_needs_confirm(it);
      gtavi_op_state op;
      if (accept && gtavi_op_busy(gtavi_item_op(it, &op, st->user))) {
        return r;  // still checking the request: this press must not carry over
      }
      st->confirm = GTAVI_CONFIRM_NONE;
      if (accept) {
        r.action = GTAVI_MENU_ACT_ACTIVATED;
        r.row = lv->selected;
      } else {
        r.action = GTAVI_MENU_ACT_CANCELLED;
      }
      return r;
    }
    default:
      return r;
  }
}

// Events while a capture action owns the directional buttons: each step is reported to the item
// (CAPTURED + a GTAVI_CAPTURE_* code); Cross keeps, Circle (or the menu toggle) cancels.
static gtavi_menu_result capture_nav(gtavi_menu_state* st, gtavi_menu_level* lv,
                                     gtavi_menu_event ev) {
  gtavi_menu_result r = {GTAVI_MENU_ACT_CAPTURED, lv->selected, GTAVI_CAPTURE_CANCEL};
  switch (ev) {
    case GTAVI_MENU_EV_LEFT:
      r.value = GTAVI_CAPTURE_LEFT;
      return r;
    case GTAVI_MENU_EV_RIGHT:
      r.value = GTAVI_CAPTURE_RIGHT;
      return r;
    case GTAVI_MENU_EV_UP:
      r.value = GTAVI_CAPTURE_UP;
      return r;
    case GTAVI_MENU_EV_DOWN:
      r.value = GTAVI_CAPTURE_DOWN;
      return r;
    case GTAVI_MENU_EV_SELECT:
      st->capture = 0;
      r.value = GTAVI_CAPTURE_DONE;
      return r;
    case GTAVI_MENU_EV_BACK:
    case GTAVI_MENU_EV_TOGGLE:
      st->capture = 0;
      return r;  // cancel (the menu stays open; the item restores what it changed)
    default:
      r.action = GTAVI_MENU_ACT_NONE;
      r.row = -1;
      return r;
  }
}

// --- Remembered selection. ----------------------------------------------------------------------

static gtavi_menu_memo* memo_find(gtavi_menu_state* st, const gtavi_menu_page* pg, uint32_t from) {
  for (int i = 0; i < GTAVI_MENU_MEMO; ++i) {
    if (st->memo[i].page == pg && st->memo[i].from == from) {
      return &st->memo[i];
    }
  }
  return 0;
}

uint32_t gtavi_menu_memo_row(gtavi_menu_state* st, const gtavi_menu_page* pg, uint32_t from) {
  const gtavi_menu_memo* m = memo_find(st, pg, from);
  return m ? m->row_id : 0;
}

void gtavi_menu_reset_memo(gtavi_menu_state* st, const gtavi_menu_item* from, uint32_t row_id) {
  gtavi_menu_memo* m = memo_find(st, from->child, from->id);
  if (m && (!row_id || m->row_id == row_id)) {
    m->selected = 0;
    m->scroll = 0;
    m->row_id = 0;
  }
}

static void memo_save(gtavi_menu_state* st, const gtavi_menu_level* lv) {
  if (!lv->page || (lv->page->flags & GTAVI_PAGE_NO_MEMO)) {
    return;
  }
  gtavi_menu_memo* m = memo_find(st, lv->page, lv->from);
  if (!m) {
    m = &st->memo[st->memo_next++ % GTAVI_MENU_MEMO];
    m->page = lv->page;
    m->from = lv->from;
  }
  m->selected = lv->selected;
  m->scroll = lv->scroll;
  const int32_t n = gtavi_page_count(lv->page, st->user);
  m->row_id = lv->pending_id ? lv->pending_id  // still loading: kept
              : (lv->selected >= 0 && lv->selected < n)
                  ? gtavi_page_row(lv->page, lv->selected, st->user)->id
                  : 0;
}

void gtavi_menu_remember_all(gtavi_menu_state* st) {
  for (int d = 0; st && st->open && d < st->depth && d < GTAVI_MENU_MAX_DEPTH; ++d) {
    memo_save(st, &st->stack[d]);
  }
}

void gtavi_menu_restore(gtavi_menu_state* st) {
  gtavi_menu_level* lv = cur_mut(st);
  if (!lv || !lv->page) {
    return;
  }
  const gtavi_menu_page* pg = lv->page;
  const int32_t n = gtavi_page_count(pg, st->user);
  const gtavi_menu_memo* m = memo_find(st, pg, lv->from);
  int32_t sel = m ? m->selected : (pg->first_row ? pg->first_row(st->user) : 0);
  int32_t scroll = m ? m->scroll : 0;
  if (n <= 0) {
    lv->selected = 0;
    lv->scroll = 0;
    lv->pending_id = 0;
    return;
  }
  sel = clampi(sel, 0, n - 1);  // the list may have shrunk since
  // The same row by its id, when a row was inserted or removed just above it since. One step up or
  // down is enough for a row that comes and goes, such as a catalog's Recent row.
  int found = !(m && m->row_id) || gtavi_page_row(pg, sel, st->user)->id == m->row_id;
  if (!found) {
    for (int d = 1; d >= -1; d -= 2) {
      const int32_t j = sel + d;
      if (j >= 0 && j < n && gtavi_page_row(pg, j, st->user)->id == m->row_id) {
        scroll += d;
        sel = j;
        found = 1;
        break;
      }
    }
    // When the order of a provider page changed since (a category now sorted by display name), or a
    // static page leaves rows out: the same row anywhere on the page, shown at the same place in
    // the window, never another feature that now has the remembered index.
    for (int32_t j = 0; !found && (pg->row || pg->hidden) && n <= 2048 && j < n; ++j) {
      if (gtavi_page_row(pg, j, st->user)->id == m->row_id) {
        scroll += j - sel;
        sel = j;
        found = 1;
      }
    }
  }
  int defer = 0;
  if (!found && pg->sync && pg->sync->miss_row) {
    const int32_t alt = pg->sync->miss_row(m->row_id, &defer, st->user);
    if (alt >= 0 && alt < n) {
      sel = alt;
      scroll = 0;
    }
  }
  if (!gtavi_item_selectable(gtavi_page_row(pg, sel, st->user))) {
    // The remembered row is gone: the nearest usable row above, else below (the core's clamp
    // rule). Without a memory this is row 0, so the first usable row below a heading.
    int32_t i = m ? sel - 1 : -1;
    while (i >= 0 && !gtavi_item_selectable(gtavi_page_row(pg, i, st->user))) {
      --i;
    }
    if (i < 0) {
      for (i = sel + 1; i < n && !gtavi_item_selectable(gtavi_page_row(pg, i, st->user)); ++i) {
      }
    }
    sel = i < n ? i : sel;
  }
  lv->selected = sel;
  lv->scroll = clampi(scroll, 0, sel);  // the core then keeps the selection in the window
  // Not there yet, and a placeholder (a row without an id, such as "Loading") stands where it was
  // (or the page asked to defer): the core looks for the row again once it has loaded.
  lv->pending_id = (m && m->row_id && (defer || !gtavi_page_row(pg, sel, st->user)->id))
                       ? m->row_id
                       : 0;
}

static void push_page(gtavi_menu_state* st, const gtavi_menu_page* pg, uint32_t from) {
  gtavi_menu_level* lv = &st->stack[st->depth];
  lv->page = pg;
  lv->selected = 0;
  lv->scroll = 0;
  lv->from = from;
  st->depth++;
  gtavi_menu_restore(st);
}

// --- Top-level sections (L1 / R1).

gtavi_menu_result gtavi_menu_nav_section(gtavi_menu_state* st, int dir) {
  gtavi_menu_result r = {GTAVI_MENU_ACT_NONE, -1, 0};
  if (!st || !st->open || st->depth < 1 || st->confirm || st->capture || !st->stack[0].page ||
      (dir != 1 && dir != -1)) {
    return r;
  }
  const gtavi_menu_page* root = st->stack[0].page;
  const int32_t n = gtavi_page_count(root, st->user);
  const int32_t cur = st->stack[0].selected;
  for (int32_t k = 1; k < n; ++k) {
    const int32_t i = ((cur + dir * k) % n + n) % n;
    const gtavi_menu_item* it = gtavi_page_row(root, i, st->user);
    if (!it || it->kind != GTAVI_ITEM_SUBMENU || !it->child ||
        (it->flags & GTAVI_ITEM_UNAVAILABLE) || gtavi_item_unavailable(it, st->user)) {
      continue;
    }
    gtavi_menu_remember_all(st);
    st->depth = 1;
    st->stack[0].selected = i;
    push_page(st, it->child, it->id);
    r.action = GTAVI_MENU_ACT_SUBMENU;
    r.row = i;
    return r;
  }
  return r;
}

// --- Sibling pages (page.lr_hint). ------------------------------------------------------------

int32_t gtavi_menu_sibling(const gtavi_menu_state* st, int dir) {
  if (!st || !st->open || st->depth < 2 || st->depth > GTAVI_MENU_MAX_DEPTH) {
    return -1;
  }
  const gtavi_menu_level* lv = &st->stack[st->depth - 1];
  const gtavi_menu_level* up = &st->stack[st->depth - 2];
  if (!lv->page || !lv->page->lr_hint || !up->page) {
    return -1;
  }
  const int32_t n = gtavi_page_count(up->page, st->user);
  for (int32_t k = 1; k < n; ++k) {
    const int32_t i = ((up->selected + dir * k) % n + n) % n;
    const gtavi_menu_item* it = gtavi_page_row(up->page, i, st->user);
    if (it->kind == GTAVI_ITEM_SUBMENU && it->child == lv->page &&
        !(it->flags & GTAVI_ITEM_UNAVAILABLE)) {
      return i;
    }
  }
  return -1;
}

// Left/Right on a page with lr_hint: leave this sibling (remembering its place) and re-enter the
// page from the neighbouring parent row. The core binds it (on_open) and settles the selection.
static gtavi_menu_result switch_sibling(gtavi_menu_state* st, int dir) {
  gtavi_menu_result r = {GTAVI_MENU_ACT_NONE, -1, 0};
  const int32_t i = gtavi_menu_sibling(st, dir);
  if (i < 0) {
    return r;
  }
  gtavi_menu_level* lv = &st->stack[st->depth - 1];
  gtavi_menu_level* up = &st->stack[st->depth - 2];
  memo_save(st, lv);
  up->selected = i;
  lv->from = gtavi_page_row(up->page, i, st->user)->id;
  gtavi_menu_restore(st);
  r.action = GTAVI_MENU_ACT_SIBLING;
  return r;
}

// Adjusts a value by one step in `dir` (+1 right, -1 left). Returns nonzero if it changed. The step
// of a number: the item's step, or when held long its big_step (by default a tenth of the range,
// rounded up to whole steps so that values stay on the step grid).
static int32_t num_step(const gtavi_menu_item* it, int accel) {
  const int32_t step = it->step > 0 ? it->step : 1;
  if (!accel) {
    return step;
  }
  int32_t big = it->big_step > 0 ? it->big_step : (it->max - it->min) / 10;
  big = (big + step - 1) / step * step;
  return big > step ? big : step;
}

// The value Left/Right would give `it` in `*out`; 1 when it differs. A parameterized action keeps
// its proposal in its own value, so only it is written here; every other row is set by the caller
// (gtavi_menu_item_set), which runs the row's checks first.
static int adjust(const gtavi_menu_item* it, int dir, int accel, int32_t* out, const void* user) {
  if (!it || !it->value) {
    return 0;
  }
  const int32_t cur = gtavi_item_value(it, user);
  int32_t v = cur;
  const int param = gtavi_item_is_param(it);
  if (param && it->options && it->option_count > 0) {  // adjusts like a stepper (options)
    const int32_t cnt = it->option_count;
    v = (it->flags & GTAVI_ITEM_NO_WRAP) ? clampi(cur + dir, 0, cnt - 1) : (cur + dir + cnt) % cnt;
  } else if (param || it->kind == GTAVI_ITEM_SLIDER) {  // or a slider (range)
    v = clampi(cur + dir * num_step(it, accel), it->min, it->max);
  } else if (it->kind == GTAVI_ITEM_STEPPER) {
    const int32_t cnt = it->option_count;
    if (cnt <= 0) {
      return 0;
    }
    v = (it->flags & GTAVI_ITEM_NO_WRAP) ? clampi(cur + dir, 0, cnt - 1)
                                         : (cur + dir + cnt) % cnt;  // wraps both ways
  } else if (it->kind == GTAVI_ITEM_TOGGLE) {
    v = dir > 0 ? 1 : 0;  // right = on, left = off
  }
  if (v == cur) {
    return 0;
  }
  if (param) {
    *it->value = v;
  }
  *out = v;
  return 1;
}

gtavi_menu_result gtavi_menu_nav(gtavi_menu_state* st, gtavi_menu_event ev) {
  gtavi_menu_result r = {GTAVI_MENU_ACT_NONE, -1, 0};
  if (!st || !st->root) {
    return r;
  }

  if (!st->open) {
    st->confirm = GTAVI_CONFIRM_NONE;
    st->capture = 0;
    if (ev == GTAVI_MENU_EV_TOGGLE) {
      st->open = 1;
      st->depth = 0;
      push_page(st, st->root, 0);
      r.action = GTAVI_MENU_ACT_OPENED;
    }
    return r;
  }

  gtavi_menu_level* lv = cur_mut(st);
  if (!lv || !lv->page) {
    return r;
  }
  const gtavi_menu_page* pg = lv->page;
  const int32_t n = gtavi_page_count(pg, st->user);
  // Moving off Loading cancels the remembered row. Neither Select nor a horizontal
  // adjustment acts on the placeholder, so neither can select its eventual replacement.
  if (lv->pending_id && ev != GTAVI_MENU_EV_NONE && ev != GTAVI_MENU_EV_BACK &&
      ev != GTAVI_MENU_EV_TOGGLE &&
      (ev == GTAVI_MENU_EV_UP || ev == GTAVI_MENU_EV_DOWN || lv->selected < 0 ||
       lv->selected >= n || gtavi_page_row(pg, lv->selected, st->user)->id)) {
    lv->pending_id = 0;
  }
  // A page can shrink while a question or a capture is open.
  const int has_row = lv->selected >= 0 && lv->selected < n;
  if (!has_row) {
    st->confirm = GTAVI_CONFIRM_NONE;
    st->capture = 0;
  } else if (st->confirm) {
    return confirm_nav(st, lv, ev);
  } else if (st->capture) {
    return capture_nav(st, lv, ev);
  }
  // Sibling pages take Left/Right whatever row is selected (an unavailable entry included).
  if ((ev == GTAVI_MENU_EV_LEFT || ev == GTAVI_MENU_EV_RIGHT) && pg->lr_hint) {
    return switch_sibling(st, ev == GTAVI_MENU_EV_RIGHT ? 1 : -1);
  }
  // A provider can shrink before the core settles focus. Never send the old press to another row.
  if (!has_row && ev != GTAVI_MENU_EV_BACK && ev != GTAVI_MENU_EV_TOGGLE) {
    return r;
  }
  if ((ev == GTAVI_MENU_EV_SELECT || ev == GTAVI_MENU_EV_LEFT || ev == GTAVI_MENU_EV_RIGHT) &&
      (gtavi_page_row(pg, lv->selected, st->user)->flags & GTAVI_ITEM_UNAVAILABLE)) {
    return r;
  }

  switch (ev) {
    case GTAVI_MENU_EV_TOGGLE:
      return close_menu(st);

    case GTAVI_MENU_EV_BACK:
      if (st->depth > 1) {
        memo_save(st, lv);
        st->depth--;
        r.action = GTAVI_MENU_ACT_BACK;
        return r;
      }
      return close_menu(st);

    case GTAVI_MENU_EV_UP:
    case GTAVI_MENU_EV_DOWN: {
      const int dir = ev == GTAVI_MENU_EV_DOWN ? 1 : -1;
      const int32_t to = step_sel(pg, lv->selected, dir, st->user);
      if (to == lv->selected && !gtavi_item_selectable(gtavi_page_row(pg, to, st->user))) {
        lv->scroll += dir;  // a read-only page (nothing to select): Up/Down scroll the window
      } else {
        lv->selected = to;
      }
      r.action = GTAVI_MENU_ACT_MOVED;
      return r;
    }

    case GTAVI_MENU_EV_LEFT:
    case GTAVI_MENU_EV_RIGHT: {
      const int dir = (ev == GTAVI_MENU_EV_RIGHT) ? 1 : -1;
      const gtavi_menu_item* it = gtavi_page_row(pg, lv->selected, st->user);
      int32_t v = 0;
      if (adjust(it, dir, st->accel, &v, st->user)) {
        // A parameterized action only proposes its value; it fires on Cross.
        r.action = gtavi_item_is_param(it) ? GTAVI_MENU_ACT_ADJUSTED : GTAVI_MENU_ACT_CHANGED;
        r.row = lv->selected;
        r.value = v;  // the proposed value (see GTAVI_MENU_ACT_CHANGED)
      }
      return r;
    }

    case GTAVI_MENU_EV_SELECT: {
      const gtavi_menu_item* it = gtavi_page_row(pg, lv->selected, st->user);
      gtavi_op_state op;
      if (!gtavi_item_turns_off(it, st->user) &&
          gtavi_op_busy(gtavi_item_op(it, &op, st->user))) {
        // In flight: Cross cancels when the item can, and never requests it again.
        if (it->cancel) {
          r.action = GTAVI_MENU_ACT_OP_CANCEL;
          r.row = lv->selected;
        }
        return r;
      }
      if (it->kind == GTAVI_ITEM_TOGGLE) {
        r.action = GTAVI_MENU_ACT_CHANGED;
        r.row = lv->selected;
        r.value = it->value ? !gtavi_item_value(it, st->user) : 0;
      } else if (it->kind == GTAVI_ITEM_ACTION && (it->flags & GTAVI_ITEM_CAPTURE)) {
        st->capture = 1;  // the item takes the directional buttons until Cross / Circle
        r.action = GTAVI_MENU_ACT_CAPTURED;
        r.row = lv->selected;
        r.value = GTAVI_CAPTURE_BEGIN;
      } else if (it->kind == GTAVI_ITEM_COLOR) {
        if (st->color_page && st->depth < GTAVI_MENU_MAX_DEPTH) {
          push_page(st, st->color_page, it->id);  // the shared picker binds to it (on_open)
          r.action = GTAVI_MENU_ACT_SUBMENU;
          r.row = lv->selected;
        }
      } else if (it->kind == GTAVI_ITEM_ACTION && gtavi_menu_needs_confirm(it)) {
        st->confirm = GTAVI_CONFIRM_CANCEL;  // ask first; focus on the safe choice
        r.action = GTAVI_MENU_ACT_CONFIRM;
      } else if (it->kind == GTAVI_ITEM_ACTION) {
        r.action = GTAVI_MENU_ACT_ACTIVATED;
        r.row = lv->selected;
      } else if (it->kind == GTAVI_ITEM_SUBMENU) {
        if (it->child && st->depth < GTAVI_MENU_MAX_DEPTH) {
          push_page(st, it->child, it->id);
          r.action = GTAVI_MENU_ACT_SUBMENU;
        }
      } else if ((it->flags & GTAVI_ITEM_REAPPLY) && op.cancel_verb && op.cancel_verb[0]) {
        r.action = GTAVI_MENU_ACT_CHANGED;  // the shown step again, once per press
        r.row = lv->selected;
        r.value = gtavi_item_value(it, st->user);
      }
      // slider / stepper: SELECT does nothing; values are adjusted with Left/Right (and applied
      // live), so Cross is reserved for toggles, actions and submenus (and GTAVI_ITEM_REAPPLY).
      return r;
    }

    default:
      return r;
  }
}
