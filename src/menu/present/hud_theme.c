// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) RaringM
// Computes the colours and the row count that follow from the player's theme (hud_theme.h).

#include "hud_theme.h"

static void set4(uint8_t d[4], uint8_t r, uint8_t g, uint8_t b, uint8_t a) {
  d[0] = r;
  d[1] = g;
  d[2] = b;
  d[3] = a;
}
static void copy4(uint8_t d[4], const uint8_t s[4]) {
  set4(d, s[0], s[1], s[2], s[3]);
}

// sRGB -> linear, x in 0..1 (cubic fit of the exact piecewise curve).
static float lin(float v) {
  const float x = v / 255.0f;
  return x * (x * (x * 0.305306011f + 0.682171111f) + 0.012522878f);
}

int32_t gtavi_hud_luminance(const uint8_t c[4]) {
  const float y = 0.2126f * lin(c[0]) + 0.7152f * lin(c[1]) + 0.0722f * lin(c[2]);
  return (int32_t)(y * 10000.0f + 0.5f);
}

int32_t gtavi_hud_contrast(const uint8_t a[4], const uint8_t b[4]) {
  const float la = gtavi_hud_luminance(a) / 10000.0f;
  const float lb = gtavi_hud_luminance(b) / 10000.0f;
  const float hi = la > lb ? la : lb;
  const float lo = la > lb ? lb : la;
  return (int32_t)((hi + 0.05f) / (lo + 0.05f) * 100.0f + 0.5f);
}

void gtavi_hud_over(const uint8_t fg[4], const uint8_t bg[4], uint8_t out[4]) {
  const uint32_t a = fg[3];
  for (int i = 0; i < 3; ++i) {
    out[i] = (uint8_t)((fg[i] * a + bg[i] * (255u - a) + 127u) / 255u);
  }
  out[3] = 255;
}

static void mix(const uint8_t a[4], const uint8_t b[4], uint32_t t256, uint8_t out[4]) {
  for (int i = 0; i < 4; ++i) {
    out[i] = (uint8_t)((a[i] * (256u - t256) + b[i] * t256 + 128u) >> 8);
  }
}

// Keep the fractions through all three layers. When the surface and the fill are each rounded, a
// translucent bar can seem to reach 3:1 when it falls just short.
static float hud_blend(float under, const uint8_t layer[4], int channel) {
  return under + (layer[channel] - under) * (layer[3] / 255.0f);
}

static int bar_contrasts(const uint8_t bar[4], const float fill[3], float background) {
  const float y = 0.2126f * lin(hud_blend(fill[0], bar, 0)) +
                  0.7152f * lin(hud_blend(fill[1], bar, 1)) +
                  0.0722f * lin(hud_blend(fill[2], bar, 2));
  const float hi = y > background ? y : background;
  const float lo = y > background ? background : y;
  // Reserve the cubic approximation's error on both sides.
  return hi + 0.05f - 0.0018f >= 3.0f * (lo + 0.05f + 0.0018f);
}

static void readable_at(const uint8_t fg[4], const uint8_t bg[4], int32_t least, uint8_t out[4]) {
  static const uint8_t white[4] = {255, 255, 255, 255};
  static const uint8_t black[4] = {0, 0, 0, 255};
  const uint8_t* toward = gtavi_hud_luminance(bg) < 1800 ? white : black;
  const uint8_t a = fg[3];
  uint8_t from[4];
  copy4(from, fg);
  from[3] = 255;
  copy4(out, from);
  for (uint32_t step = 1; step <= 8 && gtavi_hud_contrast(out, bg) < least; ++step) {
    mix(from, toward, step * 32u, out);
  }
  if (gtavi_hud_contrast(out, bg) < gtavi_hud_contrast(from, bg)) {
    copy4(out, from);  // on a middle grey neither end may read better than what was given
  }
  out[3] = a;
}

