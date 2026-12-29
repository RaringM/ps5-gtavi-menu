// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) RaringM
// Calling the game's natives, plain or pinned to the home script (both explained in game.h), the
// choice of that script, and the check before anything is sent to a person.

#include "menu/core/worker_internal.h"
#include "menu/features/studio/studio.h"
#include "menu/features/teleport/teleport.h"

// The home script must stay the same as long as something set under its name has still to be taken
// back. Everything of that kind is listed here.
GTAVI_SHARED int gtavi_home_in_use(const gtavi_worker_mem* m) {
  // people taken over or spawned are released or deleted under the script that owns them
  int actors = 0;
  for (uint32_t i = 0; i < GTAVI_ACTORS_MAX; ++i) {
    actors |= m->actors[i].state != 0;
  }
  return m->stream_state != GTAVI_STREAM_IDLE || m->tp_state != GTAVI_TP_IDLE || m->god_applied ||
         m->ragdoll_applied || m->invis_applied || m->veh_god.applied || m->clock_frozen ||
         m->nc_held || actors || m->anim_dict_held || m->ar_job_kind || m->psp_state != 0 ||
         m->cs_ap_state != GTAVI_CS_AP_IDLE || m->pk_state != 0 || m->fd_held || m->clr.tgt_ptr;
}

GTAVI_SHARED void gtavi_home_finish_release(gtavi_worker_mem* m) {
  if (m->god_home_release_pending && !gtavi_home_in_use(m)) {
    m->god_home_thread = 0;
    m->god_home_id = 0;
    m->god_home_release_pending = 0;
  }
}

// A script thread can be the home until its script has ended. The game accepts the id up to state 7
// (0x00161a70), but takes a script's settings back only once: what is set under a script that is
// ending can stay for good. The game reuses threads, so gtavi_pin_home also compares the script id
// with the one the home had when it was chosen.
GTAVI_SHARED int gtavi_thread_alive(uint64_t t) {
  if (!t) {
    return 0;
  }
  const uint8_t* const thread = (const uint8_t*)(uintptr_t)t;
  const uint8_t state = thread[GTAVI_SCRIPT_THREAD_STATE_OFFSET];
  const uint8_t flags = thread[GTAVI_SCRIPT_THREAD_FLAGS_OFFSET];
  return !(flags & GTAVI_SCRIPT_THREAD_FLAG_CLEANED) &&
         (state < GTAVI_SCRIPT_THREAD_STATE_FINISHED ||
          (state == GTAVI_SCRIPT_THREAD_STATE_FINISHED && (flags & GTAVI_SCRIPT_THREAD_FLAG_KEPT)));
}
GTAVI_SHARED uint32_t gtavi_thread_id(uint64_t t) {
  return *(const uint32_t*)(uintptr_t)(t + GTAVI_SCRIPT_THREAD_ID_OFFSET);
}

GTAVI_SHARED int gtavi_pin_home(gtavi_worker_mem* m, uint64_t current) {
  if (gtavi_thread_alive(m->god_home_thread) &&
      gtavi_thread_id(m->god_home_thread) == m->god_home_id) {
    return 1;
  }
  if (!gtavi_thread_alive(current)) {
    return 0;
  }
  m->god_home_thread = current;
  m->god_home_id = gtavi_thread_id(current);
  m->god_rehomes++;
  return 1;
}

// Whether a pinned setting can be sent now. Without a script to set it under, or under one that is
// ending, it could not be taken back.
GTAVI_SHARED int gtavi_home_ready(gtavi_worker_mem* m) {
  const uint64_t* const holder = gtavi_script_holder(m);
  return holder && gtavi_pin_home(m, holder[1]);
}

static void gtavi_call_owner_pinned(gtavi_worker_mem* m, uint64_t fn, void* ctx) {
  uint64_t* const holder = gtavi_script_holder(m);
  if (!holder) {
    gtavi_game_call(fn, ctx);
    return;
  }
  const uint64_t cur = holder[1];
  m->god_owner_seen = cur;
  if (!gtavi_pin_home(m, cur)) {
    gtavi_game_call(fn, ctx);
    return;
  }
  holder[1] = m->god_home_thread;
  m->god_owner_pins++;
  gtavi_game_call(fn, ctx);
  holder[1] = cur;
}

