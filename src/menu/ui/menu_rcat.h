// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) RaringM
#pragma once

#include "menu_catalog.h"

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

// Runtime catalog: a catalog whose categories and entries are filled while the game runs (the parts
// that fit the vehicle the player is in, its liveries or wheels) instead of coming from a shipped
// table. The browser, headings, cards, operations, questions and the row per category ("Restore
// Stock") work as for any catalog; this file only owns the tables.
//
// The worker fills it with begin / category / entry ... / end when its source changes (another
// vehicle, a part installed). The tables never change under the browser: begin returns 0 while the
// menu shows the catalog, and the worker tries again later. Entries go into the last category
// added, so each category's entries stay together. Entry ids are the caller's (for example slot <<
// 16 | part) and mean something for this source only, so the catalog should set no_pin. A label is
// label_hash through the catalog's label_text (the game's name), else the fallback text copied here
// ("Part 12").

#define GTAVI_RCAT_ENTRIES 2048    // a slot's parts: the worker's GTAVI_VPARTS_MAX_PARTS
#define GTAVI_RCAT_CATEGORIES 320  // a vehicle's slots: the worker's GTAVI_VPARTS_MAX_SLOTS
#define GTAVI_RCAT_NAME 32
#define GTAVI_RCAT_STRINGS 1024  // fallback labels that are not numbered (gtavi_rcat_numbered)

typedef struct gtavi_rcat {
  gtavi_catalog* cat;  // the catalog it fills (its categories / entries / strings point here)
  gtavi_catalog_category cats[GTAVI_RCAT_CATEGORIES];
  gtavi_catalog_entry entries[GTAVI_RCAT_ENTRIES];
  char names[GTAVI_RCAT_CATEGORIES][GTAVI_RCAT_NAME];
  char strings[GTAVI_RCAT_STRINGS];
  uint32_t ncat, n, nstr;
  int32_t building;     // between begin and end
  int32_t ready;        // a table (possibly empty) was published
  uint32_t generation;  // bumps at every publish
  uint32_t dropped;     // entries or categories refused for capacity since begin
  int32_t lazy;         // the categories were published alone (slots); entries fill per category
  int32_t filled;       // the category the entries belong to (lazy), -1 = none
  uint32_t shown_count[GTAVI_RCAT_CATEGORIES];  // lazy: the count each category's row shows
} gtavi_rcat;

// Bind `rc` to `cat` (empty, not ready).
void gtavi_rcat_init(gtavi_rcat* rc, gtavi_catalog* cat);
// Starts a new table: 1, or 0 while the menu shows the catalog (call again on a later tick). A NULL
// state skips that check. Use NULL only from the catalog's on_open / on_category hooks (rows not
// built yet), or to replace a placeholder whose only row holds no selection worth keeping.
int gtavi_rcat_begin(gtavi_rcat* rc, const struct gtavi_menu_state* st);
// Add a category (name copied, truncated to fit): its index, or -1 when full.
int gtavi_rcat_category(gtavi_rcat* rc, const char* name);
// Add an entry to the last category: 1, or 0 when full (or no category yet).
// Add an entry whose fallback label is the catalog's number_prefix and `number` ("Part 12"),
// rendered on demand (no string stored): 1, or 0 when full.
int gtavi_rcat_numbered(gtavi_rcat* rc, uint32_t id, uint32_t label_hash, uint32_t number,
                        uint16_t flags);
int gtavi_rcat_entry(gtavi_rcat* rc, uint32_t id, uint32_t label_hash, const char* fallback,
                     uint16_t flags);
// Rename a published category in place (a game name resolved after publishing): 1, or 0 when out
// of range or while building. Only its label changes; rows, ids and counts stay, so this is
// allowed while the browser shows the catalog.
int gtavi_rcat_rename(gtavi_rcat* rc, int c, const char* name);
// Publish the table built since begin.
void gtavi_rcat_end(gtavi_rcat* rc);
// --- One category at a time (a vehicle's parts: more than the table holds in all) ---
// First publish the categories alone, each with the count to show on its row: slots_begin (refused
// while shown, like begin), slot(name, count) ..., slots_end. Then load the entries of the category
// being entered, from the catalog's on_category hook, when its rows are not built yet:
// fill_begin(c), entry(...) ..., fill_end. Only the category filled last has entries. The others
// keep their count for display and have no entries until entered.
int gtavi_rcat_slots_begin(gtavi_rcat* rc, const struct gtavi_menu_state* st);
int gtavi_rcat_slot(gtavi_rcat* rc, const char* name, uint32_t count);
void gtavi_rcat_slots_end(gtavi_rcat* rc);
void gtavi_rcat_fill_begin(gtavi_rcat* rc, const gtavi_catalog_category* c);
void gtavi_rcat_fill_end(gtavi_rcat* rc);
// The filled category goes back to its shown count with no entries (its page is no longer shown;
// not between fill_begin and fill_end).
void gtavi_rcat_fill_clear(gtavi_rcat* rc);

// Publish a table of one empty category named `note` ("Get in a vehicle"), when allowed: 1 / 0.
int gtavi_rcat_placeholder(gtavi_rcat* rc, const struct gtavi_menu_state* st, const char* note);

#ifdef __cplusplus
}
#endif
