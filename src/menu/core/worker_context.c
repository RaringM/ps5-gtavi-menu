// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) RaringM
// What the menu shows about the moment: the info readout, the speedometer and what the player looks
// at. Read only.

#include "menu/core/worker_internal.h"
#include "menu/features/player/player.h"
#include "menu/features/teleport/teleport.h"
#include "menu/features/vehicle/vehicle.h"
#include "menu/features/visuals/visuals.h"

#pragma weak gtavi_menu_readings

GTAVI_SHARED float gtavi_read_speed_kmh(gtavi_worker_mem* m, const uint64_t entity[2]) {
  const float speed = bits_f32((uint32_t)GTAVI_ECALL0(m, GET_ENTITY_SPEED, entity, GTAVI_PLAIN));
  return speed >= 0.0f && speed < 600.0f ? speed * 3.6f : __builtin_nanf("");
}

// --- Info readout (menu_info.h). ---

#define GTAVI_INFO_PERIOD 5u          // ticks between readings
#define GTAVI_INFO_STREET_PERIOD 30u  // ticks between street lookups

// Read-only plain getters, only for the parts switched on; a reading that cannot be taken is
// unknown (a dash), never zero. Nothing is sampled, and the panel goes, when every part is off.
GTAVI_SHARED void gtavi_worker_info(gtavi_worker_mem* m) {
  const uint32_t want = gtavi_info_wanted(&m->core.theme);
  if (!want || m->release_all) {
    m->info_frames = 0;
    m->info.valid = 0;
    return;  // no refresh: the panel expires
  }
  if (m->info_frames++ % GTAVI_INFO_PERIOD == 0) {
    gtavi_info_readings* r = &m->info;
    uint64_t h[2];
    const int have = m->player_ped_global && *(void* const*)(uintptr_t)m->player_ped_global &&
                     gtavi_player_handle(m, h);
    r->valid &= GTAVI_INFO_STREET;  // the street stays until its next lookup
    m->info_samples++;
    if (!have) {
      r->valid = 0;
    } else {
      if ((want & GTAVI_INFO_SPEED) && GTAVI_NAT(m, GET_ENTITY_SPEED) &&
          GTAVI_NAT(m, GET_VEHICLE_PED_IS_USING)) {
        uint64_t v[2];
        gtavi_ped_vehicle(m, h, v);
        const uint64_t* e = (v[0] || v[1]) ? v : h;  // the vehicle in use, else on foot
        const float kmh = gtavi_read_speed_kmh(m, e);
        if (kmh == kmh) {
          r->speed_kmh = kmh;
          r->valid |= GTAVI_INFO_SPEED;
        }
      }
      if ((want & GTAVI_INFO_CLOCK) && GTAVI_NAT(m, GET_CLOCK_HOURS) &&
          GTAVI_NAT(m, GET_CLOCK_MINUTES)) {
        r->hours = gtavi_ret_i32(GTAVI_CALL0(m, GET_CLOCK_HOURS, GTAVI_PLAIN));
        r->minutes = gtavi_ret_i32(GTAVI_CALL0(m, GET_CLOCK_MINUTES, GTAVI_PLAIN));
        r->valid |= GTAVI_INFO_CLOCK;
      }
      if (want & GTAVI_INFO_FPS) {
        r->fps = gtavi_worker_fps(m);  // 0 = unknown (first window, just after a pause)
        if (r->fps) {
          r->valid |= GTAVI_INFO_FPS;
        }
      }
      if ((want & (GTAVI_INFO_POSITION | GTAVI_INFO_STREET | GTAVI_INFO_AREA)) &&
          GTAVI_NAT(m, GET_ENTITY_COORDS)) {
        float p[3];
        const int ok = gtavi_entity_xyz(m, h, p);
        const float x = p[0], y = p[1], z = p[2];
        if (ok) {
          r->xyz[0] = x;
          r->xyz[1] = y;
          r->xyz[2] = z;
        }
        if (ok && (want & GTAVI_INFO_AREA)) {
          const char* area = gtavi_worker_area_name(m, x, y, z);
          if (gtavi_str_copy(r->area, GTAVI_INFO_LINE, area)) {
            r->valid |= GTAVI_INFO_AREA;
          }
        }
        if (ok && (want & GTAVI_INFO_POSITION) && GTAVI_NAT(m, GET_ENTITY_HEADING)) {
          r->heading = bits_f32((uint32_t)GTAVI_ECALL0(m, GET_ENTITY_HEADING, h, GTAVI_PLAIN));
          r->valid |= GTAVI_INFO_POSITION;
        }
        if (ok && (want & GTAVI_INFO_STREET) && GTAVI_NAT(m, GET_STREET_NAME_AT_COORD) &&
            (m->info_frames - 1u) % GTAVI_INFO_STREET_PERIOD == 0) {
          uint64_t out[2] = {0, 0};  // written only when a path node is found
          m->world_call.args[0] = vec_xy(x, y);
          m->world_call.args[1] = vec_xy(z, 0.0f);
          m->world_call.args[2] = (uint64_t)(uintptr_t)&out[0];
          m->world_call.args[3] = (uint64_t)(uintptr_t)&out[1];
          gtavi_invoke(m, GTAVI_N_GET_STREET_NAME_AT_COORD, 4, GTAVI_PLAIN);
          const char* street = gtavi_worker_label_text(m, gtavi_street_label(m, (uint32_t)out[0]));
          r->valid &= ~GTAVI_INFO_STREET;
          if (street && street[0]) {
            gtavi_str_copy(r->street, GTAVI_INFO_LINE, street);
            r->valid |= GTAVI_INFO_STREET;
          }
        }
      }
    }
  }
  char lines[GTAVI_INFO_LINES][GTAVI_INFO_LINE];
  const int n = gtavi_info_compose(&m->core.theme, &m->info, lines);
  gtavi_menu_core_set_info(&m->core, (const char (*)[40])lines, n);
}

