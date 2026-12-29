// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) RaringM
// Draw a menu page into the HUD movie.

#include "hud_internal.h"

// A lead-in word of the description zone, in a colour that reads on it.
static void desc_lead(gtavi_hud_presenter* p, html_out* o, const uint8_t c[4], const char* word) {
  uint8_t ink[4];
  gtavi_hud_readable(c, p->tok.under_desc, ink);
  h_put(o, "<font face=\"");
  h_put(o, p->font_head);
  h_put(o, "\" color=\"");
  h_hex(o, rgb(ink));
  h_put(o, "\">");
  h_text(o, tr(word), 0, 0);
  h_put(o, "</font>  ");
}

// Keep the save warning after the path so dropping its oldest segments preserves the warning.
static void crumb_line(gtavi_hud_presenter* p, const gtavi_scene* s, const geom* g,
                       const char* crumb, float csize) {
  html_out o = {p->html, (int)sizeof(p->html), 0};
  h_open(&o, "left", p->font_head, csize, s->theme.text_dim);
  h_text(&o, crumb, 1, 0);
  if (s->session_only || s->save_status) {
    uint8_t ink[4];
    gtavi_hud_readable(p->tok.warn, p->tok.under_head, ink);
    h_put(&o, crumb[0] ? "   <font color=\"" : "<font color=\"");
    h_hex(&o, rgb(ink));
    h_put(&o, "\">");
    h_text(&o,
           tr(s->session_only                         ? "SESSION ONLY"
              : s->save_status == GTAVI_STATUS_FAILED ? "Save failed"
                                                      : "Save pending"),
           0, 0);
    h_put(&o, "</font>");
  }
  h_close(&o);
  tf_set(p, &p->t_crumb, p->html, g->left, GTAVI_HUD_RP_CRUMB_TOP * g->k, g->right - g->left,
         csize * 1.4f);
}

static const uint8_t* button_contrast(const uint8_t* bg) {
  static const uint8_t black[4] = {0, 0, 0, 255};
  static const uint8_t white[4] = {255, 255, 255, 255};
  return gtavi_hud_contrast(black, bg) > gtavi_hud_contrast(white, bg) ? black : white;
}

// The footer's buttons by weight: Cross and Circle lead, the arrows and sticks come next, and the
// rest (Square, and the labels that name their own buttons) stay quiet.
static const uint8_t* hint_color(const gtavi_hud_presenter* p, const gtavi_menu_theme* t,
                                 uint8_t button) {
  switch (button) {
    case GTAVI_GLYPH_CROSS:
    case GTAVI_GLYPH_CIRCLE:
      return p->tok.hint_lead;
    case GTAVI_GLYPH_DPAD_LR:
    case GTAVI_GLYPH_DPAD_UD:
    case GTAVI_GLYPH_DPAD:
    case GTAVI_GLYPH_LSTICK:
    case GTAVI_GLYPH_RSTICK:
      return t->text_dim;
    default:
      return p->tok.hint_quiet;
  }
}

static void draw_crumb(gtavi_hud_presenter* p, const gtavi_scene* s, const geom* g) {
  const float k = g->k;
  const float csize = GTAVI_HUD_TS_CAPTION * k * g->ts;
  crumb_line(p, s, g, s->crumb, csize);
  // A deep path keeps its last segments: drop the oldest ones behind "..." until it fits. The
  // save warning stays: with no segment left that fits beside it, it is shown alone.
  if (s->crumb[0] &&
      gtavi_sf_get_number(&p->sf, &p->t_crumb, "textWidth", 0.0) > g->right - g->left) {
    int fits = 0;
    const char* tail = s->crumb;
    for (int guard = 0; guard < 8; ++guard) {
      const char* next = tail;
      while (*next && !(next[0] == ' ' && next[1] == '>' && next[2] == ' ')) {
        ++next;
      }
      if (!*next) {
        break;
      }
      tail = next + 3;
      char buf[GTAVI_SCENE_CRUMB + 8];
      int n = gtavi_str_copy(buf, (int)sizeof(buf), "... > ");
      gtavi_str_copy(buf + n, (int)sizeof(buf) - n, tail);
      crumb_line(p, s, g, buf, csize);
      if (gtavi_sf_get_number(&p->sf, &p->t_crumb, "textWidth", 0.0) <= g->right - g->left) {
        fits = 1;
        break;
      }
    }
    if (!fits && (s->session_only || s->save_status)) {
      crumb_line(p, s, g, "", csize);
    }
  }
}

