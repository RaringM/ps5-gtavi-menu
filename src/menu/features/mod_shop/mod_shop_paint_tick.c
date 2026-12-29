// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) RaringM
// Worker unit, Vehicle > Mod Shop, paint: its turn in the worker's tick. It gives the one change a
// tick allows to a readback, a restore, the preview, a request or Remove Tracker, and drops or
// stops them on a cancel, Turn Off All and retirement. The changes are mod_shop_paint.c's, the
// preview's are mod_shop_paint_preview.c's.

#include "menu/core/worker_internal.h"

#include "generated/catalog_paint.h"
#include "menu/features/mod_shop/mod_shop.h"
#include "menu/features/mod_shop/mod_shop_pages_paint_palette.h"
#include "menu/features/people/people.h"
#include "menu/features/spawning/spawning.h"

// The palette page and the paint catalog bind weakly, as in mod_shop_paint.c.
#pragma weak gtavi_paint_finish_target
#pragma weak gtavi_paint_type_kinds

// The change in flight, one step: a readback poll, or the next zone of a restore. 1 = it ran.
static int gtavi_paint_step(gtavi_worker_mem* m) {
  if (m->paint_state == GTAVI_PAINT_VERIFY) {
    if (m->paint_pv_finish && gtavi_pv_change(m)) {
      uint64_t veh[2], ent = 0;
      int32_t why = gtavi_pv_bound_target(m, veh, &ent);
      uint32_t got = UINT32_MAX;
      if (why == GTAVI_PAINT_R_NONE) {
        why = gtavi_pv_finish_read(m, &got);
      }
      if (why != GTAVI_PAINT_R_NONE) {
        gtavi_pv_verify_gap(m, why);
      } else if (got == m->paint_expect) {
        gtavi_paint_verified(m);
      } else if (--m->paint_wait == 0) {
        gtavi_paint_report(m, GTAVI_PAINT_R_FAILED);
      }
      return 1;
    }
    // A reused handle can return the expected token on a different entity. Never accept it
    // as a receipt or clear a restore claim on its strength.
    const int pv = gtavi_pv_change(m);
    const uint64_t* veh = pv ? m->paint_pv_veh : m->paint_veh;
    const uint8_t* ent = m->entity_resolver ? gtavi_entity_ptr(m, veh) : 0;
    const int32_t identity = pv ? gtavi_pv_identity(m, ent) : GTAVI_PAINT_R_NONE;
    if (gtavi_pv_change(m) && identity == GTAVI_PAINT_R_NO_DATA) {
      const int back = m->paint_pv_reverting;
      gtavi_paint_report(m, back ? identity : GTAVI_PAINT_R_OTHER_VEHICLE);
      if (!back) {
        gtavi_pv_lost_colour(m);
      }
      return 1;
    }
    const int matches = pv ? identity == GTAVI_PAINT_R_NONE
                           : gtavi_paint_record_here(m, veh, (uint64_t)(uintptr_t)ent);
    if (!matches || (pv && (!m->veh_data_lookup_fn ||
                            !gtavi_game_lookup(m->veh_data_lookup_fn, m->paint_pv_id)))) {
      if (gtavi_pv_change(m)) {
        gtavi_pv_verify_gap(m, GTAVI_PAINT_R_READ_FAILED);
      } else {
        gtavi_paint_report(m, matches ? GTAVI_PAINT_R_READ_FAILED
                              : !ent  ? GTAVI_PAINT_R_NO_DATA
                                      : GTAVI_PAINT_R_OTHER_VEHICLE);
      }
      return 1;
    }
    // Poll the vehicle the change was made on (never whichever one the player is in now).
    const uint32_t got = gtavi_paint_read_part(m, veh, m->paint_verify_zone, m->paint_part);
    const int forward = gtavi_pv_change(m) && !m->paint_pv_reverting;
    if (forward && got == UINT32_MAX) {
      gtavi_pv_verify_gap(m, GTAVI_PAINT_R_READ_FAILED);
    } else if (forward && m->paint_pv_failed == m->paint_pv_sent) {
      if (got == m->paint_expect || --m->paint_wait == 0) {
        gtavi_paint_report(m, GTAVI_PAINT_R_READ_FAILED);
      }
    } else if (got == m->paint_expect) {
      gtavi_paint_verified(m);
    } else if (--m->paint_wait == 0) {
      // A colour that is on without its second coat is said as that, never as applied.
      int32_t result = GTAVI_PAINT_R_FAILED;
      if (m->paint_part == GTAVI_PAINT_PART_LAYER && (!pv || got == m->paint_pv_stuck_layer) &&
          m->paint_kind != GTAVI_PAINT_KIND_RESTORE && m->paint_kind != GTAVI_PAINT_KIND_RAW) {
        const uint32_t base = gtavi_paint_read(m, veh, m->paint_verify_zone);
        if (forward && base == UINT32_MAX) {
          result = GTAVI_PAINT_R_READ_FAILED;
        } else if (base == (pv ? m->paint_pv_stuck : m->paint_cur[m->paint_verify_zone])) {
          result = GTAVI_PAINT_R_LAYER_FAILED;
        }
      }
      gtavi_paint_report(m, result);
    }
    return 1;
  }
  if (m->paint_restore_mask) {
    gtavi_paint_restore_step(m);
    return 1;
  }
  return 0;
}

