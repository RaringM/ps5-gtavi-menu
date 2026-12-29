// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) RaringM
// The player, other people and vehicles as the game knows them: handles, addresses, components,
// pools, and the camera's look direction (game.h).

#include "menu/core/worker_internal.h"

__attribute__((noinline)) int gtavi_player_character(const gtavi_worker_mem* m) {
  if (!m) {
    return GTAVI_CHAR_ANY;
  }
  if (m->player_model == GTAVI_MODEL_LUCIA) {
    return GTAVI_CHAR_LUCIA;
  }
  if (m->player_model == GTAVI_MODEL_JASON) {
    return GTAVI_CHAR_JASON;
  }
  return GTAVI_CHAR_ANY;
}

// The game is up: a player ped, the HUD initialized, and the HUD object + help history present.
// The "menu loaded" tip and Keep Features On's restore wait on it.
GTAVI_SHARED int gtavi_game_ready(const gtavi_worker_mem* m) {
  if (!m->hud_object_ptr || !m->hud_init_guard || !m->help_history_ptr) {
    return 0;
  }
  if (!m->player_ped_global || !*(void* const*)(uintptr_t)m->player_ped_global) {
    return 0;
  }
  if (!*(const volatile uint8_t*)(uintptr_t)m->hud_init_guard) {
    return 0;
  }
  const uint64_t hud = *(const volatile uint64_t*)(uintptr_t)m->hud_object_ptr;
  return hud && *(const volatile uint64_t*)(uintptr_t)m->help_history_ptr;
}

// The local player's 16-byte handle via GET_PLAYER_PED(0) into h[0..1]. 0 if unavailable.
GTAVI_SHARED int gtavi_player_handle(gtavi_worker_mem* m, uint64_t h[2]) {
  if (!GTAVI_NAT(m, GET_PLAYER_PED)) {
    return 0;
  }
  GTAVI_CALL1(m, GET_PLAYER_PED, GTAVI_PLAIN, 0);  // player index 0
  gtavi_ret_handle(m, h);
  return (h[0] || h[1]) ? 1 : 0;
}

// The entity behind a handle, or NULL. The game's resolver takes the two cells writable, so it
// gets a copy. The caller knows the resolver is bound.
GTAVI_SHARED GTAVI_OUTLINE const uint8_t* gtavi_entity_ptr(gtavi_worker_mem* m,
                                                           const uint64_t h[2]) {
  uint64_t handle[2] = {h[0], h[1]};
  return gtavi_game_resolve(m->entity_resolver, &handle[0]);
}

// What the lookup `fn` returns for the id of the entity behind h, when that entity is of `type`:
// 0 = no entity, another type, or the lookup's own 0. The caller knows both are bound.
GTAVI_SHARED uint64_t gtavi_entity_comp(gtavi_worker_mem* m, const uint64_t h[2], uint8_t type,
                                        uint64_t fn) {
  const uint8_t* ent = gtavi_entity_ptr(m, h);
  if (!ent || ent[GTAVI_ENTITY_TYPE_OFFSET] != type) {
    return 0;
  }
  return gtavi_game_lookup(fn, *(const uint32_t*)(ent + GTAVI_ENTITY_ID_OFFSET));
}

// 1 when the ped behind h has the component that the lookup fn returns. A miss is counted.
//
// Why it is asked: IS_PED_ON_FOOT (0x6c35ed0) looks a component up by the ped's id
// (0x00011360([ped+0x9c])) and reads it without a check. For a ped that exists but has no such
// component, yet or any more, that crashes the game (rip 0x7035fbe, read 0x3c0). So the lookup is
// asked first, and a ped without the component reads as not on foot, which every caller refuses or
// skips. Without a bound lookup or resolver (host builds) every ped passes.
GTAVI_SHARED int gtavi_ped_comp_present(gtavi_worker_mem* m, const uint64_t h[2], uint64_t fn) {
  if (!fn || !m->entity_resolver) {
    return 1;
  }
  if (gtavi_entity_comp(m, h, GTAVI_ENTITY_TYPE_PED, fn)) {
    return 1;
  }
  m->ped_comp_misses++;
  return 0;
}

GTAVI_SHARED int gtavi_ped_on_foot(gtavi_worker_mem* m, const uint64_t h[2]) {
  return gtavi_ped_comp_present(m, h, m->ped_comp_lookup_fn) &&
         gtavi_ret_bool(GTAVI_ECALL0(m, IS_PED_ON_FOOT, h, GTAVI_PLAIN));
}

