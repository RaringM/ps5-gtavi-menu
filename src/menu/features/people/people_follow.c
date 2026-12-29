// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) RaringM
// What the menu sets on the people with you, and puts back or counts as missed: bodyguard, the
// follow task and its stopping, the companion, flee and ally settings, and with them the player's
// own flag and the group's range. Also here: whether somebody is still the one the menu took, alive
// and its own; whether a task of theirs may still be touched, and has ended; whose order they are
// under, whether a new one may start, and the state it reads as; and standing still on Hold.
#include "menu/core/worker_internal.h"
#include "menu/features/people/people.h"

GTAVI_SHARED int gtavi_ac_leaving(const gtavi_worker_mem* m, uint32_t id) {
  return id && ((m->ac_req_id == id && m->ac_reply == GTAVI_ACTOR_R_LEAVING) ||
                (m->ac_result_id == id && m->ac_result == GTAVI_ACTOR_R_LEAVING));
}

static void gtavi_bg_attr(gtavi_worker_mem* m, const uint64_t h[2], uint32_t attr, uint32_t on) {
  GTAVI_ECALL2(m, SET_PED_COMBAT_ATTRIBUTES, h, GTAVI_PLAIN, attr, on);
}

static int gtavi_ac_p_read_flee_bits(gtavi_worker_mem* m, const uint64_t h[2], uint8_t* mask_out,
                                     uint8_t* flee2_out, uint8_t* keep_out, uint8_t* block_out);

// The stock ally-fighter helper's set (0x3FA675FA7AEC3F1E:46464-46515), with the readable settings
// captured first so release can put them back.
GTAVI_SHARED void gtavi_bg_apply(gtavi_worker_mem* m, uint32_t s) {
  const uint64_t* h = m->actors[s].h;
  // Preserve the person's original relationship and flee/keep/block baselines when another strand
  // already owns or may later own them, so a second owner never captures the first owner's values.
  if (m->actors[s].p_ally_held) {
    m->actors[s].bg_group = m->actors[s].p_rel_before;
  } else {
    m->actors[s].bg_group =
        (uint32_t)GTAVI_ECALL0(m, GET_PED_RELATIONSHIP_GROUP_HASH, h, GTAVI_PLAIN);
  }
  const uint8_t owned = gtavi_ac_flee_owned(m, s);
  if (m->ac_p_flee_on && owned != GTAVI_AC_FLEE_ALL && !m->actors[s].p_bg_orig_saved) {
    uint8_t rm = 0, rf = 0, rk = 0, rb = 0;
    (void)gtavi_ac_p_read_flee_bits(m, h, &rm, &rf, &rk, &rb);
    rm &= (uint8_t)~owned;  // the flee strand already keeps the original of what it wrote
    m->actors[s].p_bg_orig_saved = rm;
    if (rm & GTAVI_AC_FLEE_2) m->actors[s].p_flee2_before = rf;
    if (rm & GTAVI_AC_FLEE_KEEP) m->actors[s].p_keep_before = rk;
    if (rm & GTAVI_AC_FLEE_BLOCK) m->actors[s].p_block_before = rb;
  }
  m->actors[s].bg_accuracy = gtavi_ret_i32(GTAVI_ECALL0(m, GET_PED_ACCURACY, h, GTAVI_PLAIN));
  m->actors[s].bg_movement =
      gtavi_ret_i32(GTAVI_ECALL0(m, GET_PED_COMBAT_MOVEMENT, h, GTAVI_PLAIN));
  m->actors[s].bg_range = gtavi_ret_i32(GTAVI_ECALL0(m, GET_PED_COMBAT_RANGE, h, GTAVI_PLAIN));
  GTAVI_ECALL1(m, SET_BLOCKING_OF_NON_TEMPORARY_EVENTS, h, GTAVI_PLAIN, 1);
  GTAVI_ECALL1(m, SET_PED_KEEP_TASK, h, GTAVI_PLAIN, 0);
  gtavi_bg_attr(m, h, 102u, 1u);
  gtavi_bg_attr(m, h, 28u, 0u);
  gtavi_bg_attr(m, h, 7u, 1u);
  gtavi_bg_attr(m, h, 8u, 0u);
  GTAVI_ECALL2(m, SET_PED_FLEE_ATTRIBUTES, h, GTAVI_PLAIN, 2, 1);
  GTAVI_ECALL1(m, SET_PED_COMBAT_MOVEMENT, h, GTAVI_PLAIN, 1);
  GTAVI_ECALL1(m, SET_PED_COMBAT_ABILITY, h, GTAVI_PLAIN, 0);
  GTAVI_ECALL1(m, SET_PED_ACCURACY, h, GTAVI_PLAIN, 10);
  GTAVI_ECALL1(m, SET_PED_RELATIONSHIP_GROUP_HASH, h, GTAVI_PINNED, GTAVI_REL_PLAYER_ALLY);
  GTAVI_ECALL1(m, SET_PED_COMBAT_RANGE, h, GTAVI_PLAIN, 3);
  m->actors[s].bodyguard = GTAVI_AC_EFFECT_ON;
}

// Undo what can be read back, plus the stock follower cleanup.
GTAVI_SHARED void gtavi_bg_restore(gtavi_worker_mem* m, uint32_t s) {
  const uint64_t* h = m->actors[s].h;
  const uint8_t owned = gtavi_ac_flee_owned(m, s);
  const uint8_t saved = m->actors[s].p_bg_orig_saved;
  if (!(owned & GTAVI_AC_FLEE_BLOCK)) {
    GTAVI_ECALL1(m, SET_BLOCKING_OF_NON_TEMPORARY_EVENTS, h, GTAVI_PLAIN,
                 (saved & GTAVI_AC_FLEE_BLOCK) ? (uint64_t)m->actors[s].p_block_before : 0u);
  }
  if (!(owned & GTAVI_AC_FLEE_2)) {
    GTAVI_ECALL2(m, SET_PED_FLEE_ATTRIBUTES, h, GTAVI_PLAIN, 2,
                 (saved & GTAVI_AC_FLEE_2) ? (uint64_t)m->actors[s].p_flee2_before : 0u);
  }
  if (!(owned & GTAVI_AC_FLEE_KEEP) && (saved & GTAVI_AC_FLEE_KEEP)) {
    GTAVI_ECALL1(m, SET_PED_KEEP_TASK, h, GTAVI_PLAIN, (uint64_t)m->actors[s].p_keep_before);
  }
  m->actors[s].p_bg_orig_saved = 0;
  gtavi_bg_attr(m, h, 8u, 0u);
  GTAVI_ECALL1(m, SET_PED_ACCURACY, h, GTAVI_PLAIN, (uint64_t)(uint32_t)m->actors[s].bg_accuracy);
  GTAVI_ECALL1(m, SET_PED_COMBAT_MOVEMENT, h, GTAVI_PLAIN,
               (uint64_t)(uint32_t)m->actors[s].bg_movement);
  GTAVI_ECALL1(m, SET_PED_COMBAT_RANGE, h, GTAVI_PLAIN, (uint64_t)(uint32_t)m->actors[s].bg_range);
  if (!m->actors[s].p_ally_held) {
    GTAVI_ECALL1(m, SET_PED_RELATIONSHIP_GROUP_HASH, h, GTAVI_PINNED, m->actors[s].bg_group);
  }
  m->actors[s].bodyguard = 0;
}

GTAVI_SHARED GTAVI_OUTLINE int gtavi_ac_p_any_armed(const gtavi_worker_mem* m) {
  return m->ac_p_follow_on || m->ac_p_companion_on || m->ac_p_flee_on || m->ac_p_ally_on ||
         m->ac_p_spawn_nogroup_on;
}

static uint32_t gtavi_ac_p_stamp(const gtavi_worker_mem* m) {
  return m->tick_count ? m->tick_count : 1u;
}

