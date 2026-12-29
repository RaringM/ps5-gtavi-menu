// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) RaringM
// The vehicle spawner (it finds its car by comparing the vehicle pool before and after), Spawn
// Options, the spawned-vehicle tracker and Delete Spawned Vehicles; the person creator behind Spawn
// Someone and Spawn a Lookalike. World > Objects is spawning_objects.c.

#include "menu/core/worker_internal.h"

#include "generated/catalog_paint.h"
#include "menu/features/mod_shop/mod_shop.h"
#include "menu/features/people/people.h"
#include "menu/features/spawning/spawning.h"
#include "menu/features/vehicle/vehicle.h"

// --- Vehicle spawner. ---

static const char* const k_spawn_color[] = {
    0,
    "Spawned; checking color",
    "Spawn color timed out; use Respray",
    "Spawn color applied",
    "Spawn color unconfirmed; check Respray",
    "Spawn color skipped",
    "Color set, second coat not applied",
    "Spawned; drive it soon for color",
};
_Static_assert(sizeof(k_spawn_color) / sizeof(k_spawn_color[0]) == GTAVI_SPAWN_PAINT_WAITING + 1,
               "one result per spawn color state");

static void gtavi_spawn_paint_end(gtavi_worker_mem* m, int32_t result) {
  m->spawn_paint_wait = 0;
  m->spawn_paint_result = result;
  if (m->release_all) {
    return;
  }
  if (m->spawn_result == GTAVI_SPAWN_R_DONE && !gtavi_spawn_busy(m)) {
    m->spawn_result_tick = m->tick_count;
  }
  const int kind = result == GTAVI_SPAWN_PAINT_APPLIED   ? GTAVI_TOAST_SUCCESS
                   : result == GTAVI_SPAWN_PAINT_SKIPPED ? GTAVI_TOAST_INFO
                                                         : GTAVI_TOAST_WARN;
  gtavi_worker_toast(m, kind, k_spawn_color[result]);
}

GTAVI_SHARED void gtavi_spawn_paint_reply(gtavi_worker_mem* m, int32_t result) {
  gtavi_spawn_paint_end(m, result == GTAVI_PAINT_R_DONE           ? GTAVI_SPAWN_PAINT_APPLIED
                           : result == GTAVI_PAINT_R_LAYER_FAILED ? GTAVI_SPAWN_PAINT_LAYER_FAILED
                                                                  : GTAVI_SPAWN_PAINT_UNCONFIRMED);
}

void gtavi_spawn_op(const gtavi_worker_mem* m, uint32_t entry_id, gtavi_op_state* out) {
  if (!m || !out || !entry_id || entry_id != m->spawn_entry_id) {
    return;
  }
  if (m->spawn_state == GTAVI_SPAWN_STREAM) {
    out->status = GTAVI_STATUS_LOADING;
    out->text = "Requesting the model";
    return;
  }
  if (m->spawn_state == GTAVI_SPAWN_CREATE || m->spawn_state == GTAVI_SPAWN_FIND) {
    out->status = GTAVI_STATUS_LOADING;
    out->text = "Creating";
    return;
  }
  if (m->spawn_state == GTAVI_SPAWN_FIND_STOPPED) {
    out->status = GTAVI_STATUS_PENDING;
    out->text = "Checking whether the vehicle spawned";
    return;
  }
  if (m->spawn_request) {
    out->status = GTAVI_STATUS_PENDING;
    return;
  }
  if (m->spawn_state == GTAVI_SPAWN_SEAT) {
    out->status = GTAVI_STATUS_PENDING;
    out->text = "Getting in";
    return;
  }
  const int32_t r = m->spawn_result;
  if (r == GTAVI_SPAWN_R_DONE &&
      (m->spawn_paint_wait || m->spawn_paint_result == GTAVI_SPAWN_PAINT_POSTED)) {
    // Creation succeeded. A waiting option must not lock out a new spawn.
    out->status = GTAVI_STATUS_WAITING;
    out->text = k_spawn_color[m->spawn_paint_result];
    return;
  }
  if (r == GTAVI_SPAWN_R_NONE || !gtavi_recent(m, m->spawn_result_tick)) {
    return;
  }
  if (r >= GTAVI_SPAWN_R_UNSEATED) {
    out->status = GTAVI_STATUS_PARTIAL;
    out->text = gtavi_spawn_option_owner(m) && gtavi_spawn_is_ours(m, m->spawn_handle)
                    ? k_spawn_why[r]
                    : k_spawn_why[GTAVI_SPAWN_R_DRIVER_UNKNOWN];
    return;
  }
  if (r == GTAVI_SPAWN_R_DONE && m->spawn_paint_result) {
    out->status = m->spawn_paint_result == GTAVI_SPAWN_PAINT_APPLIED ? GTAVI_STATUS_DONE
                                                                     : GTAVI_STATUS_PARTIAL;
    out->text = k_spawn_color[m->spawn_paint_result];
    return;
  }
  out->status = r == GTAVI_SPAWN_R_DONE      ? GTAVI_STATUS_DONE
                : r == GTAVI_SPAWN_R_STOPPED ? GTAVI_STATUS_CANCELLED
                : r == GTAVI_SPAWN_R_OPTIONS_STOPPED ? GTAVI_STATUS_PARTIAL
                                             : GTAVI_STATUS_FAILED;
  out->text = r > GTAVI_SPAWN_R_DONE && r < (int32_t)(sizeof(k_spawn_why) / sizeof(k_spawn_why[0]))
                  ? k_spawn_why[r]
                  : 0;
}

// --- Spawn Options: what is done to a vehicle once it is found. They are settings
// (GTAVI_PREFS_SPAWN_*) and only shape the next spawn. They are restored once before the first menu
// step, and all five are written to the settings on the tick after one changed.
const gtavi_setting_desc gtavi_spawn_settings[] = {
    GTAVI_SETTINGS_SPAWN,
    {0},
};

GTAVI_SHARED void gtavi_worker_spawn_prefs(gtavi_worker_mem* m) {
  if (!m->spawn_prefs_dirty) {
    return;
  }
  m->spawn_prefs_dirty = 0;
  (void)gtavi_settings_store(m, gtavi_spawn_settings);
}

// --- The spawned-vehicle list. ---

// One manual request per worker. It can wait behind Delete Previous, which has its own marks
// and shares the running counters, but must not replace the manual row's last count.
static struct {
  uint64_t generation;
  uint32_t player_id;
  uint32_t mask;
  uint32_t deleted;
} s_manual_delete;

static void gtavi_spawn_drop(gtavi_worker_mem* m, int32_t i) {
  gtavi_spawned_veh* e = &m->spawn_list[i];
  if (!gtavi_spawned_used(e)) {
    return;
  }
  e->handle[0] = 0;  // spawn_handle keeps the last spawn's handle (telemetry)
  e->handle[1] = 0;
  e->model = 0;
  e->slot = 0;
  e->id = 0;
  e->pop_field = 0;
  e->engine_tried = 0;
  if (!m->del_active && (m->spawn_retire_mask & (1u << i))) {
    gtavi_previous_report(m, GTAVI_PREV_GONE);
  }
  m->spawn_retire_mask &= ~(1u << i);  // a Delete Previous mark goes with the entry
  s_manual_delete.mask &= ~(1u << i);  // a later spawn can reuse this entry during the batch
  if (m->spawn_tracked) {
    m->spawn_tracked--;
  }
}

// Track a vehicle found by the pool diff. The spawn path checks for a free entry before creation.
static void gtavi_spawn_track(gtavi_worker_mem* m, const uint8_t* ent, uint32_t slot) {
  for (int32_t i = 0; i < GTAVI_SPAWN_LIST_MAX; ++i) {
    gtavi_spawned_veh* e = &m->spawn_list[i];
    if (gtavi_spawned_used(e)) {
      continue;
    }
    e->handle[0] = m->spawn_handle[0];
    e->handle[1] = m->spawn_handle[1];
    e->model = gtavi_entity_model_raw(ent);
    e->slot = slot;
    e->id = *(const uint32_t*)(ent + GTAVI_ENTITY_ID_OFFSET);
    e->pop_field = gtavi_entity_pop_field(ent);
    e->engine_tried = 0;
    m->spawn_tracked++;
    return;
  }
}

// Drop entries whose vehicle is gone: one plain DOES_ENTITY_EXIST every GTAVI_READINGS_PERIOD
// ticks, round robin, or every entry at once when `all`.
static void gtavi_spawn_prune(gtavi_worker_mem* m, int all) {
  if (!m->spawn_tracked || !GTAVI_NAT(m, DOES_ENTITY_EXIST)) {
    return;
  }
  if (all) {
    for (int32_t i = 0; i < GTAVI_SPAWN_LIST_MAX; ++i) {
      if (gtavi_spawned_used(&m->spawn_list[i]) &&
          !gtavi_entity_exists(m, m->spawn_list[i].handle)) {
        gtavi_spawn_drop(m, i);
      }
    }
    return;
  }
  if (m->tick_count % GTAVI_READINGS_PERIOD != 0) {
    return;
  }
  for (int32_t n = 0; n < GTAVI_SPAWN_LIST_MAX; ++n) {
    const int32_t i = (int32_t)(m->spawn_prune_next++ % GTAVI_SPAWN_LIST_MAX);
    if (gtavi_spawned_used(&m->spawn_list[i])) {
      if (!gtavi_entity_exists(m, m->spawn_list[i].handle)) {
        gtavi_spawn_drop(m, i);
      }
      return;
    }
  }
}

static void gtavi_spawn_report(gtavi_worker_mem* m, int32_t result) {
  m->spawn_result = result;
  m->spawn_result_tick = m->tick_count;
  // Toasts for the results that reach the game (the refusals before a request show on the entry).
  if (result == GTAVI_SPAWN_R_DONE ||
      (result >= GTAVI_SPAWN_R_MODEL && result <= GTAVI_SPAWN_R_NOT_FOUND)) {
    gtavi_worker_toast(
        m, result == GTAVI_SPAWN_R_DONE ? GTAVI_TOAST_SUCCESS : GTAVI_TOAST_ERROR,
        m->spawn_paint_wait ? k_spawn_color[GTAVI_SPAWN_PAINT_WAITING] : k_spawn_why[result]);
  } else if (result >= GTAVI_SPAWN_R_UNSEATED) {
    gtavi_worker_toast(m, GTAVI_TOAST_WARN, k_spawn_why[result]);
  } else if (!m->release_all &&
             (result == GTAVI_SPAWN_R_STOPPED || result == GTAVI_SPAWN_R_OPTIONS_STOPPED)) {
    gtavi_worker_toast(m, GTAVI_TOAST_INFO, k_spawn_why[result]);
  }
}

static void gtavi_spawn_finish(gtavi_worker_mem* m, int32_t result) {
  m->spawn_for_build = 0;
  m->spawn_bare = 0;
  m->spawn_seatless = 0;
  // The model is released at the find. A later seat readback must not release another job's model.
  if (m->spawn_state != GTAVI_SPAWN_SEAT) {
    gtavi_stream_release(m);
  }
  m->spawn_model = 0;
  m->spawn_state = result ? GTAVI_SPAWN_IDLE : GTAVI_SPAWN_SEAT;
  if (result) {
    gtavi_spawn_report(m, result);
  }
}

