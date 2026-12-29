// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) RaringM
// Boarding, driving and riding with a person on the list.
#include "menu/core/worker_internal.h"
#include "menu/features/people/people.h"
#include "menu/features/player/player.h"

static void gtavi_ac_driver_seen(gtavi_worker_mem* m, uint32_t s) {
  if (m->actors[s].board_seat == GTAVI_AC_DRIVER_MISSED) m->actors[s].board_seat = -1;
}

static int gtavi_board_natives(const gtavi_worker_mem* m) {
  return GTAVI_NAT(m, TASK_ENTER_VEHICLE) && GTAVI_NAT(m, GET_PED_IN_VEHICLE_SEAT) &&
         GTAVI_NAT(m, GET_VEHICLE_MAX_NUMBER_OF_PASSENGERS) &&
         GTAVI_NAT(m, GET_VEHICLE_PED_IS_USING);
}

const char* gtavi_actor_board_unavailable(void* user) {
  const gtavi_worker_mem* m = (const gtavi_worker_mem*)user;
  if (!m || !gtavi_board_natives(m)) {
    return "Not in this build";
  }
  return m->cur_veh_known && (m->cur_veh[0] || m->cur_veh[1]) ? 0 : "Get in a vehicle first";
}

int gtavi_actor_board(void* user, uint32_t id) {
  gtavi_worker_mem* m = (gtavi_worker_mem*)user;
  if (!m || gtavi_actor_board_unavailable(m) || gtavi_ac_slot(m, id) < 0 ||
      !gtavi_ac_post(m, GTAVI_ACTOR_REQ_BOARD, id, 0)) {
    return 0;
  }
  m->ac_req_veh[0] = m->cur_veh[0];  // bound to what the menu showed (cf. the trailer press)
  m->ac_req_veh[1] = m->cur_veh[1];
  return 1;
}

GTAVI_SHARED int gtavi_board_occupant(gtavi_worker_mem* m, const uint64_t v[2], int32_t seat,
                                      uint64_t out[2]) {
  if (m->entity_resolver && !gtavi_entity_addr(m, v)) {
    out[0] = out[1] = 0;  // the vehicle is gone: no seat is read off its handle
    return 0;
  }
  GTAVI_ECALL2(m, GET_PED_IN_VEHICLE_SEAT, v, GTAVI_PLAIN, (uint64_t)(int64_t)seat, 0);
  gtavi_ret_handle(m, out);
  return 1;
}

// Hold removed them from the group. A seat task replaces the stand, but does not prove a join.
static void gtavi_ac_lift_hold(gtavi_worker_mem* m, uint32_t s) {
  if (m->actors[s].state == GTAVI_ACTOR_HOLDING) {
    m->actors[s].state = GTAVI_ACTOR_IDLE;
    m->actors[s].since_tick = m->tick_count;
  }
}

GTAVI_SHARED void gtavi_ac_board(gtavi_worker_mem* m, uint32_t s, uint32_t id) {
  uint64_t v[2];
  if (!gtavi_player_using(m, v) || !(v[0] || v[1])) {
    gtavi_ac_report(m, GTAVI_ACTOR_R_NOT_IN_VEHICLE, id);
    return;
  }
  if (v[0] != m->ac_req_veh[0] || v[1] != m->ac_req_veh[1]) {
    gtavi_ac_report(m, GTAVI_ACTOR_R_VEHICLE_CHANGED, id);
    return;
  }
  const uint64_t* h = m->actors[s].h;
  if (gtavi_ch_driving_slot(m, s) || gtavi_atk_busy(m, id)) {
    gtavi_ac_report(m, GTAVI_ACTOR_R_OCCUPIED, id);  // a seat change would end the ride / attack
    return;
  }
  uint64_t d[2];
  if (!gtavi_board_occupant(m, v, -1, d)) {
    gtavi_ac_report(m, GTAVI_ACTOR_R_SEAT_UNCONFIRMED, id);
    return;
  }
  if (gtavi_same_veh(d, h)) {
    m->actors[s].boarding = 0;
    gtavi_ac_report(m, GTAVI_ACTOR_R_BOARDED, id);  // already at the wheel: nothing sent
    return;
  }
  int32_t n =
      (int32_t)(uint32_t)GTAVI_ECALL0(m, GET_VEHICLE_MAX_NUMBER_OF_PASSENGERS, v, GTAVI_PLAIN);
  n = n < 0 ? 0 : n > GTAVI_ACTOR_BOARD_SEATS ? GTAVI_ACTOR_BOARD_SEATS : n;
  int32_t pick = -1;
  for (int32_t seat = 0; seat < n; ++seat) {
    uint64_t o[2];
    if (!gtavi_board_occupant(m, v, seat, o)) {
      gtavi_ac_report(m, GTAVI_ACTOR_R_SEAT_UNCONFIRMED, id);
      return;
    }
    if (o[0] == h[0] && o[1] == h[1]) {
      m->actors[s].boarding = 0;
      gtavi_ac_report(m, GTAVI_ACTOR_R_BOARDED, id);  // already sitting there: nothing sent
      return;
    }
    int reserved = 0;
    for (uint32_t j = 0; j < GTAVI_ACTORS_MAX; ++j) {
      reserved |= j != s && m->actors[j].state != GTAVI_ACTOR_FREE && m->actors[j].boarding &&
                  m->actors[j].board_seat == seat && m->actors[j].board_veh[0] == v[0] &&
                  m->actors[j].board_veh[1] == v[1];
    }
    if (pick < 0 && !o[0] && !o[1] && !reserved) {
      pick = seat;
    }
  }
  if (pick < 0) {
    gtavi_ac_report(m, GTAVI_ACTOR_R_NO_SEAT, id);
    return;
  }
  if (!gtavi_ac_replace_motion(m, s, GTAVI_ACTOR_REQ_BOARD)) {
    return;
  }
  gtavi_ac_lift_hold(m, s);
  uint64_t* a = m->world_call.args;
  a[2] = v[0];
  a[3] = v[1];
  a[4] = 20000;           // ms, the stock literal majority
  a[5] = (uint64_t)pick;  // a numbered seat (never -2: its reader is empty on this build)
  a[6] = f32_bits(2.0f);  // run, the stock literal majority
  a[7] = 1;               // the stock literal majority
  gtavi_send(m, (int)s, GTAVI_N_TASK_ENTER_VEHICLE, 8, GTAVI_PLAIN);
  m->actors[s].boarding = 1;
  m->actors[s].board_seat = pick;
  m->actors[s].board_veh[0] = v[0];
  m->actors[s].board_veh[1] = v[1];
  m->actors[s].board_tick = m->tick_count;
  m->ac_boards++;
  gtavi_ac_report(m, GTAVI_ACTOR_R_BOARDING, id);
}

