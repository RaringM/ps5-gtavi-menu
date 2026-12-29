// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) RaringM
#include "menu/core/worker_internal.h"
#include "menu/features/vehicle/vehicle.h"

// --- Vehicle > Controls: Roof, Landing Gear, Anchor (calls described in gameplay-params.h) ---
// What kind of vehicle it is (plane, boat, convertible) is read from the live vehicle once per
// vehicle. The positions are read again before every press, every readback and every restore.

static const uint32_t k_vctl_kind[GTAVI_VCTL_COUNT] = {GTAVI_VCTL_K_CONVERTIBLE, GTAVI_VCTL_K_PLANE,
                                                       GTAVI_VCTL_K_BOAT};

static int gtavi_vctl_bound(const gtavi_worker_mem* m, int32_t c) {
  switch (c) {
    case GTAVI_VCTL_ROOF:
      return GTAVI_NAT(m, IS_VEHICLE_A_CONVERTIBLE) && GTAVI_NAT(m, GET_CONVERTIBLE_ROOF_STATE) &&
             GTAVI_NAT(m, LOWER_CONVERTIBLE_ROOF) && GTAVI_NAT(m, RAISE_CONVERTIBLE_ROOF);
    case GTAVI_VCTL_GEAR:
      return GTAVI_NAT(m, GET_ENTITY_MODEL) && GTAVI_NAT(m, IS_THIS_MODEL_A_PLANE) &&
             GTAVI_NAT(m, CONTROL_LANDING_GEAR) && GTAVI_NAT(m, GET_LANDING_GEAR_STATE) &&
             GTAVI_NAT(m, IS_LANDING_GEAR_INTACT);
    default:
      return GTAVI_NAT(m, GET_ENTITY_MODEL) && GTAVI_NAT(m, IS_THIS_MODEL_A_BOAT) &&
             GTAVI_NAT(m, SET_BOAT_ANCHOR) && GTAVI_NAT(m, IS_BOAT_ANCHORED) &&
             GTAVI_NAT(m, SET_BOAT_REMAINS_ANCHORED_WHILE_PLAYER_IS_DRIVER);
  }
}

// The getter's raw value for control c on vehicle v (-1 = not a value it returns).
static int32_t gtavi_vctl_raw(gtavi_worker_mem* m, int32_t c, const uint64_t v[2]) {
  if (c == GTAVI_VCTL_ROOF) {
    const int32_t s = gtavi_ret_i32(GTAVI_ECALL0(m, GET_CONVERTIBLE_ROOF_STATE, v, GTAVI_PLAIN));
    return s >= GTAVI_VCTL_ROOF_UP && s <= GTAVI_VCTL_ROOF_RAISING ? s : -1;
  }
  if (c == GTAVI_VCTL_GEAR) {
    const int32_t s = gtavi_ret_i32(GTAVI_ECALL0(m, GET_LANDING_GEAR_STATE, v, GTAVI_PLAIN));
    return s >= GTAVI_VCTL_GEAR_DOWN && s <= GTAVI_VCTL_GEAR_BROKEN ? s : -1;
  }
  return gtavi_ret_bool(GTAVI_ECALL0(m, IS_BOAT_ANCHORED, v, GTAVI_PLAIN));
}

// Raw value -> position: roof 1 = down or lowering, gear 1 = retracted or retracting, anchor as
// read. -1 for a broken gear or an unreadable value.
static int32_t gtavi_vctl_pos(int32_t c, int32_t raw) {
  if (raw < 0) {
    return -1;
  }
  if (c == GTAVI_VCTL_ROOF) {
    return raw == GTAVI_VCTL_ROOF_DOWN || raw == GTAVI_VCTL_ROOF_LOWERING;
  }
  if (c == GTAVI_VCTL_GEAR) {
    return raw == GTAVI_VCTL_GEAR_BROKEN
               ? -1
               : (raw == GTAVI_VCTL_GEAR_UP || raw == GTAVI_VCTL_GEAR_RETRACTING);
  }
  return raw ? 1 : 0;
}

