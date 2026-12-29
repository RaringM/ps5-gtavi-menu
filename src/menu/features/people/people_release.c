// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) RaringM
// Letting the people with you go, and stopping what they were told. A release puts back what the
// menu set on somebody, then deletes them or hands them back to the game. Sending it and checking
// it both have a deadline; what is not confirmed by then is reported so. Also here: who died or
// left, the jobs of a person who is gone, taking somebody out of the group, and loadouts.
#include "menu/core/worker_internal.h"
#include "menu/features/people/people.h"
#include "menu/features/spawning/spawning.h"

// A loadout for an actor: the stock give, pinned, without the player's give bookkeeping (its
// polling reads the player's inventory; an actor's result is read by gtavi_ac_arm_step).
GTAVI_SHARED void gtavi_ac_give(gtavi_worker_mem* m, uint32_t s, uint32_t lo) {
  GTAVI_SEND2(m, s, GIVE_WEAPON_COLLECTION, GTAVI_PINNED, lo, GTAVI_INV_REASON_LOADOUT);
}

// The slot is free and carries nothing of who held it: whoever takes it next starts clean (a
// style, stage or seat choice left set would be put "back" on them). Nothing is sent to the handle.
GTAVI_SHARED void gtavi_ac_vacate(gtavi_worker_mem* m, uint32_t s) {
  if (m->ac_rg_ready && m->ac_rg_recruit_id == m->actors[s].id) {
    m->ac_rg_recruit_id = 0;
    m->ac_rg_follow_samples = 0;
  }
  if (m->actors[s].fight_style) {
    m->release_fight_missed |= 1u << s;
  }
  if (m->actors[s].front_on) {
    m->release_front_missed |= 1u << s;
  }
  m->actors[s].state = GTAVI_ACTOR_FREE;
  m->actors[s].asked = m->actors[s].passive = m->actors[s].claim_ended = 0;
  m->actors[s].wheel_uncertain = m->actors[s].claim_lost = m->actors[s].lookup_gap = 0;
  m->actors[s].boarding = m->actors[s].going = m->actors[s].at_wheel = m->actors[s].spawned = 0;
  m->actors[s].protected_on = m->actors[s].bodyguard = m->actors[s].armed = 0;
  m->actors[s].arm_wait = m->actors[s].rejoins = m->actors[s].keepup_tick = 0;
  m->actors[s].wheel_set = m->actors[s].wheel_idle = 0;
  m->actors[s].strolling = m->actors[s].stroll_wait = m->actors[s].leaving = 0;
  m->actors[s].fight_style = m->actors[s].fight_previous = 0;
  m->actors[s].fight_key = 0;
  m->actors[s].drunk_stage = 0;
  m->actors[s].front_on = 0;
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
  m->actors[s].h[0] = m->actors[s].h[1] = 0;
  m->ac_stop_owed &= (uint8_t)~(1u << s);
  m->ac_sober_owed &= (uint8_t)~(1u << s);
  m->ac_releases++;
}
static void gtavi_ac_unprotect(gtavi_worker_mem* m, uint32_t s) {
  if (m->actors[s].protected_on) {
    GTAVI_ECALL1(m, SET_ENTITY_INVINCIBLE, m->actors[s].h, GTAVI_PINNED, 0);
    m->actors[s].protected_on = 0;
  }
}

static void gtavi_ac_release_refused(gtavi_worker_mem* m, unsigned id);

GTAVI_SHARED int gtavi_ac_find_deferred_depart(const gtavi_worker_mem* m, uint32_t id) {
  for (uint32_t i = 0; i < GTAVI_ACTOR_DEPARTS; ++i) {
    if (m->ac_departs[i].outcome == GTAVI_DEPART_PENDING &&
        m->ac_departs[i].p_release_pending == GTAVI_AC_WAIT_REL_DEFERRED &&
        m->ac_departs[i].id == id) {
      return (int)i;
    }
  }
  return -1;
}

// A deferred release can finish before the ordinary departure verifier runs.
// Its recruit row follows the record, not whichever order reported last.
static void gtavi_ac_depart_settle(gtavi_worker_mem* m, uint32_t i, uint32_t outcome) {
  m->ac_departs[i].outcome = outcome;
  if (m->ac_recruit_join_id == m->ac_departs[i].id &&
      m->ac_departs[i].why == GTAVI_DEPART_WHY_JOIN_FAILED &&
      (m->ac_recruit_reply == GTAVI_ACTOR_R_RG_RELEASING ||
       m->ac_recruit_reply == GTAVI_ACTOR_R_UNVERIFIED)) {
    m->ac_recruit_reply = gtavi_ac_recruit_settled(m->ac_recruit_reply, outcome);
    m->ac_recruit_reply_tick = m->tick_count;
    m->ac_recruit_join_id = 0;
  }
}

enum { GTAVI_AC_DEFER = 1, GTAVI_AC_WANDER = 2 };  // p_rel_defer

