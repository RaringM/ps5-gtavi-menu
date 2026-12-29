// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) RaringM
// Teleport: one trip at a time, from the request to a checked arrival, with return to departure,
// the waypoint, the mission objective, the nudges and Up 30 m.

#include "menu/core/worker_internal.h"
#include "menu/features/player/player.h"
#include "menu/features/teleport/teleport.h"
#include "menu/features/vehicle/vehicle.h"

#pragma weak gtavi_teleport_locations
#pragma weak gtavi_teleport_location_count

enum { GTAVI_TP_STOP_REQUEST = -1, GTAVI_TP_STOP_FADE = -2 };

GTAVI_SHARED const char* gtavi_trip_busy(void* user) {
  const gtavi_worker_mem* m = (const gtavi_worker_mem*)user;
  return m && (m->tp_request || m->tp_up_request || m->tp_state != GTAVI_TP_IDLE)
             ? "A teleport is running"
             : 0;
}

GTAVI_SHARED const char* gtavi_trip_entry_busy(const gtavi_catalog_entry* e, void* user) {
  (void)e;
  return gtavi_trip_busy(user);
}

void gtavi_feature_teleport_waypoint(int row, int32_t value, void* user) {
  (void)row;
  (void)value;
  gtavi_worker_mem* m = (gtavi_worker_mem*)user;
  if (m && !m->release_all && !gtavi_trip_busy(m)) {
    m->tp_kind = GTAVI_TP_KIND_WAYPOINT;
    m->tp_request = 1;
  }
}

// Locations page: the row index is the location index (one table, one order; see teleport_pages.c).
void gtavi_feature_teleport_location(int row, int32_t value, void* user) {
  (void)value;
  gtavi_worker_mem* m = (gtavi_worker_mem*)user;
  if (m && !m->release_all && !gtavi_trip_busy(m)) {
    m->tp_kind = GTAVI_TP_KIND_LOCATION;
    m->tp_location = row;
    m->tp_request = 1;
  }
}

void gtavi_feature_return_departure(int row, int32_t value, void* user) {
  (void)row;
  (void)value;
  gtavi_worker_mem* m = (gtavi_worker_mem*)user;
  if (!m || m->release_all || gtavi_need_return(m)) {
    return;
  }
  m->tp_kind = GTAVI_TP_KIND_RETURN;
  m->tp_request = 1;
  m->ret_result = GTAVI_RET_R_PENDING;
  m->ret_result_tick = m->tick_count;
}

int gtavi_return_point(void* user, float xyz[3], float* heading, uint32_t* source) {
  gtavi_worker_mem* m = (gtavi_worker_mem*)user;
  uint64_t h[2];
  if (!m || !m->ret_valid || !gtavi_player_handle(m, h) || h[0] != m->ret_ped[0] ||
      h[1] != m->ret_ped[1]) {
    return 0;
  }
  if (xyz) {
    xyz[0] = m->ret_xyz[0];
    xyz[1] = m->ret_xyz[1];
    xyz[2] = m->ret_xyz[2];
  }
  if (heading) {
    *heading = m->ret_heading;
  }
  if (source) {
    *source = (uint32_t)m->ret_kind;
  }
  return 1;
}

const char* gtavi_need_return(void* user) {
  gtavi_worker_mem* m = (gtavi_worker_mem*)user;
  if (!m || !m->ret_valid) {
    return "No trip to return from yet";
  }
  const char* busy = gtavi_trip_busy(user);
  if (busy) {
    return busy;
  }
  if (!gtavi_return_point(m, 0, 0, 0)) {
    return "Your character changed";
  }
  return 0;
}

void gtavi_return_op(const gtavi_menu_item* it, gtavi_op_state* out, void* user) {
  (void)it;
  const gtavi_worker_mem* m = (const gtavi_worker_mem*)user;
  gtavi_op_set(out, GTAVI_STATUS_NONE, 0);
  if (!m || m->ret_result == GTAVI_RET_R_NONE) {
    return;
  }
  if (m->ret_result == GTAVI_RET_R_PENDING) {
    out->status = GTAVI_STATUS_PENDING;
    out->text = "Returning";
    return;
  }
  if (!gtavi_recent(m, m->ret_result_tick)) {
    return;
  }
  if (m->ret_result == GTAVI_RET_R_STOPPED) {
    out->status = GTAVI_STATUS_CANCELLED;
    out->text = "Teleport stopped";
    return;
  }
  out->status = m->ret_result == GTAVI_RET_R_DONE ? GTAVI_STATUS_NONE : GTAVI_STATUS_FAILED;
  out->text = m->ret_result == GTAVI_RET_R_DONE     ? "Teleport finished"
              : m->ret_result == GTAVI_RET_R_FAILED ? "Return unconfirmed. Point kept."
                                                    : "Nothing to return to";
}

int gtavi_teleport_to_coord(gtavi_worker_mem* m, float x, float y, float z) {
  if (!m || m->release_all || gtavi_trip_busy(m)) {
    return 0;
  }
  m->tp_kind = GTAVI_TP_KIND_COORD;
  m->tp_coord[0] = x;
  m->tp_coord[1] = y;
  m->tp_coord[2] = z;
  m->tp_coord_probe = 0;
  m->tp_request = 1;
  return 1;
}

// One plain decimal at `p`: an optional minus, at most six whole digits and eight decimals (four
// are kept). Returns where it ended, or NULL when there is no number here.
static const char* gtavi_coord_number(const char* p, float* out) {
  const int neg = *p == '-';
  int32_t whole = 0;
  int32_t frac = 0;
  int32_t scale = 1;
  int digits = 0;
  p += neg;
  for (; *p >= '0' && *p <= '9'; ++p) {
    if (++digits > 6) {
      return 0;
    }
    whole = whole * 10 + (*p - '0');
  }
  if (*p == '.') {
    ++p;
    for (int k = 0; *p >= '0' && *p <= '9'; ++p, ++k, ++digits) {
      if (k >= 8) {
        return 0;
      }
      if (k < 4) {
        frac = frac * 10 + (*p - '0');
        scale *= 10;
      }
    }
  }
  if (!digits) {
    return 0;
  }
  const float v = (float)whole + (float)frac / (float)scale;
  *out = neg ? -v : v;
  return p;
}

int gtavi_coord_parse(const char* text, float out[3]) {
  float x = 0.0f;
  float y = 0.0f;
  float z = 0.0f;
  int n = 0;
  if (!text || !out) {
    return GTAVI_COORD_BAD;
  }
  for (uint32_t len = 0; text[len]; ++len) {
    if (len + 2 >= GTAVI_COORD_TEXT) {
      return GTAVI_COORD_LONG;
    }
  }
  const char* p = text;
  while (*p == ' ') {
    ++p;
  }
  if (!*p) {
    return GTAVI_COORD_EMPTY;
  }
  for (;;) {
    p = n < 3 ? gtavi_coord_number(p, n == 0 ? &x : n == 1 ? &y : &z) : 0;
    if (!p) {
      return GTAVI_COORD_BAD;
    }
    ++n;
    const char* const sep = p;
    int comma = 0;
    while (*p == ' ') {
      ++p;
    }
    if (*p == ',') {
      comma = 1;
      ++p;
      while (*p == ' ') {
        ++p;
      }
    }
    if (!*p) {
      if (comma) {
        return GTAVI_COORD_BAD;  // nothing after the comma
      }
      break;
    }
    if (p == sep) {
      return GTAVI_COORD_BAD;  // two numbers run together
    }
  }
  if (n < 2) {
    return GTAVI_COORD_BAD;
  }
  if (x <= -GTAVI_TP_XY_LIMIT || x >= GTAVI_TP_XY_LIMIT || y <= -GTAVI_TP_XY_LIMIT ||
      y >= GTAVI_TP_XY_LIMIT || z <= -GTAVI_TP_Z_LIMIT || z >= GTAVI_TP_Z_LIMIT) {
    return GTAVI_COORD_RANGE;
  }
  out[0] = x;
  out[1] = y;
  out[2] = z;
  return n == 3 ? GTAVI_COORD_XYZ : GTAVI_COORD_XY;
}

