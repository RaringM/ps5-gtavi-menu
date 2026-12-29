// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) RaringM
#pragma once

#include "menu/core/blob_linkage.h"
#include "menu/core/worker_access.h"
#include "menu/features/people/people.h"
#include "menu/features/studio/studio_pages.h"
#include "menu/ui/menu_catalog.h"

// What people_pages_animations.c defines for the other page files.
// The base + actor id: an actor page's Performances row
#define PEOPLE_PERF_ID GTAVI_ID_RANGE(0x00b20000u, 0x00b2ffffu, "a person's Performances row")
// The base + actor id: an actor page's Scenarios row
#define PEOPLE_SCEN_ID GTAVI_ID_RANGE(0x00b30000u, 0x00b3ffffu, "a person's Scenarios row")
// The base + actor id: a person page's All Animations row
#define PEOPLE_ALLA_ID GTAVI_ID_RANGE(0x00b40000u, 0x00b4ffffu, "a person's All Animations row")
GTAVI_SHARED_DECL const gtavi_menu_page g_areg_page;
GTAVI_SHARED_DECL const gtavi_dcat_view k_anim_view;
GTAVI_SHARED_DECL gtavi_catalog k_perf_catalog;
GTAVI_SHARED_DECL gtavi_catalog k_scen_catalog;
GTAVI_SHARED void people_name(char* out, int cap, uint32_t id);
GTAVI_SHARED void perf_init(void);
GTAVI_SHARED void scen_init(void);
