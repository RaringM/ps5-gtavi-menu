// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) RaringM
#pragma once

#include "menu/core/menu_setting.h"  // gtavi_setting
#include "menu_detail.h"
#include "menu_item.h"

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

// The catalog browser: the pages for a large collection (vehicles, character models, weapons, saved
// places). A catalog is categories plus entries sorted by category then label, usually a generated
// table. The first page lists the categories, the second one category's entries; Cross on an entry
// calls the catalog's `activate`.
//
// Both are provider pages (menu_item.h). They build rows on demand. One catalog is browsed at a time.
//
// - Recent normally records activation, even from a pin or the Quick Wheel. Paint defers it until
//   the worker accepts the change. A saved id absent from the table stays hidden.
// - Jump to Letter and headings appear above CAT_HEAD_OVER entries in alphabetical categories
//   unless no_letters is set. Ranked views and lists waiting for a sort omit them.

#define GTAVI_CATALOG_UNAVAILABLE 1u  // entry flag: statically unavailable
// Entry flag: `label` is a number, shown after the catalog's number_prefix ("Part 12").
#define GTAVI_CATALOG_NUMBERED 2u

#define GTAVI_CAT_VERBATIM 1u  // category name is runtime/baked game text or already translated
// category_describe gives a warning, which shows even with optional help hidden.
#define GTAVI_CAT_WARNING 2u

typedef struct {
  const char* name;  // "Sports"
  uint16_t icon;     // GTAVI_ICON_* or 0
  uint16_t flags;    // GTAVI_CAT_*
  uint32_t first;    // index of the category's first entry in `entries`
  uint32_t count;    // entries in this category (contiguous)
} gtavi_catalog_category;

// 16 bytes and no pointers, so a generated table of thousands of entries needs no relocations.
typedef struct {
  uint32_t id;          // stable (e.g. the model hash): activation, favourites
  uint32_t label_hash;  // key for the catalog's label_text, 0 = always the fallback label
  uint32_t label;       // offset of the fallback label in the catalog's `strings`: the sort order
  uint16_t category;    // index into categories
  uint16_t flags;       // GTAVI_CATALOG_*
} gtavi_catalog_entry;
_Static_assert(sizeof(gtavi_catalog_entry) == 16, "gtavi_catalog_entry must stay 16 bytes");

// Another grouping of the same entries ("Era"). Its categories' first/count index into `order`
// instead of into the entries, so an entry can sit in any view. A catalog with views gets a Browse
// By row that chooses between its own categories (named by category_hint) and these.
typedef struct gtavi_catalog_view {
  const char* name;  // "Era": the Browse By value and the entries page's Left/Right hint
  const gtavi_catalog_category* categories;
  uint32_t category_count;
  const uint16_t* order;  // entry indices, grouped by category
  uint32_t order_count;
  // Nonzero: `order` is a ranking ("Speed Rating", fastest first), shown as it is: not sorted by
  // name, no letter headings.
  uint32_t ranked;
} gtavi_catalog_view;
#define GTAVI_CATALOG_VIEWS_MAX 4  // views per catalog besides its own categories