GTAVI_SHARED gtavi_ac_car gtavi_ac_resolve_car(gtavi_worker_mem* m, const uint64_t v[2]) {
  const uint8_t* e = m->entity_resolver && (v[0] || v[1]) ? gtavi_entity_ptr(m, v) : 0;
  if (!e || e[GTAVI_ENTITY_TYPE_OFFSET] != GTAVI_ENTITY_TYPE_VEHICLE) {
    return (gtavi_ac_car){0};
  }
  return (gtavi_ac_car){(uintptr_t)e, *(const uint32_t*)(e + GTAVI_ENTITY_ID_OFFSET)};
}

static int gtavi_ac_same_car(gtavi_worker_mem* m, const uint64_t v[2], gtavi_ac_car car) {
  const gtavi_ac_car now = gtavi_ac_resolve_car(m, v);
  return now.ptr && now.ptr == car.ptr && now.id == car.id;
}

GTAVI_SHARED int gtavi_ac_read_driver(gtavi_worker_mem* m, const uint64_t v[2], gtavi_ac_car car,
                                      uint64_t driver[2]) {
  return car.ptr && gtavi_board_occupant(m, v, -1, driver) && gtavi_ac_same_car(m, v, car);
}

GTAVI_SHARED int gtavi_ac_bound_driver(gtavi_worker_mem* m, uint32_t s, const uint64_t v[2],
                                       uint64_t driver[2]) {
  const gtavi_ac_car car = {m->ac_wheel_ptr[s], m->ac_wheel_id[s]};
  return gtavi_ac_same_car(m, v, car) && gtavi_ac_read_driver(m, v, car, driver);
}

GTAVI_SHARED void gtavi_ac_board_step(gtavi_worker_mem* m, uint32_t i) {
  if (!m->actors[i].boarding || m->actors[i].board_tick == m->tick_count) {
    return;
  }
  uint64_t o[2];
  const uint64_t* v = m->actors[i].board_veh;
  const int32_t seat = m->actors[i].board_seat;
  const int read =
      seat == -1 ? gtavi_ac_bound_driver(m, i, v, o) : gtavi_board_occupant(m, v, seat, o);
  const uint64_t* h = m->actors[i].h;
  int32_t r = 0;
  if (!read) {
    r = GTAVI_ACTOR_R_SEAT_UNCONFIRMED;
  } else if (o[0] == h[0] && o[1] == h[1]) {
    r = GTAVI_ACTOR_R_BOARDED;
  } else if (o[0] || o[1]) {
    r = GTAVI_ACTOR_R_SEAT_TAKEN;
  } else if (m->tick_count - m->actors[i].board_tick >= GTAVI_ACTOR_BOARD_TICKS) {
    r = GTAVI_ACTOR_R_NOT_BOARDED;
  }
  if (r) {
    m->actors[i].boarding = 0;
    if (m->actors[i].board_seat == -1 && r != GTAVI_ACTOR_R_BOARDED) {
      m->actors[i].board_seat = GTAVI_AC_DRIVER_MISSED;
    }
    gtavi_ac_report(m, r, m->actors[i].id);
  }
}

// Take the Wheel: the driver's seat of the vehicle in use, or, on foot, of the last vehicle nearby.
// They leave the group (as on Hold) and are marked at the wheel of v. Otherwise the group's follow
// would take them out of the driver's seat while you are not aboard, and the drive could not start.
static void gtavi_ac_hold_driver(gtavi_worker_mem* m, uint32_t s, const uint64_t v[2],
                                 gtavi_ac_car car) {
  m->ac_wheel_ptr[s] = car.ptr;
  m->ac_wheel_id[s] = car.id;
  if (m->actors[s].state != GTAVI_ACTOR_HOLDING) {
    GTAVI_SEND0(m, s, REMOVE_PED_FROM_GROUP, GTAVI_PLAIN);
  }
  m->actors[s].state = GTAVI_ACTOR_HOLDING;
  m->actors[s].p_stopped = 0;
  m->actors[s].since_tick = m->tick_count;
  m->actors[s].at_wheel = 1;
  m->actors[s].wheel_uncertain = 0;
  gtavi_ac_driver_seen(m, s);
  m->actors[s].board_veh[0] = v[0];
  m->actors[s].board_veh[1] = v[1];
}

GTAVI_SHARED void gtavi_ac_hold_at_wheel(gtavi_worker_mem* m, uint32_t s, const uint64_t v[2]) {
  gtavi_ac_hold_driver(m, s, v, gtavi_ac_resolve_car(m, v));
}

