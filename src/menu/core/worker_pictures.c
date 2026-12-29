// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) RaringM
// The pictures shown on the menu's cards: which are loaded, and when a texture is requested, drawn
// and released. Also two texture probes for diagnostic builds.

#include "menu/core/worker_internal.h"
#include "menu/features/teleport/teleport.h"
#include "menu/present/hud_hook.h"  // gtavi_hud_hook_ctx_g: the presenter's readings

const uint64_t gtavi_tex_probe_keys[GTAVI_TEX_PROBE_KEYS] = {
    0x3e135f3f74f00dc4ull,  // grid_sml_l_veh_cheetah2
    0xbb19b32e7e3ee2f5ull,  // grid_sml_l_veh_emerus
    0xae8bd287a5d6183dull,  // buffalo
    0xd3bcc902cb930eafull,  // sanchez
    0x4881acd5e4acea93ull,  // blista2 (its Xbox pool texture did not decode)
    0xe6d0bb82025f66e8ull,  // tile_lrg_p_vehicles (category tile)
    0x152f41fc01740ba2ull,  // check mark glyph (textured UI research: positive control)
    0x8b240b99441b91c0ull,  // mm3("gtavi_menu_no_such_texture"): absent from the pool (negative)
};

// Key probe (diagnostic only): the read-only key test, once, plain (no script context needed).
// Both probes are kept out of the tick, which grows by several times their size with them inlined.
GTAVI_SHARED GTAVI_OUTLINE void gtavi_worker_tex_probe(gtavi_worker_mem* m) {
  if (m->tex_state || m->tick_count < GTAVI_TEX_PROBE_TICK) {
    return;
  }
  if (!GTAVI_NAT(m, TEXTURE_KEY_RESOLVES)) {
    m->tex_state = 2;
    return;
  }
  for (uint32_t i = 0; i < GTAVI_TEX_PROBE_KEYS; ++i) {
    m->tex_keys[i] = gtavi_tex_probe_keys[i];
    m->tex_res[i] =
        (uint8_t)GTAVI_CALL1(m, TEXTURE_KEY_RESOLVES, GTAVI_PLAIN, gtavi_tex_probe_keys[i]);
  }
  m->tex_tick = m->tick_count;
  m->tex_state = 1;
}
uint32_t gtavi_tex_token(gtavi_worker_mem* m, uint32_t* fail) {
  return gtavi_vm_type_token(m, GTAVI_TEX_TOKEN_INDEX, fail);
}

static uint8_t gtavi_tex2_keys[0x30] __attribute__((aligned(16)));  // managed u64 array shape

static int gtavi_tex2_ready(gtavi_worker_mem* m) {
  return (uint8_t)GTAVI_CALL1(m, TEXTURE_HANDLE_READY, GTAVI_PLAIN, m->tex2_key) != 0;
}

static void gtavi_tex2_release(gtavi_worker_mem* m) {
  GTAVI_CALL1(m, TEXTURE_RELEASE, GTAVI_PINNED, m->tex2_key);
  m->tex2_release_tick = m->tick_count - m->tex2_tick0;
}

// One textured quad with the held picture (h = key for a one-key request), plain.
static void gtavi_tex2_draw(gtavi_worker_mem* m) {
  uint64_t* a = m->world_call.args;
  a[0] = m->tex2_key;
  a[1] = m->tex2_key;  // the handle of a one-key request is the key
  a[2] = f32_bits(GTAVI_TEX2_DRAW_X);
  a[3] = f32_bits(GTAVI_TEX2_DRAW_Y);
  a[4] = f32_bits(GTAVI_TEX2_DRAW_W);
  a[5] = f32_bits(GTAVI_TEX2_DRAW_H);
  a[6] = f32_bits(0.0f);  // rotation
  a[7] = 255;
  a[8] = 255;
  a[9] = 255;
  a[10] = 255;
  a[11] = f32_bits(0.0f);
  a[12] = f32_bits(0.0f);
  a[13] = f32_bits(1.0f);
  a[14] = f32_bits(1.0f);
  gtavi_world_call(m, GTAVI_NAT(m, TEXTURE_DRAW), 15);
  m->tex2_draws++;
}

