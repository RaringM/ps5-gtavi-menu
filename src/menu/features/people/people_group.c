// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) RaringM
// The player's group and who can be in it. It reads the group, sets it up again when the game has
// lost it and the player is not wanted, sends people their join (or a Follow without a group), and
// checks that they joined; it notes how a join failed and how the group was lost. Also here:
// placing someone beside the player, the person nearest a point, why somebody cannot be recruited,
// and the pause after joins that keep failing.
#include "menu/core/worker_internal.h"
#include "menu/features/people/people.h"
#include "menu/features/spawning/spawning.h"

// GET_PED_GROUP_INDEX(player) read empty: which of the stock reader's steps fails, read the way it
// reads them (gameplay-params.h, the player's group). Read only; nothing is created or repaired.
static void gtavi_ac_group_diag(gtavi_worker_mem* m, const uint64_t player[2]) {
  m->ac_no_group++;
  m->ac_ng_tick = m->tick_count ? m->tick_count : 1u;
  for (int k = 0; k < 8; ++k) {
    m->ac_ng[k] = -1;
  }
  m->ac_ng_in_group = -1;
  m->ac_ng_slot0[0] = m->ac_ng_slot0[1] = m->ac_ng_slot0[2] = -1;
  if (m->ac_group_table) {
    const uint8_t* g0 = ((const uint8_t* const*)(uintptr_t)m->ac_group_table)[0];
    m->ac_ng_slot0[0] = g0 != 0;
    if (g0) {
      m->ac_ng_slot0[1] = *(const int32_t*)(g0 + GTAVI_PED_GROUP_KIND_OFF);
      m->ac_ng_slot0[2] = *(const int32_t*)(g0 + GTAVI_PED_GROUP_LEADER_OFF);
    }
  }
  if (!m->entity_resolver || !m->ac_group_row_fn || !m->ac_group_table) {
    return;
  }
  const uint8_t* ped = gtavi_entity_ptr(m, player);
  if (!ped) {
    return;
  }
  const uint32_t id = *(const uint32_t*)(ped + GTAVI_ENTITY_ID_OFFSET);
  m->ac_ng[0] = (int32_t)id;
  if (GTAVI_NAT(m, IS_PED_IN_GROUP)) {
    m->ac_ng_in_group = gtavi_ret_bool(GTAVI_ECALL1(m, IS_PED_IN_GROUP, player, GTAVI_PLAIN, 0));
  }
  const uint8_t* row = (const uint8_t*)(uintptr_t)gtavi_game_lookup(m->ac_group_row_fn, id);
  m->ac_ng[1] = row != 0;
  if (!row) {
    return;
  }
  m->ac_ng[2] = *(const int32_t*)(row + GTAVI_PED_GROUP_ROW_COUNT_OFF);
  const uint8_t index = row[GTAVI_PED_GROUP_ROW_INDEX_OFF];
  m->ac_ng[3] = index;
  if (m->ac_ng[2] <= 0 || index == 0xffu) {
    return;
  }
  const uint8_t* group = ((const uint8_t* const*)(uintptr_t)m->ac_group_table)[index];
  m->ac_ng[4] = group != 0;
  if (!group) {
    return;
  }
  m->ac_ng[5] = *(const int32_t*)(group + GTAVI_PED_GROUP_KIND_OFF);
  m->ac_ng[6] = *(const int32_t*)(group + GTAVI_PED_GROUP_LEADER_OFF);
  if (m->ac_ng[5] == GTAVI_PED_GROUP_KIND_PLAYER) {
    m->ac_ng[7] = group[GTAVI_PED_GROUP_SLOT_OFF];
  } else {
    const uint8_t* meta = *(const uint8_t* const*)(group + GTAVI_PED_GROUP_META_OFF);
    m->ac_ng[7] = meta ? (meta[GTAVI_PED_GROUP_META_ENABLED_OFF] ? 2 : 1) : 0;
  }
}

GTAVI_SHARED int gtavi_ac_rg_pending(const gtavi_worker_mem* m) {
  return m->ac_rg_ready && m->ac_rg_recruit_id;
}

GTAVI_SHARED int gtavi_ac_rg_proof_changed(const gtavi_worker_mem* m) {
  return gtavi_ac_rg_pending(m) && m->played_identity.coherent &&
         m->played_identity.generation != m->ac_rg_join_generation;
}

// A coherent ped can still lack the component the wanted getter needs to distinguish zero from
// an unavailable reading. The component probe follows the same entity ID as the getter.
GTAVI_SHARED int32_t gtavi_ac_rg_gate(gtavi_worker_mem* m, const uint64_t player[2]) {
  if (!m->ac_group_setup_fn) {
    return GTAVI_ACTOR_R_NONE;
  }
  m->ac_rg_tick = m->tick_count;
  m->ac_rg_wanted = -1;
  const gtavi_applied_ped* p = &m->played_identity.observed;
  if (m->release_all || !m->played_identity.coherent || !p->h[0] || !gtavi_same_veh(player, p->h) ||
      gtavi_ac_rg_proof_changed(m) || gtavi_pa_held(m) ||
      !GTAVI_NAT(m, GET_PLAYER_WANTED_LEVEL) || !m->ac_wanted_comp_fn) {
    return GTAVI_ACTOR_R_RG_NOT_READY;
  }
  const uint8_t* ped = (const uint8_t*)(uintptr_t)p->ped;
  if (ped[GTAVI_ENTITY_TYPE_OFFSET] != GTAVI_ENTITY_TYPE_PED ||
      !gtavi_game_lookup(m->ac_wanted_comp_fn, *(const uint32_t*)(ped + GTAVI_ENTITY_ID_OFFSET))) {
    return GTAVI_ACTOR_R_RG_NOT_READY;
  }
  const int32_t wanted = gtavi_ret_i32(GTAVI_ECALL0(m, GET_PLAYER_WANTED_LEVEL, player, GTAVI_PLAIN));
  if (wanted < 0 || wanted > 5) {
    return GTAVI_ACTOR_R_RG_NOT_READY;
  }
  if (m->ac_rg_player.ped != p->ped || !gtavi_same_veh(m->ac_rg_player.h, p->h)) {
    m->ac_rg_player = *p;
    m->ac_rg_wait = m->ac_rg_attempted = m->ac_rg_needs_leader = 0;
    m->ac_rg_ready = m->ac_rg_recruit_id = 0;
  }
  m->ac_rg_wanted = wanted;
  if (wanted >= 3) {
    m->ac_rg_wait = 1;
    m->ac_rg_attempted = 0;
  } else if (wanted == 0) {
    m->ac_rg_wait = 0;
  }
  return m->ac_rg_wait ? GTAVI_ACTOR_R_RG_WANTED : GTAVI_ACTOR_R_NONE;
}

