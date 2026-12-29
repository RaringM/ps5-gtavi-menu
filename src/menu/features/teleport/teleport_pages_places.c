// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) RaringM
// Teleport > Places: distances, the detail card and the Nearest view.

#include "teleport_pages_places.h"
#include "menu/ui/menu_catalog.h"

#include "generated/catalog_places.h"
#include "menu/core/worker_access.h"
#include "menu/features/teleport/teleport.h"
#include "menu/ui/menu_format.h"

// Freestanding (no libm in the worker blob): one SSE square root.
static float place_sqrt(float v) {
  float r;
  __asm__("sqrtss %1, %0" : "=x"(r) : "x"(v));
  return r;
}

// The compass direction of a horizontal offset (world +X east, +Y north, as the map), by octant;
// NULL within 5 m, where a direction means nothing. tan(22.5 degrees) splits the octants.
const char* gtavi_place_direction(float dx, float dy) {
  const float ax = dx < 0.0f ? -dx : dx;
  const float ay = dy < 0.0f ? -dy : dy;
  if (ax * ax + ay * ay < 25.0f) {
    return 0;
  }
  const float t = 0.41421356f;
  if (ax < ay * t) {
    return dy > 0.0f ? "North" : "South";
  }
  if (ay < ax * t) {
    return dx > 0.0f ? "East" : "West";
  }
  return dy > 0.0f ? (dx > 0.0f ? "Northeast" : "Northwest")
                   : (dx > 0.0f ? "Southeast" : "Southwest");
}
static void place_distance_put(char* text, int cap, float d, void* user) {
  gtavi_writer w;
  gtavi_writer_init(&w, text, cap);
  gtavi_put_distance(&w, d, gtavi_units_imperial(user));
}
static float place_d2(uint32_t i, const float me[3]) {
  const float dx = gtavi_place_xyz[i][0] - me[0];
  const float dy = gtavi_place_xyz[i][1] - me[1];
  const float dz = gtavi_place_xyz[i][2] - me[2];
  return dx * dx + dy * dy + dz * dz;
}

int gtavi_place_distance_field(gtavi_detail* out, const float xyz[3], void* user) {
  float me[3];
  if (!gtavi_place_player_xyz(user, me)) {
    return 0;
  }
  const float dx = xyz[0] - me[0];
  const float dy = xyz[1] - me[1];
  const float dz = xyz[2] - me[2];
  char text[12];
  place_distance_put(text, (int)sizeof(text), place_sqrt(dx * dx + dy * dy + dz * dz), user);
  gtavi_detail_field_add(out, "Distance", text);
  const char* dir = gtavi_place_direction(dx, dy);
  if (dir) {
    gtavi_detail_word_add(out, "Direction", dir);
  }
  return 1;
}

void gtavi_place_position_field(gtavi_detail* out, const float xyz[3], int has_height) {
  char v[GTAVI_DETAIL_VALUE];
  gtavi_writer w;
  gtavi_writer_init(&w, v, (int)sizeof(v));
  for (int i = 0; i < (has_height ? 3 : 2); ++i) {
    if (!(xyz[i] > -1000000.0f && xyz[i] < 1000000.0f)) {
      return;  // omit an out-of-range position rather than truncate a coordinate
    }
    if (i) {
      gtavi_put(&w, ", ");
    }
    gtavi_put_int(&w, (int32_t)xyz[i]);
  }
  gtavi_detail_field_add(out, "Position", v);
}

static const float* place_fields(const gtavi_catalog_entry* e, gtavi_detail* out, void* user) {
  if (!e || e < gtavi_place_entries || e >= gtavi_place_entries + GTAVI_PLACE_COUNT) {
    return 0;  // not one of the place catalog's own entries
  }
  const uint32_t i = (uint32_t)(e - gtavi_place_entries);
  if (e->category < GTAVI_PLACE_CLASS_COUNT) {
    gtavi_detail_text(out, 0, gtavi_place_classes[e->category].name, 0);
  }
  gtavi_place_distance_field(out, gtavi_place_xyz[i], user);
  return gtavi_place_xyz[i];
}

int gtavi_drive_place_detail(const gtavi_catalog_entry* e, gtavi_detail* out, void* user) {
  const float* xyz = place_fields(e, out, user);
  if (!xyz) {
    return 0;
  }
  gtavi_place_position_field(out, xyz, 1);
  return 1;
}

