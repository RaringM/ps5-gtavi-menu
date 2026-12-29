// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) RaringM
// The people with you: who they are, what the menu can ask of them, and what came of it. It keeps
// their slots and the records of those who left, holds back what would reach the player once they
// are played, lists them for the pages, and takes each order or says why it cannot. Also here: the
// Keep Up setting, healing and arming somebody. See people_ride.c for boarding and driving,
// people_orders.c for group orders and result text.
#include "menu/core/worker_internal.h"
#include "menu/features/people/people.h"
#include "menu/features/player/player.h"
#include "menu/features/spawning/spawning.h"
#include "menu/features/weapons/weapons.h"

// Keep Up as a setting: a stored 1 turns it on at bind, anything else leaves it off, and off is
// not stored.
const gtavi_setting_desc gtavi_keep_up_settings[] = {
    GTAVI_SETTINGS_KEEP_UP,
    {0},
};
void gtavi_feature_keep_up(int row, int32_t value, void* user) {
  (void)row;
  gtavi_worker_mem* m = (gtavi_worker_mem*)user;
  if (!m || (m->release_all && value)) {
    return;
  }
  const uint32_t on = value ? 1u : 0u;
  const int users = on != m->ac_keep_up && !m->release_all;
  m->ac_keep_up = on;
  // Retirement walks the rows every tick with off: only a change outside it is the user's.
  if (users && !gtavi_settings_store(m, gtavi_keep_up_settings)) {
    m->ac_keep_up_store_fails++;  // a full table: on for this launch, not stored for the next
  }
}

int gtavi_actor_keep_up(const void* user) {
  const gtavi_worker_mem* m = (const gtavi_worker_mem*)user;
  return m && m->ac_keep_up;
}

int gtavi_actor_follow_paused(void* user) {
  gtavi_worker_mem* m = (gtavi_worker_mem*)user;
  return m && gtavi_player_in_mission_inventory(m);
}

// --- Actor Sandbox (contract in people.h). ---

GTAVI_SHARED int gtavi_ac_natives(const gtavi_worker_mem* m) {
  return m->entity_resolver && GTAVI_NAT(m, GET_ENTITY_PLAYER_IS_FREE_AIMING_AT) &&
         GTAVI_NAT(m, IS_PED_HUMAN) && GTAVI_NAT(m, IS_PED_A_PLAYER) &&
         GTAVI_NAT(m, IS_PED_DEAD_OR_DYING) && GTAVI_NAT(m, GET_PED_GROUP_INDEX) &&
         GTAVI_NAT(m, SET_PED_AS_GROUP_MEMBER) && GTAVI_NAT(m, REMOVE_PED_FROM_GROUP) &&
         GTAVI_NAT(m, IS_PED_GROUP_MEMBER) && GTAVI_NAT(m, TASK_STAND_STILL) &&
         GTAVI_NAT(m, CLEAR_PED_TASKS) && GTAVI_NAT(m, TASK_WANDER_STANDARD) &&
         GTAVI_NAT(m, SET_PED_AS_NO_LONGER_NEEDED) && GTAVI_NAT(m, SET_ENTITY_AS_MISSION_ENTITY) &&
         GTAVI_NAT(m, IS_ENTITY_A_MISSION_ENTITY) && GTAVI_NAT(m, DOES_ENTITY_EXIST) &&
         GTAVI_NAT(m, GET_ENTITY_COORDS) && GTAVI_NAT(m, GET_ENTITY_MODEL) &&
         GTAVI_NAT(m, IS_ENTITY_A_VEHICLE);
}

// Results that a later one completes (gtavi_ac_completes): the order is still in flight. A seat
// check, for example, can finish after another order for the same person. Only the pending step may
// move its result on; a final answer stays.
GTAVI_SHARED int gtavi_ac_in_flight(int32_t r) {
  return r == GTAVI_ACTOR_R_BOARDING || r == GTAVI_ACTOR_R_RIDE_SEATING ||
         r == GTAVI_ACTOR_R_ARMING || r == GTAVI_ACTOR_R_LEAVING ||
         r == GTAVI_ACTOR_R_STROLL_STARTING || r == GTAVI_ACTOR_R_STOPPING ||
         r == GTAVI_ACTOR_R_LET_LEAVING || r == GTAVI_ACTOR_R_CALL_LEAVING;
}
static int gtavi_ac_completes(int32_t pending, int32_t r) {
  switch (pending) {
    case GTAVI_ACTOR_R_BOARDING:
      return r == GTAVI_ACTOR_R_BOARDED || r == GTAVI_ACTOR_R_SEAT_TAKEN ||
             r == GTAVI_ACTOR_R_NOT_BOARDED || r == GTAVI_ACTOR_R_SEAT_UNCONFIRMED ||
             r == GTAVI_ACTOR_R_ORDER_UNVERIFIED;
    case GTAVI_ACTOR_R_RIDE_SEATING:
      return r == GTAVI_ACTOR_R_RIDING || r == GTAVI_ACTOR_R_RIDE_FAILED ||
             r == GTAVI_ACTOR_R_RIDE_UNCONFIRMED;
    case GTAVI_ACTOR_R_ARMING:
      return r == GTAVI_ACTOR_R_ARMED || r == GTAVI_ACTOR_R_KIT_MISSING ||
             r == GTAVI_ACTOR_R_ARM_UNCONFIRMED || r == GTAVI_ACTOR_R_ORDER_UNVERIFIED;
    case GTAVI_ACTOR_R_LEAVING:
      return r == GTAVI_ACTOR_R_DISMISSED || r == GTAVI_ACTOR_R_DELETED ||
             r == GTAVI_ACTOR_R_DELETE_UNVERIFIED || r == GTAVI_ACTOR_R_RELEASE_UNVERIFIED;
    case GTAVI_ACTOR_R_STROLL_STARTING:
      return r == GTAVI_ACTOR_R_STROLLING || r == GTAVI_ACTOR_R_STROLL_NOT_TAKEN;
    case GTAVI_ACTOR_R_STOPPING:
      return r == GTAVI_ACTOR_R_HOLDING || r == GTAVI_ACTOR_R_HOLD_REFUSED ||
             r == GTAVI_ACTOR_R_STOP_INCOMPLETE || r == GTAVI_ACTOR_R_ORDER_UNVERIFIED;
    case GTAVI_ACTOR_R_LET_LEAVING:
    case GTAVI_ACTOR_R_CALL_LEAVING:
      if (r == GTAVI_ACTOR_R_SEAT_UNCONFIRMED) return 1;
      // fall through
    case GTAVI_ACTOR_R_NONE:  // Follow waits for the join check without an initial result.
      // UNVERIFIED: the join check let them go because the claim was already gone.
      return r == GTAVI_ACTOR_R_FOLLOWING || r == GTAVI_ACTOR_R_REJOIN_FAILED ||
             r == GTAVI_ACTOR_R_NO_GROUP || r == GTAVI_ACTOR_R_STAYED_SEATED ||
             r == GTAVI_ACTOR_R_TOO_FAR || r == GTAVI_ACTOR_R_ORDER_UNVERIFIED ||
             r == GTAVI_ACTOR_R_UNVERIFIED;
    default:
      return 0;
  }
}

