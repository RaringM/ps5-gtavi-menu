// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) RaringM
// World > Atmosphere (waves, water level, puddles, wet roads) and Lightning Strike: the worker's
// side.

#include "menu/core/worker_internal.h"
#include "menu/features/world/world.h"

#pragma weak gtavi_menu_atmo

// --- World > Atmosphere (world.h GTAVI_ATMO_*, GTAVI_BOLT_*) -----------------------------

static const int32_t k_atmo_wave_level[GTAVI_ATMO_WAVE_OPTIONS] = {-1, 0, 3, 6, 9, 12};
static const float k_atmo_water_m[GTAVI_ATMO_WATER_OPTIONS] = {0.0f, -5.0f, -2.0f,
                                                               1.0f, 2.0f,  5.0f};
static const float k_atmo_puddle[GTAVI_ATMO_PUDDLE_OPTIONS] = {-1.0f, 0.0f, 0.6f, 1.0f};
static const float k_atmo_wet[GTAVI_ATMO_WET_OPTIONS] = {-1.0f, 0.2f, 0.6f, 0.9f};
static const int32_t k_atmo_options[GTAVI_ATMO_COUNT] = {
    GTAVI_ATMO_WAVE_OPTIONS, GTAVI_ATMO_WATER_OPTIONS, GTAVI_ATMO_PUDDLE_OPTIONS,
    GTAVI_ATMO_WET_OPTIONS};

static uint64_t gtavi_atmo_addr(const gtavi_worker_mem* m, int32_t c) {
  return c == GTAVI_ATMO_WAVES   ? m->atmo_wave_addr
         : c == GTAVI_ATMO_WATER ? m->atmo_water_addr
         : c == GTAVI_ATMO_WET   ? m->atmo_wet_addr
                                 : m->atmo_puddle_addr;
}

static int gtavi_atmo_bound(const gtavi_worker_mem* m, int32_t c) {
  if (!gtavi_atmo_addr(m, c)) {
    return 0;
  }
  return c == GTAVI_ATMO_WAVES   ? GTAVI_NAT(m, SET_WAVE_OVERRIDE) != 0
         : c == GTAVI_ATMO_WATER ? GTAVI_NAT(m, SET_WATER_LEVEL_OFFSET) != 0
         : c == GTAVI_ATMO_WET
             ? GTAVI_NAT(m, SET_WETNESS_OVERRIDE) && GTAVI_NAT(m, CLEAR_WETNESS_OVERRIDE)
             : GTAVI_NAT(m, SET_PUDDLE_OVERRIDE) && GTAVI_NAT(m, CLEAR_PUDDLE_OVERRIDE);
}

// The global as the game holds it: 1 and *v when an override is set, 0 when none, -1 unreadable.
static int32_t gtavi_atmo_sample(gtavi_worker_mem* m, int32_t c, float* v) {
  gtavi_atmo_ctl* const k = &m->atmo[c];
  const uint64_t a = gtavi_atmo_addr(m, c);
  k->seen_on = -1;
  if (!a) {
    return -1;
  }
  const volatile uint8_t* p = (const volatile uint8_t*)(uintptr_t)a;
  float f;
  int32_t on;
  if (c == GTAVI_ATMO_WAVES) {
    f = *(const volatile float*)(p + 4);
    on = p[0] != 0;
  } else {
    f = *(const volatile float*)p;
    on = c == GTAVI_ATMO_WATER ? f != 0.0f : f >= 0.0f;
  }
  if (f != f) {
    return -1;
  }
  k->seen_on = on;
  k->seen = f;
  *v = f;
  return on;
}

// The setters store the value as sent: only that exact f32 is ours.
static int gtavi_atmo_is(int32_t on, float v, float want) {
  return on == 1 && v == want;
}

// The row shows the value that is the menu's, never one the game refused or took back.
static void gtavi_atmo_show(const gtavi_worker_mem* m, int32_t c) {
  int32_t* const row = gtavi_menu_atmo;
  if (row) {
    row[c] = m->atmo[c].owned ? m->atmo[c].opt : 0;
  }
}

