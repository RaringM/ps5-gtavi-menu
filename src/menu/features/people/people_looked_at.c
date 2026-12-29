// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) RaringM
#include "menu/core/worker_internal.h"
#include "menu/features/people/people.h"
#include "menu/features/spawning/spawning.h"
#include "menu/features/vehicle/vehicle.h"

// --- Looked At: one line probe from the gameplay camera along its look direction, at most one in
// flight. ---
// It is asked for again until the game reports it complete (2) or gone (0). The outputs are cleared
// before every ask and read only on 2. A hit counts only when the entity resolves, exists, is not
// the player and, for a person, passes the Nearby checks.

GTAVI_SHARED int gtavi_la_natives(const gtavi_worker_mem* m) {
  return gtavi_np_natives(m) && GTAVI_NAT(m, START_SHAPE_TEST_LOS_PROBE) &&
         GTAVI_NAT(m, GET_SHAPE_TEST_RESULT) && GTAVI_NAT(m, GET_GAMEPLAY_CAM_COORD) &&
         GTAVI_NAT(m, GET_GAMEPLAY_CAM_ROT);
}

static void gtavi_la_set(gtavi_worker_mem* m, int32_t kind) {
  if (kind != m->la_kind || (kind == GTAVI_LA_PERSON && !gtavi_same_veh(m->la.h, m->la_next.h)) ||
      ((kind == GTAVI_LA_VEHICLE || kind == GTAVI_LA_OBJECT) && m->la.model != m->la_next.model)) {
    m->la_gen++;
  }
  m->la_kind = kind;
  m->la = m->la_next;
  if (kind == GTAVI_LA_VEHICLE) {
    m->la_vehicle_id = *(const uint32_t*)(uintptr_t)(m->la.ptr + GTAVI_ENTITY_ID_OFFSET);
  }
}

// Keep the label and any person already chosen, but neither the preview nor its point
// can authorize a new action without another reading.
static void gtavi_la_unconfirm(gtavi_worker_mem* m) {
  m->la_pt_valid = 0;
  if (m->la_actionable) {
    m->la_actionable = 0;
    m->la_gen++;
  }
}

static int gtavi_la_submit(gtavi_worker_mem* m) {
  float d[3];
  uint64_t ignore[2];
  const uint64_t pptr = gtavi_player_ped_ptr(m);
  if (!pptr || !gtavi_mv_cam_dir(m, d)) {
    return 0;
  }
  float c[3];
  GTAVI_CALL0(m, GET_GAMEPLAY_CAM_COORD, GTAVI_PLAIN);
  gtavi_ret_vec3(m, c);
  if (!(c[0] == c[0] && c[1] == c[1] && c[2] == c[2])) {
    return 0;
  }
  // Ignore the vehicle the player is in (the camera looks through it), else the player.
  if (!(gtavi_player_using(m, ignore) && (ignore[0] || ignore[1])) &&
      !gtavi_player_handle(m, ignore)) {
    return 0;
  }
  const float r = GTAVI_LA_RANGE_M;
  for (int i = 0; i < 3; ++i) {
    m->la_cam[i] = c[i];
    m->la_dir[i] = d[i];
  }
  m->world_call.args[0] = vec_xy(c[0], c[1]);
  m->world_call.args[1] = vec_xy(c[2], 0.0f);
  m->world_call.args[2] = vec_xy(c[0] + d[0] * r, c[1] + d[1] * r);
  m->world_call.args[3] = vec_xy(c[2] + d[2] * r, 0.0f);
  m->world_call.args[4] = GTAVI_LA_MASK;
  m->world_call.args[5] = ignore[0];
  m->world_call.args[6] = ignore[1];
  m->world_call.args[7] = 7;  // the stock options with mask 95
  const uint32_t t = (uint32_t)gtavi_invoke(m, GTAVI_N_START_SHAPE_TEST_LOS_PROBE, 8, GTAVI_PLAIN);
  m->la_submits++;
  m->la_submit_tick = m->tick_count;
  if (t == 0 || t == 0xffffffffu) {
    m->la_failed++;  // no ticket: try again next period
    return 0;
  }
  m->la_ticket = t;
  m->la_ticket_ped = pptr;
  return 1;
}

