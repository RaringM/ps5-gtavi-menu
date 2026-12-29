// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) RaringM
// Teleport page: Locations, Saved Locations, Add a Place, To Coordinates and the quick moves.

#include "menu/features/teleport/teleport_pages.h"
#include "generated/catalog_places.h"
#include "generated/catalog_stunts.h"
#include "generated/catalog_vehicles.h"
#include "generated/catalog_weapons.h"
#include "menu/core/worker_access.h"
#include "menu/features/menu_pages.h"
#include "menu/features/teleport/teleport_pages_activities.h"
#include "menu/features/teleport/teleport_pages_places.h"
#include "menu/features/vehicle/vehicle.h"
#include "menu/ui/menu_catalog.h"
#include "menu/ui/menu_format.h"

static int32_t g_tp_up = 10;       // proposed height, gtavi_step_metres (Cross lifts)
static int32_t g_tp_forward = 10;  // proposed distance, the same (Cross teleports)

// Teleport > Locations. Row i teleports to gtavi_teleport_locations[i], so this page has no SECTION
// rows and both tables keep one order; a host test checks that the counts agree.
//
// The points come from the game's location-name lookup. It names interiors, so a point marks a
// building, and some lie in a doorway or under a low canopy. On foot START_PLAYER_TELEPORT keeps x
// and y and takes the highest surface from about 2.4 m above z down (with the trip's extra metre),
// which there would be the top of the canopy. Where the lookup's point is roofed or touches a wall,
// the row uses the ground of an open spot nearby.
#define LOC(lbl, idn, text)                                                               \
  {GTAVI_ACTION_F(lbl, gtavi_feature_teleport_location), .id = (idn), .verb = "Teleport", \
   .unavailable = gtavi_trip_busy, .desc = (text)}
static const gtavi_menu_item k_location_items[] = {
    LOC("VCIA Airport", 0x3101, "Vice City International, by the Gator parking."),
    LOC("H J Edwards Airport", 0x3102, "The airfield in the southwest."),
    LOC("Port Vice City", 0x3103, "The port terminal."),
    LOC("Vice City Hospital", 0x3104, "The hospital north of downtown."),
    LOC("Vice City Police", 0x3105, "Vice City Police Department."),
    LOC("Shady Grove Mall", 0x3106, "The Shady Grove shopping mall."),
    LOC("Ocean Beach", 0x3107, "Haymarket, on Ocean Beach."),
    LOC("Vice City Casino", 0x3108, "The casino on the north side of the city."),
    LOC("Royal Bay Marina", 0x3109, "The marina by Plaza Island."),
    LOC("Swampy Sal's Safari", 0x310a, "The safari park in the Grassrivers."),
    LOC("Ambrosia Raceway", 0x310b, "Ambrosia Raceway Park, up north."),
    LOC("Abismo Key Park", 0x310c, "Abismo Key State Park, in the Keys."),
};
#undef LOC
const gtavi_teleport_location gtavi_teleport_locations[] = {
    {-2197.2f, -812.0f, 3.01f},          // pavement west of LOCATION_VCIA_GATORPARKING_NAME
    {-5883.75f, -2446.28f, 1.69f},       // apron by LOCATION_HENRY_J_EDWARDS_AIRPORT_NAME
    {337.47f, -402.29f, 5.1f},           // LOCATION_PORT_VICE_CITY_TERMINAL_NAME
    {-1100.25f, 947.03f, 6.6f},          // LOCATION_VICECITY_HOSPITAL_NAME
    {-1276.3f, -1414.8f, 4.0f},          // LOCATION_VICE_CITY_POLICE_DEPARTMENT_NAME
    {-791.745544f, -253.296951f, 3.0f},  // LOCATION_SHADY_GROVE_MALL_NAME
    {1279.25f, 586.0f, 2.03f},           // pavement by LOCATION_HAYMARKET_OCEAN_BEACH_NAME
    {-105.9f, 3152.6f, 2.01f},           // forecourt of LOCATION_VICE_CITY_CASINO_NAME
    {-4582.85f, -3290.18f, 2.7f},        // LOCATION_ROYAL_BAY_MARINA_NAME
    {-3306.9f, 1414.8f, 3.47f},          // path by LOCATION_SWAMPY_SALS_SAFARI_PARK_NAME
    {-2976.25f, 4629.0f, 23.95f},        // path by LOCATION_AMBROSIA_RACEWAY_NAME
    {-4804.91f, -7302.81f, 4.0f},        // LOCATION_ABISMO_KEY_STATE_PARK_NAME
};
const int32_t gtavi_teleport_location_count =
    (int32_t)(sizeof(gtavi_teleport_locations) / sizeof(gtavi_teleport_locations[0]));
_Static_assert(sizeof(k_location_items) / sizeof(k_location_items[0]) ==
                   sizeof(gtavi_teleport_locations) / sizeof(gtavi_teleport_locations[0]),
               "every Locations row needs exactly one position");
static const gtavi_menu_page g_locations_page = {GTAVI_PAGE_F("Locations", k_location_items),
                                                 .id = 0x3100, .crumb = "Locations"};

// Teleport > Saved Locations. Row 0 saves where you stand; each saved row opens that location's
// page (Teleport, Rename, Save Name, Delete). Rows are built on demand from the worker's settings
// block, which the daemon writes to the console's disk, so the list is never stale.
static gtavi_menu_item g_saved_ring[4];
static char g_saved_label[4][GTAVI_PREFS_NAME_MAX];
static uint32_t g_saved_next;

// What Saved Locations promises: kept between sessions, or only for this session while places.ini
// cannot be written safely.
static const char* save_here_describe(const gtavi_menu_item* it, void* user) {
  (void)it;
  if (!gtavi_prefs_file_held(user, GTAVI_PREFS_FILE_PLACES)) {
    return 0;
  }
  static char desc[128];
  gtavi_writer w;
  gtavi_writer_init(&w, desc, (int)sizeof(desc));
  const gtavi_arg count = GTAVI_ARG_INT(GTAVI_PREFS_LOCATIONS);
  gtavi_put_fmt(&w, "Remembers where you are standing. Up to {0} places, this session only.",
                &count, 1);
  return desc;
}
static const char* saved_places_describe(const gtavi_menu_item* it, void* user) {
  (void)it;
  return gtavi_prefs_file_held(user, GTAVI_PREFS_FILE_PLACES)
             ? "Places you saved. Changes last this session only."
             : 0;
}

