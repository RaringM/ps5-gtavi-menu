// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) RaringM
// Where the menu's overlays go around the panel: the card's side, the corner groups, the
// notifications.

#include "hud_internal.h"

// ---------------------------------------------------------------- overlay layout

// The card is beside the menu, level with its top, on the side the player chose (Auto: the side
// that faces the screen's centre), and never moves the menu. Without room there it tries the other
// side, then becomes as narrow as needed, then stays hidden.

// One plan places everything around the menu. It uses only the theme, the menu's place and the
// page's rows, never live readings, so nothing moves when a reading or a notification comes and
// goes, or while moving within a page.
// - The group at the bottom right (the Info Display and the dial beside it) keeps its corner unless
//   the open page (h_page) reaches it. Then it slides at the same height to the nearest side of the
//   menu, and hides only when neither side has room.
// - Notifications go under the menu when the space down to the bottom overlays is free. Otherwise
//   into a band beside the foot of a full page, above whatever overlay is there: on the side
//   without the card when it has room, else on the card's side (just under a card tall enough to
//   reach the band). Otherwise above the menu. The place is the same on every page. With the menu
//   closed they are where its header goes.
// - The card ends above everything planned in its column, and above the minimap.

// The Info Display's box at its corner, for n lines (draw_info draws exactly this).
GTAVI_SHARED ovl_rect info_box(const gtavi_hud_presenter* p, const gtavi_menu_theme* t,
                               const geom* g, int n) {
  const float k = g->k, lh = GTAVI_HUD_TS_OVERLAY * k * g->ts * 1.35f, w = GTAVI_HUD_RP_INFO_W * k;
  const float my = t->margin_y * p->stage_h, corner = p->stage_w - t->margin_x * p->stage_w;
  const float top = p->stage_h - my - 110.0f * k - n * lh;  // above the bottom HUD band
  const ovl_rect r = {corner - w - GTAVI_HUD_RP_INFO_PAD * k, top - 8.0f * k, corner,
                      top + n * lh + 8.0f * k};
  return r;
}

// The side the detail card opens on (*left) and its width; 0 when cards are off or neither side
// has the 220 rp minimum.
static float detail_side(const gtavi_hud_presenter* p, const gtavi_menu_theme* t, const geom* g,
                         int* left) {
  const int mode = (uint32_t)t->detail_mode <= 3u ? t->detail_mode : 0;
  const float k = g->k, gap = GTAVI_HUD_RP_GAP * k, mx = t->margin_x * p->stage_w;
  float dw = clampf(g->w * 0.9f, 300.0f * k, 460.0f * k);
  const float room_l = g->x - gap - mx;
  const float room_r = p->stage_w - mx - (g->x + g->w) - gap;
  int l = mode == 1 ? 1 : mode == 2 ? 0 : (g->x + g->w * 0.5f > p->stage_w * 0.5f);
  if ((l ? room_l : room_r) < dw && (l ? room_r : room_l) >= dw) {
    l = !l;
  }
  *left = l;
  const float room = l ? room_l : room_r;
  if (mode == 3 || room < 220.0f * k) {
    return 0.0f;
  }
  return room < dw ? room : dw;
}

// How far a corner group slides beside a panel of height h: 0 when the panel leaves it clear, else
// to the nearest side of the panel at the same height (*hide when neither side fits). In its new
// column the group stays above that column's floor (on the left, the minimap).
static int slot_clear(const gtavi_hud_presenter* p, const gtavi_menu_theme* t, const ovl_rect* r,
                      float dx) {
  const float f =
      gtavi_hud_panel_floor(t, (r->x0 + dx) / p->stage_w, (r->x1 + dx) / p->stage_w) * p->stage_h;
  return r->y1 <= f + 0.5f;
}