GTAVI_SHARED GTAVI_OUTLINE int gtavi_ac_join_player(gtavi_worker_mem* m, uint64_t player[2]) {
  if (!m->ac_group_setup_fn) {
    return gtavi_player_handle(m, player);
  }
  player[0] = m->played_identity.observed.h[0];
  player[1] = m->played_identity.observed.h[1];
  return m->played_identity.coherent;
}

GTAVI_SHARED int gtavi_ac_follow_player(gtavi_worker_mem* m, uint64_t player[2]) {
  return gtavi_ac_join_player(m, player) && m->played_identity.coherent &&
         gtavi_same_veh(m->played_identity.observed.h, player);
}

static void gtavi_ac_rg_read(gtavi_worker_mem* m, gtavi_regroup_read* read,
                             const uint64_t group[2]) {
  const uint8_t* ped = (const uint8_t*)(uintptr_t)m->played_identity.observed.ped;
  const uint32_t id = *(const uint32_t*)(ped + GTAVI_ENTITY_ID_OFFSET);
  read->identity_generation = m->played_identity.generation;
  read->player_id = id;
  // Entity IDs pack a five-bit pool kind between the slot and generation. Group tokens omit it.
  read->player_token = (id & 0x1ffffu) | ((id >> 22) << 17);
  read->group[0] = group[0];
  read->group[1] = group[1];
  const uint8_t* g0 = m->ac_group_table
                          ? ((const uint8_t* const*)(uintptr_t)m->ac_group_table)[0]
                          : 0;
  read->slot0_kind = g0 ? *(const int32_t*)(g0 + GTAVI_PED_GROUP_KIND_OFF) : -1;
  read->slot0_leader = g0 ? *(const uint32_t*)(g0 + GTAVI_PED_GROUP_LEADER_OFF) : 0x1ffffu;
  const uint8_t* row = m->ac_group_row_fn
                           ? (const uint8_t*)(uintptr_t)gtavi_game_lookup(m->ac_group_row_fn, id)
                           : 0;
  read->player_group_index = row ? row[GTAVI_PED_GROUP_ROW_INDEX_OFF] : -1;
  read->player_group_count = row ? *(const int32_t*)(row + GTAVI_PED_GROUP_ROW_COUNT_OFF) : -1;
  read->tick = m->tick_count;
}

static int gtavi_ac_rg_leader(const gtavi_regroup_read* r) {
  return (r->group[0] || r->group[1]) && r->slot0_kind == GTAVI_PED_GROUP_KIND_PLAYER &&
         r->slot0_leader != GTAVI_PED_GROUP_TOKEN_NONE &&
         r->slot0_leader == r->player_token && r->player_group_index == 0 &&
         r->player_group_count > 0;
}

// Only the stock player setup, under the owner component for the verified ordinary player.
static int gtavi_ac_regroup(gtavi_worker_mem* m, const uint64_t player[2], const uint64_t group[2]) {
  if (!m->ac_group_setup_fn || !m->ac_owner_comp_fn) {
    m->ac_regroup_why = GTAVI_REGROUP_OFF;
    return 0;
  }
  if (m->ac_rg_attempted || m->ac_rg_wanted != 0 ||
      !GTAVI_NAT(m, PLAYER_IN_MISSION_INVENTORY) || gtavi_player_in_mission_inventory(m) ||
      gtavi_ret_bool(GTAVI_ECALL1(m, IS_PED_DEAD_OR_DYING, player, GTAVI_PLAIN, 1))) {
    m->ac_regroup_why = GTAVI_REGROUP_WAIT;
    return 0;
  }
  // Only for the story character the join was asked for: a played body is the player's ped while
  // Play As holds, and the setup would make it the leader of a new group.
  if (gtavi_pa_held(m)) {
    m->ac_regroup_why = GTAVI_REGROUP_PLAY_AS;
    return 0;
  }
  const uint8_t* ped = (const uint8_t*)(uintptr_t)gtavi_player_ped_ptr(m);
  if (!ped) {
    m->ac_regroup_why = GTAVI_REGROUP_NO_PED;
    return 0;
  }
  if (!m->played_identity.coherent || !gtavi_same_veh(player, m->played_identity.observed.h) ||
      m->played_identity.observed.ped != (uint64_t)(uintptr_t)ped) {
    m->ac_regroup_why = GTAVI_REGROUP_OTHER_ID;
    return 0;
  }
  uint8_t* owner = (uint8_t*)(uintptr_t)gtavi_game_lookup(
      m->ac_owner_comp_fn, *(const uint32_t*)(ped + GTAVI_ENTITY_ID_OFFSET));
  if (!owner || *(const uint8_t* const*)(owner + GTAVI_PLAYER_OWNER_ARG_OFF +
                                         GTAVI_PLAYER_OWNER_PED_OFF) != ped) {
    m->ac_regroup_why = GTAVI_REGROUP_NO_OWNER;
    return 0;
  }
  gtavi_ac_rg_read(m, &m->ac_rg_before, group);
  m->ac_rg_after.tick = 0;
  gtavi_game_call(m->ac_group_setup_fn, owner + GTAVI_PLAYER_OWNER_ARG_OFF);
  m->ac_rg_attempted = 1;
  m->ac_rg_needs_leader = 1;
  m->ac_regroups++;
  m->ac_regroup_tick = m->tick_count ? m->tick_count : 1u;
  m->ac_regroup_why = GTAVI_REGROUP_CALLED;
  return 1;
}

