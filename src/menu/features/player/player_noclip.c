// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) RaringM
// Player > No-Clip: flying through the world. The character is frozen without collision, and each
// frame is moved a step by the sticks.

#include "menu/core/worker_internal.h"
#include "menu/features/player/player.h"

#pragma weak gtavi_menu_noclip

// A preference only: a load never turns No-Clip itself on. Stored at once on a change.
const gtavi_setting_desc gtavi_noclip_settings[] = {
    GTAVI_SETTINGS_NOCLIP,
    {0},
};
void gtavi_feature_noclip_speed(int row, int32_t value, void* user) {
  (void)row;
  if (user && value >= 0 && value < GTAVI_NC_SPEEDS) {
    gtavi_worker_mem* m = (gtavi_worker_mem*)user;
    m->nc_speed = value;
    (void)gtavi_settings_store(m, gtavi_noclip_settings);
  }
}

// No-Clip is for on foot: refused in a vehicle (context sample), and not offered before a sample
// is taken, but never locked while on, so it can always be turned off.
const char* gtavi_need_noclip(void* user) {
  const gtavi_worker_mem* m = (const gtavi_worker_mem*)user;
  if (!m || m->nc_requested) {
    return 0;
  }
  if (!m->cur_veh_known) {
    return "Checking for a vehicle";
  }
  return m->cur_veh[0] || m->cur_veh[1] ? "In a vehicle" : 0;
}

static void gtavi_nc_report(gtavi_worker_mem* m, int32_t r) {
  m->nc_result = r;
  m->nc_result_tick = m->tick_count;
}

// Release No-Clip on the ped it was applied to, only through a handle that still names it:
// collision first, so they cannot drop through the ground, then the freeze, as the home script like
// the writes. While another script holds a freeze the menu set neither, so there is nothing to
// undo.
//
// 0 = still owed. No-Clip is then no longer active (the pad hook gives the player's buttons back),
// and nc_held keeps the hold reported until the restore can be sent.
static int gtavi_nc_release(gtavi_worker_mem* m) {
  m->nc_applied = 0;
  if (m->nc_held) {
    const int ours = !m->nc_frozen_before;
    const int to = ours ? gtavi_owned_release_to(m, m->nc_ped, m->nc_handle, m->nc_seen, 0x0112u, 0)
                        : GTAVI_OWNED_SEND;
    if (m->nc_result != GTAVI_NC_R_UNRESOLVED) {
      gtavi_menu_core_clear_overlay(&m->core);  // the controls hint goes with it, at once
    }
    m->nc_hold = 0;
    if (to == GTAVI_OWNED_OWED) {
      if (m->nc_result != GTAVI_NC_R_UNRESOLVED) {
        gtavi_nc_report(m, GTAVI_NC_R_UNRESOLVED);
      }
      return 0;
    }
    if (to == GTAVI_OWNED_SEND) {
      if (!m->nc_coll_disabled_before) {
        GTAVI_ECALL3(m, SET_ENTITY_COLLISION, m->nc_handle, GTAVI_PINNED, 1, 0, 0);
        m->nc_calls++;
      }
      if (ours) {
        GTAVI_ECALL1(m, FREEZE_ENTITY_POSITION, m->nc_handle, GTAVI_PINNED, 0);
        m->nc_calls++;
      }
      m->nc_releases++;
      gtavi_nc_report(m, GTAVI_NC_R_RELEASED);
    } else {
      gtavi_nc_report(m, GTAVI_NC_R_NONE);
    }
  }
  m->nc_held = 0;
  m->nc_ped = 0;
  m->nc_seen[0] = m->nc_seen[1] = 0;
  m->nc_hold = 0;
  return 1;
}

// One No-Clip step. The left stick flies along the camera's view (looking down and pushing forward
// goes down) and strafes level. R2 climbs and L2 sinks at the same pace; L3 held is faster; the
// step grows while held. With the menu open the stick, the triggers and L3 still fly, but the D-pad
// and Circle belong to the menu. A frame that holds a menu chord never moves.
//
// Base speeds (No-Clip Speed setting), metres per frame at full stick: 0 Slow, 1 Normal, 2 Fast.
static const float k_nc_speed[GTAVI_NC_SPEEDS] = {GTAVI_NC_SPEED_SLOW, GTAVI_NC_SPEED_NORMAL,
                                                  GTAVI_NC_SPEED_FAST};
static const char* const k_nc_title[GTAVI_NC_SPEEDS] = {
    "No-Clip \xc2\xb7 Slow", "No-Clip \xc2\xb7 Normal", "No-Clip \xc2\xb7 Fast"};