// Everything one person is owed, then the delete or the hand-back itself, as one guarded operation.
// `again`: an earlier try was refused, and a job it stopped may since have been marked unresolved.
// Returns a mask of what could not be put back.
static uint32_t gtavi_ac_release_send(gtavi_worker_mem* m, uint32_t s, int wander, uint32_t why,
                                      int again, int will_delete) {
  const uint64_t* h = m->actors[s].h;
  const uint32_t id = m->actors[s].id;
  // Give an active task its last scoped cancellation before relinquishing the actor.
  if (why != GTAVI_DEPART_WHY_DIED) {
    gtavi_anim_leave_actor(m, s);
  }
  if (m->ch_actor == id &&
      (gtavi_ch_riding(m) || (again && m->ch_state == GTAVI_CH_S_UNRESOLVED))) {
    m->ch_req = GTAVI_CH_REQ_NONE;
    gtavi_ch_end(m, GTAVI_CH_R_DRIVER_LEFT, 1);
  }
  if (m->atk_actor == id &&
      (m->atk_state == GTAVI_ATK_S_STARTING || m->atk_state == GTAVI_ATK_S_ACTIVE ||
       (again && m->atk_state == GTAVI_ATK_S_UNRESOLVED))) {
    gtavi_atk_end(m, GTAVI_ATK_R_LOST, 1);
  }
  if (m->face_actor == id && (m->face_state == GTAVI_FACE_S_TURNING ||
                              (again && m->face_state == GTAVI_FACE_S_UNRESOLVED))) {
    gtavi_face_end(m, GTAVI_FACE_R_LOST, 1);
  }
  if (m->actors[s].fight_style) {  // our fighting style goes back before they leave
    gtavi_fight_restore(m, s);
  }
  if (m->actors[s].drunk_stage) {  // and our Drunk stage
    gtavi_drunk_release_actor(m, s);
  }
  if (m->actors[s].front_on) {  // and our seat choice
    gtavi_front_restore(m, s);
  }
  gtavi_ac_unprotect(m, s);
  if (m->actors[s].at_wheel || m->actors[s].wheel_uncertain) {
    gtavi_ac_wheel_undo(m, s);
  }
  if (m->actors[s].bodyguard) {
    gtavi_bg_restore(m, s);
  }
  const uint32_t missed = gtavi_ac_p_release_actor(m, s, GTAVI_AC_P_MASK_ALL, will_delete, 0);
  if (m->actors[s].armed && GTAVI_NAT(m, GIVE_WEAPON_COLLECTION)) {
    gtavi_ac_give(m, s, GTAVI_LO_LOADOUT_DEFAULT);  // the stock strip for released allies
    m->actors[s].armed = 0;
  }
  if (!m->actors[s].p_claim_wait) {
    GTAVI_ECALL0(m, REMOVE_PED_FROM_GROUP, h, GTAVI_PLAIN);
  }
  if (!will_delete && wander && !m->actors[s].p_claim_wait) {
    GTAVI_ECALL2(m, CLEAR_PED_TASKS, h, GTAVI_PLAIN, 1, 0);
    GTAVI_ECALL2(m, TASK_WANDER_STANDARD, h, GTAVI_PLAIN, f32_bits(40000.0f), 0);  // stock 192/273
  }
  m->ac_scratch[0] = h[0];
  m->ac_scratch[1] = h[1];
  m->world_call.args[0] = (uint64_t)(uintptr_t)m->ac_scratch;
  gtavi_world_call_pinned(
      m, will_delete ? GTAVI_NAT(m, DELETE_PED) : GTAVI_NAT(m, SET_PED_AS_NO_LONGER_NEEDED), 1);
  return missed;
}