GTAVI_SHARED int32_t gtavi_ac_prepare_group(gtavi_worker_mem* m, const uint64_t player[2],
                                            uint64_t group[2]) {
  const int32_t blocked = gtavi_ac_rg_gate(m, player);
  if (blocked != GTAVI_ACTOR_R_NONE) {
    return blocked;
  }
  if (gtavi_ac_rg_pending(m)) {
    return GTAVI_ACTOR_R_RG_CHECKING;
  }
  gtavi_ped_group(m, player, group);
  int ran_setup = 0;
  if (!group[0] && !group[1]) {
    gtavi_ac_group_diag(m, player);
    if (!m->ac_group_setup_fn) {
      m->ac_regroup_why = GTAVI_REGROUP_OFF;
      return GTAVI_ACTOR_R_NO_GROUP;
    }
    if (!gtavi_ac_regroup(m, player, group)) {
      return m->ac_rg_attempted ? GTAVI_ACTOR_R_RG_NOT_RESTORED : GTAVI_ACTOR_R_RG_NOT_READY;
    }
    gtavi_ped_group(m, player, group);
    ran_setup = 1;
  }
  // A new pursuit permits another setup for an empty group. It does not validate a
  // nonempty group left by the first setup.
  if (m->ac_rg_needs_leader) {
    gtavi_regroup_read read;
    if (m->played_identity.observed.ped != gtavi_player_ped_ptr(m)) {
      return GTAVI_ACTOR_R_RG_NOT_READY;
    }
    gtavi_ac_rg_read(m, &read, group);
    // A later valid read can admit a recruit, but it cannot witness the setup call.
    if (ran_setup) {
      m->ac_rg_after = read;
    }
    if (!gtavi_ac_rg_leader(&read)) {
      m->ac_regroup_why = GTAVI_REGROUP_NOT_LEADER;
      return GTAVI_ACTOR_R_RG_NOT_RESTORED;
    }
    m->ac_rg_ready = 1;
    m->ac_regroup_ok += (uint32_t)ran_setup;
  }
  return GTAVI_ACTOR_R_NONE;
}

GTAVI_SHARED void gtavi_ac_send_join(gtavi_worker_mem* m, uint32_t s, const uint64_t group[2]) {
  m->actors[s].group[0] = group[0];
  m->actors[s].group[1] = group[1];
  if (m->ac_rg_ready) {
    m->ac_rg_join_generation = m->played_identity.generation;
    m->ac_rg_recruit_id = m->actors[s].id;
    m->ac_rg_recruit_h[0] = m->actors[s].h[0];
    m->ac_rg_recruit_h[1] = m->actors[s].h[1];
    m->ac_rg_member = m->ac_rg_follower_combat = -1;
    m->ac_rg_follow_leader = 0;
    m->ac_rg_follow_samples = 0;
  }
  m->ac_gl_tick = 0;  // a good read: the next loss is recorded again
  m->ac_p_state4_tick = 0;
  // The group's size cells before the join (a raw reading for the failure snapshot; group handles
  // resolve through the calling script, so the read is pinned like the join).
  m->ac_join_size[0] = m->ac_join_size[1] = -1;
  if (GTAVI_NAT(m, GET_GROUP_SIZE)) {
    m->ac_scratch[0] = m->ac_scratch[1] = 0;
    GTAVI_ECALL2(m, GET_GROUP_SIZE, m->actors[s].group, GTAVI_PINNED,
                 (uint64_t)(uintptr_t)&m->ac_scratch[0], (uint64_t)(uintptr_t)&m->ac_scratch[1]);
    m->ac_join_size[0] = (int64_t)m->ac_scratch[0];
    m->ac_join_size[1] = (int64_t)m->ac_scratch[1];
  }
  if (m->actors[s].p_comp_held) {
    gtavi_ac_p_sep_apply(m, m->actors[s].group);
  }
  GTAVI_SEND2(m, s, SET_PED_AS_GROUP_MEMBER, GTAVI_PINNED, m->actors[s].group[0],
              m->actors[s].group[1]);
  m->actors[s].state = GTAVI_ACTOR_JOINING;
  m->actors[s].boarding = 0;
  if (m->actors[s].at_wheel) {
    gtavi_ac_wheel_end(m, s);
  }
  m->actors[s].since_tick = m->tick_count;
}

GTAVI_SHARED int gtavi_ac_join_existing(gtavi_worker_mem* m, uint32_t s, const uint64_t player[2]) {
  if (m->ac_rg_wait || m->ac_rg_ready || gtavi_ac_rg_gate(m, player) != GTAVI_ACTOR_R_NONE) {
    return 0;
  }
  uint64_t group[2];
  gtavi_ped_group(m, player, group);
  if (!group[0] && !group[1]) {
    return 0;
  }
  gtavi_ac_send_join(m, s, group);
  return 1;
}

GTAVI_SHARED int gtavi_ac_join(gtavi_worker_mem* m, uint32_t s, const uint64_t player[2]) {
  uint64_t group[2];
  if (gtavi_ac_prepare_group(m, player, group) != GTAVI_ACTOR_R_NONE ||
      (m->ac_rg_ready && (m->actors[s].spawned || m->actors[s].animal))) {
    return 0;
  }
  gtavi_ac_send_join(m, s, group);
  return 1;
}

// The first check after a loss: what the group table and the player's row hold, and what the
// player was doing (ac_gl). Read only.
static void gtavi_ac_group_loss(gtavi_worker_mem* m, uint32_t s, const uint64_t player[2]) {
  if (m->ac_gl_tick) {
    return;
  }
  m->ac_gl_tick = m->tick_count ? m->tick_count : 1u;
  for (int k = 0; k < 7; ++k) {
    m->ac_gl[k] = -1;
  }
  m->ac_gl[7] = m->health_now;
  m->ac_gl[8] = m->ws_level;
  m->ac_gl[9] = m->cur_veh_known ? (m->cur_veh[0] || m->cur_veh[1]) : -1;
  if (m->ac_group_table) {
    const uint8_t* g0 = ((const uint8_t* const*)(uintptr_t)m->ac_group_table)[0];
    m->ac_gl[0] = g0 != 0;
    if (g0) {
      m->ac_gl[1] = *(const int32_t*)(g0 + GTAVI_PED_GROUP_KIND_OFF);
      m->ac_gl[2] = *(const int32_t*)(g0 + GTAVI_PED_GROUP_LEADER_OFF);
    }
  }
  if (!m->entity_resolver) {
    return;
  }
  const uint8_t* ped = gtavi_entity_ptr(m, player);
  if (ped) {
    const uint32_t id = *(const uint32_t*)(ped + GTAVI_ENTITY_ID_OFFSET);
    m->ac_gl[3] = (int32_t)id;
    if (m->ac_group_row_fn) {
      const uint8_t* row = (const uint8_t*)(uintptr_t)gtavi_game_lookup(m->ac_group_row_fn, id);
      m->ac_gl[4] = row != 0;
      if (row) {
        m->ac_gl[5] = *(const int32_t*)(row + GTAVI_PED_GROUP_ROW_COUNT_OFF);
      }
    }
  }
  const uint8_t* fol = gtavi_entity_ptr(m, m->actors[s].h);
  if (fol) {
    m->ac_gl[6] = *(const int32_t*)(fol + GTAVI_ENTITY_ID_OFFSET);
  }
}