GTAVI_SHARED void gtavi_ac_report(gtavi_worker_mem* m, int32_t r, uint32_t id) {
  m->ac_result = r;
  m->ac_result_id = id;
  m->ac_result_tick = m->tick_count ? m->tick_count : 1u;
  const int answering = m->ac_req && id == m->ac_req_id;
  if (id && id == m->ac_req_id &&
      (answering || r == GTAVI_ACTOR_R_GONE || gtavi_ac_completes(m->ac_reply, r))) {
    m->ac_reply = r;
    m->ac_reply_tick = m->ac_result_tick;
  }
  if (id && id == m->ac_all_wait &&
      ((!m->ac_all_answer && answering) ||
       (m->ac_all_answer == GTAVI_ACTOR_R_STOPPING && gtavi_ac_completes(m->ac_all_answer, r)))) {
    m->ac_all_answer = (uint16_t)r;
  }
}

// Task access already checked the original identity. A second lookup can miss while the task
// still runs. Skip its status only when the game confirms the ped no longer exists.
GTAVI_SHARED int gtavi_task_ped_gone(gtavi_worker_mem* m, const uint64_t h[2]) {
  return m->entity_resolver && !gtavi_entity_addr(m, h) && GTAVI_NAT(m, DOES_ENTITY_EXIST) &&
         !gtavi_ret_bool(GTAVI_ECALL0(m, DOES_ENTITY_EXIST, h, GTAVI_PLAIN));
}

GTAVI_SHARED int gtavi_ac_slot(const gtavi_worker_mem* m, uint32_t id) {
  for (uint32_t i = 0; i < GTAVI_ACTORS_MAX; ++i) {
    if (m->actors[i].state != GTAVI_ACTOR_FREE && m->actors[i].id == id) {
      return (int)i;
    }
  }
  return -1;
}

_Static_assert(GTAVI_GUARD_FROM < GTAVI_GUARD_TO &&
                   GTAVI_GUARD_BYTES <= sizeof(((gtavi_worker_mem*)0)->ped_guard.saved),
               "ped_guard.saved holds the guarded state");

// n bytes of the worker's memory to the saved ones, or back; returns where the next ones go.
static uint8_t* gtavi_guard_copy_part(gtavi_worker_mem* m, uint8_t* bytes, uint32_t at, uint32_t n,
                                      int back) {
  volatile uint8_t* const mem = (volatile uint8_t*)m + at;  // volatile: no library copy in the blob
  for (uint32_t i = 0; i < n; ++i, ++bytes) {
    if (back) {
      mem[i] = *bytes;
    } else {
      *bytes = mem[i];
    }
  }
  return bytes;
}

// The guarded state to the saved bytes, or back.
static void gtavi_guard_copy(gtavi_worker_mem* m, uint32_t s, int back) {
  const uint32_t slot = (uint32_t)((const uint8_t*)&m->actors[s] - (const uint8_t*)m);
  uint8_t* const rest =
      gtavi_guard_copy_part(m, m->ped_guard.saved, slot, (uint32_t)sizeof(m->actors[s]), back);
  (void)gtavi_guard_copy_part(m, rest, GTAVI_GUARD_FROM, GTAVI_GUARD_TO - GTAVI_GUARD_FROM, back);
}

// Not inlined: gcc copies the branch for "no slot" into callers that always have one, and then
// warns about a slot that does not exist.
GTAVI_SHARED __attribute__((noinline)) int gtavi_guard_open(gtavi_worker_mem* m, int s) {
  if (s < 0 || m->ped_guard.on) {
    return -1;
  }
  gtavi_guard_copy(m, (uint32_t)s, 0);
  m->ped_guard.h[0] = m->actors[s].h[0];
  m->ped_guard.h[1] = m->actors[s].h[1];
  m->ped_guard.ptr = m->actors[s].ptr;
  m->ped_guard.refused = 0;
  m->ped_guard.on = 1;
  return s;
}

GTAVI_SHARED int gtavi_guard_close(gtavi_worker_mem* m, int scope) {
  if (scope < 0) {
    return 0;
  }
  m->ped_guard.on = 0;
  if (m->ped_guard.refused) {
    gtavi_guard_copy(m, (uint32_t)scope, 1);
  }
  return m->ped_guard.refused;
}

