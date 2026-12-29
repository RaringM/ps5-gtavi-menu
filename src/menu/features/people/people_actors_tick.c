// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) RaringM
// The people with you: their turn in the worker's tick. It carries out the one pending request
// (recruiting, or an order to one of them or to all), keeps bodyguards and orders going, and stops
// it all for Turn Off All, a character change and retirement. The helpers for the group are in
// people_group.c, for releases in people_release.c, for following and what is set on somebody in
// people_follow.c, for seats and rides in people_ride.c and for group orders in people_orders.c.
#include "menu/core/worker_internal.h"
#include "menu/features/people/people.h"
#include "menu/features/player/player.h"
#include "menu/features/spawning/spawning.h"
#include "menu/features/weapons/weapons.h"

// Animal companions: 1 when c reads as an animal (GET_IS_ANIMAL; 0 when the native is not bound, so
// nothing changes for a build without it).
GTAVI_SHARED int gtavi_ac_is_animal(gtavi_worker_mem* m, const uint64_t c[2]) {
  return GTAVI_NAT(m, GET_IS_ANIMAL) && (c[0] || c[1]) &&
         gtavi_ret_bool(GTAVI_ECALL0(m, GET_IS_ANIMAL, c, GTAVI_PLAIN));
}

// Make Companion: the recruit filters that still apply to a chosen animal (existence and the
// player were checked before the human test): out of any vehicle, alive, and no script's (a story
// animal or ours).
static int32_t gtavi_ac_animal_refusal(gtavi_worker_mem* m, const uint64_t c[2]) {
  // An animal riding in a vehicle (the stock dominant form 0, 0, 1; plain) waits until it is out.
  if (GTAVI_NAT(m, IS_PED_IN_ANY_VEHICLE) &&
      gtavi_ret_bool(GTAVI_ECALL3(m, IS_PED_IN_ANY_VEHICLE, c, GTAVI_PLAIN, 0, 0, 1))) {
    return GTAVI_ACTOR_R_NOT_ON_FOOT;
  }
  if (gtavi_ret_bool(GTAVI_ECALL1(m, IS_PED_DEAD_OR_DYING, c, GTAVI_PLAIN, 1))) {
    return GTAVI_ACTOR_R_DEAD;
  }
  if (gtavi_ret_bool(GTAVI_ECALL0(m, IS_ENTITY_A_MISSION_ENTITY, c, GTAVI_PLAIN))) {
    return GTAVI_ACTOR_R_TAKEN;
  }
  if (!gtavi_ped_comp_present(m, c, m->ped_comp_lookup_fn)) {
    return GTAVI_ACTOR_R_REFUSED;
  }
  return GTAVI_ACTOR_R_NONE;
}

// Find, check and claim a candidate. Later ticks check the claim, and the join or Follow.
static void gtavi_ac_recruit(gtavi_worker_mem* m, int32_t src) {
  uint64_t player[2], group[2];
  float pxyz[3];
  const int have_player = gtavi_ac_follow_player(m, player);
  const int32_t blocked = gtavi_ac_rg_gate(m, player);
  if (blocked != GTAVI_ACTOR_R_NONE) {
    gtavi_ac_report(m, blocked, 0);
    return;
  }
  if (!have_player || !gtavi_entity_xyz(m, player, pxyz)) {
    gtavi_ac_report(m, GTAVI_ACTOR_R_NO_ONE, 0);
    return;
  }
  int free_slot = -1;
  for (uint32_t i = 0; i < GTAVI_ACTORS_MAX && free_slot < 0; ++i) {
    if (m->actors[i].state == GTAVI_ACTOR_FREE) {
      free_slot = (int)i;
    }
  }
  if (free_slot < 0) {
    gtavi_ac_report(m, GTAVI_ACTOR_R_FULL, 0);
    return;
  }
  if (!gtavi_ac_record_room(m) || m->psp_state != GTAVI_PSP_IDLE) {
    gtavi_ac_report(m, GTAVI_ACTOR_R_BUSY, 0);
    return;
  }
  m->ac_scratch[0] = m->ac_scratch[1] = 0;
  int found = 0;
  if (src == GTAVI_ACTOR_SRC_PERSON) {
    // The person chosen in Nearby People, only while still that very person.
    if (!gtavi_np_still(m, m->ac_req_h, m->ac_req_ptr, m->ac_req_model)) {
      gtavi_ac_report(m, GTAVI_ACTOR_R_BAD_ID, 0);
      return;
    }
    m->ac_scratch[0] = m->ac_req_h[0];
    m->ac_scratch[1] = m->ac_req_h[1];
    found = 1;
  } else if (src == GTAVI_ACTOR_SRC_AIMED) {
    m->world_call.args[0] = 0;  // player index 0
    m->world_call.args[1] = (uint64_t)(uintptr_t)m->ac_scratch;
    gtavi_world_call(m, GTAVI_NAT(m, GET_ENTITY_PLAYER_IS_FREE_AIMING_AT), 2);
    found = (int)(m->world_call.ret[0] & 0xff);
  } else {
    // The nearest person who may be taken, from the ped pool. (The game's closest-ped search offers
    // only the very nearest one, animals included, so a press would be refused until you walked up
    // to somebody.)
    const int32_t why = gtavi_ac_nearest_person(m, pxyz, player, 0);
    if (why != 0) {
      m->ac_refusals++;
      gtavi_ac_report(m, why > 0 ? why : GTAVI_ACTOR_R_AREA_UNREAD, 0);
      return;
    }
    found = 1;
  }
  const uint64_t c[2] = {m->ac_scratch[0], m->ac_scratch[1]};
  int32_t refuse = gtavi_ac_refusal(m, found, c, player);
  const int animal = refuse == GTAVI_ACTOR_R_NOT_HUMAN && src == GTAVI_ACTOR_SRC_PERSON &&
                     gtavi_ac_is_animal(m, c);
  if (animal) {
    refuse = gtavi_ac_animal_refusal(m, c);  // Make Companion: the chosen animal only
  }
  const uint64_t cptr = refuse == GTAVI_ACTOR_R_NONE ? gtavi_entity_addr(m, c) : 0;
  // A lost mission claim does not free the person's roster slot.
  if (refuse == GTAVI_ACTOR_R_NONE && gtavi_ac_on_roster(m, c, cptr)) {
    refuse = GTAVI_ACTOR_R_ON_ROSTER;
  } else if (refuse == GTAVI_ACTOR_R_NONE && !cptr) {
    refuse = GTAVI_ACTOR_R_ORDER_UNVERIFIED;
  }
  float cxyz[3];
  if (refuse == GTAVI_ACTOR_R_NONE && !m->ac_p_companion_on && gtavi_entity_xyz(m, c, cxyz)) {
    // Beyond the game's own group range the join shows for a tick and is gone by the check.
    if (gtavi_dist3_sq(cxyz, pxyz) > GTAVI_ACTOR_JOIN_RANGE_M * GTAVI_ACTOR_JOIN_RANGE_M) {
      refuse = GTAVI_ACTOR_R_RECRUIT_FAR;
      m->ac_far_refusals++;
    }
  }
  if (refuse == GTAVI_ACTOR_R_NONE && gtavi_ac_leads_group(m, cptr)) {
    refuse = GTAVI_ACTOR_R_LEADS_GROUP;
    m->ac_lead_refusals++;
  }
  if (refuse != GTAVI_ACTOR_R_NONE) {
    m->ac_refusals++;
    gtavi_ac_report(m, refuse, 0);
    return;
  }
  if (m->ac_group_setup_fn) {
    const int32_t check = gtavi_ac_prepare_group(m, player, group);
    if (check != GTAVI_ACTOR_R_NONE) {
      gtavi_ac_report(m, check, 0);
      return;
    }
    if (m->ac_rg_ready &&
        (animal || src != GTAVI_ACTOR_SRC_NEAREST || !gtavi_entity_xyz(m, c, cxyz) ||
         gtavi_dist3_sq(cxyz, pxyz) > GTAVI_ACTOR_RADIUS * GTAVI_ACTOR_RADIUS)) {
      gtavi_ac_report(m, GTAVI_ACTOR_R_RG_NOT_READY, 0);
      return;
    }
  }
  const uint64_t model = GTAVI_ECALL0(m, GET_ENTITY_MODEL, c, GTAVI_PLAIN);
  // Nobody is taken without a model to know them by later, or as anyone but the one chosen.
  if (!model || (src == GTAVI_ACTOR_SRC_PERSON && model != m->ac_req_model)) {
    m->ac_refusals++;
    gtavi_ac_report(m, GTAVI_ACTOR_R_ORDER_UNVERIFIED, 0);
    return;
  }
  const uint32_t s = (uint32_t)free_slot;
  m->actors[s].h[0] = c[0];
  m->actors[s].h[1] = c[1];
  m->actors[s].ptr = cptr;
  m->actors[s].asked = 0;
  if (!GTAVI_SEND2(m, s, SET_ENTITY_AS_MISSION_ENTITY, GTAVI_PINNED, 1, 1)) {  // stock (1,042)
    m->ac_refusals++;
    gtavi_ac_report(m, GTAVI_ACTOR_R_ORDER_UNVERIFIED, 0);
    return;
  }
  m->actors[s].model = model;
  m->actors[s].distance = -1.0f;
  m->actors[s].id = m->ac_next_id ? m->ac_next_id : 1u;
  m->ac_next_id = m->actors[s].id + 1u;
  m->actors[s].recruited_tick = m->tick_count;
  m->actors[s].spawned = 0;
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
  m->actors[s].animal = (uint32_t)animal;
  if (gtavi_ac_p_any_armed(m)) {
    if (gtavi_ac_p_actor_owned(m, s)) {
      if (!gtavi_ac_p_recruit_admit(m, s, player, m->ac_group_setup_fn != 0, group, pxyz)) {
        return;
      }
    } else {
      const int id_state =
          gtavi_ac_identity_state(m, m->actors[s].h, m->actors[s].ptr, m->actors[s].model);
      const int dead =
          id_state == GTAVI_AC_ID_SAME &&
          (!GTAVI_NAT(m, IS_PED_DEAD_OR_DYING) ||
           gtavi_ret_bool(GTAVI_ECALL1(m, IS_PED_DEAD_OR_DYING, m->actors[s].h, GTAVI_PLAIN, 1)));
      if (id_state == GTAVI_AC_ID_GONE || dead) {
        if (dead) {
          m->actors[s].p_claim_wait = 1;
          (void)gtavi_ac_release(m, s, 0, GTAVI_DEPART_WHY_DIED, 0);
        } else {
          gtavi_ac_vacate(m, s);
        }
        gtavi_ac_report(
            m, m->actors[s].p_rel_defer ? GTAVI_ACTOR_R_DELETE_UNVERIFIED : GTAVI_ACTOR_R_GONE, 0);
        return;
      }
      m->actors[s].group[0] = m->actors[s].group[1] = 0;
      m->actors[s].state = GTAVI_ACTOR_JOINING;
      m->actors[s].boarding = 0;
      m->actors[s].p_claim_wait = 1;
      m->actors[s].since_tick = m->tick_count;
      if (m->ac_rg_ready) {
        m->ac_rg_join_generation = m->played_identity.generation;
        m->ac_rg_recruit_id = m->actors[s].id;
        m->ac_rg_recruit_h[0] = m->actors[s].h[0];
        m->ac_rg_recruit_h[1] = m->actors[s].h[1];
        m->ac_rg_member = m->ac_rg_follower_combat = -1;
        m->ac_rg_follow_leader = 0;
        m->ac_rg_follow_samples = 0;
      }
    }
  } else if (m->ac_group_setup_fn) {
    gtavi_ac_send_join(m, s, group);
  } else if (!gtavi_ac_join(m, s, player)) {
    m->actors[s].state = GTAVI_ACTOR_JOINING;  // released below: no group, nothing joined
    (void)gtavi_ac_release(m, s, 0, GTAVI_DEPART_WHY_JOIN_FAILED, 0);
    gtavi_ac_report(m, GTAVI_ACTOR_R_NO_GROUP, 0);
    return;
  }
  m->ac_recruit_join_id = m->actors[s].id;
  m->ac_player_model = m->player_model;  // the character that recruited (a change releases)
  m->ac_player_h[0] = player[0];
  m->ac_player_h[1] = player[1];
  gtavi_ac_bind_leader(m, s, player);
}