// Seated at the wheel: the stock driver settings once, then the temp-action wait (not while a
// chauffeur drive of theirs is on: that task holds the seat).
// The wheel wait on slot s in vehicle v (script task 219, no time limit).
GTAVI_SHARED void gtavi_ac_wheel_wait(gtavi_worker_mem* m, uint32_t s, const uint64_t v[2]) {
  gtavi_ac_driver_seen(m, s);
  uint64_t* a = m->world_call.args;
  a[2] = v[0];
  a[3] = v[1];
  a[4] = GTAVI_ACTOR_WHEEL_ACTION;
  a[5] = 0xffffffffu;  // -1, the ambient idle-at-wheel form
  if (!gtavi_send(m, (int)s, GTAVI_N_TASK_VEHICLE_TEMP_ACTION, 6, GTAVI_PLAIN)) {
    return;  // the next check of the wheel asks again
  }
  m->actors[s].wheel_idle = 1;
  m->ac_wheel_waits++;
  gtavi_rt_log(m, GTAVI_RT_WAIT, 0);
}
GTAVI_SHARED void gtavi_ac_wheel_settle(gtavi_worker_mem* m, uint32_t s) {
  gtavi_ac_driver_seen(m, s);
  if (!m->actors[s].wheel_set) {
    if (!gtavi_may_send(m, (int)s)) {
      return;  // the next check of the wheel asks again
    }
    GTAVI_SEND1(m, s, SET_PED_KEEP_TASK, GTAVI_PLAIN, 1);
    GTAVI_SEND1(m, s, SET_BLOCKING_OF_NON_TEMPORARY_EVENTS, GTAVI_PLAIN, 1);
    m->actors[s].wheel_set = 1;
  }
  if (m->actors[s].wheel_idle || gtavi_ch_driving_slot(m, s)) {
    return;
  }
  gtavi_ac_wheel_wait(m, s, m->actors[s].board_veh);
}

// Stop must win before the seat is read, even when the actor cannot be resolved.
// Leave the wait and flag receipts for scoped cleanup on the original owner.
GTAVI_SHARED void gtavi_ac_disarm_wheel(gtavi_worker_mem* m, uint32_t s) {
  m->actors[s].at_wheel = m->actors[s].boarding = m->actors[s].leaving = 0;
  m->actors[s].wheel_uncertain = m->actors[s].p_stopped = 1;
}

GTAVI_SHARED uint8_t gtavi_ac_flee_owned(const gtavi_worker_mem* m, uint32_t s) {
  return m->actors[s].p_flee_held ? m->actors[s].p_flee_mask : 0;
}

// The follower strand lets go of the flee settings. Bodyguard still holds the same ones, so while
// it is on the originals pass to it.
GTAVI_SHARED void gtavi_ac_flee_let_go(gtavi_worker_mem* m, uint32_t s) {
  m->actors[s].p_bg_orig_saved =
      m->actors[s].bodyguard ? (uint8_t)(m->actors[s].p_bg_orig_saved | gtavi_ac_flee_owned(m, s))
                             : 0;
  m->actors[s].p_flee_held = m->actors[s].p_flee_mask = 0;
}

// The wheel ends: on Hold, Follow, Get In, Bring, a rejoin, a release, or when no attempt to send
// them back is left. What was set when they settled is undone (except blocking while they are a
// Bodyguard, which owns it then). The wait sent to them (task 219, no time limit) is cancelled,
// that task only; without this Call Back leaves them waiting at the wheel. A movement order sends
// its own task afterwards.
GTAVI_SHARED void gtavi_ac_wheel_undo(gtavi_worker_mem* m, uint32_t s) {
  const uint64_t* h = m->actors[s].h;
  if (m->actors[s].wheel_idle && (h[0] || h[1]) && GTAVI_NAT(m, CANCEL_SCRIPT_TASK)) {
    GTAVI_ECALL2(m, CANCEL_SCRIPT_TASK, h, GTAVI_PLAIN, GTAVI_ACTOR_WHEEL_TASK, 1);
    m->ac_wheel_wait_cancels++;
    m->actors[s].wheel_idle = 0;
    if (m->actors[s].wheel_set && !gtavi_ac_order_owned(m, s)) {
      gtavi_ac_disarm_wheel(m, s);
      return;
    }
  }
  if (m->actors[s].wheel_set && (h[0] || h[1])) {
    const uint8_t owned = gtavi_ac_flee_owned(m, s);
    if (!(owned & GTAVI_AC_FLEE_KEEP)) {
      GTAVI_ECALL1(m, SET_PED_KEEP_TASK, h, GTAVI_PLAIN, 0);
    }
    if (!(owned & GTAVI_AC_FLEE_BLOCK) && !m->actors[s].bodyguard) {
      GTAVI_ECALL1(m, SET_BLOCKING_OF_NON_TEMPORARY_EVENTS, h, GTAVI_PLAIN, 0);
    }
  }
  m->actors[s].at_wheel = 0;
  m->actors[s].wheel_set = m->actors[s].wheel_idle = 0;
}

GTAVI_SHARED GTAVI_OUTLINE int gtavi_ac_wheel_end(gtavi_worker_mem* m, uint32_t s) {
  if (!gtavi_may_send(m, (int)s)) {
    return 0;
  }
  gtavi_ac_wheel_undo(m, s);
  return 1;
}

// The stock leave (TASK_LEAVE_VEHICLE zero form: flags 0, no ped, 0, no delay; task 53) from v;
// the leave check then reads seat -1 every frame and joins them once it is not theirs (Let Me
// Drive, Call Back from the wheel).
GTAVI_SHARED void gtavi_ac_leave_seat(gtavi_worker_mem* m, uint32_t s, const uint64_t v[2]) {
  uint64_t* a = m->world_call.args;
  a[2] = v[0];
  a[3] = v[1];
  a[4] = 0;
  a[5] = 0;
  a[6] = 0;
  a[7] = 0;
  a[8] = 0;
  gtavi_send(m, (int)s, GTAVI_N_TASK_LEAVE_VEHICLE, 9, GTAVI_PLAIN);
  gtavi_ac_lift_hold(m, s);
  m->actors[s].leave_veh[0] = v[0];
  m->actors[s].leave_veh[1] = v[1];
  m->actors[s].leaving = GTAVI_ACTOR_LEAVE_FRAMES;
}