// The player's ped state as the game's member pass reads it for a leader (gameplay-params.h, the
// player's group), noted the first time it holds the value the pass takes for a leader who is
// down. Read only: the component leaf and two loads, each pointer checked.
GTAVI_SHARED void gtavi_ac_player_state_watch(gtavi_worker_mem* m, const uint64_t player[2]) {
  if (m->ac_p_state4_tick || !m->ac_health_comp_fn || !m->entity_resolver) {
    return;
  }
  const uint8_t* comp = (const uint8_t*)(uintptr_t)gtavi_entity_comp(
      m, player, GTAVI_ENTITY_TYPE_PED, m->ac_health_comp_fn);
  if (!comp) {
    return;
  }
  const uint8_t* block = *(const uint8_t* const*)(comp + GTAVI_PED_HEALTH_COMP_BLOCK_OFF);
  if (!block) {
    return;
  }
  const int32_t state = *(const int32_t*)(block + GTAVI_PED_HEALTH_BLOCK_STATE_OFF);
  if (state == GTAVI_PED_GROUP_LEADER_DOWN_STATE) {
    m->ac_p_state4_tick = m->tick_count ? m->tick_count : 1u;
  }
}

// Whether somebody is in the player's group as it is now. The group they joined must still be the
// player's: a long teleport can leave the player with another or an empty group, and asking about
// the old one would then say "Following" for somebody who does not follow. A changed or empty group
// is not membership: the tick (gtavi_worker_actors) counts them as strayed and may ask them back
// later.
GTAVI_SHARED int gtavi_ac_member(gtavi_worker_mem* m, uint32_t s) {
  uint64_t player[2];
  if (gtavi_ac_join_player(m, player)) {
    GTAVI_ECALL0(m, GET_PED_GROUP_INDEX, player, GTAVI_PINNED);
    if (!gtavi_same_veh(m->world_call.ret, m->actors[s].group)) {
      m->ac_group_moved++;
      gtavi_ac_group_loss(m, s, player);
      return 0;
    }
  } else if (m->ac_group_setup_fn) {
    return 0;
  }
  return gtavi_ret_bool(GTAVI_ECALL3(m, IS_PED_GROUP_MEMBER, m->actors[s].h, GTAVI_PINNED,
                                     m->actors[s].group[0], m->actors[s].group[1], 0));
}

// A strayed follower the game lists again in the group they left, under the same player group.
GTAVI_SHARED int gtavi_ac_back_in_group(gtavi_worker_mem* m, uint32_t s, const uint64_t player[2]) {
  const uint64_t* g = m->actors[s].group;
  GTAVI_ECALL0(m, GET_PED_GROUP_INDEX, player, GTAVI_PINNED);
  return (g[0] || g[1]) && gtavi_same_veh(m->world_call.ret, g) &&
         gtavi_ret_bool(
             GTAVI_ECALL3(m, IS_PED_GROUP_MEMBER, m->actors[s].h, GTAVI_PINNED, g[0], g[1], 0));
}

// Bring To Me's placement (and Keep Up's): GTAVI_ACTOR_BRING_M ahead of the player at pxyz, the
// player's height, SET_ENTITY_COORDS with the stock majority flags.
GTAVI_SHARED void gtavi_ac_place_by(gtavi_worker_mem* m, uint32_t s, const uint64_t player[2],
                                    const float p[3]) {
  float f[3];
  GTAVI_ECALL0(m, GET_ENTITY_FORWARD_VECTOR, player, GTAVI_PLAIN);
  gtavi_ret_vec3(m, f);
  uint64_t* a = m->world_call.args;
  a[2] = vec_xy(p[0] + f[0] * GTAVI_ACTOR_BRING_M, p[1] + f[1] * GTAVI_ACTOR_BRING_M);
  a[3] = vec_xy(p[2], 0.0f);
  a[4] = 0;  // stock majority (..., 0, 1, 1, 0, -1.0f), as Teleport Up
  a[5] = 1;
  a[6] = 1;
  a[7] = 0;
  a[8] = f32_bits(-1.0f);
  gtavi_send(m, (int)s, GTAVI_N_SET_ENTITY_COORDS, 9, GTAVI_PLAIN);
}

static int gtavi_ac_rg_follow(gtavi_worker_mem* m, uint32_t i, const float* pxyz,
                             int claimed, int member) {
  m->ac_rg_member = member;
  if (!claimed || !member || !pxyz || !m->played_identity.coherent) {
    m->ac_rg_follow_samples = 0;
    return 0;
  }
  if ((m->tick_count - m->actors[i].since_tick) % GTAVI_ACTOR_CHECK_TICKS) {
    return 0;
  }
  const uint64_t* player = m->played_identity.observed.h;
  const uint64_t* h = m->actors[i].h;
  float xyz[3];
  m->ac_rg_follow_tick = m->tick_count;
  m->ac_rg_follower_combat = -1;
  m->ac_rg_follow_leader = 0;
  if (gtavi_ac_rg_gate(m, player) != GTAVI_ACTOR_R_NONE || m->ac_rg_wanted != 0 ||
      !GTAVI_NAT(m, IS_PED_IN_COMBAT) || !GTAVI_NAT(m, IS_PED_ON_FOOT) ||
      !h[0] || !m->actors[i].ptr ||
      gtavi_entity_addr(m, h) != m->actors[i].ptr || !gtavi_entity_xyz(m, h, xyz)) {
    m->ac_rg_follow_samples = 0;
    return 0;
  }
  gtavi_regroup_read live;
  gtavi_ac_rg_read(m, &live, m->actors[i].group);
  m->ac_rg_follow_leader = (uint32_t)gtavi_ac_rg_leader(&live);
  m->ac_rg_follower_combat =
      gtavi_ret_bool(GTAVI_ECALL2(m, IS_PED_IN_COMBAT, h, GTAVI_PLAIN, 0, 0));
  if (!m->ac_rg_follow_leader || m->ac_rg_follower_combat ||
      !(gtavi_dist3_sq(xyz, pxyz) <= GTAVI_ACTOR_JOIN_RANGE_M * GTAVI_ACTOR_JOIN_RANGE_M) ||
      !gtavi_ped_on_foot(m, player) || !gtavi_ped_on_foot(m, h)) {
    m->ac_rg_follow_samples = 0;
    return 0;
  }
  float* prev_player = m->ac_rg_follow_player;
  float* prev_actor = m->ac_rg_follow_actor;
  const float px = pxyz[0] - prev_player[0], py = pxyz[1] - prev_player[1];
  const float ax = xyz[0] - prev_actor[0], ay = xyz[1] - prev_actor[1];
  prev_player[0] = pxyz[0];
  prev_player[1] = pxyz[1];
  prev_actor[0] = xyz[0];
  prev_actor[1] = xyz[1];

  const float player_step_sq = px * px + py * py, actor_step_sq = ax * ax + ay * ay;
  const float min_step_sq = 0.1f * 0.1f;
  const int player_moved = m->ac_rg_follow_samples && player_step_sq >= min_step_sq;
  // The first player step establishes the start. Only later aligned steps earn follow credit.
  if (m->ac_rg_follow_samples < 2 || !player_moved ||
      !(actor_step_sq >= min_step_sq && ax * px + ay * py > 0.0f)) {
    m->ac_rg_follow_samples = player_moved ? 2 : 1;
    prev_player[2] = prev_actor[2] = 0.0f;
    return 0;
  }
  m->ac_rg_follow_samples++;
  prev_player[2] += gtavi_icon_sqrt(player_step_sq);
  prev_actor[2] += gtavi_icon_sqrt(actor_step_sq);
  return m->ac_rg_follow_samples >= GTAVI_RG_FOLLOW_MIN_SAMPLES && prev_player[2] >= 2.0f &&
         prev_actor[2] >= 1.0f;
}