GTAVI_SHARED int gtavi_ac_slot_of(const gtavi_worker_mem* m, const uint64_t h[2]) {
  for (uint32_t i = 0; i < GTAVI_ACTORS_MAX; ++i) {
    if (m->actors[i].state != GTAVI_ACTOR_FREE && gtavi_same_veh(m->actors[i].h, h)) {
      return (int)i;
    }
  }
  return -1;
}

GTAVI_SHARED int gtavi_ac_used(const gtavi_worker_mem* m) {
  int n = 0;
  for (uint32_t i = 0; i < GTAVI_ACTORS_MAX; ++i) {
    n += m->actors[i].state != GTAVI_ACTOR_FREE;
  }
  return n;
}

_Static_assert(sizeof(((gtavi_worker_mem*)0)->ac_departs) /
                       sizeof(((gtavi_worker_mem*)0)->ac_departs[0]) ==
                   GTAVI_ACTOR_DEPARTS,
               "ac_departs holds GTAVI_ACTOR_DEPARTS records");

// Actor cleanup runs before Play As can confirm a late transfer. While a take is known, defer
// release on a matching player pointer, also when the identity sample omits the handle, until
// retirement stops waiting. Not once somebody else was read there: they are gone.
GTAVI_SHARED int gtavi_ac_play_as(const gtavi_worker_mem* m) {
  const int replaced =
      m->pa_read == GTAVI_PA_READ_SOMEONE && m->pa_seen_ptr == m->played_identity.observed.ped;
  return gtavi_pa_held(m) ||
         (m->pa_route != GTAVI_PA_ROUTE_NONE && m->pa_t_ptr &&
          m->played_identity.observed.ped == m->pa_t_ptr && !replaced &&
          !(m->release_all && m->tick_count - m->release_start_tick >= GTAVI_ALL_OFF_SETTLE_TICKS));
}

// The actors were recruited by another character: another model, or another player ped handle (a
// handle that cannot be read now is not a change; `player` is the current one).

// During Play As the actors belong to the original character P, whoever the player is now: the
// transfer is not a character change for them (spawning.h GTAVI_PA_BLOCK_MASK).
GTAVI_SHARED int gtavi_ac_identity_changed(const gtavi_worker_mem* m, const uint64_t player[2]) {
  const int pa = gtavi_ac_play_as(m) && (m->pa_p[0] || m->pa_p[1]);
  const uint64_t* who = pa ? m->pa_p : player;
  const uint64_t model = pa ? m->pa_p_model : m->player_model;
  return (model && m->ac_player_model && model != m->ac_player_model) ||
         ((m->ac_player_h[0] || m->ac_player_h[1]) &&
          (who[0] != m->ac_player_h[0] || who[1] != m->ac_player_h[1]));
}

// Actor slot i is the Play As subject: no upkeep, no release while that holds.
GTAVI_SHARED int gtavi_ac_played(const gtavi_worker_mem* m, uint32_t i) {
  return m->actors[i].state != GTAVI_ACTOR_FREE && gtavi_ac_play_as(m) &&
         gtavi_same_veh(m->actors[i].h, m->pa_t);
}

// Actors that are not played (a release of everyone leaves the played one for later).
GTAVI_SHARED int gtavi_ac_used_unplayed(const gtavi_worker_mem* m) {
  int n = 0;
  for (uint32_t i = 0; i < GTAVI_ACTORS_MAX; ++i) {
    n += m->actors[i].state != GTAVI_ACTOR_FREE && !gtavi_ac_played(m, i);
  }
  return n;
}

// The record of somebody the menu took or made and has not seen go. keep_unresolved = 0: only while
// it waits. Otherwise until they are seen gone or no longer ours: every Turn Off All, Restore All
// and unloading until then counts them.
GTAVI_SHARED int gtavi_ac_depart_owed(const gtavi_worker_mem* m, uint32_t i, int keep_unresolved) {
  if (m->ac_departs[i].outcome == GTAVI_DEPART_UNCLAIMED) {
    return keep_unresolved && m->ac_departs[i].spawned;  // ours, not removed: still watched
  }
  return m->ac_departs[i].outcome == GTAVI_DEPART_PENDING ||
         (keep_unresolved && m->ac_departs[i].outcome == GTAVI_DEPART_UNRESOLVED &&
          m->ac_departs[i].p_release_pending != GTAVI_AC_WAIT_REL_OVER);
}

// Still looked at: owed, or over and not yet gone.
GTAVI_SHARED int gtavi_ac_depart_watched(const gtavi_worker_mem* m, uint32_t i) {
  return gtavi_ac_depart_owed(m, i, 1) ||
         (m->ac_departs[i].outcome == GTAVI_DEPART_UNRESOLVED &&
          m->ac_departs[i].p_release_pending == GTAVI_AC_WAIT_REL_OVER);
}

// How many departures are pending, or (watched) still looked at.
GTAVI_SHARED int gtavi_ac_depart_count(const gtavi_worker_mem* m, int watched) {
  int n = 0;
  for (uint32_t i = 0; i < GTAVI_ACTOR_DEPARTS; ++i) {
    n += watched ? gtavi_ac_depart_watched(m, i) : gtavi_ac_depart_owed(m, i, 0);
  }
  return n;
}

GTAVI_SHARED int gtavi_ac_p_any_stopping(const gtavi_worker_mem* m) {
  for (uint32_t i = 0; i < GTAVI_ACTOR_FOLLOW_STOPS; ++i) {
    if (m->ac_follow_stops[i].active) {
      return 1;
    }
  }
  return 0;
}

