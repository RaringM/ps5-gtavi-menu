// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) RaringM
// The browser for a catalog in the menu's memory (menu_catalog.h): categories, entries, Search,
// letter headings, Recent, and sorting by the names the game shows.

#include "menu_catalog.h"

#include "menu_format.h"
#include "menu_keyboard.h"

#include "menu_nav.h"

#define GTAVI_HAVE_CATALOG 1  // (menu_favorites.c: plain, not weak, declarations in the blob)

// Shared state (script thread only): the catalog being browsed and the category on screen.
static const gtavi_catalog* s_cat;
static const gtavi_catalog_category* s_category;

// Recent: for each catalog the last entries activated with Cross, most recent first, each once. The
// entry ids are what is kept (the preferences store them as "recent" lines). `hint` remembers where
// an id was found, so it is found at once unless the table changed. CAT_RECENT_SLOTS covers every
// catalog of the menu; if there were more, the list used longest ago would go, never one in use.
// Rows always lead back to &catalog->entries[i], never to a copy.
#define CAT_RECENT_MAX GTAVI_CATALOG_RECENT_PER
#define CAT_RECENT_SLOTS GTAVI_CATALOG_RECENT_CATALOGS
typedef struct {
  const gtavi_catalog* cat;  // NULL = free
  uint32_t used;             // s_recent_clock when last activated (or restored): LRU order
  uint32_t count;
  uint32_t id[CAT_RECENT_MAX];    // entry ids, most recent first
  uint32_t hint[CAT_RECENT_MAX];  // index in cat->entries where id[k] was last seen
} cat_recent;
static cat_recent s_recent[CAT_RECENT_SLOTS];
static uint32_t s_recent_clock;
static int s_recent_deferred;  // this press's action says itself when its entry counts as used
static uint32_t s_recent_gen;  // bumps on every change (the worker mirrors the lists into prefs)
_Static_assert(CAT_RECENT_SLOTS* CAT_RECENT_MAX == GTAVI_CATALOG_RECENT_TOTAL, "recent capacity");
// Whether the Recent row is there is decided when the categories page opens and stays for that
// visit, so rows never shift under the selection. Recent's own rows are a snapshot taken when it is
// opened: activating an entry moves it to the front of the list, but not of the page on screen.
static uint8_t s_recent_shown;
static uint8_t s_head_shown;  // catalog.head / head_next / head_third rows shown for this visit (0..3)
static uint8_t s_head_mask;   // bit 0: head, bit 1: head_next, bit 2: head_third
static uint32_t s_view[CAT_RECENT_MAX];  // the open Recent page: entry indices
static uint32_t s_view_n;
static const gtavi_catalog_category k_recent_category = {.name = "Recent"};  // sentinel category

// Search: a second extra category that covers the whole catalog. Only for catalogs of more than
// CAT_SEARCH_OVER entries that are all in memory (not a runtime catalog, which holds one category
// at a time).
//
// The page starts with CAT_SEARCH_CTL control rows: the query, Type, Delete Letter, Clear. Type
// opens the controller keyboard (menu_keyboard.h), and the list narrows while typing. Below them
// stands every entry whose display name contains the query, upper or lower case, in catalog order.
// The display name is the game's when it is known, else the fallback label. These are ordinary
// entry rows with the entry's own Cross, card, operations, pins and Recent. The query is kept while
// the game runs, until another catalog is searched.
#define CAT_SEARCH_OVER 24
#define CAT_SEARCH_CTL 4
#define CAT_QUERY 20
static const gtavi_catalog_category k_search_category = {.name = "Search"};
static const gtavi_catalog* s_query_cat;
static char s_query[CAT_QUERY];
static uint32_t s_query_n;
static char s_query_show[CAT_QUERY + 2];  // "SMO_"
static char s_query_desc[48];
static uint16_t s_found[1024];
static uint32_t s_found_n;
static int s_query_wait;
static uint8_t s_search_refresh;
static uint32_t s_search_pending;
static uint32_t s_search_next, s_search_keep, s_search_old;
// A Search may need one more tick to check the name of the remembered result.
static uint32_t s_search_defer_hash;
static uint32_t s_search_defer_id;

// Letter headings: in a category of more than CAT_HEAD_OVER entries a heading stands before the
// first entry of each new initial of the fallback label ('#' for digits and symbols). The table is
// built once, when the category is opened: heading k is at row head_at[k] + k.
#define CAT_HEAD_OVER 24
#define CAT_HEAD_MAX 32  // 27 initials, with room for an unsorted run; further changes get none
static uint32_t s_head_at[CAT_HEAD_MAX];  // offset in the category of the entry it precedes
static char s_head_ch[CAT_HEAD_MAX];
static uint32_t s_head_n;
// Jump to Letter: a category with headings starts with a row that opens a page of its initials.
// Picking one goes back (GTAVI_ITEM_RETURN), and the entries page's on_return selects that letter's
// first entry. This row is row 0, so every other row of such a category is one further down.
static uint32_t s_act;         // 1 while the open category shows its action row
static uint32_t s_extra;       // extra whole-category rows (category_row / category_row_next, 0..2)
static uint8_t s_extra_mask;   // bit 0: category_row, bit 1: category_row_next
static uint32_t s_action_at;    // position of the whole-category controls
static uint32_t s_jump;         // 1 while the open category shows the Jump to Letter row
static int32_t s_jump_to = -1;  // entries-page row picked on the letter page, until returned
static char s_jump_note[8];     // "A-Z": the first and last initial

// Order by display name (catalog.sort_key): one key per entry of the catalog last browsed, looked
// up in the background (gtavi_catalog_tick). The keys have a buffer of their own, because the
// worker's display cache drops old names and Shops alone has more entries than it holds.
//
// A category whose keys are all known when it is entered is shown in key order (s_vorder),
// otherwise in the shipped order (by fallback label) without headings. The keys are checked again
// when the menu opens, as the game's language may have changed.
#define CAT_KEY GTAVI_CATALOG_KEY
#define CAT_KEYS_MAX GTAVI_CATALOG_KEYS_MAX  // the largest sorted catalog (Places)
static const gtavi_catalog* s_key_cat;
static uint8_t s_key[CAT_KEYS_MAX][CAT_KEY];
static int8_t s_key_st[CAT_KEYS_MAX];    // -1 stale, 0 unknown, 1 display name, 2 fallback label
static uint32_t s_key_cursor;            // background scan over the whole catalog
static uint32_t s_key_slice;             // background scan over the open category first
static int8_t s_names = -1;              // -1 unknown, 0 names off, 1 names on
static uint16_t s_vorder[CAT_KEYS_MAX];  // the shown category: slice offsets in the order shown
static uint8_t s_vsorted;                // 1 = the shown category is in display-name order
static uint8_t s_refresh_order;          // finish a previously known short list once

// Both pages are provider pages: a row is built from the catalog when it is asked for, in a small
// ring. So a catalog of thousands of entries needs no memory per entry, and only the rows on screen
// or passed by navigation are ever built.
#define CAT_RING 4
static gtavi_menu_item s_ring[CAT_RING];
static unsigned s_ring_next;
static char s_counts[CAT_RING][8];
static char s_descs[CAT_RING][24];
static char s_heads[CAT_RING][2];

// Browsing views (catalog.views): the view chosen per catalog for the process (0 = its own
// categories), and the open category's order (NULL = its slice is contiguous in the entries).
#define CAT_VSEL_SLOTS GTAVI_CATALOG_VIEW_SETTINGS  // one per registered catalog
static struct {
  const gtavi_catalog* cat;
  int32_t sel;
} s_vsel[CAT_VSEL_SLOTS];
static unsigned s_vsel_next;
static const uint16_t* s_order;
static uint32_t s_order_n;
static const char* s_view_names[GTAVI_CATALOG_VIEWS_MAX + 1];

static void cat_open_categories(const gtavi_menu_item* from, void* user);
static void cat_open_entries(const gtavi_menu_item* from, void* user);
static int32_t cat_category_count(void* user);
// A menu_words catalog's own name: its line in the title's context if the language has one (a word
// the menu uses in two senses), else the name, which the row looks up as usual.
static const char* cat_word(const gtavi_catalog* c, const char* name, int* identity) {
  return c->menu_words ? gtavi_tr_in_with_identity(c->title, name, identity) : name;
}
const char* gtavi_catalog_fallback_text(const gtavi_catalog* c, const char* label) {
  return c->menu_words ? gtavi_tr_word(c->title, label) : label;
}
static const gtavi_menu_item* cat_category_row(int32_t i, void* user);
static int32_t cat_entry_count(void* user);
static const gtavi_menu_item* cat_entry_row(int32_t i, void* user);
static int32_t cat_entry_ordinal(int32_t row, int32_t* total, void* user);
static int32_t cat_entries_return(void* user);
static int32_t cat_entries_first(void* user);
static int32_t cat_jump_count(void* user);
static const gtavi_menu_item* cat_jump_row(int32_t i, void* user);

static int32_t cat_categories_first(void* user);
gtavi_menu_page gtavi_catalog_categories_page = {.title = "Catalog",
                                                 .on_open = cat_open_categories,
                                                 .count = cat_category_count,
                                                 .row = cat_category_row,
                                                 .first_row = cat_categories_first};
static gtavi_menu_page s_entries_page = {.title = "Entries",
                                         .on_open = cat_open_entries,
                                         .count = cat_entry_count,
                                         .row = cat_entry_row,
                                         .ordinal = cat_entry_ordinal,
                                         .on_return = cat_entries_return,
                                         .first_row = cat_entries_first};
static int cat_search_sync_stale(void* user);
static void cat_search_sync_take(void* user);
static void cat_search_sync_prepare(uint32_t want_id, void* user);
static int32_t cat_search_sync_miss(uint32_t want_id, int* defer, void* user);
static const gtavi_menu_page_sync k_search_sync = {.stale = cat_search_sync_stale,
                                                   .take = cat_search_sync_take,
                                                   .prepare = cat_search_sync_prepare,
                                                   .miss_row = cat_search_sync_miss};
// Search opens the entries page's callbacks through a page of its own, so Left/Right on a
// category's page (which walks the rows that open the same page) never walks into Search, where
// Left/Right picks letters.
static gtavi_menu_page s_search_page = {.title = "Search",
                                        .crumb = "Search",
                                        .on_open = cat_open_entries,
                                        .count = cat_entry_count,
                                        .row = cat_entry_row,
                                        .ordinal = cat_entry_ordinal,
                                        .first_row = cat_entries_first,
                                        .sync = &k_search_sync};
static gtavi_menu_page s_jump_page = {.title = "Jump to Letter",
                                      .crumb = "Letters",
                                      .desc = "Pick a letter to go to its first entry.",
                                      .count = cat_jump_count,
                                      .row = cat_jump_row};

