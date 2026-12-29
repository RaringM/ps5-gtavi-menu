// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) RaringM
// Vehicle > Doors & Locks and Wheels: the worker's side.

#include "menu/core/worker_internal.h"
#include "menu/features/vehicle/vehicle.h"

// --- Vehicle > Doors & Locks (vehicle.h GTAVI_DOOR_*). All plain calls.

static int gtavi_body_visible(const gtavi_worker_mem* m) {
  return m->menu_open || m->menu_wheel;
}

// Remember which player and vehicle the menu was showing at the press, before that reading is
// refreshed. A queued change can outlive the readback ahead of it, so it needs its own copy. A zero
// vehicle can mean "known to be on foot"; it is not permission to use whichever car appears next.
static int gtavi_body_bind(const gtavi_worker_mem* m, uint64_t* ped, uint64_t v[2]) {
  *ped = gtavi_body_visible(m) ? m->body_ctx_ped : 0;
  v[0] = m->cur_veh[0];
  v[1] = m->cur_veh[1];
  return !gtavi_body_visible(m) || (*ped && m->cur_veh_known);
}

static int gtavi_body_stale(const gtavi_worker_mem* m, uint64_t ped, const uint64_t v[2]) {
  return gtavi_body_visible(m) &&
         (!m->cur_veh_known || ped != m->body_ctx_ped || !gtavi_same_veh(v, m->cur_veh));
}

void gtavi_vehicle_door_request(void* user, int32_t target, int32_t open) {
  gtavi_worker_mem* m = (gtavi_worker_mem*)user;
  if (m && !m->release_all && !m->door_req && target >= 0 && target <= GTAVI_DOOR_ALL &&
      gtavi_body_bind(m, &m->door_req_ped, m->door_req_veh)) {
    m->door_req = target + 1;
    m->door_req_checked = 0;
    m->door_req_open = open ? 1 : 0;
  }
}

void gtavi_vehicle_lock_request(void* user, int32_t lock) {
  gtavi_worker_mem* m = (gtavi_worker_mem*)user;
  if (m && !m->release_all && !m->lock_req &&
      gtavi_body_bind(m, &m->lock_req_ped, m->lock_req_veh)) {
    m->lock_req = lock ? 1 : 2;
    m->lock_req_checked = 0;
  }
}

static void gtavi_door_report(gtavi_worker_mem* m, int32_t r) {
  m->door_result = r;
  m->door_tick = m->tick_count;
}

static void gtavi_lock_report(gtavi_worker_mem* m, int32_t r) {
  m->lock_result = r;
  m->lock_tick = m->tick_count;
}

// The player's CPed* and the vehicle in use now (includeLast 0; 0,0 on foot). 0 when unreadable.
static int gtavi_doors_where(gtavi_worker_mem* m, uint64_t* ped, uint64_t v[2]) {
  uint64_t h[2];
  if (!GTAVI_NAT(m, GET_VEHICLE_PED_IS_USING) || !m->player_ped_global ||
      !*(void* const*)(uintptr_t)m->player_ped_global || !gtavi_player_handle(m, h)) {
    return 0;
  }
  *ped = (uint64_t)(uintptr_t)*(void* const*)(uintptr_t)m->player_ped_global;
  gtavi_ped_vehicle(m, h, v);
  return 1;
}

// A readback's identity check: 0 while the same player ped is in the bound vehicle, else why not.
static int32_t gtavi_doors_moved(uint64_t ped, const uint64_t v[2], uint64_t bound_ped,
                                 const uint64_t bound[2]) {
  if (ped != bound_ped) {
    return GTAVI_DOOR_R_CHARACTER;
  }
  if (gtavi_same_veh(v, bound)) {
    return GTAVI_DOOR_R_NONE;
  }
  if (!v[0] && !v[1]) {
    return GTAVI_DOOR_R_LEFT;
  }
  return GTAVI_DOOR_R_REPLACED;
}

static int gtavi_door_natives(const gtavi_worker_mem* m) {
  return GTAVI_NAT(m, SET_VEHICLE_DOOR_OPEN) && GTAVI_NAT(m, SET_VEHICLE_DOOR_SHUT) &&
         GTAVI_NAT(m, SET_VEHICLE_DOORS_SHUT) && GTAVI_NAT(m, IS_VEHICLE_DOOR_BROKEN) &&
         GTAVI_NAT(m, VEH_DOOR_PRESENT) && GTAVI_NAT(m, VEH_DOOR_RATIO);
}

// Door `d` in place for the direction: the opening fraction at or past the stock tolerance. A
// reading that is not a fraction is never in place.
static int gtavi_door_in_place(gtavi_worker_mem* m, const uint64_t v[2], uint32_t d, int open) {
  const float r = bits_f32((uint32_t)GTAVI_ECALL1(m, VEH_DOOR_RATIO, v, GTAVI_PLAIN, d));
  if (!(r == r) || r < -0.01f || r > 1.01f) {
    return 0;
  }
  return open ? r >= GTAVI_DOOR_OPEN_AT : r <= GTAVI_DOOR_SHUT_AT;
}

// A door press: read (record, broken, already there), send once, then gtavi_doors_verify decides.
static void gtavi_doors_start(gtavi_worker_mem* m) {
  const int32_t target = m->door_req - 1;
  const int open = m->door_req_open;
  m->door_req = 0;
  m->door_row = target;
  m->door_open = open;
  m->door_in = 0;
  m->door_mask = 0;
  uint64_t ped, v[2];
  if (!gtavi_door_natives(m) || !gtavi_doors_where(m, &ped, v)) {
    gtavi_door_report(m, GTAVI_DOOR_R_UNAVAILABLE);
    return;
  }
  if (m->door_req_ped) {
    const int32_t moved = gtavi_doors_moved(ped, v, m->door_req_ped, m->door_req_veh);
    if (moved) {
      gtavi_door_report(m, moved);
      return;
    }
  }
  if (!v[0] && !v[1]) {
    gtavi_door_report(m, GTAVI_DOOR_R_NO_VEHICLE);
    return;
  }
  m->door_veh[0] = v[0];
  m->door_veh[1] = v[1];
  m->door_ped = ped;
  const int all = target == GTAVI_DOOR_ALL;
  const uint32_t first = all ? 0u : (uint32_t)target;
  const uint32_t last = all ? GTAVI_DOOR_COUNT - 1u : (uint32_t)target;
  uint32_t mask = 0, in = 0;
  for (uint32_t d = first; d <= last; ++d) {
    if (!gtavi_ret_bool(GTAVI_ECALL1(m, VEH_DOOR_PRESENT, v, GTAVI_PLAIN, d))) {
      continue;
    }
    if (gtavi_ret_bool(GTAVI_ECALL1(m, IS_VEHICLE_DOOR_BROKEN, v, GTAVI_PLAIN, d))) {
      if (!all) {
        gtavi_door_report(m, GTAVI_DOOR_R_BROKEN);
        return;
      }
      continue;  // a broken door can read "fully open" and cannot be moved: left out
    }
    mask |= 1u << d;
    in |= gtavi_door_in_place(m, v, d, open) ? 1u << d : 0u;
  }
  m->door_mask = mask;
  m->door_in = in;
  if (!mask) {
    gtavi_door_report(m, GTAVI_DOOR_R_NO_DOOR);
    return;
  }
  if (in == mask) {
    gtavi_door_report(m, GTAVI_DOOR_R_ALREADY);
    return;
  }
  if (all && !open) {
    GTAVI_ECALL1(m, SET_VEHICLE_DOORS_SHUT, v, GTAVI_PLAIN, 1);  // stock: instantly
    m->door_sends++;
  } else {
    for (uint32_t d = first; d <= last; ++d) {
      if ((mask & ~in) & (1u << d)) {
        if (open) {
          GTAVI_ECALL3(m, SET_VEHICLE_DOOR_OPEN, v, GTAVI_PLAIN, d, 0, 1);  // not loose, instantly
        } else {
          GTAVI_ECALL2(m, SET_VEHICLE_DOOR_SHUT, v, GTAVI_PLAIN, d, 1);
        }
        m->door_sends++;
      }
    }
  }
  m->door_frames = GTAVI_DOOR_VERIFY_FRAMES;
  gtavi_door_report(m, GTAVI_DOOR_R_PENDING);
}

