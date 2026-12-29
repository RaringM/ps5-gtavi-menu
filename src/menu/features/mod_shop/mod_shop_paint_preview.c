// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) RaringM
// Worker unit, Vehicle > Mod Shop, paint: the picker's preview. It opens on the colour or finish
// under the cursor, shows it on the car, and keeps it or puts back what was there. Contracts in
// mod_shop.h (GTAVI_PPV_*).

#include "menu/core/worker_internal.h"

#include "menu/features/mod_shop/mod_shop.h"
#include "menu/features/mod_shop/mod_shop_pages_paint_palette.h"
#include "menu/features/spawning/spawning.h"

// The palette page: a host test may link the unit without it (then no preview opens).
#pragma weak gtavi_paint_picker_target
#pragma weak gtavi_paint_picker_zone

// --- Colour preview (mod_shop.h GTAVI_PPV_*) ---
// The picker's target is read each tick. The preview's changes and its return to the old colour are
// ordinary paint changes of kinds of their own: they take the same single place, are read back, and
// never show a notification.

GTAVI_SHARED GTAVI_OUTLINE void gtavi_pv_end(gtavi_worker_mem* m, int32_t result) {
  if (m->paint_pv_dirty) {
    m->paint_now_veh[0] = 0;  // a Current sample taken during the preview may hold its colour
    m->paint_now_veh[1] = 0;
  }
  m->paint_pv_state = GTAVI_PPV_IDLE;
  m->paint_pv_dirty = 0;
  m->paint_pv_keep = 0;
  m->paint_pv_sent = -1;
  m->paint_pv_reverting = 0;
  m->paint_pv_retire_tick = 0;
  m->paint_pv_retire_tsc = 0;
  m->paint_pv_result = result;
  m->paint_pv_result_tick = m->tick_count;
}

static void gtavi_pv_fail_colour(gtavi_worker_mem* m, int32_t r) {
  m->paint_req_zone = m->paint_pv_zone;
  m->paint_req_index = r == GTAVI_PAINT_R_OTHER_VEHICLE ? -1 : m->paint_pv_keep - 1;
  m->paint_pv_seen = m->paint_pv_failed = m->paint_req_index;
  m->paint_pv_rest = 0;
  m->paint_pv_keep = 0;
  m->paint_kind = m->paint_pv_zone;
  m->paint_result = r;
  m->paint_result_tick = m->tick_count;
  gtavi_worker_toast(m, GTAVI_TOAST_ERROR, "The paint was not applied");
}

GTAVI_SHARED void gtavi_pv_lost_colour(gtavi_worker_mem* m) {
  if (m->paint_pv_keep) {
    gtavi_pv_fail_colour(m, GTAVI_PAINT_R_OTHER_VEHICLE);
  }
  gtavi_pv_restore_record(m);
  m->paint_pv_latch = 1;
  gtavi_pv_end(m, GTAVI_PPV_R_NONE);
}

static void gtavi_pv_put_back(gtavi_worker_mem* m) {
  gtavi_pv_restore_record(m);
  gtavi_pv_end(m, GTAVI_PPV_R_PUT_BACK);
}