// Freestanding helpers (no libc in the worker blob).
static gtavi_menu_item* cat_scratch(unsigned* slot) {
  *slot = s_ring_next++ % CAT_RING;
  volatile uint8_t* b = (volatile uint8_t*)&s_ring[*slot];
  for (unsigned i = 0; i < sizeof(gtavi_menu_item); ++i) {
    b[i] = 0;
  }
  return &s_ring[*slot];
}

// A count into one of the 8-byte count buffers.
static void cat_count_text(char* out, uint32_t v) {
  gtavi_writer w;
  gtavi_writer_init(&w, out, 8);
  gtavi_put_uint(&w, v, 0);
}

// --- Recent. ----------------------------------------------------------------------------------

static int cat_recent_enabled(const gtavi_catalog* cat) {
  return cat && (!cat->no_pin || cat->keep_recent);
}

static GTAVI_OUTLINE cat_recent* cat_recent_find(const gtavi_catalog* cat) {
  for (unsigned k = 0; cat && k < CAT_RECENT_SLOTS; ++k) {
    if (s_recent[k].cat == cat) {
      return &s_recent[k];
    }
  }
  return 0;
}

// A list for a catalog that has none: a free slot, else the one used longest ago.
static cat_recent* cat_recent_claim(const gtavi_catalog* cat) {
  cat_recent* r = &s_recent[0];
  for (unsigned k = 0; k < CAT_RECENT_SLOTS && r->cat; ++k) {
    if (!s_recent[k].cat || s_recent[k].used < r->used) {
      r = &s_recent[k];
    }
  }
  r->cat = cat;
  r->count = 0;
  return r;
}

// entries[idx] of `cat` was used: move (or add) it to the front of that catalog's list.
static void cat_recent_note(const gtavi_catalog* cat, uint32_t idx) {
  if (!cat_recent_enabled(cat)) {
    return;
  }
  cat_recent* r = cat_recent_find(cat);
  if (!r) {
    r = cat_recent_claim(cat);
  }
  r->used = ++s_recent_clock;
  const uint32_t id = cat->entries[idx].id;
  uint32_t k = 0;
  while (k < r->count && r->id[k] != id) {
    ++k;
  }
  if (k == r->count && k == CAT_RECENT_MAX) {
    --k;  // full: the oldest drops out
  } else if (k == r->count) {
    r->count++;
  }
  for (; k > 0; --k) {
    r->id[k] = r->id[k - 1];
    r->hint[k] = r->hint[k - 1];
  }
  r->id[0] = id;
  r->hint[0] = idx;
  s_recent_gen++;
}

// Cross on entries[idx] of `cat`: its action, which makes it the most recent unless it defers.
static void cat_run(const gtavi_catalog* cat, uint32_t idx, void* user) {
  s_recent_deferred = 0;
  if (cat->activate) {
    cat->activate(&cat->entries[idx], user);
  }
  if (!s_recent_deferred) {
    cat_recent_note(cat, idx);
  }
}

void gtavi_catalog_recent_defer(void) {
  s_recent_deferred = 1;
}

uint32_t gtavi_catalog_recent_generation(void) {
  return s_recent_gen;
}

// Lists in the order they were last used (most recent first), so a restore rebuilds the same LRU
// order; only registered catalogs, since only those can be found again by page_id.
int gtavi_catalog_recent_export(uint32_t* page_ids, uint32_t* ids, int max) {
  int n = 0;
  uint32_t below = ~0u;  // next list: the most recently used one used before `below`
  for (unsigned pass = 0; pass < CAT_RECENT_SLOTS; ++pass) {
    const cat_recent* r = 0;
    for (unsigned k = 0; k < CAT_RECENT_SLOTS; ++k) {
      const cat_recent* c = &s_recent[k];
      if (c->cat && c->used < below && (!r || c->used > r->used)) {
        r = c;
      }
    }
    if (!r) {
      break;
    }
    below = r->used;
    if (gtavi_catalog_by_id(r->cat->page_id) != r->cat) {
      continue;
    }
    for (uint32_t j = 0; j < r->count && n < max; ++j) {
      page_ids[n] = r->cat->page_id;
      ids[n++] = r->id[j];
    }
  }
  return n;
}

void gtavi_catalog_recent_restore(const uint32_t* page_ids, const uint32_t* ids, int n) {
  for (int i = 0; page_ids && ids && i < n; ++i) {
    const gtavi_catalog* cat = gtavi_catalog_by_id(page_ids[i]);
    if (!cat_recent_enabled(cat)) {
      continue;
    }
    cat_recent* r = cat_recent_find(cat);
    if (!r) {
      if (s_recent[CAT_RECENT_SLOTS - 1].cat) {
        continue;  // never push out a list restored earlier in the same file
      }
      unsigned k = 0;
      while (s_recent[k].cat) {
        ++k;
      }
      r = &s_recent[k];
      r->cat = cat;
      r->count = 0;
      r->used = (uint32_t)(n - i);  // the file lists the most recently used catalog first
      s_recent_clock = (uint32_t)n;
    }
    int dup = 0;
    for (uint32_t j = 0; j < r->count; ++j) {
      dup |= r->id[j] == ids[i];
    }
    if (!dup && r->count < CAT_RECENT_MAX) {
      r->id[r->count] = ids[i];   // in file order: most recent first
      r->hint[r->count++] = ~0u;  // found by id when shown (the table may have changed)
    }
  }
}

// The Recent entries of the browsed catalog, resolved to entry indices (ids no longer in the
// table are skipped).
// Whether Recent id k still names an entry at its cached place.
static int cat_recent_live(const cat_recent* r, uint32_t k) {
  return r->hint[k] < s_cat->entry_count && s_cat->entries[r->hint[k]].id == r->id[k];
}
// Finds each id's entry again when the table moved it (restored ids, a regrouped palette). An id
// that is not in the table comes from another build. It stays in the list, so that a build that has
// it shows it again, but it is neither shown nor counted here.
static void cat_recent_resolve(cat_recent* r) {
  for (uint32_t k = 0; r && k < r->count; ++k) {
    if (cat_recent_live(r, k)) {
      continue;
    }
    uint32_t i = 0;
    while (i < s_cat->entry_count && s_cat->entries[i].id != r->id[k]) {
      ++i;
    }
    r->hint[k] = i;  // entry_count when missing: not live
  }
}
static void cat_recent_snapshot(void) {
  s_view_n = 0;
  cat_recent* r = cat_recent_find(s_cat);
  cat_recent_resolve(r);
  for (uint32_t k = 0; r && k < r->count; ++k) {
    if (cat_recent_live(r, k)) {
      s_view[s_view_n++] = r->hint[k];
    }
  }
}

// The entries Recent can show (the count on its row): ids this table no longer has are not counted.
static int s_recent_held;  // gtavi_catalog_recent_held
void gtavi_catalog_recent_held(int held) {
  s_recent_held = held != 0;
}

static uint32_t cat_recent_count(void) {
  const cat_recent* r = cat_recent_find(s_cat);
  uint32_t n = 0;
  for (uint32_t k = 0; r && k < r->count; ++k) {
    n += cat_recent_live(r, k);
  }
  return n;
}
static int cat_recent_has_missing(void) {
  const cat_recent* r = cat_recent_find(s_cat);
  return r && cat_recent_count() < r->count;
}

// --- Views. ------------------------------------------------------------------------------------

static GTAVI_OUTLINE uint32_t cat_views(void) {
  return (s_cat && s_cat->views)
             ? (s_cat->view_count < GTAVI_CATALOG_VIEWS_MAX ? s_cat->view_count
                                                            : GTAVI_CATALOG_VIEWS_MAX)
             : 0;
}
// The catalog's view choice (a slot claimed on first use; the oldest is given up past four).
static int32_t* cat_vsel(void) {
  for (unsigned k = 0; k < CAT_VSEL_SLOTS; ++k) {
    if (s_vsel[k].cat == s_cat) {
      return &s_vsel[k].sel;
    }
  }
  const unsigned k = s_vsel_next++ % CAT_VSEL_SLOTS;
  s_vsel[k].cat = s_cat;
  s_vsel[k].sel = 0;
  return &s_vsel[k].sel;
}
static const gtavi_catalog_view* cat_active_view(void) {
  if (!cat_views()) {
    return 0;
  }
  const int32_t v = *cat_vsel();
  return (v > 0 && (uint32_t)v <= cat_views()) ? &s_cat->views[v - 1] : 0;
}
const gtavi_catalog_view* gtavi_catalog_view_shown(void) {
  return cat_active_view();
}
const gtavi_catalog_category* gtavi_catalog_category_shown(void) {
  return s_category;
}
static const gtavi_catalog_category* cat_cats(void) {
  const gtavi_catalog_view* v = cat_active_view();
  return v ? v->categories : s_cat->categories;
}
static uint32_t cat_ncat(void) {
  const gtavi_catalog_view* v = cat_active_view();
  return v ? v->category_count : s_cat->category_count;
}
static int cat_search_on(void) {
  return s_cat && s_cat->entries && s_cat->entry_count > CAT_SEARCH_OVER && !s_cat->on_category;
}
// What the categories page shows, in order: the categories that are not hidden
// (catalog.category_hidden), under heading rows when the catalog groups them
// (catalog.category_group: groups in order, group 0 last). Inside a group the categories keep their
// own order. An element is a category index, or CAT_DISP_HEAD | group for a heading. It is built
// again whenever the page counts its rows, because what is hidden can change during a visit, and
// rows and count must match.
#define CAT_GROUPS_MAX 32u
#define CAT_DISP_MAX (GTAVI_CATALOG_CATEGORIES_MAX + CAT_GROUPS_MAX)
#define CAT_DISP_HEAD 0x8000u
static uint16_t s_disp[CAT_DISP_MAX];
static uint32_t s_disp_n;
static int cat_hidden_c(uint32_t c, void* user) {
  return s_cat->category_hidden && s_cat->category_hidden(&cat_cats()[c], user);
}
// Each category is asked once: this runs many times a tick, over a few hundred of them.
static void cat_disp_build(void* user) {
  uint8_t group[GTAVI_CATALOG_CATEGORIES_MAX];  // CAT_GROUPS_MAX: not shown
  uint32_t n = s_cat ? cat_ncat() : 0;
  n = n < GTAVI_CATALOG_CATEGORIES_MAX ? n : GTAVI_CATALOG_CATEGORIES_MAX;
  uint32_t groups = 0;  // a bit for each group with a category shown
  for (uint32_t c = 0; c < n; ++c) {
    uint32_t g = CAT_GROUPS_MAX;
    if (!cat_hidden_c(c, user)) {
      g = s_cat->category_group ? s_cat->category_group(&cat_cats()[c], user) : 0u;
      g = g < CAT_GROUPS_MAX ? g : 0u;
      groups |= 1u << g;
    }
    group[c] = (uint8_t)g;
  }
  s_disp_n = 0;
  for (uint32_t k = 1; k <= CAT_GROUPS_MAX; ++k) {
    const uint32_t g = k % CAT_GROUPS_MAX;  // 1, 2, ... then 0 ("Other") last
    if (!(groups >> g & 1u)) {
      continue;
    }
    if (groups & (groups - 1u)) {  // one group only: a lone heading adds a row and says nothing
      s_disp[s_disp_n++] = (uint16_t)(CAT_DISP_HEAD | g);
    }
    for (uint32_t c = 0; c < n; ++c) {
      if (group[c] == g) {
        s_disp[s_disp_n++] = (uint16_t)c;
      }
    }
  }
}
static uint32_t cat_nshown(void* user) {
  cat_disp_build(user);
  return s_disp_n;
}

