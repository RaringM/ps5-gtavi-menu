// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) RaringM
// The favourites (menu_favorites.h): pinning, finding the pinned rows again, the Favourites page
// and its Arrange page.

#include "menu_favorites.h"

#include "menu_nav.h"

#include "menu_catalog.h"
// Pinned catalog entries go through the catalog browser; a menu without it (test menus) links and
// treats them as missing.
#ifndef GTAVI_HAVE_CATALOG
int gtavi_catalog_entry_key(const gtavi_menu_item* it, uint32_t* catalog_id, uint32_t* entry_id)
    __attribute__((weak));
int gtavi_catalog_entry_item(gtavi_menu_item* out, uint32_t catalog_id, uint32_t entry_id,
                             uint32_t id, void (*on_change)(int, int32_t, void*), void* user)
    __attribute__((weak));
int gtavi_catalog_activate(uint32_t catalog_id, uint32_t entry_id, void* user)
    __attribute__((weak));
#define CAT_LINKED(fn) ((fn) != 0)
#else
#define CAT_LINKED(fn) 1
#endif
// Pinned daemon catalog entries go through menu_pages.c's browser, which the blob includes after
// this file (so plain declarations there).
#ifndef GTAVI_WORKER_BLOB
int gtavi_dview_entry_key(const gtavi_menu_item* it, uint32_t* page_id, uint64_t* entry_id)
    __attribute__((weak));
int gtavi_dview_entry_item(gtavi_menu_item* out, uint32_t page_id, uint64_t entry_id, uint32_t fid,
                           void (*on_change)(int, int32_t, void*), void* user)
    __attribute__((weak));
int gtavi_dview_activate(uint32_t page_id, uint64_t entry_id, void* user) __attribute__((weak));
#define DVIEW_LINKED(fn) ((fn) != 0)
#else
#define DVIEW_LINKED(fn) 1
#endif

// Script thread only (the core that owns the list).
static gtavi_favorites* s_favs;
static const gtavi_menu_page* s_root;
static const gtavi_menu_item* s_items[GTAVI_FAV_MAX];  // resolved originals (NULL = missing)
static int32_t s_src_row[GTAVI_FAV_MAX];               // each original's row on its own page
static const gtavi_menu_page* s_page[GTAVI_FAV_MAX];   // the page each favourite is declared on
// Placeholders for ids that do not resolve, built on demand into a small ring (a returned row is
// valid until the next row() call, as on any provider page), so they cost no memory per slot.
#define FAV_MISSING_RING 4
static gtavi_menu_item s_missing[FAV_MISSING_RING];
static unsigned s_missing_next;
static gtavi_menu_item s_empty;
static gtavi_menu_state* s_nav;  // the core's navigation (Arrange moves the selection with a row)

static void fav_open(const gtavi_menu_item* from, void* user);
static int32_t fav_count(void* user);
static const gtavi_menu_item* fav_row(int32_t i, void* user);
static int32_t fav_source_row(int32_t i, void* user);
static int32_t arr_count(void* user);
static const gtavi_menu_item* arr_row(int32_t i, void* user);

static gtavi_menu_page s_arrange_page = {.title = "Arrange Favorites",
                                         .crumb = "Arrange",
                                         .id = 0xf100,
                                         .count = arr_count,
                                         .row = arr_row};
static gtavi_menu_item s_arrange_item;  // the Favourites page's last row (two or more favourites)

gtavi_menu_page gtavi_favorites_page = {.title = "Favorites",
                                        .crumb = "Favorites",
                                        .id = 0xf000,
                                        .desc = "Your pinned options.",
                                        .on_open = fav_open,
                                        .count = fav_count,
                                        .row = fav_row,
                                        .source_row = fav_source_row};

static int fav_swap(gtavi_favorites* f, int i, int dir) {
  if (!f || i < 0 || i >= f->count) {
    return i;
  }
  const int j = i + (dir < 0 ? -1 : 1);
  if (j < 0 || j >= f->count) {
    return i;
  }
  const uint32_t t = f->ids[i];
  f->ids[i] = f->ids[j];
  f->ids[j] = t;
  return j;
}

