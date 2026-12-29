// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) RaringM
#pragma once

#include "menu/core/blob_linkage.h"
#include "menu/core/worker_access.h"
#include "menu/features/spawning/spawning.h"
#include "menu/ui/menu_catalog.h"

// What spawning_pages.c defines for the other page files.
GTAVI_SHARED_DECL const gtavi_menu_page g_objects_page;
GTAVI_SHARED_DECL const gtavi_menu_page g_spawn_options_page;
GTAVI_SHARED_DECL const gtavi_catalog k_vehicle_catalog;
GTAVI_SHARED void spawn_card_body(gtavi_detail* d, int32_t i, int page, int spawning, void* user);
GTAVI_SHARED void spawn_card_sub(int32_t i, void* user);
GTAVI_SHARED int spawn_has_specs(int32_t i);
GTAVI_SHARED int spawn_text_page(int32_t i, int rated, int k);