// The rows above the categories (menu_catalog.h has the page's order): Search first, so the
// categories below stay one block, set apart by a heading of their own.
static uint32_t cat_top_rows(void) {
  return (cat_search_on() ? 1u : 0u) + s_head_shown + (cat_views() ? 1u : 0u) + s_recent_shown;
}
// The Categories heading: only below other rows, and never right above a group's heading.
// (Reads the display list: call after cat_disp_build.)
static GTAVI_OUTLINE uint32_t cat_block_head(void) {
  return cat_top_rows() && s_disp_n && !(s_disp[0] & CAT_DISP_HEAD);
}
// Entry index of slice offset `off` of the open category (through the view's order).
static GTAVI_OUTLINE uint32_t cat_eidx(uint32_t off) {
  const uint32_t k = s_category->first + off;
  const uint32_t x = s_order ? s_order[k] : k;
  return x < s_cat->entry_count ? x : 0u;  // a malformed order never reads past the entries
}
static uint32_t s_view_gen;  // moves on every Browse By change (the worker mirrors it to prefs)
static void cat_view_changed(int row, int32_t v, void* user) {
  (void)row;
  (void)v;
  (void)user;  // the stepper wrote the choice; the category rows follow it as they are built
  s_view_gen++;
}

// --- Categories. -------------------------------------------------------------------------------

static void cat_keys_bind(void* user);

static void cat_open_categories(const gtavi_menu_item* from, void* user) {
  s_vsorted = 0;
  s_category = 0;
  s_cat = from ? (const gtavi_catalog*)from->data : 0;
  s_query_wait = 0;
  s_search_pending = s_search_next = 0;
  s_search_refresh = 0;
  s_search_defer_id = 0;
  if (s_cat && s_cat->prepare) {
    s_cat->prepare();
  }
  if (s_cat && s_cat->on_open) {
    s_cat->on_open(user);  // a runtime catalog publishes its categories now
  }
  if (s_cat && s_cat->opened_from) {
    s_cat->opened_from(from, user);
  }
  s_head_mask = 0;
  if (s_cat && s_cat->head && s_cat->head(user)) {
    s_head_mask |= 1u;
  }
  if (s_cat && s_cat->head_next && s_cat->head_next(user)) {
    s_head_mask |= 2u;
  }
  if (s_cat && s_cat->head_third && s_cat->head_third(user)) {
    s_head_mask |= 4u;
  }
  s_head_shown = (uint8_t)((s_head_mask & 1u) + ((s_head_mask >> 1) & 1u) + ((s_head_mask >> 2) & 1u));
  cat_keys_bind(user);
  if (s_cat) {
    cat_recent_resolve(cat_recent_find(s_cat));  // restored ids find their entries once a visit
  }
  s_recent_shown = cat_recent_enabled(s_cat) && cat_recent_count() > 0;
  if (cat_views()) {
    s_view_names[0] = s_cat->category_hint ? s_cat->category_hint : "Category";
    for (uint32_t v = 0; v < cat_views(); ++v) {
      s_view_names[v + 1] = s_cat->views[v].name;
    }
  }
  gtavi_menu_page* pg = &gtavi_catalog_categories_page;
  if (s_cat) {
    pg->title = s_cat->title;
    pg->crumb = s_cat->title;
    pg->id = s_cat->page_id;
  }
}

static const char* cat_notice(const char** desc, void* user) {
  *desc = 0;
  return (s_cat && s_cat->notice) ? s_cat->notice(desc, user) : 0;
}

// A category row's chip (catalog.category_color), keyed by the category the row carries.
static uint32_t cat_category_swatch(const gtavi_menu_item* it, void* user) {
  return (s_cat && s_cat->category_color && it->data)
             ? s_cat->category_color((const gtavi_catalog_category*)it->data, user)
             : GTAVI_COLOR_UNKNOWN;
}

static int32_t cat_category_count(void* user) {
  const char* d;
  if (!s_cat) {
    return 0;
  }
  const uint32_t nshown = cat_nshown(user);
  return (int32_t)(cat_top_rows() + cat_block_head() + nshown + (cat_notice(&d, user) != 0));
}

static const gtavi_menu_item* cat_category_row(int32_t i, void* user) {
  unsigned slot;
  gtavi_menu_item* it;
  if (cat_search_on() && i == 0) {
    it = cat_scratch(&slot);
    it->kind = GTAVI_ITEM_SUBMENU;
    it->label = "Search";
    it->child = &s_search_page;
    it->data = &k_search_category;
    it->id = s_cat->page_id + GTAVI_CATALOG_ROW_SEARCH;
    it->flags = GTAVI_ITEM_NO_PIN;
    it->note = (s_query_cat == s_cat && s_query_n) ? s_query : 0;
    it->desc = gtavi_keyboard_search_help();
    return it;
  }
  i -= cat_search_on() ? 1 : 0;
  if (s_cat && i >= 0 && (uint32_t)i < s_head_shown) {  // the catalog's own head row(s)
    int32_t seen = 0;
    const gtavi_menu_item* h = 0;
    for (int bit = 0; bit < 3; ++bit) {
      if (!(s_head_mask & (1u << bit))) {
        continue;
      }
      if (seen++ == i) {
        h = bit == 0   ? (s_cat->head ? s_cat->head(user) : 0)
            : bit == 1 ? (s_cat->head_next ? s_cat->head_next(user) : 0)
                       : (s_cat->head_third ? s_cat->head_third(user) : 0);
        break;
      }
    }
    if (h) {
      return h;
    }
  }
  it = cat_scratch(&slot);
  if (s_cat && i >= 0 && (uint32_t)i < s_head_shown) {  // (the head went away mid-visit: inert)
    it->kind = GTAVI_ITEM_SECTION;
    return it;
  }
  i -= (int32_t)s_head_shown;
  if (s_cat && cat_views() && i == 0) {  // Browse By: the view (Left/Right)
    it->kind = GTAVI_ITEM_STEPPER;
    it->label = "Browse By";
    it->value = cat_vsel();
    it->options = s_view_names;
    it->option_count = (int32_t)(cat_views() + 1);
    it->on_change = cat_view_changed;
    it->flags = GTAVI_ITEM_NO_PIN;
    it->id = s_cat->page_id + GTAVI_CATALOG_ROW_BROWSE_BY;
    it->desc = "Left/Right groups the list another way. The entries stay the same.";
    return it;
  }
  i -= cat_views() ? 1 : 0;
  if (s_cat && s_recent_shown && i == 0) {  // Recent: its own id, never a real category's
    it->kind = GTAVI_ITEM_SUBMENU;
    it->label = k_recent_category.name;
    it->flags = GTAVI_ITEM_SAVED_IN(GTAVI_CATALOG_RECENT_FILE);
    it->child = &s_entries_page;
    it->data = &k_recent_category;
    it->id = s_cat->page_id + GTAVI_CATALOG_ROW_RECENT;
    cat_count_text(s_counts[slot], cat_recent_count());
    it->note = s_counts[slot];
    // Recent records picks (Cross here, a pin or the Quick Wheel), not results: an operation that
    // then failed is still listed. Kept between sessions.
    it->desc = s_recent_held
                   ? (cat_recent_has_missing()
                          ? "Your latest picks here, newest first, this session only. Some "
                            "earlier picks are no longer in this list."
                          : "Your latest picks here, newest first, this session only.")
               : cat_recent_has_missing()
                   ? "Your latest picks here, newest first, kept between sessions. Some earlier "
                     "picks are no longer in this list."
                   : "Your latest picks here, newest first, kept between sessions.";
    return it;
  }
  i -= s_recent_shown;
  const char* nd;
  const uint32_t nshown = s_cat ? cat_nshown(user) : 0;
  if (s_cat && cat_block_head()) {
    if (i == 0) {  // the block's heading
      it->kind = GTAVI_ITEM_SECTION;
      it->label = "Categories";
      return it;
    }
    --i;
  }
  if (s_cat && (uint32_t)i == nshown && cat_notice(&nd, user)) {  // the closing notice
    const char* d;
    it->kind = GTAVI_ITEM_INFO;
    it->flags = GTAVI_ITEM_SELECTABLE;  // reachable, so its description can be read
    it->label = cat_notice(&d, user);
    it->desc = d;
    it->id = s_cat->page_id + GTAVI_CATALOG_ROW_NOTICE;
    return it;
  }
  const int32_t ci = (s_cat && i >= 0 && (uint32_t)i < s_disp_n) ? (int32_t)s_disp[i] : -1;
  if (ci < 0) {
    it->kind = GTAVI_ITEM_SECTION;  // out of range: an inert row
    return it;
  }
  if ((uint32_t)ci & CAT_DISP_HEAD) {  // a group's heading
    it->kind = GTAVI_ITEM_SECTION;
    const char* g = s_cat->group_name ? s_cat->group_name((uint32_t)ci & 0xffu) : 0;
    it->label = g ? g : "Other";
    return it;
  }
  i = ci;  // the category's own index: its row id and remembered place do not move with hiding
  const gtavi_catalog_category* c = &cat_cats()[i];
  int identity = (c->flags & GTAVI_CAT_VERBATIM) != 0;
  it->kind = GTAVI_ITEM_SUBMENU;
  it->label = identity ? c->name : cat_word(s_cat, c->name, &identity);
  if (identity) {
    it->flags |= GTAVI_ITEM_VERBATIM;
  }
  if (c->flags & GTAVI_CAT_WARNING) {
    it->flags |= GTAVI_ITEM_WARNING;
  }
  it->swatch = s_cat->category_color ? cat_category_swatch : 0;
  it->child = &s_entries_page;
  it->data = c;
  it->icon = c->icon;
  it->id = s_cat->page_id + GTAVI_CATALOG_ROW_CATEGORY + (uint32_t)i +
           (cat_active_view() ? ((uint32_t)*cat_vsel() << 20) : 0u);
  cat_count_text(s_counts[slot], c->count);
  it->note = s_counts[slot];
  const char* why = s_cat->category_describe ? s_cat->category_describe(c, user) : 0;
  if (c->count == 0) {
    it->flags |= GTAVI_ITEM_UNAVAILABLE;
    it->desc = why ? why : "Nothing in this category yet.";
    it->note = why ? 0 : it->note;  // described: no entries known, not none found
  } else if (why) {
    it->desc = why;
  } else {  // "Browse 42 entries." (every row describes itself: no blank description area)
    gtavi_writer w;
    gtavi_writer_init(&w, s_descs[slot], (int)sizeof(s_descs[slot]));
    const gtavi_arg count = gtavi_arg_raw(s_counts[slot], GTAVI_RAW_NUMBER_TEXT);
    gtavi_put_fmt(&w, c->count == 1 ? "Browse {0} entry." : "Browse {0} entries.", &count, 1);
    it->desc = s_descs[slot];
  }
  return it;
}

