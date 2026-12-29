// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) RaringM
// Vehicle: the worker's side of repair, speed, flip, horn boost and everything that is held on a
// vehicle (god mode, tyres, proofs, gravity, speed limit), with the readings for Vehicle > Status.

#include "generated/catalog_vehicles.h"
#include "menu/core/worker_internal.h"
#include "menu/features/player/player.h"
#include "menu/features/vehicle/vehicle.h"
#include "menu/present/hud_hook.h"  // gtavi_hud_hook_ctx_g: the presenter's readings
#include "menu/ui/menu_catalog.h"

#pragma weak gtavi_menu_vehicle_gravity
#pragma weak gtavi_menu_vehicle_speed
#pragma weak gtavi_vehicle_models
#pragma weak gtavi_vehicle_entries
#pragma weak gtavi_vehicle_strings

void gtavi_feature_vehicle_repair(int row, int32_t value, void* user) {
  (void)row;
  (void)value;
  if (user) {
    ((gtavi_worker_mem*)user)->veh_request |= GTAVI_VEH_REQ_FIX;
  }
}

void gtavi_feature_vehicle_stop(int row, int32_t value, void* user) {
  (void)row;
  (void)value;
  if (user && !((gtavi_worker_mem*)user)->release_all) {
    ((gtavi_worker_mem*)user)->veh_request |= GTAVI_VEH_REQ_STOP;
  }
}

void gtavi_feature_vehicle_jump(int row, int32_t value, void* user) {
  (void)row;
  (void)value;
  if (user && !((gtavi_worker_mem*)user)->release_all) {
    ((gtavi_worker_mem*)user)->veh_request |= GTAVI_VEH_REQ_JUMP;
  }
}

void gtavi_feature_vehicle_wash(int row, int32_t value, void* user) {
  (void)row;
  (void)value;
  if (user) {
    ((gtavi_worker_mem*)user)->veh_request |= GTAVI_VEH_REQ_WASH;
  }
}

static void gtavi_motion_result(gtavi_worker_mem* m, uint32_t kind, int32_t r) {
  if (kind == GTAVI_VEH_REQ_FLIP) {
    m->veh_flip_result = r;
    m->veh_flip_tick = m->tick_count;
  } else if (kind == GTAVI_VEH_REQ_STOP) {
    m->veh_stop_result = r;
    m->veh_stop_tick = m->tick_count;
  } else {
    m->veh_jump_result = r;
    m->veh_jump_tick = m->tick_count;
  }
}

// Vehicle maintenance: at most one request per frame, on the vehicle the player is using
// (GET_VEHICLE_PED_IS_USING(player, 0), as the game's scripts ask). Both natives do nothing,
// silently, on a handle that is not a vehicle, so an old handle cannot hit anything else.
static void gtavi_veh_report(gtavi_worker_mem* m, int32_t result) {
  m->veh_result = result;
  m->veh_result_tick = m->tick_count;
  // Refill and Speed Boost have their own rows: a refusal of the whole request reaches them too.
  if (result != GTAVI_VEH_R_DONE && (m->veh_last_req & GTAVI_VEH_REQ_REFILL)) {
    m->veh_refill_result = result;
    m->veh_refill_tick = m->tick_count;
  }
  if (result != GTAVI_VEH_R_DONE && (m->veh_last_req & GTAVI_VEH_REQ_BOOST)) {
    m->veh_boost_result = result;
    m->veh_boost_tick = m->tick_count;
  }
  // Flip Upright / Instant Stop / Vehicle Jump: only the whole request's refusals (their own
  // readback decides everything else; an aggregate FAILED from another part must not overwrite a
  // PENDING check).
  if (result == GTAVI_VEH_R_NOT_READY || result == GTAVI_VEH_R_NO_VEHICLE) {
    if (m->veh_last_req & GTAVI_VEH_REQ_FLIP) {
      gtavi_motion_result(m, GTAVI_VEH_REQ_FLIP, result);
    }
    if (m->veh_last_req & GTAVI_VEH_REQ_STOP) {
      gtavi_motion_result(m, GTAVI_VEH_REQ_STOP, result);
    }
    if (m->veh_last_req & GTAVI_VEH_REQ_JUMP) {
      gtavi_motion_result(m, GTAVI_VEH_REQ_JUMP, result);
    }
  }
}

static int gtavi_veh_fuel_read(gtavi_worker_mem* m, const uint64_t veh[2], float* cap, float* cur);
static void gtavi_veh_refill(gtavi_worker_mem* m, const uint64_t v[2]);
static void gtavi_veh_boost(gtavi_worker_mem* m, const uint64_t v[2]);
static void gtavi_veh_proofs_step(gtavi_worker_mem* m, int periodic);

static void gtavi_veh_motion(gtavi_worker_mem* m, const uint64_t v[2], uint32_t req);
static void gtavi_veh_flip(gtavi_worker_mem* m, const uint64_t v[2]);

// Cross closes the wheel before the worker runs. Only the displayed pair may take the press.
GTAVI_SHARED int gtavi_vehicle_target(gtavi_worker_mem* m, const gtavi_wheel_vehicle* wheel,
                                      uint64_t v[2]) {
  const int ready = gtavi_player_ped_ptr(m) && gtavi_player_using(m, v);
  const char* why = !ready || (m->entity_resolver && !m->played_identity.coherent)
                        ? "No reading yet"
                    : wheel->generation != m->played_identity.generation ? "Character changed"
                    : !(v[0] || v[1])                                    ? "Not in a vehicle"
                    : !gtavi_same_veh(wheel->veh, v)                     ? "Vehicle changed"
                                                                         : 0;
  if (why) {
    gtavi_worker_toast(m, GTAVI_TOAST_WARN, why);
    return 0;
  }
  return 1;
}

static const char* gtavi_care_sent(uint32_t req) {
  return req == GTAVI_VEH_REQ_FIX        ? "Repair requested"
         : req == GTAVI_VEH_REQ_WASH     ? "Cleaning requested"
         : req == GTAVI_VEH_REQ_DIRT     ? "Dirt level change requested"
         : req == GTAVI_VEH_REQ_ENGINE_ON ? "Engine start requested"
                                          : "Engine stop requested";
}

// The vehicle of the character sampled at the start of this tick, 0 when they are not the one
// played any more (a step since then can have changed it). Who is played is asked last, so that it
// also covers what was read just before.
static int gtavi_played_using(gtavi_worker_mem* m, uint64_t v[2]) {
  uint64_t h[2];
  v[0] = 0;
  v[1] = 0;
  if (!gtavi_played_ready(m) || !GTAVI_NAT(m, GET_VEHICLE_PED_IS_USING)) {
    return 0;
  }
  gtavi_ped_vehicle(m, m->played_identity.observed.h, v);
  return gtavi_player_handle(m, h) && gtavi_played_is(m, gtavi_player_ped_ptr(m), h);
}

GTAVI_SHARED void gtavi_worker_vehicle(gtavi_worker_mem* m) {
  const uint32_t req = m->veh_request;
  if (!req) {
    return;
  }
  m->veh_request = 0;
  m->veh_last_req = req;
  if ((req & GTAVI_VEH_REQ_FLIP) &&
      !(m->veh_motion_frames && m->veh_motion_kind == GTAVI_VEH_REQ_FLIP)) {
    m->veh_flip_turned = GTAVI_FLIP_UNREAD;  // the steps of an earlier flip are not this one's
    m->veh_flip_placed = 0;
    m->veh_flip_held = 0;
    m->veh_flip_steady = 0;
  }
  uint64_t v[2];
  const int wheel = m->act_src == GTAVI_FIRE_WHEEL && m->act_tick + 1u == m->tick_count;
  if (wheel && !gtavi_vehicle_target(m, &m->wheel_vehicle, v)) {
    gtavi_veh_report(m, GTAVI_VEH_R_NOT_READY);  // it has said why
    return;
  }
  if (!gtavi_played_using(m, v) || (wheel && !gtavi_same_veh(v, m->wheel_vehicle.veh))) {
    if (wheel) {
      gtavi_worker_toast(m, GTAVI_TOAST_WARN, "Character changed");  // the closed wheel has no row
    }
    gtavi_veh_report(m, GTAVI_VEH_R_NOT_READY);
    return;
  }
  m->veh_handle[0] = v[0];
  m->veh_handle[1] = v[1];
  if (!v[0] && !v[1]) {
    gtavi_veh_report(m, GTAVI_VEH_R_NO_VEHICLE);
    return;
  }
  int32_t result = GTAVI_VEH_R_DONE;
  if ((req & GTAVI_VEH_REQ_FIX) && !GTAVI_NAT(m, SET_VEHICLE_FIXED)) {
    result = GTAVI_VEH_R_FAILED;
  } else if (req & GTAVI_VEH_REQ_FIX) {
    GTAVI_ECALL0(m, SET_VEHICLE_FIXED, v, GTAVI_PLAIN);
    m->veh_fix_count++;
    gtavi_worker_toast(m, GTAVI_TOAST_INFO, gtavi_care_sent(GTAVI_VEH_REQ_FIX));
  }
  if ((req & GTAVI_VEH_REQ_WASH) && !GTAVI_NAT(m, WASH_VEHICLE)) {
    result = GTAVI_VEH_R_FAILED;
  } else if (req & GTAVI_VEH_REQ_WASH) {
    GTAVI_ECALL0(m, WASH_VEHICLE, v, GTAVI_PLAIN);
    m->veh_wash_count++;
    gtavi_worker_toast(m, GTAVI_TOAST_INFO, gtavi_care_sent(GTAVI_VEH_REQ_WASH));
  }
  if (req & GTAVI_VEH_REQ_FLIP) {
    gtavi_veh_flip(m, v);
  }
  if ((req & (GTAVI_VEH_REQ_ENGINE_ON | GTAVI_VEH_REQ_ENGINE_OFF)) &&
      !GTAVI_NAT(m, SET_VEHICLE_ENGINE_ON)) {
    result = GTAVI_VEH_R_FAILED;
  } else if (req & (GTAVI_VEH_REQ_ENGINE_ON | GTAVI_VEH_REQ_ENGINE_OFF)) {
    // One call each way, nothing kept: off is the stock (0, 1, 1), on the stock (1, 1, 0). The game
    // starts a stopped engine again on throttle, so Off is not a state the menu can claim.
    const int on = (req & GTAVI_VEH_REQ_ENGINE_ON) != 0;
    GTAVI_ECALL3(m, SET_VEHICLE_ENGINE_ON, v, GTAVI_PLAIN, on ? 1u : 0u, 1, on ? 0u : 1u);
    m->veh_engine_off.calls++;
    gtavi_worker_toast(m, GTAVI_TOAST_INFO,
                       gtavi_care_sent(on ? GTAVI_VEH_REQ_ENGINE_ON : GTAVI_VEH_REQ_ENGINE_OFF));
  }
  if ((req & GTAVI_VEH_REQ_DIRT) && !GTAVI_NAT(m, SET_VEHICLE_DIRT_LEVEL)) {
    result = GTAVI_VEH_R_FAILED;
  } else if (req & GTAVI_VEH_REQ_DIRT) {
    // 0..1 on this build: stock passes 0, 0.8, 0.9 and 1.0. Keep Clean re-zeroes it.
    GTAVI_ECALL1(m, SET_VEHICLE_DIRT_LEVEL, v, GTAVI_PLAIN,
                 f32_bits((float)m->veh_dirt_pct / 100.0f));
    gtavi_worker_toast(m, GTAVI_TOAST_INFO, gtavi_care_sent(GTAVI_VEH_REQ_DIRT));
  }
  if (req & GTAVI_VEH_REQ_REFILL) {
    gtavi_veh_refill(m, v);
  }
  if (req & GTAVI_VEH_REQ_BOOST) {
    gtavi_veh_boost(m, v);
  }
  if (req & (GTAVI_VEH_REQ_STOP | GTAVI_VEH_REQ_JUMP)) {
    gtavi_veh_motion(m, v, req);
  }
  if (wheel && result == GTAVI_VEH_R_FAILED) {
    gtavi_worker_toast(m, GTAVI_TOAST_WARN, "Unavailable");
  }
  gtavi_veh_report(m, result);
}