// One stick axis (0..255, centre 0x80) to -1..1 with a dead zone; 0 at rest.
static float gtavi_nc_axis(uint32_t v) {
  const int32_t d = (int32_t)(v & 0xffu) - 0x80;
  if (d > -GTAVI_NC_DEADZONE && d < GTAVI_NC_DEADZONE) {
    return 0.0f;
  }
  const float r = (float)(d > 0 ? d - GTAVI_NC_DEADZONE : d + GTAVI_NC_DEADZONE) /
                  (float)(0x80 - GTAVI_NC_DEADZONE);
  return r > 1.0f ? 1.0f : (r < -1.0f ? -1.0f : r);
}

// A trip or seat command placed the character in this update: let the reads catch up with it before
// flying on, from where it left them.
GTAVI_SHARED void gtavi_nc_teleported(gtavi_worker_mem* m) {
  m->nc_phase = GTAVI_NC_P_START;
  m->nc_open = 0;
  m->nc_trip_tick = m->tick_count;
}

static int gtavi_nc_near(const float a[3], const float b[3], float distance) {
  return gtavi_absf(a[0] - b[0]) <= distance && gtavi_absf(a[1] - b[1]) <= distance &&
         gtavi_absf(a[2] - b[2]) <= distance;
}

// Whether a read during a measurement can be one of the last writes. Their height is not known yet:
// anything the setter can add is allowed for.
static int gtavi_nc_ours(const gtavi_worker_mem* m, const float p[3]) {
  for (int i = 0; i < 3; i++) {
    const float* const at = m->nc_sent[i];
    if (gtavi_absf(p[0] - at[0]) <= GTAVI_NC_NEAR && gtavi_absf(p[1] - at[1]) <= GTAVI_NC_NEAR &&
        gtavi_absf(p[2] - at[2]) <= GTAVI_NC_BIAS_MAX + GTAVI_NC_NEAR) {
      return 1;
    }
  }
  return 0;
}

static void gtavi_nc_copy(float to[3], const float from[3]) {
  to[0] = from[0];
  to[1] = from[1];
  to[2] = from[2];
}

static void gtavi_nc_place(gtavi_worker_mem* m, const uint64_t h[2], const float at[3]) {
  if (!gtavi_ped_on_foot(m, h)) {
    m->nc_frames = 0;  // recheck and release on the next update
    return;
  }
  m->world_call.args[0] = h[0];
  m->world_call.args[1] = h[1];
  m->world_call.args[2] = vec_xy(at[0], at[1]);
  m->world_call.args[3] = vec_xy(at[2] - m->nc_z_bias, 0.0f);
  m->world_call.args[4] = 0;  // the form (..., 0, 1, 1, 0, -1.0f), as Teleport Up sends it
  m->world_call.args[5] = 1;
  m->world_call.args[6] = 1;
  m->world_call.args[7] = 0;
  m->world_call.args[8] = f32_bits(-1.0f);
  gtavi_world_call(m, GTAVI_NAT(m, SET_ENTITY_COORDS), 9);
  m->nc_moves++;
  if (!gtavi_nc_near(at, m->nc_sent[0], GTAVI_NC_SAME)) {  // a repeat takes no older write's place
    gtavi_nc_copy(m->nc_sent[2], m->nc_sent[1]);
    gtavi_nc_copy(m->nc_sent[1], m->nc_sent[0]);
  }
  gtavi_nc_copy(m->nc_sent[0], at);
  m->nc_sent_tick = m->tick_count;
  m->nc_open = 1;
}

// The setter places a ped above the height it is given, and a read can show a write one update
// late. One write a little to the side tells the two apart: the sideways step shows that it
// landed, whatever the height did, and the height it then shows is the setter's own.
static void gtavi_nc_measure(gtavi_worker_mem* m, const uint64_t h[2], const float from[3]) {
  gtavi_nc_copy(m->nc_from, from);
  const float at[3] = {from[0] + GTAVI_NC_NUDGE, from[1], from[2]};
  m->nc_phase = GTAVI_NC_P_MEASURE;
  gtavi_nc_place(m, h, at);
}