// A preview opens under the same checks as a first paint change, and reads what to put back from
// the car: the zone's colour and second coat now, not the menu's last request, which may not have
// taken. If it is refused or the car cannot be read, it is not tried again until the target goes.
GTAVI_SHARED int32_t gtavi_pv_open(gtavi_worker_mem* m, int32_t z, int finish) {
  uint64_t veh[2];
  uint64_t ent = 0;
  uint32_t tok = 0xffffffffu, layer = 0xffffffffu;
  const int target = gtavi_paint_target(m, veh, &ent) == GTAVI_PAINT_R_NONE;
  const int changed =
      target && (!gtavi_same_veh(veh, m->paint_ctx_veh) || ent != m->paint_ctx_ent ||
                 *(const uint32_t*)(uintptr_t)(ent + GTAVI_ENTITY_ID_OFFSET) != m->paint_ctx_id);
  if (target && !changed && gtavi_paint_car_generation(m) &&
      gtavi_pv_capture_model(m, (const uint8_t*)(uintptr_t)ent)) {
    tok = gtavi_paint_read(m, veh, z);
    layer = gtavi_paint_read_part(m, veh, z, GTAVI_PAINT_PART_LAYER);
    if (finish) {
      m->paint_pv_back_type = gtavi_paint_read_part(m, veh, z, GTAVI_PAINT_PART_FINISH);
    }
  }
  if (tok == UINT32_MAX || layer == UINT32_MAX || (finish && m->paint_pv_back_type == UINT32_MAX)) {
    m->paint_pv_latch = 1;
    m->paint_pv_result = GTAVI_PPV_R_REFUSED;
    m->paint_pv_result_tick = m->tick_count;
    return changed ? GTAVI_PAINT_R_OTHER_VEHICLE : GTAVI_PAINT_R_READ_FAILED;
  }
  gtavi_paint_select(m, veh, ent);
  m->paint_pv_state = GTAVI_PPV_ON;
  m->paint_pv_finish = finish;
  m->paint_pv_conflict = 0;
  m->paint_pv_zone = z;
  m->paint_pv_veh[0] = veh[0];
  m->paint_pv_veh[1] = veh[1];
  m->paint_pv_ent = ent;
  m->paint_pv_id = *(const uint32_t*)(uintptr_t)(ent + GTAVI_ENTITY_ID_OFFSET);
  m->paint_pv_stuck = m->paint_pv_back_tok = tok;
  m->paint_pv_stuck_layer = m->paint_pv_back_layer = layer;
  m->paint_pv_posted[GTAVI_PAINT_PART_COLOUR] = tok;
  m->paint_pv_posted[GTAVI_PAINT_PART_LAYER] = layer;
  m->paint_pv_back = gtavi_paint_palette_index(z, tok);
  const int mine = gtavi_pv_record_ours(m);
  m->paint_pv_snap_ours = mine ? m->paint_ours & (1u << z) : 0u;
  m->paint_pv_snap_cur = m->paint_cur[z];
  m->paint_pv_snap_layer = m->paint_cur_layer[z];
  m->paint_pv_shown = m->paint_pv_back;
  if (finish) {
    m->paint_pv_fitted_type = m->paint_pv_posted_type = m->paint_pv_back_type;
    m->paint_pv_back = gtavi_finish_index(z, m->paint_pv_back_type);
  }
  m->paint_pv_on = m->paint_pv_back;  // the colour on the car now is not sent again
  m->paint_pv_sent = -1;
  m->paint_pv_seen = -1;
  m->paint_pv_failed = -1;
  m->paint_pv_rest = 0;
  m->paint_pv_dirty = 0;
  m->paint_pv_keep = 0;  // paint_pv_result stays the last end's, for the rows' feedback
  m->paint_pv_opens++;
  return GTAVI_PAINT_R_NONE;
}

// The last ordinary change (its kind, zone and index), given back once a preview change has
// reported: the rows' last result and applied colour stay the player's.
static void gtavi_pv_hold_kind(gtavi_worker_mem* m) {
  if (!gtavi_pv_change(m)) {
    m->paint_pv_prev_kind = m->paint_kind;
    m->paint_pv_prev_req[0] = m->paint_req_zone;
    m->paint_pv_prev_req[1] = m->paint_req_index;
  }
}

static void gtavi_pv_send(gtavi_worker_mem* m, int32_t index) {
  gtavi_pv_hold_kind(m);
  m->paint_req_zone = m->paint_pv_zone;
  m->paint_req_index = index;
  m->paint_req_veh[0] = m->paint_pv_veh[0];  // never on another car
  m->paint_req_veh[1] = m->paint_pv_veh[1];
  m->paint_restore_req_ent = m->paint_pv_ent;
  m->paint_req_id = m->paint_pv_id;
  m->paint_request = GTAVI_PAINT_REQ_PV_SET;
  m->paint_pv_sent = index;
  m->paint_pv_sets++;
}