// Move control c on v to position `to`; `instant` for a restore (no animation left running).
static void gtavi_vctl_send(gtavi_worker_mem* m, int32_t c, const uint64_t v[2], int32_t to,
                            int instant) {
  if (c == GTAVI_VCTL_ROOF) {
    if (to) {
      GTAVI_ECALL1(m, LOWER_CONVERTIBLE_ROOF, v, GTAVI_PLAIN, instant ? 1u : 0u);
    } else {
      GTAVI_ECALL1(m, RAISE_CONVERTIBLE_ROOF, v, GTAVI_PLAIN, instant ? 1u : 0u);
    }
  } else if (c == GTAVI_VCTL_GEAR) {
    // 0 deploy, 1 retract; 2 and 3 the same instantly.
    GTAVI_ECALL1(m, CONTROL_LANDING_GEAR, v, GTAVI_PLAIN,
                 (uint64_t)((to ? 1 : 0) + (instant ? 2 : 0)));
  } else if (to) {
    // Anchor, then keep it while the player drives (bit 2): without it the vehicle update releases
    // the anchor of a boat you drive. (1, 1) leaves bit 5 as the anchor call set it.
    GTAVI_ECALL1(m, SET_BOAT_ANCHOR, v, GTAVI_PLAIN, 1u);
    GTAVI_ECALL2(m, SET_BOAT_REMAINS_ANCHORED_WHILE_PLAYER_IS_DRIVER, v, GTAVI_PLAIN, 1u, 1u);
  } else {
    // Release, then (0, 0): bits 0, 2 and 5 end clear, as after a stock release.
    GTAVI_ECALL1(m, SET_BOAT_ANCHOR, v, GTAVI_PLAIN, 0u);
    GTAVI_ECALL2(m, SET_BOAT_REMAINS_ANCHORED_WHILE_PLAYER_IS_DRIVER, v, GTAVI_PLAIN, 0u, 0u);
  }
  m->vctl[c].sends++;
}

// The kind of v (refreshed when v is not the vehicle last classified).
static uint32_t gtavi_vctl_kind_of(gtavi_worker_mem* m, const uint64_t v[2]) {
  if (gtavi_same_veh(m->vctl_veh, v)) {
    return m->vctl_kind;
  }
  uint32_t kind = 0;
  if (GTAVI_NAT(m, IS_VEHICLE_A_CONVERTIBLE) &&
      gtavi_ret_bool(GTAVI_ECALL1(m, IS_VEHICLE_A_CONVERTIBLE, v, GTAVI_PLAIN, 0))) {
    kind |= GTAVI_VCTL_K_CONVERTIBLE;
  }
  const uint64_t model =
      GTAVI_NAT(m, GET_ENTITY_MODEL) ? GTAVI_ECALL0(m, GET_ENTITY_MODEL, v, GTAVI_PLAIN) : 0;
  if (model && GTAVI_NAT(m, IS_THIS_MODEL_A_PLANE) &&
      gtavi_model_query(m, GTAVI_NAT(m, IS_THIS_MODEL_A_PLANE), model)) {
    kind |= GTAVI_VCTL_K_PLANE;
  }
  if (model && GTAVI_NAT(m, IS_THIS_MODEL_A_BOAT) &&
      gtavi_model_query(m, GTAVI_NAT(m, IS_THIS_MODEL_A_BOAT), model)) {
    kind |= GTAVI_VCTL_K_BOAT;
  }
  m->vctl_veh[0] = v[0];
  m->vctl_veh[1] = v[1];
  m->vctl_kind = kind;
  for (int32_t c = 0; c < GTAVI_VCTL_COUNT; ++c) {
    m->vctl_raw[c] = -1;
  }
  m->vctl_gear_intact = -1;
  return kind;
}

static void gtavi_vctl_report(gtavi_worker_mem* m, int32_t c, int32_t r) {
  m->vctl[c].result = r;
  m->vctl[c].result_tick = m->tick_count ? m->tick_count : 1u;
}

// Write the baseline back on the vehicle we changed. A vehicle that no longer exists has nothing
// to restore; one already at its baseline needs no write. Otherwise the restore is sent instantly
// and the next ticks read it back (the held bit stays until they settle).
static void gtavi_vctl_restore(gtavi_worker_mem* m, int32_t c) {
  gtavi_vctl_ctl* const k = &m->vctl[c];
  if (!k->owned || (k->frames && k->restoring)) {
    return;
  }
  if (k->frames) {
    k->frames = 0;  // a press readback would only see the restore
    gtavi_vctl_report(m, c, GTAVI_VCTL_R_STOPPED);
  }
  if (GTAVI_NAT(m, DOES_ENTITY_EXIST) && !gtavi_entity_exists(m, k->veh)) {
    k->owned = 0;
    k->restore = GTAVI_VEH_RESTORE_GONE;
    return;
  }
  k->after = gtavi_vctl_raw(m, c, k->veh);
  if (gtavi_vctl_pos(c, k->after) == k->base) {
    k->owned = 0;  // already back (the player or the game moved it): nothing to write
    k->restore = GTAVI_VEH_RESTORE_OK;
    return;
  }
  gtavi_vctl_send(m, c, k->veh, k->base, 1);
  k->want = k->base;
  k->restoring = 1;
  k->frames = GTAVI_VCTL_VERIFY_TICKS;
}