// Group removal and the periodic existence check may outlive the first seat reading.
static int gtavi_ac_wheel_ready(gtavi_worker_mem* m, uint32_t s, int seated) {
  uint64_t driver[2];
  if (!gtavi_ac_continuing(m, s)) {
    gtavi_ac_disarm_wheel(m, s);
    gtavi_ac_report(m, GTAVI_ACTOR_R_ORDER_UNVERIFIED, m->actors[s].id);
    return 0;
  }
  const int read = gtavi_ac_bound_driver(m, s, m->actors[s].board_veh, driver);
  if (read && (seated ? gtavi_same_veh(driver, m->actors[s].h) : !driver[0] && !driver[1])) {
    return 1;
  }
  m->actors[s].boarding = 0;
  gtavi_ac_wheel_end(m, s);
  m->actors[s].since_tick = m->tick_count;
  gtavi_ac_report(m,
                  !read    ? GTAVI_ACTOR_R_SEAT_UNCONFIRMED
                  : seated ? GTAVI_ACTOR_R_NOT_SEATED
                           : GTAVI_ACTOR_R_SEAT_TAKEN,
                  m->actors[s].id);
  return 0;
}

// Send them (back) to the driver's seat of board_veh. A send back that may not go out is asked
// again at the next check of the wheel and is no attempt.
GTAVI_SHARED int gtavi_ac_wheel_enter(gtavi_worker_mem* m, uint32_t s, int reseat) {
  if (!gtavi_ac_wheel_ready(m, s, 0)) return 0;
  uint64_t* a = m->world_call.args;
  a[2] = m->actors[s].board_veh[0];
  a[3] = m->actors[s].board_veh[1];
  a[4] = 20000;        // ms, as Get In
  a[5] = 0xffffffffu;  // seat -1, the driver (as the seat reader takes it)
  a[6] = f32_bits(2.0f);
  a[7] = 1;
  if (!gtavi_send(m, (int)s, GTAVI_N_TASK_ENTER_VEHICLE, 8, GTAVI_PLAIN)) return 0;
  if (reseat) {
    m->actors[s].wheel_reseats++;
    m->ac_wheel_reseats++;
    gtavi_rt_log(m, GTAVI_RT_RESEAT, 0);
  }
  gtavi_rt_log(m, GTAVI_RT_ENTER, (int32_t)m->actors[s].id);
  m->actors[s].boarding = 1;
  m->actors[s].board_seat = -1;
  m->actors[s].board_tick = m->tick_count;
  m->actors[s].wheel_idle = 0;
  return 1;
}

// Both before ending the wait and after it: the actor must still drive the held car.
GTAVI_SHARED int32_t gtavi_ac_handback_check(gtavi_worker_mem* m, uint32_t s) {
  if (!gtavi_ac_continuing(m, s)) return GTAVI_ACTOR_R_ORDER_UNVERIFIED;
  uint64_t v[2], driver[2];
  const uint64_t* h = m->actors[s].h;
  GTAVI_ECALL0(m, GET_VEHICLE_PED_IS_USING, h, GTAVI_PLAIN);
  gtavi_ret_handle(m, v);
  if (!(v[0] || v[1])) return GTAVI_ACTOR_R_NOT_SEATED;
  if (!gtavi_same_veh(v, m->actors[s].board_veh) || !gtavi_ac_bound_driver(m, s, v, driver)) {
    return GTAVI_ACTOR_R_SEAT_UNCONFIRMED;
  }
  if (!gtavi_same_veh(driver, h)) return GTAVI_ACTOR_R_NOT_SEATED;
  return GTAVI_ACTOR_R_NONE;
}

GTAVI_SHARED void gtavi_ac_wheel(gtavi_worker_mem* m, uint32_t s, uint32_t id) {
  uint64_t v[2], player[2];
  float pp[3], vp[3];
  if (!gtavi_player_using(m, v) || !gtavi_player_handle(m, player)) {
    gtavi_ac_report(m, GTAVI_ACTOR_R_NO_ONE, id);
    return;
  }
  if (!v[0] && !v[1]) {
    gtavi_world_call(m, GTAVI_NAT(m, GET_PLAYERS_LAST_VEHICLE), 0);
    gtavi_ret_handle(m, v);
    if ((!v[0] && !v[1]) || !gtavi_ret_bool(GTAVI_ECALL0(m, DOES_ENTITY_EXIST, v, GTAVI_PLAIN)) ||
        !gtavi_entity_xyz(m, player, pp) || !gtavi_entity_xyz(m, v, vp)) {
      gtavi_ac_report(m, GTAVI_ACTOR_R_NO_CAR, id);
      return;
    }
    if (gtavi_dist3_sq(vp, pp) > GTAVI_CH_WHEEL_NEAR_M * GTAVI_CH_WHEEL_NEAR_M) {
      gtavi_ac_report(m, GTAVI_ACTOR_R_NO_CAR, id);
      return;
    }
  }
  const uint64_t* h = m->actors[s].h;
  if (gtavi_atk_busy(m, id)) {
    gtavi_ac_report(m, GTAVI_ACTOR_R_OCCUPIED, id);
    return;
  }
  uint64_t o[2];
  const gtavi_ac_car car = gtavi_ac_resolve_car(m, v);
  if (!gtavi_ac_read_driver(m, v, car, o)) {
    gtavi_ac_report(m, GTAVI_ACTOR_R_SEAT_UNCONFIRMED, id);
    return;
  }
  if (gtavi_same_veh(o, h)) {
    if (!gtavi_ac_replace_motion(m, s, GTAVI_ACTOR_REQ_WHEEL)) {
      return;
    }
    gtavi_ac_hold_driver(m, s, v, car);
    m->actors[s].boarding = 0;
    m->actors[s].wheel_reseats = 0;
    if (!gtavi_ac_wheel_ready(m, s, 1)) return;
    gtavi_ac_wheel_settle(m, s);  // already driving it: kept there
    gtavi_ac_report(m, GTAVI_ACTOR_R_BOARDED, id);
    return;
  }
  if (gtavi_same_veh(o, player)) {
    gtavi_ac_report(m, GTAVI_ACTOR_R_YOU_DRIVE, id);
    return;
  }
  if (o[0] || o[1]) {
    gtavi_ac_report(m, GTAVI_ACTOR_R_DRIVER_SEAT, id);
    return;
  }
  for (uint32_t j = 0; j < GTAVI_ACTORS_MAX; ++j) {
    if (j != s && m->actors[j].state != GTAVI_ACTOR_FREE && m->actors[j].boarding &&
        m->actors[j].board_seat == -1 && gtavi_same_veh(m->actors[j].board_veh, v)) {
      gtavi_ac_report(m, GTAVI_ACTOR_R_DRIVER_SEAT, id);  // another actor of ours is on the way
      return;
    }
  }
  if (!gtavi_ac_replace_motion(m, s, GTAVI_ACTOR_REQ_WHEEL)) {
    return;
  }
  gtavi_ac_hold_driver(m, s, v, car);  // first: the group removal uses the argument cells
  m->actors[s].wheel_reseats = 0;
  if (!gtavi_ac_wheel_enter(m, s, 0)) return;
  m->ac_wheels++;
  gtavi_ac_report(m, GTAVI_ACTOR_R_BOARDING, id);
}

