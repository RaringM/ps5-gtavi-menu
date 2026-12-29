// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) RaringM
// The Quick Wheel.

#include "hud_internal.h"

// ---------------------------------------------------------------- Quick Wheel

// Angles are whole degrees, multiples of 5, clockwise from the top. There is no maths library in
// the blob, so this is a table of cos(0..90) in 5-degree steps; the other quarters follow by
// symmetry.
static const float k_cos5[19] = {1.0f,     0.99619f, 0.98481f, 0.96593f, 0.93969f,
                                 0.90631f, 0.86603f, 0.81915f, 0.76604f, 0.70711f,
                                 0.64279f, 0.57358f, 0.50000f, 0.42262f, 0.34202f,
                                 0.25882f, 0.17365f, 0.08716f, 0.0f};
static float cos5(int d) {
  d = ((d % 360) + 360) % 360;
  return d <= 90    ? k_cos5[d / 5]
         : d <= 180 ? -k_cos5[(180 - d) / 5]
         : d <= 270 ? -k_cos5[(d - 180) / 5]
                    : k_cos5[(360 - d) / 5];
}
// The point at radius r and angle d (clockwise from the top) around (cx, cy).
static void wheel_pt(float cx, float cy, float r, int d, float* x, float* y) {
  *x = cx + r * cos5(d - 90);
  *y = cy - r * cos5(d);
}
// One ring segment from angle a0 to a1 (5-degree steps), radii ri..ro, as a closed path.
GTAVI_SHARED void wheel_segment(gtavi_hud_presenter* p, const gtavi_sf_value* gx, float cx,
                                float cy, float ri, float ro, int a0, int a1) {
  float x, y;
  wheel_pt(cx, cy, ro, a0, &x, &y);
  g_move(p, gx, x, y);
  for (int d = a0 + 5; d <= a1; d += 5) {
    wheel_pt(cx, cy, ro, d, &x, &y);
    g_to(p, gx, x, y);
  }
  for (int d = a1; d >= a0; d -= 5) {
    wheel_pt(cx, cy, ri, d, &x, &y);
    g_to(p, gx, x, y);
  }
  wheel_pt(cx, cy, ro, a0, &x, &y);
  g_to(p, gx, x, y);
}

// Keep the full name in the scene. A wedge and the hub can fit different amounts of it.
static float wheel_label(gtavi_hud_presenter* p, const gtavi_sf_value* tf, const char* label,
                         int title, float size, const uint8_t color[4], float cx, float w,
                         float k) {
  char cut[GTAVI_SCENE_LABEL + 4];
  const char* text = label;
  const char* face = title ? p->font_head : p->font_body;
  const int len = str_chars(label, GTAVI_SCENE_LABEL);
  // Keep a trailing garment number (" #12" or ", Item 12") when shortening the name.
  int tail = len;
  while (tail > 0 && label[tail - 1] >= '0' && label[tail - 1] <= '9') {
    --tail;
  }
  int slen = 0;
  if (tail < len) {
    if (tail > 2 && label[tail - 1] == '#' && label[tail - 2] == ' ') {
      slen = len - (tail - 2);
    } else {
      const char* item = tr("Item ");
      const int ilen = str_chars(item, 16);
      if (tail > ilen + 2 && label[tail - ilen - 2] == ',' && label[tail - ilen - 1] == ' ') {
        int eq = 1;
        for (int i = 0; i < ilen && eq; ++i) {
          eq = label[tail - ilen + i] == item[i];
        }
        if (eq) {
          slen = len - (tail - ilen - 2);
        }
      }
    }
  }
  int keep = len - slen;
  for (int pass = 0;; ++pass) {
    const float line = size * 1.3f;
    const float box = 2.0f * line + 4.0f * k;
    tf_line(p, tf, text, title, "center", face, size, color, cx - w * 0.5f, 0, w, box);
    const float h = (float)gtavi_sf_get_number(&p->sf, tf, "textHeight", 2.0f * line);
    if (!(h > box) || keep <= 1) {
      const float used = h <= line + 2.0f * k ? line : 2.0f * line;
      gtavi_sf_set_number(&p->sf, tf, "height", used + 4.0f * k);
      return used;
    }
    if (!pass) {
      size *= GTAVI_HUD_VALUE_SHRINK_MIN;
      continue;
    }
    // A third line can be there for one letter only. Try a longer first part before that.
    const int shown = keep + slen;
    const int next =
        pass >= 4 ? 1 : (int)(shown * (2.0f * line / h) * (pass == 1 ? 1.15f : 0.90f)) - slen;
    keep = next < keep ? (next > 1 ? next : 1) : keep - 1;
    int word = keep;
    while (word > 0 && label[word] != ' ') {
      --word;
    }
    // A very short first word alone would not identify the item.
    keep = gtavi_str_copy(cut, (word * 2 >= keep ? word : keep) + 1, label);
    const int n = keep + gtavi_str_copy(cut + keep, (int)sizeof(cut) - keep, "\xe2\x80\xa6");
    if (slen) {
      gtavi_str_copy(cut + n, (int)sizeof(cut) - n, label + len - slen);
    }
    text = cut;
  }
}

