// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) RaringM
#pragma once

#include "menu/ui/menu_catalog.h"
#include "menu/ui/menu_detail.h"

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

// The detail card of a place (Teleport > Places).
//
// - Subtitle: the place's category ("Shops").
// - Distance: straight from the player to the place ("350 m", "4.2 km"), only while there is a
//   fresh read of the player's position; otherwise the field is left out.
// - Body: where you arrive. The recorded position is just outside the building in every category
//   tried, so the card does not promise an interior.
//
// There is no area or region field, because the place catalog has no such data.
int gtavi_place_detail(const gtavi_catalog_entry* e, gtavi_detail* out, void* user);
// Drive To shows the position instead of the teleport arrival note.
int gtavi_drive_place_detail(const gtavi_catalog_entry* e, gtavi_detail* out, void* user);

// Supplied by the worker: the player's position in game units, and 1, when a fresh read exists
// for the current player; 0 otherwise (no read yet, stale, no player, a character switch).
int gtavi_place_player_xyz(void* user, float out[3]);

// The card's "Distance" field from the player to `xyz` (straight line, in the theme's units), only
// while gtavi_place_player_xyz has a fresh read; 1 = added. Shared by every catalog of positions.
int gtavi_place_distance_field(gtavi_detail* out, const float xyz[3], void* user);
void gtavi_place_position_field(gtavi_detail* out, const float xyz[3], int has_height);
// "Northeast" for an offset (world metres, +X east, +Y north); NULL within 5 m. The distance field
// adds it as "Direction" (from the player to the place).
const char* gtavi_place_direction(float dx, float dy);

// Places rows' distance (catalog.meta): "350 m" / "820 ft" from the player in the
// theme's units, only while gtavi_place_player_xyz has a fresh read (NULL otherwise, never a
// guess). Follows the player as rows are rebuilt. NULL for an entry of another catalog.
const char* gtavi_place_meta(const gtavi_catalog_entry* e, void* user);

// Places > Browse By > Nearest: distance bands in the theme's units (metric 250 m, 1, 3, 6, 10 km;
// imperial 0.25, 1, 2, 4, 6 mi), each nearest first; empty bands are left out. Built from the
// position read when Places opens (gtavi_place_views_open, the catalog's on_open). Without a fresh
// read it stays empty until gtavi_place_views_tick (catalog.tick) can fill it. It is not sorted
// again while shown: reopen Places after moving.
#define GTAVI_PLACE_VIEWS 1
extern gtavi_catalog_view gtavi_place_views[GTAVI_PLACE_VIEWS];
void gtavi_place_views_open(void* user);
void gtavi_place_views_tick(void* user);

#ifdef __cplusplus
}
#endif