static GTAVI_OUTLINE void gtavi_atmo_report(gtavi_worker_mem* m, int32_t c, int32_t r) {
  m->atmo[c].result = r;
  m->atmo[c].result_tick = m->tick_count ? m->tick_count : 1u;
  gtavi_atmo_show(m, c);
}

static void gtavi_atmo_send(gtavi_worker_mem* m, int32_t c, int32_t opt) {
  if (c == GTAVI_ATMO_WAVES) {
    // The bool is the game's keep flag [0xdc90a11]. With it 0, two places in the game (0x1350951,
    // 0x249aff3) clear the override byte again and our waves are lost at once. With it 1 ours stays
    // until the release, whose -1 clears both the byte and the flag.
    GTAVI_CALL2(m, SET_WAVE_OVERRIDE, GTAVI_PLAIN, (uint64_t)(uint32_t)k_atmo_wave_level[opt],
                opt ? 1u : 0u);
  } else if (c == GTAVI_ATMO_WATER) {
    GTAVI_CALL1(m, SET_WATER_LEVEL_OFFSET, GTAVI_PLAIN, f32_bits(k_atmo_water_m[opt]));
  } else if (c == GTAVI_ATMO_WET) {
    if (opt) {
      GTAVI_CALL1(m, SET_WETNESS_OVERRIDE, GTAVI_PLAIN, f32_bits(k_atmo_wet[opt]));
    } else {
      GTAVI_CALL0(m, CLEAR_WETNESS_OVERRIDE, GTAVI_PLAIN);
    }
  } else if (opt) {
    GTAVI_CALL1(m, SET_PUDDLE_OVERRIDE, GTAVI_PLAIN, f32_bits(k_atmo_puddle[opt]));
  } else {
    GTAVI_CALL0(m, CLEAR_PUDDLE_OVERRIDE, GTAVI_PLAIN);
  }
  m->atmo[c].sends++;
}

static float gtavi_atmo_value(int32_t c, int32_t opt) {
  return c == GTAVI_ATMO_WAVES   ? (float)k_atmo_wave_level[opt]
         : c == GTAVI_ATMO_WATER ? k_atmo_water_m[opt]
         : c == GTAVI_ATMO_WET   ? k_atmo_wet[opt]
                                 : k_atmo_puddle[opt];
}

// Each setter writes its global before it returns, and the worker runs on the game thread. So a
// write of ours reads back on the same tick or never, and any later change is the game's.
//
// The worker reads every control each tick and the row shows that reading, so a change the player
// saw is one the worker saw. One case cannot be told apart: a scene that clears our value and sets
// the same one again between two ticks. It is then released as ours.

// Turn Off All with STOP, or retirement: each owned control gets one release write per walk.
static int gtavi_atmo_walking(const gtavi_worker_mem* m) {
  return m->release_all || gtavi_all_off_selects(m, GTAVI_RELEASE_STOP);
}

static int gtavi_atmo_tried(const gtavi_worker_mem* m, int32_t c) {
  return m->atmo[c].tried && m->atmo_walk == m->release_walk;
}

static void gtavi_atmo_let_go(gtavi_worker_mem* m, int32_t c, int32_t on) {
  m->atmo[c].owned = 0;
  m->atmo[c].restore = on == 0 ? GTAVI_ATMO_RESTORE_OK : GTAVI_ATMO_RESTORE_TAKEN;
  gtavi_atmo_show(m, c);
}

enum { ATMO_REL_UNREADABLE, ATMO_REL_NATURAL, ATMO_REL_TAKEN, ATMO_REL_HELD };

