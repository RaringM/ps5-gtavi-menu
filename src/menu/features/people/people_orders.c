// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) RaringM
// Orders to everyone, release batches and the words for each result.
#include "menu/core/worker_internal.h"
#include "menu/features/people/people.h"
#include "menu/features/spawning/spawning.h"

// A release-everyone batch is everyone in its slots when it was asked for, so who is gone before
// their turn still counts. Open until every release has been tried.
enum { GTAVI_AC_BATCH_OPEN = 0x80 };

GTAVI_SHARED void gtavi_ac_batch_add(gtavi_worker_mem* m, uint32_t s) {
  if (!m->ac_batch_slots) {
    m->ac_batch++;
  }
  m->ac_batch_slots |= (uint8_t)(GTAVI_AC_BATCH_OPEN | 1u << s);
}

GTAVI_SHARED uint32_t gtavi_ac_batch_of(const gtavi_worker_mem* m, uint32_t s) {
  return m->ac_batch_slots & (1u << s) ? m->ac_batch : 0u;
}

GTAVI_SHARED int gtavi_ac_removal_queued(const gtavi_worker_mem* m) {
  for (uint32_t i = 0; i < GTAVI_ACTORS_MAX; ++i) {
    if (m->actors[i].state != GTAVI_ACTOR_FREE && m->actors[i].spawned &&
        (gtavi_ac_batch_of(m, i) ||
         (m->ac_req == GTAVI_ACTOR_REQ_DISMISS && m->ac_req_id == m->actors[i].id))) {
      return 1;
    }
  }
  return 0;
}

// The slot of the person a take can still switch to, or -1.
GTAVI_SHARED int gtavi_ac_awaited(const gtavi_worker_mem* m) {
  return gtavi_pa_late(m) ? gtavi_ac_slot_of(m, m->pa_t) : -1;
}

// That slot when the menu made them: a release deletes such a person, and the game could then
// switch to somebody who no longer exists.
GTAVI_SHARED int gtavi_ac_awaited_spawn(const gtavi_worker_mem* m) {
  const int s = gtavi_ac_awaited(m);
  return s >= 0 && m->actors[s].spawned ? s : -1;
}

// Whom a release of these classes takes: not the played person, or one who may be the next moment,
// unless already leaving. The one whose own dismissal it took the place of goes with any classes.
GTAVI_SHARED int gtavi_ac_release_takes(const gtavi_worker_mem* m, uint32_t s, uint32_t classes) {
  return m->actors[s].state != GTAVI_ACTOR_FREE &&
         (m->actors[s].p_rel_defer ||
          !(gtavi_ac_played(m, s) || (int)s == gtavi_ac_awaited_spawn(m))) &&
         ((classes & (m->actors[s].spawned ? GTAVI_RELEASE_REMOVE : GTAVI_RELEASE_STOP)) ||
          (m->ac_req == GTAVI_ACTOR_REQ_DISMISS_ALL && m->ac_req_id == m->actors[s].id));
}

GTAVI_SHARED void gtavi_ac_batch_begin(gtavi_worker_mem* m, uint32_t classes) {
  for (uint32_t i = 0; i < GTAVI_ACTORS_MAX; ++i) {
    if (gtavi_ac_release_takes(m, i, classes)) {
      gtavi_ac_batch_add(m, i);
      // The retry can vacate this slot before the batch is serviced.
      if (m->actors[i].p_rel_defer) {
        const int d = gtavi_ac_find_deferred_depart(m, m->actors[i].id);
        if (d >= 0) m->ac_departs[d].batch = m->ac_batch;
      }
    }
  }
}

GTAVI_SHARED void gtavi_actor_queue_dismiss(gtavi_worker_mem* m, uint32_t classes) {
  if (m->ac_req == GTAVI_ACTOR_REQ_DISMISS_ALL) {
    m->ac_req_src |= (int32_t)classes;
  } else {
    if (m->ac_req != GTAVI_ACTOR_REQ_DISMISS) m->ac_req_id = 0;
    m->ac_req = GTAVI_ACTOR_REQ_DISMISS_ALL;
    m->ac_reply = GTAVI_ACTOR_R_NONE;
    m->ac_req_src = (int32_t)classes;
  }
  gtavi_ac_batch_begin(m, classes);
}

void gtavi_actor_dismiss_all(void* user) {
  gtavi_worker_mem* m = (gtavi_worker_mem*)user;
  if (m && (gtavi_ac_used(m) || (m->ac_group_setup_fn &&
                               (m->ac_req != GTAVI_ACTOR_REQ_NONE || m->ac_rg_wait)))) {
    gtavi_actor_all_cancel(m);
    gtavi_actor_queue_dismiss(m, GTAVI_RELEASE_STOP | GTAVI_RELEASE_REMOVE);
  }
}

// --- Everyone orders (gtavi_actor_all): a one-shot sequencer over the per-actor requests. ---

