// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) RaringM
// Player > Telekinesis (PPSA38500 01.002.001). The natives are described in gameplay-params.h.
//
// With the row on, on foot and the menu closed, L2 / R2 / L3 / Circle are the power's
// (pad_capture; the game neither aims nor fires with them). Hold L2 on the vehicle or object
// Looked At reads to grab it; while L2 stays held it floats to a point ahead of the camera, so
// the camera (right stick) and your own movement steer it; L3 steps the distance; R2 throws it
// along the camera; letting go of L2 drops it with the speed it has. Circle turns the power off.
// In the left-handed layout aim (R2) grabs and fire (L2) throws.
//
// Holding is a velocity written every frame toward the hold point (a clamped proportional step):
// gravity acts for one frame between writes, so the entity sags only GTAVI_TK_GAIN-th of g*dt
// (about 4 cm at 30 fps). Nothing of the entity's own state is changed: no gravity, freeze or
// collision write, so a release has nothing to put back and nothing is held for disarm. The one
// extra call is the stock ACTIVATE_PHYSICS once at the grab (a transient wake; nothing to restore).
//
// SET_ENTITY_VELOCITY writes nothing for an entity without a physics instance ([ent+0x38]), an
// active level (dword [inst+0x10]) or a collider ([inst+0x20]), or with a fixed or frozen flag
// (qword [inst+0x18] & 0x0800200000). None of these is read here. Until the entity has moved once,
// the ticks it is away from its target are counted; at GTAVI_TK_MOVE_TICKS it is let go and the row
// says "It will not move". On vehicles the written velocity has been read back on the console, on
// objects not yet.
//
// Before every write the entity must still resolve to the CEntity* bound at the grab, exist, have
// that model and entity type, not be a mission entity and not be the vehicle you are using: any
// change lets go at once and nothing is written that frame. release_all (retirement), Turn Off
// All, Circle, a character change, getting into a vehicle, death, No-Clip and the menu or Quick
// Wheel opening all let go in the same tick, before any write, and clear the capture.

#include "menu/core/worker_internal.h"
#include "menu/features/people/people.h"
#include "menu/features/player/player.h"
#include "menu/features/vehicle/vehicle.h"
#include "target/target.h"

#pragma weak gtavi_menu_telekinesis

// Hold distances from the camera (L3 steps through them); the grab starts at the nearest one.
static const float k_tk_dist[GTAVI_TK_DISTS] = {7.0f, 12.0f, 18.0f, 26.0f};
// Throw speeds (m/s) for Throw Strength: Light, Strong, Mighty.
static const float k_tk_throw[GTAVI_TK_STRENGTHS] = {18.0f, 32.0f, 50.0f};

static int gtavi_tk_bound(const gtavi_worker_mem* m) {
  return m->tk_enabled && m->entity_resolver && GTAVI_NAT(m, SET_ENTITY_VELOCITY) &&
         GTAVI_NAT(m, GET_ENTITY_VELOCITY) && GTAVI_NAT(m, GET_ENTITY_COORDS) &&
         GTAVI_NAT(m, GET_ENTITY_MODEL) && GTAVI_NAT(m, DOES_ENTITY_EXIST) &&
         GTAVI_NAT(m, IS_ENTITY_A_MISSION_ENTITY) && GTAVI_NAT(m, IS_ENTITY_FROZEN) &&
         GTAVI_NAT(m, ACTIVATE_PHYSICS) && GTAVI_NAT(m, IS_PED_ON_FOOT) &&
         GTAVI_NAT(m, IS_PED_DEAD_OR_DYING) && GTAVI_NAT(m, GET_GAMEPLAY_CAM_COORD) &&
         GTAVI_NAT(m, GET_GAMEPLAY_CAM_ROT);
}

static void gtavi_tk_report(gtavi_worker_mem* m, int32_t r) {
  m->tk.result = r;
  m->tk.result_tick = m->tick_count ? m->tick_count : 1u;
}

// A refusal or a loss the player should hear about with the menu closed.
static void gtavi_tk_fail(gtavi_worker_mem* m, int32_t r, const char* text) {
  gtavi_tk_report(m, r);
  gtavi_worker_toast(m, GTAVI_TOAST_WARN, text);
}