// The number is written out: a sentence joined from a macro has no line in config/menu-locale.
_Static_assert(GTAVI_PREFS_LOCATIONS == 32, "the save row's text says 32");
static const gtavi_menu_item k_save_here = {
    GTAVI_ACTION_F("Save Current Location", gtavi_feature_save_location),
    .id = 0x3201,
    .verb = "Save",
    .status = gtavi_status_save_location,
    .describe = save_here_describe,
    .desc = "Remembers where you are standing. Up to 32 places; they are kept between sessions."};

static int32_t saved_count(void* user) {
  const gtavi_worker_mem* m = (const gtavi_worker_mem*)user;
  const uint32_t n = m ? gtavi_prefs_of(m)->location_count : 0;
  return 2 + (int32_t)(n <= GTAVI_PREFS_LOCATIONS ? n : GTAVI_PREFS_LOCATIONS);
}

// A saved location's card, like a place's: how far it is now (the shared distance field, only on a
// fresh read of your position) and where it was recorded.
static int saved_location_card_at(int32_t idx, gtavi_detail* d, void* user) {
  const gtavi_worker_mem* m = (const gtavi_worker_mem*)user;
  if (!m || idx < 0 || (uint32_t)idx >= gtavi_prefs_of(m)->location_count ||
      idx >= GTAVI_PREFS_LOCATIONS) {
    return 0;
  }
  const gtavi_saved_location* l = &gtavi_prefs_of(m)->locations[idx];
  const float xyz[3] = {l->x, l->y, l->z};
  gtavi_detail_text(d, 0, "Saved location", 0);
  gtavi_place_distance_field(d, xyz, user);
  gtavi_place_position_field(d, xyz, 1);
  gtavi_detail_text(d, 0, 0,
                    gtavi_prefs_file_held(user, GTAVI_PREFS_FILE_PLACES)
                        ? "Teleports to the saved position. Kept this session only."
                        : "Teleports to the saved position. Kept between sessions.");
  return 1;
}

#define LOC_SAVED_ID GTAVI_ID_RANGE(0x3210u, 0x322fu, "a saved location, by slot")
static int saved_location_card(const gtavi_menu_item* it, gtavi_detail* d, void* user) {
  return saved_location_card_at((int32_t)(it->id - LOC_SAVED_ID), d, user);
}

// A saved location's name for titles and rows: the saved name, else "Saved Location N".
GTAVI_SHARED const char* saved_location_name(int32_t idx, char* buf, int cap, void* user) {
  const gtavi_worker_mem* m = (const gtavi_worker_mem*)user;
  const char* name = (m && idx >= 0 && (uint32_t)idx < gtavi_prefs_of(m)->location_count &&
                      idx < GTAVI_PREFS_LOCATIONS)
                         ? gtavi_location_text(m, &gtavi_prefs_of(m)->locations[idx].name)
                         : "";
  if (name[0]) {
    gtavi_str_copy(buf, cap, name);
    return buf;
  }
  gtavi_writer w;
  gtavi_writer_init(&w, buf, cap);
  const gtavi_arg a[1] = {GTAVI_ARG_INT(idx + 1)};
  gtavi_put_fmt(&w, "Saved Location {0}", a, 1);
  return buf;
}

// --- A saved location's page. It holds the location by its record (position, heading and name),
// never by its slot alone, because a delete moves the later ones up. The page finds its record
// again, and locks ("no longer saved") when it is gone, instead of acting on a neighbour. Rename
// opens the controller keyboard on a draft that starts as the name; Save Name sends it, and once it
// is served the page follows the new name.
#define LOC_PAGE_ID 0x3250u
#define LOC_ROW_TELEPORT 0x3251u
#define LOC_ROW_RENAME 0x3252u
#define LOC_ROW_SAVE_NAME 0x3253u
#define LOC_ROW_DELETE 0x3254u
static struct {
  int32_t at;  // -1 = none
  float x, y, z, heading;
  char name[GTAVI_PREFS_NAME_MAX];
} s_loc_ref = {.at = -1};
static char s_loc_title[GTAVI_PREFS_NAME_MAX];
static char s_loc_confirm[GTAVI_PREFS_NAME_MAX + 16];
static char s_loc_draft[GTAVI_PREFS_NAME_MAX];
static uint32_t s_loc_draft_n;
static int32_t s_loc_ren_at = -1;   // the location a rename was sent for, until it is served
static int32_t s_loc_renamed = -1;  // the location this page's last served rename named
static const gtavi_keyboard k_loc_kb = GTAVI_KEYBOARD_NAME(s_loc_draft, s_loc_draft_n);

