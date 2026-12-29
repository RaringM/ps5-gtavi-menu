// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) RaringM
// The people around you, those with you among them: the Nearby People list, one of them looked up
// again for a press, and the nearest one a recruit can take.
#include "menu/core/worker_internal.h"
#include "menu/features/people/people.h"

// --- People > Nearby People (people.h GTAVI_NP_*) ---
// Read-only: nothing is claimed, tasked or changed. The walk over the game's ped pool keeps the
// GTAVI_NP_MAX nearest people within GTAVI_NP_RADIUS_M, without the player. Each one's handle comes
// from the game's entity-to-handle conversion and is kept only when it leads back to the same CPed*
// and exists.

GTAVI_SHARED int gtavi_np_natives(const gtavi_worker_mem* m) {
  return m->ped_pool_ptr_addr && m->entity_guid_fn && m->entity_resolver &&
         GTAVI_NAT(m, DOES_ENTITY_EXIST) && GTAVI_NAT(m, IS_PED_HUMAN) &&
         GTAVI_NAT(m, IS_PED_DEAD_OR_DYING) && GTAVI_NAT(m, IS_ENTITY_A_MISSION_ENTITY) &&
         GTAVI_NAT(m, IS_PED_ON_FOOT) && GTAVI_NAT(m, GET_ENTITY_MODEL) &&
         GTAVI_NAT(m, GET_ENTITY_COORDS);
}

// A person's list id: a mix of both handle words, never 0.
GTAVI_SHARED uint32_t gtavi_np_id(const uint64_t h[2]) {
  uint64_t x = h[0] * 0x9e3779b97f4a7c15ull ^ h[1];
  x ^= x >> 29;
  x *= 0xbf58476d1ce4e5b9ull;
  x ^= x >> 32;
  return (uint32_t)x | 1u;
}

GTAVI_SHARED int gtavi_ac_on_roster(const gtavi_worker_mem* m, const uint64_t h[2], uint64_t ptr) {
  for (uint32_t i = 0; i < GTAVI_ACTORS_MAX; ++i) {
    if (m->actors[i].state != GTAVI_ACTOR_FREE &&
        (gtavi_same_veh(m->actors[i].h, h) || (ptr && m->actors[i].ptr == ptr))) {
      return 1;
    }
  }
  return 0;
}

GTAVI_SHARED int gtavi_np_is_actor(const gtavi_worker_mem* m, const uint64_t h[2]) {
  return gtavi_ac_on_roster(m, h, 0);
}

static int gtavi_np_actor_is_animal(const gtavi_worker_mem* m, const uint64_t h[2]) {
  for (uint32_t i = 0; i < GTAVI_ACTORS_MAX; ++i) {
    if (m->actors[i].state != GTAVI_ACTOR_FREE && gtavi_same_veh(m->actors[i].h, h)) {
      return m->actors[i].animal ? 1 : 0;
    }
  }
  return 0;
}

// A checked person's entry: model, flags and distance from the player at p, read now.
GTAVI_SHARED void gtavi_np_fill(gtavi_worker_mem* m, gtavi_np_entry* e, const uint64_t h[2],
                                uint64_t ptr, const float p[3]) {
  e->h[0] = h[0];
  e->h[1] = h[1];
  e->ptr = ptr;
  e->model = GTAVI_ECALL0(m, GET_ENTITY_MODEL, h, GTAVI_PLAIN);
  uint32_t f = 0;
  f |= gtavi_ret_bool(GTAVI_ECALL0(m, IS_PED_HUMAN, h, GTAVI_PLAIN)) ? GTAVI_NP_F_HUMAN : 0u;
  f |= gtavi_ret_bool(GTAVI_ECALL1(m, IS_PED_DEAD_OR_DYING, h, GTAVI_PLAIN, 1)) ? GTAVI_NP_F_DEAD
                                                                                : 0u;
  f |= gtavi_ret_bool(GTAVI_ECALL0(m, IS_ENTITY_A_MISSION_ENTITY, h, GTAVI_PLAIN))
           ? GTAVI_NP_F_SCRIPT
           : 0u;
  if ((f & GTAVI_NP_F_SCRIPT) && ptr) {
    // The mission test is true for two population types; only a script extension says a script
    // owns the ped.
    const uint8_t* const ent = (const uint8_t*)(uintptr_t)ptr;
    const int32_t pop = gtavi_entity_pop_field(ent);
    m->np_mission_pop[pop == 6 ? 0 : pop == 7 ? 1 : 2]++;
    if (gtavi_entity_script_ext(m, ent) == 1) {
      f |= GTAVI_NP_F_STORY;
      m->np_mission_ext++;
    }
  }
  // A ped without the on-foot component is not reported as in a vehicle (the guard's 0 means
  // "not asked", not "in a car").
  f |= (gtavi_ped_comp_present(m, h, m->ped_comp_lookup_fn) && !gtavi_ped_on_foot(m, h))
           ? GTAVI_NP_F_VEHICLE
           : 0u;
  f |= gtavi_np_is_actor(m, h) ? GTAVI_NP_F_ACTOR : 0u;
  e->flags = f;
  float q[3];
  e->distance = -1.0f;
  if (gtavi_entity_xyz(m, h, q)) {
    e->distance = gtavi_dist3(q, p);
  }
}