// Stop writing (the entity keeps the speed it has; nothing of it was changed). A grab or hold
// still reported as such reads Let go, so the row never shows a hold that has ended.
static GTAVI_OUTLINE void gtavi_tk_let_go(gtavi_worker_mem* m) {
  if (m->tk.holding) {
    m->tk.holding = 0;
    m->tk.drops++;
    if (m->tk.result == GTAVI_TK_R_GRABBING || m->tk.result == GTAVI_TK_R_HOLDING) {
      gtavi_tk_report(m, GTAVI_TK_R_LET_GO);
    }
  }
}

// The pad as the power reads it (nothing while the system keyboard owns it, as for the menu).
static uint32_t gtavi_tk_buttons(const gtavi_worker_mem* m) {
  return m->sk_state == GTAVI_SK_S_IDLE && !m->sk_req ? m->core.sampled_buttons : 0u;
}

// Not reading the pad this tick (off, waiting, in a vehicle, No-Clip): keep the press edges current
// and make a held L2 wait for its release, so a button held from before (a brake held while getting
// out) never reads as a fresh press on foot.
static void gtavi_tk_park(gtavi_worker_mem* m) {
  m->tk.prev_btn = gtavi_tk_buttons(m);
  m->tk.wait_up = 1;
}

// The power off from the worker's side (Circle, a character change, retirement): the row follows.
// A throw whose readback is cut short is not left pending.
static void gtavi_tk_power_off(gtavi_worker_mem* m) {
  gtavi_tk_let_go(m);
  if (m->tk.throwing && m->tk.result == GTAVI_TK_R_THROWING) {
    gtavi_tk_report(m, GTAVI_TK_R_NONE);
  }
  m->tk.throwing = 0;
  m->tk.req = 0;
  m->tk.was_on = 0;
  m->tk.ped = 0;
  if (&gtavi_menu_telekinesis) {
    gtavi_menu_telekinesis = 0;
  }
}

// The camera position and look direction.
static int gtavi_tk_camera(gtavi_worker_mem* m, float c[3], float d[3]) {
  if (!gtavi_mv_cam_dir(m, d)) {
    return 0;
  }
  GTAVI_CALL0(m, GET_GAMEPLAY_CAM_COORD, GTAVI_PLAIN);
  gtavi_ret_vec3(m, c);
  return c[0] == c[0] && c[1] == c[1] && c[2] == c[2];
}

// The bound entity is still the one grabbed and still eligible: 0 = let go (`*why` says why).
static int gtavi_tk_still(gtavi_worker_mem* m, int32_t* why) {
  gtavi_tk_ctl* const k = &m->tk;
  if (gtavi_entity_addr(m, k->h) != k->ptr ||
      !gtavi_ret_bool(GTAVI_ECALL0(m, DOES_ENTITY_EXIST, k->h, GTAVI_PLAIN)) ||
      GTAVI_ECALL0(m, GET_ENTITY_MODEL, k->h, GTAVI_PLAIN) != k->model ||
      ((const uint8_t*)(uintptr_t)k->ptr)[GTAVI_ENTITY_TYPE_OFFSET] !=
          (k->kind == GTAVI_LA_VEHICLE ? 2u : 4u)) {
    *why = GTAVI_TK_R_LOST;
    return 0;
  }
  if (gtavi_ret_bool(GTAVI_ECALL0(m, IS_ENTITY_A_MISSION_ENTITY, k->h, GTAVI_PLAIN))) {
    *why = GTAVI_TK_R_STORY;
    return 0;
  }
  uint64_t v[2] = {0, 0};
  if (k->kind == GTAVI_LA_VEHICLE && gtavi_player_using(m, v) && gtavi_same_veh(v, k->h)) {
    *why = GTAVI_TK_R_YOURS;
    return 0;
  }
  return 1;
}

static const char* gtavi_tk_fail_text(int32_t r) {
  switch (r) {
    case GTAVI_TK_R_STORY:
      return "Telekinesis: part of a story scene";
    case GTAVI_TK_R_YOURS:
      return "Telekinesis: not the vehicle you are using";
    case GTAVI_TK_R_FROZEN:
      return "Telekinesis: it is fixed in place";
    case GTAVI_TK_R_NOT_MOVED:
      return "Telekinesis: it will not move";
    case GTAVI_TK_R_WEAK:
      return "Telekinesis: the throw did not take";
    case GTAVI_TK_R_PERSON:
      return "Telekinesis: people cannot be grabbed yet";
    case GTAVI_TK_R_NOTHING:
      return "Telekinesis: nothing to grab there";
    default:
      return "Telekinesis: it is gone";
  }
}

