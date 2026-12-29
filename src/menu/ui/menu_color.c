// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) RaringM
// The one page on which every colour of the menu is picked (menu_color.h).

#include "menu_color.h"

#include "menu_format.h"

// Tells a later menu_core.c in the same translation unit (the amalgamated worker blob) that the
// picker is defined, so it declares it plainly instead of weakly.
#define GTAVI_HAVE_COLOR_PICKER 1

// --- Conversions. ------------------------------------------------------------------------------

uint32_t gtavi_hsv_to_rgb(int32_t h, int32_t s, int32_t v) {
  h = ((h % 360) + 360) % 360;
  s = s < 0 ? 0 : (s > 100 ? 100 : s);
  v = v < 0 ? 0 : (v > 100 ? 100 : v);
  const int32_t vv = v * 255 / 100;
  if (s == 0) {
    return (uint32_t)(vv << 16 | vv << 8 | vv);
  }
  const int32_t sector = h / 60;
  const int32_t f = (h % 60) * 255 / 60;  // 0..255 within the sector
  const int32_t p = vv * (100 - s) / 100;
  const int32_t q = vv * (100 * 255 - s * f) / (100 * 255);
  const int32_t t = vv * (100 * 255 - s * (255 - f)) / (100 * 255);
  int32_t r, g, b;
  switch (sector) {
    case 0:
      r = vv;
      g = t;
      b = p;
      break;
    case 1:
      r = q;
      g = vv;
      b = p;
      break;
    case 2:
      r = p;
      g = vv;
      b = t;
      break;
    case 3:
      r = p;
      g = q;
      b = vv;
      break;
    case 4:
      r = t;
      g = p;
      b = vv;
      break;
    default:
      r = vv;
      g = p;
      b = q;
      break;
  }
  return (uint32_t)(r << 16 | g << 8 | b);
}

void gtavi_rgb_to_hsv(uint32_t rgb, int32_t* h, int32_t* s, int32_t* v) {
  const int32_t r = (int32_t)(rgb >> 16 & 255), g = (int32_t)(rgb >> 8 & 255),
                b = (int32_t)(rgb & 255);
  const int32_t mx = r > g ? (r > b ? r : b) : (g > b ? g : b);
  const int32_t mn = r < g ? (r < b ? r : b) : (g < b ? g : b);
  const int32_t d = mx - mn;
  *v = (mx * 100 + 127) / 255;
  *s = mx ? (d * 100 + mx / 2) / mx : 0;
  int32_t hh = 0;
  if (d) {
    if (mx == r) {
      hh = 60 * (g - b) / d;
    } else if (mx == g) {
      hh = 120 + 60 * (b - r) / d;
    } else {
      hh = 240 + 60 * (r - g) / d;
    }
  }
  *h = (hh + 360) % 360;
}

// --- Editing state (bound on open). -------------------------------------------------------------

static const gtavi_menu_item* s_target;  // the colour row being edited
static int32_t cp_h, cp_s = 100, cp_v = 100, cp_preset;

static const char* const cp_presets[] = {"Vice",  "Coral", "Teal",  "Sky",  "Citrus",
                                         "Lilac", "Pearl", "White", "Mint", "Rose"};
static const uint32_t cp_preset_rgb[] = {0xeda5c1, 0xf4a582, 0x79d8d0, 0x8db7f5, 0xf2d16b,
                                         0xc3a6f0, 0xf5f0f5, 0xffffff, 0x9fe3b8, 0xf08a9c};
#define CP_COUNT(a) ((int32_t)(sizeof(a) / sizeof((a)[0])))

static void cp_commit(void* user) {
  if (!s_target || !s_target->value) {
    return;
  }
  const uint32_t rgb = gtavi_hsv_to_rgb(cp_h, cp_s, cp_v);
  *s_target->value = (int32_t)rgb;
  if (s_target->on_change) {
    s_target->on_change(0, (int32_t)rgb, user);
  }
}

static void cp_open(const gtavi_menu_item* from, void* user) {
  (void)user;
  s_target = (from && from->kind == GTAVI_ITEM_COLOR) ? from : 0;
  if (s_target && s_target->value) {
    gtavi_rgb_to_hsv((uint32_t)*s_target->value, &cp_h, &cp_s, &cp_v);
  }
}

static void cp_changed(int row, int32_t v, void* user) {
  (void)row;
  (void)v;
  cp_commit(user);
}

static void cp_preset_changed(int row, int32_t v, void* user) {
  (void)row;
  if (v >= 0 && v < CP_COUNT(cp_preset_rgb)) {
    gtavi_rgb_to_hsv(cp_preset_rgb[v], &cp_h, &cp_s, &cp_v);
    cp_commit(user);
  }
}

// Integer HSV can round away a channel step on open. Preview the bound RGB until an edit changes it.
static uint32_t cp_now(void* user) {
  (void)user;
  return s_target && s_target->value ? (uint32_t)*s_target->value : gtavi_hsv_to_rgb(cp_h, cp_s, cp_v);
}
static uint32_t cp_full_saturation(void* user) {
  (void)user;
  return gtavi_hsv_to_rgb(cp_h, 100, cp_v);
}
static uint32_t cp_full_brightness(void* user) {
  (void)user;
  return gtavi_hsv_to_rgb(cp_h, cp_s, 100);
}

static int cp_hex(int32_t value, char* buf, int cap, void* user) {
  (void)value;
  const uint32_t rgb = cp_now(user);
  if (cap < 8) {
    return 0;
  }
  gtavi_writer w;
  gtavi_writer_init(&w, buf, cap);
  gtavi_put(&w, "#");
  gtavi_put_hex(&w, rgb & 0xffffffu, 6, 1);
  return w.len;
}

static const gtavi_menu_item cp_items[] = {
    {GTAVI_INFO_F("Color", &cp_h, cp_hex), .id = 0xc001, .color = cp_now,
     .desc = "Changes apply as you adjust them."},
    {GTAVI_SLIDER_F("Hue", &cp_h, 0, 354, 6, cp_changed), .id = 0xc002, .flags = GTAVI_ITEM_NO_PIN,
     .track = GTAVI_TRACK_HUE, .desc = "Around the color wheel."},
    {GTAVI_SLIDER_F("Saturation", &cp_s, 0, 100, 5, cp_changed), .id = 0xc003,
     .flags = GTAVI_ITEM_NO_PIN, .fmt = GTAVI_FMT_PERCENT, .track = GTAVI_TRACK_SATURATION,
     .color = cp_full_saturation, .desc = "From gray to the full color."},
    {GTAVI_SLIDER_F("Brightness", &cp_v, 0, 100, 5, cp_changed), .id = 0xc004,
     .flags = GTAVI_ITEM_NO_PIN, .fmt = GTAVI_FMT_PERCENT, .track = GTAVI_TRACK_BRIGHTNESS,
     .color = cp_full_brightness, .desc = "From black to the full color."},
    {GTAVI_STEPPER_F("Presets", &cp_preset, cp_presets, CP_COUNT(cp_presets), cp_preset_changed),
     .id = 0xc005, .flags = GTAVI_ITEM_NO_PIN,
     .desc = "Start from a curated color, then fine-tune it."},
};

const gtavi_menu_page gtavi_color_picker_page = {GTAVI_PAGE_F("Color", cp_items), .id = 0xc000,
                                                 .crumb = "Color", .on_open = cp_open};