// Cross kept the colour: the player's paint change, with that change's own result and words.
static void gtavi_pv_kept(gtavi_worker_mem* m, int32_t r) {
  const int32_t z = m->paint_pv_zone;
  m->paint_req_zone = z;
  m->paint_req_index = m->paint_pv_keep - 1;
  if (m->paint_pv_finish) {
    if (m->paint_pv_fitted_type != m->paint_pv_back_type) {
      gtavi_pv_commit_finish(m, z, m->paint_pv_fitted_type);
      gtavi_paint_player_choice(m, gtavi_paint_finish_bit(z));
    }
    m->paint_kind = GTAVI_PAINT_KIND_FINISH + z;
    m->paint_result = r;
    m->paint_result_tick = m->tick_count;
    gtavi_paint_zone_receipt(m, m->paint_pv_veh, m->paint_pv_ent, m->paint_pv_id);
    m->paint_pv_keeps++;
    m->paint_pv_wait_move = 1;
    gtavi_pv_end(m, GTAVI_PPV_R_KEPT);
    gtavi_worker_toast(m, GTAVI_TOAST_SUCCESS, "Finish applied");
    return;
  }
  m->paint_kind = z;
  m->paint_result = r;
  m->paint_result_tick = m->tick_count;
  gtavi_paint_zone_receipt(m, m->paint_pv_veh, m->paint_pv_ent, m->paint_pv_id);
  if (m->paint_pv_stuck != m->paint_pv_back_tok ||
      m->paint_pv_stuck_layer != m->paint_pv_back_layer) {
    gtavi_pv_commit_colour(m, z);
    if (r == GTAVI_PAINT_R_DONE) {
      gtavi_paint_player_choice(m, gtavi_paint_colour_bit(z));
    }
  } else {
    // Choosing the opening pair also releases a temporary claim from a failed rollback.
    gtavi_pv_restore_record(m);
  }
  m->paint_pv_keeps++;
  gtavi_pv_end(m, GTAVI_PPV_R_KEPT);
  if (r == GTAVI_PAINT_R_LAYER_FAILED) {
    m->paint_layer_failures++;
    gtavi_worker_toast(m, GTAVI_TOAST_WARN, "Color set, second coat not applied");
  } else {
    gtavi_worker_toast(m, GTAVI_TOAST_SUCCESS, "Paint applied");
  }
}

// A failed revert can include a lost lookup. Keep the last confirmed preview pair;
// only retry after a fresh read still attributes each item to the preview or its revert.
static void gtavi_pv_unresolved(gtavi_worker_mem* m) {
  const int32_t z = m->paint_pv_zone;
  const int first = m->paint_pv_state != GTAVI_PPV_UNRESOLVED;
  if (first && !m->paint_pv_finish && !m->paint_pv_snap_ours && gtavi_pv_record_ours(m)) {
    gtavi_pv_commit_colour(m, z);
  }
  m->paint_pv_state = GTAVI_PPV_UNRESOLVED;
  m->paint_pv_reverting = 0;
  m->paint_pv_retry_tick = m->tick_count;
  m->paint_pv_result = GTAVI_PPV_R_STILL_ON;
  m->paint_pv_result_tick = m->tick_count;
  if (first) {
    m->paint_pv_still_on++;
    gtavi_worker_toast(m, GTAVI_TOAST_WARN,
                       m->paint_pv_finish ? "Finish preview restoration could not be confirmed"
                                          : "The previewed color may still be on the car");
  }
}

GTAVI_SHARED void gtavi_pv_restore_feedback(gtavi_worker_mem* m) {
  m->paint_fin_index = 0;
  m->paint_kind = m->paint_pv_prev_kind;
  m->paint_req_zone = m->paint_pv_prev_req[0];
  m->paint_req_index = m->paint_pv_prev_req[1];
}

GTAVI_SHARED void gtavi_pv_displaced(gtavi_worker_mem* m) {
  if (gtavi_pv_record_ours(m)) {
    m->paint_ours &= ~(1u << m->paint_pv_zone);
    m->vp_lv_owed &= ~(1u << m->paint_pv_zone);
    m->paint_outside++;
  }
  if (m->paint_pv_reverting) {
    m->paint_state = GTAVI_PAINT_IDLE;
    m->paint_wait = 0;
    gtavi_pv_restore_feedback(m);
  }
  gtavi_pv_end(m, GTAVI_PPV_R_NONE);
}