static void gtavi_pv_retire(gtavi_worker_mem* m) {
  if (!m->release_all || m->paint_pv_state == GTAVI_PPV_IDLE) {
    return;
  }
  if (!m->paint_pv_retire_tick) {
    m->paint_pv_retire_tick = m->tick_count;
    m->paint_pv_retire_tsc = gtavi_tsc();
    m->paint_pv_retry_tick = m->tick_count - GTAVI_PPV_RETRY_TICKS;  // one prompt final retry
    return;
  }
  if (!gtavi_paint_settle_expired(m, m->paint_pv_retire_tick, m->paint_pv_retire_tsc)) {
    return;
  }
  if (gtavi_pv_change(m)) {
    m->paint_state = GTAVI_PAINT_IDLE;
    m->paint_wait = 0;
    gtavi_pv_restore_feedback(m);
  }
  const int dirty = m->paint_pv_dirty;
  gtavi_pv_end(m, dirty ? GTAVI_PPV_R_RETIRE_UNCONFIRMED : GTAVI_PPV_R_NONE);
  if (dirty) {
    gtavi_worker_toast(m, GTAVI_TOAST_WARN,
                       m->paint_pv_finish ? "Finish preview restoration could not be confirmed"
                                          : "Color preview restoration could not be confirmed");
  }
}

GTAVI_SHARED void gtavi_paint_cancel(gtavi_worker_mem* m, int32_t reason) {
  const int32_t req = m->paint_request;
  if (req) {
    if (req == GTAVI_PAINT_REQ_BODY_COLOUR || req == GTAVI_PAINT_REQ_BODY_FINISH ||
        req == GTAVI_PAINT_REQ_RIM_COLOUR || req == GTAVI_PAINT_REQ_RIM_FINISH) {
      m->paint_bundle_veh[0] = m->paint_bundle_veh[1] = m->paint_bundle_ent = 0;
    }
    m->paint_req_veh[0] = m->paint_req_veh[1] = m->paint_restore_req_ent = 0;
    m->paint_kind = req == GTAVI_PAINT_REQ_RESTORE ? GTAVI_PAINT_KIND_RESTORE
                    : req == GTAVI_PAINT_REQ_FINISH
                        ? (m->paint_req_zone == 3 ? GTAVI_PAINT_KIND_ACCENT_FINISH
                                                  : GTAVI_PAINT_KIND_FINISH + m->paint_req_zone)
                    : req == GTAVI_PAINT_REQ_RIM_FINISH ? GTAVI_PAINT_KIND_RIM_FINISH
                    : req == GTAVI_PAINT_REQ_RIM_COLOUR ? GTAVI_PAINT_KIND_RIM_COLOUR
                    : req == GTAVI_PAINT_REQ_BODY_FINISH ? GTAVI_PAINT_KIND_BODY_FINISH
                    : req == GTAVI_PAINT_REQ_BODY_COLOUR ? GTAVI_PAINT_KIND_BODY_COLOUR
                    : req == GTAVI_PAINT_REQ_RAW ? GTAVI_PAINT_KIND_RAW
                    : m->paint_req_zone == 3 ? GTAVI_PAINT_KIND_ACCENT_COLOUR
                                             : m->paint_req_zone;
  }
  m->paint_request = GTAVI_PAINT_REQ_NONE;
  gtavi_paint_report(m, reason);
}

