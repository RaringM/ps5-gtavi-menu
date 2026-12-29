// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) RaringM
// Rides: one of your people drives the car you sit in to a destination. The worker's side, from the
// drive task to a stopped car. The rules are in people.h.

#include "menu/core/worker_internal.h"
#include "menu/features/people/people.h"

GTAVI_SHARED void gtavi_rt_log(gtavi_worker_mem* m, uint32_t code, int32_t value) {
  const uint32_t i = m->rt_n % GTAVI_RT_N;
  m->rt_tick[i] = m->tick_count;
  m->rt_ev[i] = code << 24 | ((uint32_t)value & 0xffffffu);
  m->rt_n++;
}

// --- Vehicle > Chauffeur (people.h GTAVI_CH_*) ----------------------------------------------

static int gtavi_ch_natives(const gtavi_worker_mem* m) {
  return GTAVI_NAT(m, TASK_VEHICLE_DRIVE_TO_DESTINATION) && GTAVI_NAT(m, GET_SCRIPT_TASK_STATUS) &&
         GTAVI_NAT(m, CANCEL_SCRIPT_TASK) && GTAVI_NAT(m, GET_PED_IN_VEHICLE_SEAT) &&
         GTAVI_NAT(m, GET_ENTITY_SPEED) && GTAVI_NAT(m, GET_ENTITY_COORDS) &&
         GTAVI_NAT(m, GET_VEHICLE_PED_IS_USING) && GTAVI_NAT(m, IS_WAYPOINT_ACTIVE) &&
         GTAVI_NAT(m, GET_WAYPOINT_COORDS);
}

static GTAVI_OUTLINE void gtavi_ch_report(gtavi_worker_mem* m, int32_t r) {
  m->ch_result = r;
  m->ch_tick = m->tick_count;
  m->ch_offer_result.actor = 0;
}

static void gtavi_ch_report_offer(gtavi_worker_mem* m, int32_t r) {
  gtavi_ch_report(m, r);
  m->ch_offer_result.actor = m->ch_ctx_actor;
  m->ch_offer_result.veh[0] = m->ch_ctx_veh[0];
  m->ch_offer_result.veh[1] = m->ch_ctx_veh[1];
}

// The waypoint's x, y with the same guards as Teleport to Waypoint (the natives dereference the
// waypoint state unchecked). 0 = not ready or no waypoint.
GTAVI_SHARED int gtavi_ch_waypoint(gtavi_worker_mem* m, float* x, float* y) {
  if (!m->hud_init_guard || !m->waypoint_state_ptr ||
      !*(const volatile uint8_t*)(uintptr_t)m->hud_init_guard ||
      !*(const volatile uint64_t*)(uintptr_t)m->waypoint_state_ptr) {
    return 0;
  }
  gtavi_world_call(m, GTAVI_NAT(m, IS_WAYPOINT_ACTIVE), 0);
  if (!(m->world_call.ret[0] & 0xff)) {
    return 0;
  }
  float w[3];
  gtavi_world_call(m, GTAVI_NAT(m, GET_WAYPOINT_COORDS), 0);
  gtavi_ret_vec3(m, w);
  *x = w[0];
  *y = w[1];
  return *x == *x && *y == *y && !(*x == 0.0f && *y == 0.0f);
}

static int32_t gtavi_ch_status(gtavi_worker_mem* m, const uint64_t ped[2]) {
  m->ch_status =
      gtavi_ret_i32(GTAVI_ECALL2(m, GET_SCRIPT_TASK_STATUS, ped, GTAVI_PLAIN, GTAVI_CH_TASK, 0));
  return m->ch_status;
}

GTAVI_SHARED int gtavi_ch_task_active(int32_t status) {
  return status == 0 || status == 1;  // waiting to start / performing
}

// 1 while a chauffeur ride of slot s is on (its drive task holds the seat).
GTAVI_SHARED GTAVI_OUTLINE int gtavi_ch_driving_slot(const gtavi_worker_mem* m, uint32_t s) {
  return m->ch_state != GTAVI_CH_S_IDLE && m->ch_slot == (int32_t)s &&
         m->ch_actor == m->actors[s].id;
}

// 1 while the wheel of slot s is the ride's: a reading missed for the rest of a frame, also of the
// one the ride ended in, does not take it from the driver. The ride has its own limits.
GTAVI_SHARED GTAVI_OUTLINE int gtavi_ch_keeps_wheel(const gtavi_worker_mem* m, uint32_t s) {
  return (m->ch_state != GTAVI_CH_S_IDLE || m->ch_tick == m->tick_count) &&
         m->ch_slot == (int32_t)s && m->ch_actor == m->actors[s].id;
}

// The driver still exists, but cannot be read this frame.
static int gtavi_ch_driver_unread(gtavi_worker_mem* m) {
  const uint32_t s = (uint32_t)m->ch_slot;
  return gtavi_ch_driving_slot(m, s) &&
         gtavi_ac_identity_state(m, m->ch_driver, m->actors[s].ptr, m->actors[s].model) ==
             GTAVI_AC_ID_UNREADABLE;
}

static int gtavi_ch_vehicle(gtavi_worker_mem* m, const uint64_t player[2], uint64_t v[2]) {
  if (!GTAVI_NAT(m, GET_VEHICLE_PED_IS_USING)) {
    return 0;
  }
  gtavi_ped_vehicle(m, player, v);
  return 1;
}

// Ride trace: a read-only log, sampled every frame while somebody holds the wheel or drives a ride;
// a value is logged only when it changes. The ped flags below tell whether the game has reset a
// ped's flags to their defaults (target header GTAVI_PFLAG_RESET_*): the 16 that reset to 1, and
// the first 24 that reset to 0 (51 itself left out), in table order.
static const uint16_t gtavi_rt_pf_one[16] = {509, 4,   22,  23,  31,  70,  79,  84,
                                             201, 202, 213, 216, 264, 308, 310, 764};
static const uint16_t gtavi_rt_pf_zero[24] = {15, 14,  17, 18, 194, 16, 119, 6,  3,  8,  20, 25,
                                              26, 548, 32, 33, 36,  37, 38,  39, 40, 41, 42, 43};
