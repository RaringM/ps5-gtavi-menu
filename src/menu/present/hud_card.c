// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) RaringM
// The detail card: its clips, its picture and its drawing.

#include "hud_internal.h"

// ---------------------------------------------------------------- detail card

static int build_detail(gtavi_hud_presenter* p) {
  const uint32_t calls0 = p->sf.calls;
  int ok =
      create_child(p, &p->d_panel, "flash.display.Sprite", &p->panel) &&
      create_shape_in(p, &p->g_det, &p->g_det_gfx, &p->d_panel) &&
      create_text_in(p, &p->t_dtitle, &p->d_panel) && create_text_in(p, &p->t_dsub, &p->d_panel) &&
      create_text_in(p, &p->t_dbody, &p->d_panel) && create_text_in(p, &p->t_dpic, &p->d_panel);
  for (int i = 0; ok && i < GTAVI_DETAIL_FIELDS; ++i) {
    ok = create_text_in(p, &p->t_dlab[i], &p->d_panel) &&
         create_text_in(p, &p->t_dval[i], &p->d_panel);
  }
  if (!ok) {
    // What was built goes with the panel's release (it is in the handle list); this movie shows no
    // card.
    p->det_built = -1;
    return 0;
  }
  gtavi_sf_set_bool(&p->sf, &p->t_dbody, "wordWrap", 1);
  gtavi_sf_set_bool(&p->sf, &p->t_dbody, "multiline", 1);
  gtavi_sf_set_bool(&p->sf, &p->d_panel, "visible", 0);
  p->det_built = 1;
  p->calls_build += p->sf.calls - calls0;
  return 1;
}

__attribute__((noinline)) GTAVI_SHARED uint32_t fnv(uint32_t h, const void* data, unsigned n) {
  const uint8_t* b = (const uint8_t*)data;
  for (unsigned i = 0; i < n; ++i) {
    h = (h ^ b[i]) * 16777619u;
  }
  return h;
}

// Publish (or withdraw, ready 0) the card's picture frame for the worker (seqlock write).
GTAVI_SHARED void picture_publish(gtavi_hud_presenter* p, uint32_t ready, uint64_t key, float x,
                                  float y, float w, float h) {
  gtavi_hud_picture* q = &p->picture;
  if (q->ready == ready && (!ready || (q->key == key && q->x == x && q->y == y && q->w == w))) {
    return;
  }
  q->seq++;
  __atomic_thread_fence(__ATOMIC_RELEASE);
  q->ready = ready;
  q->key = key;
  q->x = x;
  q->y = y;
  q->w = w;
  q->h = h;
  __atomic_thread_fence(__ATOMIC_RELEASE);
  q->seq++;
}

static void hide_detail(gtavi_hud_presenter* p) {
  picture_publish(p, 0, 0, 0, 0, 0, 0);
  if (p->det_shown) {
    gtavi_sf_set_bool(&p->sf, &p->d_panel, "visible", 0);
    p->det_shown = 0;
    p->det_key = 0;
  }
}