// Release one person.
// - A spawned one is deleted; a recruited one leaves the group, stops their tasks, wanders (when
//   asked) and is no longer needed. Both calls go by reference and as the home script that owns
//   them. What the menu put on them goes back first. The slot is free afterwards.
// - With a free departure record they are followed there, and a pending one is checked from the
//   next tick (gtavi_ac_verify).
// - While they cannot be read, or are the player, nothing is sent: the slot stays, and
//   gtavi_ac_p_defer_step_all tries again (`again`, on the same record r) until the record's
//   deadline. Returns the record index, or GTAVI_AC_NO_RECORD, GTAVI_AC_NOT_OURS or GTAVI_AC_GONE.
static int gtavi_ac_release_impl(gtavi_worker_mem* m, uint32_t s, int wander, uint32_t why,
                                 uint32_t batch, int again, int r) {
  const uint64_t* h = m->actors[s].h;
  batch = batch ? batch : gtavi_ac_batch_of(m, s);
  if (m->actors[s].p_rel_defer && !again) {
    const int d = gtavi_ac_find_deferred_depart(m, m->actors[s].id);
    if (batch && d >= 0) {
      m->ac_departs[d].batch = batch;
    }
    if (why == GTAVI_DEPART_WHY_RETIRE) {
      m->actors[s].p_rel_why = (uint8_t)why;
      if (d >= 0) {
        m->ac_departs[d].why = why;
      }
    }
    return d;
  }
  // A release that does not take holds unloading. An ordinary animal's is only counted.
  const int holds_unloading =
      !m->actors[s].spawned && (!m->actors[s].animal || gtavi_ac_p_strict_actor(m, s));
  m->actors[s].p_rel_defer = 0;
  int readable = 1;
  if (!again) {
    // Unloading releases without a liveness pass before it, so everyone is checked here.
    const int id_state = gtavi_ac_identity_state(m, h, m->actors[s].ptr, m->actors[s].model);
    if (id_state == GTAVI_AC_ID_GONE) {
      gtavi_ac_jobs_lost(m, m->actors[s].id, 0);
      gtavi_ac_lose(m, s);
      return GTAVI_AC_GONE;
    }
    readable = id_state == GTAVI_AC_ID_SAME;
    r = gtavi_ac_depart_new(m, m->actors[s].id, m->actors[s].model, why, batch,
                            GTAVI_DEPART_PENDING);
  }
  if (r >= 0) {
    m->ac_departs[r].h[0] = h[0];
    m->ac_departs[r].h[1] = h[1];
    m->ac_departs[r].ptr = m->actors[s].ptr;
    m->ac_departs[r].spawned = m->actors[s].spawned;
    m->ac_departs[r].p_release_pending =
        holds_unloading ? GTAVI_AC_WAIT_REL_SENT : GTAVI_AC_WAIT_REL_NONE;
  }
  const int will_delete = m->actors[s].spawned && GTAVI_NAT(m, DELETE_PED);
  const uint32_t had_p_r1 = gtavi_ac_p_held_mask(m, s);
  uint32_t missed = 0;
  int unclaimed = 0;
  int scope = -1;
  if (readable) {
    if (why != GTAVI_DEPART_WHY_DIED) {
      gtavi_anim_unload(m, s);  // first: a dictionary given back is not given back twice
    }
    scope = gtavi_guard_open(m, (int)s);
    // A missing claim is not a pending release we can retry against a later owner.
    unclaimed = !m->actors[s].p_claim_wait && (m->actors[s].spawned || !m->actors[s].animal) &&
                (m->actors[s].claim_ended ||
                 !gtavi_ret_bool(GTAVI_ECALL0(m, IS_ENTITY_A_MISSION_ENTITY, h, GTAVI_PLAIN)));
    if (!unclaimed) {
      missed = gtavi_ac_release_send(m, s, wander, why, again, will_delete);
    }
  }
  if (!readable || gtavi_guard_close(m, scope)) {
    // Nothing of theirs has gone back. A join that failed here is not still joining.
    if (m->actors[s].state == GTAVI_ACTOR_FREE || m->actors[s].state == GTAVI_ACTOR_JOINING) {
      m->actors[s].state = GTAVI_ACTOR_STOPPING;
    }
    if (r >= 0) {
      m->ac_departs[r].p_release_pending = GTAVI_AC_WAIT_REL_DEFERRED;
    }
    m->actors[s].p_rel_defer = (uint8_t)(GTAVI_AC_DEFER | (wander ? GTAVI_AC_WANDER : 0));
    m->actors[s].p_rel_why = (uint8_t)why;
    return r;
  }
  if (unclaimed) {
    if (r >= 0) {
      gtavi_ac_depart_settle(m, (uint32_t)r, GTAVI_DEPART_UNRESOLVED);
      // Nothing can be sent to them any more, so only what is still set on them, a Follow still
      // being stopped or a missing reading is worth holding retirement for.
      const int carries = gtavi_ac_carries(m, s);
      const int wait =
          carries || gtavi_ac_p_follow_stopping_for(m, h) ||
          gtavi_ac_identity_state(m, h, m->actors[s].ptr, m->actors[s].model) != GTAVI_AC_ID_SAME;
      m->ac_departs[r].p_release_pending =
          wait ? GTAVI_AC_WAIT_REL_UNRESOLVED : GTAVI_AC_WAIT_REL_OVER;
      m->ac_departs[r].p_cleanup_missed = (uint8_t)carries;
      m->ac_departs[r].in_release |= (uint8_t)gtavi_release_in_progress(m);
    }
    m->ac_rel_unresolved++;
    if (m->actors[s].spawned) {
      m->psp_delete_unverified++;
    } else {
      m->ac_release_unverified++;
    }
    if (again) {
      if (gtavi_ac_leaving(m, m->actors[s].id)) {
        gtavi_ac_report(m, GTAVI_ACTOR_R_DELETE_UNVERIFIED, m->actors[s].id);
      } else if (m->ac_result_id == m->actors[s].id && m->ac_result == GTAVI_ACTOR_R_RG_RELEASING) {
        gtavi_ac_report(m, GTAVI_ACTOR_R_RG_RELEASE_UNRESOLVED, m->actors[s].id);
      }
    }
    gtavi_ac_p_report_skipped(m, s);
    gtavi_ac_vacate(m, s);
    gtavi_ac_p_player_step(m);
    return GTAVI_AC_NOT_OURS;
  }
  if (r >= 0) {
    m->ac_departs[r].sent = 1;
  }
  int cleanup_missed = missed || m->actors[s].fight_style || m->actors[s].front_on;
  if (will_delete) {
    if (m->god_home_thread != m->actors[s].owner ||
        gtavi_thread_id(m->actors[s].owner) != m->actors[s].owner_id) {
      m->psp_owner_changed++;  // the delete may be refused under another owner (checked next tick)
    }
    m->psp_deletes++;
    if (had_p_r1) {
      const int still_there =
          GTAVI_NAT(m, DOES_ENTITY_EXIST) &&
          gtavi_ret_bool(GTAVI_ECALL0(m, DOES_ENTITY_EXIST, h, GTAVI_PLAIN)) &&
          (!m->entity_resolver || !m->actors[s].ptr || gtavi_entity_addr(m, h) == m->actors[s].ptr);
      if (!still_there) {
        gtavi_ac_p_follow_stop_clear(m, h);
        cleanup_missed = m->actors[s].fight_style || m->actors[s].front_on;
      } else if (missed) {
        gtavi_ac_p_commit_misses(m, missed);
      }
    }
  } else if (r >= 0) {
    m->ac_departs[r].spawned = 0;  // released, not deleted: checked as no longer ours
  }
  // Nothing can go back on the dead: that alone does not leave their release in doubt.
  if (cleanup_missed && gtavi_ret_bool(GTAVI_ECALL1(m, IS_PED_DEAD_OR_DYING, h, GTAVI_PLAIN, 1))) {
    cleanup_missed = 0;
  }
  const uint32_t p_miss_before = m->ac_p120_misses + m->ac_sep_misses;
  gtavi_ac_vacate(m, s);
  gtavi_ac_p_player_step(m);
  if (r >= 0 && (cleanup_missed || (m->ac_p120_misses + m->ac_sep_misses) > p_miss_before)) {
    m->ac_departs[r].p_cleanup_missed = 1;
  }
  return r;
}

GTAVI_SHARED int gtavi_ac_release(gtavi_worker_mem* m, uint32_t s, int wander, uint32_t why,
                                  uint32_t batch) {
  return gtavi_ac_release_impl(m, s, wander, why, batch, 0, -1);
}