static void gtavi_ac_hold_position(gtavi_worker_mem* m, uint32_t s) {
  const int owned = m->actors[s].state != GTAVI_ACTOR_STOPPING || gtavi_ac_movement_owned(m, s);
  if (!owned || !gtavi_may_send(m, (int)s)) {
    if (owned && m->tick_count - m->actors[s].since_tick < GTAVI_ACTOR_FOLLOW_STOP_FRAMES) {
      return;  // asked again in the next update
    }
    m->actors[s].state = GTAVI_ACTOR_HOLD_UNCONFIRMED;
    gtavi_ac_report(m, GTAVI_ACTOR_R_ORDER_UNVERIFIED, m->actors[s].id);
    return;
  }
  m->actors[s].state = GTAVI_ACTOR_HOLDING;
  if (m->actors[s].spawned && gtavi_ac_p_any_armed(m)) {
    if (m->actors[s].p_follow_active ||
        ((m->actors[s].group[0] || m->actors[s].group[1]) &&
         !gtavi_ac_p_remove_group_checked(m, s))) {
      m->actors[s].p_stopped = 1;
      gtavi_ac_report(m, GTAVI_ACTOR_R_STOP_INCOMPLETE, m->actors[s].id);
      return;
    }
    m->actors[s].group[0] = m->actors[s].group[1] = 0;
  } else if (!m->actors[s].spawned) {
    GTAVI_SEND0(m, s, REMOVE_PED_FROM_GROUP, GTAVI_PLAIN);
  }
  m->actors[s].p_stopped = 0;
  if (gtavi_ac_stand(m, s)) {
    gtavi_ac_report(m, GTAVI_ACTOR_R_HOLDING, m->actors[s].id);
  }
}

// Repeating a join on a member could pass its check without changing anything.
// Only a confirmed individual request may interrupt membership. Never clear tasks.
static int32_t gtavi_ac_retry_follow(gtavi_worker_mem* m, uint32_t s) {
  const uint32_t id = m->actors[s].id;
  if (m->actors[s].state != GTAVI_ACTOR_FOLLOWING || m->actors[s].spawned || m->actors[s].animal ||
      gtavi_ac_p_any_armed(m) || gtavi_pa_held(m) || m->ac_rg_ready ||
      m->ac_all_state == GTAVI_AC_ALL_RUNNING || gtavi_all_off_selects(m, GTAVI_RELEASE_STOP)) {
    return GTAVI_ACTOR_R_REFUSED;
  }
  if (m->actors[s].boarding || m->actors[s].at_wheel || m->actors[s].leaving ||
      m->actors[s].strolling || m->actors[s].going || m->actors[s].bodyguard ||
      gtavi_ch_driving_slot(m, s) || gtavi_ac_walking(m, s) || gtavi_atk_busy(m, id) ||
      (m->go_req && m->go_req_actor == id) || (m->atk_req && m->atk_req_actor == id) ||
      (m->face_req && m->face_req_actor == id) || (m->face_state && m->face_actor == id) ||
      (m->anim_state && m->anim_target == id) || (m->sc_state && m->sc_target == id)) {
    return GTAVI_ACTOR_R_OCCUPIED;
  }
  uint64_t player[2];
  if (!gtavi_ac_follow_player(m, player) || gtavi_ac_identity_changed(m, player) ||
      !gtavi_ac_continuing(m, s)) {
    return GTAVI_ACTOR_R_ORDER_UNVERIFIED;
  }
  const int32_t blocked = gtavi_ac_rg_gate(m, player);
  if (blocked) return blocked;
  const uint64_t* h = m->actors[s].h;
  if (!GTAVI_NAT(m, IS_PED_ON_FOOT) || !gtavi_ped_on_foot(m, player) || !gtavi_ped_on_foot(m, h) ||
      !GTAVI_NAT(m, IS_PED_IN_COMBAT) ||
      gtavi_ret_bool(GTAVI_ECALL2(m, IS_PED_IN_COMBAT, player, GTAVI_PLAIN, 0, 0)) ||
      gtavi_ret_bool(GTAVI_ECALL2(m, IS_PED_IN_COMBAT, h, GTAVI_PLAIN, 0, 0))) {
    return GTAVI_ACTOR_R_REFUSED;
  }
  float p[3], a[3];
  if (!gtavi_entity_xyz(m, player, p) || !gtavi_entity_xyz(m, h, a)) {
    return GTAVI_ACTOR_R_ORDER_UNVERIFIED;
  }
  if (!(gtavi_dist3_sq(p, a) <= GTAVI_ACTOR_JOIN_RANGE_M * GTAVI_ACTOR_JOIN_RANGE_M)) {
    return GTAVI_ACTOR_R_TOO_FAR;
  }
  const uint64_t* group = m->actors[s].group;
  GTAVI_ECALL0(m, GET_PED_GROUP_INDEX, player, GTAVI_PINNED);
  if ((!group[0] && !group[1]) || !gtavi_same_veh(m->world_call.ret, group) ||
      !gtavi_ret_bool(
          GTAVI_ECALL3(m, IS_PED_GROUP_MEMBER, h, GTAVI_PINNED, group[0], group[1], 0))) {
    return GTAVI_ACTOR_R_ORDER_UNVERIFIED;
  }
  if (m->ac_req_src == AC_FOLLOW_RESUME) {
    if (!m->actors[s].passive) return GTAVI_ACTOR_R_REFUSED;
    gtavi_ac_bind_leader(m, s, player);
    m->actors[s].passive = 0;
    return GTAVI_ACTOR_R_UPKEEP_RESUMED;
  }
  if (m->actors[s].passive) return GTAVI_ACTOR_R_REFUSED;
  // An immediate positive read can mean a delayed departure. Pause at issue, not at
  // readback: a later loss must not authorize a task clear, automatic rejoin or Keep Up.
  m->actors[s].passive = 1;
  if (!gtavi_ac_p_remove_group_checked(m, s)) return GTAVI_ACTOR_R_LEAVE_UNCERTAIN;
  m->actors[s].state = GTAVI_ACTOR_STRAYED;
  m->actors[s].since_tick = m->tick_count;
  if (!gtavi_ac_continuing(m, s)) {
    return GTAVI_ACTOR_R_ORDER_UNVERIFIED;
  }
  GTAVI_ECALL0(m, GET_PED_GROUP_INDEX, player, GTAVI_PINNED);
  if (!gtavi_same_veh(m->world_call.ret, group)) return GTAVI_ACTOR_R_REJOIN_FAILED;
  m->actors[s].rejoins = 0;
  gtavi_ac_bind_leader(m, s, player);
  gtavi_ac_send_join(m, s, group);
  return GTAVI_ACTOR_R_NONE;
}

