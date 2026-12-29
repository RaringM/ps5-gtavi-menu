// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) RaringM
// Settings > Appearance: the options, the live theme built from them, and their stored form.

#include "settings_pages_appearance.h"

#include "menu/present/hud_theme.h"
#include "menu/ui/menu_detail.h"
#include "menu/ui/menu_format.h"
#include "menu/ui/menu_scene.h"  // GTAVI_SCENE_ROWS
#include "menu/ui/menu_theme_ini.h"

// --- State (script thread only). ---------------------------------------------------------------

static gtavi_menu_theme* s_live;  // the menu core's theme (0 = not bound yet)
static gtavi_menu_theme s_base;   // the arm-time theme (menu-theme.ini resolved)

// Option values (the items' value pointers). Defaults are set at bind from the base.
static int32_t o_theme;    // 0 Base, 1.. presets
static int32_t o_accent;   // 0 Theme, 1.. swatches
static int32_t o_select;   // 0 Theme, 1 Outline, 2 Filled, 3 Accent bar
static int32_t o_density;  // 0 Base, 1 Compact, 2 Standard, 3 Spacious
static int32_t o_size;     // percent of the file's size
static int32_t o_text;     // 0 Small, 1 Medium (the file's), 2 Large
static int32_t o_rows;     // visible rows asked for (the panel shows what fits, gtavi_hud_fit_rows)
static int32_t o_opacity;  // panel surface percent
static int32_t o_position;  // anchor 0..8
static int32_t o_desc;
static int32_t o_hints;
static int32_t o_separators;
static int32_t o_counter;
static int32_t o_motion;      // 0 Full, 1 Reduced, 2 Off
static int32_t o_clock;       // 0 12-hour, 1 24-hour
static int32_t o_units;       // 0 metric, 1 imperial
static int32_t o_reopen;      // 1 = open on the page and row the menu was closed on
static int32_t o_surface;     // 0 Plum, 1 Neutral
static int32_t o_section;     // 0 Centred, 1 Left, 2 Plain
static int32_t o_icons;       // 0 Categories, 1 All, 2 Off
static int32_t o_counters;    // 0 Auto, 1 Always, 2 Off
static int32_t o_details;     // 0 Auto, 1 Left, 2 Right, 3 Off
static int32_t o_toasts;      // 0 On, 1 Important, 2 Off
static int32_t o_info_speed;  // info readout parts (menu_info.h), 0 off / 1 on
static int32_t o_info_position;
static int32_t o_info_street;
static int32_t o_info_clock;
static int32_t o_info_area;
static int32_t o_info_fps;
static int32_t o_speedo;       // the speedometer gauge (menu_info.h), 0 off / 1 on
static int32_t o_speedo_pos;   // 0 Bottom Right (a stored 1, the old Bottom Left, reads as 0)
static int32_t o_speedo_size;  // 0 Normal, 1 Large
static int32_t o_accent_rgb;   // the Custom accent (0xRRGGBB), edited with the colour picker
// Custom colours (Theme > Custom Colours): header, surface, selection fill, selection outline,
// text, secondary text. A colour overrides the palette only once edited (bit i of o_cust_on).
#define AP_CUST 6
static int32_t o_cust[AP_CUST];
static int32_t s_cust_seen[AP_CUST];  // values last applied: a change marks that colour as edited
static uint32_t o_cust_on;
static int32_t s_cust_adjusted;  // the contrast safeguard changed a text colour (shown in the card)
static int32_t o_off_x, o_off_y;    // Move Menu offsets from the anchor, in 1/1000 of the screen
static int32_t s_move_x, s_move_y;  // offsets when the move started (Circle puts them back)
static int32_t s_base_opacity;

static const char* const ap_theme[] = {"Base",  "Vice",   "Charcoal",     "Midnight",
                                       "Ocean", "Sunset", "High Contrast"};
static const char* const ap_theme_ini[] = {0,       "vice",   "charcoal",     "midnight",
                                           "ocean", "sunset", "high-contrast"};
static const char* const ap_accent[] = {"Theme",  "Vice",  "Coral", "Teal",  "Sky",
                                        "Citrus", "Lilac", "Pearl", "Custom"};
#define AP_ACCENT_CUSTOM 8
static const char* const ap_select[] = {"Theme", "Outline", "Filled", "Accent Bar"};
static const char* const ap_density[] = {"Base", "Tight", "Compact", "Standard", "Spacious"};
static const char* const ap_density_ini[] = {0, "tight", "compact", "standard", "spacious"};
static const char* const ap_text[] = {"Small", "Medium", "Large", "Extra Large"};  // append-only
static const char* const ap_text_ini[] = {"small", 0, "large", "x-large"};
static const char* const ap_position[] = {"Top Left",    "Top Center",    "Top Right",
                                          "Middle Left", "Center",        "Middle Right",
                                          "Bottom Left", "Bottom Center", "Bottom Right"};
static const char* const ap_motion[] = {"Full", "Reduced", "Off"};
static const char* const ap_clock[] = {"12-Hour", "24-Hour"};
static const char* const ap_units[] = {"Metric", "Imperial"};  // append-only (stored as an index)
static const char* const ap_surface[] = {"Plum", "Neutral"};
static const char* const ap_desc[] = {"Adaptive", "Fixed", "Essential"};
static const char* const ap_separators[] = {"Off", "Subtle", "Visible"};
static const char* const ap_section[] = {"Centered", "Left", "Plain"};
static const char* const ap_icons[] = {"Categories", "All", "Off"};
static const char* const ap_counters[] = {"Auto", "Always", "Off"};
static const char* const ap_details[] = {"Auto", "Left", "Right", "Off"};
static const char* const ap_toasts[] = {"On", "Important", "Off"};
// Gauge positions: Bottom Right only. Bottom Left was removed (the game's minimap owns that
// corner); the setting stays so a stored value loads, and has no row.
#define AP_SPEEDO_POSITIONS 1
static const char* const ap_speedo_size[] = {"Normal", "Large"};  // append-only