// One update of the flight, `step` metres from the target (0 at rest). The character is frozen
// without collision, so between two writes only another teleport moves them: a read near none of
// the last writes is taken as the new position. Nothing is written at rest but what finishes a
// measurement or a last step that did not land.
static void gtavi_nc_fly(gtavi_worker_mem* m, const uint64_t h[2], const float p[3],
                         const float step[3], int moving) {
  const uint32_t since = m->tick_count - m->nc_sent_tick;
  float* const want = m->nc_want;
  // A character who stays put away from the target is one whose writes are refused: the target
  // waits for them. Close to it they may only be flying slower than a read can tell from rest.
  const int still = gtavi_nc_near(p, m->nc_seen_at, GTAVI_NC_SAME);
  const int refused = still && m->nc_open && !gtavi_nc_near(p, want, GTAVI_NC_NEAR);
  m->nc_stuck = refused ? m->nc_stuck + 1 : 0;
  gtavi_nc_copy(m->nc_seen_at, p);
  if (m->nc_phase == GTAVI_NC_P_READY) {
    if (!(still && m->nc_open) && !gtavi_nc_near(p, m->nc_sent[0], GTAVI_NC_NEAR) &&
        !gtavi_nc_near(p, m->nc_sent[1], GTAVI_NC_NEAR) &&
        !gtavi_nc_near(p, m->nc_sent[2], GTAVI_NC_NEAR)) {
      m->nc_phase = GTAVI_NC_P_START;
      moving |= m->nc_open;  // our last write can have covered that move before a read showed it
    } else if (gtavi_nc_near(p, m->nc_sent[0], GTAVI_NC_SAME)) {
      m->nc_open = 0;
    } else if (!m->nc_open) {
      gtavi_nc_copy(want, p);
    }
  }
  if (m->nc_phase == GTAVI_NC_P_MEASURE && !gtavi_nc_ours(m, p)) {
    m->nc_phase = GTAVI_NC_P_START;  // moved just before the measuring write, which covered it
    moving = 1;
  }
  if (m->nc_phase == GTAVI_NC_P_START) {
    const int settled = !m->nc_open;
    m->nc_open = 0;
    if (!moving) {
      return;
    }
    m->nc_tries = 0;
    gtavi_nc_copy(want, p);
    if (settled) {  // no write of an earlier flight can show any more
      gtavi_nc_copy(m->nc_sent[0], p);
      gtavi_nc_copy(m->nc_sent[1], p);
    }
  }
  if (m->nc_stuck <= GTAVI_NC_SETTLE) {
    want[0] += step[0];
    want[1] += step[1];
    want[2] += step[2];
  }
  if (m->nc_phase == GTAVI_NC_P_START) {
    gtavi_nc_measure(m, h, p);
    return;
  }
  if (m->nc_phase == GTAVI_NC_P_MEASURE) {
    const float* const from = m->nc_from;
    const float bias = m->nc_z_bias + (p[2] - from[2]);
    if (gtavi_absf(p[0] - from[0] - GTAVI_NC_NUDGE) <= GTAVI_NC_SAME &&
        gtavi_absf(p[1] - from[1]) <= GTAVI_NC_SAME && bias >= GTAVI_NC_BIAS_MIN &&
        bias <= GTAVI_NC_BIAS_MAX) {
      m->nc_z_bias = bias;
      m->nc_bias_reads++;
      m->nc_phase = GTAVI_NC_P_READY;
      gtavi_nc_copy(m->nc_sent[1], p);
      gtavi_nc_copy(m->nc_sent[0], p);
      gtavi_nc_place(m, h, want);
    } else if (since >= GTAVI_NC_SETTLE) {
      // Refused: the character is still at the start, or where our last write covered another move.
      if (still && (moving || m->nc_tries++ < GTAVI_NC_TRIES)) {
        const float again[3] = {from[0], from[1], from[2]};
        gtavi_nc_measure(m, h, again);
      } else {
        m->nc_phase = GTAVI_NC_P_START;  // moved elsewhere, or refused for good: begin again there
        m->nc_open = 0;
      }
    }
    return;
  }
  if (moving) {
    m->nc_tries = 0;
    gtavi_nc_place(m, h, want);
  } else if (m->nc_open && since >= GTAVI_NC_SETTLE) {
    if (m->nc_tries++ < GTAVI_NC_TRIES) {
      gtavi_nc_place(m, h, want);
    } else {
      m->nc_open = 0;
    }
  }
}

