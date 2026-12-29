// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) RaringM
// Controller glyphs, the icon set, colour chips and the lock.

#include "hud_icons.h"
#include "hud_internal.h"

// A stroked chevron centred on (cx, cy): dir +1 points right, -1 left.
GTAVI_SHARED void chevron(gtavi_hud_presenter* p, const gtavi_sf_value* gx, float cx, float cy,
                          float s, int dir, float t, const uint8_t c[4], double a) {
  g_line(p, gx, t, rgb(c), a);
  g_move(p, gx, cx - dir * s * 0.3f, cy - s * 0.55f);
  g_to(p, gx, cx + dir * s * 0.3f, cy);
  g_to(p, gx, cx - dir * s * 0.3f, cy + s * 0.55f);
  g_noline(p, gx);
}

// Native-style outline controller glyph (ring + symbol) centred on (cx, cy).
GTAVI_SHARED void glyph(gtavi_hud_presenter* p, const gtavi_sf_value* gx, int kind, float cx,
                        float cy, float d, const uint8_t c[4]) {
  const float r = d * 0.5f;
  const float t = d * 0.075f;
  if (kind == GTAVI_GLYPH_DPAD_LR || kind == GTAVI_GLYPH_DPAD_UD || kind == GTAVI_GLYPH_DPAD) {
    // Solid arrowheads pointing out: left/right, up/down, or all four (smaller, to fit the ring).
    const float k4 = kind == GTAVI_GLYPH_DPAD ? 0.8f : 1.0f;
    for (int axis = 0; axis < 2; ++axis) {
      const int horizontal = axis == 0;
      if ((horizontal && kind == GTAVI_GLYPH_DPAD_UD) ||
          (!horizontal && kind == GTAVI_GLYPH_DPAD_LR)) {
        continue;
      }
      for (int dir = -1; dir <= 1; dir += 2) {
        const float tip = dir * r * 0.95f, base = dir * r * 0.25f * k4, half = r * 0.55f * k4;
        g_fill(p, gx, rgb(c), alpha(c));
        if (horizontal) {
          g_move(p, gx, cx + tip, cy);
          g_to(p, gx, cx + base, cy - half);
          g_to(p, gx, cx + base, cy + half);
          g_to(p, gx, cx + tip, cy);
        } else {
          g_move(p, gx, cx, cy + tip);
          g_to(p, gx, cx - half, cy + base);
          g_to(p, gx, cx + half, cy + base);
          g_to(p, gx, cx, cy + tip);
        }
        g_end(p, gx);
      }
    }
    return;
  }
  g_line(p, gx, t, rgb(c), alpha(c));
  g_circle(p, gx, cx, cy, r - t);
  const float s = r * 0.42f;
  if (kind == GTAVI_GLYPH_LSTICK) {  // a stroked "L"
    g_move(p, gx, cx - s * 0.45f, cy - s);
    g_to(p, gx, cx - s * 0.45f, cy + s);
    g_to(p, gx, cx + s * 0.6f, cy + s);
  } else if (kind == GTAVI_GLYPH_RSTICK) {  // a stroked "R": stem, bowl, leg
    g_move(p, gx, cx - s * 0.55f, cy + s);
    g_to(p, gx, cx - s * 0.55f, cy - s);
    g_to(p, gx, cx + s * 0.25f, cy - s);
    g_to(p, gx, cx + s * 0.6f, cy - s * 0.65f);
    g_to(p, gx, cx + s * 0.6f, cy - s * 0.25f);
    g_to(p, gx, cx + s * 0.25f, cy + s * 0.05f);
    g_to(p, gx, cx - s * 0.55f, cy + s * 0.05f);
    g_move(p, gx, cx + s * 0.05f, cy + s * 0.05f);
    g_to(p, gx, cx + s * 0.65f, cy + s);
  } else if (kind == GTAVI_GLYPH_CROSS) {
    g_move(p, gx, cx - s, cy - s);
    g_to(p, gx, cx + s, cy + s);
    g_move(p, gx, cx + s, cy - s);
    g_to(p, gx, cx - s, cy + s);
  } else if (kind == GTAVI_GLYPH_CIRCLE) {
    g_circle(p, gx, cx, cy, s);
  } else if (kind == GTAVI_GLYPH_SQUARE) {
    g_rect(p, gx, cx - s, cy - s, 2 * s, 2 * s);
  } else if (kind == GTAVI_GLYPH_TRIANGLE) {
    g_move(p, gx, cx, cy - s);
    g_to(p, gx, cx + s, cy + s * 0.75f);
    g_to(p, gx, cx - s, cy + s * 0.75f);
    g_to(p, gx, cx, cy - s);
  }
  g_noline(p, gx);
}