// Keep page_id stable for pins and Recent. Append new fields. Callbacks run on the game thread
// and returned strings must outlive the frame. Visible rows are built every frame.
typedef struct gtavi_catalog {
  const char* title;  // "Vehicle Spawner"
  const gtavi_catalog_category* categories;
  uint32_t category_count;
  const gtavi_catalog_entry* entries;  // SORTED by category, then label
  uint32_t entry_count;
  void (*activate)(const gtavi_catalog_entry* e, void* user);            // Cross on an entry
  const char* (*unavailable)(const gtavi_catalog_entry* e, void* user);  // reason, NULL = usable
  const char* verb;  // Cross hint; NULL = Select
  uint32_t page_id;  // stable id of the categories page; the entries page uses page_id + 1
  // The game's own name for an entry's label_hash, or NULL while it is unresolved (the fallback
  // label shows then). Asked as rows are built.
  const char* (*label_text)(uint32_t hash, void* user);
  // Detail card for the selected entry (menu_detail.h): fill `out`, return 1.
  int (*detail)(const gtavi_catalog_entry* e, gtavi_detail* out, void* user);
  // What Left/Right moves between on an entries page ("Class"). NULL = "Category".
  const char* category_hint;
  // The entries' fallback labels: NUL-terminated strings, indexed by entry.label.
  const char* strings;
  // Short value at the right of an entry ("Grotti"). Asked as rows are built.
  const char* (*meta)(const gtavi_catalog_entry* e, void* user);
  // One or two sentences for the description panel.
  const char* (*describe)(const gtavi_catalog_entry* e, void* user);
  // The operation under way (a spawn, a give), as menu_item.h's `op`: fill `out` for the entry the
  // request belongs to and leave NONE for the others. Give `cancel` only when it really can be
  // cancelled. There is one request at a time: refuse the other entries through `unavailable`, do
  // not queue.
  void (*op)(const gtavi_catalog_entry* e, gtavi_op_state* out, void* user);
  void (*cancel)(const gtavi_catalog_entry* e, void* user);
  // The question asked before Cross activates an entry (an action with no undo), or NULL to
  // activate at once. The answer starts on Cancel. A pin in the Quick Wheel opens Favorites on its
  // row, which asks.
  const char* (*confirm)(const gtavi_catalog_entry* e, void* user);
  // Colour chip on an entry's row: 0xRRGGBB, GTAVI_COLOR_PENDING or GTAVI_COLOR_UNKNOWN.
  uint32_t (*color)(const gtavi_catalog_entry* e, void* user);
  // 1 = no letter headings (labels whose initial means nothing, such as "Colour 37").
  int32_t no_letters;
  const char* number_prefix;  // GTAVI_CATALOG_NUMBERED entries: the text before the number
  // For a catalog sorted by the names label_text shows: fill `key` with the first GTAVI_CATALOG_KEY
  // bytes of the name in lower case, zero-padded, and return 1; 2 = no such name (the fallback
  // label sorts), GTAVI_CATALOG_SORT_RETRY = none yet, but it is being retried, 0 = cannot look it
  // up this tick, -1 = names are off (the shipped order is right). label_hash 0 only asks whether
  // they are on.
  //
  // gtavi_catalog_tick resolves the keys in the background, the open category first, and a page
  // sorts when it is entered and every key is known. Names that arrive later wait for the next
  // visit, except that a restored short category without headings may finish its first sort once.
  // An unsorted category has no headings.
  int (*sort_key)(uint32_t label_hash, uint8_t* key, void* user);
  // An entry that cannot be pinned also skips Recent, unless its ids are stable between visits and
  // keep_recent is set.
  int32_t no_pin;
  int32_t keep_recent;
  // 1 = the fallback labels are the menu's own words (the weather types) and are translated; 0 =
  // they are names, shown as written.
  int32_t menu_words;
  // Marks an entry (the part installed now): its row reads `marked_note` ("Installed" when NULL) in
  // place of `meta`.
  int (*marked)(const gtavi_catalog_entry* e, void* user);
  const char* marked_note;
  // A row on every entries page that acts on the whole category ("Restore As Found"), with an
  // optional question before it acts. NULL label = no such row.
  const char* category_action;
  const char* category_action_verb;
  const char* category_action_desc;
  void (*category_activate)(const gtavi_catalog_category* c, void* user);
  void (*category_op)(const gtavi_catalog_category* c, gtavi_op_state* out, void* user);
  const char* (*category_unavailable)(const gtavi_catalog_category* c, void* user);
  const char* category_confirm;
  // A second whole-category row (a category's "None"), asked for when the entries page opens. It
  // acts on gtavi_catalog_category_shown.
  const gtavi_menu_item* (*category_row)(const gtavi_catalog_category* c, void* user);
  // 1 = both whole-category rows come after the entries. Asked after on_category.
  int (*category_actions_last)(const gtavi_catalog_category* c, void* user);
  // Called when an entries page is entered, before its rows are built: a runtime catalog loads that
  // category here (menu_rcat.h gtavi_rcat_fill_*), so only one needs to be in memory.
  void (*on_category)(const gtavi_catalog_category* c, void* user);
  // Called when the categories page is entered, before its rows are built (a runtime catalog
  // publishes its categories here).
  void (*on_open)(void* user);
  // Called once a tick while this is the catalog last browsed.
  void (*tick)(void* user);
  // A closing line on the categories page ("Some parts are not listed") and, through `desc`, its
  // description, for a list known to be incomplete. Asked as rows are built.
  const char* (*notice)(const char** desc, void* user);
  // The entry to open on (an index into `entries`, or -1) on a first visit; a remembered place
  // wins. Without it a catalog with `marked` opens on its first marked entry.
  int32_t (*focus)(void* user);
  // The category to start on when there is no remembered place for the row that opened it, or -1;
  // checked before `focus` (Towing > Fit a Tow Hitch opens Parts on the towing slot).
  int32_t (*focus_category)(void* user);
  // Colour chip for a category's row, as `color`.
  uint32_t (*category_color)(const gtavi_catalog_category* c, void* user);
  // Description of a category's row instead of "Browse N entries.". On a category with no entries
  // it says why none are known, and the row shows no count.
  const char* (*category_describe)(const gtavi_catalog_category* c, void* user);
  // At most GTAVI_CATALOG_VIEWS_MAX. Category i of view v (1-based) has the row id
  // page_id + 0x100 + i + (v << 20), so each view keeps its own remembered places.
  const gtavi_catalog_view* views;
  uint32_t view_count;
  // Told which row opened the categories page, after on_open, so one catalog can serve several
  // contexts (Performances for you or for another person).
  void (*opened_from)(const struct gtavi_menu_item* from, void* user);
  // A row the catalog owns at the top of the categories page (a "Play On" target). Asked when the
  // page opens and fixed for the visit, so the rows below never shift.
  const struct gtavi_menu_item* (*head)(void* user);
  // Builds a table made at run time from shipped data, before anything reads the entries. Must be
  // cheap after the first call.
  void (*prepare)(void);
  // 1 = the category is left off the page for now. Asked as rows are built; the others keep their
  // ids.
  int (*category_hidden)(const gtavi_catalog_category* c, void* user);
  // Section headings on the categories page (Parts' Paint, Lights...): each category's group (0 =
  // "Other", listed last) and a group's heading. Categories keep their order inside a group.
  uint32_t (*category_group)(const gtavi_catalog_category* c, void* user);
  const char* (*group_name)(uint32_t group);
  // The Cross hint of one entry, when the action differs by entry; NULL = `verb`. Asked as rows are
  // built.
  const char* (*entry_verb)(const gtavi_catalog_entry* e, void* user);
  // A second row after `head`, fixed for the visit too.
  const struct gtavi_menu_item* (*head_next)(void* user);
  // And a third.
  const struct gtavi_menu_item* (*head_third)(void* user);
  // A third whole-category row after `category_row`, asked for when the page opens.
  const gtavi_menu_item* (*category_row_next)(const gtavi_catalog_category* c, void* user);
  // For a catalog whose names are still arriving: 0 holds the search results back. Called when the
  // query changes, then every tick while it returns 0.
  int (*search_ready)(void* user);
  // 0 = a remembered hit's name is still arriving, so Search is not restored yet.
  int (*search_label_ready)(uint32_t hash, void* user);
  // First of the four Search control ids, apart from the result ids. 0 = page_id + 0xf8.
  uint32_t search_base;
  // Item flags every pinned entry's row also carries (what the Quick Wheel must read).
  uint32_t pin_flags;
} gtavi_catalog;
#define GTAVI_CATALOG_KEY 32
#define GTAVI_CATALOG_SORT_RETRY 3
// The most entries a catalog with sort_key can have; a larger one keeps its shipped order. Each
// such catalog asserts that it fits.
#define GTAVI_CATALOG_KEYS_MAX 768

