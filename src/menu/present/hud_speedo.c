// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) RaringM
// The speedometer.

#include "hud_internal.h"

// ---------------------------------------------------------------- Speedometer

// An analog dial in the menu's colours: a translucent disc, a 240-degree track, major ticks with
// numbers and finer minor ones, a tapered needle under a hub, and the speed in large digits with
// its unit in the open part below.
//
// It is at the bottom right inside the safe margins, level with the Info Display (above the lowest
// band of the HUD) and to its left when any of its parts is on. Not at the bottom left, because the
// game's minimap is there. It follows Size (k), not Text Size: its text scales with the dial, so it
// always fits. Gauge Size sets the radius.

// sin(degrees) without libm: fold into [-90, 90] and a Taylor series to x^9 (error < 4e-6).
static float sp_sin(float d) {
  while (d > 180.0f) {
    d -= 360.0f;
  }
  while (d < -180.0f) {
    d += 360.0f;
  }
  d = d > 90.0f ? 180.0f - d : (d < -90.0f ? -180.0f - d : d);
  const float x = d * 0.017453293f;
  const float x2 = x * x;
  return x * (1.0f - x2 / 6.0f * (1.0f - x2 / 20.0f * (1.0f - x2 / 42.0f * (1.0f - x2 / 72.0f))));
}
// The point at radius r and angle a (degrees clockwise from the top) around the dial centre.
static void sp_pt(const gtavi_hud_presenter* p, float r, float a, float* x, float* y) {
  *x = p->sp_cx + r * sp_sin(a);
  *y = p->sp_cy - r * sp_sin(a + 90.0f);
}
static float sp_angle(float v, int32_t max) {
  v = clampf(v, 0.0f, (float)max);
  return -0.5f * GTAVI_HUD_SP_SWEEP + GTAVI_HUD_SP_SWEEP * v / (float)max;
}

// Where the dial goes for this scene (stage px): centre and radius.
GTAVI_SHARED void sp_place(const gtavi_hud_presenter* p, const gtavi_scene* s, float k, float* cx,
                           float* cy, float* r) {
  const gtavi_menu_theme* t = &s->theme;
  const float mx = t->margin_x * p->stage_w, my = t->margin_y * p->stage_h;
  *r = (t->speedo_size == 1 ? GTAVI_HUD_SP_RP_LARGE : GTAVI_HUD_SP_RP_NORMAL) * k;
  const float info =
      gtavi_info_wanted(t) ? (GTAVI_HUD_SP_RP_INFO_W + GTAVI_HUD_SP_RP_GAP) * k : 0.0f;
  *cx = p->stage_w - mx - info - *r;
  *cy = p->stage_h - my - GTAVI_HUD_SP_RP_BASE * k - *r;
}

static void sp_hide(gtavi_hud_presenter* p) {
  if (p->sp_shown) {
    gtavi_sf_set_bool(&p->sf, &p->s_box, "visible", 0);
    p->sp_shown = 0;
  }
  p->sp_state = GTAVI_SPEEDO_HIDDEN;  // the next show snaps the needle
}

// The tapered needle at the eased value (one Shape: clear, fill, four points). Skipped when the
// angle has not moved by a quarter degree since the last draw.
GTAVI_SHARED void sp_needle(gtavi_hud_presenter* p, int force) {
  const float a = sp_angle(p->sp_value, p->sp_max);
  const int32_t q = (int32_t)(a * 4.0f + (a < 0 ? -0.5f : 0.5f));
  if (!force && q == p->sp_angle_q) {
    return;
  }
  p->sp_angle_q = q;
  const float r = p->sp_r;
  const float s = sp_sin(a), c = sp_sin(a + 90.0f);  // along the needle: (s, -c); across: (c, s)
  const float tip = 0.80f * r, tail = 0.12f * r, wb = 0.034f * r, wt = 0.009f * r;
  const float cx = p->sp_cx, cy = p->sp_cy;
  const gtavi_sf_value* gx = &p->g_needle_gfx;
  g_clear(p, gx);
  g_fill(p, gx, rgb(p->cur.theme.accent), 1.0);
  g_move(p, gx, cx - tail * s + wb * c, cy + tail * c + wb * s);
  g_to(p, gx, cx + tip * s + wt * c, cy - tip * c + wt * s);
  g_to(p, gx, cx + tip * s - wt * c, cy - tip * c - wt * s);
  g_to(p, gx, cx - tail * s - wb * c, cy + tail * c - wb * s);
  g_end(p, gx);
}

