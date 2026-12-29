// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) RaringM
// World: the worker's side of the clock, Time-Lapse, weather, slow motion, traffic density, Crowd
// Panic and fires.

#include "menu/core/worker_internal.h"
#include "menu/features/world/world.h"
#include "menu/present/hud_hook.h"  // gtavi_hud_hook_ctx_g: the presenter's readings

#pragma weak gtavi_menu_hour
#pragma weak gtavi_menu_minute
#pragma weak gtavi_weather_hashes
#pragma weak gtavi_menu_weather

void gtavi_feature_time(int row, int32_t value, void* user) {
  (void)row;
  if (user) {
    gtavi_worker_mem* m = (gtavi_worker_mem*)user;
    m->clock_req = GTAVI_CLOCK_REQ_HOUR;
    m->clock_hour = value;
    m->clock_pending = 1;
  }
}

void gtavi_feature_time_minute(int row, int32_t value, void* user) {
  (void)row;
  if (user) {
    gtavi_worker_mem* m = (gtavi_worker_mem*)user;
    m->clock_req = GTAVI_CLOCK_REQ_MINUTE;
    m->clock_minute = value;
    m->clock_pending = 1;
  }
}

static void gtavi_time_step(void* user, int32_t hours) {
  if (user) {
    gtavi_worker_mem* m = (gtavi_worker_mem*)user;
    m->clock_req = GTAVI_CLOCK_REQ_STEP;
    m->clock_step = hours;
    m->clock_pending = 1;
  }
}
static const uint32_t k_tl_minutes_per_s[GTAVI_TL_RATES] = {0, 10, 30, 60};

void gtavi_feature_timelapse(int row, int32_t value, void* user) {
  (void)row;
  if (user) {
    gtavi_worker_mem* m = (gtavi_worker_mem*)user;
    m->tl_rate = value > 0 && value < GTAVI_TL_RATES ? value : 0;
    m->tl_active = 0;  // reseed from the game clock (a manual change may have happened)
  }
}

void gtavi_feature_time_hour_up(int row, int32_t value, void* user) {
  (void)row;
  (void)value;
  gtavi_time_step(user, 1);
}
void gtavi_feature_time_hour_down(int row, int32_t value, void* user) {
  (void)row;
  (void)value;
  gtavi_time_step(user, -1);
}

// One weather choice at a time. A later choice supersedes the previous row's feedback, not
// the obligation to release a weather we still hold.
static void gtavi_weather_supersede(gtavi_worker_mem* m) {
  m->dl_request = 0;
  m->dl_tick = 0;
  m->weather_pending = 0;
  m->weather_type_request = 0;
  m->weather_natural_request = 0;
  m->weather_natural_result = GTAVI_WEATHER_R_NONE;
  m->weather_natural_tick = 0;
  m->weather_release_forced = 0;
}

void gtavi_feature_weather_natural(int row, int32_t value, void* user) {
  (void)row;
  (void)value;
  gtavi_worker_mem* m = (gtavi_worker_mem*)user;
  if (!gtavi_release_in_progress(m)) {
    gtavi_weather_supersede(m);
    m->weather_natural_request = 1;
  }
}

void gtavi_feature_weather(int row, int32_t value, void* user) {
  (void)row;
  if (!gtavi_release_in_progress(user)) {
    gtavi_worker_mem* m = (gtavi_worker_mem*)user;
    gtavi_weather_supersede(m);
    m->weather_index = value;
    m->weather_pending = 1;
  }
}

// World > Weather Types: a catalog type goes through the stepper's path (same call, same persist
// bookkeeping, same release by Natural, retirement and Turn Off All Features). A request after
// retirement began is dropped.
void gtavi_weather_type_request(gtavi_worker_mem* m, uint32_t hash) {
  if (hash && !gtavi_release_in_progress(m)) {
    gtavi_weather_supersede(m);
    m->weather_type_request = hash;
    m->weather_pending = 1;
  }
}

void gtavi_feature_dry_lightning(int row, int32_t value, void* user) {
  (void)row;
  (void)value;
  gtavi_worker_mem* m = (gtavi_worker_mem*)user;
  if (!gtavi_release_in_progress(m)) {
    gtavi_weather_supersede(m);
    m->dl_request = 1;
  }
}

uint32_t gtavi_weather_held(const gtavi_worker_mem* m) {
  return (m && m->weather_applied) ? m->weather_last_hash : 0u;
}

void gtavi_weather_release_ours(gtavi_worker_mem* m) {
  if (m) {
    gtavi_weather_supersede(m);
    if (m->weather_applied) {
      m->weather_index = 0;
      m->weather_pending = 1;
    }
  }
}

GTAVI_SHARED void gtavi_world_drop_pending(gtavi_worker_mem* m) {
  m->clock_pending = 0;
  m->fire_req = 0;
  m->bolt_req = 0;
  gtavi_weather_release_ours(m);
}

