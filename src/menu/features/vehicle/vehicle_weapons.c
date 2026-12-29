// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) RaringM
// Vehicle > Vehicle Weapons (PPSA38500 01.002.001). The natives are described in gameplay-params.h
// ("Vehicle Weapons").
//
// The driver can fire with the menu closed and Horn Boost off. A vehicle flagged by
// gtavi_veh_story_owned is excluded. Holding the horn fires from both front corners of the
// vehicle along its nose: one stock FIRE_SINGLE_BULLET per corner, at the weapon's own cadence.
// The shot is the game's own (its weapon info, owner = you, your vehicle ignored, so it never hits
// the car it leaves). Nothing is owned, held or restored: each shot is a one-off request, and no
// call is made in the tick release_all, Turn Off All or the menu is seen. What a shot hits is not
// read back: the row reports shots sent, never hits.

#include "menu/core/worker_internal.h"
#include "menu/features/spawning/spawning.h"
#include "menu/features/vehicle/vehicle.h"
#include "target/target.h"

#pragma weak gtavi_menu_vehicle_weapons

// The presets: a stock weapon spec (an entry of the weapon catalog; stock FIRE_SINGLE_BULLET
// callers pass these spec hashes), the damage the stock callers use most for that class, and the
// frames between volleys.
static const struct {
  const char* name;
  uint32_t spec;
  float damage;
  uint32_t every;
} k_vw_preset[GTAVI_VW_PRESETS] = {
    {"Rifle Rounds", GTAVI_VW_SPEC_RIFLE, 50.0f, 4u},  // weaponspec_autorifle_carbine_default
    {"Shotgun Shells", GTAVI_VW_SPEC_SHOTGUN, 150.0f,
     18u},                                                 // weaponspec_shotgun_pumpaction_default
    {"Sniper Rounds", GTAVI_VW_SPEC_SNIPER, 200.0f, 30u},  // weaponspec_sniper_heavy_default
    {"Rockets", GTAVI_VW_SPEC_ROCKET, 300.0f, 45u},        // weaponspec_launched_rpg_default
};

static int32_t gtavi_vw_step(const gtavi_vw_ctl* k) {
  return k->preset >= 1 && k->preset <= GTAVI_VW_PRESETS ? k->preset - 1 : GTAVI_VW_PRESET_DEFAULT;
}

static int gtavi_vw_bound(const gtavi_worker_mem* m) {
  return m->vw_enabled && GTAVI_NAT(m, FIRE_SINGLE_BULLET) &&
         GTAVI_NAT(m, GET_VEHICLE_PED_IS_USING) && GTAVI_NAT(m, GET_PED_IN_VEHICLE_SEAT) &&
         GTAVI_NAT(m, GET_ENTITY_COORDS) && GTAVI_NAT(m, GET_ENTITY_FORWARD_VECTOR) &&
         GTAVI_NAT(m, IS_PED_DEAD_OR_DYING) && GTAVI_NAT(m, IS_ENTITY_A_MISSION_ENTITY);
}

static void gtavi_vw_state(gtavi_worker_mem* m, int32_t s) {
  m->vw.state = s;
}

static void gtavi_vw_off(gtavi_worker_mem* m) {
  m->vw.req = 0;
  m->vw.was_on = 0;
  if (&gtavi_menu_vehicle_weapons) {
    gtavi_menu_vehicle_weapons = 0;  // the row follows the worker
  }
}