static void draw_title(gtavi_hud_presenter* p, const gtavi_scene* s, const geom* g, int same) {
  const gtavi_menu_theme* t = &s->theme;
  const float k = g->k;
  const float tsize = GTAVI_HUD_TS_TITLE * k * g->ts;
  const float nsize = GTAVI_HUD_TS_COUNTER * k * g->ts;
  char count[24] = {0};
  if (t->counter && s->sel_total > 1) {
    gtavi_format_opts fo = {0};
    int n = gtavi_format_number(count, sizeof(count), s->sel_ordinal, GTAVI_FMT_INT, 0, 0, &fo);
    n += gtavi_str_copy(count + n, (int)sizeof(count) - n, " / ");
    gtavi_format_number(count + n, (int)sizeof(count) - n, s->sel_total, GTAVI_FMT_INT, 0, 0, &fo);
  }
  tf_line(p, &p->t_count, count, 0, "right", p->font_digits, nsize, t->text_dim,
          g->right - 120.0f * k, GTAVI_HUD_RP_TITLE_BASE * k + g->head_x - nsize, 120.0f * k,
          nsize * 1.4f);
  if (same && gtavi_str_eq(s->title, p->cur.title)) return;
  tf_line(p, &p->t_title, s->title, 1, "left", p->font_head, tsize, p->tok.title, g->left,
          GTAVI_HUD_RP_TITLE_BASE * k + g->head_x - tsize, g->right - g->left - 130.0f * k,
          tsize * 1.35f);
}

static void draw_heading(gtavi_hud_presenter* p, const gtavi_scene* s, const geom* g, int j) {
  const gtavi_menu_theme* t = &s->theme;
  const float k = g->k;
  const gtavi_scene_row* r = &s->rows[j];
  const float y0 = g->ry[j];
  const float rh = g->rh[j];
  // One shared heading component, three styles: centred between rules fading toward the
  // edges (default), left-aligned with a trailing rule, or plain text.
  const int style = (uint32_t)t->section_style <= 2u ? t->section_style : 0;
  const float ssize = GTAVI_HUD_TS_SECTION * k * g->ts;
  const float ry = y0 + rh * 0.5f;
  tf_line(p, &p->t_label[j], r->label, 1, style == 0 ? "center" : "left", p->font_head, ssize,
          t->text_dim, g->left, ry - ssize * 0.62f, g->right - g->left, ssize * 1.4f);
  if (style != 2) {
    const float lw = (float)gtavi_sf_get_number(&p->sf, &p->t_label[j], "textWidth", 80.0f * k);
    const float gap = 12.0f * k;
    const float cx = (g->left + g->right) * 0.5f;
    const float inner_l = style == 0 ? cx - lw * 0.5f - gap : g->left;
    const float inner_r = style == 0 ? cx + lw * 0.5f + gap : g->left + lw + gap;
    const float seg_l = (inner_l - g->left) / 6.0f;
    const float seg_r = (g->right - inner_r) / 6.0f;
    for (int i = 0; i < 6; ++i) {
      const double a = alpha(t->separator) * (1.0 - i / 6.0);  // brightest next to the text
      g_fill(p, &p->g_rows_gfx, rgb(t->separator), a);
      if (seg_l > 0) {
        g_rect(p, &p->g_rows_gfx, inner_l - (i + 1) * seg_l, ry, seg_l + 0.5f, 1.0f * k);
      }
      if (seg_r > 0) {
        g_rect(p, &p->g_rows_gfx, inner_r + i * seg_r - 0.5f, ry, seg_r + 0.5f, 1.0f * k);
      }
      g_end(p, &p->g_rows_gfx);
    }
  }
  gtavi_sf_set_string(&p->sf, &p->t_value[j], "htmlText", "");
  gtavi_sf_set_string(&p->sf, &p->t_aux[j], "htmlText", "");
}