int gtavi_fav_move(gtavi_favorites* f, int i, int dir) {
  const int j = fav_swap(f, i, dir);
  if (j != i) {
    f->generation++;
  }
  return j;
}

// --- menu-theme.ini `favorites` key. -----------------------------------------------------------

static int fav_space(char c) {
  return c == ' ' || c == '\t' || c == '\r';
}
static int fav_hex(char c) {
  return c >= '0' && c <= '9'   ? c - '0'
         : c >= 'a' && c <= 'f' ? c - 'a' + 10
         : c >= 'A' && c <= 'F' ? c - 'A' + 10
                                : -1;
}

int gtavi_favorites_parse(gtavi_favorites* f, const char* text, size_t len) {
  if (!f || !text) {
    return -1;
  }
  static const char key[] = "favorites";
  size_t i = 0;
  while (i < len) {
    // One line: [space] key [space] '=' values
    size_t e = i;
    while (e < len && text[e] != '\n') {
      ++e;
    }
    size_t p = i;
    while (p < e && fav_space(text[p])) {
      ++p;
    }
    size_t k = 0;
    while (key[k] && p + k < e && text[p + k] == key[k]) {
      ++k;
    }
    if (!key[k]) {
      p += k;
      while (p < e && fav_space(text[p])) {
        ++p;
      }
      if (p < e && text[p] == '=') {
        f->count = 0;
        ++p;
        while (p < e && text[p] != '#' && text[p] != ';') {
          while (p < e && (fav_space(text[p]) || text[p] == ',')) {
            ++p;
          }
          uint32_t v = 0;
          int digits = 0;
          if (p + 1 < e && text[p] == '0' && (text[p + 1] == 'x' || text[p + 1] == 'X')) {
            p += 2;
            while (p < e && fav_hex(text[p]) >= 0) {
              v = v * 16u + (uint32_t)fav_hex(text[p++]);
              ++digits;
            }
          } else {
            while (p < e && text[p] >= '0' && text[p] <= '9') {
              v = v * 10u + (uint32_t)(text[p++] - '0');
              ++digits;
            }
          }
          if (!digits) {
            while (p < e && !fav_space(text[p]) && text[p] != ',') {
              ++p;  // skip a malformed token
            }
            continue;
          }
          if (v && gtavi_fav_index(f, v) < 0 && f->count < GTAVI_FAV_MAX) {
            f->ids[f->count++] = v;
          }
        }
        f->generation++;
        return f->count;
      }
    }
    i = e + 1;
  }
  return -1;
}

// --- Pinned catalog entries.
// ----------------------------------------------------------------------

static gtavi_menu_item s_entry_items[GTAVI_FAV_ENTRIES];  // one stable row per entry slot

uint32_t gtavi_fav_entry_fid64(const gtavi_favorites* f, uint32_t catalog_id, uint32_t entry_id,
                               uint32_t entry_hi) {
  for (int i = 0; f && i < f->count && i < GTAVI_FAV_MAX; ++i) {
    const uint32_t id = f->ids[i];
    if (gtavi_fav_is_entry(id)) {
      const uint32_t k = id & ~GTAVI_FAV_ENTRY_BIT;
      if (f->entry_cat[k] == catalog_id && f->entry_id[k] == entry_id &&
          f->entry_hi[k] == entry_hi) {
        return id;
      }
    }
  }
  return 0;
}

uint32_t gtavi_fav_entry_fid(const gtavi_favorites* f, uint32_t catalog_id, uint32_t entry_id) {
  return gtavi_fav_entry_fid64(f, catalog_id, entry_id, 0);
}