static void gtavi_nc_move(gtavi_worker_mem* m, const uint64_t h[2], uint32_t b, uint32_t pressed) {
  const int chord = (m->mask_toggle && (b & m->mask_toggle) == m->mask_toggle) ||
                    (m->mask_wheel && (b & m->mask_wheel) == m->mask_wheel);
  const int open = m->core.state.open != 0;
  // The dialog can open after input was sampled or close before flight runs.
  const int keyboard = m->input_withheld || m->sk_state != GTAVI_SK_S_IDLE || m->sk_req;
  const int paused = m->input_paused || m->core.state.wheel || chord || keyboard;
  const int can_exit = !open && !m->core.back_held;
  // The list keeps flight controls but owns Circle. The wheel takes all four controls.
  static const gtavi_overlay_hint k_nc_hints[] = {{GTAVI_GLYPH_LSTICK, "Move"},
                                                  {GTAVI_GLYPH_NONE, "R2/L2 Up/down"},
                                                  {GTAVI_GLYPH_NONE, "L3 Faster"},
                                                  {GTAVI_GLYPH_CIRCLE, "Exit"}};
  const int32_t sp = m->nc_speed >= 0 && m->nc_speed < GTAVI_NC_SPEEDS ? m->nc_speed : 1;
  const int count = paused ? 0 : can_exit ? 4 : 3;
  gtavi_menu_core_set_overlay(&m->core, k_nc_title[sp], k_nc_hints, count);
  if (paused) {
    m->nc_hold = 0;
    return;
  }
  if (can_exit && (pressed & GTAVI_PAD_CIRCLE)) {
    gtavi_menu_core_claim_back(&m->core);
    m->nc_requested = 0;
    m->nc_exits++;
    int32_t* const row = &gtavi_menu_noclip;
    if (row) {
      *row = 0;
    }
    return;
  }
  // 0 = nothing published (no analog pad hook): the sticks and triggers count as at rest.
  const uint32_t an = m->pad_analog ? m->pad_analog : 0x00008080u;
  float fwd = -gtavi_nc_axis(an >> 8);  // stick up (y < centre) is forward
  const float side = gtavi_nc_axis(an);
  float up = ((float)((an >> 24) & 0xffu) - (float)((an >> 16) & 0xffu)) / 255.0f;  // R2 - L2
  if (up < 0.04f && up > -0.04f) {
    // The trigger buttons as well: climbing does not depend on the analog bytes alone.
    up = (float)((b & GTAVI_PAD_R2) != 0) - (float)((b & GTAVI_PAD_L2) != 0);
  }
  if (!open && (b & m->mask_up)) {
    fwd = 1.0f;  // the D-pad flies too while the menu does not need it
  } else if (!open && (b & m->mask_down)) {
    fwd = -1.0f;
  }
  const int moving = fwd != 0.0f || side != 0.0f || up != 0.0f;
  if (!moving) {
    m->nc_hold = 0;
  }
  if (m->tick_count - m->nc_trip_tick < GTAVI_NC_SETTLE) {
    return;
  }
  if ((!moving && !m->nc_open) || !GTAVI_NAT(m, GET_ENTITY_COORDS) ||
      !GTAVI_NAT(m, SET_ENTITY_COORDS)) {
    return;
  }
  float p[3];
  GTAVI_ECALL1(m, GET_ENTITY_COORDS, h, GTAVI_PLAIN, 0);  // the stock majority, as Teleport Up
  gtavi_ret_vec3(m, p);
  static const float k_nowhere[3] = {0.0f, 0.0f, 0.0f};
  if (!gtavi_nc_near(p, k_nowhere, GTAVI_NC_WORLD)) {  // also no number at all
    return;
  }
  float d[3], step[3] = {0.0f, 0.0f, 0.0f};
  const int fly = moving && gtavi_mv_cam_dir(m, d);
  const float yaw = m->la_rot[1];  // gtavi_mv_cam_dir's reading, radians
  if (fly) {
    // A short ramp from a third of the step, so a tap nudges and a hold travels.
    float ramp = GTAVI_NC_RAMP0 + GTAVI_NC_RAMP_STEP * (float)m->nc_hold;
    ramp = ramp > 1.0f ? 1.0f : ramp;
    m->nc_hold++;
    // L3 held: faster while held (the references' turbo), from any base speed.
    const float by = k_nc_speed[sp] * ramp * ((b & GTAVI_PAD_L3) ? GTAVI_NC_TURBO : 1.0f);
    // Right is the level heading turned by -90.
    step[0] = (d[0] * fwd + gtavi_mv_sin(yaw + 1.57079633f) * side) * by;
    step[1] = (d[1] * fwd + gtavi_mv_sin(yaw) * side) * by;
    step[2] = (d[2] * fwd + up) * by;
  }
  gtavi_nc_fly(m, h, p, step, fly);
  if (!fly) {
    return;
  }
  // Face where you fly: the camera's heading (radians, as the entity heading), sent only when it
  // moved by more than about 3 degrees.
  const float dh = yaw - m->nc_heading;
  if (GTAVI_NAT(m, SET_ENTITY_HEADING) && (dh > 0.05f || dh < -0.05f)) {
    GTAVI_ECALL1(m, SET_ENTITY_HEADING, h, GTAVI_PLAIN, (uint64_t)f32_bits(yaw));
    m->nc_heading = yaw;
    m->nc_turns++;
  }
}