static void gtavi_ac_service(gtavi_worker_mem* m) {
  const int32_t req = m->ac_req;
  const uint32_t id = m->ac_req_id;
  m->ac_reply = GTAVI_ACTOR_R_NONE;
  if (req == GTAVI_ACTOR_REQ_RECRUIT) {
    gtavi_ac_recruit(m, m->ac_req_src);
    if (!m->ac_recruit_join_id) gtavi_ac_recruit_receipt(m);
    return;
  }
  if (req == GTAVI_ACTOR_REQ_DISMISS_ALL) {
    const uint32_t classes = (uint32_t)m->ac_req_src;
    if (classes & GTAVI_RELEASE_STOP) {
      gtavi_actor_all_cancel(m);
    }
    gtavi_ac_release_selected(m, GTAVI_DEPART_WHY_DISMISS_ALL, classes);
    return;
  }
  const int s = gtavi_ac_slot(m, id);
  if (s < 0) {
    gtavi_ac_report(m, gtavi_ac_gone_now(m, id) ? GTAVI_ACTOR_R_GONE : GTAVI_ACTOR_R_BAD_ID, id);
    return;
  }
  if (gtavi_ac_played(m, (uint32_t)s)) {
    gtavi_ac_report(m, GTAVI_ACTOR_R_PLAYED, id);  // nothing is sent to the player's ped
    return;
  }
  // As the player a bodyguard would block Return, and nothing could switch it off.
  if ((req == GTAVI_ACTOR_REQ_DISMISS && s == gtavi_ac_awaited_spawn(m)) ||
      (req == GTAVI_ACTOR_REQ_BODYGUARD_ON && s == gtavi_ac_awaited(m))) {
    gtavi_ac_report(m, GTAVI_ACTOR_R_AWAITED, id);
    return;
  }
  if (gtavi_ac_rg_pending(m) && m->ac_rg_recruit_id == id && req != GTAVI_ACTOR_REQ_DISMISS) {
    gtavi_ac_report(m, GTAVI_ACTOR_R_RG_CHECKING, id);
    return;
  }
  if (m->actors[s].p_rel_defer) {
    gtavi_ac_report(
        m, req == GTAVI_ACTOR_REQ_DISMISS ? GTAVI_ACTOR_R_LEAVING : GTAVI_ACTOR_R_UNVERIFIED, id);
    return;
  }
  if (req != GTAVI_ACTOR_REQ_DISMISS) {
    const int32_t blocked = gtavi_ac_order_block(m, (uint32_t)s);
    if (blocked) {
      gtavi_ac_report(m, blocked, id);
      return;
    }
  }
  if (req != GTAVI_ACTOR_REQ_DISMISS && m->actors[s].p_claim_wait) {
    gtavi_ac_report(m, GTAVI_ACTOR_R_UNVERIFIED, id);
    return;
  }
  const uint64_t* h = m->actors[s].h;
  const int order = req == GTAVI_ACTOR_REQ_HOLD || req == GTAVI_ACTOR_REQ_FOLLOW;
  const int effect = req == GTAVI_ACTOR_REQ_PROTECT || req == GTAVI_ACTOR_REQ_UNPROTECT ||
                     req == GTAVI_ACTOR_REQ_BODYGUARD_ON || req == GTAVI_ACTOR_REQ_BODYGUARD_OFF;
  if (req != GTAVI_ACTOR_REQ_DISMISS && gtavi_ac_p_strict_actor(m, (uint32_t)s)) {
    const int id_state = gtavi_ac_identity_state(m, h, m->actors[s].ptr, m->actors[s].model);
    if (id_state == GTAVI_AC_ID_GONE) {
      gtavi_ac_jobs_lost(m, id, 0);
      gtavi_ac_lose(m, (uint32_t)s);
      gtavi_ac_join_report(m, GTAVI_ACTOR_R_GONE, id);
      return;
    }
    if (id_state == GTAVI_AC_ID_UNREADABLE) {
      gtavi_ac_report(m,
                      effect || (order && !gtavi_ac_p_any_armed(m)) ? GTAVI_ACTOR_R_ORDER_UNVERIFIED
                                                                    : GTAVI_ACTOR_R_UNVERIFIED,
                      id);
      return;
    }
  }
  // Not to the player: they may play by now, unknown to Play As. Asked while nothing of the order
  // they had is touched yet, and for the whole of this one. A ride moves the player, not them.
  if (req != GTAVI_ACTOR_REQ_DISMISS && req != GTAVI_ACTOR_REQ_RIDE && !gtavi_may_send(m, s)) {
    gtavi_ac_report(m, GTAVI_ACTOR_R_ORDER_UNVERIFIED, id);
    return;
  }
  if (req == GTAVI_ACTOR_REQ_FOLLOW && m->ac_req_src) {
    const int32_t result = gtavi_ac_retry_follow(m, (uint32_t)s);
    if (result) gtavi_ac_report(m, result, id);
    return;
  }
  // The driver's indefinite wait and flags need the original cleanup rights.
  const int fresh = gtavi_ac_movement_request(req) && req != GTAVI_ACTOR_REQ_WHEEL;
  if (fresh) {
    const int armed = gtavi_ac_p_any_armed(m);
    if (!gtavi_ac_fresh_order(m, (uint32_t)s)) {
      gtavi_ac_report(m, armed ? GTAVI_ACTOR_R_UNVERIFIED : GTAVI_ACTOR_R_ORDER_UNVERIFIED, id);
      return;
    }
    // A refused leave must not consume the old order or turn the next press into Follow.
    if (!armed && m->actors[s].spawned && req == GTAVI_ACTOR_REQ_HOLD &&
        (m->actors[s].group[0] || m->actors[s].group[1]) &&
        !gtavi_ac_p_remove_group_checked(m, (uint32_t)s)) {
      gtavi_ac_report(m, GTAVI_ACTOR_R_HOLD_REFUSED, id);
      return;
    }
  } else if (req != GTAVI_ACTOR_REQ_DISMISS && !gtavi_ac_continuing(m, (uint32_t)s)) {
    gtavi_ac_report(m, GTAVI_ACTOR_R_ORDER_UNVERIFIED, id);
    return;
  }
  uint64_t follow_player[2], follow_group[2];
  int direct_follow = 0;
  if (req == GTAVI_ACTOR_REQ_FOLLOW) {
    if (!gtavi_ac_follow_player(m, follow_player) && !m->ac_group_setup_fn) {
      gtavi_ac_report(m, GTAVI_ACTOR_R_UNVERIFIED, id);
      return;
    }
    const int32_t check = gtavi_ac_prepare_group(m, follow_player, follow_group);
    direct_follow = check == GTAVI_ACTOR_R_NO_GROUP && m->ac_p_follow_on && !m->ac_group_setup_fn;
    if (check != GTAVI_ACTOR_R_NONE && !direct_follow) {
      gtavi_ac_report(m, check, id);
      return;
    }
    if (m->ac_rg_ready && (m->actors[s].spawned || m->actors[s].animal)) {
      gtavi_ac_report(m, GTAVI_ACTOR_R_RG_NOT_READY, id);
      return;
    }
  }
  if (req == GTAVI_ACTOR_REQ_STROLL && !gtavi_ped_on_foot(m, h)) {
    gtavi_ac_report(m, GTAVI_ACTOR_R_NOT_ON_FOOT, id);
    return;
  }
  const uint32_t was_at_wheel = m->actors[s].at_wheel;
  if (fresh && !gtavi_ac_replace_motion(m, (uint32_t)s, req)) {
    return;
  }
  if (req == GTAVI_ACTOR_REQ_HOLD) {
    m->actors[s].boarding = 0;
    if (m->actors[s].spawned &&
        (gtavi_ac_p_follow_stopping_for(m, h) || m->actors[s].strolling ||
         gtavi_ac_walking(m, (uint32_t)s))) {
      m->actors[s].state = GTAVI_ACTOR_STOPPING;
      m->actors[s].since_tick = m->tick_count;
      gtavi_ac_report(m, GTAVI_ACTOR_R_STOPPING, id);
    } else {
      gtavi_ac_hold_position(m, (uint32_t)s);
    }
  } else if (req == GTAVI_ACTOR_REQ_STROLL) {
    if (m->actors[s].state != GTAVI_ACTOR_HOLDING) {
      GTAVI_SEND0(m, s, REMOVE_PED_FROM_GROUP, GTAVI_PLAIN);  // as Hold: out of the group
    }
    GTAVI_SEND2(m, s, TASK_WANDER_STANDARD, GTAVI_PLAIN, f32_bits(40000.0f), 0);  // stock 192/273
    m->actors[s].state = GTAVI_ACTOR_HOLDING;
    m->actors[s].p_stopped = 0;
    m->actors[s].since_tick = m->tick_count;
    m->actors[s].strolling = 1;
    m->actors[s].stroll_wait = GTAVI_ACTOR_STROLL_START_FRAMES;
    m->ac_strolls++;
    gtavi_ac_report(m, GTAVI_ACTOR_R_STROLL_STARTING, id);
  } else if (req == GTAVI_ACTOR_REQ_LET_DRIVE) {
    // Re-checked here: the ride or the seat may have changed since the row was pressed.
    if (!m->actors[s].at_wheel || gtavi_ch_driving_slot(m, (uint32_t)s)) {
      gtavi_ac_report(m, GTAVI_ACTOR_R_NOT_SEATED, id);
      return;
    }
    int32_t why = gtavi_ac_handback_check(m, (uint32_t)s);
    if (!why) {
      why = gtavi_ac_wheel_end(m, (uint32_t)s) ? gtavi_ac_handback_check(m, (uint32_t)s)
                                               : GTAVI_ACTOR_R_ORDER_UNVERIFIED;
    }
    if (why) {
      gtavi_ac_report(m, why, id);
      return;
    }
    gtavi_ac_leave_seat(m, (uint32_t)s, m->actors[s].board_veh);
    m->ac_let_drives++;
    gtavi_ac_report(m, GTAVI_ACTOR_R_LET_LEAVING, id);
  } else if (req == GTAVI_ACTOR_REQ_FOLLOW) {
    m->actors[s].rejoins = 0;  // a Follow by hand allows automatic rejoins again
    // Somebody at the wheel. Ending their wait and joining the group leaves them in the driver's
    // seat, where Come Here does not move them. So while they still read in seat -1 they get the
    // leave order that Let Me Drive sends. The leave check then joins them once they are out of the
    // seat, or reports that they stayed.
    if (was_at_wheel && GTAVI_NAT(m, TASK_LEAVE_VEHICLE)) {
      if (!gtavi_ac_movement_owned(m, (uint32_t)s)) {
        gtavi_ac_report(m, GTAVI_ACTOR_R_ORDER_UNVERIFIED, id);
        return;
      }
      uint64_t v[2], driver[2] = {0, 0};
      GTAVI_ECALL0(m, GET_VEHICLE_PED_IS_USING, h, GTAVI_PLAIN);
      gtavi_ret_handle(m, v);
      // Call Back targets the person in their current car, even if it is not the ride's car.
      const gtavi_ac_car car = gtavi_ac_resolve_car(m, v);
      if ((v[0] || v[1]) && !gtavi_ac_read_driver(m, v, car, driver)) {
        gtavi_ac_report(m, GTAVI_ACTOR_R_SEAT_UNCONFIRMED, id);
        return;
      }
      if (gtavi_same_veh(driver, h)) {
        gtavi_ac_leave_seat(m, (uint32_t)s, v);
        m->ac_wheel_ptr[s] = car.ptr;
        m->ac_wheel_id[s] = car.id;
        gtavi_ac_bind_leader(m, (uint32_t)s, follow_player);
        m->actors[s].p_stopped = 0;
        m->ac_call_leaves++;
        gtavi_ac_report(m, GTAVI_ACTOR_R_CALL_LEAVING, id);
        return;
      }
    }
    GTAVI_SEND2(m, s, CLEAR_PED_TASKS, GTAVI_PLAIN, 1, 0);
    const uint32_t had_before = gtavi_ac_p_held_mask(m, (uint32_t)s);
    gtavi_ac_p_apply(m, (uint32_t)s, follow_player);
    m->actors[s].p_join_added = (uint8_t)(gtavi_ac_p_held_mask(m, (uint32_t)s) & ~had_before);
    if (!direct_follow) {
      gtavi_ac_send_join(m, (uint32_t)s, follow_group);
    } else if (gtavi_ac_p_follow_start(m, (uint32_t)s, follow_player)) {
      m->actors[s].group[0] = m->actors[s].group[1] = 0;
      m->actors[s].state = GTAVI_ACTOR_JOINING;
      m->actors[s].boarding = 0;
      m->actors[s].since_tick = m->tick_count;
    } else {
      gtavi_ac_p_undo_join(m, (uint32_t)s);
      gtavi_ac_report(m, GTAVI_ACTOR_R_NO_GROUP, id);
    }
    if (m->actors[s].state == GTAVI_ACTOR_JOINING) {
      gtavi_ac_bind_leader(m, (uint32_t)s, follow_player);
      m->actors[s].passive = 0;
      m->actors[s].p_stopped = 0;
    }
  } else if (req == GTAVI_ACTOR_REQ_PROTECT || req == GTAVI_ACTOR_REQ_UNPROTECT) {
    const int on = req == GTAVI_ACTOR_REQ_PROTECT;
    const int scope = gtavi_guard_open(m, on ? -1 : s);
    GTAVI_ECALL1(m, SET_ENTITY_INVINCIBLE, h, GTAVI_PINNED, (uint64_t)on);
    m->actors[s].protected_on = (uint32_t)on;
    gtavi_ac_report(m,
                    gtavi_guard_close(m, scope) ? GTAVI_ACTOR_R_ORDER_UNVERIFIED  // still protected
                    : on                        ? GTAVI_ACTOR_R_PROTECTED
                                                : GTAVI_ACTOR_R_UNPROTECTED,
                    id);
  } else if (req == GTAVI_ACTOR_REQ_HEAL) {
    gtavi_ac_report(m, gtavi_ac_heal(m, (uint32_t)s), id);
  } else if (req == GTAVI_ACTOR_REQ_BOARD) {
    gtavi_ac_board(m, (uint32_t)s, id);
  } else if (req == GTAVI_ACTOR_REQ_WHEEL) {
    gtavi_ac_wheel(m, (uint32_t)s, id);
  } else if (req == GTAVI_ACTOR_REQ_RIDE) {
    gtavi_ac_ride(m, (uint32_t)s, id);
  } else if (req == GTAVI_ACTOR_REQ_BRING) {
    uint64_t player[2];
    float p[3];
    if (!gtavi_player_handle(m, player) || !gtavi_entity_xyz(m, player, p)) {
      gtavi_ac_report(m, GTAVI_ACTOR_R_NO_ONE, id);
      return;
    }
    if (!gtavi_ac_replace_motion(m, (uint32_t)s, req)) {
      return;
    }
    gtavi_ac_place_by(m, (uint32_t)s, player, p);
    m->ac_placement_pending[s] = 1;
    gtavi_ac_report(m, GTAVI_ACTOR_R_BROUGHT, id);
  } else if (req == GTAVI_ACTOR_REQ_BODYGUARD_ON) {
    if (!m->actors[s].bodyguard) {
      gtavi_bg_apply(m, (uint32_t)s);
    } else {
      m->actors[s].bodyguard = GTAVI_AC_EFFECT_ON;
    }
    gtavi_ac_report(m, GTAVI_ACTOR_R_BODYGUARD_ON, id);
  } else if (req == GTAVI_ACTOR_REQ_BODYGUARD_OFF) {
    const int scope = gtavi_guard_open(m, s);
    if (m->actors[s].bodyguard) {
      gtavi_bg_restore(m, (uint32_t)s);
    }
    gtavi_ac_report(m,
                    gtavi_guard_close(m, scope) ? GTAVI_ACTOR_R_ORDER_UNVERIFIED  // still guarding
                                                : GTAVI_ACTOR_R_BODYGUARD_OFF,
                    id);
  } else if (req == GTAVI_ACTOR_REQ_ARM) {
    // The actor's own give (never the player's give polling, which reads the player). The loadout's
    // transactions are queued, so gtavi_ac_arm_step reads the result on later ticks.
    const uint32_t lo = m->ac_req_src ? (uint32_t)m->ac_req_src : GTAVI_LO_MISSION_DEFAULT_PISTOL;
    gtavi_ac_give(m, (uint32_t)s, lo);
    m->actors[s].armed = 1;  // the give may replace weapons: stripped on release either way
    m->actors[s].arm_spec = gtavi_loadout_probe(lo);
    m->actors[s].arm_wait = GTAVI_ACTOR_ARM_WAIT_TICKS;
    gtavi_ac_report(m, GTAVI_ACTOR_R_ARMING, id);
  } else if (req == GTAVI_ACTOR_REQ_DISMISS) {
    // Pending until its record is observed (gtavi_ac_verify turns it into the outcome).
    const int r = gtavi_ac_release(m, (uint32_t)s, 1, GTAVI_DEPART_WHY_DISMISSED, 0);
    gtavi_ac_report(m,
                    r >= 0                   ? GTAVI_ACTOR_R_LEAVING
                    : r == GTAVI_AC_GONE     ? GTAVI_ACTOR_R_GONE
                    : r == GTAVI_AC_NOT_OURS ? GTAVI_ACTOR_R_DELETE_UNVERIFIED
                                             : GTAVI_ACTOR_R_RELEASE_UNVERIFIED,
                    id);
  }
}