void gtavi_feature_vehicle_flip(int row, int32_t value, void* user) {
  (void)row;
  (void)value;
  if (user) {
    ((gtavi_worker_mem*)user)->veh_request |= GTAVI_VEH_REQ_FLIP;
  }
}

void gtavi_feature_vehicle_engine(int row, int32_t value, void* user) {
  (void)row;
  if (user) {
    ((gtavi_worker_mem*)user)->veh_request |=
        value ? GTAVI_VEH_REQ_ENGINE_OFF : GTAVI_VEH_REQ_ENGINE_ON;
  }
}

void gtavi_feature_vehicle_dirt(int row, int32_t value, void* user) {
  (void)row;
  if (user) {
    gtavi_worker_mem* m = (gtavi_worker_mem*)user;
    m->veh_dirt_pct = value < 0 ? 0 : (value > 100 ? 100 : value);
    m->veh_request |= GTAVI_VEH_REQ_DIRT;
  }
}

// --- Row availability and state. They read the worker's own samples, never a UI-only copy.

// Keep one copy of the gate shared by the vehicle rows in the worker blob.
__attribute__((noinline)) const char* gtavi_need_vehicle(void* user) {
  const gtavi_worker_mem* m = (const gtavi_worker_mem*)user;
  if (m && m->menu_wheel && !m->cur_veh_known) return "No reading yet";
  return (m && (m->cur_veh[0] || m->cur_veh[1])) ? 0 : "Not in a vehicle";
}

static uint32_t gtavi_care_last(const gtavi_menu_item* it, const gtavi_worker_mem* m) {
  const uint32_t mask = it->id == 0x0401 ? GTAVI_VEH_REQ_FIX
                        : it->id == 0x0402 ? GTAVI_VEH_REQ_WASH
                        : it->id == 0x040d ? GTAVI_VEH_REQ_DIRT
                                           : GTAVI_VEH_REQ_ENGINE_ON | GTAVI_VEH_REQ_ENGINE_OFF;
  return m && gtavi_recent(m, m->veh_result_tick) ? m->veh_last_req & mask : 0;
}

// The call has no readback. Keep the receipt on its row without a DONE badge.
const char* gtavi_vehicle_care_desc(const gtavi_menu_item* it, void* user) {
  const gtavi_worker_mem* m = (const gtavi_worker_mem*)user;
  const uint32_t req = gtavi_care_last(it, m);
  return req && m->veh_result == GTAVI_VEH_R_DONE ? gtavi_care_sent(req) : 0;
}

void gtavi_vehicle_care_op(const gtavi_menu_item* it, gtavi_op_state* out, void* user) {
  const gtavi_worker_mem* m = (const gtavi_worker_mem*)user;
  if (gtavi_care_last(it, m) && m->veh_result != GTAVI_VEH_R_DONE) {
    out->status = GTAVI_STATUS_FAILED;
    out->text = m->veh_result == GTAVI_VEH_R_NO_VEHICLE ? "Not in a vehicle"
                : m->veh_result == GTAVI_VEH_R_NOT_READY ? "No reading yet"
                                                         : "Unavailable";
  }
}

GTAVI_SHARED int gtavi_veh_toggles_on(const gtavi_worker_mem* m) {
  return m->veh_god_requested || m->veh_tyres_requested || m->veh_clean_requested ||
         m->veh_autofix_requested || m->veh_god.applied || m->veh_tyres.applied ||
         m->veh_fuel_requested || m->veh_proofs_requested || m->veh_speed_pct > 0 ||
         m->veh_speed_press || m->veh_fuel.applied || m->veh_proofs.applied ||
         m->veh_speed.applied || m->veh_engine_keep_requested || m->veh_engine_keep.applied ||
         m->veh_gravity_requested || m->veh_gravity.applied;
}

// Vehicle > Status, from the vehicle in use (cur_veh, sampled just before). Unknown on foot or when
// a read native is unbound, never zero.
GTAVI_SHARED void gtavi_vehicle_readings(gtavi_worker_mem* m, gtavi_readings* r) {
  r->veh_valid = 0;
  r->veh_fuel_valid = 0;
  float cap = 0.0f;
  float cur = 0.0f;
  if ((m->cur_veh[0] || m->cur_veh[1]) && gtavi_veh_fuel_read(m, m->cur_veh, &cap, &cur)) {
    r->veh_fuel_pct = gtavi_fraction_pct(cur / cap);  // every store summed (fuel and charge)
    r->veh_fuel_valid = 1;
  }
  if (!(m->cur_veh[0] || m->cur_veh[1]) || !GTAVI_NAT(m, GET_ENTITY_SPEED) ||
      !GTAVI_NAT(m, GET_VEHICLE_ENGINE_HEALTH) || !GTAVI_NAT(m, GET_VEHICLE_BODY_HEALTH)) {
    return;
  }
  r->veh_speed_kmh = gtavi_read_speed_kmh(m, m->cur_veh);
  const float engine =
      bits_f32((uint32_t)GTAVI_ECALL0(m, GET_VEHICLE_ENGINE_HEALTH, m->cur_veh, GTAVI_PLAIN));
  const float body =
      bits_f32((uint32_t)GTAVI_ECALL0(m, GET_VEHICLE_BODY_HEALTH, m->cur_veh, GTAVI_PLAIN));
  r->veh_engine_pct = gtavi_fraction_pct(engine);
  r->veh_body_pct = gtavi_fraction_pct(body);
  r->veh_valid = 1;
}

// One vehicle-bound toggle: release on the vehicle we modified when the toggle goes off or the
// player is no longer in it; apply to the current vehicle when on (re-asserted periodically).
static void gtavi_veh_hold_step(gtavi_worker_mem* m, gtavi_veh_hold* hold, int want, int id,
                                int pin, uint64_t on_value, uint64_t off_value, int periodic) {
  if (!m->nat[id]) {
    return;
  }
  const int in_veh = m->cur_veh_known && (m->cur_veh[0] || m->cur_veh[1]);
  if (hold->applied && (!want || (m->cur_veh_known && !gtavi_same_veh(hold->veh, m->cur_veh)))) {
    gtavi_ecall(m, id, hold->veh, pin, 1, off_value, 0, 0, 0);
    hold->applied = 0;
    hold->calls++;
  }
  if (want && in_veh && (!hold->applied || periodic)) {
    gtavi_ecall(m, id, m->cur_veh, pin, 1, on_value, 0, 0, 0);
    hold->veh[0] = m->cur_veh[0];
    hold->veh[1] = m->cur_veh[1];
    hold->applied = 1;
    hold->calls++;
  }
}

// The same, but the modification stays on the vehicle after the player gets out: released on Off,
// retirement, or when the player is in a different vehicle (Keep Engine Running).
static void gtavi_veh_hold_sticky_step(gtavi_worker_mem* m, gtavi_veh_hold* hold, int want, int id,
                                       uint64_t on_value, uint64_t off_value, int periodic) {
  if (!m->nat[id]) {
    return;
  }
  const int in_veh = m->cur_veh_known && (m->cur_veh[0] || m->cur_veh[1]);
  if (hold->applied && (!want || (in_veh && !gtavi_same_veh(hold->veh, m->cur_veh)))) {
    gtavi_ecall(m, id, hold->veh, GTAVI_PLAIN, 1, off_value, 0, 0, 0);
    hold->applied = 0;
    hold->calls++;
  }
  if (want && in_veh && (!hold->applied || periodic)) {
    gtavi_ecall(m, id, m->cur_veh, GTAVI_PLAIN, 1, on_value, 0, 0, 0);
    hold->veh[0] = m->cur_veh[0];
    hold->veh[1] = m->cur_veh[1];
    hold->applied = 1;
    hold->calls++;
  }
}

// Whether the vehicle a hold still names is gone. 1 = its handle resolves to nothing and the game
// says it does not exist; 2 = its handle names another entity. A failed read alone is neither.
static int gtavi_veh_gone(gtavi_worker_mem* m, const gtavi_veh_hold* hold, uint32_t id) {
  if (!hold->applied || !m->entity_resolver) {
    return 0;
  }
  const uint8_t* ent = gtavi_entity_ptr(m, hold->veh);
  return ent ? (*(const uint32_t*)(ent + GTAVI_ENTITY_ID_OFFSET) != id) * 2
             : GTAVI_NAT(m, DOES_ENTITY_EXIST) && !gtavi_entity_exists(m, hold->veh);
}

// The component that the game's setters of top speed (+0x450), gravity (+0x438) and friction
// (+0x434) write. It is found the way they find it: resolver, vehicle type, the component leaf at
// linked 0x00174910, on the same (game) thread.
//
// NULL = no resolver or leaf, no vehicle, not a vehicle, or no component. Those natives must then
// not be called on it, because they dereference the component unchecked. The optional owner records
// the same entity and id as the lookup.
static const uint8_t* gtavi_veh_comp(gtavi_worker_mem* m, const uint64_t v[2],
                                     gtavi_hdl_rec* owner) {
  if (!m->entity_resolver || !m->veh_speed_lookup_fn || (!v[0] && !v[1])) {
    return 0;
  }
  const uint8_t* ent = gtavi_entity_ptr(m, v);
  if (!ent || ent[GTAVI_ENTITY_TYPE_OFFSET] != GTAVI_ENTITY_TYPE_VEHICLE) {
    return 0;
  }
  const uint32_t id = *(const uint32_t*)(ent + GTAVI_ENTITY_ID_OFFSET);
  if (owner) {
    *owner = (gtavi_hdl_rec){{v[0], v[1]}, (uintptr_t)ent, id, 0};
  }
  return (const uint8_t*)(uintptr_t)gtavi_game_lookup(m->veh_speed_lookup_fn, id);
}

// A finite f32 at `offset` of that component. 1 = read into *out; 0 = no component, or NaN or
// infinite (not a reading).
GTAVI_SHARED int gtavi_veh_comp_f32(gtavi_worker_mem* m, const uint64_t v[2], uint32_t offset,
                                    float* out) {
  const uint8_t* comp = gtavi_veh_comp(m, v, 0);
  if (!comp) {
    return 0;
  }
  const float f = *(const float*)(comp + offset);
  if (!(f == f) || f > 1.0e30f || f < -1.0e30f) {
    return 0;
  }
  *out = f;
  return 1;
}

// The vehicle's primary top-speed percentage where MODIFY_VEHICLE_TOP_SPEED stores it (+0x450).
// 1 = read into *out; 0 = no vehicle, no component, or a value outside the setter's clamp (then it
// is not that field).
static int gtavi_veh_speed_field(const uint8_t* comp, float* out) {
  if (!comp) {
    return 0;
  }
  const float f = *(const float*)(comp + GTAVI_VEH_SPEED_PRIMARY_OFFSET);
  if (!(f == f) || f < -99.0f || f > (float)GTAVI_VEH_TOP_SPEED_MAX_PCT) {
    return 0;
  }
  *out = f;
  return 1;
}