// The hit entity, classified (the caller has a completed probe with hit set).
static int32_t gtavi_la_classify(gtavi_worker_mem* m, const uint64_t h[2]) {
  if (!h[0] && !h[1]) {
    return GTAVI_LA_SURFACE;
  }
  const uint64_t ptr = gtavi_entity_addr(m, h);
  if (!ptr || ptr == gtavi_player_ped_ptr(m) ||
      !gtavi_ret_bool(GTAVI_ECALL0(m, DOES_ENTITY_EXIST, h, GTAVI_PLAIN))) {
    return GTAVI_LA_SURFACE;  // an identity we cannot use: the surface reading stands
  }
  uint64_t player[2];
  float p[3];
  if (!gtavi_player_handle(m, player) || !gtavi_entity_xyz(m, player, p)) {
    return GTAVI_LA_SURFACE;
  }
  const uint8_t type = ((const uint8_t*)(uintptr_t)ptr)[GTAVI_ENTITY_TYPE_OFFSET];
  if (type == GTAVI_ENTITY_TYPE_PED) {
    gtavi_np_fill(m, &m->la_next, h, ptr, p);
    return GTAVI_LA_PERSON;
  }
  if (type != 2 && type != 4) {
    return GTAVI_LA_SURFACE;
  }
  // A vehicle or object: model and distance only (the ped readings are never sent to it).
  gtavi_np_entry* e = &m->la_next;
  e->h[0] = h[0];
  e->h[1] = h[1];
  e->ptr = ptr;
  e->model = GTAVI_ECALL0(m, GET_ENTITY_MODEL, h, GTAVI_PLAIN);
  e->flags = 0;
  e->distance = -1.0f;
  float q[3];
  if (gtavi_entity_xyz(m, h, q)) {
    e->distance = gtavi_dist3(q, p);
  }
  return type == 2 ? GTAVI_LA_VEHICLE : GTAVI_LA_OBJECT;
}

// The cone pick over one pool (entity type `type`): the best candidate so far in *best / *best_s
// (angle measure perp / ahead). cam and d are the ray; reach the farthest allowed distance.
static void gtavi_la_cone_pool(uint64_t pool_addr, uint8_t type, float radius, const float cam[3],
                               const float d[3], float reach, uint64_t skip1, uint64_t skip2,
                               const uint8_t** best, float* best_s, float* best_ahead) {
  gtavi_veh_pool pool;
  if (!pool_addr || !gtavi_pool_get_at(pool_addr, &pool) || pool.cap > GTAVI_NP_POOL_CAP_MAX) {
    return;
  }
  for (uint32_t i = 0; i < pool.cap; ++i) {
    if (!gtavi_veh_pool_occupied(&pool, i)) {
      continue;
    }
    const uint8_t* ent = gtavi_veh_pool_entity(&pool, i);
    const uint64_t e = (uint64_t)(uintptr_t)ent;
    if (ent[GTAVI_ENTITY_TYPE_OFFSET] != type || e == skip1 || e == skip2) {
      continue;
    }
    const float* pos = (const float*)(ent + GTAVI_ENTITY_POS_OFFSET);
    const int16_t* sector = (const int16_t*)(ent + 0x7c);
    const float vx = pos[0] + (float)sector[0] * 32.0f - cam[0];
    const float vy = pos[1] + (float)sector[1] * 32.0f - cam[1];
    const float vz = pos[2] - cam[2];
    const float ahead = vx * d[0] + vy * d[1] + vz * d[2];
    if (!(ahead > 0.5f && ahead <= reach)) {
      continue;
    }
    const float perp2 = vx * vx + vy * vy + vz * vz - ahead * ahead;
    const float allow = radius > ahead * GTAVI_LA_CONE_SLOPE ? radius : ahead * GTAVI_LA_CONE_SLOPE;
    if (!(perp2 <= allow * allow)) {
      continue;
    }
    const float s = gtavi_icon_sqrt(perp2 > 0.0f ? perp2 : 0.0f) / ahead;
    if (!*best || s < *best_s) {
      *best = ent;
      *best_s = s;
      *best_ahead = ahead;
    }
  }
}