GTAVI_SHARED __attribute__((noinline)) uint64_t gtavi_player_ped_ptr(const gtavi_worker_mem* m) {
  return m->player_ped_global ? (uint64_t)(uintptr_t)*(void* const*)(uintptr_t)m->player_ped_global
                              : 0;
}

GTAVI_SHARED int gtavi_same_veh(const uint64_t a[2], const uint64_t b[2]) {
  return a[0] == b[0] && a[1] == b[1];
}

// Compares who is behind h now, by address and by handle, with `ptr`, the entity the caller
// recorded (0 = none). The player can change at any update, so ask right before the act, and again
// after any native called in between.
GTAVI_SHARED GTAVI_OUTLINE int gtavi_ped_state(gtavi_worker_mem* m, const uint64_t h[2],
                                               uint64_t ptr) {
  uint64_t player[2];
  const int read = gtavi_player_handle(m, player);
  const uint64_t now = m->entity_resolver ? gtavi_entity_addr(m, h) : 0;
  if (ptr && now && now != ptr) {
    return GTAVI_PED_LOST;
  }
  const uint64_t ped = gtavi_player_ped_ptr(m);  // last: a plain load
  return read && !gtavi_same_veh(player, h) && now && ped && now != ped ? GTAVI_PED_SAME
                                                                        : GTAVI_PED_WAIT;
}

// Whether the person behind h may be deleted, released or ordered. A failed reading is a no.
GTAVI_SHARED int gtavi_ped_is_other(gtavi_worker_mem* m, const uint64_t h[2], uint64_t ptr) {
  return gtavi_ped_state(m, h, ptr) == GTAVI_PED_SAME;
}

// --- Vehicle pool reads (read-only, every pointer checked). ---

// A pool (vehicle or ped) from the address of its pointer. 0 unless its layout is the one found in
// the game's code (stride 0x100, mask 0x1ffff).
GTAVI_SHARED int gtavi_pool_get_at(uint64_t ptr_addr, gtavi_veh_pool* out) {
  if (!ptr_addr) {
    return 0;
  }
  const uint8_t* p = *(const uint8_t* const volatile*)(uintptr_t)ptr_addr;
  if (!p) {
    return 0;
  }
  out->entries = *(const uint8_t* const*)p;
  out->stride = *(const uint32_t*)(p + 0x08);
  out->cap = *(const uint32_t*)(p + 0x0c);
  out->live = *(const uint32_t*)(p + 0x10);
  out->flags = *(const uint32_t* const*)(p + 0x20);
  out->mask = *(const uint32_t*)(p + 0x28);
  return out->entries && out->flags && out->stride == GTAVI_VEH_POOL_STRIDE &&
         out->mask == GTAVI_VEH_POOL_OCCUPIED && out->cap > 0 && out->live <= out->cap;
}

GTAVI_SHARED int gtavi_veh_pool_get(const gtavi_worker_mem* m, gtavi_veh_pool* out) {
  return gtavi_pool_get_at(m->veh_pool_ptr_addr, out);
}

GTAVI_SHARED int gtavi_veh_pool_occupied(const gtavi_veh_pool* pool, uint32_t i) {
  return (pool->flags[i] & pool->mask) == pool->mask;
}

GTAVI_SHARED const uint8_t* gtavi_veh_pool_entity(const gtavi_veh_pool* pool, uint32_t i) {
  return pool->entries + (uint64_t)i * pool->stride;
}

// [[ent+0x20]+0x60]: the model ID of a constructed vehicle (0 while info is not set).
GTAVI_SHARED uint64_t gtavi_entity_model_raw(const uint8_t* ent) {
  const uint8_t* info = *(const uint8_t* const*)(ent + GTAVI_ENTITY_INFO_OFFSET);
  return info ? *(const uint64_t*)(info + GTAVI_MODEL_INFO_MODEL_OFFSET) : 0;
}

// Population field (u32 [ent+0xe8] >> 18) & 0xf, as SET_ENTITY_AS_MISSION_ENTITY reads it.
GTAVI_SHARED int32_t gtavi_entity_pop_field(const uint8_t* ent) {
  return (int32_t)((*(const uint32_t*)(ent + GTAVI_ENTITY_POP_OFFSET) >> GTAVI_ENTITY_POP_SHIFT) &
                   0xfu);
}

