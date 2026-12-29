// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) RaringM
// Vehicle > Towing: spawning a trailer behind the vehicle, hitching and detaching it.

#include "menu/core/worker_internal.h"
#include "menu/features/mod_shop/mod_shop.h"
#include "menu/features/spawning/spawning.h"
#include "menu/features/vehicle/vehicle.h"

// --- Vehicle > Towing > Hitch a Trailer (vehicle.h GTAVI_TRL_*). ---

static int gtavi_trl_natives(const gtavi_worker_mem* m) {
  return GTAVI_NAT(m, ATTACH_VEHICLE_TO_TRAILER) && GTAVI_NAT(m, IS_VEHICLE_ATTACHED_TO_TRAILER) &&
         GTAVI_NAT(m, GET_VEHICLE_TRAILER_VEHICLE) && GTAVI_NAT(m, DETACH_VEHICLE_FROM_TRAILER) &&
         GTAVI_NAT(m, GET_ENTITY_MODEL);
}

static int gtavi_trl_in_vehicle(const gtavi_worker_mem* m) {
  return m->cur_veh_known && (m->cur_veh[0] || m->cur_veh[1]);
}

static __attribute__((noinline)) void gtavi_trl_end(gtavi_worker_mem* m, int32_t r) {
  m->trl_state = GTAVI_TRL_S_IDLE;
  m->trl_frames = 0;
  m->trl_wait = 0;
  m->trl_moving = 0;
  if (r == GTAVI_TRL_R_REPLACED) gtavi_worker_toast(m, GTAVI_TOAST_WARN, "Vehicle changed");
  m->trl_result = r;
  m->trl_result_tick = m->tick_count;
  m->trl_gen++;
}

// IS_ATTACHED on v: 1, 0 (a rejected vehicle also reads 0).
GTAVI_SHARED int gtavi_trl_attached(gtavi_worker_mem* m, const uint64_t v[2]) {
  return gtavi_ret_bool(GTAVI_ECALL0(m, IS_VEHICLE_ATTACHED_TO_TRAILER, v, GTAVI_PLAIN));
}

// PEER on v into out (zeroed first: the getter writes only on success). 1 when it succeeded with a
// non-empty identity.
GTAVI_SHARED int gtavi_trl_peer(gtavi_worker_mem* m, const uint64_t v[2], uint64_t out[2]) {
  uint32_t g[4];
  gtavi_zero_u32(g, 4);
  const int ok = gtavi_ret_bool(
      GTAVI_ECALL1(m, GET_VEHICLE_TRAILER_VEHICLE, v, GTAVI_PLAIN, gtavi_ptr_cell(g)));
  out[0] = (uint64_t)g[0] | ((uint64_t)g[1] << 32);
  out[1] = (uint64_t)g[2] | ((uint64_t)g[3] << 32);
  return ok && (out[0] || out[1]);
}

// 1 when v stands still. Without the speed native the wait is skipped; an unreadable speed counts
// as moving.
static int gtavi_trl_stopped(gtavi_worker_mem* m, const uint64_t v[2]) {
  if (!GTAVI_NAT(m, GET_ENTITY_SPEED)) {
    return 1;
  }
  const float sp = bits_f32((uint32_t)GTAVI_ECALL0(m, GET_ENTITY_SPEED, v, GTAVI_PLAIN));
  return sp == sp && sp <= GTAVI_TRL_STOPPED_MPS && sp >= -GTAVI_TRL_STOPPED_MPS;
}

// The towing-category item on v (the Parts reader returns -1 for a bad subject, 0 for none, else
// the item token, compared unsigned): 1 fitted (*token), 0 none, -1 unknown.
static int32_t gtavi_trl_equipment_read(gtavi_worker_mem* m, const uint64_t v[2], uint32_t* token) {
  *token = 0;
  if (!GTAVI_NAT(m, VEH_ITEM_GET_INSTALLED)) {
    return -1;
  }
  const int32_t r = gtavi_item_read(m, v, GTAVI_TRL_EQUIP_CATEGORY, 0);
  if (r == -1) {
    return -1;
  }
  if (r == 0) {
    return 0;
  }
  *token = (uint32_t)r;
  return 1;
}

// Our trailer (trl_own) while the spawn list still holds it (Delete Spawned and the existence
// prune drop it); forgotten otherwise.
static int gtavi_trl_own_valid(gtavi_worker_mem* m) {
  if (!(m->trl_own[0] || m->trl_own[1])) {
    return 0;
  }
  if (!gtavi_spawn_is_ours(m, m->trl_own)) {
    m->trl_own[0] = 0;
    m->trl_own[1] = 0;
    m->trl_own_model = 0;
    return 0;
  }
  return 1;
}