static float group_slide(const gtavi_hud_presenter* p, const gtavi_scene* s, const geom* g,
                         const ovl_rect* r, float h, int* hide) {
  *hide = 0;
  const float gap = 16.0f * g->k, mx = s->theme.margin_x * p->stage_w;
  if (r->x1 <= r->x0 || r->x1 <= g->x - gap || r->x0 >= g->x + g->w + gap || r->y1 <= g->y - gap ||
      r->y0 >= g->y + h + gap) {
    return 0.0f;
  }
  const float w = r->x1 - r->x0;
  const float dl = (g->x - gap - w) - r->x0, dr = (g->x + g->w + gap) - r->x0;
  const int okl = g->x - gap - w >= mx && slot_clear(p, &s->theme, r, dl);
  const int okr = g->x + g->w + gap + w <= p->stage_w - mx && slot_clear(p, &s->theme, r, dr);
  if (okl && (!okr || -dl <= dr)) {
    return dl;
  }
  if (okr) {
    return dr;
  }
  *hide = 1;
  return 0.0f;
}

// The lowest a stack in the column [x0, x1] may reach: the bottom safe margin or the minimap's
// keep-out, and above any corner group that may be in that column (at its corner, or slid beside
// a full page).
static float column_floor(const gtavi_hud_presenter* p, const gtavi_menu_theme* t,
                          const ovl_plan* o, float x0, float x1, float gap) {
  float f = gtavi_hud_panel_floor(t, x0 / p->stage_w, x1 / p->stage_w) * p->stage_h;
  const ovl_rect* gr[4] = {&o->br, &o->br, &o->bl, &o->bl};
  const float dx[4] = {0.0f, o->br_ref, 0.0f, o->bl_ref};
  for (int i = 0; i < 4; ++i) {
    const ovl_rect* r = gr[i];
    if (r->x1 > r->x0 && r->x0 + dx[i] < x1 && r->x1 + dx[i] > x0 && r->y0 - gap < f) {
      f = r->y0 - gap;
    }
  }
  return f;
}

static void plan_toasts(const gtavi_hud_presenter* p, const gtavi_scene* s, const geom* g,
                        ovl_plan* o, float band);

// The same, with the groups where they are now (slid or hidden while the menu is open).
GTAVI_SHARED float column_floor_now(const gtavi_hud_presenter* p, const gtavi_menu_theme* t,
                                    const ovl_plan* o, float x0, float x1, float gap) {
  float f = gtavi_hud_panel_floor(t, x0 / p->stage_w, x1 / p->stage_w) * p->stage_h;
  const ovl_rect* gr[2] = {&o->br, &o->bl};
  const float dx[2] = {o->br_dx, o->bl_dx};
  const int hid[2] = {o->br_hide, o->bl_hide};
  for (int i = 0; i < 2; ++i) {
    const ovl_rect* r = gr[i];
    if (r->x1 > r->x0 && !hid[i] && r->x0 + dx[i] < x1 && r->x1 + dx[i] > x0 && r->y0 - gap < f) {
      f = r->y0 - gap;
    }
  }
  return f;
}

