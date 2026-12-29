// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) RaringM
// Builds what the menu shows in this frame (menu_scene.h).

#include "menu_scene.h"

#include "menu_favorites.h"
#include "menu_overlay.h"
#include "menu_toast.h"

// Pin state of a row through the favourites module (catalog entries included); weak in builds
// without it, where only static item ids are checked.
#ifndef GTAVI_HAVE_FAVORITES
extern gtavi_menu_page gtavi_favorites_page __attribute__((weak));
int gtavi_fav_row(const gtavi_favorites* f, const gtavi_menu_item* it, int provider_page,
                  uint32_t* fid, int* entry, uint32_t* catalog_id, uint32_t* entry_id,
                  uint32_t* entry_hi) __attribute__((weak));
#define SCENE_FAV_ROW_LINKED (gtavi_fav_row != 0)
#else
#define SCENE_FAV_ROW_LINKED 1
#endif
// A row's label in the menu's language, or as written when it is a data name.
static int label_copy(char* dst, int cap, const gtavi_menu_item* it, int pinned) {
  const char* label = pinned ? gtavi_fav_label(it) : it->label;
  return (it->flags & GTAVI_ITEM_VERBATIM) ? gtavi_str_copy(dst, cap, label)
                                           : gtavi_tr_copy(dst, cap, label);
}
// 1 when `it` is listed as a favourite; *pinnable = Square can pin or unpin it here.
static int scene_fav_listed(const gtavi_favorites* f, const gtavi_menu_item* it, int provider,
                            int* pinnable) {
  uint32_t fid = 0, cat = 0, ent = 0, hi = 0;
  int entry = 0;
  if (SCENE_FAV_ROW_LINKED) {
    *pinnable = gtavi_fav_row(f, it, provider, &fid, &entry, &cat, &ent, &hi);
    return fid && gtavi_fav_index(f, fid) >= 0;
  }
  const int listed = it->id && gtavi_fav_index(f, it->id) >= 0;
  *pinnable = listed || (gtavi_fav_eligible(it) && !provider);
  return listed;
}

#include <stddef.h>

#define SCENE_BARRIER() __asm__ volatile("" ::: "memory")
#define CONTENT_OFF offsetof(gtavi_scene, open)
#define CRUMB_SEP " > "

// Walk the content (including padding) in aligned words, never the seqlock header. may_alias lets
// the words cover mixed fields; volatile on the seqlock copy keeps cross-thread accesses intact.
typedef uintptr_t scene_word __attribute__((__may_alias__));
#define CONTENT_WORD (CONTENT_OFF / sizeof(scene_word))
#define SCENE_WORDS (sizeof(gtavi_scene) / sizeof(scene_word))
_Static_assert(_Alignof(gtavi_scene) >= _Alignof(scene_word) &&
                   CONTENT_OFF == 2 * sizeof(uint32_t) && CONTENT_OFF % sizeof(scene_word) == 0 &&
                   sizeof(gtavi_scene) % sizeof(scene_word) == 0,
               "scene header and content must be whole aligned words");

static void scene_copy_content(gtavi_scene* dst, const gtavi_scene* src) {
  volatile scene_word* d = (volatile scene_word*)dst;
  const volatile scene_word* s = (const volatile scene_word*)src;
  for (size_t i = CONTENT_WORD; i < SCENE_WORDS; ++i) {
    d[i] = s[i];
  }
}
static int scene_content_equal(const gtavi_scene* a, const gtavi_scene* b) {
  const scene_word* x = (const scene_word*)a;
  const scene_word* y = (const scene_word*)b;
  for (size_t i = CONTENT_WORD; i < SCENE_WORDS; ++i) {
    if (x[i] != y[i]) {
      return 0;
    }
  }
  return 1;
}

// Append s to dst (NUL-terminated, capacity cap): in the menu's language, or as written when it is
// a data name (a page with GTAVI_PAGE_VERBATIM_TITLE).
static void str_append(char* dst, int cap, const char* s, int verbatim) {
  int n = 0;
  while (n < cap - 1 && dst[n]) {
    ++n;
  }
  if (verbatim) {
    gtavi_str_copy(dst + n, cap - n, s);
  } else {
    gtavi_tr_copy(dst + n, cap - n, s);
  }
}
static int page_verbatim(const gtavi_menu_page* pg) {
  return (pg->flags & GTAVI_PAGE_VERBATIM_TITLE) != 0;
}

static const char* page_crumb(const gtavi_menu_page* pg) {
  return pg->crumb ? pg->crumb : (pg->title ? pg->title : "");
}

// The reason an item cannot be used now: its dynamic reason, else "" for the static flag, else
// NULL (available).
static const char* unavailable_reason(const gtavi_menu_item* it, void* user) {
  return gtavi_item_unavailable(it, user);
}

// The reason a row shows. The text of a busy operation (pending, loading) comes before the lock's
// reason, so the row says what it waits for: Hitch Your Trailer while moving reads "Stop the
// vehicle to hitch", not "Another trailer change is running". For display only: unavailable_reason
// decides whether Cross works.
static const char* shown_reason(const gtavi_menu_item* it, void* user) {
  const char* r = unavailable_reason(it, user);
  if (!r) {
    return 0;
  }
  gtavi_op_state o;
  return gtavi_op_busy(gtavi_item_op(it, &o, user)) && o.text && o.text[0] ? 0 : r;
}