enum {
  SPEED_IDLE,
  SPEED_ACTIVE,
  SPEED_EQUAL,
  SPEED_YIELDED,
  SPEED_MISSING,
  SPEED_UNCHECKED,
  SPEED_KEPT,
  SPEED_FOOT,
  SPEED_REFUSED,
  SPEED_CHANGED,
  SPEED_GONE,
  SPEED_RESTORED,
  SPEED_RELEASING,
  SPEED_SENT,
  SPEED_MISMATCH,
  SPEED_QUARANTINE
};

// An unreadable component can return. A different entity behind the same handle cannot
// authorize a write, even if its speed happens to match.
static int speed_read(gtavi_worker_mem* m, float* value, int bind) {
  gtavi_hdl_rec owner = {0};
  const uint8_t* comp = gtavi_veh_comp(m, m->veh_speed.veh, &owner);
  if (owner.ptr && (owner.ptr != m->veh_speed_entity || owner.id != m->veh_speed_id)) return -1;
  // An unowned choice may observe a relocated component. Only a fresh press binds it.
  if ((m->veh_speed.applied && m->veh_speed_component != (uintptr_t)comp) ||
      !gtavi_veh_speed_field(comp, value))
    return 0;
  if (bind) m->veh_speed_component = (uintptr_t)comp;
  return 1;
}

static void speed_end(gtavi_worker_mem* m, uint32_t state) {
  m->veh_speed.applied = 0;
  m->veh_speed_applied_pct = m->veh_speed_sent_pct = 0;
  m->veh_speed_base_state = GTAVI_VEH_SPEED_BASE_NONE;
  m->veh_speed_state = state;
  if (state != SPEED_YIELDED && state != SPEED_EQUAL) m->veh_speed_pct = 0;
}

static void speed_write(gtavi_worker_mem* m, float pct) {
  gtavi_ecall(m, GTAVI_N_MODIFY_VEHICLE_TOP_SPEED, m->veh_speed.veh, GTAVI_PLAIN, 1, f32_bits(pct),
              0, 0, 0);
  m->veh_speed.calls++;
}

static void speed_restore(gtavi_worker_mem* m, float now, int retry) {
  // A missed readback is not another release edge. Only the exact baseline verifies it.
  if (now == m->veh_speed_base) {
    if (m->veh_speed_state >= SPEED_SENT) m->veh_speed_restores++;
    speed_end(m, SPEED_RESTORED);
    return;
  }
  if (m->veh_speed_state == SPEED_MISMATCH) return;
  if (now != (float)m->veh_speed_applied_pct) {
    if (m->veh_speed_state == SPEED_SENT)
      m->veh_speed_state = SPEED_MISMATCH;
    else
      speed_end(m, SPEED_CHANGED);
    return;
  }
  if ((m->veh_speed_state == SPEED_SENT && !retry) || !GTAVI_NAT(m, MODIFY_VEHICLE_TOP_SPEED))
    return;
  speed_write(m, m->veh_speed_base);
  m->veh_speed_state = SPEED_SENT;
  const int read = speed_read(m, &now, 0);
  if (read == 1 && now == m->veh_speed_base) {
    m->veh_speed_restores++;
    speed_end(m, SPEED_RESTORED);
  } else {
    m->veh_speed_restore_misses++;
    if (read == 1 && now != (float)m->veh_speed_applied_pct) m->veh_speed_state = SPEED_MISMATCH;
  }
}

// A send with no first readback may still have changed the car. Keep the previous
// verified percentage until we can distinguish an accepted step from a refused one.
static void speed_observed(gtavi_worker_mem* m, float now) {
  const int32_t sent = m->veh_speed_sent_pct;
  m->veh_speed_sent_pct = 0;
  if (sent && now == (float)sent) {
    m->veh_speed_applied_pct = sent;
    m->veh_speed_state = SPEED_ACTIVE;
  } else if (m->veh_speed_applied_pct && now == (float)m->veh_speed_applied_pct) {
    if (m->veh_speed_pct && sent) m->veh_speed_pct = m->veh_speed_applied_pct;
    m->veh_speed_state = sent ? SPEED_KEPT : SPEED_ACTIVE;
  } else if (sent && now == m->veh_speed_base && !m->veh_speed_applied_pct) {
    speed_end(m, SPEED_REFUSED);
  } else {
    speed_end(m, m->veh_speed_pct ? SPEED_YIELDED : SPEED_CHANGED);
  }
}

static void speed_apply(gtavi_worker_mem* m, int32_t pct, float now) {
  gtavi_veh_hold* const hold = &m->veh_speed;
  if (!hold->applied && (now == (float)pct || !GTAVI_NAT(m, MODIFY_VEHICLE_TOP_SPEED))) {
    m->veh_speed_pct = pct;
    speed_end(m, now == (float)pct ? SPEED_EQUAL : SPEED_REFUSED);
    return;
  }
  if (hold->applied && (m->veh_speed_applied_pct == pct || !GTAVI_NAT(m, MODIFY_VEHICLE_TOP_SPEED)))
    return;
  if (!hold->applied) {
    m->veh_speed_base = now;
    m->veh_speed_base_state = GTAVI_VEH_SPEED_BASE_READ;
    m->veh_speed_ped = m->played_identity.observed.ped;
  } else if ((float)pct == m->veh_speed_base) {
    m->veh_speed_pct = 0;
    m->veh_speed_state = SPEED_RELEASING;
    speed_restore(m, now, 0);
    if (!hold->applied) {
      m->veh_speed_state = SPEED_EQUAL;
      m->veh_speed_pct = pct;
    }
    return;
  }
  m->veh_speed_pct = m->veh_speed_sent_pct = pct;
  hold->applied = 1;
  speed_write(m, (float)pct);
  if (speed_read(m, &now, 0) == 1)
    speed_observed(m, now);
  else
    m->veh_speed_state = SPEED_MISSING;
}

static void gtavi_veh_speed_step(gtavi_worker_mem* m, int periodic) {
  gtavi_veh_hold* const hold = &m->veh_speed;
  const int32_t press = m->veh_speed_press;
  m->veh_speed_press = 0;
  // Ahead of every wait below: nothing is left to put back, also after an uncertain character.
  const int gone = gtavi_veh_gone(m, hold, m->veh_speed_id);
  if (gone) {
    if (gone == 2) m->veh_speed_miss_walk = m->release_walk;
    speed_end(m, press > 1 ? SPEED_CHANGED : SPEED_GONE);  // a step above Stock was dropped
    return;
  }
  if ((!press && !m->veh_speed_pct && !hold->applied) || m->veh_speed_state == SPEED_QUARANTINE)
    return;
  const gtavi_played_identity* p = &m->played_identity;
  const int moved = p->generation != m->veh_speed_generation;
  if (!p->coherent || moved) {
    if (!hold->applied) {
      speed_end(m, SPEED_CHANGED);
      return;
    }
    m->veh_speed_pct = 0;
    if (!p->coherent || m->tick_gap || p->observed.ped == m->veh_speed_ped) {
      m->veh_speed_state = SPEED_QUARANTINE;
      return;
    }
    m->veh_speed_generation = p->generation;
    m->veh_speed_ped = p->observed.ped;
  }
  const int retry = gtavi_stop_starting(m);
  const int same = gtavi_same_veh(hold->veh, m->cur_veh);
  const int foot = !m->cur_veh[0] && !m->cur_veh[1];
  int known = m->cur_veh_known && GTAVI_NAT(m, GET_VEHICLE_PED_IS_USING);
  if (known && !same && !foot) {
    // On a visible surface the context already checked the entity. With the menu closed,
    // verify a different handle before treating it as a departure.
    known = !!m->veh_gravity_shown_entity;
    if (!m->context_prev_open && m->entity_resolver) {
      const uint8_t* e = gtavi_entity_ptr(m, m->cur_veh);
      known = e && e[GTAVI_ENTITY_TYPE_OFFSET] == GTAVI_ENTITY_TYPE_VEHICLE;
    }
  }
  // A wheel wrap is a step forward. With no vehicle sample it is not an explicit Stock.
  const int wrap = press == 1 && m->act_id == 0x0414 && m->act_src == GTAVI_FIRE_WHEEL &&
                   m->act_tick + 1u == m->tick_count;
  const int end = moved || m->release_all || retry || (known && (!same || foot)) ||
                  (press == 1 && (!wrap || known));
  const int releasing = hold->applied && (!m->veh_speed_pct || end);
  if (end && !hold->applied) {
    speed_end(m, press == 1 ? SPEED_IDLE : foot && known ? SPEED_FOOT : SPEED_CHANGED);
    return;
  }
  const int replaced = known && same && m->veh_gravity_shown_entity &&
                       (m->veh_gravity_shown_entity != m->veh_speed_entity ||
                        m->veh_gravity_shown_id != m->veh_speed_id);
  const int begin = releasing && m->veh_speed_state < SPEED_RELEASING;
  if (begin) {
    m->veh_speed_pct = 0;
    m->veh_speed_state = SPEED_RELEASING;
  } else if (!press && !periodic && !retry && !m->release_all && !moved && !replaced) {
    return;
  }
  float now;
  // Losing the current sample cannot imply departure or block a requested release of
  // the independently verified original.
  const int read = (known || releasing) && m->veh_speed_entity
                       ? speed_read(m, &now, press && !hold->applied)
                       : 0;
  if (read < 0) {
    if (hold->applied) m->veh_speed_miss_walk = m->release_walk;
    speed_end(m, hold->applied && press <= 1 ? SPEED_GONE : SPEED_CHANGED);
    return;
  }
  if (!read) {
    if (begin) m->veh_speed_restore_misses++;
    if (!hold->applied && press) m->veh_speed_base_state = GTAVI_VEH_SPEED_BASE_UNREAD;
    if (!releasing) {
      if (press && !m->veh_speed_sent_pct)
        m->veh_speed_state = SPEED_UNCHECKED;
      else if (m->veh_speed_state != SPEED_UNCHECKED)
        m->veh_speed_state = SPEED_MISSING;
    }
    return;
  }
  if (hold->applied && (!releasing || m->veh_speed_sent_pct)) speed_observed(m, now);
  if (releasing) {
    if (hold->applied) {
      if (m->veh_speed_state < SPEED_RELEASING) m->veh_speed_state = SPEED_RELEASING;
      speed_restore(m, now, retry);
    }
    return;
  }
  if (!press) {
    if (!hold->applied && m->veh_speed_pct)
      m->veh_speed_state = now == (float)m->veh_speed_pct ? SPEED_EQUAL : SPEED_YIELDED;
    return;  // observation alone never requests an application
  }
  speed_apply(m, (press - 1) * 10, now);
}

gtavi_speed_lock gtavi_veh_speed_lock(void* user) {
  const gtavi_worker_mem* m = user;
  if (!m || !m->veh_speed.applied || m->veh_speed_pct) return GTAVI_SPEED_UNLOCKED;
  if (m->veh_speed_state == SPEED_SENT) return GTAVI_SPEED_RETRY;
  if (m->veh_speed_state == SPEED_MISMATCH || m->veh_speed_state == SPEED_QUARANTINE)
    return GTAVI_SPEED_UNCERTAIN;
  return GTAVI_SPEED_RESTORING;
}

static int speed_shown(const gtavi_worker_mem* m) {
  return m->cur_veh_known && m->played_identity.coherent &&
         m->veh_gravity_shown_entity == m->veh_speed_entity &&
         m->veh_gravity_shown_id == m->veh_speed_id &&
         m->played_identity.generation == m->veh_speed_generation &&
         gtavi_same_veh(m->veh_speed.veh, m->cur_veh);
}