// L2 pressed: grab what Looked At reads now, if it may be grabbed.
static void gtavi_tk_grab(gtavi_worker_mem* m, uint64_t pptr) {
  gtavi_tk_ctl* const k = &m->tk;
  const int fresh =
      m->la_results && m->la_kind >= 0 && m->tick_count - m->la_submit_tick <= GTAVI_TK_FRESH_TICKS;
  if (fresh && m->la_kind == GTAVI_LA_PERSON) {
    k->refusals++;
    gtavi_tk_fail(m, GTAVI_TK_R_PERSON, gtavi_tk_fail_text(GTAVI_TK_R_PERSON));
    return;
  }
  if (!fresh || !m->la_actionable ||
      (m->la_kind != GTAVI_LA_VEHICLE && m->la_kind != GTAVI_LA_OBJECT)) {
    k->refusals++;
    gtavi_tk_fail(m, GTAVI_TK_R_NOTHING, gtavi_tk_fail_text(GTAVI_TK_R_NOTHING));
    return;
  }
  k->h[0] = m->la.h[0];
  k->h[1] = m->la.h[1];
  k->ptr = m->la.ptr;
  k->model = m->la.model;
  k->kind = m->la_kind;
  int32_t why = 0;
  if (!k->ptr || !gtavi_tk_still(m, &why)) {
    k->refusals++;
    gtavi_tk_fail(m, why ? why : GTAVI_TK_R_LOST, gtavi_tk_fail_text(why));
    return;
  }
  if (gtavi_ret_bool(GTAVI_ECALL0(m, IS_ENTITY_FROZEN, k->h, GTAVI_PLAIN))) {
    k->refusals++;  // a freeze is never ours to lift
    gtavi_tk_fail(m, GTAVI_TK_R_FROZEN, gtavi_tk_fail_text(GTAVI_TK_R_FROZEN));
    return;
  }
  float c[3], d[3];
  if (!gtavi_entity_xyz(m, k->h, k->start) || !gtavi_tk_camera(m, c, d)) {
    k->refusals++;
    gtavi_tk_fail(m, GTAVI_TK_R_LOST, gtavi_tk_fail_text(GTAVI_TK_R_LOST));
    return;
  }
  // The nearest hold distance to where it is now: it floats up where it is, then L3 steps.
  const float r = gtavi_dist3(k->start, c);
  int32_t best = 0;
  for (int32_t i = 1; i < GTAVI_TK_DISTS; ++i) {
    const float a = k_tk_dist[i] - r, b = k_tk_dist[best] - r;
    if (a * a < b * b) {
      best = i;
    }
  }
  k->dist_step = best;
  for (int i = 0; i < 3; ++i) {
    k->at[i] = k->start[i];
  }
  GTAVI_ECALL0(m, ACTIVATE_PHYSICS, k->h, GTAVI_PLAIN);  // the stock wake, once (transient)
  k->ped = pptr;
  k->holding = 1;
  k->moved = 0;
  k->lag = 0;
  k->grabs++;
  gtavi_tk_report(m, GTAVI_TK_R_GRABBING);
}

