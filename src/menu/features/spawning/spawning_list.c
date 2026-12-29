// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) RaringM
// Spawn admission, tracked vehicle membership and saved-build spawn feedback.
// Keep external definitions ahead of their callers in worker_blob.c: with -fno-plt an earlier
// reference can turn each direct call into a GOT lookup.

#include "menu/core/worker_internal.h"
#include "menu/features/mod_shop/mod_shop.h"
#include "menu/features/spawning/spawning.h"

static uint32_t s_previous_tick;
static int s_previous_result;

GTAVI_SHARED void gtavi_previous_report(const gtavi_worker_mem* m, int state) {
  s_previous_tick = m->tick_count;
  s_previous_result = state;
}

int gtavi_spawn_previous_state(const void* user) {
  const gtavi_worker_mem* m = user;
  if (m && m->spawn_retire_batch && m->del_wait) {
    return m->del_active < 0 ? GTAVI_PREV_DRAINING : GTAVI_PREV_SENT;
  }
  if (m && m->spawn_retire_mask) {
    return GTAVI_PREV_QUEUED;
  }
  return m && gtavi_recent(m, s_previous_tick) ? s_previous_result : GTAVI_PREV_NONE;
}

GTAVI_SHARED void gtavi_previous_cancel(gtavi_worker_mem* m) {
  if (m->spawn_retire_mask) {
    m->spawn_retire_mask = 0;
    gtavi_previous_report(m, GTAVI_PREV_CANCELLED);
  }
  if (m->spawn_retire_batch) {
    // Latch across Off then On. Drain the admitted call, never its fallback or another car.
    m->del_active = -1;
  }
}

// Only report completed attempts. Cancelling the remaining marks cannot recall a sent delete.
GTAVI_SHARED void gtavi_previous_finish(gtavi_worker_mem* m) {
  const uint32_t done = m->del_n_deleted, failed = m->del_n_failed;
  m->spawn_retire_batch = 0;
  m->spawn_retired += done;
  m->spawn_retire_failed += failed;
  if (failed) {
    gtavi_previous_report(m, done ? GTAVI_PREV_PARTIAL : GTAVI_PREV_FAILED);
    gtavi_worker_toast(m, GTAVI_TOAST_ERROR,
                       done ? "Some deleted; other deletes not confirmed"
                            : "Previous spawn deletion not confirmed.");
  } else if (done) {
    gtavi_previous_report(m, GTAVI_PREV_DELETED);
    gtavi_worker_toast(m, GTAVI_TOAST_SUCCESS,
                       done > 1            ? "Previous spawns deleted"
                       : m->del_active < 0 ? "Sent delete confirmed"
                                           : "Previous spawn deleted");
  } else {
    gtavi_previous_report(m, GTAVI_PREV_GONE);
  }
}

GTAVI_SHARED int gtavi_spawned_used(const gtavi_spawned_veh* e) {
  return e->handle[0] || e->handle[1];
}

// A tracked vehicle's pool entry, re-validated now: the pool layout, the slot occupied, the id
// recorded at the find (a reused slot carries another), a vehicle of the same model, and its handle
// resolving to that very entry. NULL = never touch it.
GTAVI_SHARED uint8_t* gtavi_spawn_entity(gtavi_worker_mem* m, const gtavi_spawned_veh* e) {
  gtavi_veh_pool pool;
  if (!m->entity_resolver || !gtavi_veh_pool_get(m, &pool) || e->slot >= pool.cap ||
      !gtavi_veh_pool_occupied(&pool, e->slot)) {
    return 0;
  }
  uint8_t* ent = (uint8_t*)(uintptr_t)gtavi_veh_pool_entity(&pool, e->slot);
  if (*(const uint32_t*)(ent + GTAVI_ENTITY_ID_OFFSET) != e->id ||
      ent[GTAVI_ENTITY_TYPE_OFFSET] != GTAVI_ENTITY_TYPE_VEHICLE ||
      gtavi_entity_model_raw(ent) != e->model) {
    return 0;
  }
  const uint8_t* resolved = gtavi_entity_ptr(m, e->handle);
  return resolved == ent ? ent : 0;
}

GTAVI_SHARED int32_t gtavi_spawn_enabled(const void* user) {
  return ((const gtavi_worker_mem*)user)->spawn_enabled;
}
GTAVI_SHARED uint32_t gtavi_spawn_tracked(const void* user) {
  return ((const gtavi_worker_mem*)user)->spawn_tracked;
}
GTAVI_SHARED int32_t gtavi_spawn_seat(const void* user) {
  return ((const gtavi_worker_mem*)user)->spawn_seat;
}

