// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) RaringM
#pragma once

#include "menu_item.h"

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

// Favourites: the options the player pinned, known by their fixed item id. A favourite is a
// reference. The Favourites page shows the original item itself, with its callbacks, value,
// availability, status and card, and it still finds an item that moved to another page. The Quick
// Wheel shows the first eight.
//
// Square on a row pins or unpins it (gtavi_menu_core_set_fav_button names the button; 0 = no
// favourites and no hints). A row can be pinned when it has an id, stands on a static page, and is
// a toggle, slider, stepper, colour, submenu or an action (but not one that takes over the
// directions, a capture). Readings and rows built on demand cannot.
//
// Catalog entries (a vehicle, a weapon, a place) can be pinned too, by (catalog page_id, entry id)
// (menu_catalog.h).
// - They are in the same ordered list. Such a favourite's id is GTAVI_FAV_ENTRY_BIT | k, and slot k
//   of entry_cat / entry_id holds the key; a slot is free when no id refers to it. Ids of static
//   items stay below GTAVI_FAV_ENTRY_BIT (a test holds them below 0x10000).
// - The row is built through the catalog (label, card, availability, operation), and Cross does
//   what it does in the browser. An entry that is in no catalog any more shows as a missing option.
//   Arrange and the Quick Wheel treat both kinds alike.
//
// Entries of the daemon's catalogs (Spawn Someone, Play As a Model, the Wardrobe; menu_pages.c) are
// pinned by (view page_id, 64-bit entry id). entry_cat holds the page_id with GTAVI_FAV_CAT_DCAT,
// entry_id the low word and entry_hi the high one (0 for a static catalog). The key is the view's
// page, not its catalog, because two views of one catalog do different things.
//
// The list is kept as plain words in worker memory; `generation` goes up with every change, so the
// worker knows when to store it. gtavi_favorites_parse reads `favorites = 0x0101, 0x0302` from
// menu-theme.ini. An id that no longer exists shows as a "Missing option" row that Square removes;
// it is never dropped silently.

// Matches the prefs store (64); the Quick Wheel shows the first 8.
#define GTAVI_FAV_MAX 64
#define GTAVI_FAV_ENTRIES 32             // pinned catalog entries (the prefs store's entry table)
#define GTAVI_FAV_ENTRY_BIT 0x80000000u  // a pinned entry's id: this bit | its slot
#define GTAVI_FAV_CAT_DCAT 0x80000000u   // entry_cat: a daemon catalog view's page_id

typedef struct gtavi_favorites {
  uint32_t ids[GTAVI_FAV_MAX];  // in the user's order
  int32_t count;
  uint32_t generation;                    // bumps on every change
  uint32_t entry_cat[GTAVI_FAV_ENTRIES];  // pinned catalog entries: catalog page_id (0 = never set)
  uint32_t entry_id[GTAVI_FAV_ENTRIES];   //   and entry id
  uint32_t entry_hi[GTAVI_FAV_ENTRIES];   //   and its high word (daemon views; else 0)
} gtavi_favorites;

static inline int gtavi_fav_is_entry(uint32_t id) {
  return (id & GTAVI_FAV_ENTRY_BIT) && (id & ~GTAVI_FAV_ENTRY_BIT) < GTAVI_FAV_ENTRIES;
}

static inline int gtavi_fav_eligible(const gtavi_menu_item* it) {
  if (!it || !it->id || (it->flags & GTAVI_ITEM_NO_PIN)) {
    return 0;
  }
  if (it->kind == GTAVI_ITEM_ACTION && (it->flags & GTAVI_ITEM_CAPTURE)) {
    return 0;  // Move Menu and the like belong to their page
  }
  return gtavi_item_kind_of(it->kind)->pin;
}
static inline int gtavi_fav_index(const gtavi_favorites* f, uint32_t id) {  // -1 if absent
  for (int i = 0; f && i < f->count && i < GTAVI_FAV_MAX; ++i) {
    if (f->ids[i] == id) {
      return i;
    }
  }
  return -1;
}
// Pin or unpin: 1 added, 0 removed, -1 full or invalid.
static inline int gtavi_fav_toggle(gtavi_favorites* f, uint32_t id) {
  if (!f || !id) {
    return -1;
  }
  const int i = gtavi_fav_index(f, id);
  if (i >= 0) {
    for (int j = i; j + 1 < f->count; ++j) {
      f->ids[j] = f->ids[j + 1];
    }
    f->count--;
    f->generation++;
    return 0;
  }
  if (f->count >= GTAVI_FAV_MAX) {
    return -1;
  }
  f->ids[f->count++] = id;
  f->generation++;
  return 1;
}
// Move entry `i` one place up (dir -1) or down (+1); returns its new index (or i at an end).
int gtavi_fav_move(gtavi_favorites* f, int i, int dir);
// Read the `favorites` key from menu-theme.ini text (comma/space separated hex or decimal ids;
// duplicates and zeros ignored, at most GTAVI_FAV_MAX). Returns the number loaded, or -1 when the
// text has no favorites key (the list is then left untouched).
int gtavi_favorites_parse(gtavi_favorites* f, const char* text, size_t len);