// Read the exact raw component bits that SET_PED_FLEE_ATTRIBUTES, SET_PED_KEEP_TASK, and
// SET_BLOCKING_OF_NON_TEMPORARY_EVENTS mutate, so that nothing is written whose prior state could
// not be captured.
static int gtavi_ac_p_read_flee_bits(gtavi_worker_mem* m, const uint64_t h[2], uint8_t* mask_out,
                                     uint8_t* flee2_out, uint8_t* keep_out, uint8_t* block_out) {
  uint8_t mask = 0, flee2 = 0, keep = 0, block = 0;
  const uint8_t* ped = m->entity_resolver ? gtavi_entity_ptr(m, h) : 0;
  if (ped) {
    const uint32_t id = *(const uint32_t*)(ped + GTAVI_ENTITY_ID_OFFSET);
    if (m->ped_anim_comp_lookup_fn) {
      const uint8_t* c = (const uint8_t*)(uintptr_t)gtavi_game_lookup(m->ped_anim_comp_lookup_fn, id);
      if (c) {
        flee2 = (*(const uint32_t*)(c + GTAVI_PED_FLEE_ATTR_OFF) & 2u) != 0;
        mask |= 1u;
      }
    }
    if (m->ac_p_keep_comp_fn) {
      const uint8_t* c = (const uint8_t*)(uintptr_t)gtavi_game_lookup(m->ac_p_keep_comp_fn, id);
      if (c) {
        keep = (*(const uint32_t*)(c + GTAVI_PED_KEEP_FLAGS_OFF) & GTAVI_PED_KEEP_FLAG_BIT) != 0;
        mask |= 2u;
      }
    }
    if (m->ac_p_block_comp_fn) {
      const uint8_t* c = (const uint8_t*)(uintptr_t)gtavi_game_lookup(m->ac_p_block_comp_fn, id);
      if (c) {
        block = (*(const uint32_t*)(c + GTAVI_PED_BLOCK_FLAGS_OFF) & GTAVI_PED_BLOCK_FLAG_BIT) != 0;
        mask |= 4u;
      }
    }
  }
  if (mask_out) *mask_out = mask;
  if (flee2_out) *flee2_out = flee2;
  if (keep_out) *keep_out = keep;
  if (block_out) *block_out = block;
  return mask != 0;
}

GTAVI_SHARED int gtavi_ac_identity_state(gtavi_worker_mem* m, const uint64_t h[2], uint64_t ptr,
                                         uint64_t model) {
  if ((!h[0] && !h[1]) || !GTAVI_NAT(m, DOES_ENTITY_EXIST) ||
      !gtavi_ret_bool(GTAVI_ECALL0(m, DOES_ENTITY_EXIST, h, GTAVI_PLAIN))) {
    return GTAVI_AC_ID_GONE;
  }
  if (ptr) {
    if (!m->entity_resolver) {
      return GTAVI_AC_ID_UNREADABLE;
    }
    const uint64_t resolved = gtavi_entity_addr(m, h);
    if (!resolved) {
      return GTAVI_AC_ID_UNREADABLE;
    }
    if (resolved != ptr) {
      return GTAVI_AC_ID_GONE;
    }
  }
  if (model && GTAVI_NAT(m, GET_ENTITY_MODEL)) {
    const uint64_t now = GTAVI_ECALL0(m, GET_ENTITY_MODEL, h, GTAVI_PLAIN);
    if (now != model) {
      return now ? GTAVI_AC_ID_GONE : GTAVI_AC_ID_UNREADABLE;  // 0 names no other model
    }
  }
  return GTAVI_AC_ID_SAME;
}

GTAVI_SHARED int gtavi_ac_p_saved_ped_alive(gtavi_worker_mem* m, const uint64_t h[2],
                                            uint64_t ped) {
  if ((!h[0] && !h[1]) || !m->entity_resolver || !ped) {
    return 0;
  }
  if (!GTAVI_NAT(m, DOES_ENTITY_EXIST) ||
      !gtavi_ret_bool(GTAVI_ECALL0(m, DOES_ENTITY_EXIST, h, GTAVI_PLAIN))) {
    return 0;
  }
  if (gtavi_entity_addr(m, h) != ped) {
    return 0;
  }
  if (!GTAVI_NAT(m, IS_PED_DEAD_OR_DYING) ||
      gtavi_ret_bool(GTAVI_ECALL1(m, IS_PED_DEAD_OR_DYING, h, GTAVI_PLAIN, 1))) {
    return 0;
  }
  return 1;
}

GTAVI_SHARED int gtavi_ac_movement_request(int32_t req) {
  return req == GTAVI_ACTOR_REQ_HOLD || req == GTAVI_ACTOR_REQ_FOLLOW ||
         req == GTAVI_ACTOR_REQ_STROLL || req == GTAVI_ACTOR_REQ_WHEEL;
}

GTAVI_SHARED int gtavi_ac_claimed(gtavi_worker_mem* m, uint32_t s) {
  if (!GTAVI_NAT(m, IS_ENTITY_A_MISSION_ENTITY)) {
    return 0;
  }
  if (gtavi_ret_bool(GTAVI_ECALL0(m, IS_ENTITY_A_MISSION_ENTITY, m->actors[s].h, GTAVI_PLAIN))) {
    return 1;
  }
  if (m->actors[s].state != GTAVI_ACTOR_FREE && !m->actors[s].p_claim_wait) {
    m->actors[s].claim_ended = m->actors[s].claim_lost = m->actors[s].passive = 1;
    // Only a press after this observation may start movement on a recovered claim.
    const uint32_t id = m->actors[s].id;
    if (m->ac_req_id == id && gtavi_ac_movement_request(m->ac_req)) {
      m->ac_req = GTAVI_ACTOR_REQ_NONE;
      gtavi_ac_report(m, GTAVI_ACTOR_R_ORDER_UNVERIFIED, id);
    }
    if (m->go_req_actor == id && gtavi_go_job_state(m) == GTAVI_JOB_WAITING) {
      gtavi_go_end(m, GTAVI_GO_R_REFUSED, 0);
    }
    gtavi_ac_disarm_effects(m, s);
    if (m->actors[s].at_wheel || m->actors[s].leaving) {
      gtavi_ac_disarm_wheel(m, s);
    }
  }
  return 0;
}

// Liveness, entity identity (handle, pointer and model), and continued mission-entity ownership:
// never write reversible actor flags, joins, or task cancels unless the original actor is proven.
static int gtavi_ac_current_owner(gtavi_worker_mem* m, uint32_t s) {
  if (!m->actors[s].ptr ||
      gtavi_ac_identity_state(m, m->actors[s].h, m->actors[s].ptr, m->actors[s].model) !=
          GTAVI_AC_ID_SAME) {
    return 0;
  }
  if (!GTAVI_NAT(m, IS_PED_DEAD_OR_DYING) ||
      gtavi_ret_bool(GTAVI_ECALL1(m, IS_PED_DEAD_OR_DYING, m->actors[s].h, GTAVI_PLAIN, 1))) {
    return 0;
  }
  return gtavi_ac_claimed(m, s);
}

GTAVI_SHARED GTAVI_OUTLINE int gtavi_ac_p_actor_owned(gtavi_worker_mem* m, uint32_t s) {
  return !m->actors[s].claim_lost && gtavi_ac_current_owner(m, s);
}

GTAVI_SHARED int gtavi_ac_order_owned(gtavi_worker_mem* m, uint32_t s) {
  return GTAVI_NAT(m, GET_ENTITY_MODEL) && gtavi_ac_current_owner(m, s);
}

GTAVI_SHARED int gtavi_ac_movement_owned(gtavi_worker_mem* m, uint32_t s) {
  return !m->actors[s].claim_lost && !m->actors[s].p_rel_defer && !gtavi_ac_played(m, s) &&
         gtavi_ac_order_owned(m, s);
}

GTAVI_SHARED GTAVI_OUTLINE int gtavi_ac_continuing(gtavi_worker_mem* m, uint32_t s) {
  return !m->actors[s].claim_ended && gtavi_ac_movement_owned(m, s);
}

GTAVI_SHARED int gtavi_ac_commit_movement(gtavi_worker_mem* m, uint32_t s) {
  if (m->actors[s].claim_lost) {
    // The old driver's wait and flags are no longer ours to cancel or undo.
    m->actors[s].wheel_idle = m->actors[s].wheel_set = 0;
    m->actors[s].claim_lost = 0;
  } else if (m->actors[s].wheel_uncertain && !gtavi_ac_wheel_end(m, s)) {
    return 0;  // still owed: the next order or stop ends it
  }
  m->actors[s].wheel_uncertain = 0;
  return 1;
}