GTAVI_SHARED void gtavi_ac_p_defer_step_all(gtavi_worker_mem* m) {
  for (uint32_t i = 0; i < GTAVI_ACTORS_MAX; ++i) {
    if (!m->actors[i].p_rel_defer) {
      continue;
    }
    const uint32_t id = m->actors[i].id;
    const int r = gtavi_ac_find_deferred_depart(m, id);
    if (r >= 0 && m->ac_departs[r].tick == m->tick_count) {
      continue;
    }
    const uint64_t* h = m->actors[i].h;
    const int id_state = gtavi_ac_identity_state(m, h, m->actors[i].ptr, m->actors[i].model);
    if (id_state == GTAVI_AC_ID_SAME) {
      const int dead = gtavi_ret_bool(GTAVI_ECALL1(m, IS_PED_DEAD_OR_DYING, h, GTAVI_PLAIN, 1));
      if (dead) {
        gtavi_ac_jobs_lost(m, m->actors[i].id, 0);
      }
      const int wander = !dead && (m->actors[i].p_rel_defer & GTAVI_AC_WANDER);
      const uint32_t why = r >= 0 ? m->ac_departs[r].why : m->actors[i].p_rel_why;
      const uint32_t batch = r >= 0 ? m->ac_departs[r].batch : 0u;
      (void)gtavi_ac_release_impl(m, i, wander, why, batch, 1, r);
      if (!m->actors[i].p_rel_defer) {
        continue;
      }
    }
    if (id_state == GTAVI_AC_ID_GONE) {
      m->actors[i].p_rel_defer = 0;
      gtavi_ac_jobs_lost(m, m->actors[i].id, 0);
      if (r >= 0) {
        m->ac_departs[r].p_release_pending = GTAVI_AC_WAIT_REL_NONE;
        gtavi_ac_depart_settle(m, (uint32_t)r, GTAVI_DEPART_LOST);
        gtavi_ac_p_report_skipped(m, i);
        gtavi_ac_vacate(m, i);
        gtavi_ac_p_player_step(m);
        m->ac_lost++;
      } else {
        gtavi_ac_lose(m, i);
      }
      if (gtavi_ac_leaving(m, id)) {
        gtavi_ac_report(m, GTAVI_ACTOR_R_GONE, id);
      } else if (r >= 0 && m->ac_result == GTAVI_ACTOR_R_RG_RELEASING &&
                 m->ac_result_id == id && m->ac_departs[r].why == GTAVI_DEPART_WHY_JOIN_FAILED) {
        gtavi_ac_report(m, GTAVI_ACTOR_R_GONE, id);
      }
      continue;
    }
    if (r >= 0 && m->tick_count - m->ac_departs[r].tick < GTAVI_DEPART_CHECK_TICKS) {
      continue;
    }
    // The deadline ends everything of theirs, whatever could not be sent: with the slot gone, no
    // job could cancel on them any more. Each says so.
    gtavi_ac_jobs_lost(m, m->actors[i].id, 1);
    if (m->actors[i].protected_on) {
      gtavi_ac_release_refused(m, GTAVI_RELEASE_ID_SPAWNED_PROTECTION);
    }
    if (m->actors[i].drunk_stage) {
      m->drunk_release_issue_tick = m->tick_count;
    }
    const int spawned = m->actors[i].spawned != 0;
    const uint32_t had_p_r1 = gtavi_ac_p_held_mask(m, i);
    m->actors[i].p_rel_defer = 0;
    gtavi_ac_p_report_skipped(m, i);
    if (r >= 0) {
      m->ac_departs[r].p_release_pending = spawned || id_state == GTAVI_AC_ID_SAME
                                               ? GTAVI_AC_WAIT_REL_LEFT
                                               : GTAVI_AC_WAIT_REL_UNRESOLVED;
      if (had_p_r1) {
        m->ac_departs[r].p_cleanup_missed = 1;
      }
      gtavi_ac_depart_settle(m, (uint32_t)r, GTAVI_DEPART_UNRESOLVED);
    }
    m->ac_rel_unresolved++;
    if (spawned) {
      m->psp_delete_unverified++;
    } else {
      m->ac_release_unverified++;
    }
    if (gtavi_ac_leaving(m, id)) {
      gtavi_ac_report(m, GTAVI_ACTOR_R_DELETE_UNVERIFIED, id);
    } else if (r >= 0 && m->ac_result == GTAVI_ACTOR_R_RG_RELEASING && m->ac_result_id == id &&
               m->ac_departs[r].why == GTAVI_DEPART_WHY_JOIN_FAILED) {
      gtavi_ac_report(m, GTAVI_ACTOR_R_RG_RELEASE_UNRESOLVED, id);
    }
    gtavi_ac_vacate(m, i);
    gtavi_ac_p_player_step(m);
  }
}

GTAVI_SHARED void gtavi_ac_rg_cancel_join(gtavi_worker_mem* m, uint32_t s) {
  const uint32_t id = m->actors[s].id;
  const int departure = gtavi_ac_release(m, s, 0, GTAVI_DEPART_WHY_JOIN_FAILED, 0);
  gtavi_ac_report(m,
                  departure >= 0 ? GTAVI_ACTOR_R_RG_RELEASING : GTAVI_ACTOR_R_RG_RELEASE_UNRESOLVED,
                  id);
  if (id == m->ac_recruit_join_id) gtavi_ac_recruit_receipt(m);
}

// An actor whose handle no longer resolves to it: nothing left to release; recorded as LOST.
GTAVI_SHARED void gtavi_ac_lose(gtavi_worker_mem* m, uint32_t s) {
  gtavi_ac_p_report_skipped(m, s);
  (void)gtavi_ac_depart_new(m, m->actors[s].id, m->actors[s].model, GTAVI_DEPART_WHY_VANISHED,
                            gtavi_ac_batch_of(m, s), GTAVI_DEPART_LOST);
  gtavi_ac_vacate(m, s);
  gtavi_ac_p_player_step(m);
  m->ac_lost++;
}

// A release never sent, or never seen to end, must not read as a success just because nothing is
// left to observe it, even once its time is up.
static void gtavi_ac_release_refused(gtavi_worker_mem* m, unsigned id) {
  if (m->release_outcomes[id] == GTAVI_RELEASE_WAITING ||
      m->release_outcomes[id] == GTAVI_RELEASE_UNCONFIRMED) {
    m->release_outcomes[id] = GTAVI_RELEASE_REFUSED;
  }
}

static void gtavi_ac_job_refused(gtavi_worker_mem* m, unsigned job, unsigned hold) {
  gtavi_ac_release_refused(m, job);
  gtavi_ac_release_refused(m, hold);
}