// Use the readback's fresh sample to admit a second press. An unreadable frame can pause
// previously accepted work, but must not create a new write that fires on recovery.
static int gtavi_body_observe(gtavi_worker_mem* m, uint64_t* ped, uint64_t v[2], int32_t* queued,
                              int32_t* checked) {
  const int known = gtavi_doors_where(m, ped, v);
  if (*queued && !*checked) {
    if (known) {
      *checked = 1;
    } else {
      *queued = 0;
      gtavi_worker_toast(m, GTAVI_TOAST_WARN, "No reading yet");
    }
  }
  return known;
}

// The readback, on later ticks only: the same player in the same vehicle, every moved door there.
static void gtavi_doors_verify(gtavi_worker_mem* m) {
  if (!m->door_frames) {
    return;
  }
  uint64_t ped, v[2];
  if (!gtavi_body_observe(m, &ped, v, &m->door_req, &m->door_req_checked)) {
    return;  // no player this tick: the next one decides
  }
  const int32_t moved = gtavi_doors_moved(ped, v, m->door_ped, m->door_veh);
  if (moved) {
    m->door_frames = 0;
    gtavi_door_report(m, moved);
    return;
  }
  uint32_t in = 0;
  for (uint32_t d = 0; d < GTAVI_DOOR_COUNT; ++d) {
    if (!(m->door_mask & (1u << d))) {
      continue;
    }
    // A door that went missing or broke reads like a closed one: never taken as in place.
    if (!gtavi_ret_bool(GTAVI_ECALL1(m, VEH_DOOR_PRESENT, v, GTAVI_PLAIN, d)) ||
        gtavi_ret_bool(GTAVI_ECALL1(m, IS_VEHICLE_DOOR_BROKEN, v, GTAVI_PLAIN, d))) {
      m->door_frames = 0;
      m->door_in = in;
      gtavi_door_report(m, GTAVI_DOOR_R_LOST);
      return;
    }
    if (gtavi_door_in_place(m, v, d, m->door_open)) {
      in |= 1u << d;
    }
  }
  m->door_in = in;
  if (in == m->door_mask) {
    m->door_frames = 0;
    gtavi_door_report(m, GTAVI_DOOR_R_DONE);
  } else if (--m->door_frames == 0) {
    gtavi_door_report(m, in ? GTAVI_DOOR_R_PARTIAL : GTAVI_DOOR_R_UNCHANGED);
  }
}

static int32_t gtavi_lock_read(gtavi_worker_mem* m, const uint64_t v[2]) {
  const int32_t s = gtavi_ret_i32(GTAVI_ECALL0(m, GET_VEHICLE_DOOR_LOCK_STATUS, v, GTAVI_PLAIN));
  return (s < 0 || s > GTAVI_DOOR_LOCK_MAX) ? -1 : s;
}

// Write the baseline back on the vehicle we changed and read it again. A vehicle that no longer
// exists has nothing to restore. A different reading is reported as unresolved, never as a clean
// release. There is one attempt and the menu's claim ends either way, because unloading must not
// wait on a vehicle.
static void gtavi_lock_release(gtavi_worker_mem* m) {
  m->lock_owned = 0;
  if (GTAVI_NAT(m, DOES_ENTITY_EXIST) && !gtavi_entity_exists(m, m->lock_own_veh)) {
    m->lock_restore = GTAVI_VEH_RESTORE_GONE;
    return;
  }
  GTAVI_ECALL1(m, SET_VEHICLE_DOORS_LOCKED, m->lock_own_veh, GTAVI_PLAIN, (uint64_t)m->lock_base);
  m->lock_sends++;
  m->lock_after = gtavi_lock_read(m, m->lock_own_veh);
  m->lock_restore =
      m->lock_after == m->lock_base ? GTAVI_VEH_RESTORE_OK : GTAVI_VEH_RESTORE_MISMATCH;
  if (m->lock_restore == GTAVI_VEH_RESTORE_MISMATCH) {
    gtavi_worker_toast(m, GTAVI_TOAST_WARN, "Door lock: restore not confirmed");
  }
}

// The owned vehicle read at its baseline when the baseline is what was asked for (Unlock back to
// an unlocked baseline): nothing is owed any more. A change that merely did not take stays owned,
// so a late effect is still written back.
static void gtavi_lock_settled(gtavi_worker_mem* m, const uint64_t v[2], int32_t s, int32_t want) {
  if (m->lock_owned && gtavi_same_veh(v, m->lock_own_veh) && s == m->lock_base && s == want) {
    m->lock_owned = 0;
    m->lock_restore = GTAVI_VEH_RESTORE_NONE;
  }
}

const char* gtavi_vehicle_lock_unavailable(void* user) {
  const gtavi_worker_mem* m = (const gtavi_worker_mem*)user;
  return m && gtavi_body_visible(m) && !m->body_ctx_ped ? "No reading yet"
                                                        : gtavi_need_vehicle(user);
}

const char* gtavi_vehicle_unlock_unavailable(void* user) {
  const gtavi_worker_mem* m = (const gtavi_worker_mem*)user;
  if (m && gtavi_body_visible(m) && !m->body_ctx_ped) {
    return "No reading yet";
  }
  return (m && m->lock_owned) ? 0 : gtavi_need_vehicle(user);
}