static int gtavi_ac_all_order(int32_t req) {
  return req == GTAVI_ACTOR_REQ_FOLLOW || req == GTAVI_ACTOR_REQ_HOLD ||
         req == GTAVI_ACTOR_REQ_BOARD || req == GTAVI_ACTOR_REQ_PROTECT ||
         req == GTAVI_ACTOR_REQ_UNPROTECT || req == GTAVI_ACTOR_REQ_BODYGUARD_ON ||
         req == GTAVI_ACTOR_REQ_BODYGUARD_OFF;
}

static void gtavi_ac_all_set(gtavi_worker_mem* m, uint32_t state) {
  m->ac_all_state = state;
  m->ac_all_tick = m->tick_count ? m->tick_count : 1u;
}

int gtavi_actor_all(void* user, int32_t req) {
  gtavi_worker_mem* m = (gtavi_worker_mem*)user;
  if (!m || m->release_all || !gtavi_ac_all_order(req) || !gtavi_ac_natives(m) ||
      m->ac_all_state == GTAVI_AC_ALL_RUNNING || m->ac_req != GTAVI_ACTOR_REQ_NONE) {
    return 0;
  }
  uint32_t n = 0;
  for (uint32_t i = 0; i < GTAVI_ACTORS_MAX; ++i) {
    if (m->actors[i].state != GTAVI_ACTOR_FREE && !gtavi_ac_played(m, i)) {
      m->ac_all_ids[n++] = m->actors[i].id;
    }
  }
  if (!n) {
    return 0;
  }
  m->ac_all_generation = m->played_identity.generation;
  m->ac_all_req = req;
  m->ac_all_total = n;
  m->ac_all_next = 0;
  m->ac_all_wait = 0;
  m->ac_all_accepted = 0;
  m->ac_all_pending = 0;
  m->ac_all_ok = 0;
  m->ac_all_failed = 0;
  m->ac_all_fail_id = 0;
  m->ac_all_fail_r = GTAVI_ACTOR_R_NONE;
  m->ac_all_veh[0] = m->cur_veh[0];  // Get In: bound to the vehicle at the press
  m->ac_all_veh[1] = m->cur_veh[1];
  gtavi_ac_all_set(m, GTAVI_AC_ALL_RUNNING);
  return 1;
}

void gtavi_actor_all_cancel(void* user) {
  gtavi_worker_mem* m = (gtavi_worker_mem*)user;
  if (m && (m->ac_all_state == GTAVI_AC_ALL_RUNNING || m->ac_all_pending)) {
    if (m->ac_all_wait && m->ac_all_req == GTAVI_ACTOR_REQ_HOLD &&
        m->ac_all_answer == GTAVI_ACTOR_R_STOPPING) {
      // The old task still has to stop, but this Hold has not been sent.
      const int s = gtavi_ac_slot(m, m->ac_all_wait);
      if (s >= 0 && m->actors[s].state == GTAVI_ACTOR_STOPPING) {
        // Cancel the unsent Hold without treating the previous task's group as failed cleanup.
        m->actors[s].state = GTAVI_ACTOR_IDLE;
        if (m->ac_req_id == m->ac_all_wait && m->ac_reply == GTAVI_ACTOR_R_STOPPING)
          m->ac_reply = GTAVI_ACTOR_R_NONE;
        if (m->ac_result_id == m->ac_all_wait && m->ac_result == GTAVI_ACTOR_R_STOPPING)
          m->ac_result = GTAVI_ACTOR_R_NONE;
      }
    } else if (m->ac_all_wait) {
      gtavi_ac_all_read(m);
    }
    if (m->ac_all_req == GTAVI_ACTOR_REQ_FOLLOW) {
      m->ac_all_ok = 0;
      for (uint32_t k = 0; k < m->ac_all_total; ++k) {
        m->ac_all_ok += (m->ac_all_accepted >> k) & 1u;
      }
      m->ac_all_pending = 0;
    }
    m->ac_all_wait = 0;
    gtavi_ac_all_set(m, GTAVI_AC_ALL_CANCELLED);
  }
}

static void gtavi_ac_all_fail(gtavi_worker_mem* m, uint32_t id, int32_t r) {
  if (!m->ac_all_failed) {
    m->ac_all_fail_id = id;
    m->ac_all_fail_r = r;
  }
  m->ac_all_failed++;
}

// Leaving a driver's seat can outlast the entire feedback window. Start
// that window when the last answer settles, not when dispatch finishes.
GTAVI_SHARED void gtavi_ac_all_settle(gtavi_worker_mem* m, uint32_t k) {
  m->ac_all_pending &= (uint8_t)~(1u << k);
  if (!m->ac_all_pending && m->ac_all_state == GTAVI_AC_ALL_FINISHED) {
    gtavi_ac_all_set(m, GTAVI_AC_ALL_FINISHED);
  }
}