// The parameter block of one FIRE_SINGLE_BULLET (112 bytes, as the handler at linked 0x6c0d8a0
// reads it): start +0x00 and end +0x10 (x, y, z, 0), the weapon +0x20, damage +0x24, speed +0x28
// (0: the weapon's own), owner +0x2c, ignored entity +0x3c, target +0x4c (none), then the flag
// bytes the game's scripts usually set, +0x5c..+0x63.
static void gtavi_vw_block(gtavi_vw_ctl* k, const float s[3], const float e[3], int32_t step,
                           const uint64_t owner[2], const uint64_t veh[2]) {
  volatile uint32_t* w = k->params;
  for (int i = 0; i < GTAVI_VW_PARAM_WORDS; ++i) {
    w[i] = 0;  // volatile: no memset call in the freestanding blob
  }
  w[0] = f32_bits(s[0]);
  w[1] = f32_bits(s[1]);
  w[2] = f32_bits(s[2]);
  w[4] = f32_bits(e[0]);
  w[5] = f32_bits(e[1]);
  w[6] = f32_bits(e[2]);
  w[8] = k_vw_preset[step].spec;
  w[9] = f32_bits(k_vw_preset[step].damage);
  w[11] = (uint32_t)owner[0];
  w[12] = (uint32_t)(owner[0] >> 32);
  w[13] = (uint32_t)owner[1];
  w[14] = (uint32_t)(owner[1] >> 32);
  w[15] = (uint32_t)veh[0];
  w[16] = (uint32_t)(veh[0] >> 32);
  w[17] = (uint32_t)veh[1];
  w[18] = (uint32_t)(veh[1] >> 32);
  w[23] = GTAVI_VW_FLAGS_5C;  // bytes +0x5c..+0x5f
  w[24] = GTAVI_VW_FLAGS_60;  // bytes +0x60..+0x63
}

// One volley: both front corners along the nose. 0 when the vehicle gives no usable position.
static int gtavi_vw_volley(gtavi_worker_mem* m, const uint64_t player[2], const uint64_t veh[2]) {
  gtavi_vw_ctl* const k = &m->vw;
  float p[3], f[3];
  GTAVI_ECALL0(m, GET_ENTITY_COORDS, veh, GTAVI_PLAIN);
  gtavi_ret_vec3(m, p);
  GTAVI_ECALL0(m, GET_ENTITY_FORWARD_VECTOR, veh, GTAVI_PLAIN);
  gtavi_ret_vec3(m, f);
  const float x = p[0], y = p[1], z = p[2], fx = f[0], fy = f[1], fz = f[2];
  const float flat = fx * fx + fy * fy;
  if (!(x == x && y == y && z == z && fx == fx && fy == fy && fz == fz) ||
      (x == 0.0f && y == 0.0f) || flat < 0.25f) {
    return 0;
  }
  const float inv = 1.0f / gtavi_icon_sqrt(flat);
  const float rx = fy * inv, ry = -fx * inv;  // the vehicle's right, level
  const int32_t step = gtavi_vw_step(k);
  for (int side = -1; side <= 1; side += 2) {
    const float s[3] = {x + fx * GTAVI_VW_AHEAD_M + rx * GTAVI_VW_SIDE_M * (float)side,
                        y + fy * GTAVI_VW_AHEAD_M + ry * GTAVI_VW_SIDE_M * (float)side,
                        z + fz * GTAVI_VW_AHEAD_M + GTAVI_VW_UP_M};
    const float e[3] = {s[0] + fx * GTAVI_VW_RANGE_M, s[1] + fy * GTAVI_VW_RANGE_M,
                        s[2] + fz * GTAVI_VW_RANGE_M};
    gtavi_vw_block(k, s, e, step, player, veh);
    GTAVI_CALL1(m, FIRE_SINGLE_BULLET, GTAVI_PLAIN, (uint64_t)(uintptr_t)k->params);
    k->shots++;
  }
  k->volleys++;
  k->last_tick = m->tick_count;
  k->veh[0] = veh[0];
  k->veh[1] = veh[1];
  return 1;
}

static void gtavi_vw_hint(gtavi_worker_mem* m) {
  gtavi_vw_ctl* const k = &m->vw;
  static const gtavi_overlay_hint k_hints[] = {{GTAVI_GLYPH_NONE, "Hold horn: Fire"}};
  gtavi_writer w;
  gtavi_writer_init(&w, k->title, (int)sizeof(k->title));
  gtavi_put(&w, k_vw_preset[gtavi_vw_step(k)].name);
  gtavi_menu_core_set_overlay(&m->core, k->title, k_hints, 1);
}