void gtavi_veh_speed_op(const gtavi_menu_item* it, gtavi_op_state* out, void* user) {
  (void)it;
  const gtavi_worker_mem* m = user;
  if (!m) return;
  out->status = GTAVI_STATUS_FAILED;
  switch (m->veh_speed_state) {
    case SPEED_YIELDED:
      out->status = GTAVI_STATUS_WAITING;
      out->text = "Changed. Select again to apply.";
      if (speed_shown(m)) {
        out->text = "Cross to reapply";
        out->cancel_verb = "Reapply";
      }
      break;
    case SPEED_RESTORED:
      out->status = GTAVI_STATUS_DONE;
      out->text = "Restored (checked)";
      break;
    case SPEED_EQUAL:
      out->status = GTAVI_STATUS_DONE;
      out->text = "Already as it was; nothing to put back";
      break;
    case SPEED_CHANGED:
      out->text = "Changed. Select again to apply.";
      break;
    case SPEED_FOOT:
      out->text = "Select again in a vehicle.";
      break;
    case SPEED_REFUSED:
      out->text = "The game did not take it on this vehicle";
      break;
    case SPEED_GONE:
      out->status = GTAVI_STATUS_DONE;
      out->text = "The vehicle was gone; nothing to put back";
      break;
    case SPEED_KEPT:
      out->text = "The game kept the previous value";
      break;
    case SPEED_UNCHECKED:
      out->text = "Vehicle not checked. Select again.";
      break;
    case SPEED_MISSING:
      if (m->veh_speed_sent_pct) {
        out->text = "Change unconfirmed";
      } else {
        out->status = GTAVI_STATUS_WAITING;
        out->text = "Checking the original vehicle.";
      }
      break;
    default:
      out->status = GTAVI_STATUS_NONE;
      break;
  }
}

const char* gtavi_veh_speed_desc(const gtavi_menu_item* it, void* user) {
  gtavi_op_state op = {0};
  gtavi_veh_speed_op(it, &op, user);
  return op.cancel_verb ? "Changed. Select again to apply." : op.text;
}

// The vehicle's gravity value (+0x438 of the Top Speed component) when the vehicle has both
// components the native dereferences unchecked. 1 = read; 0 = not a vehicle, or a component is
// missing (then the native must not be called on it).
static float* gtavi_veh_gravity_field(gtavi_worker_mem* m, const uint64_t v[2]) {
  gtavi_hdl_rec owner;
  const uint8_t* comp = gtavi_veh_comp(m, v, &owner);
  if (!comp || (m->veh_gravity_class_fn && !gtavi_game_lookup(m->veh_gravity_class_fn, owner.id))) {
    return 0;
  }
  if (owner.id != m->veh_gravity_id || owner.ptr != m->veh_gravity_entity ||
      (m->veh_gravity.applied && (uintptr_t)comp != m->veh_gravity_component)) {
    if (!m->veh_gravity.applied) m->veh_gravity_status = GTAVI_VG_S_CHANGED;
    return 0;
  }
  if (!m->veh_gravity.applied) {
    m->veh_gravity_component = (uintptr_t)comp;
  }
  return (float*)(uintptr_t)(comp + GTAVI_VEH_GRAVITY_OFFSET);
}

static int gtavi_veh_gravity_read(gtavi_worker_mem* m, const uint64_t v[2], float* out) {
  const float* field = gtavi_veh_gravity_field(m, v);
  if (!field) {
    return 0;
  }
  const float f = *field;
  if (!(f == f) || f > 1.0e30f || f < -1.0e30f) {
    return 0;  // NaN or infinite: not a reading (never mistaken for the zero we want)
  }
  *out = f;
  return 1;
}

enum { GRAVITY_OWNED, GRAVITY_SENT, GRAVITY_ZERO, GRAVITY_MISMATCH, GRAVITY_QUARANTINE };

static void gravity_off(gtavi_worker_mem* m, int status) {
  m->veh_gravity_requested = 0;
  if (&gtavi_menu_vehicle_gravity) {
    gtavi_menu_vehicle_gravity = 0;
  }
  m->veh_gravity_status = status;
  if (status != GTAVI_VG_S_UNVERIFIED) {
    m->veh_gravity.applied = 0;
    m->veh_gravity_base_ok = 0;
    m->veh_gravity_release = GRAVITY_OWNED;
  }
}

// Keep the original vehicle and baseline until a read settles the release. A missing reading
// establishes neither that the vehicle disappeared nor that its gravity was restored.
static void gravity_unverified(gtavi_worker_mem* m) {
  if (m->veh_gravity_status != GTAVI_VG_S_UNVERIFIED) {
    m->veh_gravity_unverified++;
  }
  gravity_off(m, GTAVI_VG_S_UNVERIFIED);
}

static void gravity_verified(gtavi_worker_mem* m) {
  gtavi_veh_hold* const hold = &m->veh_gravity;
  m->veh_gravity_last = m->veh_gravity_base;
  m->veh_gravity_restores++;
  if (GTAVI_NAT(m, ACTIVATE_PHYSICS)) {
    GTAVI_ECALL0(m, ACTIVATE_PHYSICS, hold->veh, GTAVI_PLAIN);
    m->veh_gravity_wakes++;
  }
  gravity_off(m, GTAVI_VG_S_RESTORED);
}

static void gravity_restore(gtavi_worker_mem* m) {
  gtavi_veh_hold* const hold = &m->veh_gravity;
  const int id = GTAVI_N_VEH_GRAVITY_SET;
  if (!m->nat[id] || !m->veh_gravity_base_ok) {
    gravity_unverified(m);
    return;
  }
  m->veh_gravity_release = GRAVITY_SENT;
  gtavi_ecall(m, id, hold->veh, GTAVI_PLAIN, 1, 1, 0, 0, 0);
  hold->calls++;
  float g;
  const int read = gtavi_veh_gravity_read(m, hold->veh, &g);
  if (!read || g == 0.0f) {
    if (read) m->veh_gravity_release = GRAVITY_ZERO;
    gravity_unverified(m);
    return;
  }
  if (g != m->veh_gravity_base) {
    // True restores the class default, which can differ from the original value. Check the
    // component and that same default again before putting the captured value back.
    float* field = gtavi_veh_gravity_field(m, hold->veh);
    if (!field) {
      gravity_unverified(m);
      return;
    }
    if (*field == g) {
      *field = m->veh_gravity_base;
      m->veh_gravity_raw_writes++;
    }
    if (!gtavi_veh_gravity_read(m, hold->veh, &g) || g == 0.0f) {
      gravity_unverified(m);
      return;
    }
  }
  m->veh_gravity_last = g;
  if (g != m->veh_gravity_base) {
    m->veh_gravity_restore_other++;
    m->veh_gravity_release = GRAVITY_MISMATCH;
    gravity_unverified(m);
    return;
  }
  gravity_verified(m);
}

static void gtavi_veh_gravity_step(gtavi_worker_mem* m, int periodic) {
  gtavi_veh_hold* const hold = &m->veh_gravity;
  const int id = GTAVI_N_VEH_GRAVITY_SET;
  const int want = m->veh_gravity_requested && !m->release_all;
  if (!want && !hold->applied) {
    return;
  }
  if (gtavi_veh_gone(m, hold, m->veh_gravity_id)) {
    m->veh_gravity_release_lost++;
    gravity_off(m, GTAVI_VG_S_RELEASE_LOST);
    return;
  }
  const gtavi_played_identity* p = &m->played_identity;
  const int moved = p->generation != m->veh_gravity_generation;
  const int same = gtavi_same_veh(hold->veh, m->cur_veh);
  float g;
  if (hold->applied) {
    // A direct switch can release the original. A load or an ambiguous character cannot.
    if (m->veh_gravity_release == GRAVITY_QUARANTINE) return;
    if (!p->coherent ||
        (moved && (m->tick_gap || !p->observed.ped || p->observed.ped == m->veh_gravity_ped))) {
      m->veh_gravity_release = GRAVITY_QUARANTINE;
      gravity_unverified(m);
      return;
    }
    if (moved) {
      m->veh_gravity_generation = p->generation;
      m->veh_gravity_ped = p->observed.ped;
    }
    if (!m->cur_veh_known || !GTAVI_NAT(m, GET_VEHICLE_PED_IS_USING)) {
      if (want && !moved) {
        m->veh_gravity_status = GTAVI_VG_S_CHECKING;
      } else {
        gravity_unverified(m);
      }
      return;
    }
    const int releasing = moved || !want || !same;
    const int retry = !m->release_all && gtavi_stop_starting(m);
    if (!periodic && !moved && !retry && m->veh_gravity_status != GTAVI_VG_S_CHECKING &&
        (!releasing || m->veh_gravity_status == GTAVI_VG_S_UNVERIFIED)) {
      return;
    }
    if (!gtavi_veh_gravity_read(m, hold->veh, &g)) {
      gravity_unverified(m);
      return;
    }
    m->veh_gravity_last = g;
    if (m->veh_gravity_release != GRAVITY_OWNED) {
      // A delayed read verifies only the captured value. Never overwrite a late mismatch.
      if (g == m->veh_gravity_base) {
        gravity_verified(m);
      } else if (g != 0.0f) {
        m->veh_gravity_release = GRAVITY_MISMATCH;
      } else if (m->veh_gravity_release != GRAVITY_MISMATCH) {
        if (retry)
          gravity_restore(m);
        else
          m->veh_gravity_release = GRAVITY_ZERO;
      }
    } else if (g != 0.0f) {
      m->veh_gravity_superseded++;
      gravity_off(m, GTAVI_VG_S_SUPERSEDED);
    } else if (releasing) {
      gravity_restore(m);
    } else {
      m->veh_gravity_status = GTAVI_VG_S_ON;
    }
    return;
  }
  if (!m->cur_veh_known || !p->coherent || moved || !same || !m->veh_gravity_entity) {
    gravity_off(m, GTAVI_VG_S_CHANGED);
    return;
  }
  if (!m->nat[id] || !gtavi_veh_gravity_read(m, m->cur_veh, &g)) {
    m->veh_gravity_refusals++;
    gravity_off(m, m->veh_gravity_status == GTAVI_VG_S_CHANGED ? GTAVI_VG_S_CHANGED
                                                               : GTAVI_VG_S_UNSUPPORTED);
    return;
  }
  m->veh_gravity_last = g;
  if (g == 0.0f) {
    gravity_off(m, GTAVI_VG_S_ALREADY_ZERO);
    return;
  }
  m->veh_gravity_base = g;
  m->veh_gravity_base_ok = 1;
  hold->veh[0] = m->cur_veh[0];
  hold->veh[1] = m->cur_veh[1];
  m->veh_gravity_ped = p->observed.ped;
  gtavi_ecall(m, id, hold->veh, GTAVI_PLAIN, 1, 0, 0, 0, 0);
  hold->applied = 1;
  hold->calls++;
  if (!gtavi_veh_gravity_read(m, hold->veh, &g)) {
    gravity_unverified(m);
    return;
  }
  m->veh_gravity_last = g;
  if (g != 0.0f) {
    gravity_off(m, GTAVI_VG_S_NOT_APPLIED);
    return;
  }
  m->veh_gravity_applies++;
  m->veh_gravity_status = GTAVI_VG_S_ON;
}

