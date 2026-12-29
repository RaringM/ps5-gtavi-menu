// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) RaringM
// World: the pages Time, Weather, Atmosphere, Map reveal, Traffic and the actions around the
// player.

#include "menu/features/world/world_pages.h"
#include "generated/catalog_weapons.h"
#include "menu/features/menu_pages.h"
#include "menu/features/settings/settings_pages_keep.h"
#include "menu/features/spawning/spawning_pages.h"
#include "menu/features/teleport/teleport_pages_activities.h"
#include "menu/features/weapons/weapons_pages.h"
#include "menu/ui/menu_catalog.h"

int32_t gtavi_menu_atmo[GTAVI_ATMO_COUNT];  // exposed: World > Atmosphere, synced by the worker
static int32_t g_timelapse;                 // World > Time-Lapse (GTAVI_TL_* index)
static const char* const k_timelapse[GTAVI_TL_RATES] = {"Off", "10 min/s", "30 min/s", "60 min/s"};
static int32_t g_traffic = 100;      // % of the game's own traffic (100 = untouched)
static int32_t g_ped_density = 100;  // % of the game's own pedestrians (100 = untouched)
static const char* const k_slow_motion[] = {"Off", "50%", "25%", "10%"};  // game speed
static int32_t g_crowd_panic;                                             // GTAVI_PANIC_*
static const char* const k_crowd_panic[] = {"Off", "Bystanders", "Everyone"};
int32_t gtavi_menu_hour;     // exposed: follows the game clock on open and during Time-Lapse
int32_t gtavi_menu_minute;   // exposed: synced with the hour (World > Minute)
int32_t gtavi_menu_weather;  // exposed: synced by the worker on settlement or loss
static int32_t g_time_preset;  // proposed preset index (Cross sets the clock)

// Weather stepper: index 0 = Natural (release our override, back to the game's schedule), the rest
// are WEATHER.XML types. There is no snow type in 01.002.001. Labels and hashes share one index so
// that the menu and the worker cannot drift apart.
static const char* const k_weather_options[] = {
    "Natural", "Clear", "Sunny", "Overcast", "Rain", "Storm", "Fog", "Hurricane",
};
const uint32_t gtavi_weather_hashes[GTAVI_WEATHER_OPTION_COUNT] = {
    0,           // Natural: release ours
    0xcf3a0f21,  // AM_Clear
    0x57f53c65,  // AM_Sunny
    0x5ebc0df0,  // AM_Overcast
    0x2f55e2be,  // AM_Rain
    0xfa4d667f,  // AM_Thunder_Storm
    0x9033ff87,  // AM_Fog
    0x03653f47,  // AM_Hurricane
};

// World: time and weather.
static const char* const k_time_presets[GTAVI_TIME_PRESET_COUNT] = {
    "Dawn", "Morning", "Noon", "Afternoon", "Dusk", "Midnight",
};

// The Minute row reads ":05" (the hour is on the row above).
static int minute_text(int32_t value, char* buf, int cap, void* user) {
  (void)user;
  if (cap < 4) {
    return 0;
  }
  const uint32_t v = value < 0 ? 0u : (uint32_t)value % 60u;
  gtavi_writer w;
  gtavi_writer_init(&w, buf, cap);
  gtavi_put(&w, v < 10u ? ":0" : ":");
  gtavi_put_uint(&w, v, 0);
  return w.len;
}

// Refuse before dispatch: a dropped pick must not advance Recent or the stepper. The worker drops
// a request that arrives during a release too.
static const char* release_unavailable(void* user) {
  return gtavi_release_in_progress(user) ? "Release in progress" : 0;
}

static const char* weather_type_unavailable(const gtavi_catalog_entry* e, void* user) {
  (void)e;
  return release_unavailable(user);
}

#define WEATHER_ROW_ID 0x0202u

// Natural Weather also puts the stepper back on Natural, so the two rows agree, and a kept weather
// is the player's choice no longer.
static void weather_natural(int row, int32_t value, void* user) {
  gtavi_menu_weather = 0;
  gtavi_keep_note_choice(WEATHER_ROW_ID, 0, user);
  gtavi_feature_weather_natural(row, value, user);
}

