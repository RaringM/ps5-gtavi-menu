// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) RaringM
// Readouts for diagnostic builds. They only read the game, and the shipped menu does not arm them.

#include "menu/core/worker_internal.h"
#include "menu/features/people/people.h"
#include "menu/features/weapons/weapons.h"

// The aim diagnostic: each getter called as the stock scripts do (player index 0, a zeroed 16-byte
// out), its buffer trusted only on a return of 1, then counted beside the Looked At reading.
GTAVI_SHARED void gtavi_worker_aim_diag(gtavi_worker_mem* m) {
  if (!m->aim_diag_enabled || m->release_all || m->tick_count % GTAVI_AIM_DIAG_PERIOD != 0) {
    return;
  }
  uint64_t self[2];
  if (!gtavi_player_ped_ptr(m) || !gtavi_player_handle(m, self)) {
    return;
  }
  static const int ids[4] = {
      GTAVI_N_GET_ENTITY_PLAYER_IS_FREE_AIMING_AT, GTAVI_N_GET_PLAYER_TARGET_ENTITY,
      GTAVI_N_GET_PLAYER_FREE_AIM_CLOSEST_ENTITY, GTAVI_N_GET_PLAYER_AIM_ENTITY_C60B};
  const int in_veh = m->cur_veh_known && (m->cur_veh[0] || m->cur_veh[1]);
  const uint32_t state = (in_veh ? GTAVI_AIM_S_VEHICLE : 0u) |
                         (((m->pad_analog >> 16) & 0xffu) > GTAVI_AIM_L2_MIN ? GTAVI_AIM_S_L2 : 0u);
  uint32_t mask = 0, rets = 0;
  for (int g = 0; g < 4; ++g) {
    if (!m->nat[ids[g]]) {
      continue;
    }
    uint32_t out[4];
    gtavi_zero_u32(out, 4);
    m->world_call.args[0] = 0;  // player index 0
    m->world_call.args[1] = gtavi_ptr_cell(out);
    gtavi_world_call(m, m->nat[ids[g]], 2);
    const uint64_t h[2] = {(uint64_t)out[0] | ((uint64_t)out[1] << 32),
                           (uint64_t)out[2] | ((uint64_t)out[3] << 32)};
    if (!(m->world_call.ret[0] & 0xff)) {
      m->aim_writes_on_miss[g] += (uint32_t)(h[0] || h[1]);
      continue;
    }
    rets |= 1u << g;
    if ((!h[0] && !h[1]) || gtavi_same_veh(h, self)) {
      continue;
    }
    mask |= 1u << g;
    m->aim_hits[g]++;
    m->aim_hits_by_state[state][g]++;
    m->aim_same_la[g] += (uint32_t)(m->la_kind >= GTAVI_LA_PERSON && gtavi_same_veh(h, m->la.h));
    m->aim_last[g][0] = h[0];
    m->aim_last[g][1] = h[1];
  }
  m->aim_polls++;
  m->aim_polls_by_state[state]++;
  m->aim_state_last = state;
  m->aim_ret_last = rets;
  m->aim_mask_last = mask;
  m->aim_mask_hist[mask]++;
}

// The player actor (the player ped global's CPed*, 0 when none) and its effect component (0 when
// the actor, its slot-51 row or the component is missing). ped_effect_row_fn must be bound.
GTAVI_SHARED const uint8_t* gtavi_sfx_component(const gtavi_worker_mem* m, uint64_t* actor_out) {
  const uint8_t* actor = *(const uint8_t* const*)(uintptr_t)m->player_ped_global;
  const uint8_t* row =
      actor ? (const uint8_t*)(uintptr_t)gtavi_game_lookup(
                  m->ped_effect_row_fn, *(const uint32_t*)(actor + GTAVI_ENTITY_ID_OFFSET))
            : 0;
  *actor_out = (uint64_t)(uintptr_t)actor;
  return row ? *(const uint8_t* const*)(row + GTAVI_PED_EFFECT_COMPONENT_OFFSET) : 0;
}