static void draw_row(gtavi_hud_presenter* p, const gtavi_scene* s, const geom* g, int j,
                     int keep_text) {
  const gtavi_menu_theme* t = &s->theme;
  const float k = g->k;
  const gtavi_scene_row* r = &s->rows[j];
  const float y0 = g->ry[j];
  const float rh = g->rh[j];
  const int sel = (r->state & GTAVI_ROW_SELECTED) != 0;
  const float label_x = g->label_x;
  float lim = draw_control(p, s, g, j, keep_text);
  if (r->xstate & GTAVI_ROWX_FAVORITE) {  // a small star right of the label: the accent, or on
    // the selected row the selected text colour, as the row icon (else High Contrast's accent
    // star is lost on its white highlight)
    draw_icon(p, &p->g_rows_gfx, GTAVI_ICON_FAVORITES, lim - 8.0f * k, y0 + rh * 0.5f, 15.0f * k,
              sel ? t->text_sel : t->accent, 0.95);
    lim -= 22.0f * k;
  }
  const uint8_t* muted = sel ? p->tok.text_unavail_sel : p->tok.text_unavail;
  if (row_icon(s, r)) {
    const uint8_t* ic = (r->state & GTAVI_ROW_UNAVAILABLE) ? muted
                        : sel                              ? t->text_sel
                                                           : t->text_dim;
    draw_icon(p, &p->g_rows_gfx, r->icon, g->left + 10.0f * k, y0 + rh * 0.5f, 20.0f * k, ic, 0.95);
  }
  if (keep_text) return;
  const float lsize = GTAVI_HUD_TS_ROW * k * g->ts;
  const uint8_t* lc = (r->state & GTAVI_ROW_UNAVAILABLE) ? muted : (sel ? t->text_sel : t->text);
  const float lroom = lim - label_x, ly = y0 + rh * 0.5f - lsize * 0.62f;
  tf_line(p, &p->t_label[j], r->label, 0, "left", p->font_body, lsize, lc, label_x, ly, lroom,
          lsize * 1.3f);
  const float lused = (float)gtavi_sf_get_number(&p->sf, &p->t_label[j], "textWidth", 0.0);
  if (lused > lroom + 1.0f) {  // cut, and the selected row's description leads with it whole
    cut_to_fit(p, &p->t_label[j], r->label, "left", p->font_body, lsize, lc, label_x, ly, lroom,
               lused);
    if (sel) {
      gtavi_str_copy(p->cut_label, (int)sizeof(p->cut_label), r->label);
      p->cut_lsel = 1;
    }
  }
}

static int page_equal(const void* a, const void* b, unsigned size) {
  const uint8_t *x = a, *y = b;
  for (unsigned i = 0; i < size; ++i) {
    if (x[i] != y[i]) return 0;
  }
  return 1;
}

// A heading moves the rows below it. One icon indents the whole column.
static int same_window(const gtavi_hud_presenter* p, const gtavi_scene* s) {
  const gtavi_scene* old = &p->cur;
  if (!p->menu_key || old->page_id != s->page_id || old->depth != s->depth ||
      old->first_row != s->first_row || old->row_count != s->row_count ||
      old->language != s->language || old->confirm || s->confirm ||
      !page_equal(&old->theme, &s->theme, sizeof(s->theme)))
    return 0;
  for (int j = 0; j < s->row_count; ++j) {
    if (old->rows[j].kind != s->rows[j].kind ||
        row_icon(old, &old->rows[j]) != row_icon(s, &s->rows[j]))
      return 0;
  }
  return 1;
}