// Capture this order's check before later movement can change the same person's state.
GTAVI_SHARED void gtavi_ac_all_follow_step(gtavi_worker_mem* m) {
  for (uint32_t k = 0; k < m->ac_all_total; ++k) {
    const uint8_t bit = (uint8_t)(1u << k);
    if (!(m->ac_all_pending & bit)) continue;
    const uint32_t id = m->ac_all_ids[k];
    const int s = gtavi_ac_slot(m, id);
    if (s >= 0 && !m->actors[s].p_rel_defer && !gtavi_ac_played(m, (uint32_t)s)) {
      if (m->actors[s].leaving || m->actors[s].state == GTAVI_ACTOR_JOINING) continue;
      if (m->actors[s].state == GTAVI_ACTOR_FOLLOWING && !m->actors[s].passive) {
        m->ac_all_ok++;
      }
    }
    gtavi_ac_all_settle(m, k);
  }
}

GTAVI_SHARED void gtavi_ac_all_read(gtavi_worker_mem* m) {
  const uint32_t id = m->ac_all_wait;
  m->ac_all_wait = 0;
  const int32_t r = m->ac_all_answer;
  int ok = 0;
  switch (m->ac_all_req) {
    case GTAVI_ACTOR_REQ_FOLLOW: {
      const int s = gtavi_ac_slot(m, id);
      ok = r == GTAVI_ACTOR_R_CALL_LEAVING || r == GTAVI_ACTOR_R_FOLLOWING ||
           (r == GTAVI_ACTOR_R_NONE && s >= 0 && m->actors[s].state == GTAVI_ACTOR_JOINING);
      break;
    }
    case GTAVI_ACTOR_REQ_HOLD:
      ok = r == GTAVI_ACTOR_R_HOLDING;
      break;
    case GTAVI_ACTOR_REQ_BOARD:
      ok = r == GTAVI_ACTOR_R_BOARDING || r == GTAVI_ACTOR_R_BOARDED;
      break;
    case GTAVI_ACTOR_REQ_PROTECT:
      ok = r == GTAVI_ACTOR_R_PROTECTED;
      break;
    case GTAVI_ACTOR_REQ_UNPROTECT:
      ok = r == GTAVI_ACTOR_R_UNPROTECTED;
      break;
    case GTAVI_ACTOR_REQ_BODYGUARD_ON:
      ok = r == GTAVI_ACTOR_R_BODYGUARD_ON;
      break;
    default:
      ok = r == GTAVI_ACTOR_R_BODYGUARD_OFF;
      break;
  }
  if (ok) {
    const uint8_t bit = (uint8_t)(1u << (m->ac_all_next - 1));
    m->ac_all_accepted |= bit;
    if (m->ac_all_req == GTAVI_ACTOR_REQ_FOLLOW && r != GTAVI_ACTOR_R_FOLLOWING) {
      m->ac_all_pending |= bit;
    } else {
      m->ac_all_ok++;
    }
  } else {
    gtavi_ac_all_fail(m, id, r ? r : GTAVI_ACTOR_R_ORDER_UNVERIFIED);
  }
}

// Through the same entry point a single press uses, so every check is that press's own.
static int gtavi_ac_all_post(gtavi_worker_mem* m, uint32_t id) {
  switch (m->ac_all_req) {
    case GTAVI_ACTOR_REQ_FOLLOW:
      return gtavi_actor_follow(m, id);
    case GTAVI_ACTOR_REQ_HOLD:
      return gtavi_actor_hold(m, id);
    case GTAVI_ACTOR_REQ_BOARD:
      return gtavi_actor_board(m, id);
    case GTAVI_ACTOR_REQ_PROTECT:
    case GTAVI_ACTOR_REQ_UNPROTECT:
      return gtavi_actor_protect(m, id, m->ac_all_req == GTAVI_ACTOR_REQ_PROTECT);
    default:
      return gtavi_actor_bodyguard(m, id, m->ac_all_req == GTAVI_ACTOR_REQ_BODYGUARD_ON);
  }
}

// One step per tick, before the request service: read last tick's answer, then ask the next actor
// (re-found by id: one that left is a failure, never whoever now holds the slot).
GTAVI_SHARED void gtavi_ac_all_step(gtavi_worker_mem* m) {
  if (m->ac_all_state != GTAVI_AC_ALL_RUNNING) {
    return;
  }
  if (!m->played_identity.coherent || m->ac_all_generation != m->played_identity.generation) {
    gtavi_actor_all_cancel(m);
    return;
  }
  if (m->ac_all_wait) {
    if (m->ac_all_req == GTAVI_ACTOR_REQ_HOLD) {
      const int s = gtavi_ac_slot(m, m->ac_all_wait);
      if (s >= 0 && m->actors[s].state == GTAVI_ACTOR_STOPPING) {
        return;
      }
    }
    gtavi_ac_all_read(m);
  }
  if (m->ac_req != GTAVI_ACTOR_REQ_NONE) {
    return;  // a single press got in first: wait for the slot
  }
  if (m->ac_all_next >= m->ac_all_total) {
    gtavi_ac_all_set(m, GTAVI_AC_ALL_FINISHED);
    return;
  }
  const uint32_t id = m->ac_all_ids[m->ac_all_next++];
  const int s = gtavi_ac_slot(m, id);
  if (s < 0) {
    gtavi_ac_all_fail(m, id, GTAVI_ACTOR_R_BAD_ID);
    return;
  }
  if (gtavi_ac_played(m, (uint32_t)s)) {
    gtavi_ac_all_fail(m, id, GTAVI_ACTOR_R_PLAYED);
    return;
  }
  // A later individual movement order cannot renew a queued Everyone order.
  if (m->actors[s].claim_ended) {
    gtavi_ac_all_fail(m, id, GTAVI_ACTOR_R_ORDER_UNVERIFIED);
    return;
  }
  if (m->ac_all_req == GTAVI_ACTOR_REQ_BOARD && !gtavi_same_veh(m->cur_veh, m->ac_all_veh)) {
    gtavi_ac_all_fail(m, id, GTAVI_ACTOR_R_VEHICLE_CHANGED);
    return;
  }
  if (!gtavi_ac_all_post(m, id)) {
    gtavi_ac_all_fail(m, id, GTAVI_ACTOR_R_REFUSED);
    return;
  }
  m->ac_all_wait = id;
  m->ac_all_answer = GTAVI_ACTOR_R_NONE;
}