// 1 = do not call: the person this operation is about (ped_guard) has become the player, or cannot
// be told apart from them. Asked before every native of the operation. Once refused it stays
// refused, so nothing after the change reaches them.
static GTAVI_OUTLINE int gtavi_guard_refuses(gtavi_worker_mem* m) {
  if (!m->ped_guard.refused) {
    uint64_t* const args = m->world_call.args;
    const uint64_t a0 = args[0], a1 = args[1];  // the check makes a call of its own
    m->ped_guard.on = 0;
    m->ped_guard.refused = !gtavi_ped_is_other(m, m->ped_guard.h, m->ped_guard.ptr);
    m->ped_guard.on = 1;
    args[0] = a0;
    args[1] = a1;
  }
  return m->ped_guard.refused;
}

// Prepares the one shared call context (world_call) for a call whose args are already in it, and
// clears the return cells. 0 = the call is refused, and reads as zero.
static int gtavi_world_scratch(gtavi_worker_mem* m, uint64_t argc) {
  const int refused = m->ped_guard.on && gtavi_guard_refuses(m);
  m->world_call.cells_ptr = (uint64_t)(uintptr_t)&m->world_call.args[0];
  m->world_call.ret_ptr = (uint64_t)(uintptr_t)&m->world_call.ret[0];
  m->world_call.argcount = argc;
  m->world_call.reserved = 0;
  m->world_call.ret[0] = 0;
  m->world_call.ret[1] = 0;
  return !refused;
}

__attribute__((noinline)) GTAVI_SHARED void gtavi_world_call(gtavi_worker_mem* m, uint64_t fn,
                                                             uint64_t argc) {
  if (gtavi_world_scratch(m, argc)) {
    gtavi_game_call(fn, &m->world_call);
  }
}

// As gtavi_world_call, with the home script set as the caller (pinned).
GTAVI_SHARED void gtavi_world_call_pinned(gtavi_worker_mem* m, uint64_t fn, uint64_t argc) {
  if (gtavi_world_scratch(m, argc)) {
    gtavi_call_owner_pinned(m, fn, &m->world_call);
  }
}

// --- Typed native calls: see game.h. ---

// Native `id` with the arguments already in world_call.args.
__attribute__((noinline)) GTAVI_SHARED uint64_t gtavi_invoke(gtavi_worker_mem* m, int id,
                                                             uint64_t argc, int pin) {
  const uint64_t fn = m->nat[id];
  if (!fn) {
    m->world_call.ret[0] = 0;
    m->world_call.ret[1] = 0;
    return 0;
  }
  if (pin) {
    gtavi_world_call_pinned(m, fn, argc);
  } else {
    gtavi_world_call(m, fn, argc);
  }
  return m->world_call.ret[0];
}

// Native `id` on entity e (cells 0-1) plus n further cells a..d.
__attribute__((noinline)) GTAVI_SHARED uint64_t gtavi_ecall(gtavi_worker_mem* m, int id,
                                                            const uint64_t e[2], int pin, int n,
                                                            uint64_t a, uint64_t b, uint64_t c,
                                                            uint64_t d) {
  m->world_call.args[0] = e[0];
  m->world_call.args[1] = e[1];
  m->world_call.args[2] = a;
  m->world_call.args[3] = b;
  m->world_call.args[4] = c;
  m->world_call.args[5] = d;
  return gtavi_invoke(m, id, (uint64_t)(2 + n), pin);
}

// The GTAVI_ECALLn macros: game.h.

__attribute__((noinline)) GTAVI_SHARED int gtavi_may_send(gtavi_worker_mem* m, int s) {
  if (s < 0) {
    return 0;
  }
  if (!m->actors[s].asked) {
    const int other = gtavi_ped_is_other(m, m->actors[s].h, m->actors[s].ptr);
    m->actors[s].asked = other ? GTAVI_ASKED_YES : GTAVI_ASKED_NO;
  }
  return m->actors[s].asked == GTAVI_ASKED_YES;
}