static void gtavi_rt_pflags(gtavi_worker_mem* m, const uint64_t* player, int32_t* one,
                            int32_t* zero) {
  uint32_t a = 0, b = 0;
  for (uint32_t k = 0; k < 16; ++k) {
    a |= (uint32_t)gtavi_ret_bool(
             GTAVI_ECALL1(m, GET_PED_CONFIG_FLAG, player, GTAVI_PLAIN, gtavi_rt_pf_one[k]))
         << k;
  }
  for (uint32_t k = 0; k < 24; ++k) {
    b |= (uint32_t)gtavi_ret_bool(
             GTAVI_ECALL1(m, GET_PED_CONFIG_FLAG, player, GTAVI_PLAIN, gtavi_rt_pf_zero[k]))
         << k;
  }
  *one = (int32_t)a;
  *zero = (int32_t)b;
}
GTAVI_SHARED void gtavi_rt_sample(gtavi_worker_mem* m, const uint64_t* player) {
  int32_t s = -1;
  for (uint32_t i = 0; i < GTAVI_ACTORS_MAX && s < 0; ++i) {
    if (m->actors[i].state != GTAVI_ACTOR_FREE && !gtavi_ac_played(m, i) &&
        (m->actors[i].at_wheel || gtavi_ch_driving_slot(m, i))) {
      s = (int32_t)i;
    }
  }
  if (s < 0 || !GTAVI_NAT(m, GET_PED_IN_VEHICLE_SEAT) || !GTAVI_NAT(m, GET_SCRIPT_TASK_STATUS)) {
    m->rt_slot = -1;
    for (uint32_t k = 0; k < 7; ++k) {
      m->rt_last[k] = -99;
    }
    m->rt_pf_tick = 0;
    return;
  }
  const uint64_t* h = m->actors[s].h;
  const uint64_t* v = gtavi_ch_driving_slot(m, (uint32_t)s) ? m->ch_veh : m->actors[s].board_veh;
  if (m->rt_slot != s || !gtavi_same_veh(m->rt_subject_veh, v)) {  // a new trial: marked, fresh
    m->rt_slot = s;
    m->rt_subject_veh[0] = v[0];
    m->rt_subject_veh[1] = v[1];
    for (uint32_t k = 0; k < 7; ++k) {
      m->rt_last[k] = -99;
    }
    m->rt_pf_tick = 0;
    gtavi_rt_log(m, GTAVI_RT_SUBJECT, (int32_t)m->actors[s].id);
    gtavi_rt_log(m, GTAVI_RT_SUBJECT_VEH, (int32_t)(uint32_t)v[0]);
  }
  int32_t now[7];
  uint64_t o[2];
  gtavi_board_occupant(m, v, -1, o);
  now[0] = gtavi_same_veh(o, h) ? 1 : (!o[0] && !o[1]) ? 0 : 2;
  now[1] = player ? 0 : -1;
  uint64_t pv[2];
  if (player && gtavi_ch_vehicle(m, player, pv)) {
    if ((pv[0] || pv[1]) && gtavi_same_veh(pv, v)) {
      now[1] = 1;
      for (int32_t seat = -1; seat < 3 && now[1] == 1; ++seat) {  // driver + 3: a car's usual seats
        gtavi_board_occupant(m, v, seat, o);
        if (gtavi_same_veh(o, player)) {
          now[1] = seat + 2;
        }
      }
    }
  }
  now[2] = gtavi_ret_i32(
      GTAVI_ECALL2(m, GET_SCRIPT_TASK_STATUS, h, GTAVI_PLAIN, GTAVI_ACTOR_WHEEL_TASK, 0));
  now[3] = gtavi_ch_driving_slot(m, (uint32_t)s)
               ? m->ch_status  // the ride reads 205 itself each frame: not read twice
               : gtavi_ret_i32(
                     GTAVI_ECALL2(m, GET_SCRIPT_TASK_STATUS, h, GTAVI_PLAIN, GTAVI_CH_TASK, 0));
  // Group membership: it may keep a person from driving.
  now[4] = (m->actors[s].group[0] || m->actors[s].group[1]) && GTAVI_NAT(m, IS_PED_GROUP_MEMBER)
               ? gtavi_ac_member(m, (uint32_t)s)
               : -1;
  now[5] = player && GTAVI_NAT(m, GET_PED_CONFIG_FLAG)
               ? gtavi_ret_bool(GTAVI_ECALL1(m, GET_PED_CONFIG_FLAG, player, GTAVI_PLAIN,
                                             GTAVI_PED_FLAG_NO_AUTO_SHUFFLE))
               : -1;
  now[6] = GTAVI_NAT(m, IS_PED_IN_ANY_VEHICLE)
               ? gtavi_ret_bool(GTAVI_ECALL3(m, IS_PED_IN_ANY_VEHICLE, h, GTAVI_PLAIN, 0, 0, 1))
               : -1;
  // The PCF 51 fingerprint: a baseline while 51 reads 1 (refreshed each GTAVI_READINGS_PERIOD), and
  // on its drop the baseline and the masks now (chauffeur ride-end study, step 1).
  if (player && GTAVI_NAT(m, GET_PED_CONFIG_FLAG)) {
    if (now[5] == 1 && (!m->rt_pf_tick || m->tick_count - m->rt_pf_tick >= GTAVI_READINGS_PERIOD)) {
      gtavi_rt_pflags(m, player, &m->rt_pf_one, &m->rt_pf_zero);
      m->rt_pf_tick = m->tick_count ? m->tick_count : 1u;
    } else if (now[5] == 0 && m->rt_last[5] == 1 && m->rt_pf_tick) {
      int32_t one = 0, zero = 0;
      gtavi_rt_pflags(m, player, &one, &zero);
      gtavi_rt_log(m, GTAVI_RT_PF_ONE_BASE, m->rt_pf_one);
      gtavi_rt_log(m, GTAVI_RT_PF_ZERO_BASE, m->rt_pf_zero);
      gtavi_rt_log(m, GTAVI_RT_PF_ONE_EDGE, one);
      gtavi_rt_log(m, GTAVI_RT_PF_ZERO_EDGE, zero);
    }
  }
  static const uint32_t code[7] = {GTAVI_RT_SEAT_DRV, GTAVI_RT_SEAT_PLY, GTAVI_RT_T219,
                                   GTAVI_RT_T205,     GTAVI_RT_MEMBER,   GTAVI_RT_PCF51,
                                   GTAVI_RT_DRV_INVEH};
  for (uint32_t k = 0; k < 7; ++k) {
    if (now[k] != m->rt_last[k]) {
      m->rt_last[k] = now[k];
      gtavi_rt_log(m, code[k], now[k]);
    }
  }
}

// The menu actor slot whose handle sits in seat -1 of `v` (not played), or -1.
static int gtavi_ch_driver_slot(gtavi_worker_mem* m, const uint64_t v[2], uint64_t driver[2]) {
  gtavi_vehicle_driver(m, v, driver);
  const int s = (driver[0] || driver[1]) ? gtavi_ac_slot_of(m, driver) : -1;
  return (s >= 0 && !gtavi_ac_played(m, (uint32_t)s)) ? s : -1;
}

static int gtavi_ch_distance(gtavi_worker_mem* m, const uint64_t v[2], const float d[3],
                             float vp[3]) {
  if (!gtavi_entity_xyz(m, v, vp) || !__builtin_isfinite(vp[2])) {
    return 0;
  }
  const float dx = vp[0] - d[0], dy = vp[1] - d[1];
  const float metres = gtavi_icon_sqrt(dx * dx + dy * dy);
  // Keep even a rounded, grouped distance within Journey's row value.
  if (!(metres <= 1e7f)) {
    return 0;
  }
  m->ch_dist = metres;
  return 1;
}

GTAVI_SHARED int gtavi_ch_riding(const gtavi_worker_mem* m) {
  return m->ch_state == GTAVI_CH_S_STARTING || m->ch_state == GTAVI_CH_S_DRIVING;
}

static int32_t gtavi_ch_pace(int32_t speed) {
  return speed == GTAVI_CH_FAST || speed == GTAVI_CH_VERY_FAST ? speed : GTAVI_CH_NORMAL;
}
static float gtavi_ch_mps(int32_t speed) {
  return speed == GTAVI_CH_VERY_FAST ? 45.0f : speed == GTAVI_CH_FAST ? 30.0f : 15.0f;
}