// Distance between v and our trailer in decimetres, -1 when either position is unreadable.
static int32_t gtavi_trl_own_dm(gtavi_worker_mem* m, const uint64_t v[2]) {
  float a[3], b[3];
  if (!GTAVI_NAT(m, GET_ENTITY_COORDS) || !gtavi_entity_xyz(m, v, a) ||
      !gtavi_entity_xyz(m, m->trl_own, b)) {
    return -1;
  }
  const float d = gtavi_dist3(a, b) * 10.0f;
  return d >= 0.0f && d < 1.0e8f ? (int32_t)d : -1;
}

// A press is about what the menu showed: the vehicle in use and, if the rows read one for it, its
// trailer. The worker acts only if both still hold. Otherwise a vehicle change between the press
// and the first tick would detach the new vehicle's trailer.
static void gtavi_trl_bind_press(gtavi_worker_mem* m, uint32_t req, uint32_t entry) {
  m->trl_req = req;
  m->trl_req_entry = m->trl_entry = entry;
  m->trl_rehitch = req == GTAVI_TRL_REQ_REHITCH;
  m->trl_result = GTAVI_TRL_R_NONE;
  const int in = gtavi_trl_in_vehicle(m);
  m->trl_req_veh[0] = in ? m->cur_veh[0] : 0;
  m->trl_req_veh[1] = in ? m->cur_veh[1] : 0;
  const int shown = in && gtavi_same_veh(m->trl_ctx_veh, m->cur_veh) && m->trl_ctx_attached == 1;
  m->trl_req_peer[0] = shown ? m->trl_ctx_peer[0] : 0;
  m->trl_req_peer[1] = shown ? m->trl_ctx_peer[1] : 0;
}

void gtavi_trailer_hitch_request(void* user, uint64_t model, uint32_t entry_id) {
  gtavi_worker_mem* m = (gtavi_worker_mem*)user;
  if (m && !m->release_all && model && m->trl_state == GTAVI_TRL_S_IDLE && !m->trl_req) {
    gtavi_trl_bind_press(m, GTAVI_TRL_REQ_HITCH, entry_id);
    m->trl_req_model = model;
  }
}

void gtavi_trailer_detach_request(void* user) {
  gtavi_worker_mem* m = (gtavi_worker_mem*)user;
  if (m && !m->release_all && m->trl_state == GTAVI_TRL_S_IDLE && !m->trl_req) {
    gtavi_trl_bind_press(m, GTAVI_TRL_REQ_DETACH, 0);
  }
}

void gtavi_trailer_rehitch_request(void* user) {
  gtavi_worker_mem* m = (gtavi_worker_mem*)user;
  if (m && !m->release_all && m->trl_state == GTAVI_TRL_S_IDLE && !m->trl_req) {
    gtavi_trl_bind_press(m, GTAVI_TRL_REQ_REHITCH, 0);
    m->trl_req_model = m->trl_own_model;
  }
}

static const char* gtavi_trl_common_unavailable(const gtavi_worker_mem* m) {
  if (!m || !gtavi_trl_natives(m)) {
    return "Not in this build";
  }
  if (!gtavi_trl_in_vehicle(m)) {
    return "Not in a vehicle";
  }
  if (m->trl_state != GTAVI_TRL_S_IDLE || m->trl_req) {
    return "Another trailer change is running";
  }
  return 0;
}

static int gtavi_trl_reading_current(const gtavi_worker_mem* m) {
  return gtavi_same_veh(m->trl_ctx_veh, m->cur_veh) && m->trl_ctx_attached >= 0;
}

const char* gtavi_trailer_hitch_unavailable(void* user) {
  const gtavi_worker_mem* m = (const gtavi_worker_mem*)user;
  const char* why = gtavi_trl_common_unavailable(m);
  if (why) {
    return why;
  }
  if (gtavi_trl_reading_current(m) && m->trl_ctx_attached == 1) {
    return "Detach the current trailer first";
  }
  // A re-hitch of our own trailer needs no spawner; the worker decides between the two.
  if (gtavi_trl_reading_current(m) && m->trl_ctx_own) {
    return 0;
  }
  if (gtavi_spawn_unavailable(m)) {
    return gtavi_spawn_unavailable(m);
  }
  return 0;
}