// A probe result without a usable entity: the person or vehicle nearest the ray (see
// GTAVI_LA_CONE_*), classified like a probe identity. GTAVI_LA_SURFACE when none.
// *actionable is cleared when the candidate lies more than GTAVI_LA_ACT_BEHIND_M behind the hit.
static int32_t gtavi_la_cone(gtavi_worker_mem* m, int hit, uint32_t* actionable) {
  if (!m->entity_guid_fn) {
    return GTAVI_LA_SURFACE;
  }
  float reach = GTAVI_LA_RANGE_M;
  float to_hit = -1.0f;
  if (hit && m->la_pt_valid) {
    to_hit = gtavi_dist3(m->la_pt, m->la_cam);
    const float r = to_hit + GTAVI_LA_CONE_BEHIND_M;
    reach = r < reach ? r : reach;
  }
  uint64_t v[2] = {0, 0};
  const uint64_t pveh = gtavi_player_using(m, v) && (v[0] || v[1]) ? gtavi_entity_addr(m, v) : 0;
  const uint64_t pptr = gtavi_player_ped_ptr(m);
  const uint8_t* best = 0;
  float best_s = 0.0f, best_ahead = 0.0f;
  gtavi_la_cone_pool(m->ped_pool_ptr_addr, GTAVI_ENTITY_TYPE_PED, GTAVI_LA_CONE_PED_M, m->la_cam,
                     m->la_dir, reach, pptr, 0, &best, &best_s, &best_ahead);
  gtavi_la_cone_pool(m->veh_pool_ptr_addr, 2, GTAVI_LA_CONE_VEH_M, m->la_cam, m->la_dir, reach,
                     pveh, 0, &best, &best_s, &best_ahead);
  if (!best) {
    return GTAVI_LA_SURFACE;
  }
  if (to_hit >= 0.0f && best_ahead > to_hit + GTAVI_LA_ACT_BEHIND_M) {
    *actionable = 0;  // shown (it may be just behind its own surface), not acted on
  }
  uint64_t h[2];
  uint32_t guid[4] = {0, 0, 0, 0};
  gtavi_game_guid(m->entity_guid_fn, best, guid, 2);
  h[0] = (uint64_t)guid[0] | ((uint64_t)guid[1] << 32);
  h[1] = (uint64_t)guid[2] | ((uint64_t)guid[3] << 32);
  if (gtavi_entity_addr(m, h) != (uint64_t)(uintptr_t)best) {
    return GTAVI_LA_SURFACE;  // the handle must name that very entity
  }
  const int32_t kind = gtavi_la_classify(m, h);
  m->la_cone_people += (uint32_t)(kind == GTAVI_LA_PERSON);
  m->la_cone_vehicles += (uint32_t)(kind == GTAVI_LA_VEHICLE);
  return kind;
}

// The game's own targets beside each Looked At result (read only, both optional).
static void gtavi_la_compare(gtavi_worker_mem* m, int32_t kind) {
  const int ids[2] = {GTAVI_N_GET_PLAYER_TARGET_ENTITY,
                      GTAVI_N_GET_PLAYER_INTERACTION_TARGET_ENTITY};
  for (int k = 0; k < 2; ++k) {
    if (!m->nat[ids[k]]) {
      continue;
    }
    uint32_t g[4];
    gtavi_zero_u32(g, 4);
    m->world_call.args[0] = 0;  // player index 0
    m->world_call.args[1] = gtavi_ptr_cell(g);
    m->world_call.args[2] = 0;
    m->world_call.args[3] = 0;
    gtavi_world_call(m, m->nat[ids[k]], k ? 4 : 2);
    const uint64_t h[2] = {(uint64_t)g[0] | ((uint64_t)g[1] << 32),
                           (uint64_t)g[2] | ((uint64_t)g[3] << 32)};
    if (!(m->world_call.ret[0] & 0xff) || (!h[0] && !h[1])) {
      continue;
    }
    m->la_gt_named[k]++;
    m->la_gt_last[k][0] = h[0];
    m->la_gt_last[k][1] = h[1];
    if (kind >= GTAVI_LA_PERSON) {
      m->la_gt_same[k] += (uint32_t)gtavi_same_veh(h, m->la_next.h);
    } else {
      m->la_gt_only[k]++;
    }
  }
}