int gtavi_place_detail(const gtavi_catalog_entry* e, gtavi_detail* out, void* user) {
  if (!place_fields(e, out, user)) {
    return 0;
  }
  gtavi_detail_text(out, 0, 0, "Arrives at the recorded spot, often just outside the building.");
  return 1;
}

// A ring of row values: a page builds at most GTAVI_SCENE_ROWS rows a frame, each keeping its
// pointer until the scene copies it.
#define PLACE_META_RING 32u
const char* gtavi_place_meta(const gtavi_catalog_entry* e, void* user) {
  float me[3];
  if (!e || e < gtavi_place_entries || e >= gtavi_place_entries + GTAVI_PLACE_COUNT ||
      !gtavi_place_player_xyz(user, me)) {
    return 0;
  }
  static char ring[PLACE_META_RING][12];
  static uint32_t next;
  char* t = ring[next++ % PLACE_META_RING];
  place_distance_put(t, 12, place_sqrt(place_d2((uint32_t)(e - gtavi_place_entries), me)), user);
  return t;
}

#define PLACE_NEAR_BANDS 6
static const float k_near_limit[2][PLACE_NEAR_BANDS - 1] = {
    {250.0f, 1000.0f, 3000.0f, 6000.0f, 10000.0f},
    {402.336f, 1609.344f, 3218.688f, 6437.376f, 9656.064f}};  // 0.25, 1, 2, 4, 6 miles
static const char* const k_near_names[2][PLACE_NEAR_BANDS] = {
    {"Within 250 m", "250 m to 1 km", "1 to 3 km", "3 to 6 km", "6 to 10 km", "Farther than 10 km"},
    {"Within 0.25 mi", "0.25 to 1 mi", "1 to 2 mi", "2 to 4 mi", "4 to 6 mi", "Farther than 6 mi"}};
static gtavi_catalog_category s_near_cats[PLACE_NEAR_BANDS];
static uint16_t s_near_order[GTAVI_PLACE_COUNT];
static float s_near_d2[GTAVI_PLACE_COUNT];  // squared distance at the last build
gtavi_catalog_view gtavi_place_views[GTAVI_PLACE_VIEWS] = {
    {.name = "Nearest", .categories = s_near_cats, .order = s_near_order, .ranked = 1}};

void gtavi_place_views_open(void* user) {
  gtavi_catalog_view* v = &gtavi_place_views[0];
  float me[3];
  v->category_count = 0;
  v->order_count = 0;
  if (!gtavi_place_player_xyz(user, me)) {
    return;  // no fresh read: empty (the page says so) until gtavi_place_views_tick fills it
  }
  // Every place nearest first, then cut into bands. Each distance is computed once and a Shell sort
  // (Ciura gaps) orders them. It runs on the game thread at each open: a few thousand comparisons,
  // where an insertion sort would need well over a hundred thousand.
  for (uint32_t i = 0; i < GTAVI_PLACE_COUNT; ++i) {
    s_near_d2[i] = place_d2(i, me);
    s_near_order[i] = (uint16_t)i;
  }
  static const uint16_t k_gaps[] = {701, 301, 132, 57, 23, 10, 4, 1};
  for (uint32_t g = 0; g < sizeof(k_gaps) / sizeof(k_gaps[0]); ++g) {
    const uint32_t gap = k_gaps[g];
    for (uint32_t i = gap; i < GTAVI_PLACE_COUNT; ++i) {
      const uint16_t x = s_near_order[i];
      uint32_t j = i;
      while (j >= gap && s_near_d2[s_near_order[j - gap]] > s_near_d2[x]) {
        s_near_order[j] = s_near_order[j - gap];
        j -= gap;
      }
      s_near_order[j] = x;
    }
  }
  const int u = gtavi_units_imperial(user) ? 1 : 0;
  uint32_t at = 0;
  for (uint32_t k = 0; k < PLACE_NEAR_BANDS; ++k) {
    const uint32_t first = at;
    const float lim = k + 1 < PLACE_NEAR_BANDS ? k_near_limit[u][k] : 3.0e38f;
    while (at < GTAVI_PLACE_COUNT && s_near_d2[s_near_order[at]] < lim * lim) {
      ++at;
    }
    if (at > first) {
      s_near_cats[v->category_count++] =
          (gtavi_catalog_category){.name = k_near_names[u][k], .first = first, .count = at - first};
    }
  }
  v->order_count = at;
}

void gtavi_place_views_tick(void* user) {
  if (!gtavi_place_views[0].category_count) {
    gtavi_place_views_open(user);  // only an empty view is built here: nothing shown moves
  }
}