// --- Entries. ----------------------------------------------------------------------------------

// The open category's entries, clamped to the catalog (a malformed slice never reads past the
// entries). 0 for Recent.
static GTAVI_OUTLINE uint32_t cat_slice_count(void) {
  if (!s_cat || !s_category || s_category == &k_recent_category) {
    return 0;
  }
  const uint32_t first = s_category->first;
  const uint32_t total = s_order ? s_order_n : s_cat->entry_count;
  if (first >= total) {
    return 0;
  }
  const uint32_t avail = total - first;
  return s_category->count < avail ? s_category->count : avail;
}

// The heading a fallback label files under: 'A'..'Z' (either case), else '#'.
static char cat_initial(const char* label) {
  char c = label ? label[0] : 0;
  if (c >= 'a' && c <= 'z') {
    c = (char)(c - 'a' + 'A');
  }
  return (c >= 'A' && c <= 'Z') ? c : '#';
}

// The order a category is shown in, and its headings. With every key of the category known: by
// display name. Otherwise the shipped order, and while display names are on, without headings,
// because fallback initials would file the shown names under the wrong letters.
static GTAVI_OUTLINE int cat_keys_on(void) {
  return s_cat && s_cat->sort_key && s_key_cat == s_cat && s_names == 1 &&
         s_cat->entry_count <= CAT_KEYS_MAX;
}
static int cat_key_less(uint32_t a, uint32_t b) {  // entry indices; ties keep the shipped order
  for (uint32_t i = 0; i < CAT_KEY; ++i) {
    if (s_key[a][i] != s_key[b][i]) {
      return s_key[a][i] < s_key[b][i];
    }
  }
  return a < b;
}
static int cat_ranked(void) {  // the open view keeps its own order (gtavi_catalog_view.ranked)
  const gtavi_catalog_view* v = cat_active_view();
  return v && v->ranked;
}
static void cat_build_view(void) {
  s_vsorted = 0;
  const uint32_t n = cat_slice_count();
  if (!cat_keys_on() || n == 0 || n > CAT_KEYS_MAX || cat_ranked()) {
    return;
  }
  for (uint32_t j = 0; j < n; ++j) {
    if (s_key_st[cat_eidx(j)] <= 0) {
      return;  // not all known yet: shipped order this visit
    }
  }
  for (uint32_t j = 0; j < n; ++j) {  // insertion sort, once per entry into the category
    uint32_t k = j;
    while (k > 0 && cat_key_less(cat_eidx(j), cat_eidx(s_vorder[k - 1]))) {
      s_vorder[k] = s_vorder[k - 1];
      --k;
    }
    s_vorder[k] = (uint16_t)j;
  }
  s_vsorted = 1;
}
static uint32_t cat_view(uint32_t j) {  // slice offset of the j-th entry shown
  return s_vsorted ? s_vorder[j] : j;
}

static char s_num_label[8][24];  // gtavi_catalog_label: numbered labels, rotating
static unsigned s_num_next;
const char* gtavi_catalog_label(const gtavi_catalog* c, const gtavi_catalog_entry* e) {
  if (!(e->flags & GTAVI_CATALOG_NUMBERED)) {
    return c->strings ? c->strings + e->label : "";
  }
  char* const b = s_num_label[s_num_next++ & 7u];
  gtavi_writer w;
  gtavi_writer_init(&w, b, 14);  // 12 bytes of prefix and room for the separator
  gtavi_put_tr(&w, c->number_prefix);
  if (w.len && b[w.len - 1] != ' ') {
    gtavi_put(&w, " ");
  }
  gtavi_writer_init(&w, b + w.len, (int)sizeof(s_num_label[0]) - w.len);
  gtavi_put_uint(&w, e->label, 0);
  return b;
}

static void cat_build_headings(void) {
  s_head_n = 0;
  const uint32_t n = cat_slice_count();
  if (n <= CAT_HEAD_OVER || s_cat->no_letters || cat_ranked() || (cat_keys_on() && !s_vsorted)) {
    return;
  }
  char prev = 0;
  for (uint32_t j = 0; j < n && s_head_n < CAT_HEAD_MAX; ++j) {
    const uint32_t x = cat_eidx(cat_view(j));
    const char c = s_vsorted ? cat_initial((const char*)s_key[x])
                             : cat_initial(gtavi_catalog_label(s_cat, &s_cat->entries[x]));
    if (c != prev) {
      s_head_at[s_head_n] = j;
      s_head_ch[s_head_n++] = c;
      prev = c;
    }
  }
}

// --- Search. ------------------------------------------------------------------------------------

static char cat_fold_ch(char c) {
  return (c >= 'A' && c <= 'Z') ? (char)(c - 'A' + 'a') : c;
}
// The controller keyboard has no accented keys. Fold Spanish display text in catalogs that show
// menu words and in Places.
static char cat_query_letter(const char** p) {
  const unsigned char ch = (unsigned char)*(*p)++;
  if (ch == 0xc3 && **p &&
      (s_cat->menu_words || (s_cat->label_text && s_cat->search_label_ready))) {
    const unsigned char tail = (unsigned char)**p | 0x20;
    ++*p;
    switch (tail) {
      case 0xa1:
        return 'a';
      case 0xa9:
        return 'e';
      case 0xad:
        return 'i';
      case 0xb3:
        return 'o';
      case 0xba:
      case 0xbc:
        return 'u';
      case 0xb1:
        return 'n';
    }
  }
  return cat_fold_ch((char)ch);
}
static int cat_contains(const char* text, const char* q, uint32_t qn) {
  for (; text && *text; ++text) {
    uint32_t k = 0;
    const char* p = text;
    while (k < qn && *p && cat_query_letter(&p) == cat_fold_ch(q[k])) {
      ++k;
    }
    if (k == qn) {
      return 1;
    }
  }
  return 0;
}

static int cat_query_matches(const gtavi_catalog_entry* e, void* user) {
  const char* name =
      (e->label_hash && s_cat->label_text) ? s_cat->label_text(e->label_hash, user) : 0;
  if (cat_contains(name, s_query, s_query_n)) {
    return 1;
  }
  if (name && s_cat->search_ready) {
    return 0;
  }
  const char* label = gtavi_catalog_label(s_cat, e);
  if (cat_contains(label, s_query, s_query_n)) {
    return 1;
  }
  // An entry without a game name is shown by its menu word in the menu's language.
  if (name || !s_cat->menu_words) {
    return 0;
  }
  const char* shown = gtavi_catalog_fallback_text(s_cat, label);
  return shown != label && cat_contains(shown, s_query, s_query_n);
}
static void cat_find_run(int loading) {
  gtavi_writer w;
  gtavi_writer_init(&w, s_query_show, (int)sizeof(s_query_show));
  gtavi_put(&w, s_query);
  gtavi_put(&w, "_");
  gtavi_writer_init(&w, s_query_desc, (int)sizeof(s_query_desc));
  if (!s_query_n) {
    gtavi_put_tr(&w, "Add letters to find entries by name.");
  } else if (loading || (!s_found_n && s_search_refresh)) {
    gtavi_put_tr(&w, "Loading");
  } else if (!s_found_n) {
    gtavi_put_tr(&w, "No matches below.");
  } else {
    char cnt[8];
    cat_count_text(cnt, s_found_n);
    const gtavi_arg a = gtavi_arg_raw(cnt, GTAVI_RAW_NUMBER_TEXT);
    gtavi_put_fmt(&w, s_found_n == 1 ? "{0} match below." : "{0} matches below.", &a, 1);
  }
}
static GTAVI_OUTLINE void cat_find_start(void* user) {
  s_found_n = s_search_pending = s_search_next = 0;
  s_search_refresh = 0;
  s_query_wait = s_query_n && s_cat && s_cat->search_ready && !s_cat->search_ready(user);
  // Wait for the remembered hit before putting another destination under the cursor.
  const int loading = s_query_wait || s_search_defer_id;
  if (!loading && s_query_n && s_cat) {
    for (uint32_t i = 0; i < s_cat->entry_count && s_found_n < sizeof(s_found) / sizeof(s_found[0]);
         ++i) {
      if (cat_query_matches(&s_cat->entries[i], user)) {
        s_found[s_found_n++] = (uint16_t)i;
      }
    }
    s_search_refresh = s_cat->search_label_ready && cat_keys_on();
    s_search_keep = 0;
    s_search_old = s_found_n;
  }
  cat_find_run(loading);
}

static int cat_key_resolve(uint32_t idx, void* user);

// The display cache is smaller than Places. Once sorting has visited every name,
// append late matches without moving any result already under the cursor.
static void cat_find_more(void* user, uint32_t n) {
  const uint32_t before = s_found_n;
  for (; s_search_next < n && s_found_n < sizeof(s_found) / sizeof(s_found[0]); ++s_search_next) {
    const uint32_t i = s_search_next;
    if (s_search_keep < s_search_old && s_found[s_search_keep] == i) {
      ++s_search_keep;
      continue;
    }
    // A miss during sorting is not a final answer. Retry once within the same budget.
    if (s_key_st[i] == 2 && !cat_key_resolve(i, user)) break;
    // A full-width key may end in the middle of a word or a UTF-8 character.
    if (s_key_st[i] != 1 ||
        (!s_key[i][CAT_KEY - 1] && !cat_contains((const char*)s_key[i], s_query, s_query_n)))
      continue;
    const gtavi_catalog_entry* e = &s_cat->entries[i];
    if (!s_cat->search_label_ready(e->label_hash, user)) break;
    if (cat_query_matches(e, user)) s_found[s_found_n++] = (uint16_t)i;
  }
  s_search_refresh = s_search_next < n && s_found_n < sizeof(s_found) / sizeof(s_found[0]);
  if (!s_search_refresh || before != s_found_n) cat_find_run(0);
}

