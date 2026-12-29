// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) RaringM
#pragma once

#include "menu/ui/menu_item.h"

#ifdef __cplusplus
extern "C" {
#endif

// The Saved Builds page: up to GTAVI_PREFS_BUILDS saved vehicle configurations, kept in
// the settings (menu_prefs.h) and never applied by themselves. The page never calls the game or
// writes the settings: the worker, their only writer, serves every request.
// - The builds come first, so the page opens on one, then a "Manage" heading over Save Current
//   Build. A row shows "45 fitted", the primary colour and a card (model, slots saved, parts,
//   paint), and opens that build's page.
// - Save Current Build captures the car you drive, every slot and then its paint, and names the
//   build after the model ("Buffalo", "Buffalo 2"). If a slot or paint item stays unreadable the
//   save is refused, so a stored build is always complete.
// - Apply to This Vehicle puts on the parts, then the paint; it is locked for another model ("For
//   another model: Buffalo"). DONE only when every step landed, PARTIAL with what landed and why
//   the rest did not, FAILED when nothing did, CANCELLED when the vehicle changed.
// - Spawn This Build spawns the model, seats the player, reads its parts and then does the same.
// - Delete Build asks first, then goes back to the list.
extern const struct gtavi_menu_page gtavi_builds_page;

// A vehicle card's picture (catalog_vehicles.h gtavi_vehicle_picture_keys, 2:1), for the cards of
// Spawn Vehicle, Saved Builds and the mod shop. While the card is built it keeps asking the worker
// for that picture (gtavi_preview_request), which keeps it loaded, and sets the card's slot from
// the worker's state. A build that cannot draw pictures has no slot at all; a model without a
// picture reads "No preview".
struct gtavi_detail;
// A vehicle card's Picture page (its last R3 page): offered only when the build has the picture
// route and the model has a picture key (gtavi_vehicle_card_pictured); the page requests the
// picture while shown (keep-alive) and says whether it is loading, shown or missing.
int gtavi_vehicle_card_pictured(void* user, uint64_t model);
void gtavi_vehicle_card_picture(struct gtavi_detail* d, uint64_t model, void* user);

#ifdef __cplusplus
}
#endif