// One hold frame: a velocity toward the point ahead of the camera, kept clear of you.
static void gtavi_tk_hold(gtavi_worker_mem* m, const uint64_t player[2]) {
  gtavi_tk_ctl* const k = &m->tk;
  float c[3], d[3], p[3], e[3];
  if (!gtavi_tk_camera(m, c, d) || !gtavi_entity_xyz(m, k->h, e) ||
      !gtavi_entity_xyz(m, player, p)) {
    return;  // no reading this frame: nothing written (the entity keeps its speed)
  }
  const float dist =
      k_tk_dist[k->dist_step >= 0 && k->dist_step < GTAVI_TK_DISTS ? k->dist_step : 0];
  float t[3] = {c[0] + d[0] * dist, c[1] + d[1] * dist, c[2] + d[2] * dist};
  // Never on top of you: at least the clearance away horizontally, along the camera's heading.
  const float clear = k->kind == GTAVI_LA_VEHICLE ? GTAVI_TK_VEH_CLEAR_M : GTAVI_TK_OBJ_CLEAR_M;
  const float hx = t[0] - p[0], hy = t[1] - p[1];
  if (hx * hx + hy * hy < clear * clear) {
    const float fl = gtavi_icon_sqrt(d[0] * d[0] + d[1] * d[1]);
    if (fl > 1e-3f) {
      t[0] = p[0] + d[0] / fl * clear;
      t[1] = p[1] + d[1] / fl * clear;
    }
  }
  float v[3] = {(t[0] - e[0]) * GTAVI_TK_GAIN, (t[1] - e[1]) * GTAVI_TK_GAIN,
                (t[2] - e[2]) * GTAVI_TK_GAIN};
  const float sp2 = v[0] * v[0] + v[1] * v[1] + v[2] * v[2];
  if (sp2 > GTAVI_TK_MAX_MPS * GTAVI_TK_MAX_MPS) {
    const float s = GTAVI_TK_MAX_MPS / gtavi_icon_sqrt(sp2);
    v[0] *= s;
    v[1] *= s;
    v[2] *= s;
  }
  if (!(v[0] == v[0] && v[1] == v[1] && v[2] == v[2])) {
    return;
  }
  GTAVI_ECALL2(m, SET_ENTITY_VELOCITY, k->h, GTAVI_PLAIN, vec_xy(v[0], v[1]), vec_xy(v[2], 0.0f));
  k->writes++;
  for (int i = 0; i < 3; ++i) {
    k->at[i] = e[i];
    k->target[i] = t[i];
  }
  if (k->moved) {
    return;
  }
  // The grab's proof: it moved from where it was grabbed. Frames where it sits on its target are
  // not counted against it (nothing was asked of it).
  const float mx = e[0] - k->start[0], my = e[1] - k->start[1], mz = e[2] - k->start[2];
  if (mx * mx + my * my + mz * mz >= GTAVI_TK_MOVE_M * GTAVI_TK_MOVE_M) {
    k->moved = 1;
    k->holds++;
    gtavi_tk_report(m, GTAVI_TK_R_HOLDING);
    return;
  }
  const float ox = t[0] - e[0], oy = t[1] - e[1], oz = t[2] - e[2];
  if (ox * ox + oy * oy + oz * oz > GTAVI_TK_SLACK_M * GTAVI_TK_SLACK_M &&
      ++k->lag >= GTAVI_TK_MOVE_TICKS) {
    gtavi_tk_let_go(m);
    k->not_moved++;
    gtavi_tk_fail(m, GTAVI_TK_R_NOT_MOVED, gtavi_tk_fail_text(GTAVI_TK_R_NOT_MOVED));
  }
}

// R2 while holding: one velocity along the camera, then let go and read the speed back.
static void gtavi_tk_throw(gtavi_worker_mem* m) {
  gtavi_tk_ctl* const k = &m->tk;
  float c[3], d[3];
  if (!gtavi_tk_camera(m, c, d)) {
    return;  // no camera reading: keep holding; the next press tries again
  }
  const int32_t s = k->strength >= 1 && k->strength <= GTAVI_TK_STRENGTHS
                        ? k->strength - 1
                        : GTAVI_TK_STRENGTH_DEFAULT;  // 0: never chosen
  const float mps = k_tk_throw[s];
  GTAVI_ECALL2(m, SET_ENTITY_VELOCITY, k->h, GTAVI_PLAIN, vec_xy(d[0] * mps, d[1] * mps),
               vec_xy(d[2] * mps, 0.0f));
  k->writes++;
  k->throws++;
  k->holding = 0;
  k->throw_mps = mps;
  k->speed = 0.0f;
  k->throwing = GTAVI_TK_THROW_TICKS;
  gtavi_tk_report(m, GTAVI_TK_R_THROWING);
}