const char* gtavi_need_spawned_vehicle(void* user) {
  const gtavi_worker_mem* m = (const gtavi_worker_mem*)user;
  if (!m || !m->spawn_enabled) {
    return "Not in this build";
  }
  if (!m->spawn_tracked) {
    return "No vehicle spawned";
  }
  if (!m->played_identity.coherent || gtavi_player_ped_ptr(m) != m->played_identity.observed.ped) {
    return "No player";
  }
  for (int32_t i = 0; i < GTAVI_SPAWN_LIST_MAX; ++i) {
    const gtavi_spawned_veh* e = &m->spawn_list[i];
    if (gtavi_spawned_used(e) && !(m->cur_veh_known && gtavi_same_veh(m->cur_veh, e->handle))) {
      return 0;  // one the player is not in
    }
  }
  return "Get out of it first";
}

// The same address and both handle cells can survive a change of packed entity id.
GTAVI_SHARED int gtavi_spawn_owner(const gtavi_worker_mem* m, uint64_t generation, uint32_t id) {
  const gtavi_played_identity* p = &m->played_identity;
  return m->spawn_enabled && p->coherent && p->generation == generation &&
         gtavi_player_ped_ptr(m) == p->observed.ped &&
         *(const uint32_t*)(uintptr_t)(p->observed.ped + GTAVI_ENTITY_ID_OFFSET) == id;
}

GTAVI_SHARED int gtavi_spawn_option_owner(const gtavi_worker_mem* m) {
  return gtavi_spawn_owner(m, m->spawn_option_generation, m->spawn_player_id);
}

// The paint and tracker workers repeat this check through their final readback.
GTAVI_SHARED const uint8_t* gtavi_spawn_option_entity(gtavi_worker_mem* m, const uint64_t veh[2]) {
  if (!gtavi_spawn_option_owner(m) || !GTAVI_NAT(m, GET_ENTITY_MODEL) ||
      !GTAVI_NAT(m, DOES_ENTITY_EXIST)) {
    return 0;
  }
  const gtavi_spawned_veh* e = gtavi_spawn_record(m, veh);
  if (!e || e->slot != m->spawn_found_slot || e->id != m->spawn_found_id) {
    return 0;
  }
  const uint8_t* ent = gtavi_spawn_entity(m, e);
  return ent && gtavi_entity_exists(m, veh) &&
                 GTAVI_ECALL0(m, GET_ENTITY_MODEL, veh, GTAVI_PLAIN) == e->model
             ? ent
             : 0;
}

GTAVI_SHARED int gtavi_spawn_busy(const gtavi_worker_mem* m) {
  return m->spawn_state != GTAVI_SPAWN_IDLE || m->spawn_request;
}

const char* gtavi_spawn_unavailable(const gtavi_worker_mem* m) {
  if (!m || !m->spawn_enabled || !m->veh_create_fn || !m->entity_guid_fn) {
    return "Not in this build";
  }
  if (gtavi_spawn_busy(m)) {
    return "Another vehicle is spawning";
  }
  return 0;
}

const char* gtavi_spawn_entry_unavailable(const gtavi_worker_mem* m, uint32_t entry_id) {
  const char* why = gtavi_spawn_unavailable(m);
  if (why && m->spawn_enabled && gtavi_spawn_busy(m) && entry_id && entry_id == m->spawn_entry_id) {
    return 0;  // the pressed entry shows its own progress; its op blocks a repeat
  }
  return why;
}

