// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) RaringM
// Get In: puts the player in the driver's seat of the vehicle looked at or just spawned, and reads
// back that they arrived.

#include "menu/core/worker_internal.h"
#include "menu/features/people/people.h"
#include "menu/features/player/player.h"
#include "menu/features/spawning/spawning.h"
#include "menu/features/vehicle/vehicle.h"

static uint32_t gtavi_enter_id(uint64_t ptr) {
  return *(const uint32_t*)(uintptr_t)(ptr + GTAVI_ENTITY_ID_OFFSET);
}

static int gtavi_enter_stopping(const gtavi_worker_mem* m) {
  return m->release_all || gtavi_all_off_selects(m, GTAVI_RELEASE_STOP);
}

static void gtavi_enter_begin(gtavi_worker_mem* m, int32_t source) {
  m->enter_source = source;
  m->enter_player = gtavi_player_ped_ptr(m);
  m->enter_player_id = m->enter_player ? gtavi_enter_id(m->enter_player) : 0;
  m->enter_to_cab = 0;
  m->enter_result = GTAVI_ENTER_R_NONE;
  m->enter_request = 1;
}

static void gtavi_enter_spawn_begin(gtavi_worker_mem* m, int32_t source, uint32_t id) {
  m->enter_vehicle_id = id;
  m->enter_veh[0] = m->spawn_handle[0];
  m->enter_veh[1] = m->spawn_handle[1];
  gtavi_enter_begin(m, source);
}

void gtavi_feature_enter_last_spawn(int row, int32_t value, void* user) {
  (void)row;
  (void)value;
  gtavi_worker_mem* m = (gtavi_worker_mem*)user;
  if (m && !gtavi_enter_stopping(m) && !m->enter_request && !gtavi_spawn_busy(m)) {
    const gtavi_spawned_veh* e = gtavi_spawn_record(m, m->spawn_handle);
    if (!e || m->spawn_last_seatless) {
      return;
    }
    gtavi_enter_spawn_begin(m, GTAVI_ENTER_SRC_SPAWN, e->id);
  }
}

void gtavi_feature_enter_last_vehicle(int row, int32_t value, void* user) {
  (void)row;
  (void)value;
  gtavi_worker_mem* m = (gtavi_worker_mem*)user;
  if (m && !gtavi_enter_stopping(m) && !m->enter_request) {
    gtavi_enter_begin(m, GTAVI_ENTER_SRC_LAST);
  }
}

const char* gtavi_need_last_vehicle(void* user) {
  const gtavi_worker_mem* m = user;
  return m && m->enter_request && m->enter_source != GTAVI_ENTER_SRC_LAST ? "Getting in" : 0;
}

// Enter Last Spawn: the menu's latest spawn, if still tracked and alive and nobody else drives it,
// gets the player in its driver's seat (the spawn path's own seat call). The result is the seat
// readback, not the request.
const char* gtavi_need_last_spawn(void* user) {
  const gtavi_worker_mem* m = (const gtavi_worker_mem*)user;
  if (!m || !m->spawn_enabled) {
    return "Not in this build";
  }
  if (m->enter_request) {
    return m->enter_source == GTAVI_ENTER_SRC_SPAWN ? 0 : "Getting in";
  }
  if (gtavi_spawn_busy(m)) {
    return "Another vehicle is spawning";
  }
  if (!gtavi_spawn_is_ours(m, m->spawn_handle)) {
    return "No vehicle spawned";
  }
  if (m->spawn_last_seatless) {
    return "No driver's seat";
  }
  if (gtavi_same_veh(m->cur_veh, m->spawn_handle)) {
    return "You are in it";
  }
  return 0;
}

int gtavi_status_enter_last_spawn(void* user) {
  const gtavi_worker_mem* m = (const gtavi_worker_mem*)user;
  if (!m) {
    return GTAVI_STATUS_NONE;
  }
  if (m->enter_source != GTAVI_ENTER_SRC_SPAWN || !gtavi_same_veh(m->enter_veh, m->spawn_handle)) {
    return GTAVI_STATUS_NONE;  // Enter Last Vehicle's request: shown on its own row
  }
  if (m->enter_request) {
    return GTAVI_STATUS_PENDING;
  }
  if (!m->enter_result || !gtavi_recent(m, m->enter_result_tick)) {
    return GTAVI_STATUS_NONE;
  }
  return m->enter_result == GTAVI_ENTER_R_DONE || m->enter_result == GTAVI_ENTER_R_IN_IT
             ? GTAVI_STATUS_DONE
             : GTAVI_STATUS_FAILED;
}