static void gtavi_np_clear(gtavi_worker_mem* m) {
  if (m->np_n >= 0) {
    m->np_gen++;
  }
  m->np_n = -1;
}

// Up to GTAVI_NP_MAX peds of the pool (not the player's) within radius_m of p, nearest first by the
// pool's own position, insertion-sorted. The height counts.
static uint32_t gtavi_np_nearest(const gtavi_veh_pool* pool, uint64_t pptr, const float p[3],
                                 float radius_m, const uint8_t* best[GTAVI_NP_MAX]) {
  float best_d2[GTAVI_NP_MAX];
  uint32_t k = 0;
  const float r2 = radius_m * radius_m;
  for (uint32_t i = 0; i < pool->cap; ++i) {
    if (!gtavi_veh_pool_occupied(pool, i)) {
      continue;
    }
    const uint8_t* ent = gtavi_veh_pool_entity(pool, i);
    if (ent[GTAVI_ENTITY_TYPE_OFFSET] != GTAVI_ENTITY_TYPE_PED ||
        (uint64_t)(uintptr_t)ent == pptr) {
      continue;
    }
    const float* pos = (const float*)(ent + GTAVI_ENTITY_POS_OFFSET);
    const int16_t* sector = (const int16_t*)(ent + 0x7c);
    const float dx = pos[0] + (float)sector[0] * 32.0f - p[0];
    const float dy = pos[1] + (float)sector[1] * 32.0f - p[1];
    const float dz = pos[2] - p[2];
    const float d2 = dx * dx + dy * dy + dz * dz;
    if (!(d2 <= r2)) {
      continue;
    }
    uint32_t at = k < GTAVI_NP_MAX ? k++ : GTAVI_NP_MAX;
    if (at == GTAVI_NP_MAX) {
      if (d2 >= best_d2[GTAVI_NP_MAX - 1]) {
        continue;
      }
      at = GTAVI_NP_MAX - 1;
    }
    while (at > 0 && best_d2[at - 1] > d2) {
      best[at] = best[at - 1];
      best_d2[at] = best_d2[at - 1];
      --at;
    }
    best[at] = ent;
    best_d2[at] = d2;
  }
  return k;
}

// The script handle of a pooled ped, kept only when it resolves back to that ped and exists.
GTAVI_SHARED int gtavi_np_handle(gtavi_worker_mem* m, const uint8_t* ent, uint64_t h[2]) {
  uint32_t guid[4] = {0, 0, 0, 0};
  gtavi_game_guid(m->entity_guid_fn, ent, guid, 2);
  h[0] = (uint64_t)guid[0] | ((uint64_t)guid[1] << 32);
  h[1] = (uint64_t)guid[2] | ((uint64_t)guid[3] << 32);
  return (h[0] || h[1]) && gtavi_entity_addr(m, h) == (uint64_t)(uintptr_t)ent &&
         gtavi_ret_bool(GTAVI_ECALL0(m, DOES_ENTITY_EXIST, h, GTAVI_PLAIN));
}