int gtavi_teleport_to_typed(gtavi_worker_mem* m, const char* text) {
  float p[3];
  const int r = gtavi_coord_parse(text, p);
  if ((r == GTAVI_COORD_XYZ || r == GTAVI_COORD_XY) &&
      gtavi_teleport_to_coord(m, p[0], p[1], p[2])) {
    m->tp_coord_probe = r == GTAVI_COORD_XY;  // no height typed: probe the ground on arrival
  }
  return r;
}

// The character the objective was sampled for. A press must still find that character.
static uint64_t s_objective_generation;
// tick_count + 1 when the played character was first seen to differ from the sampled one, else 0.
static uint32_t s_objective_changed_tick;

void gtavi_feature_teleport_objective(int row, int32_t value, void* user) {
  (void)row;
  (void)value;
  gtavi_worker_mem* m = (gtavi_worker_mem*)user;
  if (m && !m->release_all && !gtavi_trip_busy(m)) {
    m->tp_kind = GTAVI_TP_KIND_OBJECTIVE;
    m->tp_request = 1;
  }
}

// The catalog browser's "is it on screen" test; weak in builds without the browser (test menus),
// where the table is never shown and may always change.
#ifndef GTAVI_HAVE_CATALOG
int gtavi_catalog_tables_in_use(const gtavi_catalog* c, const struct gtavi_menu_state* st)
    __attribute__((weak));
#define GTAVI_CATALOG_IN_USE(c, st) \
  (gtavi_catalog_tables_in_use ? gtavi_catalog_tables_in_use((c), (st)) : 0)
#else
#define GTAVI_CATALOG_IN_USE(c, st) gtavi_catalog_tables_in_use((c), (st))
#endif

GTAVI_SHARED __attribute__((noinline)) int gtavi_blip_pool_read(gtavi_worker_mem* m,
                                                                 const gtavi_catalog* catalog,
                                                                 gtavi_blip_pool* out) {
  if (!m || !m->blip_pool_ptr_addr || !GTAVI_NAT(m, GET_BLIP_COORDS) || !m->hud_init_guard ||
      !*(const volatile uint8_t*)(uintptr_t)m->hud_init_guard) {
    return 0;
  }
  if (catalog && GTAVI_CATALOG_IN_USE(catalog, &m->core.state)) {
    return GTAVI_BLIP_POOL_SHOWN;
  }
  const uint8_t* pool =
      (const uint8_t*)(uintptr_t)*(const volatile uint64_t*)(uintptr_t)m->blip_pool_ptr_addr;
  if (!pool) {
    return 0;
  }
  const uint64_t base = *(const volatile uint64_t*)pool;
  const uint32_t stride = *(const volatile uint32_t*)(pool + 0x8);
  uint32_t count = *(const volatile uint32_t*)(pool + 0xc);
  const uint64_t gen = *(const volatile uint64_t*)(pool + 0x20);
  const uint32_t mask = *(const volatile uint32_t*)(pool + 0x28);
  if (!base || !gen || stride <= GTAVI_BLIP_DISABLED_OFFSET || stride > 0x1000u) {
    return 0;
  }
  count = count < GTAVI_OBJECTIVE_SCAN_MAX ? count : GTAVI_OBJECTIVE_SCAN_MAX;
  *out = (gtavi_blip_pool){.base = base, .gen = gen, .stride = stride, .count = count, .mask = mask};
  return 1;
}

// Teleport to Objective. A read-only walk over the game's blip pool (its layout was read from
// GET_BLIP_COORDS and _BLIP_SET_STYLE). A slot counts when the natives would accept its handle
// (generation and in-use bits), the blip is not disabled, and its style list holds
// blip_style_objective. Every pointer is checked before it is read.
//
// The position comes from GET_BLIP_COORDS with the handle built from the slot, so a misread slot
// gives zero (refused), not a wrong place. Game thread only. The HUD guard is required because the
// blip natives run the HUD's static init when it is 0.
static int gtavi_objective_styled(const uint8_t* e) {
  const uint32_t n = *(const volatile uint32_t*)(e + GTAVI_BLIP_STYLE_COUNT_OFFSET);
  const uint64_t list = *(const volatile uint64_t*)(e + GTAVI_BLIP_STYLE_LIST_OFFSET);
  if (!n || n > GTAVI_OBJECTIVE_STYLES_MAX || !list || (list & 3u) || list >> 47) {
    return 0;  // empty, implausible or non-canonical: not read
  }
  for (uint32_t k = 0; k < n; ++k) {
    if (((const volatile uint32_t*)(uintptr_t)list)[k] == GTAVI_BLIP_STYLE_OBJECTIVE) {
      return 1;
    }
  }
  return 0;
}

// Availability walks the pool. Once selected, only the same slot and generation
// can supply a fresh position, even if an earlier objective has appeared.
static int gtavi_objective_read(gtavi_worker_mem* m, uint32_t selected, float out[3]) {
  gtavi_blip_pool pool;
  if (!gtavi_blip_pool_read(m, 0, &pool)) {
    return 0;
  }
  m->objective_scans++;
  int found = 0;
  const uint32_t first = selected >> 8;
  const uint32_t end = selected && first < pool.count ? first + 1 : pool.count;
  for (uint32_t i = first; i < end; ++i) {
    const uint32_t g = ((const volatile uint32_t*)(uintptr_t)pool.gen)[i];
    if ((g & pool.mask) != pool.mask || (g >> 24) >= 0x80u) {
      continue;  // a free slot, or a generation no handle can name
    }
    const uint8_t* e = (const uint8_t*)(uintptr_t)(pool.base + (uint64_t)pool.stride * i);
    if (e[GTAVI_BLIP_DISABLED_OFFSET] || !gtavi_objective_styled(e)) {
      continue;
    }
    if (!selected) {
      m->objective_found++;
    }
    if (found) {
      continue;  // the first usable one is the target; the rest are only counted
    }
    const uint32_t h = (i << 8) | (g >> 24);
    if ((int32_t)h <= 0 || (selected && h != selected)) {
      continue;  // the natives refuse handles <= 0
    }
    m->world_call.args[0] = h;
    gtavi_invoke(m, GTAVI_N_GET_BLIP_COORDS, 1, GTAVI_PLAIN);
    float p[3];
    gtavi_ret_vec3(m, p);
    const float x = p[0], y = p[1], z = p[2];
    if (!(x > -GTAVI_TP_XY_LIMIT && x < GTAVI_TP_XY_LIMIT && y > -GTAVI_TP_XY_LIMIT &&
          y < GTAVI_TP_XY_LIMIT && z > -GTAVI_TP_Z_LIMIT && z < GTAVI_TP_Z_LIMIT) ||
        (x == 0.0f && y == 0.0f)) {
      continue;  // stale handle, nonfinite or out of range
    }
    m->objective_handle = h;
    m->objective_entry_handle = *(const volatile uint32_t*)(e + GTAVI_BLIP_HANDLE_OFFSET);
    m->objective_xyz[0] = x;
    m->objective_xyz[1] = y;
    m->objective_xyz[2] = z;
    out[0] = x;
    out[1] = y;
    out[2] = z;
    found = 1;
  }
  return found;
}

