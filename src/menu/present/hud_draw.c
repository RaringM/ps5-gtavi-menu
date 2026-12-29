// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) RaringM
// The drawing primitives: Graphics calls, filled shapes, htmlText and text fields.

#include "hud_internal.h"

_Static_assert(GTAVI_HUD_FIT_ROWS_MAX == GTAVI_SCENE_ROWS, "the fit and the scene disagree");
// Square root for 0 < v <= 1 without libm (freestanding blob): three Newton steps from (1 + v) / 2
// are within 0.1 % over the shrink range (v >= 0.5).
GTAVI_SHARED float sqrtf_approx(float v) {
  float x = 0.5f * (1.0f + v);
  for (int i = 0; i < 3; ++i) {
    x = 0.5f * (x + v / x);
  }
  return x;
}

GTAVI_SHARED uint32_t rgb(const uint8_t c[4]) {
  return ((uint32_t)c[0] << 16) | ((uint32_t)c[1] << 8) | c[2];
}
GTAVI_SHARED double alpha(const uint8_t c[4]) {
  return c[3] / 255.0;
}
GTAVI_SHARED float clampf(float v, float lo, float hi) {
  v = v > hi ? hi : v;
  return v < lo ? lo : v;
}

// ---------------------------------------------------------------- engine helpers

// Graphics call with up to six numeric arguments.
static void gcall(gtavi_hud_presenter* p, const gtavi_sf_value* gfx, const char* m, int n,
                  double a0, double a1, double a2, double a3, double a4, double a5) {
  gtavi_sf_value args[6];
  const double v[6] = {a0, a1, a2, a3, a4, a5};
  for (int i = 0; i < n; ++i) {
    gtavi_sf_number(&args[i], v[i]);
  }
  gtavi_sf_invoke(&p->sf, gfx, m, args, n);
}
// The graphics wrappers stay out of line (about 190 call sites): inlined, each site repeats the
// engine call's argument packing, which cost 3.7 KB of blob code when measured.
__attribute__((noinline)) GTAVI_SHARED void g_fill(gtavi_hud_presenter* p, const gtavi_sf_value* g,
                                                   uint32_t c, double a) {
  gcall(p, g, "beginFill", 2, c, a, 0, 0, 0, 0);
}
__attribute__((noinline)) GTAVI_SHARED void g_end(gtavi_hud_presenter* p, const gtavi_sf_value* g) {
  gcall(p, g, "endFill", 0, 0, 0, 0, 0, 0, 0);
}
__attribute__((noinline)) GTAVI_SHARED void g_rect(gtavi_hud_presenter* p, const gtavi_sf_value* g,
                                                   float x, float y, float w, float h) {
  gcall(p, g, "drawRect", 4, x, y, w, h, 0, 0);
}
// Rounded rectangle with corner radius r (AS3 takes the corner ellipse diameter).
__attribute__((noinline)) GTAVI_SHARED void g_rrect(gtavi_hud_presenter* p, const gtavi_sf_value* g,
                                                    float x, float y, float w, float h, float r) {
  gcall(p, g, "drawRoundRect", 6, x, y, w, h, 2 * r, 2 * r);
}
__attribute__((noinline)) GTAVI_SHARED void g_circle(gtavi_hud_presenter* p,
                                                     const gtavi_sf_value* g, float x, float y,
                                                     float r) {
  gcall(p, g, "drawCircle", 3, x, y, r, 0, 0, 0);
}
__attribute__((noinline)) GTAVI_SHARED void g_line(gtavi_hud_presenter* p, const gtavi_sf_value* g,
                                                   float t, uint32_t c, double a) {
  gcall(p, g, "lineStyle", 3, t, c, a, 0, 0, 0);
}
__attribute__((noinline)) GTAVI_SHARED void g_noline(gtavi_hud_presenter* p,
                                                     const gtavi_sf_value* g) {
  gcall(p, g, "lineStyle", 0, 0, 0, 0, 0, 0, 0);
}
__attribute__((noinline)) GTAVI_SHARED void g_move(gtavi_hud_presenter* p, const gtavi_sf_value* g,
                                                   float x, float y) {
  gcall(p, g, "moveTo", 2, x, y, 0, 0, 0, 0);
}
__attribute__((noinline)) GTAVI_SHARED void g_to(gtavi_hud_presenter* p, const gtavi_sf_value* g,
                                                 float x, float y) {
  gcall(p, g, "lineTo", 2, x, y, 0, 0, 0, 0);
}
__attribute__((noinline)) GTAVI_SHARED void g_clear(gtavi_hud_presenter* p,
                                                    const gtavi_sf_value* g) {
  gcall(p, g, "clear", 0, 0, 0, 0, 0, 0, 0);
}
GTAVI_SHARED void filled_rect(gtavi_hud_presenter* p, const gtavi_sf_value* g, const uint8_t c[4],
                              float x, float y, float w, float h) {
  g_fill(p, g, rgb(c), alpha(c));
  g_rect(p, g, x, y, w, h);
  g_end(p, g);
}
GTAVI_SHARED void filled_rrect(gtavi_hud_presenter* p, const gtavi_sf_value* g, const uint8_t c[4],
                               double a, float x, float y, float w, float h, float r) {
  g_fill(p, g, rgb(c), a);
  g_rrect(p, g, x, y, w, h, r);
  g_end(p, g);
}

