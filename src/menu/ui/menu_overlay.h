// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) RaringM
#pragma once

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

// A hint on screen outside the menu (No-Clip's controls): a short title and up to three pairs of a
// button glyph and a label, in a small strip at the bottom centre, with the menu open or closed.
// The feature calls gtavi_menu_core_set_overlay every tick while it is active. The hint goes
// GTAVI_OVERLAY_TTL ticks after the last call, so a forgotten clear cannot leave it on screen.
// Unloading clears it at once, and a pause hides it like the menu.

#define GTAVI_OVERLAY_TEXT 32
#define GTAVI_OVERLAY_HINTS 4  // No-Clip: move, up/down, speed, exit
#define GTAVI_OVERLAY_LABEL 16
#define GTAVI_OVERLAY_TTL 3u  // ticks without a refresh before it goes
#define GTAVI_INFO_TTL 3u     // ticks without a refresh for info readout and speedometer
#define GTAVI_INFO_LINES 6    // the info readout's lines (menu_info.h)
#define GTAVI_INFO_LINE 40

// What the speedometer shows (menu_info.h has its helpers): the speed of a vehicle, never the
// player's on foot. HIDDEN: the player does not drive (on foot, a passenger, no player), the dial
// is off, or the menu is unloading. UNKNOWN: driving, but this reading failed (a dash and no
// needle, never 0). VALID: `kmh` is the speed of the vehicle the player drives (0 = stopped).
enum {
  GTAVI_SPEEDO_HIDDEN = 0u,
  GTAVI_SPEEDO_UNKNOWN = 1u,
  GTAVI_SPEEDO_VALID = 2u,
};

typedef struct {
  uint32_t state;    // GTAVI_SPEEDO_*
  uint32_t vehicle;  // changes whenever the player starts driving (another or the same vehicle):
                     // the needle snaps instead of sweeping from the previous one's speed
  float kmh;         // VALID: the vehicle's speed
  float max_kmh;     // highest VALID reading since `vehicle` changed (selects the dial range)
} gtavi_speedo_reading;

typedef struct {
  uint8_t glyph;  // GTAVI_GLYPH_* (menu_scene.h); GTAVI_GLYPH_NONE = the label names the control
  char label[GTAVI_OVERLAY_LABEL];
} gtavi_overlay_hint;

typedef struct gtavi_overlay {
  uint32_t ttl;  // ticks left (0 = not shown)
  char text[GTAVI_OVERLAY_TEXT];
  uint32_t hint_count;
  gtavi_overlay_hint hints[GTAVI_OVERLAY_HINTS];
  // The info readout (menu_info.h): up to 3 lines, refreshed every tick like the hint.
  uint32_t info_ttl;
  uint32_t info_count;
  char info[GTAVI_INFO_LINES][GTAVI_INFO_LINE];
  // The speedometer (menu_info.h): refreshed every tick while the gauge is on, like the readout.
  uint32_t speedo_ttl;
  gtavi_speedo_reading speedo;
} gtavi_overlay;

#ifdef __cplusplus
}
#endif