void gtavi_veh_gravity_op(const gtavi_menu_item* it, gtavi_op_state* out, void* user) {
  (void)it;
  const gtavi_worker_mem* m = user;
  if (!m) return;
  switch (m->veh_gravity_status) {
    case GTAVI_VG_S_NOT_APPLIED:
      out->text = "No change. Choose On to try again.";
      break;
    case GTAVI_VG_S_UNSUPPORTED:
      out->text = "Not available on this vehicle. Choose On to retry.";
      break;
    case GTAVI_VG_S_ALREADY_ZERO:
      out->text = "Gravity already reads 0. Left unchanged.";
      break;
    case GTAVI_VG_S_CHANGED:
      out->text = "Vehicle changed. Choose On again.";
      break;
    case GTAVI_VG_S_CHECKING:
    case GTAVI_VG_S_SUPERSEDED:
      out->text = gtavi_veh_gravity_text(user);
      out->status = GTAVI_STATUS_WAITING;
      return;
    case GTAVI_VG_S_RESTORED:
      out->text = "Gravity back. Choose On again to float.";
      out->status = GTAVI_STATUS_WAITING;
      return;
    default:
      return;
  }
  out->status = GTAVI_STATUS_FAILED;
}

const char* gtavi_veh_gravity_unavailable(void* user) {
  const gtavi_worker_mem* m = user;
  if (m && m->veh_gravity.applied && !m->veh_gravity_requested) {
    if (m->veh_gravity_release == GRAVITY_ZERO) return "Gravity still 0. Retry stopping all in Settings.";
    if (m->veh_gravity_release == GRAVITY_QUARANTINE)
      return "Cannot verify the session or gravity.";
    if (m->veh_gravity_release == GRAVITY_MISMATCH)
      return "Original gravity not confirmed. No further changes.";
    return "Could not confirm gravity came back";
  }
  if (m && !m->veh_gravity_requested) {
    if (!m->played_identity.coherent || !m->cur_veh_known ||
        m->veh_gravity_shown_generation != m->played_identity.generation) {
      return "No reading yet";
    }
    if (gtavi_need_vehicle(user)) return "Not in a vehicle";
    if (!m->veh_gravity_shown_entity) return "No reading yet";
  }
  return 0;
}

void gtavi_feature_vehicle_zero_gravity(int row, int32_t value, void* user) {
  (void)row;
  gtavi_worker_mem* m = user;
  if (!m) {
    return;
  }
  if (!value) {
    m->veh_gravity_requested = 0;
    return;
  }
  if (m->veh_gravity.applied) {
    if (&gtavi_menu_vehicle_gravity) {
      gtavi_menu_vehicle_gravity = m->veh_gravity_requested;
    }
    return;
  }
  if (m->release_all || gtavi_veh_gravity_unavailable(user)) {
    gravity_off(m, GTAVI_VG_S_CHANGED);
    return;
  }
  // Bind the displayed sample before the press forces a fresh context check.
  m->veh_gravity_generation = m->veh_gravity_shown_generation;
  m->veh_gravity_entity = m->veh_gravity_shown_entity;
  m->veh_gravity_id = m->veh_gravity_shown_id;
  m->veh_gravity.veh[0] = m->cur_veh[0];
  m->veh_gravity.veh[1] = m->cur_veh[1];
  m->veh_gravity_requested = 1;
  m->veh_gravity_status = GTAVI_VG_S_NONE;
}

const char* gtavi_veh_gravity_text(const void* user) {
  const gtavi_worker_mem* m = (const gtavi_worker_mem*)user;
  switch (m ? m->veh_gravity_status : GTAVI_VG_S_NONE) {
    case GTAVI_VG_S_ON:
      return "Floating: this vehicle's gravity reads 0";
    case GTAVI_VG_S_NOT_APPLIED:
      return "The game did not take it on this vehicle";
    case GTAVI_VG_S_UNSUPPORTED:
      return "Not available on this vehicle";
    case GTAVI_VG_S_RESTORED:
      return "Gravity back as it was; drive on if it still hovers";
    case GTAVI_VG_S_RESTORED_OTHER:
      return "Gravity is back, but not exactly as before";
    case GTAVI_VG_S_ALREADY_ZERO:
      return "This vehicle already has no gravity";
    case GTAVI_VG_S_SUPERSEDED:
      return "Gravity changed. Choose On again if needed.";
    case GTAVI_VG_S_CHECKING:
      return "Checking the original vehicle.";
    case GTAVI_VG_S_UNVERIFIED:
      return "Could not confirm gravity came back";
    case GTAVI_VG_S_CHANGED:
      return "Vehicle changed";
    case GTAVI_VG_S_RELEASE_LOST:
      return "The vehicle was gone; nothing to put back";
    default:
      return 0;
  }
}

GTAVI_SHARED void gtavi_worker_vehicle_toggles(gtavi_worker_mem* m) {
  if (!gtavi_veh_toggles_on(m)) {
    return;
  }
  const uint32_t f = m->veh_frames++;
  const int periodic = (f % GTAVI_VEH_ASSERT_PERIOD) == 0;
  // Vehicle God Mode: SET_ENTITY_INVINCIBLE on the vehicle, owner-keyed like God Mode -> pinned.
  gtavi_veh_hold_step(m, &m->veh_god, m->veh_god_requested, GTAVI_N_SET_ENTITY_INVINCIBLE,
                      GTAVI_PINNED, 1, 0, periodic);
  // Bulletproof Tires: tyres cannot burst while on; release makes them burstable again.
  gtavi_veh_hold_step(m, &m->veh_tyres, m->veh_tyres_requested, GTAVI_N_SET_VEHICLE_TYRES_CAN_BURST,
                      GTAVI_PLAIN, 0, 1, periodic);
  // Keep Clean: dirt back to 0 periodically; nothing to restore (dirt builds up again naturally).
  if (m->veh_clean_requested && m->cur_veh_known && (m->cur_veh[0] || m->cur_veh[1]) &&
      f % GTAVI_KEEP_CLEAN_PERIOD == 0 && GTAVI_NAT(m, SET_VEHICLE_DIRT_LEVEL)) {
    GTAVI_ECALL1(m, SET_VEHICLE_DIRT_LEVEL, m->cur_veh, GTAVI_PLAIN, f32_bits(0.0f));
    m->veh_clean_count++;
  }
  // Auto Repair: the Repair action whenever the vehicle in use reads damaged. Nothing is held (a
  // repair is a one-shot change), so off simply stops checking.
  if (m->veh_autofix_requested && m->cur_veh_known && (m->cur_veh[0] || m->cur_veh[1]) &&
      f % GTAVI_AUTOFIX_PERIOD == 0 && GTAVI_NAT(m, SET_VEHICLE_FIXED) &&
      GTAVI_NAT(m, GET_VEHICLE_BODY_HEALTH) && GTAVI_NAT(m, GET_VEHICLE_ENGINE_HEALTH)) {
    const float body =
        bits_f32((uint32_t)GTAVI_ECALL0(m, GET_VEHICLE_BODY_HEALTH, m->cur_veh, GTAVI_PLAIN));
    const float engine =
        bits_f32((uint32_t)GTAVI_ECALL0(m, GET_VEHICLE_ENGINE_HEALTH, m->cur_veh, GTAVI_PLAIN));
    if ((body == body && body < GTAVI_AUTOFIX_BELOW) ||
        (engine == engine && engine < GTAVI_AUTOFIX_BELOW)) {
      GTAVI_ECALL0(m, SET_VEHICLE_FIXED, m->cur_veh, GTAVI_PLAIN);
      m->veh_autofixes++;
    }
  }
  // Infinite Fuel: the floor at full on every energy store (which also tops them up); the release
  // writes the stock 0.05 (no getter: a reset, not a restore).
  gtavi_veh_hold_step(m, &m->veh_fuel, m->veh_fuel_requested, GTAVI_N_VEH_FUEL_SET_FLOOR,
                      GTAVI_PLAIN, f32_bits(1.0f), f32_bits(GTAVI_VEH_FUEL_FLOOR_STOCK), periodic);
  gtavi_veh_speed_step(m, periodic);
  if (&gtavi_menu_vehicle_speed) gtavi_menu_vehicle_speed = m->veh_speed_pct / 10;
  // Keep Engine Running: 1 on each vehicle the player uses, kept after they get out.
  gtavi_veh_hold_sticky_step(m, &m->veh_engine_keep, m->veh_engine_keep_requested,
                             GTAVI_N_SET_VEHICLE_KEEP_ENGINE_ON_WHEN_ABANDONED, 1, 0, periodic);
  gtavi_veh_proofs_step(m, periodic);
  gtavi_veh_gravity_step(m, periodic);
  if (m->act_id == 0x0430 && m->act_src == GTAVI_FIRE_WHEEL && m->act_tick + 1u == m->tick_count) {
    if (m->veh_gravity_status == GTAVI_VG_S_ON) {
      gtavi_worker_toast(m, GTAVI_TOAST_SUCCESS, "Zero Gravity on. Gravity reads 0");
    } else if (m->veh_gravity_status == GTAVI_VG_S_RESTORED) {
      gtavi_worker_toast(m, GTAVI_TOAST_SUCCESS, "Zero Gravity off. Gravity restored");
    } else if (m->veh_gravity_status == GTAVI_VG_S_SUPERSEDED) {
      gtavi_worker_toast(m, GTAVI_TOAST_INFO, "Zero Gravity off. Gravity changed");
    } else if (m->veh_gravity_status == GTAVI_VG_S_UNVERIFIED ||
               m->veh_gravity_status == GTAVI_VG_S_RESTORED_OTHER) {
      gtavi_worker_toast(m, GTAVI_TOAST_WARN, gtavi_veh_gravity_unavailable(m));
    } else if (m->veh_gravity_status == GTAVI_VG_S_RELEASE_LOST) {
      gtavi_worker_toast(m, GTAVI_TOAST_INFO, gtavi_veh_gravity_text(m));
    } else if (m->veh_gravity_status == GTAVI_VG_S_CHANGED) {
      gtavi_worker_toast(m, GTAVI_TOAST_WARN, "Zero Gravity stayed off. Vehicle changed");
    } else if (m->veh_gravity_status == GTAVI_VG_S_ALREADY_ZERO) {
      gtavi_worker_toast(m, GTAVI_TOAST_WARN, "Zero Gravity stayed off. Gravity already 0");
    } else if (m->veh_gravity_status == GTAVI_VG_S_NOT_APPLIED) {
      gtavi_worker_toast(m, GTAVI_TOAST_WARN, "Zero Gravity stayed off. No change");
    } else {
      gtavi_worker_toast(m, GTAVI_TOAST_WARN, "Zero Gravity stayed off. Not available");
    }
  }
}

// --- Vehicle batch 1. ---

void gtavi_feature_vehicle_refill(int row, int32_t value, void* user) {
  (void)row;
  (void)value;
  if (user) {
    ((gtavi_worker_mem*)user)->veh_request |= GTAVI_VEH_REQ_REFILL;
  }
}

void gtavi_feature_vehicle_boost(int row, int32_t value, void* user) {
  (void)row;
  (void)value;
  if (user) {
    ((gtavi_worker_mem*)user)->veh_request |= GTAVI_VEH_REQ_BOOST;
  }
}

void gtavi_feature_vehicle_keep_engine(int row, int32_t value, void* user) {
  (void)row;
  gtavi_worker_mem* m = (gtavi_worker_mem*)user;
  if (m) {
    m->veh_engine_keep_requested = value && !m->release_all ? 1 : 0;
  }
}