// No-Clip: while requested and on foot, holds the ped frozen with collision off, and sends both
// again every GTAVI_NC_PERIOD frames. In a vehicle it releases and waits until the player is on
// foot. Released on off, a change of CPed* or handle, or release_all; while that release is owed
// nothing is written to anyone. It needs the handle resolver: without it no restore could be
// verified.
GTAVI_SHARED void gtavi_worker_noclip(gtavi_worker_mem* m) {
  // A press or release during a missing character reading must not become a new edge on return.
  const uint32_t buttons = m->core.sampled_buttons;
  const uint32_t pressed = buttons & ~m->nc_prev_btn;
  m->nc_prev_btn = buttons;
  if (m->nc_held) {
    gtavi_owned_note(m, m->nc_ped, m->nc_handle, m->nc_seen);
  }
  if (!gtavi_nc_bound(m)) {
    return;
  }
  const int ready = m->entity_resolver && gtavi_played_ready(m);
  if (m->nc_held && (!m->nc_requested || (ready && !gtavi_played_is(m, m->nc_ped, m->nc_handle))) &&
      !gtavi_nc_release(m)) {
    return;
  }
  if (!m->nc_requested) {
    return;
  }
  if (!ready) {
    if (m->nc_applied) {  // no verified character: no flying and no capture until one returns
      m->nc_applied = 0;
      m->nc_hold = 0;
      gtavi_menu_core_clear_overlay(&m->core);
    }
    return;
  }
  if (m->input_paused) {
    if (m->nc_applied) {
      m->nc_frames = 0;
      gtavi_nc_move(m, m->nc_handle, buttons, pressed);  // the hint only
    }
    return;
  }
  const uint64_t* const h = m->played_identity.observed.h;
  const int check = !m->nc_applied || m->nc_frames % GTAVI_NC_PERIOD == 0;
  if (check && !gtavi_ped_on_foot(m, h)) {
    if (m->nc_held && !gtavi_nc_release(m)) {
      return;
    }
    if (m->nc_result != GTAVI_NC_R_IN_VEHICLE) {
      gtavi_nc_report(m, GTAVI_NC_R_IN_VEHICLE);
    }
    return;
  }
  const int home = gtavi_home_ready(m);
  if (!m->nc_applied && !home) {
    return;  // no script to hold the player with yet, as while a save loads: no flying either
  }
  if (m->nc_held && !m->nc_applied) {
    m->nc_applied = 1;  // the recorded character is played again: its baseline still stands
    m->nc_frames = 0;   // and the hold is asserted again at once
    gtavi_nc_report(m, GTAVI_NC_R_ON);
  }
  if (!m->nc_applied) {
    m->nc_frozen_before = m->nc_coll_disabled_before = 1;
    m->nc_ped = m->played_identity.observed.ped;
    m->nc_handle[0] = h[0];
    m->nc_handle[1] = h[1];
    m->nc_seen[0] = m->nc_seen[1] = 0;
    m->nc_applied = 1;
    m->nc_held = 1;
    m->nc_frames = 0;
    m->nc_hold = 0;
    m->nc_heading = 100.0f;          // no heading yet: the first move faces the camera
    m->nc_phase = GTAVI_NC_P_START;  // the last measured height is only the first guess
    m->nc_open = 0;
    gtavi_nc_report(m, GTAVI_NC_R_ON);
  }
  // Another script's freeze is left alone, and asked every update in case it ends. Collision stays
  // on until the freeze is ours: without both, the player falls through the ground.
  if (home && m->nc_frozen_before) {
    m->nc_frozen_before = gtavi_ret_bool(GTAVI_ECALL0(m, IS_ENTITY_FROZEN, h, GTAVI_PLAIN));
    m->nc_frames = 0;
  }
  if (home && !m->nc_frozen_before && m->nc_frames++ % GTAVI_NC_PERIOD == 0) {
    if (m->nc_coll_disabled_before) {
      m->nc_coll_disabled_before =
          gtavi_ret_bool(GTAVI_ECALL0(m, GET_ENTITY_COLLISION_DISABLED, h, GTAVI_PLAIN));
    }
    GTAVI_ECALL1(m, FREEZE_ENTITY_POSITION, h, GTAVI_PINNED, 1);  // freeze first, then collision
    m->nc_calls++;
    if (!m->nc_coll_disabled_before) {
      GTAVI_ECALL3(m, SET_ENTITY_COLLISION, h, GTAVI_PINNED, 0, 0, 0);
      m->nc_calls++;
    }
  }
  gtavi_nc_move(m, h, buttons, pressed);
}