static void gtavi_saved_paint_stop(gtavi_worker_mem* m) {
  m->paint_bundle_veh[0] = m->paint_veh[0];
  m->paint_bundle_veh[1] = m->paint_veh[1];
  m->paint_bundle_ent = m->paint_veh_ent;
  m->paint_bundle_id = m->paint_veh_id;
  m->paint_kind = GTAVI_PAINT_KIND_BUILD_ROLLBACK;
  m->paint_state = GTAVI_PAINT_IDLE;
  for (int32_t part = 0; part <= GTAVI_PAINT_PART_FINISH; ++part) {
    m->paint_bundle_before[0][part] = m->paint_saved_step.before[part];
  }
  gtavi_bundle_begin(m, m->paint_saved_step.seen, 0);
  m->paint_bundle_restore = GTAVI_PAINT_BUNDLE_REVERT;
  gtavi_bundle_tick(m, 1);
}

static void gtavi_paint_drop_changes(gtavi_worker_mem* m) {
  // Preview settlement still owns the preview's in-flight change.
  const int pv_running = gtavi_pv_change(m) && m->paint_state != GTAVI_PAINT_IDLE;
  if (m->paint_request == GTAVI_PAINT_REQ_PV_SET) {
    m->paint_request = GTAVI_PAINT_REQ_NONE;
    m->paint_req_veh[0] = m->paint_req_veh[1] = m->paint_restore_req_ent = 0;
    m->paint_pv_sent = -1;
  }
  if (!pv_running &&
      (m->paint_request || m->paint_restore_mask || m->paint_state != GTAVI_PAINT_IDLE)) {
    gtavi_paint_cancel(m, GTAVI_PAINT_R_CANCELLED);
  }
  if (m->tracker_request || m->tracker_state != GTAVI_PAINT_IDLE) {
    m->tracker_request = 0;  // a removed tracker is not put back (nothing is held)
    gtavi_tracker_report(m, GTAVI_PAINT_R_CANCELLED);
  }
}

GTAVI_SHARED gtavi_job_phase gtavi_paint_job_state(const gtavi_worker_mem* m) {
  if (m->paint_bundle_held || m->paint_restore_mask || m->paint_state != GTAVI_PAINT_IDLE ||
      m->tracker_state != GTAVI_PAINT_IDLE || m->paint_pv_state != GTAVI_PPV_IDLE) {
    return GTAVI_JOB_RUNNING;
  }
  return m->paint_request || m->tracker_request ? GTAVI_JOB_WAITING : GTAVI_JOB_IDLE;
}

GTAVI_SHARED void gtavi_paint_job_revert(gtavi_worker_mem* m) {
  gtavi_paint_preview_stop(m);
  if (!m->release_all) {
    m->paint_pv_keep = 0;
  }
}

GTAVI_SHARED void gtavi_paint_job_stop(gtavi_worker_mem* m) {
  if (!m->release_all && !m->paint_bundle_held &&
      !(m->paint_saved_step.active && m->paint_state == GTAVI_PAINT_VERIFY)) {
    gtavi_paint_drop_changes(m);
  }
}

// Whether a car is gone, not just missed. That takes all of: its place in the live pool is empty or
// another car's, its handle finds nothing and the game says it does not exist.
GTAVI_SHARED int gtavi_paint_car_gone(gtavi_worker_mem* m, const uint64_t veh[2], uint64_t ent,
                                      uint32_t id) {
  gtavi_veh_pool pool;
  if (!m->entity_resolver || !GTAVI_NAT(m, DOES_ENTITY_EXIST) || !gtavi_veh_pool_get(m, &pool) ||
      pool.cap > GTAVI_NP_POOL_CAP_MAX) {
    return 0;
  }
  const uint64_t offset = ent - (uint64_t)(uintptr_t)pool.entries;
  const uint32_t slot = (uint32_t)(offset / pool.stride);
  if (offset >= (uint64_t)pool.cap * pool.stride || offset % pool.stride ||
      (gtavi_veh_pool_occupied(&pool, slot) &&
       *(const uint32_t*)(uintptr_t)(ent + GTAVI_ENTITY_ID_OFFSET) == id)) {
    return 0;
  }
  return !gtavi_entity_addr(m, veh) && !gtavi_entity_exists(m, veh);
}

// With every recovery record taken, no saved build's paint goes on. A car that is gone needs no
// recovery, so its record makes room.
static void gtavi_paint_recovery_prune(gtavi_worker_mem* m) {
  if (gtavi_bundle_recovery_free(m) >= 0) {
    return;
  }
  for (int32_t i = 0; i < GTAVI_PAINT_RECOVERY_MAX; ++i) {
    gtavi_paint_recovery* r = &m->paint_recovery[i];
    if (gtavi_paint_car_gone(m, r->vehicle, r->entity, r->entity_id)) {
      r->entity = 0;
    }
  }
}