// Bodyguards: the player-side friendly-fire guard while any exists, and engagement when the player
// is in combat and not wanted (stock buddies hold fire while the player is wanted).
static void gtavi_bg_step(gtavi_worker_mem* m) {
  int any = 0;
  for (uint32_t i = 0; i < GTAVI_ACTORS_MAX; ++i) {
    any |= m->actors[i].state != GTAVI_ACTOR_FREE &&
           m->actors[i].bodyguard == GTAVI_AC_EFFECT_ON && !m->actors[i].p_rel_defer;
  }
  if (!gtavi_bg_natives(m)) {
    return;
  }
  uint64_t player[2] = {0, 0};
  const int have_player = gtavi_player_handle(m, player);
  if (any && (!have_player || (m->ac_req == GTAVI_ACTOR_REQ_DISMISS_ALL &&
                               (m->ac_req_src & GTAVI_RELEASE_STOP)))) {
    return;  // the pending stop goes through the actor service before any further guard work
  }
  if (any != (int)m->bg_guard_applied) {
    if (any) {
      const uint64_t g_ped = gtavi_player_ped_ptr(m);
      const uint64_t ped =
          g_ped ? g_ped : (m->entity_resolver ? gtavi_entity_addr(m, player) : 0u);
      if (!gtavi_ac_p_saved_ped_alive(m, player, ped)) {
        return;
      }
      m->bg_guard_ped = ped;
      m->bg_guard_h[0] = player[0];
      m->bg_guard_h[1] = player[1];
      m->world_call.args[0] = player[0];
      m->world_call.args[1] = player[1];
      m->world_call.args[2] = 0u;  // (player, 0, ALLY) while any
      m->world_call.args[3] = GTAVI_REL_PLAYER_ALLY;
      gtavi_world_call(m, GTAVI_NAT(m, SET_ENTITY_CAN_BE_DAMAGED_BY_RELATIONSHIP_GROUP), 4);
    } else {
      if (gtavi_ac_p_saved_ped_alive(m, m->bg_guard_h, m->bg_guard_ped)) {
        m->world_call.args[0] = m->bg_guard_h[0];
        m->world_call.args[1] = m->bg_guard_h[1];
        m->world_call.args[2] = 1u;  // back to 1 on the original owner only
        m->world_call.args[3] = GTAVI_REL_PLAYER_ALLY;
        gtavi_world_call(m, GTAVI_NAT(m, SET_ENTITY_CAN_BE_DAMAGED_BY_RELATIONSHIP_GROUP), 4);
      }
      m->bg_guard_ped = 0;
      m->bg_guard_h[0] = m->bg_guard_h[1] = 0;
    }
    m->bg_guard_applied = (uint32_t)any;
  }
  if (!any || !have_player || m->tick_count % GTAVI_ACTOR_CHECK_TICKS != 0) {
    return;
  }
  const int fighting = gtavi_ret_bool(GTAVI_ECALL2(m, IS_PED_IN_COMBAT, player, GTAVI_PLAIN, 0, 0));
  if (!fighting ||
      gtavi_ret_i32(GTAVI_ECALL0(m, GET_PLAYER_WANTED_LEVEL, player, GTAVI_PLAIN)) > 0) {
    return;
  }
  for (uint32_t i = 0; i < GTAVI_ACTORS_MAX; ++i) {
    const uint64_t* h = m->actors[i].h;
    if (m->actors[i].state == GTAVI_ACTOR_FREE || m->actors[i].bodyguard != GTAVI_AC_EFFECT_ON ||
        gtavi_ch_driving_slot(m, i) ||  // the combat task would end your ride
        !gtavi_ac_continuing(m, i) || !gtavi_may_send(m, (int)i) ||
        gtavi_ret_bool(GTAVI_ECALL2(m, IS_PED_IN_COMBAT, h, GTAVI_PLAIN, 0, 0))) {
      continue;
    }
    GTAVI_SEND2(m, i, REGISTER_HATED_TARGETS_AROUND_PED, GTAVI_PLAIN, f32_bits(150.0f), 1);
    uint64_t* a = m->world_call.args;  // (ped, centre 0, 100 m, -1 ms, 0, 6, "buddy", -1.0f): stock
    a[2] = 0;
    a[3] = 0;
    a[4] = f32_bits(100.0f);
    a[5] = 0xffffffffu;
    a[6] = 0;
    a[7] = 6;
    a[8] = GTAVI_COMBAT_PROFILE_BUDDY;
    a[9] = f32_bits(-1.0f);
    gtavi_send(m, (int)i, GTAVI_N_TASK_COMBAT_HATED_TARGETS, 10, GTAVI_PLAIN);
    m->bg_engagements++;
  }
}

