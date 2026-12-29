// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) RaringM
#pragma once

#include "menu/core/blob_linkage.h"
#include "menu/core/worker_access.h"
#include "menu/features/teleport/teleport.h"
#include "menu/ui/menu_catalog.h"

// What teleport_pages.c defines for the other page files.
GTAVI_SHARED_DECL const gtavi_menu_page g_teleport_page;
GTAVI_SHARED_DECL const gtavi_catalog k_place_catalog;
GTAVI_SHARED int place_label_ready(uint32_t hash, void* user);
GTAVI_SHARED const char* place_label_text(uint32_t hash, void* user);
GTAVI_SHARED int saved_count_text(uint32_t n, char* buf, int cap);
GTAVI_SHARED const char* saved_location_name(int32_t idx, char* buf, int cap, void* user);