GTAVI_SHARED int gtavi_ac_retire_release_unconfirmed(const gtavi_worker_mem* m) {
  if (!m->release_all) {
    return 0;
  }
  // A recruit's claim can still be let go; a spawned person's failed delete is only counted.
  for (uint32_t i = 0; i < GTAVI_ACTOR_DEPARTS; ++i) {
    if (m->ac_departs[i].outcome == GTAVI_DEPART_UNRESOLVED &&
        m->ac_departs[i].p_release_pending == GTAVI_AC_WAIT_REL_UNRESOLVED) {
      return 1;
    }
  }
  return 0;
}

// A rider's flag can outlive the last actor, just like a pending departure.
GTAVI_SHARED int gtavi_ac_pending(const gtavi_worker_mem* m) {
  return gtavi_ac_depart_count(m, 0) || gtavi_ac_retire_release_unconfirmed(m) ||
         gtavi_ac_ride_flag_waits(m) || m->ac_p120_held || m->ac_sep_held ||
         gtavi_ac_p_any_stopping(m);
}

// An animal's record is not kept for them: once it is reused they are counted for good
// (gtavi_ac_depart_new).
static int gtavi_ac_depart_kept(const gtavi_worker_mem* m, uint32_t i) {
  return gtavi_ac_depart_owed(m, i, 1) &&
         (m->ac_departs[i].outcome != GTAVI_DEPART_UNRESOLVED || m->ac_departs[i].spawned ||
          m->ac_departs[i].p_release_pending);
}

// A final departure needs no further checks. Its identity may still be the
// only way to observe a task after the actor slot has been reused.
static int gtavi_ac_depart_reserved(const gtavi_worker_mem* m, uint32_t i) {
  const uint32_t id = m->ac_departs[i].id;
  // A deferred member may settle first and be the oldest record when the next member leaves.
  return (m->ac_batch_slots && m->ac_departs[i].batch == m->ac_batch) ||
         gtavi_ac_depart_kept(m, i) ||
         (id && ((m->ch_state && m->ch_actor == id) || (m->atk_state && m->atk_actor == id) ||
                 (m->face_state && m->face_actor == id) || (m->go_state && m->go_actor == id) ||
                 (m->anim_state && m->anim_target == id) || (m->sc_state && m->sc_target == id)));
}

// Room to record the release of every live actor plus one more (a recruit or a spawn about to be
// added): records that can be reused once the departure is no longer owed.
GTAVI_SHARED int gtavi_ac_record_room(const gtavi_worker_mem* m) {
  int free = 0;
  for (uint32_t i = 0; i < GTAVI_ACTOR_DEPARTS; ++i) {
    free += !gtavi_ac_depart_reserved(m, i);
  }
  return free > gtavi_ac_used(m);
}

// A record for a new departure: a free one, else the oldest resolved one, an animal's still owed
// last; -1 if every record is kept (gtavi_ac_record_room reserves room for live actors).
GTAVI_SHARED int gtavi_ac_depart_new(gtavi_worker_mem* m, uint32_t id, uint64_t model, uint32_t why,
                                     uint32_t batch, uint32_t outcome) {
  int at = -1, at_owed = 0;
  for (uint32_t i = 0; i < GTAVI_ACTOR_DEPARTS; ++i) {
    const uint32_t o = m->ac_departs[i].outcome;
    const int owed = gtavi_ac_depart_owed(m, i, 1);
    if (o == GTAVI_DEPART_NONE) {
      at = (int)i;
      break;
    }
    if (!gtavi_ac_depart_reserved(m, i) &&
        (at < 0 || owed < at_owed ||
         (owed == at_owed && m->ac_departs[i].serial < m->ac_departs[at].serial))) {
      at = (int)i;
      at_owed = owed;
    }
  }
  if (at < 0) {
    m->ac_depart_overflow++;
    return -1;
  }
  gtavi_release_keep_depart(m, (unsigned)at);
  if (gtavi_ac_depart_owed(m, (uint32_t)at, 1)) {
    m->release_left_lost |= GTAVI_LEFT_RECRUITED;
  }
  m->ac_departs[at].h[0] = m->ac_departs[at].h[1] = 0;
  m->ac_departs[at].ptr = 0;
  m->ac_departs[at].model = model;
  m->ac_departs[at].serial = ++m->ac_depart_serial;
  m->ac_departs[at].id = id;
  m->ac_departs[at].outcome = outcome;
  m->ac_departs[at].why = why;
  m->ac_departs[at].batch = batch;
  m->ac_departs[at].tick = m->tick_count;
  m->ac_departs[at].spawned = 0;
  m->ac_departs[at].checks = 0;
  m->ac_departs[at].p_cleanup_missed = 0;
  m->ac_departs[at].p_release_pending = 0;
  m->ac_departs[at].sent = 0;
  m->ac_departs[at].in_release = 0;
  return at;
}

GTAVI_SHARED void gtavi_ac_disarm_effects(gtavi_worker_mem* m, uint32_t s) {
  m->actors[s].arm_wait = 0;
  if (m->actors[s].protected_on) {
    m->actors[s].protected_on = GTAVI_AC_EFFECT_OWED;
  }
  if (m->actors[s].bodyguard) {
    m->actors[s].bodyguard = GTAVI_AC_EFFECT_OWED;
  }
}