void gtavi_feature_vehicle_top_speed(int row, int32_t value, void* user) {
  (void)row;
  gtavi_worker_mem* m = user;
  if (!m) return;
  const int32_t step = value > 0 && value < GTAVI_TOP_SPEED_STEPS ? value : 0;
  if (!step && !m->veh_speed_pct && !m->veh_speed.applied && !m->veh_speed_press) return;
  if (step && m->veh_speed_pct && !speed_shown(m)) return;
  m->veh_speed_press = step + 1;
  if (step && !m->veh_speed_pct && !m->veh_speed.applied) {
    // Speed and gravity use the same displayed sample, never the refresh caused by this press.
    m->veh_speed.veh[0] = m->cur_veh[0];
    m->veh_speed.veh[1] = m->cur_veh[1];
    m->veh_speed_entity = m->cur_veh_known ? m->veh_gravity_shown_entity : 0;
    m->veh_speed_id = m->veh_gravity_shown_id;
    m->veh_speed_generation = m->veh_gravity_shown_generation;
    m->veh_speed_component = 0;
  }
}

static int gtavi_veh_action_status(const gtavi_worker_mem* m, uint32_t bit, int32_t result,
                                   uint32_t tick) {
  if (m->veh_request & bit) {
    return GTAVI_STATUS_PENDING;
  }
  if (result == GTAVI_VEH_R_NONE || !gtavi_recent(m, tick)) {
    return GTAVI_STATUS_NONE;
  }
  return result == GTAVI_VEH_R_DONE ? GTAVI_STATUS_DONE : GTAVI_STATUS_FAILED;
}

int gtavi_status_vehicle_refill(void* user) {
  const gtavi_worker_mem* m = (const gtavi_worker_mem*)user;
  return m ? gtavi_veh_action_status(m, GTAVI_VEH_REQ_REFILL, m->veh_refill_result,
                                     m->veh_refill_tick)
           : GTAVI_STATUS_NONE;
}

int gtavi_status_vehicle_boost(void* user) {
  const gtavi_worker_mem* m = (const gtavi_worker_mem*)user;
  if (m && !(m->veh_request & GTAVI_VEH_REQ_BOOST) && m->veh_boost_result == GTAVI_VEH_R_PENDING) {
    return GTAVI_STATUS_PENDING;  // sent, the readback decides
  }
  return m ? gtavi_veh_action_status(m, GTAVI_VEH_REQ_BOOST, m->veh_boost_result, m->veh_boost_tick)
           : GTAVI_STATUS_NONE;
}

// The energy stores of veh, summed: 1 with capacity > 0 and a number for current. The native
// writes nothing when the vehicle has no energy component, so the out cells start at 0.
static int gtavi_veh_fuel_read(gtavi_worker_mem* m, const uint64_t veh[2], float* cap, float* cur) {
  if (!GTAVI_NAT(m, VEH_FUEL_READ)) {
    return 0;
  }
  m->veh_fuel_out[0] = 0;
  m->veh_fuel_out[1] = 0;
  GTAVI_ECALL2(m, VEH_FUEL_READ, veh, GTAVI_PLAIN, (uint64_t)(uintptr_t)&m->veh_fuel_out[0],
               (uint64_t)(uintptr_t)&m->veh_fuel_out[1]);
  *cap = bits_f32((uint32_t)m->veh_fuel_out[0]);
  *cur = bits_f32((uint32_t)m->veh_fuel_out[1]);
  return *cap > 0.0f && *cur == *cur;
}

// Refill: every energy store to full (set level 1.0), then the read: DONE at 99 % or more,
// NO_STORE when the read finds no store, FAILED otherwise. A one-shot: nothing is held.
static void gtavi_veh_refill(gtavi_worker_mem* m, const uint64_t v[2]) {
  int32_t r = GTAVI_VEH_R_NOT_READY;
  m->veh_refill_pct = -1;
  if (GTAVI_NAT(m, VEH_FUEL_SET_LEVEL) && GTAVI_NAT(m, VEH_FUEL_READ)) {
    GTAVI_ECALL1(m, VEH_FUEL_SET_LEVEL, v, GTAVI_PLAIN, f32_bits(1.0f));
    m->veh_refills++;
    float cap = 0.0f;
    float cur = 0.0f;
    if (!gtavi_veh_fuel_read(m, v, &cap, &cur)) {
      r = GTAVI_VEH_R_NO_STORE;
    } else {
      m->veh_refill_pct = gtavi_fraction_pct(cur / cap);
      r = m->veh_refill_pct >= 99 ? GTAVI_VEH_R_DONE : GTAVI_VEH_R_FAILED;
    }
  }
  m->veh_refill_result = r;
  m->veh_refill_tick = m->tick_count;
  gtavi_worker_toast(m,
                     r == GTAVI_VEH_R_DONE       ? GTAVI_TOAST_SUCCESS
                     : r == GTAVI_VEH_R_NO_STORE ? GTAVI_TOAST_WARN
                                                 : GTAVI_TOAST_ERROR,
                     r == GTAVI_VEH_R_DONE       ? "Fuel / charge refilled"
                     : r == GTAVI_VEH_R_NO_STORE ? "No fuel or charge to refill here"
                     : r == GTAVI_VEH_R_FAILED   ? "The fuel / charge did not refill"
                                                 : "Refill is not available");
}

_Static_assert(GTAVI_HORN_BOOST_BUTTON == GTAVI_PAD_L3, "Horn Boost listens to L3");

static void gtavi_boost_report(gtavi_worker_mem* m, int32_t src, int32_t r) {
  if (src == GTAVI_BOOST_SRC_HORN) {
    m->hb_result = r;
    m->hb_result_tick = m->tick_count;
  } else {
    m->veh_boost_result = r;
    m->veh_boost_tick = m->tick_count;
  }
}

// A speed reading, or -1 when it is not one (NaN, negative, absurd): never treated as rest.
static float gtavi_boost_speed(gtavi_worker_mem* m, const uint64_t v[2]) {
  const float s = bits_f32((uint32_t)GTAVI_ECALL0(m, GET_ENTITY_SPEED, v, GTAVI_PLAIN));
  return (s >= 0.0f && s <= 1000.0f) ? s : -1.0f;
}

GTAVI_SHARED const float gtavi_boost_increment_kmh = GTAVI_VEH_BOOST_MPS * 3.6f;

// Speed Boost / Horn Boost: one push forward, to the current speed plus GTAVI_VEH_BOOST_MPS and at
// most GTAVI_VEH_BOOST_MAX_MPS, checked by gtavi_veh_boost_verify. The int argument is 0 as in the
// game's scripts. Nothing is held or released. Returns the immediate result (PENDING when sent).
static int32_t gtavi_veh_boost_src(gtavi_worker_mem* m, const uint64_t v[2], int32_t src) {
  int32_t r = GTAVI_VEH_R_NOT_READY;
  if (GTAVI_NAT(m, SET_VEHICLE_FORWARD_SPEED) && GTAVI_NAT(m, GET_ENTITY_SPEED)) {
    const float speed = gtavi_boost_speed(m, v);
    float target = speed + GTAVI_VEH_BOOST_MPS;
    target = target > GTAVI_VEH_BOOST_MAX_MPS ? GTAVI_VEH_BOOST_MAX_MPS : target;
    if (speed < 0.0f) {
      r = GTAVI_VEH_R_BAD_SAMPLE;
    } else if (!(target > speed)) {
      r = GTAVI_VEH_R_AT_CAP;
    } else {
      GTAVI_ECALL2(m, SET_VEHICLE_FORWARD_SPEED, v, GTAVI_PLAIN, f32_bits(target), 0);
      m->veh_boosts++;
      m->veh_boost_mps = target;
      m->veh_boost_from = speed;
      m->veh_boost_veh[0] = v[0];
      m->veh_boost_veh[1] = v[1];
      m->veh_boost_verify = GTAVI_BOOST_VERIFY_FRAMES;
      m->veh_boost_src = src;
      r = GTAVI_VEH_R_PENDING;
    }
  }
  gtavi_boost_report(m, src, r);
  return r;
}

static void gtavi_veh_boost(gtavi_worker_mem* m, const uint64_t v[2]) {
  if (m->veh_boost_verify) {
    gtavi_boost_report(m, GTAVI_BOOST_SRC_ROW, GTAVI_VEH_R_NOT_READY);
    gtavi_worker_toast(m, GTAVI_TOAST_WARN, "One boost at a time");
    return;
  }
  const int32_t r = gtavi_veh_boost_src(m, v, GTAVI_BOOST_SRC_ROW);
  if (r != GTAVI_VEH_R_PENDING) {
    gtavi_worker_toast(m, GTAVI_TOAST_WARN,
                       r == GTAVI_VEH_R_AT_CAP       ? "Already at boost speed"
                       : r == GTAVI_VEH_R_BAD_SAMPLE ? "No speed reading: not boosted"
                                                     : "Boost is not available");
  }
}

// The readback of a sent push: the player's vehicle now must still be the one it went to, and its
// speed must show at least half of the push within GTAVI_BOOST_VERIFY_FRAMES.
GTAVI_SHARED void gtavi_veh_boost_verify(gtavi_worker_mem* m) {
  if (!m->veh_boost_verify) {
    return;
  }
  const int32_t src = m->veh_boost_src;
  uint64_t v[2];
  if (!gtavi_player_using(m, v)) {
    return;  // no player this tick: the next one decides (the frames are not spent)
  }
  if (!gtavi_same_veh(v, m->veh_boost_veh)) {
    m->veh_boost_verify = 0;
    gtavi_boost_report(m, src, GTAVI_VEH_R_REPLACED);
    if (src == GTAVI_BOOST_SRC_ROW) {
      gtavi_worker_toast(m, GTAVI_TOAST_WARN, "Vehicle changed");
    }
    return;
  }
  const float s = gtavi_boost_speed(m, v);
  if (s >= 0.0f && s >= m->veh_boost_from + 0.5f * (m->veh_boost_mps - m->veh_boost_from)) {
    m->veh_boost_verify = 0;
    gtavi_boost_report(m, src, GTAVI_VEH_R_DONE);
    return;
  }
  if (--m->veh_boost_verify == 0) {
    gtavi_boost_report(m, src, GTAVI_VEH_R_UNCHANGED);
    if (src == GTAVI_BOOST_SRC_ROW) {
      gtavi_worker_toast(m, GTAVI_TOAST_WARN, "The boost did not take");
    }
  }
}

// The vehicle's upward speed (m/s), or NaN when unreadable (stock -1 form, as Super Jump).
GTAVI_SHARED float gtavi_veh_vz(gtavi_worker_mem* m, const uint64_t v[2], float* vx, float* vy) {
  float s[3];
  GTAVI_ECALL1(m, GET_ENTITY_VELOCITY, v, GTAVI_PLAIN, 0xffffffffu);
  gtavi_ret_vec3(m, s);
  const float x = s[0], y = s[1], z = s[2];
  if (vx) {
    *vx = x;
    *vy = y;
  }
  return (x == x && y == y && z == z && z > -1000.0f && z < 1000.0f) ? z : __builtin_nanf("");
}

static void gtavi_motion_start(gtavi_worker_mem* m, uint32_t kind, const uint64_t v[2], float from,
                               uint32_t frames) {
  m->veh_motion_kind = kind;
  m->veh_motion_frames = frames;
  m->veh_motion_veh[0] = v[0];
  m->veh_motion_veh[1] = v[1];
  m->veh_motion_from = from;
  gtavi_motion_result(m, kind, GTAVI_VEH_R_PENDING);
}

static void gtavi_motion_op(const gtavi_worker_mem* m, uint32_t kind, gtavi_op_state* out);