// Walk arrival, a failed join and periodic upkeep can all reach Hold without a new press.
// Once the order loses its owner it must not resume just because lookup recovers.
GTAVI_SHARED int gtavi_ac_stand(gtavi_worker_mem* m, uint32_t s) {
  if (m->actors[s].state != GTAVI_ACTOR_HOLDING || m->actors[s].p_stopped ||
      m->actors[s].p_rel_defer || m->release_all || gtavi_all_off_selects(m, GTAVI_RELEASE_STOP)) {
    return 0;
  }
  if (!GTAVI_NAT(m, TASK_STAND_STILL) || !gtavi_ac_movement_owned(m, s)) {
    m->actors[s].state = GTAVI_ACTOR_HOLD_UNCONFIRMED;
    gtavi_ac_report(m, GTAVI_ACTOR_R_ORDER_UNVERIFIED, m->actors[s].id);
    return 0;
  }
  if (!GTAVI_SEND1(m, s, TASK_STAND_STILL, GTAVI_PLAIN, (uint64_t)(int64_t)GTAVI_ACTOR_HOLD_MS)) {
    m->actors[s].since_tick =
        m->tick_count + 1u - GTAVI_ACTOR_HOLD_TICKS;  // due in the next update
    return 0;
  }
  m->actors[s].since_tick = m->tick_count;
  return 1;
}

// Releasing the slot or losing the claim ends permission to write, not the task.
GTAVI_SHARED int gtavi_ac_task_access(gtavi_worker_mem* m, uint32_t s, uint32_t id,
                                      const uint64_t h[2]) {
  if (!GTAVI_NAT(m, DOES_ENTITY_EXIST) || !GTAVI_NAT(m, GET_ENTITY_MODEL)) {
    return GTAVI_AC_TASK_WAIT;
  }
  if (s >= GTAVI_ACTORS_MAX || m->actors[s].state == GTAVI_ACTOR_FREE ||
      m->actors[s].id != id || !gtavi_same_veh(m->actors[s].h, h)) {
    for (uint32_t i = 0; i < GTAVI_ACTOR_DEPARTS; ++i) {
      if (m->ac_departs[i].id == id && gtavi_same_veh(m->ac_departs[i].h, h)) {
        const int state = gtavi_ac_identity_state(m, h, m->ac_departs[i].ptr,
                                                  m->ac_departs[i].model);
        return state == GTAVI_AC_ID_SAME ? GTAVI_AC_TASK_OBSERVE
               : state == GTAVI_AC_ID_GONE ? GTAVI_AC_TASK_GONE : GTAVI_AC_TASK_WAIT;
      }
    }
    return GTAVI_AC_TASK_WAIT;
  }
  if (!m->actors[s].ptr || gtavi_ac_played(m, s) ||
      gtavi_ac_identity_state(m, h, m->actors[s].ptr, m->actors[s].model) != GTAVI_AC_ID_SAME ||
      !GTAVI_NAT(m, IS_PED_DEAD_OR_DYING) ||
      gtavi_ret_bool(GTAVI_ECALL1(m, IS_PED_DEAD_OR_DYING, h, GTAVI_PLAIN, 1))) {
    return GTAVI_AC_TASK_WAIT;
  }
  return !m->actors[s].p_rel_defer && !m->actors[s].claim_lost && gtavi_ac_claimed(m, s)
             ? GTAVI_AC_TASK_OWNED
             : GTAVI_AC_TASK_OBSERVE;
}

GTAVI_SHARED int gtavi_ac_task_settled(int32_t status, uint8_t* admit) {
  if (gtavi_ch_task_active(status)) {
    *admit = 0;
    return 0;
  }
  return !*admit || !--*admit;
}

GTAVI_SHARED void gtavi_ac_p_follow_stop_clear(gtavi_worker_mem* m, const uint64_t h[2]) {
  for (uint32_t i = 0; i < GTAVI_ACTOR_FOLLOW_STOPS; ++i) {
    if (m->ac_follow_stops[i].active && gtavi_same_veh(m->ac_follow_stops[i].h, h)) {
      m->ac_follow_stops[i].active = 0;
    }
  }
}

GTAVI_SHARED GTAVI_OUTLINE int gtavi_ac_p_follow_stopping_for(const gtavi_worker_mem* m,
                                                              const uint64_t h[2]) {
  for (uint32_t i = 0; i < GTAVI_ACTOR_FOLLOW_STOPS; ++i) {
    if (m->ac_follow_stops[i].active && gtavi_same_veh(m->ac_follow_stops[i].h, h)) {
      return 1;
    }
  }
  return 0;
}

static int gtavi_ac_p_follow_stop_queue(gtavi_worker_mem* m, const uint64_t h[2], uint64_t ptr) {
  if (!GTAVI_NAT(m, GET_SCRIPT_TASK_STATUS)) {
    return 0;
  }
  int slot = -1;
  for (uint32_t i = 0; i < GTAVI_ACTOR_FOLLOW_STOPS; ++i) {
    if (m->ac_follow_stops[i].active && gtavi_same_veh(m->ac_follow_stops[i].h, h)) {
      slot = (int)i;
      break;
    }
    if (slot < 0 && !m->ac_follow_stops[i].active) {
      slot = (int)i;
    }
  }
  if (slot < 0) {
    return 0;
  }
  m->ac_follow_stops[slot].h[0] = h[0];
  m->ac_follow_stops[slot].h[1] = h[1];
  m->ac_follow_stops[slot].ptr = ptr;
  m->ac_follow_stops[slot].tick = m->tick_count;
  m->ac_follow_stops[slot].active = 1;
  return 1;
}

static int gtavi_ac_p_follow_send(gtavi_worker_mem* m, uint32_t s, const uint64_t player[2],
                                  uint32_t pace_band) {
  if (!m->ac_p_follow_on || !GTAVI_NAT(m, TASK_FOLLOW_TO_OFFSET_OF_ENTITY)) {
    return 0;
  }
  if (!gtavi_ac_p_actor_owned(m, s)) {
    return 0;
  }
  static const float ox[GTAVI_ACTORS_MAX] = {-1.4f, 1.4f, -2.4f, 2.4f};
  static const float oy[GTAVI_ACTORS_MAX] = {-1.8f, -1.8f, -3.2f, -3.2f};
  const float speed = pace_band >= 3u ? 3.0f : pace_band == 2u ? 2.0f : 1.5f;
  uint64_t* a = m->world_call.args;
  a[2] = player[0];
  a[3] = player[1];
  a[4] = vec_xy(ox[s % GTAVI_ACTORS_MAX], oy[s % GTAVI_ACTORS_MAX]);
  a[5] = f32_bits(0.0f);
  a[6] = f32_bits(speed);
  a[7] = 0xffffffffu;  // infinite timeout (stock: all calls pass -1)
  a[8] = f32_bits(GTAVI_ACTOR_FOLLOW_STOP_RANGE_M);
  a[9] = 0;
  a[10] = 1;  // matches stock callers (0, 1, 0, 0, 0); wrapper reads a[11] and a[13]
  a[11] = 0;
  a[12] = 0;
  a[13] = 0;
  if (!gtavi_send(m, (int)s, GTAVI_N_TASK_FOLLOW_TO_OFFSET_OF_ENTITY, 14, GTAVI_PLAIN)) {
    return 0;
  }
  gtavi_ac_p_follow_stop_clear(m, m->actors[s].h);
  m->actors[s].p_follow_active = 1;
  m->actors[s].p_follow_pace = (uint8_t)pace_band;
  m->actors[s].p_follow_tick = m->tick_count;
  m->ac_p_follow_sends++;
  return 1;
}

GTAVI_SHARED int gtavi_ac_p_follow_start(gtavi_worker_mem* m, uint32_t s,
                                         const uint64_t player[2]) {
  return gtavi_ac_p_follow_send(m, s, player, 2u);
}