// The release of an owned control: written only while the reading shows ours, and read back.
static int gtavi_atmo_release(gtavi_worker_mem* m, int32_t c) {
  gtavi_atmo_ctl* const k = &m->atmo[c];
  float v = 0.0f;
  int32_t on = gtavi_atmo_sample(m, c, &v);
  if (on < 0) {
    return ATMO_REL_UNREADABLE;  // the debt stays; nothing is written through a missing reading
  }
  if (!gtavi_atmo_is(on, v, k->want)) {
    gtavi_atmo_let_go(m, c, on);
    return on == 0 ? ATMO_REL_NATURAL : ATMO_REL_TAKEN;
  }
  const int walking = gtavi_atmo_walking(m);
  if (walking && gtavi_atmo_tried(m, c)) {
    return ATMO_REL_HELD;
  }
  gtavi_atmo_send(m, c, 0);
  if (walking) {
    k->tried = 1;
  }
  on = gtavi_atmo_sample(m, c, &v);
  if (on == 1 && !gtavi_atmo_is(on, v, k->want)) {
    gtavi_atmo_let_go(m, c, on);
    return ATMO_REL_TAKEN;
  }
  if (on == 0) {
    gtavi_atmo_let_go(m, c, on);
    return ATMO_REL_NATURAL;
  }
  k->restore = GTAVI_ATMO_RESTORE_MISMATCH;
  gtavi_worker_toast(m, GTAVI_TOAST_WARN,
                     c == GTAVI_ATMO_WAVES   ? "Waves: release not confirmed"
                     : c == GTAVI_ATMO_WATER ? "Water level: release not confirmed"
                     : c == GTAVI_ATMO_WET   ? "Wet roads: release not confirmed"
                                             : "Puddles: release not confirmed");
  return ATMO_REL_HELD;
}

// The tick's reading: one that is not ours ends ownership, with no write.
static void gtavi_atmo_watch(gtavi_worker_mem* m, int32_t c) {
  gtavi_atmo_ctl* const k = &m->atmo[c];
  float v = 0.0f;
  const int32_t on = gtavi_atmo_sample(m, c, &v);
  if (!k->owned || on < 0 || gtavi_atmo_is(on, v, k->want)) {
    return;
  }
  const int releasing = k->restore == GTAVI_ATMO_RESTORE_MISMATCH;
  gtavi_atmo_let_go(m, c, on);
  if (!releasing) {
    gtavi_atmo_report(m, c, GTAVI_ATMO_R_TAKEN);
  }
}

static void gtavi_atmo_natural(gtavi_worker_mem* m, int32_t c) {
  float v = 0.0f;
  if (!m->atmo[c].owned) {
    const int32_t on = gtavi_atmo_sample(m, c, &v);
    gtavi_atmo_report(m, c,
                      on < 0    ? GTAVI_ATMO_R_UNAVAILABLE
                      : on == 1 ? GTAVI_ATMO_R_SCENE
                                : GTAVI_ATMO_R_DONE);
    return;
  }
  const int r = gtavi_atmo_release(m, c);
  if (r == ATMO_REL_UNREADABLE) {
    m->atmo_req |= 1u << c;  // still ours: asked again on the next update
    return;
  }
  gtavi_atmo_report(m, c,
                    r == ATMO_REL_NATURAL ? GTAVI_ATMO_R_DONE
                    : r == ATMO_REL_TAKEN ? GTAVI_ATMO_R_SCENE
                                          : GTAVI_ATMO_R_NO_CHANGE);
}

