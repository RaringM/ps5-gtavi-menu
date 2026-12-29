// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) RaringM
#include "hud_hook.h"

// The probe's code is included here, by its only caller, so every build and test that links the
// hook also compiles it, and no list of source files needs to name it. It is empty unless
// GTAVI_WITH_HUD_PROBE is on.
#include "target/ppsa38500-01.002.001/hud_probe.c"

// Filled by the arming loader (and `scene` by the worker).
gtavi_hud_hook_ctx gtavi_hud_hook_ctx_g;
gtavi_hud_presenter gtavi_hud_presenter_g;
gtavi_hud_probe gtavi_hud_probe_g;

typedef void (*gtavi_on_acquire_fn)(uint64_t object);

static uint64_t gtavi_hud_hook_movie_raw(const gtavi_hud_hook_ctx* c, uint64_t hud) {
  const uint64_t holder = hud ? *(const volatile uint64_t*)(uintptr_t)(hud + c->holder_off) : 0;
  return holder ? *(const volatile uint64_t*)(uintptr_t)(holder + c->movie_off) : 0;
}

void* gtavi_hud_hook_movie(const gtavi_hud_hook_ctx* c, uint64_t hud) {
  if (!hud) {
    return 0;
  }
  const uint64_t holder = *(const volatile uint64_t*)(uintptr_t)(hud + c->holder_off);
  if (!holder) {
    return 0;
  }
  const uint64_t movie = *(const volatile uint64_t*)(uintptr_t)(holder + c->movie_off);
  if (!movie) {
    return 0;
  }
  // The movie's root has kind byte 2 at +0x20 and points back to the holder at +0x10.
  if (c->movie_kind_off && *(const volatile uint8_t*)(uintptr_t)(movie + c->movie_kind_off) != 2) {
    return 0;
  }
  if (c->movie_holder_off &&
      *(const volatile uint64_t*)(uintptr_t)(movie + c->movie_holder_off) != holder) {
    return 0;
  }
  return (void*)(uintptr_t)movie;
}

uint64_t gtavi_hud_thread_tag(void) {
  return gtavi_thread_base();
}

static void note_thread(gtavi_hud_hook_ctx* c) {
  const uint64_t tag = gtavi_hud_thread_tag();
  for (int i = 0; i < GTAVI_HUD_THREADS; ++i) {
    if (c->thread_tag[i] == tag) {
      c->thread_calls[i]++;
      return;
    }
    if (!c->thread_tag[i]) {
      c->thread_tag[i] = tag;
      c->thread_calls[i] = 1;
      return;
    }
  }
  c->thread_other++;
}

static void record_call(gtavi_hud_hook_ctx* c, uint64_t object, uint64_t ret, int is_hud,
                        uint32_t frame) {
  const uint32_t n = __atomic_add_fetch(&c->ring_next, 1, __ATOMIC_RELAXED);
  gtavi_hud_call* e = &c->ring[(n - 1) & (GTAVI_HUD_RING - 1)];
  __atomic_store_n(&e->seq, 0, __ATOMIC_RELAXED);  // mark in progress
  e->object = object;
  e->thread = gtavi_hud_thread_tag();
  e->ret = ret;
  e->frame = frame;
  __atomic_store_n(&e->seq, (n << 1) | (is_hud ? 1u : 0u), __ATOMIC_RELEASE);
}

static void observe_hud(gtavi_hud_hook_ctx* c, uint64_t hud, uint32_t frame) {
  // Per-frame count (lock-free; racing threads may undercount by one, telemetry only).
  if (frame != c->hud_frame) {
    c->hud_frame = frame;
    c->hud_in_frame = 1;
  } else {
    const uint32_t k = __atomic_add_fetch(&c->hud_in_frame, 1, __ATOMIC_RELAXED);
    if (k > c->hud_max_per_frame) {
      c->hud_max_per_frame = k;
    }
  }
  if (c->hud_max_per_frame == 0) {
    c->hud_max_per_frame = 1;
  }
  // Movie validity as seen now. Safe to read: the engine is acquiring this very object.
  const uint64_t holder = *(const volatile uint64_t*)(uintptr_t)(hud + c->holder_off);
  const uint64_t movie = holder ? *(const volatile uint64_t*)(uintptr_t)(holder + c->movie_off) : 0;
  c->obs_holder = holder;
  c->obs_movie = movie;
  if (movie && c->movie_kind_off) {
    c->obs_movie_kind = *(const volatile uint8_t*)(uintptr_t)(movie + c->movie_kind_off);
  }
  if (movie && c->movie_holder_off) {
    c->obs_holder_ok =
        *(const volatile uint64_t*)(uintptr_t)(movie + c->movie_holder_off) == holder ? 1u : 0u;
  }
}