static void gtavi_vctl_verify(gtavi_worker_mem* m, int32_t c) {
  gtavi_vctl_ctl* const k = &m->vctl[c];
  if (!k->frames) {
    return;
  }
  if (GTAVI_NAT(m, DOES_ENTITY_EXIST) && !gtavi_entity_exists(m, k->veh)) {
    k->frames = 0;
    k->owned = 0;
    if (k->restoring) {
      k->restoring = 0;
      k->restore = GTAVI_VEH_RESTORE_GONE;
    } else {
      gtavi_vctl_report(m, c, GTAVI_VCTL_R_LOST);
    }
    return;
  }
  const int32_t raw = gtavi_vctl_raw(m, c, k->veh);
  const int reached = gtavi_vctl_pos(c, raw) == k->want;
  if (!reached && --k->frames) {
    return;
  }
  k->frames = 0;
  if (k->restoring) {
    // One attempt: ownership ends either way, and a restore not read back is reported.
    k->restoring = 0;
    k->owned = 0;
    k->after = raw;
    k->restore = reached ? GTAVI_VEH_RESTORE_OK : GTAVI_VEH_RESTORE_MISMATCH;
    if (!reached) {
      gtavi_worker_toast(m, GTAVI_TOAST_WARN,
                         c == GTAVI_VCTL_ROOF   ? "Roof: restore not confirmed"
                         : c == GTAVI_VCTL_GEAR ? "Landing gear: restore not confirmed"
                                                : "Anchor: restore not confirmed");
    }
    return;
  }
  if (reached && k->want == k->base) {
    k->owned = 0;  // back at its baseline by the player's own press: nothing is owed
  }
  // A change that did not show stays owned, so a late effect is still written back.
  gtavi_vctl_report(m, c, reached ? GTAVI_VCTL_R_DONE : GTAVI_VCTL_R_NO_CHANGE);
}

static void gtavi_vctl_press(gtavi_worker_mem* m, int32_t c, const uint64_t* v) {
  gtavi_vctl_ctl* const k = &m->vctl[c];
  if (!gtavi_vctl_bound(m, c)) {
    gtavi_vctl_report(m, c, GTAVI_VCTL_R_UNAVAILABLE);
    return;
  }
  if (!v || !(v[0] || v[1])) {
    gtavi_vctl_report(m, c, GTAVI_VCTL_R_NO_VEHICLE);
    return;
  }
  if (!(gtavi_vctl_kind_of(m, v) & k_vctl_kind[c])) {
    gtavi_vctl_report(m, c, GTAVI_VCTL_R_NOT_THIS);
    return;
  }
  const int32_t raw = gtavi_vctl_raw(m, c, v);
  m->vctl_raw[c] = raw;
  if (c == GTAVI_VCTL_GEAR) {
    m->vctl_gear_intact = gtavi_ret_bool(GTAVI_ECALL0(m, IS_LANDING_GEAR_INTACT, v, GTAVI_PLAIN));
    if (raw == GTAVI_VCTL_GEAR_BROKEN || !m->vctl_gear_intact) {
      gtavi_vctl_report(m, c, GTAVI_VCTL_R_DAMAGED);
      return;
    }
  }
  const int32_t pos = gtavi_vctl_pos(c, raw);
  if (pos < 0) {
    gtavi_vctl_report(m, c, GTAVI_VCTL_R_BAD_SAMPLE);
    return;
  }
  if (!k->owned || !gtavi_same_veh(k->veh, v)) {
    k->base = pos;  // the baseline, read before our first change on this vehicle
    k->owned = 1;
    k->restore = GTAVI_VEH_RESTORE_NONE;
    k->after = -1;
  }
  k->veh[0] = v[0];
  k->veh[1] = v[1];
  k->want = !pos;
  k->restoring = 0;
  gtavi_vctl_send(m, c, v, k->want, 0);
  k->frames = GTAVI_VCTL_VERIFY_TICKS;
  gtavi_vctl_report(m, c, GTAVI_VCTL_R_PENDING);
}