int gtavi_spawn_vehicle_entry(gtavi_worker_mem* m, uint64_t model, int32_t metres,
                              uint32_t entry_id) {
  if (!m || !model || gtavi_spawn_unavailable(m)) {
    return 0;
  }
  if (m->spawn_paint_wait) {
    m->spawn_paint_wait = 0;
    gtavi_worker_toast(m, GTAVI_TOAST_INFO, "Previous spawn color skipped");
  }
  if (m->spawn_paint_result != GTAVI_SPAWN_PAINT_POSTED) {
    m->spawn_paint_result = GTAVI_SPAWN_PAINT_NONE;
  }
  // A new request replaces the option owner even if creation is subsequently refused.
  if (m->spawn_untrack_wait || m->tracker_req_veh[0] || m->tracker_req_veh[1]) {
    gtavi_spawn_untrack_end(m, GTAVI_SPAWN_PAINT_SKIPPED);
  }
  // The deletions still pending are the previous owner's: they do not pass to another character.
  if (m->spawn_option_generation && !gtavi_spawn_option_owner(m)) {
    gtavi_previous_cancel(m);
  }
  m->spawn_option_generation = m->played_identity.generation;
  const uint64_t ped = gtavi_player_ped_ptr(m);
  m->spawn_player_id = ped ? *(const uint32_t*)(uintptr_t)(ped + GTAVI_ENTITY_ID_OFFSET) : 0;
  m->spawn_paint_index = m->spawn_colour - 1;
  // Ahead (1-50 m) or behind (-1 to -30 m: a trailer behind the vehicle); 0 = the default.
  m->spawn_ahead_m = metres >= -30 && metres <= 50 ? metres : 0;
  m->spawn_bare_req = 0;  // a trailer hitch sets it after this call
  m->spawn_seatless_req = 0;
  m->spawn_for_build = 0;  // left set by a build's spawn refused at its start
  m->spawn_request = model;
  m->spawn_entry_id = entry_id;
  return 1;
}

int gtavi_spawn_vehicle_entry_unseated(gtavi_worker_mem* m, uint64_t model, int32_t metres,
                                       uint32_t entry_id) {
  if (!gtavi_spawn_vehicle_entry(m, model, metres, entry_id)) {
    return 0;
  }
  m->spawn_seatless_req = 1;
  return 1;
}

void gtavi_spawn_vehicle_at(gtavi_worker_mem* m, uint64_t model, int32_t metres) {
  (void)gtavi_spawn_vehicle_entry(m, model, metres, 0);
}

// Why a spawn ended, by GTAVI_SPAWN_R_* (the toast and the entry's FAILED reason).
GTAVI_SHARED const char* const k_spawn_why[] = {
    0,
    "Vehicle spawned",
    "Not in this build",
    "Another vehicle is spawning",
    "Could not read where you are",
    "That vehicle could not be loaded",
    "Spawn refused: the game is not ready for it",
    "The game refused the spawn",
    "The spawned vehicle was not found",
    "Stopped",
    "Delete spawned vehicles first",
    "Spawned; stopped the remaining options",
    "Spawned; try Enter Last Spawn when free",
    "Spawned; exit, then try Enter Last Spawn",
    "Spawned; driver not confirmed",
};
_Static_assert(sizeof(k_spawn_why) / sizeof(k_spawn_why[0]) == GTAVI_SPAWN_R_DRIVER_UNKNOWN + 1,
               "one reason per GTAVI_SPAWN_R_*");

GTAVI_SHARED const gtavi_spawned_veh* gtavi_spawn_record(const gtavi_worker_mem* m,
                                                         const uint64_t h[2]) {
  if (!m || !h || (!h[0] && !h[1])) {
    return 0;
  }
  for (int32_t i = 0; i < GTAVI_SPAWN_LIST_MAX; ++i) {
    if (gtavi_spawned_used(&m->spawn_list[i]) && gtavi_same_veh(m->spawn_list[i].handle, h)) {
      return &m->spawn_list[i];
    }
  }
  return 0;
}

int gtavi_spawn_is_ours(const gtavi_worker_mem* m, const uint64_t h[2]) {
  return gtavi_spawn_record(m, h) != 0;
}

// Recovery guidance outlives the 5 s warning toast (~30 s at 30 fps) so players can return to it.
#define GTAVI_BS_NOT_APPLIED_TICKS 900u

int gtavi_build_spawn_unapplied(const gtavi_worker_mem* m) {
  return m && m->bs_state == GTAVI_BS_IDLE && m->bs_result == GTAVI_BS_R_NOT_APPLIED &&
         gtavi_spawn_is_ours(m, m->bs_veh);
}