static uint32_t cat_search_base(const gtavi_catalog* c) {
  return c->search_base ? c->search_base : c->page_id + 0xf8u;
}
static int cat_search_is_ctl_id(const gtavi_catalog* c, uint32_t id) {
  const uint32_t base = cat_search_base(c);
  return id >= base && id < base + CAT_SEARCH_CTL;
}
static const gtavi_catalog_entry* cat_find_entry(const gtavi_catalog* c, uint32_t id);

// Reserve the first available lookup for the remembered hit.
static void cat_search_sync_prepare(uint32_t want_id, void* user) {
  s_search_defer_id = 0;
  if (!s_cat || s_cat != s_query_cat || !s_query_n || !want_id ||
      !s_cat->label_text || s_cat->search_ready || cat_search_is_ctl_id(s_cat, want_id)) {
    return;
  }
  const gtavi_catalog_entry* e = cat_find_entry(s_cat, want_id);
  if (!e || !e->label_hash) return;
  if (!s_cat->search_label_ready) {
    (void)s_cat->label_text(e->label_hash, user);
  } else if (!s_cat->search_label_ready(e->label_hash, user) && !cat_query_matches(e, user)) {
    s_search_defer_id = want_id;
    s_search_defer_hash = e->label_hash;
  }
}
static int cat_search_sync_stale(void* user) {
  (void)user;
  return s_search_defer_id != 0;
}
static void cat_search_sync_take(void* user) {
  if (s_search_defer_id && s_cat->search_label_ready(s_search_defer_hash, user)) {
    s_search_defer_id = 0;
    cat_find_start(user);
  }
}
static int32_t cat_search_sync_miss(uint32_t want_id, int* defer, void* user) {
  (void)user;
  if (!s_cat || s_category != &k_search_category || !want_id ||
      cat_search_is_ctl_id(s_cat, want_id)) {
    return -1;
  }
  *defer = s_search_defer_id == want_id;
  return 1;  // Type: one Cross on Clear would drop the search
}
static char s_kb_status[24];  // "12 found" on the keyboard's text row
static void cat_kb_changed(void* user) {
  s_search_defer_id = 0;
  cat_find_start(user);
}
static const char* cat_kb_status(void* user) {
  (void)user;
  if (!s_query_n) {
    return 0;
  }
  if (s_query_wait || s_search_defer_id || (!s_found_n && s_search_refresh)) {
    return gtavi_tr("Loading");
  }
  gtavi_writer w;
  gtavi_writer_init(&w, s_kb_status, (int)sizeof(s_kb_status));
  if (!s_found_n) {
    gtavi_put_tr(&w, "None found");
  } else {
    char cnt[8];
    cat_count_text(cnt, s_found_n);
    const gtavi_arg a = gtavi_arg_raw(cnt, GTAVI_RAW_NUMBER_TEXT);
    gtavi_put_fmt(&w, "{0} found", &a, 1);
  }
  return s_kb_status;
}
static const gtavi_keyboard k_cat_kb = {.text = s_query,
                                        .len = &s_query_n,
                                        .cap = CAT_QUERY,
                                        .changed = cat_kb_changed,
                                        .status = cat_kb_status,
                                        .desc =
                                            "What you typed: entries whose name contains it. "
                                            "Back to see them."};
static void cat_find_del(int row, int32_t v, void* user) {
  (void)row;
  (void)v;
  gtavi_keyboard_erase(&k_cat_kb, 0, user);
}
static void cat_find_clear(int row, int32_t v, void* user) {
  (void)row;
  (void)v;
  gtavi_keyboard_erase(&k_cat_kb, 1, user);
}
static const char* cat_find_empty(void* user) {
  (void)user;
  return s_query_n ? 0 : "Nothing typed yet";
}
static const gtavi_menu_item* cat_search_row(gtavi_menu_item* it, int k) {
  const uint32_t base = cat_search_base(s_cat);
  it->id = base + (uint32_t)k;
  it->flags = GTAVI_ITEM_NO_PIN;
  switch (k) {
    case 0:
      it->kind = GTAVI_ITEM_INFO;
      it->flags |= GTAVI_ITEM_SELECTABLE;
      it->label = "Find";
      it->note = s_query_show;
      it->desc = s_query_desc;
      break;
    case 1:
      it->kind = GTAVI_ITEM_SUBMENU;
      it->label = "Type";
      it->child = &gtavi_keyboard_page;
      it->data = &k_cat_kb;
      it->desc = "Opens the keyboard: letters, numbers and marks. The list narrows as you type.";
      break;
    case 2:
      it->kind = GTAVI_ITEM_ACTION;
      it->label = "Delete Letter";
      it->on_change = cat_find_del;
      it->verb = "Delete";
      it->unavailable = cat_find_empty;
      it->desc = "Removes the last letter.";
      break;
    default:
      it->kind = GTAVI_ITEM_ACTION;
      it->label = "Clear";
      it->on_change = cat_find_clear;
      it->unavailable = cat_find_empty;
      it->desc = "Starts the search again.";
      break;
  }
  return it;
}

static void cat_sync_entries_title(void) {
  if (!s_cat || !s_category) {
    return;
  }
  const int sentinel = s_category == &k_recent_category || s_category == &k_search_category;
  int identity = !sentinel && (s_category->flags & GTAVI_CAT_VERBATIM) != 0;
  const char* cat_title =
      sentinel || identity ? s_category->name : cat_word(s_cat, s_category->name, &identity);
  s_entries_page.title = cat_title;
  s_entries_page.crumb = cat_title;
  s_entries_page.flags = identity ? GTAVI_PAGE_VERBATIM_TITLE : 0u;
}

static void cat_load_entries(void* user);
static void cat_open_entries(const gtavi_menu_item* from, void* user) {
  s_category = from ? (const gtavi_catalog_category*)from->data : 0;
  cat_load_entries(user);
}

// The shown category's rows and their bookkeeping (views, headings, the whole-category rows).
static void cat_load_entries(void* user) {
  const gtavi_catalog_view* vw = s_cat ? cat_active_view() : 0;
  const int in_view =
      vw && s_category >= vw->categories && s_category < vw->categories + vw->category_count;
  s_vsorted = 0;
  s_order = in_view ? vw->order : 0;
  s_refresh_order = 0;
  s_search_pending = s_search_next = 0;
  s_search_refresh = 0;
  s_order_n = in_view ? vw->order_count : 0;
  s_head_n = 0;
  s_view_n = 0;
  s_act = 0;
  s_extra = 0;
  s_extra_mask = 0;
  s_action_at = 0;
  s_jump = 0;
  s_jump_to = -1;
  if (s_cat && s_category) {
    s_act = (s_cat->category_action && s_category != &k_recent_category &&
             s_category != &k_search_category)
                ? 1u
                : 0u;
    cat_sync_entries_title();
    s_entries_page.id = s_cat->page_id + 1;
    s_entries_page.lr_hint = in_view                ? vw->name
                             : s_cat->category_hint ? s_cat->category_hint
                                                    : "Category";
    if (s_cat->on_category && s_category != &k_recent_category) {
      s_cat->on_category(s_category, user);  // a runtime catalog loads this category now
    }
    s_extra_mask = 0;
    if (s_act && s_cat->category_row && s_cat->category_row(s_category, user)) {
      s_extra_mask |= 1u;
    }
    if (s_act && s_cat->category_row_next && s_cat->category_row_next(s_category, user)) {
      s_extra_mask |= 2u;
    }
    s_extra = (uint32_t)((s_extra_mask & 1u) + ((s_extra_mask >> 1) & 1u));
    if (s_category == &k_search_category) {
      s_search_page.id = s_cat->page_id + 3;
      if (s_query_cat != s_cat) {
        s_query_cat = s_cat;
        s_query_n = 0;
        s_query[0] = 0;
      }
      cat_find_start(user);
    } else if (s_category == &k_recent_category) {
      cat_recent_snapshot();
    } else {
      s_key_slice = 0;
      cat_build_view();
      s_refresh_order = !s_vsorted;
      cat_build_headings();
    }
    if (s_head_n > 0) {
      s_jump = 1;
      s_jump_page.id = s_cat->page_id + 2;
      s_jump_note[0] = s_head_ch[0];
      s_jump_note[1] = '-';
      s_jump_note[2] = s_head_ch[s_head_n - 1];
      s_jump_note[3] = 0;
    }
    if (s_act && s_cat->category_actions_last && s_cat->category_actions_last(s_category, user)) {
      s_action_at = cat_slice_count() + s_head_n + s_jump;
    }
  }
}

static uint32_t cat_entry_prefix(void) {
  return (s_action_at ? 0u : s_act + s_extra) + s_jump;
}

static int32_t cat_entry_count(void* user) {
  (void)user;
  if (!s_cat || !s_category) {
    return 0;
  }
  cat_sync_entries_title();
  if (s_category == &k_recent_category) {
    return (int32_t)s_view_n;
  }
  if (s_category == &k_search_category) {
    return (int32_t)(CAT_SEARCH_CTL + s_found_n);
  }
  const uint32_t n = cat_slice_count();
  return n || s_extra ? (int32_t)(n + s_head_n + s_jump + s_act + s_extra) : 0;
}

// Non-entry rows returned by cat_row_target (>= 0 is an index into s_cat->entries).
enum {
  CAT_TARGET_HEAD = -1,
  CAT_TARGET_NONE = -2,
  CAT_TARGET_JUMP = -3,
  CAT_TARGET_ACTION = -4,
  CAT_TARGET_EXTRA0 = -5,
  CAT_TARGET_EXTRA1 = -6,
  CAT_TARGET_SEARCH_BASE = -10,
};
enum {
  CAT_ENTRY_ROW_ACTION = 0xfd,
  CAT_ENTRY_ROW_JUMP = 0xfe,
};

// Map row i of the open entries page to an entry index (>= 0) or a CAT_TARGET_* code.
// At most CAT_HEAD_MAX steps.
static int32_t cat_row_target(int32_t i, uint32_t* head, void* user) {
  if (i < 0 || i >= cat_entry_count(user)) {
    return CAT_TARGET_NONE;
  }
  if (s_category == &k_recent_category) {
    return (int32_t)s_view[i];
  }
  if (s_category == &k_search_category) {
    return i < CAT_SEARCH_CTL ? CAT_TARGET_SEARCH_BASE - i : (int32_t)s_found[i - CAT_SEARCH_CTL];
  }
  if ((uint32_t)i >= s_action_at) {
    const uint32_t action = (uint32_t)i - s_action_at;
    if (s_act && action == 0) {
      return CAT_TARGET_ACTION;
    }
    if (action >= s_act && action < s_act + s_extra) {
      const uint32_t k = action - s_act;
      return (k == 0 && (s_extra_mask & 1u)) ? CAT_TARGET_EXTRA0 : CAT_TARGET_EXTRA1;
    }
    i -= (int32_t)(s_act + s_extra);
  }
  if (s_jump) {
    if (i == 0) {
      return CAT_TARGET_JUMP;
    }
    --i;
  }
  uint32_t k = 0;
  for (; k < s_head_n; ++k) {
    const uint32_t at = s_head_at[k] + k;
    if ((uint32_t)i == at) {
      *head = k;
      return CAT_TARGET_HEAD;
    }
    if ((uint32_t)i < at) {
      break;
    }
  }
  return (int32_t)cat_eidx(cat_view((uint32_t)i - k));
}

