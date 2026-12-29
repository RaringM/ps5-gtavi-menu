// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) RaringM
// What pages may read of the worker's memory without including its layout (worker_access.h).

#include "menu/core/worker_access.h"

#include "menu/core/worker_internal.h"

GTAVI_SHARED const char* gtavi_hold_wait_text(const gtavi_worker_mem* m, uint8_t holds,
                                             int requested) {
  if (m->hold_left_pending & gtavi_hold_row_mask(holds)) {
    return "Previous character release unconfirmed. Hold update paused.";
  }
  if (m->hold_sample_state == GTAVI_HOLD_SAMPLE_TRANSITION && requested) {
    return "Character switch unconfirmed. Hold update paused.";
  }
  return 0;
}

GTAVI_SHARED void gtavi_hold_op(const gtavi_menu_item* it, gtavi_op_state* out, void* user) {
  const gtavi_worker_mem* m = user;
  if (!m || !it) {
    return;
  }
  const char* text = gtavi_hold_wait_text(m, it->holds, gtavi_item_value(it, user));
  if (text) {
    out->status = GTAVI_STATUS_WAITING;
    out->text = text;
  }
}

GTAVI_SHARED gtavi_menu_core* gtavi_core_of(const void* user) {
  return &((gtavi_worker_mem*)user)->core;
}
GTAVI_SHARED const gtavi_prefs* gtavi_prefs_of(const void* user) {
  return &((const gtavi_worker_mem*)user)->prefs;
}
GTAVI_SHARED int gtavi_prefs_file_held(const void* user, int file) {
  return user && file >= 0 && file < GTAVI_PREFS_FILE_COUNT &&
         ((((const gtavi_worker_mem*)user)->prefs_held >> file) & 1u);
}
GTAVI_SHARED int gtavi_units_imperial(const void* user) {
  return user && ((const gtavi_worker_mem*)user)->core.theme.units;
}
GTAVI_SHARED uint32_t gtavi_tick_of(const void* user) {
  return ((const gtavi_worker_mem*)user)->tick_count;
}
GTAVI_SHARED int gtavi_text_budget_available(const void* user) {
  return user && ((const gtavi_worker_mem*)user)->text_budget;
}