// The speedometer (menu_info.h): the speed of the vehicle the player DRIVES, never the player's
// own. Read through plain getters, only while the gauge is on; seat -1 must hold the player, as
// Horn Boost checks it. Not driving, or no player: HIDDEN. Driving with a speed that cannot be read
// (absent native, NaN, negative, 600 m/s or more): UNKNOWN.
GTAVI_SHARED GTAVI_OUTLINE void gtavi_worker_speedo(gtavi_worker_mem* m) {
  gtavi_speedo_reading* r = &m->speedo;
  if (!m->core.theme.speedo || m->release_all) {
    m->speedo_frames = 0;
    m->speedo_veh[0] = m->speedo_veh[1] = 0;
    r->state = GTAVI_SPEEDO_HIDDEN;
    if (m->release_all) {
      gtavi_menu_core_clear_speedo(&m->core);  // retirement: gone at once
    }
    return;  // switched off: no refresh, the gauge goes (the scene also checks the setting)
  }
  if (m->speedo_frames++ % GTAVI_SPEEDO_PERIOD == 0) {
    uint64_t h[2], v[2] = {0, 0}, d[2];
    uint32_t state = GTAVI_SPEEDO_HIDDEN;
    m->speedo_samples++;
    if (gtavi_player_ped_ptr(m) && m->entity_resolver && GTAVI_NAT(m, GET_VEHICLE_PED_IS_USING) &&
        GTAVI_NAT(m, GET_PED_IN_VEHICLE_SEAT) && gtavi_player_handle(m, h)) {
      gtavi_ped_vehicle(m, h, v);
      const uint8_t* car = (v[0] || v[1]) ? gtavi_entity_ptr(m, v) : 0;
      if (car && car[GTAVI_ENTITY_TYPE_OFFSET] == GTAVI_ENTITY_TYPE_VEHICLE) {
        gtavi_vehicle_driver(m, v, d);
        state = gtavi_same_veh(d, h) ? GTAVI_SPEEDO_UNKNOWN : GTAVI_SPEEDO_HIDDEN;
      }
    }
    if (state == GTAVI_SPEEDO_HIDDEN) {
      m->speedo_veh[0] = m->speedo_veh[1] = 0;  // getting in again starts afresh
    } else {
      if (!gtavi_same_veh(v, m->speedo_veh)) {
        m->speedo_veh[0] = v[0];  // another vehicle (or the first): the needle snaps to it
        m->speedo_veh[1] = v[1];
        r->vehicle++;
        r->max_kmh = 0.0f;
      }
      if (GTAVI_NAT(m, GET_ENTITY_SPEED)) {
        const float kmh = gtavi_read_speed_kmh(m, v);
        if (kmh == kmh) {
          r->kmh = kmh;
          r->max_kmh = r->kmh > r->max_kmh ? r->kmh : r->max_kmh;
          state = GTAVI_SPEEDO_VALID;
        }
      }
    }
    r->state = state;
  }
  gtavi_menu_core_set_speedo(&m->core, r);
}