// A new ride when idle, a retarget during one; never while a ride is ending.
static int gtavi_ch_queue(gtavi_worker_mem* m, int32_t req, int32_t speed) {
  if (!m || m->release_all || (m->ch_state != GTAVI_CH_S_IDLE && !gtavi_ch_riding(m))) {
    return 0;
  }
  // A pending start freezes the row's driver, vehicle and rider in gtavi_ch_sample.
  m->ch_req = req;
  m->ch_speed_req = gtavi_ch_pace(speed);
  return 1;
}

void gtavi_chauffeur_request(void* user, int32_t speed) {
  gtavi_ch_queue((gtavi_worker_mem*)user, GTAVI_CH_REQ_WAYPOINT, speed);
}

int gtavi_chauffeur_request_to(void* user, float x, float y, float z, int32_t speed) {
  gtavi_worker_mem* m = (gtavi_worker_mem*)user;
  if (!m || !(x == x && y == y) || x > 1e6f || x < -1e6f || y > 1e6f || y < -1e6f) {
    return 0;
  }
  m->ch_req_dest[0] = x;
  m->ch_req_dest[1] = y;
  m->ch_req_dest[2] = z;
  return gtavi_ch_queue(m, GTAVI_CH_REQ_TO, speed);
}

int gtavi_chauffeur_set_speed(void* user, int32_t speed) {
  gtavi_worker_mem* m = (gtavi_worker_mem*)user;
  if (!m || m->release_all || !gtavi_ch_riding(m) || !GTAVI_NAT(m, SET_DRIVE_TASK_CRUISE_SPEED)) {
    return 0;
  }
  if (m->ch_req == GTAVI_CH_REQ_NONE || m->ch_req == GTAVI_CH_REQ_SPEED) {
    m->ch_req = GTAVI_CH_REQ_SPEED;
  }  // a queued retarget carries the new pace itself
  m->ch_speed_req = gtavi_ch_pace(speed);
  return 1;
}

int32_t gtavi_chauffeur_speed(void* user) {
  const gtavi_worker_mem* m = (const gtavi_worker_mem*)user;
  return (m && gtavi_ch_riding(m)) ? m->ch_speed : -1;
}

int32_t gtavi_chauffeur_speed_requested(void* user) {
  const gtavi_worker_mem* m = (const gtavi_worker_mem*)user;
  return (m && (gtavi_ch_riding(m) || m->ch_req)) ? m->ch_speed_req : -1;
}

void gtavi_chauffeur_stop(void* user) {
  gtavi_worker_mem* m = (gtavi_worker_mem*)user;
  if (m && (m->ch_state == GTAVI_CH_S_STARTING || m->ch_state == GTAVI_CH_S_DRIVING)) {
    m->ch_req = GTAVI_CH_REQ_STOP;
  }
}

// The destination a request names: the waypoint or the chosen point, at the car's height unless
// the point has one. 0 = ready, else the refusal.
static int32_t gtavi_ch_dest(gtavi_worker_mem* m, int32_t req, const uint64_t v[2], float d[3]) {
  float x, y, vp[3];
  if (req == GTAVI_CH_REQ_TO) {
    x = m->ch_req_dest[0];
    y = m->ch_req_dest[1];
  } else if (!gtavi_ch_waypoint(m, &x, &y)) {
    return GTAVI_CH_R_NO_WAYPOINT;
  }
  d[0] = x;
  d[1] = y;
  if (!gtavi_ch_distance(m, v, d, vp)) {
    return GTAVI_CH_R_NO_POSITION;
  }
  m->ch_start_dist = m->ch_dist;
  const float z = m->ch_req_dest[2];
  // The waypoint has no height: the car's (the road search finds its level).
  d[2] = (req == GTAVI_CH_REQ_TO && z == z && z > -1e5f && z < 1e5f) ? z : vp[2];
  return 0;
}

// One stock drive (task 205) for the ride's driver in v to d. 0 = refused, and nothing changed.
static int gtavi_ch_send(gtavi_worker_mem* m, const uint64_t v[2], const float d[3],
                         int32_t speed) {
  uint64_t* a = m->world_call.args;
  a[2] = v[0];
  a[3] = v[1];
  a[4] = vec_xy(d[0], d[1]);
  a[5] = vec_xy(d[2], 0.0f);
  a[6] = f32_bits(speed == GTAVI_CH_NORMAL ? 15.0f : 30.0f);  // Very Fast: 30, then the cruise
  a[7] = 0x104007u;  // the stock form whose speed is clamped to 10..30 (driving style)
  // Cell 8 is the driving mode. The game's helper (linked 0x6d6c1b0) refuses anything above 9 (`cmp
  // r12d, 9; jg`), and then there is no task at all (status 7). The game's scripts use 0..8; 3 is
  // the helper's own default.
  a[8] = 3u;
  a[9] = f32_bits(50.0f);
  a[10] = f32_bits(10.0f);
  a[11] = 0;
  a[12] = 0;
  if (!gtavi_send(m, m->ch_slot, GTAVI_N_TASK_VEHICLE_DRIVE_TO_DESTINATION, 13, GTAVI_PLAIN)) {
    return 0;
  }
  m->ch_sends++;
  m->ch_pace_tick = 0;
  m->ch_change_tick = 0;
  m->ch_change_refused = 0;
  m->ch_admit = GTAVI_CH_START_FRAMES;
  m->ch_settle = m->ch_stop_sent = 0;
  m->ch_cruise_due = speed == GTAVI_CH_VERY_FAST && GTAVI_NAT(m, SET_DRIVE_TASK_CRUISE_SPEED);
  m->ch_speed = speed == GTAVI_CH_VERY_FAST ? GTAVI_CH_FAST : speed;  // what the task carries
  gtavi_rt_log(m, GTAVI_RT_DRIVE, speed);
  return 1;
}

// Check the original car before reading a seat or clearing its tasks.
static int32_t gtavi_ch_driver_check(gtavi_worker_mem* m) {
  const uint64_t car = m->entity_resolver ? gtavi_entity_addr(m, m->ch_veh) : 0;
  if (!car) {
    return -1;
  }
  if ((m->ch_state || m->ch_ctx_actor) && car != m->ch_veh_ptr) {
    return GTAVI_CH_R_CHANGED;
  }
  uint64_t driver[2];
  const int s = gtavi_ch_driver_slot(m, m->ch_veh, driver);
  if (m->ch_state) {
    return s >= 0 && gtavi_ch_driving_slot(m, (uint32_t)s) && gtavi_same_veh(driver, m->ch_driver)
               ? 0
               : GTAVI_CH_R_DRIVER_LEFT;
  }
  if (s < 0) {
    return gtavi_same_veh(driver, m->played_identity.observed.h) ? GTAVI_CH_R_YOU_DRIVE
                                                                 : GTAVI_CH_R_NO_DRIVER;
  }
  if ((m->ch_ctx_actor && m->ch_ctx_actor != m->actors[s].id) ||
      !gtavi_ac_continuing(m, (uint32_t)s)) {
    return GTAVI_CH_R_NO_DRIVER;
  }
  m->ch_slot = s;
  m->ch_actor = m->actors[s].id;
  m->ch_driver[0] = driver[0];
  m->ch_driver[1] = driver[1];
  m->ch_veh_ptr = car;
  m->ch_rider_gen = m->played_identity.generation;
  return 0;
}

