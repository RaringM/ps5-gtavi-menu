// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) RaringM
#pragma once

#include "menu/core/names_rt.h"
#include "menu/ui/menu_catalog.h"

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

// Paint palette browser (Vehicle > Paint): the game's paint colours by hue family, in the catalog
// browser, one catalog per zone (Primary = the body, Secondary = the trim). The game has no free
// RGB body paint, and its data does not put colours in families, so:
// - an entry uses the game's name for the colour, else its built-in or numbered label. Its id is
//   the palette index + 1. The chip shows the RGB the game reports.
// - the families are computed from those RGB values once all are read, and only while the browser
//   is closed (from the Paint page), so rows never move under the selection. Until then there is
//   one "All Colors" category in palette order.
// - Cross sends the ordinary paint request. The entry being painted shows its state; the card shows
//   the swatch, #RRGGBB and the index.

enum {
  GTAVI_PAINT_FAM_WHITE = 0,
  GTAVI_PAINT_FAM_GREY,
  GTAVI_PAINT_FAM_BLACK,
  GTAVI_PAINT_FAM_RED,
  GTAVI_PAINT_FAM_PINK,
  GTAVI_PAINT_FAM_ORANGE,
  GTAVI_PAINT_FAM_BROWN,
  GTAVI_PAINT_FAM_YELLOW,
  GTAVI_PAINT_FAM_GREEN,
  GTAVI_PAINT_FAM_BLUE,
  GTAVI_PAINT_FAM_PURPLE,
  GTAVI_PAINT_FAM_COUNT,
};

// The family of a colour (pure; host-tested): neutrals by lightness, the rest by hue, with dark or
// muted oranges as browns and light reds as pinks.
int gtavi_paint_family(uint32_t rgb);
const char* gtavi_paint_family_name(int family);

// Finish `i`'s name (0..GTAVI_PAINT_TYPE_COUNT-1, catalog_paint.h). While the paint pages hold the
// game's text table (names_rt) it is the game's text for the finish, else the English name if the
// build includes the catalog text, else "Default", "Finish N" or "Material N". The numbers do not
// depend on which names have loaded: within each kind the entries without a text key are counted
// first, then those with one, each in index order. Returns the length; writes "" for an invalid
// index.
int gtavi_paint_finish_name(int32_t i, char* buf, int cap, void* user);
int gtavi_rim_finish_name(int32_t i, char* buf, int cap, void* user);
// Colour `i`'s name (0..GTAVI_PAINT_COLOUR_COUNT-1, palette order): the name the game's shop shows
// if the build includes the catalog text, else "Color N" with N = i + 1. Returns the length.
// An index out of range writes "".
int gtavi_paint_colour_label(int32_t i, char* buf, int cap);
// The same with run-time lookup: the game's text for the colour's key first
// (gtavi_paint_colour_keys), cut with an ellipsis when longer than the buffer, else the label.
int gtavi_paint_colour_text(int32_t i, char* buf, int cap, void* user);
// 1 when the stock Story Mode shop offers finish `i`; 1 when the game has a name for it.
int gtavi_paint_finish_in_shop(int32_t i);
int gtavi_paint_finish_named(int32_t i);

// The palette catalogs (registered in menu_pages.c) and the Paint page's hook that groups the
// palette into families once every colour is read (call it from rows of the Paint page only).
extern gtavi_catalog gtavi_paint_palette_primary;
extern gtavi_catalog gtavi_paint_palette_secondary;
extern gtavi_catalog gtavi_paint_palette_body;
extern gtavi_catalog gtavi_paint_palette_rim;
extern gtavi_catalog gtavi_paint_palette_accent;
void gtavi_paint_palette_prepare(void* user);

// The swatch pickers (Vehicle > Paint > Primary / Secondary Colour): one row per family, Left/Right
// browses its colours as a proposal (row chip, the card's neighbour strip), Cross applies through
// the zone's palette catalog. Browsing never repaints the car.
struct gtavi_menu_page;
extern const struct gtavi_menu_page gtavi_paint_picker_primary;
extern const struct gtavi_menu_page gtavi_paint_picker_secondary;
extern const struct gtavi_menu_page gtavi_paint_picker_body;
extern const struct gtavi_menu_page gtavi_paint_picker_rim;
extern const struct gtavi_menu_page gtavi_paint_picker_accent;
extern const struct gtavi_menu_page gtavi_paint_rim_finish_page;
struct gtavi_menu_state;
// The open picker identifies the zone of an explicit press even when hover is suppressed.
int32_t gtavi_paint_picker_zone(const struct gtavi_menu_state* st);
// Proposed palette index and zone (0 body, 1 trim). A suppressed proposal is -1;
// it keeps the zone during a same-car sample gap, but not on exit or a car switch.
int32_t gtavi_paint_picker_target(const struct gtavi_menu_state* st, int32_t* zone);
// Primary/Secondary Finish or Material, including More. A selectable finish sets the zone for Cross.
// Only browsing on the sampled car proposes an index for a passive change.
int32_t gtavi_paint_finish_target(const struct gtavi_menu_state* st, int32_t* zone);

#ifdef __cplusplus
}
#endif
