// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) RaringM
#pragma once

#include "menu/core/blob_linkage.h"
#include "menu/features/studio/studio_pages.h"

// What people_pages_nearby.c defines for the other page files.
#define LA_ROW_ID 0x0b58u  // People > Looked At
GTAVI_SHARED_DECL const gtavi_menu_page g_np_page;
GTAVI_SHARED_DECL const gtavi_menu_page g_np_person_page;
GTAVI_SHARED void np_distance(char* out, float metres, void* user);