// Before dispatch the menu owns the reading. During a ride the task owns it.
static int32_t gtavi_ch_broken(gtavi_worker_mem* m) {
  const gtavi_played_identity* rider = &m->played_identity;
  if (!rider->coherent || (!m->ch_state && m->menu_open && !m->ch_ctx_actor)) {
    return -1;
  }
  // A direct request outside the menu has no row. It acquires its identity here.
  const int bound = m->ch_state || m->ch_ctx_actor;
  if (bound && rider->generation != m->ch_rider_gen) {
    return GTAVI_CH_R_CHANGED;
  }
  uint64_t v[2];
  if (!gtavi_ch_vehicle(m, rider->observed.h, v)) {
    return -1;
  }
  if (!v[0] && !v[1]) {
    return m->ch_state ? GTAVI_CH_R_LEFT : GTAVI_CH_R_NO_VEHICLE;
  }
  if (bound && !gtavi_same_veh(v, m->ch_state ? m->ch_veh : m->ch_ctx_veh)) {
    return GTAVI_CH_R_CHANGED;
  }
  if (!m->ch_state) {
    m->ch_veh[0] = v[0];
    m->ch_veh[1] = v[1];
  }
  return gtavi_ch_driver_check(m);
}

// Once the seat reading changes, the original row can no longer show the refusal.
static GTAVI_OUTLINE void gtavi_ch_discard(gtavi_worker_mem* m, int32_t reason) {
  if (m->ch_req) {
    m->ch_req = GTAVI_CH_REQ_NONE;
    gtavi_worker_toast(m, GTAVI_TOAST_WARN,
                       reason < 0 ? "Not available" : "Vehicle or character changed");
  }
}

static void gtavi_ch_start(gtavi_worker_mem* m) {
  const int32_t speed = m->ch_speed_req;
  const int32_t req = m->ch_req;
  const int32_t broken = gtavi_ch_natives(m) ? gtavi_ch_broken(m) : -1;
  if (broken && m->ch_ctx_actor) {
    gtavi_ch_discard(m, broken);
    gtavi_ch_report_offer(m, broken < 0 ? GTAVI_CH_R_UNAVAILABLE : GTAVI_CH_R_CHANGED);
    return;
  }
  m->ch_req = GTAVI_CH_REQ_NONE;
  if (broken) {
    gtavi_ch_report(m, broken < 0 ? GTAVI_CH_R_UNAVAILABLE : broken);
    return;
  }
  const int s = m->ch_slot;
  const uint32_t st = m->actors[s].state;
  if ((st != GTAVI_ACTOR_FOLLOWING && st != GTAVI_ACTOR_STRAYED &&
       !(st == GTAVI_ACTOR_HOLDING && m->actors[s].at_wheel && !m->actors[s].going)) ||
      gtavi_atk_busy(m, m->ch_actor)) {
    gtavi_ch_report(m, GTAVI_CH_R_NO_DRIVER);  // their upkeep or attack would fight the drive
    return;
  }
  const uint64_t* v = m->ch_veh;
  const int32_t refused = gtavi_ch_dest(m, req, v, m->ch_dest);
  if (refused) {
    gtavi_ch_report(m, refused);
    return;
  }
  if (m->ch_start_dist <= GTAVI_CH_ARRIVE_M) {
    gtavi_ch_report(m, GTAVI_CH_R_ALREADY);
    return;
  }
  if (!gtavi_may_send(m, s)) {
    gtavi_ch_report(m, GTAVI_CH_R_NO_DRIVER);
    return;
  }
  if (!m->actors[s].at_wheel) {  // out of the group for the ride (else the drive never starts)
    gtavi_ac_hold_at_wheel(m, (uint32_t)s, v);
  }
  gtavi_ch_send(m, v, m->ch_dest, speed);
  m->ch_retargeting = 0;
  m->actors[s].wheel_idle = 0;  // the drive replaces the wait; the wait is resent after the ride
  m->ch_state = GTAVI_CH_S_STARTING;
  m->ch_frames = GTAVI_CH_START_FRAMES;
  m->ch_status = -1;
  gtavi_ch_report(m, GTAVI_CH_R_PENDING);
}

static int gtavi_ch_can_wait(const gtavi_worker_mem* m) {
  return GTAVI_NAT(m, TASK_VEHICLE_TEMP_ACTION) && m->actors[m->ch_slot].at_wheel;
}

// The original driver still ours, holding the wheel and read in seat -1 of the ride's car.
static int gtavi_ch_seated(gtavi_worker_mem* m) {
  return gtavi_ch_can_wait(m) && !gtavi_ch_driver_check(m);
}

// The drive belongs to the vehicle's own tasks. The cancel on the driver and the wait at the wheel
// leave it there, and the car drives on. The vehicle's tasks are cleared only while the ride's
// driver is the one read in its driver's seat, never under someone else. 1 = sent; the task can
// refuse the clear, so the status read decides.
static int gtavi_ch_clear_vehicle(gtavi_worker_mem* m) {
  if (!GTAVI_NAT(m, CLEAR_VEHICLE_TASKS) || gtavi_ch_driver_check(m)) {
    return 0;
  }
  GTAVI_ECALL0(m, CLEAR_VEHICLE_TASKS, m->ch_veh, GTAVI_PLAIN);
  m->ch_veh_clears++;
  return 1;
}

// Retirement waits for a cancel that was sent. One that was refused starts the driver's own bounded
// release here, whatever a later sample says of them.
static int gtavi_ch_close(gtavi_worker_mem* m, int scope) {
  if (!gtavi_guard_close(m, scope)) {
    return 0;
  }
  if (m->release_all) {
    (void)gtavi_ac_release(m, (uint32_t)m->ch_slot, 1, GTAVI_DEPART_WHY_RETIRE, 0);
  }
  return 1;
}

// The drive ended by itself, at the destination or not. If our driver is still in seat -1 they get
// the wait at the wheel together with the ride's last word; without it they have no task until the
// next check and leave the seat. 0 = refused, the ride has not ended for them yet: asked again on
// the next frame, within the ride's limits.
//
// In the ride diagnostic build (GTAVI_ARM_DIAG_RIDE) every other such end sends nothing, so the
// trace shows whether the driver also leaves without our wait.
static int gtavi_ch_hand_back(gtavi_worker_mem* m, int32_t result) {
  const int skip = m->ch_diag_ab && (m->ch_diag_ends++ & 1u) == 0;
  // An arrival has just read them there.
  const int seated = result == GTAVI_CH_R_ARRIVED ? gtavi_ch_can_wait(m) : gtavi_ch_seated(m);
  if (seated && skip) {
    gtavi_rt_log(m, GTAVI_RT_HANDBACK_SKIPPED, result);
  } else if (seated) {
    const int scope = gtavi_guard_open(m, m->ch_slot);
    gtavi_ac_wheel_wait(m, (uint32_t)m->ch_slot, m->ch_veh);
    m->ch_handbacks++;
    m->ch_end_handbacks++;
    gtavi_rt_log(m, GTAVI_RT_HANDBACK, result);
    return !gtavi_guard_close(m, scope);
  }
  return 1;
}