GTAVI_SHARED void gtavi_pv_report(gtavi_worker_mem* m, int32_t r) {
  const int back = m->paint_kind >= GTAVI_PAINT_KIND_PV_BACK;
  gtavi_pv_restore_feedback(m);
  if (m->paint_pv_finish && r != GTAVI_PAINT_R_DONE) {
    m->paint_pv_keep = 0;
    m->paint_pv_sent = -1;
    m->paint_pv_on = -1;
    m->paint_pv_latch = 1;
    if (!m->paint_pv_dirty || (back && r == GTAVI_PAINT_R_NO_DATA)) {
      gtavi_pv_end(m, GTAVI_PPV_R_REFUSED);
      gtavi_worker_toast(m, GTAVI_TOAST_WARN, "The paint was not applied");
    } else {
      gtavi_pv_unresolved(m);
    }
    return;
  }
  if (back) {
    if (r == GTAVI_PAINT_R_DONE) {
      gtavi_pv_put_back(m);
    } else if (r == GTAVI_PAINT_R_NO_DATA || r == GTAVI_PAINT_R_NO_VEHICLE) {
      gtavi_pv_lost_colour(m);
    } else {
      gtavi_pv_unresolved(m);
    }
    return;
  }
  const int32_t sent = m->paint_pv_sent;
  m->paint_pv_sent = -1;
  m->paint_pv_on = r == GTAVI_PAINT_R_DONE ? sent : -1;  // colour and second coat both read back
  m->paint_pv_failed = r == GTAVI_PAINT_R_DONE ? -1 : sent;
  // A readable refusal can be followed by another choice. A lost target or reading
  // invalidates the queued press too, including the second check of either token.
  const int settled =
      r == GTAVI_PAINT_R_DONE || r == GTAVI_PAINT_R_FAILED || r == GTAVI_PAINT_R_LAYER_FAILED;
  if (m->paint_pv_keep && (!settled || m->paint_pv_keep - 1 == sent)) {
    if (r == GTAVI_PAINT_R_DONE || r == GTAVI_PAINT_R_LAYER_FAILED) {
      gtavi_pv_kept(m, r);  // what the ordinary path says for it
    } else {
      gtavi_pv_fail_colour(m, r);
    }
  }
}

GTAVI_SHARED void gtavi_pv_superseded(gtavi_worker_mem* m, int32_t r) {
  if (m->paint_pv_finish) {
    if (r == GTAVI_PAINT_R_DONE && m->paint_kind == GTAVI_PAINT_KIND_FINISH + m->paint_pv_zone &&
        gtavi_pv_record_ours(m)) {
      gtavi_pv_end(m, GTAVI_PPV_R_NONE);
    }
    return;
  }
  if ((r == GTAVI_PAINT_R_DONE || r == GTAVI_PAINT_R_LAYER_FAILED) &&
      m->paint_kind == m->paint_pv_zone && gtavi_pv_record_ours(m)) {
    gtavi_pv_end(m, GTAVI_PPV_R_NONE);
  }
}