static void gtavi_la_poll(gtavi_worker_mem* m) {
  m->la_out_hit = 0;
  for (int i = 0; i < 2; ++i) {
    m->la_out_end[i] = m->la_out_nrm[i] = m->la_out_ent[i] = 0;
  }
  m->world_call.args[0] = m->la_ticket;
  m->world_call.args[1] = (uint64_t)(uintptr_t)&m->la_out_hit;
  m->world_call.args[2] = (uint64_t)(uintptr_t)&m->la_out_end[0];
  m->world_call.args[3] = (uint64_t)(uintptr_t)&m->la_out_nrm[0];
  m->world_call.args[4] = (uint64_t)(uintptr_t)&m->la_out_ent[0];
  m->world_call.args[5] = 0;
  const int32_t st = gtavi_ret_i32(gtavi_invoke(m, GTAVI_N_GET_SHAPE_TEST_RESULT, 6, GTAVI_PLAIN));
  m->la_polls++;
  // Once the next sample is due, drain this ticket without reviving its old direction.
  if (m->tick_count - m->la_submit_tick >= GTAVI_LA_PERIOD ||
      m->la_ticket_ped != gtavi_player_ped_ptr(m) || m->release_all) {
    m->la_ticket_ped = 0;
    gtavi_la_unconfirm(m);
  }
  if (st == 1) {
    return;  // pending: keep the ticket
  }
  m->la_ticket = 0;
  if (st != 2) {
    m->la_failed++;
    gtavi_la_unconfirm(m);
    return;
  }
  if (!m->la_ticket_ped) {
    m->la_stale++;
    return;
  }
  m->la_results++;
  for (uint32_t i = 0; i < sizeof(m->la_next); ++i) {
    ((volatile uint8_t*)&m->la_next)[i] = 0;
  }
  m->la_pt_valid = 0;
  if (m->la_out_hit & 0xff) {
    m->la_pt[0] = bits_f32((uint32_t)m->la_out_end[0]);
    m->la_pt[1] = bits_f32((uint32_t)(m->la_out_end[0] >> 32));
    m->la_pt[2] = bits_f32((uint32_t)m->la_out_end[1]);
    m->la_pt_valid = m->la_pt[0] == m->la_pt[0] && m->la_pt[1] == m->la_pt[1] &&
                     m->la_pt[2] == m->la_pt[2] &&
                     !(m->la_pt[0] == 0.0f && m->la_pt[1] == 0.0f && m->la_pt[2] == 0.0f);
  }
  const int hit = (m->la_out_hit & 0xff) != 0;
  m->la_hits += (uint32_t)hit;
  m->la_ent_hits += (uint32_t)(hit && (m->la_out_ent[0] || m->la_out_ent[1]));
  int32_t kind = hit ? gtavi_la_classify(m, m->la_out_ent) : GTAVI_LA_NOTHING;
  uint32_t actionable = 1;
  if (kind <= GTAVI_LA_SURFACE) {
    const int32_t cone = gtavi_la_cone(m, hit, &actionable);
    kind = cone > GTAVI_LA_SURFACE ? cone : kind;
  }
  m->la_kinds[kind >= 0 && kind < 5 ? kind : 0]++;
  gtavi_la_compare(m, kind);
  if (kind <= GTAVI_LA_SURFACE && m->la_kind >= GTAVI_LA_PERSON &&
      m->la_miss < GTAVI_LA_HOLD_RESULTS && gtavi_entity_addr(m, m->la.h) == m->la.ptr &&
      m->la.ptr) {
    m->la_miss++;
    m->la_held++;
    if (m->la_actionable) {
      m->la_actionable = 0;  // still shown, no longer acted on (it may be behind a wall now)
      m->la_gen++;
    }
    return;  // the entity reading stands a little longer
  }
  m->la_miss = 0;
  actionable = kind >= GTAVI_LA_PERSON ? actionable : 0;
  m->la_unconfirmed += (uint32_t)(kind >= GTAVI_LA_PERSON && !actionable);
  if (actionable != m->la_actionable) {
    m->la_gen++;
  }
  m->la_actionable = actionable;
  gtavi_la_set(m, kind);
}