const char* gtavi_trailer_detach_unavailable(void* user) {
  const gtavi_worker_mem* m = (const gtavi_worker_mem*)user;
  const char* why = gtavi_trl_common_unavailable(m);
  if (why) {
    return why;
  }
  if (gtavi_trl_reading_current(m) && m->trl_ctx_attached == 0) {
    return "No trailer hitched";
  }
  return 0;
}

const char* gtavi_trailer_rehitch_unavailable(void* user) {
  const gtavi_worker_mem* m = (const gtavi_worker_mem*)user;
  const char* why = gtavi_trl_common_unavailable(m);
  if (why) {
    return why;
  }
  if (!gtavi_trl_reading_current(m)) {
    return "Being read";
  }
  if (m->trl_ctx_attached == 1) {
    return "Detach the current trailer first";
  }
  if (!m->trl_ctx_own) {
    return "No trailer of yours nearby";
  }
  if (m->trl_ctx_own_dm > GTAVI_TRL_REACH_M * 10) {
    return "Back up to your trailer";
  }
  return 0;
}

int32_t gtavi_trailer_reading(void* user, uint64_t* model) {
  const gtavi_worker_mem* m = (const gtavi_worker_mem*)user;
  if (model) {
    *model = 0;
  }
  if (!m || !gtavi_trl_in_vehicle(m) || !gtavi_trl_reading_current(m)) {
    return -1;
  }
  if (model && m->trl_ctx_attached == 1) {
    *model = m->trl_ctx_model;
  }
  return m->trl_ctx_attached;
}

int32_t gtavi_trailer_equipment(void* user, uint32_t* token) {
  const gtavi_worker_mem* m = (const gtavi_worker_mem*)user;
  if (token) {
    *token = 0;
  }
  if (!m || !gtavi_trl_in_vehicle(m) || !gtavi_trl_reading_current(m)) {
    return -1;
  }
  if (token && m->trl_ctx_equip == 1) {
    *token = m->trl_ctx_equip_token;
  }
  return m->trl_ctx_equip;
}

int gtavi_trailer_ours(void* user, uint64_t* model, int32_t* dist_dm) {
  const gtavi_worker_mem* m = (const gtavi_worker_mem*)user;
  const int have = m && gtavi_trl_in_vehicle(m) && gtavi_trl_reading_current(m) && m->trl_ctx_own;
  if (model) {
    *model = have ? m->trl_own_model : 0;
  }
  if (dist_dm) {
    *dist_dm = have ? m->trl_ctx_own_dm : -1;
  }
  return have;
}

uint32_t gtavi_trailer_gen(void* user) {
  const gtavi_worker_mem* m = (const gtavi_worker_mem*)user;
  return m ? m->trl_gen : 0;
}

int32_t gtavi_trailer_phase(void* user) {
  const gtavi_worker_mem* m = (const gtavi_worker_mem*)user;
  if (!m) {
    return GTAVI_TRL_P_NONE;
  }
  switch (m->trl_state) {
    case GTAVI_TRL_S_WAIT_STOP:
      return GTAVI_TRL_P_WAIT_STOP;
    case GTAVI_TRL_S_SPAWN:
      return GTAVI_TRL_P_SPAWNING;
    case GTAVI_TRL_S_HITCH:
      return m->trl_moving ? GTAVI_TRL_P_HITCH_MOVING : GTAVI_TRL_P_HITCHING;
    case GTAVI_TRL_S_DETACH:
      return GTAVI_TRL_P_DETACHING;
    default:
      return GTAVI_TRL_P_NONE;
  }
}

int gtavi_trailer_hitch_slot(void* user) {
  gtavi_worker_mem* m = (gtavi_worker_mem*)user;
  if (!m) {
    return GTAVI_VPARTS_UNAVAILABLE;
  }
  const int rc = gtavi_vp_ready_for_ui(m);  // the slot order gtavi_vparts_slots publishes
  if (rc) {
    return rc;
  }
  for (uint32_t s = 0; s < m->vp_nslots; ++s) {
    const uint32_t ci = m->vp_slot_cat[s];
    if (m->vp_cat[ci] == GTAVI_TRL_EQUIP_CATEGORY && m->vp_cat_count[ci]) {
      return (int)s;
    }
  }
  return GTAVI_VPARTS_BAD_SLOT;
}