static void gtavi_lock_start(gtavi_worker_mem* m) {
  const int lock = m->lock_req == 1;
  m->lock_req = 0;
  m->lock_row = lock ? 1 : 2;
  m->lock_remote = 0;
  uint64_t ped, v[2];
  if (!GTAVI_NAT(m, SET_VEHICLE_DOORS_LOCKED) || !GTAVI_NAT(m, GET_VEHICLE_DOOR_LOCK_STATUS) ||
      !gtavi_doors_where(m, &ped, v)) {
    gtavi_lock_report(m, GTAVI_DOOR_R_UNAVAILABLE);
    return;
  }
  if (m->lock_req_ped) {
    const int32_t moved = gtavi_doors_moved(ped, v, m->lock_req_ped, m->lock_req_veh);
    if (moved) {
      gtavi_lock_report(m, moved);
      return;
    }
  }
  if (!v[0] && !v[1] && !lock && m->lock_owned &&
      (!GTAVI_NAT(m, DOES_ENTITY_EXIST) || gtavi_entity_exists(m, m->lock_own_veh))) {
    v[0] = m->lock_own_veh[0];  // on foot: the vehicle our lock is on
    v[1] = m->lock_own_veh[1];
    m->lock_remote = 1;
  }
  if (!v[0] && !v[1]) {
    gtavi_lock_report(m, GTAVI_DOOR_R_NO_VEHICLE);
    return;
  }
  m->lock_veh[0] = v[0];
  m->lock_veh[1] = v[1];
  m->lock_ped = ped;
  const int32_t s = gtavi_lock_read(m, v);
  m->lock_seen = s;
  if (s < 0) {
    gtavi_lock_report(m, GTAVI_DOOR_R_BAD_SAMPLE);  // nothing sent on a non-reading
    return;
  }
  const int32_t want = (int32_t)(lock ? GTAVI_DOORS_LOCKED : GTAVI_DOORS_UNLOCKED);
  gtavi_lock_settled(m, v, s, want);
  if (s == want) {
    gtavi_lock_report(m, GTAVI_DOOR_R_ALREADY);
    return;
  }
  if (m->lock_owned && !gtavi_same_veh(v, m->lock_own_veh)) {
    gtavi_lock_release(m);  // one owned vehicle at a time: the previous one gets its status back
  }
  if (!m->lock_owned) {
    m->lock_base = s;  // the baseline, read before our first change on this vehicle
    m->lock_own_veh[0] = v[0];
    m->lock_own_veh[1] = v[1];
    m->lock_owned = 1;
    m->lock_restore = GTAVI_VEH_RESTORE_NONE;
  }
  GTAVI_ECALL1(m, SET_VEHICLE_DOORS_LOCKED, v, GTAVI_PLAIN, (uint64_t)want);
  m->lock_sends++;
  m->lock_want = want;
  m->lock_frames = GTAVI_DOOR_VERIFY_FRAMES;
  gtavi_lock_report(m, GTAVI_DOOR_R_PENDING);
}

static const char* const k_door_cancelled[] = {"Vehicle changed", "You left the vehicle",
                                               "Character changed"};

static void gtavi_lock_verify(gtavi_worker_mem* m) {
  if (!m->lock_frames) {
    return;
  }
  uint64_t ped, v[2];
  if (!gtavi_body_observe(m, &ped, v, &m->lock_req, &m->lock_req_checked)) {
    return;
  }
  if (m->lock_remote && ped == m->lock_ped) {
    // Only the outstanding Unlock follows the parked car. A queued press still belongs to
    // the vehicle the player was in, even if they return before the Unlock settles.
    if (m->lock_req && m->lock_req_ped) {
      const int32_t changed = gtavi_doors_moved(ped, v, m->lock_req_ped, m->lock_req_veh);
      if (changed) {
        m->lock_req = 0;
        gtavi_worker_toast(m, GTAVI_TOAST_WARN, k_door_cancelled[changed - GTAVI_DOOR_R_REPLACED]);
      }
    }
    v[0] = m->lock_veh[0];  // an Unlock from on foot: read the vehicle it went to
    v[1] = m->lock_veh[1];
  }
  const int32_t moved = gtavi_doors_moved(ped, v, m->lock_ped, m->lock_veh);
  if (moved) {
    m->lock_frames = 0;
    gtavi_lock_report(m, moved);
    return;
  }
  const int32_t s = gtavi_lock_read(m, v);
  m->lock_seen = s;
  gtavi_lock_settled(m, v, s, m->lock_want);
  if (s == m->lock_want) {
    m->lock_frames = 0;
    gtavi_lock_report(m, GTAVI_DOOR_R_DONE);
  } else if (--m->lock_frames == 0) {
    gtavi_lock_report(m, GTAVI_DOOR_R_UNCHANGED);
  }
}

// Row availability: the doors and lock of the vehicle in use, while the menu is open.
static void gtavi_doors_sample(gtavi_worker_mem* m) {
  const int in_veh = m->cur_veh_known && (m->cur_veh[0] || m->cur_veh[1]);
  m->body_ctx_ped = m->context_prev_open && m->cur_veh_known && m->player_ped_global
                        ? (uint64_t)(uintptr_t)*(void* const*)(uintptr_t)m->player_ped_global
                        : 0;
  if (!m->body_ctx_ped || !in_veh || !gtavi_door_natives(m) ||
      !GTAVI_NAT(m, GET_VEHICLE_DOOR_LOCK_STATUS)) {
    m->door_ctx_veh[0] = 0;
    m->door_ctx_veh[1] = 0;
    return;
  }
  if (gtavi_same_veh(m->door_ctx_veh, m->cur_veh) && m->tick_count % GTAVI_READINGS_PERIOD) {
    return;
  }
  uint32_t present = 0, broken = 0;
  for (uint32_t d = 0; d < GTAVI_DOOR_COUNT; ++d) {
    if (gtavi_ret_bool(GTAVI_ECALL1(m, VEH_DOOR_PRESENT, m->cur_veh, GTAVI_PLAIN, d))) {
      present |= 1u << d;
      if (gtavi_ret_bool(GTAVI_ECALL1(m, IS_VEHICLE_DOOR_BROKEN, m->cur_veh, GTAVI_PLAIN, d))) {
        broken |= 1u << d;
      }
    }
  }
  m->door_ctx_present = present;
  m->door_ctx_broken = broken;
  m->door_ctx_lock = gtavi_lock_read(m, m->cur_veh);
  m->door_ctx_veh[0] = m->cur_veh[0];
  m->door_ctx_veh[1] = m->cur_veh[1];
}

GTAVI_SHARED void gtavi_worker_doors(gtavi_worker_mem* m) {
  if (m->release_all) {
    m->door_req = 0;
    m->lock_req = 0;
    if (m->door_frames) {
      m->door_frames = 0;
      gtavi_door_report(m, GTAVI_DOOR_R_STOPPED);
    }
    if (m->lock_frames) {
      m->lock_frames = 0;
      gtavi_lock_report(m, GTAVI_DOOR_R_STOPPED);
    }
    if (m->lock_owned) {
      gtavi_lock_release(m);
    }
    return;
  }
  if (m->lock_release) {
    m->lock_release = 0;
    if (m->lock_owned) {
      if (m->lock_frames) {
        m->lock_frames = 0;  // its readback would only see the restore
        gtavi_lock_report(m, GTAVI_DOOR_R_STOPPED);
      }
      gtavi_lock_release(m);
    }
  }
  gtavi_doors_verify(m);  // readbacks of changes sent on an earlier tick (never this one)
  gtavi_lock_verify(m);
  if (m->door_req && !m->door_frames) {
    gtavi_doors_start(m);
  }
  if (m->lock_req && !m->lock_frames) {
    gtavi_lock_start(m);
  }
  gtavi_doors_sample(m);
}

// The words shared by the door and lock rows for a cancelled or refused change (0 = not one).
static int gtavi_doors_common(int32_t r, gtavi_op_state* out) {
  if (r >= GTAVI_DOOR_R_REPLACED && r <= GTAVI_DOOR_R_CHARACTER) {
    out->status = GTAVI_STATUS_CANCELLED;
    out->text = k_door_cancelled[r - GTAVI_DOOR_R_REPLACED];
  } else if (r == GTAVI_DOOR_R_STOPPED) {
    out->status = GTAVI_STATUS_CANCELLED;
    out->text = "Stopped";
  } else if (r == GTAVI_DOOR_R_NO_VEHICLE) {
    out->status = GTAVI_STATUS_FAILED;
    out->text = "Not in a vehicle";
  } else if (r == GTAVI_DOOR_R_PENDING) {
    out->status = GTAVI_STATUS_PENDING;
  } else {
    return 0;
  }
  return 1;
}

static int gtavi_door_busy(const gtavi_worker_mem* m, int32_t target, int32_t open) {
  return (m->door_req == target + 1 && (open < 0 || m->door_req_open == open)) ||
         (m->door_frames && m->door_row == target && (open < 0 || m->door_open == open));
}