// Lost, dead or no longer safe to touch: every job of this person ends, and nothing is sent.
// `refused`: nobody saw the job stop, so it ends as not confirmed.
GTAVI_SHARED void gtavi_ac_jobs_lost(gtavi_worker_mem* m, uint32_t id, int refused) {
  if (m->anim_state != GTAVI_ANIM_IDLE && m->anim_target == id) {
    if (refused) {
      gtavi_ac_job_refused(m, GTAVI_RELEASE_ID_ANIMATION, GTAVI_RELEASE_ID_HOLD_ANIM);
    }
    gtavi_anim_remove(m, GTAVI_ANIM_R_CANCELLED);
  }
  if (m->sc_state != GTAVI_SC_IDLE && m->sc_target == id) {
    if (refused) {
      gtavi_ac_job_refused(m, GTAVI_RELEASE_ID_SCENARIO, GTAVI_RELEASE_ID_HOLD_SCENARIO);
    }
    m->sc_state = GTAVI_SC_IDLE;
    gtavi_sc_report(m, GTAVI_SC_R_CANCELLED);
  }
  if (m->ch_state != GTAVI_CH_S_IDLE && m->ch_actor == id) {
    if (refused) {
      gtavi_ac_job_refused(m, GTAVI_RELEASE_ID_CHAUFFEUR, GTAVI_RELEASE_ID_HOLD_RIDE);
    }
    m->ch_req = GTAVI_CH_REQ_NONE;
    gtavi_ch_end(m, refused ? GTAVI_CH_R_UNRESOLVED : GTAVI_CH_R_DRIVER_LEFT, 0);
  }
  if (m->atk_state != GTAVI_ATK_S_IDLE && m->atk_actor == id) {
    if (refused) {
      gtavi_ac_job_refused(m, GTAVI_RELEASE_ID_ATTACK, GTAVI_RELEASE_ID_HOLD_ATTACK);
    }
    gtavi_atk_end(m, refused ? GTAVI_ATK_R_UNRESOLVED : GTAVI_ATK_R_LOST, 0);
  }
  if (m->go_state != GTAVI_GO_S_IDLE && m->go_actor == id) {
    if (refused) {
      gtavi_ac_job_refused(m, GTAVI_RELEASE_ID_GO_THERE, GTAVI_RELEASE_ID_HOLD_GO);
    }
    gtavi_go_end(m, refused ? GTAVI_GO_R_UNRESOLVED : GTAVI_GO_R_LOST, 0);
  }
  if (m->face_state != GTAVI_FACE_S_IDLE && m->face_actor == id) {
    if (refused) {
      gtavi_ac_job_refused(m, GTAVI_RELEASE_ID_FACE_ME, GTAVI_RELEASE_ID_HOLD_FACE);
    }
    gtavi_face_end(m, refused ? GTAVI_FACE_R_UNRESOLVED : GTAVI_FACE_R_LOST, 0);
  }
}

// A job whose person has left the slots can only be watched, through the departure record. One
// still open past its deadline, or with no record to watch it by, ends here whatever its state.
// A Turn Off All that dismissed them has reported it as still held by then.
enum { GTAVI_AC_JOB_TICKS = GTAVI_ALL_OFF_SETTLE_TICKS + GTAVI_DEPART_CHECK_TICKS };

GTAVI_SHARED void gtavi_ac_jobs_left(gtavi_worker_mem* m) {
  const uint32_t jobs[] = {
      m->ch_state != GTAVI_CH_S_IDLE ? m->ch_actor : 0u,
      m->anim_state != GTAVI_ANIM_IDLE ? m->anim_target : 0u,
      m->sc_state != GTAVI_SC_IDLE ? m->sc_target : 0u,
      m->atk_state != GTAVI_ATK_S_IDLE ? m->atk_actor : 0u,
      m->go_state != GTAVI_GO_S_IDLE ? m->go_actor : 0u,
      m->face_state != GTAVI_FACE_S_IDLE ? m->face_actor : 0u,
  };
  for (uint32_t j = 0; j < sizeof(jobs) / sizeof(jobs[0]); ++j) {
    if (!jobs[j] || gtavi_ac_slot(m, jobs[j]) >= 0) {
      continue;
    }
    uint32_t watched = 0;
    for (uint32_t i = 0; i < GTAVI_ACTOR_DEPARTS; ++i) {
      watched |= m->ac_departs[i].id == jobs[j] &&
                 m->tick_count - m->ac_departs[i].tick < GTAVI_AC_JOB_TICKS;
    }
    if (!watched) {
      gtavi_ac_jobs_lost(m, jobs[j], 1);
    }
  }
}

// Liveness and identity: the handle still resolves to the same entity, which is alive. Otherwise
// the actor leaves the table here, what it was doing ends as lost and GONE is reported.
static int gtavi_ac_live(gtavi_worker_mem* m, uint32_t i) {
  const uint64_t* h = m->actors[i].h;
  if (m->actors[i].p_rel_defer) {
    return 1;  // gtavi_ac_p_defer_step_all owns it
  }
  const int id_state = gtavi_ac_identity_state(m, h, m->actors[i].ptr, m->actors[i].model);
  m->actors[i].lookup_gap = id_state == GTAVI_AC_ID_UNREADABLE;
  if (id_state == GTAVI_AC_ID_UNREADABLE) {
    return 1;  // still exists, unreadable lookup: keep obligations instead of discarding as lost
  }
  if (id_state == GTAVI_AC_ID_SAME &&
      !gtavi_ret_bool(GTAVI_ECALL1(m, IS_PED_DEAD_OR_DYING, h, GTAVI_PLAIN, 1))) {
    return 1;
  }
  const uint32_t id = m->actors[i].id;
  gtavi_ac_jobs_lost(m, m->actors[i].id, 0);
  if (id_state == GTAVI_AC_ID_SAME) {
    if ((int)i == gtavi_ac_awaited_spawn(m)) {
      return 1;  // the game can still switch to them: they go when their take's time is up
    }
    // A dead mission entity would never be cleaned up: released (and checked).
    (void)gtavi_ac_release(m, i, 0, GTAVI_DEPART_WHY_DIED, 0);
  } else {
    gtavi_ac_lose(m, i);
  }
  gtavi_ac_join_report(m, m->actors[i].p_rel_defer ? GTAVI_ACTOR_R_LEAVING : GTAVI_ACTOR_R_GONE,
                       id);
  return 0;
}