static void gtavi_np_scan(gtavi_worker_mem* m) {
  m->np_scan_tick = m->tick_count;
  m->np_scans++;
  uint64_t player[2];
  float p[3];
  const uint64_t pptr = gtavi_player_ped_ptr(m);
  if (!pptr || !gtavi_player_handle(m, player) || !gtavi_entity_xyz(m, player, p)) {
    gtavi_np_clear(m);  // no player: no list (not an empty one)
    return;
  }
  gtavi_veh_pool pool;
  if (!gtavi_pool_get_at(m->ped_pool_ptr_addr, &pool) || pool.cap > GTAVI_NP_POOL_CAP_MAX) {
    m->np_pool_fail++;
    gtavi_np_clear(m);
    return;
  }
  const uint8_t* best[GTAVI_NP_MAX];
  const uint32_t k = gtavi_np_nearest(&pool, pptr, p, GTAVI_NP_RADIUS_M, best);
  // Handles, checked, into a new list; the generation moves when membership or order changes.
  gtavi_np_entry next[GTAVI_NP_MAX];
  int32_t n = 0;
  for (uint32_t j = 0; j < k; ++j) {
    uint64_t h[2];
    if (!gtavi_np_handle(m, best[j], h)) {
      continue;
    }
    gtavi_np_fill(m, &next[n], h, (uint64_t)(uintptr_t)best[j], p);
    int dup = 0;  // two handles with one id: the later one is left out (ids never alias)
    for (int32_t i = 0; i < n; ++i) {
      dup |= gtavi_np_id(next[i].h) == gtavi_np_id(h);
    }
    n += !dup;
  }
  int same = m->np_n == n;
  for (int32_t i = 0; same && i < n; ++i) {
    same = gtavi_same_veh(m->np[i].h, next[i].h) && m->np[i].flags == next[i].flags;
  }
  for (int32_t i = 0; i < n; ++i) {
    m->np[i] = next[i];
  }
  m->np_n = n;
  if (!same) {
    m->np_gen++;
  }
}

// Once a tick: scan while the list is asked for, drop it once nobody has asked for a while.
GTAVI_SHARED void gtavi_worker_nearby(gtavi_worker_mem* m) {
  const int asked = m->np_ask_tick && m->tick_count - m->np_ask_tick < GTAVI_NP_ASK_TICKS;
  if (m->release_all || !asked || !gtavi_np_natives(m)) {
    gtavi_np_clear(m);
    return;
  }
  if (m->np_n < 0 || !m->np_scans || m->tick_count - m->np_scan_tick >= GTAVI_NP_PERIOD) {
    gtavi_np_scan(m);
  }
}

static void gtavi_np_ask(gtavi_worker_mem* m) {
  m->np_ask_tick = m->tick_count ? m->tick_count : 1u;
}

static int gtavi_np_entry_matches(const gtavi_np_entry* e, const gtavi_person_ref* ref) {
  return e && ref && ref->id && gtavi_np_id(e->h) == ref->id && e->h[0] == ref->h[0] &&
         e->h[1] == ref->h[1] && e->ptr == ref->ptr && e->model == ref->model;
}

static void gtavi_np_fill_ref(const gtavi_np_entry* e, uint32_t src, gtavi_person_ref* out) {
  out->id = gtavi_np_id(e->h);
  out->src = src;
  out->h[0] = e->h[0];
  out->h[1] = e->h[1];
  out->ptr = e->ptr;
  out->model = e->model;
}

// Origin- and identity-bound lookup: Nearby refs resolve only in m->np[]; Looking At refs resolve
// only in m->la_pick (and refuse early if a strictly newer Nearby scan saw the same handle
// replaced by a different CPed* or model).
GTAVI_SHARED const gtavi_np_entry* gtavi_np_find_ref(const gtavi_worker_mem* m,
                                                     const gtavi_person_ref* ref) {
  if (!m || !ref || !ref->id) {
    return 0;
  }
  if (ref->src == GTAVI_PERSON_SRC_PICK) {
    if (!m->la_pick_valid || !gtavi_np_entry_matches(&m->la_pick, ref)) {
      return 0;
    }
    if (m->np_scans && m->np_scan_tick > m->la_pick_tick) {
      for (int32_t i = 0; i < m->np_n; ++i) {
        if (m->np[i].h[0] == ref->h[0] && m->np[i].h[1] == ref->h[1] &&
            (m->np[i].ptr != ref->ptr || m->np[i].model != ref->model)) {
          return 0;
        }
      }
    }
    return &m->la_pick;
  }
  if (ref->src == GTAVI_PERSON_SRC_NEARBY) {
    for (int32_t i = 0; m->np_scans && i < m->np_n; ++i) {
      if (gtavi_np_entry_matches(&m->np[i], ref)) {
        return &m->np[i];
      }
    }
  }
  return 0;
}