GTAVI_SHARED void draw_detail(gtavi_hud_presenter* p, const gtavi_scene* s, const geom* g) {
  const gtavi_menu_theme* t = &s->theme;
  const int mode = (uint32_t)t->detail_mode <= 3u ? t->detail_mode : 0;
  if (!s->detail_on || mode == 3 || p->det_built < 0) {
    hide_detail(p);
    return;
  }
  const float k = g->k;
  const float gap = GTAVI_HUD_RP_GAP * k;
  ovl_plan o;
  plan_overlays(p, s, g, &o);
  const int left = o.card_left;
  const float dw = o.card_w;
  if (dw <= 0.0f) {
    hide_detail(p);  // no side has room: the description still carries the essentials
    return;
  }
  const gtavi_detail* d = &s->detail;
  uint32_t key = fnv(2166136261u, d, sizeof(*d));
  key = fnv(key, &s->language, sizeof(s->language));  // status and preview text
  const float place[7] = {g->k, g->ts, g->x, g->y, g->w, dw, o.card_floor};  // (not all of geom)
  key = fnv(key, place, sizeof(place));
  key = fnv(key, &left, sizeof(left));
  key = fnv(key, t, sizeof(*t));
  if (key && p->det_shown && key == p->det_key) {
    return;  // same card in the same place: no engine calls
  }
  if (!p->det_built && !build_detail(p)) {
    return;
  }
  const uint32_t calls0 = p->sf.calls;
  const float ts = g->ts;
  const float pad = GTAVI_HUD_RP_INSET * k;
  const float inner = dw - 2.0f * pad;
  float y = 10.0f * k;

  // Header: title (accent, condensed) and subtitle; a card of several pages keeps room at the top
  // right for its dots and the R3 glyph, as the game's own vehicle card draws them.
  const float tsize = GTAVI_HUD_TS_OVERLAY_TITLE * k * ts;
  const float ssize = GTAVI_HUD_TS_CAPTION * k * ts;
  const int npages = d->pages > 1 ? (d->pages > 8 ? 8 : d->pages) : 0;
  const float dots_w = npages ? npages * 14.0f * k + 30.0f * k : 0.0f;
  tf_line(p, &p->t_dtitle, d->title, 1, "left", p->font_head, tsize, p->tok.title, pad, y,
          inner - dots_w, tsize * 1.35f);
  y += tsize * 1.25f;
  tf_line(p, &p->t_dsub, d->subtitle, 1, "left", p->font_head, ssize, t->text_dim, pad, y, inner,
          ssize * 1.4f);
  y += d->subtitle[0] ? ssize * 1.5f : 0.0f;
  const float head_h = y + 6.0f * k;
  y = head_h + 10.0f * k;

  // The place for a picture (a vehicle preview): a frame of the picture's shape across the card,
  // with its state in words while loading or missing, and clear when READY, where the worker draws
  // the texture. A card too tall for its column takes a smaller picture (second pass, det_pic_cap),
  // narrower and centred. The text never shrinks, because the player chose its size.
  const int pic = d->picture_state != GTAVI_PICTURE_NONE;
  const float pic_y = y;
  const float aspect = d->picture_aspect10 ? d->picture_aspect10 / 10.0f : 2.0f;
  const float pic_full = pic ? inner / aspect : 0;
  const float pic_h = p->det_pic_cap > 0 && pic_full > p->det_pic_cap ? p->det_pic_cap : pic_full;
  const float pic_w = pic_h * aspect;
  const float pic_x = pad + (inner - pic_w) * 0.5f;
  tf_line(p, &p->t_dpic,
          d->picture_state == GTAVI_PICTURE_LOADING  ? tr("Loading preview")
          : d->picture_state == GTAVI_PICTURE_FAILED ? tr("No preview")
                                                     : "",
          0, "center", p->font_body, GTAVI_HUD_TS_OVERLAY_BODY * k * ts, t->text_dim, pic_x,
          pic_y + pic_h * 0.5f - 11.0f * k * ts, pic_w, 22.0f * k * ts);
  if (pic) {
    y += pic_h + 10.0f * k;
  }

  // Colour strip: a thin palette preview, or a picker's taller chips (the proposal raised and
  // outlined, the colour on the subject checked) like the game's own respray strip.
  const int pick = d->swatch_sel && d->swatch_sel <= d->swatch_count;
  const float sw_lift = pick ? 4.0f * k : 0.0f;
  const float sw_y = y + sw_lift;
  const float sw_h = (pick ? 34.0f : 18.0f) * k;
  if (d->swatch_count) {
    y += sw_h + 2.0f * sw_lift + 12.0f * k;
  }

  // Fields: label left (dim), value right. A meter is laid out as the game's own vehicle cards
  // draw ratings: label and value on one line, a full-width bar under
  // them with a tick at the fill, in a slightly taller row.
  const float fsize = GTAVI_HUD_TS_OVERLAY * k * ts;
  float frow = 30.0f * k * ts;
  frow = frow < 26.0f * k ? 26.0f * k : frow;
  const float mrow = 10.0f * k * ts;  // the meter bar's extra height
  float field_top[GTAVI_DETAIL_FIELDS];
  const int nf = d->field_count;
  for (int i = 0; i < GTAVI_DETAIL_FIELDS; ++i) {
    if (i >= nf) {
      if (i < p->det_fields) {
        gtavi_sf_set_string(&p->sf, &p->t_dlab[i], "htmlText", "");
        gtavi_sf_set_string(&p->sf, &p->t_dval[i], "htmlText", "");
      }
      continue;
    }
    field_top[i] = y;
    const float fy = y + frow * 0.5f - fsize * 0.62f;
    tf_line(p, &p->t_dlab[i], d->fields[i].label, 0, "left", p->font_body, fsize, t->text_dim, pad,
            fy, inner * 0.55f, fsize * 1.3f);
    tf_line(p, &p->t_dval[i], d->fields[i].value, 0, "right", p->font_body, fsize, t->text,
            pad + inner * 0.35f, fy, inner * 0.65f, fsize * 1.3f);
    y += frow + (d->fields[i].frac >= 0 ? mrow : 0.0f);
  }
  p->det_fields = nf;
  if (nf) {
    y += 8.0f * k;
  }

  // The body, or the loading or error text with a word before it that says so.
  const float bsize = GTAVI_HUD_TS_OVERLAY_BODY * k * ts;
  float body_h = 0;
  if (d->body[0] || d->state != GTAVI_DETAIL_READY) {
    html_out o = {p->html, (int)sizeof(p->html), 0};
    h_open(&o, "left", p->font_body, bsize, t->text);
    if (d->state != GTAVI_DETAIL_READY) {
      h_put(&o, "<font face=\"");
      h_put(&o, p->font_head);
      uint8_t ink[4];
      gtavi_hud_readable(d->state == GTAVI_DETAIL_ERROR ? p->tok.warn : t->text_dim, p->tok.under,
                         ink);
      h_put(&o, "\" color=\"");
      h_hex(&o, rgb(ink));
      h_put(&o, "\">");
      h_text(&o, tr(d->state == GTAVI_DETAIL_ERROR ? "UNAVAILABLE" : "LOADING"), 0, 0);
      h_put(&o, "</font>  ");
    }
    h_text(&o, d->body, 0, p->font_bold);
    h_close(&o);
    int chars = 0;
    while (chars < GTAVI_DETAIL_BODY && d->body[chars]) {
      ++chars;
    }
    int lines = inner > 0 ? (int)((chars + 12) * GTAVI_HUD_EM * bsize / inner) + 1 : 2;
    lines = lines > 5 ? 5 : lines;
    body_h = lines * 22.0f * k * ts;
    tf_set(p, &p->t_dbody, p->html, pad, y, inner, body_h + 4.0f * k);
    const float th = (float)gtavi_sf_get_number(&p->sf, &p->t_dbody, "textHeight", 0.0);
    if (th > 0 && th < body_h * 2.0f) {
      body_h = th;  // fit the card to the measured text (the estimate is only a first guess)
      gtavi_sf_set_number(&p->sf, &p->t_dbody, "height", body_h + 4.0f * k);
    }
    y += body_h;
  } else {
    gtavi_sf_set_string(&p->sf, &p->t_dbody, "htmlText", "");
  }
  const float dh = y + 10.0f * k + pad;  // (the TextField's gutters and the last line's descent)

  // Background last (its Shape is beneath the texts): surface, header band, keyline, swatches,
  // field separators and meters.
  const gtavi_sf_value* gx = &p->g_det_gfx;
  const float r = GTAVI_HUD_RP_RADIUS * k;
  g_clear(p, gx);
  filled_rrect(p, gx, p->tok.surface, alpha(p->tok.surface), 0, 0, dw, dh, r);
  if (t->header[3]) {
    filled_rrect(p, gx, t->header, alpha(t->header), 0, 0, dw, head_h, r);
    filled_rect(p, gx, t->header, 0, head_h - r, dw, r);
  }
  const float seg = inner / 8.0f;
  for (int i = 0; i < 8; ++i) {
    g_fill(p, gx, rgb(p->tok.keyline), 0.55 * alpha(p->tok.keyline) * (1.0 - i / 8.0));
    g_rect(p, gx, pad + i * seg, head_h - 2.5f * k, seg + 0.5f, 1.5f * k);
    g_end(p, gx);
  }
  if (npages) {  // page dots (the shown one filled) and the R3 glyph, right-aligned in the header
    const float gy = 10.0f * k + tsize * 0.55f;
    const float gr = 11.0f * k;
    glyph(p, gx, GTAVI_GLYPH_RSTICK, pad + inner - gr, gy, 2.0f * gr, t->text);
    for (int i = 0; i < npages; ++i) {
      const float cx = pad + inner - 2.0f * gr - 12.0f * k - (npages - 1 - i) * 14.0f * k;
      g_fill(p, gx, rgb(t->text), i == d->page ? 1.0 : 0.35);
      g_circle(p, gx, cx, gy, 4.0f * k);
      g_end(p, gx);
    }
  }
  if (pic) {  // the frame: a recessed well with a hairline, so an empty or loading slot reads
    filled_rrect(p, gx, p->tok.scroll_track, alpha(p->tok.scroll_track) * 1.5, pic_x, pic_y, pic_w,
                 pic_h, 3.0f * k);
    g_line(p, gx, 1.0f * k, rgb(t->separator), 0.8);
    g_rrect(p, gx, pic_x, pic_y, pic_w, pic_h, 3.0f * k);
    g_noline(p, gx);
  }
  if (d->swatch_count) {
    const float sgap = (pick ? 6.0f : 4.0f) * k;
    const float cw = (inner - sgap * (d->swatch_count - 1)) / d->swatch_count;
    for (int i = 0; i < d->swatch_count; ++i) {
      const uint32_t c = d->swatch[i];
      const float sx = pad + i * (cw + sgap);
      if (c & (GTAVI_COLOR_PENDING | GTAVI_COLOR_UNKNOWN)) {  // never filled: cannot pass for black
        chip(p, gx, sx, sw_y, cw, sw_h, 0, (c & GTAVI_COLOR_UNKNOWN) ? 3 : 2, t->separator, k);
        continue;
      }
      g_fill(p, gx, c, 1.0);
      if (pick && i + 1 == d->swatch_sel) {
        g_rrect(p, gx, sx - 2.0f * k, sw_y - sw_lift, cw + 4.0f * k, sw_h + 2.0f * sw_lift,
                3.0f * k);
      } else {
        g_rrect(p, gx, sx, sw_y, cw, sw_h, 2.0f * k);
      }
      g_end(p, gx);
    }
    // A hairline frame keeps dark swatches visible on a dark card.
    g_line(p, gx, 1.0f * k, rgb(t->separator), 0.8);
    for (int i = 0; i < d->swatch_count; ++i) {
      if (!(d->swatch[i] & (GTAVI_COLOR_PENDING | GTAVI_COLOR_UNKNOWN)) &&
          !(pick && i + 1 == d->swatch_sel)) {
        g_rrect(p, gx, pad + i * (cw + sgap), sw_y, cw, sw_h, 2.0f * k);
      }
    }
    g_noline(p, gx);
    if (pick) {
      // The proposal: a bright double outline (dark inside, text colour outside) that reads on
      // any colour, light or dark.
      const float sx = pad + (d->swatch_sel - 1) * (cw + sgap);
      g_line(p, gx, 1.5f * k, 0x101010u, 0.9);
      g_rrect(p, gx, sx - 0.5f * k, sw_y - sw_lift + 1.5f * k, cw + 1.0f * k,
              sw_h + 2.0f * sw_lift - 3.0f * k, 2.0f * k);
      g_line(p, gx, 2.5f * k, rgb(t->text), 1.0);
      g_rrect(p, gx, sx - 3.5f * k, sw_y - sw_lift - 1.5f * k, cw + 7.0f * k,
              sw_h + 2.0f * sw_lift + 3.0f * k, 4.0f * k);
      g_noline(p, gx);
      // The colour on the subject now: a check in a dark disc at the chip's lower right.
      for (int i = 0; i < d->swatch_count; ++i) {
        if (!(d->swatch_mark & (1u << i))) {
          continue;
        }
        const float r0 = 7.0f * k;
        const float cx = pad + i * (cw + sgap) + cw - r0 - 2.0f * k;
        const float cy = sw_y + sw_h - r0 - 2.0f * k;
        filled_rrect(p, gx, p->tok.surface, 0.92, cx - r0, cy - r0, 2.0f * r0, 2.0f * r0, r0);
        g_line(p, gx, 2.0f * k, rgb(t->text), 1.0);
        g_move(p, gx, cx - 3.5f * k, cy + 0.2f * k);
        g_to(p, gx, cx - 1.0f * k, cy + 2.8f * k);
        g_to(p, gx, cx + 3.8f * k, cy - 2.6f * k);
        g_noline(p, gx);
      }
    }
  }
  for (int i = 0; i < nf; ++i) {
    const float fy = field_top[i];
    if (t->separators && i > 0) {
      g_fill(p, gx, rgb(t->separator), (t->separators >= 2 ? 0.7 : 0.35) * alpha(t->separator));
      g_rect(p, gx, pad, fy, inner, 1.0f * k);
      g_end(p, gx);
    }
    if (d->fields[i].frac >= 0) {
      const float by = fy + frow + mrow * 0.5f - 6.0f * k;  // under the label and the value
      const float fill = inner * d->fields[i].frac / 10000.0f;
      const uint8_t* tone = d->fields[i].tone && d->fields[i].tone < GTAVI_TONE_COUNT
                                ? p->tok.tone[d->fields[i].tone]
                                : t->accent;
      filled_rrect(p, gx, p->tok.scroll_track, alpha(p->tok.scroll_track) * 2.0, pad, by, inner,
                   4.0f * k, 2.0f * k);
      filled_rrect(p, gx, tone, 1.0, pad, by, fill, 4.0f * k, 2.0f * k);
      filled_rect(p, gx, t->text, pad + fill - 1.0f * k, by - 3.0f * k, 2.0f * k, 10.0f * k);
    }
  }

  // Place it: beside the menu, top-aligned, raised above its column's floor (the bottom margin,
  // the minimap, an overlay or the notification band planned there) but never above the top margin.
  const float my = t->margin_y * p->stage_h;
  if (pic && p->det_pic_cap <= 0 && dh > o.card_floor - my + 0.5f) {
    // Taller than its column (the floor to the top margin): lay it out once more with a picture
    // short enough to fit, down to half its height; past that it rises to the top margin and the
    // overlay it covers yields (see the compromises).
    const float need = pic_full - (dh - (o.card_floor - my));
    p->det_pic_cap = need > pic_full * GTAVI_HUD_PIC_MIN ? need : pic_full * GTAVI_HUD_PIC_MIN;
    draw_detail(p, s, g);
    p->det_pic_cap = 0;
    return;
  }
  float dy = 0;
  if (g->y + dh > o.card_floor) {
    dy = o.card_floor - (g->y + dh);
  }
  if (g->y + dy < my) {
    dy = my - g->y;
  }
  const float card_x = left ? -gap - dw : g->w + gap;
  p->det_x0 = p->panel_x + card_x;
  p->det_y0 = p->panel_y + dy;
  p->det_x1 = p->det_x0 + dw;
  p->det_y1 = p->det_y0 + dh;
  gtavi_sf_set_number(&p->sf, &p->d_panel, "x", card_x);
  gtavi_sf_set_number(&p->sf, &p->d_panel, "y", dy);
  picture_publish(p, d->picture_state == GTAVI_PICTURE_READY, d->picture_key,
                  p->panel_x + card_x + pic_x, p->panel_y + dy + pic_y, pic_w, pic_h);
  if (!p->det_shown) {
    gtavi_sf_set_bool(&p->sf, &p->d_panel, "visible", 1);
    p->det_shown = 1;
  }
  p->det_key = key;
  p->calls_detail = p->sf.calls - calls0;
}