GTAVI_SHARED void draw_wheel(gtavi_hud_presenter* p, const gtavi_scene* s) {
  if (!s->wheel_open) {
    p->wheel_hold = 0;
    if (p->wheel_shown) {
      gtavi_sf_set_bool(&p->sf, &p->w_box, "visible", 0);
      p->wheel_shown = 0;
      p->wheel_key = 0;
    }
    return;
  }
  if (p->wheel_built < 0) {
    return;
  }
  // After a pause: hidden until the worker closes it. The hold is bounded, so a wheel that really
  // stays open (and owns the input) is never left invisible.
  if (p->wheel_hold > 0 && !p->suspended) {
    if (--p->wheel_hold > 0) {
      return;
    }
    if (p->wheel_shown) {
      gtavi_sf_set_bool(&p->sf, &p->w_box, "visible", 1);
    }
  }
  uint32_t key = fnv(2166136261u, s->slots, sizeof(s->slots));
  key = fnv(key, s->desc, sizeof(s->desc));
  key = fnv(key, s->hints, sizeof(s->hints));
  const uint8_t state[] = {s->wheel_sel, s->wheel_count, s->desc_unavailable, s->hint_count,
                           s->language};
  key = fnv(key, state, sizeof(state));
  key = fnv(key, &s->theme, sizeof(s->theme));
  if (p->wheel_shown && key == p->wheel_key) {
    return;
  }
  if (!p->wheel_built) {
    int ok = create_child(p, &p->w_box, "flash.display.Sprite", &p->space) &&
             create_shape_in(p, &p->g_wheel, &p->g_wheel_gfx, &p->w_box);
    for (int i = 0; ok && i < GTAVI_WHEEL_SLOTS; ++i) {
      ok = create_text_in(p, &p->t_wslot[i], &p->w_box);
    }
    ok = ok && create_text_in(p, &p->t_wtitle, &p->w_box) &&
         create_text_in(p, &p->t_wdesc, &p->w_box);
    for (int i = 0; ok && i < GTAVI_SCENE_HINTS; ++i) {
      ok = create_text_in(p, &p->t_whint[i], &p->w_box);
    }
    if (!ok) {
      p->wheel_built = -1;
      return;
    }
    gtavi_sf_set_bool(&p->sf, &p->t_wdesc, "wordWrap", 1);
    gtavi_sf_set_bool(&p->sf, &p->t_wdesc, "multiline", 1);
    gtavi_sf_set_bool(&p->sf, &p->t_wtitle, "wordWrap", 1);
    gtavi_sf_set_bool(&p->sf, &p->t_wtitle, "multiline", 1);
    for (int i = 0; i < GTAVI_WHEEL_SLOTS; ++i) {  // long labels wrap to two lines in their segment
      gtavi_sf_set_bool(&p->sf, &p->t_wslot[i], "wordWrap", 1);
      gtavi_sf_set_bool(&p->sf, &p->t_wslot[i], "multiline", 1);
    }
    p->wheel_built = 1;
  }
  const gtavi_menu_theme* t = &s->theme;
  gtavi_hud_theme_derive(t, &p->tok);
  const float scale = t->scale100 > 0 ? t->scale100 / 100.0f : 1.0f;
  // The whole wheel (backdrop and hint pill, 363 units from the centre) stays inside the safe
  // area at any Size: a large menu scale caps here instead of running off the screen's bottom.
  const float my = (t->margin_y > 0.0f && t->margin_y < 0.2f ? t->margin_y : 0.05f) * p->stage_h;
  const float kfit = (p->stage_h * 0.5f - my) / 363.0f;
  const float kwant = p->stage_h / 1080.0f * scale;
  const float k = kwant < kfit ? kwant : kfit;
  // Raw font overrides can exceed XL. Keep space in the fixed disc for the selected value.
  const float requested = (t->body.cap > 0 ? t->body.cap / 0.0150f : 1.0f) / scale;
  const float ts = requested > 1.30f ? 1.30f : requested;
  const float cx = p->stage_w * 0.5f, cy = p->stage_h * 0.5f;
  // A wheel of eight ring segments with small gaps (slot 0 at the top, clockwise). The selected one
  // is moved outward, with the selection's fill, its outline and an accent rim. A toggle's state is
  // a mark near the rim, and the centre says it in words. Empty slots are faint. A soft disc behind
  // the ring keeps the labels readable over bright scenes.
  const float ro = 288.0f * k, ri = 150.0f * k;  // ring radii
  const float lift = 8.0f * k;                   // the selected segment's outward step
  const gtavi_sf_value* gx = &p->g_wheel_gfx;
  g_clear(p, gx);
  g_fill(p, gx, rgb(p->tok.surface), 0.45 * alpha(p->tok.surface));
  g_circle(p, gx, cx, cy, ro + lift + 18.0f * k);
  g_end(p, gx);
  const float cr = 134.0f * k;
  g_fill(p, gx, rgb(p->tok.sunken), alpha(p->tok.sunken));
  g_circle(p, gx, cx, cy, cr);
  g_end(p, gx);
  const float lsize = GTAVI_HUD_TS_OVERLAY * k * ts;
  const float lw = 128.0f * k;  // label width: wraps to two lines inside the band
  for (int i = 0; i < GTAVI_WHEEL_SLOTS; ++i) {
    const gtavi_scene_slot* sl = &s->slots[i];
    const int c = i * 45;    // the segment's centre angle; it spans c-20 .. c+20
    if (sl->kind == 0xff) {  // an empty slot: a faint segment, no text
      g_fill(p, gx, rgb(p->tok.surface), 0.35 * alpha(p->tok.surface));
      wheel_segment(p, gx, cx, cy, ri, ro, c - 20, c + 20);
      g_end(p, gx);
      gtavi_sf_set_string(&p->sf, &p->t_wslot[i], "htmlText", "");
      continue;
    }
    const int sel = (sl->state & GTAVI_ROW_SELECTED) != 0;
    const int off = (sl->state & GTAVI_ROW_UNAVAILABLE) != 0;
    const float a = sel ? lift : 0.0f;  // lifted outward when selected
    g_fill(p, gx, rgb(sel ? t->sel_fill : p->tok.surface),
           sel ? alpha(t->sel_fill) : (off ? 0.6 : 0.88) * alpha(p->tok.surface));
    if (sel) {
      g_line(p, gx, 2.0f * k, rgb(t->sel_line), 0.9 * alpha(t->sel_line));
    }
    wheel_segment(p, gx, cx, cy, ri + a * 0.5f, ro + a, c - 20, c + 20);
    g_end(p, gx);
    if (sel) {  // the accent rim along the outer edge
      float x, y;
      g_line(p, gx, 4.0f * k, rgb(t->accent), alpha(t->accent));
      wheel_pt(cx, cy, ro + a, c - 20, &x, &y);
      g_move(p, gx, x, y);
      for (int d = c - 15; d <= c + 20; d += 5) {
        wheel_pt(cx, cy, ro + a, d, &x, &y);
        g_to(p, gx, x, y);
      }
    }
    g_noline(p, gx);
    if (sl->kind == GTAVI_ITEM_TOGGLE) {  // state pip near the rim
      float px, py;
      wheel_pt(cx, cy, ro + a - 14.0f * k, c, &px, &py);
      g_fill(p, gx, rgb((sl->state & GTAVI_ROW_ON) ? t->accent : t->control), 1.0);
      g_circle(p, gx, px, py, 4.5f * k);
      g_end(p, gx);
    }
    // Label (and icon) centred in the band; two lines when long.
    const uint8_t* lc = off ? p->tok.text_unavail : (sel ? t->text_sel : t->text);
    const int icon = off ? GTAVI_ICON_LOCK : sl->icon;
    float mx, my;
    wheel_pt(cx, cy, (ri + ro) * 0.5f + a * 0.75f, c, &mx, &my);
    const float height = wheel_label(p, &p->t_wslot[i], sl->label, 0, lsize, lc, mx, lw, k);
    float ty = my - height * 0.5f;
    if (icon && icon < GTAVI_ICON_COUNT) {
      draw_icon(p, gx, icon, mx, ty - 4.0f * k, 18.0f * k, lc, 0.95);
      ty += 12.0f * k;
    }
    gtavi_sf_set_number(&p->sf, &p->t_wslot[i], "y", ty);
  }
  // The centre: the selected item's name, its value on a line of its own in the accent ("ON", "2:00
  // pm"), readable from across the room, then the description or the reason why it is unavailable.
  const gtavi_scene_slot* cur = s->wheel_count ? &s->slots[s->wheel_sel & 7] : 0;
  const float tsize = GTAVI_HUD_TS_OVERLAY_TITLE * k * ts;
  const float vsize = GTAVI_HUD_TS_WHEEL_VALUE * k * ts;
  const int has_value = cur && cur->kind != 0xff && cur->value[0];
  // The description, centred in the disc: at most three lines at size 16, or, when it needs more
  // (estimated, with some room for word wrap), four lines at 12 in the same height.
  float dw = 2 * cr - 28.0f * k;
  const int prefix = s->desc_unavailable ? str_chars(tr("UNAVAILABLE"), GTAVI_SCENE_DESC) + 2 : 0;
  const int dchars = str_chars(s->desc, GTAVI_SCENE_DESC) + prefix;
  const int roomy = dchars * 0.5f * 1.2f * GTAVI_HUD_TS_OVERLAY_BODY * k * ts / dw <= 3.0f;
  const float dsize = (roomy ? GTAVI_HUD_TS_OVERLAY_BODY : GTAVI_HUD_TS_WHEEL_TIGHT) * k * ts;
  const int dcap = roomy ? 3 : 4;
  int dlines = (int)(dchars * 0.5f * 1.2f * dsize / dw) + 1;
  dlines = dlines > dcap ? dcap : dlines;
  const char* title = cur && cur->kind != 0xff ? cur->label : tr("Quick Wheel");
  // Keep both fields inside the disc. A two-line title needs more vertical room
  // and a narrower chord than a one-line title at the same text size.
  const float value_h = has_value ? vsize * 1.3f : 0.0f;
  const float body_h = value_h + dlines * dsize * 1.3f;
  const float rise = clampf((tsize * 1.3f + body_h) * 0.5f, 0, 78.0f * k);
  const float ratio = rise / cr;
  const float tw = clampf(2 * cr * sqrtf_approx(1 - ratio * ratio), 0, 248.0f * k);
  // On the centre disc, over the fainter one behind the whole wheel.
  static const uint8_t black[4] = {0, 0, 0, 255};
  uint8_t disc[4] = {p->tok.surface[0], p->tok.surface[1], p->tok.surface[2],
                     (uint8_t)(0.45 * p->tok.surface[3] + 0.5)};
  uint8_t accent_ink[4], warn_ink[4];
  gtavi_hud_over(disc, black, disc);
  gtavi_hud_over(p->tok.sunken, disc, disc);
  gtavi_hud_readable(t->accent, disc, accent_ink);
  gtavi_hud_readable(p->tok.warn, disc, warn_ink);
  float title_h = wheel_label(p, &p->t_wtitle, title, 1, tsize, accent_ink, cx, tw, k);
  if (title_h > tsize * 1.3f && tw > 216.0f * k) {
    title_h = wheel_label(p, &p->t_wtitle, title, 1, tsize, accent_ink, cx, 216.0f * k, k);
  }
  const float top = cy - clampf((title_h + body_h) * 0.5f, 0, 78.0f * k);
  gtavi_sf_set_number(&p->sf, &p->t_wtitle, "y", top);
  const float desc_y = top + title_h;
  const float dbox = clampf(value_h + dsize * 1.3f * dcap + 4.0f * k, 0, cy + 90.0f * k - desc_y);
  const float bottom = (desc_y + dbox - cy) / cr;
  dw = clampf(2 * cr * sqrtf_approx(1 - bottom * bottom), 0, dw);
  char dcut[GTAVI_SCENE_DESC + 4];
  const char* dtext = s->desc;
  int keep = str_chars(s->desc, GTAVI_SCENE_DESC);
  for (int pass = 0; pass < 4; ++pass) {
    html_out o = {p->html, (int)sizeof(p->html), 0};
    h_open(&o, "center", p->font_body, dsize, t->text);
    if (has_value) {
      h_put(&o, "<font face=\"");
      h_put(&o, p->font_head);
      h_put(&o, "\" size=\"");
      h_num(&o, (int)(vsize + 0.5f));
      h_put(&o, "\" color=\"");
      h_hex(&o, rgb(accent_ink));
      h_put(&o, "\">");
      h_text(&o, cur->value, 1, 0);
      h_put(&o, "</font><br>");
    }
    if (s->desc_unavailable) {
      h_put(&o, "<font color=\"");
      h_hex(&o, rgb(warn_ink));
      h_put(&o, "\">");
      h_text(&o, tr("UNAVAILABLE"), 0, 0);
      h_put(&o, "</font>  ");
    }
    h_text(&o, dtext, 0, p->font_bold);
    h_close(&o);
    tf_set(p, &p->t_wdesc, p->html, cx - dw * 0.5f, desc_y, dw, dbox);
    // Measured, not estimated: a text still taller than the field is cut at a word with "…" rather
    // than clipped mid-line by the engine (28 row descriptions are longer than four hub lines); the
    // menu row's own description reads whole.
    const float dh = (float)gtavi_sf_get_number(&p->sf, &p->t_wdesc, "textHeight", 0.0);
    if (!(dh > dbox) || !keep || pass == 3) {
      break;
    }
    keep = (int)(keep * (dbox / dh) * 0.92f) - prefix;
    if (keep < 0) keep = 0;
    while (keep > 0 && s->desc[keep] != ' ') {
      --keep;  // a word boundary (never inside a UTF-8 character: a space is ASCII)
    }
    int stars = 0;
    for (int i = 0; i < keep; ++i) {
      dcut[i] = s->desc[i];
      stars += s->desc[i] == '*';
    }
    if (stars & 1) {
      dcut[keep++] = '*';  // close an open bold run before the ellipsis
    }
    dcut[keep] = 0;
    gtavi_str_copy(dcut + keep, (int)sizeof(dcut) - keep, "\xe2\x80\xa6");
    dtext = dcut;
  }
  // Hints centred under the wheel.
  const float hsize = GTAVI_HUD_TS_HINT * k * ts;
  const float gd = 20.0f * k;
  const float hy = cy + ro + lift + 50.0f * k;
  float widths[GTAVI_SCENE_HINTS] = {0};
  float total = 0;
  for (int i = 0; i < GTAVI_SCENE_HINTS; ++i) {
    if (i >= s->hint_count) {
      gtavi_sf_set_string(&p->sf, &p->t_whint[i], "htmlText", "");
      continue;
    }
    tf_line(p, &p->t_whint[i], s->hints[i].label, 1, "left", p->font_head, hsize, t->text_dim, 0,
            hy - hsize * 0.62f, 160.0f * k, hsize * 1.4f);
    widths[i] = (float)gtavi_sf_get_number(&p->sf, &p->t_whint[i], "textWidth", 60.0f * k);
    total += widths[i] + 6.0f * k + gd + (i ? 18.0f * k : 0);
  }
  if (total > 0) {  // a footer pill keeps the hints readable over bright scenes
    filled_rrect(p, gx, p->tok.surface, 0.82 * alpha(p->tok.surface), cx - total * 0.5f - 16.0f * k,
                 hy - 17.0f * k, total + 32.0f * k, 34.0f * k, 17.0f * k);
  }
  float x = cx - total * 0.5f;
  for (int i = 0; i < s->hint_count && i < GTAVI_SCENE_HINTS; ++i) {
    x += i ? 18.0f * k : 0;
    gtavi_sf_set_number(&p->sf, &p->t_whint[i], "x", x);
    x += widths[i] + 6.0f * k;
    glyph(p, gx, s->hints[i].glyph, x + gd * 0.5f, hy, gd, t->text_dim);
    x += gd;
  }
  if (!p->wheel_shown) {
    const int still = t->motion == 2;  // Motion Off: no fade
    p->wheel_anim = still ? 1.0f : 0.0f;
    gtavi_sf_set_number(&p->sf, &p->w_box, "alpha", still ? 1.0 : 0.0);
    gtavi_sf_set_bool(&p->sf, &p->w_box, "visible", !p->suspended);
    p->wheel_shown = 1;
  }
  p->wheel_key = key;
}