GTAVI_SHARED void gtavi_spawn_job_stop(gtavi_worker_mem* m) {
  if (m->release_all) {
    return;  // retirement finishes it in the spawning tick
  }
  const int options_waiting = m->spawn_paint_wait || m->spawn_untrack_wait;
  if (m->spawn_paint_wait) {
    m->spawn_paint_result = GTAVI_SPAWN_PAINT_SKIPPED;
  }
  m->spawn_paint_wait = 0;
  if (m->spawn_untrack_wait) gtavi_spawn_untrack_end(m, GTAVI_SPAWN_PAINT_SKIPPED);
  if (m->spawn_state == GTAVI_SPAWN_SEAT) {
    m->enter_request = 0;
    gtavi_spawn_finish(m, GTAVI_SPAWN_R_OPTIONS_STOPPED);
  } else if (m->spawn_state == GTAVI_SPAWN_FIND) {
    m->spawn_state = GTAVI_SPAWN_FIND_STOPPED;
  } else if (m->spawn_state == GTAVI_SPAWN_CREATE || m->spawn_state == GTAVI_SPAWN_STREAM) {
    m->spawn_state = GTAVI_SPAWN_STOP;
  } else if (m->spawn_request) {
    m->spawn_request = 0;
    m->spawn_bare_req = 0;
    m->spawn_seatless_req = 0;
    m->spawn_for_build = 0;
    gtavi_spawn_report(m, GTAVI_SPAWN_R_STOPPED);
  } else if (options_waiting && m->spawn_state == GTAVI_SPAWN_IDLE) {
    gtavi_spawn_report(m, GTAVI_SPAWN_R_OPTIONS_STOPPED);
  }
}

// --- Delete Spawned Vehicles. ---
// Every spawned vehicle that still exists and that the player is not in: one delete per frame, each
// checked with DOES_ENTITY_EXIST. How depends on the vehicle's pool entry, checked again in the
// same frame:
// - the game's usual claim and delete, when the entity has a script extension, or has none and a
//   population type that the claim converts (0, 2-5);
// - else (types 1, 6, 7 without an extension, and >= 8, where the claim refuses) the engine's own
//   delete. If the first leaves the vehicle in place, the second is tried once, only while it still
//   has no extension.

void gtavi_feature_delete_spawned(int row, int32_t value, void* user) {
  (void)row;
  (void)value;
  gtavi_worker_mem* m = user;
  if (!m || m->release_all || m->del_request || (m->del_active && !m->spawn_retire_batch) ||
      gtavi_need_spawned_vehicle(m)) {
    return;
  }
  const gtavi_played_identity* p = &m->played_identity;
  s_manual_delete.generation = p->generation;
  s_manual_delete.player_id =
      *(const uint32_t*)(uintptr_t)(p->observed.ped + GTAVI_ENTITY_ID_OFFSET);
  s_manual_delete.mask = 0;
  for (int32_t i = 0; i < GTAVI_SPAWN_LIST_MAX; ++i) {
    if (gtavi_spawned_used(&m->spawn_list[i])) {
      s_manual_delete.mask |= 1u << i;
    }
  }
  m->del_request = 1;
}

int gtavi_status_delete_spawned(void* user) {
  const gtavi_worker_mem* m = (const gtavi_worker_mem*)user;
  if (!m) {
    return GTAVI_STATUS_NONE;
  }
  if (m->del_request || (m->del_active && !m->spawn_retire_batch)) {
    return GTAVI_STATUS_PENDING;  // a Delete Previous batch is not this row's request
  }
  if (!gtavi_recent(m, m->del_tick) || m->del_result == GTAVI_DEL_R_NONE) {
    return GTAVI_STATUS_NONE;
  }
  if (m->del_result == GTAVI_DEL_R_STOPPED) {
    return GTAVI_STATUS_CANCELLED;
  }
  if (m->del_result == GTAVI_DEL_R_FAILED && s_manual_delete.deleted) {
    return GTAVI_STATUS_PARTIAL;
  }
  return m->del_result == GTAVI_DEL_R_DONE || m->del_result == GTAVI_DEL_R_GONE
             ? GTAVI_STATUS_DONE
             : GTAVI_STATUS_FAILED;
}

int gtavi_delete_spawned_value(int32_t value, char* buf, int cap, void* user) {
  (void)value;
  const int status = gtavi_status_delete_spawned(user);
  if (status != GTAVI_STATUS_DONE && status != GTAVI_STATUS_PARTIAL &&
      status != GTAVI_STATUS_FAILED) {
    return 0;
  }
  gtavi_writer w;
  gtavi_writer_init(&w, buf, cap);
  const gtavi_arg count = GTAVI_ARG_INT(s_manual_delete.deleted);
  gtavi_put_count_fmt(&w, GTAVI_COUNT_FORMAT("Deleted {0}"), s_manual_delete.deleted, &count, 1);
  return w.len;
}

// The engine's own delete, at most once per vehicle. Only when the entity has no script extension
// (this path skips 0x1448f00, which detaches one), its destroy-guard component exists (so the game
// itself refuses a second push), and the per-type pool table names the pool the entry was checked
// in (the push derives the slot from it). Under the native mutex, as DELETE_VEHICLE runs the same
// tail. Returns 1 when it was called.
static int gtavi_engine_delete(gtavi_worker_mem* m, gtavi_spawned_veh* e, uint8_t* ent) {
  if (!m->veh_delete_fn || !m->veh_destroy_guard_fn || !m->entity_pool_table_addr ||
      e->engine_tried || gtavi_entity_script_ext(m, ent) != 0) {
    return 0;
  }
  const uint64_t pool = *(const volatile uint64_t*)(uintptr_t)m->veh_pool_ptr_addr;
  const uint64_t typed =
      *(const volatile uint64_t*)(uintptr_t)(m->entity_pool_table_addr +
                                             (uint64_t)ent[GTAVI_ENTITY_TYPE_OFFSET] * 8u);
  if (!pool || typed != pool) {
    return 0;
  }
  const uint32_t id = *(const uint32_t*)(ent + GTAVI_ENTITY_ID_OFFSET);
  if (!gtavi_game_lookup(m->veh_destroy_guard_fn, id)) {
    return 0;
  }
  gtavi_native_lock(m);
  const uint8_t ret = gtavi_game_veh_delete(m->veh_delete_fn, ent);
  gtavi_native_unlock(m);
  e->engine_tried = 1;
  m->del_engine_ret = ret & 1u;
  m->del_engine_calls++;
  m->del_stage = GTAVI_DEL_STAGE_ENGINE;
  m->del_wait = GTAVI_DEL_VERIFY_FRAMES;
  return 1;
}

// First delete call for one vehicle. Returns 1 when a path ran (then wait for the readback).
static int gtavi_del_start(gtavi_worker_mem* m, gtavi_spawned_veh* e, uint8_t* ent) {
  const int32_t ext = gtavi_entity_script_ext(m, ent);
  const int32_t field = gtavi_entity_pop_field(ent);
  m->del_pop_before = field;
  m->del_ext_before = ext;
  m->del_pop_after = -1;
  m->del_ext_after = -2;
  m->del_engine_ret = -1;
  m->del_target[0] = e->handle[0];
  m->del_target[1] = e->handle[1];
  if (GTAVI_NAT(m, SET_ENTITY_AS_MISSION_ENTITY) && GTAVI_NAT(m, DELETE_VEHICLE) &&
      (ext != 0 || gtavi_pop_claimable(field))) {
    // Claim it for the home script, then delete through a pointer to a copy of the handle, under
    // the same owner (the stock sequence).
    GTAVI_ECALL2(m, SET_ENTITY_AS_MISSION_ENTITY, e->handle, GTAVI_PINNED, 1, 1);
    m->del_pop_after = gtavi_entity_pop_field(ent);
    m->del_ext_after = gtavi_entity_script_ext(m, ent);
    m->del_handle[0] = e->handle[0];  // DELETE_VEHICLE clears it on every path
    m->del_handle[1] = e->handle[1];
    GTAVI_CALL1(m, DELETE_VEHICLE, GTAVI_PINNED, (uint64_t)(uintptr_t)&m->del_handle[0]);
    m->del_calls++;
    m->del_path = GTAVI_DEL_PATH_STOCK;
    m->del_stage = GTAVI_DEL_STAGE_STOCK;
    m->del_wait = GTAVI_DEL_VERIFY_FRAMES;
    return 1;
  }
  if (gtavi_engine_delete(m, e, ent)) {
    m->del_path = GTAVI_DEL_PATH_ENGINE;
    return 1;
  }
  return 0;
}

// A vehicle of the batch was not deleted. Its Delete Previous mark goes too (no automatic
// retry); the entry stays tracked for Delete Spawned Vehicles.
static void gtavi_del_failed(gtavi_worker_mem* m) {
  m->del_n_failed++;
  if (m->del_index >= 0 && m->del_index < GTAVI_SPAWN_LIST_MAX) {
    m->spawn_retire_mask &= ~(1u << m->del_index);
  }
}

// Pack the present clauses in the order their templates describe them.
GTAVI_SHARED unsigned gtavi_pack_delete_counts(gtavi_arg* counts, int slots, int* used) {
  unsigned shape = 0;
  *used = 0;
  for (int i = 0; i < slots; ++i) {
    if (counts[i].v) {
      shape |= 1u << i;
      counts[(*used)++] = counts[i];
    }
  }
  return shape;
}

static void gtavi_del_stop_result(gtavi_worker_mem* m) {
  m->del_active = 0;
  m->del_result = GTAVI_DEL_R_STOPPED;
  m->del_tick = m->tick_count;
  gtavi_worker_toast(m, GTAVI_TOAST_INFO, "Stopped deleting vehicles");
}

GTAVI_SHARED gtavi_job_phase gtavi_delete_job_state(const gtavi_worker_mem* m) {
  if (m->del_active || m->del_wait) {
    return GTAVI_JOB_RUNNING;
  }
  return m->del_request || m->spawn_retire_mask ? GTAVI_JOB_WAITING : GTAVI_JOB_IDLE;
}

GTAVI_SHARED void gtavi_delete_job_stop(gtavi_worker_mem* m) {
  if (m->release_all) {
    return;  // retirement already stops new deletions, and checks the admitted one
  }
  gtavi_previous_cancel(m);
  if (m->del_active) {
    m->del_active = -1;  // allow the admitted delete's readback, never its fallback
  } else if (m->del_request) {
    gtavi_del_stop_result(m);
  }
  m->del_request = 0;
}