int gtavi_objective_find(gtavi_worker_mem* m, float out[3]) {
  if (!m) {
    return 0;
  }
  m->objective_found = 0;
  return gtavi_objective_read(m, 0, out);
}

// A handle can be reused. The observation before input also tracks replacement at the same
// handle and recovery after even a single incoherent tick.
static const char* gtavi_objective_stale(const gtavi_worker_mem* m) {
  return !m->played_identity.coherent                              ? "No reading yet"
         : m->played_identity.generation != s_objective_generation ? "Character changed"
                                                                   : 0;
}

const char* gtavi_need_objective(void* user) {
  const gtavi_worker_mem* m = (const gtavi_worker_mem*)user;
  if (!m || !m->blip_pool_ptr_addr) {
    return "Not in this build";
  }
  if (!m->objective_active) {
    return "No objective";
  }
  const char* const stale = gtavi_objective_stale(m);
  return stale ? stale : gtavi_trip_busy(user);
}

// Row availability: walk the pool when the menu opens and every GTAVI_READINGS_PERIOD frames while
// it stays open. The Quick Wheel does the same for a visible objective or waypoint slot, with the
// list closed. Nothing else samples while the menu is closed.
GTAVI_SHARED void gtavi_worker_objective_sample(gtavi_worker_mem* m) {
  const int open = m->core.state.open ? 1 : 0;
  const uint32_t marks = (open || !m->menu_wheel)
                             ? 0
                             : gtavi_wheel_flags(&m->core.state) &
                                   (GTAVI_ITEM_WHEEL_OBJECTIVE | GTAVI_ITEM_WHEEL_WAYPOINT);
  const int surface = open ? 1 : marks ? 2 : 0;
  const int opened = surface && surface != m->objective_prev_open;
  m->objective_prev_open = surface;
  // A selected objective keeps its handle and character until START; the waypoint keeps its own
  // schedule meanwhile.
  const int pending =
      m->tp_kind == GTAVI_TP_KIND_OBJECTIVE && (m->tp_request || m->tp_state == GTAVI_TP_FADING);
  if (!surface || m->release_all) {
    s_objective_changed_tick = 0;
    if (!pending) {
      m->objective_active = 0;
      m->objective_frames = 0;
    }
    return;
  }
  // A press precedes this tick's sample, so a character change on the refresh tick is refused
  // before the sample sees it. Keep the new character unbound for one period, so the reason the
  // press was refused is on the scene.
  const int changed = !pending && !opened && m->objective_active && m->played_identity.coherent &&
                      m->played_identity.generation != s_objective_generation;
  if (!changed) {
    s_objective_changed_tick = 0;
  } else if (!s_objective_changed_tick) {
    s_objective_changed_tick = m->tick_count + 1u;
  }
  if (!opened && m->objective_frames++ % GTAVI_READINGS_PERIOD != 0) {
    return;
  }
  if (opened) {
    m->objective_frames = 1;
  }
  if (marks & GTAVI_ITEM_WHEEL_WAYPOINT) {
    gtavi_waypoint_sample(m);  // the list's context sample does this while the list is open
  }
  if (pending ||
      (changed && m->tick_count + 1u - s_objective_changed_tick < GTAVI_READINGS_PERIOD)) {
    return;
  }
  float xyz[3];
  m->objective_active =
      (open || (marks & GTAVI_ITEM_WHEEL_OBJECTIVE)) && gtavi_objective_find(m, xyz);
  s_objective_generation = m->played_identity.generation;
}

// The departure of a trip about to START: the player's position, heading and actor, or nothing
// (dep_pending 0) when any reading is missing or implausible.
static void gtavi_dep_sample(gtavi_worker_mem* m) {
  m->dep_pending = 0;
  // Objective admission already checked this handle, including on the last fade tick.
  uint64_t* h = m->dep_ped;
  if (!GTAVI_NAT(m, GET_ENTITY_COORDS) || !GTAVI_NAT(m, GET_ENTITY_HEADING) ||
      (m->tp_kind != GTAVI_TP_KIND_OBJECTIVE && !gtavi_player_handle(m, h))) {
    return;
  }
  float p[3];
  const int ok = gtavi_entity_xyz(m, h, p);
  const float x = p[0], y = p[1], z = p[2];
  const float hd = bits_f32((uint32_t)GTAVI_ECALL0(m, GET_ENTITY_HEADING, h, GTAVI_PLAIN));
  if (!ok || !(hd == hd) || x <= -32768.0f || x >= 32768.0f || y <= -32768.0f || y >= 32768.0f ||
      z <= -2700.0f || z >= 2700.0f) {
    return;
  }
  m->dep_xyz[0] = x;
  m->dep_xyz[1] = y;
  m->dep_xyz[2] = z;
  m->dep_heading = hd;
  m->dep_kind = m->tp_kind;
  m->dep_pending = 1;
}

static int gtavi_tp_near_target(const gtavi_worker_mem* m, const float p[3]) {
  const float dx = p[0] - m->tp_target[0];
  const float dy = p[1] - m->tp_target[1];
  return dx * dx + dy * dy < GTAVI_TP_PLACED_M * GTAVI_TP_PLACED_M;
}
// START places the player at the destination first and loads the place around them after, so a trip
// stopped or timed out while it loads has moved them all the same.
static int gtavi_tp_placed(gtavi_worker_mem* m) {
  uint64_t h[2];
  float p[3];
  if (!GTAVI_NAT(m, GET_ENTITY_COORDS) || !gtavi_player_handle(m, h) || h[0] != m->dep_ped[0] ||
      h[1] != m->dep_ped[1] || !gtavi_entity_xyz(m, h, p) || !gtavi_tp_near_target(m, p)) {
    return 0;
  }
  // A destination straight above or below the departure differs only in height.
  const float dz = p[2] - m->dep_xyz[2];
  return !gtavi_tp_near_target(m, m->dep_xyz) || dz * dz >= GTAVI_TP_PLACED_M * GTAVI_TP_PLACED_M;
}

// A trip's outcome decides its departure sample: DONE makes it the return point, and so does a stop
// or a timeout that left the player at the destination; anything else drops it and keeps the
// previous point, as does a return that did not finish. A DONE trip without a sample clears the
// point. Reports that come before START (no waypoint, bad location) have no sample and change
// nothing.
static void gtavi_ret_resolve(gtavi_worker_mem* m, int32_t r) {
  const int started = m->dep_trip;
  m->dep_trip = 0;
  if (m->tp_kind == GTAVI_TP_KIND_RETURN) {
    m->ret_result = r == GTAVI_TP_R_DONE ? GTAVI_RET_R_DONE : GTAVI_RET_R_FAILED;
    m->ret_result_tick = m->tick_count;
    m->ret_trips += r == GTAVI_TP_R_DONE;
  }
  const int cut_short = (r == GTAVI_TP_R_STOPPED || r == GTAVI_TP_R_TIMEOUT) && started &&
                        m->dep_pending && m->tp_kind != GTAVI_TP_KIND_RETURN;
  if ((r == GTAVI_TP_R_DONE && started) || (cut_short && gtavi_tp_placed(m))) {
    if (m->dep_pending) {
      for (int k = 0; k < 3; ++k) {
        m->ret_xyz[k] = m->dep_xyz[k];
      }
      m->ret_heading = m->dep_heading;
      m->ret_ped[0] = m->dep_ped[0];
      m->ret_ped[1] = m->dep_ped[1];
      m->ret_kind = m->dep_kind;
      m->ret_valid = 1;
    } else {
      m->ret_valid = 0;
    }
  }
  m->dep_pending = 0;
}

// --- Teleport screen fade (GTAVI_TP_FADING, GTAVI_FD_*; fade arm only). ---