// Navigation opens the question before this tick's probe can replace its subject.
static struct {
  const gtavi_worker_mem* owner;
  gtavi_np_entry vehicle;
  uint32_t id;
} s_lau_prompt;

static int gtavi_lau_same_reading(const gtavi_worker_mem* m) {
  const gtavi_np_entry* v = &s_lau_prompt.vehicle;
  return m->la_kind == GTAVI_LA_VEHICLE && m->la_actionable && m->la_results &&
         gtavi_same_veh(m->la.h, v->h) && m->la.ptr == v->ptr && m->la.model == v->model &&
         m->la_vehicle_id == s_lau_prompt.id;
}

static void gtavi_lau_cancel_prompt(gtavi_worker_mem* m) {
  gtavi_menu_cancel_confirm(&m->core, GTAVI_LAUNCH_ID);
  m->menu_confirm = (uint32_t)m->core.state.confirm;
  s_lau_prompt.owner = 0;
  gtavi_worker_toast(m, GTAVI_TOAST_WARN, "Vehicle changed");
}

// Once a tick. A ticket in flight is polled to its end even when nobody asks any more.
GTAVI_SHARED void gtavi_worker_looked_at(gtavi_worker_mem* m) {
  const int d = m->core.state.depth;
  if (!m->menu_confirm || d < 1 || d > GTAVI_MENU_MAX_DEPTH ||
      m->core.anchor[d - 1].id != GTAVI_LAUNCH_ID) {
    s_lau_prompt.owner = 0;
  } else if (s_lau_prompt.owner != m) {
    s_lau_prompt.owner = m;
    s_lau_prompt.vehicle = m->la;
    s_lau_prompt.id = m->la_vehicle_id;
  }
  if (!gtavi_la_natives(m)) {
    gtavi_la_unconfirm(m);
    m->la_ticket_ped = 0;
    if (s_lau_prompt.owner == m) {
      gtavi_lau_cancel_prompt(m);
    }
    return;
  }
  const int asked = m->la_ask_tick && m->tick_count - m->la_ask_tick < GTAVI_NP_ASK_TICKS;
  const int pick_asked =
      m->la_pick_ask_tick && m->tick_count - m->la_pick_ask_tick < GTAVI_NP_ASK_TICKS;
  if (!asked || m->release_all) {
    m->la_ticket_ped = 0;
    m->la_actionable = 0;
    m->la_pt_valid = 0;
    if (m->la_kind >= 0) {
      m->la_gen++;
    }
    m->la_kind = -1;  // no reading (not "nothing there")
  }
  if (m->la_ticket) {
    gtavi_la_poll(m);
  }
  if (asked && !m->release_all && !m->la_ticket &&
      (!m->la_submits || m->tick_count - m->la_submit_tick >= GTAVI_LA_PERIOD) &&
      !gtavi_la_submit(m)) {
    gtavi_la_unconfirm(m);
  }
  if (s_lau_prompt.owner == m && !gtavi_lau_same_reading(m)) {
    gtavi_lau_cancel_prompt(m);
  }
  if (m->release_all) {
    return;
  }
  // The pick lasts while that person still resolves to the same CPed* and model.
  if (m->la_pick_valid && (asked || pick_asked) &&
      m->tick_count - m->la_pick_tick >= GTAVI_LA_PERIOD) {
    uint64_t player[2];
    float p[3];
    const gtavi_np_entry k = m->la_pick;
    m->la_pick_tick = m->tick_count;
    if (gtavi_entity_addr(m, k.h) != k.ptr ||
        !gtavi_ret_bool(GTAVI_ECALL0(m, DOES_ENTITY_EXIST, k.h, GTAVI_PLAIN)) ||
        GTAVI_ECALL0(m, GET_ENTITY_MODEL, k.h, GTAVI_PLAIN) != k.model ||
        !gtavi_player_handle(m, player) || !gtavi_entity_xyz(m, player, p)) {
      m->la_pick_valid = 0;
      m->la_gen++;
    } else {
      gtavi_np_fill(m, &m->la_pick, k.h, k.ptr, p);
    }
  }
}