static GTAVI_OUTLINE int gtavi_ac_ride_player(gtavi_worker_mem* m, uint64_t player[2]) {
  const gtavi_played_identity* rider = &m->played_identity;
  return gtavi_ac_owner_reads(m) > 0 && gtavi_player_handle(m, player) &&
         gtavi_same_veh(player, rider->observed.h) &&
         gtavi_player_ped_ptr(m) == rider->observed.ped &&
         gtavi_entity_addr(m, player) == rider->observed.ped &&
         gtavi_player_ped_ptr(m) == rider->observed.ped;
}

// A passenger seat alone cannot confirm who is driving, or even which car it is.
static GTAVI_OUTLINE int gtavi_ac_ride_bound(gtavi_worker_mem* m, uint32_t s, const uint64_t v[2],
                                             gtavi_ac_car car, const uint64_t passenger[2]) {
  uint64_t driver[2], player[2];
  return m->actors[s].at_wheel && gtavi_same_veh(v, m->actors[s].board_veh) &&
         gtavi_ac_same_car(m, v, car) && gtavi_ac_read_driver(m, v, car, driver) &&
         gtavi_same_veh(driver, m->actors[s].h) && gtavi_ac_continuing(m, s) &&
         gtavi_ac_ride_player(m, player) && gtavi_same_veh(player, passenger) &&
         gtavi_entity_addr(m, driver) == m->actors[s].ptr && gtavi_ac_same_car(m, v, car) &&
         gtavi_player_ped_ptr(m) == m->played_identity.observed.ped;
}

static uint32_t gtavi_ac_ride_id(const gtavi_worker_mem* m) {
  return *(const uint32_t*)(uintptr_t)(m->played_identity.observed.ped + GTAVI_ENTITY_ID_OFFSET);
}

