// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) RaringM
// A row's control and value: width estimates, sliders' alignment, fitting, marquee, tags, the
// selection.

#include "hud_internal.h"

// Estimated widths (the slider's estimator: 0.52 em per character), for room decisions made before
// any text is set, so no extra engine call is needed.
GTAVI_SHARED int str_chars(const char* s, int cap) {
  int n = 0;
  while (n < cap && s[n]) {
    ++n;
  }
  return n;
}
// Where a row's label ends, with its gap (and the favourite star, which sits right of it).
static float label_end_est(const geom* g, const gtavi_scene_row* r) {
  return g->label_x +
         str_chars(r->label, GTAVI_SCENE_LABEL) * GTAVI_HUD_EM * GTAVI_HUD_TS_ROW * g->k * g->ts +
         16.0f * g->k + ((r->xstate & GTAVI_ROWX_FAVORITE) ? 22.0f * g->k : 0.0f);
}
// The row's smaller text. SESSION ONLY on a row whose change is not saved (an operation's state
// goes first), after BETA on a row marked so, because neither warning may hide the other. Otherwise
// the row's own.
static const char* row_aux(const gtavi_scene_row* r) {
  static char s_both[GTAVI_SCENE_AUX + 48];
  if (!(r->xstate & GTAVI_ROWX_SESSION) || r->status != GTAVI_STATUS_NONE) {
    return r->aux;
  }
  const char* mark = tr("SESSION ONLY");
  if (!(r->xstate & GTAVI_ROWX_BETA)) {
    return mark;
  }
  int n = 0;
  for (const char* c = r->aux; *c && n < (int)sizeof(s_both) - 4; ++c) {
    s_both[n++] = *c;
  }
  for (const char* c = " / "; *c; ++c) {
    s_both[n++] = *c;
  }
  for (const char* c = mark; *c && n < (int)sizeof(s_both) - 1; ++c) {
    s_both[n++] = *c;
  }
  s_both[n] = 0;
  return s_both;
}
// The secondary tag's width with its gap (condensed caps, about 0.6 em per character).
static float aux_est(const geom* g, const gtavi_scene_row* r) {
  const char* aux = row_aux(r);
  return aux[0] ? str_chars(aux, 32) * 0.6f * GTAVI_HUD_TS_CAPTION * g->k * g->ts + 10.0f * g->k
                : 0.0f;
}
// A slider's own needs: where its label and tag end, the room its value needs, and its value slot
// (88, scaled with larger text, never narrower than the value).
static void slider_needs(const geom* g, const gtavi_scene_row* r, float* label_end, float* vneed,
                         float* s88) {
  const float k = g->k;
  *label_end =
      label_end_est(g, r) + aux_est(g, r) + (row_aux(r)[0] ? GTAVI_HUD_RP_LABEL_GAP * k : 0.0f);
  *vneed = str_chars(r->value, GTAVI_SCENE_VALUE) * GTAVI_HUD_EM * GTAVI_HUD_TS_ROW * k * g->ts +
           8.0f * k;
  *s88 = clampf(*vneed, 88.0f * k * (g->ts > 1.0f ? g->ts : 1.0f), 1.0e9f);
}
// The sliders of a page share one value slot (the widest any of them needs) and one track width
// (the narrowest any of them leaves beside its label), so their tracks line up even with a wide
// value ("12:00 pm") or a long label. The shared track may be a little shorter than a single
// slider's minimum (48 against 56), because a straight column reads better. A slider without room
// for that keeps its own layout.
GTAVI_SHARED void align_sliders(const gtavi_scene* s, geom* g) {
  const float k = g->k;
  float slot = 0.0f;
  int n = 0;
  for (int j = 0; j < s->row_count; ++j) {
    const gtavi_scene_row* r = &s->rows[j];
    if (r->kind != GTAVI_ITEM_SLIDER || (r->state & GTAVI_ROW_UNAVAILABLE)) {
      continue;
    }
    float le, vn, s88;
    slider_needs(g, r, &le, &vn, &s88);
    slot = s88 > slot ? s88 : slot;
    n++;
  }
  if (n < 2) {
    return;
  }
  float tw = 112.0f * k;
  int fit = 0;
  for (int j = 0; j < s->row_count; ++j) {
    const gtavi_scene_row* r = &s->rows[j];
    if (r->kind != GTAVI_ITEM_SLIDER || (r->state & GTAVI_ROW_UNAVAILABLE)) {
      continue;
    }
    float le, vn, s88;
    slider_needs(g, r, &le, &vn, &s88);
    const float room = g->right - slot - GTAVI_HUD_RP_LABEL_GAP * k - le;
    if (room >= 48.0f * k) {
      tw = room < tw ? room : tw;
      fit++;
    }
  }
  if (fit >= 2) {
    g->sl_slot = slot;
    g->sl_tw = tw;
  }
}
// The room for the value of a selector or parameter row: a column of 120 units (scaled with larger
// text), so that values line up. It is wider when the value needs more, and narrower, down to what
// the value needs (at least 56), when a long label and its tag would not fit beside it. It is never
// narrower than the value: at the text size Extra Large, a fixed 120 put "Colour 240" over its
// arrows. The label is cut instead.
//
// When the two cannot both be whole, the label keeps its width up to half the row, as beside a
// plain value (value_field), and the value is cut in its slot (draw_control). Otherwise a label
// could shrink to a letter ("A" beside a person's name and a PENDING tag).
static float value_slot(const geom* g, const gtavi_scene_row* r, float right_of_slot) {
  const float k = g->k;
  const float full = 120.0f * k * (g->ts > 1.0f ? g->ts : 1.0f);
  const float need =
      str_chars(r->value, GTAVI_SCENE_VALUE) * GTAVI_HUD_EM * GTAVI_HUD_TS_ROW * k * g->ts +
      8.0f * k;
  const float avail = right_of_slot - GTAVI_HUD_RP_LABEL_GAP * k - g->label_x - aux_est(g, r);
  const float lneed = label_end_est(g, r) - g->label_x;
  const float room = avail - lneed;
  const float least = 56.0f * k;
  const float want = need > full ? need : full;
  if (room >= want) {
    return want;
  }
  if (room >= need && room >= least) {
    return room;
  }
  const float shared = avail - (lneed < avail * 0.5f ? lneed : avail * 0.5f);
  const float slot = shared < need ? shared : need;
  return slot > least ? slot : least;
}

