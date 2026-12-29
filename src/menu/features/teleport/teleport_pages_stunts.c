// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) RaringM
// Teleport > Stunt Spots: the catalog's card and the Time a Take row.

#include "teleport_pages_stunts.h"
#include "menu/ui/menu_catalog.h"

#include "generated/catalog_stunts.h"
#include "menu/core/worker_access.h"
#include "menu/features/teleport/teleport.h"
#include "menu/features/vehicle/vehicle.h"
#include "teleport_pages_places.h"  // the distance field

static int32_t stunt_index(const gtavi_catalog_entry* e) {
  return (e && e >= gtavi_stunt_entries && e < gtavi_stunt_entries + GTAVI_STUNT_COUNT)
             ? (int32_t)(e - gtavi_stunt_entries)
             : -1;
}

static void stunt_activate(const gtavi_catalog_entry* e, void* user) {
  const int32_t i = stunt_index(e);
  if (i >= 0) {
    const float* p = gtavi_stunt_xyz[i];
    gtavi_teleport_to_coord((gtavi_worker_mem*)user, p[0], p[1], p[2]);
  }
}

static const char* stunt_label_text(uint32_t hash, void* user) {
  return gtavi_worker_label_text((gtavi_worker_mem*)user, hash);
}

static int stunt_sort_key(uint32_t hash, uint8_t* key, void* user) {
  return gtavi_worker_sort_key((gtavi_worker_mem*)user, hash, key);
}

static int stunt_detail(const gtavi_catalog_entry* e, gtavi_detail* out, void* user) {
  const int32_t i = stunt_index(e);
  if (i < 0) {
    return 0;
  }
  if (e->category < GTAVI_STUNT_CLASS_COUNT) {
    gtavi_detail_text(out, 0, gtavi_stunt_classes[e->category].name, 0);
  }
  gtavi_place_distance_field(out, gtavi_stunt_xyz[i], user);
  const uint32_t challenge = gtavi_stunt_challenge[i];
  const char* text = challenge ? gtavi_worker_label_text((gtavi_worker_mem*)user, challenge) : 0;
  gtavi_detail_text(
      out, 0, 0,
      text ? text : "Teleports to where the stunt is; the exact arrival spot is not checked.");
  return 1;
}

// --- Time a Take.

static char s_take_text[48];
// The worker's take status as the row's operation state ("Landed after 2.4 s in the air").
void gtavi_stunt_take_op(const void* status, void* op) {
  const gtavi_take_status* t = (const gtavi_take_status*)status;
  gtavi_op_state* out = (gtavi_op_state*)op;
  switch (t->state) {
    case GTAVI_TAKE_ARMED:
      out->status = GTAVI_STATUS_PENDING;
      out->text = t->same_vehicle ? "Armed: take off when ready" : "Armed on another vehicle";
      break;
    case GTAVI_TAKE_AIRBORNE:
      out->status = GTAVI_STATUS_LOADING;  // no progress value: the landing is not known yet
      out->text = "In the air";
      break;
    case GTAVI_TAKE_LANDED: {
      char secs[12];
      gtavi_writer sw;
      gtavi_writer_init(&sw, secs, (int)sizeof(secs));
      gtavi_put_fixed(&sw, (int32_t)((t->duration_ms + 50u) / 100u), 1);
      const gtavi_arg a = gtavi_arg_raw(secs, GTAVI_RAW_NUMBER_TEXT);
      gtavi_writer w;
      gtavi_writer_init(&w, s_take_text, (int)sizeof(s_take_text));
      gtavi_put_fmt(&w, "Landed after {0} s in the air", &a, 1);
      out->status = GTAVI_STATUS_DONE;
      out->text = s_take_text;
      break;
    }
    case GTAVI_TAKE_CANCELLED:
      out->status = GTAVI_STATUS_CANCELLED;
      out->text = t->reason ? t->reason : "Canceled";
      break;
    default:  // IDLE, UNAVAILABLE (the row's reason says why): no state
      break;
  }
}
static void take_activate(const gtavi_catalog_category* c, void* user) {
  (void)c;
  gtavi_take_arm(user);
}
static void take_op(const gtavi_catalog_category* c, gtavi_op_state* out, void* user) {
  (void)c;
  gtavi_take_status t;
  gtavi_take_get(user, &t);
  gtavi_stunt_take_op(&t, out);
}
_Static_assert(GTAVI_STUNT_COUNT <= GTAVI_CATALOG_KEYS_MAX, "Stunts outgrew the sort keys");
static const char* take_unavailable(const gtavi_catalog_category* c, void* user) {
  (void)c;
  gtavi_take_status t;
  gtavi_take_get(user, &t);
  if (t.state == GTAVI_TAKE_UNAVAILABLE) {
    return t.reason ? t.reason : "Stunt timing is not available in this build";
  }
  if (t.state == GTAVI_TAKE_ARMED || t.state == GTAVI_TAKE_AIRBORNE) {
    return 0;  // its state shows on the row
  }
  return gtavi_need_vehicle(user) ? "Get in a vehicle as the driver first" : 0;
}

const gtavi_catalog gtavi_stunt_catalog = {.title = "Stunt Spots",
                                           .categories = gtavi_stunt_classes,
                                           .category_count = GTAVI_STUNT_CLASS_COUNT,
                                           .entries = gtavi_stunt_entries,
                                           .entry_count = GTAVI_STUNT_COUNT,
                                           .activate = stunt_activate,
                                           .unavailable = gtavi_trip_entry_busy,
                                           .verb = "Teleport",
                                           .category_hint = "Category",
                                           .label_text = stunt_label_text,
                                           .sort_key = stunt_sort_key,
                                           .page_id = 0x3500,
                                           .strings = gtavi_stunt_strings,
                                           .detail = stunt_detail,
                                           .category_action = "Time a Take",
                                           .category_action_verb = "Arm",
                                           .category_action_desc =
                                               "Times your next jump in this vehicle, from takeoff "
                                               "to landing on all wheels. Drive off when ready.",
                                           .category_activate = take_activate,
                                           .category_op = take_op,
                                           .category_unavailable = take_unavailable};
