// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) RaringM
#include "menu_theme_ini.h"

// A bounded view of one token (not NUL-terminated).
typedef struct {
  const char* p;
  size_t n;
} tok;

static int is_space(char c) {
  return c == ' ' || c == '\t' || c == '\r';
}

static tok trim(const char* p, size_t n) {
  while (n && is_space(*p)) {
    ++p;
    --n;
  }
  while (n && is_space(p[n - 1])) {
    --n;
  }
  tok t = {p, n};
  return t;
}

static char lower(char c) {
  return (c >= 'A' && c <= 'Z') ? (char)(c - 'A' + 'a') : c;
}

static int eq(tok t, const char* s) {
  size_t i = 0;
  for (; i < t.n; ++i) {
    if (!s[i] || lower(t.p[i]) != s[i]) {
      return 0;
    }
  }
  return s[i] == '\0';
}

// Decimal float: [+-]digits[.digits]. No exponent (config values never need one).
static int parse_float(tok t, float* out) {
  size_t i = 0;
  int neg = 0;
  if (i < t.n && (t.p[i] == '+' || t.p[i] == '-')) {
    neg = t.p[i] == '-';
    ++i;
  }
  int digits = 0;
  double v = 0.0;
  for (; i < t.n && t.p[i] >= '0' && t.p[i] <= '9'; ++i, ++digits) {
    v = v * 10.0 + (t.p[i] - '0');
  }
  if (i < t.n && t.p[i] == '.') {
    double scale = 0.1;
    for (++i; i < t.n && t.p[i] >= '0' && t.p[i] <= '9'; ++i, ++digits) {
      v += (t.p[i] - '0') * scale;
      scale *= 0.1;
    }
  }
  if (!digits || i != t.n) {
    return 0;
  }
  *out = (float)(neg ? -v : v);
  return 1;
}

static int parse_int(tok t, int32_t* out) {
  size_t i = 0;
  int neg = 0;
  if (i < t.n && (t.p[i] == '+' || t.p[i] == '-')) {
    neg = t.p[i] == '-';
    ++i;
  }
  if (i == t.n) {
    return 0;
  }
  int64_t v = 0;
  for (; i < t.n; ++i) {
    if (t.p[i] < '0' || t.p[i] > '9' || v > 100000000) {
      return 0;
    }
    v = v * 10 + (t.p[i] - '0');
  }
  *out = (int32_t)(neg ? -v : v);
  return 1;
}

static int hexval(char c) {
  c = lower(c);
  if (c >= '0' && c <= '9') {
    return c - '0';
  }
  if (c >= 'a' && c <= 'f') {
    return c - 'a' + 10;
  }
  return -1;
}

// r,g,b[,a] (0..255) | #rrggbb[aa] | off. Alpha defaults to 255.
static int parse_color(tok t, uint8_t out[4]) {
  if (eq(t, "off")) {
    out[3] = 0;
    return 1;
  }
  uint8_t c[4] = {0, 0, 0, 255};
  if (t.n && t.p[0] == '#') {
    if (t.n != 7 && t.n != 9) {
      return 0;
    }
    for (size_t k = 0; k < (t.n - 1) / 2; ++k) {
      const int hi = hexval(t.p[1 + 2 * k]);
      const int lo = hexval(t.p[2 + 2 * k]);
      if (hi < 0 || lo < 0) {
        return 0;
      }
      c[k] = (uint8_t)(hi * 16 + lo);
    }
  } else {
    size_t start = 0;
    int k = 0;
    for (size_t i = 0; i <= t.n; ++i) {
      if (i == t.n || t.p[i] == ',') {
        int32_t v;
        if (k >= 4 || !parse_int(trim(t.p + start, i - start), &v) || v < 0 || v > 255) {
          return 0;
        }
        c[k++] = (uint8_t)v;
        start = i + 1;
      }
    }
    if (k < 3) {
      return 0;
    }
  }
  for (int k = 0; k < 4; ++k) {
    out[k] = c[k];
  }
  return 1;
}