static void gtavi_enter_op(const gtavi_worker_mem* m, int32_t source, gtavi_op_state* out) {
  gtavi_op_set(out, GTAVI_STATUS_NONE, 0);
  if (!m || m->enter_source != source) {
    return;
  }
  if (m->enter_request) {
    out->status = GTAVI_STATUS_PENDING;
    return;
  }
  if (!m->enter_result || !gtavi_recent(m, m->enter_result_tick)) {
    return;
  }
  static const char* const k_text[] = {0,
                                       0,
                                       "Your last vehicle is gone",
                                       "Someone else is driving it",
                                       "Could not get you in",
                                       "Not in this build",
                                       "No last vehicle",
                                       "You are already in it",
                                       "Not the driver",
                                       "Character changed"};
  const int32_t r = m->enter_result;
  out->status = r == GTAVI_ENTER_R_DONE    ? GTAVI_STATUS_DONE
                : r == GTAVI_ENTER_R_IN_IT ? GTAVI_STATUS_CANCELLED
                                           : GTAVI_STATUS_FAILED;
  out->text = r > 0 && r <= GTAVI_ENTER_R_CHANGED ? k_text[r] : 0;
  if (source == GTAVI_ENTER_SRC_LOOKED && r == GTAVI_ENTER_R_GONE) {
    out->text = "That vehicle is no longer there";
  }
  if (source == GTAVI_ENTER_SRC_LOOKED && m->enter_to_cab && r == GTAVI_ENTER_R_DONE) {
    out->text = "In the cab towing that trailer";
  }
}

void gtavi_enter_last_vehicle_op(const gtavi_menu_item* it, gtavi_op_state* out, void* user) {
  (void)it;
  gtavi_enter_op((const gtavi_worker_mem*)user, GTAVI_ENTER_SRC_LAST, out);
}

void gtavi_enter_looked_at_op(void* user, gtavi_op_state* out) {
  gtavi_enter_op((const gtavi_worker_mem*)user, GTAVI_ENTER_SRC_LOOKED, out);
}

static void gtavi_enter_report(gtavi_worker_mem* m, int32_t r) {
  m->enter_request = 0;
  m->enter_result = r;
  m->enter_result_tick = m->tick_count ? m->tick_count : 1u;
  if (m->enter_source == GTAVI_ENTER_SRC_INSIDE) {
    return;  // one receipt, on the spawn
  }
  if (m->enter_source == GTAVI_ENTER_SRC_SPAWN &&
      (r == GTAVI_ENTER_R_DONE || r == GTAVI_ENTER_R_IN_IT) &&
      (m->spawn_result == GTAVI_SPAWN_R_UNSEATED || m->spawn_result == GTAVI_SPAWN_R_PASSENGER) &&
      m->enter_vehicle_id == m->spawn_found_id && gtavi_spawn_option_owner(m) &&
      gtavi_same_veh(m->played_identity.observed.h, m->enter_ped)) {
    m->spawn_result = GTAVI_SPAWN_R_DONE;  // retire the retry advice, not the color result
  }
  // 0: no notice (nothing asked, or a result only the other rows give)
  static const char* const k_why[] = {
      [GTAVI_ENTER_R_NONE] = 0,
      [GTAVI_ENTER_R_DONE] = "In your last spawn",
      [GTAVI_ENTER_R_GONE] = "Your last spawn is gone",
      [GTAVI_ENTER_R_TAKEN] = "Someone else is driving it",
      [GTAVI_ENTER_R_FAILED] = "Could not get you in",
      [GTAVI_ENTER_R_NOT_READY] = "Could not get you in",
      [GTAVI_ENTER_R_NO_LAST] = 0,
      [GTAVI_ENTER_R_IN_IT] = "You are already in it",
      [GTAVI_ENTER_R_PASSENGER] = "Not the driver",
      [GTAVI_ENTER_R_CHANGED] = "Character changed",
  };
  if (m->enter_source != GTAVI_ENTER_SRC_SPAWN) {
    if (r == GTAVI_ENTER_R_DONE) {
      gtavi_worker_toast(m, GTAVI_TOAST_SUCCESS,
                         m->enter_source == GTAVI_ENTER_SRC_LAST ? "In your last vehicle"
                         : m->enter_to_cab                       ? "In the cab towing that trailer"
                                                                 : "In the driver's seat");
    }
    return;  // refusals show on the row (gtavi_enter_*_op)
  }
  if (k_why[r]) {
    gtavi_worker_toast(m,
                       r == GTAVI_ENTER_R_DONE    ? GTAVI_TOAST_SUCCESS
                       : r == GTAVI_ENTER_R_IN_IT ? GTAVI_TOAST_INFO
                                                  : GTAVI_TOAST_WARN,
                       k_why[r]);
  }
}