void gtavi_hud_readable(const uint8_t fg[4], const uint8_t bg[4], uint8_t out[4]) {
  readable_at(fg, bg, GTAVI_HUD_READABLE, out);
}

// `dim` as it looks on `bg`, moved toward `bg` by up to a third as long as it keeps 3:1, also on
// `lit`, the same place with white behind a see-through panel. When a theme's dim text is already
// below 3:1, it is lifted to that instead.
static void quieter(const uint8_t dim[4], const uint8_t bg[4], const uint8_t lit[4],
                    uint8_t out[4]) {
  uint8_t from[4], to[4];
  gtavi_hud_over(dim, bg, from);
  readable_at(from, bg, GTAVI_HUD_READABLE_HINT, out);
  for (uint32_t t256 = 16; t256 <= 80; t256 += 16) {
    mix(from, bg, t256, to);
    if (gtavi_hud_contrast(to, bg) < GTAVI_HUD_READABLE_HINT ||
        gtavi_hud_contrast(to, lit) < GTAVI_HUD_READABLE_HINT) {
      return;
    }
    copy4(out, to);
  }
}

void gtavi_hud_theme_derive(const gtavi_menu_theme* t, gtavi_hud_tokens* o) {
  static const uint8_t black[4] = {0, 0, 0, 255};
  static const uint8_t white[4] = {255, 255, 255, 255};

  copy4(o->keyline, t->accent);
  copy4(o->glow, t->accent);

  // Content surface: the palette's bg, or (neutral) pulled 55% toward its own grey and slightly
  // darker, so the header, the selection and the accent keep the plum and the list reads calmer.
  copy4(o->surface, t->bg);
  if (t->surface_tone == 1) {
    const uint32_t grey = (t->bg[0] * 54u + t->bg[1] * 183u + t->bg[2] * 19u) >> 8;
    for (int i = 0; i < 3; ++i) {
      const uint32_t v = (t->bg[i] * 115u + grey * 141u) >> 8;  // 45% colour, 55% grey
      o->surface[i] = (uint8_t)(v * 15u / 16u);
    }
  }
  // Sunken zone (description and footer): darker than the surface, a little denser.
  for (int i = 0; i < 3; ++i) {
    o->sunken[i] = (uint8_t)(o->surface[i] * 8u / 10u);
  }
  o->sunken[3] = (uint8_t)(t->bg[3] > 240 ? 255 : t->bg[3] + 15);

  gtavi_hud_over(o->surface, black, o->under);  // the world behind is unknown: assume dark
  gtavi_hud_over(t->sel_fill, o->under, o->under_sel);
  gtavi_hud_over(o->sunken, o->under, o->under_desc);
  gtavi_hud_over(t->header, o->under, o->under_head);
  gtavi_hud_readable(t->accent, o->under_head, o->title);
  uint8_t lit[4];
  gtavi_hud_over(o->surface, white, lit);
  gtavi_hud_over(o->sunken, lit, lit);
  gtavi_hud_over(t->text, o->under_desc, o->hint_lead);  // the glyphs are drawn with the alpha
  gtavi_hud_readable(o->hint_lead, o->under_desc, o->hint_lead);
  quieter(t->text_dim, o->under_desc, lit, o->hint_quiet);

  // Unavailable labels: halfway between the dim value text and the theme's "off" text.
  mix(t->text_off, t->text_dim, 128u, o->text_unavail);
  // High Contrast inverts the row to white. The lock uses the same ink at 90% opacity.
  const int inverted = o->under_sel[0] == 255 && o->under_sel[1] == 255 && o->under_sel[2] == 255;
  copy4(o->text_unavail_sel,
        inverted && gtavi_hud_contrast(o->text_unavail, white) < GTAVI_HUD_READABLE
            ? black
            : o->text_unavail);

  // Prefer the accent, then the selection line if it is already legible.
  static const uint8_t ink[4] = {0x2a, 0x16, 0x28, 255};
  static const uint8_t light[4] = {0xf8, 0xef, 0xf6, 255};
  float fill[3];
  for (int i = 0; i < 3; ++i) {
    fill[i] = hud_blend(hud_blend(0, o->surface, i), t->sel_fill, i);
  }
  const float y = 0.2126f * lin(fill[0]) + 0.7152f * lin(fill[1]) + 0.0722f * lin(fill[2]);
  if (bar_contrasts(t->accent, fill, y)) {
    copy4(o->sel_bar, t->accent);
  } else if (t->sel_line[3] == 255 && bar_contrasts(t->sel_line, fill, y)) {
    copy4(o->sel_bar, t->sel_line);
  } else {
    copy4(o->sel_bar, y < 0.18f ? light : ink);
  }

  // Semantic tones (fixed hues tuned for the dark surfaces; the default tone is the accent).
  copy4(o->tone[GTAVI_TONE_DEFAULT], t->accent);
  set4(o->tone[GTAVI_TONE_HEALTH], 0xf2, 0x8f, 0xb1, 255);
  set4(o->tone[GTAVI_TONE_STAMINA], 0x5f, 0xd6, 0xcb, 255);
  set4(o->tone[GTAVI_TONE_FOCUS], 0xb3, 0x96, 0xf2, 255);
  set4(o->tone[GTAVI_TONE_ARMOR], 0x86, 0xa8, 0xe8, 255);
  set4(o->tone[GTAVI_TONE_GOOD], 0x8e, 0xd6, 0x8f, 255);
  set4(o->tone[GTAVI_TONE_WARN], 0xf3, 0xc0, 0x7e, 255);
  set4(o->tone[GTAVI_TONE_DANGER], 0xf0, 0x8a, 0x9c, 255);

  copy4(o->scroll_track, t->control);
  o->scroll_track[3] = (uint8_t)(t->control[3] / 6u);
  copy4(o->scroll_thumb, t->text_dim);
  o->scroll_thumb[3] = (uint8_t)(t->text_dim[3] * 7u / 10u);

  set4(o->warn, 0xf3, 0xc0, 0x7e, 255);
  set4(o->danger, 0xf0, 0x8a, 0x9c, 255);
}