static int loc_same(const gtavi_saved_location* l) {
  if (l->x != s_loc_ref.x || l->y != s_loc_ref.y || l->z != s_loc_ref.z ||
      l->heading != s_loc_ref.heading) {
    return 0;
  }
  for (int k = 0; k < GTAVI_PREFS_NAME_MAX; ++k) {
    if (l->name.text[k] != s_loc_ref.name[k]) {
      return 0;
    }
    if (!l->name.text[k]) {
      return 1;
    }
  }
  return 1;
}
static void loc_title(int32_t i, void* user);
static void loc_bind(int32_t i, void* user) {
  const gtavi_worker_mem* m = (const gtavi_worker_mem*)user;
  s_loc_ref.at = -1;
  if (!m || i < 0 || (uint32_t)i >= gtavi_prefs_of(m)->location_count ||
      i >= GTAVI_PREFS_LOCATIONS) {
    return;
  }
  const gtavi_saved_location* l = &gtavi_prefs_of(m)->locations[i];
  s_loc_ref.at = i;
  s_loc_ref.x = l->x;
  s_loc_ref.y = l->y;
  s_loc_ref.z = l->z;
  s_loc_ref.heading = l->heading;
  gtavi_str_copy(s_loc_ref.name, GTAVI_PREFS_NAME_MAX, l->name.text);
}
// The page's location now (settling a served rename first), or -1 when it is no longer saved.
static int32_t loc_page_at(void* user) {
  const gtavi_worker_mem* m = (const gtavi_worker_mem*)user;
  if (!m || s_loc_ref.at < 0) {
    return -1;
  }
  if (s_loc_ren_at >= 0 && !gtavi_locations_waiting(user, GTAVI_LOC_WAIT_RENAME)) {
    const int32_t r = s_loc_ren_at;
    s_loc_ren_at = -1;
    if (gtavi_locations_result(user) == GTAVI_LOC_R_RENAMED &&
        gtavi_locations_renamed_index(user) == r) {
      loc_bind(r, user);
      loc_title(r, user);
      s_loc_renamed = r;
    }
  }
  const uint32_t n = gtavi_prefs_of(m)->location_count <= GTAVI_PREFS_LOCATIONS
                         ? gtavi_prefs_of(m)->location_count
                         : 0;
  if ((uint32_t)s_loc_ref.at < n && loc_same(&gtavi_prefs_of(m)->locations[s_loc_ref.at])) {
    return s_loc_ref.at;
  }
  for (uint32_t k = 0; k < n; ++k) {  // shifted by a delete above it
    if (loc_same(&gtavi_prefs_of(m)->locations[k])) {
      s_loc_ref.at = (int32_t)k;
      loc_title(s_loc_ref.at, user);
      return s_loc_ref.at;
    }
  }
  return -1;
}
static void loc_title(int32_t i, void* user) {
  char name[GTAVI_PREFS_NAME_MAX];
  saved_location_name(i, name, (int)sizeof(name), user);
  int n = gtavi_str_copy(s_loc_title, (int)sizeof(s_loc_title), name);
  while (n > 0 && s_loc_title[n - 1] == ' ') {
    s_loc_title[--n] = 0;  // a cut name can end on a space, which the draft is compared without
  }
  const gtavi_arg a = gtavi_arg_raw(name, GTAVI_RAW_DISPLAY_NAME);
  gtavi_writer w;
  gtavi_writer_init(&w, s_loc_confirm, (int)sizeof(s_loc_confirm));
  gtavi_put_fmt(&w, "Delete {0}?", &a, 1);
}

static const char* loc_gone_reason(const gtavi_menu_item* it, void* user) {
  (void)it;
  return loc_page_at(user) < 0 ? "This location is no longer saved" : 0;
}
// A request names a row by its index and a delete moves up the rows after it, so the worker refuses
// a teleport while a delete waits, and a rename or a delete while another change waits
// (GTAVI_LOC_R_BUSY). The rows lock in the same cases, so none offers what will be refused.
static int loc_list_busy(const void* user) {
  return gtavi_locations_waiting(
      user, GTAVI_LOC_WAIT_SAVE | GTAVI_LOC_WAIT_DELETE | GTAVI_LOC_WAIT_RENAME);
}
static const char* loc_teleport_reason(const gtavi_menu_item* it, void* user) {
  const char* gone = loc_gone_reason(it, user);
  return gone ? gone
         : gtavi_locations_waiting(user, GTAVI_LOC_WAIT_DELETE)
             ? "Wait until the location list is written"
             : gtavi_trip_busy(user);
}
static const char* loc_rename_reason(const gtavi_menu_item* it, void* user) {
  const char* gone = loc_gone_reason(it, user);
  return gone ? gone : loc_list_busy(user) ? "Wait until the location list is written" : 0;
}
static int loc_card(const gtavi_menu_item* it, gtavi_detail* d, void* user) {
  (void)it;
  return saved_location_card_at(loc_page_at(user), d, user);
}
static void loc_teleport_fn(int row, int32_t value, void* user) {
  (void)row;
  (void)value;
  const int32_t i = loc_page_at(user);
  if (i >= 0) {
    gtavi_saved_location_act(i, 0, user);
  }
}
static void loc_delete_fn(int row, int32_t value, void* user) {
  (void)row;
  (void)value;
  const int32_t i = loc_page_at(user);
  if (i >= 0) {
    gtavi_saved_location_act(i, 1, user);
  }
}
static const char* loc_delete_reason(const gtavi_menu_item* it, void* user) {
  const char* gone = loc_gone_reason(it, user);
  if (gone) {
    return gone;
  }
  if (loc_list_busy(user)) {
    return "Wait until the location list is written";
  }
  return gtavi_teleport_request(user) && gtavi_teleport_kind(user) == GTAVI_TP_KIND_SAVED
             ? "Wait until the teleport finishes"
             : 0;
}
static void loc_save_name_fn(int row, int32_t value, void* user) {
  (void)row;
  (void)value;
  const int32_t i = loc_page_at(user);
  if (i < 0 || s_loc_ren_at >= 0 || gtavi_keyboard_blank(&k_loc_kb)) {
    return;
  }
  if (gtavi_location_rename(user, i, s_loc_draft)) {
    s_loc_ren_at = i;
    s_loc_renamed = -1;
  }
}
static int loc_renamed(int32_t i, void* user) {
  return s_loc_renamed == i &&
         gtavi_recent((const gtavi_worker_mem*)user, gtavi_locations_result_tick(user)) &&
         gtavi_locations_result(user) == GTAVI_LOC_R_RENAMED;
}
static const char* loc_save_name_reason(const gtavi_menu_item* it, void* user) {
  const int32_t i = loc_page_at(user);
  if (i < 0) {
    return loc_gone_reason(it, user);
  }
  if (s_loc_ren_at >= 0) {
    return 0;  // the rename in flight shows on the row
  }
  if (gtavi_locations_waiting(
          user, GTAVI_LOC_WAIT_SAVE | GTAVI_LOC_WAIT_DELETE | GTAVI_LOC_WAIT_RENAME)) {
    return "Wait until the location list is written";
  }
  // The draft started from s_loc_title.
  const char* why = gtavi_keyboard_name_reason(&k_loc_kb, s_loc_title, loc_renamed(i, user));
  if (why && loc_renamed(i, user) && !gtavi_keyboard_blank(&k_loc_kb)) {
    gtavi_op_state write = {0};
    gtavi_location_write_status(&write, user);
    return write.text ? write.text : why;  // not on disk yet, or never: the name is not safe
  }
  return why;
}
static void loc_save_name_op(const gtavi_menu_item* it, gtavi_op_state* out, void* user) {
  (void)it;
  const gtavi_worker_mem* m = (const gtavi_worker_mem*)user;
  const int32_t i = loc_page_at(user);  // settles a served rename first
  if (!m || i < 0) {
    return;
  }
  if (s_loc_ren_at == i) {
    out->status = GTAVI_STATUS_PENDING;
    out->text = "Writing the new name";
  } else if (loc_renamed(i, user) && !gtavi_keyboard_blank(&k_loc_kb) &&
             gtavi_keyboard_name_reason(&k_loc_kb, s_loc_title, 1)) {
    out->status = GTAVI_STATUS_DONE;
    out->text = "Renamed";
    gtavi_location_write_status(out, user);
  }
}