// ---------------------------------------------------------------------------------------------
// Raw keys: one theme field each (an advanced override applied after the high-level choices).

typedef enum { K_COLOR, K_FLOAT, K_INT, K_ENUM } kind;

typedef struct {
  const char* name;
  kind k;
  size_t off;                // offset of the field in gtavi_menu_theme
  float lo, hi;              // accepted range for floats/ints
  const char* const* names;  // enum value names; index = stored int32
} key;

static const char* const E_ONOFF[] = {"off", "on", 0};
static const char* const E_ANCHOR[] = {
    "top-left",     "top-center",  "top-right",     "middle-left",  "center",
    "middle-right", "bottom-left", "bottom-center", "bottom-right", 0};
static const char* const E_SELECTION[] = {"outline", "filled", "accent", 0};
static const char* const E_MOTION[] = {"full", "reduced", "off", 0};
static const char* const E_SEPARATORS[] = {"off", "on", "visible", 0};  // on = subtle
static const char* const E_SECTION[] = {"center", "left", "plain", 0};
static const char* const E_DESCRIPTIONS[] = {"adaptive", "fixed", "essential", 0};
static const char* const E_SURFACE[] = {"plum", "neutral", 0};
static const char* const E_ICONS[] = {"categories", "all", "off", 0};
static const char* const E_COUNTERS[] = {"auto", "always", "off", 0};
static const char* const E_CLOCK[] = {"12", "24", 0};
static const char* const E_UNITS[] = {"metric", "imperial", 0};
static const char* const E_DETAILS[] = {"auto", "left", "right", "off", 0};
static const char* const E_TOASTS[] = {"on", "important", "off", 0};
static const char* const E_GAUGE_POS[] = {"bottom-right", "bottom-left", 0};
static const char* const E_GAUGE_SIZE[] = {"normal", "large", 0};

#define OFF(f) offsetof(gtavi_menu_theme, f)
#define COLOR(n, f) {n, K_COLOR, OFF(f), 0, 0, 0}
#define FLT(n, f, lo, hi) {n, K_FLOAT, OFF(f), lo, hi, 0}
#define INT(n, f, lo, hi) {n, K_INT, OFF(f), lo, hi, 0}
#define ENUM(n, f, names) {n, K_ENUM, OFF(f), 0, 0, names}

static const key KEYS[] = {
    // Palette tokens.
    COLOR("bg", bg),
    COLOR("header", header),
    COLOR("sel_fill", sel_fill),
    COLOR("sel_line", sel_line),
    COLOR("text", text),
    COLOR("text_sel", text_sel),
    COLOR("text_dim", text_dim),
    COLOR("text_off", text_off),
    COLOR("accent", accent),
    COLOR("control", control),
    COLOR("handle", handle),
    COLOR("separator", separator),
    // Resolved geometry (after density and scale).
    FLT("width", width, 0.10f, 0.60f),
    FLT("head_h", head_h, 0.015f, 0.15f),
    FLT("row_h", row_h, 0.015f, 0.10f),
    FLT("pad", pad, 0, 0.05f),
    FLT("line", line, 0, 0.01f),
    FLT("margin_x", margin_x, 0, 0.2f),
    FLT("margin_y", margin_y, 0, 0.2f),
    FLT("offset_x", offset_x, -1, 1),
    FLT("offset_y", offset_y, -1, 1),
    FLT("aspect", aspect, 0.5f, 4),
    FLT("body_cap", body.cap, 0.005f, 0.05f),
    FLT("body_weight", body.weight, 0.06f, 0.30f),
    FLT("body_track", body.track, -0.1f, 0.5f),
    FLT("head_cap", head.cap, 0.005f, 0.05f),
    FLT("head_weight", head.weight, 0.06f, 0.30f),
    FLT("head_track", head.track, -0.1f, 0.5f),
    FLT("small_cap", small.cap, 0.005f, 0.05f),
    FLT("small_weight", small.weight, 0.06f, 0.30f),
    FLT("small_track", small.track, -0.1f, 0.5f),
    // Options.
    INT("visible_rows", visible_rows, 1, 16),
    INT("desc_lines", desc_lines, 0, 4),
    INT("quad_budget", quad_budget, 0, 320),
    INT("repeat_delay", repeat_delay, 1, 120),
    INT("repeat_rate", repeat_rate, 1, 120),
    ENUM("position", anchor, E_ANCHOR),
    ENUM("selection", sel_style, E_SELECTION),
    ENUM("hints", hints, E_ONOFF),
    ENUM("separators", separators, E_SEPARATORS),
    ENUM("sections", section_style, E_SECTION),
    ENUM("descriptions", desc_mode, E_DESCRIPTIONS),
    ENUM("surface", surface_tone, E_SURFACE),
    ENUM("icons", icon_mode, E_ICONS),
    ENUM("counters", counters, E_COUNTERS),
    ENUM("details", detail_mode, E_DETAILS),
    ENUM("notifications", toast_mode, E_TOASTS),
    ENUM("info_speed", info_speed, E_ONOFF),
    ENUM("info_position", info_position, E_ONOFF),
    ENUM("info_street", info_street, E_ONOFF),
    ENUM("info_clock", info_clock, E_ONOFF),
    ENUM("info_area", info_area, E_ONOFF),
    ENUM("info_fps", info_fps, E_ONOFF),
    ENUM("counter", counter, E_ONOFF),
    ENUM("motion", motion, E_MOTION),
    ENUM("clock", clock24, E_CLOCK),
    ENUM("units", units, E_UNITS),
    ENUM("reopen", reopen, E_ONOFF),
    ENUM("speedometer", speedo, E_ONOFF),
    ENUM("speedometer_position", speedo_position, E_GAUGE_POS),
    ENUM("speedometer_size", speedo_size, E_GAUGE_SIZE),
};

