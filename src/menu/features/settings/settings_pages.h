// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) RaringM
#pragma once

#include "menu/core/blob_linkage.h"
#include "menu/core/menu_setting.h"
#include "menu/features/studio/studio_pages.h"

// What settings_pages.c defines for the other page files.
GTAVI_SHARED_DECL const gtavi_menu_page g_settings_page;
GTAVI_SHARED_DECL int32_t s_people_keep_up;

// Settings > Input and Language and Tip Style: the table (menu_setting.h), stored where a value
// differs from its default, and the generation that moves on a user change: each row's on_change
// is, or calls, gtavi_ui_input_settings_changed.
extern const gtavi_setting_desc gtavi_ui_input_settings[];
void gtavi_setting_show(uint32_t row,
                        int32_t value);  // after a load: the row of a worker's setting
uint32_t gtavi_ui_input_settings_generation(void);
void gtavi_ui_input_settings_changed(int row, int32_t v, void* user);
