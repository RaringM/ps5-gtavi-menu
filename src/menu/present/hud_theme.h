// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) RaringM
#pragma once

#include "menu/ui/menu_metrics.h"
#include "menu/ui/menu_theme.h"

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

// The colours the presenter derives. The player chooses the 12 colours of gtavi_menu_theme
// (presets, menu-theme.ini). The rest is computed from them when a theme is applied, so that every
// colour fits the chosen accent and surface and stays readable.
//
// There is no maths library in the blob: sRGB is made linear with a cubic approximation, good to
// about 0.3% over 0..1, which is enough for a contrast check.

typedef struct {
  uint8_t surface[4];       // content surface (the palette's bg, or a neutral charcoal-plum)
  uint8_t text_unavail[4];  // unavailable labels: distinct from available, still legible
  uint8_t hint_lead[4];     // the footer's Cross and Circle: the text colour, readable there
  uint8_t hint_quiet[4];    // the footer's lesser hints: quieter than text_dim, 3:1 on the footer
  uint8_t tone[GTAVI_TONE_COUNT][4];
  uint8_t title[4];    // header title: the accent, lightened/darkened to >= 4.5:1 on the header
  uint8_t keyline[4];  // header keyline (accent)
  uint8_t sunken[4];   // description / footer zone (surface, slightly darker and denser)
  uint8_t glow[4];     // selection focus glow (accent)
  uint8_t sel_bar[4];  // selection bar after composited contrast check
  uint8_t scroll_thumb[4];  // scrollbar thumb
  uint8_t scroll_track[4];  // scrollbar track
  uint8_t warn[4];          // "UNAVAILABLE" lead-in
  uint8_t danger[4];        // destructive actions
  // What a word is drawn on, opaque, with black behind the panel: the list, the selected row, the
  // description zone, the header.
  uint8_t under[4];
  uint8_t under_sel[4];
  uint8_t under_desc[4];
  uint8_t under_head[4];
  uint8_t text_unavail_sel[4];  // unavailable ink on the selection fill
} gtavi_hud_tokens;

// Relative luminance x10000 of an sRGB colour (alpha ignored).
int32_t gtavi_hud_luminance(const uint8_t c[4]);
// Contrast ratio x100 between two opaque colours (100 .. 2100).
int32_t gtavi_hud_contrast(const uint8_t a[4], const uint8_t b[4]);
// `fg` over `bg` with fg's alpha (result opaque).
void gtavi_hud_over(const uint8_t fg[4], const uint8_t bg[4], uint8_t out[4]);
// The least gtavi_hud_contrast a word may have: 4.5:1 (WCAG AA for normal text) and room for the
// luminance approximation, which can put a ratio 3% high.
#define GTAVI_HUD_READABLE 470
// The same for the footer's lesser hints: 3:1, and that room.
#define GTAVI_HUD_READABLE_HINT 315
// `fg` as text on the opaque `bg`: as given when it reads, else moved toward white or black.
// Keeps fg's alpha.
void gtavi_hud_readable(const uint8_t fg[4], const uint8_t bg[4], uint8_t out[4]);

void gtavi_hud_theme_derive(const gtavi_menu_theme* t, gtavi_hud_tokens* out);

// Accent swatches for the Appearance page: Vice, Coral, Teal, Sky, Citrus, Lilac, Pearl.
#define GTAVI_HUD_ACCENTS 7
// Copies swatch `i` (RGBA) into out and returns its name, or returns 0 for an invalid index.
const char* gtavi_hud_accent(int i, uint8_t out[4]);

// The panel's horizontal span in fractions of the stage width, exactly as the presenter places
// it: Width (never narrower than the text needs), the anchor's column, Move Menu's offset, kept
// inside the horizontal safe zone.
void gtavi_hud_panel_span(const gtavi_menu_theme* t, float* x0, float* x1);

// The lowest point (fraction of the stage height) a panel spanning [x0, x1] may reach: the bottom
// safe margin, or the top of the minimap's keep-out (less the gap) when the span is over it.
float gtavi_hud_panel_floor(const gtavi_menu_theme* t, float x0, float x1);

#define GTAVI_HUD_FIT_ROWS_MAX 16  // = GTAVI_SCENE_ROWS (asserted in hud_draw.c)

// What limits the rows that fit (gtavi_hud_fit_rows_why).
enum {
  GTAVI_HUD_FIT_ALL = 0,  // all the rows the scene can carry fit
  GTAVI_HUD_FIT_SCREEN,   // the screen height at this Size, Text Size and Density
  GTAVI_HUD_FIT_MINIMAP,  // the minimap below a left-hand panel
};

// The most list rows a panel with this theme can show between the top margin and its floor, with
// the header, the tallest description and (when on) the hints. So a long list never pushes the
// panel off the screen or onto the minimap, whatever Density, Size and Text Size are. At least 3.
// `why` (may be NULL) gets GTAVI_HUD_FIT_* for a count below GTAVI_SCENE_ROWS.
int32_t gtavi_hud_fit_rows_why(const gtavi_menu_theme* t, int* why);
int32_t gtavi_hud_fit_rows(const gtavi_menu_theme* t);

// The vertical reference height (fraction of the stage height) of a full page with `rows` rows:
// the header, list padding, rows, the tallest description zone and the hints when on.
float gtavi_hud_reference_h(const gtavi_menu_theme* t, int32_t rows);

#ifdef __cplusplus
}
#endif