// World > Weather Types: every weather type of the game (catalog_weather.h, generated from
// WEATHER.XML) in the shared browser. Cross applies one the way the stepper does, and it is
// released the way the stepper's is. While a type from here is held, the stepper shows its own
// option if it has that type, else "Custom".
#include "generated/catalog_weather.h"  // static tables for this file only

static void weather_type_activate(const gtavi_catalog_entry* e, void* user) {
  if (!e) {
    return;
  }
  // The stepper's option is what Keep can keep: a type it has no option for is not kept.
  if (e->id == GTAVI_WEATHER_DRY_LIGHTNING) {  // the season's recipe (summer, autumn or this one)
    gtavi_menu_weather = 0;
    gtavi_keep_note_choice(WEATHER_ROW_ID, 0, user);
    gtavi_feature_dry_lightning(0, 0, user);
    return;
  }
  gtavi_menu_weather = gtavi_weather_option(e->id, gtavi_weather_hashes);
  gtavi_keep_note_choice(WEATHER_ROW_ID, gtavi_menu_weather, user);
  gtavi_weather_type_request(user, e->id);
}
static void weather_type_op(const gtavi_catalog_entry* e, gtavi_op_state* out, void* user) {
  if (e && e->id == GTAVI_WEATHER_DRY_LIGHTNING) {
    gtavi_dry_lightning_op(user, out);  // which version the season gave
  }
}
static int weather_type_marked(const gtavi_catalog_entry* e, void* user) {
  return e && e->id == gtavi_weather_held((const gtavi_worker_mem*)user);
}
GTAVI_SHARED const gtavi_catalog k_weather_catalog = {.title = "Weather Types",
                                                      .categories = gtavi_weather_classes,
                                                      .category_count = GTAVI_WEATHER_CLASS_COUNT,
                                                      .entries = gtavi_weather_entries,
                                                      .entry_count = GTAVI_WEATHER_TYPE_COUNT,
                                                      .activate = weather_type_activate,
                                                      .unavailable = weather_type_unavailable,
                                                      .op = weather_type_op,
                                                      .verb = "Apply",
                                                      .category_hint = "Category",
                                                      .page_id = 0x2100,
                                                      .strings = gtavi_weather_strings,
                                                      .marked = weather_type_marked,
                                                      .marked_note = "Active",
                                                      .menu_words = 1};

static int weather_text(int32_t value, char* buf, int cap, void* user) {
  const uint32_t held = gtavi_weather_held((const gtavi_worker_mem*)user);
  int32_t v = (value >= 0 && value < GTAVI_WEATHER_OPTION_COUNT) ? value : 0;
  if (user && held != gtavi_weather_hashes[v]) {
    v = gtavi_weather_option(held, gtavi_weather_hashes);
    if (held && !v) {
      return gtavi_tr_copy(buf, cap, "Custom");
    }
  }
  // A weather name reads as the Weather Types catalog shows it (Clear is a sky there, not the
  // verb).
  int identity;
  const char* s = gtavi_tr_in_with_identity(k_weather_catalog.title, k_weather_options[v], &identity);
  return identity ? gtavi_str_copy(buf, cap, s) : gtavi_tr_copy(buf, cap, s);
}

// World > Atmosphere. Each stepper asks the worker (gtavi_worker_atmo) for a value. The worker
// refuses when a story scene has set one already, and reads its own write back. The description
// shows what the game holds now and whose value it is. Turn Off All Features returns all three to
// Natural, and the worker reads that back too.
static const char* const k_atmo_waves[GTAVI_ATMO_WAVE_OPTIONS] = {"Natural", "Calm",       "Choppy",
                                                                  "Rough",   "Very Rough", "Storm"};
static const char* const k_atmo_water[GTAVI_ATMO_WATER_OPTIONS] = {"Natural", "-5 m", "-2 m",
                                                                   "+1 m",    "+2 m", "+5 m"};
static const char* const k_atmo_puddles[GTAVI_ATMO_PUDDLE_OPTIONS] = {"Natural", "Dry", "Some",
                                                                      "Soaked"};
static const char* const k_atmo_wet_labels[GTAVI_ATMO_WET_OPTIONS] = {"Natural", "Damp", "Wet",
                                                                      "Soaked"};