// Whether a pinned call would use a live home script: the home thread is alive, or a live current
// script can become home. Otherwise the fade's key would belong to owner 0, which can never be
// removed.
static int gtavi_fade_pin_ready(const gtavi_worker_mem* m) {
  const uint64_t* holder = gtavi_script_holder(m);
  if (!holder) {
    return 0;
  }
  return (gtavi_thread_alive(m->god_home_thread) &&
          gtavi_thread_id(m->god_home_thread) == m->god_home_id) ||
         gtavi_thread_alive(holder[1]);
}

// The fade natives are bound, the manager exists and a pinned call keys to a live script.
static int gtavi_fade_usable(const gtavi_worker_mem* m) {
  return m->fade_enabled && GTAVI_NAT(m, SCREEN_FADE_OUT_KEYED) &&
         GTAVI_NAT(m, SCREEN_FADE_IN_KEYED) && GTAVI_NAT(m, IS_SCREEN_FADED_IN) &&
         GTAVI_NAT(m, IS_SCREEN_FADED_OUT) && GTAVI_NAT(m, IS_SCREEN_FADING_IN) &&
         m->fade_mgr_addr && *(const volatile uint64_t*)(uintptr_t)m->fade_mgr_addr &&
         gtavi_fade_pin_ready(m);
}

static void gtavi_fade_in_call(gtavi_worker_mem* m, int32_t ms) {
  m->world_call.args[0] = GTAVI_FADE_ID;
  m->world_call.args[1] = (uint64_t)(uint32_t)ms;
  m->world_call.args[2] = GTAVI_FADE_CURVE;
  (void)gtavi_invoke(m, GTAVI_N_SCREEN_FADE_IN_KEYED, 3, GTAVI_PINNED);
  m->fd_ins++;
}

// Before a trip: 1 our fade-out started (START waits for the black screen), 0 no fade (the trip
// runs as it did before the arm), -1 the screen is not faded in (another fade owns it).
static int gtavi_fade_begin(gtavi_worker_mem* m) {
  if (!gtavi_fade_usable(m)) {
    return 0;
  }
  if (m->fd_held || !gtavi_ret_bool(GTAVI_CALL0(m, IS_SCREEN_FADED_IN, GTAVI_PLAIN))) {
    return -1;
  }
  m->world_call.args[0] = GTAVI_FADE_ID;
  m->world_call.args[1] = GTAVI_FADE_MS;
  m->world_call.args[2] = 0;  // black
  m->world_call.args[3] = 0;
  m->world_call.args[4] = 0;
  m->world_call.args[5] = 0;  // 1 has a side effect stock rarely asks for
  m->world_call.args[6] = 0;
  m->world_call.args[7] = GTAVI_FADE_CURVE;
  (void)gtavi_invoke(m, GTAVI_N_SCREEN_FADE_OUT_KEYED, 8, GTAVI_PINNED);
  m->fd_outs++;
  m->fd_held = 1;
  m->fd_owner = m->god_home_id;
  m->fd_state = GTAVI_FD_IDLE;
  m->fd_result = GTAVI_FD_R_NONE;
  return 1;
}

// Remove our key (a no-op when it is absent), then watch the screen come back. A home thread that
// changed since the fade-out already took our key with it when it ended.
static void gtavi_fade_end(gtavi_worker_mem* m, int32_t ms) {
  if (!m->fd_held) {
    return;
  }
  gtavi_fade_in_call(m, ms);
  m->fd_held = 0;
  if (m->god_home_id != m->fd_owner) {
    m->fd_state = GTAVI_FD_IDLE;
    m->fd_result = GTAVI_FD_R_REHOMED;
    return;
  }
  m->fd_state = GTAVI_FD_RETURN;
  m->fd_frames = GTAVI_FADE_WATCH_FRAMES;
}

// Every tick with the arm: the arm-time sweep of a key a previous worker left on the same home
// thread, the settle after arrival, the watch after the fade-in, and retirement.
GTAVI_SHARED void gtavi_worker_fade(gtavi_worker_mem* m) {
  if (!m->fade_enabled) {
    return;
  }
  if (!m->fd_swept && gtavi_fade_usable(m)) {
    m->fd_swept = 1;
    if (!m->fd_held) {
      gtavi_fade_in_call(m, 0);  // not over a fade-out that began this tick: ours brings it back
    }
  }
  if (m->release_all) {
    gtavi_fade_end(m, 0);
  }
  if (m->fd_state == GTAVI_FD_SETTLE) {
    if (!m->fd_held) {
      m->fd_state = GTAVI_FD_IDLE;
    } else if (!m->fd_frames || --m->fd_frames == 0) {
      gtavi_fade_end(m, GTAVI_FADE_MS);
    }
  } else if (m->fd_state == GTAVI_FD_RETURN) {
    if (gtavi_ret_bool(GTAVI_CALL0(m, IS_SCREEN_FADING_IN, GTAVI_PLAIN)) ||
        gtavi_ret_bool(GTAVI_CALL0(m, IS_SCREEN_FADED_IN, GTAVI_PLAIN))) {
      m->fd_state = GTAVI_FD_IDLE;
      m->fd_result = GTAVI_FD_R_BACK;
    } else if (!m->fd_frames || --m->fd_frames == 0) {
      m->fd_state = GTAVI_FD_IDLE;
      m->fd_result = GTAVI_FD_R_UNVERIFIED;
    }
  }
}

static void gtavi_tp_report(gtavi_worker_mem* m, int32_t r) {
  gtavi_ret_resolve(m, r);
  m->tp_result = r;
  if (m->fd_held) {  // every outcome of a faded trip brings the screen back
    if (r == GTAVI_TP_R_DONE) {
      m->fd_state = GTAVI_FD_SETTLE;
      m->fd_frames = GTAVI_FADE_SETTLE_FRAMES;
    } else {
      gtavi_fade_end(m, r == GTAVI_TP_R_STOPPED ? 0 : GTAVI_FADE_MS);
    }
  }
  switch (r) {
    case GTAVI_TP_R_DONE:
      gtavi_worker_toast(m, GTAVI_TOAST_INFO, "Teleport finished");
      break;
    case GTAVI_TP_R_TIMEOUT:
      gtavi_worker_toast(m, GTAVI_TOAST_ERROR, "Teleport timed out");
      break;
    case GTAVI_TP_R_REFUSED:
      gtavi_worker_toast(m, GTAVI_TOAST_ERROR, "The game refused the teleport");
      break;
    case GTAVI_TP_R_BAD_LOCATION:
      gtavi_worker_toast(m, GTAVI_TOAST_ERROR, "Unknown location");
      break;
    case GTAVI_TP_R_NO_OBJECTIVE:
      gtavi_worker_toast(m, GTAVI_TOAST_ERROR, "Objective unavailable. Nothing moved.");
      break;
    case GTAVI_TP_R_FADE:
      gtavi_worker_toast(m, GTAVI_TOAST_ERROR, "The screen did not fade: nothing moved");
      break;
    case GTAVI_TP_R_SCREEN_BUSY:
      gtavi_worker_toast(m, GTAVI_TOAST_ERROR, "Not while the screen is fading");
      break;
    case GTAVI_TP_R_NO_WAYPOINT:
      gtavi_worker_toast(m, GTAVI_TOAST_WARN, "No waypoint set");  // gone since the row was shown
      break;
    default:
      break;  // stopped by retirement; not-ready callers say why first
  }
}

// A refusal before anything moved: the reason is shown whichever surface pressed.
static void gtavi_tp_not_ready(gtavi_worker_mem* m, const char* why) {
  gtavi_worker_toast(m, GTAVI_TOAST_WARN, why);
  gtavi_tp_report(m, GTAVI_TP_R_NOT_READY);
}