// Script extension presence, tested as DELETE_VEHICLE tests it (the bitmask, not the list walk):
// 1 present, 0 absent, -1 undecidable (type id unbound or out of range).
GTAVI_SHARED int32_t gtavi_entity_script_ext(const gtavi_worker_mem* m, const uint8_t* ent) {
  if (!m->script_ext_type_addr) {
    return -1;
  }
  const uint32_t id = *(const volatile uint32_t*)(uintptr_t)m->script_ext_type_addr;
  if (id > GTAVI_SCRIPT_EXT_TYPE_MAX) {
    return -1;
  }
  if (!*(const uint64_t*)(ent + GTAVI_ENTITY_EXT_LIST_OFFSET)) {
    return 0;
  }
  const uint32_t bits = *(const uint32_t*)(ent + GTAVI_ENTITY_EXT_BITS_OFFSET + (id >> 5) * 4u);
  return (int32_t)((bits >> (id & 31u)) & 1u);
}

GTAVI_SHARED int gtavi_entity_exists(gtavi_worker_mem* m, const uint64_t e[2]) {
  return (e[0] || e[1]) && GTAVI_NAT(m, DOES_ENTITY_EXIST) &&
         gtavi_ret_bool(GTAVI_ECALL0(m, DOES_ENTITY_EXIST, e, GTAVI_PLAIN));
}

GTAVI_SHARED int gtavi_entity_xyz(gtavi_worker_mem* m, const uint64_t h[2], float xyz[3]) {
  GTAVI_ECALL1(m, GET_ENTITY_COORDS, h, GTAVI_PLAIN, 0);
  gtavi_ret_vec3(m, xyz);
  return xyz[0] == xyz[0] && xyz[1] == xyz[1] && xyz[2] == xyz[2] &&
         !(xyz[0] == 0.0f && xyz[1] == 0.0f && xyz[2] == 0.0f);
}

// The vehicle the player is using, asked now (the context sample only runs while the menu is
// open). Returns 0 when the player is unknown this frame (loading).
GTAVI_SHARED int gtavi_player_using(gtavi_worker_mem* m, uint64_t v[2]) {
  uint64_t h[2];
  v[0] = 0;
  v[1] = 0;
  if (!GTAVI_NAT(m, GET_VEHICLE_PED_IS_USING) || !gtavi_player_handle(m, h)) {
    return 0;
  }
  gtavi_ped_vehicle(m, h, v);
  return 1;
}

// The population types that SET_ENTITY_AS_MISSION_ENTITY converts (when the entity has no script
// extension).
GTAVI_SHARED int gtavi_pop_claimable(int32_t field) {
  return field == 0 || (field >= 2 && field <= 5);
}

GTAVI_SHARED int gtavi_player_in_mission_inventory(gtavi_worker_mem* m) {
  return gtavi_ret_bool(GTAVI_CALL0(m, PLAYER_IN_MISSION_INVENTORY, GTAVI_PLAIN));
}

// The gameplay camera's look direction (unit vector) from GET_GAMEPLAY_CAM_ROT(2): pitch about x,
// yaw about z, in radians (the native returns its Euler conversion unscaled, as GET_ENTITY_HEADING
// does); yaw 0 looks along +y. 0 when the native is unbound.
GTAVI_SHARED int gtavi_mv_cam_dir(gtavi_worker_mem* m, float d[3]) {
  if (!GTAVI_NAT(m, GET_GAMEPLAY_CAM_ROT)) {
    return 0;
  }
  // 2, as in all 61 calls of the game's scripts
  GTAVI_CALL1(m, GET_GAMEPLAY_CAM_ROT, GTAVI_PLAIN, 2);
  const float quarter = 1.57079633f;
  float pitch = bits_f32((uint32_t)m->world_call.ret[0]);
  const float yaw = bits_f32((uint32_t)m->world_call.ret[1]);
  m->la_rot[0] = pitch;
  m->la_rot[1] = yaw;
  const float lim = GTAVI_CAM_PITCH_MAX;
  pitch = pitch > lim ? lim : (pitch < -lim ? -lim : pitch);
  const float cp = gtavi_mv_sin(pitch + quarter);
  d[0] = -gtavi_mv_sin(yaw) * cp;
  d[1] = gtavi_mv_sin(yaw + quarter) * cp;
  d[2] = gtavi_mv_sin(pitch);
  return 1;
}