// The flags of every slot the wheel shows: a request for a reading is made if any slot has it.
GTAVI_SHARED uint32_t gtavi_wheel_flags(const gtavi_menu_state* state) {
  uint32_t flags = 0;
  for (int i = 0; i < GTAVI_WHEEL_SLOTS; ++i) {
    const gtavi_menu_item* it = state->wheel_items[i];
    flags |= it ? it->flags : 0;
  }
  return flags;
}

// The wheel shows all slots together. Request the vehicle sample only if a visible slot needs
// one; the full menu readings below stay off while the wheel is open.
static int gtavi_wheel_vehicle_surface(const gtavi_menu_state* state) {
  const uint32_t flags = gtavi_wheel_flags(state);
  return !(flags & GTAVI_ITEM_WHEEL_VEHICLE) ? GTAVI_CONTEXT_CLOSED
         : (flags & GTAVI_ITEM_WHEEL_VCTL)   ? GTAVI_CONTEXT_CONTROLS
                                             : GTAVI_CONTEXT_VEHICLE;
}

// The waypoint natives dereference the HUD's waypoint state unchecked: same gates as teleport.
GTAVI_SHARED __attribute__((noinline)) void gtavi_waypoint_sample(gtavi_worker_mem* m) {
  m->waypoint_active = 0;
  if (GTAVI_NAT(m, IS_WAYPOINT_ACTIVE) && m->hud_init_guard && m->waypoint_state_ptr &&
      *(const volatile uint8_t*)(uintptr_t)m->hud_init_guard &&
      *(const volatile uint64_t*)(uintptr_t)m->waypoint_state_ptr) {
    m->waypoint_active = gtavi_ret_bool(GTAVI_CALL0(m, IS_WAYPOINT_ACTIVE, GTAVI_PLAIN));
  }
}

static void gtavi_invalidate_status(gtavi_readings* r) {
  r->valid = 0;
  r->veh_valid = 0;
  r->veh_fuel_valid = 0;
}

// The getters can span a character change, including reuse of the same handle.
static int gtavi_readings_still_current(gtavi_worker_mem* m) {
  uint64_t h[2];
  if (!gtavi_player_handle(m, h)) return 0;
  const uint64_t ped = gtavi_player_ped_ptr(m);
  return gtavi_played_is(m, ped, h) &&
         (!m->entity_resolver || (uintptr_t)gtavi_entity_ptr(m, h) == ped);
}

