// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) RaringM
#pragma once

#include "menu/ui/menu_catalog.h"

#ifdef __cplusplus
extern "C" {
#endif

const char* gtavi_parts_stage_name(uint32_t token);
int gtavi_parts_is_removal_token(uint32_t token);

// Vehicle > Mod Shop > Parts: the parts that fit the vehicle you drive, by slot, in a catalog built
// at run time (menu_rcat.h) from the worker's gtavi_vparts_* cache.
// - The slots are listed when Parts is entered. Until the worker has finished its walk one "Reading
//   parts" row stands in, and is replaced as soon as they are ready. A slot's parts load when it is
//   entered; one without a name in the game reads "Part N".
// - The fitted part reads "Installed". The part the slot had when the menu first saw the vehicle,
//   maybe already custom, reads "As Found". Cross fits a part. Every slot starts with Restore As
//   Found.
// - Fitting a part keeps the rows usable. If the same vehicle gets a new list
//   (gtavi_vparts_bind_gen unchanged), each shown slot follows its category to its new place, and
//   stays usable while it has the same parts in the same order. A slot whose parts changed locks
//   ("The part list changed") until it is entered again. Another vehicle locks every row ("The
//   vehicle changed"), because their numbers would mean other parts. The slots are listed again
//   once the browser is left.
// - Why Parts is unavailable comes from gtavi_vparts_unavailable.
extern gtavi_catalog gtavi_parts_catalog;
// The Parts row's availability, description of the walk and its state (the Vehicle page row).
const char* gtavi_parts_row_unavailable(void* user);
void gtavi_parts_row_op(const gtavi_menu_item* it, gtavi_op_state* out, void* user);
// The id of a row that opens Parts on the towing slot (Vehicle > Towing > Fit a Tow Hitch): the
// categories page starts on gtavi_trailer_hitch_slot's slot when that row opened it.
#define GTAVI_PARTS_FROM_TOW_HITCH 0x00c40043u
// Mod Shop groups: a row with one of these ids that opens
// gtavi_parts_catalog shows only its groups' slots (GTAVI_VP_GROUP_*) under the group's title;
// any other row opens every slot. GTAVI_PARTS_SHOP_ALL is the unfiltered All Parts row's id.
#define GTAVI_PARTS_SHOP_PANEL_PAINT 0x4421u  // Body, Interior, Wheel, Engine and Chassis Paint
#define GTAVI_PARTS_SHOP_LIVERY 0x4422u       // Paint: liveries and paint layers
#define GTAVI_PARTS_SHOP_WHEELS 0x4423u
#define GTAVI_PARTS_SHOP_BODY 0x4424u
#define GTAVI_PARTS_SHOP_INTERIOR 0x4425u
#define GTAVI_PARTS_SHOP_LIGHTS 0x4426u
#define GTAVI_PARTS_SHOP_WINDOWS 0x4427u
#define GTAVI_PARTS_SHOP_STICKERS 0x4428u
#define GTAVI_PARTS_SHOP_PERFORMANCE 0x4429u
#define GTAVI_PARTS_SHOP_EXTRAS 0x442au  // Utility
#define GTAVI_PARTS_SHOP_CONDITION 0x442bu
#define GTAVI_PARTS_SHOP_OTHER 0x442cu
#define GTAVI_PARTS_SHOP_PLATES 0x442du
#define GTAVI_PARTS_SHOP_ALL 0x0418u  // the former Parts row: every slot, under group headings
// On the Liveries row and on each livery slot, also when the slot is reached through All Parts.
#define GTAVI_PARTS_LIVERY_WARNING \
  "A livery can change your car's color. A save can keep the changed color."
// Fitting a Plate Text part writes its text over the plate's own, and taking the part off does not
// bring that back.
#define GTAVI_PARTS_PLATE_TEXT_WARNING \
  "A preset text replaces the plate's own. Restore As Found cannot bring that back."
// A shop group row's reason (item-aware): the Parts row's own reasons first, then "none on this
// vehicle" once the walk has listed its slots and none falls in the row's groups. Rows never come
// and go: a group the car lacks stays in place, unavailable, so the page does not shift when the
// walk finishes.
const char* gtavi_parts_shop_reason(const gtavi_menu_item* it, void* user);

#ifdef __cplusplus
}
#endif