static const gtavi_menu_item k_loc_items[] = {
    {GTAVI_ACTION_F("Teleport", loc_teleport_fn), .id = LOC_ROW_TELEPORT, .verb = "Teleport",
     .reason = loc_teleport_reason, .detail = loc_card, .flags = GTAVI_ITEM_NO_PIN,
     .desc = "Teleports to the saved position."},
    {GTAVI_KEYBOARD_ITEM_F("Rename", &k_loc_kb), .id = LOC_ROW_RENAME, .reason = loc_rename_reason,
     .detail = loc_card, .flags = GTAVI_ITEM_NO_PIN,
     .desc = "Type a new name. Save Name keeps it."},
    {GTAVI_ACTION_F("Save Name", loc_save_name_fn), .id = LOC_ROW_SAVE_NAME, .verb = "Save",
     .note = s_loc_draft, .reason = loc_save_name_reason, .op = loc_save_name_op,
     .detail = loc_card, .flags = GTAVI_ITEM_NO_PIN | GTAVI_ITEM_LOCK_RECEIPT,
     .desc = "Keeps the name you typed for this location. Names may repeat."},
    {GTAVI_ACTION_F("Delete Location", loc_delete_fn), .id = LOC_ROW_DELETE, .verb = "Delete",
     .reason = loc_delete_reason, .detail = loc_card, .confirm = s_loc_confirm,
     .flags = GTAVI_ITEM_DESTRUCTIVE | GTAVI_ITEM_RETURN | GTAVI_ITEM_NO_PIN,
     .desc = "Deletes this saved location. This cannot be undone."},
};
static const gtavi_menu_page g_loc_page;
// Reset this slot's remembered action row in place when a different location moved into the slot
// or Delete Location was left highlighted, avoiding memo-ring churn and protecting other pages.
static void loc_page_reset_memo(uint32_t from_id, void* user, int force) {
  gtavi_menu_core* core = user ? gtavi_core_of(user) : 0;
  if (!core) {
    return;
  }
  gtavi_menu_state* st = &core->state;
  for (int k = 0; k < GTAVI_MENU_MEMO; ++k) {
    if (st->memo[k].page == &g_loc_page && st->memo[k].from == from_id) {
      if (force || st->memo[k].row_id == LOC_ROW_DELETE) {
        st->memo[k].selected = 0;
        st->memo[k].scroll = 0;
        st->memo[k].row_id = LOC_ROW_TELEPORT;
      }
      break;
    }
  }
}
static void loc_page_open(const gtavi_menu_item* from, void* user) {
  const int32_t i = from ? (int32_t)(from->id - LOC_SAVED_ID) : -1;
  const gtavi_worker_mem* m = (const gtavi_worker_mem*)user;
  if ((uint32_t)i < GTAVI_PREFS_LOCATIONS) {
    loc_page_reset_memo(from->id, user, gtavi_location_take_shift((uint32_t)i));
  }
  loc_bind(i, user);
  gtavi_keyboard_set(&k_loc_kb, s_loc_ref.at >= 0
                                    ? gtavi_location_text(m, &gtavi_prefs_of(m)->locations[i].name)
                                    : 0);
  s_loc_ren_at = -1;
  s_loc_renamed = -1;
  loc_title(i, user);
}
static const gtavi_menu_page g_loc_page = {
    GTAVI_PAGE_F(s_loc_title, k_loc_items), .id = LOC_PAGE_ID, .crumb = "Location",
    .flags = GTAVI_PAGE_SAVED_IN(GTAVI_PREFS_FILE_PLACES), .on_open = loc_page_open};

// Add a Place (gtavi_location_save_at): Places and Stunt
// Spots browsed as usual, where Cross saves the entry as a saved location under its name instead of
// teleporting. Defined below with the place catalog.
static const gtavi_menu_page g_add_place_page;
static const gtavi_menu_item k_add_place = {
    GTAVI_SUBMENU_F("Add a Place", &g_add_place_page), .id = 0x3202,
    .desc = "Save a named place, stunt spot or map icon without going there first."};

static const char* saved_row_reason(const gtavi_menu_item* it, void* user) {
  (void)it;
  return gtavi_locations_waiting(user, GTAVI_LOC_WAIT_DELETE)
             ? "Wait until the location list is written"
             : 0;
}

static const gtavi_menu_item* saved_row(int32_t i, void* user) {
  if (i == 0) {
    return &k_save_here;
  }
  if (i == 1) {
    return &k_add_place;
  }
  const uint32_t k = g_saved_next++ % 4;
  gtavi_menu_item* it = &g_saved_ring[k];
  const int32_t idx = i - 2;
  // The saved name (the street or nearest place at the time, or what the player typed since), else
  // a number.
  saved_location_name(idx, g_saved_label[k], (int)sizeof(g_saved_label[k]), user);
  const gtavi_menu_item row = {GTAVI_SUBMENU_F(g_saved_label[k], &g_loc_page),
                               .id = LOC_SAVED_ID + (uint32_t)idx,
                               .reason = saved_row_reason,
                               .detail = saved_location_card,
                               .flags = GTAVI_ITEM_VERBATIM,
                               .desc = "Teleport there, rename it or delete it."};
  *it = row;
  return it;
}