// Only a missed pre-trip probe makes the sent height a guess.
static int s_trip_hint;
static struct {
  uint64_t generation;
  gtavi_hdl_rec car;
  int32_t seat;
  float at[3];
  uint32_t ms;
  int32_t left;  // ms of game time left after the trip (0 = no wait)
} s_arrival;

// The first ground straight below (x, y, top), into tp_ground_z. 0 = none, or not loaded yet.
static int gtavi_tp_probe(gtavi_worker_mem* m, float x, float y, float top, float initial) {
  if (!GTAVI_NAT(m, GET_GROUND_Z_AND_NORMAL)) {
    return 0;
  }
  m->tp_ground_z = initial;
  m->world_call.args[0] = vec_xy(x, y);
  m->world_call.args[1] = vec_xy(top, 0.0f);
  m->world_call.args[2] = (uint64_t)(uintptr_t)&m->tp_ground_z;
  m->world_call.args[3] = (uint64_t)(uintptr_t)&m->tp_normal[0];
  gtavi_world_call(m, GTAVI_NAT(m, GET_GROUND_Z_AND_NORMAL), 4);
  return (m->world_call.ret[0] & 0xff) != 0;
}

// The height for an arrival without a usable one: the ground + 1 m, else `hint` (the probe misses
// where collision is not streamed yet).
static float gtavi_tp_ground(gtavi_worker_mem* m, float x, float y, float hint) {
  if (!gtavi_tp_probe(m, x, y, GTAVI_TP_SKY, 0.0f)) {
    s_trip_hint = 1;
    return hint;
  }
  m->tp_ground_hit = 1;
  return m->tp_ground_z + 1.0f;
}

// SET_ENTITY_COORDS puts the lowest point at z. Up and Forward clear the arrival box. A second
// placement after a trip must not clear it again: traffic may have entered it during the wait.
static void gtavi_tp_put(gtavi_worker_mem* m, const uint64_t e[2], float x, float y, float z,
                         uint64_t clear) {
  m->world_call.args[0] = e[0];
  m->world_call.args[1] = e[1];
  m->world_call.args[2] = vec_xy(x, y);
  m->world_call.args[3] = vec_xy(z, 0.0f);
  m->world_call.args[4] = 0;
  m->world_call.args[5] = clear;
  m->world_call.args[6] = 1;
  m->world_call.args[7] = 0;
  m->world_call.args[8] = f32_bits(-1.0f);
  gtavi_world_call(m, GTAVI_NAT(m, SET_ENTITY_COORDS), 9);
}

static uint32_t gtavi_tp_game_ms(const gtavi_worker_mem* m) {
  return *(const volatile uint32_t*)(uintptr_t)m->game_timer_ms_addr;
}

// USING includes a vehicle the player is entering. Require an occupied seat as well.
static int gtavi_tp_seated(gtavi_worker_mem* m, int32_t seat) {
  uint64_t rider[2];
  GTAVI_ECALL1(m, GET_PED_IN_VEHICLE_SEAT, s_arrival.car.h, GTAVI_PLAIN, (uint32_t)seat);
  gtavi_ret_handle(m, rider);
  return gtavi_same_veh(rider, m->played_identity.observed.h);
}

static int gtavi_tp_vehicle(gtavi_worker_mem* m, uint64_t v[2]) {
  uint64_t h[2];
  if (!m->played_identity.coherent || m->played_identity.generation != s_arrival.generation ||
      !m->entity_resolver || !GTAVI_NAT(m, GET_VEHICLE_PED_IS_USING) ||
      !gtavi_player_handle(m, h) || !gtavi_played_is(m, gtavi_player_ped_ptr(m), h) ||
      gtavi_entity_addr(m, h) != m->played_identity.observed.ped) {
    return 0;
  }
  gtavi_ped_vehicle(m, h, v);
  return v[0] || v[1];
}

static void gtavi_tp_capture(gtavi_worker_mem* m) {
  gtavi_hdl_rec* car = &s_arrival.car;
  car->ptr = 0;
  if (!m->game_timer_ms_addr || !GTAVI_NAT(m, GET_PED_IN_VEHICLE_SEAT) ||
      !GTAVI_NAT(m, GET_VEHICLE_MAX_NUMBER_OF_PASSENGERS) || !gtavi_tp_vehicle(m, car->h)) {
    return;
  }
  const uint8_t* e = gtavi_entity_ptr(m, car->h);
  if (!e || e[GTAVI_ENTITY_TYPE_OFFSET] != GTAVI_ENTITY_TYPE_VEHICLE) return;
  car->id = *(const uint32_t*)(e + GTAVI_ENTITY_ID_OFFSET);
  const int seats =
      gtavi_ret_i32(GTAVI_ECALL0(m, GET_VEHICLE_MAX_NUMBER_OF_PASSENGERS, car->h, GTAVI_PLAIN));
  if (seats < 0 || seats > 15) return;
  for (int i = -1; i < seats; ++i) {
    if (gtavi_tp_seated(m, i)) {
      car->ptr = (uintptr_t)e;
      s_arrival.seat = i;
      return;
    }
  }
}

static int gtavi_tp_same_car(gtavi_worker_mem* m) {
  const gtavi_hdl_rec* car = &s_arrival.car;
  uint64_t v[2];
  if (!car->ptr || !gtavi_tp_vehicle(m, v) || !gtavi_same_veh(v, car->h) ||
      !GTAVI_NAT(m, GET_PED_IN_VEHICLE_SEAT)) {
    return 0;
  }
  const uint8_t* e = gtavi_entity_ptr(m, v);
  return (uintptr_t)e == car->ptr && e[GTAVI_ENTITY_TYPE_OFFSET] == GTAVI_ENTITY_TYPE_VEHICLE &&
         *(const uint32_t*)(e + GTAVI_ENTITY_ID_OFFSET) == car->id &&
         gtavi_tp_seated(m, s_arrival.seat);
}

// START holds the lowest point at the sent height. Once the car moves, that height no longer
// tells us the gap under the wheels. A trip ended early by another script also reports done.
static int gtavi_tp_still(gtavi_worker_mem* m, float p[3]) {
  if (!GTAVI_NAT(m, GET_ENTITY_COORDS) || !gtavi_tp_same_car(m) ||
      !gtavi_entity_xyz(m, s_arrival.car.h, p)) {
    return 0;
  }
  for (int i = 0; i < 3; ++i) {
    const float moved = p[i] - s_arrival.at[i];
    const float off = p[i] - m->tp_target[i];
    if (!(off == off) || moved > GTAVI_TP_STILL || moved < -GTAVI_TP_STILL || off > GTAVI_TP_NEAR ||
        off < (i == 2 ? 0.0f : -GTAVI_TP_NEAR)) {
      return 0;
    }
  }
  return 1;
}

