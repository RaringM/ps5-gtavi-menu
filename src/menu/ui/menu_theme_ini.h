// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) RaringM
#pragma once

#include "menu_theme.h"

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

// End-user theme config: a small INI-style text (`key = value`, `#` whole-line and `;` inline
// comments, an optional
// `[theme]` section header) applied over a theme, so the menu can be restyled without a rebuild.
// The arming loader reads `menu-theme.ini` from the console, applies it over the defaults and
// hands the finished theme to the worker; the offline preview applies the same file on the host.
// Pure and freestanding (no libc), so one parser serves the loader, the preview and the tests.
//
// High-level choices are resolved first, in this order, whatever their position in the file:
//   preset      = vice | charcoal | midnight | ocean | sunset | high-contrast (palette, selection)
//   density     = compact | standard | spacious   (row/header heights, padding, text caps)
//   menu_width  = 0.12..0.50     scale = 0.6..1.6 (every length, text included)
//   text_size   = small | medium | large | x-large          font_weight = light | regular | bold
//   opacity     = 20..100 (panel surface %)       rotation = off | on | flip  (text diagonals)
// Then raw overrides, one theme field each:
//   colors  bg header sel_fill sel_line text text_sel text_dim text_off accent control handle
//           separator                       = r,g,b[,a] | #rrggbb[aa] | off   (off = alpha 0)
//   floats  width head_h row_h pad line margin_x margin_y offset_x offset_y aspect
//           {body,head,small}_{cap,weight,track}
//   ints    visible_rows (1..16) desc_lines (0..4) quad_budget (0..320) repeat_delay repeat_rate
//   enums   position = top-left..bottom-right (9)   selection = outline|filled|accent
//           hints / counter = on|off   separators = off|on|visible   motion = full|reduced|off
//           clock = 12|24   sections = center|left|plain   descriptions = adaptive|fixed|essential
//           surface = plum|neutral   icons = categories|all|off   counters = auto|always|off
//           speedometer = off|on   speedometer_position = bottom-right|bottom-left
//           speedometer_size = normal|large
// prefs.ini's names for the look are read too, each with the effect it has there
// (menu_prefs_words.h): palette, selection_style, surface_style, menu_size (a percent),
// menu_position, the component and behaviour names, accent = vice | coral | ... | #rrggbb, the
// custom colours header_color .. secondary_text_color (the colour only, the palette's alpha kept;
// surface_color also makes it the content surface) and move_menu_horizontal / _vertical
// (thousandths of the screen from the built-in position). The worker blob's copy leaves them out:
// it only reads the text its appearance page writes.
// Unknown keys and bad values are skipped (the field keeps its previous value) and reported. A
// final pass keeps the menu usable: the panel fits the screen, the three text colors stay at
// least partly opaque, and the text styles follow the theme's aspect.

typedef struct {
  int applied;         // keys applied
  int rejected;        // lines skipped: unknown key, bad or out-of-range value, malformed
  int first_bad_line;  // 1-based line of the first rejected line (0 = none)
  char first_bad_key[32];
} gtavi_theme_ini_report;

// Apply `text[0..len)` over `t`. Returns the number of keys applied (also in rep->applied);
// rep may be NULL.
int gtavi_menu_theme_ini_apply(gtavi_menu_theme* t, const char* text, size_t len,
                               gtavi_theme_ini_report* rep);

#ifdef __cplusplus
}
#endif