// The throw's readback (no write): DONE once the speed reads GTAVI_TK_THROW_SHARE of the sent one.
static void gtavi_tk_throw_verify(gtavi_worker_mem* m) {
  gtavi_tk_ctl* const k = &m->tk;
  if (gtavi_entity_addr(m, k->h) != k->ptr ||
      !gtavi_ret_bool(GTAVI_ECALL0(m, DOES_ENTITY_EXIST, k->h, GTAVI_PLAIN))) {
    k->throwing = 0;
    k->lost++;
    gtavi_tk_report(m, GTAVI_TK_R_LOST);
    return;
  }
  float s[3];
  GTAVI_ECALL1(m, GET_ENTITY_VELOCITY, k->h, GTAVI_PLAIN, 0xffffffffu);  // the stock (-1)
  gtavi_ret_vec3(m, s);
  const float sp2 = s[0] * s[0] + s[1] * s[1] + s[2] * s[2];
  if (sp2 == sp2) {
    k->speed = gtavi_icon_sqrt(sp2);
    if (k->speed >= k->throw_mps * GTAVI_TK_THROW_SHARE) {
      k->throwing = 0;
      k->thrown++;
      gtavi_tk_report(m, GTAVI_TK_R_THROWN);
      return;
    }
  }
  if (--k->throwing <= 0) {
    k->throwing = 0;
    gtavi_tk_fail(m, GTAVI_TK_R_WEAK, gtavi_tk_fail_text(GTAVI_TK_R_WEAK));
  }
}

// The hint outside the menu: what is aimed at or held, and the buttons that act now.
static const char* gtavi_tk_name(gtavi_worker_mem* m, int32_t kind, uint64_t model) {
  if (kind != GTAVI_LA_VEHICLE) {
    return gtavi_tr("object");
  }
  const char* n = gtavi_vehicle_model_name(m, model);
  return n ? n : gtavi_tr("vehicle");
}

static void gtavi_tk_hint(gtavi_worker_mem* m) {
  gtavi_tk_ctl* const k = &m->tk;
  gtavi_writer w;
  gtavi_writer_init(&w, k->title, (int)sizeof(k->title));
  if (k->holding) {
    static const gtavi_overlay_hint k_hold[] = {{GTAVI_GLYPH_RSTICK, "Aim"},
                                                {GTAVI_GLYPH_NONE, "Fire: Throw"},
                                                {GTAVI_GLYPH_NONE, "L3 Distance"},
                                                {GTAVI_GLYPH_NONE, "Let go: Drop"}};
    const gtavi_arg a[2] = {
        gtavi_arg_raw(gtavi_tk_name(m, k->kind, k->model), GTAVI_RAW_DISPLAY_NAME),
        GTAVI_ARG_INT((int32_t)k_tk_dist[k->dist_step]),
    };
    gtavi_put_fmt(&w, k->moved ? "Holding {0} \xc2\xb7 {1} m" : "Grabbing {0} \xc2\xb7 {1} m", a,
                  2);
    gtavi_menu_core_set_overlay(&m->core, k->title, k_hold, 4);
    return;
  }
  static const gtavi_overlay_hint k_ready[] = {{GTAVI_GLYPH_RSTICK, "Aim"},
                                               {GTAVI_GLYPH_NONE, "Hold aim: Grab"},
                                               {GTAVI_GLYPH_CIRCLE, "Exit"}};
  const int aimed = m->la_results && m->la_actionable &&
                    (m->la_kind == GTAVI_LA_VEHICLE || m->la_kind == GTAVI_LA_OBJECT);
  if (aimed) {
    const gtavi_arg a =
        gtavi_arg_raw(gtavi_tk_name(m, m->la_kind, m->la.model), GTAVI_RAW_DISPLAY_NAME);
    gtavi_put_fmt(&w, "Telekinesis: {0}", &a, 1);
  } else {
    gtavi_put_tr(&w, "Telekinesis");
  }
  gtavi_menu_core_set_overlay(&m->core, k->title, k_ready,
                              m->input_withheld   ? 0
                              : m->core.back_held ? 2
                                                  : 3);
}

GTAVI_SHARED int gtavi_tk_capturing(const gtavi_worker_mem* m) {
  return m->tk.capture;
}