// The room for a plain, right-aligned value: enough for a long one ("4.2 / ?", a long game name)
// without taking the label's. The label keeps its estimated width when that is at most half the
// row; otherwise the two share the row. Never less than 160 units, or half the row when that is
// less, so short values all start in the same place.
static float value_field(const geom* g, const gtavi_scene_row* r, float vright) {
  const float k = g->k;
  const float avail = vright - g->label_x - GTAVI_HUD_RP_LABEL_GAP * k;
  const float lneed = label_end_est(g, r) - g->label_x + aux_est(g, r);
  const float keep = lneed < avail * 0.5f ? lneed : avail * 0.5f;
  const float least = 160.0f * k < avail * 0.5f ? 160.0f * k : avail * 0.5f;
  const float w = avail - keep;
  return w > least ? w : least;
}
// Cut `src` to its first `chars` characters (UTF-8 aware) followed by an ellipsis, into out[cap].
static void cut_text(char* out, int cap, const char* src, int chars) {
  int n = 0, c = 0;
  while (src[n] && n < cap - 4) {
    if (((unsigned char)src[n] & 0xc0u) != 0x80u && c++ == chars) {
      break;
    }
    out[n] = src[n];
    ++n;
  }
  // The byte limit can stop inside a character: drop the part of it already copied.
  while (n > 0 && ((unsigned char)src[n] & 0xc0u) == 0x80u) {
    --n;
  }
  while (n > 0 && out[n - 1] == ' ') {
    --n;
  }
  out[n++] = (char)0xe2;
  out[n++] = (char)0x80;
  out[n++] = (char)0xa6;
  out[n] = 0;
}

// Cuts `text` with an ellipsis until it fits; returns the width it then has. It is already laid out
// in `tf` at width w and measures `used`. The engine itself cuts in the middle of a letter, with no
// sign that text is missing.
GTAVI_SHARED float cut_to_fit(gtavi_hud_presenter* p, const gtavi_sf_value* tf, const char* text,
                              const char* align, const char* face, float size, const uint8_t c[4],
                              float x, float y, float w, float used) {
  char cut[GTAVI_SCENE_LABEL > GTAVI_SCENE_VALUE ? GTAVI_SCENE_LABEL : GTAVI_SCENE_VALUE];
  int chars = 0;
  for (const char* q = text; *q; ++q) {
    chars += ((unsigned char)*q & 0xc0u) != 0x80u;
  }
  for (int tries = 0; tries < 4 && used > w + 1.0f && chars > 1; ++tries) {
    const int fit = (int)((float)chars * (w - size * 0.6f) / used);
    chars = fit < chars ? (fit > 1 ? fit : 1) : chars - 1;
    cut_text(cut, (int)sizeof(cut), text, chars);
    tf_line(p, tf, cut, 0, align, face, size, c, x, y, w, size * 1.3f);
    used = (float)gtavi_sf_get_number(&p->sf, tf, "textWidth", w);
  }
  return used;
}