static uint32_t gtavi_ac_list_state(const gtavi_worker_mem* m, uint32_t s) {
  const uint32_t state = gtavi_ac_order_state(m, s);
  if (gtavi_actor_settled(state) && m->actors[s].boarding && !m->actors[s].at_wheel)
    return GTAVI_ACTOR_BOARDING;
  if (state == GTAVI_ACTOR_IDLE && m->actors[s].leaving) return GTAVI_ACTOR_WHEEL_LEAVING;
  if (state != GTAVI_ACTOR_HOLDING && state != GTAVI_ACTOR_STOPPED) {
    return state;  // includes Stop and uncertain orders, even if the task still reads active
  }
  if (m->go_actor == m->actors[s].id && m->go_state != GTAVI_GO_S_IDLE) {
    if (m->go_state == GTAVI_GO_S_UNRESOLVED) return GTAVI_ACTOR_STOP_INCOMPLETE;
    if (state == GTAVI_ACTOR_STOPPED) return GTAVI_ACTOR_STOPPING;
    if (m->go_state == GTAVI_GO_S_STARTING) return GTAVI_ACTOR_GO_STARTING;
    if (m->go_state == GTAVI_GO_S_WALKING) return GTAVI_ACTOR_WALKING;
    return GTAVI_ACTOR_STOPPING;
  }
  if (state == GTAVI_ACTOR_STOPPED) return state;
  if (m->actors[s].strolling) return GTAVI_ACTOR_STROLLING;  // stroll_wait already projects Starting
  if (m->actors[s].leaving) return GTAVI_ACTOR_WHEEL_LEAVING;
  if (m->actors[s].at_wheel) {
    if (m->actors[s].boarding) return GTAVI_ACTOR_WHEEL_ENTERING;
    return m->actors[s].board_seat == GTAVI_AC_DRIVER_MISSED ? GTAVI_ACTOR_WHEEL_MISSED
                                                             : GTAVI_ACTOR_AT_WHEEL;
  }
  return state;
}

GTAVI_SHARED uint16_t gtavi_ac_regroup_prompt(const gtavi_worker_mem* m, uint32_t id) {
  if (!m->ac_rg_ready || id != m->ac_rg_recruit_id) return GTAVI_ACTOR_R_NONE;
  return m->ac_rg_wait ? GTAVI_ACTOR_R_RG_WANTED : GTAVI_ACTOR_R_RG_CHECKING;
}

int gtavi_actor_list(const void* user, gtavi_actor_info* out, int max) {
  const gtavi_worker_mem* m = (const gtavi_worker_mem*)user;
  if (!m || !out) {
    return 0;
  }
  // Recruit order: by id (ids grow), whichever slot holds them.
  int n = 0;
  uint32_t last = 0;
  for (;;) {
    int best = -1;
    for (uint32_t i = 0; i < GTAVI_ACTORS_MAX; ++i) {
      const uint32_t id = m->actors[i].id;
      if (m->actors[i].state != GTAVI_ACTOR_FREE && !m->actors[i].p_rel_defer && id > last &&
          (best < 0 || id < m->actors[best].id)) {
        best = (int)i;
      }
    }
    if (best < 0 || n >= max) {
      return n;
    }
    out[n].id = m->actors[best].id;
    out[n].state = gtavi_ac_list_state(m, (uint32_t)best);
    out[n].model = m->actors[best].model;
    out[n].distance = m->ac_placement_pending[best] ? -1.0f : m->actors[best].distance;
    out[n].recruited_tick = m->actors[best].recruited_tick;
    out[n].spawned = m->actors[best].spawned;
    out[n].protected_on = m->actors[best].protected_on == GTAVI_AC_EFFECT_ON;
    out[n].bodyguard = m->actors[best].bodyguard == GTAVI_AC_EFFECT_ON;
    out[n].armed = m->actors[best].armed;
    out[n].played = (uint32_t)gtavi_ac_played(m, (uint32_t)best);
    out[n].at_wheel = m->actors[best].at_wheel;
    out[n].ride_state = m->ch_actor == out[n].id ? m->ch_state : GTAVI_CH_S_IDLE;
    out[n].far = !m->ac_placement_pending[best] && m->actors[best].far;
    out[n].keep_up = m->ac_keep_up && !m->actors[best].passive && m->actors[best].lead_ptr;
    out[n].animal = m->actors[best].animal;
    // Direct Follow can succeed without a group and skips the ordinary membership-loss check.
    out[n].group_member = !m->ac_p_follow_on && (out[n].state == GTAVI_ACTOR_FOLLOWING ||
        (out[n].state == GTAVI_ACTOR_BOARDING && m->actors[best].state == GTAVI_ACTOR_FOLLOWING));
    out[n].resume_follow = out[n].group_member && m->actors[best].passive &&
                           (out[n].spawned || !m->actors[best].claim_ended);
    out[n].regroup_prompt = GTAVI_ACTOR_R_NONE;
    if (out[n].state == GTAVI_ACTOR_JOINING) {
      out[n].regroup_prompt = gtavi_ac_regroup_prompt(m, out[n].id);
    } else if (m->actors[best].leader_replaced &&
               (out[n].state == GTAVI_ACTOR_FOLLOWING || out[n].state == GTAVI_ACTOR_STRAYED)) {
      out[n].regroup_prompt = GTAVI_ACTOR_R_LEADER_REPLACED;
    }
    last = m->actors[best].id;
    ++n;
  }
}

int gtavi_actor_handle(const void* user, uint32_t id, uint64_t h[2]) {
  const gtavi_worker_mem* m = (const gtavi_worker_mem*)user;
  const int s = m ? gtavi_ac_slot(m, id) : -1;
  if (s < 0) {
    return 0;
  }
  h[0] = m->actors[s].h[0];
  h[1] = m->actors[s].h[1];
  return 1;
}

