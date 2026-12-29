// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) RaringM
// Notifications, the gameplay hint and the Info Display.

#include "hud_internal.h"

// ---------------------------------------------------------------- notifications

// Compact cards, stacked where plan_overlays puts them: an icon for the kind (never colour alone),
// a 3 rp bar in the kind's tone, and the text ("x2" when it was repeated).
GTAVI_SHARED void draw_toasts(gtavi_hud_presenter* p, const gtavi_scene* s) {
  p->toast_over = 0;  // decided again below (a corner group yields only while it has to)
  if (!s->toast_count) {
    if (p->toast_shown) {
      gtavi_sf_set_bool(&p->sf, &p->t_box, "visible", 0);
      p->toast_shown = 0;
      p->toast_key = 0;
    }
    return;
  }
  if (p->toast_built < 0) {
    return;
  }
  geom g;
  compute_geom(p, s, &g);
  ovl_plan o;
  plan_overlays(p, s, &g, &o);
  const int n = (int)s->toast_count;
  const float x0 = o.toast_x, tw = o.toast_w;
  float y0 = o.toast_y;
  // In the card's column, when the card is tall enough to reach the notifications' band: they go
  // just under the card, else just above it, else under it in place of a corner group there, which
  // hides while they show. The card itself does not move, since the player is reading it. When it
  // goes, they return to the band.
  const float total = n * o.toast_th + (n - 1) * o.toast_gap, gk = 12.0f * g.k;
  const float my = s->theme.margin_y * p->stage_h;
  if (o.toast_side && s->open && p->det_shown && p->det_x0 < x0 + tw && p->det_x1 > x0 &&
      p->det_y1 > y0 && p->det_y0 < y0 + total) {
    const float under = p->det_y1 + gk;
    if (under + total <= column_floor_now(p, &s->theme, &o, x0, x0 + tw, gk)) {
      y0 = under;
    } else if (p->det_y0 - gk - total >= my) {
      y0 = p->det_y0 - gk - total;
    } else if (under + total <= gtavi_hud_panel_floor(&s->theme, x0 / p->stage_w, 0) * p->stage_h) {
      y0 = under;
      p->toast_over = 1;
      p->tov_x0 = x0;
      p->tov_y0 = y0;
      p->tov_x1 = x0 + tw;
      p->tov_y1 = y0 + total;
    }
  }
  uint32_t key = fnv(2166136261u, s->toasts, sizeof(s->toasts[0]) * s->toast_count);
  const float place[4] = {x0, y0, tw, g.k};
  key = fnv(key, place, sizeof(place));
  key = fnv(key, &s->theme, sizeof(s->theme));
  if (p->toast_shown && key == p->toast_key) {
    return;
  }
  if (!p->toast_built) {
    int ok = create_child(p, &p->t_box, "flash.display.Sprite", &p->space) &&
             create_shape_in(p, &p->g_toast, &p->g_toast_gfx, &p->t_box);
    for (int i = 0; ok && i < GTAVI_TOASTS; ++i) {
      ok = create_text_in(p, &p->t_toast[i], &p->t_box);
    }
    if (!ok) {
      p->toast_built = -1;  // released with the rest; no toasts in this movie
      return;
    }
    p->toast_built = 1;
  }
  gtavi_hud_theme_derive(&s->theme, &p->tok);
  const gtavi_menu_theme* t = &s->theme;
  const float k = g.k;
  const float tsz = GTAVI_HUD_TS_OVERLAY * k * g.ts;
  const float th = o.toast_th, gap = o.toast_gap;
  const gtavi_sf_value* gx = &p->g_toast_gfx;
  g_clear(p, gx);
  for (int i = 0; i < GTAVI_TOASTS; ++i) {
    if (i >= n) {
      gtavi_sf_set_string(&p->sf, &p->t_toast[i], "htmlText", "");
      continue;
    }
    const gtavi_scene_toast* q = &s->toasts[i];
    const float y = y0 + i * (th + gap);
    const uint8_t* tone = q->kind == GTAVI_TOAST_ERROR     ? p->tok.tone[GTAVI_TONE_DANGER]
                          : q->kind == GTAVI_TOAST_WARN    ? p->tok.tone[GTAVI_TONE_WARN]
                          : q->kind == GTAVI_TOAST_SUCCESS ? p->tok.tone[GTAVI_TONE_GOOD]
                                                           : t->accent;
    filled_rrect(p, gx, p->tok.surface, alpha(p->tok.surface), x0, y, tw, th,
                 GTAVI_HUD_RP_RADIUS * k);
    filled_rrect(p, gx, tone, 1.0, x0, y, 3.0f * k, th, 1.5f * k);
    const int icon = q->kind == GTAVI_TOAST_SUCCESS ? GTAVI_ICON_CHECK
                     : q->kind >= GTAVI_TOAST_WARN  ? GTAVI_ICON_WARNING
                                                    : GTAVI_ICON_INFO;
    draw_icon(p, gx, icon, x0 + 22.0f * k, y + th * 0.5f, 18.0f * k, tone, 1.0);
    char line[GTAVI_TOAST_TEXT + 8];
    int m = gtavi_str_copy(line, (int)sizeof(line), q->text);
    if (q->count > 1) {
      m += gtavi_str_copy(line + m, (int)sizeof(line) - m, "  x");
      gtavi_format_opts fo = {0};
      gtavi_format_number(line + m, (int)sizeof(line) - m, q->count, GTAVI_FMT_INT, 0, 0, &fo);
    }
    // A text wider than the box is set smaller to fit (13 at least) rather than cut at the box's
    // edge (as a long sentence in the card's column).
    const float avail = tw - 52.0f * k;
    const float need = (float)str_chars(line, (int)sizeof(line)) * 0.55f * tsz;
    const float fit = need > avail ? tsz * avail / need : tsz;
    const float lo = GTAVI_HUD_TS_CAPTION * k * g.ts;
    const float sz = fit < lo ? lo : fit;
    tf_line(p, &p->t_toast[i], line, 0, "left", p->font_body, sz, t->text, x0 + 40.0f * k,
            y + th * 0.5f - sz * 0.62f, avail, sz * 1.3f);
  }
  if (!p->toast_shown) {
    gtavi_sf_set_bool(&p->sf, &p->t_box, "visible", !p->suspended);
    p->toast_shown = 1;
  }
  p->toast_key = key;
}