// The lit arc of the track from zero to the needle, in 2-degree steps (one shape: clear, fill, one
// point per 6 degrees on each edge). Redrawn only when the needle crosses a step, so a steady speed
// costs nothing; at zero it is just cleared.
GTAVI_SHARED void sp_arc(gtavi_hud_presenter* p, int force) {
  const float span =
      sp_angle(p->sp_value, p->sp_max) + 0.5f * GTAVI_HUD_SP_SWEEP;  // degrees from zero
  const int32_t q = (int32_t)(span / GTAVI_HUD_SP_ARC_STEP);
  if (!force && q == p->sp_arc_q) {
    return;
  }
  p->sp_arc_q = q;
  const gtavi_sf_value* gx = &p->g_arc_gfx;
  g_clear(p, gx);
  if (q <= 0) {
    return;
  }
  const float r = p->sp_r;
  const float a0 = -0.5f * GTAVI_HUD_SP_SWEEP, a1 = a0 + GTAVI_HUD_SP_ARC_STEP * (float)q;
  const float ro = 0.918f * r, ri = 0.862f * r;
  float x, y;
  g_fill(p, gx, rgb(p->cur.theme.accent), 0.9);
  sp_pt(p, ro, a0, &x, &y);
  g_move(p, gx, x, y);
  for (float a = a0 + 6.0f; a < a1; a += 6.0f) {
    sp_pt(p, ro, a, &x, &y);
    g_to(p, gx, x, y);
  }
  sp_pt(p, ro, a1, &x, &y);
  g_to(p, gx, x, y);
  sp_pt(p, ri, a1, &x, &y);
  g_to(p, gx, x, y);
  for (float a = a1 - 6.0f; a > a0; a -= 6.0f) {
    sp_pt(p, ri, a, &x, &y);
    g_to(p, gx, x, y);
  }
  sp_pt(p, ri, a0, &x, &y);
  g_to(p, gx, x, y);
  g_end(p, gx);
}