#define AP_COUNT(a) ((int32_t)(sizeof(a) / sizeof((a)[0])))
#define AP_ROWS_MIN 5
#define AP_ROWS_MAX GTAVI_SCENE_ROWS

// --- Helpers (freestanding: no libc). -----------------------------------------------------------

static void ap_copy_theme(gtavi_menu_theme* dst, const gtavi_menu_theme* src) {
  volatile const uint8_t* s = (volatile const uint8_t*)src;
  volatile uint8_t* d = (volatile uint8_t*)dst;
  for (unsigned i = 0; i < sizeof(gtavi_menu_theme); ++i) {
    d[i] = s[i];
  }
}

typedef struct {
  char b[192];
  int n;
} ap_ini_text;

static void ap_put(ap_ini_text* t, const char* s) {
  while (*s && t->n < (int)sizeof(t->b) - 1) {
    t->b[t->n++] = *s++;
  }
  t->b[t->n] = 0;
}

static void ap_put_int(ap_ini_text* t, int32_t v) {
  char d[12];
  int k = 0;
  if (v < 0) {
    v = 0;
  }
  do {
    d[k++] = (char)('0' + v % 10);
    v /= 10;
  } while (v && k < 11);
  while (k) {
    const char c[2] = {d[--k], 0};
    ap_put(t, c);
  }
}

static void ap_key(ap_ini_text* t, const char* k, const char* v) {
  ap_put(t, k);
  ap_put(t, " = ");
  ap_put(t, v);
  ap_put(t, "\n");
}

// --- Custom colours and the contrast safeguard.
// ---------------------------------------------------

static uint8_t* ap_cust_slot(gtavi_menu_theme* w, int i) {
  switch (i) {
    case 0:
      return w->header;
    case 1:
      return w->bg;
    case 2:
      return w->sel_fill;
    case 3:
      return w->sel_line;
    case 4:
      return w->text;
    default:
      return w->text_dim;
  }
}

// Move `fg` toward white or black (whichever contrasts more with `bg`) until it reaches 4.5:1.
static int ap_ensure_contrast(uint8_t fg[4], const uint8_t bg[4]) {
  if (gtavi_hud_contrast(fg, bg) >= 450) {
    return 0;
  }
  const uint8_t white[4] = {255, 255, 255, 255}, black[4] = {0, 0, 0, 255};
  const uint8_t* to =
      gtavi_hud_contrast(white, bg) >= gtavi_hud_contrast(black, bg) ? white : black;
  const uint8_t a = fg[3];
  uint8_t start[4] = {fg[0], fg[1], fg[2], fg[3]};
  for (int step = 1; step <= 16 && gtavi_hud_contrast(fg, bg) < 450; ++step) {
    for (int c = 0; c < 3; ++c) {
      fg[c] = (uint8_t)(start[c] + (to[c] - start[c]) * step / 16);
    }
  }
  fg[3] = a;
  return 1;
}

static uint32_t ap_rgb(const uint8_t c[4]) {
  return (uint32_t)c[0] << 16 | (uint32_t)c[1] << 8 | c[2];
}

static void ap_apply_custom(gtavi_menu_theme* w) {
  for (int i = 0; i < AP_CUST; ++i) {
    uint8_t* c = ap_cust_slot(w, i);
    if (!(o_cust_on & (1u << i))) {  // not edited: the row shows the palette in use
      o_cust[i] = s_cust_seen[i] = (int32_t)ap_rgb(c);
    } else {
      c[0] = (uint8_t)(o_cust[i] >> 16);
      c[1] = (uint8_t)(o_cust[i] >> 8);
      c[2] = (uint8_t)o_cust[i];
    }
  }
  if (o_cust_on & 2u) {
    w->surface_tone = 0;  // a custom surface is the surface (not the neutral derivation)
  }
  s_cust_adjusted = 0;
  if (o_cust_on) {  // keep custom combinations readable
    s_cust_adjusted |= ap_ensure_contrast(w->text, w->bg);
    s_cust_adjusted |= ap_ensure_contrast(w->text_sel, w->sel_fill);
    uint8_t dim[4] = {w->text_dim[0], w->text_dim[1], w->text_dim[2], w->text_dim[3]};
    if (gtavi_hud_contrast(dim, w->bg) < 300) {  // secondary text: at least 3:1
      s_cust_adjusted |= ap_ensure_contrast(w->text_dim, w->bg);
    }
  }
}

// --- Persisted settings. ------------------------------------------------------------------------
//
// One row per persisted value: its stable id, where it lives and its valid range. A custom colour
// (cust >= 0) is exported while its bit in o_cust_on is set; everything else while it differs
// from the default captured at reset.

typedef struct {
  uint16_t id;
  int8_t cust;  // custom colour index, or -1
  int32_t* p;
  int32_t lo, hi;
} ap_setting;