static int find_enum(tok v, const char* const* names) {
  for (int i = 0; names[i]; ++i) {
    if (eq(v, names[i])) {
      return i;
    }
  }
  return -1;
}

static int apply_raw(gtavi_menu_theme* t, const key* d, tok v) {
  uint8_t* field = (uint8_t*)t + d->off;
  switch (d->k) {
    case K_COLOR:
      return parse_color(v, field);
    case K_FLOAT: {
      float f;
      if (!parse_float(v, &f) || f < d->lo || f > d->hi) {
        return 0;
      }
      *(float*)(void*)field = f;
      return 1;
    }
    case K_INT: {
      int32_t n;
      if (!parse_int(v, &n) || (float)n < d->lo || (float)n > d->hi) {
        return 0;
      }
      *(int32_t*)(void*)field = n;
      return 1;
    }
    case K_ENUM: {
      const int i = find_enum(v, d->names);
      if (i < 0) {
        return 0;
      }
      *(int32_t*)(void*)field = i;
      return 1;
    }
  }
  return 0;
}

// ---------------------------------------------------------------------------------------------
// High-level choices, resolved before the raw keys whatever their line order:
// preset -> density -> menu_width -> scale -> text_size -> font_weight -> opacity -> rotation.

typedef struct {
  const char* name;
  uint8_t palette[12][4];  // tokens in gtavi_menu_theme order (bg .. separator)
  int32_t sel_style;
} preset;