// A pin slot is also a row id in Favorites and Arrange. Keep a remembered key in its free
// slot for re-pinning; if every free slot is remembered, drop the displaced row id only.
static int fav_entry_slot(gtavi_favorites* f, uint32_t cat, uint32_t lo, uint32_t hi) {
  _Static_assert(GTAVI_FAV_ENTRIES <= 32, "one bit per entry slot");
  uint32_t used = 0, remembered = 0;
  for (int i = 0; i < f->count; ++i) {
    if (gtavi_fav_is_entry(f->ids[i])) {
      used |= 1u << (f->ids[i] & ~GTAVI_FAV_ENTRY_BIT);
    }
  }
  if (s_nav && f == s_favs) {
    for (int i = 0; i < GTAVI_MENU_MEMO; ++i) {
      const gtavi_menu_memo* m = &s_nav->memo[i];
      if ((m->page == &s_arrange_page || m->page == &gtavi_favorites_page) &&
          gtavi_fav_is_entry(m->row_id)) {
        remembered |= 1u << (m->row_id & ~GTAVI_FAV_ENTRY_BIT);
      }
    }
  }
  int spare = -1, first = -1;
  for (int k = 0; k < GTAVI_FAV_ENTRIES; ++k) {
    if (used & (1u << k)) {
      continue;
    }
    if (f->entry_cat[k] == cat && f->entry_id[k] == lo && f->entry_hi[k] == hi) {
      return k;
    }
    if (first < 0) {
      first = k;
    }
    if (spare < 0 && !(remembered & (1u << k))) {
      spare = k;
    }
  }
  if (spare >= 0 || first < 0) {
    return spare;
  }
  for (int i = 0; i < GTAVI_MENU_MEMO; ++i) {
    gtavi_menu_memo* m = &s_nav->memo[i];
    if ((m->page == &s_arrange_page || m->page == &gtavi_favorites_page) &&
        m->row_id == (GTAVI_FAV_ENTRY_BIT | (uint32_t)first)) {
      m->row_id = 0;
    }
  }
  return first;
}

uint32_t gtavi_fav_pin_entry64(gtavi_favorites* f, uint32_t catalog_id, uint32_t entry_id,
                               uint32_t entry_hi) {
  if (!f || !catalog_id || f->count >= GTAVI_FAV_MAX ||
      gtavi_fav_entry_fid64(f, catalog_id, entry_id, entry_hi)) {
    return 0;
  }
  const int k = fav_entry_slot(f, catalog_id, entry_id, entry_hi);
  if (k < 0) {
    return 0;
  }
  const uint32_t id = GTAVI_FAV_ENTRY_BIT | (uint32_t)k;
  f->entry_cat[k] = catalog_id;
  f->entry_id[k] = entry_id;
  f->entry_hi[k] = entry_hi;
  f->ids[f->count++] = id;
  f->generation++;
  return id;
}

int gtavi_fav_row(const gtavi_favorites* f, const gtavi_menu_item* it, int provider_page,
                  uint32_t* fid, int* entry, uint32_t* catalog_id, uint32_t* entry_id,
                  uint32_t* entry_hi) {
  *fid = 0;
  *entry = 0;
  *entry_hi = 0;
  if (!f || !it || it == &s_arrange_item || (it->flags & GTAVI_ITEM_CAPTURE_VERTICAL)) {
    return 0;
  }
  if (CAT_LINKED(gtavi_catalog_entry_key) && gtavi_catalog_entry_key(it, catalog_id, entry_id)) {
    *entry = 1;
    *fid = gtavi_fav_entry_fid(f, *catalog_id, *entry_id);
    return 1;
  }
  uint32_t page = 0;
  uint64_t key = 0;
  if (DVIEW_LINKED(gtavi_dview_entry_key) && gtavi_dview_entry_key(it, &page, &key)) {
    *entry = 1;
    *catalog_id = page | GTAVI_FAV_CAT_DCAT;
    *entry_id = (uint32_t)key;
    *entry_hi = (uint32_t)(key >> 32);
    *fid = gtavi_fav_entry_fid64(f, *catalog_id, *entry_id, *entry_hi);
    return 1;
  }
  if (!it->id) {
    return 0;
  }
  *fid = it->id;
  return gtavi_fav_index(f, it->id) >= 0 || (gtavi_fav_eligible(it) && !provider_page);
}