// The selected row's value is too long even when shrunk: it is shown whole, left-aligned, and
// marquee_animate scrolls it (scrollH). A redraw with the same row and value goes on where it was,
// so a reading that changes elsewhere does not restart it. Setting htmlText resets scrollH, so that
// is set again.
static void marquee_set(gtavi_hud_presenter* p, const gtavi_scene_row* r, int j, const char* value,
                        const uint8_t c[4], float size, float x, float yc, float w, float used) {
  const int same = p->mq_last == j && p->mq_id == r->id && gtavi_str_eq(p->cut_value, value);
  tf_line(p, &p->t_value[j], value, 0, "left", p->font_body, size, c, x, yc - size * 0.62f, w,
          size * 1.3f);
  gtavi_str_copy(p->cut_value, (int)sizeof(p->cut_value), value);
  p->cut_sel = 1;
  p->mq_j = (int8_t)j;
  p->mq_id = r->id;
  p->mq_range = used - w + 4.0f * (p->stage_h / 1080.0f);
  if (!same) {
    p->mq_t = 0;
    p->mq_x = 0;
  }
  gtavi_sf_set_number(&p->sf, &p->t_value[j], "scrollH", p->mq_x);
}

// Every presenter tick: hold, scroll to the end, hold, jump back. Sets scrollH only when the
// whole pixel changes.
GTAVI_SHARED void marquee_animate(gtavi_hud_presenter* p, float dt) {
  if (p->mq_j < 0 || p->mq_range <= 0 || !p->visible) {
    return;
  }
  const float k = p->stage_h / 1080.0f;
  const float run = p->mq_range / (GTAVI_HUD_MQ_SPEED * k) * 1000.0f;
  const float cycle = GTAVI_HUD_MQ_HOLD_START + run + GTAVI_HUD_MQ_HOLD_END;
  p->mq_t += dt;
  while (p->mq_t >= cycle) {
    p->mq_t -= cycle;
  }
  const float into = p->mq_t - GTAVI_HUD_MQ_HOLD_START;
  float x = into <= 0 ? 0.0f : (into >= run ? p->mq_range : p->mq_range * into / run);
  x = (float)(int)x;
  if (x != p->mq_x) {
    p->mq_x = x;
    gtavi_sf_set_number(&p->sf, &p->t_value[p->mq_j], "scrollH", x);
  }
}