static const ap_setting ap_settings[] = {
    {0x9101, -1, &o_theme, 0, AP_COUNT(ap_theme) - 1},
    {0x9102, -1, &o_accent, 0, AP_COUNT(ap_accent) - 1},
    {0x9103, -1, &o_select, 0, AP_COUNT(ap_select) - 1},
    {0x9104, -1, &o_density, 0, AP_COUNT(ap_density) - 1},
    {0x9105, -1, &o_size, 70, 140},
    {0x9106, -1, &o_text, 0, AP_COUNT(ap_text) - 1},
    {0x9107, -1, &o_opacity, 20, 100},
    {0x9108, -1, &o_position, 0, AP_COUNT(ap_position) - 1},
    {0x9109, -1, &o_desc, 0, AP_COUNT(ap_desc) - 1},
    {0x910a, -1, &o_hints, 0, 1},
    {0x910b, -1, &o_separators, 0, AP_COUNT(ap_separators) - 1},
    {0x910c, -1, &o_counter, 0, 1},
    {0x910d, -1, &o_motion, 0, AP_COUNT(ap_motion) - 1},
    {0x910e, -1, &o_clock, 0, AP_COUNT(ap_clock) - 1},
    {0x9110, -1, &o_surface, 0, AP_COUNT(ap_surface) - 1},
    {0x9111, -1, &o_section, 0, AP_COUNT(ap_section) - 1},
    {0x9112, -1, &o_icons, 0, AP_COUNT(ap_icons) - 1},
    {0x9113, -1, &o_counters, 0, AP_COUNT(ap_counters) - 1},
    {0x9118, -1, &o_accent_rgb, 0, 0xffffff},
    {0x911a, -1, &o_details, 0, AP_COUNT(ap_details) - 1},
    {0x911b, -1, &o_toasts, 0, AP_COUNT(ap_toasts) - 1},
    {0x9124, -1, &o_info_speed, 0, 1},
    {0x9125, -1, &o_info_position, 0, 1},
    {0x9126, -1, &o_info_street, 0, 1},
    {0x9127, -1, &o_info_clock, 0, 1},
    {0x9128, -1, &o_info_area, 0, 1},
    {0x9129, -1, &o_info_fps, 0, 1},
    {0x912a, -1, &o_units, 0, AP_COUNT(ap_units) - 1},
    {0x912b, -1, &o_rows, AP_ROWS_MIN, AP_ROWS_MAX},
    {0x912c, -1, &o_reopen, 0, 1},
    {0x912d, -1, &o_speedo, 0, 1},
    {0x912e, -1, &o_speedo_pos, 0, AP_SPEEDO_POSITIONS - 1},
    {0x912f, -1, &o_speedo_size, 0, AP_COUNT(ap_speedo_size) - 1},
    {0x911c, 0, &o_cust[0], 0, 0xffffff},
    {0x911d, 1, &o_cust[1], 0, 0xffffff},
    {0x911e, 2, &o_cust[2], 0, 0xffffff},
    {0x911f, 3, &o_cust[3], 0, 0xffffff},
    {0x9120, 4, &o_cust[4], 0, 0xffffff},
    {0x9121, 5, &o_cust[5], 0, 0xffffff},
    {GTAVI_APPEARANCE_ID_CUSTOM_MASK, -1, (int32_t*)&o_cust_on, 0, (1 << AP_CUST) - 1},
    {GTAVI_APPEARANCE_ID_OFFSET_X, -1, &o_off_x, -500, 500},
    {GTAVI_APPEARANCE_ID_OFFSET_Y, -1, &o_off_y, -500, 500},
};
#define AP_SETTINGS AP_COUNT(ap_settings)
_Static_assert(AP_SETTINGS <= GTAVI_APPEARANCE_SETTINGS_MAX, "raise GTAVI_APPEARANCE_SETTINGS_MAX");

static int32_t s_default[AP_SETTINGS];  // each value as reset left it (what reproduces the base)
static uint32_t s_gen;                  // moves when a user change alters the export
static uint32_t s_hash;                 // FNV-1a over the persisted values at the last apply
static int s_quiet;                     // binding or restoring: do not move the generation

static int ap_setting_stored(int i) {
  const ap_setting* s = &ap_settings[i];
  return s->cust >= 0 ? (o_cust_on >> s->cust) & 1u : *s->p != s_default[i];
}

static uint32_t ap_settings_hash(void) {
  uint32_t h = 2166136261u;
  for (int i = 0; i < AP_SETTINGS; ++i) {
    // Only what export would write counts, so editing a colour that is not stored changes nothing.
    const uint32_t v = ap_setting_stored(i) ? (uint32_t)*ap_settings[i].p : 0x80000000u;
    for (int b = 0; b < 32; b += 8) {
      h = (h ^ ((v >> b) & 0xffu)) * 16777619u;
    }
  }
  return h;
}

int gtavi_appearance_settings_export(gtavi_setting* out, int cap) {
  if (!s_live) {
    return 0;
  }
  int n = 0;
  for (int i = 0; i < AP_SETTINGS; ++i) {
    if (!ap_setting_stored(i)) {
      continue;
    }
    if (!out || n >= cap) {
      return -1;
    }
    out[n].id = ap_settings[i].id;
    out[n].value = *ap_settings[i].p;
    ++n;
  }
  return n;
}

uint32_t gtavi_appearance_settings_generation(void) {
  return s_gen;
}

// --- Apply. -------------------------------------------------------------------------------------