static char s_atmo_desc[200];
static const char* atmo_desc(int32_t c, const char* what, void* user) {
  float v = 0.0f;
  const int32_t on = gtavi_atmo_read(user, c, &v);
  if (on < 0) {
    return 0;  // not readable in this build: the plain description
  }
  gtavi_writer w;
  gtavi_writer_init(&w, s_atmo_desc, (int)sizeof(s_atmo_desc));
  if (!on) {
    const gtavi_arg a = GTAVI_ARG_WORD(what);
    gtavi_put_fmt(&w, "{0} Now: the game's own.", &a, 1);
    return s_atmo_desc;
  }
  char reading[24];
  gtavi_writer rw;
  gtavi_writer_init(&rw, reading, (int)sizeof(reading));
  if (c == GTAVI_ATMO_WAVES) {
    const gtavi_arg b = GTAVI_ARG_INT((int32_t)(v + 0.5f));
    gtavi_put_fmt(&rw, "Beaufort {0}", &b, 1);
  } else if (c == GTAVI_ATMO_PUDDLES || c == GTAVI_ATMO_WET) {
    const gtavi_arg pct = GTAVI_ARG_INT((int32_t)(v * 100.0f + 0.5f));
    gtavi_put_fmt(&rw, "{0}% wet", &pct, 1);
  } else {
    const int32_t tenths = (int32_t)(v * 10.0f + (v < 0.0f ? -0.5f : 0.5f));
    gtavi_put(&rw, tenths < 0 ? "-" : "+");
    gtavi_put_fixed(&rw, tenths < 0 ? -tenths : tenths, 1);
    gtavi_put(&rw, " m");
  }
  const gtavi_arg a[2] = {GTAVI_ARG_WORD(what), gtavi_arg_raw(reading, GTAVI_RAW_RESOLVED_TEXT)};
  gtavi_put_fmt(&w,
                user && gtavi_atmo_mine(user, c, v) ? "{0} Now: {1}, set by the menu."
                                                  : "{0} Now: {1}, set by the game or a story scene.",
                a, 2);
  return s_atmo_desc;
}
static const char* atmo_waves_desc(const gtavi_menu_item* it, void* user) {
  (void)it;
  return atmo_desc(GTAVI_ATMO_WAVES, "How rough the sea is.", user);
}
static const char* atmo_water_desc(const gtavi_menu_item* it, void* user) {
  (void)it;
  return atmo_desc(GTAVI_ATMO_WATER, "Raises or lowers the sea, rivers and canals.", user);
}
static const char* atmo_puddles_desc(const gtavi_menu_item* it, void* user) {
  (void)it;
  return atmo_desc(GTAVI_ATMO_PUDDLES, "Puddles on the ground, with or without rain.", user);
}
static const char* atmo_wet_desc(const gtavi_menu_item* it, void* user) {
  (void)it;
  return atmo_desc(GTAVI_ATMO_WET, "How wet the roads and pavements look.", user);
}
static void atmo_wet_op(const gtavi_menu_item* it, gtavi_op_state* out, void* user) {
  (void)it;
  gtavi_atmo_op(user, GTAVI_ATMO_WET, out);
}
static void atmo_waves_op(const gtavi_menu_item* it, gtavi_op_state* out, void* user) {
  (void)it;
  gtavi_atmo_op(user, GTAVI_ATMO_WAVES, out);
}
static void atmo_water_op(const gtavi_menu_item* it, gtavi_op_state* out, void* user) {
  (void)it;
  gtavi_atmo_op(user, GTAVI_ATMO_WATER, out);
}
static void atmo_puddles_op(const gtavi_menu_item* it, gtavi_op_state* out, void* user) {
  (void)it;
  gtavi_atmo_op(user, GTAVI_ATMO_PUDDLES, out);
}
static const gtavi_menu_item k_atmo_items[] = {
    {GTAVI_STEPPER_F("Waves", &gtavi_menu_atmo[GTAVI_ATMO_WAVES], k_atmo_waves,
                     GTAVI_ATMO_WAVE_OPTIONS, gtavi_feature_atmo_waves),
     .id = 0x2301, .flags = GTAVI_ITEM_HOLDS | GTAVI_ITEM_NO_WRAP,
     .holds = GTAVI_HOLDS2(GTAVI_HELD2_WAVES), .target = GTAVI_TARGET_WORLD, .op = atmo_waves_op,
     .unavailable = release_unavailable, .describe = atmo_waves_desc,
     .desc = "How rough the sea is. Natural returns to the weather's own waves; a story scene's "
             "waves are left alone."},
    {GTAVI_STEPPER_F("Water Level", &gtavi_menu_atmo[GTAVI_ATMO_WATER], k_atmo_water,
                     GTAVI_ATMO_WATER_OPTIONS, gtavi_feature_atmo_water),
     .id = 0x2302, .flags = GTAVI_ITEM_HOLDS | GTAVI_ITEM_NO_WRAP, .op = atmo_water_op,
     .holds = GTAVI_HOLDS2(GTAVI_HELD2_WATER), .target = GTAVI_TARGET_WORLD,
     .unavailable = release_unavailable, .describe = atmo_water_desc,
     .desc = "Raises or lowers the sea, rivers and canals. Natural puts the water back; a level "
             "a story scene set is left alone."},
    {GTAVI_STEPPER_F("Puddles", &gtavi_menu_atmo[GTAVI_ATMO_PUDDLES], k_atmo_puddles,
                     GTAVI_ATMO_PUDDLE_OPTIONS, gtavi_feature_atmo_puddles),
     .id = 0x2303, .needs = GTAVI_ARM_ATMO,
     .flags = GTAVI_ITEM_HOLDS | GTAVI_ITEM_EXPERIMENTAL | GTAVI_ITEM_NO_WRAP,
     .holds = GTAVI_HOLDS2(GTAVI_HELD2_PUDDLES), .target = GTAVI_TARGET_WORLD,
     .op = atmo_puddles_op, .describe = atmo_puddles_desc, .unavailable = release_unavailable,
     .desc = "Puddles on the ground, with or without rain. Natural returns to the weather's own."},
    {GTAVI_STEPPER_F("Wet Roads", &gtavi_menu_atmo[GTAVI_ATMO_WET], k_atmo_wet_labels,
                     GTAVI_ATMO_WET_OPTIONS, gtavi_feature_atmo_wet),
     .id = 0x2305, .needs = GTAVI_ARM_ATMO,
     .flags = GTAVI_ITEM_HOLDS | GTAVI_ITEM_EXPERIMENTAL | GTAVI_ITEM_NO_WRAP,
     .holds = GTAVI_HOLDS2(GTAVI_HELD2_WET), .target = GTAVI_TARGET_WORLD, .op = atmo_wet_op,
     .unavailable = release_unavailable, .describe = atmo_wet_desc,
     .desc = "How wet the roads and pavements look, with or without rain. Natural returns to the "
             "weather's own."},
    {GTAVI_ACTION_F("Lightning Strike", gtavi_feature_lightning_strike), .id = 0x2304,
     .verb = "Strike", .op = gtavi_bolt_op,
     .desc = "A bolt of lightning with its thunder, 25 meters ahead of you. Nothing to undo."},
};
static const gtavi_menu_page g_atmo_page = {GTAVI_PAGE_F("Atmosphere", k_atmo_items), .id = 0x2300,
                                            .crumb = "Atmosphere", .hidden = gtavi_rows_hidden};