// End of a batch: the result and one summary toast ("Deleted 4, skipped 1: you are in it").
static void gtavi_del_finish(gtavi_worker_mem* m) {
  const int previous = m->spawn_retire_batch;
  if (previous) {
    gtavi_previous_finish(m);
  }
  m->del_active = 0;
  m->del_stage = GTAVI_DEL_STAGE_NONE;
  m->del_wait = 0;
  if (previous) {
    return;
  }
  const uint32_t done = m->del_n_deleted;
  s_manual_delete.deleted = done;
  const uint32_t gone = m->del_n_gone;
  const uint32_t inside = m->del_n_inside;
  const uint32_t failed = m->del_n_failed;
  m->del_result = failed   ? GTAVI_DEL_R_FAILED
                  : done   ? GTAVI_DEL_R_DONE
                  : gone   ? GTAVI_DEL_R_GONE
                  : inside ? GTAVI_DEL_R_IN_VEHICLE
                           : GTAVI_DEL_R_GONE;
  m->del_tick = m->tick_count;
  char text[GTAVI_TOAST_TEXT];
  gtavi_writer w;
  gtavi_writer_init(&w, text, (int)sizeof(text));
  // The first nonzero count governs the form. A key includes all the clauses it displays.
  static const char* const k_del_templates[] = {
      "No spawned vehicle was left",
      GTAVI_COUNT_FORMAT("Deleted {0}"),
      GTAVI_COUNT_FORMAT("{0} already gone"),
      GTAVI_COUNT_FORMAT("Deleted {0}, {1} already gone"),
      GTAVI_COUNT_FORMAT("{0} not deleted"),
      GTAVI_COUNT_FORMAT("Deleted {0}, {1} not deleted"),
      GTAVI_COUNT_FORMAT("{0} already gone, {1} not deleted"),
      GTAVI_COUNT_FORMAT("Deleted {0}, {1} already gone, {2} not deleted"),
      GTAVI_COUNT_FORMAT("Skipped {0}: you are in it"),
      GTAVI_COUNT_FORMAT("Deleted {0}, skipped {1}: you are in it"),
      GTAVI_COUNT_FORMAT("{0} already gone, skipped {1}: you are in it"),
      GTAVI_COUNT_FORMAT("Deleted {0}, {1} already gone, skipped {2}: you are in it"),
      GTAVI_COUNT_FORMAT("{0} not deleted, skipped {1}: you are in it"),
      GTAVI_COUNT_FORMAT("Deleted {0}, {1} not deleted, skipped {2}: you are in it"),
      GTAVI_COUNT_FORMAT("{0} gone, {1} not deleted, skipped {2}: you are in it"),
      GTAVI_COUNT_FORMAT("Deleted {0}, {1} gone, {2} failed, skip {3}: you are in it"),
  };
  gtavi_arg counts[] = {GTAVI_ARG_INT(done), GTAVI_ARG_INT(gone), GTAVI_ARG_INT(failed),
                        GTAVI_ARG_INT(inside)};
  int used;
  const unsigned shape = gtavi_pack_delete_counts(counts, 4, &used);
  if (used) {
    gtavi_put_count_fmt(&w, k_del_templates[shape], (unsigned)counts[0].v, counts, used);
  } else {
    gtavi_put_fmt(&w, k_del_templates[0], 0, 0);
  }
  // Severity follows del_result: an empty batch reports GONE (nothing of ours is left), a success.
  gtavi_worker_toast_formatted(m,
                     failed           ? GTAVI_TOAST_ERROR
                     : (done || gone) ? GTAVI_TOAST_SUCCESS
                     : inside         ? GTAVI_TOAST_WARN
                                      : GTAVI_TOAST_SUCCESS,
                     text);
}

static void gtavi_del_begin(gtavi_worker_mem* m, int retire) {
  m->del_active = 1;
  m->spawn_retire_batch = retire;
  m->del_index = 0;
  m->del_n_deleted = 0;
  m->del_n_gone = 0;
  m->del_n_inside = 0;
  m->del_n_failed = 0;
  m->del_refused = 0;  // a reason from an earlier batch never carries over
}

// The vehicle in use says which one to keep only while the player's handle and address name the
// same character: in a switch either can change first, and the one left behind may still sit in
// theirs.
static int gtavi_del_player_using(gtavi_worker_mem* m, uint64_t v[2]) {
  return m->played_identity.coherent && gtavi_player_using(m, v);
}

// Delete Previous Spawn: a marked previous spawn is
// deleted through this path once the player is out of it, checked every GTAVI_READINGS_PERIOD
// ticks. Never while a spawn runs or after release_all; turning the option off forgets the marks.
static int gtavi_spawn_retire_due(gtavi_worker_mem* m) {
  if (!m->spawn_retire_mask) {
    return 0;
  }
  if (m->release_all || !m->spawn_enabled || !GTAVI_NAT(m, DOES_ENTITY_EXIST) ||
      gtavi_spawn_busy(m) || m->tick_count % GTAVI_READINGS_PERIOD != 0) {
    return 0;
  }
  uint64_t v[2];
  if (!gtavi_del_player_using(m, v)) {
    return 0;  // the player is unknown this frame
  }
  for (int32_t i = 0; i < GTAVI_SPAWN_LIST_MAX; ++i) {
    if ((m->spawn_retire_mask & (1u << i)) && gtavi_spawned_used(&m->spawn_list[i]) &&
        !gtavi_same_veh(v, m->spawn_list[i].handle)) {
      return 1;
    }
  }
  return 0;
}

GTAVI_SHARED void gtavi_worker_delete_spawned(gtavi_worker_mem* m) {
  // A new played character's vehicle cannot tell us whether the previous character got out.
  if ((!m->spawn_delete_prev || m->release_all ||
       (m->spawn_option_generation && m->played_identity.coherent &&
        !gtavi_spawn_option_owner(m))) &&
      (m->spawn_retire_mask || m->spawn_retire_batch)) {
    gtavi_previous_cancel(m);
  }
  if (!m->spawn_retire_batch && (m->del_request || m->del_active) && !m->release_all &&
      !gtavi_spawn_owner(m, s_manual_delete.generation, s_manual_delete.player_id)) {
    m->del_request = 0;
    m->del_wait = 0;
    m->del_stage = GTAVI_DEL_STAGE_NONE;
    gtavi_del_stop_result(m);
    return;
  }
  if (m->del_wait) {
    gtavi_spawned_veh* e = &m->spawn_list[m->del_index];
    const int same = gtavi_same_veh(e->handle, m->del_target) &&
                     (m->spawn_retire_batch || (s_manual_delete.mask & (1u << m->del_index)));
    if (!gtavi_entity_exists(m, m->del_target)) {
      m->del_n_deleted++;
      if (same) {
        gtavi_spawn_drop(m, m->del_index);
      }
      if (m->spawn_retire_batch) {
        gtavi_previous_report(m, GTAVI_PREV_DELETED);
      }
      m->del_wait = 0;
      m->del_stage = GTAVI_DEL_STAGE_NONE;
      m->del_index++;
      return;  // the next vehicle on the next frame
    }
    if (--m->del_wait) {
      return;
    }
    const int32_t stage = m->del_stage;
    m->del_stage = GTAVI_DEL_STAGE_NONE;
    if (stage == GTAVI_DEL_STAGE_STOCK && m->del_active > 0 && !m->release_all &&
        (!m->spawn_retire_batch || !gtavi_same_veh(e->handle, m->spawn_handle)) &&
        same) {
      // Still there after the stock delete: the engine delete, re-validated in this frame.
      uint64_t v[2];
      uint8_t* ent = gtavi_spawn_entity(m, e);
      const int known = gtavi_del_player_using(m, v);
      if (!ent) {
        m->del_refused = GTAVI_DEL_REFUSE_POOL;
      } else if (!known || gtavi_same_veh(v, e->handle)) {
        m->del_refused = GTAVI_DEL_REFUSE_INSIDE;
      } else if (gtavi_engine_delete(m, e, ent)) {
        m->del_path = GTAVI_DEL_PATH_STOCK_ENGINE;
        return;
      } else {
        m->del_refused = GTAVI_DEL_REFUSE_NO_PATH;
      }
    }
    gtavi_del_failed(m);
    if (m->spawn_retire_batch) {
      gtavi_previous_report(m, GTAVI_PREV_FAILED);
    }
    m->del_index++;
    return;
  }
  if (m->del_active < 0) {
    if (m->spawn_retire_batch) {
      gtavi_del_finish(m);
    } else {
      gtavi_del_stop_result(m);
    }
    return;
  }
  // A request waits out a running Delete Previous batch (never dropped behind it).
  if (m->del_request && !(m->del_active && m->spawn_retire_batch)) {
    m->del_request = 0;
    if (!m->del_active && m->spawn_enabled && GTAVI_NAT(m, DOES_ENTITY_EXIST) && !m->release_all) {
      gtavi_del_begin(m, 0);
    }
  }
  if (!m->del_active && gtavi_spawn_retire_due(m)) {
    gtavi_del_begin(m, 1);
  }
  if (!m->del_active) {
    gtavi_spawn_prune(m, 0);
    return;
  }
  if (m->release_all) {
    gtavi_del_finish(m);  // nothing new after retirement was requested
    return;
  }
  uint64_t v[2];
  const int known = gtavi_del_player_using(m, v);
  if (!known && m->spawn_retire_batch) {
    return;  // the marks stay: the player is read again next frame, and a switch cancels them
  }
  const uint32_t mask = m->spawn_retire_batch ? m->spawn_retire_mask : s_manual_delete.mask;
  for (; m->del_index < GTAVI_SPAWN_LIST_MAX; m->del_index++) {
    gtavi_spawned_veh* e = &m->spawn_list[m->del_index];
    if (!(mask & (1u << m->del_index)) || !gtavi_spawned_used(e)) {
      continue;
    }
    if (!gtavi_entity_exists(m, e->handle)) {
      m->del_n_gone++;
      gtavi_spawn_drop(m, m->del_index);
      continue;
    }
    if (m->spawn_retire_batch && gtavi_same_veh(e->handle, m->spawn_handle)) {
      gtavi_del_failed(m);
      continue;
    }
    if (known && gtavi_same_veh(v, e->handle)) {
      if (!m->spawn_retire_batch) {
        m->del_n_inside++;  // a marked one the player is in stays marked: retried later
      }
      continue;
    }
    uint8_t* ent = known ? gtavi_spawn_entity(m, e) : 0;
    if (!ent) {
      m->del_refused = known ? GTAVI_DEL_REFUSE_POOL : GTAVI_DEL_REFUSE_INSIDE;
      gtavi_del_failed(m);
      continue;
    }
    if (gtavi_del_start(m, e, ent)) {
      return;  // one delete per frame; the readback follows
    }
    m->del_refused = GTAVI_DEL_REFUSE_NO_PATH;
    gtavi_del_failed(m);
  }
  gtavi_del_finish(m);
}

// --- Actor spawning: the managed creator (contract in spawning.h). ---

// The creator needs only its native, the pinned delete and the actor natives.
static int gtavi_psp_task_bound(const gtavi_worker_mem* m) {
  return m->psp_task && GTAVI_NAT(m, CREATE_PED_TASK) && GTAVI_NAT(m, DELETE_PED) &&
         gtavi_ac_natives(m);
}

const char* gtavi_actor_spawn_unavailable(void* user) {
  gtavi_worker_mem* m = (gtavi_worker_mem*)user;
  if (!m || !gtavi_psp_task_bound(m)) {
    return "Not in this build";
  }
  if (m->psp_state != GTAVI_PSP_IDLE || m->pa_model_wait) {  // one request, one psp_by
    return "A spawn is under way";
  }
  // Capacity and readiness.
  const char* why = gtavi_actor_recruit_unavailable_core(m, !m->ac_p_spawn_nogroup_on);
  // The request is bound to who asks: refused while this tick's sample of the player is not
  // coherent, a worker that has sampled nobody yet included (no game call for it here).
  return why ? why : m->played_identity.coherent ? 0 : "Waiting for your character";
}

enum { PSP_NO_ROW, PSP_LOOKALIKE, PSP_CATALOG };

int gtavi_actor_spawn(void* user, uint64_t model) {
  gtavi_worker_mem* m = (gtavi_worker_mem*)user;
  if (!m || m->release_all || gtavi_actor_spawn_unavailable(m) ||
      !gtavi_pa_player_now(m, m->psp_by, &m->psp_by_ptr)) {
    return 0;
  }
  m->psp_source = PSP_NO_ROW;
  m->psp_join_id = 0;
  m->psp_reply = GTAVI_ACTOR_R_NONE;
  m->psp_model = model;  // 0: resolve a nearby human model on the first step
  m->psp_state = GTAVI_PSP_STREAM;
  m->psp_frames = 0;
  m->psp_req_id = -1;
  return 1;
}

int gtavi_actor_spawn_entry(void* user, uint64_t model) {
  gtavi_worker_mem* m = user;
  if (!gtavi_actor_spawn(m, model)) {
    return 0;
  }
  m->psp_source = model ? PSP_CATALOG : PSP_LOOKALIKE;
  return 1;
}