// A saved collection's row shows how many it holds ("3 saved"; nothing when empty), so the
// workshop and Teleport pages say what is inside without opening them.
GTAVI_SHARED int saved_count_text(uint32_t n, char* buf, int cap) {
  gtavi_writer w;
  gtavi_writer_init(&w, buf, cap);
  if (!n || cap < 12) {
    return 0;
  }
  const gtavi_arg a = GTAVI_ARG_INT((int32_t)n);
  gtavi_put_fmt(&w, "{0} saved", &a, 1);
  return w.len;
}
static int saved_locations_text(int32_t v, char* buf, int cap, void* user) {
  (void)v;
  const gtavi_worker_mem* m = (const gtavi_worker_mem*)user;
  const uint32_t n = m && gtavi_prefs_of(m)->location_count <= GTAVI_PREFS_LOCATIONS
                         ? gtavi_prefs_of(m)->location_count
                         : 0;
  return saved_count_text(n, buf, cap);
}

static const gtavi_menu_page g_saved_page = {.title = "Saved Locations",
                                             .id = 0x3200,
                                             .crumb = "Saved",
                                             .flags = GTAVI_PAGE_SAVED_IN(GTAVI_PREFS_FILE_PLACES),
                                             .count = saved_count,
                                             .row = saved_row};

// Teleport > Places: the generated place catalog (catalog_places.c), browsed by category. The
// game's own names come from the runtime text lookup when it is enabled; otherwise the mechanical
// fallbacks show.
static void place_activate(const gtavi_catalog_entry* e, void* user) {
  if (!e || e < gtavi_place_entries || e >= gtavi_place_entries + GTAVI_PLACE_COUNT) {
    return;
  }
  const float* p = gtavi_place_xyz[e - gtavi_place_entries];
  // Many listed places already stand about a metre above the floor. Cancel the trip's lift
  // so the game is less likely to choose an awning above the entrance.
  gtavi_teleport_to_coord((gtavi_worker_mem*)user, p[0], p[1], p[2] - GTAVI_TP_LIFT);
}
GTAVI_SHARED int place_label_ready(uint32_t hash, void* user) {
  return gtavi_worker_search_label_ready((gtavi_worker_mem*)user, hash);
}

GTAVI_SHARED const char* place_label_text(uint32_t hash, void* user) {
  return gtavi_worker_label_text((gtavi_worker_mem*)user, hash);
}
// Places > Browse By > Nearest with no position read yet: say why it is empty.
static const char* place_notice(const char** desc, void* user) {
  (void)user;
  if (gtavi_catalog_view_shown() != &gtavi_place_views[0] || gtavi_place_views[0].category_count) {
    return 0;
  }
  *desc = "Nearest needs a fresh reading of where you are; it fills in as soon as one arrives.";
  return "Position Not Read Yet";
}
_Static_assert(GTAVI_PLACE_COUNT <= GTAVI_CATALOG_KEYS_MAX, "Places outgrew the sort keys");
_Static_assert(GTAVI_VEHICLE_COUNT <= GTAVI_CATALOG_KEYS_MAX, "Vehicles outgrew the sort keys");
_Static_assert(GTAVI_WEAPON_COUNT <= GTAVI_CATALOG_KEYS_MAX, "Weapons outgrew the sort keys");
GTAVI_SHARED const gtavi_catalog k_place_catalog = {.title = "Places",
                                                    .categories = gtavi_place_classes,
                                                    .category_count = GTAVI_PLACE_CLASS_COUNT,
                                                    .entries = gtavi_place_entries,
                                                    .entry_count = GTAVI_PLACE_COUNT,
                                                    .activate = place_activate,
                                                    .unavailable = gtavi_trip_entry_busy,
                                                    .verb = "Teleport",
                                                    .category_hint = "Category",
                                                    .search_label_ready = place_label_ready,
                                                    .label_text = place_label_text,
                                                    .sort_key = gtavi_menu_catalog_sort_key,
                                                    .page_id = 0x3300,
                                                    .strings = gtavi_place_strings,
                                                    .detail = gtavi_place_detail,
                                                    .meta = gtavi_place_meta,
                                                    .on_open = gtavi_place_views_open,
                                                    .tick = gtavi_place_views_tick,
                                                    .notice = place_notice,
                                                    .views = gtavi_place_views,
                                                    .view_count = GTAVI_PLACE_VIEWS};