// The counter counts entries only: the row's place among them (headings above it excluded) and
// the entries on the page. At most CAT_HEAD_MAX steps.
static int32_t cat_entry_ordinal(int32_t row, int32_t* total, void* user) {
  const int32_t n = cat_entry_count(user);
  *total = n - (int32_t)s_head_n - (int32_t)s_jump - (int32_t)s_act - (int32_t)s_extra;
  if (row < 0 || row >= n) {
    return 0;
  }
  if ((uint32_t)row >= s_action_at) {
    if ((uint32_t)row < s_action_at + s_act + s_extra) {
      return 0;  // category controls are outside the entry count
    }
    row -= (int32_t)(s_act + s_extra);
  }
  if (s_jump) {
    if (row == 0) {
      return 0;  // the Jump to Letter row: before the first entry ("0 / 214")
    }
    --row;
  }
  uint32_t k = 0;
  while (k < s_head_n && s_head_at[k] + k <= (uint32_t)row) {
    ++k;
  }
  return row + 1 - (int32_t)k;
}

// Detail card: the row carries its entry (data), so the card never depends on the row index.
static int cat_detail(const gtavi_menu_item* it, gtavi_detail* out, void* user) {
  return (s_cat && s_cat->detail && it->data)
             ? s_cat->detail((const gtavi_catalog_entry*)it->data, out, user)
             : 0;
}

static const gtavi_catalog* cat_of_pin(const gtavi_menu_item* it);

// Colour swatch: keyed by the entry the row carries.
static uint32_t cat_swatch(const gtavi_menu_item* it, void* user) {
  const gtavi_catalog_entry* e = (const gtavi_catalog_entry*)it->data;
  const gtavi_catalog* c = it->min ? cat_of_pin(it) : s_cat;
  return (c && c->color && e) ? c->color(e, user) : GTAVI_COLOR_UNKNOWN;
}

// Operation state and cancel: like the card, keyed by the entry the row carries, never the row.
static void cat_op(const gtavi_menu_item* it, gtavi_op_state* out, void* user) {
  if (s_cat && s_cat->op && it->data) {
    s_cat->op((const gtavi_catalog_entry*)it->data, out, user);
  }
}
static void cat_cancel(const gtavi_menu_item* it, void* user) {
  if (s_cat && s_cat->cancel && it->data) {
    s_cat->cancel((const gtavi_catalog_entry*)it->data, user);
  }
}

// The category's action row ("Restore As Found"): it acts on the category shown.
static void cat_action_fire(int row, int32_t value, void* user) {
  (void)row;
  (void)value;
  if (s_cat && s_cat->category_activate && s_category && s_category != &k_recent_category) {
    s_cat->category_activate(s_category, user);
  }
}
static void cat_action_op(const gtavi_menu_item* it, gtavi_op_state* out, void* user) {
  (void)it;
  if (s_cat && s_cat->category_op && s_category) {
    s_cat->category_op(s_category, out, user);
  }
}
static const char* cat_action_reason(const gtavi_menu_item* it, void* user) {
  (void)it;
  return (s_cat && s_cat->category_unavailable && s_category)
             ? s_cat->category_unavailable(s_category, user)
             : 0;
}

// Cross on an entry: the row maps to the entry it shows (through headings and Recent), which is
// activated as the catalog's own entry and becomes the most recent.
static void cat_activate(int row, int32_t value, void* user) {
  (void)value;
  uint32_t head;
  const int32_t idx = cat_row_target(row, &head, user);
  if (!s_cat || idx < 0) {
    return;
  }
  cat_run(s_cat, (uint32_t)idx, user);
}

// An entry's Cross hint: the catalog's per-entry verb when it names one, else its verb.
static const char* cat_verb(const gtavi_catalog* c, const gtavi_catalog_entry* e, void* user) {
  const char* v = c->entry_verb ? c->entry_verb(e, user) : 0;
  return v ? v : c->verb;
}

static const gtavi_menu_item* cat_entry_row(int32_t i, void* user) {
  unsigned slot;
  gtavi_menu_item* it = cat_scratch(&slot);
  uint32_t head = 0;
  const int32_t idx = cat_row_target(i, &head, user);
  if (idx <= CAT_TARGET_SEARCH_BASE && idx > CAT_TARGET_SEARCH_BASE - CAT_SEARCH_CTL) {
    return cat_search_row(it, CAT_TARGET_SEARCH_BASE - idx);
  }
  if (idx == CAT_TARGET_ACTION) {
    it->kind = GTAVI_ITEM_ACTION;
    it->label = s_cat->category_action;
    it->verb = s_cat->category_action_verb;
    it->desc = s_cat->category_action_desc;
    it->id = s_cat->page_id + CAT_ENTRY_ROW_ACTION;
    it->flags = GTAVI_ITEM_NO_PIN;
    it->on_change = cat_action_fire;
    it->op = s_cat->category_op ? cat_action_op : 0;
    it->reason = s_cat->category_unavailable ? cat_action_reason : 0;
    it->confirm = s_cat->category_confirm;
    return it;
  }
  if (idx == CAT_TARGET_EXTRA0 || idx == CAT_TARGET_EXTRA1) {
    const gtavi_menu_item* x = idx == CAT_TARGET_EXTRA0
                                   ? s_cat->category_row(s_category, user)
                                   : s_cat->category_row_next(s_category, user);
    if (x) {
      return x;
    }
    it->kind = GTAVI_ITEM_SECTION;  // gone since the page opened: an inert row
    it->label = "";
    return it;
  }
  if (idx == CAT_TARGET_JUMP) {
    it->kind = GTAVI_ITEM_SUBMENU;
    it->label = "Jump to Letter";
    it->child = &s_jump_page;
    it->note = s_jump_note;
    it->id = s_cat->page_id + CAT_ENTRY_ROW_JUMP;
    it->flags = GTAVI_ITEM_NO_PIN;
    it->desc = "Go straight to the entries under one letter.";
    return it;
  }
  if (idx < 0) {
    it->kind = GTAVI_ITEM_SECTION;  // a letter heading, or out of range: an inert row
    if (idx == CAT_TARGET_HEAD) {
      s_heads[slot][0] = s_head_ch[head];
      s_heads[slot][1] = 0;
      it->label = s_heads[slot];
      it->flags = GTAVI_ITEM_VERBATIM;
    }
    return it;
  }
  const gtavi_catalog_entry* e = &s_cat->entries[idx];
  it->kind = GTAVI_ITEM_ACTION;
  const char* resolved =
      (e->label_hash && s_cat->label_text) ? s_cat->label_text(e->label_hash, user) : 0;
  int identity = 0;
  it->label = resolved ? resolved : cat_word(s_cat, gtavi_catalog_label(s_cat, e), &identity);
  it->flags = (resolved || identity || !s_cat->menu_words) ? GTAVI_ITEM_VERBATIM : 0u;
  it->note = s_cat->meta ? s_cat->meta(e, user) : 0;
  if (s_cat->marked && s_cat->marked(e, user)) {
    it->note = s_cat->marked_note ? s_cat->marked_note : "Installed";  // the part fitted now
  }
  if (s_cat->no_pin) {
    it->flags |= GTAVI_ITEM_NO_PIN;
  }
  it->desc = s_cat->describe ? s_cat->describe(e, user) : 0;
  it->id = e->id;
  it->verb = cat_verb(s_cat, e, user);
  it->on_change = cat_activate;
  it->data = e;
  it->detail = s_cat->detail ? cat_detail : 0;
  it->op = s_cat->op ? cat_op : 0;
  it->confirm = s_cat->confirm ? s_cat->confirm(e, user) : 0;
  it->swatch = s_cat->color ? cat_swatch : 0;
  it->cancel = (s_cat->op && s_cat->cancel) ? cat_cancel : 0;
  // Availability is live: the static flag, then the catalog's reason, each time the row is built.
  const char* reason = s_cat->unavailable ? s_cat->unavailable(e, user) : 0;
  if ((e->flags & GTAVI_CATALOG_UNAVAILABLE) || reason) {
    it->flags |= GTAVI_ITEM_UNAVAILABLE;
    if (reason) {
      it->desc = reason;  // shown as "UNAVAILABLE  reason"
    }
  }
  return it;
}

// --- Jump to Letter. ---------------------------------------------------------------------------

static void cat_jump_pick(int row, int32_t value, void* user) {
  (void)value;
  (void)user;
  if (row >= 0 && (uint32_t)row < s_head_n) {
    // Heading k sits at row head_at[k] + k after the Jump row; its first entry is the row below.
    s_jump_to = (int32_t)(s_head_at[row] + (uint32_t)row + cat_entry_prefix() + 1u);
  }
}

static int32_t cat_entries_return(void* user) {
  (void)user;
  const int32_t r = s_jump_to;
  s_jump_to = -1;  // only the return right after a pick moves the selection (Circle keeps it)
  return r;
}

// Which entry a category opens on, as an index into entries: catalog.focus when set, else the first
// marked one (the colour the car has now, the part fitted, the weather or effect held). -1 when
// there is none or it is out of range: the category then opens on its first entry, below the Jump
// row (row 1 is the first heading, and the selection moves on to the entry under it).
static int32_t cat_focus(void* user) {
  if (!s_cat) {
    return -1;
  }
  int32_t idx = s_cat->focus ? s_cat->focus(user) : -1;
  for (uint32_t k = 0; !s_cat->focus && s_cat->marked && k < s_cat->entry_count; ++k) {
    if (s_cat->marked(&s_cat->entries[k], user)) {
      idx = (int32_t)k;
      break;
    }
  }
  return (idx >= 0 && (uint32_t)idx < s_cat->entry_count) ? idx : -1;
}

