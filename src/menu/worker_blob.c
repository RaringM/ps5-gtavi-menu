// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) RaringM
// Everything that runs inside the game, compiled as one file: the list below is the worker.
//
// One translation unit gives a single object with no undefined symbols, which is what the loader's
// relocator (gtavi_cave_worker_relocate) can place in the game. The build flags that keep it so
// (hidden visibility, no jump tables, no unwind data) are in make/profiles/production.mk; the
// functions the loader looks up in it are named there too (WORKER_BLOB_ROOTS).

// Optional modules this TU defines, so menu_core.c declares them plainly (not weak).
#define GTAVI_HAVE_FAVORITES 1
// One translation unit: helpers shared between worker units keep static linkage
// (worker_internal.h).
#define GTAVI_WORKER_BLOB 1

// The pages (features, *_pages*.c) stand between GTAVI_PAGES_BEGIN and GTAVI_PAGES_END, which make
// clang optimise them for size: they run only while the menu is open, and they are a quarter of the
// code. mod_shop_pages_parts.c alone stands outside, because the parts list takes the most time of
// any page to build and needs the setting for speed.
//
// clang gives the attribute to every function declared between the two, and a declaration passes it
// on to the definition in another unit. So a header that declares another unit's functions, or
// defines one, is included before the first page unit, and a page unit does not declare another
// unit's function itself.
#ifdef __clang__
#define GTAVI_PAGES_BEGIN \
  _Pragma("clang attribute push(__attribute__((minsize)), apply_to = function)")
#define GTAVI_PAGES_END _Pragma("clang attribute pop")
#else
#define GTAVI_PAGES_BEGIN
#define GTAVI_PAGES_END
#endif

