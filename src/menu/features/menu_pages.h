// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) RaringM
#pragma once

#include "menu/core/blob_linkage.h"
#include "menu/core/worker_access.h"
#include "menu/features/people/people.h"  // gtavi_actor_info
#include "menu/features/settings/settings_pages.h"
#include "menu/features/studio/studio_pages.h"
#include "menu/features/visuals/visuals.h"  // GTAVI_GHOST_STEPS
#include "menu/ui/menu_browser.h"
#include "menu/ui/menu_item.h"
#include "menu/ui/menu_keyboard.h"
#include "menu/ui/menu_names.h"

#ifdef __cplusplus
extern "C" {
#endif

// The menu's root page, the one thing the engine (item model, navigation, layout, core) knows of
// the menu's content. A test or another build can bring a different menu by defining another root.
//
// Pages and worker both run on the hooked game thread, so a callback may read the game here (Save
// Outfit captures the current look). Changes are queued for the worker's tick.
//
// One row from end to end, World > Freeze Time:
// - The row in world_pages.c names the field of the worker's memory that holds its request
//   (GTAVI_TOGGLE_BOUND_F, core/worker_access.h).
// - On a press gtavi_item_fire in ui/menu_core.c writes that field, clock_freeze_requested.
// - Each tick core/units.def dispatches gtavi_worker_world (world_time.c). On a change it calls
//   PAUSE_CLOCK once, pinned to the home script.
// - game/worker_natives.def maps that name to GTAVI_PAUSE_CLOCK_LIVE in the target's gameplay
//   parameters.
extern const gtavi_menu_page gtavi_menu_root;

// Switches the rows off, through their callbacks or bindings on the static gameplay pages, and
// handles Keep Up, Weather Types and the screen effects separately (settings_pages.c). all = 0:
// Turn Off All. all = 1: unloading, which includes rows already at rest. The worker binds this
// function weakly, so another menu must supply its own.
void gtavi_menu_release_rows(void* user, int all);

// menu_pages.c helpers the other page units (weapons_pages.c) use.
// A static page's `hidden`: a row this build does not offer (by id, its capability bit).
int gtavi_rows_hidden(const gtavi_menu_item* it, void* user);
// Display-name sort keys for the catalogs that show game names (menu_catalog.h sort_key).
int gtavi_menu_catalog_sort_key(uint32_t hash, uint8_t* key, void* user);

// What menu_pages.c defines for the family page files.
// Every person's name buffer holds a full row label: the longest generated ped name ("Dog
// Terrierbullpitamericanstray (M) 2") is 35 bytes, and the scene keeps 47 (GTAVI_SCENE_LABEL).
#define PEOPLE_NAME_CAP GTAVI_SCENE_LABEL
GTAVI_SHARED const char* ghost_reason(void* user);
GTAVI_SHARED_DECL const char* const k_ghost_steps[GTAVI_GHOST_STEPS];
GTAVI_SHARED_DECL const gtavi_dcat_view k_ped_view;
GTAVI_SHARED void people_actor_name(char* out, int cap, const gtavi_actor_info* a, int n, int i);

#ifdef __cplusplus
}
#endif