// The static face: disc, track, ticks, numerals, unit and hub (redrawn only when the key moves).
static void sp_dial(gtavi_hud_presenter* p, const gtavi_scene* s, const gtavi_speedo_dial* d,
                    float k) {
  const gtavi_menu_theme* t = &s->theme;
  const float r = p->sp_r, cx = p->sp_cx, cy = p->sp_cy;
  const gtavi_sf_value* gx = &p->g_dial_gfx;
  g_clear(p, gx);
  // Disc with a hairline rim, and a slightly denser inner face.
  g_line(p, gx, 1.5f * k, rgb(t->separator), 0.9 * alpha(t->separator));
  g_fill(p, gx, rgb(p->tok.surface), 0.86 * alpha(p->tok.surface));
  g_circle(p, gx, cx, cy, r);
  g_end(p, gx);
  g_noline(p, gx);
  g_fill(p, gx, rgb(p->tok.sunken), 0.55 * alpha(p->tok.sunken));
  g_circle(p, gx, cx, cy, 0.66f * r);
  g_end(p, gx);
  // Track: a ring segment over the sweep (6-degree chords).
  const float a0 = -0.5f * GTAVI_HUD_SP_SWEEP, a1 = 0.5f * GTAVI_HUD_SP_SWEEP;
  const float ro = 0.905f * r, ri = 0.875f * r;
  float x, y;
  g_fill(p, gx, rgb(t->control), 0.75 * alpha(t->control));
  sp_pt(p, ro, a0, &x, &y);
  g_move(p, gx, x, y);
  for (float a = a0 + 6.0f; a <= a1 + 0.01f; a += 6.0f) {
    sp_pt(p, ro, a, &x, &y);
    g_to(p, gx, x, y);
  }
  for (float a = a1; a >= a0 - 0.01f; a -= 6.0f) {
    sp_pt(p, ri, a, &x, &y);
    g_to(p, gx, x, y);
  }
  g_end(p, gx);
  // Ticks: minor first (finer, dimmer), then the numbered majors over them.
  const int majors = d->max / d->step;
  const int minors = majors * d->minor;
  g_line(p, gx, 1.4f * k * (r / (GTAVI_HUD_SP_RP_NORMAL * k)), rgb(t->text_dim),
         0.85 * alpha(t->text_dim));
  for (int i = 0; i <= minors; ++i) {
    if (i % d->minor == 0) {
      continue;
    }
    const float a = a0 + GTAVI_HUD_SP_SWEEP * (float)i / (float)minors;
    sp_pt(p, 0.85f * r, a, &x, &y);
    g_move(p, gx, x, y);
    sp_pt(p, 0.78f * r, a, &x, &y);
    g_to(p, gx, x, y);
  }
  g_line(p, gx, 2.6f * k * (r / (GTAVI_HUD_SP_RP_NORMAL * k)), rgb(t->text), alpha(t->text));
  for (int i = 0; i <= majors; ++i) {
    const float a = a0 + GTAVI_HUD_SP_SWEEP * (float)i / (float)majors;
    sp_pt(p, 0.85f * r, a, &x, &y);
    g_move(p, gx, x, y);
    sp_pt(p, 0.72f * r, a, &x, &y);
    g_to(p, gx, x, y);
  }
  g_noline(p, gx);
  // Numerals inside the majors, in the heading face.
  const float ns = 0.165f * r;
  for (int i = 0; i < GTAVI_HUD_SPEEDO_NUMERALS; ++i) {
    if (i > majors) {
      gtavi_sf_set_string(&p->sf, &p->t_snum[i], "htmlText", "");
      continue;
    }
    char num[8];
    gtavi_writer o;
    gtavi_writer_init(&o, num, (int)sizeof num);
    gtavi_put_int(&o, i * d->step);
    sp_pt(p, 0.56f * r, a0 + GTAVI_HUD_SP_SWEEP * (float)i / (float)majors, &x, &y);
    tf_line(p, &p->t_snum[i], num, 0, "center", p->font_head, ns, t->text_dim, x - 0.3f * r,
            y - ns * 0.62f, 0.6f * r, ns * 1.4f);
  }
  const float us = 0.135f * r;
  tf_line(p, &p->t_sunit, t->units ? "mph" : "km/h", 1, "center", p->font_head, us, t->text_dim,
          cx - 0.5f * r, cy + 0.75f * r - us * 0.62f, r, us * 1.4f);
  // Hub over the needle: a dark cap with an accent rim.
  const gtavi_sf_value* hx = &p->g_hub_gfx;
  g_clear(p, hx);
  g_line(p, hx, 0.025f * r, rgb(t->accent), 1.0);
  g_fill(p, hx, rgb(p->tok.surface), 1.0);
  g_circle(p, hx, cx, cy, 0.075f * r);
  g_end(p, hx);
  g_noline(p, hx);
}