GTAVI_SHARED void gtavi_ac_p_commit_misses(gtavi_worker_mem* m, uint32_t missed) {
  const uint32_t stamp = gtavi_ac_p_stamp(m);
  if (missed & GTAVI_AC_P_MASK_FOLLOW) {
    m->ac_p_follow_misses++;
    m->ac_p_follow_unconfirmed_tick = stamp;
  }
  if (missed & GTAVI_AC_P_MASK_COMP) {
    m->ac_p_comp_misses++;
    m->ac_p_comp_unconfirmed_tick = stamp;
  }
  if (missed & GTAVI_AC_P_MASK_FLEE) {
    m->ac_p_flee_misses++;
    m->ac_p_flee_unconfirmed_tick = stamp;
  }
  if (missed & GTAVI_AC_P_MASK_ALLY) {
    m->ac_p_ally_misses++;
    m->ac_p_ally_unconfirmed_tick = stamp;
  }
}

static void gtavi_ac_p_mark_depart_missed(gtavi_worker_mem* m, const uint64_t h[2]) {
  for (uint32_t d = 0; d < GTAVI_ACTOR_DEPARTS; ++d) {
    if ((m->ac_departs[d].outcome == GTAVI_DEPART_PENDING ||
         m->ac_departs[d].p_release_pending == GTAVI_AC_WAIT_REL_UNRESOLVED) &&
        gtavi_same_veh(m->ac_departs[d].h, h)) {
      m->ac_departs[d].p_cleanup_missed = 1;
    }
  }
}

static void gtavi_ac_p_follow_clear_actor(gtavi_worker_mem* m, const uint64_t h[2], uint64_t ptr) {
  for (uint32_t s = 0; s < GTAVI_ACTORS_MAX; ++s) {
    if (m->actors[s].state != GTAVI_ACTOR_FREE && gtavi_same_veh(m->actors[s].h, h) &&
        m->actors[s].ptr == ptr) {
      m->actors[s].p_follow_active = 0;
      m->actors[s].p_follow_pace = 0;
    }
  }
}

// The model recorded for the actor behind h, 0 once they have left the slots.
static uint64_t gtavi_ac_p_follow_model(const gtavi_worker_mem* m, const uint64_t h[2],
                                        uint64_t ptr) {
  for (uint32_t s = 0; s < GTAVI_ACTORS_MAX; ++s) {
    if (m->actors[s].state != GTAVI_ACTOR_FREE && gtavi_same_veh(m->actors[s].h, h) &&
        m->actors[s].ptr == ptr) {
      return m->actors[s].model;
    }
  }
  return 0;
}

static uint32_t gtavi_ac_p_follow_cancel_checked(gtavi_worker_mem* m, uint32_t s, int owned,
                                                 int defer_report, int keep_owed) {
  if (!m->actors[s].p_follow_active) {
    return 0;
  }
  const uint64_t* h = m->actors[s].h;
  if (!keep_owed) {
    m->actors[s].p_follow_active = 0;
  }
  m->actors[s].p_follow_pace = 0;
  if (!owned) {
    if (!defer_report) {
      gtavi_ac_p_commit_misses(m, GTAVI_AC_P_MASK_FOLLOW);
    }
    return GTAVI_AC_P_MASK_FOLLOW;
  }
  if (GTAVI_NAT(m, CANCEL_SCRIPT_TASK)) {
    GTAVI_ECALL2(m, CANCEL_SCRIPT_TASK, h, GTAVI_PLAIN, GTAVI_ACTOR_FOLLOW_TASK, 1);
    m->ac_p_follow_cancels++;
  }
  if (!gtavi_ac_p_follow_stop_queue(m, h, m->actors[s].ptr)) {
    if (!defer_report) {
      gtavi_ac_p_commit_misses(m, GTAVI_AC_P_MASK_FOLLOW);
    }
    return GTAVI_AC_P_MASK_FOLLOW;
  }
  return 0;
}

GTAVI_SHARED void gtavi_ac_p_follow_cancel(gtavi_worker_mem* m, uint32_t s) {
  if (!m->actors[s].p_follow_active || !m->actors[s].p_follow_pace) {
    return;
  }
  // Keep a spawn's cancellation debt across other orders. Zero pace means cancellation
  // was already requested: upkeep must not keep restarting the verification window.
  const int owned = gtavi_ac_p_actor_owned(m, s);
  if (owned && !gtavi_may_send(m, (int)s)) {
    return;  // the pace is kept: asked again
  }
  (void)gtavi_ac_p_follow_cancel_checked(m, s, owned, 0, m->actors[s].spawned);
}

GTAVI_SHARED void gtavi_ac_p_follow_stop_poll_all(gtavi_worker_mem* m) {
  for (uint32_t i = 0; i < GTAVI_ACTOR_FOLLOW_STOPS; ++i) {
    if (!m->ac_follow_stops[i].active || m->ac_follow_stops[i].tick == m->tick_count) {
      continue;
    }
    const uint64_t* h = m->ac_follow_stops[i].h;
    const uint64_t ptr = m->ac_follow_stops[i].ptr;
    if (!m->entity_resolver || !ptr || !GTAVI_NAT(m, DOES_ENTITY_EXIST) ||
        !GTAVI_NAT(m, IS_PED_DEAD_OR_DYING)) {
      m->ac_follow_stops[i].active = 0;
      gtavi_ac_p_commit_misses(m, GTAVI_AC_P_MASK_FOLLOW);
      gtavi_ac_p_mark_depart_missed(m, h);
      continue;
    }
    const int id_state = gtavi_ac_identity_state(m, h, ptr, gtavi_ac_p_follow_model(m, h, ptr));
    if (id_state == GTAVI_AC_ID_UNREADABLE) {
      // Existing but unreadable: keep polling rather than clearing as gone; timeout -> miss.
      if (m->tick_count - m->ac_follow_stops[i].tick >= GTAVI_ACTOR_FOLLOW_STOP_FRAMES) {
        m->ac_follow_stops[i].active = 0;
        gtavi_ac_p_commit_misses(m, GTAVI_AC_P_MASK_FOLLOW);
        gtavi_ac_p_mark_depart_missed(m, h);
      }
      continue;
    }
    if (id_state == GTAVI_AC_ID_GONE ||
        gtavi_ret_bool(GTAVI_ECALL1(m, IS_PED_DEAD_OR_DYING, h, GTAVI_PLAIN, 1))) {
      m->ac_follow_stops[i].active = 0;
      gtavi_ac_p_follow_clear_actor(m, h, ptr);
      continue;
    }
    if (!GTAVI_NAT(m, GET_SCRIPT_TASK_STATUS)) {
      m->ac_follow_stops[i].active = 0;
      gtavi_ac_p_commit_misses(m, GTAVI_AC_P_MASK_FOLLOW);
      gtavi_ac_p_mark_depart_missed(m, h);
      continue;
    }
    const int32_t st = gtavi_ret_i32(
        GTAVI_ECALL2(m, GET_SCRIPT_TASK_STATUS, h, GTAVI_PLAIN, GTAVI_ACTOR_FOLLOW_TASK, 0));
    if (st != 0 && st != 1) {
      m->ac_follow_stops[i].active = 0;
      gtavi_ac_p_follow_clear_actor(m, h, ptr);
    } else if (m->tick_count - m->ac_follow_stops[i].tick >= GTAVI_ACTOR_FOLLOW_STOP_FRAMES) {
      m->ac_follow_stops[i].active = 0;
      gtavi_ac_p_commit_misses(m, GTAVI_AC_P_MASK_FOLLOW);
      gtavi_ac_p_mark_depart_missed(m, h);
    }
  }
}