// Once a tick, before any step that acts on a follower: whoever died or left since the last tick
// leaves the table here, so every later step finds no slot for them and sends nothing to the
// handle. No reads for a free slot or the played actor. Not at
// retirement: everyone is released as one batch then.
GTAVI_SHARED void gtavi_ac_live_pass(gtavi_worker_mem* m) {
  if (!gtavi_ac_natives(m) || m->release_all) {
    return;
  }
  for (uint32_t i = 0; i < GTAVI_ACTORS_MAX; ++i) {
    if (m->actors[i].state != GTAVI_ACTOR_FREE && !gtavi_ac_played(m, i)) {
      (void)gtavi_ac_live(m, i);
    }
  }
}

// 1 when this tick's liveness pass found actor id dead or gone (its departure record says so).
GTAVI_SHARED int gtavi_ac_gone_now(const gtavi_worker_mem* m, uint32_t id) {
  for (uint32_t i = 0; i < GTAVI_ACTOR_DEPARTS; ++i) {
    if (m->ac_departs[i].outcome != GTAVI_DEPART_NONE && m->ac_departs[i].id == id &&
        m->ac_departs[i].tick == m->tick_count &&
        (m->ac_departs[i].why == GTAVI_DEPART_WHY_DIED ||
         m->ac_departs[i].why == GTAVI_DEPART_WHY_VANISHED)) {
      return 1;
    }
  }
  return 0;
}

GTAVI_SHARED void gtavi_ac_cancel_regroup(gtavi_worker_mem* m) {
  m->ac_rg_wait = 0;
  m->ac_rg_ready = 0;
  m->ac_rg_recruit_id = 0;
  m->ac_rg_follow_samples = 0;
}

// Remove the original actor from its saved group with positive membership readback.
// Avoids gtavi_ac_member, which returns 0 on a moved player group or missing player without
// checking membership in the saved group.
GTAVI_SHARED int gtavi_ac_p_remove_group_checked(gtavi_worker_mem* m, uint32_t s) {
  if (!GTAVI_NAT(m, REMOVE_PED_FROM_GROUP) || !GTAVI_NAT(m, IS_PED_GROUP_MEMBER)) {
    return 0;
  }
  const uint64_t* h = m->actors[s].h;
  GTAVI_SEND0(m, s, REMOVE_PED_FROM_GROUP, GTAVI_PLAIN);
  if (gtavi_ret_bool(GTAVI_ECALL3(m, IS_PED_GROUP_MEMBER, h, GTAVI_PINNED, m->actors[s].group[0],
                                  m->actors[s].group[1], 0))) {
    return 0;
  }
  uint64_t player[2];
  if (GTAVI_NAT(m, GET_PED_GROUP_INDEX) && gtavi_ac_join_player(m, player)) {
    uint64_t now[2];
    gtavi_ped_group(m, player, now);
    if ((now[0] || now[1]) && !gtavi_same_veh(now, m->actors[s].group) &&
        gtavi_ret_bool(GTAVI_ECALL3(m, IS_PED_GROUP_MEMBER, h, GTAVI_PINNED, now[0], now[1], 0))) {
      return 0;
    }
  }
  return 1;
}

// A wander can first become visible after Stop. Cancel only the task we sent, on
// its original actor, once on admission or on an explicit retry. The tick reads it back.
GTAVI_SHARED void gtavi_ac_stop_stroll(gtavi_worker_mem* m, uint32_t s) {
  m->actors[s].since_tick = m->tick_count;
  if (!m->actors[s].stroll_wait && gtavi_ac_p_actor_owned(m, s)) {
    GTAVI_SEND2(m, s, CANCEL_SCRIPT_TASK, GTAVI_PLAIN, GTAVI_ACTOR_STROLL_TASK, 1);
  }
}

// Check the new destination first. For a retained person, a send is not proof
// that the previous task ended. Hold drains either task; Follow can also leave
// a walk to its own cancel and readback without taking over the Hold state.
GTAVI_SHARED int gtavi_ac_replace_motion(gtavi_worker_mem* m, uint32_t s, int32_t req) {
  if (m->actors[s].spawned && req != GTAVI_ACTOR_REQ_HOLD &&
      (m->actors[s].strolling || (m->actors[s].going && req != GTAVI_ACTOR_REQ_FOLLOW))) {
    gtavi_ac_report(m, GTAVI_ACTOR_R_HOLD_FIRST, m->actors[s].id);
    return 0;
  }
  if (gtavi_ac_movement_request(req)) {
    const uint32_t id = m->actors[s].id;
    if (!gtavi_ac_commit_movement(m, s)) {
      gtavi_ac_report(m, GTAVI_ACTOR_R_ORDER_UNVERIFIED, id);
      return 0;
    }
    // Accepted: it takes the place of the order they had, their part in Follow All included.
    if (id == m->psp_join_id) m->psp_join_id = 0;
    if (id == m->ac_recruit_join_id) m->ac_recruit_join_id = 0;
    if (m->ac_all_pending) {
      for (uint32_t k = 0; k < m->ac_all_total; ++k) {
        if (m->ac_all_ids[k] == id) gtavi_ac_all_settle(m, k);
      }
    }
  }
  m->actors[s].going = 0;
  if (req == GTAVI_ACTOR_REQ_HOLD && m->actors[s].strolling && m->actors[s].spawned) {
    gtavi_ac_stop_stroll(m, s);
  } else {
    m->actors[s].strolling = 0;
    m->actors[s].stroll_wait = 0;
  }
  m->actors[s].leaving = 0;
  if (req != GTAVI_ACTOR_REQ_WHEEL && m->actors[s].at_wheel && !gtavi_ac_wheel_end(m, s)) {
    gtavi_ac_report(m, GTAVI_ACTOR_R_ORDER_UNVERIFIED, m->actors[s].id);
    return 0;
  }
  if (req != GTAVI_ACTOR_REQ_FOLLOW && req != GTAVI_ACTOR_REQ_BRING) {
    gtavi_ac_p_follow_cancel(m, s);
  }
  return 1;
}