// 1 while the menu shows one of `c`'s pages (its categories, an entries page or Jump to Letter):
// a runtime catalog must not change its tables then (menu_rcat.h).
struct gtavi_menu_state;
int gtavi_catalog_in_use(const gtavi_catalog* c, const struct gtavi_menu_state* st);
// Load the shown category again, as on entering it, once what a stand-in row ("Reading parts")
// showed has changed. 1, or 0 unless `c`'s entries page is the top page. The selection follows its
// row id when both pages have at most 64 rows, so an id must be unique on a page and mean the same
// thing on both. A press made for a row that is gone is dropped; a row with id 0 is not followed.
int gtavi_catalog_reload_category(const gtavi_catalog* c, struct gtavi_menu_state* st, void* user);
// Also protect a shared table when another catalog is browsing its entries or categories.
int gtavi_catalog_tables_in_use(const gtavi_catalog* c, const struct gtavi_menu_state* st);
// 1 while the top page lists the entries of one of the `n` categories at `cats`: a live view must
// not reorder them then, or rows would move under the cursor.
int gtavi_catalog_listing(const struct gtavi_menu_state* st, const gtavi_catalog_category* cats,
                          uint32_t n);

// Run after the visible rows have used their share of the text lookups. Pass the menu state on the
// tick the menu opens, to refresh the sort keys, and NULL otherwise.
void gtavi_catalog_tick(void* user, const struct gtavi_menu_state* opened);
// Give the sort keys a display name that was just resolved.
void gtavi_catalog_name_resolved(uint32_t hash, const char* name);