GTAVI_SHARED void gtavi_worker_paint(gtavi_worker_mem* m) {
  const int turn_off = gtavi_all_off_selects(m, GTAVI_RELEASE_STOP);
  gtavi_pv_retire(m);
  // Another change can own this tick. A pending rollback must still see a replacement.
  // The preview's own verification checks identity before accepting either token.
  if (m->paint_pv_state != GTAVI_PPV_IDLE && !m->paint_pv_finish && m->entity_resolver &&
      !(m->paint_state == GTAVI_PAINT_VERIFY && gtavi_pv_change(m)) &&
      gtavi_pv_identity(m, gtavi_entity_ptr(m, m->paint_pv_veh)) == GTAVI_PAINT_R_NO_DATA) {
    gtavi_pv_lost_colour(m);
  }
  if (m->spawn_paint_result == GTAVI_SPAWN_PAINT_POSTED &&
      (!gtavi_spawn_paint_current(m) || gtavi_spawn_busy(m) ||
       m->spawn_result != GTAVI_SPAWN_R_DONE ||
       !gtavi_spawn_option_entity(m, m->spawn_paint_veh))) {
    gtavi_paint_cancel(m, GTAVI_PAINT_R_CANCELLED);
  }
  if (m->vpb_active && m->vpb_posted &&
      (m->paint_request || m->paint_restore_mask || m->paint_state == GTAVI_PAINT_VERIFY)) {
    const int saved = m->paint_saved_step.active && m->paint_state == GTAVI_PAINT_VERIFY;
    if ((saved && gtavi_vparts_batch_stopping(m)) || !gtavi_vpb_here(m)) {
      if (saved) {
        gtavi_saved_paint_stop(m);
      } else if (m->vpb_origin == GTAVI_VPB_FROM_RANDOM_PAINT) {
        gtavi_paint_cancel(m, m->paint_request ? GTAVI_PAINT_R_CANCELLED
                                              : GTAVI_PAINT_R_UNCONFIRMED);
      } else {
        gtavi_paint_cancel(m, GTAVI_PAINT_R_OTHER_VEHICLE);
      }
      return;
    }
  }
  if (m->paint_bundle_held) {
    // The row and its opener need a current car even on the tick the bundle expires.
    if (!m->release_all && m->paint_kind == GTAVI_PAINT_KIND_RIM_FINISH) {
      gtavi_paint_context(m);
    }
    gtavi_bundle_tick(m, m->release_all || turn_off);
    return;
  }
  if (turn_off && !m->release_all && m->paint_request &&
      m->paint_request != GTAVI_PAINT_REQ_PV_SET && m->paint_request != GTAVI_PAINT_REQ_PV_BACK) {
    gtavi_paint_cancel(m, GTAVI_PAINT_R_CANCELLED);
  }
  if (m->release_all) {
    gtavi_paint_drop_changes(m);
    if (m->paint_pv_state != GTAVI_PPV_IDLE) {
      m->paint_pv_keep = 0;
      gtavi_paint_preview_stop(m);
      if (!gtavi_paint_step(m)) {
        (void)gtavi_pv_tick(m, -1, -1);
      }
    }
    return;
  }
  gtavi_paint_recovery_prune(m);
  gtavi_paint_context(m);
  gtavi_paint_rgb_tick(m);
  gtavi_paint_now_tick(m);
  // Observe page entry and browsing even while a previous change owns this tick's readback.
  int32_t finish_zone = -1, finish_index = -1;
  if (m->paint_pv_enabled && &gtavi_paint_finish_target && (uintptr_t)gtavi_paint_type_kinds) {
    finish_index = gtavi_paint_finish_target(&m->core.state, &finish_zone);
  }
  gtavi_pv_watch(m);
  if (m->tracker_state == GTAVI_PAINT_VERIFY) {
    gtavi_tracker_verify(m);
    return;
  }
  if (gtavi_paint_step(m) || gtavi_pv_tick(m, finish_index, finish_zone)) {
    return;
  }
  const int32_t req = m->paint_request;
  if (req == GTAVI_PAINT_REQ_NONE) {
    if (m->tracker_request) {
      m->tracker_request = 0;
      gtavi_tracker_service(m);  // the one change this frame
    }
    return;
  }
  m->paint_request = GTAVI_PAINT_REQ_NONE;
  gtavi_paint_service(m, req);
}