// Curated palettes. Vice is the default (menu_theme.c holds the same values).
static const preset PRESETS[] = {
    {"vice",
     {{0x30, 0x23, 0x37, 230},
      {0x40, 0x2c, 0x47, 230},
      {0x59, 0x40, 0x54, 255},
      {0xf5, 0xe3, 0xee, 255},
      {0xf8, 0xef, 0xf6, 255},
      {0xf8, 0xef, 0xf6, 255},
      {0xc6, 0xb3, 0xc8, 255},
      {0x8a, 0x7c, 0x8e, 255},
      {0xed, 0xa5, 0xc1, 255},
      {0x76, 0x6a, 0x7b, 255},
      {0xfa, 0xf2, 0xf7, 255},
      {0x62, 0x4a, 0x64, 255}},
     GTAVI_VICE_SELECTION},
    // Neutral charcoal with the native settings screen's light filled selection.
    {"charcoal",
     {{0x1e, 0x1e, 0x23, 232},
      {0x29, 0x29, 0x2f, 232},
      {0xe8, 0xe6, 0xea, 255},
      {0xf4, 0xf2, 0xf5, 255},
      {0xf2, 0xf1, 0xf4, 255},
      {0x1e, 0x1e, 0x23, 255},
      {0xb0, 0xae, 0xb8, 255},
      {0x6c, 0x6a, 0x74, 255},
      {0xed, 0xa5, 0xc1, 255},
      {0x5c, 0x5a, 0x64, 255},
      {0xfa, 0xfa, 0xfc, 255},
      {0x3a, 0x3a, 0x42, 255}},
     1},
    {"midnight",
     {{0x14, 0x1c, 0x2e, 230},
      {0x1c, 0x26, 0x40, 230},
      {0x26, 0x33, 0x54, 255},
      {0xe3, 0xec, 0xfa, 255},
      {0xf1, 0xf5, 0xfc, 255},
      {0xf1, 0xf5, 0xfc, 255},
      {0xa9, 0xb6, 0xcc, 255},
      {0x5f, 0x6b, 0x82, 255},
      {0x8d, 0xb7, 0xf5, 255},
      {0x45, 0x52, 0x6e, 255},
      {0xf5, 0xf8, 0xff, 255},
      {0x2a, 0x36, 0x54, 255}},
     0},
    {"ocean",
     {{0x0f, 0x26, 0x29, 230},
      {0x15, 0x32, 0x36, 230},
      {0x1d, 0x44, 0x48, 255},
      {0xdd, 0xf5, 0xf2, 255},
      {0xef, 0xfa, 0xf9, 255},
      {0xef, 0xfa, 0xf9, 255},
      {0xa3, 0xc7, 0xc4, 255},
      {0x5d, 0x7f, 0x7d, 255},
      {0x79, 0xd8, 0xd0, 255},
      {0x3e, 0x62, 0x65, 255},
      {0xf3, 0xff, 0xfe, 255},
      {0x24, 0x49, 0x4c, 255}},
     0},
    {"sunset",
     {{0x2e, 0x1a, 0x22, 230},
      {0x3c, 0x22, 0x2c, 230},
      {0x55, 0x30, 0x3a, 255},
      {0xfb, 0xe6, 0xdc, 255},
      {0xfc, 0xf1, 0xec, 255},
      {0xfc, 0xf1, 0xec, 255},
      {0xd6, 0xb6, 0xae, 255},
      {0x8a, 0x6a, 0x66, 255},
      {0xf4, 0xa5, 0x82, 255},
      {0x7a, 0x5a, 0x5c, 255},
      {0xff, 0xf6, 0xf0, 255},
      {0x5a, 0x3a, 0x42, 255}},
     2},
    // Near-black, pure white text, a strong yellow accent and an inverted filled selection.
    {"high-contrast",
     {{0x00, 0x00, 0x00, 245},
      {0x00, 0x00, 0x00, 0},
      {0xff, 0xff, 0xff, 255},
      {0xff, 0xff, 0xff, 255},
      {0xff, 0xff, 0xff, 255},
      {0x00, 0x00, 0x00, 255},
      {0xe6, 0xe6, 0xe6, 255},
      {0x8c, 0x8c, 0x8c, 255},
      {0xff, 0xd2, 0x4a, 255},
      {0x70, 0x70, 0x70, 255},
      {0xff, 0xff, 0xff, 255},
      {0x5a, 0x5a, 0x5a, 255}},
     1},
};

static const char* const E_PRESET[] = {"vice",   "charcoal",      "midnight", "ocean",
                                       "sunset", "high-contrast", 0};
static const char* const E_DENSITY[] = {"compact", "standard", "spacious", "tight", 0};
static const char* const E_TEXT[] = {"small", "medium", "large", "x-large", 0};
static const char* const E_WEIGHT[] = {"light", "regular", "bold", 0};
static const char* const E_ROTATION[] = {"off", "on", "flip", 0};