// The rows' readings: the vehicle in use, for the list or a wheel with control rows, periodically
// and on a vehicle change. An owned vehicle read back at its baseline owes nothing any more.
static void gtavi_vctl_sample(gtavi_worker_mem* m) {
  const int in_veh = m->cur_veh_known && (m->cur_veh[0] || m->cur_veh[1]);
  if ((!m->menu_open && m->context_prev_open != GTAVI_CONTEXT_CONTROLS) || !in_veh) {
    m->vctl_obs_tick = 0;
    return;
  }
  if (m->vctl_obs_tick && gtavi_same_veh(m->vctl_veh, m->cur_veh) &&
      m->tick_count % GTAVI_READINGS_PERIOD) {
    return;
  }
  const uint32_t kind = gtavi_vctl_kind_of(m, m->cur_veh);
  for (int32_t c = 0; c < GTAVI_VCTL_COUNT; ++c) {
    gtavi_vctl_ctl* const k = &m->vctl[c];
    m->vctl_raw[c] =
        (kind & k_vctl_kind[c]) && gtavi_vctl_bound(m, c) ? gtavi_vctl_raw(m, c, m->cur_veh) : -1;
    if (k->owned && !k->frames && gtavi_same_veh(k->veh, m->cur_veh) &&
        gtavi_vctl_pos(c, m->vctl_raw[c]) == k->base) {
      k->owned = 0;
      k->restore = GTAVI_VEH_RESTORE_NONE;
    }
  }
  m->vctl_gear_intact =
      m->vctl_raw[GTAVI_VCTL_GEAR] >= 0
          ? gtavi_ret_bool(GTAVI_ECALL0(m, IS_LANDING_GEAR_INTACT, m->cur_veh, GTAVI_PLAIN))
          : -1;
  m->vctl_obs_tick = m->tick_count ? m->tick_count : 1u;
  if (!m->menu_open) return;
  // The friction sample (read only), bound to the vehicle it is of.
  float f = 0.0f;
  const int read = gtavi_veh_comp_f32(m, m->cur_veh, GTAVI_VEH_FRICTION_OFFSET, &f);
  m->vfric_veh[0] = m->cur_veh[0];
  m->vfric_veh[1] = m->cur_veh[1];
  m->vfric_raw = read ? f : 0.0f;
  m->vfric_ok = read ? GTAVI_VFRIC_READ : GTAVI_VFRIC_REFUSED;
  m->vfric_tick = m->vctl_obs_tick;
  m->vfric_reads++;
}

GTAVI_SHARED void gtavi_worker_vctl(gtavi_worker_mem* m) {
  if (m->release_all || m->vctl_release) {
    m->vctl_req = 0;
    m->vctl_release = 0;
    for (int32_t c = 0; c < GTAVI_VCTL_COUNT; ++c) {
      gtavi_vctl_restore(m, c);
    }
  }
  for (int32_t c = 0; c < GTAVI_VCTL_COUNT; ++c) {
    gtavi_vctl_verify(m, c);  // readbacks of commands sent on an earlier tick (never this one)
    if ((m->vctl_req & (1u << c)) && !m->vctl[c].frames) {
      m->vctl_req &= ~(1u << c);
      gtavi_vctl_ctl* const k = &m->vctl[c];
      const uint64_t* v = m->cur_veh_known ? m->cur_veh : 0;
      uint64_t live[2];
      if (m->vctl_wheel[c].generation) {
        if (!gtavi_vehicle_target(m, &m->vctl_wheel[c], live)) {
          gtavi_vctl_report(m, c, GTAVI_VCTL_R_STOPPED);
          continue;
        }
        v = live;
      }
      const int moved = k->owned && v && !gtavi_same_veh(k->veh, v);
      if (moved) {
        // One vehicle per control: the previous one is restored first, and the press waits for a
        // later tick, even when there was nothing to write back.
        m->vctl_req |= 1u << c;
        gtavi_vctl_restore(m, c);
      } else {
        gtavi_vctl_press(m, c, v);
      }
    }
  }
  gtavi_vctl_sample(m);
}

// Held while a change of ours is on a vehicle, or a readback of it has not settled.
GTAVI_SHARED uint32_t gtavi_vctl_held(const gtavi_worker_mem* m) {
  static const uint32_t bit[GTAVI_VCTL_COUNT] = {GTAVI_HELD2_ROOF, GTAVI_HELD2_GEAR,
                                                 GTAVI_HELD2_ANCHOR};
  uint32_t held = 0;
  for (int32_t c = 0; c < GTAVI_VCTL_COUNT; ++c) {
    held |= (m->vctl[c].owned || m->vctl[c].frames) ? bit[c] : 0u;
  }
  return held;
}