// Session-only marks (gtavi_menu_state.held_files): whether the file numbered `code` (1 + the
// owner's file number, 0 = none) is held.
static int saved_held(uint32_t held, uint32_t code) {
  return code != 0 && ((held >> (code - 1u)) & 1u) != 0;
}
// The row changes, or opens a page that changes, what a held file keeps.
static int row_held(uint32_t held, const gtavi_menu_item* it) {
  if (!held || it->kind == GTAVI_ITEM_SECTION || it->kind == GTAVI_ITEM_INFO) {
    return 0;
  }
  const uint32_t code = GTAVI_ITEM_SAVED_OF(it->flags);
  return saved_held(held, code             ? code
                          : it->child != 0 ? GTAVI_PAGE_SAVED_OF(it->child->flags)
                                           : 0u);
}
// The page on top keeps its changes in a held file: it names one, a page below it on the stack
// does, or the row that opened it does. Before any row of the page is built (the opener may come
// from the same provider's scratch rows).
static int page_held(uint32_t held, const gtavi_menu_state* st, void* user) {
  if (held & GTAVI_SESSION_EVERY_PAGE) {
    return 1;
  }
  for (int32_t d = 0; held && d < st->depth; ++d) {
    if (st->stack[d].page && saved_held(held, GTAVI_PAGE_SAVED_OF(st->stack[d].page->flags))) {
      return 1;
    }
  }
  const gtavi_menu_level* up = st->depth > 1 ? &st->stack[st->depth - 2] : 0;
  if (!held || !up || !up->page || up->selected < 0 ||
      up->selected >= gtavi_page_count(up->page, user)) {
    return 0;
  }
  const gtavi_menu_item* from = gtavi_page_row(up->page, up->selected, user);
  return from && saved_held(held, GTAVI_ITEM_SAVED_OF(from->flags));
}

static void add_hint(gtavi_scene* s, uint8_t glyph, const char* label) {
  if (s->hint_count < GTAVI_SCENE_HINTS) {
    gtavi_scene_hint* h = &s->hints[s->hint_count++];
    h->glyph = glyph;
    gtavi_tr_copy(h->label, GTAVI_SCENE_HINT_LABEL, label);
  }
}

static const char* wheel_cross(const gtavi_menu_item* it, void* user, const char** help) {
  gtavi_op_state op;
  if (it->kind == GTAVI_ITEM_TOGGLE) {
    if (gtavi_item_op(it, &op, user) == GTAVI_STATUS_WAITING) {
      *help = op.text;
    }
    return "Toggle";
  }
  if (it->kind != GTAVI_ITEM_ACTION && it->kind != GTAVI_ITEM_SUBMENU) {
    return it->kind == GTAVI_ITEM_STEPPER ? "Next" : "Open";
  }
  // A busy row handles Cross before confirmation. Its own text can hide a lock.
  if (gtavi_op_busy(gtavi_item_op(it, &op, user))) {
    *help = op.text && op.text[0] ? op.text : "Working";
    if (!it->cancel || unavailable_reason(it, user)) {
      return 0;
    }
    return op.cancel_verb ? op.cancel_verb : "Cancel";
  }
  if (gtavi_menu_needs_confirm(it)) {
    *help = "Confirm this one in the menu";
    return "Open";
  }
  if (it->kind == GTAVI_ITEM_SUBMENU || (it->flags & GTAVI_ITEM_CAPTURE)) {
    return "Open";
  }
  if (op.status == GTAVI_STATUS_ACTIVE && op.cancel_verb) {
    return op.cancel_verb;
  }
  return it->verb ? it->verb : "Select";
}

int gtavi_scene_closed_same(const gtavi_scene* pub, const gtavi_menu_state* st,
                            const gtavi_menu_theme* t) {
  if (!pub || !st || !t || !pub->generation || st->wheel || gtavi_menu_cur(st)) {
    return 0;
  }
  if (pub->open || pub->wheel_open || pub->toast_count || pub->overlay_on || pub->info_count ||
      pub->speedo.state != GTAVI_SPEEDO_HIDDEN || pub->language != (uint8_t)gtavi_menu_language) {
    return 0;
  }
  if (st->toasts && t->toast_mode != 2) {
    for (int i = 0; i < GTAVI_TOASTS && st->toasts->q[i].seq; ++i) {
      if (t->toast_mode != 1 || st->toasts->q[i].kind >= GTAVI_TOAST_WARN) {
        return 0;
      }
    }
  }
  if (st->overlay) {
    if (st->overlay->ttl || (st->overlay->info_ttl && st->overlay->info_count) ||
        (st->overlay->speedo_ttl && t->speedo &&
         st->overlay->speedo.state != GTAVI_SPEEDO_HIDDEN)) {
      return 0;
    }
  }
  typedef uint32_t theme_word __attribute__((__may_alias__));
  _Static_assert(_Alignof(gtavi_menu_theme) >= _Alignof(theme_word) &&
                     sizeof(gtavi_menu_theme) % sizeof(theme_word) == 0,
                 "theme is whole 32-bit aligned words");
  const theme_word* wa = (const theme_word*)&pub->theme;
  const theme_word* wb = (const theme_word*)t;
  for (size_t i = 0; i < sizeof(*t) / sizeof(theme_word); ++i) {
    if (wa[i] != wb[i]) {
      return 0;
    }
  }
  return 1;
}