// What the menu says for a GTAVI_ACTOR_R_* result. Its status goes in *status. A result it says
// nothing about gives NULL and the status NONE.
const char* gtavi_actor_result_text(int32_t r, int32_t* status) {
  static const gtavi_people_result k[] = {
      {GTAVI_ACTOR_R_RECRUITED, GTAVI_STATUS_DONE, "Recruited. Follow order sent"},
      {GTAVI_ACTOR_R_NO_ONE, GTAVI_STATUS_FAILED, "Nobody suitable here"},
      {GTAVI_ACTOR_R_NONE_NEAR, GTAVI_STATUS_FAILED, "No one within 10 m"},
      {GTAVI_ACTOR_R_ON_ROSTER, GTAVI_STATUS_FAILED, "One of yours"},
      {GTAVI_ACTOR_R_ONLY_OURS, GTAVI_STATUS_FAILED, "Only your own people are near"},
      {GTAVI_ACTOR_R_ARM_UNCONFIRMED, GTAVI_STATUS_PARTIAL, "Given; not seen on them yet"},
      {GTAVI_ACTOR_R_KIT_MISSING, GTAVI_STATUS_FAILED, "The kit never showed up on them"},
      {GTAVI_ACTOR_R_JOINS_FAILING, GTAVI_STATUS_FAILED, "Joins keep failing; try again soon"},
      {GTAVI_ACTOR_R_REJOIN_FAILED, GTAVI_STATUS_FAILED, "Join unconfirmed"},
      {GTAVI_ACTOR_R_TOO_FAR, GTAVI_STATUS_FAILED, "Too far to rejoin: use Bring to Me"},
      {GTAVI_ACTOR_R_RECRUIT_FAR, GTAVI_STATUS_FAILED, "Too far away: get within 25 m"},
      {GTAVI_ACTOR_R_LEADS_GROUP, GTAVI_STATUS_FAILED, "They lead a group of their own"},
      {GTAVI_ACTOR_R_KEPT_UP, GTAVI_STATUS_DONE, "Catch-up requested"},
      {GTAVI_ACTOR_R_NO_GROUP, GTAVI_STATUS_FAILED, "Group lost: a save load may help"},
      {GTAVI_ACTOR_R_RG_WANTED, GTAVI_STATUS_WAITING,
       "Lose the wanted level to restore your group"},
      {GTAVI_ACTOR_R_RG_NOT_READY, GTAVI_STATUS_WAITING, "Waiting to read your group"},
      {GTAVI_ACTOR_R_RG_NOT_RESTORED, GTAVI_STATUS_FAILED, "Your group was not restored"},
      {GTAVI_ACTOR_R_RG_CHECKING, GTAVI_STATUS_PENDING, "Walk nearby to see if they follow"},
      {GTAVI_ACTOR_R_RG_RELEASING, GTAVI_STATUS_PENDING, "Join canceled. Checking release"},
      {GTAVI_ACTOR_R_RG_RELEASED, GTAVI_STATUS_FAILED, "Join canceled. Released"},
      {GTAVI_ACTOR_R_RG_RELEASE_UNRESOLVED, GTAVI_STATUS_FAILED,
       "Join canceled. Release not confirmed"},
      {GTAVI_ACTOR_R_RIDE_SEATING, GTAVI_STATUS_PENDING, "Getting you in"},
      {GTAVI_ACTOR_R_RIDING, GTAVI_STATUS_DONE, "Riding with them"},
      {GTAVI_ACTOR_R_RIDE_NO_DRIVER, GTAVI_STATUS_FAILED, "They are not at the wheel"},
      {GTAVI_ACTOR_R_RIDE_FAR, GTAVI_STATUS_FAILED, "Walk closer to their car"},
      {GTAVI_ACTOR_R_RIDE_FAILED, GTAVI_STATUS_FAILED, "Could not seat you"},
      {GTAVI_ACTOR_R_RIDE_UNCONFIRMED, GTAVI_STATUS_FAILED, "Not confirmed"},
      {GTAVI_ACTOR_R_STROLLING, GTAVI_STATUS_DONE, "Strolling around"},
      {GTAVI_ACTOR_R_NOT_ON_FOOT, GTAVI_STATUS_FAILED, "Only while they are on foot"},
      {GTAVI_ACTOR_R_STROLL_STARTING, GTAVI_STATUS_PENDING, "Starting to stroll"},
      {GTAVI_ACTOR_R_LET_LEAVING, GTAVI_STATUS_PENDING, "Getting out for you"},
      {GTAVI_ACTOR_R_CALL_LEAVING, GTAVI_STATUS_PENDING, "Asked to leave the wheel"},
      {GTAVI_ACTOR_R_REFUSED, GTAVI_STATUS_FAILED, "Not possible for them right now"},
      {GTAVI_ACTOR_R_HEALED, GTAVI_STATUS_DONE, "Full health"},
      {GTAVI_ACTOR_R_HEALTH_FULL, GTAVI_STATUS_DONE, "Already at full health"},
      {GTAVI_ACTOR_R_HEAL_UNSEEN, GTAVI_STATUS_PARTIAL, "Sent; their health did not read full"},
      {GTAVI_ACTOR_R_SEAT_UNCONFIRMED, GTAVI_STATUS_FAILED, "Not confirmed"},
      {GTAVI_ACTOR_R_STAYED_SEATED, GTAVI_STATUS_FAILED,
       "They did not leave the seat. To retry, use Take the Wheel first."},
      {GTAVI_ACTOR_R_NOT_SEATED, GTAVI_STATUS_FAILED, "They are not in the driver's seat"},
      {GTAVI_ACTOR_R_STROLL_NOT_TAKEN, GTAVI_STATUS_FAILED, "They did not start strolling"},
      {GTAVI_ACTOR_R_NOT_HUMAN, GTAVI_STATUS_FAILED, "The nearest is not a person"},
      {GTAVI_ACTOR_R_PLAYER, GTAVI_STATUS_FAILED, "That is a player"},
      {GTAVI_ACTOR_R_DEAD, GTAVI_STATUS_FAILED, "They are not alive"},
      {GTAVI_ACTOR_R_TAKEN, GTAVI_STATUS_FAILED, "Held by the game for now"},
      {GTAVI_ACTOR_R_FULL, GTAVI_STATUS_FAILED, "Dismiss someone first (4 at most)"},
      {GTAVI_ACTOR_R_NO_POSITION, GTAVI_STATUS_FAILED, "Could not read your position"},
      {GTAVI_ACTOR_R_AREA_UNREAD, GTAVI_STATUS_FAILED, "Could not read the area"},
      {GTAVI_ACTOR_R_UNVERIFIED, GTAVI_STATUS_FAILED, "They would not join (undone)"},
      {GTAVI_ACTOR_R_HOLDING, GTAVI_STATUS_DONE, "Hold order sent"},
      {GTAVI_ACTOR_R_HOLD_REFUSED, GTAVI_STATUS_FAILED,
       "Still in the group. Try Hold Position again."},
      {GTAVI_ACTOR_R_ORDER_UNVERIFIED, GTAVI_STATUS_FAILED,
       "Cannot verify this person. Try again."},
      {GTAVI_ACTOR_R_LEAVE_UNCERTAIN, GTAVI_STATUS_FAILED,
       "Departure not confirmed. Auto-rejoin paused."},
      {GTAVI_ACTOR_R_UPKEEP_RESUMED, GTAVI_STATUS_DONE, "Automatic rejoining resumed"},
      {GTAVI_ACTOR_R_HOLD_FIRST, GTAVI_STATUS_FAILED, "Use Hold Position to stop them first"},
      {GTAVI_ACTOR_R_STOPPING, GTAVI_STATUS_WAITING, "Stopping"},
      {GTAVI_ACTOR_R_STOP_INCOMPLETE, GTAVI_STATUS_FAILED, "Stop incomplete"},
      {GTAVI_ACTOR_R_FOLLOWING, GTAVI_STATUS_DONE, "Follow order sent"},
      {GTAVI_ACTOR_R_DISMISSED, GTAVI_STATUS_DONE, "Dismissed"},
      {GTAVI_ACTOR_R_RELEASE_UNVERIFIED, GTAVI_STATUS_FAILED, "Dismissed, release not confirmed"},
      {GTAVI_ACTOR_R_GONE, GTAVI_STATUS_CANCELLED, "Gone (died or left)"},
      {GTAVI_ACTOR_R_ALL_RELEASED, GTAVI_STATUS_CANCELLED, "Everyone dismissed"},
      {GTAVI_ACTOR_R_SPAWN_STOPPED, GTAVI_STATUS_CANCELLED, "Stopped"},
      {GTAVI_ACTOR_R_RECRUIT_STOPPED, GTAVI_STATUS_CANCELLED, "Stopped"},
      {GTAVI_ACTOR_R_BAD_ID, GTAVI_STATUS_FAILED, "No longer here"},
      {GTAVI_ACTOR_R_SPAWNED, GTAVI_STATUS_DONE, "Spawned. Follow order sent"},
      {GTAVI_ACTOR_R_SPAWNED_HOLDING, GTAVI_STATUS_DONE, "Spawned, holding position"},
      {GTAVI_ACTOR_R_PROTECTED, GTAVI_STATUS_DONE, "Protected"},
      {GTAVI_ACTOR_R_UNPROTECTED, GTAVI_STATUS_DONE, "No longer protected"},
      {GTAVI_ACTOR_R_BROUGHT, GTAVI_STATUS_DONE, "Move requested. Check their position"},
      {GTAVI_ACTOR_R_BODYGUARD_ON, GTAVI_STATUS_DONE, "Guarding you"},
      {GTAVI_ACTOR_R_BODYGUARD_OFF, GTAVI_STATUS_DONE, "No longer guarding"},
      {GTAVI_ACTOR_R_ARMED, GTAVI_STATUS_DONE, "Armed"},
      {GTAVI_ACTOR_R_ARM_REFUSED, GTAVI_STATUS_FAILED, "They could not be armed"},
      {GTAVI_ACTOR_R_NO_COPY_MODEL, GTAVI_STATUS_FAILED, "Could not identify a model to copy"},
      {GTAVI_ACTOR_R_SPAWN_LOAD_REFUSED, GTAVI_STATUS_FAILED, "Could not start loading that model"},
      {GTAVI_ACTOR_R_SPAWN_MODEL, GTAVI_STATUS_FAILED, "That model could not be loaded"},
      {GTAVI_ACTOR_R_SPAWN_REFUSED, GTAVI_STATUS_FAILED, "The game refused to place them here"},
      {GTAVI_ACTOR_R_SPAWN_NOT_FOUND, GTAVI_STATUS_FAILED, "They did not appear"},
      {GTAVI_ACTOR_R_DELETED, GTAVI_STATUS_DONE, "Removed"},
      {GTAVI_ACTOR_R_DELETE_UNVERIFIED, GTAVI_STATUS_FAILED, "Removal not confirmed"},
      {GTAVI_ACTOR_R_STRAYED, GTAVI_STATUS_CANCELLED, "No longer in your group"},
      {GTAVI_ACTOR_R_LEADER_REPLACED, GTAVI_STATUS_CANCELLED, "Not kept with you: use Follow Me"},
      {GTAVI_ACTOR_R_BORROWED, GTAVI_STATUS_FAILED, "Only for someone you spawned"},
      {GTAVI_ACTOR_R_OCCUPIED, GTAVI_STATUS_FAILED, "They are busy: call that off first"},
      {GTAVI_ACTOR_R_BUSY, GTAVI_STATUS_FAILED, "Still checking that someone left"},
      {GTAVI_ACTOR_R_SPAWN_OBSERVED, GTAVI_STATUS_FAILED, "Someone appeared, not taken"},
      {GTAVI_ACTOR_R_BOARDING, GTAVI_STATUS_PENDING, "Getting in"},
      {GTAVI_ACTOR_R_ARMING, GTAVI_STATUS_PENDING, "Giving a pistol"},
      {GTAVI_ACTOR_R_BOARDED, GTAVI_STATUS_DONE, "In a vehicle"},
      {GTAVI_ACTOR_R_NOT_IN_VEHICLE, GTAVI_STATUS_FAILED, "Get in a vehicle first"},
      {GTAVI_ACTOR_R_VEHICLE_CHANGED, GTAVI_STATUS_CANCELLED, "Your vehicle changed"},
      {GTAVI_ACTOR_R_NO_SEAT, GTAVI_STATUS_FAILED, "No free passenger seat"},
      {GTAVI_ACTOR_R_SEAT_TAKEN, GTAVI_STATUS_FAILED, "Someone else took the seat"},
      {GTAVI_ACTOR_R_NOT_BOARDED, GTAVI_STATUS_FAILED, "They did not get in"},
      {GTAVI_ACTOR_R_SPAWN_TOKEN, GTAVI_STATUS_FAILED, "Spawning is not confirmed for this build"},
      {GTAVI_ACTOR_R_PLAYED, GTAVI_STATUS_FAILED, "You are playing as them"},
      {GTAVI_ACTOR_R_AWAITED, GTAVI_STATUS_FAILED, "Wait: the last change may still show"},
      {GTAVI_ACTOR_R_NO_CAR, GTAVI_STATUS_FAILED, "No vehicle of yours nearby"},
      {GTAVI_ACTOR_R_YOU_DRIVE, GTAVI_STATUS_FAILED, "Move out of the driver's seat first"},
      {GTAVI_ACTOR_R_DRIVER_SEAT, GTAVI_STATUS_FAILED, "Someone is in the driver's seat"},
      {GTAVI_ACTOR_R_SPAWN_NO_IDENTITY, GTAVI_STATUS_FAILED,
       "No identity returned: someone may appear"},
  };
  for (uint32_t i = 0; i < sizeof(k) / sizeof(k[0]); ++i) {
    if (k[i].r == r) {
      *status = k[i].status;
      return k[i].text;
    }
  }
  *status = GTAVI_STATUS_NONE;
  return 0;
}