// An entry's fallback label, "" for a catalog without strings. A GTAVI_CATALOG_NUMBERED label is
// rendered into one of eight rotating buffers: copy it before eight more are asked for.
const char* gtavi_catalog_label(const gtavi_catalog* c, const gtavi_catalog_entry* e);
// A fallback label as shown: translated when the catalog's menu_words is set.
const char* gtavi_catalog_fallback_text(const gtavi_catalog* c, const char* label);

extern gtavi_menu_page gtavi_catalog_categories_page;  // shared by every catalog
#define GTAVI_CATALOG_CATEGORIES_MAX 320  // the categories the page can list for one catalog
// The categories page from top to bottom: Search (a catalog of more than 24 entries, all in
// memory), the head rows, Browse By, Recent, the categories, the notice. Row ids are page_id plus
// these.
enum {
  GTAVI_CATALOG_ROW_SEARCH = 0xfc,
  GTAVI_CATALOG_ROW_BROWSE_BY = 0xfd,
  GTAVI_CATALOG_ROW_NOTICE = 0xfe,
  GTAVI_CATALOG_ROW_RECENT = 0xff,
  GTAVI_CATALOG_ROW_CATEGORY = 0x100,
};

// --- Entries outside the browser (favourites, Recent) ---
// An entry is known by (catalog page_id, entry id), never by a row or an index, so it is found
// again after the table changed or in another build. The registry (menu_pages.c) lists the
// catalogs.
//
// Recent is handed over as such pairs, each catalog's list most recent first. The generation moves
// on every change; restoring does not move it and activates nothing.
#define GTAVI_CATALOG_RECENT_CATALOGS 16  // lists (at least one per catalog)
#define GTAVI_CATALOG_RECENT_PER 8        // if raised, check GTAVI_PREFS_RECENT and the text buffer
#define GTAVI_CATALOG_RECENT_TOTAL (GTAVI_CATALOG_RECENT_CATALOGS * GTAVI_CATALOG_RECENT_PER)
// The preferences file that keeps Recent (GTAVI_PREFS_FILE_STATE), for the mark on lists that last
// this session only.
#define GTAVI_CATALOG_RECENT_FILE 1
int gtavi_catalog_recent_export(uint32_t* page_ids, uint32_t* ids, int max);
// Each catalog's Browse By choice as a setting. The id is GTAVI_CATALOG_VIEW_SETTING_FIRST plus the
// catalog's place in the registry, the value its view (1 to view_count; the catalog's own
// categories are not stored). Export returns the count, or -1 when `max` is too small. Restore
// skips what this build does not know, and does not move the generation: only a choice of the
// player does.
#define GTAVI_CATALOG_VIEW_SETTING_FIRST 0x9400u
#define GTAVI_CATALOG_VIEW_SETTINGS 16u  // registry indexes 0..15 (the range is 0x9400..0x94ff)
int gtavi_catalog_views_export(uint32_t* ids, int32_t* values, int max);
int gtavi_catalog_views_restore(const uint32_t* ids, const int32_t* values, int n);
// The view the open catalog shows now (Browse By), NULL for its own categories or no catalog.
const gtavi_catalog_view* gtavi_catalog_view_shown(void);
// The category whose entries are listed (the catalog's, a view's, Recent or Search), NULL before
// one is opened.
const gtavi_catalog_category* gtavi_catalog_category_shown(void);
// The Browse By choices as gtavi_setting pairs.
int gtavi_catalog_views_settings_export(gtavi_setting* out, int cap);
int gtavi_catalog_views_settings_restore(const gtavi_setting* in, int n);
uint32_t gtavi_catalog_views_generation(void);
// Every catalog back to its own categories (Reset Menu Settings), as a user's choice.
void gtavi_catalog_views_reset(void);
uint32_t gtavi_catalog_recent_generation(void);
// An activated entry becomes its catalog's most recent at once. An action that can still be refused
// calls _defer from `activate`, and _used once it no longer can.
void gtavi_catalog_recent_defer(void);
void gtavi_catalog_recent_used(const gtavi_catalog* c, uint32_t entry_id);
void gtavi_catalog_recent_restore(const uint32_t* page_ids, const uint32_t* ids, int n);
// Whether Recent's file is held this session: its help then says it lasts this session only.
void gtavi_catalog_recent_held(int held);
extern const gtavi_catalog* const gtavi_catalog_registry[];  // the menu's catalogs
extern const uint32_t gtavi_catalog_registry_count;
// The registered catalog with this page_id, or NULL.
const gtavi_catalog* gtavi_catalog_by_id(uint32_t page_id);
// 1 when `it` is an entry's row in the browser, with its catalog's page_id and the entry id.
int gtavi_catalog_entry_key(const gtavi_menu_item* it, uint32_t* catalog_id, uint32_t* entry_id);
// Build a row for an entry into `out`, everything through its catalog; `id` and `on_change` are the
// caller's. 0, and `out` untouched, when the catalog or the entry is not there.
int gtavi_catalog_entry_item(gtavi_menu_item* out, uint32_t catalog_id, uint32_t entry_id,
                             uint32_t id, void (*on_change)(int, int32_t, void*), void* user);
// Activate an entry as Cross in the browser would. 0 when it is unavailable or its operation is
// busy. The caller has already asked the entry's `confirm` question.
int gtavi_catalog_activate(uint32_t catalog_id, uint32_t entry_id, void* user);

// A submenu row that opens `catp` in the browser.
#define GTAVI_CATALOG_ITEM_F(lbl, catp)                                                \
  .kind = GTAVI_ITEM_SUBMENU, .label = (lbl), .child = &gtavi_catalog_categories_page, \
  .data = (catp)

#ifdef __cplusplus
}
#endif