// Clear Area (world_clear.c): Cross asks, naming what the value
// says, and Clear removes it within 50 m; Cross again while it runs stops it.
static int32_t g_clear_kind;
static const char* const k_clear_kinds[] = {"People and Vehicles", "People", "Vehicles"};
static const int32_t k_clear_kind_of[] = {GTAVI_CLEAR_K_BOTH, GTAVI_CLEAR_K_PEOPLE,
                                          GTAVI_CLEAR_K_VEHICLES};
static const char* const k_clear_asks[] = {
    "Remove people and vehicles within 50 m? This cannot be undone. May disturb a mission.",
    "Remove people on foot within 50 m? This cannot be undone. May disturb a mission.",
    ("Remove vehicles and anyone in them within 50 m? This cannot be undone. "
     "May disturb a mission.")};
const char* gtavi_clear_question(int32_t* kinds) {
  const int32_t v = g_clear_kind >= 0 && g_clear_kind < 3 ? g_clear_kind : 0;
  *kinds = k_clear_kind_of[v];
  return k_clear_asks[v];
}
static void world_clear(int row, int32_t v, void* user) {
  (void)row;
  (void)v;
  gtavi_clear_request(user);  // what the question named
}
static void world_extinguish(int row, int32_t v, void* user) {
  (void)row;
  (void)v;
  gtavi_extinguish_request(user);
}
static const char* world_extinguish_unavailable(void* user) {
  gtavi_op_state o = {0};
  gtavi_extinguish_op(0, &o, user);
  return gtavi_op_busy(o.status) ? 0
                                 : gtavi_extinguish_unavailable(user);  // busy: shown on the row
}
// Reveal at Waypoint reveals the one map region containing the waypoint, and that stays in later
// saves with no undo, so Cross asks first. The game's check answers the same for a region already
// revealed and a point outside the map, so that result names both.
static void map_reveal_wp(int row, int32_t v, void* user) {
  (void)row;
  (void)v;
  gtavi_map_reveal(user);
}
static void map_reveal_wp_op(const gtavi_menu_item* it, gtavi_op_state* out, void* user) {
  (void)it;
  gtavi_map_reveal_op(user, out);
}
// The row stays usable while its reveal runs (its state shows there).
static const char* map_reveal_wp_reason(const gtavi_menu_item* it, void* user) {
  gtavi_op_state o = {GTAVI_STATUS_NONE, -1, 0, 0, 0, 0};
  gtavi_item_op(it, &o, user);
  if (gtavi_op_busy(o.status)) {
    return 0;
  }
  const char* r = gtavi_map_reveal_unavailable(user);
  return r ? r : gtavi_need_waypoint(user);
}
// Reveal by Sweep reveals points on a 200 m grid, plus one spot in each region of the game's files
// that the grid misses. It counts spots, and does not claim that every region was reached. It stays
// in the save, so Cross asks first. While it runs Cross stops it; what was sent stays revealed.
static void map_sweep(int row, int32_t v, void* user) {
  (void)row;
  (void)v;
  gtavi_map_sweep(user);
}
static void map_sweep_cancel(const gtavi_menu_item* it, void* user) {
  (void)it;
  gtavi_map_sweep_stop(user);
}
static const char* map_sweep_reason(const gtavi_menu_item* it, void* user) {
  gtavi_op_state o = {GTAVI_STATUS_NONE, -1, 0, 0, 0, 0};
  gtavi_item_op(it, &o, user);
  return gtavi_op_busy(o.status) ? 0 : gtavi_map_sweep_unavailable(user);
}
// Weapon Pickup (diagnostic builds only; elsewhere both rows are left out): puts one of the game's
// weapon pickups two metres ahead of you. A weapon taken this way is carried, not owned.
//
// The worker can judge a collection only from your side: the weapon was not with you at the drop
// and is later. A pickup that disappears without that reads as gone. The result shows on the row
// that asked. Place Weapon Pickup opens the whole weapon catalog; an entry says so if its key
// (catalog_weapon_pickups.h) was placed and taken on the console, and the rest are untried game
// data.
static uint32_t s_pickup_row;   // the row id whose press the worker's op belongs to
static int32_t s_pickup_entry;  // the catalog index Place was pressed on
static void world_pickup_remove(int row, int32_t v, void* user) {
  (void)row;
  (void)v;
  if (gtavi_pickup_remove(user)) {
    s_pickup_row = 0x021a;
  }
}
static void pickup_place(const gtavi_catalog_entry* e, void* user) {
  const int32_t i = gtavi_weapon_index(e);
  if (gtavi_pickup_drop(user, i)) {
    s_pickup_row = 0x0219;
    s_pickup_entry = i;
  }
}
static void pickup_place_op(const gtavi_catalog_entry* e, gtavi_op_state* out, void* user) {
  if (s_pickup_row == 0x0219 && gtavi_weapon_index(e) == s_pickup_entry) {
    gtavi_pickup_op(user, out);
  }
}
static const char* pickup_place_unavailable(const gtavi_catalog_entry* e, void* user) {
  gtavi_op_state o = {GTAVI_STATUS_NONE, -1, 0, 0, 0, 0};
  pickup_place_op(e, &o, user);
  if (gtavi_op_busy(o.status)) {
    return 0;
  }
  const char* r = gtavi_pickup_unavailable(user);
  return r                                             ? r
         : gtavi_pickup_state(user) != GTAVI_PK_S_NONE ? "Yours is still out: remove it first"
                                                       : 0;
}
static const char* pickup_place_meta(const gtavi_catalog_entry* e, void* user) {
  (void)user;
  return gtavi_pickup_tested(gtavi_weapon_index(e)) ? "Tested" : 0;
}
static const char* pickup_place_describe(const gtavi_catalog_entry* e, void* user) {
  (void)user;
  return gtavi_pickup_tested(gtavi_weapon_index(e))
             ? "Placed and taken on the console. Taken, the weapon is carried, not added to "
               "your owned weapons."
             : "One of the game's own pickups for it, untried on the console. Taken, the weapon "
               "is carried, not added to your owned weapons.";
}
static const gtavi_catalog k_pickup_catalog = {.title = "Place Weapon Pickup",
                                               .categories = gtavi_weapon_classes,
                                               .category_count = GTAVI_WEAPON_CLASS_COUNT,
                                               .entries = gtavi_weapon_entries,
                                               .entry_count = GTAVI_WEAPON_COUNT,
                                               .activate = pickup_place,
                                               .unavailable = pickup_place_unavailable,
                                               .verb = "Place",
                                               .category_hint = "Category",
                                               .label_text = gtavi_weapon_browse_label_text,
                                               .sort_key = gtavi_menu_catalog_sort_key,
                                               .page_id = 0x5210,
                                               .strings = gtavi_weapon_strings,
                                               .op = pickup_place_op,
                                               .meta = pickup_place_meta,
                                               .describe = pickup_place_describe,
                                               // A view over the weapon catalog, not a registered
                                               // catalog: a pin of 0x5210 could never resolve.
                                               .no_pin = 1};