// A flip takes a while to read, so its outcome is told wherever the player is by then.
static void gtavi_flip_end(gtavi_worker_mem* m, int32_t r) {
  m->veh_motion_frames = 0;
  gtavi_motion_result(m, GTAVI_VEH_REQ_FLIP, r);
  gtavi_op_state op;
  gtavi_motion_op(m, GTAVI_VEH_REQ_FLIP, &op);
  gtavi_worker_toast(m,
                     op.status == GTAVI_STATUS_DONE        ? GTAVI_TOAST_SUCCESS
                     : op.status == GTAVI_STATUS_CANCELLED ? GTAVI_TOAST_WARN
                                                           : GTAVI_TOAST_ERROR,
                     op.text);
}

// The z of the vehicle's up axis, or GTAVI_FLIP_UNREAD.
static float gtavi_veh_upright(gtavi_worker_mem* m, const uint64_t v[2]) {
  const float up = bits_f32((uint32_t)GTAVI_ECALL0(m, GET_ENTITY_UPRIGHT_VALUE, v, GTAVI_PLAIN));
  return up >= -1.01f && up <= 1.01f ? up : GTAVI_FLIP_UNREAD;
}

// The yaw, in radians, that points a level vehicle along `f`. GET_ENTITY_HEADING will not do: it
// goes by the right axis too, which a roll turns away or reverses.
static float gtavi_yaw_along(const float f[3]) {
  const float x = gtavi_absf(f[0]), y = gtavi_absf(f[1]);
  const float most = x > y ? x : y;
  if (most < 0.01f) {
    return 0.0f;  // nose straight up or down: no direction to keep
  }
  const float t = (x > y ? y : x) / most, s = t * t;
  float yaw = ((-0.0464964749f * s + 0.15931422f) * s - 0.327622764f) * s * t + t;  // atan
  yaw = x > y ? 1.57079633f - yaw : yaw;
  yaw = f[1] < 0.0f ? 3.14159265f - yaw : yaw;
  return f[0] > 0.0f ? -yaw : yaw;
}

// Flip Upright. SET_VEHICLE_ON_GROUND_PROPERLY only queues a placement, from the attitude the
// vehicle has now, and its return does not say what became of it. So the vehicle is turned level
// first, facing where it faced, and gtavi_veh_flip_verify reads where it ended.
static void gtavi_veh_flip(gtavi_worker_mem* m, const uint64_t v[2]) {
  if (m->veh_motion_frames && m->veh_motion_kind == GTAVI_VEH_REQ_FLIP) {
    return;  // a second press: the flip being read decides
  }
  if (m->veh_motion_frames || !GTAVI_NAT(m, GET_ENTITY_UPRIGHT_VALUE) ||
      !GTAVI_NAT(m, GET_ENTITY_FORWARD_VECTOR) || !GTAVI_NAT(m, SET_ENTITY_ROTATION) ||
      !GTAVI_NAT(m, SET_VEHICLE_ON_GROUND_PROPERLY)) {
    gtavi_motion_result(m, GTAVI_VEH_REQ_FLIP, GTAVI_VEH_R_NOT_READY);
    gtavi_worker_toast(m, GTAVI_TOAST_ERROR, "Not available right now");
    return;
  }
  const float up = gtavi_veh_upright(m, v);
  float f[3];
  GTAVI_ECALL0(m, GET_ENTITY_FORWARD_VECTOR, v, GTAVI_PLAIN);
  gtavi_ret_vec3(m, f);
  const float length2 = f[0] * f[0] + f[1] * f[1] + f[2] * f[2];
  m->veh_motion_seen = up;
  uint64_t own[2];
  if (!gtavi_played_using(m, own) || !gtavi_same_veh(own, v)) {
    gtavi_flip_end(m, GTAVI_VEH_R_NOT_READY);
    return;
  }
  // A vehicle the game cannot find reads 0 everywhere, as if it lay on its side.
  if (up == GTAVI_FLIP_UNREAD || !(length2 >= 0.9f && length2 <= 1.1f)) {
    gtavi_flip_end(m, GTAVI_VEH_R_BAD_SAMPLE);
    return;
  }
  if (up >= GTAVI_FLIP_UPRIGHT) {
    gtavi_flip_end(m, GTAVI_VEH_R_AT_CAP);
    return;
  }
  GTAVI_ECALL4(m, SET_ENTITY_ROTATION, v, GTAVI_PLAIN, vec_xy(0.0f, 0.0f),
               vec_xy(gtavi_yaw_along(f), 0.0f), 2, 0);
  m->veh_flip_turned = gtavi_veh_upright(m, v);
  m->veh_flip_placed = (uint32_t)gtavi_ret_bool(
      GTAVI_ECALL3(m, SET_VEHICLE_ON_GROUND_PROPERLY, v, GTAVI_PLAIN, 0, 0, 0));
  m->veh_flip_player = m->played_identity.observed.ped;
  gtavi_motion_start(m, GTAVI_VEH_REQ_FLIP, v, up, GTAVI_FLIP_VERIFY_FRAMES);
}

// The turn itself reads as upright at once and a rolling vehicle does in passing, so the vehicle
// has to stand at the end of the frames, and to have stood for a while by then.
static void gtavi_veh_flip_verify(gtavi_worker_mem* m) {
  const float seen = gtavi_veh_upright(m, m->veh_motion_veh);
  uint64_t v[2];
  const int here = gtavi_played_using(m, v);
  const uint64_t ped = gtavi_player_ped_ptr(m);
  if (gtavi_played_ready(m) && ped && ped != m->veh_flip_player) {
    m->veh_motion_frames = 0;
    gtavi_motion_result(m, GTAVI_VEH_REQ_FLIP, GTAVI_VEH_R_NONE);  // another character's press
    return;
  }
  if (here && !gtavi_same_veh(v, m->veh_motion_veh)) {
    gtavi_flip_end(m, GTAVI_VEH_R_REPLACED);
    return;
  }
  const float up = here ? seen : GTAVI_FLIP_UNREAD;
  const int stands = up >= GTAVI_FLIP_UPRIGHT;
  m->veh_motion_seen = up;
  m->veh_flip_held += (uint32_t)stands;
  m->veh_flip_steady = stands ? m->veh_flip_steady + 1u : 0;
  if (m->veh_motion_frames > 1u) {
    m->veh_motion_frames--;
  } else if (!stands) {
    gtavi_flip_end(m, up == GTAVI_FLIP_UNREAD ? GTAVI_VEH_R_BAD_SAMPLE : GTAVI_VEH_R_UNCHANGED);
  } else if (m->veh_flip_steady >= GTAVI_FLIP_STEADY_FRAMES) {
    gtavi_flip_end(m, GTAVI_VEH_R_DONE);
  }  // else it has only just come up: keep looking until it has stood long enough or falls
}

// Instant Stop (velocity to 0) and Vehicle Jump (the horizontal speed kept, GTAVI_VEH_JUMP_MPS
// more upward): read first, send once, then gtavi_veh_motion_verify decides DONE.
static void gtavi_veh_motion(gtavi_worker_mem* m, const uint64_t v[2], uint32_t req) {
  for (uint32_t kind = GTAVI_VEH_REQ_STOP; kind <= GTAVI_VEH_REQ_JUMP; kind <<= 1) {
    if (!(req & kind)) {
      continue;
    }
    const int jump = kind == GTAVI_VEH_REQ_JUMP;
    if (m->veh_motion_frames || !GTAVI_NAT(m, SET_ENTITY_VELOCITY) ||
        !(jump ? GTAVI_NAT(m, GET_ENTITY_VELOCITY) : GTAVI_NAT(m, GET_ENTITY_SPEED))) {
      gtavi_motion_result(m, kind, GTAVI_VEH_R_NOT_READY);  // unbound, or a readback in progress
      continue;
    }
    float vx = 0.0f, vy = 0.0f;
    const float from = jump ? gtavi_veh_vz(m, v, &vx, &vy) : gtavi_boost_speed(m, v);
    if (!(from == from) || (!jump && from < 0.0f)) {
      gtavi_motion_result(m, kind, GTAVI_VEH_R_BAD_SAMPLE);  // nothing sent on a non-reading
      continue;
    }
    if (!jump && from <= GTAVI_STOP_REST_MPS) {
      m->veh_motion_seen = from;
      gtavi_motion_result(m, kind, GTAVI_VEH_R_AT_CAP);  // already at rest: nothing to stop
      continue;
    }
    if (jump) {
      const float vz = (from > 0.0f ? from : 0.0f) + GTAVI_VEH_JUMP_MPS;
      GTAVI_ECALL2(m, SET_ENTITY_VELOCITY, v, GTAVI_PLAIN, vec_xy(vx, vy), vec_xy(vz, 0.0f));
      m->veh_jumps++;
    } else {
      GTAVI_ECALL2(m, SET_ENTITY_VELOCITY, v, GTAVI_PLAIN, vec_xy(0.0f, 0.0f), vec_xy(0.0f, 0.0f));
    }
    gtavi_motion_start(m, kind, v, from, GTAVI_MOTION_VERIFY_FRAMES);
  }
}

// The readback, on later ticks only: the same vehicle, and the effect within the frames.
GTAVI_SHARED void gtavi_veh_motion_verify(gtavi_worker_mem* m) {
  if (!m->veh_motion_frames) {
    return;
  }
  const uint32_t kind = m->veh_motion_kind;
  if (kind == GTAVI_VEH_REQ_FLIP) {
    gtavi_veh_flip_verify(m);
    return;
  }
  uint64_t v[2];
  if (!gtavi_player_using(m, v)) {
    return;  // no player this tick: the next one decides
  }
  if (!gtavi_same_veh(v, m->veh_motion_veh)) {
    m->veh_motion_frames = 0;
    gtavi_motion_result(m, kind, GTAVI_VEH_R_REPLACED);
    return;
  }
  int took;
  if (kind == GTAVI_VEH_REQ_JUMP) {
    const float vz = gtavi_veh_vz(m, v, 0, 0);
    const float base = m->veh_motion_from > 0.0f ? m->veh_motion_from : 0.0f;
    m->veh_motion_seen = vz;
    took = vz == vz && vz >= base + 0.5f * GTAVI_VEH_JUMP_MPS;
  } else {
    const float s = gtavi_boost_speed(m, v);
    const float limit = 0.25f * m->veh_motion_from;
    m->veh_motion_seen = s;
    took = s >= 0.0f && (s <= GTAVI_STOP_REST_MPS || s <= limit);
  }
  if (took) {
    m->veh_motion_frames = 0;
    gtavi_motion_result(m, kind, GTAVI_VEH_R_DONE);
  } else if (--m->veh_motion_frames == 0) {
    gtavi_motion_result(m, kind, GTAVI_VEH_R_UNCHANGED);
  }
}