// The texture diagnostic: request, poll, hold, release, check. One run per arm.
GTAVI_SHARED GTAVI_OUTLINE void gtavi_worker_tex_request(gtavi_worker_mem* m) {
  switch (m->tex2_state) {
    case GTAVI_TEX2_IDLE: {
      if (m->tick_count < GTAVI_TEX2_TICK || m->release_all) {
        return;
      }
      m->tex2_key = GTAVI_TEX2_KEY;
      if (!GTAVI_NAT(m, TEXTURE_REQUEST) || !GTAVI_NAT(m, TEXTURE_HANDLE_READY) ||
          !GTAVI_NAT(m, TEXTURE_RELEASE) || !GTAVI_NAT(m, TEXTURE_KEY_RESOLVES)) {
        m->tex2_state = GTAVI_TEX2_REFUSED;
        m->tex2_fail = GTAVI_TEX2_F_UNBOUND;
        return;
      }
      m->tex2_ready_before = (uint32_t)gtavi_tex2_ready(m);
      if (m->tex2_ready_before) {
        m->tex2_state = GTAVI_TEX2_REFUSED;  // the tile is already loaded: not the token path
        m->tex2_fail = GTAVI_TEX2_F_ALREADY_READY;
        return;
      }
      uint32_t fail = 0;
      const uint32_t token = gtavi_tex_token(m, &fail);
      if (!token) {
        m->tex2_state = GTAVI_TEX2_REFUSED;
        m->tex2_fail = fail;
        return;
      }
      *(uint64_t*)(gtavi_tex2_keys + 0x08) = 1;  // count
      *(uint64_t*)(gtavi_tex2_keys + 0x10) = 8;  // stride
      *(uint64_t*)(gtavi_tex2_keys + 0x28) = m->tex2_key;
      m->tex2_token = token;
      m->tex2_tick0 = m->tick_count;
      m->world_call.args[0] = (uint64_t)(uintptr_t)gtavi_tex2_keys;
      m->world_call.args[1] = 0;  // no cancellation token (null-checked)
      m->world_call.args[2] = token;
      gtavi_world_call_pinned(m, GTAVI_NAT(m, TEXTURE_REQUEST), 3);
      m->tex2_task = m->world_call.ret[0];
      m->tex2_state = GTAVI_TEX2_WAITING;
      return;
    }
    case GTAVI_TEX2_WAITING:
      if (m->release_all) {
        gtavi_tex2_release(m);
        m->tex2_state = GTAVI_TEX2_DONE;
        return;
      }
      if (gtavi_tex2_ready(m)) {
        m->tex2_ready_tick = m->tick_count - m->tex2_tick0;
        m->tex2_state = GTAVI_TEX2_HOLDING;
      } else if (m->tick_count - m->tex2_tick0 >= GTAVI_TEX2_WAIT_TICKS) {
        gtavi_tex2_release(m);
        m->tex2_state = GTAVI_TEX2_TIMEOUT;
      }
      return;
    case GTAVI_TEX2_HOLDING: {
      // Held frames count from 1 (the frame after the handle tested ready). With drawing: frames
      // 1..GTAVI_TEX2_DRAW_TICKS draw, the next GTAVI_TEX2_UNDRAW_TICKS do not, then the release.
      const uint32_t held = m->tick_count - m->tex2_tick0 - m->tex2_ready_tick;
      const int draw = m->tex2_draw_on && GTAVI_NAT(m, TEXTURE_DRAW);
      const uint32_t release_at =
          draw ? GTAVI_TEX2_DRAW_TICKS + GTAVI_TEX2_UNDRAW_TICKS + 1u : GTAVI_TEX2_HOLD_TICKS;
      if (m->release_all || held >= release_at) {
        gtavi_tex2_release(m);
        m->tex2_state = GTAVI_TEX2_RELEASED;
        return;
      }
      if (draw && held >= 1u && held <= GTAVI_TEX2_DRAW_TICKS) {
        gtavi_tex2_draw(m);
      }
      return;
    }
    case GTAVI_TEX2_RELEASED:
      if (m->tick_count - m->tex2_tick0 >= m->tex2_release_tick + GTAVI_TEX2_AFTER_TICKS) {
        m->tex2_ready_after = (uint32_t)gtavi_tex2_ready(m);
        m->tex2_state = GTAVI_TEX2_DONE;
      }
      return;
    default:
      return;
  }
}

static int gtavi_pv_bound(const gtavi_worker_mem* m) {
  return m->preview_on && GTAVI_NAT(m, TEXTURE_REQUEST) && GTAVI_NAT(m, TEXTURE_HANDLE_READY) &&
         GTAVI_NAT(m, TEXTURE_RELEASE) && GTAVI_NAT(m, TEXTURE_KEY_RESOLVES) &&
         GTAVI_NAT(m, TEXTURE_DRAW);
}