// Shot effect channels (read only; worker_core.h sfx_*): the player actor's effect component and
// its encoded flag bytes, every readings period. Nothing is written.
GTAVI_SHARED void gtavi_worker_sfx_sample(gtavi_worker_mem* m) {
  if (!m->sfx_enabled || !m->ped_effect_row_fn || !m->player_ped_global ||
      m->tick_count % GTAVI_READINGS_PERIOD) {
    return;
  }
  uint64_t actor = 0;
  const uint8_t* comp = gtavi_sfx_component(m, &actor);
  m->sfx_reads++;
  m->sfx_tick = m->tick_count ? m->tick_count : 1u;
  m->sfx_actor = actor;
  if (!comp) {
    m->sfx_ok = GTAVI_SFX_REFUSED;
    m->sfx_double_short = -1;
    return;
  }
  const int32_t before = m->sfx_ok == GTAVI_SFX_READ ? m->sfx_double_short : -1;
  for (int i = 0; i < 4; ++i) {
    m->sfx_raw[i] = comp[GTAVI_PED_EFFECT_FLAGS_OFFSET + i];
  }
  m->sfx_logical_108 = gtavi_sfx_decode(m->sfx_raw[0], m->sfx_raw[1]);
  m->sfx_logical = gtavi_sfx_decode(m->sfx_raw[2], m->sfx_raw[3]);
  m->sfx_double_short = (m->sfx_logical & 1u) ? 0 : 1;
  m->sfx_ok = GTAVI_SFX_READ;
  if (before >= 0 && before != m->sfx_double_short) {
    m->sfx_changes++;
  }
}

// Read-only pool check: once per menu open while the player is in a vehicle.
GTAVI_SHARED void gtavi_worker_pool_check(gtavi_worker_mem* m) {
  if (!m->spawn_enabled || !m->pool_check_enabled || !m->core.state.open) {
    if (!m->core.state.open) {
      m->pool_check_done = 0;  // the next open checks again
    }
    return;
  }
  if (m->pool_check_done || !m->cur_veh_known || (!m->cur_veh[0] && !m->cur_veh[1]) ||
      !m->entity_resolver) {
    return;
  }
  m->pool_check_done = 1;
  m->pool_check_ok = 0;
  m->pool_slot = -1;
  gtavi_veh_pool pool;
  if (!gtavi_veh_pool_get(m, &pool)) {
    return;
  }
  m->pool_cap = pool.cap;
  m->pool_live = pool.live;
  m->pool_stride = pool.stride;
  m->pool_mask = pool.mask;
  const uint8_t* ent = gtavi_entity_ptr(m, m->cur_veh);
  m->pool_veh_ptr = (uint64_t)(uintptr_t)ent;
  if (!ent || ent < pool.entries) {
    return;
  }
  const uint64_t off = (uint64_t)(ent - pool.entries);
  if (off % pool.stride || off / pool.stride >= pool.cap) {
    return;
  }
  const uint32_t slot = (uint32_t)(off / pool.stride);
  m->pool_slot = (int32_t)slot;
  m->pool_slot_flags = pool.flags[slot];
  m->pool_ent_id = *(const uint32_t*)(ent + GTAVI_ENTITY_ID_OFFSET);
  m->pool_ent_type = ent[GTAVI_ENTITY_TYPE_OFFSET];
  m->pool_model_raw = gtavi_entity_model_raw(ent);
  m->pool_model_native = GTAVI_ECALL0(m, GET_ENTITY_MODEL, m->cur_veh, GTAVI_PLAIN);
  m->pool_check_ok = gtavi_veh_pool_occupied(&pool, slot) &&
                     m->pool_ent_type == GTAVI_ENTITY_TYPE_VEHICLE &&
                     (m->pool_ent_id & GTAVI_VEH_POOL_OCCUPIED) == slot && m->pool_model_raw &&
                     m->pool_model_raw == m->pool_model_native;
}