void gtavi_vehicle_door_op(void* user, int32_t target, int32_t open, gtavi_op_state* out) {
  const gtavi_worker_mem* m = (const gtavi_worker_mem*)user;
  gtavi_op_clear(out);
  if (!m) {
    return;
  }
  if (gtavi_door_busy(m, target, open)) {
    out->status = GTAVI_STATUS_PENDING;
    return;
  }
  if (m->door_row != target || (open >= 0 && m->door_open != open)) {
    return;
  }
  const int32_t r = m->door_result;
  if (r == GTAVI_DOOR_R_NONE || (r != GTAVI_DOOR_R_PENDING && !gtavi_recent(m, m->door_tick)) ||
      gtavi_doors_common(r, out)) {
    return;
  }
  if (gtavi_body_stale(m, m->door_ped, m->door_veh)) {
    return;
  }
  const int all = target == GTAVI_DOOR_ALL;
  const int o = m->door_open;
  if (all && (r == GTAVI_DOOR_R_PARTIAL || r == GTAVI_DOOR_R_UNCHANGED)) {
    out->count = (int32_t)gtavi_bits(m->door_in);  // read in place, never merely sent
    out->total = (int32_t)gtavi_bits(m->door_mask);
  }
  switch (r) {
    case GTAVI_DOOR_R_DONE:
      out->status = GTAVI_STATUS_DONE;
      out->text = all ? (o ? "All doors open" : "All doors closed") : (o ? "Opened" : "Closed");
      break;
    case GTAVI_DOOR_R_ALREADY:
      out->status = GTAVI_STATUS_DONE;
      out->text = all ? (o ? "All doors already open" : "All doors already closed")
                      : (o ? "Already open" : "Already closed");
      break;
    case GTAVI_DOOR_R_PARTIAL:
      out->status = GTAVI_STATUS_PARTIAL;
      out->text = o ? "Some doors did not open" : "Some doors did not close";
      break;
    case GTAVI_DOOR_R_UNCHANGED:
      out->status = GTAVI_STATUS_FAILED;
      out->text = all ? (o ? "No door opened" : "No door closed")
                      : (o ? "The door did not open" : "The door did not close");
      break;
    case GTAVI_DOOR_R_NO_DOOR:
      out->status = GTAVI_STATUS_FAILED;
      out->text = all ? "No doors to move" : "No such door";
      break;
    case GTAVI_DOOR_R_BROKEN:
      out->status = GTAVI_STATUS_FAILED;
      out->text = "The door is broken";
      break;
    case GTAVI_DOOR_R_LOST:
      out->status = GTAVI_STATUS_FAILED;
      out->text = "A door came off: not confirmed";
      break;
    default:
      out->status = GTAVI_STATUS_FAILED;
      out->text = "Not available right now";
      break;
  }
}

void gtavi_vehicle_lock_op(void* user, int32_t lock, gtavi_op_state* out) {
  const gtavi_worker_mem* m = (const gtavi_worker_mem*)user;
  gtavi_op_clear(out);
  const int32_t row = lock ? 1 : 2;
  if (!m) {
    return;
  }
  if (m->lock_req == row) {
    out->status = GTAVI_STATUS_PENDING;
    return;
  }
  const int32_t r = m->lock_result;
  if (m->lock_row != row || r == GTAVI_DOOR_R_NONE ||
      (r != GTAVI_DOOR_R_PENDING && !gtavi_recent(m, m->lock_tick)) || gtavi_doors_common(r, out)) {
    return;
  }
  if (m->lock_remote && gtavi_body_visible(m)) {
    if (!m->cur_veh_known || m->body_ctx_ped != m->lock_ped || m->cur_veh[0] || m->cur_veh[1]) {
      return;
    }
  } else if (gtavi_body_stale(m, m->lock_ped, m->lock_veh)) {
    return;
  }
  switch (r) {
    case GTAVI_DOOR_R_DONE:
      out->status = GTAVI_STATUS_DONE;
      out->text = lock ? "Locked" : "Unlocked";
      break;
    case GTAVI_DOOR_R_ALREADY:
      out->status = GTAVI_STATUS_DONE;
      out->text = lock ? "Already locked" : "Already unlocked";
      break;
    case GTAVI_DOOR_R_UNCHANGED:
      out->status = GTAVI_STATUS_FAILED;
      out->text = lock ? "The doors did not lock" : "The doors did not unlock";
      break;
    case GTAVI_DOOR_R_BAD_SAMPLE:
      out->status = GTAVI_STATUS_FAILED;
      out->text = "No lock reading";
      break;
    default:
      out->status = GTAVI_STATUS_FAILED;
      out->text = "Not available right now";
      break;
  }
}

static int gtavi_doors_sampled(const gtavi_worker_mem* m) {
  return (m->door_ctx_veh[0] || m->door_ctx_veh[1]) && gtavi_same_veh(m->door_ctx_veh, m->cur_veh);
}

const char* gtavi_vehicle_door_reason(void* user, int32_t target, int32_t open) {
  const gtavi_worker_mem* m = (const gtavi_worker_mem*)user;
  if (m && gtavi_body_visible(m) && !m->body_ctx_ped) {
    return "No reading yet";
  }
  if (m && m->door_req && !gtavi_door_busy(m, target, open)) {
    return "Another change to this car is still running";
  }
  if (!m || !gtavi_doors_sampled(m)) {
    return 0;
  }
  if (target == GTAVI_DOOR_ALL) {
    return (m->door_ctx_present & ~m->door_ctx_broken) ? 0 : "No doors";
  }
  if (target < 0 || target >= GTAVI_DOOR_COUNT || !(m->door_ctx_present & (1u << target))) {
    return "No such door";
  }
  return (m->door_ctx_broken & (1u << target)) ? "Door broken" : 0;
}

int32_t gtavi_vehicle_lock_status(void* user) {
  const gtavi_worker_mem* m = (const gtavi_worker_mem*)user;
  return (m && gtavi_doors_sampled(m)) ? m->door_ctx_lock : -1;
}

// --- Vehicle > Wheels (vehicle.h GTAVI_WHL_*) ------------------------------------------------

static const uint32_t k_whl_selector[GTAVI_WHL_TYRES] = {0u, 1u, 4u, 5u};  // the stock four
static const uint32_t k_whl_part[GTAVI_WHL_TYRES] = {0x94A199FBu, 0xEADAC043u, 0x9BB1495Cu,
                                                     0xCCAFD2C5u};  // GTAVI_WHL_PART_RAW_MIN

// Each wheel part's raw damage (-1 = the native is missing or the reading is not a number).
static uint32_t gtavi_whl_raw(gtavi_worker_mem* m, const uint64_t v[2], float* out,
                              const float* before) {
  uint32_t mask = 0;
  for (uint32_t t = 0; t < GTAVI_WHL_TYRES; ++t) {
    float damage = -1.0f;
    if (GTAVI_NAT(m, VEH_PART_RAW_DAMAGE)) {
      const float r =
          bits_f32((uint32_t)GTAVI_ECALL1(m, VEH_PART_RAW_DAMAGE, v, GTAVI_PLAIN, k_whl_part[t]));
      damage = r == r ? r : -1.0f;
    }
    if (out) out[t] = damage;
    // Losing a reading cannot confirm a repair of a previously damaged part.
    if (damage >= GTAVI_WHL_PART_RAW_MIN ||
        (before && damage < 0 && before[t] >= GTAVI_WHL_PART_RAW_MIN)) {
      mask |= 1u << t;
    }
  }
  return mask;
}