GTAVI_SHARED void gtavi_worker_tk(gtavi_worker_mem* m) {
  gtavi_tk_ctl* const k = &m->tk;
  // A lost player or vehicle entry can end capture before the hints are refreshed.
  if (k->capture) {
    gtavi_menu_core_clear_overlay(&m->core);
  }
  k->capture = 0;
  if (m->release_all) {
    // Retirement: let go before anything is written this tick; the row goes off.
    if (k->req || k->holding || k->throwing || k->was_on || k->ped) {
      gtavi_tk_power_off(m);
    }
    k->state = GTAVI_TK_S_OFF;
    return;
  }
  if (!k->req) {
    if (k->holding) {
      gtavi_tk_let_go(m);  // the row went off (Turn Off All included): let go, nothing to put back
      gtavi_tk_report(m, GTAVI_TK_R_LET_GO);
    }
    k->was_on = 0;
    k->ped = 0;
    gtavi_tk_park(m);
    k->state = GTAVI_TK_S_OFF;
    if (k->throwing) {
      gtavi_tk_throw_verify(m);  // a readback only: no write
    }
    return;
  }
  if (!gtavi_tk_bound(m)) {
    gtavi_tk_let_go(m);
    k->state = GTAVI_TK_S_UNAVAILABLE;
    return;
  }
  // Your character: alive, on foot, the one the power was turned on with. Any other character
  // (a switch, Play As) turns it off, held or not: a replacement does not inherit the power.
  const uint64_t pptr = gtavi_player_ped_ptr(m);
  uint64_t player[2] = {0, 0};
  if (k->ped && pptr && pptr != k->ped) {
    gtavi_tk_power_off(m);
    gtavi_tk_fail(m, GTAVI_TK_R_CHANGED, "Telekinesis off: your character changed");
    gtavi_tk_park(m);
    k->state = GTAVI_TK_S_OFF;
    return;
  }
  if (!pptr || !gtavi_player_handle(m, player) ||
      gtavi_ret_bool(GTAVI_ECALL1(m, IS_PED_DEAD_OR_DYING, player, GTAVI_PLAIN, 1))) {
    gtavi_tk_let_go(m);
    gtavi_tk_park(m);
    k->state = GTAVI_TK_S_WAITING;
    return;
  }
  if (!k->was_on) {
    k->was_on = 1;
    k->ped = pptr;   // the character the power belongs to
    k->wait_up = 1;  // An aim button held before activation does not grab.
    gtavi_worker_toast(m, GTAVI_TOAST_SUCCESS, "Telekinesis on: hold aim to grab");
  }
  // No-Clip runs later in the tick. Leave it the first press when flight resumes.
  const int on_foot = !m->nc_applied && gtavi_ped_on_foot(m, player);
  if (m->nc_applied || (on_foot && m->nc_requested && gtavi_nc_bound(m) && gtavi_played_ready(m) &&
                        (!m->nc_held || gtavi_played_is(m, m->nc_ped, m->nc_handle)))) {
    gtavi_tk_let_go(m);
    gtavi_tk_park(m);
    k->state = GTAVI_TK_S_NOCLIP;
    return;
  }
  if (!on_foot) {
    if (k->holding) {
      gtavi_tk_let_go(m);
      gtavi_tk_report(m, GTAVI_TK_R_LET_GO);
    }
    gtavi_tk_park(m);
    k->state = GTAVI_TK_S_IN_VEHICLE;
    return;
  }
  k->capture = 1;
  if (k->throwing) {
    gtavi_tk_throw_verify(m);
  }
  const uint32_t b = gtavi_tk_buttons(m);
  const uint32_t pressed = b & ~k->prev_btn;
  k->prev_btn = b;
  const int chord = (m->mask_toggle && (b & m->mask_toggle) == m->mask_toggle) ||
                    (m->mask_wheel && (b & m->mask_wheel) == m->mask_wheel);
  if (m->core.state.open || m->core.state.wheel || chord) {
    if (k->holding) {
      gtavi_tk_let_go(m);  // the menu takes the buttons: nothing is held under it
      gtavi_tk_report(m, GTAVI_TK_R_LET_GO);
    }
    k->wait_up = 1;
    k->state = GTAVI_TK_S_READY;
    return;
  }
  const uint32_t aim = gtavi_pad_side(m, GTAVI_PAD_L2), fire = gtavi_pad_side(m, GTAVI_PAD_R2);
  if (!(b & aim)) {
    k->wait_up = 0;
  }
  if (!m->input_withheld && !m->core.back_held && (pressed & GTAVI_PAD_CIRCLE)) {
    gtavi_menu_core_claim_back(&m->core);
    const int was = k->holding;
    gtavi_tk_power_off(m);
    k->capture = 0;
    if (was) {
      gtavi_tk_report(m, GTAVI_TK_R_LET_GO);
    }
    gtavi_menu_core_clear_overlay(&m->core);
    k->state = GTAVI_TK_S_OFF;
    return;
  }
  if (k->holding) {
    int32_t why = 0;
    if (!(b & aim)) {
      gtavi_tk_let_go(m);
      gtavi_tk_report(m, GTAVI_TK_R_LET_GO);
    } else if (!gtavi_tk_still(m, &why)) {
      gtavi_tk_let_go(m);  // nothing written to a handle that is no longer that entity
      k->lost += (uint32_t)(why == GTAVI_TK_R_LOST);
      gtavi_tk_fail(m, why, gtavi_tk_fail_text(why));
    } else {
      if (pressed & GTAVI_PAD_L3) {
        k->dist_step = (k->dist_step + 1) % GTAVI_TK_DISTS;
      }
      if (pressed & fire) {
        gtavi_tk_throw(m);
      } else {
        gtavi_tk_hold(m, player);
      }
    }
  } else if ((pressed & aim) && !k->wait_up && !k->throwing) {
    gtavi_tk_grab(m, pptr);
    if (k->holding) {
      gtavi_tk_hold(m, player);  // the first write in the grab's own frame
    }
  }
  if (!k->holding) {
    gtavi_la_ask(m);  // keep Looked At probing while aiming
  }
  k->state = k->holding ? GTAVI_TK_S_HOLDING : GTAVI_TK_S_READY;
  gtavi_tk_hint(m);
}