// What the menu put on a person who stays goes back. `send` 0: it could not, so it only stops
// there, with all of it still theirs for the next stop, and counted as missed.
static void gtavi_ac_stop_send(gtavi_worker_mem* m, uint32_t i, int send) {
  if (send && m->actors[i].wheel_uncertain && !m->actors[i].claim_lost &&
      gtavi_ac_order_owned(m, i)) {
    gtavi_ac_wheel_undo(m, i);
  }
  if (send && !m->actors[i].claim_ended && (m->actors[i].protected_on || m->actors[i].bodyguard) &&
      gtavi_ac_p_actor_owned(m, i)) {
    gtavi_ac_unprotect(m, i);
    if (m->actors[i].bodyguard) {
      gtavi_bg_restore(m, i);
    }
  }
  const uint32_t had_p_r1 = gtavi_ac_p_held_mask(m, i);
  if (send) {
    (void)gtavi_ac_p_release_actor(m, i, GTAVI_AC_P_MASK_ALL, 0, 1);
  } else {
    gtavi_ac_p_commit_misses(m, had_p_r1);
  }
  if (had_p_r1 || gtavi_ac_p_any_armed(m)) {
    m->actors[i].p_join_added = 0;
    if (m->actors[i].group[0] || m->actors[i].group[1]) {
      if (send && gtavi_ac_p_actor_owned(m, i) && gtavi_ac_p_remove_group_checked(m, i)) {
        m->actors[i].group[0] = m->actors[i].group[1] = 0;
      } else {
        gtavi_ac_p_commit_misses(m, GTAVI_AC_P_MASK_FOLLOW);
      }
    }
    if (m->actors[i].state == GTAVI_ACTOR_JOINING || m->actors[i].state == GTAVI_ACTOR_STOPPING ||
        m->actors[i].state == GTAVI_ACTOR_FOLLOWING || m->actors[i].state == GTAVI_ACTOR_STRAYED) {
      m->actors[i].state = GTAVI_ACTOR_HOLDING;
      m->actors[i].since_tick = m->tick_count;
    }
    m->actors[i].leaving = 0;  // leaving the driver's seat would otherwise restart Follow
    m->actors[i].p_stopped = 1;
  }
  if (send && m->actors[i].strolling && m->actors[i].p_stopped) {
    gtavi_ac_stop_stroll(m, i);
  }
}

// Turn Off All on a spawned person who stays. Refused while they are the player, it is sent again
// (gtavi_worker_actors) until the deadline; then what they still carry stays theirs and reads as
// not confirmed, and the next Turn Off All sends it.
GTAVI_SHARED void gtavi_ac_stop_kept(gtavi_worker_mem* m, uint32_t i) {
  const uint8_t bit = (uint8_t)(1u << i);
  const int id_state =
      gtavi_ac_identity_state(m, m->actors[i].h, m->actors[i].ptr, m->actors[i].model);
  if (id_state == GTAVI_AC_ID_GONE) {
    gtavi_ac_jobs_lost(m, m->actors[i].id, 0);
    gtavi_ac_lose(m, i);
    return;
  }
  if (!m->ac_stop_owed) {
    m->ac_stop_tick = m->tick_count;  // one deadline for all of a Turn Off All
  }
  const int last = id_state == GTAVI_AC_ID_UNREADABLE ||
                   m->tick_count - m->ac_stop_tick >= GTAVI_DEPART_CHECK_TICKS;
  const int scope = gtavi_guard_open(m, (int)i);
  gtavi_ac_stop_send(m, i, 1);
  const int refused = gtavi_guard_close(m, scope);
  if (refused && last) {
    gtavi_ac_stop_send(m, i, 0);
  }
  if (refused && !last) {
    m->ac_stop_owed |= bit;
  } else {
    m->ac_stop_owed &= (uint8_t)~bit;
  }
}

// Release whom these classes take as one batch (its outcome is the batch's, person by person:
// gtavi_actor_op), and with GTAVI_RELEASE_STOP stop those who stay.
GTAVI_SHARED void gtavi_ac_release_selected(gtavi_worker_mem* m, uint32_t why, uint32_t classes) {
  if (classes & GTAVI_RELEASE_STOP) {
    gtavi_ac_cancel_regroup(m);
  }
  const int awaited = gtavi_ac_awaited_spawn(m);
  const int kept = awaited >= 0 && (classes & GTAVI_RELEASE_REMOVE) &&
                   !gtavi_ac_release_takes(m, (uint32_t)awaited, classes);
  for (uint32_t i = 0; i < GTAVI_ACTORS_MAX; ++i) {
    if (gtavi_ac_release_takes(m, i, classes)) {
      // Only its driver can stop a ride, so at retirement they stay until it ends, or for as long
      // as everything else is given to settle.
      if (m->release_all && m->actors[i].spawned && !m->actors[i].claim_lost &&
          m->tick_count - m->release_start_tick < GTAVI_ALL_OFF_SETTLE_TICKS &&
          gtavi_ch_driving_slot(m, i) && m->ch_actor == m->actors[i].id &&
          gtavi_ac_order_owned(m, i) && gtavi_may_send(m, (int)i)) {
        continue;
      }
      gtavi_ac_batch_add(m, i);
      (void)gtavi_ac_release(m, i, 1, why, m->ac_batch);
    } else if ((classes & GTAVI_RELEASE_STOP) && m->actors[i].state != GTAVI_ACTOR_FREE &&
               !m->actors[i].p_rel_defer && !gtavi_ac_played(m, i)) {
      gtavi_ac_stop_kept(m, i);
    }
  }
  gtavi_ac_p_player_step(m);
  if (m->ac_batch_slots || kept) {
    m->ac_batch_slots = 0;
    gtavi_ac_report(m, kept ? GTAVI_ACTOR_R_AWAITED : GTAVI_ACTOR_R_ALL_RELEASED, 0);
  }
}