// The game's clock, read part by part (GET_CLOCK_HOURS / GET_CLOCK_MINUTES): -1 when the getter is
// unbound or reads out of range, so the caller falls back to the menu's own value.
static __attribute__((noinline)) int32_t gtavi_clock_read(gtavi_worker_mem* m, int id,
                                                          int32_t limit) {
  if (!m->nat[id]) {
    return -1;
  }
  const int32_t v = (int32_t)(uint32_t)gtavi_invoke(m, id, 0, GTAVI_PLAIN);
  return v >= 0 && v <= limit ? v : -1;
}

// The persist index (-1 = the natural schedule), or -2 when the readback is unbound.
static int32_t gtavi_weather_persist(gtavi_worker_mem* m) {
  if (!m->weather_persist_addr) {
    return -2;
  }
  const int32_t p = *(const volatile int32_t*)(uintptr_t)m->weather_persist_addr;
  m->weather_persist_seen = p;
  return p;
}

static void gtavi_weather_clear(gtavi_worker_mem* m, int forced) {
  gtavi_world_call(m, GTAVI_NAT(m, CLEAR_WEATHER_TYPE_PERSIST), 0);
  m->weather_clear_count++;
  m->weather_release_forced = forced;
  if (m->weather_persist_addr) {
    m->weather_release_result = GTAVI_WEATHER_R_RELEASING;
    m->weather_release_wait = GTAVI_WEATHER_WATCH_FRAMES;  // confirmed by the readback below
    m->weather_sent_index = m->weather_persist_seen;
    m->weather_sent_ms = m->ui_ms ? m->ui_ms : 1u;
  } else {
    m->weather_release_result = GTAVI_WEATHER_R_NONE;  // no readback: sent, not confirmed
    m->weather_applied = 0;
  }
}

// Whether the change our last CLEAR began may still run. An unreadable index ends nothing.
static int gtavi_weather_changing(gtavi_worker_mem* m) {
  if (m->weather_sent_ms) {
    const int32_t p = gtavi_weather_persist(m);
    if ((p >= -1 && p != m->weather_sent_index) ||
        m->ui_ms - m->weather_sent_ms >= GTAVI_WEATHER_RESEND_MS) {
      m->weather_sent_ms = 0;
    }
  }
  return m->weather_sent_ms != 0;
}

static void gtavi_weather_report(gtavi_worker_mem* m, int32_t r) {
  if (r == GTAVI_WEATHER_R_NATURAL || r == GTAVI_WEATHER_R_NOT_OURS ||
      r == GTAVI_WEATHER_R_NOT_HELD) {
    m->weather_applied = 0;
  }
  if (r == GTAVI_WEATHER_R_NATURAL || r == GTAVI_WEATHER_R_NOT_HELD) {
    m->weather_sent_ms = 0;  // read -1, the change is over: the same index later is another weather
  }
  m->weather_release_result = r;
  m->weather_release_wait = 0;
  if (!m->weather_release_forced) {
    return;  // the stepper's own release: the row already shows Natural
  }
  m->weather_release_forced = 0;
  m->weather_natural_result = r;  // the Natural Weather row's outcome
  m->weather_natural_tick = m->tick_count ? m->tick_count : 1u;
  if (r == GTAVI_WEATHER_R_NATURAL) {
    gtavi_menu_core_toast(&m->core, GTAVI_TOAST_SUCCESS, "Back to the game's weather");
  } else if (r == GTAVI_WEATHER_R_NOT_HELD) {
    gtavi_menu_core_toast(&m->core, GTAVI_TOAST_INFO, "No weather was held; nothing changed");
  } else if (r == GTAVI_WEATHER_R_TRANSITION) {
    gtavi_menu_core_toast(&m->core, GTAVI_TOAST_WARN,
                          "Asked for; the sky can take a minute to change");
  }
}

// Service Time of Day / Weather requests: one call per change, after the menu tick.
// The stock choice (discoverables func_010785): base recipe unless the season is summer or autumn.
static void gtavi_dry_lightning_step(gtavi_worker_mem* m) {
  if (!m->dl_request) {
    return;
  }
  m->dl_request = 0;
  if (m->release_all) {
    return;
  }
  m->dl_season = GTAVI_NAT(m, GET_SEASON_HASH)
                     ? (uint32_t)GTAVI_CALL0(m, GET_SEASON_HASH, GTAVI_PLAIN)
                     : 0u;  // unbound: the base recipe, as the stock default
  m->dl_recipe = m->dl_season == GTAVI_SEASON_SUMMER   ? GTAVI_WEATHER_DRY_LIGHTNING_SU
                 : m->dl_season == GTAVI_SEASON_AUTUMN ? GTAVI_WEATHER_DRY_LIGHTNING_AU
                                                       : GTAVI_WEATHER_DRY_LIGHTNING;
  m->weather_type_request = m->dl_recipe;
  m->weather_pending = 1;
  if (!GTAVI_NAT(m, SET_WEATHER_TYPE)) {
    m->dl_recipe = 0;  // an older hold of the same recipe is not this press's receipt
  }
  m->dl_tick = m->tick_count ? m->tick_count : 1u;
}