void gtavi_appearance_apply(void) {
  if (!s_live) {
    return;
  }
  const uint32_t h = ap_settings_hash();
  if (h != s_hash) {
    s_hash = h;
    s_gen += !s_quiet;
  }
  static gtavi_menu_theme w;
  ap_copy_theme(&w, &s_base);

  // High-level choices through the menu-theme.ini resolver, in its canonical order.
  ap_ini_text t;
  t.n = 0;
  t.b[0] = 0;
  if (o_theme > 0 && o_theme < AP_COUNT(ap_theme_ini)) {
    ap_key(&t, "preset", ap_theme_ini[o_theme]);
  }
  if (o_density > 0 && o_density < AP_COUNT(ap_density_ini)) {
    ap_key(&t, "density", ap_density_ini[o_density]);
  }
  if (o_size != 100) {
    ap_put(&t, "scale = ");
    ap_put_int(&t, o_size / 100);
    ap_put(&t, ".");
    ap_put_int(&t, (o_size % 100) / 10);
    ap_put_int(&t, o_size % 10);
    ap_put(&t, "\n");
  }
  if (o_text >= 0 && o_text < AP_COUNT(ap_text_ini) && ap_text_ini[o_text]) {
    ap_key(&t, "text_size", ap_text_ini[o_text]);
  }
  if (o_opacity != s_base_opacity) {
    ap_put(&t, "opacity = ");
    ap_put_int(&t, o_opacity);
    ap_put(&t, "\n");
  }
  if (t.n) {
    gtavi_menu_theme_ini_apply(&w, t.b, (size_t)t.n, 0);
  }

  // Direct fields.
  if (o_accent == AP_ACCENT_CUSTOM) {
    w.accent[0] = (uint8_t)(o_accent_rgb >> 16);
    w.accent[1] = (uint8_t)(o_accent_rgb >> 8);
    w.accent[2] = (uint8_t)o_accent_rgb;
    w.accent[3] = 255;
  } else if (o_accent > 0) {
    gtavi_hud_accent(o_accent - 1, w.accent);
  }
  if (o_off_x || o_off_y) {
    w.offset_x = s_base.offset_x + o_off_x / 1000.0f;
    w.offset_y = s_base.offset_y + o_off_y / 1000.0f;
  }
  if (o_select > 0) {
    w.sel_style = o_select - 1;
  }
  w.anchor = o_position;
  if (!(s_base.desc_lines <= 0 && o_desc == 2)) {  // (a file's "off" already means essential)
    w.desc_lines = s_base.desc_lines > 0 ? s_base.desc_lines : 3;
    w.desc_mode = o_desc;
  }
  w.surface_tone = o_surface;
  w.section_style = o_section;
  w.icon_mode = o_icons;
  w.counters = o_counters;
  w.detail_mode = o_details;
  w.toast_mode = o_toasts;
  w.info_speed = o_info_speed;
  w.info_position = o_info_position;
  w.info_street = o_info_street;
  w.info_clock = o_info_clock;
  w.info_area = o_info_area;
  w.info_fps = o_info_fps;
  w.speedo = o_speedo;
  w.speedo_position = o_speedo_pos;
  w.speedo_size = o_speedo_size;
  w.hints = o_hints;
  w.separators = o_separators;
  w.counter = o_counter;
  w.motion = o_motion;
  w.clock24 = o_clock;
  w.units = o_units;
  w.reopen = o_reopen;
  // Visible rows are independent of density, Size and Text Size: as many as asked, up to what
  // fits on screen with this geometry (the presenter's reference height).
  const int32_t fit = gtavi_hud_fit_rows(&w);
  w.visible_rows = o_rows < fit ? o_rows : fit;
  ap_apply_custom(&w);
  ap_copy_theme(s_live, &w);
}

// Custom colours override nothing until edited (ap_apply_custom shows the palette's meanwhile).
static void ap_reset_custom(void) {
  for (int i = 0; i < AP_CUST; ++i) {
    const uint8_t* c = ap_cust_slot(&s_base, i);
    o_cust[i] = (int32_t)ap_rgb(c);
    s_cust_seen[i] = o_cust[i];
  }
  o_cust_on = 0;
}

void gtavi_appearance_reset(void) {
  o_theme = 0;
  o_accent = 0;
  o_select = 0;
  o_density = 0;
  o_size = 100;
  o_text = 1;
  o_rows = s_base.visible_rows < AP_ROWS_MIN   ? AP_ROWS_MIN
           : s_base.visible_rows > AP_ROWS_MAX ? AP_ROWS_MAX
                                               : s_base.visible_rows;
  o_opacity = s_base_opacity;
  o_position = (uint32_t)s_base.anchor < 9u ? s_base.anchor : 2;
  o_desc = s_base.desc_lines <= 0 ? 2 : ((uint32_t)s_base.desc_mode <= 2u ? s_base.desc_mode : 0);
  o_surface = s_base.surface_tone == 1;
  o_section = (uint32_t)s_base.section_style <= 2u ? s_base.section_style : 0;
  o_icons = (uint32_t)s_base.icon_mode <= 2u ? s_base.icon_mode : 0;
  o_counters = (uint32_t)s_base.counters <= 2u ? s_base.counters : 0;
  o_details = (uint32_t)s_base.detail_mode <= 3u ? s_base.detail_mode : 0;
  o_toasts = (uint32_t)s_base.toast_mode <= 2u ? s_base.toast_mode : 0;
  o_info_speed = s_base.info_speed != 0;
  o_info_position = s_base.info_position != 0;
  o_info_street = s_base.info_street != 0;
  o_info_clock = s_base.info_clock != 0;
  o_info_area = s_base.info_area != 0;
  o_info_fps = s_base.info_fps != 0;
  o_speedo = s_base.speedo != 0;
  o_speedo_pos =
      (uint32_t)s_base.speedo_position < AP_SPEEDO_POSITIONS ? s_base.speedo_position : 0;
  o_speedo_size =
      (uint32_t)s_base.speedo_size < (uint32_t)AP_COUNT(ap_speedo_size) ? s_base.speedo_size : 0;
  o_hints = s_base.hints != 0;
  o_separators = (uint32_t)s_base.separators <= 2u ? s_base.separators : 1;
  o_counter = s_base.counter != 0;
  o_motion = (uint32_t)s_base.motion <= 2u ? s_base.motion : 0;
  o_clock = s_base.clock24 != 0;
  o_units = s_base.units != 0;
  o_reopen = s_base.reopen != 0;
  o_accent_rgb = (int32_t)ap_rgb(s_base.accent);
  ap_reset_custom();
  o_off_x = o_off_y = 0;
  for (int i = 0; i < AP_SETTINGS; ++i) {  // the defaults depend only on the base
    s_default[i] = *ap_settings[i].p;
  }
  gtavi_appearance_apply();
}