// A car gets only one short ground check from the game. Most cars fall anyway, so watch for a
// second of game time. Count a long frame only once, as the car had only one update to fall in.
static void gtavi_tp_settle(gtavi_worker_mem* m) {
  if (s_arrival.left <= 0) return;
  float p[3];
  if (m->tp_up_request || !m->game_timer_ms_addr || !gtavi_tp_still(m, p) ||
      gtavi_ret_bool(GTAVI_CALL0(m, IS_PLAYER_TELEPORT_ACTIVE, GTAVI_PLAIN))) {
    s_arrival.left = 0;
    return;
  }
  const uint32_t now = gtavi_tp_game_ms(m);
  const uint32_t step = now - s_arrival.ms;
  s_arrival.ms = now;
  if (step > INT32_MAX) {  // a backwards jump, distinct from a normal wrap
    s_arrival.left = 0;
    return;
  }
  s_arrival.left -= (int32_t)(step < GTAVI_UI_STEP_MAX_MS ? step : GTAVI_UI_STEP_MAX_MS);
  if (s_arrival.left > 0) return;

  // Only ground below the car. A retry from the sky can pick a roof above it. Start outside
  // the map so that a missing height cannot be mistaken for a street at sea level.
  const float top = p[2] + GTAVI_TP_GAME_REACH;
  if (!GTAVI_NAT(m, GET_WATER_HEIGHT) || !GTAVI_NAT(m, SET_ENTITY_COORDS) ||
      !gtavi_tp_probe(m, p[0], p[1], top, GTAVI_TP_Z_LIMIT)) {
    return;
  }
  const float gap = m->tp_target[2] - m->tp_ground_z;
  if (!(m->tp_ground_z > -GTAVI_TP_Z_LIMIT && m->tp_ground_z < GTAVI_TP_Z_LIMIT) ||
      gap < GTAVI_TP_GAP_MIN || (!s_trip_hint && gap > GTAVI_TP_SETTLE_MAX)) {
    return;
  }
  m->world_call.args[0] = vec_xy(p[0], p[1]);
  m->world_call.args[1] = vec_xy(top, 0.0f);
  m->world_call.args[2] = (uint64_t)(uintptr_t)&m->tp_normal[0];  // water height not needed
  gtavi_world_call(m, GTAVI_NAT(m, GET_WATER_HEIGHT), 3);
  if (!(m->world_call.ret[0] & 0xff) && gtavi_tp_still(m, p)) {
    gtavi_tp_put(m, s_arrival.car.h, p[0], p[1], m->tp_ground_z, 0);
  }
}

// The fade rule (GTAVI_TP_FW_*) for the trip in tp_target: 1 = fade. Reads nothing while the fade
// is not usable, so the default build's trip sends exactly what it always did.
static int gtavi_tp_needs_fade(gtavi_worker_mem* m) {
  m->tp_fade_dist = -1.0f;
  if (!gtavi_fade_usable(m)) {
    m->tp_fade_why = GTAVI_TP_FW_UNUSABLE;
    return 0;
  }
  uint64_t h[2];
  if (!GTAVI_NAT(m, GET_ENTITY_COORDS) || !gtavi_player_handle(m, h)) {
    m->tp_fade_why = GTAVI_TP_FW_NO_POSITION;
    return 1;
  }
  float p[3];
  GTAVI_ECALL1(m, GET_ENTITY_COORDS, h, GTAVI_PLAIN, 0);
  gtavi_ret_vec3(m, p);
  const float dx = p[0] - m->tp_target[0];
  const float dy = p[1] - m->tp_target[1];
  const float d2 = dx * dx + dy * dy;
  if (!(d2 == d2) || d2 > 1.0e10f) {
    m->tp_fade_why = GTAVI_TP_FW_NO_POSITION;  // NaN or off any map: not a position
    return 1;
  }
  m->tp_fade_dist = gtavi_icon_sqrt(d2);
  if (d2 < GTAVI_TP_FADE_NEAR_M * GTAVI_TP_FADE_NEAR_M) {
    m->tp_fade_why = GTAVI_TP_FW_NEAR;
    return 0;
  }
  if (GTAVI_NAT(m, GET_GROUND_Z_AND_NORMAL)) {
    m->tp_fade_probe_z = 0.0f;
    m->world_call.args[0] = vec_xy(m->tp_target[0], m->tp_target[1]);
    m->world_call.args[1] = vec_xy(1000.0f, 0.0f);
    m->world_call.args[2] = (uint64_t)(uintptr_t)&m->tp_fade_probe_z;
    m->world_call.args[3] = (uint64_t)(uintptr_t)&m->tp_fade_probe_normal[0];
    gtavi_world_call(m, GTAVI_NAT(m, GET_GROUND_Z_AND_NORMAL), 4);
    if (m->world_call.ret[0] & 0xff) {
      m->tp_fade_why = GTAVI_TP_FW_LOADED;
      return 0;
    }
  }
  m->tp_fade_why = GTAVI_TP_FW_FADE;  // a miss, or no probe: unknown, and unknown fades
  return 1;
}

// The pinned START for the target in tp_target / tp_heading; the departure is sampled first.
static void gtavi_tp_start(gtavi_worker_mem* m) {
  gtavi_dep_sample(m);  // where this trip leaves from (before START moves anything)
  gtavi_tp_capture(m);
  m->world_call.args[0] = 0;  // player index 0
  m->world_call.args[1] = vec_xy(m->tp_target[0], m->tp_target[1]);
  m->world_call.args[2] = vec_xy(m->tp_target[2], 0.0f);
  m->world_call.args[3] = f32_bits(m->tp_heading);  // heading (radians)
  m->world_call.args[4] = 1;                        // with vehicle
  m->world_call.args[5] = 1;                        // safe placement
  m->world_call.args[6] = 1;                        // stock majority (1,1,1,0,0,1)
  m->world_call.args[7] = 0;
  m->world_call.args[8] = 0;
  m->world_call.args[9] = 1;
  gtavi_world_call_pinned(m, GTAVI_NAT(m, START_PLAYER_TELEPORT), 10);
  if (s_arrival.car.ptr &&
      (!GTAVI_NAT(m, GET_ENTITY_COORDS) || !gtavi_entity_xyz(m, s_arrival.car.h, s_arrival.at))) {
    s_arrival.car.ptr = 0;
  }
  gtavi_nc_teleported(m);
  m->dep_trip = 1;
  m->tp_state = GTAVI_TP_STARTED;
  m->tp_frames = 0;
  m->tp_count++;
  m->tp_result = GTAVI_TP_R_NONE;
}

GTAVI_SHARED gtavi_job_phase gtavi_teleport_job_state(const gtavi_worker_mem* m) {
  if (m->tp_state != GTAVI_TP_IDLE || m->fd_held) {
    return GTAVI_JOB_RUNNING;
  }
  return m->tp_request ? GTAVI_JOB_WAITING : GTAVI_JOB_IDLE;
}

GTAVI_SHARED void gtavi_teleport_job_stop(gtavi_worker_mem* m) {
  s_arrival.left = 0;  // also when no trip runs: the wait after one ends here
  if (!m->release_all && gtavi_teleport_job_state(m) != GTAVI_JOB_IDLE) {
    const int queued = m->tp_request && m->tp_request != GTAVI_TP_STOP_FADE;
    m->tp_request = queued || m->tp_state != GTAVI_TP_IDLE ? GTAVI_TP_STOP_REQUEST
                                                          : GTAVI_TP_STOP_FADE;
  }
}

static void trip_stop(gtavi_worker_mem* m) {
  if (m->tp_state == GTAVI_TP_STARTED || m->tp_state == GTAVI_TP_POLLING) {
    gtavi_world_call(m, GTAVI_NAT(m, STOP_PLAYER_TELEPORT), 0);
  }
  m->tp_state = GTAVI_TP_IDLE;
  gtavi_tp_report(m, GTAVI_TP_R_STOPPED);
}

static int gtavi_tp_objective(gtavi_worker_mem* m, float target[3]) {
  if (gtavi_ret_bool(GTAVI_CALL0(m, IS_PLAYER_TELEPORT_ACTIVE, GTAVI_PLAIN))) {
    m->tp_state = GTAVI_TP_IDLE;
    gtavi_tp_report(m, GTAVI_TP_R_REFUSED);
    return 0;
  }
  m->tp_ground_hit = 0;
  s_trip_hint = 0;
  if (m->objective_active && m->objective_handle &&
      gtavi_objective_read(m, m->objective_handle, target)) {
    target[2] =
        target[2] > 1.0f ? target[2] + 1.0f : gtavi_tp_ground(m, target[0], target[1], 50.0f);
    if (target[2] > -GTAVI_TP_Z_LIMIT && target[2] < GTAVI_TP_Z_LIMIT) return 1;
  }
  m->objective_active = 0;
  m->objective_frames = 0;
  m->tp_state = GTAVI_TP_IDLE;
  gtavi_tp_report(m, GTAVI_TP_R_NO_OBJECTIVE);
  return 0;
}

