// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) RaringM
// Teleport > Dive Sites and World > Activities: rows over the game's treasure charter positions.

#include "menu/features/teleport/teleport_pages_activities.h"
#include "menu/features/menu_pages.h"
#include "menu/features/teleport/teleport_pages_places.h"
#include "menu/features/teleport/teleport_pages_stunts.h"
#include "menu/ui/menu_catalog.h"

// Teleport > Dive Sites (catalog_dives.h, generated from the game's treasure charter report): the
// charter boat's three positions, the trench descent's two waypoints and the four treasure anchors.
//
// Cross asks for the water surface above the point. One arrival was on the seabed with the same
// request, most likely because the trip's safe placement found ground to stand on, so the text
// promises neither. The boat and the treasure are there only while the charter runs. The card gives
// the depth.
#include "generated/catalog_dives.h"  // static tables for this file only
#include "menu/core/worker_access.h"
#include "menu/ui/menu_format.h"
#define DIVE_SURFACE_Z 1.0f
static int32_t dive_index(const gtavi_catalog_entry* e) {
  return (e && e >= gtavi_dive_entries && e < gtavi_dive_entries + GTAVI_DIVE_COUNT)
             ? (int32_t)(e - gtavi_dive_entries)
             : -1;
}
static void dive_activate(const gtavi_catalog_entry* e, void* user) {
  const int32_t i = dive_index(e);
  if (i >= 0) {
    gtavi_teleport_to_coord((gtavi_worker_mem*)user, gtavi_dive_xyz[i][0], gtavi_dive_xyz[i][1],
                            DIVE_SURFACE_Z);
  }
}
// "31 m" ("100 ft" in Imperial units): how far under the surface an underwater point is authored,
// rounded; "" at the surface.
static int dive_depth_text(int32_t i, char* buf, int cap, void* user) {
  const float z = gtavi_dive_xyz[i][2];
  if (z > -1.0f || cap < 8) {
    buf[0] = 0;
    return 0;
  }
  gtavi_writer w;
  gtavi_writer_init(&w, buf, cap);
  gtavi_put_distance(&w, -z, gtavi_units_imperial(user));
  return w.len;
}
static const char* dive_meta(const gtavi_catalog_entry* e, void* user) {
  static char ring[8][8];
  static uint32_t next;
  const int32_t i = dive_index(e);
  char* t = ring[next++ % 8u];
  return i >= 0 && dive_depth_text(i, t, (int)sizeof(ring[0]), user) ? t : 0;
}
static int dive_detail(const gtavi_catalog_entry* e, gtavi_detail* d, void* user) {
  const int32_t i = dive_index(e);
  if (i < 0) {
    return 0;
  }
  gtavi_detail_text(d, 0, gtavi_dive_classes[e->category].name, 0);
  gtavi_place_distance_field(d, gtavi_dive_xyz[i], user);
  char depth[8];
  if (dive_depth_text(i, depth, (int)sizeof(depth), user)) {
    gtavi_detail_field_add(d, "Depth", depth);
  }
  static const char* const k_body[3] = {
      "Where the charter boat waits; it is there only while the charter runs. "
      "Teleports you there; you may land on the seabed.",
      "A waypoint of the charter's trench descent. Teleports you above it; you may land on the "
      "seabed.",
      "Where the charter places this find; it is there only while the charter runs. Teleports you "
      "above it; you may land on the seabed."};
  gtavi_detail_text(d, 0, 0, k_body[gtavi_dive_kind[i] < 3 ? gtavi_dive_kind[i] : 0]);
  return 1;
}
GTAVI_SHARED const gtavi_catalog k_dive_catalog = {.title = "Dive Sites",
                                                   .categories = gtavi_dive_classes,
                                                   .category_count = GTAVI_DIVE_CLASS_COUNT,
                                                   .entries = gtavi_dive_entries,
                                                   .entry_count = GTAVI_DIVE_COUNT,
                                                   .activate = dive_activate,
                                                   .unavailable = gtavi_trip_entry_busy,
                                                   .verb = "Teleport",
                                                   .category_hint = "Kind",
                                                   .page_id = 0x3c00,
                                                   .strings = gtavi_dive_strings,
                                                   .detail = dive_detail,
                                                   .meta = dive_meta};