static void gtavi_motion_op(const gtavi_worker_mem* m, uint32_t kind, gtavi_op_state* out) {
  gtavi_op_set(out, GTAVI_STATUS_NONE, 0);
  if (!m) {
    return;
  }
  const int jump = kind == GTAVI_VEH_REQ_JUMP;
  const int flip = kind == GTAVI_VEH_REQ_FLIP;
  const int32_t r = flip ? m->veh_flip_result : jump ? m->veh_jump_result : m->veh_stop_result;
  const uint32_t tick = flip ? m->veh_flip_tick : jump ? m->veh_jump_tick : m->veh_stop_tick;
  if (m->veh_request & kind) {
    out->status = GTAVI_STATUS_PENDING;
    return;
  }
  if (r == GTAVI_VEH_R_NONE || (r != GTAVI_VEH_R_PENDING && !gtavi_recent(m, tick))) {
    return;
  }
  switch (r) {
    case GTAVI_VEH_R_PENDING:
      out->status = GTAVI_STATUS_PENDING;
      break;
    case GTAVI_VEH_R_DONE:
      out->status = GTAVI_STATUS_DONE;
      out->text = flip ? "Vehicle flipped upright" : jump ? "Jumped" : "Braked";
      break;
    case GTAVI_VEH_R_AT_CAP:
      out->status = GTAVI_STATUS_DONE;
      out->text = flip ? "Already upright" : "Already stopped";
      break;
    case GTAVI_VEH_R_UNCHANGED:
      out->status = GTAVI_STATUS_FAILED;
      out->text = flip   ? "Could not flip the vehicle"
                  : jump ? "The jump did not take"
                         : "Did not stop";
      break;
    case GTAVI_VEH_R_REPLACED:
      out->status = GTAVI_STATUS_CANCELLED;
      out->text = "Vehicle changed";
      break;
    case GTAVI_VEH_R_BAD_SAMPLE:
      out->status = GTAVI_STATUS_FAILED;
      out->text = flip ? "Could not read it" : "No speed reading";
      break;
    case GTAVI_VEH_R_NO_VEHICLE:
      out->status = GTAVI_STATUS_FAILED;
      out->text = "Not in a vehicle";
      break;
    default:
      out->status = GTAVI_STATUS_FAILED;
      out->text = "Not available right now";
      break;
  }
}

void gtavi_vehicle_flip_op(const gtavi_menu_item* it, gtavi_op_state* out, void* user) {
  (void)it;
  gtavi_motion_op((const gtavi_worker_mem*)user, GTAVI_VEH_REQ_FLIP, out);
}

void gtavi_vehicle_stop_op(const gtavi_menu_item* it, gtavi_op_state* out, void* user) {
  (void)it;
  gtavi_motion_op((const gtavi_worker_mem*)user, GTAVI_VEH_REQ_STOP, out);
}

void gtavi_vehicle_jump_op(const gtavi_menu_item* it, gtavi_op_state* out, void* user) {
  (void)it;
  gtavi_motion_op((const gtavi_worker_mem*)user, GTAVI_VEH_REQ_JUMP, out);
}

// Horn Boost: a new press of the horn button while driving sends one push. The list menu may be
// open; the Quick Wheel may not. New presses are noticed every tick, whatever the state, so a
// button already held when the wheel shuts, a pause ends or the player gets in never fires. A press
// on foot gives no result; a passenger's press is refused quietly.
GTAVI_SHARED void gtavi_worker_horn_boost(gtavi_worker_mem* m) {
  const uint32_t b = m->buttons ? *m->buttons : 0u;
  const uint64_t now = gtavi_tsc();
  const int resumed = m->hb_last_tsc && now - m->hb_last_tsc > GTAVI_PAUSE_GAP_CYCLES;
  const uint32_t pressed = resumed ? 0u : (b & ~m->hb_prev_btn);
  m->hb_prev_btn = b;
  m->hb_last_tsc = now;
  if (!m->hb_requested || m->release_all) {
    return;
  }
  const uint32_t horn = gtavi_pad_side(m, GTAVI_HORN_BOOST_BUTTON);
  if (!(pressed & horn)) {
    return;
  }
  const gtavi_hud_presenter* p = gtavi_hud_hook_ctx_g.presenter;
  const int chord = (m->mask_toggle && (b & m->mask_toggle) == m->mask_toggle) ||
                    (m->mask_wheel && (b & m->mask_wheel) == m->mask_wheel);
  // The list menu may be open unless the horn is one of its buttons (R3 turns the card's page). The
  // Quick Wheel, a menu chord, a pause, No-Clip and a push still being verified are not.
  const int menus = m->core.state.open && (horn & GTAVI_MENU_SUPPRESS_MASK);
  if (menus || m->core.state.wheel || chord || (p && p->suspended) || m->nc_requested ||
      m->veh_boost_verify) {
    m->hb_ignored++;
    return;
  }
  uint64_t h[2], v[2], driver[2];
  if (!GTAVI_NAT(m, GET_VEHICLE_PED_IS_USING) || !GTAVI_NAT(m, GET_PED_IN_VEHICLE_SEAT) ||
      !gtavi_player_handle(m, h)) {
    return;
  }
  gtavi_ped_vehicle(m, h, v);
  if (!v[0] && !v[1]) {
    return;  // on foot: the button is the game's
  }
  m->hb_presses++;
  gtavi_vehicle_driver(m, v, driver);
  if (!gtavi_same_veh(driver, h)) {
    gtavi_boost_report(m, GTAVI_BOOST_SRC_HORN, GTAVI_VEH_R_NOT_DRIVER);
    return;
  }
  if (gtavi_veh_boost_src(m, v, GTAVI_BOOST_SRC_HORN) == GTAVI_VEH_R_PENDING) {
    m->hb_boosts++;
  }
}

void gtavi_feature_horn_boost(int row, int32_t value, void* user) {
  (void)row;
  gtavi_worker_mem* m = (gtavi_worker_mem*)user;
  if (m && (!m->release_all || !value)) {
    m->hb_requested = value ? 1 : 0;
  }
}

void gtavi_horn_boost_op(const gtavi_menu_item* it, gtavi_op_state* out, void* user) {
  (void)it;
  const gtavi_worker_mem* m = (const gtavi_worker_mem*)user;
  gtavi_op_set(out, GTAVI_STATUS_NONE, 0);
  if (!m || m->hb_result == GTAVI_VEH_R_NONE || !gtavi_recent(m, m->hb_result_tick)) {
    return;
  }
  switch (m->hb_result) {
    case GTAVI_VEH_R_PENDING:
      out->status = GTAVI_STATUS_PENDING;
      break;
    case GTAVI_VEH_R_DONE:
      out->status = GTAVI_STATUS_DONE;
      out->text = "Boosted";
      break;
    case GTAVI_VEH_R_NOT_DRIVER:
      out->status = GTAVI_STATUS_FAILED;
      out->text = "Only the driver can boost";
      break;
    case GTAVI_VEH_R_AT_CAP:
      out->status = GTAVI_STATUS_FAILED;
      out->text = "Already at boost speed";
      break;
    case GTAVI_VEH_R_BAD_SAMPLE:
      out->status = GTAVI_STATUS_FAILED;
      out->text = "No speed reading";
      break;
    case GTAVI_VEH_R_UNCHANGED:
      out->status = GTAVI_STATUS_FAILED;
      out->text = "The boost did not take";
      break;
    case GTAVI_VEH_R_REPLACED:
      out->status = GTAVI_STATUS_CANCELLED;
      out->text = "Vehicle changed";
      break;
    default:
      out->status = GTAVI_STATUS_FAILED;
      out->text = "Not available";
      break;
  }
}

// Vehicle Proofs (what the vehicle cannot be damaged by). The mask read before our first set on a
// vehicle is its baseline. The setter replaces the whole word, so GTAVI_VEH_PROOFS_MASK is sent
// again periodically. The release writes the baseline and reads it back; if it differs, that is
// reported as unresolved, never as a clean stop. The setter's bool sets an internal bit that no
// getter shows; it is 0 both ways, as in the game's scripts.
static void gtavi_veh_proofs_step(gtavi_worker_mem* m, int periodic) {
  gtavi_veh_hold* const hold = &m->veh_proofs;
  if (!GTAVI_NAT(m, SET_ENTITY_PROOFS) || !GTAVI_NAT(m, GET_ENTITY_PROOFS)) {
    return;
  }
  const int want = m->veh_proofs_requested;
  const int in_veh = m->cur_veh_known && (m->cur_veh[0] || m->cur_veh[1]);
  if (hold->applied && (!want || (m->cur_veh_known && !gtavi_same_veh(hold->veh, m->cur_veh)))) {
    GTAVI_ECALL2(m, SET_ENTITY_PROOFS, hold->veh, GTAVI_PLAIN, m->veh_proofs_base, 0);
    hold->applied = 0;
    hold->calls++;
    if (GTAVI_NAT(m, DOES_ENTITY_EXIST) && !gtavi_entity_exists(m, hold->veh)) {
      m->veh_proofs_restore = GTAVI_VEH_RESTORE_GONE;
    } else {
      m->veh_proofs_after =
          (uint32_t)GTAVI_ECALL0(m, GET_ENTITY_PROOFS, hold->veh, GTAVI_PLAIN) & 0xffu;
      m->veh_proofs_restore = m->veh_proofs_after == m->veh_proofs_base
                                  ? GTAVI_VEH_RESTORE_OK
                                  : GTAVI_VEH_RESTORE_MISMATCH;
      if (m->veh_proofs_restore == GTAVI_VEH_RESTORE_MISMATCH) {
        gtavi_worker_toast(m, GTAVI_TOAST_WARN, "Vehicle proofs: restore not confirmed");
      }
    }
  }
  if (want && in_veh && (!hold->applied || periodic)) {
    if (!hold->applied) {
      m->veh_proofs_base =
          (uint32_t)GTAVI_ECALL0(m, GET_ENTITY_PROOFS, m->cur_veh, GTAVI_PLAIN) & 0xffu;
      hold->veh[0] = m->cur_veh[0];
      hold->veh[1] = m->cur_veh[1];
    }
    GTAVI_ECALL2(m, SET_ENTITY_PROOFS, hold->veh, GTAVI_PLAIN,
                 m->veh_proofs_base | GTAVI_VEH_PROOFS_MASK, 0);
    hold->applied = 1;
    hold->calls++;
  }
}

GTAVI_SHARED void gtavi_vehicle_drop(gtavi_worker_mem* m) {
  m->veh_request = 0;
  m->enter_request = 0;  // cancel the request or its readback, not an already completed seat change
  if (m->veh_motion_frames && m->veh_motion_kind == GTAVI_VEH_REQ_FLIP) {
    m->veh_motion_frames = 0;
    gtavi_motion_result(m, GTAVI_VEH_REQ_FLIP, GTAVI_VEH_R_NONE);
  }
}

uint64_t gtavi_vehicle_model(void* user) {
  const gtavi_worker_mem* m = (const gtavi_worker_mem*)user;
  if (!m || !m->cur_veh_known || (!m->cur_veh[0] && !m->cur_veh[1]) ||
      !gtavi_same_veh(m->sb_model_veh, m->cur_veh)) {
    return 0;
  }
  return m->sb_model;
}

// The catalog entry of a 64-bit model (-1 when unlisted or the catalog is not linked).
GTAVI_SHARED int32_t gtavi_sb_model_entry(uint64_t model) {
  const uint64_t* const models = gtavi_vehicle_models;
  if (!models || !model) {
    return -1;
  }
  for (uint32_t i = 0; i < GTAVI_VEHICLE_COUNT; ++i) {
    if (models[i] == model) {
      return (int32_t)i;
    }
  }
  return -1;
}

int32_t gtavi_vehicle_model_entry(void* user) {
  return gtavi_sb_model_entry(gtavi_vehicle_model(user));
}

const char* gtavi_vehicle_model_name(void* user, uint64_t model) {
  gtavi_worker_mem* m = (gtavi_worker_mem*)user;
  const int32_t i = gtavi_sb_model_entry(model);
  const gtavi_catalog_entry* const entries = gtavi_vehicle_entries;
  const char* const strings = gtavi_vehicle_strings;
  if (!m || i < 0 || !entries) {
    return 0;
  }
  const char* text = gtavi_worker_label_text(m, entries[i].label_hash);
  if (!text && strings && entries[i].label < GTAVI_VEHICLE_STRINGS_SIZE) {
    text = strings + entries[i].label;
  }
  return text;
}