static int draw_rows(gtavi_hud_presenter* p, const gtavi_scene* s, geom* g, int same) {
  const gtavi_menu_theme* t = &s->theme;
  const float k = g->k;
  // Rows: separators and controls into one Shape, texts per row. When any visible row shows an
  // icon, every label on the page indents to one icon column, so text stays aligned.
  g_clear(p, &p->g_rows_gfx);
  p->cut_sel = 0;
  p->cut_lsel = 0;
  p->mq_last = p->mq_j;
  p->mq_j = -1;  // marquee_set claims it again if the selected row still overflows
  int page_icons = 0;
  for (int j = 0; j < s->row_count; ++j) {
    page_icons |= row_icon(s, &s->rows[j]);
  }
  const float label_x = g->left + (page_icons ? 30.0f * k : 0.0f);
  g->label_x = label_x;
  align_sliders(s, g);  // needs label_x
  int sel_j = -1;
  for (int j = 0; j < GTAVI_HUD_TEXT_ROWS; ++j) {
    if (j >= s->row_count) {
      if (same) break;
      gtavi_sf_set_string(&p->sf, &p->t_label[j], "htmlText", "");
      gtavi_sf_set_string(&p->sf, &p->t_value[j], "htmlText", "");
      gtavi_sf_set_string(&p->sf, &p->t_aux[j], "htmlText", "");
      continue;
    }
    const gtavi_scene_row* r = &s->rows[j];
    const float y0 = g->ry[j];
    const int sel = (r->state & GTAVI_ROW_SELECTED) != 0;
    const int prev_sel = j > 0 && (s->rows[j - 1].state & GTAVI_ROW_SELECTED);
    if (sel) {
      sel_j = j;
    }
    if (t->separators && j > 0 && !sel && !prev_sel && r->kind != GTAVI_ITEM_SECTION &&
        s->rows[j - 1].kind != GTAVI_ITEM_SECTION) {
      g_fill(p, &p->g_rows_gfx, rgb(t->separator),
             (t->separators >= 2 ? 0.7 : 0.35) * alpha(t->separator));
      g_rect(p, &p->g_rows_gfx, g->left, y0, g->right - g->left, 1.0f * k);
      g_end(p, &p->g_rows_gfx);
    }
    if (r->kind == GTAVI_ITEM_SECTION) {
      draw_heading(p, s, g, j);
    } else {
      // The shared shape was cleared, but each row owns its text. Selected text can scroll,
      // sliders share a column, and meters, stars and progress draw after text measurement.
      const int keep = same && !sel && r->kind != GTAVI_ITEM_SLIDER &&
                       !(r->state & GTAVI_ROW_METER) && !(r->xstate & GTAVI_ROWX_FAVORITE) &&
                       r->status != GTAVI_STATUS_LOADING &&
                       page_equal(r, &p->cur.rows[j], sizeof(*r));
      draw_row(p, s, g, j, keep);
    }
  }
  return sel_j;
}

static void draw_scrollbar(gtavi_hud_presenter* p, const gtavi_scene* s, const geom* g) {
  const float k = g->k;
  // Scrollbar in the right gutter when the page overflows.
  if (s->page_rows > s->row_count && s->row_count) {
    // The thumb is the visible window over the whole page (rows shown / rows on the page), at
    // the window's position: not the selection's index.
    const float top = g->list_top + 4.0f * k;
    const float len = g->list_h - 8.0f * k;
    const float th = clampf(len * s->row_count / s->page_rows, 18.0f * k, len);
    const float ty = top + (len - th) * s->first_row / (float)(s->page_rows - s->row_count);
    filled_rrect(p, &p->g_rows_gfx, p->tok.scroll_track, alpha(p->tok.scroll_track),
                 g->w - 5.0f * k, top, 2.0f * k, len, 1.0f * k);
    filled_rrect(p, &p->g_rows_gfx, p->tok.scroll_thumb, alpha(p->tok.scroll_thumb),
                 g->w - 5.0f * k, ty, 2.0f * k, th, 1.0f * k);
  }
}