// The row's secondary text, right-aligned at `lim`; returns the room left of it.
static float draw_tag(gtavi_hud_presenter* p, const gtavi_menu_theme* t, const geom* g,
                      const gtavi_scene_row* r, int j, float yc, float lim) {
  const float k = g->k;
  // The smaller text: an option counter ("4/13") or a status tag (PENDING, FAILED, BETA).
  // - A counter is left out when the label would not fit beside it. ACTIVE too: the description
  //   still leads with it, so a running effect does not cost a long name its room.
  // - The state of an operation, BETA and SESSION ONLY always stay, because they are the row's only
  //   sign of it. The label is cut with an ellipsis instead, and the selected row's description
  //   leads with it whole. On a row marked BETA, BETA takes the place of an ACTIVE that is left
  //   out.
  const char* own = row_aux(r);
  const int session = own != r->aux;
  const int tag = r->status != GTAVI_STATUS_NONE || (r->xstate & GTAVI_ROWX_BETA) || session;
  const int active = r->status == GTAVI_STATUS_ACTIVE;
  const int crowded =
      own[0] && (!tag || active) && label_end_est(g, r) > lim - aux_est(g, r) + 4.0f * k;
  const char* aux = !crowded                                         ? own
                    : active && (r->xstate & GTAVI_ROWX_UNQUALIFIED) ? tr("BETA")
                                                                     : "";
  if (!aux[0]) {
    gtavi_sf_set_string(&p->sf, &p->t_aux[j], "htmlText", "");
  } else {
    const float asize = GTAVI_HUD_TS_CAPTION * k * g->ts;
    const uint8_t* ac = session                            ? p->tok.warn
                        : aux != r->aux                    ? t->text_dim  // BETA in ACTIVE's place
                        : r->status == GTAVI_STATUS_FAILED ? p->tok.tone[GTAVI_TONE_DANGER]
                        : (r->status == GTAVI_STATUS_PENDING || r->status == GTAVI_STATUS_PARTIAL ||
                           r->status == GTAVI_STATUS_WAITING)
                            ? p->tok.tone[GTAVI_TONE_WARN]
                        : (r->status == GTAVI_STATUS_LOADING || r->status == GTAVI_STATUS_ACTIVE)
                            ? t->accent
                        : r->status == GTAVI_STATUS_DONE ? p->tok.tone[GTAVI_TONE_GOOD]
                                                         : t->text_dim;
    const float aw = session ? aux_est(g, r) : 90.0f * k;  // the field clips at its width
    uint8_t ink[4];
    gtavi_hud_readable(ac, r->state & GTAVI_ROW_SELECTED ? p->tok.under_sel : p->tok.under, ink);
    tf_line(p, &p->t_aux[j], aux, tag, "right", tag ? p->font_head : p->font_digits, asize, ink,
            lim - aw, yc - asize * 0.62f, aw, asize * 1.4f);
    const float used = (float)gtavi_sf_get_number(&p->sf, &p->t_aux[j], "textWidth", 40.0f * k);
    lim -= used + 10.0f * k;
  }
  return lim;
}
// Whether the row's whole label fits left of `lim`, as the row draws it (beside a favourite's
// star).
static int label_fits(gtavi_hud_presenter* p, const gtavi_menu_theme* t, const geom* g,
                      const gtavi_scene_row* r, int j, float lim) {
  const float k = g->k;
  const float lsize = GTAVI_HUD_TS_ROW * k * g->ts;
  const float room = lim - g->label_x - ((r->xstate & GTAVI_ROWX_FAVORITE) ? 22.0f * k : 0.0f);
  tf_line(p, &p->t_label[j], r->label, 0, "left", p->font_body, lsize, t->text, g->label_x, 0.0f,
          4096.0f * k, lsize * 1.3f);
  return (float)gtavi_sf_get_number(&p->sf, &p->t_label[j], "textWidth", 0.0) <= room + 1.0f;
}
static __attribute__((noinline)) void draw_value_chevrons(gtavi_hud_presenter* p, const geom* g,
                                                           const gtavi_menu_theme* t, uint32_t state,
                                                           float yc, float a, float vright,
                                                           float slot) {
  const float k = g->k;
  const gtavi_sf_value* gx = &p->g_rows_gfx;
  const double la = (state & GTAVI_ROW_AT_MIN) ? 0.35 : 0.9;
  const double ra = (state & GTAVI_ROW_AT_MAX) ? 0.35 : 0.9;
  // Drawn on the selected row only: a light highlight hides text_dim, never text_sel.
  chevron(p, gx, g->right - a * 0.5f, yc, a, 1, 2.0f * k, t->text_sel, ra);
  chevron(p, gx, vright - slot - GTAVI_HUD_RP_ARROW_GAP * k - a * 0.5f, yc, a, -1, 2.0f * k,
          t->text_sel, la);
}
// Draws a row's control (toggle, slider, stepper arrows, submenu chevron, action glyph) and its
// value. Returns where the label must end. An unavailable row shows a lock in place of its control.
GTAVI_SHARED float draw_control(gtavi_hud_presenter* p, const gtavi_scene* s, const geom* g, int j,
                                int keep_text) {
  const gtavi_menu_theme* t = &s->theme;
  const gtavi_scene_row* r = &s->rows[j];
  const gtavi_sf_value* gx = &p->g_rows_gfx;
  const float k = g->k;
  const float yc = g->ry[j] + g->rh[j] * 0.5f;
  const int sel = (r->state & GTAVI_ROW_SELECTED) != 0;
  const int off = (r->state & GTAVI_ROW_UNAVAILABLE) != 0;
  const double dim = 1.0;
  const uint8_t* vc = off ? (sel ? p->tok.text_unavail_sel : p->tok.text_unavail)
                          : (sel ? t->text_sel : t->text_dim);
  const uint8_t* lit = sel ? p->tok.sel_bar : t->accent;  // the accent where the highlight shows it
  const float vsize = GTAVI_HUD_TS_ROW * k * g->ts;
  float lim = g->right;
  const char* value = r->value;
  float vright = g->right;
  float slot = 120.0f * k;  // a selector's or parameter's centred value slot
  if (off && r->kind != GTAVI_ITEM_SECTION && r->kind != GTAVI_ITEM_INFO) {
    lock_icon(p, gx, g->right - 8.0f * k, yc, 18.0f * k, vc, 0.9);
    vright = g->right - 24.0f * k;
    lim = vright - GTAVI_HUD_RP_LABEL_GAP * k;
    if (r->kind == GTAVI_ITEM_TOGGLE || r->kind == GTAVI_ITEM_SUBMENU) {
      value = "";
    }
  } else
    switch (r->kind) {
      case GTAVI_ITEM_TOGGLE: {
        const float h = 20.0f * k;
        const float w = 36.0f * k;
        const int on = (r->state & GTAVI_ROW_ON) != 0;
        filled_rrect(p, gx, on ? lit : t->control, dim, g->right - w, yc - h * 0.5f, w, h,
                     h * 0.5f);
        const float kr = (h - 6.0f * k) * 0.5f;
        // A bar as light as the knob would hide it: the knob then takes the highlight's colour.
        const uint8_t* knob =
            sel && on && gtavi_hud_contrast(t->handle, lit) < 150 ? p->tok.under_sel : t->handle;
        g_fill(p, gx, rgb(knob), on ? dim : 0.85 * dim);
        g_circle(p, gx, on ? g->right - h * 0.5f : g->right - w + h * 0.5f, yc, kr);
        g_end(p, gx);
        // The state in words too, left of the switch, as the game's own settings show it: never
        // only the knob's position and colour.
        value = tr(on ? "On" : "Off");
        vright = g->right - w - 10.0f * k;
        lim = vright;
        break;
      }
      case GTAVI_ITEM_SLIDER: {
        // The label and its tag (BETA, a status) get their room first: the track shrinks (to a
        // minimum), then the value slot narrows from 88 ("12:00 pm") to what the value needs,
        // rather than clip the label or drop the tag.
        float label_end, vneed, s88;
        slider_needs(g, r, &label_end, &vneed, &s88);
        const float spare = g->right - s88 - GTAVI_HUD_RP_LABEL_GAP * k - 56.0f * k - label_end;
        float slot = spare >= 0.0f ? s88 : clampf(s88 + spare, vneed, s88);
        float tw =
            clampf(g->right - slot - GTAVI_HUD_RP_LABEL_GAP * k - label_end, 56.0f * k, 112.0f * k);
        if (g->sl_tw > 0.0f &&
            g->right - g->sl_slot - GTAVI_HUD_RP_LABEL_GAP * k - label_end >= g->sl_tw) {
          slot = g->sl_slot;  // the page's shared column (align_sliders)
          tw = g->sl_tw;
        }
        const float th = 4.0f * k;
        const float tr = g->right - slot - GTAVI_HUD_RP_LABEL_GAP * k;
        const float tl = tr - tw;
        const float f = r->frac < 0 ? 0.0f : r->frac / 10000.0f;
        if (r->track != GTAVI_TRACK_PLAIN) {
          // Gradient track (colour editing): 12 steps from the near end to the far end, a little
          // taller so the colours read; the handle marks the value.
          const float gh = 6.0f * k;
          const uint32_t far_end = r->rgb;
          const uint32_t near_end = r->track == GTAVI_TRACK_BRIGHTNESS
                                        ? 0x000000u
                                        : mix_rgb(far_end, 0x808080u, 256);  // grey for saturation
          for (int i = 0; i < 12; ++i) {
            const uint32_t c = r->track == GTAVI_TRACK_HUE
                                   ? hue_rgb(i * 30 + 15)
                                   : mix_rgb(near_end, far_end, i * 256 / 11);
            g_fill(p, gx, c, 1.0);
            g_rect(p, gx, tl + tw * i / 12.0f, yc - gh * 0.5f, tw / 12.0f + 0.5f, gh);
            g_end(p, gx);
          }
        } else {
          filled_rrect(p, gx, sel ? t->text_sel : t->control, sel ? 0.25 * dim : 0.7 * dim, tl,
                       yc - th * 0.5f, tw, th, th * 0.5f);
          if (f > 0) {
            filled_rrect(p, gx, lit, dim, tl, yc - th * 0.5f, tw * f, th, th * 0.5f);
          }
        }
        // The edge parts the handle from the bar: never in the handle's own colour.
        const uint8_t* edge =
            sel && gtavi_hud_contrast(t->bg, t->text_sel) < 150 ? p->tok.under_sel : t->bg;
        g_line(p, gx, 1.5f * k, rgb(edge), dim);
        filled_rrect(p, gx, sel ? t->text_sel : t->handle, sel ? dim : 0.85 * dim,
                     tl + tw * f - 3.0f * k, yc - 8.0f * k, 6.0f * k, 16.0f * k, 3.0f * k);
        g_noline(p, gx);
        lim = tl - GTAVI_HUD_RP_LABEL_GAP * k;
        break;
      }
      case GTAVI_ITEM_STEPPER: {
        const float a = GTAVI_HUD_RP_ARROW * k;
        // The value's right edge; the arrow slots are always reserved.
        vright = g->right - a - GTAVI_HUD_RP_ARROW_GAP * k;
        const float cw =
            r->chip ? 40.0f * k : 0.0f;  // a proposed colour's chip, left of the arrows
        slot = value_slot(g, r, vright - GTAVI_HUD_RP_ARROW_GAP * k - a - cw);
        if (sel && !off) {
          draw_value_chevrons(p, g, t, r->state, yc, a, vright, slot);
        }
        lim = vright - slot - GTAVI_HUD_RP_ARROW_GAP * k - a - GTAVI_HUD_RP_LABEL_GAP * k;
        if (r->chip) {
          chip(p, gx, lim - GTAVI_HUD_RP_CHIP_SMALL_W * k, yc - 0.5f * GTAVI_HUD_RP_CHIP_H * k,
               GTAVI_HUD_RP_CHIP_SMALL_W * k, GTAVI_HUD_RP_CHIP_H * k, r->rgb, r->chip, t->text_dim,
               k);
          lim -= cw;
        }
        break;
      }
      case GTAVI_ITEM_COLOR:
        chip(p, gx, g->right - GTAVI_HUD_RP_CHIP_W * k, yc - 0.5f * GTAVI_HUD_RP_CHIP_H * k,
             GTAVI_HUD_RP_CHIP_W * k, GTAVI_HUD_RP_CHIP_H * k, r->rgb, 1, t->text_dim, k);
        vright = g->right - 44.0f * k;
        lim = vright - 80.0f * k;
        break;
      case GTAVI_ITEM_INFO:
        if (r->chip) {
          chip(p, gx, g->right - GTAVI_HUD_RP_CHIP_W * k, yc - 0.5f * GTAVI_HUD_RP_CHIP_H * k,
               GTAVI_HUD_RP_CHIP_W * k, GTAVI_HUD_RP_CHIP_H * k, r->rgb, r->chip, t->text_dim, k);
          vright = g->right - 44.0f * k;
        }
        break;
      case GTAVI_ITEM_SUBMENU:
        chevron(p, gx, g->right - 6.0f * k, yc, 12.0f * k, 1, 2.0f * k,
                sel ? t->text_sel : t->text_dim, dim);
        vright = g->right - 24.0f * k;  // a note (e.g. a count) sits left of the chevron
        if (r->chip) {  // an entry's colour (a saved build's paint): left of the chevron
          chip(p, gx, vright - GTAVI_HUD_RP_CHIP_W * k, yc - 0.5f * GTAVI_HUD_RP_CHIP_H * k,
               GTAVI_HUD_RP_CHIP_W * k, GTAVI_HUD_RP_CHIP_H * k, r->rgb, r->chip, t->text_dim, k);
          vright -= 44.0f * k;
        }
        lim = vright;
        break;
      case GTAVI_ITEM_ACTION:
        if (r->state & GTAVI_ROW_PARAM) {
          // Parameterized action: the proposed value between arrows (like a selector); Cross
          // fires it (the hint says so). Arrow slots are always reserved: no shift on focus.
          const float a = GTAVI_HUD_RP_ARROW * k;
          vright = g->right - a - GTAVI_HUD_RP_ARROW_GAP * k;
          const float cw = r->chip ? 40.0f * k : 0.0f;  // the proposed colour's chip (a palette)
          slot = value_slot(g, r, vright - GTAVI_HUD_RP_ARROW_GAP * k - a - cw);
          if (sel && !s->confirm) {
            draw_value_chevrons(p, g, t, r->state, yc, a, vright, slot);
          }
          lim = vright - slot - GTAVI_HUD_RP_ARROW_GAP * k - a - GTAVI_HUD_RP_LABEL_GAP * k;
          if (r->chip) {
            chip(p, gx, lim - GTAVI_HUD_RP_CHIP_SMALL_W * k, yc - 0.5f * GTAVI_HUD_RP_CHIP_H * k,
                 GTAVI_HUD_RP_CHIP_SMALL_W * k, GTAVI_HUD_RP_CHIP_H * k, r->rgb, r->chip,
                 t->text_dim, k);
            lim -= cw;
          }
        } else if (sel && !s->confirm) {  // while asking, the buttons below carry the choice
          glyph(p, gx, GTAVI_GLYPH_CROSS, g->right - 10.0f * k, yc, 20.0f * k, t->text_sel);
          lim = g->right - 32.0f * k;
          vright = lim;  // a note stays clear of the glyph
        }
        if (r->chip && !(r->state & GTAVI_ROW_PARAM)) {
          // A palette entry's colour: left of the glyph's slot, which is kept whether or not the
          // row is selected, so the chip never moves on focus.
          chip(p, gx, g->right - 66.0f * k, yc - 0.5f * GTAVI_HUD_RP_CHIP_H * k,
               GTAVI_HUD_RP_CHIP_W * k, GTAVI_HUD_RP_CHIP_H * k, r->rgb, r->chip, t->text_dim, k);
          lim = g->right - 76.0f * k;
          vright = lim;
        }
        break;
      default:
        break;
    }
  if (keep_text) return lim;
  const float lim_bare = lim;  // the room before the value
  if (value[0] && r->kind != GTAVI_ITEM_SECTION) {
    const int centred = (r->kind == GTAVI_ITEM_STEPPER || (r->state & GTAVI_ROW_PARAM)) && !off;
    const float vw = centred ? slot : value_field(g, r, vright);
    const char* align = centred ? "center" : "right";
    tf_line(p, &p->t_value[j], value, 0, align, p->font_body, vsize, vc, vright - vw,
            yc - vsize * 0.62f, vw, vsize * 1.3f);
    if (r->kind == GTAVI_ITEM_INFO || r->kind == GTAVI_ITEM_SUBMENU ||
        r->kind == GTAVI_ITEM_COLOR || r->kind == GTAVI_ITEM_TOGGLE ||
        (r->kind == GTAVI_ITEM_ACTION && !(r->state & GTAVI_ROW_PARAM)) || off) {
      float used = (float)gtavi_sf_get_number(&p->sf, &p->t_value[j], "textWidth", vw);
      // Slightly too long for the widened field: set it up to 15 % smaller, whole (no cut), on
      // the same centre line. Only an overflowing row costs the extra calls.
      if (used > vw + 1.0f && !centred && used * GTAVI_HUD_VALUE_SHRINK_MIN <= vw - 1.0f) {
        const float fs = vsize * (vw - 1.0f) / used;
        tf_line(p, &p->t_value[j], value, 0, align, p->font_body, fs, vc, vright - vw,
                yc - fs * 0.62f, vw, fs * 1.3f);
        used = (float)gtavi_sf_get_number(&p->sf, &p->t_value[j], "textWidth", vw);
      }
      // Still too long: the selected row scrolls its whole value (Motion Full; marquee_set), the
      // others are cut with an ellipsis. A selected row's description also leads with the whole
      // value.
      if (used > vw + 1.0f && !centred && sel && t->motion == 0) {
        marquee_set(p, r, j, value, vc, vsize, vright - vw, yc, vw, used);
        used = vw;
      } else if (used > vw + 1.0f && !centred) {
        used = cut_to_fit(p, &p->t_value[j], value, align, p->font_body, vsize, vc, vright - vw,
                          yc - vsize * 0.62f, vw, used);
        if (sel) {
          gtavi_str_copy(p->cut_value, (int)sizeof(p->cut_value), value);
          p->cut_sel = 1;
        }
      }
      lim = vright - used - GTAVI_HUD_RP_LABEL_GAP * k;
    } else if (centred && str_chars(value, GTAVI_SCENE_VALUE) * GTAVI_HUD_EM * vsize > vw * 0.8f) {
      // A centred value longer than its slot is cut with an ellipsis; slot and arrows do not move,
      // and the selected row's description leads with the whole value. It is measured only when the
      // estimate comes near the slot, so other rows cost no extra call.
      const float used = (float)gtavi_sf_get_number(&p->sf, &p->t_value[j], "textWidth", vw);
      if (used > vw + 1.0f) {
        cut_to_fit(p, &p->t_value[j], value, align, p->font_body, vsize, vc, vright - vw,
                   yc - vsize * 0.62f, vw, used);
        if (sel) {
          gtavi_str_copy(p->cut_value, (int)sizeof(p->cut_value), value);
          p->cut_sel = 1;
        }
      }
    }
  } else {
    gtavi_sf_set_string(&p->sf, &p->t_value[j], "htmlText", "");
  }
  // Read-only meter (e.g. health): a short bar in the row's tone, left of the value. The value
  // text stays, so colour is never the only signal.
  if ((r->state & GTAVI_ROW_METER) && !off) {
    const float mw = 72.0f * k, mh = 4.0f * k;
    const float mr = lim, ml = mr - mw;
    const uint8_t* tone = p->tok.tone[r->tone < GTAVI_TONE_COUNT ? r->tone : 0];
    const float f = r->frac < 0 ? 0.0f : r->frac / 10000.0f;
    filled_rrect(p, gx, t->control, 0.45, ml, yc - mh * 0.5f, mw, mh, mh * 0.5f);
    if (f > 0) {
      filled_rrect(p, gx, tone, 1.0, ml, yc - mh * 0.5f, mw * f, mh, mh * 0.5f);
    }
    lim = ml - GTAVI_HUD_RP_LABEL_GAP * k;
  }
  lim = draw_tag(p, t, g, r, j, yc, lim);
  // A note that gives way (GTAVI_ITEM_NOTE_YIELDS) is not shown beside a label it would cut. The
  // tag then goes where the note was, and the selected row's description leads with the note. A
  // state (ACTIVE, Current, a counter) is never such a note.
  if ((r->xstate & GTAVI_ROWX_NOTE_YIELDS) && value == r->value && value[0] &&
      !(r->state & GTAVI_ROW_METER) && !label_fits(p, t, g, r, j, lim)) {
    gtavi_sf_set_string(&p->sf, &p->t_value[j], "htmlText", "");
    if (p->mq_j == j) {
      p->mq_j = -1;  // nothing left to scroll
    }
    if (sel) {
      gtavi_str_copy(p->cut_value, (int)sizeof(p->cut_value), value);
      p->cut_sel = 1;
    }
    lim = draw_tag(p, t, g, r, j, yc, lim_bare);
  }
  // Known progress: a hairline bar along the bottom of the row (the "42%" tag says it in text).
  if (r->status == GTAVI_STATUS_LOADING && r->progress >= 0) {
    const float bx = g->label_x;
    const float bw = g->right - bx;
    const float by = g->ry[j] + g->rh[j] - 4.0f * k;
    filled_rect(p, gx, t->control, bx, by, bw, 2.0f * k);
    filled_rect(p, gx, t->accent, bx, by, bw * r->progress / 1000.0f, 2.0f * k);
  }
  return lim;
}