// The readings for the rows (attached or not, the hitched trailer and its model, the towing
// equipment, our trailer's distance). Taken while a Towing page is on top, every
// GTAVI_READINGS_PERIOD and at once on a vehicle change, but not while an operation reads for
// itself. trl_gen moves when something the rows show has changed (the distance in whole metres).
static void gtavi_trl_sample(gtavi_worker_mem* m) {
  const int32_t d = m->core.state.depth;
  const gtavi_menu_page* top = (m->core.state.open && d > 0 && d <= GTAVI_MENU_MAX_DEPTH)
                                   ? m->core.state.stack[d - 1].page
                                   : 0;
  const int on_page = top && (top->id == GTAVI_TRL_PAGE_ID || top->id == GTAVI_TRL_HITCH_PAGE_ID);
  if (!on_page || !gtavi_trl_in_vehicle(m) || !gtavi_trl_natives(m)) {
    if (m->trl_ctx_attached >= 0) {
      m->trl_gen++;
    }
    m->trl_ctx_veh[0] = 0;
    m->trl_ctx_veh[1] = 0;
    m->trl_ctx_attached = -1;
    return;
  }
  if (gtavi_same_veh(m->trl_ctx_veh, m->cur_veh) && m->tick_count % GTAVI_READINGS_PERIOD) {
    return;
  }
  const int was_current = gtavi_same_veh(m->trl_ctx_veh, m->cur_veh) && m->trl_ctx_attached >= 0;
  const int32_t old_attached = m->trl_ctx_attached, old_equip = m->trl_ctx_equip;
  const int32_t old_own = m->trl_ctx_own, old_m = m->trl_ctx_own_dm / 10;
  const uint64_t old_peer0 = m->trl_ctx_peer[0], old_peer1 = m->trl_ctx_peer[1];
  const uint32_t old_token = m->trl_ctx_equip_token;
  m->trl_ctx_attached = gtavi_trl_attached(m, m->cur_veh);
  m->trl_ctx_peer[0] = 0;
  m->trl_ctx_peer[1] = 0;
  m->trl_ctx_model = 0;
  if (m->trl_ctx_attached && gtavi_trl_peer(m, m->cur_veh, m->trl_ctx_peer)) {
    m->trl_ctx_model = GTAVI_ECALL0(m, GET_ENTITY_MODEL, m->trl_ctx_peer, GTAVI_PLAIN);
  }
  m->trl_ctx_equip = gtavi_trl_equipment_read(m, m->cur_veh, &m->trl_ctx_equip_token);
  m->trl_ctx_own = 0;
  m->trl_ctx_own_dm = -1;
  if (gtavi_trl_own_valid(m) &&
      !(m->trl_ctx_attached == 1 && gtavi_same_veh(m->trl_ctx_peer, m->trl_own))) {
    m->trl_ctx_own_dm = gtavi_trl_own_dm(m, m->cur_veh);
    m->trl_ctx_own = m->trl_ctx_own_dm >= 0 && m->trl_ctx_own_dm <= GTAVI_TRL_NEAR_M * 10;
  }
  m->trl_ctx_veh[0] = m->cur_veh[0];
  m->trl_ctx_veh[1] = m->cur_veh[1];
  if (!was_current || old_attached != m->trl_ctx_attached || old_peer0 != m->trl_ctx_peer[0] ||
      old_peer1 != m->trl_ctx_peer[1] || old_equip != m->trl_ctx_equip ||
      old_token != m->trl_ctx_equip_token || old_own != m->trl_ctx_own ||
      (m->trl_ctx_own && old_m != m->trl_ctx_own_dm / 10)) {
    m->trl_gen++;
  }
}

// Send HITCH(truck, trl_trailer) and start the readback.
static void gtavi_trl_send_hitch(gtavi_worker_mem* m) {
  GTAVI_ECALL3(m, ATTACH_VEHICLE_TO_TRAILER, m->trl_truck, GTAVI_PLAIN, m->trl_trailer[0],
               m->trl_trailer[1], f32_bits(0.0f));
  m->trl_hitch_calls++;
  m->trl_state = GTAVI_TRL_S_HITCH;
  m->trl_frames = GTAVI_TRL_VERIFY_FRAMES;
  m->trl_wait = GTAVI_TRL_HITCH_CAP_FRAMES;
  m->trl_moving = 0;
}