// The vehicle towing trailer t (CVehicle* tptr), from the pool's vehicles within
// GTAVI_ENTER_CAB_RADIUS_M whose PEER reads t. 1 = found into cab.
static int gtavi_enter_cab_of(gtavi_worker_mem* m, const uint64_t t[2], uint64_t tptr,
                              uint64_t cab[2]) {
  gtavi_veh_pool pool;
  if (!tptr || !m->entity_guid_fn || !GTAVI_NAT(m, IS_VEHICLE_ATTACHED_TO_TRAILER) ||
      !GTAVI_NAT(m, GET_VEHICLE_TRAILER_VEHICLE) || !gtavi_veh_pool_get(m, &pool)) {
    return 0;
  }
  const uint8_t* te = (const uint8_t*)(uintptr_t)tptr;
  const float* tp = (const float*)(te + GTAVI_ENTITY_POS_OFFSET);
  const int16_t* ts = (const int16_t*)(te + 0x7c);
  const float tx = tp[0] + (float)ts[0] * 32.0f, ty = tp[1] + (float)ts[1] * 32.0f;
  const float r2 = GTAVI_ENTER_CAB_RADIUS_M * GTAVI_ENTER_CAB_RADIUS_M;
  int asked = 0;
  for (uint32_t i = 0; i < pool.cap && asked < GTAVI_ENTER_CAB_CHECKS; ++i) {
    if (!gtavi_veh_pool_occupied(&pool, i)) {
      continue;
    }
    const uint8_t* ent = gtavi_veh_pool_entity(&pool, i);
    if (ent == te || ent[GTAVI_ENTITY_TYPE_OFFSET] != GTAVI_ENTITY_TYPE_VEHICLE) {
      continue;
    }
    const float* pos = (const float*)(ent + GTAVI_ENTITY_POS_OFFSET);
    const int16_t* sec = (const int16_t*)(ent + 0x7c);
    const float dx = pos[0] + (float)sec[0] * 32.0f - tx, dy = pos[1] + (float)sec[1] * 32.0f - ty;
    if (!(dx * dx + dy * dy <= r2)) {
      continue;
    }
    uint32_t guid[4] = {0, 0, 0, 0};
    gtavi_game_guid(m->entity_guid_fn, ent, guid, 2);
    const uint64_t h[2] = {(uint64_t)guid[0] | ((uint64_t)guid[1] << 32),
                           (uint64_t)guid[2] | ((uint64_t)guid[3] << 32)};
    if ((!h[0] && !h[1]) || gtavi_entity_addr(m, h) != (uint64_t)(uintptr_t)ent) {
      continue;
    }
    asked++;
    uint64_t peer[2];
    if (gtavi_trl_attached(m, h) && gtavi_trl_peer(m, h, peer) && gtavi_same_veh(peer, t)) {
      cab[0] = h[0];
      cab[1] = h[1];
      return 1;
    }
  }
  return 0;
}

static int gtavi_enter_spawn_source(const gtavi_worker_mem* m) {
  return m->enter_source == GTAVI_ENTER_SRC_SPAWN || m->enter_source == GTAVI_ENTER_SRC_INSIDE;
}