// --- Add a Place: browsers whose Cross saves an entry instead of going there. One request at a
// time (the worker's rule). The entry that asked shows PENDING, then DONE or FAILED; one already
// saved (same position) reads "In list". A place is named as the catalog shows it (source PLACE,
// key = the entry id), a stunt spot by its game label (source LABEL, key = the label hash).
static uint32_t s_add_id;
// Return the snapshot's name source, or -1 for an icon with no usable height.
static int add_place_xyz(const gtavi_catalog_entry* e, float out[3]) {
  const float* p;
  int src;
  if ((uintptr_t)e - (uintptr_t)gtavi_place_entries < sizeof(*e) * GTAVI_PLACE_COUNT) {
    p = gtavi_place_xyz[e - gtavi_place_entries];
    src = GTAVI_PREFS_SRC_PLACE;
  } else if ((uintptr_t)e - (uintptr_t)gtavi_stunt_entries < sizeof(*e) * GTAVI_STUNT_COUNT) {
    p = gtavi_stunt_xyz[e - gtavi_stunt_entries];
    src = GTAVI_PREFS_SRC_LABEL;
  } else {
    return gtavi_map_icon_xyz(e, out) ? (int)GTAVI_PREFS_SRC_NONE : -1;
  }
  out[0] = p[0];
  out[1] = p[1];
  out[2] = p[2];
  return src;
}
static int add_place_owns(const gtavi_catalog_entry* e, const void* user) {
  // A refresh can move an icon to another row or move the same handle to another spot.
  if (e->id != s_add_id) {
    return 0;
  }
  float p[3];
  const int src = add_place_xyz(e, p);
  return src >= 0 && gtavi_location_at_matches(user, (uint32_t)src, p);
}
static int add_place_busy(const void* user) {
  return gtavi_locations_waiting(user, GTAVI_LOC_WAIT_SAVE | GTAVI_LOC_WAIT_DELETE |
                                           GTAVI_LOC_WAIT_RENAME | GTAVI_LOC_WAIT_AT);
}
static void add_place_save(const gtavi_catalog* c, const gtavi_catalog_entry* e, uint32_t key,
                           void* user) {
  float p[3];
  const int src = add_place_xyz(e, p);
  if (!user || src < 0) {
    return;
  }
  const char* name = e->label_hash ? c->label_text(e->label_hash, user) : 0;
  if (!name || !name[0]) {
    name = gtavi_catalog_fallback_text(c, gtavi_catalog_label(c, e));
  }
  if (gtavi_location_save_at(user, p[0], p[1], p[2], 0.0f, (uint32_t)src, key, name)) {
    s_add_id = e->id;
  }
}
static const gtavi_catalog k_add_places;
static const gtavi_catalog k_add_stunts;
static void add_place_activate(const gtavi_catalog_entry* e, void* user) {
  add_place_save(&k_add_places, e, e->id, user);
}
static void add_stunt_activate(const gtavi_catalog_entry* e, void* user) {
  add_place_save(&k_add_stunts, e, e->label_hash, user);
}
static const char* add_place_unavailable(const gtavi_catalog_entry* e, void* user) {
  const gtavi_worker_mem* m = (const gtavi_worker_mem*)user;
  if (!m) {
    return "Not available";
  }
  if (gtavi_locations_waiting(user, GTAVI_LOC_WAIT_AT) && add_place_owns(e, user)) {
    return 0;  // its request shows on the row
  }
  if (add_place_busy(user)) {
    return "Wait until the location list is written";
  }
  float p[3];
  if (add_place_xyz(e, p) < 0 || !gtavi_prefs_location_fits(p[0], p[1], p[2], 0)) {
    return "Those coordinates are outside the map";
  }
  return gtavi_prefs_of(m)->location_count >= GTAVI_PREFS_LOCATIONS
             ? "Saved locations are full (" GTAVI_PREFS_LOCATIONS_TEXT ")"
             : 0;
}
static void add_place_op(const gtavi_catalog_entry* e, gtavi_op_state* out, void* user) {
  const gtavi_worker_mem* m = (const gtavi_worker_mem*)user;
  if (!m || !add_place_owns(e, user)) {
    return;
  }
  if (gtavi_locations_waiting(user, GTAVI_LOC_WAIT_AT)) {
    out->status = GTAVI_STATUS_PENDING;
    out->text = "Saving";
  } else if (gtavi_recent(m, gtavi_locations_result_tick(user))) {
    if (gtavi_locations_result(user) == GTAVI_LOC_R_SAVED) {
      out->status = GTAVI_STATUS_DONE;
      out->text = gtavi_prefs_file_held(user, GTAVI_PREFS_FILE_PLACES)
                      ? "Kept in Saved Locations this session only"
                      : "Saved to Saved Locations";
      gtavi_location_write_status(out, user);
    } else if (gtavi_locations_result(user) == GTAVI_LOC_R_FULL) {
      out->status = GTAVI_STATUS_FAILED;
      out->text = "Saved locations are full";
    }
  }
}
// Match the file's three decimals, including ties to even. A live request still needs exact xyz.
static int32_t loc_millimetres(float v) {
  const double scaled = (double)v * 1000.0;
  const int32_t whole = (int32_t)scaled;
  const double rest = scaled - whole;
  if (rest > 0.5 || (rest == 0.5 && (whole & 1))) return whole + 1;
  if (rest < -0.5 || (rest == -0.5 && (whole & 1))) return whole - 1;
  return whole;
}
static int add_place_marked(const gtavi_catalog_entry* e, void* user) {
  const gtavi_worker_mem* m = (const gtavi_worker_mem*)user;
  float p[3];
  if (!m || add_place_xyz(e, p) < 0 || !gtavi_prefs_location_fits(p[0], p[1], p[2], 0)) {
    return 0;
  }
  const uint32_t n = gtavi_prefs_of(m)->location_count <= GTAVI_PREFS_LOCATIONS
                         ? gtavi_prefs_of(m)->location_count
                         : 0;
  for (uint32_t i = 0; i < n; ++i) {
    const gtavi_saved_location* l = &gtavi_prefs_of(m)->locations[i];
    if (loc_millimetres(l->x) == loc_millimetres(p[0]) &&
        loc_millimetres(l->y) == loc_millimetres(p[1]) &&
        loc_millimetres(l->z) == loc_millimetres(p[2])) {
      return 1;
    }
  }
  return 0;
}
// Map icons: the displayed name is saved as it is now, with source NONE and no key. A 2-D blip has
// no height, and a saved location's teleport does not look for the ground, so it is locked. This
// copy takes the live table's counts when it opens. The table refreshes only while the Map Icons
// row is drawn (Teleport, or Add a Place), never while this browser shows it.
static gtavi_catalog s_add_icons;
static void add_icon_activate(const gtavi_catalog_entry* e, void* user) {
  add_place_save(&gtavi_map_icon_catalog, e, 0, user);
}
static const char* add_icon_unavailable(const gtavi_catalog_entry* e, void* user) {
  float p[3];
  return gtavi_map_icon_xyz(e, p) ? add_place_unavailable(e, user) : "No height for this icon";
}
static void add_icons_open(void* user) {
  (void)user;
  s_add_icons.categories = gtavi_map_icon_catalog.categories;
  s_add_icons.category_count = gtavi_map_icon_catalog.category_count;
  s_add_icons.entries = gtavi_map_icon_catalog.entries;
  s_add_icons.entry_count = gtavi_map_icon_catalog.entry_count;
  s_add_icons.strings = gtavi_map_icon_catalog.strings;
  s_add_icons.label_text = gtavi_map_icon_catalog.label_text;
  s_add_icons.search_ready = gtavi_map_icon_catalog.search_ready;
  s_add_icons.meta = gtavi_map_icon_catalog.meta;
  s_add_icons.detail = gtavi_map_icon_catalog.detail;
}
static const char* add_place_describe(const gtavi_catalog_entry* e, void* user) {
  (void)e;
  (void)user;
  return "Cross saves it to Saved Locations under this name; teleport there from that list.";
}
static const gtavi_catalog k_add_places = {.title = "Places",
                                           .categories = gtavi_place_classes,
                                           .category_count = GTAVI_PLACE_CLASS_COUNT,
                                           .entries = gtavi_place_entries,
                                           .entry_count = GTAVI_PLACE_COUNT,
                                           .activate = add_place_activate,
                                           .unavailable = add_place_unavailable,
                                           .verb = "Save",
                                           .category_hint = "Category",
                                           .search_label_ready = place_label_ready,
                                           .label_text = place_label_text,
                                           .sort_key = gtavi_menu_catalog_sort_key,
                                           .page_id = 0x3b00,
                                           .strings = gtavi_place_strings,
                                           .detail = gtavi_place_detail,
                                           .meta = gtavi_place_meta,
                                           .describe = add_place_describe,
                                           .op = add_place_op,
                                           .marked = add_place_marked,
                                           .marked_note = "In list",
                                           .no_pin = 1};