// The answer of the last spawn. A failed join reads "(undone)" only once the person is seen to go.
static int32_t gtavi_psp_said(const gtavi_worker_mem* m) {
  if (m->psp_reply != GTAVI_ACTOR_R_UNVERIFIED || !m->psp_join_id) return m->psp_reply;
  gtavi_actor_depart_info d;
  if (!gtavi_actor_departure_of(m, m->psp_join_id, &d) || d.outcome == GTAVI_DEPART_UNRESOLVED) {
    return GTAVI_ACTOR_R_DELETE_UNVERIFIED;
  }
  return d.outcome == GTAVI_DEPART_PENDING ? GTAVI_ACTOR_R_RG_RELEASING
         : d.outcome == GTAVI_DEPART_LOST  ? GTAVI_ACTOR_R_GONE
                                           : m->psp_reply;
}

void gtavi_actor_spawn_op(void* user, uint64_t model, gtavi_op_state* out) {
  const gtavi_worker_mem* m = user;
  gtavi_op_clear(out);
  if (!m || m->psp_source != (model ? PSP_CATALOG : PSP_LOOKALIKE) ||
      (model && model != m->psp_model)) {
    return;
  }
  if (m->psp_state != GTAVI_PSP_IDLE) {
    out->status = GTAVI_STATUS_PENDING;
    out->text = m->psp_state == GTAVI_PSP_TASK_STOP ? "Stopping"
                : m->psp_state != GTAVI_PSP_STREAM  ? "Creating"
                : m->psp_frames                     ? "Loading the model"
                                                    : "Working";
  } else if (m->psp_join_id && !m->psp_reply) {
    const int s = gtavi_ac_slot(m, m->psp_join_id);
    if (s >= 0 && m->actors[s].state == GTAVI_ACTOR_JOINING) {
      out->status = GTAVI_STATUS_PENDING;
      out->text = "Joining you";
    }
  } else if (m->psp_reply && gtavi_recent(m, m->psp_reply_tick)) {
    gtavi_ac_result_op(m, gtavi_psp_said(m), out);
  }
}

// Only an unusable source warrants another candidate. Busy or unavailable streaming
// stops the search, and an accepted request is never replaced, even on timeout.
static int gtavi_psp_try_copy(gtavi_worker_mem* m, const uint64_t h[2]) {
  if (!gtavi_ret_bool(GTAVI_ECALL0(m, IS_PED_HUMAN, h, GTAVI_PLAIN)) ||
      gtavi_ret_bool(GTAVI_ECALL0(m, IS_PED_A_PLAYER, h, GTAVI_PLAIN))) {
    return GTAVI_STREAM_R_INVALID;
  }
  const uint64_t model = GTAVI_ECALL0(m, GET_ENTITY_MODEL, h, GTAVI_PLAIN);
  if (!model || model == m->psp_model) {
    return GTAVI_STREAM_R_INVALID;
  }
  m->psp_model = model;
  return gtavi_stream_begin(m, model, GTAVI_STREAM_KIND_ANY);
}

// Nobody dead, in a vehicle or in a group is copied; what cannot be asked counts as a no.
static int gtavi_psp_copyable(gtavi_worker_mem* m, const uint64_t h[2]) {
  return GTAVI_NAT(m, IS_PED_DEAD_OR_DYING) && GTAVI_NAT(m, IS_PED_IN_ANY_VEHICLE) &&
         GTAVI_NAT(m, IS_PED_IN_GROUP) &&
         !gtavi_ret_bool(GTAVI_ECALL1(m, IS_PED_DEAD_OR_DYING, h, GTAVI_PLAIN, 1)) &&
         !gtavi_ret_bool(GTAVI_ECALL3(m, IS_PED_IN_ANY_VEHICLE, h, GTAVI_PLAIN, 0, 0, 1)) &&
         !gtavi_ret_bool(GTAVI_ECALL1(m, IS_PED_IN_GROUP, h, GTAVI_PLAIN, 0));
}

// GTAVI_STREAM_R_NONE once a model is asked for, another GTAVI_STREAM_R_* when there is none to
// ask for, or -1 when the ped pool cannot be read: who is near is unknown then.
static int gtavi_psp_copy_nearby(gtavi_worker_mem* m, const float pxyz[3]) {
  const float radius = GTAVI_ACTOR_RADIUS * 3.0f;
  // Share the bounded shortlist, not the rules for taking control of a person. It goes by the
  // pool's own positions, so it is sorted again by the positions the game gives for the handles.
  const uint8_t* best[GTAVI_NP_MAX];
  const int n = gtavi_np_candidates(m, pxyz, radius, best);
  if (n < 0) {
    return -1;
  }
  uint64_t who[GTAVI_NP_MAX][2];
  float away[GTAVI_NP_MAX];
  int near = 0;
  for (int i = 0; i < n; ++i) {
    uint64_t h[2];
    float pos[3];
    if (!gtavi_np_handle(m, best[i], h) || !gtavi_entity_xyz(m, h, pos)) {
      continue;
    }
    const float d = gtavi_dist3(pos, pxyz);
    if (!(d <= radius)) {
      continue;
    }
    int at = near++;
    for (; at > 0 && away[at - 1] > d; --at) {
      who[at][0] = who[at - 1][0];
      who[at][1] = who[at - 1][1];
      away[at] = away[at - 1];
    }
    who[at][0] = h[0];
    who[at][1] = h[1];
    away[at] = d;
  }
  for (int i = 0; i < near; ++i) {
    if (!gtavi_psp_copyable(m, who[i])) {
      continue;
    }
    const int r = gtavi_psp_try_copy(m, who[i]);
    if (r != GTAVI_STREAM_R_INVALID) return r;
  }
  return GTAVI_STREAM_R_INVALID;
}

// A usable home for ownership: alive, the same script it was chosen as, with a nonzero owner word
// (stock checks it, 0xf79cff). If not, one pinned call re-picks it (gtavi_call_owner_pinned's
// rule).
static int gtavi_psp_home(gtavi_worker_mem* m, const uint64_t player[2]) {
  for (int pass = 0; pass < 2; ++pass) {
    const uint64_t home = m->god_home_thread;
    if (gtavi_thread_alive(home) && gtavi_thread_id(home) == m->god_home_id &&
        *(const uint64_t*)(uintptr_t)(home + GTAVI_SCRIPT_THREAD_OWNER_OFF)) {
      return 1;
    }
    if (!pass) {
      GTAVI_ECALL0(m, GET_PED_GROUP_INDEX, player, GTAVI_PINNED);  // harmless pinned read
    }
  }
  return 0;
}

static void gtavi_psp_end(gtavi_worker_mem* m, int32_t r) {
  m->psp_state = GTAVI_PSP_IDLE;
  gtavi_ac_report(m, r, 0);
  if (r != GTAVI_ACTOR_R_NONE) {
    m->psp_join_id = 0;
    m->psp_reply = r;
    m->psp_reply_tick = m->ac_result_tick;
  }
}

// Poll may time out and release a model before the next People tick. Another request
// for that same model is neither ours to use nor ours to release.
static int gtavi_psp_owns_stream(const gtavi_worker_mem* m) {
  return m->stream_state != GTAVI_STREAM_IDLE && m->psp_stream_request == m->stream_requests &&
         m->stream_model == m->psp_model;
}

static void gtavi_psp_finish(gtavi_worker_mem* m, int32_t r) {
  gtavi_gc_release(m, &m->psp_task_root);
  if (gtavi_ped_spawn_job_state(m) == GTAVI_JOB_RUNNING && gtavi_psp_owns_stream(m)) {
    gtavi_stream_release(m);
  }
  gtavi_psp_end(m, r);
}

GTAVI_SHARED gtavi_job_phase gtavi_ped_spawn_job_state(const gtavi_worker_mem* m) {
  if (m->psp_state == GTAVI_PSP_IDLE) {
    return GTAVI_JOB_IDLE;
  }
  return m->psp_state == GTAVI_PSP_STREAM && !m->psp_frames ? GTAVI_JOB_WAITING : GTAVI_JOB_RUNNING;
}

GTAVI_SHARED void gtavi_ped_spawn_job_stop(gtavi_worker_mem* m) {
  if (m->release_all || m->psp_state == GTAVI_PSP_IDLE || m->psp_state == GTAVI_PSP_TASK_STOP) {
    return;
  }
  if (m->psp_state == GTAVI_PSP_TASK) {
    m->psp_state = GTAVI_PSP_TASK_STOP;  // the rooted task still owes an owned result
    return;
  }
  gtavi_psp_finish(m, GTAVI_ACTOR_R_SPAWN_STOPPED);
}

// A spawn request ends without a claim: a person may exist that the menu did not take. It is
// recorded (UNCLAIMED) so that People, unloading and the readout report it. If we know who it was
// but could not remove them, that identity stays watched even after another spawn.
static void gtavi_psp_unclaimed(gtavi_worker_mem* m, uint32_t why, int32_t r) {
  const int d = gtavi_ac_depart_new(m, 0, m->psp_model, why, 0, GTAVI_DEPART_UNCLAIMED);
  if (d >= 0 && r == GTAVI_ACTOR_R_DELETE_UNVERIFIED) {
    m->ac_departs[d].spawned = 1;
    m->ac_departs[d].ptr = m->psp_creation_ptr;
    m->ac_departs[d].h[0] = m->psp_task_result[0];
    m->ac_departs[d].h[1] = m->psp_task_result[1];
  }
  m->psp_unclaimed++;
  gtavi_psp_finish(m, r);
}

// Whether the player, as this update read them, is the one who asked for the spawn in hand.
static int gtavi_psp_asker_plays(const gtavi_worker_mem* m, const uint64_t player[2]) {
  return gtavi_same_veh(player, m->psp_by) && gtavi_player_ped_ptr(m) == m->psp_by_ptr;
}

// Take a ped we created into the actor table and the player's group, unless somebody else plays
// than the one who asked. The creator's request already registered it with the calling (home)
// script.
static void gtavi_psp_claim(gtavi_worker_mem* m, const uint64_t player[2], const uint64_t h[2]);

// The creator route: the type token checked against the pinned hash, then the one pinned
// call with stock arcade 058727's literals and no cancellation reference.
static void gtavi_psp_task_create(gtavi_worker_mem* m, const uint64_t player[2],
                                  const float spot[3]) {
  if (!gtavi_psp_home(m, player)) {
    gtavi_psp_finish(m, GTAVI_ACTOR_R_SPAWN_REFUSED);  // no owner for the request: not created
    return;
  }
  uint32_t fail = 0;
  m->tex2_type_hash = 0;
  m->psp_task_token = gtavi_vm_type_token(m, GTAVI_PED_TASK_TYPE_INDEX, &fail);
  m->psp_task_fail = fail;
  m->psp_task_hash = m->psp_task_token ? m->tex2_type_hash : 0;
  if (!m->psp_task_token || !m->psp_task_hash_expect ||
      m->psp_task_hash != m->psp_task_hash_expect) {
    gtavi_psp_finish(m, GTAVI_ACTOR_R_SPAWN_TOKEN);  // observed and recorded; nothing created
    return;
  }
  if (!gtavi_gc_room(m)) {
    gtavi_psp_finish(m, GTAVI_ACTOR_R_SPAWN_REFUSED);  // the Task could not be rooted: not called
    return;
  }
  m->psp_pos[0] = spot[0];
  m->psp_pos[1] = spot[1];
  m->psp_pos[2] = spot[2];
  m->psp_pos[3] = 0.0f;
  m->psp_heading = 0.0f;
  uint64_t* a = m->world_call.args;
  a[0] = m->psp_model;
  a[1] = vec_xy(spot[0], spot[1]);
  a[2] = vec_xy(spot[2], 0.0f);
  a[3] = 0;  // f32 heading 0.0, as stock (the creator's heading units are not established)
  a[4] = 0;
  a[5] = 1;
  a[6] = 0;  // unread by the wrapper
  a[7] = 0;  // the optional 12-byte record: empty
  a[8] = 0;
  a[9] = 1;
  a[10] = 0;  // no optional key list
  a[11] = 0;  // no cancellation reference
  a[12] = m->psp_task_token;
  gtavi_world_call_pinned(m, GTAVI_NAT(m, CREATE_PED_TASK), 13);
  m->psp_task_creates++;
  m->psp_task_addr = m->world_call.ret[0];
  m->psp_task_result[0] = m->psp_task_result[1] = 0;
  m->psp_creation_ptr = 0;
  if (!m->psp_task_addr || (m->psp_task_addr & 7u) ||
      !gtavi_rd_range(m->psp_task_addr + GTAVI_OBJ_TASK_RESULT_OFF, 16) ||
      !gtavi_rd_range(m->psp_task_addr + GTAVI_OBJ_TASK_STATE_OFF, 1)) {
    gtavi_psp_finish(m, GTAVI_ACTOR_R_SPAWN_REFUSED);
    return;
  }
  // Rooted before anything else runs: from here it is read only through the root.
  m->psp_task_root = gtavi_gc_pin(m, m->psp_task_addr);
  if (!m->psp_task_root) {  // created but not rootable: it cannot be followed, a ped may appear
    gtavi_psp_unclaimed(m, GTAVI_DEPART_WHY_SPAWN_TIMEOUT, GTAVI_ACTOR_R_SPAWN_NOT_FOUND);
    return;
  }
  m->psp_task_wait = 0;
  m->psp_task_done_wait = 0;
  m->psp_state = GTAVI_PSP_TASK;  // never called again for this spawn
}