GTAVI_SHARED const char* gtavi_np_script_reason(uint32_t flags) {
  return (flags & GTAVI_NP_F_STORY) ? "Busy with a story scene" : "Held by the game for now";
}

// A person by id: the Nearby list, else the person picked by looking (gtavi_looked_at_pick), else
// the one looked at now. Every user re-checks the handle, CPed* and model before acting.
GTAVI_SHARED const gtavi_np_entry* gtavi_np_find(const gtavi_worker_mem* m, uint32_t id) {
  for (int32_t i = 0; id && m->np_scans && i < m->np_n; ++i) {
    if (gtavi_np_id(m->np[i].h) == id) {
      return &m->np[i];
    }
  }
  if (id && m->la_pick_valid && gtavi_np_id(m->la_pick.h) == id) {
    return &m->la_pick;
  }
  if (id && m->la_kind == GTAVI_LA_PERSON && m->la_actionable && gtavi_np_id(m->la.h) == id) {
    return &m->la;
  }
  return 0;
}

GTAVI_SHARED void gtavi_np_info_of(const gtavi_np_entry* e, gtavi_np_info* out) {
  out->id = gtavi_np_id(e->h);
  out->flags = e->flags;
  out->model = e->model;
  out->distance = e->distance;
}

int gtavi_person_ref_from_nearby(const void* user, uint32_t id, gtavi_person_ref* out) {
  const gtavi_worker_mem* m = (const gtavi_worker_mem*)user;
  if (!m || !id || !out || !m->np_scans) {
    return 0;
  }
  for (int32_t i = 0; i < m->np_n; ++i) {
    if (gtavi_np_id(m->np[i].h) == id) {
      gtavi_np_fill_ref(&m->np[i], GTAVI_PERSON_SRC_NEARBY, out);
      return 1;
    }
  }
  return 0;
}

int gtavi_person_ref_from_pick(const void* user, gtavi_person_ref* out) {
  const gtavi_worker_mem* m = (const gtavi_worker_mem*)user;
  if (!m || !out || !m->la_pick_valid) {
    return 0;
  }
  gtavi_np_fill_ref(&m->la_pick, GTAVI_PERSON_SRC_PICK, out);
  return 1;
}

int gtavi_person_lookup(void* user, const gtavi_person_ref* ref, gtavi_np_info* out) {
  gtavi_worker_mem* m = (gtavi_worker_mem*)user;
  if (!m || !ref || !ref->id) {
    return 0;
  }
  if (ref->src == GTAVI_PERSON_SRC_NEARBY) {
    gtavi_np_ask(m);
  }
  const gtavi_np_entry* e = gtavi_np_find_ref(m, ref);
  if (!e) {
    return 0;
  }
  if (ref->src == GTAVI_PERSON_SRC_PICK) {
    m->la_pick_ask_tick = m->tick_count ? m->tick_count : 1u;
  }
  if (out) {
    gtavi_np_info_of(e, out);
  }
  return 1;
}

const char* gtavi_nearby_people_unavailable(void* user) {
  const gtavi_worker_mem* m = (const gtavi_worker_mem*)user;
  if (!m || !gtavi_np_natives(m)) {
    return "Not in this build";
  }
  return 0;
}

int gtavi_nearby_people(void* user, gtavi_np_info* out, int max) {
  gtavi_worker_mem* m = (gtavi_worker_mem*)user;
  if (gtavi_nearby_people_unavailable(m)) {
    return GTAVI_NP_UNAVAILABLE;
  }
  gtavi_np_ask(m);
  if (m->np_n < 0 || !m->np_scans) {  // zeroed memory is no scan, not an empty list
    return GTAVI_NP_NOT_READY;
  }
  int n = 0;
  for (int32_t i = 0; out && i < m->np_n && n < max; ++i) {
    gtavi_np_info_of(&m->np[i], &out[n++]);
  }
  return out ? n : m->np_n;
}

int gtavi_nearby_person(void* user, uint32_t id, gtavi_np_info* out) {
  gtavi_worker_mem* m = (gtavi_worker_mem*)user;
  if (!m) {
    return 0;
  }
  gtavi_np_ask(m);
  const gtavi_np_entry* e = gtavi_np_find(m, id);
  if (e && out) {
    gtavi_np_info_of(e, out);
  }
  return e != 0;
}