static int gtavi_enter_target(gtavi_worker_mem* m, int bind) {
  const uint64_t* v = m->enter_veh;
  const gtavi_spawned_veh* e = gtavi_spawn_record(m, v);
  const int spawn = gtavi_enter_spawn_source(m);
  if (spawn && (!e || e->id != m->enter_vehicle_id || !gtavi_same_veh(v, m->spawn_handle))) {
    return 0;
  }
  // The story exemption must never follow a stale spawn handle into a replacement vehicle.
  const uint8_t* ent = e ? gtavi_spawn_entity(m, e) : gtavi_entity_ptr(m, v);
  const uint64_t ptr = (uint64_t)(uintptr_t)ent;
  if (!ent || ent[GTAVI_ENTITY_TYPE_OFFSET] != GTAVI_ENTITY_TYPE_VEHICLE ||
      (!bind && (ptr != m->enter_ptr || gtavi_enter_id(ptr) != m->enter_vehicle_id)) ||
      !gtavi_entity_exists(m, v)) {
    return 0;
  }
  const uint64_t model = GTAVI_ECALL0(m, GET_ENTITY_MODEL, v, GTAVI_PLAIN);
  if (!model || (e && model != e->model) || (!bind && model != m->enter_model)) {
    return 0;
  }
  if (bind) {
    m->enter_ptr = ptr;
    m->enter_vehicle_id = gtavi_enter_id(ptr);
    m->enter_model = model;
  }
  return 1;
}

GTAVI_SHARED void gtavi_enter_last_spawn_step(gtavi_worker_mem* m) {
  if (!m->enter_request) {
    return;
  }
  uint64_t h[2];
  const int last = m->enter_source == GTAVI_ENTER_SRC_LAST;
  const int looked = m->enter_source == GTAVI_ENTER_SRC_LOOKED;
  if (gtavi_enter_stopping(m)) {
    m->enter_request = 0;
    return;
  }
  const int start = m->enter_request == 1;
  const int spawn = gtavi_enter_spawn_source(m);
  if ((spawn && !m->spawn_enabled) || (start && last && !GTAVI_NAT(m, GET_PLAYERS_LAST_VEHICLE)) ||
      !m->entity_resolver || !GTAVI_NAT(m, GET_ENTITY_MODEL) || !GTAVI_NAT(m, DOES_ENTITY_EXIST) ||
      !GTAVI_NAT(m, GET_PED_IN_VEHICLE_SEAT) || !GTAVI_NAT(m, SET_PED_INTO_VEHICLE) ||
      !GTAVI_NAT(m, GET_VEHICLE_PED_IS_USING) || !GTAVI_NAT(m, GET_PLAYER_PED)) {
    gtavi_enter_report(m, GTAVI_ENTER_R_NOT_READY);
    return;
  }
  if ((m->enter_source == GTAVI_ENTER_SRC_INSIDE && !gtavi_spawn_option_owner(m)) ||
      !m->enter_player || gtavi_player_ped_ptr(m) != m->enter_player ||
      gtavi_enter_id(m->enter_player) != m->enter_player_id || !gtavi_player_handle(m, h) ||
      (!start && !gtavi_same_veh(h, m->enter_ped)) ||
      (m->enter_source == GTAVI_ENTER_SRC_INSIDE &&
       !gtavi_same_veh(h, m->played_identity.observed.h)) ||
      gtavi_entity_addr(m, h) != m->enter_player) {
    gtavi_enter_report(m, GTAVI_ENTER_R_CHANGED);
    return;
  }
  if (start) {
    m->enter_ped[0] = h[0];
    m->enter_ped[1] = h[1];
  }
  const uint64_t* v = m->enter_veh;
  if (start && last) {
    GTAVI_CALL0(m, GET_PLAYERS_LAST_VEHICLE, GTAVI_PLAIN);
    gtavi_ret_handle(m, m->enter_veh);
    if (!v[0] && !v[1]) {
      gtavi_enter_report(m, GTAVI_ENTER_R_NO_LAST);
      return;
    }
  }
  if (!gtavi_enter_target(m, start && !looked)) {
    gtavi_enter_report(m, GTAVI_ENTER_R_GONE);
    return;
  }
  if (start && looked) {
    uint64_t cab[2];
    if (gtavi_enter_cab_of(m, v, m->enter_ptr, cab)) {
      m->enter_veh[0] = cab[0];
      m->enter_veh[1] = cab[1];
      m->enter_to_cab = 1;
      m->enter_cabs++;
      if (!gtavi_enter_target(m, 1)) {
        gtavi_enter_report(m, GTAVI_ENTER_R_GONE);
        return;
      }
    }
  }
  // The context sample can predate a seat change. Being aboard alone never proves driver entry.
  uint64_t u[2], d[2];
  gtavi_ped_vehicle(m, h, u);
  gtavi_vehicle_driver(m, v, d);
  const int aboard = gtavi_same_veh(u, v);
  const int driver = gtavi_same_veh(d, h);
  if (aboard && driver) {
    gtavi_enter_report(m, start ? GTAVI_ENTER_R_IN_IT : GTAVI_ENTER_R_DONE);
    return;
  }
  const int occupied = (d[0] || d[1]) && !driver;
  if (!start) {
    if (m->tick_count - m->enter_result_tick > 15u) {
      gtavi_enter_report(m, occupied ? GTAVI_ENTER_R_TAKEN
                            : aboard ? GTAVI_ENTER_R_PASSENGER
                                     : GTAVI_ENTER_R_FAILED);
    }
    return;
  }
  if (occupied || aboard) {
    gtavi_enter_report(m, occupied ? GTAVI_ENTER_R_TAKEN : GTAVI_ENTER_R_PASSENGER);
    return;
  }
  // If only the seat sees us, wait for the vehicle reading without posting another command.
  if (!driver) {
    m->world_call.args[0] = h[0];
    m->world_call.args[1] = h[1];
    m->world_call.args[2] = v[0];
    m->world_call.args[3] = v[1];
    m->world_call.args[4] = 0xffffffffu;  // driver (-1), as the spawn's own seat call
    gtavi_invoke(m, GTAVI_N_SET_PED_INTO_VEHICLE, 5, GTAVI_PLAIN);
    gtavi_nc_teleported(m);
  }
  m->enter_request = 2;
  m->enter_result_tick = m->tick_count;
}