GTAVI_SHARED void gtavi_ac_result_op(const gtavi_worker_mem* m, int32_t r, gtavi_op_state* out) {
  // Without direct Follow, success requires membership. With it, a task can suffice.
  if (!m->ac_p_follow_on && (r == GTAVI_ACTOR_R_RECRUITED || r == GTAVI_ACTOR_R_FOLLOWING ||
                             r == GTAVI_ACTOR_R_SPAWNED)) {
    out->status = GTAVI_STATUS_DONE;
    out->text = r == GTAVI_ACTOR_R_SPAWNED ? "Spawned and joined your group" : "Joined your group";
    return;
  }
  out->text = gtavi_actor_result_text(r, &out->status);
}

// The recruit row's answer once the release after a failed join has an outcome: an unresolved one
// is never "(undone)".
GTAVI_SHARED int32_t gtavi_ac_recruit_settled(int32_t reply, uint32_t outcome) {
  return outcome == GTAVI_DEPART_UNRESOLVED    ? GTAVI_ACTOR_R_RG_RELEASE_UNRESOLVED
         : outcome == GTAVI_DEPART_LOST        ? GTAVI_ACTOR_R_GONE
         : reply == GTAVI_ACTOR_R_RG_RELEASING ? GTAVI_ACTOR_R_RG_RELEASED
                                               : reply;
}