// ---------------------------------------------------------------- Gameplay hint

// A small pill at the bottom centre, above the bottom of the game's own HUD: the title in the
// heading face and accent, then each hint as its label and glyph, all centred. Shown with the menu
// open or closed; redrawn only when its content or the theme changes.
GTAVI_SHARED void draw_overlay(gtavi_hud_presenter* p, const gtavi_scene* s) {
  if (!s->overlay_on) {
    if (p->ovl_shown) {
      gtavi_sf_set_bool(&p->sf, &p->o_box, "visible", 0);
      p->ovl_shown = 0;
      p->ovl_key = 0;
    }
    return;
  }
  if (p->ovl_built < 0) {
    return;
  }
  uint32_t key = fnv(2166136261u, s->overlay_text, sizeof(s->overlay_text));
  key = fnv(key, s->overlay_hints, sizeof(s->overlay_hints[0]) * s->overlay_hint_count);
  key = fnv(key, &s->theme, sizeof(s->theme));
  if (p->ovl_shown && key == p->ovl_key) {
    return;
  }
  if (!p->ovl_built) {
    int ok = create_child(p, &p->o_box, "flash.display.Sprite", &p->space) &&
             create_shape_in(p, &p->g_ovl, &p->g_ovl_gfx, &p->o_box) &&
             create_text_in(p, &p->t_ovl, &p->o_box);
    for (int i = 0; ok && i < GTAVI_OVERLAY_HINTS; ++i) {
      ok = create_text_in(p, &p->t_ovl_hint[i], &p->o_box);
    }
    if (!ok) {
      p->ovl_built = -1;  // released with the rest; no hint in this movie
      return;
    }
    p->ovl_built = 1;
  }
  gtavi_hud_theme_derive(&s->theme, &p->tok);
  const gtavi_menu_theme* t = &s->theme;
  geom g;
  compute_geom(p, s, &g);  // the menu's Size and Text Size apply to the hint too
  const float k = g.k;
  const float ts = g.ts;
  const float tsize = GTAVI_HUD_TS_TIP_TITLE * k * ts;
  const float hsize = GTAVI_HUD_TS_TIP * k * ts;
  const float gd = 20.0f * k;
  const float th = 40.0f * k * (ts > 1.0f ? ts : 1.0f);
  const float my = t->margin_y * p->stage_h;
  const float cy = p->stage_h - my - 150.0f * k - th * 0.5f;  // clear of subtitles and the minimap
  // The title and its stripe in the accent where it reads on the strip, else in the hints' own
  // colour: the strip lets the most of the world through.
  static const uint8_t black[4] = {0, 0, 0, 255};
  uint8_t pill[4] = {p->tok.surface[0], p->tok.surface[1], p->tok.surface[2],
                     (uint8_t)(p->tok.surface[3] * 225u / 256u)};  // as filled below
  gtavi_hud_over(pill, black, pill);
  uint8_t ink[4];
  gtavi_hud_readable(gtavi_hud_contrast(t->accent, pill) < GTAVI_HUD_READABLE ? t->text : t->accent,
                     pill, ink);
  tf_line(p, &p->t_ovl, s->overlay_text, 1, "left", p->font_head, tsize, ink, 0, cy - tsize * 0.62f,
          360.0f * k, tsize * 1.4f);
  const float tw = (float)gtavi_sf_get_number(&p->sf, &p->t_ovl, "textWidth", 100.0f * k);
  float widths[GTAVI_OVERLAY_HINTS] = {0};
  float total = tw;
  for (int i = 0; i < GTAVI_OVERLAY_HINTS; ++i) {
    if (i >= s->overlay_hint_count) {
      gtavi_sf_set_string(&p->sf, &p->t_ovl_hint[i], "htmlText", "");
      continue;
    }
    tf_line(p, &p->t_ovl_hint[i], s->overlay_hints[i].label, 1, "left", p->font_head, hsize,
            t->text, 0, cy - hsize * 0.62f, 200.0f * k, hsize * 1.4f);
    widths[i] = (float)gtavi_sf_get_number(&p->sf, &p->t_ovl_hint[i], "textWidth", 60.0f * k);
    total += 22.0f * k + widths[i] + (s->overlay_hints[i].glyph ? 6.0f * k + gd : 0.0f);
  }
  const gtavi_sf_value* gx = &p->g_ovl_gfx;
  g_clear(p, gx);
  const float x0 = p->stage_w * 0.5f - total * 0.5f;
  filled_rrect(p, gx, p->tok.surface, 0.88 * alpha(p->tok.surface), x0 - 20.0f * k, cy - th * 0.5f,
               total + 40.0f * k, th, th * 0.5f);
  filled_rrect(p, gx, ink, 1.0, x0 - 20.0f * k + th * 0.25f, cy - th * 0.3f, 3.0f * k, th * 0.6f,
               1.5f * k);
  gtavi_sf_set_number(&p->sf, &p->t_ovl, "x", x0);
  float x = x0 + tw;
  for (int i = 0; i < s->overlay_hint_count && i < GTAVI_OVERLAY_HINTS; ++i) {
    x += 22.0f * k;
    gtavi_sf_set_number(&p->sf, &p->t_ovl_hint[i], "x", x);
    x += widths[i];
    if (s->overlay_hints[i].glyph) {  // GLYPH_NONE: the label names the control ("L1/R1 Up")
      x += 6.0f * k;
      glyph(p, gx, s->overlay_hints[i].glyph, x + gd * 0.5f, cy, gd, t->text);
      x += gd;
    }
  }
  if (!p->ovl_shown) {
    gtavi_sf_set_bool(&p->sf, &p->o_box, "visible", !p->suspended);
    p->ovl_shown = 1;
  }
  p->ovl_key = key;
}