// The revert: the two tokens read at open go back on as a colour change (its second-coat step puts
// the coat back), on the bound car, driverless; already back reads as done.
GTAVI_SHARED void gtavi_pv_back_service(gtavi_worker_mem* m) {
  const int32_t z = m->paint_pv_zone;
  m->paint_kind = GTAVI_PAINT_KIND_PV_BACK + z;
  m->paint_pv_reverting = 1;
  m->paint_pv_reverts++;
  uint64_t veh[2];
  uint64_t ent = 0;
  const int32_t why = gtavi_paint_target(m, veh, &ent);
  if (why != GTAVI_PAINT_R_NONE) {
    gtavi_paint_report(m, why);
    return;
  }
  if (m->paint_pv_finish) {
    uint32_t fitted;
    const int32_t r = gtavi_pv_finish_read(m, &fitted);
    if (r != GTAVI_PAINT_R_NONE || fitted == m->paint_pv_back_type || m->paint_pv_conflict) {
      gtavi_paint_report(m, r != GTAVI_PAINT_R_NONE           ? r
                            : fitted == m->paint_pv_back_type ? GTAVI_PAINT_R_DONE
                                                              : GTAVI_PAINT_R_FAILED);
      return;
    }
    m->paint_pv_fitted_type = fitted;
    gtavi_paint_put(m, veh, z, GTAVI_PAINT_PART_FINISH, m->paint_pv_back_type, fitted);
    return;
  }
  const uint32_t tok = m->paint_pv_back_tok;
  const uint32_t fitted = gtavi_paint_read(m, veh, z);
  const uint32_t coat = gtavi_paint_read_part(m, veh, z, GTAVI_PAINT_PART_LAYER);
  if (fitted == UINT32_MAX || coat == UINT32_MAX) {
    gtavi_paint_report(m, GTAVI_PAINT_R_READ_FAILED);
    return;
  }
  if (gtavi_pv_changed(m, fitted, coat, 1)) {
    gtavi_pv_displaced(m);
    return;
  }
  if (fitted == tok && coat == m->paint_pv_back_layer) {
    gtavi_paint_report(m, GTAVI_PAINT_R_DONE);
    return;
  }
  m->paint_pv_stuck = fitted;
  m->paint_pv_stuck_layer = coat;
  gtavi_paint_put(m, veh, z, GTAVI_PAINT_PART_COLOUR, tok, tok ? 0u : fitted);
}

static void gtavi_pv_revert(gtavi_worker_mem* m) {
  gtavi_pv_hold_kind(m);
  m->paint_pv_state = GTAVI_PPV_REVERT;
  gtavi_paint_service(m, GTAVI_PAINT_REQ_PV_BACK);
}

// UNRESOLVED, every GTAVI_PPV_RETRY_TICKS with the one change free: a car that is gone ends it, a
// matching readback resolves it, else the revert runs again. 1 = it made the frame's change.
static int gtavi_pv_retry(gtavi_worker_mem* m, int running) {
  if (running || m->tick_count - m->paint_pv_retry_tick < GTAVI_PPV_RETRY_TICKS) {
    return 0;
  }
  m->paint_pv_retry_tick = m->tick_count;
  if (m->paint_pv_finish) {
    gtavi_pv_hold_kind(m);
    gtavi_paint_service(m, GTAVI_PAINT_REQ_PV_BACK);
    return 1;
  }
  uint64_t veh[2];
  uint64_t ent = 0;
  const int32_t why = gtavi_pv_bound_target(m, veh, &ent);
  if (why == GTAVI_PAINT_R_NO_DATA) {
    gtavi_pv_lost_colour(m);
    return 0;
  }
  if (why == GTAVI_PAINT_R_NONE) {
    const int32_t z = m->paint_pv_zone;
    const uint32_t tok = gtavi_paint_read(m, veh, z);
    const uint32_t layer = gtavi_paint_read_part(m, veh, z, GTAVI_PAINT_PART_LAYER);
    if (tok == m->paint_pv_back_tok && layer == m->paint_pv_back_layer) {
      gtavi_pv_put_back(m);
      return 0;
    }
    if (tok == 0xffffffffu || layer == 0xffffffffu) {
      return 0;  // unread: the next retry reads again
    }
    if (gtavi_pv_changed(m, tok, layer, 1)) {
      gtavi_pv_displaced(m);
      return 0;
    }
  } else {
    return 0;
  }
  gtavi_pv_hold_kind(m);
  gtavi_paint_service(m, GTAVI_PAINT_REQ_PV_BACK);  // still UNRESOLVED while it runs
  return 1;
}

// Cross can reuse a preview without writing, but not without a fresh receipt.
static int gtavi_pv_still_fitted(gtavi_worker_mem* m) {
  uint64_t veh[2], ent = 0;
  if (gtavi_paint_target(m, veh, &ent) != GTAVI_PAINT_R_NONE ||
      !gtavi_same_veh(veh, m->paint_pv_veh) ||
      gtavi_pv_identity(m, (const uint8_t*)(uintptr_t)ent) != GTAVI_PAINT_R_NONE) {
    return 0;
  }
  const int32_t z = m->paint_pv_zone;
  if (m->paint_pv_finish) {
    uint32_t fitted;
    return gtavi_pv_finish_read(m, &fitted) == GTAVI_PAINT_R_NONE &&
           fitted == m->paint_pv_fitted_type;
  }
  return gtavi_paint_read(m, veh, z) == m->paint_pv_stuck &&
         gtavi_paint_read_part(m, veh, z, GTAVI_PAINT_PART_LAYER) == m->paint_pv_stuck_layer;
}

