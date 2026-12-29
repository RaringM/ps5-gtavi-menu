// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) RaringM
#include "menu_theme.h"

// The built-in default: Vice palette, compact density, scale 1, upper right below the game's money
// display. menu_theme_ini.c gets exactly these values from its tables when a menu-theme.ini sets
// nothing (a test compares the two).
static const gtavi_menu_theme k_default = {
    .width = 0.245f,
    .head_h = 0.044f,
    .row_h = 0.034f,
    .pad = 0.013f,
    .line = 0.0012f,
    .margin_x = 0.050f,
    .margin_y = 0.050f,
    .offset_x = 0.0f,
    .offset_y = 0.060f,
    .aspect = 16.0f / 9.0f,
    .body = {0.0150f, 0.14f, 0.0f, 16.0f / 9.0f, 0, 0},
    .head = {0.0160f, 0.17f, 0.08f, 16.0f / 9.0f, 0, 1},
    .small = {0.0124f, 0.14f, 0.02f, 16.0f / 9.0f, 0, 0},
    .anchor = 2,
    .visible_rows = 10,  // more of a page at once; Appearance > Visible Rows
    .desc_lines = 2,
    .hints = 1,
    .sel_style = GTAVI_VICE_SELECTION,
    .separators = 1,    // subtle
    .surface_tone = 1,  // neutral charcoal-plum content under the plum header and selection
    .scale100 = 100,
    .counter = 1,
    .reopen = 1,  // closing and opening again returns to the same page and row
    .quad_budget = 260,
    .repeat_delay = 15,
    .repeat_rate = 4,
    .bg = {0x30, 0x23, 0x37, 230},
    .header = {0x40, 0x2c, 0x47, 230},
    .sel_fill = {0x59, 0x40, 0x54, 255},
    .sel_line = {0xf5, 0xe3, 0xee, 255},
    .text = {0xf8, 0xef, 0xf6, 255},
    .text_sel = {0xf8, 0xef, 0xf6, 255},
    .text_dim = {0xc6, 0xb3, 0xc8, 255},
    .text_off = {0x8a, 0x7c, 0x8e, 255},
    .accent = {0xed, 0xa5, 0xc1, 255},
    .control = {0x76, 0x6a, 0x7b, 255},
    .handle = {0xfa, 0xf2, 0xf7, 255},
    .separator = {0x62, 0x4a, 0x64, 255},
};

void gtavi_menu_theme_defaults(gtavi_menu_theme* t) {
  if (!t) {
    return;
  }
  // Byte copy through volatile pointers: the freestanding cave build must not emit memcpy.
  volatile const uint8_t* src = (volatile const uint8_t*)&k_default;
  volatile uint8_t* dst = (volatile uint8_t*)t;
  for (unsigned i = 0; i < sizeof(gtavi_menu_theme); ++i) {
    dst[i] = src[i];
  }
}