// Refresh the clock sliders when the menu or the Quick Wheel opens (its slots show the same
// values), when World is entered or a clock row comes into view, and every GTAVI_READINGS_PERIOD
// while one is visible. Leave pending edits and Time-Lapse alone.
static __attribute__((noinline)) void gtavi_clock_refresh(gtavi_worker_mem* m) {
  int view = m->core.state.open ? 1 : m->core.state.wheel ? 8 : 0;
  const uint32_t d = (uint32_t)m->core.state.depth - 1u;
  if (view && d < GTAVI_MENU_MAX_DEPTH) {
    const gtavi_menu_level* const lv = &m->core.state.stack[d];
    const gtavi_menu_page* const pg = lv->page;
    const uint8_t* ptr = 0;
    size_t step = sizeof(uint32_t);
    int32_t n = 0;
    if (pg && pg->id == 0x0200u) {
      view = 3;
      if (pg->items) {
        ptr = (const uint8_t*)&pg->items[0].id;
        step = sizeof(gtavi_menu_item);
        n = pg->item_count;
      }
    } else if (pg && pg->id == 0xf000u) {
      ptr = (const uint8_t*)m->core.favs.ids;
      n = m->core.favs.count;
    }
    int32_t vis = m->core.theme.visible_rows;
    vis = vis < 1 ? 1 : (vis > GTAVI_SCENE_ROWS ? GTAVI_SCENE_ROWS : vis);
    int32_t lo = lv->scroll > 0 ? lv->scroll : 0;
    int32_t hi = lo + vis;
    if (hi > n) {
      hi = n;
    }
    for (; lo < hi; ++lo) {
      const uint32_t id = *(const uint32_t*)(ptr + (size_t)lo * step);
      if (id == 0x0201u || id == 0x0207u) {
        view |= 4;
        break;
      }
    }
  }
  int sync = (view & ~m->world_prev_open) != 0;
  uint8_t frames = 0;
  if (!sync && (view & 4) && !m->clock_pending) {
    frames = (uint8_t)(m->clock_sync_frames + 1u);
    if (frames >= GTAVI_READINGS_PERIOD) {
      frames = 0;
      sync = 1;
    }
  }
  m->clock_sync_frames = frames;
  if (sync && !m->release_all && !m->clock_pending && !m->tl_active) {
    int32_t* const hour_slider = &gtavi_menu_hour;
    int32_t* const minute_slider = &gtavi_menu_minute;
    if (hour_slider) {
      const int32_t h = gtavi_clock_read(m, GTAVI_N_GET_CLOCK_HOURS, 23);
      if (h >= 0) {
        *hour_slider = h;
        m->clock_sync_count++;
      }
    }
    if (minute_slider) {
      const int32_t min = gtavi_clock_read(m, GTAVI_N_GET_CLOCK_MINUTES, 59);
      if (min >= 0) {
        *minute_slider = min;
      }
    }
  }
  m->world_prev_open = view;
}