// The vehicle stands still: re-hitch our trailer, or spawn the chosen one.
static void gtavi_trl_proceed(gtavi_worker_mem* m) {
  if (m->trl_rehitch) {
    gtavi_trl_send_hitch(m);
    return;
  }
  m->trl_spawned = 0;
  m->trl_trailer[0] = 0;
  m->trl_trailer[1] = 0;
  m->trl_spawn_result = GTAVI_SPAWN_R_NONE;
  if (!gtavi_spawn_vehicle_entry(m, m->trl_req_model, GTAVI_TRL_BEHIND_M, m->trl_entry)) {
    gtavi_trl_end(m, GTAVI_TRL_R_UNAVAILABLE);
    return;
  }
  m->spawn_bare_req = 1;
  m->trl_state = GTAVI_TRL_S_SPAWN;
}

static void gtavi_trl_start(gtavi_worker_mem* m, uint32_t req) {
  m->trl_end_equip = -1;
  if (!gtavi_trl_natives(m)) {
    gtavi_trl_end(m, GTAVI_TRL_R_UNAVAILABLE);
    return;
  }
  // Read now, not the menu's context sample (that one stops when the menu closes).
  uint64_t v[2];
  if (!gtavi_player_using(m, v) || !(v[0] || v[1]) || !(m->trl_req_veh[0] || m->trl_req_veh[1])) {
    gtavi_trl_end(m, GTAVI_TRL_R_NO_VEHICLE);
    return;
  }
  if (!gtavi_same_veh(v, m->trl_req_veh)) {
    gtavi_trl_end(m, GTAVI_TRL_R_REPLACED);  // not the vehicle the press was for: nothing sent
    return;
  }
  m->trl_truck[0] = v[0];
  m->trl_truck[1] = v[1];
  const int attached = gtavi_trl_attached(m, m->trl_truck);
  if (req == GTAVI_TRL_REQ_DETACH) {
    if (!attached) {
      gtavi_trl_end(m, GTAVI_TRL_R_NOTHING);
      return;
    }
    // The detach goes through the vehicle; the trailer the rows showed must still be the one on it.
    const int have = gtavi_trl_peer(m, m->trl_truck, m->trl_trailer);
    if ((m->trl_req_peer[0] || m->trl_req_peer[1]) &&
        (!have || !gtavi_same_veh(m->trl_trailer, m->trl_req_peer))) {
      gtavi_trl_end(m, GTAVI_TRL_R_REPLACED);
      return;
    }
    GTAVI_ECALL0(m, DETACH_VEHICLE_FROM_TRAILER, m->trl_truck, GTAVI_PLAIN);
    m->trl_detach_calls++;
    m->trl_state = GTAVI_TRL_S_DETACH;
    m->trl_frames = GTAVI_TRL_VERIFY_FRAMES;
    m->trl_result = GTAVI_TRL_R_PENDING;
    return;
  }
  if (attached) {
    gtavi_trl_end(m, GTAVI_TRL_R_ALREADY);
    return;
  }
  // Our unhitched trailer: re-hitch it (Rehitch, or a hitch of its model within reach), else
  // refuse rather than leave a second one behind (one trailer per press).
  if (gtavi_trl_own_valid(m)) {
    const int32_t dm = gtavi_trl_own_dm(m, m->trl_truck);
    const int near = dm >= 0 && dm <= GTAVI_TRL_NEAR_M * 10;
    const int reach = dm >= 0 && dm <= GTAVI_TRL_REACH_M * 10;
    if (req == GTAVI_TRL_REQ_REHITCH) {
      if (!reach) {
        gtavi_trl_end(m, GTAVI_TRL_R_TOO_FAR);
        return;
      }
    } else if (near) {
      if (!reach || m->trl_req_model != m->trl_own_model) {
        gtavi_trl_end(m, GTAVI_TRL_R_OURS_NEAR);
        return;
      }
      m->trl_rehitch = 1;
    }
  } else if (req == GTAVI_TRL_REQ_REHITCH) {
    gtavi_trl_end(m, GTAVI_TRL_R_GONE);
    return;
  }
  if (m->trl_rehitch) {
    m->trl_trailer[0] = m->trl_own[0];
    m->trl_trailer[1] = m->trl_own[1];
  }
  m->trl_result = GTAVI_TRL_R_PENDING;
  if (!gtavi_trl_stopped(m, m->trl_truck)) {
    m->trl_state = GTAVI_TRL_S_WAIT_STOP;  // spawning behind a moving vehicle stages it badly
    m->trl_wait = GTAVI_TRL_STOP_WAIT_FRAMES;
    return;
  }
  gtavi_trl_proceed(m);
}

