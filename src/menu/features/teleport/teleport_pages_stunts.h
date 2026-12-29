// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) RaringM
#pragma once

#include "menu/ui/menu_catalog.h"

#ifdef __cplusplus
extern "C" {
#endif

// Teleport > Stunt Spots (catalog_stunts.c): vehicle jumps, flights under bridges and base jumps
// from the game's own point-of-interest data, by category. Names are the game's text (fallback
// "Jump 1a2b3c4d"). The card shows the category, the distance and the game's challenge description
// where there is one. Cross teleports to the record's first anchor. An anchor is where the activity
// is, not a checked arrival point; the teleport's own safe placement decides the final spot.
extern const gtavi_catalog gtavi_stunt_catalog;

// "Time a Take": the first row of every Stunt Spots category. Cross arms one take on the vehicle
// you drive and the row follows it: PENDING "Armed" until takeoff, LOADING in the air, DONE with
// the time from takeoff to touchdown, CANCELLED with why. In a build that cannot read wheel contact
// the row is locked with that reason. A pure mapping from the take's state, public for its host
// test.
void gtavi_stunt_take_op(const void* status, void* op);

#ifdef __cplusplus
}
#endif
