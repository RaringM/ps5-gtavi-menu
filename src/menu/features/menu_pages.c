// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) RaringM
#include "menu_pages.h"
#include "menu/ui/menu_catalog.h"

#include "generated/catalog_paint.h"
#include "generated/catalog_places.h"
#include "generated/catalog_stunts.h"
#include "generated/catalog_vehicles.h"
#include "generated/catalog_weapons.h"
#include "menu/features/mod_shop/mod_shop_pages_builds.h"
#include "menu/features/mod_shop/mod_shop_pages_paint_palette.h"
#include "menu/features/mod_shop/mod_shop_pages_parts.h"
#include "menu/features/settings/settings_pages_appearance.h"
#include "menu/features/settings/settings_pages_keep.h"
#include "menu/features/teleport/teleport_pages_places.h"
#include "menu/features/teleport/teleport_pages_stunts.h"
#include "menu/features/vehicle/vehicle_pages_towing.h"
#include "menu/features/weapons/weapons_pages.h"
#include "menu/features/weapons/weapons_pages_loadouts.h"
#include "menu/ui/menu_favorites.h"
#include "menu/ui/menu_format.h"  // the Money rows' value text
#include "menu/ui/menu_keyboard.h"

#include "menu/core/worker_access.h"
#include "menu/features/people/people_pages.h"
#include "menu/features/people/people_pages_animations.h"
#include "menu/features/player/player_pages.h"
#include "menu/features/settings/settings_pages.h"
#include "menu/features/spawning/spawning_pages.h"
#include "menu/features/spawning/spawning_pages_play_as.h"
#include "menu/features/studio/studio_pages.h"
#include "menu/features/teleport/teleport_pages.h"
#include "menu/features/teleport/teleport_pages_activities.h"
#include "menu/features/vehicle/vehicle_pages.h"
#include "menu/features/visuals/visuals_pages.h"
#include "menu/features/world/world_pages.h"

// Ids: page 0xPP00, item 0xPPII (stable across releases; the presenter remembers selections and
// favorites by id). Root 0x0000, Player 0x01, World 0x02, Teleport 0x03 (Locations 0x31),
// Vehicle 0x04, Settings 0x09.
GTAVI_SHARED const char* const k_ghost_steps[GTAVI_GHOST_STEPS] = {"Off", "A Little", "Half",
                                                                   "Mostly"};
GTAVI_SHARED const char* ghost_reason(void* user) {
  return gtavi_ghost_unavailable(user, GTAVI_GHOST_PLAYER);
}

// --- Rows this build offers ---
// A row can need a diagnostic arm (`.needs`, a name of core/arms.def). A build without that arm
// leaves the row out instead of showing it locked. A row that is only unavailable now (no vehicle,
// a mission, nobody near) stays.
//
// Static pages give gtavi_rows_hidden as the page's `hidden`; menu_item.h then also leaves out a
// section without rows and a submenu whose page is empty. Provider pages ask gtavi_item_offered for
// their own rows. Favourites and the Quick Wheel follow the same rule, and the "Not available in
// this build" locks ask gtavi_arm_has.
GTAVI_SHARED int gtavi_item_offered(const gtavi_menu_item* it, void* user) {
  return !it->needs || gtavi_arm_has(user, it->needs);
}
int gtavi_rows_hidden(const gtavi_menu_item* it, void* user) {
  return !gtavi_item_offered(it, user);
}

// Live readings for Player > Status; the worker's context sample is the only writer. Until a sample
// with a player exists the rows read as unknown (a dash), never as a real zero.
gtavi_readings gtavi_menu_readings;

// Actor a[i]'s row name: the model's name once the ped catalog gave it ("Abel", "Hiker Casual 2"
// for a second actor of the same model), else people_name's "Person 3" (ui/menu_names.h).
GTAVI_SHARED void people_actor_name(char* out, int cap, const gtavi_actor_info* a, int n, int i) {
  const char* name = (i >= 0 && i < n) ? gtavi_ped_name(a[i].model) : 0;
  if (!name) {
    // Spawn Someone offers only named models, so a spawned actor the catalog does not list is a
    // lookalike: most of the build's people models have no name it gives back as text.
    const gtavi_name_slot* p =
        (i >= 0 && i < n && a[i].spawned) ? gtavi_name_find(GTAVI_DCAT_PEDS, a[i].model) : 0;
    if (p && p->state == GTAVI_NAME_UNLISTED) {
      gtavi_writer w;
      gtavi_writer_init(&w, out, cap);
      const gtavi_arg id[1] = {GTAVI_ARG_INT((int32_t)a[i].id)};
      gtavi_put_fmt(&w, "Lookalike {0}", id, 1);
      return;
    }
    people_name(out, cap, (i >= 0 && i < n) ? a[i].id : 0);
    return;
  }
  int nth = 1;
  for (int j = 0; j < i; ++j) {
    const char* o = gtavi_ped_name_peek(a[j].model);
    nth += o && gtavi_name_same(o, name);
  }
  gtavi_name_label(out, cap, name, nth);
}
static void people_spawn_ped(const gtavi_dcat_entry* e, void* user) {
  if (gtavi_actor_spawn_entry(user, e->id)) {
    s_people_req_row = 0;
  }
}
static const char* people_spawn_ped_reason(const gtavi_dcat_entry* e, void* user) {
  (void)e;
  return gtavi_actor_spawn_unavailable(user);
}
static void people_spawn_ped_op(const gtavi_dcat_entry* e, gtavi_op_state* out, void* user) {
  gtavi_actor_spawn_op(user, e->id, out);
}
static const char* people_spawn_ped_describe(const gtavi_dcat_entry* e, void* user) {
  (void)user;
  if (e->flags & GTAVI_DCAT_F_NEW) {
    return "New in this build's files and not spawned in a run yet: it may not appear, or look "
           "wrong.";
  }
  return (e->flags & GTAVI_DCAT_F_ANIMAL) ? "An animal. Check State under With You."
         : (e->flags & GTAVI_DCAT_F_STORY)
             ? "A story character's model (not the character)."
             : "Appears a few steps ahead. Check State under With You.";
}
GTAVI_SHARED const gtavi_dcat_view k_ped_view = {.catalog = GTAVI_DCAT_PEDS,
                                                 .page_id = 0x3820,
                                                 .title = "Spawn Someone",
                                                 .verb = "Spawn",
                                                 .activate = people_spawn_ped,
                                                 .unavailable = people_spawn_ped_reason,
                                                 .op = people_spawn_ped_op,
                                                 .describe = people_spawn_ped_describe,
                                                 .beta_flags = GTAVI_DCAT_F_NEW};

