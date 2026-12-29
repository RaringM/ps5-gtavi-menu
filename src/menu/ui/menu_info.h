// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) RaringM
#pragma once

#include "menu_format.h"
#include "menu_overlay.h"
#include "menu_theme.h"

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

// The info display: an optional small panel in a corner with live readings (speed, coordinates and
// heading, street). It is off by default; each part has its own switch (Appearance > Components >
// Info Display, or info_speed, info_position, info_street in menu-theme.ini). It shows with the
// menu open or closed.
//
// The worker reads only the parts that are on (gtavi_info_wanted), formats them here and refreshes
// the panel every tick (gtavi_menu_core_set_info). Without a refresh the panel goes after
// GTAVI_INFO_TTL steps, and unloading clears it.

enum {
  GTAVI_INFO_SPEED = 1u,
  GTAVI_INFO_POSITION = 2u,
  GTAVI_INFO_STREET = 4u,
  GTAVI_INFO_CLOCK = 8u,
  GTAVI_INFO_AREA = 16u,
  GTAVI_INFO_FPS = 32u,
};

typedef struct {
  uint32_t valid;   // GTAVI_INFO_* bits: which readings below are known now
  float speed_kmh;  // the vehicle in use, else the player
  float xyz[3];     // the player (game units)
  float heading;    // radians, as GET_ENTITY_HEADING reports it (0 = north, counter-clockwise)
  char street[GTAVI_INFO_LINE];
  int32_t hours, minutes;      // the game clock
  char area[GTAVI_INFO_LINE];  // the nearest named area (catalog_areas.c)
  uint32_t fps;                // frames per second over the last full window
} gtavi_info_readings;

// gtavi_info_wanted: the parts the player switched on (GTAVI_INFO_* bits). gtavi_info_compose: the
// panel's lines for these parts, in the order speed, position, street; a part that is not known now
// reads as a dash, never as zero. Returns the count.

static inline uint32_t gtavi_info_wanted(const gtavi_menu_theme* t) {
  return t ? ((t->info_speed ? GTAVI_INFO_SPEED : 0u) |
              (t->info_position ? GTAVI_INFO_POSITION : 0u) |
              (t->info_street ? GTAVI_INFO_STREET : 0u) | (t->info_clock ? GTAVI_INFO_CLOCK : 0u) |
              (t->info_area ? GTAVI_INFO_AREA : 0u) | (t->info_fps ? GTAVI_INFO_FPS : 0u))
           : 0u;
}

static inline int32_t gtavi_info_round(float f) {
  if (!(f == f) || f > 2.0e9f || f < -2.0e9f) {
    return 0;
  }
  return (int32_t)(f < 0 ? f - 0.5f : f + 0.5f);
}

static inline int gtavi_info_compose(const gtavi_menu_theme* t, const gtavi_info_readings* r,
                                     char lines[GTAVI_INFO_LINES][GTAVI_INFO_LINE]) {
  const uint32_t want = gtavi_info_wanted(t);
  const uint32_t have = r ? r->valid : 0u;
  int n = 0;
  if (want & GTAVI_INFO_SPEED) {
    gtavi_writer o;
    gtavi_writer_init(&o, lines[n], GTAVI_INFO_LINE);
    // Unknown is a dash, never zero.
    gtavi_put_speed(&o, (have & GTAVI_INFO_SPEED) ? r->speed_kmh : __builtin_nanf(""), t->units);
    ++n;
  }
  if (want & GTAVI_INFO_POSITION) {
    gtavi_writer o;
    gtavi_writer_init(&o, lines[n], GTAVI_INFO_LINE);
    if (have & GTAVI_INFO_POSITION) {
      gtavi_put(&o, "X ");
      gtavi_put_int(&o, gtavi_info_round(r->xyz[0]));
      gtavi_put(&o, "  Y ");
      gtavi_put_int(&o, gtavi_info_round(r->xyz[1]));
      gtavi_put(&o, "  Z ");
      gtavi_put_int(&o, gtavi_info_round(r->xyz[2]));
      // Compass: the game's heading turns counter-clockwise from north.
      float h = r->heading * (180.0f / 3.14159265f);
      if (!(h == h)) {
        h = 0.0f;
      }
      int32_t deg = gtavi_info_round(h) % 360;
      deg = deg < 0 ? deg + 360 : deg;
      const int32_t bearing = (360 - deg) % 360;  // clockwise, as a compass reads
      static const char* const k_dir[8] = {"N", "NE", "E", "SE", "S", "SW", "W", "NW"};
      gtavi_put(&o, "  ");
      gtavi_put_tr(&o, k_dir[((bearing + 22) % 360) / 45]);
    } else {
      gtavi_put(&o, "\xe2\x80\x94");
    }
    ++n;
  }
  if (want & GTAVI_INFO_STREET) {
    gtavi_writer o;
    gtavi_writer_init(&o, lines[n], GTAVI_INFO_LINE);
    gtavi_put(&o, (have & GTAVI_INFO_STREET) && r->street[0] ? r->street : "\xe2\x80\x94");
    ++n;
  }
  if (want & GTAVI_INFO_AREA) {
    // The nearest named area's label anchor, not a boundary test: "Near" says so.
    gtavi_writer o;
    gtavi_writer_init(&o, lines[n], GTAVI_INFO_LINE);
    if ((have & GTAVI_INFO_AREA) && r->area[0]) {
      const gtavi_arg area = gtavi_arg_raw(r->area, GTAVI_RAW_DISPLAY_NAME);
      gtavi_put_fmt(&o, "Near {0}", &area, 1);
    } else {
      gtavi_put(&o, "\xe2\x80\x94");
    }
    ++n;
  }
  if (want & GTAVI_INFO_CLOCK) {  // "14:05", or "2:05 pm" with the 12-hour clock setting
    gtavi_writer o;
    gtavi_writer_init(&o, lines[n], GTAVI_INFO_LINE);
    if ((have & GTAVI_INFO_CLOCK) && r->hours >= 0 && r->hours < 24 && r->minutes >= 0 &&
        r->minutes < 60) {
      const int32_t h = t->clock24 ? r->hours : (r->hours % 12 ? r->hours % 12 : 12);
      if (t->clock24 && h < 10) {
        gtavi_put(&o, "0");
      }
      gtavi_put_int(&o, h);
      gtavi_put(&o, r->minutes < 10 ? ":0" : ":");
      gtavi_put_int(&o, r->minutes);
      if (!t->clock24) {
        gtavi_put(&o, r->hours < 12 ? " am" : " pm");
      }
    } else {
      gtavi_put(&o, "\xe2\x80\x94");
    }
    ++n;
  }
  if (want & GTAVI_INFO_FPS) {
    gtavi_writer o;
    gtavi_writer_init(&o, lines[n], GTAVI_INFO_LINE);
    if ((have & GTAVI_INFO_FPS) && r->fps) {
      gtavi_put_int(&o, (int32_t)r->fps);
    } else {
      gtavi_put(&o, "\xe2\x80\x94");
    }
    gtavi_put(&o, " FPS");
    ++n;
  }
  return n;
}