static float draw_confirm(gtavi_hud_presenter* p, const gtavi_scene* s, const geom* g) {
  const gtavi_menu_theme* t = &s->theme;
  const float k = g->k;
  // Two buttons at the bottom right of the zone; focus = filled, the other outlined. A
  // destructive action draws the yes button in the danger colour.
  int destructive = 0;
  for (int j = 0; j < s->row_count; ++j) {
    if (s->rows[j].state & GTAVI_ROW_SELECTED) {
      destructive = (s->rows[j].state & GTAVI_ROW_DESTRUCTIVE) != 0;
    }
  }
  const float bh = 28.0f * k;
  const float bw = 112.0f * k;
  const float by = g->desc_top + g->desc_h - bh - 8.0f * k;
  const float bsize = GTAVI_HUD_TS_HINT * k * g->ts;
  static const char* const labels[2] = {"Cancel", "Confirm"};
  static const uint8_t black[4] = {0, 0, 0, 255};
  uint8_t zone[4];
  gtavi_hud_over(p->tok.surface, black, zone);
  gtavi_hud_over(p->tok.sunken, zone, zone);
  for (int b = 0; b < 2; ++b) {
    const float bx = g->right - (2 - b) * bw - (1 - b) * 8.0f * k;
    const int focus = s->confirm == (b ? GTAVI_CONFIRM_OK : GTAVI_CONFIRM_CANCEL);
    const uint8_t* tone = (b && destructive) ? p->tok.danger : t->sel_line;
    // Check the actual fill or stroke over the sunken panel. Leave room for rounding
    // and the luminance approximation around 3:1 for the edge and 4.5:1 for the text.
    const uint8_t paint[4] = {tone[0], tone[1], tone[2], focus ? 242 : 179};
    uint8_t drawn[4];
    gtavi_hud_over(paint, zone, drawn);
    double opacity = focus ? 0.95 : 0.7;
    const uint8_t* fill = drawn;
    if (gtavi_hud_contrast(drawn, zone) < 320) {
      tone = button_contrast(zone);
      opacity = 1.0;
      fill = tone;
    }
    const uint8_t* bg = focus ? fill : zone;
    const uint8_t* ink = focus ? t->bg : (b && destructive ? p->tok.danger : t->text);
    if (gtavi_hud_contrast(ink, bg) < 475) {
      ink = button_contrast(bg);
    }
    if (focus) {
      filled_rrect(p, &p->g_rows_gfx, tone, opacity, bx, by, bw, bh, 3.0f * k);
    } else {
      g_line(p, &p->g_rows_gfx, 1.5f * k, rgb(tone), opacity);
      g_rrect(p, &p->g_rows_gfx, bx, by, bw, bh, 3.0f * k);
      g_noline(p, &p->g_rows_gfx);
    }
    const char* word = b && s->confirm_verb[0] ? s->confirm_verb : tr(labels[b]);
    const float ty = by + bh * 0.5f - bsize * 0.62f;
    tf_line(p, &p->t_btn[b], word, 1, "center", p->font_head, bsize, ink, bx, ty, bw, bsize * 1.4f);
    if (b && s->confirm_verb[0]) {
      // The row's own word only when it measures, and fits clear of the button's edges.
      const double used = gtavi_sf_get_number(&p->sf, &p->t_btn[b], "textWidth", 0);
      if (!(used > 0 && used <= bw - 12.0f * k)) {
        tf_line(p, &p->t_btn[b], tr(labels[b]), 1, "center", p->font_head, bsize, ink, bx, ty, bw,
                bsize * 1.4f);
      }
    }
  }
  return by - g->desc_top - 12.0f * k;
}