GTAVI_SHARED void gtavi_worker_vw(gtavi_worker_mem* m) {
  gtavi_vw_ctl* const k = &m->vw;
  if (m->release_all) {
    if (k->req || k->was_on) {
      gtavi_vw_off(m);  // retirement: no shot in this tick, the row goes off
    }
    gtavi_vw_state(m, GTAVI_VW_S_OFF);
    return;
  }
  if (!k->req) {
    k->was_on = 0;
    gtavi_vw_state(m, GTAVI_VW_S_OFF);
    return;
  }
  if (!gtavi_vw_bound(m)) {
    gtavi_vw_state(m, GTAVI_VW_S_UNAVAILABLE);
    return;
  }
  uint64_t player[2] = {0, 0}, veh[2] = {0, 0};
  if (!gtavi_player_handle(m, player) ||
      gtavi_ret_bool(GTAVI_ECALL1(m, IS_PED_DEAD_OR_DYING, player, GTAVI_PLAIN, 1))) {
    gtavi_vw_state(m, GTAVI_VW_S_WAITING);
    return;
  }
  if (!k->was_on) {
    k->was_on = 1;
    k->wait_up = 1;  // a horn already held does not fire
    gtavi_worker_toast(m, GTAVI_TOAST_SUCCESS, "Vehicle Weapons on: drive and hold the horn");
  }
  // The driver's seat of the vehicle you use, this frame.
  int driving = 0;
  if (gtavi_player_using(m, veh) && (veh[0] || veh[1])) {
    uint64_t driver[2];
    gtavi_vehicle_driver(m, veh, driver);
    driving = gtavi_same_veh(driver, player);
  }
  if (!driving) {
    gtavi_vw_state(m, GTAVI_VW_S_NOT_DRIVING);
    return;
  }
  if (gtavi_veh_story_owned(m, veh)) {
    gtavi_vw_state(m, GTAVI_VW_S_STORY);
    return;
  }
  if (m->hb_requested) {
    gtavi_vw_state(m, GTAVI_VW_S_HORN);  // Horn Boost answers the same press: one at a time
    return;
  }
  const uint32_t b =
      (m->buttons && m->sk_state == GTAVI_SK_S_IDLE && !m->sk_req) ? *m->buttons : 0u;
  const int chord = (m->mask_toggle && (b & m->mask_toggle) == m->mask_toggle) ||
                    (m->mask_wheel && (b & m->mask_wheel) == m->mask_wheel);
  if (m->core.state.open || m->core.state.wheel || chord) {
    k->wait_up = 1;  // the menu takes the buttons; on close a held horn waits for a release
    gtavi_vw_state(m, GTAVI_VW_S_READY);
    return;
  }
  const uint32_t horn = b & gtavi_pad_side(m, GTAVI_PAD_L3);
  if (!horn) {
    k->wait_up = 0;
  }
  gtavi_vw_state(m, GTAVI_VW_S_READY);
  gtavi_vw_hint(m);
  if (horn && !k->wait_up && (int32_t)(m->tick_count - k->next_tick) >= 0) {
    if (gtavi_vw_volley(m, player, veh)) {
      k->next_tick = m->tick_count + k_vw_preset[gtavi_vw_step(k)].every;
    } else {
      k->refusals++;
    }
  }
}

void gtavi_feature_vw_preset(int row, int32_t value, void* user) {
  (void)row;
  if (user) {
    ((gtavi_worker_mem*)user)->vw.preset =
        1 + (value >= 0 && value < GTAVI_VW_PRESETS ? value : GTAVI_VW_PRESET_DEFAULT);
  }
}

const char* gtavi_vw_unavailable(void* user) {
  const gtavi_worker_mem* m = (const gtavi_worker_mem*)user;
  return m && gtavi_vw_bound(m) ? 0 : "Not in this build";
}

// The row's description: what the power is waiting for, or what it has sent.
const char* gtavi_vw_text(const void* user) {
  const gtavi_worker_mem* m = (const gtavi_worker_mem*)user;
  if (!m || !m->vw.req) {
    return 0;
  }
  switch (m->vw.state) {
    case GTAVI_VW_S_NOT_DRIVING:
      return "Waiting: get in the driver's seat";
    case GTAVI_VW_S_STORY:
      return "Waiting: this vehicle belongs to a mission";
    case GTAVI_VW_S_HORN:
      return "Waiting: Horn Boost also uses the horn";
    case GTAVI_VW_S_WAITING:
      return "Waiting for your character";
    case GTAVI_VW_S_READY:
      return m->vw.shots ? "Shots sent (what they hit is not read)" : "Ready: hold the horn to fire";
    default:
      return 0;
  }
}