// Capture baselines and apply any armed follower reliability strands. For a recruit, a spawn and a
// Follow it runs before SET_PED_AS_GROUP_MEMBER, so that Companion's PCF 222 can be in place before
// the 30 m join check; a confirmed join runs it again for what is not set yet. Nothing is mutated
// whose prior state could not be captured and restored.
GTAVI_SHARED void gtavi_ac_p_apply(gtavi_worker_mem* m, uint32_t s, const uint64_t player[2]) {
  if (!m->ac_p_companion_on && !m->ac_p_flee_on && !m->ac_p_ally_on) {
    return;
  }
  if (m->actors[s].claim_ended || !gtavi_ac_p_actor_owned(m, s) || !gtavi_may_send(m, (int)s)) {
    return;
  }
  const uint64_t* h = m->actors[s].h;
  if (m->ac_p_companion_on && !m->actors[s].p_comp_held && GTAVI_NAT(m, GET_PED_CONFIG_FLAG) &&
      GTAVI_NAT(m, SET_PED_CONFIG_FLAG)) {
    m->actors[s].p_pcf222_before = (uint8_t)gtavi_ret_bool(
        GTAVI_ECALL1(m, GET_PED_CONFIG_FLAG, h, GTAVI_PLAIN, GTAVI_PED_FLAG_NEVER_LEAVES_GROUP));
    m->actors[s].p_pcf121_before = (uint8_t)gtavi_ret_bool(
        GTAVI_ECALL1(m, GET_PED_CONFIG_FLAG, h, GTAVI_PLAIN, GTAVI_PED_FLAG_COMPANION_AI_SUPPORT));
    m->actors[s].p_pcf98_before = (uint8_t)gtavi_ret_bool(
        GTAVI_ECALL1(m, GET_PED_CONFIG_FLAG, h, GTAVI_PLAIN, GTAVI_PED_FLAG_DISABLE_TALK_TO));
    GTAVI_SEND2(m, s, SET_PED_CONFIG_FLAG, GTAVI_PLAIN, GTAVI_PED_FLAG_NEVER_LEAVES_GROUP, 1);
    GTAVI_SEND2(m, s, SET_PED_CONFIG_FLAG, GTAVI_PLAIN, GTAVI_PED_FLAG_COMPANION_AI_SUPPORT, 1);
    GTAVI_SEND2(m, s, SET_PED_CONFIG_FLAG, GTAVI_PLAIN, GTAVI_PED_FLAG_DISABLE_TALK_TO, 1);
    m->actors[s].p_comp_held = 1;
    if (!m->ac_p120_held && player) {
      const uint64_t g_ped = gtavi_player_ped_ptr(m);
      const uint64_t p_ped =
          g_ped ? g_ped : (m->entity_resolver ? gtavi_entity_addr(m, player) : 0u);
      if (gtavi_ac_p_saved_ped_alive(m, player, p_ped)) {
        m->ac_p120_before = (uint8_t)gtavi_ret_bool(GTAVI_ECALL1(
            m, GET_PED_CONFIG_FLAG, player, GTAVI_PLAIN, GTAVI_PED_FLAG_COMPANION_AI_ANALYSIS));
        m->ac_p120_ped = p_ped;
        m->ac_p120_h[0] = player[0];
        m->ac_p120_h[1] = player[1];
        GTAVI_ECALL2(m, SET_PED_CONFIG_FLAG, player, GTAVI_PLAIN,
                     GTAVI_PED_FLAG_COMPANION_AI_ANALYSIS, 1);
        m->ac_p120_held = 1;
        m->ac_p120_sets++;
      }
    }
  }
  if (m->ac_p_flee_on && !m->actors[s].p_flee_held) {
    uint8_t rm = 0, rf = 0, rk = 0, rb = 0;
    // Under Bodyguard the game holds Bodyguard's own values: only the originals it saved count.
    if (m->actors[s].bodyguard) {
      rm = m->actors[s].p_bg_orig_saved;
      rf = m->actors[s].p_flee2_before;
      rk = m->actors[s].p_keep_before;
      rb = m->actors[s].p_block_before;
    } else {
      (void)gtavi_ac_p_read_flee_bits(m, h, &rm, &rf, &rk, &rb);
    }
    uint8_t owned = 0;
    if ((rm & 1u) && GTAVI_NAT(m, SET_PED_FLEE_ATTRIBUTES)) {
      m->actors[s].p_flee2_before = rf;
      GTAVI_SEND2(m, s, SET_PED_FLEE_ATTRIBUTES, GTAVI_PLAIN, 2, 1);
      owned |= 1u;
    }
    if ((rm & 4u) && GTAVI_NAT(m, SET_BLOCKING_OF_NON_TEMPORARY_EVENTS)) {
      m->actors[s].p_block_before = rb;
      GTAVI_SEND1(m, s, SET_BLOCKING_OF_NON_TEMPORARY_EVENTS, GTAVI_PLAIN, 1);
      owned |= 4u;
    }
    if ((rm & 2u) && GTAVI_NAT(m, SET_PED_KEEP_TASK)) {
      m->actors[s].p_keep_before = rk;
      GTAVI_SEND1(m, s, SET_PED_KEEP_TASK, GTAVI_PLAIN, 1);
      owned |= 2u;
    }
    if (owned) {
      m->actors[s].p_flee_mask = owned;
      m->actors[s].p_flee_held = 1;
    }
  }
  if (m->ac_p_ally_on && !m->actors[s].p_ally_held && GTAVI_NAT(m, GET_PED_CONFIG_FLAG) &&
      GTAVI_NAT(m, SET_PED_CONFIG_FLAG) && GTAVI_NAT(m, GET_PED_RELATIONSHIP_GROUP_HASH) &&
      GTAVI_NAT(m, SET_PED_RELATIONSHIP_GROUP_HASH)) {
    m->actors[s].p_pcf96_before = (uint8_t)gtavi_ret_bool(
        GTAVI_ECALL1(m, GET_PED_CONFIG_FLAG, h, GTAVI_PLAIN, GTAVI_PED_FLAG_DONT_BEHAVE_LIKE_LAW));
    m->actors[s].p_pcf77_before = (uint8_t)gtavi_ret_bool(
        GTAVI_ECALL1(m, GET_PED_CONFIG_FLAG, h, GTAVI_PLAIN, GTAVI_PED_FLAG_LAW_77));
    m->actors[s].p_rel_before =
        m->actors[s].bodyguard
            ? m->actors[s].bg_group
            : (uint32_t)GTAVI_ECALL0(m, GET_PED_RELATIONSHIP_GROUP_HASH, h, GTAVI_PLAIN);
    m->actors[s].p_rel_def_before =
        GTAVI_NAT(m, GET_PED_RELATIONSHIP_GROUP_DEFAULT_HASH)
            ? (uint32_t)GTAVI_ECALL0(m, GET_PED_RELATIONSHIP_GROUP_DEFAULT_HASH, h, GTAVI_PLAIN)
            : 0u;
    GTAVI_SEND2(m, s, SET_PED_CONFIG_FLAG, GTAVI_PLAIN, GTAVI_PED_FLAG_DONT_BEHAVE_LIKE_LAW, 1);
    GTAVI_SEND2(m, s, SET_PED_CONFIG_FLAG, GTAVI_PLAIN, GTAVI_PED_FLAG_LAW_77, 0);
    GTAVI_SEND1(m, s, SET_PED_RELATIONSHIP_GROUP_HASH, GTAVI_PINNED, GTAVI_REL_PLAYER_ALLY);
    if (GTAVI_NAT(m, SET_PED_RELATIONSHIP_GROUP_DEFAULT_HASH) &&
        GTAVI_NAT(m, GET_PED_RELATIONSHIP_GROUP_DEFAULT_HASH)) {
      GTAVI_SEND1(m, s, SET_PED_RELATIONSHIP_GROUP_DEFAULT_HASH, GTAVI_PLAIN,
                  GTAVI_REL_PLAYER_ALLY);
    }
    m->actors[s].p_ally_held = 1;
  }
}

GTAVI_SHARED uint32_t gtavi_ac_p_held_mask(const gtavi_worker_mem* m, uint32_t s) {
  uint32_t mask = 0;
  if (m->actors[s].p_follow_active) mask |= GTAVI_AC_P_MASK_FOLLOW;
  if (m->actors[s].p_comp_held) mask |= GTAVI_AC_P_MASK_COMP;
  if (m->actors[s].p_flee_held) mask |= GTAVI_AC_P_MASK_FLEE;
  if (m->actors[s].p_ally_held) mask |= GTAVI_AC_P_MASK_ALLY;
  return mask;
}

// What the menu has set on them that a release would put back.
GTAVI_SHARED int gtavi_ac_carries(const gtavi_worker_mem* m, uint32_t s) {
  return gtavi_ac_p_held_mask(m, s) || m->actors[s].protected_on || m->actors[s].bodyguard ||
         m->actors[s].fight_style || m->actors[s].drunk_stage || m->actors[s].front_on ||
         m->actors[s].armed || m->actors[s].wheel_set || m->actors[s].wheel_idle;
}