static void draw_desc(gtavi_hud_presenter* p, const gtavi_scene* s, const geom* g, float text_h) {
  const gtavi_menu_theme* t = &s->theme;
  const float k = g->k;
  // Word wrap changes a line at a time. Try the actual minimum if the estimated size still
  // overflows.
  char desc_cut[GTAVI_SCENE_DESC + 4];
  const char* desc_text = s->desc;
  float dsize = GTAVI_HUD_TS_DESC * k * g->ts;
  const float min_size = dsize * GTAVI_HUD_DESC_SHRINK_MIN;
  for (int pass = 0; g->desc_h > 0 && pass < 4; ++pass) {
    html_out o = {p->html, (int)sizeof(p->html), 0};
    h_open(&o, "left", p->font_body, dsize, t->text);
    if (s->desc_unavailable && !s->desc_status) {
      desc_lead(p, &o, p->tok.warn, "UNAVAILABLE");
    } else if (s->desc_status > GTAVI_STATUS_NONE && s->desc_status <= GTAVI_STATUS_LAST) {
      // The operation's own reason, led by its state in the tag's colour.
      static const char* const lead[] = {0,          "PENDING", "FAILED",  "LOADING", "DONE",
                                         "CANCELED", "PARTIAL", "WAITING", "ACTIVE"};
      _Static_assert(sizeof(lead) / sizeof(lead[0]) == GTAVI_STATUS_LAST + 1, "a lead per state");
      const uint8_t* lc =
          s->desc_status == GTAVI_STATUS_FAILED ? p->tok.tone[GTAVI_TONE_DANGER]
          : (s->desc_status == GTAVI_STATUS_PENDING || s->desc_status == GTAVI_STATUS_PARTIAL ||
             s->desc_status == GTAVI_STATUS_WAITING)
              ? p->tok.tone[GTAVI_TONE_WARN]
          : (s->desc_status == GTAVI_STATUS_LOADING || s->desc_status == GTAVI_STATUS_ACTIVE)
              ? t->accent
          : s->desc_status == GTAVI_STATUS_DONE ? p->tok.tone[GTAVI_TONE_GOOD]
                                                : t->text_dim;
      desc_lead(p, &o, lc, lead[s->desc_status]);
    } else if (s->has_desc & GTAVI_SCENE_DESC_SESSION) {
      // In words, and apart from the reason of a lock.
      desc_lead(p, &o, p->tok.warn, "SESSION ONLY");
    }
    if (p->cut_lsel) {  // the selected row's whole label, which its row shows cut
      h_put(&o, "<font face=\"");
      h_put(&o, p->font_head);
      h_put(&o, "\">");
      h_text(&o, p->cut_label, 0, 0);
      h_put(&o, "</font>  ");
    }
    if (p->cut_sel) {  // the selected row's whole value, which its row shows cut
      h_put(&o, "<font face=\"");
      h_put(&o, p->font_head);
      h_put(&o, "\">");
      h_text(&o, p->cut_value, 0, 0);
      h_put(&o, "</font>  ");
    }
    h_text(&o, desc_text, 0, (s->has_desc & GTAVI_SCENE_DESC_DRAFT) ? 0 : p->font_bold);
    h_close(&o);
    tf_set(p, &p->t_desc, p->html, g->left, g->desc_top + 8.0f * k, g->right - g->left, text_h);
    const float th = (float)gtavi_sf_get_number(&p->sf, &p->t_desc, "textHeight", 0.0);
    if (th <= text_h + 2.0f * k) {
      break;
    }
    if (pass == 0) {
      // The estimate was short (a wider face or word wrap): grow this page's zone and re-apply.
      const int need = (int)((th - 4.0f * k) / (GTAVI_HUD_RP_DESC_LINE * k * g->ts)) + 1;
      // The zone stops at its cap: only what it can still grow asks for another apply.
      const int lines = need > GTAVI_HUD_DESC_LINES_MAX ? GTAVI_HUD_DESC_LINES_MAX : need;
      if (p->desc_page_id != s->page_id || p->desc_lines_min < lines) {
        p->desc_page_id = s->page_id;
        p->desc_lines_min = lines;
        p->applied_gen = 0;
      }
      if (need <= GTAVI_HUD_DESC_LINES_MAX) {
        break;  // the grown zone holds it from the next apply
      }
      // Wrapped text's height goes with the square of its size (narrower lines, fewer of them).
      float f = text_h > 0 ? sqrtf_approx(text_h / th) : GTAVI_HUD_DESC_SHRINK_MIN;
      dsize *= f < GTAVI_HUD_DESC_SHRINK_MIN ? GTAVI_HUD_DESC_SHRINK_MIN : (f > 0.99f ? 0.99f : f);
    } else if (dsize > min_size) {
      dsize = min_size;
    } else if (desc_text == s->desc) {
      // Still too tall at the smallest size: keep the share of it that fits, cut at a word.
      int len = 0;
      while (len < GTAVI_SCENE_DESC && s->desc[len]) {
        ++len;
      }
      int keep = (int)((float)len * (text_h / th) * 0.92f);
      keep = keep < 0 ? 0 : (keep > len ? len : keep);
      while (keep > 0 && s->desc[keep] != ' ') {
        --keep;  // a word boundary (never inside a UTF-8 character: a space is ASCII)
      }
      for (int i = 0; i < keep; ++i) {
        desc_cut[i] = s->desc[i];
      }
      desc_cut[keep] = 0;
      gtavi_str_copy(desc_cut + keep, (int)sizeof(desc_cut) - keep, "\xe2\x80\xa6");
      desc_text = desc_cut;
    } else {
      break;
    }
  }
  if (g->desc_h <= 0) {
    gtavi_sf_set_string(&p->sf, &p->t_desc, "htmlText", "");
  }
}