static int gtavi_whl_natives(const gtavi_worker_mem* m) {
  return GTAVI_NAT(m, VEH_TYRE_DAMAGE) && GTAVI_NAT(m, VEH_TYRE_IS_DAMAGED) &&
         GTAVI_NAT(m, VEH_TYRE_REPAIR);
}

// Tyres of `v` reading damaged: strict 1 = remaining 0 (flat), 0 = remaining below nominal.
static uint32_t gtavi_whl_read(gtavi_worker_mem* m, const uint64_t v[2], int strict) {
  uint32_t mask = 0;
  for (uint32_t t = 0; t < GTAVI_WHL_TYRES; ++t) {
    if (gtavi_ret_bool(GTAVI_ECALL2(m, VEH_TYRE_IS_DAMAGED, v, GTAVI_PLAIN, k_whl_selector[t],
                                    strict ? 1 : 0))) {
      mask |= 1u << t;
    }
  }
  return mask;
}

// Bulletproof Tires on (requested, or still applied to `v`).
static int gtavi_whl_bulletproof(const gtavi_worker_mem* m, const uint64_t v[2]) {
  return m->veh_tyres_requested || (m->veh_tyres.applied && gtavi_same_veh(m->veh_tyres.veh, v));
}

static void gtavi_whl_report(gtavi_worker_mem* m, int32_t r) {
  m->whl_result = r;
  m->whl_tick = m->tick_count;
}

static int gtavi_whl_sampled(const gtavi_worker_mem* m) {
  return m->cur_veh_known && (m->cur_veh[0] || m->cur_veh[1]) &&
         gtavi_same_veh(m->whl_ctx_veh, m->cur_veh);
}

static int gtavi_whl_verifying(const gtavi_worker_mem* m, int32_t op, int32_t tyre) {
  return m->whl_frames && m->whl_op == op && m->whl_tyre == tyre;
}

void gtavi_vehicle_tyre_request(void* user, int32_t op, int32_t tyre) {
  gtavi_worker_mem* m = (gtavi_worker_mem*)user;
  if (!m || m->release_all || m->whl_req || (gtavi_body_visible(m) && !gtavi_whl_sampled(m)) ||
      gtavi_whl_verifying(m, op, tyre)) {
    return;
  }
  if ((op == GTAVI_WHL_OP_POP || op == GTAVI_WHL_OP_REPAIR) && tyre >= 0 && tyre <= GTAVI_WHL_ALL &&
      !(op == GTAVI_WHL_OP_POP && tyre == GTAVI_WHL_ALL)) {
    m->whl_req_checked = 0;
    m->whl_req = op;
    m->whl_req_tyre = tyre;
    m->whl_req_ped = m->whl_ctx_ped;
    m->whl_req_veh[0] = m->whl_ctx_veh[0];
    m->whl_req_veh[1] = m->whl_ctx_veh[1];
    if (!m->whl_req_ped && m->whl_frames) {
      m->whl_req_ped = m->whl_ped;
      m->whl_req_veh[0] = m->whl_veh[0];
      m->whl_req_veh[1] = m->whl_veh[1];
    }
  }
}

static void gtavi_whl_start(gtavi_worker_mem* m) {
  const int32_t op = m->whl_req, tyre = m->whl_req_tyre;
  m->whl_req = 0;
  m->whl_op = op;
  m->whl_tyre = tyre;
  m->whl_mask = 0;
  m->whl_done = 0;
  uint64_t ped, v[2];
  if (!gtavi_whl_natives(m) || !gtavi_doors_where(m, &ped, v)) {
    gtavi_whl_report(m, GTAVI_WHL_R_UNAVAILABLE);
    return;
  }
  if (!v[0] && !v[1]) {
    gtavi_whl_report(m, GTAVI_WHL_R_NO_VEHICLE);
    return;
  }
  // Input precedes the context refresh. The car may change on the confirmation tick itself.
  if (m->whl_req_ped && ped != m->whl_req_ped) {
    gtavi_whl_report(m, GTAVI_WHL_R_CHARACTER);
    return;
  }
  if (m->whl_req_ped && !gtavi_same_veh(v, m->whl_req_veh)) {
    gtavi_whl_report(m, GTAVI_WHL_R_REPLACED);
    return;
  }
  m->whl_veh[0] = v[0];
  m->whl_veh[1] = v[1];
  m->whl_ped = ped;
  const uint32_t want = tyre == GTAVI_WHL_ALL ? (1u << GTAVI_WHL_TYRES) - 1u : 1u << tyre;
  uint32_t mask;
  if (op == GTAVI_WHL_OP_POP) {
    if (gtavi_whl_bulletproof(m, v)) {
      gtavi_whl_report(m, GTAVI_WHL_R_BULLETPROOF);
      return;
    }
    const uint32_t flat = gtavi_whl_read(m, v, 1);
    m->whl_flat_base = flat & ~want;
    mask = want & ~flat;
  } else {
    // A tyre that reads intact still counts when its wheel part reads damaged (the rim look).
    mask = want & (gtavi_whl_read(m, v, 0) | gtavi_whl_raw(m, v, m->whl_raw_before, 0));
  }
  if (!mask) {
    gtavi_whl_report(m, GTAVI_WHL_R_ALREADY);
    return;
  }
  for (uint32_t t = 0; t < GTAVI_WHL_TYRES; ++t) {
    if (!(mask & (1u << t))) {
      continue;
    }
    if (op == GTAVI_WHL_OP_POP) {
      // The bool is 1, as the script robbergetawaydriver sends it, because that also submits the
      // wheel's second operation. With 0 the tyre is only damaged, not flat.
      GTAVI_ECALL3(m, VEH_TYRE_DAMAGE, v, GTAVI_PLAIN, k_whl_selector[t], 1,
                   f32_bits(GTAVI_WHL_MAGNITUDE));
    } else {
      if (GTAVI_NAT(m, VEH_PART_REPAIR)) {  // the part first, as stock pairs them
        GTAVI_ECALL1(m, VEH_PART_REPAIR, v, GTAVI_PLAIN, k_whl_part[t]);
        m->whl_part_sends++;
      }
      GTAVI_ECALL1(m, VEH_TYRE_REPAIR, v, GTAVI_PLAIN, k_whl_selector[t]);
    }
    m->whl_sends++;
  }
  m->whl_mask = mask;
  m->whl_frames = GTAVI_WHL_VERIFY_FRAMES;
  m->whl_ctx_veh[0] = m->whl_ctx_veh[1] = 0;  // the rows read again
  gtavi_whl_report(m, GTAVI_WHL_R_PENDING);
}