const char* gtavi_hud_accent(int i, uint8_t out[4]) {
  static const struct {
    const char* name;
    uint8_t rgb[3];
  } k[GTAVI_HUD_ACCENTS] = {
#define HT_ACCENT(name, r, g, b) {name, {r, g, b}},
      GTAVI_ACCENTS(HT_ACCENT)
#undef HT_ACCENT
  };
  if ((unsigned)i >= GTAVI_HUD_ACCENTS) {
    return 0;
  }
  set4(out, k[i].rgb[0], k[i].rgb[1], k[i].rgb[2], 255);
  return k[i].name;
}

static float ht_clamp(float v, float lo, float hi) {
  v = v > hi ? hi : v;
  return v < lo ? lo : v;
}

void gtavi_hud_panel_span(const gtavi_menu_theme* t, float* x0, float* x1) {
  // As compute_geom: at least the default proportion of width to text size (0.21 at a 0.0150 cap)
  // so larger text widens the panel, at most the safe zone.
  float wf = t->width > 0 ? t->width : 0.21f;
  const float wmin = 14.0f * (t->body.cap > 0 ? t->body.cap : 0.0150f);
  wf = wf < wmin ? wmin : wf;
  const float wmax = 1.0f - 2.0f * t->margin_x;
  wf = wf < wmax ? wf : wmax;
  const int an = (uint32_t)t->anchor < 9u ? t->anchor : 2;
  const float mx = t->margin_x;
  const float x = ht_clamp(mx + (float)(an % 3) * 0.5f * (1.0f - 2.0f * mx - wf) + t->offset_x, mx,
                           1.0f - mx - wf);
  *x0 = x;
  *x1 = x + wf;
}