// Refresh on each surface's open edge and every GTAVI_READINGS_PERIOD frames thereafter.
GTAVI_SHARED void gtavi_worker_context(gtavi_worker_mem* m) {
  const int open = m->core.state.open ? 1 : 0;
  gtavi_readings* const r = &gtavi_menu_readings;
  // A handle can stop resolving between samples without a generation change.
  if (open && r &&
      (r->player_generation != m->played_identity.generation || !gtavi_played_ready(m))) {
    gtavi_invalidate_status(r);
  }
  const int surface = open            ? GTAVI_CONTEXT_LIST
                      : m->menu_wheel ? gtavi_wheel_vehicle_surface(&m->core.state)
                                      : GTAVI_CONTEXT_CLOSED;
  const int opened = surface && surface != m->context_prev_open;
  m->context_prev_open = surface;
  if (!surface && !gtavi_veh_toggles_on(m) && !gtavi_ghost_follows(m) &&
      !m->aim_diag_enabled) {
    m->cur_veh_known = 0;
    m->context_frames = 0;
    return;
  }
  // Recheck the displayed vehicle on the same tick as a deliberate selection.
  if (opened || m->veh_speed_press || (m->veh_gravity_requested && !m->veh_gravity.applied)) {
    m->context_frames = 1;  // sample now; the period counts from here
  } else if (m->context_frames++ % GTAVI_READINGS_PERIOD != 0) {
    return;
  }
  uint64_t h[2];
  if (!m->player_ped_global || !*(void* const*)(uintptr_t)m->player_ped_global ||
      !GTAVI_NAT(m, GET_VEHICLE_PED_IS_USING) ||
      (m->menu_wheel && m->entity_resolver && !m->played_identity.coherent) ||
      !gtavi_player_handle(m, h)) {
    m->cur_veh[0] = 0;
    m->cur_veh[1] = 0;
    m->cur_veh_known = 0;
    m->ui_player_xyz_tick = 0;  // no player: no position
    if (r) gtavi_invalidate_status(r);
    return;
  }
  m->context_samples++;
  gtavi_ped_vehicle(m, h, m->cur_veh);
  m->cur_veh_known = 1;
  // Sample the next choice independently of any pending selection or release.
  const uint8_t* e =
      surface && m->entity_resolver && m->veh_speed_lookup_fn && (m->cur_veh[0] || m->cur_veh[1])
          ? gtavi_entity_ptr(m, m->cur_veh)
          : 0;
  if (e && e[GTAVI_ENTITY_TYPE_OFFSET] != GTAVI_ENTITY_TYPE_VEHICLE) e = 0;
  m->veh_gravity_shown_entity = (uintptr_t)e;
  m->veh_gravity_shown_id = e ? *(const uint32_t*)(e + GTAVI_ENTITY_ID_OFFSET) : 0;
  m->veh_gravity_shown_generation = m->played_identity.generation;
  if (!open) {
    if (surface) {
      m->wheel_vehicle =
          (gtavi_wheel_vehicle){{m->cur_veh[0], m->cur_veh[1]}, m->played_identity.generation};
    }
    return;
  }
  gtavi_waypoint_sample(m);
  if (!r) {
    return;
  }
  const int current = gtavi_played_ready(m) && gtavi_played_is(m, gtavi_player_ped_ptr(m), h);
  if (current) {
    const int32_t hp = gtavi_ret_i32(GTAVI_ECALL0(m, GET_ENTITY_HEALTH, h, GTAVI_PLAIN));
    const int32_t max = gtavi_ret_i32(GTAVI_ECALL0(m, GET_PED_MAX_HEALTH, h, GTAVI_PLAIN));
    r->health = hp;
    r->health_max = max;
    r->health_pct =
        (max > 0 && hp > 0) ? (hp >= max ? 100 : (int32_t)((int64_t)hp * 100 / max)) : 0;
    r->wanted = gtavi_ret_i32(GTAVI_ECALL0(m, GET_PLAYER_WANTED_LEVEL, h, GTAVI_PLAIN));
    r->wanted_state = gtavi_wanted_sample(m, h, r->wanted);
  }
  gtavi_worker_player_xyz(m, h);
  if (current) {
    gtavi_vehicle_readings(m, r);
    gtavi_breath_readings(m, h, r);
  }
  if (!current || !gtavi_readings_still_current(m)) {
    gtavi_invalidate_status(r);
    return;
  }
  r->valid = 1;
  r->player_generation = m->played_identity.generation;
}