void gtavi_appearance_bind(gtavi_menu_theme* live) {
  if (!live) {
    return;
  }
  ap_copy_theme(&s_base, live);
  // The base opacity in the slider's 5% steps (the slider shows it; unchanged = not applied).
  const int32_t pct = (s_base.bg[3] * 100 + 127) / 255;
  s_base_opacity = ((pct + 2) / 5) * 5;
  s_base_opacity = s_base_opacity < 20 ? 20 : s_base_opacity;
  s_live = live;
  s_quiet = 1;
  gtavi_appearance_reset();
  s_quiet = 0;
}

int gtavi_appearance_settings_restore(const gtavi_setting* in, int n) {
  if (!s_live) {
    return 0;
  }
  s_quiet = 1;
  gtavi_appearance_reset();
  int taken = 0;
  for (int k = 0; in && k < n; ++k) {
    for (int i = 0; i < AP_SETTINGS; ++i) {
      const ap_setting* s = &ap_settings[i];
      if (s->id != in[k].id) {
        continue;
      }
      if (in[k].value >= s->lo && in[k].value <= s->hi) {
        *s->p = in[k].value;
        ++taken;
      }
      break;
    }
  }
  for (int i = 0; i < AP_CUST; ++i) {  // restored colours are not edits to be marked again
    s_cust_seen[i] = o_cust[i];
  }
  gtavi_appearance_apply();
  s_quiet = 0;
  return taken;
}

// --- Page. --------------------------------------------------------------------------------------

// Visible Rows asks for more than fits with this geometry: the value says both ("16 (10 fit)"),
// and the description says what limits it and what would show more, without changing any other
// setting for the user.
static int ap_rows_text(int32_t v, char* buf, int cap, void* user) {
  (void)user;
  gtavi_writer w;
  gtavi_writer_init(&w, buf, cap);
  if (s_live && s_live->visible_rows < v) {
    const gtavi_arg rows[] = {GTAVI_ARG_INT(v), GTAVI_ARG_INT(s_live->visible_rows)};
    gtavi_put_fmt(&w, "{0} ({1} fit)", rows, 2);
  } else {
    gtavi_put_int(&w, v);
  }
  return w.len;
}

static const char* ap_rows_describe(const gtavi_menu_item* it, void* user) {
  (void)it;
  (void)user;
  if (!s_live || s_live->visible_rows >= o_rows) {
    return 0;
  }
  int why = GTAVI_HUD_FIT_SCREEN;
  gtavi_hud_fit_rows_why(s_live, &why);
  static char b[160];
  gtavi_writer w;
  gtavi_writer_init(&w, b, (int)sizeof(b));
  const gtavi_arg rows = GTAVI_ARG_INT(s_live->visible_rows);
  if (why == GTAVI_HUD_FIT_MINIMAP) {
    gtavi_put_fmt(&w,
                  "{0} rows fit above the minimap here. Position Top Right or Move Menu right "
                  "shows more.",
                  &rows, 1);
  } else {
    gtavi_put_fmt(&w,
                  "{0} rows fit at this Size, Text Size and Density. Making one smaller shows more.",
                  &rows, 1);
  }
  return b;
}

static void ap_changed(int row, int32_t v, void* user) {
  (void)row;
  (void)v;
  (void)user;
  gtavi_appearance_apply();
}

// Custom Accent: the colour picker edited it; switch the Accent option to Custom and apply.
static void ap_custom_accent(int row, int32_t v, void* user) {
  (void)row;
  (void)v;
  (void)user;
  o_accent = AP_ACCENT_CUSTOM;
  gtavi_appearance_apply();
}

// Move Menu: while active the directional buttons nudge the menu (held directions repeat); Cross
// keeps the spot, Circle puts it back. The menu stays on screen (the presenter clamps it).
static void ap_move(int row, int32_t code, void* user) {
  (void)row;
  (void)user;
  const int32_t step = 5;  // half a percent of the screen per press
  switch (code) {
    case GTAVI_CAPTURE_BEGIN:
      s_move_x = o_off_x;
      s_move_y = o_off_y;
      return;
    case GTAVI_CAPTURE_LEFT:
      o_off_x -= step;
      break;
    case GTAVI_CAPTURE_RIGHT:
      o_off_x += step;
      break;
    case GTAVI_CAPTURE_UP:
      o_off_y -= step;
      break;
    case GTAVI_CAPTURE_DOWN:
      o_off_y += step;
      break;
    case GTAVI_CAPTURE_CANCEL:
      o_off_x = s_move_x;
      o_off_y = s_move_y;
      break;
    default:
      return;  // done: keep
  }
  o_off_x = o_off_x < -500 ? -500 : (o_off_x > 500 ? 500 : o_off_x);
  o_off_y = o_off_y < -500 ? -500 : (o_off_y > 500 ? 500 : o_off_y);
  gtavi_appearance_apply();
}