// The include order is the translation unit's order (code, literal and constant-pool placement):
// clang-format would sort it, so keep it unformatted.
// clang-format off
#include "generated/catalog_vehicles.c"
#include "generated/catalog_places.c"
#include "generated/catalog_factory.c"
#include "generated/catalog_stunts.c"
#include "generated/catalog_paint.c"
#include "generated/catalog_weapons.c"
#include "generated/catalog_scenarios.c"
#include "generated/catalog_towing.c"
#include "menu/present/hud_hook.c"
#include "menu/present/hud_draw.c"
#include "menu/present/hud_build.c"
#include "menu/present/hud_frame.c"
#include "menu/present/hud_icons.c"
#include "menu/present/hud_rows.c"
#include "menu/present/hud_layout.c"
#include "menu/present/hud_card.c"
#include "menu/present/hud_overlays.c"
#include "menu/present/hud_speedo.c"
#include "menu/present/hud_wheel.c"
#include "menu/present/hud_page.c"
#include "menu/present/hud_present.c"
#include "menu/present/hud_theme.c"
// What the page units use from units outside the markers (see GTAVI_PAGES_BEGIN).
#include "menu/features/families.h"
#include "menu/features/menu_pages.h"
#include "menu/features/mod_shop/mod_shop_pages_parts.h"
#include "menu/features/teleport/teleport_pages_places.h"
#include "menu/features/weapons/weapons_stow.h"
#include "menu/ui/menu_rcat.h"
#include "menu/ui/menu_theme_ini.h"
GTAVI_PAGES_BEGIN
#include "menu/features/settings/settings_pages_appearance.c"
#include "menu/features/mod_shop/mod_shop_pages_builds.c"
GTAVI_PAGES_END
#include "menu/ui/menu_catalog.c"
#include "menu/ui/menu_color.c"
#include "menu/ui/menu_core.c"
#include "menu/ui/menu_favorites.c"
#include "menu/ui/menu_filter.c"
#include "menu/ui/menu_format.c"
#include "menu/ui/menu_slots.c"
#include "menu/ui/menu_input.c"
GTAVI_PAGES_BEGIN
#include "menu/features/settings/settings_pages_keep.c"
GTAVI_PAGES_END
#include "menu/ui/menu_keyboard.c"
GTAVI_PAGES_BEGIN
#include "menu/features/weapons/weapons_pages_loadouts.c"
#include "menu/features/weapons/weapons_pages.c"
GTAVI_PAGES_END
#include "menu/ui/menu_nav.c"
#include "menu/ui/menu_browser.c"
#include "menu/ui/menu_names.c"
GTAVI_PAGES_BEGIN
#include "menu/features/menu_pages.c"
#include "menu/features/studio/studio_pages.c"
#include "menu/features/player/player_pages.c"
#include "menu/features/vehicle/vehicle_pages.c"
#include "menu/features/world/world_pages.c"
#include "menu/features/teleport/teleport_pages.c"
#include "menu/features/settings/settings_pages.c"
#include "menu/features/people/people_pages_animations.c"
#include "menu/features/spawning/spawning_pages.c"
#include "menu/features/mod_shop/mod_shop_pages.c"
#include "menu/features/teleport/teleport_pages_activities.c"
#include "menu/features/people/people_pages.c"
#include "menu/features/visuals/visuals_pages.c"
#include "menu/features/spawning/spawning_pages_play_as.c"
#include "menu/features/people/people_pages_nearby.c"
#include "menu/features/mod_shop/mod_shop_pages_paint_palette.c"
GTAVI_PAGES_END
#include "menu/features/mod_shop/mod_shop_pages_parts.c"
GTAVI_PAGES_BEGIN
#include "menu/features/teleport/teleport_pages_places.c"
#include "menu/features/teleport/teleport_pages_stunts.c"
GTAVI_PAGES_END
#include "menu/ui/menu_rcat.c"
GTAVI_PAGES_BEGIN
#include "menu/features/vehicle/vehicle_pages_towing.c"
GTAVI_PAGES_END
#include "menu/ui/menu_scene.c"
#include "menu/ui/menu_theme.c"
#include "menu/ui/menu_theme_ini.c"
#include "menu/present/pad_hook.c"
#include "menu/present/sf_api.c"
#include "menu/core/worker_tick.c"
#include "menu/features/spawning/spawning_list.c"
#include "menu/core/worker_access.c"
#include "menu/core/worker_syskb.c"
#include "menu/features/world/world_atmosphere.c"
#include "menu/features/teleport/teleport_course.c"
#include "menu/features/visuals/visuals_effects.c"
#include "menu/features/visuals/visuals_camera.c"
#include "menu/features/weapons/weapons_return.c"
#include "menu/features/player/player_noclip.c"
#include "menu/features/teleport/teleport_trip.c"
#include "menu/features/teleport/teleport_locations.c"
#include "menu/features/teleport/teleport_map.c"
#include "menu/features/world/world_time.c"
#include "menu/core/worker_pictures.c"
#include "menu/features/vehicle/vehicle_body.c"
#include "menu/features/vehicle/vehicle_controls.c"
#include "menu/features/vehicle/vehicle_actions.c"
#include "menu/features/weapons/weapons_give.c"
#include "menu/features/weapons/weapons_loadouts.c"
#include "menu/features/weapons/weapons_basics.c"
#include "menu/features/player/player_self.c"
#include "menu/features/player/player_wanted.c"
#include "menu/features/people/people_anim.c"
#include "menu/features/people/people_anim_registry.c"
#include "menu/features/people/people_looked_at.c"
#include "menu/features/vehicle/vehicle_towing.c"
#include "menu/features/vehicle/vehicle_enter.c"
#include "menu/features/weapons/weapons_pickup.c"
#include "menu/features/people/people_styles.c"
#include "menu/features/people/people_tasks.c"
#include "menu/features/people/people_chauffeur.c"
#include "menu/features/people/people_actors.c"
#include "menu/features/people/people_ride.c"
#include "menu/features/people/people_orders.c"
#include "menu/features/people/people_follow.c"
#include "menu/features/people/people_release.c"
#include "menu/features/people/people_group.c"
#include "menu/features/people/people_nearby.c"
#include "menu/features/people/people_actors_tick.c"
#include "menu/game/game_natives.c"
#include "menu/game/game_entity.c"
#include "menu/game/game_read.c"
#include "menu/game/game_inventory.c"
#include "menu/game/game_text.c"
#include "menu/game/game_vm.c"
#include "menu/game/game_stream.c"
#include "menu/core/worker_math.c"
#include "menu/core/worker_character_hold.c"
#include "menu/core/worker_context.c"
#include "menu/core/worker_notify.c"
#include "menu/core/worker_settings.c"
#include "menu/core/worker_daemon_catalogs.c"
#include "menu/core/worker_arms.c"
#include "menu/core/worker_held.c"
#include "menu/core/worker_diag.c"
#include "menu/features/spawning/spawning_worker.c"
#include "menu/features/spawning/spawning_objects.c"
#include "menu/features/player/player_money.c"
#include "menu/features/vehicle/vehicle_handling.c"
#include "menu/features/weapons/weapons_shot_effects.c"
#include "menu/features/spawning/spawning_play_as.c"
#include "menu/features/studio/studio_worker.c"
#include "menu/features/studio/studio_outfits.c"
#include "menu/features/studio/studio_witness.c"
#include "menu/features/studio/studio_job.c"
#include "menu/features/studio/studio_clothes.c"
#include "menu/features/studio/studio_takeoff.c"
#include "menu/features/visuals/visuals_ghost.c"
#include "menu/features/weapons/weapons_stow.c"
#include "menu/features/world/world_clear.c"
#include "menu/features/vehicle/vehicle_trunk.c"
#include "menu/features/player/player_telekinesis.c"
#include "menu/features/vehicle/vehicle_weapons.c"
#include "menu/features/mod_shop/mod_shop_paint_requests.c"
#include "menu/features/mod_shop/mod_shop_paint.c"
#include "menu/features/mod_shop/mod_shop_paint_preview.c"
#include "menu/features/mod_shop/mod_shop_paint_tick.c"
#include "menu/features/mod_shop/mod_shop_names.c"
#include "menu/features/mod_shop/mod_shop_parts_unlisted.c"
#include "menu/features/mod_shop/mod_shop_parts_list.c"
#include "menu/features/mod_shop/mod_shop_parts.c"
#include "menu/features/mod_shop/mod_shop_parts_queries.c"
#include "menu/features/mod_shop/mod_shop_batch.c"
#include "menu/features/mod_shop/mod_shop_builds.c"
#include "menu/features/mod_shop/mod_shop_paint_palette.c"
// clang-format on