// The equipment at the end of a hitch that did not show (the result's text names a missing hitch).
static void gtavi_trl_end_unshown(gtavi_worker_mem* m) {
  uint32_t token;
  const int32_t e = gtavi_trl_equipment_read(m, m->trl_truck, &token);
  gtavi_trl_end(m, GTAVI_TRL_R_NOT_SHOWN);
  m->trl_end_equip = e;
}

GTAVI_SHARED gtavi_job_phase gtavi_trailer_job_state(const gtavi_worker_mem* m) {
  if (m->trl_state != GTAVI_TRL_S_IDLE) {
    return GTAVI_JOB_RUNNING;
  }
  return m->trl_req ? GTAVI_JOB_WAITING : GTAVI_JOB_IDLE;
}

GTAVI_SHARED void gtavi_trailer_job_stop(gtavi_worker_mem* m) {
  if (m->release_all) {
    return;  // the retirement branch cuts the wait in its existing tick
  }
  if (m->trl_state == GTAVI_TRL_S_SPAWN && m->spawn_state == GTAVI_SPAWN_FIND_STOPPED) {
    m->trl_state = GTAVI_TRL_S_STOP_SPAWN;
  } else if (m->trl_req || m->trl_state == GTAVI_TRL_S_WAIT_STOP ||
             m->trl_state == GTAVI_TRL_S_SPAWN) {
    m->trl_req = 0;
    gtavi_trl_end(m, GTAVI_TRL_R_STOPPED);
  }
  // A hitch or detach was already sent. Its own readback issues no new work.
}

static void gtavi_trl_remember_spawn(gtavi_worker_mem* m) {
  m->trl_own[0] = m->trl_trailer[0];
  m->trl_own[1] = m->trl_trailer[1];
  m->trl_own_model = m->trl_req_model;
}

// Once a tick, after the spawner (a bare spawn found this tick is hitched on the next).
GTAVI_SHARED void gtavi_worker_trailer(gtavi_worker_mem* m) {
  if (m->release_all) {
    m->trl_req = 0;
    if (m->trl_state != GTAVI_TRL_S_IDLE) {
      gtavi_trl_end(m, GTAVI_TRL_R_STOPPED);  // a running spawn is stopped by the spawner itself
    }
    return;
  }
  const uint32_t req = m->trl_req;
  m->trl_req = 0;
  // During an operation the player's vehicle is read every tick (the menu may be closed).
  int still = 0;
  if (m->trl_state != GTAVI_TRL_S_IDLE) {
    uint64_t v[2];
    still = gtavi_player_using(m, v) && gtavi_same_veh(v, m->trl_truck);
  }
  switch (m->trl_state) {
    case GTAVI_TRL_S_WAIT_STOP:
      if (!still) {
        gtavi_trl_end(m, GTAVI_TRL_R_REPLACED);  // nothing was spawned
      } else if (m->trl_rehitch && !gtavi_trl_own_valid(m)) {
        gtavi_trl_end(m, GTAVI_TRL_R_GONE);
      } else if (gtavi_trl_stopped(m, m->trl_truck)) {
        gtavi_trl_proceed(m);
      } else if (--m->trl_wait == 0) {
        gtavi_trl_end(m, GTAVI_TRL_R_TIMED_OUT);
      }
      break;
    case GTAVI_TRL_S_STOP_SPAWN:
      if (!gtavi_spawn_busy(m)) {
        if (m->trl_spawned) {
          gtavi_trl_remember_spawn(m);
        }
        gtavi_trl_end(m, GTAVI_TRL_R_STOPPED);
      }
      break;
    case GTAVI_TRL_S_SPAWN:
      if (gtavi_spawn_busy(m)) {
        break;
      }
      if (!m->trl_spawned) {
        m->trl_spawn_result = m->spawn_result;
        gtavi_trl_end(m, GTAVI_TRL_R_SPAWN_FAILED);
        break;
      }
      // Ours from now on, whatever the hitch does: a later press re-hitches it.
      gtavi_trl_remember_spawn(m);
      if (!still) {
        gtavi_trl_end(m, GTAVI_TRL_R_REPLACED);  // the trailer stays, a tracked spawn
        break;
      }
      gtavi_trl_send_hitch(m);
      break;
    case GTAVI_TRL_S_HITCH:
    case GTAVI_TRL_S_DETACH: {
      if (!still) {
        gtavi_trl_end(m, GTAVI_TRL_R_REPLACED);
        break;
      }
      const int attached = gtavi_trl_attached(m, m->trl_truck);
      if (m->trl_state == GTAVI_TRL_S_DETACH) {
        if (!attached) {
          gtavi_trl_end(m, GTAVI_TRL_R_DETACHED);
        } else if (--m->trl_frames == 0) {
          gtavi_trl_end(m, GTAVI_TRL_R_STILL);
        }
        break;
      }
      uint64_t peer[2];
      if (attached && gtavi_trl_peer(m, m->trl_truck, peer) &&
          gtavi_same_veh(peer, m->trl_trailer)) {
        gtavi_trl_end(m, GTAVI_TRL_R_HITCHED);  // that very trailer, not merely "a trailer"
        break;
      }
      // The game finishes the hitch once the vehicle stands still: count the readback only then,
      // within the overall cap.
      m->trl_moving = !gtavi_trl_stopped(m, m->trl_truck);
      if (m->trl_moving) {
        m->trl_moving_ticks++;
      }
      if (--m->trl_wait == 0 || (!m->trl_moving && --m->trl_frames == 0)) {
        gtavi_trl_end_unshown(m);
      }
      break;
    }
    default:
      if (req) {
        gtavi_trl_start(m, req);
      }
      break;
  }
  if (m->trl_state == GTAVI_TRL_S_IDLE || m->trl_state == GTAVI_TRL_S_SPAWN ||
      m->trl_state == GTAVI_TRL_S_WAIT_STOP) {
    gtavi_trl_sample(m);
  } else {
    if (m->trl_ctx_attached >= 0) {
      m->trl_gen++;
    }
    m->trl_ctx_veh[0] = 0;  // the readback reads for itself; the rows read again after it
    m->trl_ctx_veh[1] = 0;
    m->trl_ctx_attached = -1;
  }
}