static uint32_t gtavi_psp_discard_why(int32_t reply) {
  return reply == GTAVI_ACTOR_R_FULL            ? GTAVI_DEPART_WHY_TABLE_FULL
         : reply == GTAVI_ACTOR_R_SPAWN_STOPPED ? GTAVI_DEPART_WHY_DISMISS_ALL
                                                : GTAVI_DEPART_WHY_RETIRE;
}

// The creation has gone, or its handle names someone else now: nothing is left to remove or take,
// and it is not read again.
static void gtavi_psp_lost(gtavi_worker_mem* m, int32_t reply) {
  (void)gtavi_ac_depart_new(m, 0, m->psp_model, gtavi_psp_discard_why(reply), 0, GTAVI_DEPART_LOST);
  gtavi_psp_finish(m, reply);
}

// The one answer that a claim or a discard acts on: still the person first created (address, handle
// and model) and not the played character; not now; or lost for good. The address is read after
// every call made here, so ask immediately before acting.
static int gtavi_psp_creation(gtavi_worker_mem* m, const uint64_t h[2]) {
  if (!gtavi_ret_bool(GTAVI_ECALL0(m, DOES_ENTITY_EXIST, h, GTAVI_PLAIN)) ||
      GTAVI_ECALL0(m, GET_ENTITY_MODEL, h, GTAVI_PLAIN) != m->psp_model) {
    return GTAVI_PED_LOST;
  }
  return gtavi_ped_state(m, h, m->psp_creation_ptr);
}

// A final result does not change. Once a discard is chosen, neither a new player nor a second read
// of the Task can turn it into a join. The person is deleted as a pending departure, checked as
// gone like any deletion, or waits for the deadline.
static void gtavi_psp_discard_step(gtavi_worker_mem* m) {
  const uint32_t why = gtavi_psp_discard_why(m->psp_reply);
  uint64_t* h = m->ac_scratch;  // judged in the cells DELETE_PED is given
  h[0] = m->psp_task_result[0];
  h[1] = m->psp_task_result[1];
  const int now = gtavi_psp_creation(m, h);
  if (now == GTAVI_PED_LOST) {
    gtavi_psp_lost(m, m->psp_reply);
  } else if (now == GTAVI_PED_SAME && GTAVI_NAT(m, DELETE_PED)) {
    const int r = gtavi_ac_depart_new(m, 0, m->psp_model, why, 0, GTAVI_DEPART_PENDING);
    if (r >= 0) {
      m->ac_departs[r].h[0] = h[0];
      m->ac_departs[r].h[1] = h[1];
      m->ac_departs[r].ptr = m->psp_creation_ptr;
      m->ac_departs[r].spawned = 1;
      m->ac_departs[r].sent = 1;
    }
    m->world_call.args[0] = (uint64_t)(uintptr_t)h;
    gtavi_world_call_pinned(m, GTAVI_NAT(m, DELETE_PED), 1);
    gtavi_psp_finish(m, m->psp_reply);
  } else if (++m->psp_task_wait >= GTAVI_PSP_TASK_TICKS) {
    gtavi_psp_unclaimed(m, why, GTAVI_ACTOR_R_DELETE_UNVERIFIED);
  }
}

// The creation will not be kept: removed now, or once it may be. `reply` is what the request says
// then.
static void gtavi_psp_discard_begin(gtavi_worker_mem* m, int32_t reply) {
  m->psp_state = GTAVI_PSP_TASK_STOP;
  m->psp_reply = reply;
  m->psp_task_wait = 0;
  gtavi_psp_discard_step(m);
}

// Watch the creator's Task. This goes on after unloading began, for a limited time, so that a
// person who appears late is deleted and not left in the world. The Task writes its state before
// the result, so an identity counts only once the Task has ended. One that ended and is still empty
// after the grace time returned nobody, yet a person may exist.
static void gtavi_psp_task_poll(gtavi_worker_mem* m, const uint64_t player[2], int have) {
  if (m->psp_task_result[0] || m->psp_task_result[1]) {
    gtavi_psp_discard_step(m);
    return;
  }
  const uint64_t task = gtavi_gc_get(m, m->psp_task_root);  // where the collector has it now
  if (!task || (task & 7u) || !gtavi_rd_range(task + GTAVI_OBJ_TASK_RESULT_OFF, 16)) {
    gtavi_psp_unclaimed(m, GTAVI_DEPART_WHY_SPAWN_TIMEOUT, GTAVI_ACTOR_R_SPAWN_NOT_FOUND);
    return;
  }
  m->psp_task_addr = task;
  const volatile uint64_t* r =
      (const volatile uint64_t*)(uintptr_t)(task + GTAVI_OBJ_TASK_RESULT_OFF);
  const uint64_t id[2] = {r[0], r[1]};
  const int done = *(const volatile uint8_t*)(uintptr_t)(task + GTAVI_OBJ_TASK_STATE_OFF) ==
                   GTAVI_OBJ_TASK_STATE_DONE;
  if (done && (id[0] || id[1])) {
    // Read before any call: whoever the handle names later is someone else.
    const uint64_t ptr = m->entity_resolver ? gtavi_entity_addr(m, id) : 0;
    const int exists = gtavi_ret_bool(GTAVI_ECALL0(m, DOES_ENTITY_EXIST, id, GTAVI_PLAIN));
    // Nothing is claimed or deleted before its address is read; a very late result gets a few
    // tries.
    if (exists && !ptr &&
        (++m->psp_task_wait < GTAVI_PSP_TASK_TICKS || ++m->psp_task_done_wait <= 10u)) {
      return;
    }
    m->psp_task_result[0] = id[0];
    m->psp_task_result[1] = id[1];
    m->psp_creation_ptr = ptr;
    // Another model is not credible as our creation: a quarantined receipt, recorded like an
    // observation, never claimed, tasked or deleted.
    if (exists && GTAVI_ECALL0(m, GET_ENTITY_MODEL, id, GTAVI_PLAIN) != m->psp_model) {
      m->psp_observed++;
      m->psp_observed_h[0] = id[0];
      m->psp_observed_h[1] = id[1];
      gtavi_psp_unclaimed(m, GTAVI_DEPART_WHY_SPAWN_OBSERVED, GTAVI_ACTOR_R_SPAWN_OBSERVED);
      return;
    }
    if (exists && !ptr) {
      gtavi_psp_unclaimed(m, GTAVI_DEPART_WHY_SPAWN_TIMEOUT, GTAVI_ACTOR_R_DELETE_UNVERIFIED);
      return;
    }
    const int stopped = m->psp_state == GTAVI_PSP_TASK_STOP;
    const int retiring = m->release_all || !gtavi_psp_task_bound(m);
    if (stopped || retiring || !have) {
      const int32_t reply = stopped    ? GTAVI_ACTOR_R_SPAWN_STOPPED
                            : retiring ? GTAVI_ACTOR_R_ALL_RELEASED
                                       : GTAVI_ACTOR_R_NO_POSITION;
      if (exists) {
        gtavi_psp_discard_begin(m, reply);
      } else {
        gtavi_psp_lost(m, reply);
      }
      return;
    }
    if (!exists) {
      gtavi_psp_unclaimed(m, GTAVI_DEPART_WHY_SPAWN_TIMEOUT, GTAVI_ACTOR_R_SPAWN_NOT_FOUND);
      return;
    }
    gtavi_psp_claim(m, player, id);
    return;
  }
  if (done && ++m->psp_task_done_wait > GTAVI_OBJ_EMPTY_GRACE) {
    m->psp_task_empty++;
    gtavi_psp_unclaimed(m, GTAVI_DEPART_WHY_SPAWN_TIMEOUT, GTAVI_ACTOR_R_SPAWN_NO_IDENTITY);
    return;
  }
  if (++m->psp_task_wait >= GTAVI_PSP_TASK_TICKS) {
    gtavi_psp_unclaimed(m, GTAVI_DEPART_WHY_SPAWN_TIMEOUT, GTAVI_ACTOR_R_SPAWN_NOT_FOUND);
  }
}

static int gtavi_spawn_position(gtavi_worker_mem* m, const uint64_t h[2], float p[3]) {
  return GTAVI_NAT(m, GET_ENTITY_COORDS) && gtavi_entity_xyz(m, h, p) &&
         gtavi_absf(p[0]) < 32768.0f && gtavi_absf(p[1]) < 32768.0f && gtavi_absf(p[2]) < 2700.0f;
}

static int gtavi_spawn_forward(gtavi_worker_mem* m, const uint64_t h[2], float f[3]) {
  if (!GTAVI_NAT(m, GET_ENTITY_FORWARD_VECTOR)) return 0;
  GTAVI_ECALL0(m, GET_ENTITY_FORWARD_VECTOR, h, GTAVI_PLAIN);
  gtavi_ret_vec3(m, f);
  // A direction is a unit vector. A failed read of all zeroes would spawn on top of the player.
  const float length2 = f[0] * f[0] + f[1] * f[1] + f[2] * f[2];
  return length2 >= 0.9f && length2 <= 1.1f;
}