// Called when the scene changes: show, hide or re-lay the gauge and take the new reading.
GTAVI_SHARED void draw_speedo(gtavi_hud_presenter* p, const gtavi_scene* s) {
  const gtavi_speedo_reading* rd = &s->speedo;
  if (rd->state == GTAVI_SPEEDO_HIDDEN || p->sp_built < 0) {
    sp_hide(p);
    return;
  }
  geom g;
  compute_geom(p, s, &g);
  float cx, cy, r;
  sp_place(p, s, g.k, &cx, &cy, &r);  // drawn at its corner, then slid with its group
  ovl_plan o;
  plan_overlays(p, s, &g, &o);
  if (o.br_hide) {
    sp_hide(p);  // no room beside the open menu: the gauge steps aside while it is open
    return;
  }
  if (!p->sp_built) {
    int ok = create_child(p, &p->s_box, "flash.display.Sprite", &p->space) &&
             create_shape_in(p, &p->g_dial, &p->g_dial_gfx, &p->s_box) &&
             create_shape_in(p, &p->g_arc, &p->g_arc_gfx, &p->s_box);
    for (int i = 0; ok && i < GTAVI_HUD_SPEEDO_NUMERALS; ++i) {
      ok = create_text_in(p, &p->t_snum[i], &p->s_box);
    }
    ok = ok && create_text_in(p, &p->t_sunit, &p->s_box) &&
         create_text_in(p, &p->t_sval, &p->s_box) &&
         create_shape_in(p, &p->g_needle, &p->g_needle_gfx, &p->s_box) &&
         create_shape_in(p, &p->g_hub, &p->g_hub_gfx, &p->s_box);
    if (!ok) {
      p->sp_built = -1;  // released with the rest; no dial in this movie
      return;
    }
    p->sp_built = 1;
  }
  const gtavi_menu_theme* t = &s->theme;
  const float target = gtavi_speedo_units(t, rd->kmh < 0 ? 0.0f : rd->kmh);
  const gtavi_speedo_dial d = gtavi_speedo_range(t->units, gtavi_speedo_units(t, rd->max_kmh));
  p->sp_cx = cx;
  p->sp_cy = cy;
  p->sp_r = r;
  p->sp_max = d.max;
  const float place[3] = {cx, cy, r};
  uint32_t key = fnv(2166136261u, place, sizeof(place));
  key = fnv(key, &d, sizeof(d));
  key = fnv(key, t, sizeof(*t));
  const int relaid = key != p->sp_key;
  if (relaid) {
    gtavi_hud_theme_derive(t, &p->tok);
    sp_dial(p, s, &d, g.k);
    p->sp_key = key;
  }
  char digits[8];
  gtavi_speedo_digits(t, rd, digits);
  const uint32_t dk = fnv(key, digits, sizeof(digits));
  if (dk != p->sp_digits) {
    const float vs = 0.34f * r;
    tf_line(p, &p->t_sval, digits, 0, "center", p->font_head, vs, t->text, cx - 0.6f * r,
            cy + 0.47f * r - vs * 0.62f, 1.2f * r, vs * 1.4f);
    p->sp_digits = dk;
  }
  // The needle: only for a valid reading (unknown shows the dash alone, never a needle at 0). A
  // new vehicle, or the gauge appearing, snaps it to the reading instead of sweeping.
  const int valid = rd->state == GTAVI_SPEEDO_VALID;
  const int snap = valid && (p->sp_state != GTAVI_SPEEDO_VALID || rd->vehicle != p->sp_vehicle);
  if (valid != (p->sp_state == GTAVI_SPEEDO_VALID) || !p->sp_shown) {
    gtavi_sf_set_bool(&p->sf, &p->g_needle, "visible", valid);
    gtavi_sf_set_bool(&p->sf, &p->g_arc, "visible", valid);
  }
  p->sp_target = target;
  if (snap) {
    p->sp_value = target;
  }
  if (valid) {
    sp_needle(p, snap || relaid);
    sp_arc(p, snap || relaid);
  }
  p->sp_vehicle = rd->vehicle;
  p->sp_state = rd->state;
  const float dx = o.br_dx;
  if (!p->sp_shown || dx != p->br_dx_to) {
    // Appearing: at the group's current offset (with the readout already there), else at once.
    group_move(p, 0, dx, !p->sp_shown && !p->info_shown);
  }
  if (!p->sp_shown) {
    gtavi_sf_set_bool(&p->sf, &p->s_box, "visible", !p->suspended);
    p->sp_shown = 1;
  }
}