// World > Activities (worker gtavi_worker_course): the menu's own timed courses over positions from
// the game's data. The Trench Dive runs the charter's two trench waypoints and its four salvage
// anchors in order, starting from the Trench Mooring. The points were not checked as arrival
// points: the course works wherever the player can swim to them. Best times last for this session
// only.
#define COURSE_TRENCH_ID 1
static const char k_trench_name[] = "Trench Dive";
_Static_assert(sizeof(k_trench_name) - 1 <= GTAVI_COURSE_NAME_BYTES,
               "the course name fits its toasts");
static int32_t g_course_zero;
static void course_trench_def(gtavi_course_def* d) {
  volatile uint32_t* w = (volatile uint32_t*)d;  // no memset in the blob
  for (unsigned i = 0; i < sizeof *d / sizeof(uint32_t); ++i) {
    w[i] = 0;
  }
  d->id = COURSE_TRENCH_ID;
  d->name = k_trench_name;
  d->timeout_ms = 600000u;
  for (int32_t i = 3; i < 9; ++i) {  // Trench Approach 1, 2, then the four treasure sites
    for (int32_t k = 0; k < 3; ++k) {
      d->pts[d->count][k] = gtavi_dive_xyz[i][k];
    }
    d->count++;
  }
}
static void course_trench_press(int row, int32_t value, void* user) {
  (void)row;
  (void)value;
  gtavi_course_def d;
  course_trench_def(&d);
  if (!gtavi_course_start(user, &d) && user) {
    gtavi_menu_core_toast(gtavi_core_of(user), GTAVI_TOAST_ERROR,
                          "Trench Dive: the course is not valid");
  }
}
static void course_go_start(int row, int32_t value, void* user) {
  (void)row;
  (void)value;
  if (user) {
    gtavi_teleport_to_coord((gtavi_worker_mem*)user, gtavi_dive_xyz[2][0], gtavi_dive_xyz[2][1],
                            DIVE_SURFACE_Z);
  }
}
static const char* course_trench_describe(const gtavi_menu_item* it, void* user) {
  (void)it;
  const gtavi_worker_mem* m = (const gtavi_worker_mem*)user;
  return m && gtavi_course_of(user)->state == GTAVI_COURSE_RUNNING
             ? "Running. Swim to each checkpoint in order; Next shows how far and how deep. Cross "
               "stops."
             : 0;
}
static int course_next_text(int32_t value, char* buf, int cap, void* user) {
  (void)value;
  const gtavi_worker_mem* m = (const gtavi_worker_mem*)user;
  const gtavi_course* c = m ? gtavi_course_of(user) : 0;
  if (!c || c->state != GTAVI_COURSE_RUNNING) {
    return gtavi_tr_copy(buf, cap,
                         c && c->state == GTAVI_COURSE_COMPLETE ? "Finished" : "Not running");
  }
  gtavi_format_opts plain = {0};
  int n = gtavi_format_number(buf, cap, c->done + 1, GTAVI_FMT_INT, 0, 0, &plain);
  n += gtavi_tr_copy(buf + n, cap - n, " of ");
  n += gtavi_format_number(buf + n, cap - n, c->def.count, GTAVI_FMT_INT, 0, 0, &plain);
  if (!c->to_next_valid) {
    return n;
  }
  n += gtavi_str_copy(buf + n, cap - n, ": ");
  return n + gtavi_course_distance_text(c->to_next_m, c->to_next_up, buf + n, cap - n);
}
static int course_time_text(int32_t value, char* buf, int cap, void* user) {
  (void)value;
  const gtavi_worker_mem* m = (const gtavi_worker_mem*)user;
  const gtavi_course* c = m ? gtavi_course_of(user) : 0;
  if (!c || (c->state != GTAVI_COURSE_RUNNING && c->state != GTAVI_COURSE_COMPLETE)) {
    return gtavi_str_copy(buf, cap, "-");
  }
  return gtavi_course_time_text(c->elapsed_ms, buf, cap);
}
static int course_best_text(int32_t value, char* buf, int cap, void* user) {
  (void)value;
  const gtavi_worker_mem* m = (const gtavi_worker_mem*)user;
  if (!m || gtavi_course_of(user)->best_id != COURSE_TRENCH_ID || !gtavi_course_of(user)->best_ms) {
    return gtavi_tr_copy(buf, cap, "None yet");
  }
  return gtavi_course_time_text(gtavi_course_of(user)->best_ms, buf, cap);
}
static const gtavi_menu_item k_activities_items[] = {
    GTAVI_SECTION("Trench Dive"),
    {GTAVI_ACTION_F("Go to the Start", course_go_start), .id = 0x2402, .needs = GTAVI_ARM_NEVER,
     .verb = "Teleport", .unavailable = gtavi_trip_busy, .flags = GTAVI_ITEM_EXPERIMENTAL,
     .desc = "Teleports you to the Trench Mooring at the surface, where the dive starts."},
    {GTAVI_ACTION_F("Start the Trench Dive", course_trench_press), .id = 0x2401,
     .needs = GTAVI_ARM_NEVER, .verb = "Start", .op = gtavi_course_op, .cancel = gtavi_course_stop,
     .describe = course_trench_describe, .flags = GTAVI_ITEM_EXPERIMENTAL,
     .desc = "Six checkpoints down the trench to the treasure sites, about 200 m and 31 m deep, in "
             "10 minutes. The clock starts now; a checkpoint counts within 4 m."},
    {GTAVI_INFO_F("Next Checkpoint", &g_course_zero, course_next_text), .id = 0x2403,
     .needs = GTAVI_ARM_NEVER, .flags = GTAVI_ITEM_EXPERIMENTAL,
     .desc = "Which checkpoint is next, how far away it is in a straight line and how far up or "
             "down."},
    {GTAVI_INFO_F("Time", &g_course_zero, course_time_text), .id = 0x2404, .needs = GTAVI_ARM_NEVER,
     .flags = GTAVI_ITEM_EXPERIMENTAL,
     .desc = "The run's time in real seconds: slow motion does not slow it, and a pause adds "
             "almost nothing."},
    {GTAVI_INFO_F("Best Time", &g_course_zero, course_best_text), .id = 0x2405,
     .needs = GTAVI_ARM_NEVER, .flags = GTAVI_ITEM_EXPERIMENTAL,
     .desc = "Your best finish since the menu started. Not saved yet."},
};
GTAVI_SHARED const gtavi_menu_page g_activities_page = {
    GTAVI_PAGE_F("Activities", k_activities_items), .id = 0x2400, .crumb = "Activities",
    .hidden = gtavi_rows_hidden};
// Teleport > Activity Spots: the activity catalogs on a page of their own. Row ids must not change:
// pins, Favorites and remembered selections are stored by id.
static const gtavi_menu_item k_activity_spots_items[] = {
    // Stunt Spots (teleport_pages_stunts.c): the game's own jump, bridge and base-jump
    // sites.
    {GTAVI_CATALOG_ITEM_F("Stunt Spots", &gtavi_stunt_catalog), .id = 0x030a,
     .desc =
         "Jumps, bridges to fly under and base jumps, by category. Arrival spots are not checked "
         "yet. Some base jumps may start in the air; the menu gives no parachute."},
    {GTAVI_CATALOG_ITEM_F("Dive Sites", &k_dive_catalog), .id = 0x030d,
     .desc =
         "Where the treasure charter goes: its boats, the trench descent and the treasure, off Key "
         "Lento and in the Atlantic. You may land on the seabed."},
};
GTAVI_SHARED const gtavi_menu_page g_activity_spots_page = {
    GTAVI_PAGE_F("Activity Spots", k_activity_spots_items), .id = 0x2b00,
    .crumb = "Activity Spots"};