// The ride is over but for the reading that says how it ended.
static void gtavi_ch_stopping(gtavi_worker_mem* m, int32_t outcome) {
  m->ch_settle = 0;
  m->ch_retargeting = 0;
  m->ch_cruise_due = 0;
  m->ch_outcome = outcome;
  m->ch_state = GTAVI_CH_S_STOPPING;
  m->ch_frames = GTAVI_CH_RELEASE_FRAMES;
  gtavi_ch_report(m, GTAVI_CH_R_PENDING);
}

// End the ride. With the task still on: the vehicle's tasks are cleared and the task cancelled on
// the original driver, then a seated driver of ours is handed the wheel wait in the same frame (no
// task gap). Without the vehicle clear: the wheel wait alone for a seated driver of ours,
// otherwise the cancel alone. Then the inactive read.
GTAVI_SHARED int gtavi_ch_end(gtavi_worker_mem* m, int32_t outcome, int cancel) {
  if (cancel) {
    m->ch_frames += !m->ch_frames;  // refused with its time up: due again at the next frame
  }
  const int scope = gtavi_guard_open(m, cancel ? m->ch_slot : -1);
  gtavi_rt_log(m, GTAVI_RT_DRIVE_END, outcome);
  m->ch_cruise_due = 0;
  if (cancel) {
    if (m->ch_admit && gtavi_ch_task_active(gtavi_ch_status(m, m->ch_driver))) {
      m->ch_admit = 0;
    }
    const int hand = outcome == GTAVI_CH_R_ARRIVED || outcome == GTAVI_CH_R_STOPPED ||
                     outcome == GTAVI_CH_R_LEFT || outcome == GTAVI_CH_R_TIMED_OUT;
    const int cleared = gtavi_ch_clear_vehicle(m);
    const int wait = hand && gtavi_ch_seated(m);
    if (cleared || !wait) {  // before the wait: the wait is a script task on the same ped
      GTAVI_ECALL2(m, CANCEL_SCRIPT_TASK, m->ch_driver, GTAVI_PLAIN, GTAVI_CH_TASK, 1);
      m->ch_cancels++;
    }
    if (wait) {
      gtavi_ac_wheel_wait(m, (uint32_t)m->ch_slot, m->ch_veh);
      m->ch_handbacks++;
      gtavi_rt_log(m, GTAVI_RT_HANDBACK, outcome);
    }
    gtavi_ch_stopping(m, outcome);
    return !gtavi_ch_close(m, scope);
  }
  m->ch_state = GTAVI_CH_S_IDLE;
  m->ch_frames = 0;
  m->ch_retargeting = 0;
  gtavi_ch_report(m, outcome);
  return 1;
}

// A request during the ride: the drive re-sent on the same driver and car to the new point (the
// waypoint again or a chosen one), read active again. A refusal leaves the ride as it was.
static void gtavi_ch_retarget(gtavi_worker_mem* m) {
  const int32_t req = m->ch_req, speed = m->ch_speed_req;
  m->ch_req = GTAVI_CH_REQ_NONE;
  float d[3];
  int32_t refused = gtavi_ch_dest(m, req, m->ch_veh, d);
  if (!refused && !gtavi_ch_send(m, m->ch_veh, d, speed)) {
    refused = GTAVI_CH_R_NO_DRIVER;
  }
  if (refused) {
    m->ch_pace_tick = 0;
    m->ch_change_refused = refused;
    m->ch_change_tick = m->tick_count;
    return;
  }
  m->ch_retargets++;
  m->ch_dest[0] = d[0];
  m->ch_dest[1] = d[1];
  m->ch_dest[2] = d[2];
  m->ch_state = GTAVI_CH_S_STARTING;
  m->ch_frames = GTAVI_CH_START_FRAMES;
  m->ch_retargeting = 1;
  gtavi_ch_report(m, GTAVI_CH_R_PENDING);
}

// The ride is still the one that was asked for: the same driver, ours, at the wheel of the same
// car, and you in it. Who plays is a plain load, so it comes last.
static int gtavi_ch_still(gtavi_worker_mem* m) {
  return gtavi_ac_task_access(m, (uint32_t)m->ch_slot, m->ch_actor, m->ch_driver) ==
             GTAVI_AC_TASK_OWNED &&
         !gtavi_ch_broken(m) && gtavi_player_ped_ptr(m) == m->played_identity.observed.ped;
}

// A refused clear can leave the car moving. Measure again when the drive actually ends.
// GTAVI_CH_R_PENDING = there, but the ride could not be confirmed after the measurement: the next
// update says what changed, arrives or asks again. A car that could not be measured
// (GTAVI_CH_R_NO_POSITION) is asked again too.
static int32_t gtavi_ch_arrival(gtavi_worker_mem* m) {
  float vp[3];
  if (!gtavi_ch_distance(m, m->ch_veh, m->ch_dest, vp)) {
    return GTAVI_CH_R_NO_POSITION;
  }
  const float speed = bits_f32((uint32_t)GTAVI_ECALL0(m, GET_ENTITY_SPEED, m->ch_veh, GTAVI_PLAIN));
  const int stopped = speed >= 0.0f && speed <= 0.5f;
  if (!stopped || m->ch_dist > GTAVI_CH_ARRIVE_M) {
    return GTAVI_CH_R_ENDED;
  }
  return gtavi_ch_still(m) ? GTAVI_CH_R_ARRIVED : GTAVI_CH_R_PENDING;
}

// What a ride reports once its task reads inactive. With the vehicle clear bound, "Ride stopped"
// means it was read: you and the same driver still in the car, and the car at rest. A car still
// moving is waited for (GTAVI_CH_SETTLE_FRAMES) and then reported as moving. An arrival that cannot
// be confirmed is asked again for as long. GTAVI_CH_R_PENDING = not settled yet.
static int32_t gtavi_ch_end_result(gtavi_worker_mem* m, int gone) {
  if (m->ch_outcome != GTAVI_CH_R_ARRIVED &&
      (m->ch_outcome != GTAVI_CH_R_STOPPED || !GTAVI_NAT(m, CLEAR_VEHICLE_TASKS))) {
    return m->ch_outcome;
  }
  if (gone) {
    return GTAVI_CH_R_DRIVER_LEFT;
  }
  const int32_t broken = gtavi_ch_broken(m);
  if (broken > 0) {
    return broken;
  }
  const int arriving = m->ch_outcome == GTAVI_CH_R_ARRIVED;
  if (arriving && !broken) {
    const int32_t r = gtavi_ch_arrival(m);
    if (r != GTAVI_CH_R_PENDING && r != GTAVI_CH_R_NO_POSITION) {
      return r;
    }
  } else if (!broken) {
    const float speed =
        bits_f32((uint32_t)GTAVI_ECALL0(m, GET_ENTITY_SPEED, m->ch_veh, GTAVI_PLAIN));
    if (speed == speed && speed >= 0.0f && speed <= 0.5f) {
      return GTAVI_CH_R_STOPPED;
    }
  }
  return ++m->ch_settle < GTAVI_CH_SETTLE_FRAMES ? GTAVI_CH_R_PENDING
         : arriving                              ? GTAVI_CH_R_NO_POSITION
                                                 : GTAVI_CH_R_ROLLING;
}

