// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) RaringM
// One frame's geometry (compute_geom) and the panel's background.

#include "hud_internal.h"

// ---------------------------------------------------------------- layout and drawing

GTAVI_SHARED void compute_geom(const gtavi_hud_presenter* p, const gtavi_scene* s, geom* g) {
  const gtavi_menu_theme* t = &s->theme;
  g->sl_slot = 0.0f;
  g->sl_tw = 0.0f;
  // Three independent axes: k (UI size: controls, insets, header) from scale100; text from the
  // body cap (text size x scale), written as rp * k * ts; row spacing from row_h (density x
  // scale), never below what the text needs.
  const float s1080 = p->stage_h / 1080.0f;
  const float scale = t->scale100 > 0 ? t->scale100 / 100.0f : 1.0f;
  g->k = s1080 * scale;
  const float cap_ratio = t->body.cap > 0 ? t->body.cap / 0.0150f : 1.0f;
  g->ts = cap_ratio / scale;
  float row = (t->row_h > 0 ? t->row_h : 0.034f) * p->stage_h;
  const float row_min = GTAVI_HUD_RP_ROW_MIN * s1080 * cap_ratio;
  row = row < row_min ? row_min : row;
  g->row_h = row;
  // Text above Medium grows the breadcrumb and the title, which share the band: lower the title
  // by what the two grew (GTAVI_HUD_HEAD_GROW per text-size step), so they never overlap.
  g->head_x = g->ts > 1.0f ? GTAVI_HUD_HEAD_GROW * (g->ts - 1.0f) * g->k : 0.0f;
  g->head_h = GTAVI_HUD_RP_HEAD * g->k + g->head_x;
  g->foot_h = s->hint_count && t->hints ? GTAVI_HUD_RP_FOOT * g->k : 0;
  // Width and column (gtavi_hud_panel_span). The panel keeps at least the default proportion of
  // width to text size, so larger text widens it instead of cutting labels. The column follows the
  // chosen position and Move Menu's offset, inside the horizontal safe zone.
  float span0, span1;
  gtavi_hud_panel_span(t, &span0, &span1);
  g->w = (span1 - span0) * p->stage_w;
  // The room for the description is set once per page, for the longest text the page may show there
  // (one line for short ones), and does not change while moving within the page. When a text turns
  // out longer on the console, the page's minimum grows (desc_lines_min, see draw_desc).
  g->desc_h = 0;
  // Modes: adaptive (per page), fixed (at least three lines), essential (ordinary descriptions
  // hidden, with room only for what the selected row has to say). desc_lines 0, an older way to
  // turn descriptions off, means essential, because a question is never hidden.
  const int mode = t->desc_lines <= 0 ? 2 : ((uint32_t)t->desc_mode <= 2u ? t->desc_mode : 0);
  // An operation's failure, partial result or wait is a result, not an optional description.
  const int op_note = s->desc_status == GTAVI_STATUS_FAILED ||
                      s->desc_status == GTAVI_STATUS_PARTIAL ||
                      s->desc_status == GTAVI_STATUS_WAITING;
  // A row's session-only mark is essential too.
  const int session = (s->has_desc & GTAVI_SCENE_DESC_SESSION) != 0;
  const int show = mode == 2 ? (s->confirm || s->desc_unavailable || op_note || session ||
                                (s->has_desc & (GTAVI_SCENE_DESC_DRAFT | GTAVI_SCENE_DESC_WARNING)))
                             : s->has_desc != 0;
  if (show) {
    const float text_w = g->w - 2.0f * GTAVI_HUD_RP_INSET * g->k;
    const float dsize = GTAVI_HUD_TS_DESC * g->k * g->ts;
    int chars = s->desc_max_chars;
    if (mode == 2) {
      chars = 0;
      while (chars < GTAVI_SCENE_DESC && s->desc[chars]) {
        ++chars;
      }
      chars += s->desc_unavailable ? 13
                                   : (op_note   ? 11
                                      : session ? str_chars(tr("SESSION ONLY"), 32) + 2
                                                : 0);
    }
    int lines = text_w > 0 ? (int)(chars * GTAVI_HUD_EM * dsize / text_w) + 1 : 2;
    if (p->desc_page_id == s->page_id && p->desc_lines_min > lines) {
      lines = p->desc_lines_min;
    }
    if (mode == 1 && lines < 3) {
      lines = 3;
    }
    lines = lines < 1 ? 1 : (lines > GTAVI_HUD_DESC_LINES_MAX ? GTAVI_HUD_DESC_LINES_MAX : lines);
    g->desc_h = (GTAVI_HUD_RP_DESC_PAD + lines * GTAVI_HUD_RP_DESC_LINE * g->ts +
                 (s->confirm ? GTAVI_HUD_RP_CONFIRM : 0.0f)) *
                g->k;
  }
  g->list_top = g->head_h + GTAVI_HUD_RP_LIST_PAD * g->k;
  float y = g->list_top;
  for (int j = 0; j < s->row_count && j < GTAVI_HUD_TEXT_ROWS; ++j) {
    g->ry[j] = y;
    g->rh[j] = s->rows[j].kind == GTAVI_ITEM_SECTION ? row * GTAVI_HUD_SECTION_RATIO : row;
    y += g->rh[j];
  }
  g->list_h = s->row_count ? y - g->list_top : row;
  g->desc_top = g->list_top + g->list_h + GTAVI_HUD_RP_LIST_PAD * g->k;
  g->foot_top = g->desc_top + g->desc_h;
  g->h = g->foot_top + g->foot_h;
  g->left = GTAVI_HUD_RP_INSET * g->k;
  g->right = g->w - GTAVI_HUD_RP_INSET * g->k;
  const int an = (uint32_t)t->anchor < 9u ? t->anchor : 2;
  const float my = t->margin_y * p->stage_h;
  g->x = span0 * p->stage_w;
  // The panel's floor: the bottom safe margin, or above the minimap when the panel is over it.
  const float floor = gtavi_hud_panel_floor(t, span0, span1) * p->stage_h;
  // The vertical place is computed from the height of a FULL page: every visible row, the tallest
  // description (four lines and the confirmation buttons), and the hints when on. With this page's
  // own height the header would jump from page to page at middle and bottom positions, and a longer
  // text or a question would push the panel up. As it is, the panel only grows or shrinks downward.
  // It is then kept between the top margin and its floor.
  int vis = t->visible_rows > 0 ? t->visible_rows : 8;
  vis = vis > GTAVI_SCENE_ROWS ? GTAVI_SCENE_ROWS : vis;
  const float h_ref = g->h_ref = gtavi_hud_reference_h(t, vis) * p->stage_h;
  // This page's rows with the tallest description zone and the hints: stable while navigating
  // within the page (whatever its descriptions or a confirmation), shorter on a short page.
  g->h_page = gtavi_hud_reference_h(t, s->row_count < vis ? s->row_count : vis) * p->stage_h;
  const float top =
      my + (float)(int)(an / 3) * 0.5f * (floor - my - h_ref) + t->offset_y * p->stage_h;
  // Clamped with the reference height too, so a panel that has to rise (to stay clear of the
  // minimap, or with many rows) rises by the same amount on every page: the header never moves.
  g->y = clampf(top, my, floor - h_ref);
  g->y = g->y < my ? my : g->y;
}