GTAVI_SHARED void gtavi_la_ask(gtavi_worker_mem* m) {
  m->la_ask_tick = m->tick_count ? m->tick_count : 1u;
}

int gtavi_looked_at(void* user, gtavi_np_info* out) {
  gtavi_worker_mem* m = (gtavi_worker_mem*)user;
  if (!m || !gtavi_la_natives(m)) {
    return GTAVI_NP_UNAVAILABLE;
  }
  gtavi_la_ask(m);
  if (m->la_kind < 0 || !m->la_results) {
    return GTAVI_NP_NOT_READY;
  }
  if (out) {
    out->id = m->la_kind == GTAVI_LA_PERSON ? gtavi_np_id(m->la.h) : 0u;
    out->flags = m->la.flags | (m->la_actionable ? 0u : (uint32_t)GTAVI_NP_F_UNCONFIRMED);
    out->model = m->la.model;
    out->distance = m->la.distance;
  }
  return m->la_kind;
}

uint32_t gtavi_looked_at_pick(void* user) {
  gtavi_worker_mem* m = (gtavi_worker_mem*)user;
  if (!m || m->la_kind != GTAVI_LA_PERSON || !m->la_actionable || m->release_all) {
    return 0;  // a held or behind-a-wall reading is shown, never picked
  }
  m->la_pick = m->la;
  m->la_pick_valid = 1;
  m->la_pick_tick = m->tick_count;
  m->la_pick_ask_tick = m->tick_count ? m->tick_count : 1u;
  m->la_gen++;
  return gtavi_np_id(m->la_pick.h);
}

int gtavi_looked_at_picked(void* user, gtavi_np_info* out) {
  gtavi_worker_mem* m = (gtavi_worker_mem*)user;
  if (!m || !m->la_pick_valid) {
    return 0;
  }
  m->la_pick_ask_tick = m->tick_count ? m->tick_count : 1u;
  if (out) {
    gtavi_np_info_of(&m->la_pick, out);
  }
  return 1;
}

// --- Looked At > Launch It (people.h GTAVI_LAUNCH_*) -----------------------------------

static int gtavi_lau_natives(const gtavi_worker_mem* m) {
  return GTAVI_NAT(m, APPLY_FORCE_TO_ENTITY_CENTER_OF_MASS) && GTAVI_NAT(m, GET_ENTITY_VELOCITY) &&
         gtavi_la_natives(m);
}

static void gtavi_lau_report(gtavi_worker_mem* m, int32_t r) {
  m->lau_result = r;
  m->lau_tick = m->tick_count;
  m->lau_state = 0;
}

const char* gtavi_launch_looked_at_unavailable(void* user) {
  gtavi_worker_mem* m = (gtavi_worker_mem*)user;
  if (!m || !gtavi_lau_natives(m)) {
    return "Not in this build";
  }
  gtavi_la_ask(m);
  if (m->lau_req || m->lau_state) {
    return "Launching";
  }
  if (m->la_kind != GTAVI_LA_VEHICLE || !m->la_results) {
    return "Look at a vehicle";
  }
  if (!m->la_actionable) {
    return "Aim at it again";  // held, or seen only behind a closer surface
  }
  return 0;
}

int gtavi_launch_looked_at(void* user) {
  gtavi_worker_mem* m = (gtavi_worker_mem*)user;
  if (!m || m->release_all || gtavi_launch_looked_at_unavailable(m)) {
    return 0;
  }
  if (s_lau_prompt.owner != m || !gtavi_lau_same_reading(m)) {
    gtavi_worker_toast(m, GTAVI_TOAST_WARN, "Vehicle changed");
    return 0;
  }
  const gtavi_np_entry* v = &s_lau_prompt.vehicle;
  m->lau_h[0] = v->h[0];
  m->lau_h[1] = v->h[1];
  m->lau_ptr = v->ptr;
  m->lau_model = v->model;
  m->lau_req = 1;
  return 1;
}