static void gtavi_atmo_press(gtavi_worker_mem* m, int32_t c, int32_t opt) {
  gtavi_atmo_ctl* const k = &m->atmo[c];
  if (!gtavi_atmo_bound(m, c)) {
    gtavi_atmo_report(m, c, GTAVI_ATMO_R_UNAVAILABLE);
    return;
  }
  if (opt == 0) {
    gtavi_atmo_natural(m, c);
    return;
  }
  float v = 0.0f;
  int32_t on = gtavi_atmo_sample(m, c, &v);
  if (on < 0) {
    gtavi_atmo_report(m, c, GTAVI_ATMO_R_UNAVAILABLE);
    return;
  }
  if (on == 1 && (!k->owned || !gtavi_atmo_is(on, v, k->want))) {
    // Set before our first change (a story scene), or changed by the game since ours.
    const int32_t was_ours = k->owned;
    k->owned = 0;
    gtavi_atmo_report(m, c, was_ours ? GTAVI_ATMO_R_TAKEN : GTAVI_ATMO_R_SCENE);
    return;
  }
  const int32_t had = k->owned;
  if (on == 0 && k->owned) {
    gtavi_atmo_let_go(m, c, on);  // cleared: whatever the write does, the old value is gone
  }
  const float want = gtavi_atmo_value(c, opt);
  gtavi_atmo_send(m, c, opt);
  on = gtavi_atmo_sample(m, c, &v);
  if (gtavi_atmo_is(on, v, want)) {
    k->owned = 1;
    k->opt = opt;
    k->want = want;
    k->restore = GTAVI_ATMO_RESTORE_NONE;
    gtavi_atmo_report(m, c, GTAVI_ATMO_R_DONE);
    return;
  }
  // Not taken: nothing new is ours. Ours stays only while it still reads back.
  if (on < 0) {
    gtavi_atmo_report(m, c, GTAVI_ATMO_R_UNAVAILABLE);
  } else if (on == 0 && had) {
    gtavi_atmo_let_go(m, c, on);  // the earlier value read back gone: a change, not "no change"
    gtavi_atmo_report(m, c, GTAVI_ATMO_R_TAKEN);
  } else if (on == 0 || (k->owned && gtavi_atmo_is(on, v, k->want))) {
    gtavi_atmo_report(m, c, GTAVI_ATMO_R_NO_CHANGE);
  } else {
    k->owned = 0;
    gtavi_atmo_report(m, c, GTAVI_ATMO_R_TAKEN);
  }
}

static GTAVI_OUTLINE void gtavi_bolt_report(gtavi_worker_mem* m, int32_t r) {
  m->bolt_result = r;
  m->bolt_result_tick = m->tick_count ? m->tick_count : 1u;
}

static void gtavi_bolt_strike(gtavi_worker_mem* m) {
  uint64_t h[2];
  if (!GTAVI_NAT(m, FORCE_LIGHTNING_AT) || !m->bolt_state_addr ||
      !GTAVI_NAT(m, GET_ENTITY_COORDS) || !GTAVI_NAT(m, GET_ENTITY_FORWARD_VECTOR)) {
    gtavi_bolt_report(m, GTAVI_BOLT_R_UNAVAILABLE);
    return;
  }
  if (*(const volatile int32_t*)(uintptr_t)m->bolt_state_addr == 3) {
    gtavi_bolt_report(m, GTAVI_BOLT_R_BUSY);
    return;
  }
  if (!gtavi_player_handle(m, h)) {
    gtavi_bolt_report(m, GTAVI_BOLT_R_NO_POSITION);
    return;
  }
  float p[3], f[3];
  GTAVI_ECALL0(m, GET_ENTITY_COORDS, h, GTAVI_PLAIN);
  gtavi_ret_vec3(m, p);
  GTAVI_ECALL0(m, GET_ENTITY_FORWARD_VECTOR, h, GTAVI_PLAIN);
  gtavi_ret_vec3(m, f);
  const float x = p[0], y = p[1], z = p[2], fx = f[0], fy = f[1];
  if (!(x == x && y == y && z == z && fx == fx && fy == fy) || (x == 0.0f && y == 0.0f) ||
      fx * fx + fy * fy < 0.25f) {
    gtavi_bolt_report(m, GTAVI_BOLT_R_NO_POSITION);
    return;
  }
  m->bolt_xyz[0] = x + fx * GTAVI_BOLT_METRES;
  m->bolt_xyz[1] = y + fy * GTAVI_BOLT_METRES;
  m->bolt_xyz[2] = z;
  GTAVI_CALL2(m, FORCE_LIGHTNING_AT, GTAVI_PLAIN, vec_xy(m->bolt_xyz[0], m->bolt_xyz[1]),
              vec_xy(m->bolt_xyz[2], 0.0f));
  m->bolt_sends++;
  // The handler writes state 3 synchronously under the native mutex: anything else now means the
  // call never reached it, and a later 0 would prove nothing.
  if (*(const volatile int32_t*)(uintptr_t)m->bolt_state_addr != 3) {
    gtavi_bolt_report(m, GTAVI_BOLT_R_NOT_TAKEN);
    return;
  }
  m->bolt_frames = GTAVI_BOLT_VERIFY_TICKS;
  gtavi_bolt_report(m, GTAVI_BOLT_R_PENDING);
}