GTAVI_SHARED int gtavi_ac_retained_hold(const gtavi_worker_mem* m, uint32_t s) {
  return m->actors[s].spawned && !gtavi_ac_p_any_armed(m) && !m->actors[s].p_stopped &&
         (m->actors[s].state == GTAVI_ACTOR_HOLD_UNCONFIRMED ||
          (m->actors[s].state == GTAVI_ACTOR_HOLDING && !m->actors[s].going &&
           !m->actors[s].strolling && !m->actors[s].at_wheel && !m->actors[s].leaving));
}

GTAVI_SHARED gtavi_job_phase gtavi_actor_orders_job_state(const gtavi_worker_mem* m) {
  if (m->ac_all_state == GTAVI_AC_ALL_RUNNING) {
    return m->ac_all_next ? GTAVI_JOB_RUNNING : GTAVI_JOB_WAITING;
  }
  if (m->ac_req == GTAVI_ACTOR_REQ_RECRUIT || m->ac_rg_wait) {
    return GTAVI_JOB_WAITING;
  }
  for (uint32_t i = 0; i < GTAVI_ACTORS_MAX; ++i) {
    if (!m->actors[i].p_rel_defer &&
        (m->actors[i].state == GTAVI_ACTOR_JOINING || m->actors[i].state == GTAVI_ACTOR_STOPPING ||
         m->actors[i].boarding || m->actors[i].leaving || m->actors[i].stroll_wait ||
         (m->actors[i].spawned && m->actors[i].strolling))) {
      return GTAVI_JOB_RUNNING;
    }
  }
  return GTAVI_JOB_IDLE;
}

GTAVI_SHARED void gtavi_actor_orders_job_stop(gtavi_worker_mem* m) {
  if (m->ac_ride_pending) gtavi_ac_ride_finish(m, GTAVI_ACTOR_R_RIDE_UNCONFIRMED);
  // Each release waits anew, also for a setting nothing waited for any more.
  if (m->ac_ride_flag_held &&
      (!m->ac_ride_origin.restore_wait || m->tick_count == m->release_start_tick))
    m->ac_ride_origin.restore_wait = 1;
  const int recruiting = m->ac_req == GTAVI_ACTOR_REQ_RECRUIT || m->ac_rg_wait;
  if (!m->psp_reply) m->psp_join_id = 0;
  m->ac_recruit_join_id = 0;
  m->ac_recruit_reply = GTAVI_ACTOR_R_NONE;
  gtavi_ac_cancel_regroup(m);
  gtavi_actor_all_cancel(m);
  for (uint32_t i = 0; i < GTAVI_ACTORS_MAX; ++i) {
    gtavi_ac_disarm_effects(m, i);
  }
  if (!m->release_all) {
    // Disarm locally even if identity is unreadable or the worker cannot service a request.
    // The outstanding timed stand has no verified cancel. Off here must not request Follow.
    for (uint32_t i = 0; i < GTAVI_ACTORS_MAX; ++i) {
      const int hold = gtavi_ac_retained_hold(m, i);
      if (m->actors[i].spawned && m->actors[i].at_wheel) {
        gtavi_ac_disarm_wheel(m, i);
      }
      if (m->actors[i].spawned && !gtavi_ac_p_any_armed(m)) {
        m->actors[i].passive = 1;
        m->actors[i].leaving = 0;
      }
      if (hold) {
        m->actors[i].state = GTAVI_ACTOR_HOLD_UNCONFIRMED;
      } else if (m->actors[i].spawned && (m->actors[i].state == GTAVI_ACTOR_HOLDING ||
                                          m->actors[i].state == GTAVI_ACTOR_STOPPING ||
                                          m->actors[i].strolling || m->actors[i].going)) {
        // Movement borrows HOLDING. Ending it must not create a new stand order.
        m->actors[i].state = GTAVI_ACTOR_HOLDING;
        m->actors[i].p_stopped = 1;
        m->actors[i].going = 0;
      }
    }
    if (m->ac_req == GTAVI_ACTOR_REQ_RECRUIT) {
      m->ac_req = GTAVI_ACTOR_REQ_NONE;
    }
    if (recruiting) {
      gtavi_ac_report(m, GTAVI_ACTOR_R_RECRUIT_STOPPED, 0);
      gtavi_ac_recruit_receipt(m);
    }
    if (gtavi_ac_used(m)) {
      gtavi_actor_queue_dismiss(m, GTAVI_RELEASE_STOP);
    }
  }
}

GTAVI_SHARED void gtavi_actor_remove_spawned(gtavi_worker_mem* m) {
  if (!m->release_all && gtavi_ac_used(m)) {
    if (m->ac_req == GTAVI_ACTOR_REQ_DISMISS_ALL) {
      gtavi_actor_queue_dismiss(m, GTAVI_RELEASE_REMOVE);
    } else {
      gtavi_ac_batch_begin(m, GTAVI_RELEASE_REMOVE);
      m->ac_remove_spawned = 1;
    }
  }
}

// A new order needs the group's owner confirmed by this tick's sample: a coherent player who is the
// recruiter, or in Play As the original or the one played. 1 is the owner, -1 a coherent other
// player, 0 a sample that cannot tell (which is not "no change").
GTAVI_SHARED int gtavi_ac_owner_reads(const gtavi_worker_mem* m) {
  const gtavi_played_identity* p = &m->played_identity;
  if (!p->coherent || !(m->ac_player_h[0] || m->ac_player_h[1])) {
    return 0;
  }
  const uint64_t* h = p->observed.h;
  const uint64_t ped = p->observed.ped;
  // Play As keeps the group for the original, which is not permission for whoever plays now.
  const int third = gtavi_ac_play_as(m) &&
                    ((h[0] ^ m->pa_p[0]) | (h[1] ^ m->pa_p[1]) | (ped ^ m->pa_p_ptr)) &&
                    ((h[0] ^ m->pa_t[0]) | (h[1] ^ m->pa_t[1]) | (ped ^ m->pa_t_ptr));
  return third || gtavi_ac_identity_changed(m, h) ||
                 (gtavi_ac_rg_proof_changed(m) && m->ac_rg_player.ped != ped)
             ? -1
             : 1;
}