GTAVI_SHARED void gtavi_worker_world(gtavi_worker_mem* m) {
  gtavi_clock_refresh(m);
  const int open = m->core.state.open ? 1 : 0;
  int32_t* const hour_slider = &gtavi_menu_hour;
  int32_t* const minute_slider = &gtavi_menu_minute;
  const uint32_t* const weather_hashes = gtavi_weather_hashes;

  if (m->clock_pending && GTAVI_NAT(m, SET_CLOCK_TIME)) {
    // The part the request does not set comes from the game now (the clock kept running since the
    // menu opened), else from the menu's slider.
    const int32_t req = m->clock_req;
    int32_t h = m->clock_hour;
    int32_t min = 0;
    if (req != GTAVI_CLOCK_REQ_HOUR && req != GTAVI_CLOCK_REQ_PRESET) {
      h = gtavi_clock_read(m, GTAVI_N_GET_CLOCK_HOURS, 23);
      h = h >= 0 ? h : (hour_slider ? *hour_slider : -1);
    }
    if (req == GTAVI_CLOCK_REQ_MINUTE) {
      min = m->clock_minute;
    } else if (req != GTAVI_CLOCK_REQ_PRESET) {
      min = gtavi_clock_read(m, GTAVI_N_GET_CLOCK_MINUTES, 59);
      min = min >= 0 ? min : (minute_slider ? *minute_slider : 0);
    }
    if (req == GTAVI_CLOCK_REQ_STEP && h >= 0 && h <= 23) {
      h = (h + (m->clock_step % 24) + 24) % 24;  // within the day: SET_CLOCK_TIME keeps the date
    }
    if (h >= 0 && h <= 23 && min >= 0 && min <= 59) {
      m->world_call.args[0] = (uint64_t)(uint32_t)h;
      m->world_call.args[1] = (uint64_t)(uint32_t)min;
      m->world_call.args[2] = 0;  // second
      m->world_call.args[3] = 0;  // fireEvent: stock callers always pass 0
      gtavi_world_call(m, GTAVI_NAT(m, SET_CLOCK_TIME), 4);
      m->clock_set_count++;
      m->clock_last_h = h;
      m->clock_last_m = min;
      if (m->tl_active) {  // Time-Lapse continues from the time just set, never over it
        m->tl_secs = ((uint32_t)h * 3600u + (uint32_t)min * 60u) * 1000u;
      }
      if (hour_slider) {
        *hour_slider = h;  // the rows show what was set
      }
      if (minute_slider) {
        *minute_slider = min;
      }
    }
  }
  m->clock_pending = 0;

  const int was_frozen = m->clock_frozen;
  // Freeze Time: one pinned PAUSE_CLOCK on each edge (stock form {bool, 0}).
  if (m->clock_freeze_requested != m->clock_frozen && GTAVI_NAT(m, PAUSE_CLOCK)) {
    const int on = m->clock_freeze_requested ? 1 : 0;
    GTAVI_CALL2(m, PAUSE_CLOCK, GTAVI_PINNED, (uint64_t)on, 0);
    m->clock_frozen = on;
    m->clock_freeze_count++;
  }

  // Time-Lapse (contract in world.h): real elapsed time from the UI clock, one write a tick.
  {
    const uint32_t now_ms = m->ui_ms;
    const uint32_t dt = m->tl_prev_ms ? now_ms - m->tl_prev_ms : 0u;
    m->tl_prev_ms = now_ms;
    const gtavi_hud_presenter* p = gtavi_hud_hook_ctx_g.presenter;
    const int paused = (p && p->suspended) || (m->perf_prev_tsc && gtavi_tsc() - m->perf_prev_tsc >
                                                                       GTAVI_PAUSE_GAP_CYCLES);
    if (m->tl_rate > 0 && m->tl_rate < GTAVI_TL_RATES && !m->release_all &&
        GTAVI_NAT(m, SET_CLOCK_TIME)) {
      if (paused && !m->clock_frozen) {
        m->tl_active = 0;  // no write, no catch-up: reseed from the game once play resumes
        m->tl_pauses++;
      } else if (!m->clock_frozen) {
        // The clock before this tick's write: what we wrote last tick, unless the game moved it.
        const int32_t h0 = gtavi_clock_read(m, GTAVI_N_GET_CLOCK_HOURS, 23);
        const int32_t m0 = h0 >= 0 ? gtavi_clock_read(m, GTAVI_N_GET_CLOCK_MINUTES, 59) : -1;
        if (was_frozen && m0 < 0) {
          m->tl_active = 0;
        }
        if (m->tl_active && m0 >= 0) {
          const int32_t ours = (int32_t)(m->tl_secs / 60000u);
          int32_t diff = (h0 * 60 + m0) - ours;
          diff = diff < 0 ? -diff : diff;
          diff = diff > 720 ? 1440 - diff : diff;  // across midnight
          if (diff > (was_frozen ? 0 : GTAVI_TL_DRIFT_MIN)) {
            m->tl_active = 0;  // the game moved the clock: follow it
            m->tl_reseeds++;
          }
        }
        if (!m->tl_active) {
          if (h0 >= 0 && m0 >= 0) {
            m->tl_secs = ((uint32_t)h0 * 3600u + (uint32_t)m0 * 60u) * 1000u;
            m->tl_active = 1;
          }
        } else if (!was_frozen) {
          const uint64_t game_ms = (uint64_t)dt * k_tl_minutes_per_s[m->tl_rate] * 60u;
          m->tl_secs = (uint32_t)(((uint64_t)m->tl_secs + game_ms) % (86400ull * 1000ull));
          m->tl_elapsed_ms += dt;
          const uint32_t sec = m->tl_secs / 1000u;
          m->world_call.args[0] = sec / 3600u;
          m->world_call.args[1] = sec / 60u % 60u;
          m->world_call.args[2] = sec % 60u;
          m->world_call.args[3] = 0;  // fireEvent: stock callers always pass 0
          gtavi_world_call(m, GTAVI_NAT(m, SET_CLOCK_TIME), 4);
          m->tl_sets++;
        }
      }
      if ((open || m->core.state.wheel) && m->tl_active) {
        const uint32_t minutes = m->tl_secs / 60000u;
        if (hour_slider) {
          *hour_slider = (int32_t)(minutes / 60u);
        }
        if (minute_slider) {
          *minute_slider = (int32_t)(minutes % 60u);
        }
      }
    } else {
      m->tl_active = 0;
    }
  }

  // A hold of ours, or a clear still watched, that ends in this very update was held at the press.
  const int was_held = m->weather_release_wait || (m->weather_applied && m->weather_our_index >= 0);
  (void)gtavi_weather_changing(m);  // every update, so that an end between two presses is seen
  int sync_weather = m->weather_pending || m->weather_natural_request || m->dl_request;
  if (m->weather_applied && m->weather_our_index >= 0) {
    // If someone else sets the weather, our hold is over, even if the game later returns to our
    // index.
    const int32_t p = gtavi_weather_persist(m);
    if (p >= -1 && p != m->weather_our_index) {
      m->dl_tick = 0;
      gtavi_weather_report(m, p == -1 ? GTAVI_WEATHER_R_NATURAL : GTAVI_WEATHER_R_NOT_OURS);
      sync_weather = 1;
    }
  }
  gtavi_dry_lightning_step(m);  // a request becomes a Weather Types request this tick
  if (m->weather_pending) {
    const int32_t i = m->weather_index;
    // A catalog type (World > Weather Types) wins over the stepper's index for this request.
    const uint32_t type = m->weather_type_request;
    const uint32_t hash = type ? type
                          : (i > 0 && i < GTAVI_WEATHER_OPTION_COUNT && weather_hashes)
                              ? weather_hashes[i]
                              : 0u;
    m->weather_type_request = 0;
    if (hash && GTAVI_NAT(m, SET_WEATHER_TYPE)) {
      m->world_call.args[0] = hash;
      m->world_call.args[1] = 1;  // now
      m->world_call.args[2] = 1;  // persist (the natural schedule then holds off)
      m->world_call.args[3] = 0;  // overtime
      m->world_call.args[4] = 0;  // f32 transition seconds = 0.0f
      m->world_call.args[5] = 0;
      m->world_call.args[6] = 1;  // the common stock pattern (hash,1,1,0,0f,0,1)
      gtavi_world_call(m, GTAVI_NAT(m, SET_WEATHER_TYPE), 7);
      m->weather_applied = 1;
      m->weather_last_hash = hash;
      m->weather_set_count++;
      m->weather_type_count += type != 0;
      m->weather_our_index = gtavi_weather_persist(m);  // now+persist sets it at once
      m->weather_sent_ms = 0;
      m->weather_release_wait = 0;
      m->weather_release_forced = 0;
      m->weather_release_result = GTAVI_WEATHER_R_NONE;
    } else if (!type && i == 0 && m->weather_applied && GTAVI_NAT(m, CLEAR_WEATHER_TYPE_PERSIST) &&
               m->weather_release_result == GTAVI_WEATHER_R_NONE) {
      // While unloading: do not send CLEAR again over a weather that replaced ours, and do not take
      // a sent request for a release. The held bit stays until the weather is seen to have changed.
      const int32_t p = gtavi_weather_persist(m);
      if (p == -2 || (p >= 0 && p == m->weather_our_index)) {
        gtavi_weather_clear(m, 0);
      } else if (p >= -1) {
        gtavi_weather_report(m, p == -1 ? GTAVI_WEATHER_R_NATURAL : GTAVI_WEATHER_R_NOT_OURS);
      }
    }
  }
  m->weather_pending = 0;

  // World > Natural Weather: clear whatever weather is held (ours, a previous session's, or a
  // mission's), then confirm. Unloading never comes here: it releases only our own.
  if (m->weather_natural_request) {
    m->weather_natural_request = 0;
    if (GTAVI_NAT(m, CLEAR_WEATHER_TYPE_PERSIST) && !m->release_all) {
      m->weather_natural_count++;
      const int32_t p = gtavi_weather_persist(m);
      if (p == -1) {
        m->weather_release_forced = 1;
        gtavi_weather_report(m, was_held ? GTAVI_WEATHER_R_NATURAL : GTAVI_WEATHER_R_NOT_HELD);
      } else if (gtavi_weather_changing(m)) {
        m->weather_release_forced = 1;  // a watch still running answers this press as well
        if (!m->weather_release_wait) {
          gtavi_weather_report(m, GTAVI_WEATHER_R_TRANSITION);
        }
      } else {
        gtavi_weather_clear(m, 1);
      }
    } else if (!GTAVI_NAT(m, CLEAR_WEATHER_TYPE_PERSIST)) {
      m->weather_natural_result = -1;  // not in this build
      m->weather_natural_tick = m->tick_count ? m->tick_count : 1u;
    }
  }
  if (m->weather_release_wait) {
    const int32_t p = gtavi_weather_persist(m);
    if (p == -1) {
      gtavi_weather_report(m, GTAVI_WEATHER_R_NATURAL);
      sync_weather = 1;
    } else if (m->weather_applied && p >= 0 && p != m->weather_our_index) {
      gtavi_weather_report(m, GTAVI_WEATHER_R_NOT_OURS);
      sync_weather = 1;
    } else if (--m->weather_release_wait == 0) {
      gtavi_weather_report(m, GTAVI_WEATHER_R_TRANSITION);
    }
  }
  int32_t* const weather_slider = &gtavi_menu_weather;
  if (sync_weather && weather_slider && weather_hashes) {
    *weather_slider = gtavi_weather_option(gtavi_weather_held(m), weather_hashes);
  }
}