#if GTAVI_WITH_HUD_PROBE
// For the probe (presenter == 0, probe set); called under the lock.
static void probe_call(gtavi_hud_hook_ctx* c, gtavi_hud_probe* pb, uint64_t object, uint32_t key,
                       uint32_t id) {
  if ((c->frame_addr || c->timer_ms) && key == c->last_frame_ms && pb->calls && !pb->release) {
    c->same_frame++;
    return;
  }
  c->last_frame_ms = key;
  void* movie = gtavi_hud_hook_movie(c, object);
  if (!movie && gtavi_hud_hook_movie_raw(c, object)) {
    c->bad_movie++;  // keep the element's handles; try again next frame
    return;
  }
  if (!movie) {
    c->no_movie++;
  }
  c->last_movie = (uint64_t)(uintptr_t)movie;
  if (!pb->held) {
    c->movie_id = id;
  } else if (c->movie_id != id) {
    movie = 0;  // even the root's address may have been reused
  }
  gtavi_sf fns;
  gtavi_sf_empty(&fns.tmp);
  fns.fn_create = c->fn_create;
  fns.fn_set = c->fn_set;
  fns.fn_get = c->fn_get;
  fns.fn_invoke = c->fn_invoke;
  fns.fn_find = c->fn_find;
  fns.fn_release = c->fn_release;
  if (gtavi_hud_probe_tick(pb, &fns, movie, key) > 0) {
    c->presented++;
  }
}
#endif