static int gtavi_tp_active(gtavi_worker_mem* m) {
  gtavi_world_call(m, GTAVI_NAT(m, IS_PLAYER_TELEPORT_ACTIVE), 0);
  return gtavi_ret_bool(m->world_call.ret[0]);
}

// Teleport to Waypoint: gate -> waypoint -> ground probe -> (fade) -> pinned START -> poll.
GTAVI_SHARED void gtavi_worker_teleport(gtavi_worker_mem* m) {
  if (!GTAVI_NAT(m, START_PLAYER_TELEPORT) || !GTAVI_NAT(m, UPDATE_PLAYER_TELEPORT) ||
      !GTAVI_NAT(m, IS_PLAYER_TELEPORT_ACTIVE) || !GTAVI_NAT(m, STOP_PLAYER_TELEPORT)) {
    if (m->tp_request > 0) {
      gtavi_tp_not_ready(m, "Not in this build");
    }
    m->tp_request = 0;
    return;
  }
  if (m->tp_request == GTAVI_TP_STOP_FADE) {
    m->tp_request = 0;
    gtavi_fade_end(m, 0);  // keep the completed trip and remove its remaining screen fade
    return;
  }
  if (m->tp_request == GTAVI_TP_STOP_REQUEST) {
    m->tp_request = 0;
    if (m->tp_state == GTAVI_TP_IDLE && m->fd_state == GTAVI_FD_SETTLE) {
      gtavi_fade_end(m, 0);
    } else {
      trip_stop(m);
    }
    if (m->tp_kind == GTAVI_TP_KIND_RETURN) {
      m->ret_result = GTAVI_RET_R_STOPPED;
      m->ret_result_tick = m->tick_count;
    }
    gtavi_worker_toast(m, GTAVI_TOAST_INFO, "Teleport stopped");
    return;
  }
  if (m->tp_state == GTAVI_TP_IDLE) {
    if (!m->tp_request) {
      gtavi_tp_settle(m);
      return;
    }
    m->tp_request = 0;
    s_arrival.left = 0;
    m->tp_ground_hit = 0;
    s_trip_hint = 0;
    s_arrival.generation = m->played_identity.generation;
    if (!m->player_ped_global || !*(void* const*)(uintptr_t)m->player_ped_global) {
      gtavi_tp_not_ready(m, "No reading yet");
      return;
    }
    float x;
    float y;
    float z;
    if (m->tp_kind == GTAVI_TP_KIND_COORD) {
      const float cx = m->tp_coord[0], cy = m->tp_coord[1], cz = m->tp_coord[2];
      if (!(cx == cx && cy == cy && cz == cz) || cx <= -GTAVI_TP_XY_LIMIT ||
          cx >= GTAVI_TP_XY_LIMIT || cy <= -GTAVI_TP_XY_LIMIT || cy >= GTAVI_TP_XY_LIMIT ||
          cz <= -GTAVI_TP_Z_LIMIT || cz >= GTAVI_TP_Z_LIMIT) {
        gtavi_tp_report(m, GTAVI_TP_R_BAD_LOCATION);  // outside the validator's bounds
        return;
      }
      if (gtavi_tp_active(m)) {
        gtavi_tp_report(m, GTAVI_TP_R_REFUSED);  // one already running
        return;
      }
      x = cx;
      y = cy;
      // A map icon without a height: the waypoint's ground probe and high hint.
      z = m->tp_coord_probe ? gtavi_tp_ground(m, x, y, 50.0f) : cz + GTAVI_TP_LIFT;
    } else if (m->tp_kind == GTAVI_TP_KIND_LOCATION || m->tp_kind == GTAVI_TP_KIND_SAVED) {
      // Authored landmark positions (or the user's saved ones); START's safe placement settles the
      // final spot. The ground probe is skipped: a distant location's collision is not streamed
      // yet, so it would miss.
      const gtavi_teleport_location* const locs = gtavi_teleport_locations;
      const int32_t* const count = &gtavi_teleport_location_count;
      const int32_t i = m->tp_location;
      const int saved = m->tp_kind == GTAVI_TP_KIND_SAVED;
      if (saved ? (i < 0 || (uint32_t)i >= m->prefs.location_count)
                : (!locs || !count || i < 0 || i >= *count)) {
        gtavi_tp_report(m, GTAVI_TP_R_BAD_LOCATION);
        return;
      }
      if (gtavi_tp_active(m)) {
        gtavi_tp_report(m, GTAVI_TP_R_REFUSED);  // one already running
        return;
      }
      x = saved ? m->prefs.locations[i].x : locs[i].x;
      y = saved ? m->prefs.locations[i].y : locs[i].y;
      z = (saved ? m->prefs.locations[i].z : locs[i].z) + 1.0f;
    } else if (m->tp_kind == GTAVI_TP_KIND_RETURN) {
      // Return to Departure: only to this actor's own point; START's safe placement settles it.
      uint64_t hp[2];
      if (!gtavi_player_handle(m, hp)) {
        gtavi_tp_not_ready(m, "No reading yet");  // the point is kept
        return;
      }
      if (!m->ret_valid || hp[0] != m->ret_ped[0] || hp[1] != m->ret_ped[1]) {
        m->ret_valid = 0;  // another character's point is never used (nor kept for later)
        m->ret_result = GTAVI_RET_R_NO_POINT;
        m->ret_result_tick = m->tick_count;
        return;
      }
      if (gtavi_tp_active(m)) {
        gtavi_tp_report(m, GTAVI_TP_R_REFUSED);  // one already running
        return;
      }
      x = m->ret_xyz[0];
      y = m->ret_xyz[1];
      z = m->ret_xyz[2] + 1.0f;  // as a saved location (the sample is the actor's position)
    } else if (m->tp_kind == GTAVI_TP_KIND_OBJECTIVE) {
      // The objective blip's own position (a 3D blip carries its height); a blip without one gets
      // the waypoint's ground probe and high hint. START's safe placement settles the spot.
      const char* const stale = gtavi_objective_stale(m);
      if (stale) {
        gtavi_tp_not_ready(m, stale);
        return;
      }
      float o[3];
      if (!gtavi_tp_objective(m, o)) {
        return;
      }
      m->dep_ped[0] = m->played_identity.observed.h[0];
      m->dep_ped[1] = m->played_identity.observed.h[1];
      x = o[0];
      y = o[1];
      z = o[2];
    } else {
      // The waypoint natives run a static init when the HUD guard is 0 and dereference the
      // waypoint state unchecked: require both before calling anything.
      if (!m->hud_init_guard || !m->waypoint_state_ptr || !GTAVI_NAT(m, IS_WAYPOINT_ACTIVE) ||
          !GTAVI_NAT(m, GET_WAYPOINT_COORDS) ||
          !*(const volatile uint8_t*)(uintptr_t)m->hud_init_guard ||
          !*(const volatile uint64_t*)(uintptr_t)m->waypoint_state_ptr) {
        gtavi_tp_not_ready(m, "No reading yet");
        return;
      }
      if (gtavi_tp_active(m)) {
        gtavi_tp_report(m, GTAVI_TP_R_REFUSED);  // one already running
        return;
      }
      gtavi_world_call(m, GTAVI_NAT(m, IS_WAYPOINT_ACTIVE), 0);
      if (!(m->world_call.ret[0] & 0xff)) {
        gtavi_tp_report(m, GTAVI_TP_R_NO_WAYPOINT);
        return;
      }
      float w[3];
      gtavi_world_call(m, GTAVI_NAT(m, GET_WAYPOINT_COORDS), 0);
      gtavi_ret_vec3(m, w);
      x = w[0];
      y = w[1];
      if (!(x == x) || !(y == y) || (x == 0.0f && y == 0.0f)) {
        gtavi_tp_report(m, GTAVI_TP_R_NO_WAYPOINT);  // active, but the game has no place for it
        return;
      }
      const float wz = w[2];
      z = gtavi_tp_ground(m, x, y, (wz > 0.0f ? wz : 0.0f) + 50.0f);  // high hint on a miss
    }
    m->tp_target[0] = x;
    m->tp_target[1] = y;
    m->tp_target[2] = z;
    m->tp_heading = m->tp_kind == GTAVI_TP_KIND_RETURN ? m->ret_heading : 0.0f;
    const int fade = gtavi_tp_needs_fade(m) ? gtavi_fade_begin(m) : 0;
    if (fade < 0) {
      gtavi_tp_report(m, GTAVI_TP_R_SCREEN_BUSY);
      return;
    }
    if (fade > 0) {
      m->tp_state = GTAVI_TP_FADING;  // START once the screen reads black
      m->tp_frames = 0;
      m->tp_result = GTAVI_TP_R_NONE;
      return;
    }
    gtavi_tp_start(m);
    return;
  }
  if (m->release_all) {
    trip_stop(m);
    return;
  }
  if (m->tp_state == GTAVI_TP_FADING) {
    const char* const stale = m->tp_kind == GTAVI_TP_KIND_OBJECTIVE ? gtavi_objective_stale(m) : 0;
    if (stale) {
      m->tp_state = GTAVI_TP_IDLE;
      gtavi_tp_not_ready(m, stale);
      return;
    }
    if (gtavi_ret_bool(GTAVI_CALL0(m, IS_SCREEN_FADED_OUT, GTAVI_PLAIN))) {
      if (m->tp_kind == GTAVI_TP_KIND_OBJECTIVE && !gtavi_tp_objective(m, m->tp_target)) {
        return;
      }
      gtavi_tp_start(m);
    } else if (++m->tp_frames >= GTAVI_FADE_OUT_FRAMES) {
      m->tp_state = GTAVI_TP_IDLE;  // never START through a screen not known to be black
      gtavi_tp_report(m, GTAVI_TP_R_FADE);
    }
    return;
  }
  m->tp_frames++;
  if (m->tp_state == GTAVI_TP_STARTED) {
    if (!gtavi_tp_active(m)) {
      m->tp_state = GTAVI_TP_IDLE;  // START refused it silently (busy, no ped, blocked state)
      gtavi_tp_report(m, GTAVI_TP_R_REFUSED);
      return;
    }
    m->tp_state = GTAVI_TP_POLLING;
  }
  m->world_call.args[0] = 0;
  m->world_call.args[1] = 0;
  gtavi_world_call(m, GTAVI_NAT(m, UPDATE_PLAYER_TELEPORT), 2);
  gtavi_nc_teleported(m);
  if (m->world_call.ret[0] & 0xff) {
    m->tp_state = GTAVI_TP_IDLE;
    float p[3];
    if (m->game_timer_ms_addr && gtavi_tp_still(m, p)) {
      s_arrival.ms = gtavi_tp_game_ms(m);
      s_arrival.left = GTAVI_TP_SETTLE_MS;
    }
    gtavi_tp_report(m, GTAVI_TP_R_DONE);
  } else if (m->tp_frames >= GTAVI_TP_TIMEOUT_FRAMES) {
    gtavi_world_call(m, GTAVI_NAT(m, STOP_PLAYER_TELEPORT), 0);
    m->tp_state = GTAVI_TP_IDLE;
    gtavi_tp_report(m, GTAVI_TP_R_TIMEOUT);
  }
}