float gtavi_hud_panel_floor(const gtavi_menu_theme* t, float x0, float x1) {
  (void)x1;
  const float my = (t->margin_y > 0.0f && t->margin_y < 0.2f) ? t->margin_y : 0.05f;
  const float floor = 1.0f - my;
  const float aspect = t->aspect > 0.5f ? t->aspect : 16.0f / 9.0f;
  const float map_x1 = GTAVI_HUD_GAME_MARGIN + GTAVI_HUD_MINIMAP_W_RP / (1080.0f * aspect);
  const float map_y0 = 1.0f - GTAVI_HUD_GAME_MARGIN - GTAVI_HUD_MINIMAP_TOP_RP / 1080.0f;
  if (x0 < map_x1) {
    const float clear = map_y0 - GTAVI_HUD_RP_KEEP_GAP / 1080.0f;
    return clear < floor ? clear : floor;
  }
  return floor;
}

// Row height and the per-scale factor, as compute_geom (fractions of the stage height).
static float ht_row(const gtavi_menu_theme* t, float* k, float* ts) {
  const float scale = t->scale100 > 0 ? t->scale100 / 100.0f : 1.0f;
  *k = scale / 1080.0f;  // reference pixels -> fraction of the screen height
  const float cap_ratio = t->body.cap > 0 ? t->body.cap / 0.0150f : 1.0f;
  *ts = cap_ratio / scale;
  float row = t->row_h > 0 ? t->row_h : 0.034f;
  const float row_min = GTAVI_HUD_RP_ROW_MIN / 1080.0f * cap_ratio;
  return row < row_min ? row_min : row;
}

float gtavi_hud_reference_h(const gtavi_menu_theme* t, int32_t rows) {
  float k, ts;
  const float row = ht_row(t, &k, &ts);
  const float head_x = ts > 1.0f ? GTAVI_HUD_HEAD_GROW * (ts - 1.0f) : 0.0f;  // as compute_geom
  return (GTAVI_HUD_RP_HEAD + head_x + 2.0f * GTAVI_HUD_RP_LIST_PAD + GTAVI_HUD_RP_DESC_PAD +
          GTAVI_HUD_DESC_LINES_MAX * GTAVI_HUD_RP_DESC_LINE * ts + GTAVI_HUD_RP_CONFIRM +
          (t->hints ? GTAVI_HUD_RP_FOOT : 0.0f)) *
             k +
         rows * row;
}

int32_t gtavi_hud_fit_rows_why(const gtavi_menu_theme* t, int* why) {
  float k, ts;
  const float row = ht_row(t, &k, &ts);
  const float my = (t->margin_y > 0.0f && t->margin_y < 0.2f) ? t->margin_y : 0.05f;
  float x0, x1;
  gtavi_hud_panel_span(t, &x0, &x1);
  const float floor = gtavi_hud_panel_floor(t, x0, x1);
  // From the top margin for every position: a tall panel rises from its anchored top (into the
  // offset that clears the money HUD) before it would lose rows (compute_geom's clamp).
  const float top = my;
  const float over = gtavi_hud_reference_h(t, 0);
  const float avail = floor - top - over;
  int32_t n = avail > 0 ? (int32_t)(avail / row) : 0;
  n = n < 3 ? 3 : n;
  if (why) {
    *why = GTAVI_HUD_FIT_ALL;
    if (n < GTAVI_HUD_FIT_ROWS_MAX) {
      const float open = (1.0f - my) - top - over;  // the same panel without the minimap
      *why = open > 0 && (int32_t)(open / row) > n ? GTAVI_HUD_FIT_MINIMAP : GTAVI_HUD_FIT_SCREEN;
    }
  }
  return n;
}

int32_t gtavi_hud_fit_rows(const gtavi_menu_theme* t) {
  return gtavi_hud_fit_rows_why(t, 0);
}