void gtavi_hud_hook(uint64_t object) {
  gtavi_hud_hook_ctx* c = &gtavi_hud_hook_ctx_g;
  if (!c->orig) {
    return;  // never installed without a verified original
  }
  ((gtavi_on_acquire_fn)(uintptr_t)c->orig)(object);  // the game's work first, always
  __atomic_add_fetch(&c->calls, 1, __ATOMIC_RELAXED);
  // Match the acquired object by address. Its lifetime still depends on the engine caller.
  const uint64_t hud = c->hud_at ? *(const volatile uint64_t*)(uintptr_t)c->hud_at : 0;
  const int is_hud = hud && object == hud;
  const uint32_t frame = c->frame_addr ? *(const volatile uint32_t*)(uintptr_t)c->frame_addr : 0u;
  record_call(c, object, (uint64_t)(uintptr_t)__builtin_return_address(0), is_hud, frame);
  if (!is_hud) {
    return;
  }
  __atomic_add_fetch(&c->hud_calls, 1, __ATOMIC_RELAXED);
  observe_hud(c, object, frame);
  if (__atomic_exchange_n(&c->busy, 1, __ATOMIC_ACQUIRE)) {
    __atomic_add_fetch(&c->nested, 1, __ATOMIC_RELAXED);  // another thread (or a nested acquire)
                                                          // holds the lock: concurrency, measured
    return;
  }
  const uint32_t now = c->timer_ms ? *(const volatile uint32_t*)(uintptr_t)c->timer_ms : 0u;
  note_thread(c);
  c->last_call_ms = now;
  gtavi_hud_presenter* p = c->presenter;
  const uint32_t id =
      c->movie_id_off ? *(const volatile uint32_t*)(uintptr_t)(object + c->movie_id_off) : 0u;
  if (!p) {
#if GTAVI_WITH_HUD_PROBE
    // A hook can be installed before the worker starts. Its first publication admits the probe.
    if (c->probe && (c->scene || c->probe->release)) {
      probe_call(c, c->probe, object, c->frame_addr ? frame : now, id);
    }
#endif
    __atomic_store_n(&c->busy, 0, __ATOMIC_RELEASE);
    return;  // only counting, or the probe
  }
  if (id != c->movie_id) {
    p->sf.movie = 0;  // what is held belongs to another movie: no call may use it
    if (p->held) {
      gtavi_hud_present_release(p);
    }
    if (p->held) {  // that movie has not ended yet
      __atomic_store_n(&c->busy, 0, __ATOMIC_RELEASE);
      return;
    }
    c->movie_id = id;
  }
  // At most once per game frame, known by the frame counter when the loader set it, else by the
  // game's timer. Both stand still while the game is paused, so a pause presents once; the worker
  // does not tick then, and the scene cannot change. A release is never put off.
  const uint32_t key = c->frame_addr ? frame : now;
  const int same = (c->frame_addr || c->timer_ms) && key == c->last_frame_ms;
  c->same_key_run = same ? c->same_key_run + 1 : 0;
  if (same && p->stage_w > 0 && !__atomic_load_n(&p->release_request, __ATOMIC_ACQUIRE)) {
    c->same_frame++;
    if (c->pause_hide_calls && c->same_key_run == c->pause_hide_calls && p->built &&
        !p->suspended) {
      // A long run on one frame key: the game is paused. Hide the panel (menu state untouched).
      p->sf.movie = gtavi_hud_hook_movie(c, object);
      gtavi_hud_present_suspend(p, 1);
      c->pause_hides++;
    }
    __atomic_store_n(&c->busy, 0, __ATOMIC_RELEASE);
    return;
  }
  c->last_frame_ms = key;
  if (p->stage_w <= 0) {
    gtavi_hud_present_init(p);
  }
  p->scene = c->scene;
  p->timer_ms = (const volatile uint32_t*)(uintptr_t)(c->ui_ms_addr ? c->ui_ms_addr : c->timer_ms);
  p->sf.fn_create = c->fn_create;
  p->sf.fn_set = c->fn_set;
  p->sf.fn_get = c->fn_get;
  p->sf.fn_invoke = c->fn_invoke;
  p->sf.fn_find = c->fn_find;
  p->sf.fn_release = c->fn_release;
  p->verify_unlink = c->presenter_verify_unlink;
  void* movie = gtavi_hud_hook_movie(c, object);
  if (!movie && gtavi_hud_hook_movie_raw(c, object)) {
    // There is a movie, but it does not look like the HUD's root: do nothing in this call and keep
    // our handles. They may still be live, and dropping them without a release would corrupt the
    // movie's list.
    c->bad_movie++;
    __atomic_store_n(&c->busy, 0, __ATOMIC_RELEASE);
    return;
  }
  c->last_movie = (uint64_t)(uintptr_t)movie;
  if (!movie) {
    // No holder or movie: what we built is dead or about to be. Let the handles go without an
    // engine call (sf.movie = 0), once the engine has emptied them.
    c->no_movie++;
    p->sf.movie = 0;
    if (p->held || p->built) {
      gtavi_hud_present_release(p);
    }
  } else if (__atomic_load_n(&p->release_request, __ATOMIC_ACQUIRE) || c->enabled) {
    // The release handshake runs even when the presenter is disabled.
    if (p->suspended) {
      gtavi_hud_present_suspend(p, 0);  // frames advance again: the pause is over
    }
    const uint64_t t0 = gtavi_tsc();
    if (gtavi_hud_present_tick(p, movie)) {
      c->presented++;
    }
    gtavi_perf_add(&c->present_perf, t0, gtavi_tsc());
  }
  __atomic_store_n(&c->busy, 0, __ATOMIC_RELEASE);
}

int gtavi_hud_publish(gtavi_scene* pub, gtavi_scene* build, const gtavi_menu_state* st,
                      const gtavi_menu_theme* theme, void* user, const gtavi_format_opts* fmt,
                      int release_all) {
  gtavi_hud_hook_ctx* c = &gtavi_hud_hook_ctx_g;
  if (!gtavi_scene_closed_same(pub, st, theme) && gtavi_scene_build(st, theme, user, fmt, build)) {
    gtavi_scene_publish(pub, build);
  }
  c->scene = pub;
  gtavi_hud_presenter* p = c->presenter;
  if (!p) {
#if GTAVI_WITH_HUD_PROBE
    gtavi_hud_probe* pb = c->probe;
    if (!pb) {
      return 0;
    }
    if (release_all) {
      pb->release = 1;
    }
    return pb->held != 0;
#else
    return 0;
#endif
  }
  if (release_all) {
    __atomic_store_n(&p->release_request, 1, __ATOMIC_SEQ_CST);  // paired with build's reservation
  }
  return __atomic_load_n(&p->held, __ATOMIC_SEQ_CST) != 0;
}