GTAVI_SHARED void gtavi_ac_bind_leader(gtavi_worker_mem* m, uint32_t s, const uint64_t player[2]) {
  const gtavi_played_identity* const seen = &m->played_identity;
  m->actors[s].leader_replaced = 0;
  m->actors[s].lead_h[0] = player[0];
  m->actors[s].lead_h[1] = player[1];
  m->actors[s].lead_ptr =
      seen->coherent && gtavi_same_veh(seen->observed.h, player) ? seen->observed.ped : 0;
}

// A missing resolution pauses upkeep. A new ped under the joined handle ends it until
// Follow Me, even if the player slot still points to the old ped for that tick.
static void gtavi_ac_watch_leaders(gtavi_worker_mem* m) {
  const gtavi_played_identity* const seen = &m->played_identity;
  if (!seen->resolved) return;
  for (uint32_t i = 0; i < GTAVI_ACTORS_MAX; ++i) {
    if (m->actors[i].state != GTAVI_ACTOR_FREE && m->actors[i].lead_ptr &&
        m->actors[i].lead_ptr != seen->resolved &&
        gtavi_same_veh(seen->observed.h, m->actors[i].lead_h)) {
      m->actors[i].lead_ptr = 0;
      m->actors[i].leader_replaced = 1;
      gtavi_ac_report(m, GTAVI_ACTOR_R_LEADER_REPLACED, m->actors[i].id);
      // The same replacement can just have ended a pending ride on its own row.
      if (!gtavi_ac_in_flight(m->ac_reply) &&
          !(m->ac_reply == GTAVI_ACTOR_R_RIDE_UNCONFIRMED && m->ac_reply_tick == m->tick_count)) {
        m->ac_reply_tick = 0;
      }
    }
  }
}

static int gtavi_ac_led(gtavi_worker_mem* m, uint32_t i, const uint64_t player[2]) {
  const gtavi_played_identity* const seen = &m->played_identity;
  const uint64_t* const lead = m->actors[i].lead_h;
  if (!m->actors[i].lead_ptr || !seen->coherent || !gtavi_same_veh(seen->observed.h, lead)) {
    return 0;
  }
  return gtavi_same_veh(player, lead);  // and the handle the operation itself would use
}

// The sample's generation while it reads as the owner, otherwise 0.
GTAVI_SHARED uint32_t gtavi_ac_owner_generation(const gtavi_worker_mem* m) {
  return gtavi_ac_owner_reads(m) > 0 ? m->played_identity.generation : 0;
}