static void world_pickup_op(const gtavi_menu_item* it, gtavi_op_state* out, void* user) {
  if (it->id == s_pickup_row) {
    gtavi_pickup_op(user, out);
  }
}
static int world_pickup_busy(const gtavi_menu_item* it, void* user) {
  gtavi_op_state o = {GTAVI_STATUS_NONE, -1, 0, 0, 0, 0};
  world_pickup_op(it, &o, user);
  return gtavi_op_busy(o.status);
}
static const char* world_pickup_remove_reason(const gtavi_menu_item* it, void* user) {
  if (world_pickup_busy(it, user)) {
    return 0;
  }
  const char* r = gtavi_pickup_unavailable(user);
  return r ? r : gtavi_pickup_state(user) != GTAVI_PK_S_PLACED ? "None of yours is out" : 0;
}
// World > Map Reveal: the reveals on a page of their own, behind one row that says they
// are permanent.
static const gtavi_menu_item k_map_reveal_items[] = {
    {GTAVI_ACTION_F("Reveal at Waypoint", map_reveal_wp), .id = 0x0217, .verb = "Reveal",
     .flags = GTAVI_ITEM_WHEEL_WAYPOINT, .reason = map_reveal_wp_reason, .op = map_reveal_wp_op,
     .confirm = "Reveal the waypoint's map region for good?",
     .desc = "Reveals the map region your waypoint is in. It stays revealed, also in later "
             "saves; there is no undo."},
    {GTAVI_ACTION_F("Reveal by Sweep", map_sweep), .id = 0x0218, .verb = "Reveal",
     .flags = GTAVI_ITEM_EXPERIMENTAL, .reason = map_sweep_reason, .op = gtavi_map_sweep_op,
     .cancel = map_sweep_cancel, .confirm = "Reveal the map's regions for good in this save?",
     .desc = "Reveals the map regions under a 200 m grid, then at one spot in each known region "
             "the grid misses. It stays revealed, also in later saves; there is no undo."},
};
static const gtavi_menu_page g_map_reveal_page = {GTAVI_PAGE_F("Map Reveal", k_map_reveal_items),
                                                  .id = 0x2a00, .crumb = "Map Reveal",
                                                  .hidden = gtavi_rows_hidden};