// Recruit and spawn can both be waiting for a first join. Neither owns the
// worker's last report, even when the other join settles in the same tick.
// A recruit let go after a failed join keeps the row until its release is checked: "(undone)"
// only once it is (gtavi_ac_depart_settle).
GTAVI_SHARED void gtavi_ac_recruit_receipt(gtavi_worker_mem* m) {
  m->ac_recruit_reply = m->ac_result;
  m->ac_recruit_reply_tick = m->ac_result_tick;
  int held = m->ac_result == GTAVI_ACTOR_R_RG_RELEASING;
  // The release can settle before this report (a claim the game already took back): the record
  // answers then, not the report.
  for (uint32_t i = 0;
       (held || m->ac_result == GTAVI_ACTOR_R_UNVERIFIED) && i < GTAVI_ACTOR_DEPARTS; ++i) {
    if (m->ac_departs[i].id != m->ac_recruit_join_id ||
        m->ac_departs[i].why != GTAVI_DEPART_WHY_JOIN_FAILED) {
      continue;
    }
    held = m->ac_departs[i].outcome == GTAVI_DEPART_PENDING;
    if (!held) {
      m->ac_recruit_reply = gtavi_ac_recruit_settled(m->ac_recruit_reply, m->ac_departs[i].outcome);
    }
    break;
  }
  if (!held) {
    m->ac_recruit_join_id = 0;
  }
}