// Later ticks only: the same player in the same vehicle, each changed tyre read.
static void gtavi_whl_verify(gtavi_worker_mem* m) {
  if (!m->whl_frames) {
    return;
  }
  uint64_t ped, v[2];
  if (!gtavi_body_observe(m, &ped, v, &m->whl_req, &m->whl_req_checked)) {
    return;
  }
  const int32_t moved = gtavi_doors_moved(ped, v, m->whl_ped, m->whl_veh);
  if (moved) {
    m->whl_frames = 0;
    gtavi_whl_report(m, moved == GTAVI_DOOR_R_CHARACTER ? GTAVI_WHL_R_CHARACTER
                        : moved == GTAVI_DOOR_R_LEFT    ? GTAVI_WHL_R_LEFT
                                                        : GTAVI_WHL_R_REPLACED);
    return;
  }
  const int pop = m->whl_op == GTAVI_WHL_OP_POP;
  const uint32_t flat = gtavi_whl_read(m, v, 1);
  uint32_t worn = gtavi_whl_read(m, v, 0);
  if (!pop) {
    worn |= gtavi_whl_raw(m, v, m->whl_raw_after, m->whl_raw_before);
  }
  m->whl_done = pop ? flat & m->whl_mask : m->whl_mask & ~worn;
  if (m->whl_done == m->whl_mask) {
    m->whl_frames = 0;
    const uint32_t others = flat & ~m->whl_mask & ~m->whl_flat_base;
    gtavi_whl_report(m, pop && others ? GTAVI_WHL_R_SIBLING : GTAVI_WHL_R_DONE);
  } else if (--m->whl_frames == 0) {
    const int some = pop ? (worn & m->whl_mask) != 0 : m->whl_done != 0;
    gtavi_whl_report(m, some ? GTAVI_WHL_R_PARTIAL : GTAVI_WHL_R_UNCHANGED);
  }
}

static void gtavi_whl_sample(gtavi_worker_mem* m) {
  const int in_veh = m->cur_veh_known && (m->cur_veh[0] || m->cur_veh[1]);
  const uint64_t ped = in_veh && m->body_ctx_ped && gtavi_whl_natives(m) ? m->body_ctx_ped : 0;
  const int changed = ped != m->whl_ctx_ped || !gtavi_same_veh(m->whl_ctx_veh, m->cur_veh);
  if (m->menu_confirm && (!ped || changed)) {
    gtavi_menu_cancel_confirm(&m->core, GTAVI_WHL_POP_ID);
    m->menu_confirm = (uint32_t)m->core.state.confirm;
  }
  m->whl_ctx_ped = ped;
  if (!ped) {
    m->whl_ctx_veh[0] = m->whl_ctx_veh[1] = 0;
    return;
  }
  if (!changed && m->tick_count % GTAVI_READINGS_PERIOD) {
    return;
  }
  const uint32_t flat = gtavi_whl_read(m, m->cur_veh, 1);
  const uint32_t worn = gtavi_whl_read(m, m->cur_veh, 0) | gtavi_whl_raw(m, m->cur_veh, 0, 0);
  if (flat != m->whl_ctx_flat || worn != m->whl_ctx_worn ||
      !gtavi_same_veh(m->whl_ctx_veh, m->cur_veh)) {
    m->whl_ctx_gen++;
  }
  m->whl_ctx_flat = flat;
  m->whl_ctx_worn = worn;
  m->whl_ctx_veh[0] = m->cur_veh[0];
  m->whl_ctx_veh[1] = m->cur_veh[1];
}

int32_t gtavi_vehicle_tyres_flat(void* user) {
  const gtavi_worker_mem* m = (const gtavi_worker_mem*)user;
  return (m && gtavi_whl_sampled(m)) ? (int32_t)m->whl_ctx_flat : -1;
}

int32_t gtavi_vehicle_tyres_damaged(void* user) {
  const gtavi_worker_mem* m = (const gtavi_worker_mem*)user;
  return (m && gtavi_whl_sampled(m)) ? (int32_t)m->whl_ctx_worn : -1;
}

const char* gtavi_vehicle_tyre_reason(void* user, int32_t op, int32_t tyre) {
  const gtavi_worker_mem* m = (const gtavi_worker_mem*)user;
  if (!m || tyre < 0 || tyre > GTAVI_WHL_ALL) {
    return 0;
  }
  if (m->cur_veh_known && !m->cur_veh[0] && !m->cur_veh[1]) {
    return "Not in a vehicle";
  }
  if (gtavi_whl_verifying(m, op, tyre) || (m->whl_req == op && m->whl_req_tyre == tyre)) {
    return 0;  // the pending status already blocks another press
  }
  if (m->whl_req) {
    return "Another change to this car is still running";
  }
  if (!gtavi_whl_sampled(m)) {
    return gtavi_body_visible(m) ? "No reading yet" : 0;
  }
  const uint32_t want = tyre == GTAVI_WHL_ALL ? (1u << GTAVI_WHL_TYRES) - 1u : 1u << tyre;
  if (op == GTAVI_WHL_OP_POP) {
    if (gtavi_whl_bulletproof(m, m->cur_veh)) {
      return "Bulletproof Tires is on";
    }
    return (m->whl_ctx_flat & want) == want ? "Already flat" : 0;
  }
  return (m->whl_ctx_worn & want) ? 0 : "Not damaged";
}

void gtavi_vehicle_tyre_op(void* user, int32_t op, int32_t tyre, gtavi_op_state* out) {
  const gtavi_worker_mem* m = (const gtavi_worker_mem*)user;
  gtavi_op_clear(out);
  if (!m) {
    return;
  }
  if (m->whl_req == op && m->whl_req_tyre == tyre) {
    out->status = GTAVI_STATUS_PENDING;
    return;
  }
  const int32_t r = m->whl_result;
  if (m->whl_op != op || m->whl_tyre != tyre || r == GTAVI_WHL_R_NONE ||
      (r != GTAVI_WHL_R_PENDING && !gtavi_recent(m, m->whl_tick))) {
    return;
  }
  if (gtavi_body_visible(m) &&
      (r == GTAVI_WHL_R_DONE || r == GTAVI_WHL_R_ALREADY || r == GTAVI_WHL_R_PARTIAL ||
       r == GTAVI_WHL_R_SIBLING || r == GTAVI_WHL_R_UNCHANGED || r == GTAVI_WHL_R_BULLETPROOF) &&
      (m->whl_ped != m->whl_ctx_ped || !gtavi_same_veh(m->whl_veh, m->whl_ctx_veh))) {
    return;
  }
  const int pop = op == GTAVI_WHL_OP_POP;
  out->count = (int32_t)gtavi_bits(m->whl_done);
  out->total = (int32_t)gtavi_bits(m->whl_mask);
  switch (r) {
    case GTAVI_WHL_R_PENDING:
      out->status = GTAVI_STATUS_PENDING;
      break;
    case GTAVI_WHL_R_DONE:
      out->status = GTAVI_STATUS_DONE;
      out->text = pop ? "Flat" : tyre == GTAVI_WHL_ALL ? "Tires repaired" : "Repaired";
      break;
    case GTAVI_WHL_R_SIBLING:
      out->status = GTAVI_STATUS_DONE;
      out->text = "Flat (another tire went flat too)";
      break;
    case GTAVI_WHL_R_ALREADY:
      out->status = GTAVI_STATUS_DONE;
      out->text = pop ? "Already flat" : "Not damaged";
      break;
    case GTAVI_WHL_R_PARTIAL:
      out->status = GTAVI_STATUS_PARTIAL;
      out->text = pop ? "Damaged, not flat" : "Some tires still damaged";
      break;
    case GTAVI_WHL_R_UNCHANGED:
      out->status = GTAVI_STATUS_FAILED;
      out->text = pop ? "The tire did not change (no such wheel?)" : "Still damaged";
      break;
    case GTAVI_WHL_R_REPLACED:
    case GTAVI_WHL_R_LEFT:
    case GTAVI_WHL_R_CHARACTER:
      out->status = GTAVI_STATUS_CANCELLED;
      out->text = r == GTAVI_WHL_R_REPLACED ? "Vehicle changed"
                  : r == GTAVI_WHL_R_LEFT   ? "You left the vehicle"
                                            : "Character changed";
      break;
    case GTAVI_WHL_R_STOPPED:
      out->status = GTAVI_STATUS_CANCELLED;
      out->text = "Stopped";
      break;
    case GTAVI_WHL_R_NO_VEHICLE:
      out->status = GTAVI_STATUS_FAILED;
      out->text = "Not in a vehicle";
      break;
    case GTAVI_WHL_R_BULLETPROOF:
      out->status = GTAVI_STATUS_FAILED;
      out->text = "Turn off Bulletproof Tires first";
      break;
    default:
      out->status = GTAVI_STATUS_FAILED;
      out->text = "Not available";
      break;
  }
}