static void draw_hints(gtavi_hud_presenter* p, const gtavi_scene* s, const geom* g) {
  const gtavi_menu_theme* t = &s->theme;
  const float k = g->k;
  // Hints: LABEL + glyph pairs laid out from the right edge (the last hint is rightmost).
  g_clear(p, &p->g_hint_gfx);
  float x = g->right;
  const float hsize = GTAVI_HUD_TS_HINT * k * g->ts;
  const float gd = 20.0f * k;
  const float yc = g->foot_top + g->foot_h * 0.5f;
  for (int i = GTAVI_SCENE_HINTS - 1; i >= 0; --i) {
    if (i >= s->hint_count || g->foot_h <= 0) {
      gtavi_sf_set_string(&p->sf, &p->t_hint[i], "htmlText", "");
      continue;
    }
    // GLYPH_NONE: the label names the control ("L1/R1 Section") and takes the glyph's place.
    const float gw = s->hints[i].glyph ? gd + 6.0f * k : 0.0f;
    if (x - gw - 40.0f * k < g->left) {
      // No room left in the footer: drop this hint and every one to its left (the scene orders
      // hints by importance, least important first).
      for (int m = i; m >= 0; --m) {
        gtavi_sf_set_string(&p->sf, &p->t_hint[m], "htmlText", "");
      }
      break;
    }
    const uint8_t* ink = hint_color(p, t, s->hints[i].glyph);
    tf_line(p, &p->t_hint[i], s->hints[i].label, 1, "right", p->font_head, hsize, ink,
            x - gw - 160.0f * k, yc - hsize * 0.62f, 160.0f * k, hsize * 1.4f);
    const float lw = (float)gtavi_sf_get_number(&p->sf, &p->t_hint[i], "textWidth", 60.0f * k);
    if (x - gw - lw < g->left) {
      for (int m = i; m >= 0; --m) {
        gtavi_sf_set_string(&p->sf, &p->t_hint[m], "htmlText", "");
      }
      break;
    }
    if (s->hints[i].glyph) {
      glyph(p, &p->g_hint_gfx, s->hints[i].glyph, x - gd * 0.5f, yc, gd, ink);
      if (s->hints[i].glyph == GTAVI_GLYPH_CIRCLE && s->back_hold) {
        // Holding Circle closes the menu: a ring fills clockwise around its glyph, as the game's
        // own hold prompts do (5-degree steps; full when it closes).
        const int a1 = (int)s->back_hold * 360 / 255 / 5 * 5;
        if (a1 >= 5) {
          g_fill(p, &p->g_hint_gfx, rgb(t->accent), 1.0);
          wheel_segment(p, &p->g_hint_gfx, x - gd * 0.5f, yc, gd * 0.5f + 1.5f * k,
                        gd * 0.5f + 3.5f * k, 0, a1);
          g_end(p, &p->g_hint_gfx);
        }
      }
    }
    x -= gw + lw + 16.0f * k;
  }
}