// Density: row/header heights, padding and the three cap heights (scale 1).
// Density is SPACING only (row height and padding); text size and UI size are separate options,
// so the text caps are the same at every density.
static const float DENSITY[4][6] = {
    // row_h  head_h  pad     body     head     small
    {0.034f, 0.044f, 0.013f, 0.0150f, 0.0160f, 0.0124f},  // compact (default)
    {0.040f, 0.050f, 0.015f, 0.0150f, 0.0160f, 0.0124f},  // standard
    {0.048f, 0.058f, 0.018f, 0.0150f, 0.0160f, 0.0124f},  // spacious
    {0.029f, 0.040f, 0.010f, 0.0150f, 0.0160f, 0.0124f},  // tight (trainer-style)
};
static const float TEXT_SCALE[4] = {0.88f, 1.0f, 1.14f, 1.30f};  // x-large: TV-distance reading
static const float WEIGHT[3] = {0.115f, 0.14f, 0.17f};  // body/small stroke; heads add 0.03

enum { H_PRESET, H_DENSITY, H_WIDTH, H_SCALE, H_TEXT, H_WEIGHT, H_OPACITY, H_ROTATION, H_COUNT };
static const char* const HIGH[H_COUNT] = {"preset",    "density",     "menu_width", "scale",
                                          "text_size", "font_weight", "opacity",    "rotation"};

typedef struct {
  int set[H_COUNT];
  int32_t e[H_COUNT];  // enum choices
  float f[H_COUNT];    // numeric choices
} high;

static int parse_high(high* h, int which, tok v) {
  static const char* const* const enums[H_COUNT] = {E_PRESET, E_DENSITY, 0, 0,
                                                    E_TEXT,   E_WEIGHT,  0, E_ROTATION};
  if (enums[which]) {
    const int i = find_enum(v, enums[which]);
    if (i < 0) {
      return 0;
    }
    h->e[which] = i;
  } else {
    static const float lo[H_COUNT] = {0, 0, 0.12f, 0.6f, 0, 0, 20, 0};
    static const float hi[H_COUNT] = {0, 0, 0.50f, 1.6f, 0, 0, 100, 0};
    float f;
    if (!parse_float(v, &f) || f < lo[which] || f > hi[which]) {
      return 0;
    }
    h->f[which] = f;
  }
  h->set[which] = 1;
  return 1;
}

static void resolve_high(gtavi_menu_theme* t, const high* h) {
  if (h->set[H_PRESET]) {
    const preset* p = &PRESETS[h->e[H_PRESET]];
    uint8_t* pal = (uint8_t*)t + OFF(bg);
    for (int i = 0; i < 48; ++i) {
      pal[i] = p->palette[i / 4][i % 4];
    }
    t->sel_style = p->sel_style;
    if (h->e[H_PRESET] == 5) {  // high contrast also draws heavier strokes
      t->body.weight = t->small.weight = 0.16f;
      t->head.weight = 0.19f;
    }
  }
  if (h->set[H_DENSITY]) {
    const float* d = DENSITY[h->e[H_DENSITY]];
    t->row_h = d[0];
    t->head_h = d[1];
    t->pad = d[2];
    t->body.cap = d[3];
    t->head.cap = d[4];
    t->small.cap = d[5];
  }
  if (h->set[H_WIDTH]) {
    t->width = h->f[H_WIDTH];
  }
  if (h->set[H_SCALE]) {  // overall size: every length scales together (density is separate)
    const float k = h->f[H_SCALE];
    t->scale100 = (int32_t)(t->scale100 * k + 0.5f);
    float* g[] = {&t->width, &t->head_h,   &t->row_h,    &t->pad,
                  &t->line,  &t->body.cap, &t->head.cap, &t->small.cap};
    for (unsigned i = 0; i < sizeof(g) / sizeof(g[0]); ++i) {
      *g[i] *= k;
    }
  }
  if (h->set[H_TEXT]) {
    const float k = TEXT_SCALE[h->e[H_TEXT]];
    t->body.cap *= k;
    t->head.cap *= k;
    t->small.cap *= k;
  }
  if (h->set[H_WEIGHT]) {
    t->body.weight = t->small.weight = WEIGHT[h->e[H_WEIGHT]];
    t->head.weight = WEIGHT[h->e[H_WEIGHT]] + 0.03f;
  }
  if (h->set[H_OPACITY]) {  // panel surface and header band
    const uint8_t a = (uint8_t)(h->f[H_OPACITY] * 2.55f + 0.5f);
    t->bg[3] = a;
    if (t->header[3]) {
      t->header[3] = a;
    }
  }
  if (h->set[H_ROTATION]) {
    t->body.rot_mode = t->head.rot_mode = t->small.rot_mode = h->e[H_ROTATION];
  }
}