GTAVI_SHARED gtavi_job_phase gtavi_chauffeur_job_state(const gtavi_worker_mem* m) {
  if (m->ch_state != GTAVI_CH_S_IDLE) {
    return GTAVI_JOB_RUNNING;
  }
  return (m->ch_req == GTAVI_CH_REQ_WAYPOINT || m->ch_req == GTAVI_CH_REQ_TO) ? GTAVI_JOB_WAITING : GTAVI_JOB_IDLE;
}

GTAVI_SHARED void gtavi_chauffeur_job_stop(gtavi_worker_mem* m) {
  if (!m->release_all && gtavi_chauffeur_job_state(m) == GTAVI_JOB_WAITING) {
    m->ch_req = GTAVI_CH_REQ_NONE;
    gtavi_ch_report_offer(m, GTAVI_CH_R_STOPPED_BY);
  }
}

GTAVI_SHARED void gtavi_worker_chauffeur(gtavi_worker_mem* m) {
  if (m->ch_state == GTAVI_CH_S_IDLE) {
    if (m->release_all || gtavi_all_off_selects(m, GTAVI_RELEASE_STOP)) {
      m->ch_req = GTAVI_CH_REQ_NONE;
    } else if (m->ch_req == GTAVI_CH_REQ_WAYPOINT || m->ch_req == GTAVI_CH_REQ_TO) {
      gtavi_ch_start(m);
    } else {
      m->ch_req = GTAVI_CH_REQ_NONE;
    }
    return;
  }
  if (!gtavi_ch_natives(m)) {
    return;
  }
  const int stop_all = m->release_all || gtavi_all_off_selects(m, GTAVI_RELEASE_STOP);
  const int access = gtavi_ac_task_access(m, (uint32_t)m->ch_slot, m->ch_actor, m->ch_driver);
  if (m->ch_outcome == GTAVI_CH_R_ARRIVED && (stop_all || access == GTAVI_AC_TASK_OBSERVE)) {
    m->ch_outcome = stop_all ? GTAVI_CH_R_STOPPED_BY : GTAVI_CH_R_NO_DRIVER;
  }
  if (access == GTAVI_AC_TASK_WAIT && gtavi_ch_riding(m) && !stop_all &&
      m->ch_req != GTAVI_CH_REQ_STOP && gtavi_ch_driver_unread(m) &&
      (m->ch_frames > 1 || ++m->ch_settle < GTAVI_CH_SETTLE_FRAMES)) {
    gtavi_ch_discard(m, -1);
    // As for the car nothing is sent and the clock still runs, but its last frame waits for them:
    // how the ride ended and what they are owed needs them read.
    m->ch_frames -= m->ch_frames > 1;
    return;
  }
  if (access != GTAVI_AC_TASK_OWNED) {
    if (gtavi_ch_riding(m)) {
      m->ch_outcome = stop_all ? GTAVI_CH_R_STOPPED_BY
                      : m->ch_req == GTAVI_CH_REQ_STOP ? GTAVI_CH_R_STOPPED
                                                       : GTAVI_CH_R_NO_DRIVER;
    }
    gtavi_ch_discard(m, GTAVI_CH_R_CHANGED);
    m->ch_retargeting = m->ch_cruise_due = 0;
    if (m->ch_state != GTAVI_CH_S_UNRESOLVED) {
      m->ch_state = GTAVI_CH_S_UNRESOLVED;
      gtavi_ch_report(m, GTAVI_CH_R_UNRESOLVED);
    }
    if (access == GTAVI_AC_TASK_WAIT) {
      return;
    }
  }
  if (gtavi_ch_riding(m)) {
    if (stop_all || m->ch_req == GTAVI_CH_REQ_STOP) {
      const int32_t why = stop_all ? GTAVI_CH_R_STOPPED_BY : GTAVI_CH_R_STOPPED;
      m->ch_req = GTAVI_CH_REQ_NONE;
      if (!gtavi_ch_end(m, why, 1) && !stop_all) {
        m->ch_req = GTAVI_CH_REQ_STOP;
      }
      return;
    }
    const int32_t broken = gtavi_ch_broken(m);
    if (broken) {
      gtavi_ch_discard(m, broken);  // a retarget must never become a fresh start after the stop
      if (broken > 0) {
        gtavi_ch_end(m, broken, 1);
      } else if (--m->ch_frames == 0) {  // no reading this frame: the clock still runs
        gtavi_ch_end(m, GTAVI_CH_R_TIMED_OUT, 1);
      }
      return;
    }
    const int32_t st = gtavi_ch_status(m, m->ch_driver);
    if (m->ch_req == GTAVI_CH_REQ_WAYPOINT || m->ch_req == GTAVI_CH_REQ_TO) {
      gtavi_ch_retarget(m);
      return;
    }
    // Pace: only onto a drive that reads active now (the native writes whatever vehicle task the
    // driver's car runs); a request made while starting waits for that.
    if (m->ch_req == GTAVI_CH_REQ_SPEED && m->ch_state == GTAVI_CH_S_DRIVING &&
        gtavi_ch_task_active(st)) {
      const float mps = gtavi_ch_mps(m->ch_speed_req);
      if (!GTAVI_SEND1(m, m->ch_slot, SET_DRIVE_TASK_CRUISE_SPEED, GTAVI_PLAIN, f32_bits(mps))) {
        gtavi_ch_discard(m, -1);
        return;
      }
      m->ch_req = GTAVI_CH_REQ_NONE;
      m->ch_speed = m->ch_speed_req;
      m->ch_speed_sets++;
      m->ch_cruise_due = 0;
      m->ch_pace_tick = m->tick_count ? m->tick_count : 1u;
      gtavi_rt_log(m, GTAVI_RT_CRUISE, (int32_t)mps);
      // What was sent, not a speed observed: the ride row says so while the ride goes on.
      gtavi_worker_toast(m, GTAVI_TOAST_INFO,
                         m->ch_speed == GTAVI_CH_VERY_FAST ? "Pace set to Very Fast"
                         : m->ch_speed == GTAVI_CH_FAST    ? "Pace set to Fast"
                                                           : "Pace set to Normal");
    } else if (m->ch_cruise_due && m->ch_state == GTAVI_CH_S_DRIVING &&
               gtavi_ch_task_active(st) &&  // Very Fast: above the task's 30, once it runs
               GTAVI_SEND1(m, m->ch_slot, SET_DRIVE_TASK_CRUISE_SPEED, GTAVI_PLAIN,
                           f32_bits(gtavi_ch_mps(GTAVI_CH_VERY_FAST)))) {
      m->ch_cruise_due = 0;
      m->ch_speed = GTAVI_CH_VERY_FAST;
      m->ch_speed_sets++;
      gtavi_rt_log(m, GTAVI_RT_CRUISE, 45);
    }
    if (m->ch_state == GTAVI_CH_S_STARTING) {
      (void)gtavi_ac_task_settled(st, &m->ch_admit);
      if (gtavi_ch_task_active(st)) {
        m->ch_state = GTAVI_CH_S_DRIVING;
        m->ch_frames = GTAVI_CH_MAX_FRAMES;
      } else if (--m->ch_frames == 0) {
        gtavi_ch_end(m, GTAVI_CH_R_NOT_TAKEN, 0);  // never active: nothing to cancel
      }
      return;
    }
    const int32_t result = gtavi_ch_arrival(m);
    const int active = gtavi_ch_task_active(st);
    if (active && result == GTAVI_CH_R_ARRIVED) {
      gtavi_ch_end(m, result, 1);
    } else if (!active) {  // nothing to cancel
      // The wait does not depend on the position.
      if (result == GTAVI_CH_R_PENDING || !gtavi_ch_hand_back(m, result) ||
          result == GTAVI_CH_R_NO_POSITION) {
        gtavi_ch_stopping(m, GTAVI_CH_R_ARRIVED);  // not under way any more: asked again
      } else {
        gtavi_ch_end(m, result, 0);
      }
    } else if (--m->ch_frames == 0) {
      gtavi_ch_end(m, GTAVI_CH_R_TIMED_OUT, 1);
    }
    return;
  }
  // STOPPING / UNRESOLVED: the task must read inactive on the original driver.
  const int gone = access == GTAVI_AC_TASK_GONE || gtavi_task_ped_gone(m, m->ch_driver);
  if (gone || gtavi_ac_task_settled(gtavi_ch_status(m, m->ch_driver), &m->ch_admit)) {
    int32_t r = gtavi_ch_end_result(m, gone);
    if (r != GTAVI_CH_R_PENDING) {
      // An arrival whose drive was not cancelled still owes the driver their wait.
      if (m->ch_outcome == GTAVI_CH_R_ARRIVED && !m->actors[m->ch_slot].wheel_idle &&
          !gtavi_ch_hand_back(m, r)) {
        if (++m->ch_settle < GTAVI_CH_SETTLE_FRAMES) {
          return;
        }
        r = GTAVI_CH_R_NO_POSITION;  // who plays could not be read either: nothing was sent
      }
      m->ch_state = GTAVI_CH_S_IDLE;
      m->ch_frames = 0;
      gtavi_ch_report(m, r);
    }
    return;
  }
  if (access != GTAVI_AC_TASK_OWNED || m->ch_admit) {
    return;
  }
  if (m->ch_state == GTAVI_CH_S_STOPPING && --m->ch_frames == 0) {
    m->ch_state = GTAVI_CH_S_UNRESOLVED;
    gtavi_ch_report(m, GTAVI_CH_R_UNRESOLVED);
  }
  // Unresolved: one cancel when everything is being turned off, then one every 30 ticks (it was
  // one every tick for as long as the stop was held).
  const int first_stop = stop_all && !m->ch_stop_sent;
  if (m->ch_state == GTAVI_CH_S_UNRESOLVED && (first_stop || m->tick_count % 30u == 0)) {
    const int scope = gtavi_guard_open(m, m->ch_slot);
    if (m->tick_count % 30u == 0) {  // a refused clear leaves the drive in the tree
      gtavi_ch_clear_vehicle(m);
    }
    GTAVI_ECALL2(m, CANCEL_SCRIPT_TASK, m->ch_driver, GTAVI_PLAIN, GTAVI_CH_TASK, 1);
    m->ch_cancels++;
    m->ch_stop_sent = (uint32_t)stop_all;
    gtavi_ch_close(m, scope);
  }
  if (!stop_all || m->ch_state != GTAVI_CH_S_UNRESOLVED) {
    m->ch_stop_sent = 0;
  }
}

