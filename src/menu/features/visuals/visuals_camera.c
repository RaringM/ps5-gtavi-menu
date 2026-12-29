// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) RaringM
// First Person and the frame rate counter: the worker's side.

#include "menu/core/worker_internal.h"
#include "menu/features/visuals/visuals.h"

// --- Camera (Visuals). ---

void gtavi_feature_first_person(int row, int32_t value, void* user) {
  (void)row;
  gtavi_worker_mem* m = (gtavi_worker_mem*)user;
  if (m) {
    if (value && !m->fp_requested) {
      m->fp_frames = 0;  // the first check runs on the next tick
    }
    m->fp_requested = value ? 1 : 0;
  }
}

static int32_t gtavi_fp_get(gtavi_worker_mem* m) {
  return gtavi_ret_bool(GTAVI_CALL0(m, GET_FIRST_PERSON_ON_FOOT, GTAVI_PLAIN)) ? GTAVI_FP_GET_ON
                                                                               : GTAVI_FP_GET_OFF;
}

// Hand the camera back: setter(0) clears the override (0 = no override, so the player's own
// choice applies again), once, then the getter for the record.
static void gtavi_fp_release(gtavi_worker_mem* m, int32_t result) {
  GTAVI_CALL1(m, SET_FIRST_PERSON_ON_FOOT, GTAVI_PLAIN, 0);
  m->fp_calls++;
  m->fp_releases++;
  m->fp_get_release = gtavi_fp_get(m);
  m->fp_applied = 0;
  m->fp_ped = 0;
  m->fp_result = result;
}

static void gtavi_fp_veh_forget(gtavi_worker_mem* m) {
  m->fp_veh[0] = 0;
  m->fp_veh[1] = 0;
  m->fp_veh_asserts = 0;
  m->fp_veh_off = 0;
  m->fp_veh_last_off = 0;
  m->fp_veh_refused = 0;
}

// 1 with the vehicle in v when first person carries into vehicles in this build and the player
// is using one. The ped's component is checked first, as for IS_PED_ON_FOOT.
static int gtavi_fp_seated(gtavi_worker_mem* m, const uint64_t h[2], uint64_t v[2]) {
  if (!m->fp_vehicle_enabled || !GTAVI_NAT(m, GET_VEHICLE_PED_IS_USING) ||
      !gtavi_ped_comp_present(m, h, m->ped_comp_lookup_fn)) {
    return 0;
  }
  gtavi_ped_vehicle(m, h, v);
  return v[0] || v[1];
}

