// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) RaringM
#pragma once

#include "menu/ui/menu_item.h"

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

// Vehicle > Towing (catalog_towing.c, generated from the game's towing and recipe data): what the
// game's data says can tow or carry what, starting from the vehicle you drive.
// - The first row names the vehicle the list is for. "All Carriers" lists every model the data has
//   anything for.
// - Its links come in groups. "Tows: Any Setup" is listed for the model whatever its setup. "Tows:
//   Needs <Recipe>" is listed for one recipe (factory setup) only; the menu cannot read which
//   recipe a car has, so these rows never claim to fit the car you drive. "Carries" has the same
//   two. A load's note gives its position numbers ("Positions 0, 1").
// - A linked model that has links of its own (a boat trailer, a car carrier) opens its own page:
//   Bobcat XL -> Trailerboats1 -> Seashark. Two levels deep; the last level lists without opening.
// - The card of a row shows relation, setup, positions, model key and the linked model's own
//   counts. A model with no links reads "Nothing listed", an unknown one "Unlisted model".
//
// The links are information only. The first page also has Trailer (what is hitched now), Detach
// Trailer and Hitch a Trailer (worker GTAVI_TRL_*). What a trailer carries now is not read. A row's
// id is a hash of (carrier model, relation, recipe key, linked model, positions), so it does not
// depend on its place in the list.
extern const struct gtavi_menu_page gtavi_towing_page;

// The stable id of a link row: (carrier model, relation, recipe key, peer model, positions) folded
// to 31 bits with bit 30 set. Exposed for the host test (unique within every carrier's list).
uint32_t gtavi_towing_link_id(uint64_t carrier, uint32_t link);

#ifdef __cplusplus
}
#endif