static const gtavi_catalog k_add_stunts = {.title = "Stunt Spots",
                                           .categories = gtavi_stunt_classes,
                                           .category_count = GTAVI_STUNT_CLASS_COUNT,
                                           .entries = gtavi_stunt_entries,
                                           .entry_count = GTAVI_STUNT_COUNT,
                                           .activate = add_stunt_activate,
                                           .unavailable = add_place_unavailable,
                                           .verb = "Save",
                                           .category_hint = "Category",
                                           .label_text = place_label_text,
                                           .sort_key = gtavi_menu_catalog_sort_key,
                                           .page_id = 0x3b10,
                                           .strings = gtavi_stunt_strings,
                                           .describe = add_place_describe,
                                           .op = add_place_op,
                                           .marked = add_place_marked,
                                           .marked_note = "In list",
                                           .no_pin = 1};
static gtavi_catalog s_add_icons = {.title = "Map Icons",
                                    .activate = add_icon_activate,
                                    .unavailable = add_icon_unavailable,
                                    .verb = "Save",
                                    .category_hint = "Category",
                                    .page_id = 0x3b20,
                                    .search_base = 0x3ba0,
                                    .describe = add_place_describe,
                                    .op = add_place_op,
                                    .marked = add_place_marked,
                                    .marked_note = "In list",
                                    .on_open = add_icons_open,
                                    .no_letters = 1,
                                    .no_pin = 1,
                                    .menu_words = 1};  // the map icons' names
static const gtavi_menu_item k_add_place_items[] = {
    {GTAVI_CATALOG_ITEM_F("From Places", &k_add_places), .id = 0x3203, .flags = GTAVI_ITEM_NO_PIN,
     .desc = "Hundreds of named places, by category: Cross saves one."},
    {GTAVI_CATALOG_ITEM_F("From Stunt Spots", &k_add_stunts), .id = 0x3204,
     .flags = GTAVI_ITEM_NO_PIN,
     .desc = "Jumps, bridges and base jumps from the game's own data: Cross saves one."},
    {GTAVI_CATALOG_ITEM_F("From Map Icons", &s_add_icons), .id = 0x3206, .flags = GTAVI_ITEM_NO_PIN,
     .unavailable = gtavi_need_map_icons,
     .desc = "Up to 64 of the icons on your map, nearest first. Some near you may be missing. "
             "Cross saves one under its icon's name."},
};
static const gtavi_menu_page g_add_place_page = {
    GTAVI_PAGE_F("Add a Place", k_add_place_items), .id = 0x3205, .crumb = "Add",
    .flags = GTAVI_PAGE_SAVED_IN(GTAVI_PREFS_FILE_PLACES)};

// Return to Departure's card (over gtavi_return_point): which trip set the point,
// how far it is (only with a fresh position read) and where it is. No street or area: the sampler
// has none, and a name is not guessed. Nothing when there is no point for this character.
static int return_detail(const gtavi_menu_item* it, gtavi_detail* d, void* user) {
  (void)it;
  float xyz[3];
  uint32_t src = 0;
  if (!gtavi_return_point(user, xyz, 0, &src)) {
    return 0;
  }
  static const char* const k_src[] = {"A waypoint trip",   "A location trip",
                                      "A saved location",  "A place or map trip",
                                      "An objective trip", "A return"};
  gtavi_detail_text(d, gtavi_tr("Departure point"), "Where your last trip started", 0);
  gtavi_detail_word_add(d, "Set by", src < 6 ? k_src[src] : "A teleport");
  gtavi_place_distance_field(d, xyz, user);
  char v[GTAVI_DETAIL_VALUE];
  gtavi_writer w;  // coordinates, not a sentence
  gtavi_writer_init(&w, v, (int)sizeof(v));
  gtavi_put(&w, "X ");
  gtavi_put_int(&w, (int32_t)xyz[0]);
  gtavi_put(&w, "  Y ");
  gtavi_put_int(&w, (int32_t)xyz[1]);
  gtavi_detail_field_add(d, "Position", v);
  gtavi_detail_text(d, 0, 0,
                    "You arrive facing the way you faced. The point stays until another trip is "
                    "done (not Up or Forward), this session only.");
  return 1;
}
// Teleport > To Coordinates: a position typed as "x y z" (the height is optional), then the same
// coordinate teleport as a place. The text is kept for the session and offered again; nothing moves
// until Teleport is pressed, so closing the keyboard changes nothing.
static char s_tpc_text[GTAVI_COORD_TEXT];
static uint32_t s_tpc_len;
static const gtavi_keyboard k_tpc_kb = {
    .text = s_tpc_text,
    .len = &s_tpc_len,
    .cap = GTAVI_COORD_TEXT - 1,  // the parser rejects a draft that fills GTAVI_COORD_TEXT
    .desc =
        "Type x y z, such as -1200.5 340 12. Leave out z to estimate the height. Back when you "
        "are done."};