GTAVI_SHARED void gtavi_worker_actors(gtavi_worker_mem* m) {
  gtavi_worker_ped_spawn(m);
  gtavi_ac_jobs_left(m);  // a job can outlive every slot and departure
  // A pending seat must not keep the flag held after the last driver leaves the roster.
  if (m->ac_ride_pending && (m->release_all || gtavi_ac_slot(m, m->ac_ride_id) < 0 ||
                             m->ac_ride_origin.generation != m->played_identity.generation)) {
    gtavi_ac_ride_finish(m, GTAVI_ACTOR_R_RIDE_UNCONFIRMED);
  }
  gtavi_ac_ride_flag_step(m);  // the flag outlives the actor table
  gtavi_ac_p_player_step(m);   // player/group holds outlive the actor table too
  if (gtavi_ac_used(m) || m->bg_guard_applied) {
    gtavi_bg_step(m);  // the player-side guard follows the table, whatever released an actor
  }
  if (m->release_all) {
    m->ac_rg_wait = m->ac_rg_ready = m->ac_rg_recruit_id = 0;
    m->ac_remove_spawned = 0;
    if (m->ac_group_setup_fn) {
      m->ac_req = GTAVI_ACTOR_REQ_NONE;
    }
  } else if (m->ac_rg_wait && m->tick_count % GTAVI_ACTOR_CHECK_TICKS == 0) {
    if (gtavi_ac_rg_gate(m, m->played_identity.observed.h) == GTAVI_ACTOR_R_NONE &&
        m->ac_result == GTAVI_ACTOR_R_RG_WANTED) {
      m->ac_result = GTAVI_ACTOR_R_NONE;
    }
  }
  if (!gtavi_ac_used(m) && m->ac_req == GTAVI_ACTOR_REQ_NONE && !m->ac_remove_spawned &&
      !gtavi_ac_depart_count(m, !m->release_all) && !gtavi_ac_retire_release_unconfirmed(m) &&
      !gtavi_ac_p_any_stopping(m)) {
    if (m->release_all && gtavi_ac_natives(m)) {
      gtavi_ac_verify(m);  // they hold nothing, and are still seen to go
    }
    gtavi_actor_all_cancel(m);  // nobody left to ask
    return;
  }
  gtavi_ac_watch_leaders(m);
  if (!gtavi_ac_natives(m)) {
    if (m->ac_ride_pending && m->tick_count - m->ac_ride_tick > GTAVI_ACTOR_RIDE_TICKS)
      gtavi_ac_ride_finish(m, GTAVI_ACTOR_R_RIDE_UNCONFIRMED);
    return;
  }
  gtavi_ac_verify(m);  // every departure's check, whatever released it (retirement included)
  gtavi_ac_p_follow_stop_poll_all(m);
  gtavi_ac_p_defer_step_all(m);
  if (m->release_all) {
    m->ac_req = GTAVI_ACTOR_REQ_NONE;
    gtavi_ac_release_all(m, GTAVI_DEPART_WHY_RETIRE);
    gtavi_bg_step(m);  // no bodyguards left: the player's guard goes back
    gtavi_ac_p_player_step(m);
    return;
  }
  // A character change releases everyone: the group belonged to the character who led it.
  // An in-flight recovery check also belongs to the coherent identity that started it.
  uint64_t now_h[2];
  const int now_have = gtavi_ac_join_player(m, now_h);
  const int other_ped = now_have ? gtavi_ac_identity_changed(m, now_h)
                                 : (!m->ac_group_setup_fn && !gtavi_ac_play_as(m) &&
                                    m->player_model && m->ac_player_model &&
                                    m->player_model != m->ac_player_model);
  const int proof_changed = gtavi_ac_rg_proof_changed(m);
  const int switched =
      other_ped || (proof_changed && m->ac_rg_player.ped != m->played_identity.observed.ped);
  if (gtavi_ac_used_unplayed(m) && switched) {
    if (m->ac_ride_pending) gtavi_ac_ride_finish(m, GTAVI_ACTOR_R_RIDE_UNCONFIRMED);
    m->ac_req = GTAVI_ACTOR_REQ_NONE;
    gtavi_ac_release_all(m, GTAVI_DEPART_WHY_CHARACTER);
    if (m->bg_guard_applied) {
      gtavi_bg_step(m);
    }
    gtavi_ac_p_player_step(m);
    return;
  }
  if (proof_changed) {
    // Coherence regained on the same character only invalidates the in-flight join.
    const uint32_t id = m->ac_rg_recruit_id;
    const int slot = gtavi_ac_slot(m, id);
    if (slot >= 0 && !gtavi_ac_played(m, (uint32_t)slot)) {
      gtavi_ac_rg_cancel_join(m, (uint32_t)slot);
    }
  }
  if (m->ac_remove_spawned) {
    m->ac_remove_spawned = 0;
    gtavi_ac_release_selected(m, GTAVI_DEPART_WHY_DISMISS_ALL, GTAVI_RELEASE_REMOVE);
  }
  for (uint32_t i = 0; i < GTAVI_ACTORS_MAX; ++i) {
    if (m->ac_stop_owed & (1u << i)) {
      gtavi_ac_stop_kept(m, i);
    }
  }
  gtavi_ac_all_step(m);
  if (m->ac_req != GTAVI_ACTOR_REQ_NONE) {
    gtavi_ac_service(m);
    // A join can settle or disappear before the next step. Record acceptance now.
    if (m->ac_all_wait && m->ac_all_req == GTAVI_ACTOR_REQ_FOLLOW) gtavi_ac_all_read(m);
    m->ac_req = GTAVI_ACTOR_REQ_NONE;
  }
  gtavi_ac_ride_check(m);
  uint64_t player[2];
  float pxyz[3];
  const int have_handle = gtavi_ac_join_player(m, player);
  const int have_player = have_handle && gtavi_entity_xyz(m, player, pxyz);
  gtavi_rt_sample(m, have_player ? player : 0);
  // A mission may script a follower away from the player: the menu's own upkeep (the automatic
  // rejoin, Keep Up) would fight it, so it waits. Orders the player presses still go through.
  const int upkeep_paused = gtavi_player_in_mission_inventory(m);
  for (uint32_t i = 0; i < GTAVI_ACTORS_MAX; ++i) {
    if (m->actors[i].state == GTAVI_ACTOR_FREE || m->actors[i].p_rel_defer ||
        (m->ac_stop_owed & (1u << i)) || gtavi_ac_played(m, i)) {
      continue;  // free, releasing, stopping, or played: nothing to task here
    }
    const int bound = have_handle && gtavi_ac_led(m, i, player);
    const uint64_t* h = m->actors[i].h;
    if (m->actors[i].state == GTAVI_ACTOR_STOPPING && !m->actors[i].strolling) {
      if (gtavi_ac_walking(m, i) && m->go_state == GTAVI_GO_S_UNRESOLVED) {
        m->actors[i].state = GTAVI_ACTOR_HOLDING;
        m->actors[i].p_stopped = 1;
        gtavi_ac_report(m, GTAVI_ACTOR_R_STOP_INCOMPLETE, m->actors[i].id);
      } else if (!gtavi_ac_walking(m, i) && !gtavi_ac_p_follow_stopping_for(m, h)) {
        gtavi_ac_hold_position(m, i);
      }
      continue;
    }
    if (m->actors[i].state == GTAVI_ACTOR_JOINING && m->tick_count != m->actors[i].since_tick) {
      gtavi_ac_join_check(m, i, have_player ? pxyz : 0, bound ? player : 0);
      continue;
    }
    if (gtavi_ac_p_strict_actor(m, i)) {
      const int id_state = gtavi_ac_identity_state(m, h, m->actors[i].ptr, m->actors[i].model);
      if (id_state == GTAVI_AC_ID_GONE) {
        const uint32_t id = m->actors[i].id;
        gtavi_ac_jobs_lost(m, m->actors[i].id, 0);
        gtavi_ac_lose(m, i);
        gtavi_ac_join_report(m, GTAVI_ACTOR_R_GONE, id);
        continue;
      }
      if (id_state == GTAVI_AC_ID_UNREADABLE) {
        if ((m->actors[i].boarding && !m->actors[i].at_wheel) ||
            (m->actors[i].leaving && m->actors[i].state == GTAVI_ACTOR_IDLE)) {
          m->actors[i].boarding = m->actors[i].leaving = 0;
          gtavi_ac_report(m, GTAVI_ACTOR_R_ORDER_UNVERIFIED, m->actors[i].id);
        } else if (m->actors[i].leaving || (m->actors[i].at_wheel && !gtavi_ch_keeps_wheel(m, i))) {
          gtavi_ac_disarm_wheel(m, i);
        }
        continue;  // keep obligations intact; send no tasks or writes while unreadable
      }
    }
    // The liveness pass already established the actor's identity this tick.
    if ((m->actors[i].at_wheel || m->actors[i].leaving || m->actors[i].arm_wait) &&
        !gtavi_ac_claimed(m, i)) {
      gtavi_ac_report(m, GTAVI_ACTOR_R_ORDER_UNVERIFIED, m->actors[i].id);
      continue;
    }
    if (!m->actors[i].p_stopped && m->actors[i].p_follow_active &&
        (m->actors[i].going || gtavi_actor_attacker(m) == m->actors[i].id)) {
      gtavi_ac_p_follow_cancel(m, i);
    }
    gtavi_ac_board_step(m, i);
    gtavi_ac_arm_step(m, i);
    // Let Me Drive, every frame: seat -1 of the car they left no longer theirs -> they follow you.
    if (m->actors[i].leaving) {
      uint64_t d[2];
      const int read = gtavi_ac_bound_driver(m, i, m->actors[i].leave_veh, d);
      const int out = read && !gtavi_same_veh(d, h);
      if (!read) {
        m->actors[i].leaving = 0;
        gtavi_ac_report(m, GTAVI_ACTOR_R_SEAT_UNCONFIRMED, m->actors[i].id);
      } else if (out && have_handle && m->played_identity.coherent && gtavi_may_send(m, (int)i)) {
        m->actors[i].leaving = 0;
        m->ac_let_drive_left++;
        if (!bound || !gtavi_ac_join(m, i, player)) {
          gtavi_ac_report(m, GTAVI_ACTOR_R_NO_GROUP, m->actors[i].id);  // out, but not with you
        }  // else the ordinary join reports ("Joining you", then its verified result)
      } else if (--m->actors[i].leaving == 0) {
        m->ac_let_drive_stayed += !out;
        gtavi_ac_report(m, out ? GTAVI_ACTOR_R_ORDER_UNVERIFIED : GTAVI_ACTOR_R_STAYED_SEATED,
                        m->actors[i].id);
      }
    }
    // Stroll, every frame: task 252 must read active within GTAVI_ACTOR_STROLL_START_FRAMES; a
    // wander that never starts, or that ends (interrupted, admitted elsewhere), gives the ordinary
    // hold back.
    if (m->actors[i].strolling &&
        (m->actors[i].state == GTAVI_ACTOR_HOLDING || m->actors[i].state == GTAVI_ACTOR_STOPPING ||
         m->actors[i].state == GTAVI_ACTOR_IDLE) &&
        GTAVI_NAT(m, GET_SCRIPT_TASK_STATUS)) {
      const int32_t st = gtavi_ret_i32(
          GTAVI_ECALL2(m, GET_SCRIPT_TASK_STATUS, h, GTAVI_PLAIN, GTAVI_ACTOR_STROLL_TASK, 0));
      const int active = st == 0 || st == 1;
      if (m->actors[i].p_stopped || m->actors[i].state != GTAVI_ACTOR_HOLDING) {
        if (active && m->actors[i].stroll_wait) {
          m->actors[i].stroll_wait = 0;
          gtavi_ac_stop_stroll(m, i);
        } else if (!active && (!m->actors[i].stroll_wait || !--m->actors[i].stroll_wait)) {
          m->actors[i].strolling = 0;
          m->ac_stroll_ends++;
        } else if (m->tick_count - m->actors[i].since_tick >= GTAVI_ACTOR_FOLLOW_STOP_FRAMES &&
                   m->actors[i].state == GTAVI_ACTOR_STOPPING) {
          m->actors[i].state = GTAVI_ACTOR_HOLDING;
          m->actors[i].p_stopped = 1;
          gtavi_ac_report(m, GTAVI_ACTOR_R_STOP_INCOMPLETE, m->actors[i].id);
        }
        continue;
      }
      if (m->actors[i].stroll_wait) {
        if (active) {
          m->actors[i].stroll_wait = 0;
          gtavi_ac_report(m, GTAVI_ACTOR_R_STROLLING, m->actors[i].id);
        } else if (--m->actors[i].stroll_wait == 0) {
          m->actors[i].strolling = 0;
          m->actors[i].since_tick = m->tick_count - GTAVI_ACTOR_HOLD_TICKS;  // stand still now
          gtavi_ac_report(m, GTAVI_ACTOR_R_STROLL_NOT_TAKEN, m->actors[i].id);
        }
      } else if (!active) {
        m->actors[i].strolling = 0;
        m->actors[i].since_tick = m->tick_count - GTAVI_ACTOR_HOLD_TICKS;
        m->ac_stroll_ends++;
      }
    }
    if ((m->tick_count - m->actors[i].since_tick) % GTAVI_ACTOR_CHECK_TICKS != 0) {
      continue;
    }
    if (have_player) {
      gtavi_ac_player_state_watch(m, player);
    }
    const int leader = bound && have_player;
    // A follower out of the group (the game let them go): reported, kept, and Follow rejoins.
    if (m->actors[i].state == GTAVI_ACTOR_FOLLOWING && !m->ac_p_follow_on &&
        !gtavi_ac_member(m, i)) {
      if (m->ac_group_setup_fn && !have_player) {
        continue;
      }
      m->actors[i].state = GTAVI_ACTOR_STRAYED;
      m->ac_strays++;
      m->actors[i].rejoin_tick = m->tick_count;
      if (!m->actors[i].leader_replaced) {
        gtavi_ac_report(m, GTAVI_ACTOR_R_STRAYED, m->actors[i].id);
      }
    } else if (m->actors[i].state == GTAVI_ACTOR_STRAYED && !m->ac_p_follow_on && leader &&
               gtavi_ac_back_in_group(m, i, player)) {
      m->actors[i].state = GTAVI_ACTOR_FOLLOWING;  // back by themselves: nothing to clear or send
      m->actors[i].rejoins = 0;
      gtavi_ac_report(m, GTAVI_ACTOR_R_FOLLOWING, m->actors[i].id);
    }
    // Distance first: the rejoin below depends on it.
    float axyz[3];
    if (have_player && gtavi_entity_xyz(m, h, axyz)) {
      m->actors[i].distance = gtavi_dist3(axyz, pxyz);
      m->ac_placement_pending[i] = 0;
    }
    const float dist = m->actors[i].distance;
    // The same Follow row can now mean an ordinary join, not the proposed group departure.
    if (m->menu_confirm && (m->actors[i].state != GTAVI_ACTOR_FOLLOWING ||
                            !(dist >= 0.0f && dist <= GTAVI_ACTOR_JOIN_RANGE_M))) {
      const int d = m->core.state.depth;
      if (d && m->core.anchor[d - 1].from == PEOPLE_ROW_ID + m->actors[i].id) {
        gtavi_menu_cancel_confirm(&m->core, GTAVI_ACTOR_FOLLOW_ID);
        m->menu_confirm = (uint32_t)m->core.state.confirm;
      }
    }
    if (leader && m->ac_p_follow_on && m->actors[i].state == GTAVI_ACTOR_FOLLOWING) {
      gtavi_ac_p_follow_step(m, i, player, dist, upkeep_paused);
    }
    m->actors[i].far = m->actors[i].state == GTAVI_ACTOR_STRAYED && dist > GTAVI_ACTOR_JOIN_RANGE_M;
    if (m->ac_keep_up && !m->actors[i].passive && !upkeep_paused && leader &&
        dist > GTAVI_ACTOR_KEEP_UP_M &&
        (m->actors[i].state == GTAVI_ACTOR_FOLLOWING ||
         m->actors[i].state == GTAVI_ACTOR_STRAYED) &&
        !m->actors[i].boarding && !m->actors[i].at_wheel && !m->actors[i].leaving &&
        !m->actors[i].going && gtavi_actor_attacker(m) != m->actors[i].id &&
        (!m->actors[i].keepup_tick ||
         m->tick_count - m->actors[i].keepup_tick >= GTAVI_ACTOR_KEEP_UP_TICKS) &&
        gtavi_ped_on_foot(m, player) && gtavi_ped_on_foot(m, h)) {
      if (m->actors[i].claim_lost || !gtavi_ac_p_actor_owned(m, i) || !gtavi_may_send(m, (int)i)) {
        continue;
      }
      // A strayed follower is placed and cleared only for a join that can be sent, as a rejoin.
      uint64_t group[2];
      const int32_t check = m->actors[i].state == GTAVI_ACTOR_STRAYED
                                ? gtavi_ac_prepare_group(m, player, group)
                            : m->ac_group_setup_fn ? gtavi_ac_rg_gate(m, player)
                                                   : GTAVI_ACTOR_R_NONE;
      if (check != GTAVI_ACTOR_R_NONE) {
        if (m->ac_group_setup_fn) {
          gtavi_ac_report(m, check, m->actors[i].id);
        }
        continue;
      }
      m->actors[i].keepup_tick = m->tick_count ? m->tick_count : 1u;
      m->ac_keepups++;
      gtavi_ac_place_by(m, i, player, pxyz);
      // The upkeep estimate is not an observation. Wait for the next distance sample.
      m->ac_placement_pending[i] = 1;
      m->actors[i].distance = GTAVI_ACTOR_BRING_M;
      m->actors[i].far = 0;
      gtavi_ac_report(m, GTAVI_ACTOR_R_KEPT_UP, m->actors[i].id);
      if (m->actors[i].state == GTAVI_ACTOR_STRAYED) {
        m->actors[i].rejoins = 0;  // a fresh stray from here: the automatic rejoins may try again
        GTAVI_SEND2(m, i, CLEAR_PED_TASKS, GTAVI_PLAIN, 1, 0);
        if (m->ac_group_setup_fn) {
          gtavi_ac_send_join(m, i, group);
        } else {
          (void)gtavi_ac_join(m, i, player);
        }
      }
      continue;
    }
    // A strayed follower is asked back, as Follow does, at most GTAVI_ACTOR_REJOIN_MAX times until
    // the next Follow by hand; otherwise they would just walk away. Not while boarding, at the
    // wheel, walking, attacking or guarding (those are tasks of their own), not while the player is
    // in combat (the game's own companion upkeep, shared.ysc.cs func_89A95A, does the same), and
    // not from farther than GTAVI_ACTOR_JOIN_RANGE_M or an unknown distance.
    if (m->actors[i].state == GTAVI_ACTOR_STRAYED && !m->actors[i].passive &&
        !upkeep_paused && leader &&
        !m->actors[i].boarding && dist >= 0.0f && dist <= GTAVI_ACTOR_JOIN_RANGE_M &&
        !m->actors[i].at_wheel && !m->actors[i].going && !m->actors[i].bodyguard &&
        gtavi_actor_attacker(m) != m->actors[i].id &&
        m->actors[i].rejoins < GTAVI_ACTOR_REJOIN_MAX &&
        !(GTAVI_NAT(m, IS_PED_IN_COMBAT) &&  // stock companion upkeep waits out the player's fight
          gtavi_ret_bool(GTAVI_ECALL2(m, IS_PED_IN_COMBAT, player, GTAVI_PLAIN, 0, 0))) &&
        m->tick_count - m->actors[i].rejoin_tick >= GTAVI_ACTOR_REJOIN_TICKS) {
      if (m->actors[i].claim_lost || !gtavi_ac_p_actor_owned(m, i) || !gtavi_may_send(m, (int)i)) {
        continue;
      }
      // Nothing is spent or cleared for a join that cannot be sent (no group to join yet).
      uint64_t group[2];
      const int32_t check = gtavi_ac_prepare_group(m, player, group);
      if (check == GTAVI_ACTOR_R_NONE) {
        m->actors[i].rejoins++;
        m->actors[i].rejoin_tick = m->tick_count;
        m->ac_rejoins++;
        GTAVI_SEND2(m, i, CLEAR_PED_TASKS, GTAVI_PLAIN, 1, 0);
        gtavi_ac_send_join(m, i, group);  // verified like any join; a failure keeps them
        continue;
      }
      if (m->ac_group_setup_fn) {
        gtavi_ac_report(m, check, m->actors[i].id);
        continue;
      }
    }
    if (m->actors[i].protected_on == GTAVI_AC_EFFECT_ON && gtavi_ac_continuing(m, i)) {
      GTAVI_SEND1(m, i, SET_ENTITY_INVINCIBLE, GTAVI_PINNED, 1);
    }
    if (m->actors[i].at_wheel && !m->actors[i].boarding) {
      uint64_t o[2];
      const int read = gtavi_ac_bound_driver(m, i, m->actors[i].board_veh, o);
      if (!read && gtavi_ch_keeps_wheel(m, i)) {
        continue;  // not an empty seat: the ride reads it every frame and has its own limits
      }
      if (!read) o[0] = o[1] = 0;
      // The player is in that car, or getting in, while the driver's seat reads free: they are
      // taking the wheel. Sending the driver back now would make them pull the player out of the
      // seat.
      uint64_t pv[2] = {0, 0};
      if (have_player && !o[0] && !o[1] && GTAVI_NAT(m, GET_VEHICLE_PED_IS_USING)) {
        gtavi_ped_vehicle(m, player, pv);
      }
      if (gtavi_same_veh(o, h)) {
        gtavi_ac_wheel_settle(m, i);
      } else if ((pv[0] || pv[1]) && gtavi_same_veh(pv, m->actors[i].board_veh)) {
        m->ac_wheel_yields++;  // never pulled the player out: the ordinary hold from here
        gtavi_rt_log(m, GTAVI_RT_YIELD, 0);
        gtavi_ac_wheel_end(m, i);
        m->actors[i].since_tick = m->tick_count;
      } else if (read && !o[0] && !o[1] && !gtavi_ch_driving_slot(m, i) &&
                 m->actors[i].wheel_reseats < GTAVI_ACTOR_WHEEL_RESEATS &&
                 gtavi_ret_bool(
                     GTAVI_ECALL0(m, DOES_ENTITY_EXIST, m->actors[i].board_veh, GTAVI_PLAIN))) {
        (void)gtavi_ac_wheel_enter(m, i, 1);
      } else {
        gtavi_ac_wheel_end(m, i);  // out of the seat for good: the ordinary hold from here
        m->actors[i].since_tick = m->tick_count;
      }
    }
    if (m->actors[i].state == GTAVI_ACTOR_HOLDING && !m->actors[i].going &&
        !m->actors[i].strolling && !m->actors[i].at_wheel && !m->actors[i].p_stopped &&
        !m->actors[i].p_follow_active &&
        gtavi_actor_attacker(m) != m->actors[i].id &&
        !(m->anim_state && m->anim_target == m->actors[i].id) &&  // the re-sent task would end it
        !(m->sc_state && m->sc_target == m->actors[i].id) &&
        m->tick_count - m->actors[i].since_tick >= GTAVI_ACTOR_HOLD_TICKS) {
      (void)gtavi_ac_stand(m, i);
    }
  }
  if (m->ac_all_pending) gtavi_ac_all_follow_step(m);
}