GTAVI_SHARED int gtavi_ac_walking(const gtavi_worker_mem* m, uint32_t s) {
  return m->go_state != GTAVI_GO_S_IDLE && m->go_actor == m->actors[s].id;
}

// Stop keeps the spawn but suppresses Hold upkeep. Read the remaining work for this
// person, not the batch result, which can describe someone else and expires.
GTAVI_SHARED uint32_t gtavi_ac_order_state(const gtavi_worker_mem* m, uint32_t s) {
  if (m->actors[s].spawned &&
      (m->actors[s].p_stopped || m->actors[s].state == GTAVI_ACTOR_STOPPING ||
       m->actors[s].state == GTAVI_ACTOR_IDLE)) {
    if (gtavi_ac_walking(m, s)) {
      const int overdue = m->go_state == GTAVI_GO_S_DRAIN_START &&
                          m->tick_count - m->actors[s].since_tick >= GTAVI_GO_RELEASE_FRAMES;
      return overdue || m->go_state == GTAVI_GO_S_UNRESOLVED ? GTAVI_ACTOR_STOP_INCOMPLETE
                                                             : GTAVI_ACTOR_STOPPING;
    }
    if (m->actors[s].strolling) {
      return m->tick_count - m->actors[s].since_tick < GTAVI_ACTOR_FOLLOW_STOP_FRAMES
                 ? GTAVI_ACTOR_STOPPING
                 : GTAVI_ACTOR_STOP_INCOMPLETE;
    }
  }
  if (m->actors[s].p_stopped && m->actors[s].wheel_uncertain) {
    return GTAVI_ACTOR_WHEEL_UNCONFIRMED;
  }
  if (!m->actors[s].p_stopped) {
    if (m->actors[s].spawned &&
        (m->actors[s].state == GTAVI_ACTOR_HOLDING || m->actors[s].state == GTAVI_ACTOR_IDLE) &&
        m->actors[s].p_follow_active && !m->actors[s].p_follow_pace) {
      return gtavi_ac_p_follow_stopping_for(m, m->actors[s].h) ? GTAVI_ACTOR_STOPPING
                                                               : GTAVI_ACTOR_STOP_INCOMPLETE;
    }
    if (m->actors[s].strolling && m->actors[s].stroll_wait) {
      return GTAVI_ACTOR_STROLL_STARTING;
    }
    return m->actors[s].state;
  }
  if (gtavi_ac_p_follow_stopping_for(m, m->actors[s].h)) {
    return GTAVI_ACTOR_STOPPING;
  }
  return gtavi_ac_p_held_mask(m, s) ||
                 (gtavi_ac_p_any_armed(m) && (m->actors[s].group[0] || m->actors[s].group[1]))
             ? GTAVI_ACTOR_STOP_INCOMPLETE
             : GTAVI_ACTOR_STOPPED;
}

// A new movement order may recover a verified person, but must not also
// reauthorize another order's cleanup or restore an earlier owner's flags.
GTAVI_SHARED int gtavi_ac_fresh_order(gtavi_worker_mem* m, uint32_t s) {
  if (m->actors[s].p_rel_defer || m->actors[s].p_claim_wait) {
    return 0;
  }
  if (m->actors[s].claim_lost &&
      (gtavi_ac_p_held_mask(m, s) || (m->anim_state && m->anim_target == m->actors[s].id) ||
       (m->sc_state && m->sc_target == m->actors[s].id) ||
       m->actors[s].fight_style || m->actors[s].drunk_stage || m->actors[s].front_on ||
       m->actors[s].armed || m->actors[s].strolling || gtavi_ac_walking(m, s) ||
       gtavi_ch_driving_slot(m, s) || gtavi_atk_busy(m, m->actors[s].id) ||
       (m->face_state && m->face_actor == m->actors[s].id))) {
    return 0;
  }
  return gtavi_ac_order_owned(m, s);
}

GTAVI_SHARED int32_t gtavi_ac_order_block(const gtavi_worker_mem* m, uint32_t s) {
  const uint32_t state = gtavi_ac_order_state(m, s);
  return state == GTAVI_ACTOR_STOPPING          ? GTAVI_ACTOR_R_STOPPING
         : state == GTAVI_ACTOR_STOP_INCOMPLETE ? GTAVI_ACTOR_R_STOP_INCOMPLETE
                                                 : GTAVI_ACTOR_R_NONE;
}

GTAVI_SHARED int gtavi_ac_p_strict_actor(const gtavi_worker_mem* m, uint32_t s) {
  // Bound and deferred operations recheck identity even after this tick's liveness pass.
  return m->actors[s].spawned || (m->ac_group_setup_fn && !m->actors[s].animal) ||
         m->actors[s].lookup_gap ||
         m->actors[s].p_claim_wait || m->actors[s].p_rel_defer || gtavi_ac_p_any_armed(m) ||
         gtavi_ac_p_held_mask(m, s) != 0;
}

GTAVI_SHARED void gtavi_ac_p_report_skipped(gtavi_worker_mem* m, uint32_t s) {
  const uint32_t held = gtavi_ac_p_held_mask(m, s);
  if (!held) {
    return;
  }
  gtavi_ac_p_commit_misses(m, held);
  m->actors[s].p_follow_active = m->actors[s].p_follow_pace = 0;
  m->actors[s].p_comp_held = m->actors[s].p_flee_held = m->actors[s].p_flee_mask = 0;
  m->actors[s].p_ally_held = m->actors[s].p_bg_orig_saved = 0;
}