// Keep the menu usable whatever the file says: fit the panel on screen, keep text readable and
// keep the three text styles consistent with the theme's aspect.
static void sanitize(gtavi_menu_theme* t) {
  gtavi_text_style* st[3] = {&t->body, &t->head, &t->small};
  for (int i = 0; i < 3; ++i) {
    st[i]->aspect = t->aspect;
    st[i]->upper = (i == 1);
    if ((uint32_t)st[i]->rot_mode > 2u) {
      st[i]->rot_mode = 0;
    }
  }
  if (t->width > 1.0f - 2.0f * t->margin_x) {
    t->width = 1.0f - 2.0f * t->margin_x;
  }
  uint8_t* readable[] = {t->text, t->text_sel, t->text_dim};
  for (int i = 0; i < 3; ++i) {
    if (readable[i][3] < 96) {
      readable[i][3] = 96;
    }
  }
}

static int high_index(tok k) {
  for (int i = 0; i < H_COUNT; ++i) {
    if (eq(k, HIGH[i])) {
      return i;
    }
  }
  return -1;
}

static const key* raw_key(tok k) {
  for (size_t i = 0; i < sizeof(KEYS) / sizeof(KEYS[0]); ++i) {
    if (eq(k, KEYS[i].name)) {
      return &KEYS[i];
    }
  }
  return 0;
}

#if !defined(GTAVI_WORKER_BLOB) && __STDC_HOSTED__
#define TI_VOCABULARY 1
#else
#define TI_VOCABULARY 0
#endif
#if TI_VOCABULARY
// ---------------------------------------------------------------------------------------------
// prefs.ini's names (menu_prefs_words.h), read as the keys and words this file has always
// had, so a line moves between the two files either way. The loader and the preview read this
// file; the worker's copy (freestanding: the blob, or its units built apart) only parses what the
// appearance page builds from the older keys, so it leaves the vocabulary out.

#include "generated/menu_prefs_words.h"

#include <stdio.h>

#define VOCAB_N(a) (sizeof(a) / sizeof((a)[0]))

static tok cstr(const char* s) {
  size_t n = 0;
  while (s[n]) {
    ++n;
  }
  tok t = {s, n};
  return t;
}

// "-1234" as thousandths, "1.10" as hundredths: n / 10^places, written into buf (24 bytes).
static tok fixed(char* buf, int32_t n, int places) {
  const int32_t div = places == 3 ? 1000 : 100;
  const uint32_t u = n < 0 ? 0u - (uint32_t)n : (uint32_t)n;
  const int k = snprintf(buf, 24, "%s%u.%0*u", n < 0 ? "-" : "", (unsigned)(u / (uint32_t)div),
                         places, (unsigned)(u % (uint32_t)div));
  tok t = {buf, k > 0 ? (size_t)k : 0};
  return t;
}

typedef struct {
  tok k, v;
  char buf[24];
  int colour;  // a custom colour: the colour only, the palette's alpha kept, as Custom Colors sets
               // it
  int plum;    // surface_color: the colour is also the content surface, as Custom Colors makes it
} renamed;