// --- Vehicle > Controlled Stop (vehicle.h GTAVI_CST_*) ---------------------------------------

static int gtavi_cst_natives(const gtavi_worker_mem* m) {
  return GTAVI_NAT(m, BRING_VEHICLE_TO_HALT) && GTAVI_NAT(m, IS_VEHICLE_BROUGHT_TO_HALT) &&
         GTAVI_NAT(m, STOP_BRINGING_VEHICLE_TO_HALT) && GTAVI_NAT(m, GET_ENTITY_SPEED) &&
         GTAVI_NAT(m, GET_PED_IN_VEHICLE_SEAT);
}

static void gtavi_cst_report(gtavi_worker_mem* m, int32_t r) {
  m->cst_result = r;
  m->cst_tick = m->tick_count;
}

// Speed of `v` in m/s, or -1 when the reading is not a speed.
static float gtavi_cst_speed(gtavi_worker_mem* m, const uint64_t v[2]) {
  const float s = bits_f32((uint32_t)GTAVI_ECALL0(m, GET_ENTITY_SPEED, v, GTAVI_PLAIN));
  if (!(s == s) || s < 0.0f || s > 1000.0f) {
    return -1.0f;
  }
  m->cst_speed_dm = (uint32_t)(s * 10.0f);
  return s;
}

static int gtavi_cst_active(gtavi_worker_mem* m, const uint64_t v[2]) {
  return gtavi_ret_bool(GTAVI_ECALL0(m, IS_VEHICLE_BROUGHT_TO_HALT, v, GTAVI_PLAIN));
}

// Cancel ours (deferred by the game: the next update completes it) and wait for the inactive read.
static void gtavi_cst_release(gtavi_worker_mem* m, int32_t outcome) {
  GTAVI_ECALL0(m, STOP_BRINGING_VEHICLE_TO_HALT, m->cst_veh, GTAVI_PLAIN);
  m->cst_cancels++;
  m->cst_outcome = outcome;
  m->cst_state = GTAVI_CST_S_RELEASING;
  m->cst_frames = GTAVI_CST_RELEASE_FRAMES;
  gtavi_cst_report(m, GTAVI_CST_R_PENDING);
}

void gtavi_vehicle_halt_request(void* user, int32_t kind) {
  gtavi_worker_mem* m = (gtavi_worker_mem*)user;
  if (m && !m->release_all && !m->cst_req && m->cst_state == GTAVI_CST_S_IDLE &&
      (kind == GTAVI_CST_SHORT || kind == GTAVI_CST_LONG) &&
      gtavi_body_bind(m, &m->cst_ped, m->cst_veh)) {
    m->cst_req = kind;
  }
}

static void gtavi_cst_start(gtavi_worker_mem* m) {
  m->cst_kind = m->cst_req;
  m->cst_req = 0;
  uint64_t ped, v[2], h[2], driver[2];
  if (!gtavi_cst_natives(m) || !gtavi_doors_where(m, &ped, v) || !gtavi_player_handle(m, h)) {
    gtavi_cst_report(m, GTAVI_CST_R_UNAVAILABLE);
    return;
  }
  if (m->cst_ped && m->cst_ped != ped) {
    gtavi_cst_report(m, GTAVI_CST_R_CHARACTER);
    return;
  }
  if (!v[0] && !v[1]) {
    gtavi_cst_report(m, GTAVI_CST_R_NO_VEHICLE);
    return;
  }
  if (m->cst_ped && !gtavi_same_veh(v, m->cst_veh)) {
    gtavi_cst_report(m, GTAVI_CST_R_REPLACED);
    return;
  }
  m->cst_veh[0] = v[0];
  m->cst_veh[1] = v[1];
  m->cst_ped = ped;
  gtavi_vehicle_driver(m, v, driver);
  if (!gtavi_same_veh(driver, h)) {
    gtavi_cst_report(m, GTAVI_CST_R_NOT_DRIVER);
    return;
  }
  if (gtavi_cst_active(m, v)) {
    gtavi_cst_report(m, GTAVI_CST_R_BUSY);  // someone else's: not ours to send or cancel
    return;
  }
  const float s = gtavi_cst_speed(m, v);
  if (s < 0.0f) {
    gtavi_cst_report(m, GTAVI_CST_R_UNAVAILABLE);
    return;
  }
  if (s <= GTAVI_CST_STOPPED_MPS) {
    gtavi_cst_report(m, GTAVI_CST_R_ALREADY);
    return;
  }
  const float dist = m->cst_kind == GTAVI_CST_SHORT ? GTAVI_CST_SHORT_M : GTAVI_CST_LONG_M;
  GTAVI_ECALL4(m, BRING_VEHICLE_TO_HALT, v, GTAVI_PLAIN, f32_bits(dist), 1, 1, 0);  // stock form
  m->cst_sends++;
  m->cst_state = GTAVI_CST_S_BRAKING;
  m->cst_frames = GTAVI_CST_MAX_FRAMES;
  gtavi_cst_report(m, GTAVI_CST_R_PENDING);
}

static void gtavi_worker_halt(gtavi_worker_mem* m) {
  if (m->cst_state == GTAVI_CST_S_IDLE) {
    if (m->release_all) {
      m->cst_req = 0;
    } else if (m->cst_req) {
      gtavi_cst_start(m);
    }
    return;
  }
  if (!gtavi_cst_natives(m)) {
    return;
  }
  const int stop_all = m->release_all || gtavi_all_off_selects(m, GTAVI_RELEASE_STOP);
  if (m->cst_state == GTAVI_CST_S_BRAKING) {
    uint64_t ped, v[2];
    int32_t why = GTAVI_CST_R_NONE;
    if (stop_all) {
      why = GTAVI_CST_R_STOPPED_BY;
    } else if (gtavi_doors_where(m, &ped, v)) {
      const int32_t moved = gtavi_doors_moved(ped, v, m->cst_ped, m->cst_veh);
      why = moved == GTAVI_DOOR_R_CHARACTER ? GTAVI_CST_R_CHARACTER
            : moved == GTAVI_DOOR_R_LEFT    ? GTAVI_CST_R_LEFT
            : moved                         ? GTAVI_CST_R_REPLACED
                                            : GTAVI_CST_R_NONE;
    } else {
      return;  // no player this tick
    }
    if (why == GTAVI_CST_R_NONE) {
      const float s = gtavi_cst_speed(m, m->cst_veh);
      if (s >= 0.0f && s <= GTAVI_CST_STOPPED_MPS) {
        why = GTAVI_CST_R_STOPPED;
      } else if (!gtavi_cst_active(m, m->cst_veh)) {
        why = GTAVI_CST_R_ENDED;
      } else if (--m->cst_frames == 0) {
        why = GTAVI_CST_R_NOT_STOPPED;
      }
    }
    if (why != GTAVI_CST_R_NONE) {
      gtavi_cst_release(m, why);  // a cancel on an inactive halt is harmless and gives the read
    }
    return;
  }
  // RELEASING / UNRESOLVED: the halt must read inactive on the vehicle it went to.
  if (!gtavi_cst_active(m, m->cst_veh)) {
    m->cst_state = GTAVI_CST_S_IDLE;
    m->cst_frames = 0;
    gtavi_cst_report(m, m->cst_outcome);
    return;
  }
  if (m->cst_state == GTAVI_CST_S_RELEASING && --m->cst_frames == 0) {
    m->cst_state = GTAVI_CST_S_UNRESOLVED;
    gtavi_cst_report(m, GTAVI_CST_R_UNRESOLVED);
  }
  if (m->cst_state == GTAVI_CST_S_UNRESOLVED && (stop_all || m->tick_count % 30u == 0)) {
    GTAVI_ECALL0(m, STOP_BRINGING_VEHICLE_TO_HALT, m->cst_veh, GTAVI_PLAIN);
    m->cst_cancels++;
  }
}