int gtavi_preview_request(void* user, uint64_t key) {
  gtavi_worker_mem* m = (gtavi_worker_mem*)user;
  if (!m || m->release_all) {
    return 0;
  }
  if (key != m->preview_key) {
    m->preview_releases += m->preview_key != 0;  // another key, or 0: the old one goes
    m->preview_key = key;
    m->preview_want_tick = m->tick_count;
  }
  m->preview_seen_tick = m->tick_count;
  return gtavi_pv_bound(m) && key != 0;
}

int32_t gtavi_preview_state(const void* user, uint64_t key) {
  const gtavi_worker_mem* m = (const gtavi_worker_mem*)user;
  if (!m || !gtavi_pv_bound(m)) {
    return GTAVI_PREVIEW_UNAVAILABLE;
  }
  if (!key || key == m->preview_failed) {
    return GTAVI_PREVIEW_FAILED;
  }
  if (key == m->preview_held && m->preview_step == GTAVI_PV_READY) {
    return GTAVI_PREVIEW_READY;
  }
  return key == m->preview_key ? GTAVI_PREVIEW_LOADING : GTAVI_PREVIEW_NONE;
}

static void gtavi_pv_fail(gtavi_worker_mem* m, uint64_t key, uint32_t why) {
  m->preview_failed = key;
  m->preview_why = why;
  m->preview_fails++;
}

static void gtavi_pv_release(gtavi_worker_mem* m) {
  GTAVI_CALL1(m, TEXTURE_RELEASE, GTAVI_PINNED, m->preview_held);
  m->preview_held = 0;
  m->preview_step = GTAVI_PV_IDLE;
  m->preview_releases++;
}

// The presenter's READY frame for `key`, as screen fractions (centre x, y, width, height): 1 when
// it is published for this key now (seqlock read; a frame mid-write is skipped this tick).
static int gtavi_pv_frame(uint64_t key, float out[4]) {
  const gtavi_hud_presenter* p = gtavi_hud_hook_ctx_g.presenter;
  if (!p || p->suspended || p->stage_w <= 0 || p->stage_h <= 0) {
    return 0;
  }
  const gtavi_hud_picture* q = &p->picture;
  const uint32_t s0 = q->seq;
  __atomic_thread_fence(__ATOMIC_ACQUIRE);
  const uint32_t ready = q->ready;
  const uint64_t k = q->key;
  const float x = q->x, y = q->y, w = q->w, h = q->h;
  __atomic_thread_fence(__ATOMIC_ACQUIRE);
  if ((s0 & 1u) || s0 != q->seq || !ready || k != key || !(w > 0) || !(h > 0)) {
    return 0;
  }
  out[0] = (x + w * 0.5f) / p->stage_w;
  out[1] = (y + h * 0.5f) / p->stage_h;
  out[2] = w / p->stage_w;
  out[3] = h / p->stage_h;
  return out[0] > 0 && out[0] < 1 && out[1] > 0 && out[1] < 1;
}

// One textured quad of the held picture (handle = key, plain, white, full UV), in the frame.
static void gtavi_pv_draw(gtavi_worker_mem* m, const float f[4]) {
  uint64_t* a = m->world_call.args;
  a[0] = m->preview_held;
  a[1] = m->preview_held;
  a[2] = f32_bits(f[0]);
  a[3] = f32_bits(f[1]);
  a[4] = f32_bits(f[2]);
  a[5] = f32_bits(f[3]);
  a[6] = f32_bits(0.0f);
  a[7] = a[8] = a[9] = a[10] = 255;
  a[11] = f32_bits(0.0f);
  a[12] = f32_bits(0.0f);
  a[13] = f32_bits(1.0f);
  a[14] = f32_bits(1.0f);
  gtavi_world_call(m, GTAVI_NAT(m, TEXTURE_DRAW), 15);
  m->preview_draws++;
}

static uint8_t gtavi_pv_keys[0x30] __attribute__((aligned(16)));  // managed u64 array shape