GTAVI_SHARED void gtavi_worker_atmo(gtavi_worker_mem* m) {
  if (m->atmo_walk != m->release_walk) {  // a new capture: no control has tried in this walk
    m->atmo_walk = m->release_walk;
    for (int32_t c = 0; c < GTAVI_ATMO_COUNT; ++c) {
      m->atmo[c].tried = 0;
    }
  }
  const int walking = gtavi_atmo_walking(m);
  if (m->release_all) {
    m->atmo_req = 0;
    m->bolt_req = 0;
  }
  for (int32_t c = 0; c < GTAVI_ATMO_COUNT; ++c) {
    gtavi_atmo_ctl* const k = &m->atmo[c];
    if (walking && (m->atmo_req & (1u << c)) && m->atmo_req_opt[c]) {
      m->atmo_req &= ~(1u << c);  // queued before the walk: nothing new is set while it runs
    }
    gtavi_atmo_watch(m, c);
    if (k->owned && walking && !gtavi_atmo_tried(m, c)) {
      gtavi_atmo_release(m, c);
    }
    if (m->atmo_req & (1u << c)) {
      m->atmo_req &= ~(1u << c);
      gtavi_atmo_press(m, c, m->atmo_req_opt[c]);
    }
  }
  if (m->bolt_frames) {
    const int32_t st = *(const volatile int32_t*)(uintptr_t)m->bolt_state_addr;
    if (st != 3 || !--m->bolt_frames) {
      m->bolt_frames = 0;
      gtavi_bolt_report(m, st != 3 ? GTAVI_BOLT_R_DONE : GTAVI_BOLT_R_NOT_SEEN);
    }
  } else if (m->bolt_req) {
    m->bolt_req = 0;
    gtavi_bolt_strike(m);
  }
}

GTAVI_SHARED uint32_t gtavi_atmo_held(const gtavi_worker_mem* m) {
  static const uint32_t bit[GTAVI_ATMO_COUNT] = {GTAVI_HELD2_WAVES, GTAVI_HELD2_WATER,
                                                 GTAVI_HELD2_PUDDLES, GTAVI_HELD2_WET};
  uint32_t held = 0;
  for (int32_t c = 0; c < GTAVI_ATMO_COUNT; ++c) {
    held |= m->atmo[c].owned ? bit[c] : 0u;
  }
  return held;
}

static void gtavi_atmo_request(void* user, int32_t c, int32_t opt) {
  gtavi_worker_mem* m = (gtavi_worker_mem*)user;
  if (m && !m->release_all && opt >= 0 && opt < k_atmo_options[c] &&
      !(opt && gtavi_atmo_walking(m))) {
    m->atmo_req_opt[c] = opt;
    m->atmo_req |= 1u << c;
  }
}

void gtavi_feature_atmo_waves(int row, int32_t value, void* user) {
  (void)row;
  gtavi_atmo_request(user, GTAVI_ATMO_WAVES, value);
}

void gtavi_feature_atmo_water(int row, int32_t value, void* user) {
  (void)row;
  gtavi_atmo_request(user, GTAVI_ATMO_WATER, value);
}

void gtavi_feature_atmo_puddles(int row, int32_t value, void* user) {
  (void)row;
  gtavi_atmo_request(user, GTAVI_ATMO_PUDDLES, value);
}

void gtavi_feature_atmo_wet(int row, int32_t value, void* user) {
  (void)row;
  gtavi_atmo_request(user, GTAVI_ATMO_WET, value);
}

void gtavi_feature_lightning_strike(int row, int32_t value, void* user) {
  (void)row;
  (void)value;
  gtavi_worker_mem* m = (gtavi_worker_mem*)user;
  if (m && !m->release_all) {
    m->bolt_req = 1;
  }
}