// The key and value this file reads for `k = v` when k is a name or alias of prefs.ini's, and
// the word of that setting under its alias here. Anything else is left as it is.
static void rename_prefs(tok k, tok v, renamed* r) {
  r->k = k;
  r->v = v;
  r->colour = 0;
  r->plum = 0;
  int at = -1, own = 0;
  for (size_t i = 0; i < VOCAB_N(k_prefs_keys) && at < 0; ++i) {
    if (eq(k, k_prefs_keys[i].key)) {
      at = (int)i;
      own = 1;
    }
  }
  for (size_t i = 0; i < VOCAB_N(k_prefs_key_aliases) && at < 0; ++i) {
    at = eq(k, k_prefs_key_aliases[i].name) ? k_prefs_key_aliases[i].key : -1;
  }
  if (at < 0) {
    return;
  }
  const gtavi_prefs_key* key = &k_prefs_keys[at];
  const gtavi_prefs_key_alias* alias = 0;
  for (size_t i = 0; i < VOCAB_N(k_prefs_key_aliases) && !alias; ++i) {
    alias = k_prefs_key_aliases[i].key == at ? &k_prefs_key_aliases[i] : 0;
  }
  if (own && alias) {
    r->k = cstr(alias->name);
  }
  int32_t value = -1;
  for (int i = 0; i < key->words_n && value < 0; ++i) {
    value = eq(v, key->words[i].word) ? key->words[i].value : -1;
  }
  if (key->kind == GTAVI_PREFS_KEY_ONOFF && value < 0) {
    static const char* const on[] = {"yes", "true", "1"};
    static const char* const off[] = {"no", "false", "0"};
    for (int i = 0; i < 3 && value < 0; ++i) {
      value = eq(v, on[i]) ? 1 : eq(v, off[i]) ? 0 : -1;
    }
    if (value >= 0) {
      r->v = cstr(key->words[value].word);
    }
  }
  for (size_t i = 0; i < VOCAB_N(k_prefs_word_aliases) && value >= 0; ++i) {
    if (k_prefs_word_aliases[i].key == at && k_prefs_word_aliases[i].value == value) {
      r->v = cstr(k_prefs_word_aliases[i].word);
    }
  }
  if (!own) {
    return;
  }
  int32_t n;
  if (key->kind == GTAVI_PREFS_KEY_ACCENT && value >= 1) {
    static const uint8_t rgb[][3] = {
#define TI_ACCENT(name, red, green, blue) {red, green, blue},
        GTAVI_ACCENTS(TI_ACCENT)
#undef TI_ACCENT
    };
    if ((size_t)value <= VOCAB_N(rgb)) {
      snprintf(r->buf, sizeof(r->buf), "#%02x%02x%02x", rgb[value - 1][0], rgb[value - 1][1],
               rgb[value - 1][2]);
      r->v.p = r->buf;
      r->v.n = 7;
    }
  } else if (alias && alias->times == 100) {
    const int ok = parse_int(v, &n) && n >= key->lo && n <= key->hi;
    r->v = ok ? fixed(r->buf, n, 2) : cstr("");  // menu_size = 110 is scale = 1.10
  } else if (key->kind == GTAVI_PREFS_KEY_RANGE && !alias) {
    // Move Menu: thousandths of the screen from the built-in position, as the menu moves it.
    const int x = eq(k, "move_menu_horizontal");
    if (x || eq(k, "move_menu_vertical")) {
      gtavi_menu_theme d;
      gtavi_menu_theme_defaults(&d);
      const float base = x ? d.offset_x : d.offset_y;
      r->k = cstr(x ? "offset_x" : "offset_y");
      const int ok = parse_int(v, &n) && n >= key->lo && n <= key->hi;
      r->v = ok ? fixed(r->buf, (int32_t)(base * 1000.0f + (base < 0 ? -0.5f : 0.5f)) + n, 3)
                : cstr("");  // never read as an absolute offset
    }
  }
  if (key->kind == GTAVI_PREFS_KEY_RGB) {
    // The fields of Custom Colors, by their bit in the mask (the appearance page's order).
    static const char* const field[] = {"header", "bg", "sel_fill", "sel_line", "text", "text_dim"};
    if (key->extra < VOCAB_N(field)) {
      r->k = cstr(field[key->extra]);
      r->v = v.n == 7 && v.p[0] == '#' ? v : cstr("");  // #rrggbb, as prefs.ini reads it
      r->colour = 1;
      r->plum = key->extra == 1;
    }
  }
}
#endif