// Cross on a pinned entry (Favourites page or Quick Wheel): `row` is its place in the list.
static void fav_entry_activate(int row, int32_t value, void* user) {
  (void)value;
  if (s_favs && row >= 0 && row < s_favs->count && row < GTAVI_FAV_MAX &&
      gtavi_fav_is_entry(s_favs->ids[row])) {
    const uint32_t k = s_favs->ids[row] & ~GTAVI_FAV_ENTRY_BIT;
    const uint32_t cat = s_favs->entry_cat[k];
    if (cat & GTAVI_FAV_CAT_DCAT) {
      if (DVIEW_LINKED(gtavi_dview_activate)) {
        gtavi_dview_activate(cat & ~GTAVI_FAV_CAT_DCAT,
                             ((uint64_t)s_favs->entry_hi[k] << 32) | s_favs->entry_id[k], user);
      }
    } else if (CAT_LINKED(gtavi_catalog_activate)) {
      gtavi_catalog_activate(cat, s_favs->entry_id[k], user);
    }
  }
}

// The row for entry favourite `id`, rebuilt through its catalog (NULL when it is missing).
static const gtavi_menu_item* fav_entry_resolve(uint32_t id, int32_t* src_row) {
  const int i = gtavi_fav_index(s_favs, id);
  if (i < 0) {
    return 0;
  }
  const uint32_t k = id & ~GTAVI_FAV_ENTRY_BIT;
  const uint32_t cat = s_favs->entry_cat[k];
  void* user = s_nav ? s_nav->user : 0;
  const int built =
      (cat & GTAVI_FAV_CAT_DCAT)
          ? DVIEW_LINKED(gtavi_dview_entry_item) &&
                gtavi_dview_entry_item(&s_entry_items[k], cat & ~GTAVI_FAV_CAT_DCAT,
                                       ((uint64_t)s_favs->entry_hi[k] << 32) | s_favs->entry_id[k],
                                       id, fav_entry_activate, user)
          : CAT_LINKED(gtavi_catalog_entry_item) &&
                gtavi_catalog_entry_item(&s_entry_items[k], cat, s_favs->entry_id[k], id,
                                         fav_entry_activate, user);
  if (!built) {
    return 0;
  }
  if (src_row) {
    *src_row = i;
  }
  return &s_entry_items[k];
}

// --- Resolution: walk the static page tree. ----------------------------------------------------

static const gtavi_menu_item* fav_walk(const gtavi_menu_page* pg, uint32_t id, int32_t* src_row,
                                       const gtavi_menu_page** page, int depth) {
  if (!pg || pg->row || depth > 8) {
    return 0;  // provider pages are built on demand: nothing stable to reference
  }
  for (int32_t i = 0; i < pg->item_count; ++i) {
    if (pg->items[i].id == id) {
      if (src_row) {
        *src_row = i;
      }
      if (page) {
        *page = pg;
      }
      return &pg->items[i];
    }
  }
  for (int32_t i = 0; i < pg->item_count; ++i) {
    const gtavi_menu_item* it = &pg->items[i];
    if (it->kind == GTAVI_ITEM_SUBMENU && it->child && it->child != pg) {
      const gtavi_menu_item* r = fav_walk(it->child, id, src_row, page, depth + 1);
      if (r) {
        return r;
      }
    }
  }
  return 0;
}

const gtavi_menu_item* gtavi_fav_find_in(const gtavi_menu_page* root, uint32_t id, int32_t* src_row,
                                         const gtavi_menu_page** page) {
  if (page) {
    *page = 0;
  }
  if (id & GTAVI_FAV_ENTRY_BIT) {
    return gtavi_fav_is_entry(id) ? fav_entry_resolve(id, src_row) : 0;
  }
  return id ? fav_walk(root, id, src_row, page, 0) : 0;
}

const gtavi_menu_item* gtavi_fav_find(const gtavi_menu_page* root, uint32_t id, int32_t* src_row) {
  return gtavi_fav_find_in(root, id, src_row, 0);
}