// "7.2:1": a WCAG contrast ratio from gtavi_hud_contrast (hundredths), to one decimal, truncated.
static void ap_contrast_text(char* v, int cap, int32_t c) {
  gtavi_writer w;
  gtavi_writer_init(&w, v, cap);
  gtavi_put_fixed(&w, c / 10, 1);
  gtavi_put(&w, ":1");
}
// The card of the Theme row: the colours of the highlighted palette and its title contrast, worked
// out exactly as choosing it would, so the card shows what you get.
static int ap_theme_detail(const gtavi_menu_item* it, gtavi_detail* out, void* user) {
  (void)it;
  (void)user;
  static gtavi_menu_theme w;
  ap_copy_theme(&w, &s_base);
  if (o_theme > 0 && o_theme < AP_COUNT(ap_theme_ini)) {
    ap_ini_text t;
    t.n = 0;
    t.b[0] = 0;
    ap_key(&t, "preset", ap_theme_ini[o_theme]);
    gtavi_menu_theme_ini_apply(&w, t.b, (size_t)t.n, 0);
  }
  gtavi_hud_tokens tok;
  gtavi_hud_theme_derive(&w, &tok);
  gtavi_detail_text(out, gtavi_tr(ap_theme[o_theme]),
                    o_theme ? "Built-in palette" : "Starting palette",
                    "Header, surface, accent, selection and text. Titles adjust to stay readable.");
  gtavi_detail_swatch_add(out, ap_rgb(w.header));
  gtavi_detail_swatch_add(out, ap_rgb(tok.surface));
  gtavi_detail_swatch_add(out, ap_rgb(w.accent));
  gtavi_detail_swatch_add(out, ap_rgb(w.sel_fill));
  gtavi_detail_swatch_add(out, ap_rgb(w.text));
  // "7.2:1" title-on-header contrast (WCAG ratio, computed from the resolved colours).
  char v[16];
  ap_contrast_text(v, (int)sizeof(v), gtavi_hud_contrast(tok.title, w.header));
  gtavi_detail_field_add(out, "Title Contrast", v);
  gtavi_detail_word_add(out, "Selection",
                        w.sel_style == 1   ? "Filled"
                        : w.sel_style == 2 ? "Accent Bar"
                                           : "Outline");
  return 1;
}

// Custom colour rows: the row's item id says which colour it edits (rows share one callback).
static void ap_cust_changed(int row, int32_t v, void* user);
static void ap_reset_custom(void);
// The shared picker reports every colour as row 0, so the edited colour is the one whose value
// moved since the last apply.
static void ap_cust_mark(void) {
  for (int i = 0; i < AP_CUST; ++i) {
    if (o_cust[i] != s_cust_seen[i]) {
      o_cust_on |= 1u << i;
      s_cust_seen[i] = o_cust[i];
    }
  }
  gtavi_appearance_apply();
}
static void ap_cust_reset(int row, int32_t v, void* user) {
  (void)row;
  (void)v;
  (void)user;
  ap_reset_custom();
  gtavi_appearance_apply();
}
// The card: the live contrast of the custom combination, and whether the safeguard stepped in.
static int ap_cust_detail(const gtavi_menu_item* it, gtavi_detail* out, void* user) {
  (void)it;
  (void)user;
  if (!s_live) {
    return 0;
  }
  gtavi_hud_tokens tok;
  gtavi_hud_theme_derive(s_live, &tok);
  gtavi_detail_text(out, gtavi_tr("Custom Colors"), o_cust_on ? "Edited" : "Palette colors",
                    s_cust_adjusted ? "A text color was adjusted to stay readable on its surface."
                                    : "The contrast of each text color with the color set behind "
                                      "it. 4.5:1 or more reads well.");
  static const char* const names[3] = {"Text", "Selected Text", "Title"};
  const uint8_t* fg[3] = {s_live->text, s_live->text_sel, tok.title};
  const uint8_t* bg[3] = {s_live->bg, s_live->sel_fill, s_live->header};
  for (int k = 0; k < 3; ++k) {
    char v[12];
    ap_contrast_text(v, (int)sizeof(v), gtavi_hud_contrast(fg[k], bg[k]));
    gtavi_detail_field_add(out, names[k], v);
  }
  for (int i = 0; i < AP_CUST; ++i) {
    const uint8_t* c = ap_cust_slot(s_live, i);
    gtavi_detail_swatch_add(out, (uint32_t)(c[0] << 16 | c[1] << 8 | c[2]));
  }
  return 1;
}

static void ap_reset_cb(int row, int32_t v, void* user) {
  (void)row;
  (void)v;
  (void)user;
  if (s_live) {
    gtavi_appearance_reset();
  }
}

// Grouped into four short pages so the options stay easy to scan as they grow. Item ids are stable
// (0x9101.. as first shipped; new options continue from 0x9110).
#define AP_CUST_ROW(lbl, i, idn, text)                                                     \
  {GTAVI_COLOR_F(lbl, &o_cust[i], ap_cust_changed), .id = (idn), .detail = ap_cust_detail, \
   .desc = (text)}
static const gtavi_menu_item ap_custom_items[] = {
    AP_CUST_ROW("Header", 0, 0x911c, "The band behind the title. High Contrast shows none."),
    AP_CUST_ROW("Surface Color", 1, 0x911d, "The list area. Replaces Surface Style while edited."),
    AP_CUST_ROW("Selection Color", 2, 0x911e, "The highlighted row's fill."),
    AP_CUST_ROW("Selection Outline", 3, 0x911f, "The highlighted row's outline."),
    AP_CUST_ROW("Text", 4, 0x9120, "Labels. Kept readable on the surface automatically."),
    AP_CUST_ROW("Secondary Text", 5, 0x9121, "Values, descriptions and hints."),
    {GTAVI_ACTION_F("Use Palette Colors", ap_cust_reset), .id = 0x9122, .verb = "Reset",
     .detail = ap_cust_detail, .desc = "Drop the custom colors and use the palette's again."},
};
#undef AP_CUST_ROW
static void ap_cust_changed(int row, int32_t v, void* user) {
  (void)row;
  (void)v;
  (void)user;
  ap_cust_mark();
}
static const gtavi_menu_page ap_custom_page = {GTAVI_PAGE_F("Custom Colors", ap_custom_items),
                                               .id = 0x9600, .crumb = "Custom Colors"};