// Admit an armed recruit whose mission claim is verified on the original live actor: check group
// or regroup eligibility first, apply follower strands (including PCF 222), then send the join
// (raising separation range before SET_PED_AS_GROUP_MEMBER) or no-group follow task.
GTAVI_SHARED int gtavi_ac_p_recruit_admit(gtavi_worker_mem* m, uint32_t s, const uint64_t player[2],
                                          int have_ready_group, const uint64_t ready_group[2],
                                          const float* pxyz) {
  uint64_t group[2] = {0, 0};
  if (m->ac_group_setup_fn) {
    if (have_ready_group) {
      group[0] = ready_group[0];
      group[1] = ready_group[1];
    } else {
      if (m->ac_rg_ready && m->ac_rg_recruit_id == m->actors[s].id) {
        m->ac_rg_recruit_id = 0;
      }
      const int32_t check = gtavi_ac_prepare_group(m, player, group);
      if (check != GTAVI_ACTOR_R_NONE) {
        (void)gtavi_ac_release(m, s, 0, GTAVI_DEPART_WHY_JOIN_FAILED, 0);
        gtavi_ac_report(m, check, 0);
        return 0;
      }
      if (m->ac_rg_ready) {
        float cxyz[3];
        if (m->actors[s].animal || !pxyz || !gtavi_entity_xyz(m, m->actors[s].h, cxyz) ||
            gtavi_dist3_sq(cxyz, pxyz) > GTAVI_ACTOR_RADIUS * GTAVI_ACTOR_RADIUS) {
          (void)gtavi_ac_release(m, s, 0, GTAVI_DEPART_WHY_JOIN_FAILED, 0);
          gtavi_ac_report(m, GTAVI_ACTOR_R_RG_NOT_READY, 0);
          return 0;
        }
      }
      if (!gtavi_ac_p_actor_owned(m, s)) {
        (void)gtavi_ac_release(m, s, 0, GTAVI_DEPART_WHY_JOIN_FAILED, 0);
        gtavi_ac_report(m, GTAVI_ACTOR_R_UNVERIFIED, m->actors[s].id);
        return 0;
      }
    }
    m->actors[s].p_claim_wait = 0;
    gtavi_ac_p_apply(m, s, player);
    gtavi_ac_send_join(m, s, group);
    m->actors[s].recruited_tick = m->actors[s].since_tick;
    return 1;
  }
  const int have_group = gtavi_ac_prepare_group(m, player, group) == GTAVI_ACTOR_R_NONE &&
                         !(m->ac_rg_ready && (m->actors[s].spawned || m->actors[s].animal));
  if (!gtavi_ac_p_actor_owned(m, s)) {
    (void)gtavi_ac_release(m, s, 0, GTAVI_DEPART_WHY_JOIN_FAILED, 0);
    gtavi_ac_report(m, GTAVI_ACTOR_R_UNVERIFIED, m->actors[s].id);
    return 0;
  }
  if (have_group) {
    m->actors[s].p_claim_wait = 0;
    gtavi_ac_p_apply(m, s, player);
    gtavi_ac_send_join(m, s, group);
    m->actors[s].recruited_tick = m->actors[s].since_tick;
    return 1;
  }
  if (m->ac_p_follow_on && GTAVI_NAT(m, TASK_FOLLOW_TO_OFFSET_OF_ENTITY)) {
    gtavi_ac_p_apply(m, s, player);
    if (gtavi_ac_p_follow_start(m, s, player)) {
      m->actors[s].p_claim_wait = 0;
      m->actors[s].group[0] = m->actors[s].group[1] = 0;
      m->actors[s].state = GTAVI_ACTOR_JOINING;
      m->actors[s].boarding = 0;
      m->actors[s].since_tick = m->tick_count;
      m->actors[s].recruited_tick = m->tick_count;
      return 1;
    }
  }
  m->actors[s].state = GTAVI_ACTOR_JOINING;  // released below: no group, nothing joined
  (void)gtavi_ac_release(m, s, 0, GTAVI_DEPART_WHY_JOIN_FAILED, 0);
  gtavi_ac_report(m, GTAVI_ACTOR_R_NO_GROUP, 0);
  return 0;
}