void gtavi_favorites_bind(gtavi_favorites* f, const gtavi_menu_page* root,
                          struct gtavi_menu_state* nav) {
  s_favs = f;
  s_root = root;
  s_nav = nav;
  gtavi_favorites_refresh();
}

void gtavi_favorites_refresh(void) {
  const int n = s_favs ? (s_favs->count < GTAVI_FAV_MAX ? s_favs->count : GTAVI_FAV_MAX) : 0;
  for (int i = 0; i < n; ++i) {
    s_src_row[i] = -1;
    s_items[i] = gtavi_fav_find_in(s_root, s_favs->ids[i], &s_src_row[i], &s_page[i]);
  }
  s_empty.kind = GTAVI_ITEM_INFO;
  s_empty.flags = GTAVI_ITEM_SELECTABLE;
  s_empty.label = "No favorites yet";
  s_empty.desc = "Press Square on an option to pin it here.";
  s_arrange_item.kind = GTAVI_ITEM_SUBMENU;
  s_arrange_item.id = s_arrange_page.id;
  s_arrange_item.label = "Arrange Favorites";
  s_arrange_item.child = &s_arrange_page;
  s_arrange_item.desc = "Change the order. The first eight are the Quick Wheel's slots.";
}

static void fav_open(const gtavi_menu_item* from, void* user) {
  (void)from;
  (void)user;
  gtavi_favorites_refresh();
}

static int32_t fav_n(void) {
  const int32_t n = s_favs ? s_favs->count : 0;
  return n > 0 ? (n < GTAVI_FAV_MAX ? n : GTAVI_FAV_MAX) : 0;
}

static int32_t fav_count(void* user) {
  (void)user;
  const int32_t n = fav_n();
  return n == 0 ? 1 : n + (n >= 2);  // the empty-state row; or the favourites, then Arrange
}

// The lock of a favourite this build leaves out: the row's own wording.
static const char* fav_not_in_build(void* user) {
  (void)user;
  return GTAVI_REASON_NOT_IN_BUILD;
}
// Favourite `i`'s row; an entry's is rebuilt each time, since its name may resolve meanwhile.
static const gtavi_menu_item* fav_item(int32_t i) {
  if (gtavi_fav_is_entry(s_favs->ids[i])) {
    s_items[i] = fav_entry_resolve(s_favs->ids[i], &s_src_row[i]);
  }
  return s_items[i];
}
static const gtavi_menu_item* fav_row(int32_t i, void* user) {
  const int32_t n = fav_n();
  if (n >= 2 && i == n) {
    return &s_arrange_item;
  }
  if (n == 0 || i < 0 || i >= n) {
    return &s_empty;
  }
  (void)fav_item(i);
  // An option this build leaves out (a diagnostic capability it does not arm) reads as not in this
  // build under its own name; Square removes it as any missing favourite.
  const int hidden = s_items[i] && !gtavi_fav_is_entry(s_favs->ids[i]) &&
                     gtavi_page_row_hidden(s_page[i], s_src_row[i], user);
  const int self = s_items[i] && s_items[i]->child == &gtavi_favorites_page;
  if (s_items[i] && !hidden && !self) {
    return s_items[i];
  }
  gtavi_menu_item* m = &s_missing[s_missing_next++ % FAV_MISSING_RING];
  volatile uint8_t* b = (volatile uint8_t*)m;  // no memset in the freestanding blob
  for (unsigned k = 0; k < sizeof(*m); ++k) {
    b[k] = 0;
  }
  const int entry = gtavi_fav_is_entry(s_favs->ids[i]);
  m->kind = GTAVI_ITEM_ACTION;
  m->label = hidden || self ? gtavi_fav_label(s_items[i]) : entry ? "Missing entry" : "Missing option";
  m->id = s_favs->ids[i];  // Square removes it by this id
  m->flags = GTAVI_ITEM_UNAVAILABLE;
  if (hidden) {
    m->unavailable = fav_not_in_build;
  }
  m->desc = self     ? "Favorites cannot open itself. Square removes this pin."
            : hidden ? "This option is not in this build. Square removes it."
            : entry  ? "This entry is not in this build. Square removes it."
                     : "This option no longer exists. Square removes it.";
  return m;
}