// --- Speedometer ---
// An optional dial (Appearance > Components > Speedometer, menu-theme.ini `speedometer`), off by
// default and shown only while the player drives. The worker reads the vehicle's speed
// (gtavi_speedo_reading, menu_overlay.h) every GTAVI_SPEEDO_PERIOD ticks and refreshes the dial
// every tick (gtavi_menu_core_set_speedo). Without a refresh it goes after GTAVI_INFO_TTL steps,
// and unloading clears it.
//
// The info display's Speed line is separate: on foot it shows the player's own speed, which the
// dial never does. The presenter draws the dial (hud_speedo.c) and moves the needle in real time
// between readings.

#define GTAVI_SPEEDO_PERIOD 2u  // ticks between readings

// The dial's scale in display units: full scale, numbered step and minor ticks per step (at most
// 7 numerals, so they stay legible at the normal size).
typedef struct {
  int32_t max;
  int32_t step;
  int32_t minor;
} gtavi_speedo_dial;

// A speed in the user's units (Behaviour > Units): km/h, or mph when imperial.
static inline float gtavi_speedo_units(const gtavi_menu_theme* t, float kmh) {
  return t && t->units ? kmh * GTAVI_KMH_TO_MPH : kmh;
}

// The smallest range that keeps `peak` (in display units) below 95 % of full scale. Ordinary cars
// stay on the first one. A faster vehicle steps up and stays there until the vehicle changes,
// because the peak only grows within one vehicle, so the dial never goes back and forth.
static inline gtavi_speedo_dial gtavi_speedo_range(int imperial, float peak) {
  static const int16_t k[2][4][3] = {
      {{240, 40, 4}, {360, 60, 3}, {600, 100, 5}, {1000, 200, 4}},  // km/h
      {{150, 30, 3}, {240, 40, 4}, {360, 60, 3}, {600, 100, 5}},    // mph
  };
  const int u = imperial ? 1 : 0;
  int i = 0;
  while (i < 3 && peak > 0.95f * (float)k[u][i][0]) {
    ++i;
  }
  gtavi_speedo_dial d = {k[u][i][0], k[u][i][1], k[u][i][2]};
  return d;
}

// The digital readout: the rounded speed in the user's units ("0" when stopped), or a dash when
// the reading is unknown or hidden (never "0"). Returns the length; `out` holds at least 8 bytes.
static inline int gtavi_speedo_digits(const gtavi_menu_theme* t, const gtavi_speedo_reading* r,
                                      char out[8]) {
  gtavi_writer o;
  gtavi_writer_init(&o, out, 8);
  if (r && r->state == GTAVI_SPEEDO_VALID) {
    int32_t v = gtavi_info_round(gtavi_speedo_units(t, r->kmh < 0 ? 0 : r->kmh));
    gtavi_put_int(&o, v > 9999 ? 9999 : (v < 0 ? 0 : v));
  } else {
    gtavi_put(&o, "\xe2\x80\x94");
  }
  return o.len;
}

#ifdef __cplusplus
}
#endif