// First Person. Every GTAVI_FP_PERIOD frames, and on the first tick after the toggle turns on,
// check that the player is on foot and send setter(1). The game writes only when the override
// differs, so if a script sent setter(0) it is undone at the next check.
//
// If the getter already reads on before our first set, someone else's first person is running: a
// script's override 2 or the camera director's own state, which the getter cannot tell apart. Then
// nothing is claimed, so that our later setter(0) cannot clear a mode that was not ours.
//
// Off, release_all, a character switch and entering a vehicle send setter(0). In a vehicle the
// request stays, and is applied again on foot. A null ped means the game is loading and counts as
// neither.
//
// With fp_vehicle_enabled the override is kept in the vehicle instead. The getter tests the
// override first and so reads 1 straight after any setter(1); a vehicle that takes the camera back
// shows only at the next check. A set therefore counts as off when the getter reads 0 straight
// after it or at that next check. After two in a row in one vehicle its camera is left alone until
// the player is on foot or in another vehicle, because asserting on would flick the view every
// period.
static void gtavi_worker_first_person(gtavi_worker_mem* m) {
  if (!GTAVI_NAT(m, SET_FIRST_PERSON_ON_FOOT) || !GTAVI_NAT(m, GET_FIRST_PERSON_ON_FOOT) ||
      !GTAVI_NAT(m, IS_PED_ON_FOOT)) {
    return;
  }
  const uint64_t ped = gtavi_player_ped_ptr(m);
  if (m->fp_applied && (!m->fp_requested || m->release_all || (ped && ped != m->fp_ped))) {
    gtavi_fp_release(m, GTAVI_FP_R_RELEASED);
    gtavi_fp_veh_forget(m);
  }
  if (!m->fp_requested || m->release_all) {
    gtavi_fp_veh_forget(m);
    return;
  }
  if (!ped) {
    return;
  }
  if (m->fp_frames++ % GTAVI_FP_PERIOD != 0) {
    return;
  }
  uint64_t h[2];
  if (!gtavi_player_handle(m, h)) {
    return;
  }
  uint64_t v[2] = {0, 0};
  const int on_foot = gtavi_ped_on_foot(m, h);
  const int seated = !on_foot && gtavi_fp_seated(m, h, v);
  if (!on_foot && !seated) {
    if (m->fp_applied) {
      gtavi_fp_release(m, GTAVI_FP_R_IN_VEHICLE);
    }
    gtavi_fp_veh_forget(m);
    m->fp_result = GTAVI_FP_R_IN_VEHICLE;
    return;
  }
  if (!seated || !gtavi_same_veh(v, m->fp_veh)) {
    gtavi_fp_veh_forget(m);
    m->fp_veh[0] = v[0];
    m->fp_veh[1] = v[1];
  }
  if (m->fp_veh_refused) {
    return;
  }
  if (seated && m->fp_applied && m->fp_veh_asserts) {
    m->fp_veh_get = gtavi_fp_get(m);
    m->fp_veh_off =
        (m->fp_veh_last_off || m->fp_veh_get == GTAVI_FP_GET_OFF) ? m->fp_veh_off + 1u : 0u;
    if (m->fp_veh_off >= GTAVI_FP_VEH_OFF_LIMIT) {
      gtavi_fp_release(m, GTAVI_FP_R_VEH_REFUSED);
      m->fp_veh_refused = 1;
      m->fp_veh_refusals++;
      return;
    }
  }
  if (!m->fp_applied) {
    m->fp_get_before = gtavi_fp_get(m);
    if (m->fp_get_before == GTAVI_FP_GET_ON) {
      m->fp_result = GTAVI_FP_R_ALREADY;
      return;
    }
    m->fp_ped = ped;
    m->fp_applied = 1;
    m->fp_result = GTAVI_FP_R_ON;
  }
  GTAVI_CALL1(m, SET_FIRST_PERSON_ON_FOOT, GTAVI_PLAIN, 1);
  m->fp_calls++;
  m->fp_get_after = gtavi_fp_get(m);
  if (seated) {
    m->fp_veh_asserts++;
    m->fp_veh_last_off = m->fp_get_after == GTAVI_FP_GET_OFF;
  }
}

// The row's text: only the state the toggle cannot show (requested, handed back because this
// vehicle does not keep first person).
void gtavi_first_person_op(const gtavi_menu_item* it, gtavi_op_state* out, void* user) {
  (void)it;
  const gtavi_worker_mem* m = (const gtavi_worker_mem*)user;
  gtavi_op_set(out, GTAVI_STATUS_NONE, 0);
  if (m && m->fp_requested && m->fp_veh_refused) {
    out->status = GTAVI_STATUS_FAILED;
    out->text = "Not available in this vehicle";
  }
}

void gtavi_worker_fps_sample(gtavi_worker_mem* m, uint64_t tsc) {
  const uint64_t rate = m->ui_tsc_per_ms;
  if (!rate || !tsc || tsc == m->fps_last_tsc) {
    if (!rate) {
      m->fps = 0;
    }
    return;
  }
  if (!m->fps_win_tsc || tsc < m->fps_last_tsc) {
    m->fps_win_tsc = tsc;  // first tick, or a lower count (a migrated thread): a new window
    m->fps_last_tsc = tsc;
    m->fps_ticks = 0;
    return;
  }
  if (tsc - m->fps_last_tsc > GTAVI_PAUSE_GAP_CYCLES) {
    m->fps = 0;  // the script thread stopped (pause, loading): unknown until a window fills
    m->fps_win_tsc = tsc;
    m->fps_last_tsc = tsc;
    m->fps_ticks = 0;
    return;
  }
  m->fps_last_tsc = tsc;
  m->fps_ticks++;
  const uint64_t span = tsc - m->fps_win_tsc;
  const uint64_t second = 1000u * rate;
  if (span >= second) {
    m->fps = (uint32_t)(((uint64_t)m->fps_ticks * second + span / 2u) / span);
    m->fps_win_tsc = tsc;
    m->fps_ticks = 0;
  }
}

uint32_t gtavi_worker_fps(const gtavi_worker_mem* m) {
  return m ? m->fps : 0u;
}

// The camera section's tick: FPS from the previous tick's end, then First Person.
GTAVI_SHARED void gtavi_worker_camera(gtavi_worker_mem* m) {
  gtavi_worker_fps_sample(m, m->perf_prev_tsc);
  gtavi_worker_first_person(m);
}