// Only the join itself can settle a pending spawn. An unrelated order for the same
// actor can fail while membership is still being checked.
GTAVI_SHARED void gtavi_ac_join_report(gtavi_worker_mem* m, int32_t result, uint32_t id) {
  gtavi_ac_report(m, result, id);
  if (id == m->ac_recruit_join_id) gtavi_ac_recruit_receipt(m);
  if (id == m->psp_join_id) {
    if (result != GTAVI_ACTOR_R_UNVERIFIED) m->psp_join_id = 0;  // else gtavi_psp_said follows them
    m->psp_reply = result;
    m->psp_reply_tick = m->ac_result_tick;
  }
}

void gtavi_actor_recruit_op(void* user, int32_t source, gtavi_op_state* out) {
  const gtavi_worker_mem* m = user;
  gtavi_op_clear(out);
  if (!m || source != m->ac_recruit_source) return;
  const uint32_t id = m->ac_recruit_join_id;
  const int32_t result = m->ac_recruit_reply;
  if (m->ac_req == GTAVI_ACTOR_REQ_RECRUIT) {
    out->status = GTAVI_STATUS_PENDING;
    out->text = "Working";
  } else if (id && result == GTAVI_ACTOR_R_NONE) {
    const int s = gtavi_ac_slot(m, id);
    if (s >= 0 && m->actors[s].state == GTAVI_ACTOR_JOINING) {
      const uint16_t prompt = gtavi_ac_regroup_prompt(m, id);
      out->status = GTAVI_STATUS_PENDING;
      out->text = prompt ? gtavi_actor_result_text(prompt, &out->status) : "Joining you";
    }
  } else if (result == GTAVI_ACTOR_R_RG_WANTED) {
    if (m->ac_rg_wait) gtavi_ac_result_op(m, result, out);
  } else if (result && gtavi_recent(m, m->ac_recruit_reply_tick)) {
    gtavi_ac_result_op(
        m, id && result == GTAVI_ACTOR_R_UNVERIFIED ? GTAVI_ACTOR_R_RG_RELEASING : result, out);
  }
}