GTAVI_SHARED int32_t gtavi_ac_all_req(const void* user) {
  return ((const gtavi_worker_mem*)user)->ac_all_req;
}
GTAVI_SHARED uint32_t gtavi_ac_all_state(const void* user) {
  return ((const gtavi_worker_mem*)user)->ac_all_state;
}
GTAVI_SHARED uint32_t gtavi_ac_all_total(const void* user) {
  return ((const gtavi_worker_mem*)user)->ac_all_total;
}
GTAVI_SHARED uint32_t gtavi_ac_all_next(const void* user) {
  return ((const gtavi_worker_mem*)user)->ac_all_next;
}
GTAVI_SHARED uint32_t gtavi_ac_all_ok(const void* user) {
  return ((const gtavi_worker_mem*)user)->ac_all_ok;
}
GTAVI_SHARED uint32_t gtavi_ac_all_failed(const void* user) {
  return ((const gtavi_worker_mem*)user)->ac_all_failed;
}
GTAVI_SHARED int32_t gtavi_ac_all_fail_r(const void* user) {
  return ((const gtavi_worker_mem*)user)->ac_all_fail_r;
}
GTAVI_SHARED uint32_t gtavi_ac_all_tick(const void* user) {
  return ((const gtavi_worker_mem*)user)->ac_all_tick;
}
GTAVI_SHARED uint32_t gtavi_ac_all_pending_id(const void* user) {
  const gtavi_worker_mem* m = user;
  for (uint32_t k = 0; k < m->ac_all_total; ++k) {
    if (m->ac_all_pending & (1u << k)) return m->ac_all_ids[k];
  }
  return 0;
}