GTAVI_SHARED void gtavi_worker_launch(gtavi_worker_mem* m) {
  if (m->release_all || !gtavi_lau_natives(m)) {
    m->lau_req = 0;
    if (m->lau_state) {
      gtavi_lau_report(m, GTAVI_LAUNCH_R_NO_READING);  // one-shot: nothing to release
    }
    return;
  }
  const uint64_t* v = m->lau_h;
  if (m->lau_req) {
    m->lau_req = 0;
    // Dispatch runs before Looked At retires the accepted prompt or polls the next reading.
    if (s_lau_prompt.owner != m || !m->lau_ptr || gtavi_entity_addr(m, v) != m->lau_ptr ||
        *(const uint32_t*)(uintptr_t)(m->lau_ptr + GTAVI_ENTITY_ID_OFFSET) != s_lau_prompt.id ||
        !gtavi_ret_bool(GTAVI_ECALL0(m, DOES_ENTITY_EXIST, v, GTAVI_PLAIN)) ||
        GTAVI_ECALL0(m, GET_ENTITY_MODEL, v, GTAVI_PLAIN) != m->lau_model) {
      gtavi_lau_report(m, GTAVI_LAUNCH_R_GONE);
      return;
    }
    m->lau_vz0 = gtavi_veh_vz(m, v, 0, 0);
    if (m->lau_vz0 != m->lau_vz0) {
      gtavi_lau_report(m, GTAVI_LAUNCH_R_NO_READING);
      return;
    }
    uint64_t* a = m->world_call.args;
    a[0] = v[0];
    a[1] = v[1];
    a[2] = 1;  // mode 1
    a[3] = vec_xy(0.0f, 0.0f);
    a[4] = vec_xy(GTAVI_LAUNCH_IMPULSE, 0.0f);
    a[5] = 0;
    a[6] = 0;  // world axes
    a[7] = 1;  // mass-scaled
    a[8] = 0;  // this body only
    gtavi_world_call(m, GTAVI_NAT(m, APPLY_FORCE_TO_ENTITY_CENTER_OF_MASS), 9);
    m->lau_sends++;
    m->lau_state = 1;
    m->lau_frames = GTAVI_LAUNCH_VERIFY_FRAMES;
    m->lau_result = GTAVI_LAUNCH_R_PENDING;
    m->lau_tick = m->tick_count;
    return;
  }
  if (!m->lau_state) {
    return;
  }
  if (gtavi_entity_addr(m, v) != m->lau_ptr) {
    gtavi_lau_report(m, GTAVI_LAUNCH_R_GONE);
    return;
  }
  const float z = gtavi_veh_vz(m, v, 0, 0);
  if (z == z) {
    m->lau_vz = z;
    if (z >= m->lau_vz0 + GTAVI_LAUNCH_MIN_DVZ) {
      gtavi_lau_report(m, GTAVI_LAUNCH_R_DONE);
      return;
    }
  }
  if (--m->lau_frames == 0) {
    gtavi_lau_report(m, GTAVI_LAUNCH_R_NO_RISE);
  }
}

void gtavi_launch_looked_at_op(void* user, gtavi_op_state* out) {
  const gtavi_worker_mem* m = (const gtavi_worker_mem*)user;
  gtavi_op_clear(out);
  if (!m || (!m->lau_req && m->lau_result == GTAVI_LAUNCH_R_NONE)) {
    return;
  }
  if (m->lau_req || m->lau_result == GTAVI_LAUNCH_R_PENDING) {
    out->status = GTAVI_STATUS_PENDING;
    out->text = "Launching";
    return;
  }
  if (!gtavi_recent(m, m->lau_tick)) {
    return;
  }
  static const char* const k_text[] = {0,
                                       0,
                                       "Launched",
                                       "It did not move",
                                       "That vehicle is no longer there",
                                       "The vehicle could not be read"};
  const int32_t r = m->lau_result;
  out->status = r == GTAVI_LAUNCH_R_DONE ? GTAVI_STATUS_DONE : GTAVI_STATUS_FAILED;
  out->text = r > 0 && r <= GTAVI_LAUNCH_R_NO_READING ? k_text[r] : 0;
}