// The row reading: which of the menu's actors drives the vehicle you ride in (menu open).
GTAVI_SHARED GTAVI_OUTLINE void gtavi_ch_sample(gtavi_worker_mem* m) {
  if (!m->ch_state && m->ch_req) {
    return;  // keep the offer until dispatch
  }
  if (m->menu_open && m->played_identity.coherent && m->cur_veh_known &&
      (m->cur_veh[0] || m->cur_veh[1]) && GTAVI_NAT(m, GET_PED_IN_VEHICLE_SEAT) &&
      m->entity_resolver) {
    if (gtavi_same_veh(m->ch_ctx_veh, m->cur_veh) && m->tick_count % GTAVI_READINGS_PERIOD) {
      return;
    }
    const uint8_t* ent = gtavi_entity_ptr(m, m->cur_veh);
    const uint64_t car = (uint64_t)(uintptr_t)ent;
    if (ent && ent[GTAVI_ENTITY_TYPE_OFFSET] == GTAVI_ENTITY_TYPE_VEHICLE &&
        (!m->ch_state ||
         (m->ch_veh_ptr == car && m->ch_rider_gen == m->played_identity.generation))) {
      uint64_t driver[2];
      const int s = gtavi_ch_driver_slot(m, m->cur_veh, driver);
      if (!m->ch_state) {
        // Expire the last ride's message before reusing its identity for another offer.
        const uint32_t offer = m->ch_offer_result.actor;
        if (m->ch_veh_ptr != car || m->ch_rider_gen != m->played_identity.generation ||
            !gtavi_same_veh(offer ? m->ch_offer_result.veh : m->ch_veh, m->cur_veh) ||
            (s >= 0 && m->actors[s].id != (offer ? offer : m->ch_actor)) ||
            (s >= 0 && !offer && !gtavi_same_veh(driver, m->ch_driver))) {
          m->ch_tick = 0;
        }
        m->ch_veh_ptr = car;
        m->ch_rider_gen = m->played_identity.generation;
      }
      m->ch_ctx_actor =
          s >= 0 && (!m->ch_state || gtavi_ch_driving_slot(m, (uint32_t)s)) ? m->actors[s].id : 0u;
      m->ch_ctx_veh[0] = m->cur_veh[0];
      m->ch_ctx_veh[1] = m->cur_veh[1];
      return;
    }
  }
  m->ch_ctx_actor = 0;
  m->ch_ctx_veh[0] = m->ch_ctx_veh[1] = 0;
}

int gtavi_chauffeur_ending(void* user) {
  const gtavi_worker_mem* m = (const gtavi_worker_mem*)user;
  if (!m) {
    return 0;
  }
  return m->ch_state == GTAVI_CH_S_STOPPING ? 1 : m->ch_state == GTAVI_CH_S_UNRESOLVED ? 2 : 0;
}

GTAVI_OUTLINE uint32_t gtavi_chauffeur_driver(void* user) {
  const gtavi_worker_mem* m = (const gtavi_worker_mem*)user;
  return (m && m->cur_veh_known && gtavi_same_veh(m->ch_ctx_veh, m->cur_veh)) ? m->ch_ctx_actor
                                                                              : 0u;
}

uint32_t gtavi_chauffeur_owner(void* user) {
  const gtavi_worker_mem* m = user;
  return m && m->ch_state != GTAVI_CH_S_IDLE ? m->ch_actor : gtavi_chauffeur_driver(user);
}

