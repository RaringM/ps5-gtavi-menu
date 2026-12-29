// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) RaringM
#pragma once

#include "menu_item.h"

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

// The colour picker. A GTAVI_ITEM_COLOR row (value = 0xRRGGBB) opens this one page. It edits the
// row it was opened from, live: Hue, Saturation and Brightness sliders on gradient tracks, a row of
// preset swatches, and a preview with the hex value. Every change writes the row's value and calls
// its on_change(row 0, rgb, user), so a feature gets a colour like any other value.
//
// For the menu core's callbacks on the game thread only. The colour maths uses integers, because
// the blob is linked without a maths library.

extern const gtavi_menu_page gtavi_color_picker_page;

// Conversions (exposed for tests): h 0..359, s and v 0..100.
uint32_t gtavi_hsv_to_rgb(int32_t h, int32_t s, int32_t v);
void gtavi_rgb_to_hsv(uint32_t rgb, int32_t* h, int32_t* s, int32_t* v);

#ifdef __cplusplus
}
#endif