// The search probe's flag combinations: cells 3, 4, 6, 7, 8, 9 of the native. Its wrapper passes
// 3/4/6 and, on the stack, 7/9/8 to the filter each ped goes through (0x6c787e0). Rows of the
// game's own callers: 0 is the form the worker uses (call 0x2EF967F2ED888B0F), 4 the pianist, 6 the
// arcade, 7 call 0xDA2235468EE78218.
static const uint8_t k_sp_flags[GTAVI_SP_COMBOS][6] = {
    {0, 1, 0, 1, 1, 0}, {1, 1, 0, 1, 1, 0}, {0, 1, 0, 1, 1, 1}, {1, 1, 0, 1, 1, 1},
    {1, 1, 1, 0, 1, 1}, {1, 1, 1, 1, 1, 1}, {1, 0, 0, 0, 1, 0}, {0, 1, 0, 1, 0, 0},
};

// GET_CLOSEST_PED crashes the game when a person near lacks a component
// (GTAVI_PED_COMP_LOOKUP_LIVE): a diagnostic build may take that risk, a row may not.
GTAVI_SHARED void gtavi_worker_search_probe(gtavi_worker_mem* m) {
  if (!m->sp_enabled || m->release_all || !GTAVI_NAT(m, GET_CLOSEST_PED) ||
      (m->sp_passes && m->tick_count - m->sp_last_tick < GTAVI_SP_PERIOD)) {
    return;
  }
  uint64_t player[2];
  float p[3];
  if (!gtavi_player_handle(m, player) || !gtavi_entity_xyz(m, player, p)) {
    return;
  }
  m->sp_last_tick = m->tick_count;
  m->sp_passes++;
  for (uint32_t i = 0; i < GTAVI_SP_COMBOS; ++i) {
    const uint8_t* f = k_sp_flags[i];
    uint64_t* a = m->world_call.args;
    m->ac_scratch[0] = m->ac_scratch[1] = 0;
    a[0] = (uint64_t)f32_bits(p[0]) | (uint64_t)f32_bits(p[1]) << 32;
    a[1] = f32_bits(p[2]);
    a[2] = f32_bits(GTAVI_ACTOR_RADIUS);
    a[3] = f[0];
    a[4] = f[1];
    a[5] = (uint64_t)(uintptr_t)m->ac_scratch;
    a[6] = f[2];
    a[7] = f[3];
    a[8] = f[4];
    a[9] = f[5];
    gtavi_world_call(m, GTAVI_NAT(m, GET_CLOSEST_PED), 10);
    const int found = (int)(m->world_call.ret[0] & 0xff);
    const uint64_t c[2] = {m->ac_scratch[0], m->ac_scratch[1]};
    m->sp_h[2 * i] = c[0];
    m->sp_h[2 * i + 1] = c[1];
    m->sp_last[i] = 0;
    if (!found || (!c[0] && !c[1])) {
      continue;
    }
    m->sp_found[i]++;
    if (c[0] == player[0] && c[1] == player[1]) {
      m->sp_player[i]++;
      m->sp_last[i] = 1;
      continue;
    }
    m->sp_other[i]++;
    m->sp_last[i] = 2;
    m->sp_human[i] += gtavi_ret_bool(GTAVI_ECALL0(m, IS_PED_HUMAN, c, GTAVI_PLAIN));
    m->sp_mission[i] += gtavi_ret_bool(GTAVI_ECALL0(m, IS_ENTITY_A_MISSION_ENTITY, c, GTAVI_PLAIN));
    m->sp_model[i] = GTAVI_ECALL0(m, GET_ENTITY_MODEL, c, GTAVI_PLAIN);
    float q[3];
    if (gtavi_entity_xyz(m, c, q)) {
      m->sp_dist2[i] = gtavi_dist3_sq(q, p);
    }
  }
}