// ---------------------------------------------------------------- htmlText

__attribute__((noinline)) GTAVI_SHARED void h_put(html_out* o, const char* s) {
  while (s && *s && o->n < o->cap - 1) {
    o->b[o->n++] = *s++;
  }
  o->b[o->n] = 0;
}
GTAVI_SHARED void h_hex(html_out* o, uint32_t c) {
  static const char hx[] = "0123456789ABCDEF";
  char t[8] = {'#', 0, 0, 0, 0, 0, 0, 0};
  for (int i = 0; i < 6; ++i) {
    t[1 + i] = hx[(c >> (20 - 4 * i)) & 15u];
  }
  h_put(o, t);
}
GTAVI_SHARED void h_num(html_out* o, int v) {
  char t[12];
  int i = 0;
  if (v < 0) {
    v = 0;
  }
  do {
    t[i++] = (char)('0' + v % 10);
    v /= 10;
  } while (v && i < 11);
  char r[12];
  for (int k = 0; k < i; ++k) {
    r[k] = t[i - 1 - k];
  }
  r[i] = 0;
  h_put(o, r);
}
// The presenter's own words (Cancel, UNAVAILABLE, ...) in the menu's language: a small ring of
// buffers, so a few can be live in one call (the presenter runs on one thread).
GTAVI_SHARED const char* tr(const char* en) {
  static char ring[4][48];
  static uint32_t next;
  char* b = ring[next++ & 3u];
  gtavi_tr_copy(b, (int)sizeof(ring[0]), en);
  return b;
}

// Escaped text (optionally uppercased: ASCII and the Latin-1 letters an accent needs). `*word*`
// turns bold-face runs on/off when `bold`.
GTAVI_SHARED void h_text(html_out* o, const char* s, int upper, const char* bold_face) {
  int in_bold = 0;
  for (; s && *s; ++s) {
    char c = *s;
    if (bold_face && c == '*') {
      h_put(o, in_bold ? "</font>" : "<font face=\"");
      if (!in_bold) {
        h_put(o, bold_face);
        h_put(o, "\">");
      }
      in_bold = !in_bold;
      continue;
    }
    if (upper && c >= 'a' && c <= 'z') {
      c = (char)(c - 32);
    } else if (upper && (uint8_t)c == 0xc3u && (uint8_t)s[1] >= 0xa0u && (uint8_t)s[1] <= 0xbeu &&
               (uint8_t)s[1] != 0xb7u) {  // à..þ (not ÷): the capital is 0x20 lower
      const char t[3] = {c, (char)((uint8_t)s[1] - 0x20u), 0};
      h_put(o, t);
      ++s;
      continue;
    }
    if (c == '&') {
      h_put(o, "&amp;");
    } else if (c == '<') {
      h_put(o, "&lt;");
    } else if (c == '>') {
      h_put(o, "&gt;");
    } else if (c == '"') {
      h_put(o, "&quot;");
    } else {
      const char t[2] = {c, 0};
      h_put(o, t);
    }
  }
  if (in_bold) {
    h_put(o, "</font>");
  }
}
GTAVI_SHARED void h_open(html_out* o, const char* align, const char* face, float size,
                         const uint8_t c[4]) {
  h_put(o, "<p align=\"");
  h_put(o, align);
  h_put(o, "\"><font face=\"");
  h_put(o, face);
  h_put(o, "\" size=\"");
  h_num(o, (int)(size + 0.5f));
  h_put(o, "\" color=\"");
  h_hex(o, rgb(c));
  h_put(o, "\">");
}
GTAVI_SHARED void h_close(html_out* o) {
  h_put(o, "</font></p>");
}

// Set a TextField's content and frame.
GTAVI_SHARED void tf_set(gtavi_hud_presenter* p, const gtavi_sf_value* tf, const char* html,
                         float x, float y, float w, float h) {
  gtavi_sf_set_string(&p->sf, tf, "htmlText", html);
  gtavi_sf_set_number(&p->sf, tf, "x", x);
  gtavi_sf_set_number(&p->sf, tf, "y", y);
  gtavi_sf_set_number(&p->sf, tf, "width", w);
  gtavi_sf_set_number(&p->sf, tf, "height", h);
}

// One styled line into a TextField.
GTAVI_SHARED void tf_line(gtavi_hud_presenter* p, const gtavi_sf_value* tf, const char* text,
                          int upper, const char* align, const char* face, float size,
                          const uint8_t c[4], float x, float y, float w, float h) {
  html_out o = {p->html, (int)sizeof(p->html), 0};
  h_open(&o, align, face, size, c);
  h_text(&o, text, upper, 0);
  h_close(&o);
  tf_set(p, tf, p->html, x, y, w, h);
}