// ---------------------------------------------------------------- Info readout

// A corner group's slide (plan_overlays): the sprite's x offset, eased toward the plan by
// ovl_animate (one write per frame while it moves; at once with Motion Reduced or Off, or when the
// group appears).
GTAVI_SHARED void group_move(gtavi_hud_presenter* p, int bl, float to, int snap) {
  float* now = bl ? &p->bl_dx_now : &p->br_dx_now;
  float* tgt = bl ? &p->bl_dx_to : &p->br_dx_to;
  *tgt = to;
  const int m = (uint32_t)p->cur.theme.motion <= 2u ? p->cur.theme.motion : 0;
  if (snap || m != 0) {
    *now = to;
  }
  if (!bl) {  // the bottom-right group: the readout and the gauge
    if (p->info_built > 0) {
      gtavi_sf_set_number(&p->sf, &p->i_box, "x", *now);
    }
    if (p->sp_built > 0) {
      gtavi_sf_set_number(&p->sf, &p->s_box, "x", *now);
    }
  }
}

// Up to six right-aligned lines in a small panel at the bottom right, inside the safe margins, in
// the body face, because the digits face has no letters ("km/h", "NE", street names). A line is
// written only when it or the theme changes, since the speed changes every few frames while
// driving.
GTAVI_SHARED void draw_info(gtavi_hud_presenter* p, const gtavi_scene* s) {
  if (!s->info_count) {
    if (p->info_shown) {
      gtavi_sf_set_bool(&p->sf, &p->i_box, "visible", 0);
      p->info_shown = 0;
      p->info_key = 0;
    }
    return;
  }
  if (p->info_built < 0) {
    return;
  }
  uint32_t key = fnv(2166136261u, s->info, sizeof(s->info[0]) * s->info_count);
  key = fnv(key, &s->info_count, sizeof(s->info_count));
  key = fnv(key, &s->theme, sizeof(s->theme));
  if (!p->info_built) {
    int ok = create_child(p, &p->i_box, "flash.display.Sprite", &p->space) &&
             create_shape_in(p, &p->g_info, &p->g_info_gfx, &p->i_box);
    for (int i = 0; ok && i < GTAVI_INFO_LINES; ++i) {
      ok = create_text_in(p, &p->t_info[i], &p->i_box);
    }
    if (!ok) {
      p->info_built = -1;  // released with the rest; no readout in this movie
      return;
    }
    p->info_built = 1;
  }
  gtavi_hud_theme_derive(&s->theme, &p->tok);
  const gtavi_menu_theme* t = &s->theme;
  geom g;
  compute_geom(p, s, &g);
  const float k = g.k;
  const float size = GTAVI_HUD_TS_OVERLAY * k * g.ts;
  const float lh = size * 1.35f;
  const int n = (int)(s->info_count > GTAVI_INFO_LINES ? GTAVI_INFO_LINES : s->info_count);
  const float w = GTAVI_HUD_RP_INFO_W * k;
  const ovl_rect box = info_box(p, t, &g, n);
  const float top = box.y0 + 8.0f * k, right = box.x1;  // drawn at its corner, then slid
  // The corner, or beside the open menu (plan_overlays); hidden only with no room there.
  ovl_plan o;
  plan_overlays(p, s, &g, &o);
  if (o.br_hide) {
    if (p->info_shown) {
      gtavi_sf_set_bool(&p->sf, &p->i_box, "visible", 0);
      p->info_shown = 0;
    }
    p->info_key = 0;
    return;
  }
  if (p->info_shown && key == p->info_key) {
    if (o.br_dx != p->br_dx_to) {
      group_move(p, 0, o.br_dx, 0);
    }
    return;
  }
  const gtavi_sf_value* gx = &p->g_info_gfx;
  g_clear(p, gx);
  filled_rrect(p, gx, p->tok.surface, 0.8 * alpha(p->tok.surface),
               right - w - GTAVI_HUD_RP_INFO_PAD * k, top - 8.0f * k, w + GTAVI_HUD_RP_INFO_PAD * k,
               n * lh + 16.0f * k, GTAVI_HUD_RP_RADIUS * k);
  filled_rrect(p, gx, t->accent, 1.0, right - 3.0f * k, top - 2.0f * k, 3.0f * k, n * lh + 4.0f * k,
               1.5f * k);
  for (int i = 0; i < GTAVI_INFO_LINES; ++i) {
    if (i >= n) {
      gtavi_sf_set_string(&p->sf, &p->t_info[i], "htmlText", "");
      continue;
    }
    tf_line(p, &p->t_info[i], s->info[i], 0, "right", p->font_body, size, t->text,
            right - w - 4.0f * k, top + i * lh, w - 6.0f * k, lh);
  }
  group_move(p, 0, o.br_dx, !p->info_shown && !p->sp_shown);
  if (!p->info_shown) {
    gtavi_sf_set_bool(&p->sf, &p->i_box, "visible", !p->suspended);
    p->info_shown = 1;
  }
  p->info_key = key;
}