int32_t gtavi_atmo_read(const void* user, int32_t c, float* value) {
  const gtavi_worker_mem* m = (const gtavi_worker_mem*)user;
  if (!m || c < 0 || c >= GTAVI_ATMO_COUNT || !gtavi_atmo_bound(m, c)) {
    return -1;
  }
  const gtavi_atmo_ctl* const k = &m->atmo[c];
  if (value && k->seen_on == 1) {
    *value = k->seen;
  }
  return k->seen_on;
}

GTAVI_SHARED int32_t gtavi_atmo_owned(const void* user, int32_t c) {
  return ((const gtavi_worker_mem*)user)->atmo[c].owned != 0;
}

int32_t gtavi_atmo_mine(const void* user, int32_t c, float value) {
  const gtavi_atmo_ctl* const k = &((const gtavi_worker_mem*)user)->atmo[c];
  return k->owned && gtavi_atmo_is(1, value, k->want);
}

GTAVI_SHARED gtavi_release_outcome gtavi_atmo_release_state(const gtavi_worker_mem* m, int32_t c,
                                                            int capture) {
  if (!capture && m->atmo[c].owned && gtavi_atmo_tried(m, c)) {
    return GTAVI_RELEASE_UNCONFIRMED;
  }
  return gtavi_release_state(m->atmo[c].owned, capture);
}

void gtavi_atmo_op(const void* user, int32_t c, gtavi_op_state* out) {
  const gtavi_worker_mem* m = (const gtavi_worker_mem*)user;
  if (!m || !out || c < 0 || c >= GTAVI_ATMO_COUNT) {
    return;
  }
  const gtavi_atmo_ctl* const k = &m->atmo[c];
  if (m->atmo_req & (1u << c)) {
    out->status = GTAVI_STATUS_PENDING;
    out->progress = -1;
    return;
  }
  if (k->owned && k->restore == GTAVI_ATMO_RESTORE_MISMATCH) {
    out->status = GTAVI_STATUS_PARTIAL;
    out->text = "Release not confirmed";
    return;
  }
  if (k->result == GTAVI_ATMO_R_NONE || !gtavi_recent(m, k->result_tick)) {
    return;
  }
  switch (k->result) {
    case GTAVI_ATMO_R_DONE:
      out->status = GTAVI_STATUS_DONE;
      return;
    default:
      out->status = GTAVI_STATUS_FAILED;
      out->text = k->result == GTAVI_ATMO_R_SCENE       ? "Set by the story: left alone"
                  : k->result == GTAVI_ATMO_R_NO_CHANGE ? "No change"
                  : k->result == GTAVI_ATMO_R_TAKEN     ? "The game changed it"
                                                        : "Not in this build";
      return;
  }
}

void gtavi_bolt_op(const gtavi_menu_item* it, gtavi_op_state* out, void* user) {
  (void)it;
  const gtavi_worker_mem* m = (const gtavi_worker_mem*)user;
  if (!m || !out) {
    return;
  }
  if (m->bolt_req || m->bolt_frames) {
    out->status = GTAVI_STATUS_PENDING;
    out->progress = -1;
    return;
  }
  if (m->bolt_result == GTAVI_BOLT_R_NONE || !gtavi_recent(m, m->bolt_result_tick)) {
    return;
  }
  if (m->bolt_result == GTAVI_BOLT_R_DONE) {
    out->status = GTAVI_STATUS_DONE;
    return;
  }
  out->status = GTAVI_STATUS_FAILED;
  out->text = m->bolt_result == GTAVI_BOLT_R_NOT_SEEN      ? "No strike seen"
              : m->bolt_result == GTAVI_BOLT_R_NOT_TAKEN   ? "The game did not take it"
              : m->bolt_result == GTAVI_BOLT_R_BUSY        ? "A strike is already coming"
              : m->bolt_result == GTAVI_BOLT_R_NO_POSITION ? "No position reading"
                                                           : "Not in this build";
}