// Ride With Them: the player into a free passenger seat of the car slot s holds at the wheel.
GTAVI_SHARED void gtavi_ac_ride(gtavi_worker_mem* m, uint32_t s, uint32_t id) {
  uint64_t player[2], d[2];
  const uint64_t* v = m->actors[s].board_veh;
  if (!m->actors[s].at_wheel || (!v[0] && !v[1])) {
    gtavi_ac_report(m, GTAVI_ACTOR_R_RIDE_NO_DRIVER, id);
    return;
  }
  if ((m->ac_ride_origin.restore_wait && gtavi_ac_ride_flag_waits(m)) ||
      m->ac_ride_origin.request != m->played_identity.generation ||
      !gtavi_ac_ride_player(m, player)) {
    gtavi_ac_report(m, GTAVI_ACTOR_R_RIDE_UNCONFIRMED, id);
    return;
  }
  const gtavi_ac_car car = {m->ac_wheel_ptr[s], m->ac_wheel_id[s]};
  if (!gtavi_ac_bound_driver(m, s, v, d)) {
    gtavi_ac_report(m, GTAVI_ACTOR_R_RIDE_UNCONFIRMED, id);
    return;
  }
  if (gtavi_same_veh(d, player)) {
    gtavi_ac_report(m, GTAVI_ACTOR_R_YOU_DRIVE, id);
    return;
  }
  if (!gtavi_same_veh(d, m->actors[s].h)) {
    gtavi_ac_report(m, GTAVI_ACTOR_R_RIDE_NO_DRIVER, id);
    return;
  }
  gtavi_ac_driver_seen(m, s);
  float pp[3], vp[3];
  if (!gtavi_entity_xyz(m, player, pp) || !gtavi_entity_xyz(m, v, vp)) {
    gtavi_ac_report(m, GTAVI_ACTOR_R_RIDE_NO_DRIVER, id);
    return;
  }
  if (gtavi_dist3_sq(vp, pp) > GTAVI_CH_WHEEL_NEAR_M * GTAVI_CH_WHEEL_NEAR_M) {
    gtavi_ac_report(m, GTAVI_ACTOR_R_RIDE_FAR, id);
    return;
  }
  int32_t n =
      (int32_t)(uint32_t)GTAVI_ECALL0(m, GET_VEHICLE_MAX_NUMBER_OF_PASSENGERS, v, GTAVI_PLAIN);
  n = n < 0 ? 0 : n > GTAVI_ACTOR_BOARD_SEATS ? GTAVI_ACTOR_BOARD_SEATS : n;
  int32_t pick = -1;
  for (int32_t seat = 0; seat < n; ++seat) {
    uint64_t o[2];
    if (!gtavi_board_occupant(m, v, seat, o)) {
      gtavi_ac_report(m, GTAVI_ACTOR_R_RIDE_UNCONFIRMED, id);
      return;
    }
    if (gtavi_same_veh(o, player)) {
      gtavi_ac_report(m,
                      gtavi_ac_ride_bound(m, s, v, car, o) ? GTAVI_ACTOR_R_RIDING
                                                           : GTAVI_ACTOR_R_RIDE_UNCONFIRMED,
                      id);
      return;
    }
    // An earlier free seat does not mean the rider needs moving.
    if (pick >= 0) continue;
    int reserved = 0;
    for (uint32_t j = 0; j < GTAVI_ACTORS_MAX; ++j) {
      reserved |= m->actors[j].state != GTAVI_ACTOR_FREE && m->actors[j].boarding &&
                  m->actors[j].board_seat == seat && gtavi_same_veh(m->actors[j].board_veh, v);
    }
    if (!o[0] && !o[1] && !reserved) {
      pick = seat;
    }
  }
  if (pick < 0) {
    gtavi_ac_report(m, GTAVI_ACTOR_R_NO_SEAT, id);
    return;
  }
  // Stock order: the player's no-auto-shuffle flag, then the seat (GTAVI_PED_FLAG_NO_AUTO_SHUFFLE).
  // A setting still owed back keeps the single saved baseline. Only that rider can reuse it.
  const int bound = m->ac_ride_flag_held;
  const int capture = (!bound || m->ac_ride_origin.restore_wait) &&
                      GTAVI_NAT(m, SET_PED_CONFIG_FLAG) && GTAVI_NAT(m, GET_PED_CONFIG_FLAG);
  uint8_t before = 0;
  if (capture && !bound) {
    before = (uint8_t)gtavi_ret_bool(
        GTAVI_ECALL1(m, GET_PED_CONFIG_FLAG, player, GTAVI_PLAIN, GTAVI_PED_FLAG_NO_AUTO_SHUFFLE));
  }
  if (!gtavi_ac_ride_bound(m, s, v, car, player) ||
      (bound && (!gtavi_same_veh(player, m->ac_ride_flag_h) ||
                 m->ac_ride_flag_ped != m->played_identity.observed.ped ||
                 m->ac_ride_origin.rider_id != gtavi_ac_ride_id(m)))) {
    gtavi_ac_report(m, GTAVI_ACTOR_R_RIDE_UNCONFIRMED, id);
    return;
  }
  if (capture) {
    if (!bound) m->ac_ride_flag_before = before;
    m->ac_ride_flag_ped = m->played_identity.observed.ped;
    m->ac_ride_flag_h[0] = player[0];
    m->ac_ride_flag_h[1] = player[1];
    m->ac_ride_origin.rider_id = gtavi_ac_ride_id(m);
    m->ac_ride_origin.restore_wait = 0;
    m->ac_ride_flag_held = 1;
    if (m->ac_ride_pcf_ab) {
      m->ac_ride_pcf_on = (m->ac_ride_pcf_holds++ & 1u) == 0;
      m->ac_ride_pcf_reasserts = 0;
      m->ac_ride_pcf_drops = 0;
      m->ac_ride_pcf_tick = m->tick_count;
      gtavi_rt_log(m, GTAVI_RT_PCF_ARM, m->ac_ride_pcf_on);
    }
  }
  if (m->ac_ride_flag_held) {
    GTAVI_ECALL2(m, SET_PED_CONFIG_FLAG, player, GTAVI_PLAIN, GTAVI_PED_FLAG_NO_AUTO_SHUFFLE, 1);
    m->ac_ride_flag_sets++;
  }
  uint64_t occupant[2];
  if (!gtavi_board_occupant(m, v, pick, occupant) || occupant[0] || occupant[1] ||
      !gtavi_ac_ride_bound(m, s, v, car, player)) {
    // A newly set flag has no ride to release it when the seat request is withheld.
    if (capture) m->ac_ride_origin.restore_wait = 1;
    gtavi_ac_report(m, GTAVI_ACTOR_R_RIDE_UNCONFIRMED, id);
    return;
  }
  m->world_call.args[0] = player[0];
  m->world_call.args[1] = player[1];
  m->world_call.args[2] = v[0];
  m->world_call.args[3] = v[1];
  m->world_call.args[4] = (uint64_t)pick;
  gtavi_invoke(m, GTAVI_N_SET_PED_INTO_VEHICLE, 5, GTAVI_PLAIN);
  gtavi_nc_teleported(m);
  m->ac_ride_origin.generation = m->played_identity.generation;
  m->ac_ride_origin.ptr = m->ac_wheel_ptr[s];
  m->ac_ride_origin.id = m->ac_wheel_id[s];
  m->ac_ride_pending = 1;
  m->ac_ride_seat = pick;
  m->ac_ride_id = id;
  m->ac_ride_tick = m->tick_count;
  m->ac_ride_veh[0] = v[0];
  m->ac_ride_veh[1] = v[1];
  m->ac_rides++;
  gtavi_rt_log(m, GTAVI_RT_RIDE, pick);
  gtavi_ac_report(m, GTAVI_ACTOR_R_RIDE_SEATING, id);
}