GTAVI_SHARED void draw_page(gtavi_hud_presenter* p, const gtavi_scene* s) {
  const gtavi_menu_theme* t = &s->theme;
  geom g;
  compute_geom(p, s, &g);
  gtavi_hud_theme_derive(t, &p->tok);
  p->motion = (uint32_t)t->motion <= 2u ? t->motion : 0;
  const float k = g.k;
  const gtavi_scene* old = &p->cur;
  const int same = same_window(p, s);
  const int same_panel = same && p->panel_h == g.h && !!old->hint_count == !!s->hint_count;
  p->panel_h = g.h;
  p->panel_x = g.x;
  p->panel_y = g.y;
  gtavi_sf_set_number(&p->sf, &p->panel, "y", g.y);
  // x too, at the current point of the open slide: position, size, density and text size all
  // move the panel horizontally and must apply live, not only on the next open.
  {
    const float u = 1.0f - p->open_anim;
    const float e = 1.0f - u * u * u;
    const float slide = p->motion ? 0.0f : (1.0f - e) * 40.0f * (p->stage_h / 1080.0f);
    gtavi_sf_set_number(&p->sf, &p->panel, "x", p->panel_x + slide);
  }
  if (!same_panel || old->capture != s->capture) draw_back(p, s, &g);
  if (!same || old->session_only != s->session_only || old->save_status != s->save_status ||
      !gtavi_str_eq(old->crumb, s->crumb))
    draw_crumb(p, s, &g);
  draw_title(p, s, &g, same);
  const int sel_j = draw_rows(p, s, &g, same);
  draw_scrollbar(p, s, &g);

  // Selection.
  if (!same) draw_selection(p, s, &g);
  if (sel_j >= 0) {
    p->sel_target = g.ry[sel_j] + 1.0f * k;
    gtavi_sf_set_bool(&p->sf, &p->g_sel, "visible", 1);
  } else {
    gtavi_sf_set_bool(&p->sf, &p->g_sel, "visible", 0);
  }

  // Description (or the unavailable reason, or the confirmation question and its buttons).
  float text_h = g.desc_h - 12.0f * k;
  if (g.desc_h > 0 && s->confirm) {
    text_h = draw_confirm(p, s, &g);
  } else {
    gtavi_sf_set_string(&p->sf, &p->t_btn[0], "htmlText", "");
    gtavi_sf_set_string(&p->sf, &p->t_btn[1], "htmlText", "");
  }
  draw_desc(p, s, &g, text_h);
  if (!same_panel || old->hint_count != s->hint_count || old->back_hold != s->back_hold ||
      !page_equal(old->hints, s->hints, sizeof(s->hints)))
    draw_hints(p, s, &g);
  draw_detail(p, s, &g);
  p->updates++;
}