static int tpc_text(int32_t v, char* buf, int cap, void* user) {
  (void)v;
  (void)user;
  return s_tpc_len ? gtavi_str_copy(buf, cap, s_tpc_text)
                   : gtavi_tr_copy(buf, cap, "Not typed yet");
}
static const char* tpc_reason(const gtavi_menu_item* it, void* user) {
  (void)it;
  float p[3];
  switch (gtavi_coord_parse(s_tpc_text, p)) {
    case GTAVI_COORD_XYZ:
    case GTAVI_COORD_XY:
      return gtavi_trip_busy(user);
    case GTAVI_COORD_EMPTY:
      return "Type the coordinates first";
    case GTAVI_COORD_RANGE:
      return "Those coordinates are outside the map";
    case GTAVI_COORD_LONG:
      return "Too long: type x y z";
    default:
      return "Not coordinates: type x y z";
  }
}
static void tpc_go(int row, int32_t value, void* user) {
  (void)row;
  (void)value;
  gtavi_teleport_to_typed((gtavi_worker_mem*)user, s_tpc_text);
}
static const gtavi_menu_item k_tpc_items[] = {
    {GTAVI_KEYBOARD_ITEM_F("Coordinates", &k_tpc_kb), .id = 0x0310, .value_text = tpc_text,
     .flags = GTAVI_ITEM_NO_PIN,
     .desc = "Type a position as x y z. Leave out z to estimate the height."},
    {GTAVI_ACTION_F("Teleport", tpc_go), .id = 0x0311, .verb = "Teleport", .reason = tpc_reason,
     .flags = GTAVI_ITEM_NO_PIN, .desc = "Moves you (or your vehicle) to the typed position."},
};
static const gtavi_menu_page g_tpc_page = {GTAVI_PAGE_F("To Coordinates", k_tpc_items),
                                           .id = 0x2e00, .crumb = "To Coordinates"};

// Up and Forward step 5 m at a time, or 15 ft when Behaviour > Units is Imperial.
static int teleport_step_text(int32_t value, char* buf, int cap, void* user) {
  gtavi_writer w;
  gtavi_writer_init(&w, buf, cap);
  const int imperial = gtavi_units_imperial(user);
  gtavi_put_distance(&w, gtavi_step_metres(value, imperial), imperial);
  return w.len;
}
static const char* waypoint_trip_reason(void* user) {
  const char* reason = gtavi_need_waypoint(user);
  return reason ? reason : gtavi_trip_busy(user);
}
static const gtavi_menu_item k_teleport_items[] = {
    {GTAVI_ACTION_F("To Waypoint", gtavi_feature_teleport_waypoint), .id = 0x0301,
     .verb = "Teleport", .unavailable = waypoint_trip_reason, .flags = GTAVI_ITEM_WHEEL_WAYPOINT,
     .desc = "Moves you to your map waypoint."},
    {GTAVI_ACTION_F("Return to Departure", gtavi_feature_return_departure), .id = 0x030c,
     .verb = "Return", .unavailable = gtavi_need_return, .op = gtavi_return_op,
     .detail = return_detail,
     .desc = "Takes you back to where your last teleport started, facing the same way. Up, "
             "Forward and Enter Last Vehicle do not count. This session only."},
    {GTAVI_ACTION_F("To Objective", gtavi_feature_teleport_objective), .id = 0x0308,
     .verb = "Teleport", .unavailable = gtavi_need_objective,
     .flags = GTAVI_ITEM_WHEEL_OBJECTIVE,
     .desc = "Moves you to the mission objective marked on your map."},
    // One adjustable row replaces Up 10 m and Up 30 m (the same pipeline, seen to work at 10 and
    // 30 m).
    {GTAVI_PARAM_F("Up", &g_tp_up, 5, 200, 5, gtavi_feature_teleport_up_by), .id = 0x0304,
     .verb = "Teleport", .value_text = teleport_step_text, .unavailable = gtavi_trip_busy,
     .desc = "Lifts you (or your vehicle) straight up by the chosen height. From the default "
             "height up, a fall can kill."},
    {GTAVI_PARAM_F("Forward", &g_tp_forward, 5, 100, 5, gtavi_feature_teleport_forward),
     .id = 0x0305, .verb = "Teleport", .value_text = teleport_step_text,
     .unavailable = gtavi_trip_busy,
     .desc = "Moves you (or your vehicle) ahead by the chosen distance, at the same height; less "
             "when the vehicle points up or down. No wall check."},
    {GTAVI_ACTION_F("Enter Last Vehicle", gtavi_feature_enter_last_vehicle), .id = 0x030b,
     .verb = "Enter", .op = gtavi_enter_last_vehicle_op, .unavailable = gtavi_need_last_vehicle,
     .desc = "Puts you in the driver's seat of the last vehicle you used, wherever it is. Not if "
             "someone else is driving it. May disturb a mission."},
    GTAVI_SECTION("Destinations"),
    {GTAVI_CATALOG_ITEM_F("Places", &k_place_catalog), .id = 0x0307,
     .desc = "Browse places by category. You may land outside or beside the place you pick."},
    // Map Icons: the blips on the map now, read while this page
    // shows the row (its availability hook asks the worker for the refresh).
    {GTAVI_CATALOG_ITEM_F("Map Icons", &gtavi_map_icon_catalog), .id = 0x0309,
     .unavailable = gtavi_need_map_icons,
     .desc = "Up to 64 of the icons on your map, nearest first. Some near you may be missing. "
             "Cross teleports to where the icon was."},
    {GTAVI_SUBMENU_F("Saved Locations", &g_saved_page), .id = 0x0306,
     .value_text = saved_locations_text, .describe = saved_places_describe,
     .desc = "Places you saved. Kept between sessions."},
    {GTAVI_SUBMENU_F("Locations", &g_locations_page), .id = 0x0302,
     .desc = "A short list of well-known places around Leonida."},
    {GTAVI_SUBMENU_F("To Coordinates", &g_tpc_page), .id = 0x030f,
     .desc = "Type a position as x y z and teleport there."},
    {GTAVI_SUBMENU_F("Activity Spots", &g_activity_spots_page), .id = 0x030e,
     .desc = "Stunt spots and dive sites from the game's own activities."},
};
GTAVI_SHARED const gtavi_menu_page g_teleport_page = {GTAVI_PAGE_F("Teleport", k_teleport_items),
                                                      .id = 0x0300, .crumb = "Teleport"};