GTAVI_SHARED void draw_selection(gtavi_hud_presenter* p, const gtavi_scene* s, const geom* g) {
  const gtavi_menu_theme* t = &s->theme;
  const gtavi_sf_value* gx = &p->g_sel_gfx;
  const float k = g->k;
  const float x = GTAVI_HUD_RP_SEL_INSET * k;
  const float w = g->w - 2 * x;
  const float h = g->row_h - 2.0f * k;
  const float r = 3.0f * k;
  g_clear(p, gx);
  filled_rrect(p, gx, t->sel_fill, alpha(t->sel_fill), x, 0, w, h, r);
  if (t->sel_style == 0) {  // a light inner outline
    g_line(p, gx, 2.0f * k, rgb(t->sel_line), 0.9 * alpha(t->sel_line));
    g_rrect(p, gx, x + k, k, w - 2 * k, h - 2 * k, r);
    g_noline(p, gx);
    // Soft accent glow hugging the top edge.
    for (int i = 0; i < 4; ++i) {
      g_fill(p, gx, rgb(p->tok.glow), 0.07 * alpha(p->tok.glow) * (4 - i));
      g_rrect(p, gx, x + 6.0f * k + i * 10.0f * k, 2.0f * k, w - 12.0f * k - i * 20.0f * k,
              3.0f * k, 1.5f * k);
      g_end(p, gx);
    }
  } else if (t->sel_style == 2) {  // accent bar
    filled_rrect(p, gx, p->tok.sel_bar, alpha(p->tok.sel_bar), x + 2.0f * k, 6.0f * k, 3.0f * k,
                 h - 12.0f * k, 1.5f * k);
  }
}
