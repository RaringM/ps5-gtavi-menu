// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) RaringM
#pragma once

#include "menu/core/blob_linkage.h"
#include "menu/features/studio/studio_pages.h"

// What spawning_pages_play_as.c defines for the other page files.
GTAVI_SHARED_DECL const gtavi_menu_page g_play_as_page;
GTAVI_SHARED_DECL const gtavi_dcat_view k_pa_model_view;
GTAVI_SHARED void play_as_return_op(const gtavi_menu_item* it, gtavi_op_state* out, void* user);
GTAVI_SHARED void play_as_return_press(int row, int32_t value, void* user);