static void gtavi_ac_depart_info(const gtavi_worker_mem* m, uint32_t i,
                                 gtavi_actor_depart_info* out) {
  out->serial = m->ac_departs[i].serial;
  out->id = m->ac_departs[i].id;
  out->outcome = m->ac_departs[i].outcome;
  out->why = m->ac_departs[i].why;
  out->spawned = m->ac_departs[i].spawned;
  out->sent = m->ac_departs[i].sent;
  out->tick = m->ac_departs[i].tick;
  out->model = m->ac_departs[i].model;
}

int gtavi_actor_departures(const void* user, gtavi_actor_depart_info* out, int max) {
  const gtavi_worker_mem* m = (const gtavi_worker_mem*)user;
  if (!m || !out) {
    return 0;
  }
  int n = 0;
  uint32_t below = 0xffffffffu;  // newest first: serials strictly decreasing
  while (n < max) {
    int best = -1;
    for (uint32_t i = 0; i < GTAVI_ACTOR_DEPARTS; ++i) {
      const uint32_t sr = m->ac_departs[i].serial;
      if (m->ac_departs[i].outcome != GTAVI_DEPART_NONE && sr < below &&
          (best < 0 || sr > m->ac_departs[best].serial)) {
        best = (int)i;
      }
    }
    if (best < 0) {
      break;
    }
    gtavi_ac_depart_info(m, (uint32_t)best, &out[n++]);
    below = m->ac_departs[best].serial;
  }
  return n;
}

int gtavi_actor_departure_of(const void* user, uint32_t id, gtavi_actor_depart_info* out) {
  const gtavi_worker_mem* m = (const gtavi_worker_mem*)user;
  int best = -1;
  for (uint32_t i = 0; m && id && i < GTAVI_ACTOR_DEPARTS; ++i) {
    if (m->ac_departs[i].outcome != GTAVI_DEPART_NONE && m->ac_departs[i].id == id &&
        (best < 0 || m->ac_departs[i].serial > m->ac_departs[best].serial)) {
      best = (int)i;
    }
  }
  if (best < 0) {
    return 0;
  }
  gtavi_ac_depart_info(m, (uint32_t)best, out);
  return 1;
}

const char* gtavi_actor_disposable_reason(void* user, uint32_t id) {
  gtavi_worker_mem* m = (gtavi_worker_mem*)user;
  const int s = m ? gtavi_ac_slot(m, id) : -1;
  if (s < 0) {
    return "They are no longer with you";
  }
  (void)s;
  return 0;  // any person of yours may take them (gtavi_actor_borrowed_note)
}

const char* gtavi_actor_borrowed_note(void* user, uint32_t id) {
  gtavi_worker_mem* m = (gtavi_worker_mem*)user;
  const int s = m ? gtavi_ac_slot(m, id) : -1;
  return (s < 0 || m->actors[s].spawned)
             ? 0
             : "When they leave, their own weapons are not given back and some fighting habits "
               "stay.";
}

GTAVI_SHARED const char* gtavi_actor_recruit_unavailable_core(void* user, int check_join_pause) {
  gtavi_worker_mem* m = (gtavi_worker_mem*)user;
  if (!m || !gtavi_ac_natives(m)) {
    return "Not in this build";
  }
  if (m->ac_req != GTAVI_ACTOR_REQ_NONE) {
    return "Another People request is under way";
  }
  if (gtavi_pa_held(m)) {
    return "Not while playing as someone";  // a new actor would join the subject's group
  }
  if (gtavi_ac_used(m) >= (int)GTAVI_ACTORS_MAX) {
    return "Dismiss someone first (4 at most)";
  }
  if (!gtavi_ac_record_room(m)) {
    return "Still checking that someone left";
  }
  if (m->psp_state != GTAVI_PSP_IDLE) {
    return "A spawn is under way";  // it holds the last record it may need
  }
  uint64_t h[2];
  if (!gtavi_player_handle(m, h)) {
    return "Waiting for your character";
  }
  if (check_join_pause && gtavi_ac_join_paused(m)) {
    return "Joins keep failing; try again soon";
  }
  return 0;
}

const char* gtavi_actor_recruit_unavailable(void* user) {
  return gtavi_actor_recruit_unavailable_core(user, 1);
}

const char* gtavi_actor_order_unavailable(void* user) {
  const gtavi_worker_mem* m = user;
  if (!m || !gtavi_ac_natives(m)) {
    return "Not in this build";
  }
  return m->release_all || m->ac_req != GTAVI_ACTOR_REQ_NONE
             ? "Another People request is under way"
             : 0;
}

GTAVI_SHARED GTAVI_OUTLINE int gtavi_ac_post(gtavi_worker_mem* m, int32_t req, uint32_t id,
                                             int32_t src) {
  if (gtavi_actor_order_unavailable(m)) {
    return 0;
  }
  m->ac_req = req;
  m->ac_req_id = id;
  m->ac_reply = GTAVI_ACTOR_R_NONE;
  m->ac_req_src = src;
  if (req == GTAVI_ACTOR_REQ_RECRUIT) {
    m->ac_recruit_source = (uint8_t)src;
    m->ac_recruit_join_id = 0;
    m->ac_recruit_reply = GTAVI_ACTOR_R_NONE;
  }
  return 1;
}

int gtavi_actor_recruit(void* user, int source) {
  gtavi_worker_mem* m = (gtavi_worker_mem*)user;
  if (!m || gtavi_actor_recruit_unavailable(m) ||
      (source != GTAVI_ACTOR_SRC_NEAREST && source != GTAVI_ACTOR_SRC_AIMED)) {
    return 0;
  }
  return gtavi_ac_post(m, GTAVI_ACTOR_REQ_RECRUIT, 0, source);
}

int gtavi_actor_hold(void* user, uint32_t id) {
  gtavi_worker_mem* m = (gtavi_worker_mem*)user;
  return m && gtavi_ac_slot(m, id) >= 0 && gtavi_ac_post(m, GTAVI_ACTOR_REQ_HOLD, id, 0);
}