GTAVI_SHARED void plan_overlays(const gtavi_hud_presenter* p, const gtavi_scene* s, const geom* g,
                                ovl_plan* o) {
  const gtavi_menu_theme* t = &s->theme;
  const float k = g->k, gap = GTAVI_HUD_RP_GAP * k;
  *o = (ovl_plan){0};
  // The corner groups as configured (the parts switched on, not the readings present).
  // (counted by hand: __builtin_popcount is a libgcc call under gcc, which the blob cannot link)
  int n = 0;
  for (uint32_t parts = gtavi_info_wanted(t); parts; parts &= parts - 1u) {
    ++n;
  }
  n = n > GTAVI_INFO_LINES ? GTAVI_INFO_LINES : n;
  if (n) {
    o->br = info_box(p, t, g, n);
  }
  if (t->speedo) {
    float cx, cy, r;
    sp_place(p, s, k, &cx, &cy, &r);
    const ovl_rect dial = {cx - r, cy - r, cx + r, cy + r};
    if (n) {
      o->br.x0 = dial.x0 < o->br.x0 ? dial.x0 : o->br.x0;
      o->br.y0 = dial.y0 < o->br.y0 ? dial.y0 : o->br.y0;
    } else {
      o->br = dial;
    }
  }
  // The groups slide only while the menu is open, by this page's height; notifications and the
  // card plan around a full page's slide (one place whether or not the menu is open, any page).
  int hide_ref = 0;
  o->br_ref = group_slide(p, s, g, &o->br, g->h_ref, &hide_ref);
  hide_ref = 0;
  o->bl_ref = group_slide(p, s, g, &o->bl, g->h_ref, &hide_ref);
  if (s->open) {
    o->br_dx = group_slide(p, s, g, &o->br, g->h_page, &o->br_hide);
    o->bl_dx = group_slide(p, s, g, &o->bl, g->h_page, &o->bl_hide);
    // A card too tall to stay above its column's floor (raised to the top margin and still over a
    // group), or notifications that could only go under such a card (draw_toasts): the group they
    // cover yields while they show.
    const ovl_rect* gr[2] = {&o->br, &o->bl};
    const float dx[2] = {o->br_dx, o->bl_dx};
    int* hid[2] = {&o->br_hide, &o->bl_hide};
    for (int i = 0; i < 2; ++i) {
      const ovl_rect* r = gr[i];
      const float x0 = r->x0 + dx[i], x1 = r->x1 + dx[i];
      if (r->x1 > r->x0 && ((p->det_shown && x0 < p->det_x1 && x1 > p->det_x0 &&
                             r->y0 < p->det_y1 && r->y1 > p->det_y0) ||
                            (p->toast_over && x0 < p->tov_x1 && x1 > p->tov_x0 &&
                             r->y0 < p->tov_y1 && r->y1 > p->tov_y0))) {
        *hid[i] = 1;
      }
    }
  }
  // The card's column.
  o->card_w = detail_side(p, t, g, &o->card_left);
  const float cx0 = o->card_left ? g->x - gap - o->card_w : g->x + g->w + gap;
  const float cx1 = cx0 + o->card_w;
  o->card_floor = column_floor(p, t, o, cx0, cx1, gap);
  // Notifications: a band reserved for the most cards, so the placement never flips as they come.
  o->toast_th = clampf(40.0f * k * g->ts, 34.0f * k, 64.0f * k);
  o->toast_gap = 6.0f * k;
  const float band = GTAVI_TOASTS * o->toast_th + (GTAVI_TOASTS - 1) * o->toast_gap;
  o->toast_x = g->x;
  o->toast_w = g->w;
  o->toast_y = g->y;
  plan_toasts(p, s, g, o, band);
}

static void plan_toasts(const gtavi_hud_presenter* p, const gtavi_scene* s, const geom* g,
                        ovl_plan* o, float band) {
  const gtavi_menu_theme* t = &s->theme;
  const float my = t->margin_y * p->stage_h, gap = 12.0f * g->k;
  if (!s->open) {
    return;  // where the menu's header goes: clear of the game's HUD by the menu's own offsets
  }
  const float below = g->y + g->h_ref + gap;  // a full page: one place whatever the page
  if (below + band <= column_floor(p, t, o, g->x, g->x + g->w, gap)) {
    o->toast_y = below;
    return;
  }
  // Beside a full page's foot (level with the panel's bottom), above whatever sits lower there:
  // first on the side the card does not open on (the two never meet), then on the card's side.
  const float foot = g->y + g->h_ref, mx = t->margin_x * p->stage_w;
  for (int pass = 0; pass < 2; ++pass) {
    const int left = pass == 0 ? !o->card_left : o->card_left;
    const float room = left ? g->x - gap - mx : p->stage_w - mx - (g->x + g->w) - gap;
    float tw = room < g->w ? room : g->w;
    if (left == o->card_left && o->card_w > 0.0f && o->card_w < tw) {
      tw = o->card_w;  // the card's column: as wide as the card, so the two line up
    }
    if (tw < 220.0f * g->k) {
      continue;
    }
    const float x0 = left ? g->x - gap - tw : g->x + g->w + gap;
    const float floor = column_floor(p, t, o, x0, x0 + tw, gap);
    const float y = (floor < foot ? floor : foot) - band;
    if (y >= my) {
      o->toast_x = x0;
      o->toast_w = tw;
      o->toast_y = y;
      o->toast_side = left == o->card_left && o->card_w > 0.0f;
      return;
    }
  }
  if (g->y - gap - band >= my) {
    o->toast_y = g->y - gap - band;
    return;
  }
  o->toast_y = clampf(below, my, p->stage_h - my - band);  // nowhere clear (see the compromises)
}