static int32_t fav_source_row(int32_t i, void* user) {
  (void)user;
  return (s_favs && i >= 0 && i < s_favs->count && i < GTAVI_FAV_MAX && s_items[i]) ? s_src_row[i]
                                                                                    : i;
}

// --- Arrange Favorites ---
// The rows are the favourites by name, built on demand in a small ring. Each takes over Up and Down
// while it is picked up: Cross picks it up, Up/Down swap it with its neighbour and move the
// selection with it, Cross keeps the order, and Circle or closing the menu restores the order from
// before. Only a kept change advances the generation, so an order that is still being moved never
// reaches the preferences file.

#define ARR_RING 4
static gtavi_menu_item s_arr_ring[ARR_RING];
static unsigned s_arr_next;
static uint32_t s_arr_saved[GTAVI_FAV_MAX];  // the order when the row was picked up
static const char* const k_wheel_slot[8] = {"Wheel 1", "Wheel 2", "Wheel 3", "Wheel 4",
                                            "Wheel 5", "Wheel 6", "Wheel 7", "Wheel 8"};

static void arr_select(int32_t i) {
  if (s_nav && s_nav->open && s_nav->depth > 0 &&
      s_nav->stack[s_nav->depth - 1].page == &s_arrange_page) {
    s_nav->stack[s_nav->depth - 1].selected = i;  // the core then keeps it in the window
  }
}

static void arr_capture(int row, int32_t code, void* user) {
  (void)user;
  const int32_t n = fav_n();
  if (!s_favs || row < 0 || row >= n) {
    return;
  }
  switch (code) {
    case GTAVI_CAPTURE_BEGIN:
      for (int32_t i = 0; i < n; ++i) {
        s_arr_saved[i] = s_favs->ids[i];
      }
      return;
    case GTAVI_CAPTURE_UP:
    case GTAVI_CAPTURE_DOWN:
      arr_select(fav_swap(s_favs, row, code == GTAVI_CAPTURE_UP ? -1 : 1));
      break;
    case GTAVI_CAPTURE_DONE:
      if (s_arr_saved[row] != s_favs->ids[row]) {
        s_favs->generation++;
      }
      return;
    case GTAVI_CAPTURE_CANCEL: {
      const uint32_t id = s_favs->ids[row];
      int32_t back = row;
      for (int32_t i = 0; i < n; ++i) {
        s_favs->ids[i] = s_arr_saved[i];
        back = s_arr_saved[i] == id ? i : back;
      }
      arr_select(back);
      break;
    }
    default:
      return;  // Left/Right: nothing
  }
  gtavi_favorites_refresh();
}

static int32_t arr_count(void* user) {
  (void)user;
  return fav_n();
}

static const gtavi_menu_item* arr_row(int32_t i, void* user) {
  (void)user;
  gtavi_menu_item* it = &s_arr_ring[s_arr_next++ % ARR_RING];
  volatile uint8_t* b = (volatile uint8_t*)it;
  for (unsigned k = 0; k < sizeof(*it); ++k) {
    b[k] = 0;
  }
  if (i < 0 || i >= fav_n()) {
    it->kind = GTAVI_ITEM_SECTION;  // out of range: an inert row
    return it;
  }
  const gtavi_menu_item* src = fav_item(i);
  it->kind = GTAVI_ITEM_ACTION;
  it->id = s_favs->ids[i];
  it->flags = GTAVI_ITEM_CAPTURE | GTAVI_ITEM_CAPTURE_VERTICAL | GTAVI_ITEM_NO_PIN |
              (src ? src->flags & GTAVI_ITEM_VERBATIM : 0u);
  it->label = src ? gtavi_fav_label(src) : "Missing option";
  it->icon = src ? src->icon : 0;
  it->note = i < 8 ? k_wheel_slot[i] : 0;
  it->verb = "Move";
  it->on_change = arr_capture;
  it->desc = "Cross picks it up, Up and Down move it. Cross keeps the order, Circle puts it back.";
  return it;
}