GTAVI_SHARED void gtavi_ac_release_all(gtavi_worker_mem* m, uint32_t why) {
  // A spawn row that says somebody joined stops saying it. Any other answer stands, also that of a
  // spawn still under way or ended in this update.
  gtavi_op_state said;
  gtavi_ac_result_op(m, m->psp_reply, &said);
  if (said.status == GTAVI_STATUS_DONE) m->psp_reply = GTAVI_ACTOR_R_NONE;
  if (!m->psp_reply) m->psp_join_id = 0;  // else whom the answer is about
  m->ac_recruit_join_id = 0;
  m->ac_recruit_reply = GTAVI_ACTOR_R_NONE;
  gtavi_actor_all_cancel(m);
  gtavi_ac_release_selected(m, why, GTAVI_RELEASE_STOP | GTAVI_RELEASE_REMOVE);
}

// Each PENDING record, from the tick after its release: confirmed as soon as it is observed (a
// released ped no longer a mission entity, or gone; a deleted ped gone), else UNRESOLVED after
// GTAVI_DEPART_CHECK_TICKS. A handle that resolves to another entity is the person gone. A single
// dismissal's result follows its record.
GTAVI_SHARED void gtavi_ac_verify(gtavi_worker_mem* m) {
  for (uint32_t i = 0; i < GTAVI_ACTOR_DEPARTS; ++i) {
    const uint32_t prior = m->ac_departs[i].outcome;
    if (!gtavi_ac_depart_watched(m, i) || m->ac_departs[i].tick == m->tick_count ||
        (prior != GTAVI_DEPART_PENDING && m->tick_count % GTAVI_ACTOR_CHECK_TICKS != 0)) {
      continue;
    }
    if (prior == GTAVI_DEPART_PENDING &&
        m->ac_departs[i].p_release_pending == GTAVI_AC_WAIT_REL_DEFERRED) {
      continue;  // stepped by gtavi_ac_p_defer_step_all while actor obligations remain held
    }
    const uint64_t* v = m->ac_departs[i].h;
    m->ac_departs[i].checks++;
    const int spawned = m->ac_departs[i].spawned != 0;
    const int id_state =
        gtavi_ac_identity_state(m, v, m->ac_departs[i].ptr, m->ac_departs[i].model);
    const int gone = id_state == GTAVI_AC_ID_GONE;
    const int unreadable = id_state == GTAVI_AC_ID_UNREADABLE;
    if (prior != GTAVI_DEPART_PENDING) {
      if (gone) {
        m->ac_departs[i].outcome = GTAVI_DEPART_LOST;
        m->ac_departs[i].p_release_pending = GTAVI_AC_WAIT_REL_NONE;
      } else if (!unreadable && !m->ac_departs[i].p_cleanup_missed &&
                 (!spawned || m->ac_departs[i].p_release_pending) &&
                 gtavi_ac_depart_owed(m, i, 1) && !gtavi_ac_p_follow_stopping_for(m, v) &&
                 !gtavi_ret_bool(GTAVI_ECALL0(m, IS_ENTITY_A_MISSION_ENTITY, v, GTAVI_PLAIN))) {
        if (m->ac_departs[i].p_release_pending == GTAVI_AC_WAIT_REL_LEFT) {
          m->ac_departs[i].p_release_pending = GTAVI_AC_WAIT_REL_OVER;
        } else {
          m->ac_departs[i].outcome = GTAVI_DEPART_RELEASED;
          m->ac_departs[i].p_release_pending = GTAVI_AC_WAIT_REL_NONE;
        }
      }
      continue;
    }
    uint32_t outcome = GTAVI_DEPART_PENDING;
    if (gone) {
      outcome = spawned ? GTAVI_DEPART_DELETED : GTAVI_DEPART_RELEASED;
    } else if (!unreadable && !spawned &&
               !gtavi_ret_bool(GTAVI_ECALL0(m, IS_ENTITY_A_MISSION_ENTITY, v, GTAVI_PLAIN))) {
      if (m->ac_departs[i].p_cleanup_missed) {
        outcome = GTAVI_DEPART_UNRESOLVED;
      } else if (!gtavi_ac_p_follow_stopping_for(m, v)) {
        outcome = GTAVI_DEPART_RELEASED;
      }
    } else if (m->tick_count - m->ac_departs[i].tick >= GTAVI_DEPART_CHECK_TICKS) {
      outcome = GTAVI_DEPART_UNRESOLVED;
    }
    if (outcome == GTAVI_DEPART_PENDING) {
      continue;
    }
    gtavi_ac_depart_settle(m, i, outcome);
    if (outcome == GTAVI_DEPART_UNRESOLVED) {
      if (m->ac_departs[i].p_release_pending == GTAVI_AC_WAIT_REL_SENT) {
        m->ac_departs[i].p_release_pending = GTAVI_AC_WAIT_REL_UNRESOLVED;
      }
      m->ac_rel_unresolved++;
      if (spawned) {
        m->psp_delete_unverified++;
      } else {
        m->ac_release_unverified++;
      }
    } else {
      m->ac_departs[i].p_release_pending = GTAVI_AC_WAIT_REL_NONE;
      m->ac_rel_confirmed++;
    }
    if (gtavi_ac_leaving(m, m->ac_departs[i].id)) {
      gtavi_ac_report(
          m,
          outcome == GTAVI_DEPART_UNRESOLVED
              ? (spawned ? GTAVI_ACTOR_R_DELETE_UNVERIFIED : GTAVI_ACTOR_R_RELEASE_UNVERIFIED)
              : (spawned ? GTAVI_ACTOR_R_DELETED : GTAVI_ACTOR_R_DISMISSED),
          m->ac_departs[i].id);
    } else if (m->ac_result == GTAVI_ACTOR_R_RG_RELEASING &&
               m->ac_result_id == m->ac_departs[i].id &&
               m->ac_departs[i].why == GTAVI_DEPART_WHY_JOIN_FAILED) {
      gtavi_ac_report(
          m,
          outcome == GTAVI_DEPART_UNRESOLVED ? GTAVI_ACTOR_R_RG_RELEASE_UNRESOLVED
                                             : GTAVI_ACTOR_R_RG_RELEASED,
          m->ac_departs[i].id);
    }
  }
}