// Teleport > Up 30 m: lift the player, or the vehicle in use, straight up. One SET_ENTITY_COORDS
// with the flags the game's scripts usually pass, without the ground probe or the trip steps, so
// the player really falls.
GTAVI_SHARED void gtavi_worker_teleport_up(gtavi_worker_mem* m) {
  if (!m->tp_up_request) {
    return;
  }
  m->tp_up_request = 0;
  uint64_t h[2];
  if (!GTAVI_NAT(m, GET_ENTITY_COORDS) || !GTAVI_NAT(m, SET_ENTITY_COORDS) ||
      (m->tp_up_forward && !GTAVI_NAT(m, GET_ENTITY_FORWARD_VECTOR)) || !m->player_ped_global ||
      !*(void* const*)(uintptr_t)m->player_ped_global || !gtavi_player_handle(m, h)) {
    m->tp_up_result = GTAVI_VEH_R_NOT_READY;
    gtavi_worker_toast(m, GTAVI_TOAST_WARN, "No reading yet");
    return;
  }
  uint64_t e[2];
  gtavi_ped_mover(m, h, e);
  GTAVI_ECALL1(m, GET_ENTITY_COORDS, e, GTAVI_PLAIN, 0);  // stock majority (30,996 of 31,053)
  gtavi_ret_vec3(m, m->tp_up_from);
  const float x = m->tp_up_from[0], y = m->tp_up_from[1], z = m->tp_up_from[2];
  const float dist = m->tp_up_metres > 0.0f ? m->tp_up_metres : GTAVI_TP_UP_METRES;
  float tx = x;
  float ty = y;
  float tz = z + dist;
  if (m->tp_up_forward) {
    // Teleport > Forward: along the entity's forward vector, same height.
    float f[3];
    GTAVI_ECALL0(m, GET_ENTITY_FORWARD_VECTOR, e, GTAVI_PLAIN);
    gtavi_ret_vec3(m, f);
    tx = x + f[0] * dist;
    ty = y + f[1] * dist;
    tz = z;
  }
  gtavi_tp_put(m, e, tx, ty, tz, 1);
  gtavi_nc_teleported(m);
  m->tp_up_count++;
  m->tp_up_result = GTAVI_VEH_R_DONE;
}

static void gtavi_teleport_nudge(gtavi_worker_mem* m, int32_t value, int forward) {
  if (m && value > 0 && !m->release_all && !gtavi_trip_busy(m)) {
    m->tp_up_forward = forward;
    m->tp_up_metres = gtavi_step_metres(value, gtavi_units_imperial(m));
    m->tp_up_request = 1;
  }
}

void gtavi_feature_teleport_up_by(int row, int32_t value, void* user) {
  (void)row;
  gtavi_teleport_nudge(user, value > 500 ? 500 : value, 0);
}

void gtavi_feature_teleport_forward(int row, int32_t value, void* user) {
  (void)row;
  gtavi_teleport_nudge(user, value, 1);
}

const char* gtavi_need_waypoint(void* user) {
  const gtavi_worker_mem* m = (const gtavi_worker_mem*)user;
  return (m && m->waypoint_active) ? 0 : "No waypoint set";
}

GTAVI_SHARED void gtavi_teleport_drop(gtavi_worker_mem* m) {
  m->tp_request = 0;  // no new teleport; a running one is stopped by gtavi_worker_teleport
}

GTAVI_SHARED void gtavi_teleport_drop_up(gtavi_worker_mem* m) {
  m->tp_up_request = 0;
}

GTAVI_SHARED int32_t gtavi_teleport_request(const void* user) {
  return ((const gtavi_worker_mem*)user)->tp_request;
}
GTAVI_SHARED int32_t gtavi_teleport_kind(const void* user) {
  return ((const gtavi_worker_mem*)user)->tp_kind;
}