// Surface, header band, fading keyline and the sunken description/footer zone.
GTAVI_SHARED void draw_back(gtavi_hud_presenter* p, const gtavi_scene* s, const geom* g) {
  const gtavi_menu_theme* t = &s->theme;
  const gtavi_sf_value* gx = &p->g_back_gfx;
  const float r = GTAVI_HUD_RP_RADIUS * g->k;
  g_clear(p, gx);
  filled_rrect(p, gx, p->tok.surface, alpha(p->tok.surface), 0, 0, g->w, g->h, r);
  if (t->header[3]) {
    filled_rrect(p, gx, t->header, alpha(t->header), 0, 0, g->w, g->head_h, r);
    filled_rect(p, gx, t->header, 0, g->head_h - r, g->w, r);  // square bottom corners
  }
  // Keyline: accent hairline under the header, fading out to the right in eight steps.
  const float seg = (g->right - g->left) / 8.0f;
  for (int i = 0; i < 8; ++i) {
    g_fill(p, gx, rgb(p->tok.keyline), 0.55 * alpha(p->tok.keyline) * (1.0 - i / 8.0));
    g_rect(p, gx, g->left + i * seg, g->head_h - 2.5f * g->k, seg + 0.5f, 1.5f * g->k);
    g_end(p, gx);
  }
  if (g->desc_h + g->foot_h > 0) {
    const uint8_t* sunk = p->tok.sunken;
    filled_rrect(p, gx, sunk, alpha(sunk), 0, g->desc_top, g->w, g->desc_h + g->foot_h, r);
    filled_rect(p, gx, sunk, 0, g->desc_top, g->w, r);  // square top corners
    filled_rect(p, gx, t->separator, 0, g->desc_top, g->w, 1.0f * g->k);
  }
  if (s->capture) {  // the panel itself is being moved: outline it in the accent
    g_line(p, gx, 2.5f * g->k, rgb(t->accent), 0.9);
    g_rrect(p, gx, 1.0f * g->k, 1.0f * g->k, g->w - 2.0f * g->k, g->h - 2.0f * g->k, r);
    g_noline(p, gx);
  }
}