static int gtavi_trl_op_common(const gtavi_worker_mem* m, gtavi_op_state* out) {
  const int32_t r = m->trl_result;
  if (r == GTAVI_TRL_R_NONE || (r != GTAVI_TRL_R_PENDING && !gtavi_recent(m, m->trl_result_tick))) {
    return 1;
  }
  switch (r) {
    case GTAVI_TRL_R_PENDING:
      out->status = GTAVI_STATUS_PENDING;
      return 1;
    case GTAVI_TRL_R_REPLACED:
      out->status = GTAVI_STATUS_CANCELLED;
      out->text = "Vehicle changed";
      return 1;
    case GTAVI_TRL_R_STOPPED:
      out->status = GTAVI_STATUS_CANCELLED;
      out->text = "Stopped";
      return 1;
    case GTAVI_TRL_R_NO_VEHICLE:
      out->status = GTAVI_STATUS_FAILED;
      out->text = "Not in a vehicle";
      return 1;
    case GTAVI_TRL_R_UNAVAILABLE:
      out->status = GTAVI_STATUS_FAILED;
      out->text = "Not available right now";
      return 1;
    default:
      return 0;
  }
}

// The running hitch's pending text (the phase), for the Hitch rows and Hitch Your Trailer.
static int gtavi_trl_pending_op(const gtavi_worker_mem* m, uint32_t entry_id, gtavi_op_state* out) {
  switch (m->trl_state) {
    case GTAVI_TRL_S_WAIT_STOP:
      out->status = GTAVI_STATUS_PENDING;
      out->text = "Stop the vehicle to hitch";
      return 1;
    case GTAVI_TRL_S_SPAWN:
      gtavi_spawn_op(m, entry_id, out);  // "Requesting the model", "Creating"
      if (out->status == GTAVI_STATUS_NONE || out->status == GTAVI_STATUS_DONE) {
        out->status = GTAVI_STATUS_PENDING;
        out->text = 0;
      }
      return 1;
    case GTAVI_TRL_S_STOP_SPAWN:
      out->status = GTAVI_STATUS_PENDING;
      out->text = "Stopping";
      return 1;
    case GTAVI_TRL_S_HITCH:
      out->status = GTAVI_STATUS_PENDING;
      out->text = m->trl_moving ? "Stop to finish the hitch" : "Hitching";
      return 1;
    default:
      return 0;
  }
}