GTAVI_SHARED int32_t gtavi_spawn_driver_step(gtavi_worker_mem* m) {
  if (m->spawn_state == GTAVI_SPAWN_FIND) {
    if (m->enter_request) {
      return m->spawn_for_build ? GTAVI_SPAWN_R_DONE : GTAVI_SPAWN_R_UNSEATED;
    }
    gtavi_enter_spawn_begin(m, GTAVI_ENTER_SRC_INSIDE, m->spawn_found_id);
  }
  gtavi_enter_last_spawn_step(m);
  if (m->spawn_for_build) {
    // Spawn This Build owns its own wait for this exact vehicle before applying parts.
    m->enter_request = 0;
    return GTAVI_SPAWN_R_DONE;
  }
  if (m->enter_request) {
    return GTAVI_SPAWN_R_NONE;
  }
  switch (m->enter_result) {
    case GTAVI_ENTER_R_DONE:
    case GTAVI_ENTER_R_IN_IT:
      return GTAVI_SPAWN_R_DONE;
    case GTAVI_ENTER_R_PASSENGER:
      return GTAVI_SPAWN_R_PASSENGER;
    case GTAVI_ENTER_R_TAKEN:
    case GTAVI_ENTER_R_FAILED:
      return GTAVI_SPAWN_R_UNSEATED;
    default:
      return GTAVI_SPAWN_R_DRIVER_UNKNOWN;
  }
}

const char* gtavi_enter_looked_at_unavailable(void* user) {
  gtavi_worker_mem* m = (gtavi_worker_mem*)user;
  if (!m || !gtavi_la_natives(m) || !GTAVI_NAT(m, SET_PED_INTO_VEHICLE)) {
    return "Not in this build";
  }
  gtavi_la_ask(m);
  if (m->la_kind != GTAVI_LA_VEHICLE || !m->la_results) {
    return "Look at a vehicle";
  }
  if (!m->la_actionable) {
    return "Aim at it again";  // held, or seen only behind a closer surface
  }
  if (m->enter_request) {
    return "Getting in";
  }
  return 0;
}

int gtavi_enter_looked_at(void* user) {
  gtavi_worker_mem* m = (gtavi_worker_mem*)user;
  if (!m || gtavi_enter_stopping(m) || gtavi_enter_looked_at_unavailable(m)) {
    return 0;
  }
  m->enter_veh[0] = m->la.h[0];
  m->enter_veh[1] = m->la.h[1];
  m->enter_ptr = m->la.ptr;
  m->enter_model = m->la.model;
  m->enter_vehicle_id = m->la_vehicle_id;
  gtavi_enter_begin(m, GTAVI_ENTER_SRC_LOOKED);
  return 1;
}