// Whether the person the flag was set on is still there: 1 = them, -1 = gone, 0 = cannot tell. A
// living person can lose a handle for good, so without one their slot of the ped pool answers, and
// gives their handle of now.
static int gtavi_ac_ride_rider(gtavi_worker_mem* m) {
  const uint8_t* const ped = (const uint8_t*)(uintptr_t)m->ac_ride_flag_ped;
  const uint32_t* const id = (const uint32_t*)(ped + GTAVI_ENTITY_ID_OFFSET);
  if (gtavi_entity_ptr(m, m->ac_ride_flag_h) == ped) {
    return *id == m->ac_ride_origin.rider_id ? 1 : -1;
  }
  gtavi_veh_pool pool;
  if (!gtavi_pool_get_at(m->ped_pool_ptr_addr, &pool) || pool.cap > GTAVI_NP_POOL_CAP_MAX) {
    return 0;
  }
  const uint64_t off = m->ac_ride_flag_ped - (uint64_t)(uintptr_t)pool.entries;
  if (off % pool.stride || off / pool.stride >= pool.cap) {
    return 0;
  }
  if (!gtavi_veh_pool_occupied(&pool, (uint32_t)(off / pool.stride)) ||
      *id != m->ac_ride_origin.rider_id) {
    return -1;
  }
  uint64_t h[2];
  if (!m->entity_guid_fn || !gtavi_np_handle(m, ped, h)) {
    return 0;
  }
  if (*id != m->ac_ride_origin.rider_id) {
    return -1;  // the slot went to somebody else during the lookup, and the handle is theirs
  }
  m->ac_ride_flag_h[0] = h[0];
  m->ac_ride_flag_h[1] = h[1];
  return 1;
}

// The ride's no-auto-shuffle flag goes back to its value before, on the person it was set on, once
// the player is out of the ride's car (and not getting back in), on a character change, or at
// retirement. Runs every tick while held, whatever happened to the actor table, and tries again
// until the flag reads as before or that person is gone.
GTAVI_SHARED void gtavi_ac_ride_flag_step(gtavi_worker_mem* m) {
  if (!m->ac_ride_flag_held) {
    return;
  }
  // A missing player pointer alone is not a character change.
  const uint64_t ped = gtavi_player_ped_ptr(m);
  int release =
      m->release_all || m->ac_ride_origin.restore_wait || (ped && ped != m->ac_ride_flag_ped);
  if (!release && !m->ac_ride_pending) {
    uint64_t pv[2] = {0, 0};
    if (GTAVI_NAT(m, GET_VEHICLE_PED_IS_USING)) {
      gtavi_ped_vehicle(m, m->ac_ride_flag_h, pv);
    }
    release = !gtavi_same_veh(pv, m->ac_ride_veh);
    if (!release) {
      const gtavi_ac_car car = gtavi_ac_resolve_car(m, pv);
      if (!car.ptr) return;
      release = car.ptr != m->ac_ride_origin.ptr || car.id != m->ac_ride_origin.id;
    }
  }
  if (!release && !m->ac_ride_pending && m->ac_ride_pcf_ab &&
      m->tick_count - m->ac_ride_pcf_tick >= GTAVI_READINGS_PERIOD) {
    m->ac_ride_pcf_tick = m->tick_count;
    const int now = gtavi_ret_bool(GTAVI_ECALL1(m, GET_PED_CONFIG_FLAG, m->ac_ride_flag_h,
                                                GTAVI_PLAIN, GTAVI_PED_FLAG_NO_AUTO_SHUFFLE));
    if (!now) {
      m->ac_ride_pcf_drops++;
      if (m->ac_ride_pcf_on && m->ac_ride_pcf_reasserts < GTAVI_RIDE_PCF_MAX &&
          gtavi_entity_addr(m, m->ac_ride_flag_h) == m->ac_ride_flag_ped) {
        GTAVI_ECALL2(m, SET_PED_CONFIG_FLAG, m->ac_ride_flag_h, GTAVI_PLAIN,
                     GTAVI_PED_FLAG_NO_AUTO_SHUFFLE, 1);
        gtavi_rt_log(m, GTAVI_RT_PCF_REASSERT, (int32_t)++m->ac_ride_pcf_reasserts);
      } else if (!m->ac_ride_pcf_on) {
        gtavi_rt_log(m, GTAVI_RT_PCF_DROP_READ, (int32_t)m->ac_ride_pcf_drops);
      }
    }
  }
  if (release) {
    const uint32_t waited = m->ac_ride_origin.restore_wait;
    if (waited < GTAVI_DEPART_CHECK_TICKS) ++m->ac_ride_origin.restore_wait;
    if (waited > 1u && m->tick_count % GTAVI_ACTOR_CHECK_TICKS != 0) return;
    const int rider = gtavi_ac_ride_rider(m);
    int restored = 0;
    if (rider > 0 && GTAVI_NAT(m, SET_PED_CONFIG_FLAG) && GTAVI_NAT(m, GET_PED_CONFIG_FLAG)) {
      GTAVI_ECALL2(m, SET_PED_CONFIG_FLAG, m->ac_ride_flag_h, GTAVI_PLAIN,
                   GTAVI_PED_FLAG_NO_AUTO_SHUFFLE, m->ac_ride_flag_before ? 1 : 0);
      const int now = gtavi_ret_bool(GTAVI_ECALL1(m, GET_PED_CONFIG_FLAG, m->ac_ride_flag_h,
                                                  GTAVI_PLAIN, GTAVI_PED_FLAG_NO_AUTO_SHUFFLE));
      restored = now == (m->ac_ride_flag_before ? 1 : 0) &&
                 gtavi_entity_addr(m, m->ac_ride_flag_h) == m->ac_ride_flag_ped;
    }
    if (restored)
      m->ac_ride_flag_restores++;
    else if (rider)
      m->ac_ride_flag_restore_misses++;  // a write that did not take, or a person who is gone
    // Never let a missed one turn our own setting into the next ride's baseline.
    if (!restored && rider >= 0) return;
    m->ac_ride_flag_held = 0;
    m->ac_ride_origin.restore_wait = 0;
    m->release_ride = 0;
  }
}

// A later action or a departure may now own either result independently.
GTAVI_SHARED void gtavi_ac_ride_finish(gtavi_worker_mem* m, int32_t result) {
  m->ac_ride_pending = 0;
  const uint32_t tick = m->tick_count ? m->tick_count : 1u;
  if (m->ac_req_id == m->ac_ride_id && m->ac_reply == GTAVI_ACTOR_R_RIDE_SEATING) {
    m->ac_reply = result;
    m->ac_reply_tick = tick;
  }
  if (m->ac_result_id == m->ac_ride_id && m->ac_result == GTAVI_ACTOR_R_RIDE_SEATING) {
    m->ac_result = result;
    m->ac_result_tick = tick;
  }
}