void gtavi_actor_order_op(void* user, uint32_t id, gtavi_op_state* out) {
  const gtavi_worker_mem* m = (const gtavi_worker_mem*)user;
  out->status = GTAVI_STATUS_NONE;
  out->progress = -1;
  out->text = 0;
  if (!m || (id && m->ac_req_id != id)) {
    return;
  }
  if (m->ac_req != GTAVI_ACTOR_REQ_NONE) {
    out->status = GTAVI_STATUS_PENDING;
    out->text = "Working";
    return;
  }
  const int32_t result = id ? m->ac_reply : m->ac_result;
  const uint32_t tick = id ? m->ac_reply_tick : m->ac_result_tick;
  const uint32_t actor = id ? id : m->ac_result_id;
  if (result == GTAVI_ACTOR_R_LET_LEAVING || result == GTAVI_ACTOR_R_CALL_LEAVING) {
    const int s = gtavi_ac_slot(m, actor);
    if (s >= 0 && m->actors[s].leaving) {
      gtavi_ac_result_op(m, result, out);
      return;
    }
  }
  if (result == GTAVI_ACTOR_R_BOARDING) {
    for (uint32_t i = 0; i < GTAVI_ACTORS_MAX; ++i) {
      if (m->actors[i].state != GTAVI_ACTOR_FREE && m->actors[i].id == actor &&
          m->actors[i].boarding) {
        out->status = GTAVI_STATUS_PENDING;  // until the seat read resolves it
        out->text = "Getting in";
        return;
      }
    }
    return;  // they were released while boarding: their departure says so
  }
  if (result == GTAVI_ACTOR_R_LEAVING) {
    out->status = GTAVI_STATUS_PENDING;  // until the check resolves it (gtavi_ac_verify)
    out->text = "Leaving you";
    return;
  }
  if (result == GTAVI_ACTOR_R_ALL_RELEASED && m->ac_batch) {
    // Everyone released together: the batch's outcome, person by person.
    int pending = 0, unresolved = 0, unsent = 0, sent = 0;
    for (uint32_t i = 0; i < GTAVI_ACTOR_DEPARTS; ++i) {
      if (m->ac_departs[i].batch == m->ac_batch) {
        pending += m->ac_departs[i].outcome == GTAVI_DEPART_PENDING;
        unresolved += m->ac_departs[i].outcome == GTAVI_DEPART_UNRESOLVED || !m->ac_departs[i].sent;
        unsent |= !m->ac_departs[i].sent && m->ac_departs[i].outcome != GTAVI_DEPART_LOST;
        sent |= m->ac_departs[i].sent;
      }
    }
    if (pending) {
      out->status = GTAVI_STATUS_PENDING;
      out->text = "Everyone is leaving";
      return;
    }
    if (unresolved && !unsent && !sent) {
      gtavi_ac_result_op(m, GTAVI_ACTOR_R_GONE, out);  // they disappeared before anything was sent
      return;
    }
    if (unresolved) {
      out->status = GTAVI_STATUS_FAILED;
      out->text = unsent            ? "Removal not confirmed"
                  : unresolved == 1 ? "Dismissed, 1 release not confirmed"
                                    : "Dismissed, some releases not confirmed";
      return;
    }
  }
  if (!id && m->psp_state != GTAVI_PSP_IDLE) {
    out->status = GTAVI_STATUS_PENDING;
    out->text = "Loading the model";
    return;
  }
  for (uint32_t i = 0; i < GTAVI_ACTORS_MAX; ++i) {
    if (m->actors[i].state == GTAVI_ACTOR_JOINING &&
        (!id || (id == m->actors[i].id &&
                 (!result || result == GTAVI_ACTOR_R_CALL_LEAVING ||
                  result == GTAVI_ACTOR_R_LET_LEAVING)))) {
      out->status = GTAVI_STATUS_PENDING;
      const uint16_t prompt = gtavi_ac_regroup_prompt(m, m->actors[i].id);
      out->text = prompt ? gtavi_actor_result_text(prompt, &out->status) : "Joining you";
      return;
    }
  }
  if (!id && m->ac_rg_wait && (result == GTAVI_ACTOR_R_NONE || !gtavi_recent(m, tick))) {
    out->text = gtavi_actor_result_text(GTAVI_ACTOR_R_RG_WANTED, &out->status);
    return;
  }
  if (result == GTAVI_ACTOR_R_NONE || !gtavi_recent(m, tick)) {
    return;
  }
  gtavi_ac_result_op(m, result, out);
  if (result == GTAVI_ACTOR_R_ARMING) {
    // A kit from Give Weapons has a probe spec; the mission pistol has none.
    for (uint32_t i = 0; i < GTAVI_ACTORS_MAX; ++i) {
      if (m->actors[i].state != GTAVI_ACTOR_FREE && m->actors[i].id == actor &&
          m->actors[i].arm_spec) {
        out->text = "Giving weapons";
      }
    }
  }
}

void gtavi_actor_op(void* user, gtavi_op_state* out) {
  gtavi_actor_order_op(user, 0, out);
}
