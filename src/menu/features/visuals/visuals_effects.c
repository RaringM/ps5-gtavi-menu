// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) RaringM
// Visuals: puts one of the game's timecycle modifiers (a colour and light filter) on the screen and
// takes it off again.

#include "menu/core/worker_internal.h"
#include "menu/features/visuals/visuals.h"

// --- Screen effects (Visuals). ---

void gtavi_effect_request(gtavi_worker_mem* m, uint32_t hash) {
  if (m && hash && hash != GTAVI_FX_CLEAR && !m->release_all) {
    m->fx_request = hash;
    m->fx_pending = 1;
  }
}

void gtavi_feature_effect_clear(int row, int32_t value, void* user) {
  (void)row;
  (void)value;
  gtavi_worker_mem* m = (gtavi_worker_mem*)user;
  if (m) {
    m->fx_request = m->fx_hash ? GTAVI_FX_CLEAR : 0;
    m->fx_pending = m->fx_hash != 0;
  }
}

const char* gtavi_need_effect(void* user) {
  const gtavi_worker_mem* m = (const gtavi_worker_mem*)user;
  return (m && m->fx_hash) ? 0 : "No effect applied";
}

const char* gtavi_effect_unavailable(const gtavi_worker_mem* m, uint32_t hash) {
  (void)hash;
  return (m && !m->fx_hash && m->fx_foreign) ? "Wait for the game's effect to end" : 0;
}

uint32_t gtavi_effect_active(const gtavi_worker_mem* m) {
  return m ? m->fx_hash : 0u;
}

int gtavi_status_effect(void* user) {
  const gtavi_worker_mem* m = (const gtavi_worker_mem*)user;
  return m && m->fx_hash && m->fx_result == GTAVI_FX_R_CLEAR_UNCONFIRMED &&
                 gtavi_recent(m, m->fx_result_tick)
             ? GTAVI_STATUS_FAILED
             : GTAVI_STATUS_NONE;
}

static void gtavi_fx_report(gtavi_worker_mem* m, int32_t r) {
  m->fx_result = r;
  m->fx_result_tick = m->tick_count;
  if (r == GTAVI_FX_R_NOT_FOUND) {
    gtavi_worker_toast(m, GTAVI_TOAST_ERROR, "The game has no such effect");
  } else if (r == GTAVI_FX_R_BUSY) {
    gtavi_worker_toast(m, GTAVI_TOAST_WARN, "Wait for the game's effect to end");
  } else if (r == GTAVI_FX_R_CLEARED && !m->release_all) {
    gtavi_worker_toast(m, GTAVI_TOAST_SUCCESS, "Effect cleared");
  }
}

static int32_t gtavi_fx_slot(gtavi_worker_mem* m) {
  const int32_t idx = gtavi_ret_i32(GTAVI_CALL0(m, GET_TIMECYCLE_MODIFIER_INDEX, GTAVI_PLAIN));
  m->fx_slot = idx;
  return idx;
}

// Drop ownership after a script replaced our modifier: nothing of ours is left to clear.
static void gtavi_fx_lost(gtavi_worker_mem* m, int report) {
  m->fx_lost++;
  m->fx_hash = 0;
  m->fx_index = -1;
  m->fx_foreign = m->fx_slot != -1;
  if (report) {
    gtavi_fx_report(m, GTAVI_FX_R_LOST);
  }
}

// Clear our modifier, only while the slot still holds the index we set.
static void gtavi_fx_clear_ours(gtavi_worker_mem* m) {
  if (!m->fx_hash) {
    return;
  }
  if (gtavi_fx_slot(m) != m->fx_index) {
    gtavi_fx_lost(m, 1);
    return;
  }
  GTAVI_CALL0(m, CLEAR_TIMECYCLE_MODIFIER, GTAVI_PLAIN);  // slot {-1, 1.0f, -1}
  m->fx_calls++;
  const int32_t after = gtavi_fx_slot(m);
  if (after == m->fx_index) {
    gtavi_fx_report(m, GTAVI_FX_R_CLEAR_UNCONFIRMED);
    return;
  }
  m->fx_hash = 0;
  m->fx_index = -1;
  m->fx_foreign = after != -1;
  gtavi_fx_report(m, GTAVI_FX_R_CLEARED);
}

// Apply `hash` when the slot is free or holds ours (a game effect is never replaced), then read
// the slot back: the setter writes -1 for a hash the game does not know.
static void gtavi_fx_apply(gtavi_worker_mem* m, uint32_t hash) {
  const int32_t idx = gtavi_fx_slot(m);
  if (m->fx_hash && idx != m->fx_index) {
    gtavi_fx_lost(m, 0);
  }
  if (!m->fx_hash && idx != -1) {
    m->fx_foreign = 1;
    gtavi_fx_report(m, GTAVI_FX_R_BUSY);
    return;
  }
  GTAVI_CALL1(m, SET_TIMECYCLE_MODIFIER, GTAVI_PLAIN, hash);
  m->fx_calls++;
  if (GTAVI_NAT(m, SET_TIMECYCLE_MODIFIER_STRENGTH)) {
    GTAVI_CALL1(m, SET_TIMECYCLE_MODIFIER_STRENGTH, GTAVI_PLAIN, f32_bits(1.0f));
    m->fx_calls++;
  }
  const int32_t after = gtavi_fx_slot(m);
  m->fx_foreign = 0;
  if (after == -1) {
    m->fx_hash = 0;
    m->fx_index = -1;
    gtavi_fx_report(m, GTAVI_FX_R_NOT_FOUND);
    return;
  }
  m->fx_hash = hash;
  m->fx_index = after;
  gtavi_fx_report(m, GTAVI_FX_R_APPLIED);
}

// Services one request per tick, checks ownership every GTAVI_FX_PERIOD frames while applied and
// samples the slot at the same rate while the menu is open (row availability). release_all clears
// ours and drops any request.
GTAVI_SHARED void gtavi_worker_effects(gtavi_worker_mem* m) {
  if (!GTAVI_NAT(m, SET_TIMECYCLE_MODIFIER) || !GTAVI_NAT(m, CLEAR_TIMECYCLE_MODIFIER) ||
      !GTAVI_NAT(m, GET_TIMECYCLE_MODIFIER_INDEX)) {
    return;
  }
  if (m->release_all) {
    m->fx_pending = 0;
    // Unloading gets one attempt of its own, even after a manual clear was refused.
    if (m->tick_count == m->release_start_tick) {
      gtavi_fx_clear_ours(m);
    } else if (m->fx_hash && gtavi_fx_slot(m) != m->fx_index) {
      gtavi_fx_lost(m, 1);
    }
    return;
  }
  const int periodic = m->fx_frames++ % GTAVI_FX_PERIOD == 0;
  if (m->fx_pending) {
    m->fx_pending = 0;
    if (m->fx_request == GTAVI_FX_CLEAR) {
      gtavi_fx_clear_ours(m);
    } else if (m->fx_request) {
      gtavi_fx_apply(m, m->fx_request);
    }
    return;
  }
  if (periodic && (m->fx_hash || m->core.state.open)) {
    const int32_t idx = gtavi_fx_slot(m);
    if (m->fx_hash && idx != m->fx_index) {
      gtavi_fx_lost(m, 1);
    } else {
      m->fx_foreign = !m->fx_hash && idx != -1;
    }
  }
}
