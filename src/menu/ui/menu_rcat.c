// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) RaringM
// The tables of a catalog that is filled while the game runs (menu_rcat.h).

#include "menu_rcat.h"
#include "menu_format.h"

_Static_assert(GTAVI_RCAT_CATEGORIES <= GTAVI_CATALOG_CATEGORIES_MAX,
               "the categories page lists every category");

static void rcat_publish(gtavi_rcat* rc) {
  if (rc->cat) {
    rc->cat->categories = rc->cats;
    rc->cat->category_count = rc->ncat;
    rc->cat->entries = rc->entries;
    rc->cat->entry_count = rc->n;
    rc->cat->strings = rc->strings;
  }
  rc->building = 0;
  rc->ready = 1;
  rc->generation++;
}

void gtavi_rcat_init(gtavi_rcat* rc, gtavi_catalog* cat) {
  rc->cat = cat;
  rc->ncat = rc->n = rc->nstr = 0;
  rc->building = rc->ready = 0;
  rc->generation = 0;
  rc->dropped = 0;
  rc->lazy = 0;
  rc->filled = -1;
  rc->strings[0] = 0;
  if (cat) {
    cat->categories = rc->cats;
    cat->category_count = 0;
    cat->entries = rc->entries;
    cat->entry_count = 0;
    cat->strings = rc->strings;
  }
}

int gtavi_rcat_begin(gtavi_rcat* rc, const struct gtavi_menu_state* st) {
  if (!rc || gtavi_catalog_in_use(rc->cat, st)) {
    return 0;
  }
  rc->ncat = rc->n = 0;
  rc->nstr = 1;  // offset 0 is the empty string
  rc->strings[0] = 0;
  rc->dropped = 0;
  rc->lazy = 0;
  rc->filled = -1;
  rc->building = 1;
  if (rc->cat) {
    rc->cat->category_count = 0;  // nothing half-built is ever listed
    rc->cat->entry_count = 0;
  }
  return 1;
}

int gtavi_rcat_rename(gtavi_rcat* rc, int c, const char* name) {
  if (c < 0 || (uint32_t)c >= rc->ncat || rc->building || !name) {
    return 0;
  }
  gtavi_str_copy(rc->names[c], GTAVI_RCAT_NAME, name);
  return 1;
}

int gtavi_rcat_category(gtavi_rcat* rc, const char* name) {
  if (!rc->building || rc->ncat >= GTAVI_RCAT_CATEGORIES) {
    rc->dropped++;
    return -1;
  }
  const uint32_t c = rc->ncat++;
  gtavi_str_copy(rc->names[c], GTAVI_RCAT_NAME, name);
  rc->cats[c].name = rc->names[c];
  rc->cats[c].icon = 0;
  rc->cats[c].flags = 0;
  rc->cats[c].first = rc->n;
  rc->cats[c].count = 0;
  return (int)c;
}

int gtavi_rcat_numbered(gtavi_rcat* rc, uint32_t id, uint32_t label_hash, uint32_t number,
                        uint16_t flags) {
  if (!gtavi_rcat_entry(rc, id, label_hash, 0, flags)) {
    return 0;
  }
  gtavi_catalog_entry* e = &rc->entries[rc->n - 1];
  e->label = number;
  e->flags = (uint16_t)(flags | GTAVI_CATALOG_NUMBERED);
  return 1;
}

int gtavi_rcat_entry(gtavi_rcat* rc, uint32_t id, uint32_t label_hash, const char* fallback,
                     uint16_t flags) {
  if (!rc->building || rc->ncat == 0 || rc->n >= GTAVI_RCAT_ENTRIES ||
      (rc->lazy && rc->filled < 0)) {
    rc->dropped++;
    return 0;
  }
  const uint32_t cat = rc->lazy ? (uint32_t)rc->filled : rc->ncat - 1;
  uint32_t label = 0;  // the empty string when there is no room for the fallback
  if (fallback && fallback[0] && rc->nstr < GTAVI_RCAT_STRINGS) {
    label = rc->nstr;
    const int room = (int)(GTAVI_RCAT_STRINGS - label);
    rc->nstr += (uint32_t)gtavi_str_copy(&rc->strings[label], room, fallback) + 1u;
  }
  gtavi_catalog_entry* e = &rc->entries[rc->n++];
  e->id = id;
  e->label_hash = label_hash;
  e->label = label;
  e->category = (uint16_t)cat;
  e->flags = flags;
  rc->cats[cat].count++;
  return 1;
}

void gtavi_rcat_end(gtavi_rcat* rc) {
  if (rc->building) {
    rcat_publish(rc);
  }
}

int gtavi_rcat_placeholder(gtavi_rcat* rc, const struct gtavi_menu_state* st, const char* note) {
  if (!gtavi_rcat_begin(rc, st)) {
    return 0;
  }
  gtavi_rcat_category(rc, note);
  gtavi_rcat_end(rc);
  return 1;
}

// --- One category at a time. ---

int gtavi_rcat_slots_begin(gtavi_rcat* rc, const struct gtavi_menu_state* st) {
  return gtavi_rcat_begin(rc, st);
}

int gtavi_rcat_slot(gtavi_rcat* rc, const char* name, uint32_t count) {
  const int c = gtavi_rcat_category(rc, name);
  if (c >= 0) {
    rc->shown_count[c] = count;
    rc->cats[c].count = count;
    rc->cats[c].first = GTAVI_RCAT_ENTRIES;  // no entries until the category is entered
  }
  return c;
}

void gtavi_rcat_slots_end(gtavi_rcat* rc) {
  if (!rc->building) {
    return;
  }
  rc->n = 0;
  rcat_publish(rc);
  rc->lazy = 1;
}

void gtavi_rcat_fill_begin(gtavi_rcat* rc, const gtavi_catalog_category* c) {
  const int32_t idx = c ? (int32_t)(c - rc->cats) : -1;
  if (!rc->lazy || idx < 0 || (uint32_t)idx >= rc->ncat) {
    rc->filled = -1;
    return;
  }
  gtavi_rcat_fill_clear(rc);  // the previous category
  rc->filled = idx;
  rc->n = 0;
  rc->nstr = 1;
  rc->strings[0] = 0;
  rc->cats[idx].first = 0;
  rc->cats[idx].count = 0;
  rc->building = 1;
  if (rc->cat) {
    rc->cat->entry_count = 0;
  }
}

void gtavi_rcat_fill_clear(gtavi_rcat* rc) {
  if (rc->lazy && rc->filled >= 0) {
    rc->cats[rc->filled].first = GTAVI_RCAT_ENTRIES;
    rc->cats[rc->filled].count = rc->shown_count[rc->filled];
    rc->filled = -1;
    rc->n = 0;
    if (rc->cat) {
      rc->cat->entry_count = 0;
    }
  }
}

void gtavi_rcat_fill_end(gtavi_rcat* rc) {
  if (!rc->building || rc->filled < 0) {
    return;
  }
  rc->building = 0;
  if (rc->cat) {
    rc->cat->entry_count = rc->n;
  }
}