// Single shared release path for one actor's reversible strands (Stop, Dismiss, Turn Off All,
// Restore All, retirement, character switch, Play As, delete, failed Follow). Returns the bitmask
// of strands whose restore was refused, skipped, or unverified.
GTAVI_SHARED uint32_t gtavi_ac_p_release_actor(gtavi_worker_mem* m, uint32_t s, uint32_t scope,
                                               int defer_report, int keep_owed) {
  const uint32_t held = gtavi_ac_p_held_mask(m, s) & scope;
  if (!held) {
    return 0;
  }
  if (!gtavi_ac_p_actor_owned(m, s)) {
    if (!keep_owed) {
      if (held & GTAVI_AC_P_MASK_FOLLOW) {
        m->actors[s].p_follow_active = m->actors[s].p_follow_pace = 0;
      }
      if (held & GTAVI_AC_P_MASK_COMP) m->actors[s].p_comp_held = 0;
      if (held & GTAVI_AC_P_MASK_FLEE) gtavi_ac_flee_let_go(m, s);
      if (held & GTAVI_AC_P_MASK_ALLY) m->actors[s].p_ally_held = 0;
    }
    if (!defer_report) {
      gtavi_ac_p_commit_misses(m, held);
    }
    return held;
  }
  const uint64_t* h = m->actors[s].h;
  uint32_t missed = 0;
  if (held & GTAVI_AC_P_MASK_FOLLOW) {
    missed |= gtavi_ac_p_follow_cancel_checked(m, s, 1, defer_report, keep_owed);
  }
  if (held & GTAVI_AC_P_MASK_ALLY) {
    const int b96 = m->actors[s].p_pcf96_before ? 1 : 0;
    const int b77 = m->actors[s].p_pcf77_before ? 1 : 0;
    // Under Bodyguard the relationship group is Bodyguard's to put back.
    const int have_rel = !m->actors[s].bodyguard;
    const int have_def = GTAVI_NAT(m, SET_PED_RELATIONSHIP_GROUP_DEFAULT_HASH) &&
                         GTAVI_NAT(m, GET_PED_RELATIONSHIP_GROUP_DEFAULT_HASH);
    GTAVI_ECALL2(m, SET_PED_CONFIG_FLAG, h, GTAVI_PLAIN, GTAVI_PED_FLAG_DONT_BEHAVE_LIKE_LAW, b96);
    GTAVI_ECALL2(m, SET_PED_CONFIG_FLAG, h, GTAVI_PLAIN, GTAVI_PED_FLAG_LAW_77, b77);
    if (have_rel) {
      GTAVI_ECALL1(m, SET_PED_RELATIONSHIP_GROUP_HASH, h, GTAVI_PINNED, m->actors[s].p_rel_before);
    }
    if (have_def) {
      GTAVI_ECALL1(m, SET_PED_RELATIONSHIP_GROUP_DEFAULT_HASH, h, GTAVI_PLAIN,
                   m->actors[s].p_rel_def_before);
    }
    int ok = gtavi_ret_bool(GTAVI_ECALL1(m, GET_PED_CONFIG_FLAG, h, GTAVI_PLAIN,
                                         GTAVI_PED_FLAG_DONT_BEHAVE_LIKE_LAW)) == b96 &&
             gtavi_ret_bool(GTAVI_ECALL1(m, GET_PED_CONFIG_FLAG, h, GTAVI_PLAIN,
                                         GTAVI_PED_FLAG_LAW_77)) == b77;
    if (have_rel) {
      ok = ok && (uint32_t)GTAVI_ECALL0(m, GET_PED_RELATIONSHIP_GROUP_HASH, h, GTAVI_PLAIN) ==
                     m->actors[s].p_rel_before;
    }
    if (have_def) {
      ok = ok &&
           (uint32_t)GTAVI_ECALL0(m, GET_PED_RELATIONSHIP_GROUP_DEFAULT_HASH, h, GTAVI_PLAIN) ==
               m->actors[s].p_rel_def_before;
    }
    if (ok) {
      m->ac_p_ally_restores++;
      m->actors[s].p_ally_held = 0;
    } else {
      missed |= GTAVI_AC_P_MASK_ALLY;
      if (!keep_owed) {
        m->actors[s].p_ally_held = 0;
      }
    }
  }
  if (held & GTAVI_AC_P_MASK_FLEE) {
    const int bg = m->actors[s].bodyguard != 0;
    const uint8_t fm = m->actors[s].p_flee_mask;
    const int bf = m->actors[s].p_flee2_before ? 1 : 0;
    const int bk = bg ? 0 : (m->actors[s].p_keep_before ? 1 : 0);
    const int bb = m->actors[s].p_block_before ? 1 : 0;
    if (!bg && (fm & 1u)) {
      GTAVI_ECALL2(m, SET_PED_FLEE_ATTRIBUTES, h, GTAVI_PLAIN, 2, bf);
    }
    if (fm & 2u) {
      GTAVI_ECALL1(m, SET_PED_KEEP_TASK, h, GTAVI_PLAIN, bk);
    }
    if (!bg && (fm & 4u)) {
      GTAVI_ECALL1(m, SET_BLOCKING_OF_NON_TEMPORARY_EVENTS, h, GTAVI_PLAIN, bb);
    }
    uint8_t am = 0, af = 0, ak = 0, ab = 0;
    (void)gtavi_ac_p_read_flee_bits(m, h, &am, &af, &ak, &ab);
    const uint8_t check_fm = bg ? (uint8_t)(fm & 2u) : fm;
    int ok = (am & check_fm) == check_fm;
    if (!bg && (fm & 1u)) ok = ok && (af == bf);
    if (fm & 2u) ok = ok && (ak == bk);
    if (!bg && (fm & 4u)) ok = ok && (ab == bb);
    if (ok) {
      m->ac_p_flee_restores++;
      gtavi_ac_flee_let_go(m, s);
    } else {
      missed |= GTAVI_AC_P_MASK_FLEE;
      if (!keep_owed) {
        gtavi_ac_flee_let_go(m, s);
      }
    }
  }
  if (held & GTAVI_AC_P_MASK_COMP) {
    const int b222 = m->actors[s].p_pcf222_before ? 1 : 0;
    const int b121 = m->actors[s].p_pcf121_before ? 1 : 0;
    const int b98 = m->actors[s].p_pcf98_before ? 1 : 0;
    GTAVI_ECALL2(m, SET_PED_CONFIG_FLAG, h, GTAVI_PLAIN, GTAVI_PED_FLAG_NEVER_LEAVES_GROUP, b222);
    GTAVI_ECALL2(m, SET_PED_CONFIG_FLAG, h, GTAVI_PLAIN, GTAVI_PED_FLAG_COMPANION_AI_SUPPORT, b121);
    GTAVI_ECALL2(m, SET_PED_CONFIG_FLAG, h, GTAVI_PLAIN, GTAVI_PED_FLAG_DISABLE_TALK_TO, b98);
    const int ok = gtavi_ret_bool(GTAVI_ECALL1(m, GET_PED_CONFIG_FLAG, h, GTAVI_PLAIN,
                                               GTAVI_PED_FLAG_NEVER_LEAVES_GROUP)) == b222 &&
                   gtavi_ret_bool(GTAVI_ECALL1(m, GET_PED_CONFIG_FLAG, h, GTAVI_PLAIN,
                                               GTAVI_PED_FLAG_COMPANION_AI_SUPPORT)) == b121 &&
                   gtavi_ret_bool(GTAVI_ECALL1(m, GET_PED_CONFIG_FLAG, h, GTAVI_PLAIN,
                                               GTAVI_PED_FLAG_DISABLE_TALK_TO)) == b98;
    if (ok) {
      m->ac_p_comp_restores++;
      m->actors[s].p_comp_held = 0;
    } else {
      missed |= GTAVI_AC_P_MASK_COMP;
      if (!keep_owed) {
        m->actors[s].p_comp_held = 0;
      }
    }
  }
  if (!defer_report && (missed & ~GTAVI_AC_P_MASK_FOLLOW)) {
    gtavi_ac_p_commit_misses(m, missed & ~GTAVI_AC_P_MASK_FOLLOW);
  }
  return missed;
}

static int gtavi_ac_p_sep_slot0(const gtavi_worker_mem* m, const uint8_t** ptr_out,
                                float* sep_out) {
  if (!m->ac_group_table) {
    return 0;
  }
  const uint8_t* g0 = ((const uint8_t* const*)(uintptr_t)m->ac_group_table)[0];
  if (!g0) {
    return 0;
  }
  const float sep = *(const float*)(g0 + GTAVI_PED_GROUP_SEPARATION_OFF);
  if (!(sep > 0.0f) || sep != sep) {
    return 0;
  }
  if (ptr_out) *ptr_out = g0;
  if (sep_out) *sep_out = sep;
  return 1;
}

// Player-side and group-side holds outlive the actor table so retirement, Turn Off All, Restore
// All, disappearance of the last actor, Play As, and character switches restore the original owner.
GTAVI_SHARED void gtavi_ac_p_player_step(gtavi_worker_mem* m) {
  if (!m->ac_p120_held && !m->ac_sep_held) {
    return;
  }
  int any_comp = 0;
  for (uint32_t i = 0; i < GTAVI_ACTORS_MAX; ++i) {
    if (m->actors[i].state != GTAVI_ACTOR_FREE && !gtavi_ac_played(m, i)) {
      any_comp |= m->actors[i].p_comp_held != 0;
    }
  }
  const uint64_t ped = gtavi_player_ped_ptr(m);
  if (m->ac_p120_held &&
      (m->release_all || !any_comp || (ped && m->ac_p120_ped && ped != m->ac_p120_ped))) {
    const int before = m->ac_p120_before ? 1 : 0;
    if (gtavi_ac_p_saved_ped_alive(m, m->ac_p120_h, m->ac_p120_ped) &&
        GTAVI_NAT(m, SET_PED_CONFIG_FLAG) && GTAVI_NAT(m, GET_PED_CONFIG_FLAG)) {
      GTAVI_ECALL2(m, SET_PED_CONFIG_FLAG, m->ac_p120_h, GTAVI_PLAIN,
                   GTAVI_PED_FLAG_COMPANION_AI_ANALYSIS, before);
      if (gtavi_ret_bool(GTAVI_ECALL1(m, GET_PED_CONFIG_FLAG, m->ac_p120_h, GTAVI_PLAIN,
                                      GTAVI_PED_FLAG_COMPANION_AI_ANALYSIS)) == before) {
        m->ac_p120_restores++;
      } else {
        m->ac_p120_misses++;
        m->ac_p_comp_unconfirmed_tick = gtavi_ac_p_stamp(m);
      }
    } else {
      m->ac_p120_misses++;
      m->ac_p_comp_unconfirmed_tick = gtavi_ac_p_stamp(m);
    }
    m->ac_p120_held = 0;
  }
  if (m->ac_sep_held &&
      (m->release_all || !any_comp || (ped && m->ac_p120_ped && ped != m->ac_p120_ped))) {
    const float want = m->ac_sep_before;
    const uint8_t* g0 = 0;
    float cur = 0.0f;
    int verified = 0;
    // Require exact CPedGroup* identity before writing or verifying: never overwrite a replacement
    // group with the previous group's saved baseline.
    if (gtavi_ac_p_sep_slot0(m, &g0, &cur) && (uint64_t)(uintptr_t)g0 == m->ac_sep_ptr &&
        want > 0.0f && want == want) {
      if (GTAVI_NAT(m, SET_GROUP_SEPARATION_RANGE)) {
        GTAVI_ECALL1(m, SET_GROUP_SEPARATION_RANGE, m->ac_sep_group, GTAVI_PINNED, f32_bits(want));
      }
      const uint8_t* g0_after = 0;
      float after = 0.0f;
      verified = gtavi_ac_p_sep_slot0(m, &g0_after, &after) &&
                 (uint64_t)(uintptr_t)g0_after == m->ac_sep_ptr &&
                 gtavi_absf(after - want) <= 0.1f;
    }
    if (verified) {
      m->ac_sep_restores++;
    } else {
      m->ac_sep_misses++;
      m->ac_p_comp_unconfirmed_tick = gtavi_ac_p_stamp(m);
    }
    m->ac_sep_held = 0;
    m->ac_sep_ptr = 0;
    m->ac_sep_before = 0.0f;
  }
}