// The keep-alive lapse, retirement, and (preview_on) the request / draw / release steps. Once a
// tick.
GTAVI_SHARED void gtavi_worker_preview(gtavi_worker_mem* m) {
  if (m->preview_key &&
      (m->release_all || m->tick_count - m->preview_seen_tick > GTAVI_PREVIEW_KEEPALIVE_TICKS)) {
    m->preview_key = 0;
    m->preview_releases++;
  }
  if (!m->preview_on || (!m->preview_held && !gtavi_pv_bound(m))) {
    return;
  }
  const uint64_t want = m->release_all ? 0 : m->preview_key;
  switch (m->preview_step) {
    case GTAVI_PV_IDLE: {
      if (!want || want == m->preview_failed ||
          m->tick_count - m->preview_want_tick < GTAVI_PREVIEW_SETTLE_TICKS) {
        return;
      }
      if (m->tex2_state == GTAVI_TEX2_WAITING || m->tex2_state == GTAVI_TEX2_HOLDING ||
          m->tex2_state == GTAVI_TEX2_RELEASED) {
        return;  // a diagnostic texture run owns the route: wait
      }
      if (!(uint8_t)GTAVI_CALL1(m, TEXTURE_KEY_RESOLVES, GTAVI_PLAIN, want)) {
        gtavi_pv_fail(m, want, GTAVI_PV_F_KEY);
        return;
      }
      if ((uint8_t)GTAVI_CALL1(m, TEXTURE_HANDLE_READY, GTAVI_PLAIN, want)) {
        m->preview_ready_before++;  // resident without our request: not ours to draw or release
        gtavi_pv_fail(m, want, GTAVI_PV_F_RESIDENT);
        return;
      }
      uint32_t fail = 0;
      const uint32_t token = gtavi_tex_token(m, &fail);
      if (!token) {
        gtavi_pv_fail(m, want, GTAVI_PV_F_TOKEN);
        return;
      }
      *(uint64_t*)(gtavi_pv_keys + 0x08) = 1;  // count
      *(uint64_t*)(gtavi_pv_keys + 0x10) = 8;  // stride
      *(uint64_t*)(gtavi_pv_keys + 0x28) = want;
      m->world_call.args[0] = (uint64_t)(uintptr_t)gtavi_pv_keys;
      m->world_call.args[1] = 0;  // no cancellation token (null-checked)
      m->world_call.args[2] = token;
      gtavi_world_call_pinned(m, GTAVI_NAT(m, TEXTURE_REQUEST), 3);
      m->preview_held = want;
      m->preview_tick0 = m->tick_count;
      m->preview_step = GTAVI_PV_WAITING;
      m->preview_requests++;
      return;
    }
    case GTAVI_PV_WAITING:
      if (want != m->preview_held) {
        gtavi_pv_release(m);  // never drawn: nothing to wait for
      } else if ((uint8_t)GTAVI_CALL1(m, TEXTURE_HANDLE_READY, GTAVI_PLAIN, m->preview_held)) {
        m->preview_step = GTAVI_PV_READY;
        m->preview_undrawn = GTAVI_TEX2_UNDRAW_TICKS + 1u;  // not drawn yet
        m->preview_ready++;
      } else if (m->tick_count - m->preview_tick0 >= GTAVI_TEX2_WAIT_TICKS) {
        const uint64_t k = m->preview_held;
        gtavi_pv_release(m);
        gtavi_pv_fail(m, k, GTAVI_PV_F_TIMEOUT);
      }
      return;
    case GTAVI_PV_READY: {
      float f[4];
      if (want != m->preview_held) {
        m->preview_step = GTAVI_PV_RELEASING;  // stop drawing; released once undrawn long enough
      } else if (gtavi_pv_frame(m->preview_held, f)) {
        gtavi_pv_draw(m, f);
        m->preview_undrawn = 0;
        return;
      } else {
        m->preview_frame_misses++;  // card hidden, another page, menu closed, mid-write
      }
      if (++m->preview_undrawn > GTAVI_TEX2_UNDRAW_TICKS && m->preview_step == GTAVI_PV_RELEASING) {
        gtavi_pv_release(m);
      }
      return;
    }
    case GTAVI_PV_RELEASING:
      if (++m->preview_undrawn > GTAVI_TEX2_UNDRAW_TICKS) {
        gtavi_pv_release(m);
      }
      return;
    default:
      m->preview_step = GTAVI_PV_IDLE;
      return;
  }
}

static const char k_take_unavailable[] = "Stunt timing is not available in this build";

int gtavi_take_arm(void* user) {
  (void)user;
  return 0;  // no qualified wheel-contact reading: refused (the status says why)
}

void gtavi_take_get(void* user, gtavi_take_status* out) {
  (void)user;
  *out = (gtavi_take_status){.state = GTAVI_TAKE_UNAVAILABLE, .reason = k_take_unavailable};
}