// One icon from the set (hud_icons.h), `size` square, centred on (cx, cy), stroked in `c`.
GTAVI_SHARED void draw_icon(gtavi_hud_presenter* p, const gtavi_sf_value* gx, int id, float cx,
                            float cy, float size, const uint8_t c[4], double a) {
  if (id <= 0 || id >= GTAVI_ICON_COUNT || !gtavi_icons[id]) {
    return;
  }
  const float u = size / 24.0f;
  const float x0 = cx - size * 0.5f, y0 = cy - size * 0.5f;
  g_line(p, gx, 1.8f * u, rgb(c), a);
  for (const int8_t* o = gtavi_icons[id]; *o;) {
    const char op = (char)*o++;
    if (op == 'M' || op == 'L') {
      const float x = x0 + o[0] * u, y = y0 + o[1] * u;
      o += 2;
      if (op == 'M') {
        g_move(p, gx, x, y);
      } else {
        g_to(p, gx, x, y);
      }
    } else if (op == 'C') {
      g_circle(p, gx, x0 + o[0] * u, y0 + o[1] * u, o[2] * u);
      o += 3;
    } else if (op == 'D') {
      g_noline(p, gx);
      g_fill(p, gx, rgb(c), a);
      g_circle(p, gx, x0 + o[0] * u, y0 + o[1] * u, o[2] * u);
      g_end(p, gx);
      g_line(p, gx, 1.8f * u, rgb(c), a);
      o += 3;
    } else if (op == 'R') {
      g_rect(p, gx, x0 + o[0] * u, y0 + o[1] * u, o[2] * u, o[3] * u);
      o += 4;
    } else {
      break;  // malformed program: stop rather than misdraw
    }
  }
  g_noline(p, gx);
}

// Whether a row shows its icon under the theme's icon mode (0 categories, 1 all, 2 off).
GTAVI_SHARED int row_icon(const gtavi_scene* s, const gtavi_scene_row* r) {
  const int mode = (uint32_t)s->theme.icon_mode <= 2u ? s->theme.icon_mode : 0;
  return r->icon && r->kind != GTAVI_ITEM_SECTION &&
         (mode == 1 || (mode == 0 && r->kind == GTAVI_ITEM_SUBMENU));
}

// A colour swatch: a small rounded chip with a thin outline, readable on any surface. State (scene
// row chip): 1 = the colour; 2 = being read, an empty outline; 3 = no colour, an empty outline with
// a slash. An unknown colour is never filled, because it could pass for black.
GTAVI_SHARED void chip(gtavi_hud_presenter* p, const gtavi_sf_value* gx, float x, float y, float w,
                       float h, uint32_t rgb_value, int state, const uint8_t outline[4], float k) {
  g_line(p, gx, 1.2f * k, rgb(outline), state >= 2 ? 0.6 : 0.8);
  if (state < 2) {
    g_fill(p, gx, rgb_value, 1.0);
  }
  g_rrect(p, gx, x, y, w, h, 3.0f * k);
  if (state < 2) {
    g_end(p, gx);
  }
  if (state == 3) {
    g_move(p, gx, x + 4.0f * k, y + h - 3.0f * k);
    g_to(p, gx, x + w - 4.0f * k, y + 3.0f * k);
  }
  g_noline(p, gx);
}

// One step of a hue gradient (h 0..359, full saturation and brightness).
GTAVI_SHARED uint32_t hue_rgb(int h) {
  const int sector = (h / 60) % 6, f = (h % 60) * 255 / 60;
  const int q = 255 - f;
  static const int8_t pat[6][3] = {{0, 1, 2}, {3, 0, 2}, {2, 0, 1},
                                   {2, 3, 0}, {1, 2, 0}, {0, 2, 3}};
  int c[3];
  for (int i = 0; i < 3; ++i) {
    const int sel = pat[sector][i];
    c[i] = sel == 0 ? 255 : (sel == 1 ? f : (sel == 2 ? 0 : q));
  }
  return (uint32_t)(c[0] << 16 | c[1] << 8 | c[2]);
}

GTAVI_SHARED uint32_t mix_rgb(uint32_t a, uint32_t b, int t256) {
  uint32_t out = 0;
  for (int sh = 0; sh <= 16; sh += 8) {
    const int ca = (int)(a >> sh & 255), cb = (int)(b >> sh & 255);
    out |= (uint32_t)((ca * (256 - t256) + cb * t256) >> 8) << sh;
  }
  return out;
}

// A small outline padlock centred on (cx, cy), d tall: marks a row that cannot operate now (as
// distinct from a control that is merely off).
GTAVI_SHARED void lock_icon(gtavi_hud_presenter* p, const gtavi_sf_value* gx, float cx, float cy,
                            float d, const uint8_t c[4], double a) {
  const float bw = d * 0.62f, bh = d * 0.46f, t = d * 0.09f;
  const float by = cy - d * 0.5f + d * 0.48f;
  g_fill(p, gx, rgb(c), a);
  g_rrect(p, gx, cx - bw * 0.5f, by, bw, bh, d * 0.08f);
  g_end(p, gx);
  g_line(p, gx, t, rgb(c), a);  // shackle
  const float sw = bw * 0.34f, top = cy - d * 0.46f;
  g_move(p, gx, cx - sw, by);
  g_to(p, gx, cx - sw, top + sw * 0.6f);
  g_to(p, gx, cx - sw * 0.5f, top);
  g_to(p, gx, cx + sw * 0.5f, top);
  g_to(p, gx, cx + sw, top + sw * 0.6f);
  g_to(p, gx, cx + sw, by);
  g_noline(p, gx);
}