GTAVI_SHARED void gtavi_worker_ped_spawn(gtavi_worker_mem* m) {
  const int admitted = m->psp_state == GTAVI_PSP_TASK || m->psp_state == GTAVI_PSP_TASK_STOP;
  if (m->psp_task_root && !admitted) {
    gtavi_gc_release(m, &m->psp_task_root);  // a release deferred to a tick of its domain
  }
  if (m->psp_state == GTAVI_PSP_IDLE) {
    return;
  }
  if (admitted && gtavi_gc_where(m, m->psp_task_root) == GTAVI_GC_ELSEWHERE) {
    return;  // a tick under another VM domain: the Task is polled in one of its own
  }
  if ((m->release_all || !gtavi_psp_task_bound(m)) && !admitted) {
    gtavi_psp_finish(m, GTAVI_ACTOR_R_ALL_RELEASED);
    return;
  }
  uint64_t player[2], player_ptr;
  float pxyz[3], f[3];
  const int have = gtavi_pa_player_now(m, player, &player_ptr) &&
                   gtavi_spawn_position(m, player, pxyz) &&
                   (m->psp_state != GTAVI_PSP_CREATE || gtavi_spawn_forward(m, player, f));
  if (!m->release_all && (m->psp_state == GTAVI_PSP_CREATE || m->psp_state == GTAVI_PSP_TASK)) {
    // Who plays decides both steps: when it cannot be read, the next updates are asked first.
    m->psp_frames = have ? 0 : m->psp_frames + 1;
    if (m->psp_frames && m->psp_frames <= GTAVI_PSP_UNREAD_TICKS) {
      return;
    }
  }
  if (m->psp_state == GTAVI_PSP_STREAM) {
    if (m->psp_frames++ == 0) {
      const int r = m->psp_model ? gtavi_stream_begin(m, m->psp_model, GTAVI_STREAM_KIND_ANY)
                    : have       ? gtavi_psp_copy_nearby(m, pxyz)
                                 : GTAVI_STREAM_R_INVALID;
      if (r != GTAVI_STREAM_R_NONE) {
        // A refused request has no stream to release, even if the busy model matches.
        gtavi_psp_end(m, r < 0          ? GTAVI_ACTOR_R_AREA_UNREAD
                         : m->psp_model ? GTAVI_ACTOR_R_SPAWN_LOAD_REFUSED
                                        : GTAVI_ACTOR_R_NO_COPY_MODEL);
      } else {
        m->psp_stream_request = m->stream_requests;
      }
      return;
    }
    if (!gtavi_psp_owns_stream(m) || m->psp_frames > GTAVI_STREAM_TIMEOUT_FRAMES) {
      gtavi_psp_finish(m, GTAVI_ACTOR_R_SPAWN_MODEL);  // timed out (released by the poll or here)
    } else if (m->stream_state == GTAVI_STREAM_READY && have) {
      m->psp_state = GTAVI_PSP_CREATE;
      m->psp_frames = 0;
    }
    return;
  }
  if (m->psp_state == GTAVI_PSP_CREATE) {
    if (!gtavi_psp_owns_stream(m)) {
      gtavi_psp_finish(m, GTAVI_ACTOR_R_SPAWN_MODEL);
      return;
    }
    if (!have || gtavi_ac_used(m) >= (int)GTAVI_ACTORS_MAX || !gtavi_ac_record_room(m)) {
      gtavi_psp_finish(m, have ? GTAVI_ACTOR_R_FULL : GTAVI_ACTOR_R_NO_POSITION);
      return;
    }
    if (!gtavi_psp_asker_plays(m, player)) {
      gtavi_psp_finish(m, GTAVI_ACTOR_R_SPAWN_STOPPED);  // the place ahead is somebody else's
      return;
    }
    const float fx = f[0], fy = f[1];
    const float spot[3] = {pxyz[0] + fx * GTAVI_PSP_AHEAD_M, pxyz[1] + fy * GTAVI_PSP_AHEAD_M,
                           pxyz[2]};  // the player's z: no ground probe
    gtavi_psp_task_create(m, player, spot);
    return;
  }
  if (admitted) {
    gtavi_psp_task_poll(m, player, have);
  }
}

static void gtavi_psp_claim(gtavi_worker_mem* m, const uint64_t player[2], const uint64_t h[2]) {
  if (!gtavi_psp_asker_plays(m, player)) {
    gtavi_psp_discard_begin(m, GTAVI_ACTOR_R_SPAWN_STOPPED);
    return;
  }
  if (!gtavi_psp_home(m, player)) {
    gtavi_psp_unclaimed(m, GTAVI_DEPART_WHY_SPAWN_TIMEOUT, GTAVI_ACTOR_R_SPAWN_NOT_FOUND);
    return;
  }
  // 1: actors recruited by another character go first (the tick's change check runs after this),
  // so the claim below can never stamp the new identity over theirs.
  if (gtavi_ac_used(m) && gtavi_ac_identity_changed(m, player)) {
    gtavi_ac_release_all(m, GTAVI_DEPART_WHY_CHARACTER);
  }
  if (!gtavi_ac_record_room(m)) {  // never claim what could not be recorded on release
    gtavi_psp_unclaimed(m, GTAVI_DEPART_WHY_TABLE_FULL, GTAVI_ACTOR_R_BUSY);
    return;
  }
  const uint64_t home = m->god_home_thread;
  int free_slot = -1;
  for (uint32_t i = 0; i < GTAVI_ACTORS_MAX && free_slot < 0; ++i) {
    if (m->actors[i].state == GTAVI_ACTOR_FREE) {
      free_slot = (int)i;
    }
  }
  if (free_slot < 0) {  // a recruit filled the table meanwhile: never keep an untracked ped
    gtavi_psp_discard_begin(m, GTAVI_ACTOR_R_FULL);
    return;
  }
  if ((m->ac_p_follow_on || m->ac_p_companion_on || m->ac_p_flee_on || m->ac_p_ally_on ||
       m->ac_p_spawn_nogroup_on) &&
      (!GTAVI_NAT(m, IS_PED_DEAD_OR_DYING) ||
       gtavi_ret_bool(GTAVI_ECALL1(m, IS_PED_DEAD_OR_DYING, h, GTAVI_PLAIN, 1)) ||
       !GTAVI_NAT(m, IS_ENTITY_A_MISSION_ENTITY) ||
       !gtavi_ret_bool(GTAVI_ECALL0(m, IS_ENTITY_A_MISSION_ENTITY, h, GTAVI_PLAIN)))) {
    // Dead, or not ours any more: nothing was sent, so nothing is undone.
    gtavi_psp_unclaimed(m, GTAVI_DEPART_WHY_JOIN_FAILED, GTAVI_ACTOR_R_SPAWN_OBSERVED);
    return;
  }
  const uint32_t animal = (uint32_t)gtavi_ac_is_animal(m, h);
  const int now = gtavi_psp_creation(m, h);  // the last calls before the claim
  if (now != GTAVI_PED_SAME) {
    if (now == GTAVI_PED_LOST) {
      gtavi_psp_lost(m, GTAVI_ACTOR_R_SPAWN_NOT_FOUND);
    } else {  // the played character already, or that cannot be read
      gtavi_psp_discard_begin(m, GTAVI_ACTOR_R_SPAWN_STOPPED);
    }
    return;
  }
  const uint32_t s = (uint32_t)free_slot;
  m->actors[s].h[0] = h[0];
  m->actors[s].h[1] = h[1];
  m->actors[s].ptr = m->psp_creation_ptr;
  m->actors[s].asked = GTAVI_ASKED_YES;  // just now, before they had a slot
  m->actors[s].model = m->psp_model;
  m->actors[s].distance = -1.0f;
  m->actors[s].spawned = 1;
  m->actors[s].animal = animal;
  m->actors[s].protected_on = m->actors[s].bodyguard = m->actors[s].armed = 0;
  m->actors[s].arm_wait = m->actors[s].rejoins = m->actors[s].keepup_tick = 0;
  m->actors[s].at_wheel = m->actors[s].wheel_set = m->actors[s].wheel_idle = 0;
  m->actors[s].p_follow_active = m->actors[s].p_follow_pace = 0;
  m->actors[s].p_comp_held = m->actors[s].p_flee_held = m->actors[s].p_flee_mask = 0;
  m->actors[s].p_ally_held = m->actors[s].p_bg_orig_saved = m->actors[s].p_stopped =
      m->actors[s].p_join_added = m->actors[s].p_claim_wait = m->actors[s].p_rel_defer =
          m->actors[s].p_rel_why = 0;
  m->actors[s].p_pcf222_before = m->actors[s].p_pcf121_before = m->actors[s].p_pcf98_before = 0;
  m->actors[s].p_flee2_before = m->actors[s].p_keep_before = m->actors[s].p_block_before = 0;
  m->actors[s].p_pcf96_before = m->actors[s].p_pcf77_before = 0;
  m->actors[s].p_follow_tick = 0;
  m->actors[s].p_follow_last_dist = -1.0f;
  m->actors[s].p_rel_before = m->actors[s].p_rel_def_before = 0;
  m->actors[s].owner = home;  // the delete must run under this same home
  m->actors[s].owner_id = gtavi_thread_id(home);
  m->actors[s].id = m->ac_next_id ? m->ac_next_id : 1u;
  m->ac_next_id = m->actors[s].id + 1u;
  m->psp_join_id = m->actors[s].id;
  m->actors[s].recruited_tick = m->tick_count;
  m->ac_player_model = m->player_model;
  m->ac_player_h[0] = player[0];
  m->ac_player_h[1] = player[1];
  gtavi_ac_bind_leader(m, s, player);
  m->psp_spawns++;
  gtavi_ac_p_apply(m, s, player);
  const int joined = (m->ac_p_spawn_nogroup_on && m->ac_group_setup_fn)
                         ? gtavi_ac_join_existing(m, s, player)
                         : gtavi_ac_join(m, s, player);
  if (!joined) {
    if (m->ac_p_spawn_nogroup_on) {
      m->actors[s].group[0] = m->actors[s].group[1] = 0;
      m->ac_p_spawn_nogroups++;
      if (m->ac_p_follow_on && gtavi_ac_p_follow_start(m, s, player)) {
        m->actors[s].state = GTAVI_ACTOR_JOINING;
        m->actors[s].since_tick = m->tick_count;
        gtavi_psp_finish(m, GTAVI_ACTOR_R_NONE);
        return;
      }
      m->actors[s].state = GTAVI_ACTOR_HOLDING;
      gtavi_psp_finish(m, gtavi_ac_stand(m, s) ? GTAVI_ACTOR_R_SPAWNED_HOLDING
                                               : GTAVI_ACTOR_R_ORDER_UNVERIFIED);
      return;
    }
    (void)gtavi_ac_release(m, s, 0, GTAVI_DEPART_WHY_JOIN_FAILED, 0);  // deletes it (spawned)
    gtavi_psp_finish(m, GTAVI_ACTOR_R_NO_GROUP);
    return;
  }
  gtavi_psp_finish(m, GTAVI_ACTOR_R_NONE);  // the join's check reports SPAWNED next tick
}

// The creator's request: model, position, heading in radians, and the game's defaults for the rest.
// The owner id (+0xa0) stays 0.
static void gtavi_spawn_fill_request(gtavi_worker_mem* m) {
  volatile uint8_t* z = m->spawn_req;
  for (unsigned i = 0; i < sizeof(m->spawn_req); ++i) {
    z[i] = 0;
  }
  volatile uint8_t* c = m->spawn_closures;
  for (unsigned i = 0; i < sizeof(m->spawn_closures); ++i) {
    c[i] = 0;
  }
  uint8_t* r = m->spawn_req;
  __builtin_memcpy(r, &m->spawn_model, sizeof(m->spawn_model));
  gtavi_put_u32(r, 0x1c, 0xffffffffu);
  gtavi_put_f32(r, 0x20, m->spawn_pos[0]);
  gtavi_put_f32(r, 0x24, m->spawn_pos[1]);
  gtavi_put_f32(r, 0x28, m->spawn_pos[2]);
  gtavi_put_f32(r, 0x30, m->spawn_heading);
  r[0x38] = 1;
  r[0x39] = 1;
  r[0x3a] = 1;  // ground placement
  gtavi_put_u32(r, 0x3c, 0xffffffffu);
  r[0x48] = 1;
  gtavi_put_f32(r, 0x54, 3.0f);
  gtavi_put_u32(r, 0x58, 9u);  // inline-vector capacity (not read by the creator)
  gtavi_put_u32(r, 0xa4, 0xffffffffu);
}

// A replacement pool can have the same capacity. Its slots are not in this snapshot.
static const uint8_t* s_spawn_entries;
static const uint32_t* s_spawn_flags;