// First visit of the categories page: the focus category, else the focus entry's category, else
// Search, else Recent, else the first category.
static int32_t cat_categories_first(void* user) {
  const int32_t idx = cat_focus(user);
  const gtavi_catalog_view* vw = cat_active_view();
  cat_disp_build(user);
  const int32_t fc = (s_cat && s_cat->focus_category && !vw) ? s_cat->focus_category(user) : -1;
  for (uint32_t d = 0; fc >= 0 && d < s_disp_n; ++d) {
    if (!(s_disp[d] & CAT_DISP_HEAD) && s_disp[d] == (uint32_t)fc) {
      return (int32_t)(cat_top_rows() + cat_block_head() + d);
    }
  }
  for (uint32_t d = 0; idx >= 0 && d < s_disp_n; ++d) {
    if (s_disp[d] & CAT_DISP_HEAD) {
      continue;
    }
    const gtavi_catalog_category* k = &cat_cats()[s_disp[d]];
    for (uint32_t j = 0; j < k->count; ++j) {
      const uint32_t at = k->first + j;
      if ((vw ? (at < vw->order_count ? vw->order[at] : 0xffffffffu) : at) == (uint32_t)idx) {
        return (int32_t)(cat_top_rows() + cat_block_head() + d);
      }
    }
  }
  if (cat_search_on()) {
    return 0;  // Search
  }
  if (s_recent_shown) {
    return (int32_t)(cat_top_rows() - 1u);  // Recent
  }
  // The first category, past the Categories heading or a group's.
  return (int32_t)(cat_top_rows() +
                   (s_disp_n && (cat_block_head() || (s_disp[0] & CAT_DISP_HEAD))));
}

// First visit of an entries page: the focus entry's row when it is in this category, else the
// first entry (past the action row and Jump to Letter).
static int32_t cat_entries_first(void* user) {
  if (s_category == &k_search_category) {
    return 1;  // Add Letter
  }
  const int32_t idx = cat_focus(user);
  int inside = 0;
  for (uint32_t j = 0; idx >= 0 && s_category && s_category != &k_recent_category &&
                       j < cat_slice_count() && !inside;
       ++j) {
    inside = cat_eidx(j) == (uint32_t)idx;
  }
  if (inside) {
    const int32_t n = cat_entry_count(user);
    for (int32_t i = 0; i < n; ++i) {
      uint32_t head = 0;
      if (cat_row_target(i, &head, user) == idx) {
        return i;
      }
    }
  }
  return (int32_t)cat_entry_prefix();
}

static int32_t cat_jump_count(void* user) {
  (void)user;
  return (s_cat && s_jump) ? (int32_t)s_head_n : 0;
}

static const gtavi_menu_item* cat_jump_row(int32_t i, void* user) {
  (void)user;
  unsigned slot;
  gtavi_menu_item* it = cat_scratch(&slot);
  if (!s_cat || i < 0 || (uint32_t)i >= s_head_n) {
    it->kind = GTAVI_ITEM_SECTION;  // out of range: an inert row
    return it;
  }
  const uint32_t end = (uint32_t)i + 1u < s_head_n ? s_head_at[i + 1] : cat_slice_count();
  s_heads[slot][0] = s_head_ch[i];
  s_heads[slot][1] = 0;
  it->kind = GTAVI_ITEM_ACTION;
  it->label = s_heads[slot];
  cat_count_text(s_counts[slot], end - s_head_at[i]);
  it->note = s_counts[slot];
  it->id = s_cat->page_id + 0x40u + (uint32_t)i;
  it->verb = "Jump";
  it->flags = GTAVI_ITEM_RETURN | GTAVI_ITEM_NO_PIN | GTAVI_ITEM_VERBATIM;
  it->on_change = cat_jump_pick;
  return it;
}

// --- Entries outside the browser (favourites). ---------------------------------------------------

// Weak: a menu without catalogs (test menus) links and simply finds none.
extern const gtavi_catalog* const gtavi_catalog_registry[] __attribute__((weak));
extern const uint32_t gtavi_catalog_registry_count __attribute__((weak));

// --- Browse By persistence. ---------------------------------------------------------------------

static uint32_t cat_registry_n(void) {
  if (!gtavi_catalog_registry || !&gtavi_catalog_registry_count) {
    return 0;
  }
  return gtavi_catalog_registry_count < GTAVI_CATALOG_VIEW_SETTINGS ? gtavi_catalog_registry_count
                                                                    : GTAVI_CATALOG_VIEW_SETTINGS;
}
static uint32_t cat_view_max(const gtavi_catalog* c) {
  return (c && c->views)
             ? (c->view_count < GTAVI_CATALOG_VIEWS_MAX ? c->view_count : GTAVI_CATALOG_VIEWS_MAX)
             : 0;
}
uint32_t gtavi_catalog_views_generation(void) {
  return s_view_gen;
}
void gtavi_catalog_views_reset(void) {
  for (unsigned k = 0; k < CAT_VSEL_SLOTS; ++k) {
    s_vsel[k].sel = 0;
  }
  s_view_gen++;
}
int gtavi_catalog_views_export(uint32_t* ids, int32_t* values, int max) {
  int n = 0;
  for (uint32_t r = 0; r < cat_registry_n(); ++r) {
    const gtavi_catalog* c = gtavi_catalog_registry[r];
    for (unsigned k = 0; c && cat_view_max(c) && k < CAT_VSEL_SLOTS; ++k) {
      if (s_vsel[k].cat == c && s_vsel[k].sel > 0 && (uint32_t)s_vsel[k].sel <= cat_view_max(c)) {
        if (n >= max) {
          return -1;
        }
        ids[n] = GTAVI_CATALOG_VIEW_SETTING_FIRST + r;
        values[n++] = s_vsel[k].sel;
      }
    }
  }
  return n;
}
int gtavi_catalog_views_restore(const uint32_t* ids, const int32_t* values, int n) {
  int taken = 0;
  for (int i = 0; ids && values && i < n; ++i) {
    const uint32_t r = ids[i] - GTAVI_CATALOG_VIEW_SETTING_FIRST;
    if (ids[i] < GTAVI_CATALOG_VIEW_SETTING_FIRST || r >= cat_registry_n()) {
      continue;
    }
    const gtavi_catalog* c = gtavi_catalog_registry[r];
    if (!c || values[i] < 0 || (uint32_t)values[i] > cat_view_max(c)) {
      continue;  // a catalog without that view in this build: its own categories
    }
    const gtavi_catalog* const keep = s_cat;
    s_cat = c;
    *cat_vsel() = values[i];  // silent: the generation does not move
    s_cat = keep;
    ++taken;
  }
  return taken;
}

int gtavi_catalog_views_settings_export(gtavi_setting* out, int cap) {
  uint32_t ids[GTAVI_CATALOG_VIEW_SETTINGS];
  int32_t values[GTAVI_CATALOG_VIEW_SETTINGS];
  const int n = gtavi_catalog_views_export(ids, values, GTAVI_CATALOG_VIEW_SETTINGS);
  if (n < 0 || n > cap || !out) {
    return -1;
  }
  for (int i = 0; i < n; ++i) {
    out[i].id = ids[i];
    out[i].value = values[i];
  }
  return n;
}
int gtavi_catalog_views_settings_restore(const gtavi_setting* in, int n) {
  uint32_t ids[GTAVI_CATALOG_VIEW_SETTINGS];
  int32_t values[GTAVI_CATALOG_VIEW_SETTINGS];
  int k = 0;
  for (int i = 0; in && i < n && k < (int)GTAVI_CATALOG_VIEW_SETTINGS; ++i) {
    ids[k] = in[i].id;
    values[k++] = in[i].value;
  }
  return gtavi_catalog_views_restore(ids, values, k);
}

const gtavi_catalog* gtavi_catalog_by_id(uint32_t page_id) {
  if (!gtavi_catalog_registry || !&gtavi_catalog_registry_count || !page_id) {
    return 0;
  }
  for (uint32_t i = 0; i < gtavi_catalog_registry_count; ++i) {
    if (gtavi_catalog_registry[i] && gtavi_catalog_registry[i]->page_id == page_id) {
      if (gtavi_catalog_registry[i]->prepare) {
        gtavi_catalog_registry[i]->prepare();  // a run-time table exists before an id is looked up
      }
      return gtavi_catalog_registry[i];
    }
  }
  return 0;
}

// The catalog a pinned entry's row was built from: catalogs can share one table of entries (the
// paint palettes), so the entry's address does not say. The row keeps its page id in `min`, which
// an action without a value does not use.
static const gtavi_catalog* cat_of_pin(const gtavi_menu_item* it) {
  return gtavi_catalog_by_id((uint32_t)it->min);
}

// The entry with this id (a linear scan of one catalog, at most a few hundred entries; only rows
// that are built need it).
static const gtavi_catalog_entry* cat_find_entry(const gtavi_catalog* c, uint32_t id) {
  for (uint32_t i = 0; c && id && i < c->entry_count; ++i) {
    if (c->entries[i].id == id) {
      return &c->entries[i];
    }
  }
  return 0;
}

int gtavi_catalog_entry_key(const gtavi_menu_item* it, uint32_t* catalog_id, uint32_t* entry_id) {
  if (!it || it->on_change != cat_activate || !it->data || !s_cat || s_cat->no_pin) {
    return 0;
  }
  const gtavi_catalog_entry* e = (const gtavi_catalog_entry*)it->data;
  if (e < s_cat->entries || e >= s_cat->entries + s_cat->entry_count) {
    return 0;
  }
  *catalog_id = s_cat->page_id;
  *entry_id = e->id;
  return 1;
}

static const char* cat_item_reason(const gtavi_menu_item* it, void* user) {
  const gtavi_catalog_entry* e = (const gtavi_catalog_entry*)it->data;
  const gtavi_catalog* c = cat_of_pin(it);
  if (!c) {
    return "This entry is not in this build";
  }
  const char* r = c->unavailable ? c->unavailable(e, user) : 0;
  return r ? r : ((e->flags & GTAVI_CATALOG_UNAVAILABLE) ? "" : 0);
}
static int cat_item_detail(const gtavi_menu_item* it, gtavi_detail* out, void* user) {
  const gtavi_catalog_entry* e = (const gtavi_catalog_entry*)it->data;
  const gtavi_catalog* c = cat_of_pin(it);
  return (c && c->detail) ? c->detail(e, out, user) : 0;
}
static void cat_item_op(const gtavi_menu_item* it, gtavi_op_state* out, void* user) {
  const gtavi_catalog_entry* e = (const gtavi_catalog_entry*)it->data;
  const gtavi_catalog* c = cat_of_pin(it);
  if (c && c->op) {
    c->op(e, out, user);
  }
}
static void cat_item_cancel(const gtavi_menu_item* it, void* user) {
  const gtavi_catalog_entry* e = (const gtavi_catalog_entry*)it->data;
  const gtavi_catalog* c = cat_of_pin(it);
  if (c && c->op && c->cancel) {
    c->cancel(e, user);
  }
}