// 0 = refused: they are the player now, and what they carry is still theirs.
GTAVI_SHARED int gtavi_ac_p_release_slot(gtavi_worker_mem* m, uint32_t s) {
  if (s >= GTAVI_ACTORS_MAX || m->actors[s].state == GTAVI_ACTOR_FREE) {
    return 1;
  }
  if (!gtavi_ac_p_held_mask(m, s)) {
    return 1;
  }
  const int scope = gtavi_guard_open(m, (int)s);
  (void)gtavi_ac_p_release_actor(m, s, GTAVI_AC_P_MASK_ALL, 0, 0);
  if (gtavi_guard_close(m, scope)) {
    return 0;
  }
  gtavi_ac_p_player_step(m);
  return 1;
}

// What a Follow that did not work out had just put on them goes back; refused, it stays for the
// next stop or release.
GTAVI_SHARED void gtavi_ac_p_undo_join(gtavi_worker_mem* m, uint32_t s) {
  const uint32_t added = m->actors[s].p_join_added;
  m->actors[s].p_join_added = 0;
  if (added) {
    const int scope = gtavi_guard_open(m, (int)s);
    (void)gtavi_ac_p_release_actor(m, s, added, 0, 1);
    gtavi_guard_close(m, scope);
    gtavi_ac_p_player_step(m);
  }
}

GTAVI_SHARED void gtavi_ac_p_sep_apply(gtavi_worker_mem* m, const uint64_t group[2]) {
  if (!m->ac_p_companion_on || !GTAVI_NAT(m, SET_GROUP_SEPARATION_RANGE) ||
      (!group[0] && !group[1])) {
    return;
  }
  const uint8_t* g0 = 0;
  float cur = 0.0f;
  if (!gtavi_ac_p_sep_slot0(m, &g0, &cur)) {
    return;  // never overwrite an uncaptured separation baseline
  }
  if (!m->ac_sep_held) {
    m->ac_sep_before = cur;
    m->ac_sep_ptr = (uint64_t)(uintptr_t)g0;
    m->ac_sep_group[0] = group[0];
    m->ac_sep_group[1] = group[1];
    GTAVI_ECALL1(m, SET_GROUP_SEPARATION_RANGE, group, GTAVI_PINNED,
                 f32_bits(GTAVI_PED_GROUP_SEPARATION_WIDE_M));
    m->ac_sep_held = 1;
    m->ac_sep_sets++;
  }
}

GTAVI_SHARED void gtavi_ac_p_follow_step(gtavi_worker_mem* m, uint32_t i, const uint64_t* player,
                                         float dist, int upkeep_paused) {
  if (upkeep_paused || m->actors[i].boarding ||
      m->actors[i].at_wheel || m->actors[i].leaving || m->actors[i].going ||
      m->actors[i].strolling || gtavi_actor_attacker(m) == m->actors[i].id) {
    return;
  }
  if (!gtavi_ac_p_actor_owned(m, i) || !gtavi_may_send(m, (int)i)) {
    return;
  }
  const uint64_t* h = m->actors[i].h;
  int member = (m->actors[i].group[0] || m->actors[i].group[1]) ? gtavi_ac_member(m, i) : 0;
  // Keep group membership opportunistically so stock vehicle boarding remains active when slot 0 is
  // healthy, respecting the wanted/leader gate whenever regroup is armed.
  if (!m->actors[i].bodyguard && !member &&
      (!m->ac_group_setup_fn ||
       (!m->ac_rg_wait && !m->ac_rg_ready && gtavi_ac_rg_gate(m, player) == GTAVI_ACTOR_R_NONE)) &&
      m->tick_count - m->actors[i].rejoin_tick >= GTAVI_ACTOR_REJOIN_TICKS &&
      !(GTAVI_NAT(m, IS_PED_IN_COMBAT) &&
        gtavi_ret_bool(GTAVI_ECALL2(m, IS_PED_IN_COMBAT, player, GTAVI_PLAIN, 0, 0)))) {
    m->actors[i].rejoin_tick = m->tick_count;
    uint64_t group[2];
    gtavi_ped_group(m, player, group);
    if (group[0] || group[1]) {
      if (m->actors[i].p_comp_held) {
        gtavi_ac_p_sep_apply(m, group);
      }
      m->actors[i].group[0] = group[0];
      m->actors[i].group[1] = group[1];
      GTAVI_SEND2(m, i, SET_PED_AS_GROUP_MEMBER, GTAVI_PINNED, group[0], group[1]);
      m->ac_rejoins++;
    }
  }
  if (!gtavi_ped_on_foot(m, h)) {
    return;
  }
  // When the player is seated in a vehicle and the actor is a confirmed group member, stock
  // boarding owns movement: cancel any running task 68 and suppress re-submission.
  if (member && !gtavi_ped_on_foot(m, player)) {
    if (m->actors[i].p_follow_active) {
      gtavi_ac_p_follow_cancel(m, i);
    }
    return;
  }
  if (m->actors[i].bodyguard && GTAVI_NAT(m, IS_PED_IN_COMBAT) &&
      gtavi_ret_bool(GTAVI_ECALL2(m, IS_PED_IN_COMBAT, h, GTAVI_PLAIN, 0, 0))) {
    return;  // never interrupt active bodyguard combat
  }
  const float pspd = GTAVI_NAT(m, GET_ENTITY_SPEED)
                         ? bits_f32((uint32_t)GTAVI_ECALL0(m, GET_ENTITY_SPEED, player, GTAVI_PLAIN))
                         : 0.0f;
  const uint32_t want_pace = (dist > 12.0f || pspd > 4.5f) ? 3u
                             : (dist > 5.0f || pspd > 2.2f) ? 2u
                                                            : 1u;
  int task_on = m->actors[i].p_follow_active != 0;
  if (task_on && GTAVI_NAT(m, GET_SCRIPT_TASK_STATUS)) {
    const int32_t st = gtavi_ret_i32(
        GTAVI_ECALL2(m, GET_SCRIPT_TASK_STATUS, h, GTAVI_PLAIN, GTAVI_ACTOR_FOLLOW_TASK, 0));
    task_on = st == 0 || st == 1;
  }
  const uint32_t age = m->tick_count - m->actors[i].p_follow_tick;
  const int pace_changed = want_pace != (uint32_t)m->actors[i].p_follow_pace &&
                           age >= GTAVI_ACTOR_FOLLOW_PACE_TICKS;
  const int stalled = dist > 5.0f && m->actors[i].p_follow_last_dist >= 0.0f &&
                      gtavi_absf(dist - m->actors[i].p_follow_last_dist) < 0.3f &&
                      age >= GTAVI_ACTOR_FOLLOW_STALL_TICKS;
  if (!m->actors[i].p_follow_active || !task_on || pace_changed || stalled) {
    (void)gtavi_ac_p_follow_send(m, i, player, want_pace);
  }
  m->actors[i].p_follow_last_dist = dist;
}