static const gtavi_menu_item ap_theme_items[] = {
    {GTAVI_STEPPER_F("Palette", &o_theme, ap_theme, AP_COUNT(ap_theme), ap_changed), .id = 0x9101,
     .detail = ap_theme_detail,
     .desc = "Base keeps the starting palette, including any colors set in menu-theme.ini."},
    {GTAVI_STEPPER_F("Accent", &o_accent, ap_accent, AP_COUNT(ap_accent), ap_changed), .id = 0x9102,
     .desc = "Highlight color for titles, toggles and sliders. Titles stay readable on any theme."},
    {GTAVI_COLOR_F("Custom Accent", &o_accent_rgb, ap_custom_accent), .id = 0x9118,
     .desc = "Pick any accent color. Choosing one switches Accent to Custom."},
    {GTAVI_STEPPER_F("Surface Style", &o_surface, ap_surface, AP_COUNT(ap_surface), ap_changed),
     .id = 0x9110, .desc = "Neutral calms the list area and keeps the plum for the header."},
    {GTAVI_STEPPER_F("Selection Style", &o_select, ap_select, AP_COUNT(ap_select), ap_changed),
     .id = 0x9103, .desc = "How the highlighted row is drawn."},
    {GTAVI_SLIDER_F("Opacity", &o_opacity, 20, 100, 5, ap_changed), .id = 0x9107,
     .fmt = GTAVI_FMT_PERCENT,
     .desc = "How solid the panel is. Lower shows more of the game. At the starting value the "
             "palette keeps its own."},
    {GTAVI_SUBMENU_F("Custom Colors", &ap_custom_page), .id = 0x9123,
     .desc = "Header, surface, selection and text colors. The title and row labels are kept "
             "readable."},
};
static const gtavi_menu_item ap_layout_items[] = {
    {GTAVI_STEPPER_F("Density", &o_density, ap_density, AP_COUNT(ap_density), ap_changed),
     .id = 0x9104, .desc = "Spacing between rows only. Size and Text Size are separate."},
    {GTAVI_SLIDER_F("Size", &o_size, 70, 140, 5, ap_changed), .id = 0x9105,
     .fmt = GTAVI_FMT_PERCENT,
     .desc = "Scales the whole menu. 100% is the starting size."},
    {GTAVI_STEPPER_F("Text Size", &o_text, ap_text, AP_COUNT(ap_text), ap_changed), .id = 0x9106,
     .flags = GTAVI_ITEM_NO_WRAP, .desc = "Text only, without changing the row spacing."},
    {GTAVI_SLIDER_F("Visible Rows", &o_rows, AP_ROWS_MIN, AP_ROWS_MAX, 1, ap_changed), .id = 0x912b,
     .describe = ap_rows_describe, .value_text = ap_rows_text,
     .desc = "How many rows the list shows before it scrolls. The panel grows downward; text "
             "and spacing stay as they are."},
    {GTAVI_STEPPER_F("Menu Position", &o_position, ap_position, AP_COUNT(ap_position), ap_changed),
     .id = 0x9108, .desc = "Where the menu sits on screen. Move Menu fine-tunes it."},
    {GTAVI_ACTION_F("Move Menu", ap_move), .id = 0x9119, .flags = GTAVI_ITEM_CAPTURE,
     .verb = "Move",
     .desc = "Move the menu with the directional buttons. Cross keeps it there, Circle puts it "
             "back."},
};
static const gtavi_menu_item ap_component_items[] = {
    {GTAVI_STEPPER_F("Descriptions", &o_desc, ap_desc, AP_COUNT(ap_desc), ap_changed), .id = 0x9109,
     .desc = "Adaptive fits each page. Essential shows only warnings and confirmations."},
    {GTAVI_STEPPER_F("Section Headings", &o_section, ap_section, AP_COUNT(ap_section), ap_changed),
     .id = 0x9111, .desc = "How group headings such as Wanted or Health are drawn."},
    {GTAVI_STEPPER_F("Separators", &o_separators, ap_separators, AP_COUNT(ap_separators),
                     ap_changed),
     .id = 0x910b, .desc = "Hairlines between rows."},
    {GTAVI_STEPPER_F("Icons", &o_icons, ap_icons, AP_COUNT(ap_icons), ap_changed), .id = 0x9112,
     .desc = "Categories shows icons on menu categories; All adds them to marked options."},
    {GTAVI_STEPPER_F("Option Counters", &o_counters, ap_counters, AP_COUNT(ap_counters),
                     ap_changed),
     .id = 0x9113, .desc = "Shows 4 / 13 beside a selector. Auto shows it for longer lists."},
    {GTAVI_STEPPER_F("Detail Panel", &o_details, ap_details, AP_COUNT(ap_details), ap_changed),
     .id = 0x911a,
     .desc = "The card beside the menu that describes the selected entry. Auto picks the side "
             "with room."},
    {GTAVI_TOGGLE_F("Button Hints", &o_hints, ap_changed), .id = 0x910a,
     .desc = "The controller hints at the bottom of the menu."},
    {GTAVI_TOGGLE_F("Item Counter", &o_counter, ap_changed), .id = 0x910c,
     .desc = "The position counter in the header, such as 3 / 12."},
};
static const gtavi_menu_item ap_behaviour_items[] = {
    {GTAVI_STEPPER_F("Motion", &o_motion, ap_motion, AP_COUNT(ap_motion), ap_changed), .id = 0x910d,
     .flags = GTAVI_ITEM_NO_WRAP,
     .desc = "Menu animations. Reduced keeps fades and drops movement."},
    {GTAVI_STEPPER_F("Clock Format", &o_clock, ap_clock, AP_COUNT(ap_clock), ap_changed),
     .id = 0x910e, .desc = "How times are shown, such as Time of Day."},
    {GTAVI_STEPPER_F("Units", &o_units, ap_units, AP_COUNT(ap_units), ap_changed), .id = 0x912a,
     .desc = "Speeds and distances: km/h and meters, or mph and feet."},
    {GTAVI_STEPPER_F("Notifications", &o_toasts, ap_toasts, AP_COUNT(ap_toasts), ap_changed),
     .id = 0x911b, .desc = "Short result messages beside the menu. Important shows only problems."},
    {GTAVI_TOGGLE_F("Reopen Where I Left", &o_reopen, ap_changed), .id = 0x912c,
     .desc = "On (the default): the menu opens where you closed it, if still there; from a "
             "color's page, one page up. Off: it opens at the top. Hold Circle closes; L1 + R1 "
             "goes to the top."},
};
static const gtavi_menu_page ap_theme_page = {GTAVI_PAGE_F("Theme", ap_theme_items), .id = 0x9200};
static const gtavi_menu_page ap_layout_page = {GTAVI_PAGE_F("Layout", ap_layout_items),
                                               .id = 0x9300};