static const gtavi_menu_item k_world_items[] = {
    GTAVI_SECTION("Clock"),
    {GTAVI_SLIDER_F("Time of Day", &gtavi_menu_hour, 0, 23, 1, gtavi_feature_time),
     .flags = GTAVI_ITEM_CHOICE, .id = 0x0201, .fmt = GTAVI_FMT_HOUR,
     .desc = "Sets the hour and keeps the minute. The clock keeps running."},
    {GTAVI_SLIDER_F("Minute", &gtavi_menu_minute, 0, 59, 5, gtavi_feature_time_minute),
     .id = 0x0207, .big_step = 15, .value_text = minute_text, .flags = GTAVI_ITEM_CHOICE,
     .desc = "Sets the minute and keeps the hour."},
    {GTAVI_ACTION_F("+1 Hour", gtavi_feature_time_hour_up), .id = 0x0208, .verb = "Set",
     .desc = "Moves the clock an hour ahead. The date stays."},
    {GTAVI_ACTION_F("-1 Hour", gtavi_feature_time_hour_down), .id = 0x0209, .verb = "Set",
     .desc = "Moves the clock an hour back. The date stays."},
    {GTAVI_PARAM_OPTIONS_F("Time Preset", &g_time_preset, k_time_presets, GTAVI_TIME_PRESET_COUNT,
                           gtavi_feature_time_preset),
     .id = 0x0203, .verb = "Set", .desc = "Jumps the clock to a time of day."},
    {GTAVI_TOGGLE_BOUND_F("Freeze Time", clock_freeze_requested), .id = 0x0204,
     .holds = GTAVI_HOLDS(GTAVI_HELD_CLOCK), .target = GTAVI_TARGET_WORLD,
     .desc = "Stops the clock while on. A mission may restart it."},
    {GTAVI_STEPPER_BOUND_F("Slow Motion", k_slow_motion, GTAVI_TIMESCALE_COUNT,
                           timescale_requested),
     .id = 0x0205, .flags = GTAVI_ITEM_HOLDS | GTAVI_ITEM_NO_WRAP,
     .holds = GTAVI_HOLDS(GTAVI_HELD_TIMESCALE), .target = GTAVI_TARGET_WORLD,
     .desc = "Slows the game down. Off returns to normal speed."},
    {GTAVI_STEPPER_F("Time-Lapse", &g_timelapse, k_timelapse, GTAVI_TL_RATES,
                     gtavi_feature_timelapse),
     .id = 0x020c, .flags = GTAVI_ITEM_HOLDS | GTAVI_ITEM_NO_WRAP, .holds = GTAVI_HOLDS_NOTHING,
     .target = GTAVI_TARGET_WORLD,  // the clock runs on from where it is
     .desc = "Runs the clock fast: game minutes per second. Off lets it run normally again. Paused "
             "while Freeze Time is on."},
    GTAVI_SECTION("Weather"),
    {GTAVI_STEPPER_F("Weather", &gtavi_menu_weather, k_weather_options, GTAVI_WEATHER_OPTION_COUNT,
                     gtavi_feature_weather),
     .flags = GTAVI_ITEM_HOLDS, .id = WEATHER_ROW_ID, .value_text = weather_text,
     .unavailable = release_unavailable, .holds = GTAVI_HOLDS(GTAVI_HELD_WEATHER),
     .target = GTAVI_TARGET_WORLD, .desc = "Natural returns to the game's own weather."},
    {GTAVI_ACTION_F("Natural Weather", weather_natural), .id = 0x020a, .verb = "Restore",
     .unavailable = release_unavailable, .op = gtavi_weather_natural_op,
     .desc = "Returns to the game's weather cycle, even from a weather held by a mission."},
    {GTAVI_CATALOG_ITEM_F("Weather Types", &k_weather_catalog), .id = 0x020b,
     .desc = "Every weather type in the game, by kind. Cross applies one; Natural Weather undoes "
             "it. Dry Lightning picks the season's own version."},
    // Dry Lightning (0x020d) is the Weather Types entry of that name, which picks the season's
    // version as the row did. Its id stays retired.
    {GTAVI_SUBMENU_F("Atmosphere", &g_atmo_page), .id = 0x021c,
     .desc = "Waves, water level and lightning strikes."},
    // Calm Wind (0x020f) is gone: the game takes the larger of the row's 0 and another input, so 0
    // cannot calm the wind. Its id stays retired.
    GTAVI_SECTION("Around You"),
    {GTAVI_SLIDER_F("Traffic Density", &g_traffic, 0, 100, 10, gtavi_feature_traffic_density),
     .id = 0x0206, .fmt = GTAVI_FMT_PERCENT, .flags = GTAVI_ITEM_HOLDS,
     .holds = GTAVI_HOLDS_NOTHING, .target = GTAVI_TARGET_WORLD,  // a multiplier sent every frame
     .desc = "How many vehicles drive around. 100% is the game's own amount."},
    {GTAVI_SLIDER_F("Pedestrian Density", &g_ped_density, 0, 100, 10, gtavi_feature_ped_density),
     .id = 0x020e, .fmt = GTAVI_FMT_PERCENT, .flags = GTAVI_ITEM_HOLDS,
     .holds = GTAVI_HOLDS_NOTHING, .target = GTAVI_TARGET_WORLD,  // a multiplier sent every frame
     .desc = "How many people walk around. 100% is the game's own amount; 0% empties the streets "
             "of new passers-by."},
    {GTAVI_STEPPER_F("Crowd Panic", &g_crowd_panic, k_crowd_panic, 3, gtavi_feature_crowd_panic),
     .id = 0x021e, .needs = GTAVI_ARM_PANIC,
     .flags = GTAVI_ITEM_HOLDS | GTAVI_ITEM_EXPERIMENTAL | GTAVI_ITEM_NO_WRAP,
     .holds = GTAVI_HOLDS_NOTHING, .target = GTAVI_TARGET_WORLD,  // a flag sent every frame
     .desc = "Passers-by run from you while on. Bystanders: those with no quarrel with you; "
             "Everyone: all of them."},
    {GTAVI_ACTION_F("Extinguish Nearby Fires", world_extinguish), .id = 0x0211, .verb = "Put Out",
     .unavailable = world_extinguish_unavailable, .op = gtavi_extinguish_op,
     .desc = "Puts out the fires within 30 m of you. The result counts the fires put out."},
    {GTAVI_PARAM_OPTIONS_F("Clear Area", &g_clear_kind, k_clear_kinds, 3, world_clear),
     .id = 0x0223, .needs = GTAVI_ARM_CLEAR, .verb = "Clear",
     .confirm =
         "Remove people and vehicles within 50 m? This cannot be undone. May disturb a mission.",
     .unavailable = gtavi_clear_unavailable, .op = gtavi_clear_op, .cancel = gtavi_clear_cancel,
     .desc = "Removes people and traffic within 50 m for good. Never you, your vehicle or last one "
             "and its trailer, ones the menu spawned, your people or a story's. May disturb a "
             "mission."},
    {GTAVI_SUBMENU_F("Map Reveal", &g_map_reveal_page), .id = 0x0220,
     .desc = "Reveals map regions. A reveal is permanent on this save and cannot be undone."},
    GTAVI_SECTION("Objects"),
    {GTAVI_SUBMENU_F("Objects", &g_objects_page), .id = 0x0210, .needs = GTAVI_ARM_OBJECTS,
     .unavailable = gtavi_obj_unavailable,
     .desc = "Place props in front of you, then freeze, move, turn or delete them."},
    {GTAVI_CATALOG_ITEM_F("Place Weapon Pickup", &k_pickup_catalog), .id = 0x0219,
     .needs = GTAVI_ARM_PICKUP, .flags = GTAVI_ITEM_EXPERIMENTAL,
     .unavailable = gtavi_pickup_unavailable,
     .desc = "Diagnostic: the game's own pickup for any weapon, two meters ahead of you. Taken, "
             "the weapon is carried, not added to your owned weapons."},
    {GTAVI_ACTION_F("Remove Weapon Pickup", world_pickup_remove), .id = 0x021a,
     .needs = GTAVI_ARM_PICKUP, .verb = "Remove", .flags = GTAVI_ITEM_EXPERIMENTAL,
     .reason = world_pickup_remove_reason, .op = world_pickup_op,
     .desc = "Removes the pickup you placed, if it is still there. A weapon already taken from "
             "it stays in your hands."},
    GTAVI_SECTION("Activities"),
    {GTAVI_SUBMENU_F("Activities", &g_activities_page), .id = 0x021d,
     .flags = GTAVI_ITEM_EXPERIMENTAL, .desc = "Timed courses of our own: the Trench Dive."},
};
GTAVI_SHARED const gtavi_menu_page g_world_page = {GTAVI_PAGE_F("World", k_world_items),
                                                   .id = 0x0200, .crumb = "World",
                                                   .hidden = gtavi_rows_hidden};