static void gtavi_ac_p_claim_step(gtavi_worker_mem* m, uint32_t i, const float* pxyz,
                                  const uint64_t* player) {
  const uint64_t* h = m->actors[i].h;
  const uint32_t id = m->actors[i].id;
  const int checking = m->ac_rg_ready && m->ac_rg_recruit_id == id;
  if (gtavi_ac_p_actor_owned(m, i) && gtavi_may_send(m, (int)i)) {
    if (!player) {
      if (checking) {
        m->ac_rg_recruit_id = 0;
        gtavi_ac_rg_cancel_join(m, i);
      } else {
        (void)gtavi_ac_release(m, i, 0, GTAVI_DEPART_WHY_JOIN_FAILED, 0);
        gtavi_ac_report(m, GTAVI_ACTOR_R_UNVERIFIED, id);
      }
      return;
    }
    (void)gtavi_ac_p_recruit_admit(m, i, player, 0, 0, pxyz);
    return;
  }
  const uint32_t waited = m->tick_count - m->actors[i].since_tick;
  if (waited < GTAVI_ACTOR_JOIN_WINDOW_TICKS) {
    return;
  }
  m->ac_join_fail_claim++;
  m->ac_jf_tick = m->tick_count;
  m->ac_jf_group[0] = m->ac_jf_group[1] = 0;
  m->ac_jf_size[0] = m->ac_jf_size[1] = -1;
  m->ac_jf_claimed = 0;
  m->ac_jf_member = 0;
  m->ac_jf_in_group = GTAVI_NAT(m, IS_PED_IN_GROUP)
                          ? gtavi_ret_bool(GTAVI_ECALL1(m, IS_PED_IN_GROUP, h, GTAVI_PLAIN, 0))
                          : -1;
  uint64_t pl[2];
  m->ac_jf_player_combat =
      GTAVI_NAT(m, IS_PED_IN_COMBAT) && gtavi_player_handle(m, pl)
          ? gtavi_ret_bool(GTAVI_ECALL2(m, IS_PED_IN_COMBAT, pl, GTAVI_PLAIN, 0, 0))
          : -1;
  float q[3];
  m->ac_jf_dist = -1.0f;
  if (pxyz && gtavi_entity_xyz(m, h, q)) {
    m->ac_jf_dist = gtavi_dist3(q, pxyz);
  }
  if (++m->ac_join_streak >= GTAVI_ACTOR_JOIN_STREAK_MAX) {
    m->ac_join_pause_tick = m->tick_count ? m->tick_count : 1u;
  }
  if (checking) {
    m->ac_rg_recruit_id = 0;
    gtavi_ac_rg_cancel_join(m, i);
    return;
  }
  (void)gtavi_ac_release(m, i, 0, GTAVI_DEPART_WHY_JOIN_FAILED, 0);
  gtavi_ac_report(m,
                  m->ac_join_streak >= GTAVI_ACTOR_JOIN_STREAK_MAX ? GTAVI_ACTOR_R_JOINS_FAILING
                                                                   : GTAVI_ACTOR_R_UNVERIFIED,
                  id);
}

static void gtavi_ac_follow_unconfirmed(gtavi_worker_mem* m, uint32_t i) {
  m->actors[i].state = GTAVI_ACTOR_FOLLOW_UNCONFIRMED;
  m->actors[i].since_tick = m->tick_count;
  gtavi_ac_report(m, GTAVI_ACTOR_R_ORDER_UNVERIFIED, m->actors[i].id);
}