// The favourite id of the pinned catalog entry (catalog_id, entry_id), or 0 when it is not pinned.
uint32_t gtavi_fav_entry_fid(const gtavi_favorites* f, uint32_t catalog_id, uint32_t entry_id);
// Pin a catalog entry at the end of the list: its new id, or 0 when the list or the entry table is
// full (or it is already pinned: use its id to unpin with gtavi_fav_toggle).
// The same with the entry id's high word (a daemon view's entry; 0 for a static catalog's).
uint32_t gtavi_fav_entry_fid64(const gtavi_favorites* f, uint32_t catalog_id, uint32_t entry_id,
                               uint32_t entry_hi);
uint32_t gtavi_fav_pin_entry64(gtavi_favorites* f, uint32_t catalog_id, uint32_t entry_id,
                               uint32_t entry_hi);
// Whether Square can pin or unpin the selected row (1), with the id it is or would be listed under
// in *fid. For a catalog entry's row *entry is set, with its key in *catalog_id / *entry_id /
// *entry_hi, and *fid is 0 while it is not pinned.
int gtavi_fav_row(const gtavi_favorites* f, const gtavi_menu_item* it, int provider_page,
                  uint32_t* fid, int* entry, uint32_t* catalog_id, uint32_t* entry_id,
                  uint32_t* entry_hi);

// Entries of the daemon's catalogs (menu_pages.c; a menu without that browser treats them as
// missing).
// - gtavi_dview_entry_key: 1 for a browser row of a view that pins, with its key.
// - gtavi_dview_entry_item: the favourite row `fid` (GTAVI_FAV_ENTRY_BIT | its slot) for the entry.
//   It has its name once the daemon has answered; until then it says "loading" and refuses. 0 when
//   the view does not pin or the daemon does not list the entry.
// - gtavi_dview_activate: runs the view's own Cross on the entry when it is named and available; 1
//   if it ran.
int gtavi_dview_entry_key(const gtavi_menu_item* it, uint32_t* page_id, uint64_t* entry_id);
int gtavi_dview_entry_item(gtavi_menu_item* out, uint32_t page_id, uint64_t entry_id, uint32_t fid,
                           void (*on_change)(int, int32_t, void*), void* user);
int gtavi_dview_activate(uint32_t page_id, uint64_t entry_id, void* user);

// The item with `id` anywhere under `root` (static pages, depth first), or NULL. *src_row receives
// its row on its own page. A favourite of a catalog entry gives a row built through its catalog,
// valid until that favourite is looked up again; *src_row is then its place in the list, which its
// activation uses.
const gtavi_menu_item* gtavi_fav_find(const gtavi_menu_page* root, uint32_t id, int32_t* src_row);
// gtavi_fav_find, and the page the item is declared on in *page (NULL for a catalog entry): with
// `src_row`, gtavi_page_row_hidden(*page, *src_row, user) says whether this build leaves it out.
const gtavi_menu_item* gtavi_fav_find_in(const gtavi_menu_page* root, uint32_t id, int32_t* src_row,
                                         const gtavi_menu_page** page);

// The Favourites page, a provider page that the core binds to its list, root and navigation state.
// With two or more favourites it ends with an "Arrange Favorites" row. That page lists the
// favourites as plain rows: Cross picks one up, Up/Down move it and the selection with it, Cross
// keeps the order, Circle puts it back. The first eight rows show their Quick Wheel slot.
struct gtavi_menu_state;
extern gtavi_menu_page gtavi_favorites_page;

static inline const char* gtavi_fav_label(const gtavi_menu_item* it) {
  return (it->flags & GTAVI_ITEM_PIN_LABEL) && it->pin_label ? it->pin_label : it->label;
}

void gtavi_favorites_bind(gtavi_favorites* f, const gtavi_menu_page* root,
                          struct gtavi_menu_state* nav);
void gtavi_favorites_refresh(void);  // re-resolve after the list changed

// A root row that opens the Favourites page.
#define GTAVI_FAVORITES_ITEM_F(lbl) \
  .kind = GTAVI_ITEM_SUBMENU, .label = (lbl), .child = &gtavi_favorites_page, .flags = GTAVI_ITEM_NO_PIN

#ifdef __cplusplus
}
#endif