// The seat readback after Ride With Them, from the next tick.
GTAVI_SHARED void gtavi_ac_ride_check(gtavi_worker_mem* m) {
  if (!m->ac_ride_pending || m->ac_ride_tick == m->tick_count) {
    return;
  }
  uint64_t player[2], passenger[2];
  const gtavi_ac_car car = {m->ac_ride_origin.ptr, m->ac_ride_origin.id};
  const int read = gtavi_player_handle(m, player) && gtavi_ac_same_car(m, m->ac_ride_veh, car) &&
                   gtavi_board_occupant(m, m->ac_ride_veh, m->ac_ride_seat, passenger);
  int result = GTAVI_ACTOR_R_RIDE_UNCONFIRMED;
  if (read && gtavi_same_veh(player, passenger)) {
    const int s = gtavi_ac_slot(m, m->ac_ride_id);
    if (s >= 0 && m->tick_count - m->ac_ride_tick <= GTAVI_ACTOR_RIDE_TICKS &&
        m->played_identity.generation == m->ac_ride_origin.generation &&
        gtavi_ac_ride_bound(m, (uint32_t)s, m->ac_ride_veh, car, passenger))
      result = GTAVI_ACTOR_R_RIDING;
  } else if (gtavi_ac_same_car(m, m->ac_ride_veh, car)) {
    if (m->tick_count - m->ac_ride_tick <= GTAVI_ACTOR_RIDE_TICKS) return;
    if (read) result = GTAVI_ACTOR_R_RIDE_FAILED;
  }
  gtavi_ac_ride_finish(m, result);
}

const char* gtavi_actor_ride_unavailable(void* user, uint32_t id) {
  const gtavi_worker_mem* m = (const gtavi_worker_mem*)user;
  if (!m || !GTAVI_NAT(m, SET_PED_INTO_VEHICLE) || !GTAVI_NAT(m, GET_PED_IN_VEHICLE_SEAT) ||
      !GTAVI_NAT(m, GET_VEHICLE_MAX_NUMBER_OF_PASSENGERS)) {
    return "Not in this build";
  }
  const int s = gtavi_ac_slot(m, id);
  if (s < 0) {
    return "No longer here";
  }
  if (gtavi_ac_played(m, (uint32_t)s)) {
    return "You are playing as them";
  }
  if (!m->actors[s].at_wheel) {
    return "Use Take the Wheel first";
  }
  if (m->actors[s].boarding) {
    return "Wait for them to sit down";
  }
  if (gtavi_ac_owner_reads(m) <= 0) return "Waiting for your character";
  return 0;
}

int gtavi_actor_ride(void* user, uint32_t id) {
  gtavi_worker_mem* m = (gtavi_worker_mem*)user;
  if (!m || gtavi_actor_ride_unavailable(m, id) || !gtavi_ac_post(m, GTAVI_ACTOR_REQ_RIDE, id, 0))
    return 0;
  m->ac_ride_origin.request = m->played_identity.generation;
  return 1;
}

const char* gtavi_actor_take_wheel_unavailable(void* user, uint32_t id) {
  const gtavi_worker_mem* m = (const gtavi_worker_mem*)user;
  if (!m || !GTAVI_NAT(m, TASK_ENTER_VEHICLE) || !GTAVI_NAT(m, GET_PED_IN_VEHICLE_SEAT) ||
      !GTAVI_NAT(m, GET_VEHICLE_PED_IS_USING) || !GTAVI_NAT(m, GET_PLAYERS_LAST_VEHICLE)) {
    return "Not in this build";
  }
  const int s = gtavi_ac_slot(m, id);
  if (s < 0) {
    return "No longer here";
  }
  if (gtavi_ac_played(m, (uint32_t)s)) {
    return "You are playing as them";
  }
  const uint32_t st = m->actors[s].state;
  if (!gtavi_actor_settled(st)) {
    return "Wait for them to join";
  }
  return 0;
}

const char* gtavi_actor_let_me_drive_unavailable(void* user, uint32_t id) {
  const gtavi_worker_mem* m = (const gtavi_worker_mem*)user;
  if (!m || !GTAVI_NAT(m, TASK_LEAVE_VEHICLE) || !GTAVI_NAT(m, GET_PED_IN_VEHICLE_SEAT) ||
      !GTAVI_NAT(m, GET_VEHICLE_PED_IS_USING)) {
    return "Not in this build";
  }
  const int s = gtavi_ac_slot(m, id);
  if (s < 0) {
    return "No longer here";
  }
  if (gtavi_ac_played(m, (uint32_t)s)) {
    return "You are playing as them";
  }
  if (m->actors[s].leaving) {
    return "Getting out for you";
  }
  if (!m->actors[s].at_wheel) {
    return "Use Take the Wheel first";
  }
  if (m->actors[s].boarding) {
    return "Wait for them to get in";
  }
  if (gtavi_ch_driving_slot(m, (uint32_t)s)) {
    return "Stop the ride first";
  }
  return 0;
}

int gtavi_actor_let_me_drive(void* user, uint32_t id) {
  gtavi_worker_mem* m = (gtavi_worker_mem*)user;
  return m && !gtavi_actor_let_me_drive_unavailable(m, id) &&
         gtavi_ac_post(m, GTAVI_ACTOR_REQ_LET_DRIVE, id, 0);
}

int gtavi_actor_take_wheel(void* user, uint32_t id) {
  gtavi_worker_mem* m = (gtavi_worker_mem*)user;
  return m && !gtavi_actor_take_wheel_unavailable(m, id) &&
         gtavi_ac_post(m, GTAVI_ACTOR_REQ_WHEEL, id, 0);
}