void gtavi_weather_natural_op(const gtavi_menu_item* it, gtavi_op_state* out, void* user) {
  (void)it;
  const gtavi_worker_mem* m = (const gtavi_worker_mem*)user;
  gtavi_op_set(out, GTAVI_STATUS_NONE, 0);
  if (!m) {
    return;
  }
  if (m->weather_natural_request) {
    gtavi_op_set(out, GTAVI_STATUS_PENDING, 0);
  } else if (m->weather_release_forced && m->weather_release_wait) {
    gtavi_op_set(out, GTAVI_STATUS_LOADING, "Returning to the natural cycle");
  } else if (m->weather_natural_result && gtavi_recent(m, m->weather_natural_tick)) {
    // Done only when no weather is held any more, or none was: still held, or another weather in
    // its place, is not it, so Cross may try again.
    const int32_t r = m->weather_natural_result;
    gtavi_op_set(
        out,
        r == -1                                                         ? GTAVI_STATUS_FAILED
        : r == GTAVI_WEATHER_R_NATURAL || r == GTAVI_WEATHER_R_NOT_HELD ? GTAVI_STATUS_DONE
                                                                        : GTAVI_STATUS_PARTIAL,
        r == -1                           ? "Not in this build"
        : r == GTAVI_WEATHER_R_NOT_OURS   ? "Another weather took over"
        : r == GTAVI_WEATHER_R_TRANSITION ? "Asked for; the sky can take a minute to change"
        : r == GTAVI_WEATHER_R_NOT_HELD   ? "No weather was held; nothing changed"
                                          : "Back to the game's weather");
  }
}