// The hitch results shared by a Hitch row and Hitch Your Trailer.
static void gtavi_trl_hitch_result(const gtavi_worker_mem* m, gtavi_op_state* out) {
  switch (m->trl_result) {
    case GTAVI_TRL_R_HITCHED:
      out->status = GTAVI_STATUS_DONE;
      out->text = "Hitched";
      break;
    case GTAVI_TRL_R_NOT_SHOWN:
      out->status = GTAVI_STATUS_PARTIAL;
      out->text = m->trl_end_equip == 0 ? "The hitch did not show: no tow hitch fitted"
                  : m->trl_rehitch      ? "The hitch did not show"
                                        : "Trailer spawned; the hitch did not show";
      break;
    case GTAVI_TRL_R_SPAWN_FAILED: {
      out->status = GTAVI_STATUS_FAILED;
      const int32_t r = m->trl_spawn_result;
      out->text =
          r > GTAVI_SPAWN_R_DONE && r < (int32_t)(sizeof(k_spawn_why) / sizeof(k_spawn_why[0]))
              ? k_spawn_why[r]
              : "The trailer could not be spawned";
      break;
    }
    case GTAVI_TRL_R_ALREADY:
      out->status = GTAVI_STATUS_FAILED;
      out->text = "Detach the current trailer first";
      break;
    case GTAVI_TRL_R_TIMED_OUT:
      out->status = GTAVI_STATUS_FAILED;
      out->text = "The vehicle did not stop; nothing spawned";
      break;
    case GTAVI_TRL_R_OURS_NEAR:
      out->status = GTAVI_STATUS_FAILED;
      out->text = "Your trailer is still nearby: hitch it or delete it";
      break;
    case GTAVI_TRL_R_TOO_FAR:
      out->status = GTAVI_STATUS_FAILED;
      out->text = "Back up to your trailer";
      break;
    case GTAVI_TRL_R_GONE:
      out->status = GTAVI_STATUS_FAILED;
      out->text = "Your trailer is gone";
      break;
    default:
      break;  // a detach result belongs to the Detach row
  }
}

void gtavi_trailer_hitch_op(void* user, uint32_t entry_id, gtavi_op_state* out) {
  const gtavi_worker_mem* m = (const gtavi_worker_mem*)user;
  gtavi_op_clear(out);
  if (!m || !entry_id) {
    return;
  }
  if (m->trl_req == GTAVI_TRL_REQ_HITCH && m->trl_req_entry == entry_id) {
    out->status = GTAVI_STATUS_PENDING;
    return;
  }
  if (m->trl_entry != entry_id) {
    return;
  }
  if (gtavi_trl_pending_op(m, entry_id, out)) {
    return;
  }
  if (m->trl_state != GTAVI_TRL_S_IDLE || gtavi_trl_op_common(m, out)) {
    return;
  }
  gtavi_trl_hitch_result(m, out);
}

void gtavi_trailer_rehitch_op(const gtavi_menu_item* it, gtavi_op_state* out, void* user) {
  (void)it;
  const gtavi_worker_mem* m = (const gtavi_worker_mem*)user;
  gtavi_op_clear(out);
  if (!m) {
    return;
  }
  if (m->trl_req == GTAVI_TRL_REQ_REHITCH) {
    out->status = GTAVI_STATUS_PENDING;
    return;
  }
  if (m->trl_entry || !m->trl_rehitch) {
    return;
  }
  if (gtavi_trl_pending_op(m, 0, out)) {
    return;
  }
  if (gtavi_trl_op_common(m, out)) {
    return;
  }
  gtavi_trl_hitch_result(m, out);
}

void gtavi_trailer_detach_op(const gtavi_menu_item* it, gtavi_op_state* out, void* user) {
  (void)it;
  const gtavi_worker_mem* m = (const gtavi_worker_mem*)user;
  gtavi_op_clear(out);
  if (!m) {
    return;
  }
  if (m->trl_req == GTAVI_TRL_REQ_DETACH) {
    out->status = GTAVI_STATUS_PENDING;
    return;
  }
  if (m->trl_state == GTAVI_TRL_S_DETACH) {
    out->status = GTAVI_STATUS_PENDING;
    out->text = "Detaching";
    return;
  }
  const int32_t r = m->trl_result;
  if (m->trl_state != GTAVI_TRL_S_IDLE || m->trl_entry || m->trl_rehitch ||
      gtavi_trl_op_common(m, out)) {
    return;
  }
  if (r == GTAVI_TRL_R_DETACHED) {
    out->status = GTAVI_STATUS_DONE;
    out->text = "Detached";
  } else if (r == GTAVI_TRL_R_STILL) {
    out->status = GTAVI_STATUS_FAILED;
    out->text = "Still attached";
  } else if (r == GTAVI_TRL_R_NOTHING) {
    out->status = GTAVI_STATUS_FAILED;
    out->text = "No trailer hitched";
  }
}
