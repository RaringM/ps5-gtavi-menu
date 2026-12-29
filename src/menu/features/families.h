// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) RaringM
#pragma once

// Every family's worker interface, for a file that takes the whole worker: the tick, which names
// every unit through units.def, worker_blob.c, which includes every unit, and a test program. A
// unit or a page includes the headers of the families it uses.
#include "menu/features/mod_shop/mod_shop.h"
#include "menu/features/people/people.h"
#include "menu/features/player/player.h"
#include "menu/features/spawning/spawning.h"
#include "menu/features/studio/studio.h"
#include "menu/features/teleport/teleport.h"
#include "menu/features/vehicle/vehicle.h"
#include "menu/features/visuals/visuals.h"
#include "menu/features/weapons/weapons.h"
#include "menu/features/world/world.h"