static void gtavi_vctl_request(void* user, int32_t c) {
  gtavi_worker_mem* m = (gtavi_worker_mem*)user;
  if (m && !m->release_all) {
    m->vctl_wheel[c] = m->menu_wheel ? m->wheel_vehicle : (gtavi_wheel_vehicle){0};
    m->vctl_req |= 1u << c;
  }
}

void gtavi_feature_vehicle_roof(int row, int32_t value, void* user) {
  (void)row;
  (void)value;
  gtavi_vctl_request(user, GTAVI_VCTL_ROOF);
}

void gtavi_feature_vehicle_gear(int row, int32_t value, void* user) {
  (void)row;
  (void)value;
  gtavi_vctl_request(user, GTAVI_VCTL_GEAR);
}

void gtavi_feature_vehicle_anchor(int row, int32_t value, void* user) {
  (void)row;
  (void)value;
  gtavi_vctl_request(user, GTAVI_VCTL_ANCHOR);
}

int32_t gtavi_vctl_read(const void* user, int32_t c, int32_t* raw, int32_t* why) {
  const gtavi_worker_mem* m = (const gtavi_worker_mem*)user;
  *raw = -1;
  if (!m || c < 0 || c >= GTAVI_VCTL_COUNT || !gtavi_vctl_bound(m, c)) {
    *why = GTAVI_VCTL_R_UNAVAILABLE;
    return -1;
  }
  if (!m->cur_veh_known || !(m->cur_veh[0] || m->cur_veh[1])) {
    *why = GTAVI_VCTL_R_NO_VEHICLE;
    return -1;
  }
  if (!m->vctl_obs_tick || !gtavi_same_veh(m->vctl_veh, m->cur_veh) ||
      m->tick_count - m->vctl_obs_tick > 4u * GTAVI_READINGS_PERIOD) {
    *why = GTAVI_VCTL_R_PENDING;  // not read yet
    return -1;
  }
  if (!(m->vctl_kind & k_vctl_kind[c])) {
    *why = GTAVI_VCTL_R_NOT_THIS;
    return -1;
  }
  *raw = m->vctl_raw[c];
  if (c == GTAVI_VCTL_GEAR && (*raw == GTAVI_VCTL_GEAR_BROKEN || m->vctl_gear_intact == 0)) {
    *why = GTAVI_VCTL_R_DAMAGED;
    return -1;
  }
  const int32_t pos = gtavi_vctl_pos(c, *raw);
  *why = pos < 0 ? GTAVI_VCTL_R_BAD_SAMPLE : GTAVI_VCTL_R_NONE;
  return pos;
}

void gtavi_vctl_op(const void* user, int32_t c, gtavi_op_state* out) {
  const gtavi_worker_mem* m = (const gtavi_worker_mem*)user;
  if (!m || !out || c < 0 || c >= GTAVI_VCTL_COUNT) {
    return;
  }
  const gtavi_vctl_ctl* const k = &m->vctl[c];
  if ((m->vctl_req & (1u << c)) || (k->frames && !k->restoring)) {
    out->status = GTAVI_STATUS_PENDING;
    out->progress = -1;
    return;
  }
  if (k->frames) {
    out->status = GTAVI_STATUS_LOADING;
    out->progress = -1;
    out->text = "Putting it back";
    return;
  }
  if (k->result == GTAVI_VCTL_R_NONE || !gtavi_recent(m, k->result_tick)) {
    return;
  }
  switch (k->result) {
    case GTAVI_VCTL_R_DONE:
      out->status = GTAVI_STATUS_DONE;
      return;
    case GTAVI_VCTL_R_STOPPED:
      return;
    default:
      out->status = GTAVI_STATUS_FAILED;
      out->text = k->result == GTAVI_VCTL_R_NO_VEHICLE   ? "Not in a vehicle"
                  : k->result == GTAVI_VCTL_R_NOT_THIS   ? "Not on this vehicle"
                  : k->result == GTAVI_VCTL_R_DAMAGED    ? "The landing gear is damaged"
                  : k->result == GTAVI_VCTL_R_NO_CHANGE  ? "No change"
                  : k->result == GTAVI_VCTL_R_LOST       ? "The vehicle is gone"
                  : k->result == GTAVI_VCTL_R_BAD_SAMPLE ? "Could not read it"
                                                         : "Not in this build";
      return;
  }
}

GTAVI_SHARED void gtavi_vehicle_controls_release(gtavi_worker_mem* m) {
  m->vctl_release = 1;  // Vehicle > Controls: each roof, gear or anchor we changed goes back
}