static void reject(gtavi_theme_ini_report* rep, int line, tok k) {
  rep->rejected++;
  if (!rep->first_bad_line || line < rep->first_bad_line) {  // two passes: keep the earliest
    rep->first_bad_line = line;
    size_t n = k.n < sizeof(rep->first_bad_key) - 1 ? k.n : sizeof(rep->first_bad_key) - 1;
    for (size_t i = 0; i < n; ++i) {
      rep->first_bad_key[i] = k.p[i];
    }
    rep->first_bad_key[n] = '\0';
  }
}

// Visit each `key = value` line. pass 0 handles the high-level keys, pass 1 the raw keys (and
// reports every bad line once).
static void scan(gtavi_menu_theme* t, high* h, const char* text, size_t len, int pass,
                 gtavi_theme_ini_report* rep) {
  int line = 0;
  size_t i = 0;
  while (i < len) {
    size_t j = i;
    while (j < len && text[j] != '\n') {
      ++j;
    }
    ++line;
    tok l = trim(text + i, j - i);
    i = j + 1;
    // `#` comments out a whole line (it also starts #rrggbb colors, so it is not an inline
    // comment); `;` starts a comment anywhere. Blank, comment and [section] lines are skipped.
    if (l.n && l.p[0] == '#') {
      l.n = 0;
    }
    for (size_t c = 0; c < l.n; ++c) {
      if (l.p[c] == ';') {
        l = trim(l.p, c);
        break;
      }
    }
    if (!l.n || (l.p[0] == '[' && l.p[l.n - 1] == ']')) {
      continue;
    }
    size_t e = 0;
    while (e < l.n && l.p[e] != '=') {
      ++e;
    }
    const tok given = trim(l.p, e);
    tok k = given;
    tok v = trim(l.p + e + 1, e < l.n ? l.n - e - 1 : 0);
#if TI_VOCABULARY
    renamed r;
    rename_prefs(k, v, &r);
    k = r.k;
    v = r.v;
#endif
    const int hi = (e < l.n && k.n) ? high_index(k) : -1;
    const key* rk = (e < l.n && k.n && hi < 0) ? raw_key(k) : 0;
    int ok;
    if (pass == 0) {
      if (hi < 0) {
        continue;
      }
      ok = parse_high(h, hi, v);
    } else {
      if (hi >= 0) {
        continue;  // handled (and reported) in pass 0
      }
#if TI_VOCABULARY
      const uint8_t alpha = rk && r.colour ? ((uint8_t*)t + rk->off)[3] : 0;
#endif
      ok = rk && apply_raw(t, rk, v);
#if TI_VOCABULARY
      if (ok && r.colour) {
        ((uint8_t*)t + rk->off)[3] = alpha;
      }
      if (ok && r.plum) {
        t->surface_tone = 0;
      }
#endif
    }
    if (ok) {
      rep->applied++;
    } else {
      reject(rep, line, (e < l.n && given.n) ? given : l);
    }
  }
}

int gtavi_menu_theme_ini_apply(gtavi_menu_theme* t, const char* text, size_t len,
                               gtavi_theme_ini_report* rep) {
  gtavi_theme_ini_report local;
  if (!rep) {
    rep = &local;
  }
  rep->applied = 0;
  rep->rejected = 0;
  rep->first_bad_line = 0;
  rep->first_bad_key[0] = '\0';
  if (!t || !text) {
    return 0;
  }
  high h;
  for (int i = 0; i < H_COUNT; ++i) {
    h.set[i] = 0;
    h.e[i] = 0;
    h.f[i] = 0.0f;
  }
  scan(t, &h, text, len, 0, rep);
  resolve_high(t, &h);
  scan(t, &h, text, len, 1, rep);
  sanitize(t);
  return rep->applied;
}