// A change being checked has the tick to itself, and meanwhile the colour list can be left and
// opened again. The preview of the earlier visit is over all the same: its change is checked to the
// end, then the colours from its opening go back. A finish needs no such look, because its target
// asks for a move after each opening.
GTAVI_SHARED void gtavi_pv_watch(gtavi_worker_mem* m) {
  if (m->paint_pv_state == GTAVI_PPV_ON && !m->paint_pv_finish &&
      m->paint_state == GTAVI_PAINT_VERIFY && &gtavi_paint_picker_zone &&
      gtavi_paint_picker_zone(&m->core.state) != m->paint_pv_zone) {
    m->paint_pv_state = GTAVI_PPV_ENDING;  // a kept colour survives the exit
  }
}

// One tick of the preview: follow the target, send a rested one, end, revert, retry. Its changes
// wait for the one change to be free; ending waits for a change of its own in flight.
GTAVI_SHARED int gtavi_pv_tick(gtavi_worker_mem* m, int32_t finish_index, int32_t finish_zone) {
  if (!m->paint_pv_enabled) {
    return 0;
  }
  int32_t z = -1;
  int32_t t = m->release_all || !&gtavi_paint_picker_target
                  ? -1
                  : gtavi_paint_picker_target(&m->core.state, &z);
  int finish = 0;
  const int waiting = t < 0 && z >= 0;
  // Spawn Colour posts the same SET, but its worker owns the result even inside a picker.
  const int press = m->paint_request && m->spawn_paint_result != GTAVI_SPAWN_PAINT_POSTED;
  if (press && m->paint_pv_state == GTAVI_PPV_IDLE) {
    if (finish_zone >= 0) {
      gtavi_pv_take_pick(m, finish_zone, 1);
    } else if (&gtavi_paint_picker_zone) {
      gtavi_pv_take_pick(m, gtavi_paint_picker_zone(&m->core.state), 0);
    }
  } else if (press && m->paint_pv_state == GTAVI_PPV_UNRESOLVED) {
    gtavi_pv_take_colour(m);
  }
  if (t < 0 && !waiting && finish_index >= 0) {
    t = finish_index;
    z = finish_zone;
    finish = 1;
  }
  m->paint_pv_want = t;
  // The way back waits only for a change that runs. An unconfirmed respray recorded for the car the
  // player is in now keeps a preview from starting, but it can stay on record for ever.
  const int running = gtavi_paint_running(m) || m->vpb_active;
  const int gate = running || gtavi_paint_busy(m);
  if (t < 0 && !waiting) {
    m->paint_pv_latch = 0;
  }
  switch (m->paint_pv_state) {
    case GTAVI_PPV_IDLE:
      if (m->paint_pv_wait_move) {
        if (finish && z == m->paint_pv_zone && t == m->paint_pv_on) {
          return 0;
        }
        m->paint_pv_wait_move = 0;
      }
      // A proposal may move while Current is unread. Wait before opening, without
      // treating a sample invalidation as leaving the picker and clearing a refusal.
      if (t >= 0 && !m->paint_pv_latch && !gate && (finish || gtavi_paint_current_sampled(m, z))) {
        gtavi_pv_open(m, z, finish);
      }
      return 0;
    case GTAVI_PPV_UNRESOLVED:
      return gtavi_pv_retry(m, running);
    case GTAVI_PPV_ON: {
      const int away =
          !gtavi_same_veh(m->cur_veh, m->paint_pv_veh) ||
          (gtavi_same_veh(m->paint_ctx_veh, m->paint_pv_veh) &&
           (!m->paint_ctx_driver || (m->paint_ctx_ent && (m->paint_ctx_ent != m->paint_pv_ent ||
                                                          m->paint_ctx_id != m->paint_pv_id))));
      if (t < 0 || z != m->paint_pv_zone || away || finish != m->paint_pv_finish) {
        // A finish target already requires browsing on the newly sampled car.
        const int browsed_other = finish && gtavi_paint_car_generation(m) && m->paint_ctx_driver &&
                                  !gtavi_paint_preview_here(m);
        if (away && t >= 0 && !browsed_other) {
          m->paint_pv_latch = 1;
        }
        m->paint_pv_state = GTAVI_PPV_ENDING;  // a kept colour survives the exit
        break;
      }
      if (t != m->paint_pv_seen) {
        m->paint_pv_seen = t;
        m->paint_pv_rest = 0;
        m->paint_pv_failed = -1;  // the highlight moved: a colour that failed may be tried again
      } else if (m->paint_pv_rest < GTAVI_PPV_REST_TICKS) {
        m->paint_pv_rest++;
      }
      if (m->paint_pv_keep) {
        break;  // Cross's colour: finished below like an ending's
      }
      const int32_t want = m->paint_pv_rest >= GTAVI_PPV_REST_TICKS ? t : -1;
      if (finish && want >= 0 && !gtavi_pv_finish_allowed(m, want)) {
        if (m->paint_pv_dirty) {
          m->paint_pv_state = GTAVI_PPV_ENDING;
          break;
        }
        return 0;
      }
      if (want >= 0 && want != m->paint_pv_on && want != m->paint_pv_failed &&
          m->paint_pv_sent < 0 && !gate) {
        gtavi_pv_send(m, want);  // serviced below, this tick
      } else if (finish && m->paint_pv_dirty && m->paint_pv_sent < 0 && !gate &&
                 m->tick_count % GTAVI_PAINT_NOW_AGE_TICKS == 0 && !gtavi_pv_still_fitted(m)) {
        m->paint_pv_latch = 1;
        // The driver check can see a switch before cur_veh does. Try the bound car now;
        // only a failed rollback should enter the long retry interval.
        m->paint_pv_state = GTAVI_PPV_ENDING;
        break;
      }
      return 0;
    }
    case GTAVI_PPV_ENDING:
      break;
    default:
      return 0;  // REVERT: its change reports
  }
  // ON with a kept colour, or ENDING: the change in flight first, then the kept colour, else the
  // revert.
  if (m->paint_pv_sent >= 0 || running) {
    return 0;
  }
  const int32_t keep = m->paint_pv_keep - 1;
  if (keep >= 0) {
    if (m->paint_pv_on == keep) {
      if (gtavi_pv_still_fitted(m)) {
        if (!m->paint_pv_finish) {
          gtavi_paint_used(m, m->paint_pv_zone, keep);
        }
        gtavi_pv_kept(m, GTAVI_PAINT_R_DONE);
      } else {
        m->paint_pv_keep = 0;
        m->paint_pv_latch = 1;
        m->paint_pv_state = GTAVI_PPV_ENDING;
        gtavi_worker_toast(m, GTAVI_TOAST_ERROR, "The paint was not applied");
      }
    } else {
      gtavi_pv_send(m, keep);
    }
    return 0;
  }
  if (m->paint_pv_state != GTAVI_PPV_ENDING) {
    return 0;
  }
  if (!m->paint_pv_dirty) {
    gtavi_pv_end(m, GTAVI_PPV_R_NONE);  // nothing of the preview went on the car
    return 0;
  }
  gtavi_pv_revert(m);
  return 1;
}

// A missing read invalidates Keep. Keep polling the outstanding write even during retirement:
// the old baseline can still be visible until a delayed install lands.
GTAVI_SHARED void gtavi_pv_verify_gap(gtavi_worker_mem* m, int32_t why) {
  if (!m->paint_pv_reverting) {
    if (m->paint_pv_finish) {
      gtavi_pv_interrupt_finish(m, why);
    } else {
      // Retain the pressed index until the failure can be reported on the correct row.
      m->paint_pv_failed = m->paint_pv_sent;
    }
  }
  if (--m->paint_wait == 0) {
    gtavi_paint_report(m, why);
  }
}