// Snapshot the packed id of every occupied slot (0 = free) before the create.
static int gtavi_spawn_snapshot(gtavi_worker_mem* m) {
  gtavi_veh_pool pool;
  if (!gtavi_veh_pool_get(m, &pool) || pool.cap > GTAVI_SPAWN_SNAP_MAX) {
    return 0;
  }
  m->spawn_snap_cap = pool.cap;
  s_spawn_entries = pool.entries;
  s_spawn_flags = pool.flags;
  for (uint32_t i = 0; i < pool.cap; ++i) {
    m->spawn_snap[i] =
        gtavi_veh_pool_occupied(&pool, i)
            ? *(const uint32_t*)(gtavi_veh_pool_entity(&pool, i) + GTAVI_ENTITY_ID_OFFSET)
            : 0;
  }
  return 1;
}

// One pool-diff pass: a slot occupied now whose id differs from the snapshot, holding a constructed
// vehicle of our model and population type near the requested spot. Returns 1 once the same (slot,
// id) held on two frames.
static int gtavi_spawn_find(gtavi_worker_mem* m, const gtavi_veh_pool* pool) {
  for (uint32_t i = 0; i < pool->cap; ++i) {
    if (!gtavi_veh_pool_occupied(pool, i)) {
      continue;
    }
    const uint8_t* ent = gtavi_veh_pool_entity(pool, i);
    const uint32_t id = *(const uint32_t*)(ent + GTAVI_ENTITY_ID_OFFSET);
    if (id == m->spawn_snap[i] || ent[GTAVI_ENTITY_TYPE_OFFSET] != GTAVI_ENTITY_TYPE_VEHICLE ||
        gtavi_entity_model_raw(ent) != m->spawn_model) {
      continue;
    }
    const float* pos = (const float*)(ent + GTAVI_ENTITY_POS_OFFSET);
    const int16_t* sector = (const int16_t*)(ent + 0x7c);
    const float x = pos[0] + (float)sector[0] * 32.0f;
    const float y = pos[1] + (float)sector[1] * 32.0f;
    if (!(gtavi_absf(x - m->spawn_pos[0]) <= GTAVI_SPAWN_MATCH_METRES &&
          gtavi_absf(y - m->spawn_pos[1]) <= GTAVI_SPAWN_MATCH_METRES)) {
      continue;
    }
    m->spawn_pop_field = gtavi_entity_pop_field(ent);  // kept when nothing is found: it says why
    if (m->spawn_pop_field != GTAVI_SPAWN_POP) {
      continue;
    }
    if (m->spawn_found_seen && m->spawn_found_slot == i && m->spawn_found_id == id) {
      return 1;
    }
    m->spawn_found_slot = i;
    m->spawn_found_id = id;
    m->spawn_found_seen = 1;
    return 0;
  }
  m->spawn_found_seen = 0;
  return 0;
}

// A spawned supercar raises a wanted level soon after driving off: this way of creating a car
// leaves its ownership component untouched, so the theft check takes it for stolen. Make the game's
// own clean-car calls once, in the frame the spawn is found, then read the stolen bit back.
static void gtavi_spawn_clean_tracker(gtavi_worker_mem* m) {
  m->spawn_clean_calls = 0;
  if (GTAVI_NAT(m, SET_VEHICLE_INFLUENCES_WANTED_LEVEL)) {
    GTAVI_ECALL1(m, SET_VEHICLE_INFLUENCES_WANTED_LEVEL, m->spawn_handle, GTAVI_PLAIN, 0);
    m->spawn_clean_calls++;
  }
  if (GTAVI_NAT(m, ENTITY_CRIME_TAG)) {
    GTAVI_ECALL1(m, ENTITY_CRIME_TAG, m->spawn_handle, GTAVI_PLAIN, 0);
    m->spawn_clean_calls++;
  }
  if (GTAVI_NAT(m, SET_VEHICLE_IS_STOLEN)) {
    GTAVI_ECALL1(m, SET_VEHICLE_IS_STOLEN, m->spawn_handle, GTAVI_PLAIN, 0);
    m->spawn_clean_calls++;
  }
  if (GTAVI_NAT(m, SET_VEHICLE_HAS_BEEN_OWNED_BY_PLAYER)) {
    GTAVI_ECALL1(m, SET_VEHICLE_HAS_BEEN_OWNED_BY_PLAYER, m->spawn_handle, GTAVI_PLAIN, 1);
    m->spawn_clean_calls++;
  }
  m->spawn_stolen_after =
      GTAVI_NAT(m, IS_VEHICLE_STOLEN)
          ? gtavi_ret_bool(GTAVI_ECALL0(m, IS_VEHICLE_STOLEN, m->spawn_handle, GTAVI_PLAIN))
          : -1;
}

// Spawn Options in the frame the vehicle is found, after the theft clean-up and the seat. Delete
// Previous marks the spawn before this one, to be deleted once the player is out of it. Engine On
// starts the new car with (1, 1, 0), as the game's scripts do. Spawn Color waits until the player
// drives the car, then goes through the paint request bound to it.
static void gtavi_spawn_options(gtavi_worker_mem* m, const uint64_t prev[2]) {
  if (m->spawn_delete_prev && (prev[0] || prev[1]) && !gtavi_same_veh(prev, m->spawn_handle)) {
    for (int32_t i = 0; i < GTAVI_SPAWN_LIST_MAX; ++i) {
      if (gtavi_spawned_used(&m->spawn_list[i]) && gtavi_same_veh(m->spawn_list[i].handle, prev)) {
        m->spawn_retire_mask |= 1u << i;
        gtavi_previous_report(m, GTAVI_PREV_NONE);
      }
    }
  }
  m->spawn_paint_result = GTAVI_SPAWN_PAINT_NONE;
  m->spawn_paint_wait = 0;
  m->spawn_untrack_result = GTAVI_SPAWN_PAINT_NONE;
  m->spawn_untrack_wait = 0;
  if (m->spawn_seatless) {
    return;
  }
  if (m->spawn_engine_on && GTAVI_NAT(m, SET_VEHICLE_ENGINE_ON)) {
    GTAVI_ECALL3(m, SET_VEHICLE_ENGINE_ON, m->spawn_handle, GTAVI_PLAIN, 1, 1, 0);
    m->spawn_engine_calls++;
  }
  if (m->spawn_paint_index >= 0 && m->spawn_paint_index < GTAVI_PAINT_COLOUR_COUNT &&
      !m->spawn_for_build && gtavi_spawn_paint_current(m)) {
    m->spawn_paint_veh[0] = m->spawn_handle[0];
    m->spawn_paint_veh[1] = m->spawn_handle[1];
    m->spawn_paint_wait = GTAVI_SPAWN_PAINT_WAIT_FRAMES;
    m->spawn_paint_result = GTAVI_SPAWN_PAINT_WAITING;
  }
  if (m->spawn_untrack && gtavi_spawn_option_owner(m)) {
    m->spawn_untrack_veh[0] = m->spawn_handle[0];
    m->spawn_untrack_veh[1] = m->spawn_handle[1];
    m->spawn_untrack_wait = GTAVI_SPAWN_PAINT_WAIT_FRAMES;
  }
}

// Remove Tracker on Spawn: once the player drives the new spawn and no other change is under way
// (Spawn Color goes first), send the ordinary Remove Tracker request for that car. The tracker
// worker checks everything again; "no tracker fitted" ends it without a toast.
static void gtavi_spawn_untrack_step(gtavi_worker_mem* m) {
  if (!m->spawn_untrack_wait) {
    return;
  }
  if (!m->spawn_untrack || m->spawn_result == GTAVI_SPAWN_R_DRIVER_UNKNOWN ||
      !gtavi_spawn_option_owner(m)) {
    gtavi_spawn_untrack_end(m, GTAVI_SPAWN_PAINT_SKIPPED);
    return;
  }
  uint64_t v[2];
  uint64_t h[2];
  if (m->spawn_state != GTAVI_SPAWN_SEAT && !m->spawn_paint_wait && !gtavi_user_change_busy(m) &&
      GTAVI_NAT(m, GET_PED_IN_VEHICLE_SEAT) && gtavi_player_using(m, v) &&
      gtavi_same_veh(v, m->spawn_untrack_veh) && gtavi_player_handle(m, h)) {
    uint64_t driver[2];
    gtavi_vehicle_driver(m, v, driver);
    if (gtavi_same_veh(driver, h) && gtavi_same_veh(h, m->played_identity.observed.h)) {
      m->tracker_req_veh[0] = v[0];
      m->tracker_req_veh[1] = v[1];
      m->tracker_from_spawn = 1;
      m->tracker_request = 1;
      m->spawn_untrack_wait = 0;
      m->spawn_untrack_result = GTAVI_SPAWN_PAINT_POSTED;
      return;
    }
  }
  if (--m->spawn_untrack_wait == 0) {
    gtavi_spawn_untrack_end(m, GTAVI_SPAWN_PAINT_EXPIRED);
    gtavi_worker_toast(m, GTAVI_TOAST_WARN, "Time ran out before tracker removal");
  }
}

// Spawn Color: send the primary paint request once the player drives the spawn, because painting
// needs the driver, at most GTAVI_SPAWN_PAINT_WAIT_FRAMES after the find; otherwise drop it. The
// paint worker checks everything again and refuses any other vehicle.
static void gtavi_spawn_paint_step(gtavi_worker_mem* m) {
  if (!m->spawn_paint_wait) {
    return;
  }
  // A deliberate paint or build on this car wins even after the paint slot becomes free again.
  if (m->spawn_result == GTAVI_SPAWN_R_DRIVER_UNKNOWN || !gtavi_spawn_paint_current(m) ||
      (m->paint_request && gtavi_same_veh(m->paint_req_veh, m->spawn_paint_veh)) ||
      ((m->paint_request == GTAVI_PAINT_REQ_BODY_COLOUR ||
        m->paint_request == GTAVI_PAINT_REQ_BODY_FINISH) &&
       gtavi_same_veh(m->paint_bundle_veh, m->spawn_paint_veh)) ||
      (m->vpb_active && gtavi_same_veh(m->vpb_veh, m->spawn_paint_veh)) ||
      (m->paint_pv_state != GTAVI_PPV_IDLE &&
       gtavi_same_veh(m->paint_pv_veh, m->spawn_paint_veh))) {
    gtavi_spawn_paint_end(m, GTAVI_SPAWN_PAINT_SKIPPED);
    return;
  }
  uint64_t v[2];
  uint64_t h[2];
  if (m->spawn_state != GTAVI_SPAWN_SEAT && !gtavi_user_change_busy(m) &&
      GTAVI_NAT(m, GET_PED_IN_VEHICLE_SEAT) && gtavi_player_using(m, v) &&
      gtavi_same_veh(v, m->spawn_paint_veh) && gtavi_player_handle(m, h)) {
    uint64_t driver[2];
    gtavi_vehicle_driver(m, v, driver);
    if (gtavi_same_veh(driver, h) && gtavi_same_veh(h, m->played_identity.observed.h)) {
      const uint8_t* ent = gtavi_spawn_option_entity(m, v);
      if (!ent) {
        gtavi_spawn_paint_end(m, GTAVI_SPAWN_PAINT_SKIPPED);
        return;
      }
      // A later drive can satisfy Spawn Inside even after its short verification window.
      m->spawn_result = GTAVI_SPAWN_R_DONE;
      m->paint_restore_req_ent = (uintptr_t)ent;
      m->paint_req_id = m->spawn_found_id;
      m->paint_req_zone = 0;
      m->paint_req_index = m->spawn_paint_index;
      m->paint_req_veh[0] = v[0];
      m->paint_req_veh[1] = v[1];
      m->paint_request = GTAVI_PAINT_REQ_SET;
      m->spawn_paint_wait = 0;
      m->spawn_paint_result = GTAVI_SPAWN_PAINT_POSTED;
      return;
    }
  }
  if (--m->spawn_paint_wait == 0) {
    gtavi_spawn_paint_end(m, GTAVI_SPAWN_PAINT_EXPIRED);
  }
}