const char* gtavi_chauffeur_read_error(void* user) {
  const gtavi_worker_mem* m = user;
  return m && m->cur_veh_known && (m->cur_veh[0] || m->cur_veh[1]) &&
                 !gtavi_same_veh(m->ch_ctx_veh, m->cur_veh)
             ? "The vehicle could not be read"
             : 0;
}

const char* gtavi_chauffeur_unavailable(void* user) {
  const gtavi_worker_mem* m = (const gtavi_worker_mem*)user;
  if (!m || !gtavi_ch_natives(m)) {
    return "Not in this build";
  }
  if (m->cur_veh_known && !m->cur_veh[0] && !m->cur_veh[1]) {
    return "Get in as a passenger";
  }
  if (m->ch_state != GTAVI_CH_S_IDLE && m->ch_state != GTAVI_CH_S_STARTING &&
      m->ch_state != GTAVI_CH_S_DRIVING) {
    return "The last ride is still ending";
  }
  if (m->ch_state != GTAVI_CH_S_IDLE || m->ch_req) {
    return "A ride is under way";  // the ride's own row changes it (gtavi_chauffeur_request_to)
  }
  if (m->cur_veh_known && !m->ch_ctx_actor) {
    const char* why = gtavi_chauffeur_read_error(user);
    return why ? why : "No one of yours is driving";
  }
  if (m->ch_ctx_actor && gtavi_atk_busy(m, m->ch_ctx_actor)) {
    return "Call off their attack first";
  }
  return 0;
}

void gtavi_chauffeur_op(const gtavi_menu_item* it, gtavi_op_state* out, void* user) {
  (void)it;
  const gtavi_worker_mem* m = (const gtavi_worker_mem*)user;
  gtavi_op_clear(out);
  if (!m) {
    return;
  }
  const int riding = m->ch_state == GTAVI_CH_S_STARTING || m->ch_state == GTAVI_CH_S_DRIVING;
  if (m->ch_req == GTAVI_CH_REQ_WAYPOINT || m->ch_req == GTAVI_CH_REQ_TO) {
    out->status = GTAVI_STATUS_PENDING;
    out->text = riding ? "Changing course" : "Starting";
    return;
  }
  const int32_t r = m->ch_result;
  if (r == GTAVI_CH_R_NONE ||
      (r != GTAVI_CH_R_PENDING && (r != GTAVI_CH_R_UNRESOLVED || !m->ch_state) &&
       !gtavi_recent(m, m->ch_tick))) {
    return;
  }
  if (r == GTAVI_CH_R_PENDING) {
    out->status = GTAVI_STATUS_PENDING;
    if (m->ch_state == GTAVI_CH_S_DRIVING) {
      out->status = GTAVI_STATUS_ACTIVE;  // the drive task read active: the ride is under way
      out->text = gtavi_recent(m, m->ch_pace_tick) && !gtavi_recent(m, m->ch_change_tick)
                      ? (m->ch_speed == GTAVI_CH_VERY_FAST ? "Pace set to Very Fast; on the way"
                         : m->ch_speed == GTAVI_CH_FAST    ? "Pace set to Fast; on the way"
                                                           : "Pace set to Normal; on the way")
                  : !gtavi_recent(m, m->ch_change_tick) ? "On the way"
                  : m->ch_change_refused == GTAVI_CH_R_NO_WAYPOINT
                      ? "No waypoint; still going to the last one"
                      : "Could not change course; still on the way";
      const float done = m->ch_start_dist > 0.0f ? 1.0f - m->ch_dist / m->ch_start_dist : 0.0f;
      out->progress = done <= 0.0f ? 0 : done >= 1.0f ? 1000 : (int32_t)(done * 1000.0f);
    } else {
      out->text = m->ch_state != GTAVI_CH_S_STARTING ? "Ending the ride"
                  : m->ch_retargeting                ? "Changing course"
                                                     : "Starting";
    }
    return;
  }
  if (r == GTAVI_CH_R_NO_POSITION) {
    out->status = GTAVI_STATUS_PARTIAL;
    out->text = gtavi_tr("Position unknown");
    return;
  }
  if (r == GTAVI_CH_R_ARRIVED || r == GTAVI_CH_R_ENDED) {
    // The distance the arrival or the early end was judged at, in whole metres (2D, the car).
    static char t[56];
    const int arrived = r == GTAVI_CH_R_ARRIVED;
    char metres[16];
    gtavi_format_opts plain = {0};
    gtavi_format_number(metres, (int)sizeof metres, (int32_t)(m->ch_dist + 0.5f), GTAVI_FMT_INT, 0, 0,
                        &plain);
    gtavi_writer w;
    gtavi_writer_init(&w, t, (int)sizeof t);
    const gtavi_arg a[1] = {gtavi_arg_raw(metres, GTAVI_RAW_NUMBER_TEXT)};
    gtavi_put_fmt(&w,
                  arrived ? "Arrived, {0} m from the destination"
                          : "Drive ended {0} m from the destination",
                  a, 1);
    out->status = arrived ? GTAVI_STATUS_DONE : GTAVI_STATUS_PARTIAL;
    out->text = t;
    return;
  }
  static const gtavi_people_result k[] = {
      {GTAVI_CH_R_NOT_TAKEN, GTAVI_STATUS_FAILED, "The driver did not take the drive"},
      {GTAVI_CH_R_TIMED_OUT, GTAVI_STATUS_FAILED, "Did not arrive in time; ride ended"},
      {GTAVI_CH_R_ALREADY, GTAVI_STATUS_DONE, "Already there"},
      {GTAVI_CH_R_NO_WAYPOINT, GTAVI_STATUS_FAILED, "Set a waypoint first"},
      {GTAVI_CH_R_NO_DRIVER, GTAVI_STATUS_FAILED, "No one of yours is driving"},
      {GTAVI_CH_R_YOU_DRIVE, GTAVI_STATUS_FAILED, "You are driving"},
      {GTAVI_CH_R_NO_VEHICLE, GTAVI_STATUS_FAILED, "Get in as a passenger"},
      {GTAVI_CH_R_UNAVAILABLE, GTAVI_STATUS_FAILED, "Not available"},
      {GTAVI_CH_R_STOPPED, GTAVI_STATUS_CANCELLED, "Ride stopped"},
      {GTAVI_CH_R_LEFT, GTAVI_STATUS_CANCELLED, "You got out"},
      {GTAVI_CH_R_DRIVER_LEFT, GTAVI_STATUS_CANCELLED, "The driver left the seat"},
      {GTAVI_CH_R_CHANGED, GTAVI_STATUS_CANCELLED, "Vehicle or character changed"},
      {GTAVI_CH_R_STOPPED_BY, GTAVI_STATUS_CANCELLED, "Stopped"},
      {GTAVI_CH_R_UNRESOLVED, GTAVI_STATUS_FAILED, "The driver may still be driving"},
      {GTAVI_CH_R_ROLLING, GTAVI_STATUS_PARTIAL, "Ride ended; the car is still moving"},
  };
  for (uint32_t i = 0; i < sizeof(k) / sizeof(k[0]); ++i) {
    if (k[i].r == r) {
      out->status = k[i].status;
      out->text = k[i].text;
      return;
    }
  }
}