int gtavi_actor_follow(void* user, uint32_t id) {
  gtavi_worker_mem* m = (gtavi_worker_mem*)user;
  return m && gtavi_ac_slot(m, id) >= 0 && gtavi_ac_post(m, GTAVI_ACTOR_REQ_FOLLOW, id, 0);
}

int gtavi_actor_retry_follow(void* user, uint32_t id, int resume) {
  gtavi_worker_mem* m = (gtavi_worker_mem*)user;
  return m && gtavi_ac_slot(m, id) >= 0 &&
         gtavi_ac_post(m, GTAVI_ACTOR_REQ_FOLLOW, id, resume ? AC_FOLLOW_RESUME : AC_FOLLOW_REJOIN);
}

const char* gtavi_actor_stroll_unavailable(void* user, uint32_t id) {
  gtavi_worker_mem* m = (gtavi_worker_mem*)user;
  if (!m || !GTAVI_NAT(m, TASK_WANDER_STANDARD) || !GTAVI_NAT(m, REMOVE_PED_FROM_GROUP) ||
      !gtavi_ac_natives(m)) {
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
  if (m->actors[s].boarding) {
    return "Wait for them to get in";
  }
  if (m->actors[s].at_wheel) {
    return "They are at the wheel";
  }
  if (m->actors[s].going) {
    return m->actors[s].spawned ? "Use Hold Position to stop them first" : "Wait until they get there";
  }
  if (gtavi_ch_driving_slot(m, (uint32_t)s)) {
    return "They are driving you";
  }
  if (gtavi_atk_busy(m, id)) {
    return "Call off their attack first";
  }
  return 0;
}

int gtavi_actor_stroll(void* user, uint32_t id) {
  gtavi_worker_mem* m = (gtavi_worker_mem*)user;
  return m && !gtavi_actor_stroll_unavailable(m, id) &&
         gtavi_ac_post(m, GTAVI_ACTOR_REQ_STROLL, id, 0);
}

uint32_t gtavi_actor_strolling(void* user, uint32_t id) {
  const gtavi_worker_mem* m = (const gtavi_worker_mem*)user;
  const int s = m ? gtavi_ac_slot(m, id) : -1;
  return s >= 0 && m->actors[s].strolling && !m->actors[s].stroll_wait &&
         m->actors[s].state == GTAVI_ACTOR_HOLDING;  // read active, not only sent
}

int gtavi_actor_dismiss(void* user, uint32_t id) {
  gtavi_worker_mem* m = (gtavi_worker_mem*)user;
  return m && gtavi_ac_slot(m, id) >= 0 && gtavi_ac_post(m, GTAVI_ACTOR_REQ_DISMISS, id, 0);
}

GTAVI_SHARED int gtavi_bg_natives(const gtavi_worker_mem* m) {
  return GTAVI_NAT(m, SET_BLOCKING_OF_NON_TEMPORARY_EVENTS) && GTAVI_NAT(m, SET_PED_KEEP_TASK) &&
         GTAVI_NAT(m, SET_PED_COMBAT_ATTRIBUTES) && GTAVI_NAT(m, SET_PED_FLEE_ATTRIBUTES) &&
         GTAVI_NAT(m, SET_PED_COMBAT_MOVEMENT) && GTAVI_NAT(m, GET_PED_COMBAT_MOVEMENT) &&
         GTAVI_NAT(m, SET_PED_COMBAT_ABILITY) && GTAVI_NAT(m, SET_PED_ACCURACY) &&
         GTAVI_NAT(m, GET_PED_ACCURACY) && GTAVI_NAT(m, SET_PED_COMBAT_RANGE) &&
         GTAVI_NAT(m, GET_PED_COMBAT_RANGE) && GTAVI_NAT(m, SET_PED_RELATIONSHIP_GROUP_HASH) &&
         GTAVI_NAT(m, GET_PED_RELATIONSHIP_GROUP_HASH) &&
         GTAVI_NAT(m, REGISTER_HATED_TARGETS_AROUND_PED) &&
         GTAVI_NAT(m, TASK_COMBAT_HATED_TARGETS) && GTAVI_NAT(m, IS_PED_IN_COMBAT) &&
         GTAVI_NAT(m, SET_ENTITY_CAN_BE_DAMAGED_BY_RELATIONSHIP_GROUP) &&
         GTAVI_NAT(m, GET_PLAYER_WANTED_LEVEL);
}

int gtavi_actor_bodyguard(void* user, uint32_t id, int on) {
  gtavi_worker_mem* m = (gtavi_worker_mem*)user;
  // Turning it off is always accepted (the restore); on for anyone in the table.
  return m && gtavi_bg_natives(m) && gtavi_ac_slot(m, id) >= 0 &&
         (!on || !gtavi_actor_disposable_reason(m, id)) &&
         gtavi_ac_post(m, on ? GTAVI_ACTOR_REQ_BODYGUARD_ON : GTAVI_ACTOR_REQ_BODYGUARD_OFF, id, 0);
}

// The request's source carries the loadout (0 = the mission pistol).
static int gtavi_ac_arm_post(gtavi_worker_mem* m, uint32_t id, uint32_t loadout) {
  return m && GTAVI_NAT(m, GIVE_WEAPON_COLLECTION) && GTAVI_NAT(m, GET_BEST_PED_WEAPON) &&
         GTAVI_NAT(m, SET_CURRENT_PED_WEAPON) && gtavi_ac_slot(m, id) >= 0 &&
         !gtavi_actor_disposable_reason(m, id) &&
         gtavi_ac_post(m, GTAVI_ACTOR_REQ_ARM, id, (int32_t)loadout);
}

int gtavi_actor_arm(void* user, uint32_t id) {
  return gtavi_ac_arm_post((gtavi_worker_mem*)user, id, 0);
}

int gtavi_actor_arm_with(void* user, uint32_t id, uint32_t loadout) {
  return loadout && gtavi_loadout_probe(loadout) &&
         gtavi_ac_arm_post((gtavi_worker_mem*)user, id, loadout);
}

int gtavi_actor_protect(void* user, uint32_t id, int on) {
  gtavi_worker_mem* m = (gtavi_worker_mem*)user;
  return m && GTAVI_NAT(m, SET_ENTITY_INVINCIBLE) && gtavi_ac_slot(m, id) >= 0 &&
         gtavi_ac_post(m, on ? GTAVI_ACTOR_REQ_PROTECT : GTAVI_ACTOR_REQ_UNPROTECT, id, 0);
}

int gtavi_actor_heal(void* user, uint32_t id) {
  gtavi_worker_mem* m = (gtavi_worker_mem*)user;
  return m && GTAVI_NAT(m, SET_ENTITY_HEALTH) && GTAVI_NAT(m, GET_ENTITY_HEALTH) &&
         GTAVI_NAT(m, GET_PED_MAX_HEALTH) && gtavi_ac_slot(m, id) >= 0 &&
         gtavi_ac_post(m, GTAVI_ACTOR_REQ_HEAL, id, 0);
}

// Heal for a follower: the player's heal call on their handle, judged by reading the health back
// in the same tick. A downed follower is left alone (never revived).
GTAVI_SHARED int32_t gtavi_ac_heal(gtavi_worker_mem* m, uint32_t s) {
  const uint64_t* h = m->actors[s].h;
  const int32_t hp = gtavi_ret_i32(GTAVI_ECALL0(m, GET_ENTITY_HEALTH, h, GTAVI_PLAIN));
  const int32_t max = gtavi_ret_i32(GTAVI_ECALL0(m, GET_PED_MAX_HEALTH, h, GTAVI_PLAIN));
  if (hp <= 0) {
    return GTAVI_ACTOR_R_DEAD;
  }
  if (max > 0 && hp >= max) {
    return GTAVI_ACTOR_R_HEALTH_FULL;
  }
  if (max <= 0) {
    return GTAVI_ACTOR_R_HEAL_UNSEEN;
  }
  gtavi_health_set(m, (int)s, max);
  m->ac_heals++;
  const int32_t now = gtavi_ret_i32(GTAVI_ECALL0(m, GET_ENTITY_HEALTH, h, GTAVI_PLAIN));
  return now >= max ? GTAVI_ACTOR_R_HEALED : GTAVI_ACTOR_R_HEAL_UNSEEN;
}

int gtavi_actor_bring(void* user, uint32_t id) {
  gtavi_worker_mem* m = (gtavi_worker_mem*)user;
  return m && GTAVI_NAT(m, SET_ENTITY_COORDS) && GTAVI_NAT(m, GET_ENTITY_FORWARD_VECTOR) &&
         gtavi_ac_slot(m, id) >= 0 && gtavi_ac_post(m, GTAVI_ACTOR_REQ_BRING, id, 0);
}

// The give's wait reads the actor on this tick.
static int gtavi_ac_arm_due(const gtavi_worker_mem* m, uint32_t i) {
  return m->actors[i].arm_wait && (m->actors[i].arm_wait - 1u) % 5u == 0;
}

// The result of giving a weapon, read on the person every few ticks for GTAVI_ACTOR_ARM_WAIT_TICKS.
// A Give Weapons kit reads ARMED only once its probe weapon is on them, since a weapon they already
// had proves nothing; a kit never seen is KIT_MISSING. Give Pistol's loadout has no probe: any best
// weapon reads ARMED, and nothing seen is ARM_UNCONFIRMED, never a refusal. When ARMED the best
// weapon is put in their hands, except while you play as them; then the next reads ask again.
GTAVI_SHARED void gtavi_ac_arm_step(gtavi_worker_mem* m, uint32_t i) {
  if (!m->actors[i].arm_wait) {
    return;
  }
  const int due = gtavi_ac_arm_due(m, i);
  const uint32_t left = --m->actors[i].arm_wait;
  if (!due) {
    return;
  }
  const uint64_t* h = m->actors[i].h;
  const uint32_t id = m->actors[i].id;
  const uint32_t spec = m->actors[i].arm_spec;
  const int can_read = GTAVI_NAT(m, HAS_PED_GOT_WEAPON) != 0;
  const int kit_on = spec && can_read && gtavi_has_spec(m, h, spec);
  const uint64_t w =
      (!spec || kit_on) ? GTAVI_ECALL2(m, GET_BEST_PED_WEAPON, h, GTAVI_PLAIN, 0, 1) : 0;
  uint64_t* a = m->world_call.args;  // SET_CURRENT_PED_WEAPON(ped, w, 0, 0, 0, 0, 4): stock
  a[2] = (uint32_t)w;
  a[3] = a[4] = a[5] = a[6] = 0;
  a[7] = 4;
  if ((uint32_t)w ? gtavi_send(m, (int)i, GTAVI_N_SET_CURRENT_PED_WEAPON, 8, GTAVI_PLAIN)
                  : kit_on) {
    m->actors[i].arm_wait = 0;
    gtavi_ac_report(m, GTAVI_ACTOR_R_ARMED, id);
  } else if (!left) {
    gtavi_ac_report(
        m, spec && can_read && !kit_on ? GTAVI_ACTOR_R_KIT_MISSING : GTAVI_ACTOR_R_ARM_UNCONFIRMED,
        id);
  }
}