GTAVI_SHARED void gtavi_send_ask_again(gtavi_worker_mem* m) {
  for (uint32_t i = 0; i < GTAVI_ACTORS_MAX; ++i) {
    m->actors[i].asked = 0;
  }
}

__attribute__((noinline)) GTAVI_SHARED int gtavi_send(gtavi_worker_mem* m, int s, int id,
                                                      uint64_t argc, int pin) {
  if (s != GTAVI_SEND_OWN) {
    if (!gtavi_may_send(m, s)) {
      m->ped_guard.refused = 1;  // also ends the operation under way, if there is one
      return 0;
    }
    m->world_call.args[0] = m->actors[s].h[0];  // only now: the question uses these cells
    m->world_call.args[1] = m->actors[s].h[1];
  }
  gtavi_invoke(m, id, argc, pin);
  return 1;
}

__attribute__((noinline)) GTAVI_SHARED int gtavi_send_two(gtavi_worker_mem* m, int s, int id,
                                                          int pin, uint64_t a, uint64_t b) {
  m->world_call.args[2] = a;
  m->world_call.args[3] = b;
  return gtavi_send(m, s, id, 4, pin);
}

// Native `id` with up to two scalar cells (no entity).
GTAVI_SHARED __attribute__((noinline)) uint64_t gtavi_call2(gtavi_worker_mem* m, int id, int pin,
                                                            int n, uint64_t a, uint64_t b) {
  m->world_call.args[0] = a;
  m->world_call.args[1] = b;
  return gtavi_invoke(m, id, (uint64_t)n, pin);
}
// The GTAVI_CALLn macros: game.h.

// The mutex every native wrapper of the game takes (recursive). Neither function does anything
// unless the pair and the mutex are all bound, so a take is never left without its release.
GTAVI_SHARED void gtavi_native_lock(gtavi_worker_mem* m) {
  if (m->native_lock_fn && m->native_unlock_fn && m->native_mutex_addr) {
    gtavi_game_call(m->native_lock_fn, (void*)(uintptr_t)m->native_mutex_addr);
  }
}

GTAVI_SHARED void gtavi_native_unlock(gtavi_worker_mem* m) {
  if (m->native_lock_fn && m->native_unlock_fn && m->native_mutex_addr) {
    gtavi_game_call(m->native_unlock_fn, (void*)(uintptr_t)m->native_mutex_addr);
  }
}

GTAVI_SHARED uint32_t gtavi_pad_side(const gtavi_worker_mem* m, uint32_t button) {
  const int32_t layout =
      m->pad_layout_addr ? *(const volatile int32_t*)(uintptr_t)m->pad_layout_addr : 0;
  if (layout != GTAVI_PAD_LAYOUT_LEFT_HANDED) return button;
  const uint32_t pair = button & (GTAVI_PAD_L2 | GTAVI_PAD_R2) ? GTAVI_PAD_L2 | GTAVI_PAD_R2
                                                               : GTAVI_PAD_L3 | GTAVI_PAD_R3;
  return pair ^ button;
}

GTAVI_SHARED int gtavi_ret_bool(uint64_t r) {
  return (r & 0xff) ? 1 : 0;
}
GTAVI_SHARED int32_t gtavi_ret_i32(uint64_t r) {
  return (int32_t)(uint32_t)r;
}
GTAVI_SHARED void gtavi_ret_vec3(const gtavi_worker_mem* m, float out[3]) {
  out[0] = bits_f32((uint32_t)m->world_call.ret[0]);
  out[1] = bits_f32((uint32_t)(m->world_call.ret[0] >> 32));
  out[2] = bits_f32((uint32_t)m->world_call.ret[1]);
}

GTAVI_SHARED uint64_t* gtavi_script_holder(const gtavi_worker_mem* m) {
  if (m->script_holder_override) {
    return (uint64_t*)(uintptr_t)m->script_holder_override;
  }
  if (!m->script_tls_offset) {
    return 0;
  }
  const uint64_t tcb = gtavi_thread_base();
  return *(uint64_t* const*)(uintptr_t)(tcb - m->script_tls_offset);
}