static int gtavi_ac_recruit_entry(gtavi_worker_mem* m, const gtavi_np_entry* e) {
  if (!m || !e || gtavi_actor_recruit_unavailable(m) ||
      !gtavi_ac_post(m, GTAVI_ACTOR_REQ_RECRUIT, 0, GTAVI_ACTOR_SRC_PERSON)) {
    return 0;
  }
  m->ac_req_h[0] = e->h[0];
  m->ac_req_h[1] = e->h[1];
  m->ac_req_ptr = e->ptr;
  m->ac_req_model = e->model;
  return 1;
}

int gtavi_actor_recruit_person(void* user, uint32_t np_id) {
  gtavi_worker_mem* m = (gtavi_worker_mem*)user;
  return gtavi_ac_recruit_entry(m, m ? gtavi_np_find(m, np_id) : 0);
}

int gtavi_actor_recruit_person_ref(void* user, const gtavi_person_ref* ref) {
  gtavi_worker_mem* m = (gtavi_worker_mem*)user;
  return gtavi_ac_recruit_entry(m, m ? gtavi_np_find_ref(m, ref) : 0);
}

// 1 when c is still the person the press saw: the same CPed* and model.
GTAVI_SHARED int gtavi_np_still(gtavi_worker_mem* m, const uint64_t c[2], uint64_t ptr,
                                uint64_t model) {
  return (c[0] || c[1]) && gtavi_entity_addr(m, c) == ptr &&
         gtavi_ret_bool(GTAVI_ECALL0(m, DOES_ENTITY_EXIST, c, GTAVI_PLAIN)) &&
         GTAVI_ECALL0(m, GET_ENTITY_MODEL, c, GTAVI_PLAIN) == model;
}

GTAVI_SHARED int gtavi_np_candidates(gtavi_worker_mem* m, const float pxyz[3], float radius,
                                     const uint8_t* best[GTAVI_NP_MAX]) {
  gtavi_veh_pool pool;
  const uint64_t pptr = gtavi_player_ped_ptr(m);
  if (!m->entity_guid_fn || !pptr || !gtavi_pool_get_at(m->ped_pool_ptr_addr, &pool) ||
      pool.cap > GTAVI_NP_POOL_CAP_MAX) {
    return -1;
  }
  return (int)gtavi_np_nearest(&pool, pptr, pxyz, radius, best);
}

// Recruit Nearest from the ped pool: the nearest ped within GTAVI_ACTOR_RADIUS that passes every
// recruit check, into ac_scratch (returns 0). Otherwise the nearest one's refusal, NONE_NEAR when
// nobody is in range, or -1 when the pool cannot be read: who is near is unknown then. With
// on_foot, a person in a vehicle is passed over too (Play As takes only people on foot).
GTAVI_SHARED int32_t gtavi_ac_nearest_person(gtavi_worker_mem* m, const float pxyz[3],
                                             const uint64_t player[2], int on_foot) {
  const uint8_t* best[GTAVI_NP_MAX];
  const int k = gtavi_np_candidates(m, pxyz, GTAVI_ACTOR_RADIUS, best);
  if (k < 0) {
    return -1;
  }
  int32_t first = GTAVI_ACTOR_R_NONE_NEAR;
  uint32_t ours = 0;
  for (int j = 0; j < k; ++j) {
    uint64_t h[2];
    if (!gtavi_np_handle(m, best[j], h)) {
      continue;
    }
    if (gtavi_ac_on_roster(m, h, on_foot ? 0 : (uintptr_t)best[j])) {
      // One of yours: skipped, and not counted as the reason of a refusal, so with only your own
      // people near it does not read "taken". An animal companion is no reason to send Play As to
      // People, which cannot play an animal.
      if (!on_foot || !gtavi_np_actor_is_animal(m, h)) {
        ours++;
      }
      continue;
    }
    int32_t r = gtavi_ac_refusal(m, 1, h, player);
    if (r == GTAVI_ACTOR_R_NONE && on_foot && !gtavi_ped_on_foot(m, h)) {
      r = GTAVI_ACTOR_R_NOT_ON_FOOT;
    }
    if (r == GTAVI_ACTOR_R_NONE) {
      m->ac_scratch[0] = h[0];
      m->ac_scratch[1] = h[1];
      return 0;
    }
    if (first == GTAVI_ACTOR_R_NONE_NEAR) {
      first = r;
    }
  }
  return first == GTAVI_ACTOR_R_NONE_NEAR && ours ? GTAVI_ACTOR_R_ONLY_OURS : first;
}