static const gtavi_menu_page ap_component_page = {GTAVI_PAGE_F("Components", ap_component_items),
                                                  .id = 0x9400};
static const gtavi_menu_page ap_behaviour_page = {GTAVI_PAGE_F("Behavior", ap_behaviour_items),
                                                  .id = 0x9500};

static const gtavi_menu_item ap_items[] = {
    {GTAVI_SUBMENU_F("Theme", &ap_theme_page), .id = 0x9114,
     .desc = "Palette, accent color, surface, selection and opacity."},
    {GTAVI_SUBMENU_F("Layout", &ap_layout_page), .id = 0x9115,
     .desc = "Density, size, text size and position."},
    {GTAVI_SUBMENU_F("Components", &ap_component_page), .id = 0x9116,
     .desc = "Descriptions, headings, separators, icons, counters and the detail panel."},
    {GTAVI_SUBMENU_F("Behavior", &ap_behaviour_page), .id = 0x9117,
     .desc = "Animations, the clock format, units, notifications and where the menu opens."},
    {GTAVI_ACTION_F("Reset Appearance", ap_reset_cb), .id = 0x910f, .verb = "Reset",
     .confirm = "Reset to the starting look?",
     .desc = "Returns appearance and On-Screen Info choices to their starting values."},
};

// Visuals > On-Screen Info: what the menu draws over the game, also with the menu closed. The
// options are appearance settings (saved and reset with the rest); only the page is elsewhere.
static const gtavi_menu_item ap_onscreen_items[] = {
    GTAVI_SECTION("Info Display"),
    {GTAVI_TOGGLE_F("Speed", &o_info_speed, ap_changed), .id = 0x9124,
     .desc = "A small readout of your speed in the corner, also with the menu closed. Units "
             "follow Settings > Appearance > Behavior > Units."},
    {GTAVI_TOGGLE_F("Coordinates", &o_info_position, ap_changed), .id = 0x9125,
     .desc = "Your coordinates and compass heading in the corner readout."},
    {GTAVI_TOGGLE_F("Street", &o_info_street, ap_changed), .id = 0x9126,
     .desc = "The name of the street you are on, in the corner readout."},
    {GTAVI_TOGGLE_F("Game Clock", &o_info_clock, ap_changed), .id = 0x9127,
     .desc = "The game's time of day in the corner readout, in the Clock Format you chose."},
    {GTAVI_TOGGLE_F("Area", &o_info_area, ap_changed), .id = 0x9128,
     .desc = "The nearest named area, in the corner readout. It names the closest area label, "
             "so near a border it can be the neighboring one."},
    {GTAVI_TOGGLE_F("Frame Rate", &o_info_fps, ap_changed), .id = 0x9129,
     .desc = "The game's frames per second, averaged over the last second, in the corner readout."},
    GTAVI_SECTION("Speedometer"),
    {GTAVI_TOGGLE_F("Speedometer", &o_speedo, ap_changed), .id = 0x912d,
     .desc = "A dial with your vehicle's speed while you drive, also with the menu closed. Hidden "
             "on foot and as a passenger. Units follow Settings > Appearance > Behavior > Units."},
    {GTAVI_STEPPER_F("Gauge Size", &o_speedo_size, ap_speedo_size, AP_COUNT(ap_speedo_size),
                     ap_changed),
     .id = 0x912f, .desc = "How large the dial is drawn. It also follows Layout > Size."},
};
const gtavi_menu_page gtavi_onscreen_info_page = {GTAVI_PAGE_F("On-Screen Info", ap_onscreen_items),
                                                  .id = 0x9700, .crumb = "On-Screen Info"};

const gtavi_menu_page gtavi_appearance_page = {GTAVI_PAGE_F("Appearance", ap_items), .id = 0x9100,
                                               .crumb = "Appearance",
                                               .desc = "Restyle the menu. Changes apply live."};