void gtavi_dry_lightning_op(void* user, gtavi_op_state* out) {
  const gtavi_worker_mem* m = (const gtavi_worker_mem*)user;
  gtavi_op_set(out, GTAVI_STATUS_NONE, 0);
  if (!m) {
    return;
  }
  if (m->dl_request) {
    gtavi_op_set(out, GTAVI_STATUS_PENDING, 0);
  } else if (m->dl_tick && gtavi_recent(m, m->dl_tick)) {
    if (!m->dl_recipe || !m->weather_applied || m->weather_last_hash != m->dl_recipe) {
      gtavi_op_set(out, GTAVI_STATUS_FAILED, "Not applied. Try Dry Lightning again.");
      return;
    }
    gtavi_op_set(out, GTAVI_STATUS_DONE,
                 m->dl_recipe == GTAVI_WEATHER_DRY_LIGHTNING_SU   ? "Summer version"
                 : m->dl_recipe == GTAVI_WEATHER_DRY_LIGHTNING_AU ? "Autumn version"
                                                                  : "Base version");
  }
}

// --- World: Slow Motion and Traffic Density. ---

static const float k_timescale[GTAVI_TIMESCALE_COUNT] = {1.0f, 0.5f, 0.25f, 0.1f};

void gtavi_feature_traffic_density(int row, int32_t value, void* user) {
  (void)row;
  if (user) {
    gtavi_worker_mem* m = (gtavi_worker_mem*)user;
    m->density_pct = value < 0 ? 0 : (value > 100 ? 100 : value);
    m->density_on = m->density_pct < 100;
  }
}

void gtavi_feature_ped_density(int row, int32_t value, void* user) {
  (void)row;
  if (user) {
    gtavi_worker_mem* m = (gtavi_worker_mem*)user;
    m->ped_density_pct = value < 0 ? 0 : (value > 100 ? 100 : value);
    m->ped_density_on = m->ped_density_pct < 100;
  }
}

void gtavi_feature_crowd_panic(int row, int32_t value, void* user) {
  (void)row;
  if (user) {
    ((gtavi_worker_mem*)user)->panic_mode =
        value == GTAVI_PANIC_BYSTANDERS || value == GTAVI_PANIC_EVERYONE ? value : GTAVI_PANIC_OFF;
  }
}