// A JOINING actor needs a claim and either membership or the optional direct Follow order.
// Recovery also needs sustained movement. After the applicable window, record which checks
// failed and a snapshot. A new recruit is undone; a still-claimed actor can retry from STRAYED.
// GTAVI_ACTOR_JOIN_STREAK_MAX failures in a row pause recruits for GTAVI_ACTOR_JOIN_PAUSE_TICKS.
GTAVI_SHARED void gtavi_ac_join_check(gtavi_worker_mem* m, uint32_t i, const float* pxyz,
                                      const uint64_t* player) {
  if (m->actors[i].p_rel_defer) {
    return;
  }
  if (m->actors[i].p_claim_wait) {
    const uint32_t id = m->actors[i].id;
    gtavi_ac_p_claim_step(m, i, pxyz, player);
    if (id == m->ac_recruit_join_id && m->actors[i].state != GTAVI_ACTOR_JOINING) {
      gtavi_ac_recruit_receipt(m);
    }
    return;
  }
  const uint64_t* h = m->actors[i].h;
  const uint32_t id = m->actors[i].id;
  const int was_new = m->actors[i].recruited_tick == m->actors[i].since_tick;
  const uint32_t waited = m->tick_count - m->actors[i].since_tick;
  const int checking = m->ac_rg_ready && m->ac_rg_recruit_id == id;
  if (gtavi_ac_p_strict_actor(m, i)) {
    const int id_state = gtavi_ac_identity_state(m, h, m->actors[i].ptr, m->actors[i].model);
    if (id_state == GTAVI_AC_ID_GONE) {
      gtavi_ac_jobs_lost(m, m->actors[i].id, 0);
      gtavi_ac_lose(m, i);
      gtavi_ac_join_report(m, GTAVI_ACTOR_R_GONE, id);
      return;
    }
    if (id_state == GTAVI_AC_ID_UNREADABLE) {
      if (checking) {
        m->ac_rg_follow_samples = 0;
      }
      if (waited < (checking ? GTAVI_RG_FOLLOW_LIMIT_TICKS : GTAVI_ACTOR_JOIN_WINDOW_TICKS)) {
        return;
      }
      m->ac_join_fail_claim++;
      m->ac_jf_tick = m->tick_count;
      m->ac_jf_group[0] = m->actors[i].group[0];
      m->ac_jf_group[1] = m->actors[i].group[1];
      m->ac_jf_size[0] = m->ac_join_size[0];
      m->ac_jf_size[1] = m->ac_join_size[1];
      m->ac_jf_claimed = 0;
      m->ac_jf_member = 0;
      m->ac_jf_in_group = -1;
      m->ac_jf_player_combat = -1;
      m->ac_jf_dist = -1.0f;
      if (was_new && ++m->ac_join_streak >= GTAVI_ACTOR_JOIN_STREAK_MAX) {
        m->ac_join_pause_tick = m->tick_count ? m->tick_count : 1u;
      }
      if (checking) {
        m->ac_rg_recruit_id = 0;
        gtavi_ac_rg_cancel_join(m, i);
        return;
      }
      if (was_new) {
        (void)gtavi_ac_release(m, i, 0, GTAVI_DEPART_WHY_JOIN_FAILED, 0);
        gtavi_ac_join_report(m,
                             m->ac_join_streak >= GTAVI_ACTOR_JOIN_STREAK_MAX
                                 ? GTAVI_ACTOR_R_JOINS_FAILING
                                 : GTAVI_ACTOR_R_UNVERIFIED,
                             id);
        return;
      }
      if (m->actors[i].spawned && !gtavi_ac_p_any_armed(m)) {
        gtavi_ac_follow_unconfirmed(m, i);
        return;
      }
      m->actors[i].state = GTAVI_ACTOR_STRAYED;
      m->actors[i].since_tick = m->tick_count;
      gtavi_ac_join_report(m, GTAVI_ACTOR_R_REJOIN_FAILED, id);
      return;
    }
  }
  const int claimed = was_new && !gtavi_ac_p_any_armed(m)
                          ? gtavi_ret_bool(GTAVI_ECALL0(m, IS_ENTITY_A_MISSION_ENTITY, h, GTAVI_PLAIN))
                          : !m->actors[i].claim_lost && gtavi_ac_claimed(m, i);
  const int member = (m->actors[i].group[0] || m->actors[i].group[1]) ? gtavi_ac_member(m, i) : 0;
  if (m->actors[i].spawned && m->actors[i].passive && !gtavi_ac_p_any_armed(m)) {
    // Stop can catch a posted join. Observe membership without resuming
    // Follow, issuing a stand, or treating a failed join as a dismissal.
    m->actors[i].state = !claimed ? GTAVI_ACTOR_FOLLOW_UNCONFIRMED
                         : member ? GTAVI_ACTOR_FOLLOWING
                                  : GTAVI_ACTOR_STRAYED;
    m->actors[i].since_tick = m->tick_count;
    if (m->ac_req_id == id &&
        (m->ac_reply == GTAVI_ACTOR_R_LET_LEAVING || m->ac_reply == GTAVI_ACTOR_R_CALL_LEAVING)) {
      gtavi_ac_report(m, !claimed ? GTAVI_ACTOR_R_ORDER_UNVERIFIED
                         : member ? GTAVI_ACTOR_R_FOLLOWING : GTAVI_ACTOR_R_REJOIN_FAILED, id);
    }
    return;
  }
  int follow_ok = member;
  if (!follow_ok && m->ac_p_follow_on && m->actors[i].p_follow_active) {
    if (GTAVI_NAT(m, GET_SCRIPT_TASK_STATUS)) {
      const int32_t st = gtavi_ret_i32(
          GTAVI_ECALL2(m, GET_SCRIPT_TASK_STATUS, h, GTAVI_PLAIN, GTAVI_ACTOR_FOLLOW_TASK, 0));
      follow_ok = st == 0 || st == 1;
    } else {
      follow_ok = 1;
    }
  }
  const int follows = checking && gtavi_ac_rg_follow(m, i, pxyz, claimed, member);
  if (claimed && follow_ok && (!checking || follows)) {
    if (checking) {
      m->ac_rg_ready = m->ac_rg_needs_leader = 0;
    }
    m->ac_join_late += waited > 1u;
    m->ac_join_streak = 0;
    m->actors[i].state = GTAVI_ACTOR_FOLLOWING;
    if (!m->actors[i].spawned && !m->actors[i].claim_ended) m->actors[i].passive = 0;
    m->actors[i].p_join_added = 0;
    m->actors[i].since_tick = m->tick_count;
    if (gtavi_ac_p_any_armed(m) && player) {
      gtavi_ac_p_apply(m, i, player);
      if (m->ac_p_follow_on && !m->actors[i].p_follow_active && gtavi_ped_on_foot(m, h) &&
          (!member || gtavi_ped_on_foot(m, player))) {
        (void)gtavi_ac_p_follow_start(m, i, player);
      }
    }
    m->ac_recruits += was_new && !m->actors[i].spawned;
    gtavi_ac_join_report(m,
                         !was_new               ? GTAVI_ACTOR_R_FOLLOWING
                         : m->actors[i].spawned ? GTAVI_ACTOR_R_SPAWNED
                                                : GTAVI_ACTOR_R_RECRUITED,
                         id);
    return;
  }
  if (waited < (checking ? GTAVI_RG_FOLLOW_LIMIT_TICKS : GTAVI_ACTOR_JOIN_WINDOW_TICKS)) {
    return;  // a join may show a few ticks later
  }
  if (claimed) {
    m->ac_join_fail_member++;
  } else {
    m->ac_join_fail_claim++;
  }
  m->ac_jf_tick = m->tick_count;
  m->ac_jf_group[0] = m->actors[i].group[0];
  m->ac_jf_group[1] = m->actors[i].group[1];
  m->ac_jf_size[0] = m->ac_join_size[0];
  m->ac_jf_size[1] = m->ac_join_size[1];
  m->ac_jf_claimed = claimed;
  m->ac_jf_member = member;
  m->ac_jf_in_group = GTAVI_NAT(m, IS_PED_IN_GROUP)
                          ? gtavi_ret_bool(GTAVI_ECALL1(m, IS_PED_IN_GROUP, h, GTAVI_PLAIN, 0))
                          : -1;
  uint64_t pl[2];
  m->ac_jf_player_combat =
      GTAVI_NAT(m, IS_PED_IN_COMBAT) && gtavi_player_handle(m, pl)
          ? gtavi_ret_bool(GTAVI_ECALL2(m, IS_PED_IN_COMBAT, pl, GTAVI_PLAIN, 0, 0))
          : -1;
  float q[3];
  m->ac_jf_dist = -1.0f;
  if (pxyz && gtavi_entity_xyz(m, h, q)) {
    m->ac_jf_dist = gtavi_dist3(q, pxyz);
  }
  if (was_new && ++m->ac_join_streak >= GTAVI_ACTOR_JOIN_STREAK_MAX) {
    m->ac_join_pause_tick = m->tick_count ? m->tick_count : 1u;  // only new recruits pause recruits
  }
  if (checking) {
    m->ac_rg_recruit_id = 0;
  }
  if (was_new && m->ac_p_spawn_nogroup_on && m->actors[i].spawned && claimed) {
    m->actors[i].p_join_added = 0;
    if (m->ac_p_follow_on && !m->actors[i].p_follow_active && gtavi_ped_on_foot(m, h)) {
      if (player && gtavi_ac_p_follow_start(m, i, player)) {
        m->actors[i].group[0] = m->actors[i].group[1] = 0;
        m->actors[i].since_tick = m->tick_count;
        return;
      }
    }
    gtavi_ac_p_follow_cancel(m, i);
    m->actors[i].group[0] = m->actors[i].group[1] = 0;
    m->actors[i].state = GTAVI_ACTOR_HOLDING;
    if (gtavi_ac_stand(m, i)) {
      gtavi_ac_join_report(m, GTAVI_ACTOR_R_SPAWNED_HOLDING, id);
    } else if (id == m->psp_join_id) {
      m->psp_join_id = 0;
      m->psp_reply = GTAVI_ACTOR_R_ORDER_UNVERIFIED;
      m->psp_reply_tick = m->tick_count;
    }
    return;
  }
  if (!was_new && !claimed && m->actors[i].spawned && !gtavi_ac_p_any_armed(m)) {
    gtavi_ac_follow_unconfirmed(m, i);
    return;
  }
  if (!was_new && claimed) {
    gtavi_ac_p_follow_cancel(m, i);
    gtavi_ac_p_undo_join(m, i);
    m->actors[i].state = GTAVI_ACTOR_STRAYED;  // still ours: join unconfirmed
    m->actors[i].since_tick = m->tick_count;
    m->actors[i].far = m->ac_jf_dist > GTAVI_ACTOR_JOIN_RANGE_M;
    gtavi_ac_join_report(m, m->actors[i].far ? GTAVI_ACTOR_R_TOO_FAR : GTAVI_ACTOR_R_REJOIN_FAILED,
                         id);
    return;
  }
  if (checking) {
    gtavi_ac_rg_cancel_join(m, i);
    return;
  }
  (void)gtavi_ac_release(m, i, 0, GTAVI_DEPART_WHY_JOIN_FAILED, 0);
  gtavi_ac_join_report(m,
                       was_new && m->ac_join_streak >= GTAVI_ACTOR_JOIN_STREAK_MAX
                           ? GTAVI_ACTOR_R_JOINS_FAILING
                           : GTAVI_ACTOR_R_UNVERIFIED,
                       id);
}