int gtavi_scene_build(const gtavi_menu_state* st, const gtavi_menu_theme* t, void* user,
                      const gtavi_format_opts* fo, gtavi_scene* out) {
  if (!st || !t || !out) {
    return 0;
  }
  scene_word* words = (scene_word*)out;
  for (size_t i = CONTENT_WORD; i < SCENE_WORDS; ++i) {
    words[i] = 0;
  }
  out->language = (uint8_t)gtavi_menu_language;
  // The theme alone need not have the scene's alignment.
  for (size_t i = 0; i < sizeof(*t); ++i) {
    ((uint8_t*)&out->theme)[i] = ((const uint8_t*)t)[i];
  }
  // Notifications show whether or not the menu is open (the user's filter applies here).
  if (st->toasts && t->toast_mode != 2) {
    for (int i = 0; i < GTAVI_TOASTS && st->toasts->q[i].seq; ++i) {
      const gtavi_toast* q = &st->toasts->q[i];
      if (t->toast_mode == 1 && q->kind < GTAVI_TOAST_WARN) {
        continue;
      }
      gtavi_scene_toast* o = &out->toasts[out->toast_count++];
      o->seq = q->seq;
      o->kind = q->kind;
      o->count = q->count;
      if (q->formatted) {
        gtavi_str_copy(o->text, (int)sizeof(o->text), q->text);
      } else {
        gtavi_tr_copy(o->text, (int)sizeof(o->text), q->text);
      }
    }
  }
  // The gameplay hint (No-clip's controls): shown whether or not the menu is open.
  if (st->overlay && st->overlay->ttl) {
    out->overlay_on = 1;
    gtavi_tr_copy(out->overlay_text, (int)sizeof(out->overlay_text), st->overlay->text);
    const uint32_t n = st->overlay->hint_count > GTAVI_OVERLAY_HINTS ? GTAVI_OVERLAY_HINTS
                                                                     : st->overlay->hint_count;
    for (uint32_t i = 0; i < n; ++i) {
      out->overlay_hints[i].glyph = st->overlay->hints[i].glyph;
      gtavi_tr_copy(out->overlay_hints[i].label, GTAVI_SCENE_HINT_LABEL,
                    st->overlay->hints[i].label);
    }
    out->overlay_hint_count = (uint8_t)n;
  }
  if (st->overlay && st->overlay->info_ttl && st->overlay->info_count) {
    const uint32_t n =
        st->overlay->info_count > GTAVI_INFO_LINES ? GTAVI_INFO_LINES : st->overlay->info_count;
    for (uint32_t i = 0; i < n; ++i) {
      gtavi_tr_copy(out->info[i], (int)sizeof(out->info[i]), st->overlay->info[i]);
    }
    out->info_count = n;
  }
  // The speedometer: only while the setting is on (switching it off hides the gauge at once).
  if (st->overlay && st->overlay->speedo_ttl && t->speedo &&
      st->overlay->speedo.state != GTAVI_SPEEDO_HIDDEN) {
    out->speedo = st->overlay->speedo;
  }
  if (st->wheel) {
    out->wheel_open = 1;
    out->wheel_sel = (uint8_t)st->wheel_sel;
    const gtavi_menu_item* cur = 0;
    gtavi_format_opts wfo = {fo ? fo->clock24 : 0};
    wfo.clock24 |= t->clock24;
    for (int i = 0; i < GTAVI_WHEEL_SLOTS; ++i) {
      gtavi_scene_slot* sl = &out->slots[i];
      const gtavi_menu_item* it = st->wheel_items[i];
      if (!it) {
        sl->kind = 0xff;
        continue;
      }
      out->wheel_count++;
      sl->kind = (uint8_t)it->kind;
      sl->icon = it->icon;
      label_copy(sl->label, (int)sizeof(sl->label), it, 1);
      gtavi_format_item(sl->value, (int)sizeof(sl->value), it, user, &wfo);
      if (it->kind == GTAVI_ITEM_TOGGLE && gtavi_item_value(it, user)) {
        sl->state |= GTAVI_ROW_ON;
      }
      if (shown_reason(it, user)) {
        sl->state |= GTAVI_ROW_UNAVAILABLE;
        if (gtavi_item_is_param(it)) {
          sl->value[0] = 0;  // a proposal that cannot run is not a state (as on list rows)
        }
      }
      if (i == st->wheel_sel) {
        sl->state |= GTAVI_ROW_SELECTED;
        cur = it;
      }
    }
    const char* reason = cur ? shown_reason(cur, user) : 0;
    out->desc_unavailable = reason != 0;
    const char* help = cur ? reason : "No favorites yet. Press Square on an option in the menu.";
    const char* cross = cur && !reason ? wheel_cross(cur, user, &help) : 0;
    if (cur && (!help || !help[0])) {
      help = gtavi_item_desc(cur, user);
    }
    gtavi_tr_copy(out->desc, GTAVI_SCENE_DESC, help ? help : "");
    if (out->wheel_count > 1) {
      add_hint(out, GTAVI_GLYPH_DPAD_LR, "Choose");  // only when there is something to choose
    }
    if (cross && cross[0]) {
      add_hint(out, GTAVI_GLYPH_CROSS, cross);
    }
    add_hint(out, GTAVI_GLYPH_CIRCLE, "Close");
    return 1;
  }
  const gtavi_menu_level* lv = gtavi_menu_cur(st);
  if (!lv || !lv->page) {
    return 1;  // closed: open = 0
  }
  const gtavi_menu_page* pg = lv->page;
  int32_t n = gtavi_page_count(pg, user);
  n = n > 0 ? n : 0;
  // The theme's clock choice (Appearance page / menu-theme.ini) joins the caller's options.
  gtavi_format_opts fo_local = {fo ? fo->clock24 : 0};
  fo_local.clock24 |= t->clock24;
  fo = &fo_local;
  out->open = 1;
  out->page_id = pg->id;
  out->depth = (uint16_t)st->depth;
  out->page_rows = (uint16_t)(n > 0xffff ? 0xffff : n);
  out->title[0] = 0;
  str_append(out->title, GTAVI_SCENE_TITLE, pg->title, page_verbatim(pg));
  for (int32_t d = 0; d + 1 < st->depth; ++d) {
    if (d) {
      str_append(out->crumb, GTAVI_SCENE_CRUMB, CRUMB_SEP, 0);
    }
    const gtavi_menu_page* above = st->stack[d].page;
    str_append(out->crumb, GTAVI_SCENE_CRUMB, page_crumb(above), page_verbatim(above));
  }

  out->session_only = (uint8_t)page_held(st->held_files, st, user);
  if (!out->session_only && st->save_status && page_held(~GTAVI_SESSION_EVERY_PAGE, st, user)) {
    out->save_status = st->save_status;
  }
  // Rows are marked one by one only where the page as a whole is not.
  const uint32_t held_rows = out->session_only ? 0u : st->held_files;
  const int session_lead = held_rows ? gtavi_tr_chars("SESSION ONLY") + 2 : 0;

  // In one pass over the visible rows: the counter (selectable rows only), the room for the
  // description, and the rows. So a provider page builds each visible row once per tick. Of a large
  // provider page only the visible rows are looked at, which keeps a tick's cost independent of the
  // page's length.
  out->has_desc = pg->desc != 0 ? GTAVI_SCENE_DESC_PANEL : 0u;
  int32_t vis = t->visible_rows > 0 ? t->visible_rows : 1;
  vis = vis > GTAVI_SCENE_ROWS ? GTAVI_SCENE_ROWS : vis;
  int32_t start = lv->scroll;
  start = start > n - vis ? n - vis : start;
  start = start < 0 ? 0 : start;
  const int32_t shown = n - start < vis ? n - start : vis;
  const int32_t vis_hi = start + (shown > 0 ? shown : 0);
  out->first_row = (uint16_t)start;
  out->row_count = (uint16_t)(shown > 0 ? shown : 0);

  int32_t lo = 0, hi = n;
  const int count_all = !pg->row || (!pg->ordinal && n <= GTAVI_SCENE_COUNT_ALL_MAX);
  int32_t sel_total = 0;
  int32_t sel_ord = 0;
  if (pg->row) {
    lo = lv->scroll < 0 ? 0 : lv->scroll;
    hi = lo + vis < n ? lo + vis : n;
    if (!count_all) {
      int32_t total = n;
      int32_t ord = lv->selected + 1;
      if (pg->ordinal) {  // the page knows which rows count (headings excluded)
        ord = pg->ordinal(lv->selected, &total, user);
        total = total < 0 ? 0 : total;
        ord = ord < 0 ? 0 : ord;
      }
      out->sel_total = (uint16_t)(total > 0xffff ? 0xffff : total);
      out->sel_ordinal = (uint16_t)(ord > 0xffff ? 0xffff : ord);
    }
  }
  int32_t walk_lo = start, walk_hi = vis_hi;
  if (count_all) {
    walk_lo = 0;
    walk_hi = n;
  } else if (lo < hi) {
    if (shown <= 0) {
      walk_lo = lo;
      walk_hi = hi;
    } else {
      walk_lo = lo < start ? lo : start;
      walk_hi = hi > vis_hi ? hi : vis_hi;
    }
  }
  static const char* const tags[] = {0,          "PENDING", "FAILED",  "LOADING", "DONE",
                                     "CANCELED", "PARTIAL", "WAITING", "ACTIVE"};
  _Static_assert(sizeof(tags) / sizeof(tags[0]) == GTAVI_STATUS_LAST + 1, "a tag per state");
  for (int32_t i = walk_lo; i < walk_hi; ++i) {
    const gtavi_menu_item* it = gtavi_page_row(pg, i, user);
    const int selectable = gtavi_item_selectable(it);
    if (count_all && selectable) {
      sel_total++;
      if (i <= lv->selected) {
        sel_ord++;
      }
    }
    const int in_desc = i >= lo && i < hi;
    const int in_vis = i >= start && i < vis_hi;
    if (!in_desc && !in_vis) {
      continue;
    }
    const char* reason = unavailable_reason(it, user);
    gtavi_op_state op;
    const int op_status = gtavi_item_op(it, &op, user);
    const int held = row_held(held_rows, it);
    if (in_desc) {
      const char* desc = gtavi_item_desc(it, user);
      const int confirm = gtavi_menu_needs_confirm(it);
      if (desc != 0 || it->unavailable != 0 || it->reason != 0 || confirm) {
        out->has_desc |= GTAVI_SCENE_DESC_PANEL;
      }
      if (confirm) {
        out->has_desc |=
            GTAVI_SCENE_DESC_CONFIRM;  // fixed per page: asking never resizes the panel
      }
      // The longest text the description zone may have to show on this page, so the presenter can
      // size the zone once per page (short descriptions get one line, never a resize on
      // navigation).
      const int desc_chars = gtavi_tr_chars(desc);
      int chars = desc_chars;
      if (reason) {
        const int rc = gtavi_tr_chars(reason) + 13;  // "UNAVAILABLE  " lead-in
        chars = rc > chars ? rc : chars;
      }
      if (confirm) {
        const int cc = gtavi_tr_chars(it->confirm ? it->confirm : "Are you sure?");
        chars = cc > chars ? cc : chars;
      }
      if (held) {  // its description leads with SESSION ONLY
        const int sc = desc_chars + session_lead;
        chars = sc > chars ? sc : chars;
        out->has_desc |= GTAVI_SCENE_DESC_PANEL;
      }
      if (op.text) {
        const int oc = gtavi_tr_chars(op.text) + 11;  // "CANCELLED  " lead-in
        chars = oc > chars ? oc : chars;
        out->has_desc |= GTAVI_SCENE_DESC_PANEL;
      }
      if (chars > out->desc_max_chars) {
        out->desc_max_chars = (uint16_t)chars;
      }
    }
    if (!in_vis) {
      continue;
    }
    gtavi_scene_row* r = &out->rows[i - start];
    r->id = it->id;
    r->kind = (uint8_t)it->kind;
    r->icon = it->icon;
    r->frac = -1;
    const int32_t v = gtavi_item_value(it, user);
    if (i == lv->selected && selectable) {  // a read-only page shows none
      r->state |= GTAVI_ROW_SELECTED;
    }
    if (reason && !(gtavi_op_busy(op_status) && op.text && op.text[0])) {
      r->state |= GTAVI_ROW_UNAVAILABLE;
    }
    if (it->kind == GTAVI_ITEM_TOGGLE && v) {
      r->state |= GTAVI_ROW_ON;
    }
    if (it->kind == GTAVI_ITEM_SLIDER) {
      const int32_t span = it->max - it->min;
      int64_t f = span > 0 ? (int64_t)(v - it->min) * 10000 / span : 0;
      f = f < 0 ? 0 : (f > 10000 ? 10000 : f);
      r->frac = (int16_t)f;
      r->state |= (v <= it->min ? GTAVI_ROW_AT_MIN : 0) | (v >= it->max ? GTAVI_ROW_AT_MAX : 0);
    }
    if (it->kind == GTAVI_ITEM_STEPPER && it->option_count > 0) {
      r->index = (uint8_t)((v >= 0 && v < it->option_count ? v : 0) + 1);
      r->count = (uint8_t)(it->option_count > 255 ? 255 : it->option_count);
      if (it->flags & GTAVI_ITEM_NO_WRAP) {
        r->state |=
            (v <= 0 ? GTAVI_ROW_AT_MIN : 0) | (v >= it->option_count - 1 ? GTAVI_ROW_AT_MAX : 0);
      }
    }
    if (it->flags & GTAVI_ITEM_DESTRUCTIVE) {
      r->state |= GTAVI_ROW_DESTRUCTIVE;
    }
    r->tone = it->tone;
    r->track = it->track;
    if (it->kind == GTAVI_ITEM_COLOR && it->value) {
      r->chip = 1;
      r->rgb = (uint32_t)*it->value & 0xffffffu;
    } else if (it->color || it->swatch) {
      const uint32_t c = it->swatch ? it->swatch(it, user) : it->color(user);
      r->rgb = c & 0xffffffu;
      // The colour a row shows: a reading's, the one a selector or parameter proposes now (a
      // palette), or an entry's own (a palette colour, a saved build's paint, also on a row that
      // opens a page). Hollow while it is being read or when there is none.
      const int swatch =
          it->kind == GTAVI_ITEM_INFO || it->kind == GTAVI_ITEM_STEPPER ||
          gtavi_item_is_param(it) ||
          (it->swatch && (it->kind == GTAVI_ITEM_ACTION || it->kind == GTAVI_ITEM_SUBMENU));
      r->chip = !swatch ? 0 : (c & GTAVI_COLOR_UNKNOWN) ? 3 : (c & GTAVI_COLOR_PENDING) ? 2 : 1;
      if (r->chip >= 2) {
        r->rgb = 0;
      }
    }
    if (gtavi_item_is_param(it)) {
      r->state |= GTAVI_ROW_PARAM;
      if (it->options && it->option_count > 0) {
        r->index = (uint8_t)((v >= 0 && v < it->option_count ? v : 0) + 1);
        r->count = (uint8_t)(it->option_count > 255 ? 255 : it->option_count);
      } else {
        r->state |= (v <= it->min ? GTAVI_ROW_AT_MIN : 0) | (v >= it->max ? GTAVI_ROW_AT_MAX : 0);
      }
    }
    // A meter below its minimum is an unknown share: no bar (a missing value is not an empty one).
    if (it->kind == GTAVI_ITEM_INFO && (it->flags & GTAVI_ITEM_METER) && it->value &&
        v >= it->min) {
      const int32_t span = it->max - it->min;
      int64_t f = span > 0 ? (int64_t)(v - it->min) * 10000 / span : 0;
      f = f < 0 ? 0 : (f > 10000 ? 10000 : f);
      r->frac = (int16_t)f;
      r->state |= GTAVI_ROW_METER;
    }
    // The smaller text: an operation's status goes first, then BETA, then the option counter. A
    // known progress reads "42%", an unknown one LOADING.
    r->status = (uint8_t)op_status;
    r->progress = -1;
    if (r->status == GTAVI_STATUS_LOADING && op.progress >= 0) {
      r->progress = (int16_t)(op.progress > 1000 ? 1000 : op.progress);
      gtavi_format_opts plain = {0};
      int pn = gtavi_format_number(r->aux, GTAVI_SCENE_AUX, r->progress / 10, GTAVI_FMT_INT, 0, 0,
                                   &plain);
      gtavi_str_copy(r->aux + pn, GTAVI_SCENE_AUX - pn, "%");
    } else if (r->status > GTAVI_STATUS_NONE && r->status <= GTAVI_STATUS_LAST) {
      const int len = gtavi_tr_copy(r->aux, GTAVI_SCENE_AUX, tags[r->status]);
      if (r->status == GTAVI_STATUS_ACTIVE && (it->flags & GTAVI_ITEM_EXPERIMENTAL)) {
        r->xstate |= GTAVI_ROWX_UNQUALIFIED;
      }
      if ((r->status == GTAVI_STATUS_PARTIAL || r->status == GTAVI_STATUS_FAILED) && op.total > 0 &&
          op.count >= 0 && op.count <= op.total && op.total < 1000) {
        gtavi_writer fraction;
        gtavi_writer_init(&fraction, r->aux + len, GTAVI_SCENE_AUX - len);
        gtavi_put(&fraction, " ");
        gtavi_put_int(&fraction, op.count);
        gtavi_put(&fraction, "/");
        gtavi_put_int(&fraction, op.total);
        if (fraction.truncated) {
          r->aux[len] = 0;  // A clipped denominator can change the reported result.
        }
      }
    } else if (it->flags & GTAVI_ITEM_EXPERIMENTAL) {
      gtavi_tr_copy(r->aux, GTAVI_SCENE_AUX, "BETA");
      r->xstate |= GTAVI_ROWX_BETA;
    } else if (r->count > 0 && !(it->flags & GTAVI_ITEM_NO_COUNT)) {
      const int policy = (uint32_t)t->counters <= 2u ? t->counters : 0;
      if ((policy == 0 && r->count >= 4) || (policy == 1 && r->count >= 2)) {
        gtavi_format_opts plain = {0};
        int len =
            gtavi_format_number(r->aux, GTAVI_SCENE_AUX, r->index, GTAVI_FMT_INT, 0, 0, &plain);
        len += gtavi_str_copy(r->aux + len, GTAVI_SCENE_AUX - len, "/");
        gtavi_format_number(r->aux + len, GTAVI_SCENE_AUX - len, r->count, GTAVI_FMT_INT, 0, 0,
                            &plain);
      }
    }
    label_copy(r->label, GTAVI_SCENE_LABEL, it, pg == &gtavi_favorites_page);
    gtavi_format_item(r->value, GTAVI_SCENE_VALUE, it, user, fo);
    // Only beside a tag that never gives way (BETA, an operation state other than ACTIVE), or none:
    // a counter or ACTIVE would give way first and the note, a mere detail, would stay.
    const int aux_gives_way =
        r->aux[0] && (r->status == GTAVI_STATUS_ACTIVE ||
                      (r->status == GTAVI_STATUS_NONE && !(r->xstate & GTAVI_ROWX_BETA)));
    if ((it->flags & GTAVI_ITEM_NOTE_YIELDS) && it->note && !it->value_text && r->value[0] &&
        !aux_gives_way) {
      r->xstate |= GTAVI_ROWX_NOTE_YIELDS;
    }
    if (it->kind == GTAVI_ITEM_INFO && (r->state & GTAVI_ROW_UNAVAILABLE)) {
      // A reading that is not available now is unknown, not zero: a dash and an empty meter.
      gtavi_str_copy(r->value, GTAVI_SCENE_VALUE, "\xe2\x80\x94");
      r->frac = r->frac >= 0 ? 0 : r->frac;
    } else if ((r->state & GTAVI_ROW_PARAM) && (r->state & GTAVI_ROW_UNAVAILABLE)) {
      // A parameter action's value is only a proposal for Cross. When it cannot run, showing it
      // beside the lock would read as the current state ("Engine  On"), so only the lock remains.
      r->value[0] = 0;
      r->chip = 0;  // nor its proposed colour
      r->index = r->count = 0;
      r->state &= (uint8_t)~(GTAVI_ROW_AT_MIN | GTAVI_ROW_AT_MAX);
      if (r->status == GTAVI_STATUS_NONE && !(it->flags & GTAVI_ITEM_EXPERIMENTAL)) {
        r->aux[0] = 0;  // no option counter for a proposal that cannot be made
      }
    }
    int pinnable = 0;
    if (st->favs && scene_fav_listed(st->favs, it, pg->row != 0, &pinnable)) {
      r->xstate |= GTAVI_ROWX_FAVORITE;
    }
    if (held) {
      r->xstate |= GTAVI_ROWX_SESSION;
    }
  }
  if (count_all) {
    out->sel_total = (uint16_t)(sel_total > 0xffff ? 0xffff : sel_total);
    out->sel_ordinal = (uint16_t)(sel_ord > 0xffff ? 0xffff : sel_ord);
  }
  if (gtavi_tr_chars(pg->desc) > out->desc_max_chars) {
    out->desc_max_chars = (uint16_t)gtavi_tr_chars(pg->desc);
  }
  if (pg->row && out->has_desc && out->desc_max_chars < 80) {
    out->desc_max_chars = 80;  // provider page: a stable two-line zone (no resize while scrolling)
  }

  // Description and hints for the selected row. (Sibling pages first: finding one builds parent
  // rows, which may share a provider's scratch ring with the selected row.)
  const int siblings =
      pg->lr_hint && !st->confirm && !st->capture && gtavi_menu_sibling(st, 1) >= 0;
  const gtavi_menu_item* cur =
      (lv->selected >= 0 && lv->selected < n) ? gtavi_page_row(pg, lv->selected, user) : 0;
  // A read-only page (only headings and readings) has no selected row: no card, no row hints, and
  // the description is the first shown reading's lock ("Not in a vehicle"), else the page's own.
  const gtavi_menu_item* lock_row = 0;
  if (cur && !gtavi_item_selectable(cur)) {
    cur = 0;
    for (int32_t j = 0; j < shown && !lock_row; ++j) {
      const gtavi_menu_item* it = gtavi_page_row(pg, start + j, user);
      const char* why = shown_reason(it, user);
      lock_row = (why && why[0]) ? it : 0;
    }
  }
  const char* reason = cur ? unavailable_reason(cur, user) : 0;
  if (cur && row_held(held_rows, cur)) {
    out->has_desc |= GTAVI_SCENE_DESC_SESSION;
  }
  // Detail card for the selected row (unless the user turned the panel off).
  out->back_hold = (uint8_t)(st->back_hold < 0 ? 0 : st->back_hold > 255 ? 255 : st->back_hold);
  out->detail.paging = st->card_button != 0;
  out->detail.page = (cur && pg == st->card_list) ? (uint8_t)st->card_page : 0;
  if (cur && cur->detail && t->detail_mode != 3 && cur->detail(cur, &out->detail, user)) {
    out->detail_on = 1;
    if (!out->detail.title[0]) {
      label_copy(out->detail.title, GTAVI_DETAIL_TITLE, cur, pg == &gtavi_favorites_page);
    }
    out->detail.field_count = out->detail.field_count > GTAVI_DETAIL_FIELDS
                                  ? GTAVI_DETAIL_FIELDS
                                  : out->detail.field_count;
    out->detail.swatch_count = out->detail.swatch_count > GTAVI_DETAIL_SWATCHES
                                   ? GTAVI_DETAIL_SWATCHES
                                   : out->detail.swatch_count;
  }
  if (cur && st->capture) {
    out->capture = 1;
    const char* cd = gtavi_item_desc(cur, user);
    gtavi_tr_copy(out->desc, GTAVI_SCENE_DESC, cd ? cd : "");
    add_hint(out,
             (cur->flags & GTAVI_ITEM_CAPTURE_VERTICAL) ? GTAVI_GLYPH_DPAD_UD : GTAVI_GLYPH_DPAD,
             "Move");
    add_hint(out, GTAVI_GLYPH_CROSS, "Keep");
    add_hint(out, GTAVI_GLYPH_CIRCLE, "Cancel");
    return 1;
  }
  if (cur && st->confirm && !reason && gtavi_menu_needs_confirm(cur)) {
    out->confirm = (uint8_t)st->confirm;
    gtavi_tr_copy(out->desc, GTAVI_SCENE_DESC,
                  st->confirm_text ? st->confirm_text
                  : cur->confirm   ? cur->confirm
                                   : "Are you sure?");
    gtavi_writer w;
    gtavi_writer_init(&w, out->confirm_verb, (int)sizeof(out->confirm_verb));
    gtavi_put_tr(&w, cur->verb);
    if (w.truncated) {
      out->confirm_verb[0] = 0;  // part of a word could read as another one
    }
    add_hint(out, GTAVI_GLYPH_DPAD_LR, "Choose");
    add_hint(out, GTAVI_GLYPH_CROSS, "Select");
    add_hint(out, GTAVI_GLYPH_CIRCLE, "Cancel");
    return 1;
  }
  gtavi_op_state cop = {0, -1, 0, 0, 0, 0};
  if (cur) {
    gtavi_item_op(cur, &cop, user);
  }
  const int busy = gtavi_op_busy(cop.status);
  const gtavi_menu_item* lock_src = cur ? cur : lock_row;
  const char* lock_text = lock_src ? shown_reason(lock_src, user) : 0;  // a busy op's words win
  const char* help;
  if (lock_text && lock_text[0]) {
    out->desc_unavailable = 1;
    if (cur && (cur->flags & GTAVI_ITEM_LOCK_RECEIPT) &&
        (cop.status == GTAVI_STATUS_DONE || cop.status == GTAVI_STATUS_FAILED) &&
        gtavi_str_eq(lock_text, cop.text)) {
      out->desc_status = (uint8_t)cop.status;
    }
    help = lock_text;
  } else if (!lock_text && cop.text && cop.text[0]) {
    out->desc_status = (uint8_t)cop.status;  // "FAILED  Timed out", "LOADING  Requesting model"
    if (cop.status == GTAVI_STATUS_NONE) {
      out->has_desc |= GTAVI_SCENE_DESC_WARNING;  // no tag says it: always shown
    }
    help = cop.text;
  } else {
    out->desc_unavailable = lock_text != 0;
    const char* cd = cur ? gtavi_item_desc(cur, user) : 0;
    help = cd ? cd : pg->desc;
    if (t->desc_lines <= 0 || t->desc_mode == 2) {
      if (!lock_text && cur && (cur->flags & GTAVI_ITEM_WARNING) && cur->desc) {
        out->has_desc |= GTAVI_SCENE_DESC_WARNING;
        help = cur->desc;
      } else if (out->has_desc & GTAVI_SCENE_DESC_SESSION) {
        help = "";  // the session-only lead-in alone
      }
    }
  }
  if (cur && (cur->flags & GTAVI_ITEM_DRAFT)) {
    // The editor's first row can be clipped or scrolled out of view. The description wraps.
    int used = gtavi_str_copy(out->desc, GTAVI_SCENE_DESC - 1, (const char*)cur->data);
    out->desc[used++] = '_';
    out->desc[used] = 0;
    out->has_desc |= GTAVI_SCENE_DESC_DRAFT;
    out->desc_max_chars += (uint16_t)(used + 2);
    if (help && *help &&
        (lock_text || out->desc_status || (t->desc_lines > 0 && t->desc_mode != 2))) {
      str_append(out->desc, GTAVI_SCENE_DESC, "  ", 1);
      str_append(out->desc, GTAVI_SCENE_DESC, help, 0);
    }
  } else {
    gtavi_tr_copy(out->desc, GTAVI_SCENE_DESC, help);
  }
  // Square: pin / unpin (first, so it is the hint dropped first when the footer runs out of room),
  // or the page's own Square.
  if (pg->on_square && st->fav_button && !st->confirm && !st->capture) {
    add_hint(out, GTAVI_GLYPH_SQUARE, pg->square_hint);
  } else if (cur && st->fav_button && !st->confirm && !st->capture && st->favs) {
    int pinnable = 0;
    const int listed = scene_fav_listed(st->favs, cur, pg->row != 0, &pinnable);
    if (listed || pinnable) {
      add_hint(out, GTAVI_GLYPH_SQUARE, listed ? "Unpin" : "Pin");
    }
  }
  if (siblings) {
    add_hint(out, GTAVI_GLYPH_DPAD_LR, pg->lr_hint);  // "Category": the neighbouring page
  }
  if (cur && !reason && busy) {
    if (cur->cancel && !(cop.cancel_verb && !cop.cancel_verb[0])) {
      // In flight: Cross cancels (or what the op says it does instead), never re-requests.
      add_hint(out, GTAVI_GLYPH_CROSS, cop.cancel_verb ? cop.cancel_verb : "Cancel");
    }
  } else if (cur && !reason && cop.status == GTAVI_STATUS_ACTIVE && cop.cancel_verb) {
    if (cop.cancel_verb[0]) {
      add_hint(out, GTAVI_GLYPH_CROSS, cop.cancel_verb);  // what Cross does to the running effect
    }
  } else if (cur && !reason) {
    const gtavi_item_kind_info* k = gtavi_item_kind_of(cur->kind);
    if (cur->kind == GTAVI_ITEM_ACTION) {
      if (gtavi_item_is_param(cur)) {
        add_hint(out, GTAVI_GLYPH_DPAD_LR, "Adjust");  // the value is only proposed ...
      }
      if (!cur->verb || cur->verb[0]) {  // an empty verb: Cross is not said
        add_hint(out, GTAVI_GLYPH_CROSS, cur->verb ? cur->verb : k->verb);  // ... until this
      }
    } else if (k->verb) {
      add_hint(out, k->lr ? GTAVI_GLYPH_DPAD_LR : GTAVI_GLYPH_CROSS, k->verb);
    }
    if ((cur->flags & GTAVI_ITEM_REAPPLY) && cop.cancel_verb && cop.cancel_verb[0]) {
      add_hint(out, GTAVI_GLYPH_CROSS, cop.cancel_verb);
    }
  }
  add_hint(out, GTAVI_GLYPH_CIRCLE, st->depth > 1 ? "Back" : "Close");
  // L1 / R1 switch sections from any page below the root: said first (the least important hint,
  // the first the footer drops), and only when it fits without pushing another out.
  if (st->sections && st->depth > 1 && !st->confirm && !st->capture &&
      out->hint_count < GTAVI_SCENE_HINTS) {
    for (int i = out->hint_count; i > 0; --i) {
      out->hints[i] = out->hints[i - 1];
    }
    out->hint_count++;
    out->hints[0].glyph = GTAVI_GLYPH_NONE;
    gtavi_tr_copy(out->hints[0].label, GTAVI_SCENE_HINT_LABEL, "L1/R1 Section");
  }
  return 1;
}

int gtavi_scene_publish(gtavi_scene* pub, const gtavi_scene* next) {
  if (!pub || !next) {
    return 0;
  }
  if (pub->generation && scene_content_equal(pub, next)) {
    return 0;
  }
  pub->seq = pub->seq + 1u;  // odd: writing
  SCENE_BARRIER();
  scene_copy_content(pub, next);
  uint32_t g = pub->generation + 1u;
  pub->generation = g ? g : 1u;  // 0 means "never published"
  SCENE_BARRIER();
  pub->seq = pub->seq + 1u;  // even: stable
  return 1;
}

uint32_t gtavi_scene_read(const gtavi_scene* pub, gtavi_scene* out) {
  if (!pub || !out) {
    return 0;
  }
  const uint32_t s1 = pub->seq;
  if (s1 & 1u) {
    return 0;
  }
  SCENE_BARRIER();
  out->seq = s1;
  out->generation = pub->generation;
  scene_copy_content(out, pub);
  SCENE_BARRIER();
  if (pub->seq != s1) {
    return 0;
  }
  return out->generation;
}