int gtavi_build_spawn_op(void* user, gtavi_op_state* out) {
  gtavi_worker_mem* m = (gtavi_worker_mem*)user;
  if (!m || !out) {
    return 0;
  }
  out->progress = -1;
  switch (m->bs_state) {
    case GTAVI_BS_SPAWN:
      out->status =
          m->spawn_state == GTAVI_SPAWN_IDLE ? GTAVI_STATUS_PENDING : GTAVI_STATUS_LOADING;
      out->text = "Spawning vehicle";
      return 0;
    case GTAVI_BS_STOP_SPAWN:
      out->status = GTAVI_STATUS_PENDING;
      out->text = "Stopping";
      return 0;
    case GTAVI_BS_WALK:
      out->status = GTAVI_STATUS_LOADING;
      out->text = (m->cur_veh_known && !gtavi_same_veh(m->cur_veh, m->bs_veh)) ||
                          (m->paint_ctx_frames && gtavi_same_veh(m->paint_ctx_veh, m->bs_veh) &&
                           !m->paint_ctx_driver)
                      ? "Spawned; waiting for driver's seat"
                      : "Reading parts";
      return 0;
    case GTAVI_BS_APPLY:
      gtavi_vparts_apply_op(m, out);
      return 1;
    default:
      break;
  }
  const int fresh = m->bs_result == GTAVI_BS_R_NOT_APPLIED
                        ? (m->bs_result_tick != 0 &&
                           m->tick_count - m->bs_result_tick < GTAVI_BS_NOT_APPLIED_TICKS)
                        : gtavi_recent(m, m->bs_result_tick);
  if (!m->bs_result || !fresh) {
    return 0;
  }
  switch (m->bs_result) {
    case GTAVI_BS_R_DONE:
      out->status = GTAVI_STATUS_DONE;
      out->text = "Spawned and applied";
      return 1;
    case GTAVI_BS_R_NOT_APPLIED:
      out->status = GTAVI_STATUS_PARTIAL;
      switch (m->bs_why) {
        case GTAVI_BS_W_NOT_IN_IT:
          if ((m->bs_veh[0] || m->bs_veh[1]) && m->cur_veh_known &&
              gtavi_same_veh(m->cur_veh, m->bs_veh)) {
            out->text = "Spawned; use Apply to This Vehicle from the driver's seat.";
          } else if (gtavi_same_veh(m->spawn_handle, m->bs_veh) &&
                     gtavi_spawn_is_ours(m, m->bs_veh)) {
            out->text = "Spawned, not seated. Use Enter Last Spawn, then Apply.";
          } else if (gtavi_spawn_is_ours(m, m->bs_veh)) {
            out->text = "Spawned, not seated. Get in that car on foot, then Apply.";
          } else {
            out->text = "Spawned car is gone; the build was not applied.";
          }
          break;
        case GTAVI_BS_W_UNREAD: {
          const int32_t fail =
              m->vp_state == GTAVI_VP_FAILED && gtavi_same_veh(m->vp_veh, m->bs_veh) ? m->vp_fail
                                                                                     : 0;
          out->text = fail == GTAVI_PAINT_R_NO_DATA
                          ? "Spawned; no parts data for this car. Try Apply if parts show."
                      : fail == GTAVI_VP_F_READ
                          ? "Spawned; couldn't read this car. Apply when its parts show."
                          : "Spawned; couldn't read its parts. Apply when its parts show.";
          break;
        }
        case GTAVI_BS_W_TIMEOUT:
          out->text = "Spawned; parts not read in time. Apply from the driver's seat.";
          break;
        default:
          out->text = "Spawned; the build was not applied";
          break;
      }
      break;
    case GTAVI_BS_R_SPAWNED_STOPPED:
      out->status = GTAVI_STATUS_PARTIAL;
      out->text = "Spawned; the build was not applied";
      break;
    case GTAVI_BS_R_PARTIAL:
      out->status = GTAVI_STATUS_PARTIAL;
      out->text = "Spawned; some parts were not applied";
      return 1;
    case GTAVI_BS_R_FAILED: {
      const int32_t r = m->bs_spawn_result;
      out->status = GTAVI_STATUS_FAILED;
      out->text =
          r > GTAVI_SPAWN_R_DONE && r < (int32_t)(sizeof(k_spawn_why) / sizeof(k_spawn_why[0]))
              ? k_spawn_why[r]
              : "Not spawned";
      break;
    }
    default:
      out->status = GTAVI_STATUS_CANCELLED;
      out->text = "Stopped";
      break;
  }
  return 0;
}

// The vehicle rule: a mission entity the menu did not spawn, while the player is in a mission
// inventory. The flag alone is no story scene: the game sets it on every car the player has driven
// and on cars our own operations claim. People keep the strict rule (the flag alone), since story
// characters stand in free roam as script entities.
GTAVI_SHARED int gtavi_veh_story_owned(gtavi_worker_mem* m, const uint64_t v[2]) {
  return gtavi_ret_bool(GTAVI_ECALL0(m, IS_ENTITY_A_MISSION_ENTITY, v, GTAVI_PLAIN)) &&
         !gtavi_spawn_is_ours(m, v) && gtavi_player_in_mission_inventory(m);
}