// 1 while recruits pause after GTAVI_ACTOR_JOIN_STREAK_MAX failed joins in a row.
GTAVI_SHARED int gtavi_ac_join_paused(const gtavi_worker_mem* m) {
  return m->ac_join_pause_tick &&
         m->tick_count - m->ac_join_pause_tick < GTAVI_ACTOR_JOIN_PAUSE_TICKS;
}

// Why candidate c (found = the search reported it) cannot be taken: GTAVI_ACTOR_R_NONE when it is
// an existing, living, human non-player that no script holds and that is not `player`. Shared by
// Recruit and Play As, so both apply the same filters.
GTAVI_SHARED int32_t gtavi_ac_refusal(gtavi_worker_mem* m, int found, const uint64_t c[2],
                                      const uint64_t player[2]) {
  if (!found || (!c[0] && !c[1]) ||
      !gtavi_ret_bool(GTAVI_ECALL0(m, DOES_ENTITY_EXIST, c, GTAVI_PLAIN)) ||
      (c[0] == player[0] && c[1] == player[1])) {
    return GTAVI_ACTOR_R_NO_ONE;
  }
  if (gtavi_ret_bool(GTAVI_ECALL0(m, IS_ENTITY_A_VEHICLE, c, GTAVI_PLAIN)) ||
      !gtavi_ret_bool(GTAVI_ECALL0(m, IS_PED_HUMAN, c, GTAVI_PLAIN))) {
    return GTAVI_ACTOR_R_NOT_HUMAN;
  }
  if (gtavi_ret_bool(GTAVI_ECALL0(m, IS_PED_A_PLAYER, c, GTAVI_PLAIN))) {
    return GTAVI_ACTOR_R_PLAYER;
  }
  if (gtavi_ret_bool(GTAVI_ECALL1(m, IS_PED_DEAD_OR_DYING, c, GTAVI_PLAIN, 1))) {
    return GTAVI_ACTOR_R_DEAD;
  }
  if (gtavi_ret_bool(GTAVI_ECALL0(m, IS_ENTITY_A_MISSION_ENTITY, c, GTAVI_PLAIN))) {
    return GTAVI_ACTOR_R_TAKEN;  // a story script's (or already ours)
  }
  if (!gtavi_ped_comp_present(m, c, m->ped_comp_lookup_fn)) {
    return GTAVI_ACTOR_R_REFUSED;  // the weapon natives read that component unchecked
  }
  return GTAVI_ACTOR_R_NONE;
}

// 1 when the ped leads a group of its own that has a follower: recruited, its followers would stay
// its own (they boarded its car and took the seats a ride needs). Read-only, from the ped's group
// row, the group table and the ped pool; 0 when any of them is not readable.
GTAVI_SHARED int gtavi_ac_leads_group(const gtavi_worker_mem* m, uint64_t ptr) {
  gtavi_veh_pool pool;
  if (!ptr || !m->ac_group_row_fn || !m->ac_group_table ||
      !gtavi_pool_get_at(m->ped_pool_ptr_addr, &pool)) {
    return 0;
  }
  const uint8_t* ped = (const uint8_t*)(uintptr_t)ptr;
  const uint8_t* row = (const uint8_t*)(uintptr_t)gtavi_game_lookup(
      m->ac_group_row_fn, *(const uint32_t*)(ped + GTAVI_ENTITY_ID_OFFSET));
  if (!row || *(const int32_t*)(row + GTAVI_PED_GROUP_ROW_COUNT_OFF) <= 0 ||
      row[GTAVI_PED_GROUP_ROW_INDEX_OFF] == 0xffu) {
    return 0;
  }
  const uint8_t* g =
      ((const uint8_t* const*)(uintptr_t)m->ac_group_table)[row[GTAVI_PED_GROUP_ROW_INDEX_OFF]];
  if (!g || *(const int32_t*)(g + GTAVI_PED_GROUP_KIND_OFF) == GTAVI_PED_GROUP_KIND_PLAYER) {
    return 0;
  }
  // The leader's token names a pool slot and its generation, as the member pass checks it.
  const uint32_t lead = *(const uint32_t*)(g + GTAVI_PED_GROUP_LEADER_OFF);
  const uint32_t li = lead & GTAVI_PED_GROUP_TOKEN_NONE;
  if (lead == GTAVI_PED_GROUP_TOKEN_NONE || li >= pool.cap || !gtavi_veh_pool_occupied(&pool, li) ||
      (pool.flags[li] & 0x07fe0000u) != (lead & 0xfffe0000u) ||
      gtavi_veh_pool_entity(&pool, li) != ped) {
    return 0;
  }
  for (uint32_t i = 0; i < GTAVI_PED_GROUP_FOLLOWER_SLOTS; ++i) {
    if (*(const uint32_t*)(g + GTAVI_PED_GROUP_SLOT0_OFF + i * GTAVI_PED_GROUP_SLOT_STRIDE) !=
        GTAVI_PED_GROUP_TOKEN_NONE) {
      return 1;
    }
  }
  return 0;
}
