// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) RaringM
#pragma once

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

enum { GTAVI_VICE_SELECTION = 2 };  // fill with an accent bar

// How the menu looks: sizes, three text styles, display options, and colours named by what they are
// for. The presenter (present/hud_*.c) takes its style only from this struct, by way of the scene,
// and from what hud_theme.c derives from it, so every part of the menu changes together. The loader
// turns the player's choices in menu-theme.ini (preset, density, scale, position; menu_theme_ini.h)
// into these final values before the first tick, and Settings > Appearance builds it again from
// there.
//
// Sizes are fractions of the screen (0..1, origin top left); those marked (y) are fractions of its
// HEIGHT. A few fields are marked "unused": an earlier renderer read them, and they stay so that
// old menu-theme.ini files still load.

// Semantic tones for read-only values and meters (GTAVI_TONE_*; index 0 = the accent). Colour is
// never the only signal: values keep their text and units.
enum {
  GTAVI_TONE_DEFAULT = 0,
  GTAVI_TONE_HEALTH,   // soft pink
  GTAVI_TONE_STAMINA,  // turquoise
  GTAVI_TONE_FOCUS,    // violet
  GTAVI_TONE_ARMOR,    // steel blue
  GTAVI_TONE_GOOD,     // green
  GTAVI_TONE_WARN,     // amber
  GTAVI_TONE_DANGER,   // rose
  GTAVI_TONE_COUNT,
};

// The metrics of one text style. The presenter reads `cap` and scales its text by it. The other
// fields belonged to an earlier renderer; they are read from menu-theme.ini and ignored, so that
// old files still load.
typedef struct {
  float cap;         // cap height (normalized y): the text size
  float weight;      // (quad renderer, unused)
  float track;       // (quad renderer, unused)
  float aspect;      // screen width / height
  int32_t rot_mode;  // (quad renderer, unused)
  int32_t upper;     // nonzero: the role is shown in capitals
} gtavi_text_style;

// The accent colours Settings > Appearance > Accent offers, in their stored order (value 1 is the
// first): the menu's name and the colour. menu-theme.ini reads them by prefs.ini's accent words.
#define GTAVI_ACCENTS(X)        \
  X("Vice", 0xed, 0xa5, 0xc1)   \
  X("Coral", 0xf4, 0xa5, 0x82)  \
  X("Teal", 0x79, 0xd8, 0xd0)   \
  X("Sky", 0x8d, 0xb7, 0xf5)    \
  X("Citrus", 0xf2, 0xd1, 0x6b) \
  X("Lilac", 0xc3, 0xa6, 0xf0)  \
  X("Pearl", 0xf5, 0xf0, 0xf5)

typedef struct {
  // --- Geometry (resolved: scale and density already applied). ---
  float width;     // panel width (x)
  float head_h;    // header band height (y)
  float row_h;     // row height (y)
  float pad;       // inner padding (y; horizontal padding = pad / aspect)
  float line;      // hairline thickness (y): separators, selection outline
  float margin_x;  // safe-zone margin (x)
  float margin_y;  // safe-zone margin (y)
  float offset_x;  // user nudge from the anchored position (x); clamped inside the safe zone
  float offset_y;  // (y)
  float aspect;    // screen width / height

  // --- Text styles (Vice Sans; cap height, weight, tracking, aspect, rotation mode, case). ---
  gtavi_text_style body;   // row labels and values
  gtavi_text_style head;   // header title (uppercase)
  gtavi_text_style small;  // counter, description, controller hints

  // --- Options (0 disables). ---
  int32_t anchor;  // 0..8 row-major: 0 top-left, 1 top-center, 2 top-right, ... 8 bottom-right
  int32_t visible_rows;   // rows shown before the list scrolls
  int32_t desc_lines;     // description panel height in lines (0 = no panel)
  int32_t hints;          // 1 = contextual controller hints footer
  int32_t sel_style;      // 0 = outline + fill, 1 = fill only, 2 = fill + accent bar
  int32_t separators;     // hairlines between rows: 0 off, 1 subtle, 2 visible
  int32_t counter;        // 1 = "selected / total" in the header
  int32_t quad_budget;    // (quad renderer, unused)
  int32_t repeat_delay;   // input auto-repeat: frames held before the first repeat
  int32_t repeat_rate;    // frames between repeats thereafter
  int32_t motion;         // native presenter animation: 0 full, 1 reduced (fades only), 2 off
  int32_t clock24;        // 1 = times as 24-hour "14:00" instead of "2:00 pm"
  int32_t section_style;  // section headings: 0 centred between rules, 1 left + trailing rule,
                          // 2 plain text
  int32_t desc_mode;      // descriptions: 0 adaptive per page, 1 fixed height, 2 essential only
                          // (unavailable reasons and confirmations; ordinary text hidden)
  int32_t surface_tone;   // content surface: 0 plum (the palette's bg), 1 neutral charcoal-plum
  int32_t icon_mode;      // icons: 0 categories (submenus and headers), 1 all, 2 off
  int32_t counters;       // selector "4 / 13" counters: 0 auto (4+ options), 1 always, 2 off
  int32_t scale100;       // overall UI size in percent (menu-theme.ini `scale`, Appearance Size):
                          // controls, insets and the header follow it; row spacing follows
                          // density and text follows text size (each also scaled by it)
  int32_t detail_mode;    // contextual detail panel: 0 auto side, 1 left, 2 right, 3 off
  int32_t toast_mode;     // notifications: 0 on, 1 important only (warnings, errors), 2 off
  int32_t info_speed;     // info readout (menu_info.h), each 0 off / 1 on: speed,
  int32_t info_position;  //   coordinates and heading,
  int32_t info_street;    //   street name,
  int32_t info_clock;     //   the game clock,
  int32_t info_area;      //   the area name,
  int32_t info_fps;       //   frames per second
  int32_t units;          // 0 metric (km/h, m, km), 1 imperial (mph, ft, mi): speeds and distances
  int32_t reopen;         // 1 = opening the menu returns to the page and row it was closed on
  int32_t speedo;         // 1 = the speedometer gauge while driving (menu_info.h; off by default)
  int32_t speedo_position;  // 0 bottom right; 1 (the removed bottom left) is drawn bottom right
  int32_t speedo_size;      // 0 normal, 1 large

  // --- Palette: semantic tokens (RGBA 0..255; alpha 0 hides the element). ---
  uint8_t bg[4];         // panel surface
  uint8_t header[4];     // header band behind the title
  uint8_t sel_fill[4];   // selected row fill
  uint8_t sel_line[4];   // selected row outline / accent bar
  uint8_t text[4];       // labels
  uint8_t text_sel[4];   // labels and values on the selected row
  uint8_t text_dim[4];   // values, counter, description, hints
  uint8_t text_off[4];   // unavailable items
  uint8_t accent[4];     // title, toggle on, slider fill, scrollbar thumb
  uint8_t control[4];    // toggle off, slider track, scrollbar track
  uint8_t handle[4];     // toggle knob, slider handle
  uint8_t separator[4];  // hairlines
} gtavi_menu_theme;

// Fills t with the built-in default (Vice palette, compact density, upper right), the same theme as
// a menu-theme.ini that sets nothing. It copies a const table byte by byte: that costs a few bytes
// of code instead of a store per field, and needs no memcpy, which the blob does not have.
void gtavi_menu_theme_defaults(gtavi_menu_theme* t);

#ifdef __cplusplus
}
#endif