GTAVI_SHARED void gtavi_worker_world_extras(gtavi_worker_mem* m) {
  if (GTAVI_NAT(m, SET_TIME_SCALE)) {
    const int32_t want = m->timescale_requested;
    if (want != m->timescale_applied ||
        (want && m->timescale_frames++ % GTAVI_TIMESCALE_PERIOD == 0)) {
      GTAVI_CALL1(m, SET_TIME_SCALE, GTAVI_PLAIN, f32_bits(k_timescale[want]));
      m->timescale_calls++;
      if (want != m->timescale_applied) {
        m->timescale_frames = 1;
      }
      m->timescale_applied = want;  // 0 after the 1.0 restore
    }
  }
  if (m->density_on && GTAVI_NAT(m, SET_VEHICLE_DENSITY_MULTIPLIER_THIS_FRAME)) {
    GTAVI_CALL1(m, SET_VEHICLE_DENSITY_MULTIPLIER_THIS_FRAME, GTAVI_PLAIN,
                f32_bits((float)m->density_pct / 100.0f));
    m->density_frames++;
  }
  // Pedestrian Density: both stock per-frame multipliers (ambient walkers and scenario peds), as
  // stock scripts send them together; nothing held, so stopping is enough to return to normal.
  if (m->ped_density_on && GTAVI_NAT(m, SET_AMBIENT_PED_DENSITY_MULTIPLIER_THIS_FRAME) &&
      GTAVI_NAT(m, SET_SCENARIO_PED_DENSITY_MULTIPLIER_THIS_FRAME)) {
    const uint64_t f = f32_bits((float)m->ped_density_pct / 100.0f);
    GTAVI_CALL1(m, SET_AMBIENT_PED_DENSITY_MULTIPLIER_THIS_FRAME, GTAVI_PLAIN, f);
    GTAVI_CALL1(m, SET_SCENARIO_PED_DENSITY_MULTIPLIER_THIS_FRAME, GTAVI_PLAIN, f);
    m->ped_density_frames++;
  }
  // Crowd Panic: the flag lasts a frame, so it is sent every frame, and turning it off is to stop
  // sending. Only the crowd panic diagnostic build sends it, because nobody fled under either mode
  // when it was tried; the cause is not known.
  if (m->panic_enabled && m->panic_mode && !m->release_all) {
    const int all = m->panic_mode == GTAVI_PANIC_EVERYONE;
    const uint64_t fn = all ? GTAVI_NAT(m, SET_ALL_RANDOM_PEDS_FLEE_THIS_FRAME)
                            : GTAVI_NAT(m, SET_ALL_NEUTRAL_RANDOM_PEDS_FLEE_THIS_FRAME);
    uint64_t h[2];
    if (fn && gtavi_player_handle(m, h)) {
      if (all) {
        GTAVI_ECALL0(m, SET_ALL_RANDOM_PEDS_FLEE_THIS_FRAME, h, GTAVI_PLAIN);
      } else {
        GTAVI_ECALL0(m, SET_ALL_NEUTRAL_RANDOM_PEDS_FLEE_THIS_FRAME, h, GTAVI_PLAIN);
      }
      m->panic_frames++;
    }
  }
}

const int32_t gtavi_time_preset_hours[GTAVI_TIME_PRESET_COUNT] = {6, 9, 12, 16, 19, 0};

void gtavi_feature_time_preset(int row, int32_t value, void* user) {
  if (value >= 0 && value < GTAVI_TIME_PRESET_COUNT) {
    int32_t* const hour_slider = &gtavi_menu_hour;
    if (hour_slider) {
      *hour_slider = gtavi_time_preset_hours[value];  // keep the Time of Day slider in step
    }
    gtavi_feature_time(row, gtavi_time_preset_hours[value], user);
    if (user) {
      ((gtavi_worker_mem*)user)->clock_req = GTAVI_CLOCK_REQ_PRESET;  // on the hour
    }
  }
}

// --- World > Extinguish Nearby Fires (world.h GTAVI_FIRE_*) -----------------------------

static int gtavi_fire_natives(const gtavi_worker_mem* m) {
  return GTAVI_NAT(m, GET_NUMBER_OF_FIRES_IN_RANGE) && GTAVI_NAT(m, STOP_FIRE_IN_RANGE) &&
         GTAVI_NAT(m, GET_ENTITY_COORDS);
}

static int32_t gtavi_fire_count(gtavi_worker_mem* m, const float p[3]) {
  m->world_call.args[0] = vec_xy(p[0], p[1]);
  m->world_call.args[1] = vec_xy(p[2], 0.0f);
  m->world_call.args[2] = f32_bits(GTAVI_FIRE_RADIUS_M);
  return gtavi_ret_i32(gtavi_invoke(m, GTAVI_N_GET_NUMBER_OF_FIRES_IN_RANGE, 3, GTAVI_PLAIN));
}