static int gtavi_spawn_placement(gtavi_worker_mem* m, float p[3], float f[3], float* heading) {
  uint64_t h[2];
  if (!gtavi_spawn_option_owner(m) || !gtavi_player_handle(m, h) ||
      !gtavi_same_veh(h, m->played_identity.observed.h)) {
    return 0;
  }
  const uint64_t* from = m->spawn_bare ? m->trl_truck : h;
  if (!(from[0] || from[1]) || !gtavi_spawn_position(m, from, p) ||
      !gtavi_spawn_forward(m, from, f) || !GTAVI_NAT(m, GET_ENTITY_HEADING)) {
    return 0;
  }
  *heading = bits_f32((uint32_t)GTAVI_ECALL0(m, GET_ENTITY_HEADING, from, GTAVI_PLAIN));
  return *heading >= 0.0f && *heading <= 6.28318531f;
}

GTAVI_SHARED void gtavi_worker_spawn(gtavi_worker_mem* m) {
  if (m->release_all) {
    m->spawn_request = 0;
    if (m->spawn_paint_wait) {
      gtavi_spawn_paint_end(m, GTAVI_SPAWN_PAINT_SKIPPED);
    }
    m->spawn_untrack_wait = 0;  // nor a pending Remove Tracker on Spawn
    if (m->spawn_state == GTAVI_SPAWN_SEAT) {
      m->enter_request = 0;
      gtavi_spawn_finish(m, GTAVI_SPAWN_R_OPTIONS_STOPPED);
    } else if (m->spawn_state != GTAVI_SPAWN_IDLE) {
      gtavi_spawn_finish(m, GTAVI_SPAWN_R_STOPPED);
    }
    return;
  }
  if (m->spawn_state == GTAVI_SPAWN_SEAT) {
    const int32_t result = gtavi_spawn_driver_step(m);
    if (result) {
      gtavi_spawn_finish(m, result);
    }
  } else {
    gtavi_enter_last_spawn_step(m);
  }
  gtavi_spawn_paint_step(m);
  gtavi_spawn_untrack_step(m);
  uint64_t h[2];
  switch (m->spawn_state) {
    case GTAVI_SPAWN_SEAT:
      return;
    case GTAVI_SPAWN_IDLE: {
      const uint64_t model = m->spawn_request;
      if (!model) {
        return;
      }
      m->spawn_request = 0;
      m->spawn_bare = m->spawn_bare_req;
      m->spawn_bare_req = 0;
      m->spawn_seatless = m->spawn_seatless_req;
      m->spawn_seatless_req = 0;
      if (gtavi_spawn_unavailable(m)) {
        m->spawn_result = GTAVI_SPAWN_R_DISABLED;
        m->spawn_result_tick = m->tick_count;
        return;
      }
      if (!gtavi_player_ped_ptr(m) || !gtavi_player_handle(m, h) ||
          !GTAVI_NAT(m, GET_ENTITY_COORDS) || !GTAVI_NAT(m, GET_ENTITY_FORWARD_VECTOR) ||
          !GTAVI_NAT(m, GET_ENTITY_HEADING)) {
        m->spawn_result = GTAVI_SPAWN_R_NOT_READY;
        m->spawn_result_tick = m->tick_count;
        return;
      }
      if (m->spawn_tracked >= GTAVI_SPAWN_LIST_MAX) {
        gtavi_spawn_prune(m, 1);  // forget the ones the game removed
      }
      if (m->spawn_tracked >= GTAVI_SPAWN_LIST_MAX) {
        // Never spawn a vehicle the list could not track (it could never be deleted).
        m->spawn_result = GTAVI_SPAWN_R_FULL;
        m->spawn_result_tick = m->tick_count;
        gtavi_worker_toast(m, GTAVI_TOAST_WARN, k_spawn_why[GTAVI_SPAWN_R_FULL]);
        return;
      }
      if (gtavi_stream_begin(m, model, GTAVI_STREAM_KIND_VEHICLE) != GTAVI_STREAM_R_NONE) {
        m->spawn_result = GTAVI_SPAWN_R_MODEL;
        m->spawn_result_tick = m->tick_count;
        return;
      }
      m->spawn_model = model;
      m->spawn_state = GTAVI_SPAWN_STREAM;
      m->spawn_frames = 0;
      m->spawn_result = GTAVI_SPAWN_R_NONE;
      return;
    }
    case GTAVI_SPAWN_STREAM: {
      const int32_t st = m->stream_state;  // polled by gtavi_stream_poll each tick
      if (st == GTAVI_STREAM_IDLE) {
        gtavi_spawn_finish(m, GTAVI_SPAWN_R_MODEL);  // timed out (the poll released it)
        return;
      }
      if (st != GTAVI_STREAM_READY) {
        return;
      }
      float p[3], f[3], hrad;
      if (!gtavi_spawn_placement(m, p, f, &hrad)) {
        // The stream's own timeout ends once the model is ready.
        if (++m->spawn_frames >= GTAVI_STREAM_TIMEOUT_FRAMES) {
          gtavi_spawn_finish(m, GTAVI_SPAWN_R_NOT_READY);
        }
        return;
      }
      // Ahead of the player, facing the same way. A trailer (bare spawn) is placed from the towing
      // vehicle's own centre and heading, as stock stages one (tractor position - 5 x forward).
      const float px = p[0], py = p[1], pz = p[2], fx = f[0], fy = f[1], fz = f[2];
      const float ahead = m->spawn_ahead_m ? (float)m->spawn_ahead_m : GTAVI_SPAWN_AHEAD_METRES;
      m->spawn_pos[0] = px + fx * ahead;
      m->spawn_pos[1] = py + fy * ahead;
      // At the ground the player stands on. A trailer follows the towing vehicle's full
      // forward vector, as stock's packed 3-D subtract does (on a grade it sits below).
      m->spawn_pos[2] = m->spawn_bare ? pz + fz * ahead : pz - GTAVI_ROOT_DROP_M;
      // already in radians (converting it from degrees makes cars face about 0)
      m->spawn_heading = hrad;
      gtavi_spawn_fill_request(m);
      m->spawn_state = GTAVI_SPAWN_CREATE;
      m->spawn_frames = 0;
      return;
    }
    case GTAVI_SPAWN_CREATE: {
      // The game can refuse for a while: what is here already when it accepts is never our spawn.
      if (!gtavi_spawn_snapshot(m)) {
        gtavi_spawn_finish(m, GTAVI_SPAWN_R_POOL);  // refused before anything was created
        return;
      }
      // The creator, under the native mutex, like the stock wrapper. Statuses 1-3 have no side
      // effects; status 5 submitted a request and must never be repeated.
      int32_t status = 0;
      gtavi_native_lock(m);
      const int32_t ret =
          gtavi_game_veh_create(m->veh_create_fn, m->spawn_req, m->spawn_closures, &status);
      gtavi_native_unlock(m);
      m->spawn_status = status;
      if (status == 5) {
        m->spawn_req_id = ret;
        m->spawn_state = GTAVI_SPAWN_FIND;
        m->spawn_frames = 0;
        m->spawn_found_seen = 0;
        m->spawn_pop_field = -1;
      } else if (status != 1 || ++m->spawn_frames >= GTAVI_SPAWN_CREATE_RETRY_FRAMES) {
        gtavi_spawn_finish(m, GTAVI_SPAWN_R_REFUSED);
      }
      return;
    }
    case GTAVI_SPAWN_FIND:
    case GTAVI_SPAWN_FIND_STOPPED: {
      gtavi_veh_pool pool;
      if (!gtavi_spawn_option_owner(m) || !gtavi_veh_pool_get(m, &pool) ||
          pool.cap != m->spawn_snap_cap || pool.entries != s_spawn_entries ||
          pool.flags != s_spawn_flags) {
        gtavi_spawn_finish(m, GTAVI_SPAWN_R_NOT_FOUND);
        return;
      }
      if (!gtavi_spawn_find(m, &pool)) {
        if (++m->spawn_frames >= GTAVI_SPAWN_FIND_FRAMES) {
          gtavi_spawn_finish(m, GTAVI_SPAWN_R_NOT_FOUND);  // a vehicle may still appear, unowned
        }
        return;
      }
      uint64_t prev[2] = {m->spawn_handle[0], m->spawn_handle[1]};  // the last spawn
      uint32_t guid[4] = {0, 0, 0, 0};
      const uint8_t* ent = gtavi_veh_pool_entity(&pool, m->spawn_found_slot);
      gtavi_game_guid(m->entity_guid_fn, ent, guid, 2);
      m->spawn_handle[0] = (uint64_t)guid[0] | ((uint64_t)guid[1] << 32);
      m->spawn_handle[1] = (uint64_t)guid[2] | ((uint64_t)guid[3] << 32);
      m->spawn_count++;
      // Telemetry for the delete path (a claim can leave it in place), then track it.
      m->spawn_pop_field = gtavi_entity_pop_field(ent);
      m->spawn_script_ext = gtavi_entity_script_ext(m, ent);
      m->spawn_mission = GTAVI_NAT(m, IS_ENTITY_A_MISSION_ENTITY)
                             ? gtavi_ret_bool(GTAVI_ECALL0(m, IS_ENTITY_A_MISSION_ENTITY,
                                                           m->spawn_handle, GTAVI_PLAIN))
                             : -1;
      gtavi_spawn_track(m, ent, m->spawn_found_slot);
      const int stopped = m->spawn_state == GTAVI_SPAWN_FIND_STOPPED;
      if (!stopped) gtavi_spawn_clean_tracker(m);
      if (m->spawn_bare) {
        // A trailer for Hitch a Trailer: tracked (Delete Spawned removes it), but no seat, no Spawn
        // Options, and the last spawn stays the car before it (Delete Previous, Enter Last Spawn).
        m->trl_trailer[0] = m->spawn_handle[0];
        m->trl_trailer[1] = m->spawn_handle[1];
        m->trl_spawned = 1;
        m->spawn_handle[0] = prev[0];
        m->spawn_handle[1] = prev[1];
        gtavi_spawn_finish(m, stopped ? GTAVI_SPAWN_R_OPTIONS_STOPPED : GTAVI_SPAWN_R_DONE);
        return;
      }
      if (m->spawn_last_player != m->spawn_player_id) {
        prev[0] = prev[1] = 0;  // another character's, who may still sit in it: not deleted
      }
      m->spawn_last_player = m->spawn_player_id;
      m->spawn_last_seatless = m->spawn_seatless;
      if (stopped) {
        gtavi_spawn_finish(m, GTAVI_SPAWN_R_OPTIONS_STOPPED);
        return;
      }
      const int32_t result = (m->spawn_seat || m->spawn_for_build) && !m->spawn_seatless
                                 ? gtavi_spawn_driver_step(m)
                                 : GTAVI_SPAWN_R_DONE;
      gtavi_spawn_options(m, prev);
      gtavi_spawn_finish(m, result);
      return;
    }
    default:
      gtavi_spawn_finish(m, GTAVI_SPAWN_R_STOPPED);
      return;
  }
}

GTAVI_SHARED uint32_t gtavi_psp_task(const void* user) {
  return ((const gtavi_worker_mem*)user)->psp_task;
}
GTAVI_SHARED uint64_t gtavi_psp_task_hash_expect(const void* user) {
  return ((const gtavi_worker_mem*)user)->psp_task_hash_expect;
}

GTAVI_SHARED void gtavi_spawning_drop(gtavi_worker_mem* m) {
  m->del_request = 0;  // no deletion after retirement was requested
}