void gtavi_feature_tk_strength(int row, int32_t value, void* user) {
  (void)row;
  if (user) {
    ((gtavi_worker_mem*)user)->tk.strength =
        1 + (value >= 0 && value < GTAVI_TK_STRENGTHS ? value : GTAVI_TK_STRENGTH_DEFAULT);
  }
}

const char* gtavi_tk_unavailable(void* user) {
  const gtavi_worker_mem* m = (const gtavi_worker_mem*)user;
  return m && !gtavi_tk_bound(m) ? "Not in this build" : 0;
}

const char* gtavi_tk_text(const void* user) {
  const gtavi_worker_mem* m = (const gtavi_worker_mem*)user;
  if (!m || !m->tk.req) {
    return 0;
  }
  switch (m->tk.state) {
    case GTAVI_TK_S_READY:
      return "On. Menu closed: hold the aim button on a car or object. Fire throws it, L3 changes "
             "the distance, Circle stops.";
    case GTAVI_TK_S_HOLDING:
      return "Holding it. Let go of the aim button to drop it, or fire to throw it.";
    case GTAVI_TK_S_IN_VEHICLE:
      return "On. Get out of the vehicle to use it.";
    case GTAVI_TK_S_NOCLIP:
      return "On. Turn No-Clip off to use it: both use the same buttons.";
    case GTAVI_TK_S_WAITING:
      return "Waiting for your character.";
    default:
      return 0;
  }
}

void gtavi_tk_op(const gtavi_menu_item* it, gtavi_op_state* out, void* user) {
  (void)it;
  const gtavi_worker_mem* m = (const gtavi_worker_mem*)user;
  gtavi_op_clear(out);
  if (!m || m->tk.result == GTAVI_TK_R_NONE) {
    return;
  }
  const int32_t r = m->tk.result;
  // Pending only while that grab or throw is still live: a stale result never blocks the row.
  if ((r == GTAVI_TK_R_GRABBING && m->tk.holding) || (r == GTAVI_TK_R_THROWING && m->tk.throwing)) {
    out->status = GTAVI_STATUS_PENDING;
    out->text = r == GTAVI_TK_R_GRABBING ? "Grabbing" : "Throwing";
    return;
  }
  if (!gtavi_recent(m, m->tk.result_tick)) {
    return;
  }
  static const char* const k_text[] = {0,
                                       0,
                                       "Holding",
                                       0,
                                       "Thrown",
                                       "Let go",
                                       "Nothing to grab",
                                       "Not people yet",
                                       "Part of a story scene",
                                       "Fixed in place",
                                       "It will not move",
                                       "It is gone",
                                       "The throw did not take",
                                       "Your vehicle",
                                       "Character changed"};
  out->status = (r == GTAVI_TK_R_HOLDING || r == GTAVI_TK_R_THROWN || r == GTAVI_TK_R_LET_GO)
                    ? GTAVI_STATUS_DONE
                    : GTAVI_STATUS_FAILED;
  out->text = r > 0 && r <= GTAVI_TK_R_CHANGED ? k_text[r] : 0;
}