// The daemon catalog views whose entries pin (menu_favorites.h), keyed by the view's page_id
// (the browser's favourites, ui/menu_browser.c).
static const gtavi_dcat_view* const k_dcat_views[] = {&k_ped_view, &k_pa_model_view,
                                                      &k_wardrobe_view};
GTAVI_SHARED const gtavi_dcat_view* gtavi_dview_of(uint32_t page_id) {
  for (unsigned i = 0; i < sizeof(k_dcat_views) / sizeof(k_dcat_views[0]); ++i) {
    if (k_dcat_views[i]->page_id == page_id) {
      return k_dcat_views[i];
    }
  }
  return 0;
}

// Display-name sort keys for the catalogs that show game names (menu_catalog.h sort_key).
int gtavi_menu_catalog_sort_key(uint32_t hash, uint8_t* key, void* user) {
  return gtavi_worker_sort_key((gtavi_worker_mem*)user, hash, key);
}

static const gtavi_menu_item k_root_items[] = {
    {GTAVI_SUBMENU_F("Player", &g_player_page), .icon = GTAVI_ICON_PLAYER, .id = 0x0001,
     .desc = "God Mode, health, armor, abilities, No-Clip, clothes and money. BETA features may "
             "fail or behave unexpectedly."},
    {GTAVI_SUBMENU_F("People", &g_people_page), .icon = GTAVI_ICON_PEOPLE, .id = 0x0007,
     .desc = "Recruit or spawn people, give them orders, rides and animations, or use Play As to "
             "control someone else."},
    {GTAVI_SUBMENU_F("World", &g_world_page), .icon = GTAVI_ICON_WORLD, .id = 0x0002,
     .desc = "Set or freeze the time, change the weather and traffic, reveal the map or spawn "
             "objects."},
    {GTAVI_SUBMENU_F("Teleport", &g_teleport_page), .icon = GTAVI_ICON_TELEPORT, .id = 0x0003,
     .desc = "Your waypoint, map icons, known places, places you saved or exact coordinates."},
    {GTAVI_SUBMENU_F("Vehicle", &g_vehicle_page), .icon = GTAVI_ICON_VEHICLE, .id = 0x0004,
     .desc = "Spawning, Mod Shop, repairs and controls for your vehicle."},
    {GTAVI_SUBMENU_F("Weapons", &gtavi_menu_weapons_page), .icon = GTAVI_ICON_WEAPONS, .id = 0x0005,
     .desc = "Ammo, the Weapon Browser and your loadouts."},
    {GTAVI_SUBMENU_F("Visuals", &g_visuals_page), .icon = GTAVI_ICON_APPEARANCE, .id = 0x0006,
     .desc = "Screen effects, on-screen info and camera options."},
    {GTAVI_SUBMENU_F("Settings", &g_settings_page), .icon = GTAVI_ICON_SETTINGS, .id = 0x0009,
     .desc = "Turn off all features, remove spawned people and objects, or change the menu's "
             "appearance, controls and language."},
    {GTAVI_FAVORITES_ITEM_F("Favorites"), .icon = GTAVI_ICON_FAVORITES, .id = 0x000a,
     .desc = "Your pinned options. Square pins or unpins one."},
};
const gtavi_menu_page gtavi_menu_root = {GTAVI_PAGE_F("Story Menu", k_root_items), .id = 0x0000};

// The catalogs a favourite or a saved Recent list can name (menu_catalog.h): by page_id, so a
// pinned vehicle, weapon or place is found again in any order and after the tables change. Every
// catalog whose entries can be pinned belongs here (runtime catalogs set no_pin and do not).
const gtavi_catalog* const gtavi_catalog_registry[] = {&k_vehicle_catalog,
                                                       &k_place_catalog,
                                                       &gtavi_weapon_catalog,
                                                       &gtavi_paint_palette_primary,
                                                       &gtavi_paint_palette_secondary,
                                                       &k_effect_catalog,
                                                       &k_weather_catalog,
                                                       &gtavi_stunt_catalog,
                                                       &k_scen_catalog,
                                                       &k_perf_catalog,
                                                       &k_dive_catalog,
                                                       &gtavi_paint_palette_body,
                                                       &gtavi_paint_palette_rim,
                                                       &gtavi_paint_palette_accent};  // append: index = setting
const uint32_t gtavi_catalog_registry_count =
    sizeof(gtavi_catalog_registry) / sizeof(gtavi_catalog_registry[0]);