// Keep the shared warning visible to the translator inventory as a literal return.
static const char* gtavi_cst_warning(void) {
  return "Stop active. Retry when the brake releases";
}

const char* gtavi_vehicle_halt_unavailable(void* user) {
  const gtavi_worker_mem* m = (const gtavi_worker_mem*)user;
  if (m && m->cst_state == GTAVI_CST_S_UNRESOLVED) {
    return gtavi_cst_warning();
  }
  if (!m || !gtavi_cst_natives(m)) {
    return "Not in this build";
  }
  if (m->cur_veh_known && !m->cur_veh[0] && !m->cur_veh[1]) {
    return "Not in a vehicle";
  }
  if (m->cst_state != GTAVI_CST_S_IDLE || m->cst_req) {
    return "Braking";
  }
  return gtavi_body_visible(m) && !m->body_ctx_ped ? "No reading yet" : 0;
}

void gtavi_vehicle_halt_op(void* user, int32_t kind, gtavi_op_state* out) {
  const gtavi_worker_mem* m = (const gtavi_worker_mem*)user;
  gtavi_op_clear(out);
  if (!m) {
    return;
  }
  if (m->cst_req) {
    if (m->cst_req == kind) {
      out->status = GTAVI_STATUS_PENDING;
    }
    return;
  }
  const int32_t r = m->cst_result;
  if (r == GTAVI_CST_R_UNRESOLVED) {
    out->status = GTAVI_STATUS_FAILED;
    out->text = gtavi_cst_warning();
    return;
  }
  if (m->cst_kind != kind || r == GTAVI_CST_R_NONE ||
      (r != GTAVI_CST_R_PENDING && !gtavi_recent(m, m->cst_tick))) {
    return;
  }
  if ((r == GTAVI_CST_R_STOPPED || r == GTAVI_CST_R_NOT_STOPPED || r == GTAVI_CST_R_ENDED ||
       r == GTAVI_CST_R_ALREADY || r == GTAVI_CST_R_BUSY || r == GTAVI_CST_R_NOT_DRIVER) &&
      gtavi_body_stale(m, m->cst_ped, m->cst_veh)) {
    return;
  }
  static const struct {
    int32_t r;
    int32_t status;
    const char* text;
  } k[] = {
      {GTAVI_CST_R_PENDING, GTAVI_STATUS_PENDING, "Braking"},
      {GTAVI_CST_R_STOPPED, GTAVI_STATUS_DONE, "Stopped"},
      {GTAVI_CST_R_NOT_STOPPED, GTAVI_STATUS_FAILED, "Did not stop; brake released"},
      {GTAVI_CST_R_ENDED, GTAVI_STATUS_PARTIAL, "The brake ended before a stop"},
      {GTAVI_CST_R_ALREADY, GTAVI_STATUS_DONE, "Already stopped"},
      {GTAVI_CST_R_BUSY, GTAVI_STATUS_FAILED, "The vehicle is already braking"},
      {GTAVI_CST_R_NOT_DRIVER, GTAVI_STATUS_FAILED, "Only the driver"},
      {GTAVI_CST_R_NO_VEHICLE, GTAVI_STATUS_FAILED, "Not in a vehicle"},
      {GTAVI_CST_R_UNAVAILABLE, GTAVI_STATUS_FAILED, "Not available"},
      {GTAVI_CST_R_LEFT, GTAVI_STATUS_CANCELLED, "You left the vehicle"},
      {GTAVI_CST_R_REPLACED, GTAVI_STATUS_CANCELLED, "Vehicle changed"},
      {GTAVI_CST_R_CHARACTER, GTAVI_STATUS_CANCELLED, "Character changed"},
      {GTAVI_CST_R_STOPPED_BY, GTAVI_STATUS_CANCELLED, "Stopped"},
  };
  for (uint32_t i = 0; i < sizeof(k) / sizeof(k[0]); ++i) {
    if (k[i].r == r) {
      out->status = k[i].status;
      out->text = k[i].text;
      return;
    }
  }
}

GTAVI_SHARED void gtavi_worker_wheels(gtavi_worker_mem* m) {
  if (m->release_all) {
    m->whl_req = 0;
    if (m->whl_frames) {
      m->whl_frames = 0;
      gtavi_whl_report(m, GTAVI_WHL_R_STOPPED);
    }
  } else {
    gtavi_whl_verify(m);  // changes sent on an earlier tick
    if (m->whl_req && !m->whl_frames) {
      gtavi_whl_start(m);
    }
    gtavi_whl_sample(m);
  }
  gtavi_worker_halt(m);
}

const char* gtavi_vehicle_lock_word(int32_t status) {
  return status == (int32_t)GTAVI_DOORS_LOCKED     ? "Locked"
         : status == (int32_t)GTAVI_DOORS_UNLOCKED ? "Unlocked"
                                                   : 0;
}

GTAVI_SHARED gtavi_job_phase gtavi_halt_job_state(const gtavi_worker_mem* m) {
  if (m->cst_state != GTAVI_CST_S_IDLE) {
    return GTAVI_JOB_RUNNING;
  }
  return m->cst_req ? GTAVI_JOB_WAITING : GTAVI_JOB_IDLE;
}

GTAVI_SHARED void gtavi_halt_job_stop(gtavi_worker_mem* m) {
  if (!m->release_all && m->cst_req) {
    if (m->cst_state == GTAVI_CST_S_IDLE) {
      m->cst_kind = m->cst_req;
      gtavi_cst_report(m, GTAVI_CST_R_STOPPED_BY);
    }
    m->cst_req = 0;
  }
  // An owned halt is released from its own tick once it sees either stop.
}

GTAVI_SHARED void gtavi_vehicle_locks_release(gtavi_worker_mem* m) {
  m->lock_release = m->lock_owned;
}

GTAVI_SHARED void gtavi_vehicle_body_release(gtavi_worker_mem* m) {
  if (m->release_all) {
    return;  // the retirement service already drops and reports its pending work
  }
  if (m->door_req && !m->door_frames) {
    m->door_row = m->door_req - 1;
    m->door_open = m->door_req_open;
    gtavi_door_report(m, GTAVI_DOOR_R_STOPPED);
  }
  if (m->lock_req && !m->lock_frames) {
    m->lock_row = m->lock_req;
    gtavi_lock_report(m, GTAVI_DOOR_R_STOPPED);
  }
  if (m->whl_req && !m->whl_frames) {
    m->whl_op = m->whl_req;
    m->whl_tyre = m->whl_req_tyre;
    gtavi_whl_report(m, GTAVI_WHL_R_STOPPED);
  }
  m->door_req = m->lock_req = m->whl_req = 0;
}