int gtavi_catalog_entry_item(gtavi_menu_item* out, uint32_t catalog_id, uint32_t entry_id,
                             uint32_t id, void (*on_change)(int, int32_t, void*), void* user) {
  const gtavi_catalog* c = gtavi_catalog_by_id(catalog_id);
  const gtavi_catalog_entry* e = cat_find_entry(c, entry_id);
  if (!e) {
    return 0;
  }
  volatile uint8_t* b = (volatile uint8_t*)out;  // no memset in the freestanding blob
  for (unsigned i = 0; i < sizeof(*out); ++i) {
    b[i] = 0;
  }
  const char* resolved = (e->label_hash && c->label_text) ? c->label_text(e->label_hash, user) : 0;
  int identity = 0;
  out->kind = GTAVI_ITEM_ACTION;
  out->label = resolved ? resolved : cat_word(c, gtavi_catalog_label(c, e), &identity);
  out->flags = (resolved || identity || !c->menu_words) ? GTAVI_ITEM_VERBATIM : 0u;
  out->flags |= c->pin_flags;
  out->note = c->meta ? c->meta(e, user) : 0;
  out->desc = c->describe ? c->describe(e, user) : 0;
  out->id = id;
  out->verb = cat_verb(c, e, user);
  out->on_change = on_change;
  out->min = (int32_t)c->page_id;  // cat_of_pin
  out->data = e;
  out->detail = c->detail ? cat_item_detail : 0;
  out->op = c->op ? cat_item_op : 0;
  out->cancel = (c->op && c->cancel) ? cat_item_cancel : 0;
  out->reason = cat_item_reason;
  out->confirm = c->confirm ? c->confirm(e, user) : 0;
  out->swatch = c->color ? cat_swatch : 0;
  return 1;
}

static int cat_entry_busy(const gtavi_catalog* c, const gtavi_catalog_entry* e, void* user) {
  gtavi_op_state o = {GTAVI_STATUS_NONE, -1, 0, 0, 0, 0};
  if (c->op) {
    c->op(e, &o, user);
  }
  return gtavi_op_busy(o.status);
}

int gtavi_catalog_activate(uint32_t catalog_id, uint32_t entry_id, void* user) {
  const gtavi_catalog* c = gtavi_catalog_by_id(catalog_id);
  const gtavi_catalog_entry* e = cat_find_entry(c, entry_id);
  if (!e || (e->flags & GTAVI_CATALOG_UNAVAILABLE) || (c->unavailable && c->unavailable(e, user))) {
    return 0;
  }
  if (cat_entry_busy(c, e, user)) {
    return 0;  // in flight: never requested twice
  }
  cat_run(c, (uint32_t)(e - c->entries), user);
  return 1;
}

void gtavi_catalog_recent_used(const gtavi_catalog* c, uint32_t entry_id) {
  const gtavi_catalog_entry* e = cat_find_entry(c, entry_id);
  if (e) {
    cat_recent_note(c, (uint32_t)(e - c->entries));
  }
}

// --- Display-name sort keys.
// -----------------------------------------------------------------------

static GTAVI_OUTLINE void cat_fold(uint8_t* key, const char* text) {
  uint32_t i = 0;
  for (; text && text[i] && i < CAT_KEY; ++i) {
    const char c = text[i];
    key[i] = (uint8_t)(c >= 'A' && c <= 'Z' ? c - 'A' + 'a' : c);
  }
  for (; i < CAT_KEY; ++i) {
    key[i] = 0;
  }
}

// The first successful lookup can come from a different page, or outside
// the browser. A known sort key does not mean Search has seen the full name.
void gtavi_catalog_name_resolved(uint32_t hash, const char* name) {
  if (!s_key_cat || s_names != 1 || s_key_cat->entry_count > CAT_KEYS_MAX || !hash || !name ||
      !*name) {
    return;
  }
  for (uint32_t i = 0; i < s_key_cat->entry_count; ++i) {
    if (s_key_st[i] > 0 && s_key_cat->entries[i].label_hash == hash) {
      cat_fold(s_key[i], name);
      s_key_st[i] = 1;
      // Another page may supply a name after Search passed this entry.
      // Publish it on the next tick, never halfway through building a scene.
      if (s_cat == s_key_cat && s_category == &k_search_category && s_query_cat == s_cat &&
          s_query_n && i < s_search_next && s_cat->search_label_ready &&
          cat_contains(name, s_query, s_query_n)) {
        const uint32_t end = s_found_n + s_search_pending;
        for (uint32_t j = 0; j < end; ++j) {
          if (s_found[j] == i) return;
        }
        if (end < sizeof(s_found) / sizeof(s_found[0])) {
          s_found[end] = (uint16_t)i;
          ++s_search_pending;
        }
      }
    }
  }
}

static void cat_keys_reset(int reopen) {
  for (uint32_t i = 0; i < CAT_KEYS_MAX; ++i) {
    s_key_st[i] = reopen && s_key_st[i] ? -1 : 0;
  }
  s_key_cursor = 0;
  s_key_slice = 0;
}

// Entering a catalog: its keys (kept while the same catalog is browsed again), and whether names
// are on at all.
static void cat_keys_bind(void* user) {
  if (!s_cat || !s_cat->sort_key || s_cat->entry_count > CAT_KEYS_MAX) {
    return;
  }
  if (s_key_cat != s_cat) {
    s_key_cat = s_cat;
    cat_keys_reset(0);
    s_names = -1;
  }
  if (s_names < 0) {
    uint8_t probe[CAT_KEY];
    s_names = s_cat->sort_key(0, probe, user) < 0 ? 0 : 1;
  }
}

// One key: 1 stored, 0 not now (budget), -1 names off.
static int cat_key_resolve(uint32_t idx, void* user) {
  const gtavi_catalog* c = s_key_cat;
  const gtavi_catalog_entry* e = &c->entries[idx];
  uint8_t key[CAT_KEY];
  const int r = e->label_hash ? c->sort_key(e->label_hash, key, user) : 2;
  if (r < 0) {
    s_names = 0;
    return -1;
  }
  // The first pass sorts with the fallback. Only Search revisits a known miss
  // and must wait until the display cache has spent its pending retry.
  if (r == 0 || (r == GTAVI_CATALOG_SORT_RETRY && s_key_st[idx] == 2)) {
    return 0;
  }
  if (r != 1) {
    cat_fold(key, gtavi_catalog_label(c, e));  // a miss shows (and sorts by) the fallback label
  }
  for (uint32_t i = 0; i < CAT_KEY; ++i) {
    s_key[idx][i] = key[i];
  }
  s_key_st[idx] = r == 1 ? 1 : 2;
  return 1;
}

void gtavi_catalog_tick(void* user, const struct gtavi_menu_state* opened) {
  if (s_cat && s_category == &k_search_category && s_query_cat == s_cat &&
      (s_query_wait || (opened && s_cat->search_ready))) {
    cat_find_start(user);
  }
  if (s_cat && s_cat->tick) {
    s_cat->tick(user);
    cat_sync_entries_title();
  }
  // A language change can leave any number of names unchanged. Start from fresh
  // keys on reopen, without spending lookups on a catalog the player left.
  if (opened && s_key_cat) {
    cat_keys_reset(1);
    s_refresh_order = 1;
    if (!gtavi_catalog_in_use(s_key_cat, opened)) {
      s_names = -1;  // resume only when this catalog is bound again
      s_search_refresh = 0;
      return;
    }
  }
  if (!cat_keys_on()) {
    return;
  }
  if (s_search_pending) {
    s_found_n += s_search_pending;
    s_search_pending = 0;
    cat_find_run(0);
  }
  const uint32_t n = s_key_cat->entry_count;
  const uint32_t count = cat_slice_count();
  for (;;) {
    uint32_t idx = n;
    while (s_key_slice < count) {
      const uint32_t entry = cat_eidx(s_key_slice);
      if (s_key_st[entry] <= 0) {
        // A cold visit stays in shipped order. Only restore a list whose keys
        // were known in this catalog, even if reopening stopped at its parent.
        if (!s_key_st[entry]) {
          s_refresh_order = 0;
        }
        idx = entry;
        break;
      }
      ++s_key_slice;
    }
    if (idx == n) {
      if (s_refresh_order && count && count <= CAT_HEAD_OVER && !s_order) {
        s_refresh_order = 0;
        cat_build_view();
        ++s_entries_page.order_rev;
      }
      while (s_key_cursor < n && s_key_st[s_key_cursor] > 0) {
        ++s_key_cursor;
      }
      if (s_key_cursor >= n) {
        if (s_search_refresh) cat_find_more(user, n);
        return;  // every key known
      }
      idx = s_key_cursor;
    }
    if (cat_key_resolve(idx, user) <= 0) {
      if (!s_names && s_search_refresh) cat_find_more(user, 0);
      return;
    }
  }
}

int gtavi_catalog_listing(const struct gtavi_menu_state* st, const gtavi_catalog_category* cats,
                          uint32_t n) {
  if (!st || !st->open || st->depth < 1 || st->depth > GTAVI_MENU_MAX_DEPTH || !cats ||
      !s_category || s_category < cats || s_category >= cats + n) {
    return 0;
  }
  const gtavi_menu_page* pg = st->stack[st->depth - 1].page;
  return pg == &s_entries_page || pg == &s_jump_page;
}

int gtavi_catalog_reload_category(const gtavi_catalog* c, struct gtavi_menu_state* st, void* user) {
  if (!c || c != s_cat || !st || !st->open || st->depth < 1 || st->depth > GTAVI_MENU_MAX_DEPTH ||
      !s_category || s_category == &k_recent_category || s_category == &k_search_category ||
      st->stack[st->depth - 1].page != &s_entries_page) {
    return 0;
  }
  cat_load_entries(user);
  ++s_entries_page.order_rev;  // the core follows the selected row's id, or drops a press for it
  return 1;
}

int gtavi_catalog_in_use(const gtavi_catalog* c, const struct gtavi_menu_state* st) {
  if (!c || !st || !st->open || s_cat != c) {
    return 0;
  }
  for (int32_t d = 0; d < st->depth && d < GTAVI_MENU_MAX_DEPTH; ++d) {
    const gtavi_menu_page* pg = st->stack[d].page;
    if (pg == &gtavi_catalog_categories_page || pg == &s_entries_page || pg == &s_jump_page) {
      return 1;
    }
  }
  return 0;
}

int gtavi_catalog_tables_in_use(const gtavi_catalog* c, const struct gtavi_menu_state* st) {
  if (!c || !gtavi_catalog_in_use(s_cat, st)) {
    return 0;
  }
  return c == s_cat || (c->entries && c->entries == s_cat->entries) ||
         (c->categories && c->categories == s_cat->categories);
}