static void gtavi_fire_report(gtavi_worker_mem* m, int32_t r) {
  m->fire_result = r;
  m->fire_tick = m->tick_count;
  m->fire_state = 0;
}

void gtavi_extinguish_request(void* user) {
  gtavi_worker_mem* m = (gtavi_worker_mem*)user;
  if (m && !m->release_all && !m->fire_state && !gtavi_extinguish_unavailable(m)) {
    m->fire_req = 1;
  }
}

const char* gtavi_extinguish_unavailable(void* user) {
  const gtavi_worker_mem* m = (const gtavi_worker_mem*)user;
  if (!m || !gtavi_fire_natives(m)) {
    return "Not in this build";
  }
  return (m->fire_state || m->fire_req) ? "Putting out fires" : 0;
}

GTAVI_SHARED void gtavi_worker_fire(gtavi_worker_mem* m) {
  if (!gtavi_fire_natives(m) || m->release_all) {
    m->fire_req = 0;
    if (m->fire_state) {
      gtavi_fire_report(m, GTAVI_FIRE_R_NO_READING);  // nothing held: the check just stops
    }
    return;
  }
  if (m->fire_req) {
    m->fire_req = 0;
    uint64_t player[2];
    if (!gtavi_player_handle(m, player) || !gtavi_entity_xyz(m, player, m->fire_at)) {
      gtavi_fire_report(m, GTAVI_FIRE_R_NO_READING);
      return;
    }
    const int32_t n = gtavi_fire_count(m, m->fire_at);
    if (n < 0 || n > 10000) {
      gtavi_fire_report(m, GTAVI_FIRE_R_NO_READING);
      return;
    }
    m->fire_before = m->fire_left = n;
    m->fire_reads = 0;
    if (n == 0) {
      gtavi_fire_report(m, GTAVI_FIRE_R_NONE_NEAR);
      return;
    }
    m->world_call.args[0] = vec_xy(m->fire_at[0], m->fire_at[1]);
    m->world_call.args[1] = vec_xy(m->fire_at[2], 0.0f);
    m->world_call.args[2] = f32_bits(GTAVI_FIRE_RADIUS_M);  // a stock radius (4 of 19 calls)
    gtavi_invoke(m, GTAVI_N_STOP_FIRE_IN_RANGE, 3, GTAVI_PLAIN);
    m->fire_stops++;
    m->fire_state = 1;
    m->fire_frames = GTAVI_FIRE_VERIFY_FRAMES;
    m->fire_result = GTAVI_FIRE_R_PENDING;
    m->fire_tick = m->tick_count;
    return;
  }
  if (!m->fire_state) {
    return;
  }
  const int32_t n = gtavi_fire_count(m, m->fire_at);  // the same centre as the stop
  if (n >= 0 && n <= 10000) {
    m->fire_left = n;
    m->fire_reads++;
    if (n == 0) {
      gtavi_fire_report(m, GTAVI_FIRE_R_OUT);
      return;
    }
  }
  if (--m->fire_frames == 0) {
    gtavi_fire_report(m, !m->fire_reads                  ? GTAVI_FIRE_R_NO_READING
                         : m->fire_left < m->fire_before ? GTAVI_FIRE_R_FEWER
                                                         : GTAVI_FIRE_R_UNCHANGED);
  }
}

void gtavi_extinguish_op(const gtavi_menu_item* it, gtavi_op_state* out, void* user) {
  (void)it;
  const gtavi_worker_mem* m = (const gtavi_worker_mem*)user;
  gtavi_op_clear(out);
  if (!m || (!m->fire_req && m->fire_result == GTAVI_FIRE_R_NONE)) {
    return;
  }
  if (m->fire_req || m->fire_result == GTAVI_FIRE_R_PENDING) {
    out->status = GTAVI_STATUS_PENDING;
    out->text = "Putting out fires";
    return;
  }
  if (!gtavi_recent(m, m->fire_tick)) {
    return;
  }
  out->count = m->fire_left < m->fire_before ? m->fire_before - m->fire_left : 0;  // fires grow
  out->total = m->fire_before;
  switch (m->fire_result) {
    case GTAVI_FIRE_R_OUT:
      out->status = GTAVI_STATUS_DONE;
      out->text = "Fires out";
      break;
    case GTAVI_FIRE_R_FEWER:
      out->status = GTAVI_STATUS_PARTIAL;
      out->text = "Some fires still burning";
      break;
    case GTAVI_FIRE_R_UNCHANGED:
      out->status = GTAVI_STATUS_FAILED;
      out->text = "The fires are still burning";
      break;
    case GTAVI_FIRE_R_NONE_NEAR:
      out->status = GTAVI_STATUS_CANCELLED;
      out->text = "No fires nearby";
      break;
    default:
      out->status = GTAVI_STATUS_FAILED;
      out->text = "Could not count the fires";
      break;
  }
}
