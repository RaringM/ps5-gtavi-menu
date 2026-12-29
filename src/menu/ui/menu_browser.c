// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) RaringM
#include "menu_browser.h"

#include "menu_favorites.h"
#include "menu_format.h"
#include "menu_keyboard.h"
#include "menu_names.h"

// --- Browser for the daemon's catalogs (menu_dcat.h) ---
// A view's groups page lists Search first, then the groups that have entries. A group's page reads
// its entries 24 at a time from the resident daemon (about 100 ms a page). Search sends the query
// to the daemon, which filters.
//
// One request is under way at a time. Two pages are kept, because the rows on screen can lie across
// two pages, and with one they would replace each other for ever. A row not read yet says
// "Loading"; when the daemon does not answer within the worker's wait, it says why. One view is
// browsed at a time, the last one opened.
#define DV_QUERY 20
enum {
  DV_ROW_SEARCH = 0xfc,
  DV_ROW_GROUP_BASE = 0x100,
};
static const gtavi_dcat_view* s_dv;
static gtavi_menu_page g_dv_entries_page;
static uint32_t gtavi_browser_seq;  // the request in flight (0 = none)
static int32_t s_dv_into;  // where its answer goes: -1 - k groups page k, 0/1 a page cache
// Pages of groups, read in order when a view opens: 72 groups (anims 31, the wardrobe's 60). They
// belong to one catalog: a view of another asks again.
#define DV_GROUP_PAGES 3
static gtavi_dcat_resp s_dv_gpage[DV_GROUP_PAGES];
static int s_dv_gpages;  // pages read
static uint32_t s_dv_groups_cat;
static gtavi_dcat_resp s_dv_page[2];
static int s_dv_page_ok[2];
static unsigned s_dv_lru;
static uint32_t s_dv_group;  // the open entries page's group (GTAVI_DCAT_ALL for Search)
static int s_dv_search;      // the open entries page is Search
static int s_dv_bound;       // an entries page is open: its on_open ran and Back has not left it
static char s_dv_query[DV_QUERY];
static uint32_t s_dv_query_n;
static uint32_t s_dv_query_cat;  // the catalog the query was typed for
static char s_dv_query_show[DV_QUERY + 2];
static char s_dv_label[4][GTAVI_SCENE_LABEL];
static char s_dv_desc[4][GTAVI_DCAT_NAME + 72];
static char s_dv_count[4][8];
static unsigned s_dv_next;
static uint32_t s_dv_subject;
static uint32_t s_dv_prefer;  // the order the cached pages were asked in

// The answer to the request in flight, into its cache. Only the pages' sync takes one (at the end
// of a step), so no row read changes a list in the middle of a step.
static void dv_take(void* user) {
  if (!gtavi_browser_seq) {
    return;
  }
  const gtavi_dcat_resp* r = gtavi_dcat_page(user, gtavi_browser_seq);
  if (!r) {
    return;
  }
  gtavi_dcat_resp* to = s_dv_into < 0 ? &s_dv_gpage[-1 - s_dv_into] : &s_dv_page[s_dv_into];
  const uint8_t* src = (const uint8_t*)r;  // byte copy: no memcpy in the blob
  uint8_t* dst = (uint8_t*)to;
  for (unsigned i = 0; i < sizeof(*to); ++i) {
    dst[i] = src[i];
  }
  if (s_dv_into < 0) {
    s_dv_gpages = -s_dv_into;
  } else {
    s_dv_page_ok[s_dv_into] = 1;
  }
  gtavi_browser_seq = 0;
}
// The name cache wants the window: an answer the browser has not taken (its pages closed, or it
// came during this step) is dropped, and the pages still shown ask again at the end of the step.
GTAVI_SHARED int gtavi_browser_release(void* user) {
  if (gtavi_browser_seq && gtavi_dcat_page(user, gtavi_browser_seq)) {
    gtavi_browser_seq = 0;
  }
  return !gtavi_browser_seq;
}
static void dv_ask(void* user, uint32_t kind, uint32_t group, uint32_t start, int32_t into) {
  if (gtavi_browser_seq || !s_dv) {
    return;  // one request at a time
  }
  gtavi_names_superseded();  // the window is shared: an unanswered name request is dropped
  // The page the answer replaces stays shown until it is taken (the list changes at one point).
  s_dv_into = into;
  const int entries = kind == GTAVI_DCAT_KIND_ENTRIES;
  gtavi_browser_seq =
      gtavi_dcat_ask(user, s_dv->catalog, kind, group, entries && s_dv_search ? s_dv_query : "",
                     start, entries ? s_dv_prefer : 0u);
}
#if GTAVI_WITH_NAMES_RT
static int s_dv_answered;  // the entries' sync has seen an answer since the pages were reset
#endif
static void dv_reset_pages(void) {
#if GTAVI_WITH_NAMES_RT
  s_dv_answered = 0;
#endif
  s_dv_page_ok[0] = s_dv_page_ok[1] = 0;
  if (s_dv_into >= 0) {
    gtavi_browser_seq = 0;  // a newer request replaces an unanswered page of entries
  }
  // An unanswered page of groups is kept: Search opens before the groups are in, and dropping it
  // would leave the groups page loading for good. The entries are asked for once it answers.
}
// Result r from a cached page, or NULL. Sends no request. With `slot`, writes which page held it.
static const gtavi_dcat_entry* dv_peek(uint32_t r, int* slot) {
  for (int k = 0; k < 2; ++k) {
    const gtavi_dcat_resp* p = &s_dv_page[k];
    if (s_dv_page_ok[k] && p->status == GTAVI_DCAT_S_OK && r >= p->start && r < p->start + p->n) {
      if (slot) {
        *slot = k;
      }
      return &p->e[r - p->start];
    }
  }
  return 0;
}
// The cached page holding result r, or NULL (and the page is asked for when nothing is in flight).
static const gtavi_dcat_entry* dv_entry(void* user, uint32_t r) {
  int k = 0;
  const gtavi_dcat_entry* e = dv_peek(r, &k);
  if (e) {
    s_dv_lru = (unsigned)(1 - k);  // the other one goes next
    return e;
  }
  if (!gtavi_browser_seq) {
    dv_ask(user, GTAVI_DCAT_KIND_ENTRIES, s_dv_group, r / GTAVI_DCAT_PAGE * GTAVI_DCAT_PAGE,
           (int32_t)s_dv_lru);
  }
  return 0;
}
static int dv_total(uint32_t* total) {  // 1 once the first page has answered
  for (int k = 0; k < 2; ++k) {
    if (s_dv_page_ok[k]) {
      *total = s_dv_page[k].status == GTAVI_DCAT_S_OK ? s_dv_page[k].total : 0;
      return 1;
    }
  }
  return 0;
}
// The bound visit's first page, once nothing is in flight (a page of groups asked first answers
// first): asked from on_open, a new query or order, and each step's sync until it is in.
static void dv_first_page(void* user) {
  uint32_t total = 0;
  if (s_dv_bound && (!s_dv_search || s_dv_query_n) && !dv_total(&total)) {
    dv_ask(user, GTAVI_DCAT_KIND_ENTRIES, s_dv_group, 0, 0);
  }
}
static uint32_t dv_preference(void* user) {
  return s_dv && s_dv->prefer ? s_dv->prefer(user) : 0u;
}
static uint32_t dv_subject(void* user) {
  return s_dv && s_dv->subject_generation ? s_dv->subject_generation(user) : 0u;
}
#if GTAVI_WITH_NAMES_RT
static uint32_t s_dv_revision;
static int s_dv_probed;
static uint32_t dv_revision(void* user) {
  return s_dv_search && s_dv && s_dv->search_revision ? s_dv->search_revision(user) : 0;
}
#endif
static int dv_entries_stale(void* user) {
#if GTAVI_WITH_NAMES_RT
  if (s_dv_query_n && s_dv_revision != dv_revision(user)) {
    return 1;
  }
#endif
  return !s_dv_bound || s_dv_prefer != dv_preference(user) || s_dv_subject != dv_subject(user);
}
static void dv_bind_entries(void* user) {
  ++g_dv_entries_page.order_rev;
  dv_reset_pages();
  s_dv_bound = 1;
  s_dv_prefer = dv_preference(user);
  s_dv_subject = dv_subject(user);
#if GTAVI_WITH_NAMES_RT
  const uint32_t revision = dv_revision(user);
  // A subject change can replace a pending reply. Keep the same search protections
  // until the player edits the query or leaves this visit.
  if (s_dv_search && s_dv_query_n && s_dv_revision != revision) {
    g_dv_entries_page.flags |= GTAVI_PAGE_RESTART_ON_MISS;
  }
  s_dv_revision = revision;
  s_dv_probed = 0;
#endif
}

// The placeholders have no identity (id 0): one of them stands in for every row not read yet, so
// an id would let the selection anchor follow it to the first unread row when the list fills in
// (a list could open far down its rows).
static const gtavi_menu_item k_dv_loading = {.kind = GTAVI_ITEM_INFO,
                                             .label = "Loading",
                                             .flags = GTAVI_ITEM_SELECTABLE | GTAVI_ITEM_NO_PIN,
                                             .desc = "Reading this page from the catalog service."};
static gtavi_menu_item s_dv_reason = {.kind = GTAVI_ITEM_INFO,
                                      .flags = GTAVI_ITEM_SELECTABLE | GTAVI_ITEM_NO_PIN};
static const gtavi_menu_item k_dv_none = {
    .kind = GTAVI_ITEM_INFO,
    .label = "No matches",
    .flags = GTAVI_ITEM_SELECTABLE | GTAVI_ITEM_NO_PIN,
    .id = 0x0b0d,
    .desc = "Change the search: delete a letter or clear it."};
#if GTAVI_WITH_NAMES_RT
static uint32_t dv_search_learning(void* user) {
  if (!s_dv_search || !s_dv_query_n || !s_dv || !s_dv->search_revision) {
    return GTAVI_DCAT_LEARN_S_OFF;
  }
  uint32_t learned, missed, total;
  return gtavi_dcat_learn_progress(user, &learned, &missed, &total);
}
static const char* dv_learning_reason(void* user) {
  const uint32_t state = dv_search_learning(user);
  return state == GTAVI_DCAT_LEARN_S_SILENT    ? "Catalog service not running"
         : state == GTAVI_DCAT_LEARN_S_REFUSED ? "Catalog service out of date"
                                               : 0;
}
#endif
static const gtavi_menu_item* dv_waiting(void* user) {
  const char* why = gtavi_dcat_unavailable(user);
#if GTAVI_WITH_NAMES_RT
  // During a name refresh the browser can be waiting without a page request in flight.
  if (!why && !gtavi_browser_seq) {
    why = dv_learning_reason(user);
  }
#endif
  if (!why) {
    return &k_dv_loading;
  }
  s_dv_reason.label = why;
  s_dv_reason.desc = "The list comes from the menu's companion service on the console.";
  return &s_dv_reason;
}

// Entry rows.
static void dv_activate(int row, int32_t v, void* user);
static void dv_row_op(const gtavi_menu_item* it, gtavi_op_state* out, void* user);
#define DV_ENTRY_ROW {.kind = GTAVI_ITEM_ACTION, .flags = GTAVI_ITEM_NO_PIN}
static gtavi_menu_item s_dv_ring[4] = {DV_ENTRY_ROW, DV_ENTRY_ROW, DV_ENTRY_ROW, DV_ENTRY_ROW};
static const gtavi_dcat_entry* s_dv_ring_e[4];  // the entry each ring row shows (cache-owned)
static int32_t dv_ctl(void) {  // Search's control rows (Find, Add Letter, Delete, Clear)
  return s_dv_search ? 4 : 0;
}
GTAVI_SHARED const gtavi_dcat_entry* gtavi_browser_entry_of(const gtavi_menu_item* it) {
  for (int k = 0; k < 4; ++k) {
    if (it == &s_dv_ring[k]) {
      return s_dv_ring_e[k];
    }
  }
  return 0;
}
static void dv_activate(int row, int32_t v, void* user) {
  (void)v;
  const int32_t r = row - dv_ctl();
  const gtavi_dcat_entry* e = r >= 0 ? dv_entry(user, (uint32_t)r) : 0;
  if (e && s_dv && s_dv->activate) {
    s_dv->activate(e, user);
  }
}
static void dv_row_op(const gtavi_menu_item* it, gtavi_op_state* out, void* user) {
  const gtavi_dcat_entry* e = gtavi_browser_entry_of(it);
  if (e && s_dv && s_dv->op) {
    s_dv->op(e, out, user);
  }
}
static const char* dv_row_reason(const gtavi_menu_item* it, void* user) {
  const gtavi_dcat_entry* e = gtavi_browser_entry_of(it);
  return (e && s_dv && s_dv->unavailable) ? s_dv->unavailable(e, user) : 0;
}
// A served name's shown part and its game name ("label|game name", GTAVI_DCAT_NAME_SEP; a name
// without the separator is both).
GTAVI_SHARED void gtavi_browser_shown_name(char* out, int cap, const char* name) {
  int i = 0;
  for (; name[i] && name[i] != GTAVI_DCAT_NAME_SEP && i < cap - 1; ++i) {
    out[i] = name[i];
  }
  out[i] = 0;
}
static const char* dv_game_name(const char* name) {
  for (const char* c = name; *c; ++c) {
    if (*c == GTAVI_DCAT_NAME_SEP) {
      return c + 1;
    }
  }
  return name;
}
static void dv_label_of(const gtavi_dcat_entry* e, char* out, int cap) {
  if (s_dv->label) {
    s_dv->label(e, out, cap);
  } else {
    gtavi_browser_shown_name(out, cap, e->name);
  }
}
#if GTAVI_WITH_NAMES_RT
static void dv_label_rt_of(const gtavi_dcat_entry* e, char* out, int cap, void* user) {
  if (!s_dv->label_rt || !s_dv->label_rt(e, out, cap, user)) {
    dv_label_of(e, out, cap);
  }
}
#define DV_LABEL(e, out, cap, user) dv_label_rt_of(e, out, cap, user)
#else
#define DV_LABEL(e, out, cap, user) dv_label_of(e, out, cap)
#endif
static int dv_pinnable(const gtavi_dcat_view* v);
static const gtavi_menu_item* dv_entry_row(void* user, uint32_t r) {
  const gtavi_dcat_entry* e = dv_entry(user, r);
  if (!e) {
    return dv_waiting(user);
  }
  const unsigned k = s_dv_next++ & 3u;
  gtavi_menu_item* it = &s_dv_ring[k];
  s_dv_ring_e[k] = e;
  DV_LABEL(e, s_dv_label[k], GTAVI_SCENE_LABEL, user);
  // Variants that read alike ("Tower", three times) are numbered from the second ("Tower 2"), as on
  // the People page. The list is sorted by model name, so they are neighbours. While the page with
  // a neighbour is not read yet, the number is left off.
  int nth = 1;
  char prev[GTAVI_SCENE_LABEL];
  for (uint32_t j = r; j > 0 && nth < 99; --j) {
    const gtavi_dcat_entry* pe = dv_peek(j - 1, 0);
    if (!pe) {
      break;
    }
    DV_LABEL(pe, prev, (int)sizeof(prev), user);
    if (!gtavi_str_eq(prev, s_dv_label[k])) {
      break;
    }
    ++nth;
  }
  int at = 0;
  while (s_dv_label[k][at]) {
    ++at;
  }
  if (nth > 1 && at < GTAVI_SCENE_LABEL - 4) {
    gtavi_writer w;  // a second entry of the same name: "Name 2"
    gtavi_writer_init(&w, s_dv_label[k] + at, GTAVI_SCENE_LABEL - at);
    gtavi_put(&w, " ");
    gtavi_put_int(&w, nth);
  }
  it->label = s_dv_label[k];
  it->id = (uint32_t)(e->id ^ (e->id >> 32));
  it->kind = s_dv->child ? GTAVI_ITEM_SUBMENU : GTAVI_ITEM_ACTION;
  it->flags = GTAVI_ITEM_VERBATIM | (dv_pinnable(s_dv) ? 0u : GTAVI_ITEM_NO_PIN) |
              ((e->flags & s_dv->beta_flags) ? GTAVI_ITEM_EXPERIMENTAL : 0);
  it->child = s_dv->child;
  it->verb = s_dv->child ? 0 : s_dv->verb;
  it->on_change = s_dv->child ? 0 : dv_activate;
  it->op = s_dv->op ? dv_row_op : 0;
  it->reason = s_dv->unavailable ? dv_row_reason : 0;
  // Each part is translated before they are joined: the joined text is no table key, so the
  // presenter's own lookup leaves it as it is.
  const char* d = s_dv->describe ? gtavi_tr(s_dv->describe(e, user)) : 0;
  char* const end = s_dv_desc[k] + sizeof(s_dv_desc[k]);
  char* o = s_dv_desc[k] + gtavi_str_copy(s_dv_desc[k], (int)sizeof(s_dv_desc[k]), d ? d : "");
  const char* game_name = dv_game_name(e->name);
  if (!s_dv->no_game_name && *game_name) {
    o += gtavi_str_copy(o, (int)(end - o), d ? " " : "");
    o += gtavi_str_copy(o, (int)(end - o), gtavi_tr("Game name:"));
    o += gtavi_str_copy(o, (int)(end - o), " ");
    gtavi_str_copy(o, (int)(end - o), game_name);
  }
  it->desc = s_dv_desc[k];
  return it;
}

// Search controls (the shared controller keyboard; the query goes to the daemon).
static void dv_query_changed(void* user) {
#if GTAVI_WITH_NAMES_RT
  g_dv_entries_page.flags = GTAVI_PAGE_NO_MEMO;
  s_dv_revision = dv_revision(user);
  s_dv_probed = 0;
  if (dv_search_learning(user) != GTAVI_DCAT_LEARN_S_OFF) {
    g_dv_entries_page.flags |= GTAVI_PAGE_RESTART_ON_MISS;
  }
#endif
  dv_reset_pages();
  int n = gtavi_str_copy(s_dv_query_show, (int)sizeof(s_dv_query_show), s_dv_query);
  gtavi_str_copy(s_dv_query_show + n, (int)sizeof(s_dv_query_show) - n, "_");
  dv_first_page(user);
}
static gtavi_keyboard s_dv_kb = {
    .text = s_dv_query, .len = &s_dv_query_n, .cap = DV_QUERY, .changed = dv_query_changed};
static void dv_del(int row, int32_t v, void* user) {
  (void)row;
  (void)v;
  gtavi_keyboard_erase(&s_dv_kb, 0, user);
}
static void dv_clear(int row, int32_t v, void* user) {
  (void)row;
  (void)v;
  gtavi_keyboard_erase(&s_dv_kb, 1, user);
}
static const char* dv_empty(void* user) {
  (void)user;
  return s_dv_query_n ? 0 : "Nothing typed yet";
}
static const char* dv_search_help(const gtavi_menu_item* it, void* user) {
  (void)it;
  (void)user;
#if GTAVI_WITH_NAMES_RT
  const char* why = s_dv_revision ? dv_learning_reason(user) : 0;
  if (why) {
    return why;
  }
  const char* note = s_dv && s_dv->search_note ? s_dv->search_note(user) : 0;
  if (note) {
    return note;
  }
#endif
  if (s_dv && s_dv->catalog == GTAVI_DCAT_WARDROBE) {
    return "Search by the name or number shown. Type Item and the number to narrow the results.";
  }
  return 0;
}
static const gtavi_menu_item k_dv_ctl[4] = {
    {.kind = GTAVI_ITEM_INFO,
     .label = "Find",
     .note = s_dv_query_show,
     .id = 0x0b08,
     .flags = GTAVI_ITEM_SELECTABLE | GTAVI_ITEM_NO_PIN,
     .describe = dv_search_help,
     .desc = "Letters you add narrow the whole list, whatever the group."},
    {GTAVI_KEYBOARD_ITEM_F("Type", &s_dv_kb), .id = 0x0b09, .flags = GTAVI_ITEM_NO_PIN,
     .describe = dv_search_help,
     .desc = "Opens the keyboard: letters, numbers and marks. The list narrows as you type."},
    {GTAVI_ACTION_F("Delete Letter", dv_del), .id = 0x0b0a, .verb = "Delete",
     .flags = GTAVI_ITEM_NO_PIN, .unavailable = dv_empty, .desc = "Removes the last letter."},
    {GTAVI_ACTION_F("Clear", dv_clear), .id = 0x0b0b, .flags = GTAVI_ITEM_NO_PIN,
     .unavailable = dv_empty, .desc = "Starts the search again."},
};

static uint32_t dv_groups_read(void);
// The words of group `g`: its row and its page's title read the same.
static void dv_group_words(uint32_t g, char* out, void* user) {
  const gtavi_dcat_entry* ge = gtavi_browser_group_at(g);
  if (s_dv->catalog == GTAVI_DCAT_WARDROBE && !ge->name[0]) {
    gtavi_writer label;
    gtavi_writer_init(&label, out, GTAVI_SCENE_LABEL);
    gtavi_put_tr(&label, "Category ");
    gtavi_put_int(&label, (int32_t)g + 1);
  } else {
    gtavi_str_copy(out, GTAVI_SCENE_LABEL,
                   s_dv->menu_words ? gtavi_tr_word(s_dv->title, ge->name) : ge->name);
  }
#if GTAVI_WITH_NAMES_RT
  if (s_dv->group_label) {
    s_dv->group_label(ge->id, out, GTAVI_SCENE_LABEL, user);
  }
#else
  (void)user;
#endif
}
static void dv_entries_title(void* user) {
  static char s_title[GTAVI_SCENE_LABEL];
  if (s_dv_search) {
    g_dv_entries_page.title = "Search";
    return;
  }
  for (uint32_t g = 0; s_dv && g < dv_groups_read(); ++g) {
    if (gtavi_browser_group_at(g)->id == s_dv_group) {
      dv_group_words(g, s_title, user);
      g_dv_entries_page.title = s_title;
      if (s_dv->catalog == GTAVI_DCAT_WARDROBE) {
        g_dv_entries_page.flags |= GTAVI_PAGE_VERBATIM_TITLE;
      }
      return;
    }
  }
}

// The entries page (a group, or Search).
static void dv_entries_open(const gtavi_menu_item* from, void* user) {
  g_dv_entries_page.flags = GTAVI_PAGE_NO_MEMO;
  s_dv_search = from && from->id == (s_dv ? s_dv->page_id + DV_ROW_SEARCH : 0u);
  s_dv_group = s_dv_search ? GTAVI_DCAT_ALL
               : (from && s_dv && from->id >= s_dv->page_id + DV_ROW_GROUP_BASE)
                   ? from->id - (s_dv->page_id + DV_ROW_GROUP_BASE)
                   : GTAVI_DCAT_ALL;
  g_dv_entries_page.title = s_dv ? s_dv->title : "Entries";
  dv_entries_title(user);
  dv_bind_entries(user);
  if (s_dv_search) {
    dv_query_changed(user);
  } else {
    dv_first_page(user);
  }
}
// Until on_open binds the visit (the count the menu takes while it pushes the page), the page reads
// one "Loading" row and asks for nothing: the last visit's search, group or order is not this
// one's.
static int32_t dv_entries_count(void* user) {
  (void)user;
  uint32_t total = 0;
  if (!s_dv_bound) {
    return 1;
  }
  if (s_dv_search && !s_dv_query_n) {
    return dv_ctl();
  }
  if (!dv_total(&total)) {
    return dv_ctl() + 1;  // "Loading" (or why not)
  }
  return dv_ctl() + (total ? (int32_t)total : 1);
}
static const gtavi_menu_item* dv_entries_row(int32_t r, void* user) {
  if (!s_dv_bound) {
    return dv_waiting(user);
  }
  if (r < dv_ctl()) {
    return &k_dv_ctl[r];
  }
  uint32_t total = 0;
  if (!dv_total(&total)) {
    return dv_waiting(user);
  }
  if (!total) {
#if GTAVI_WITH_NAMES_RT
    // A page can answer before its names. Keep the empty row's identity so a later
    // match cannot inherit the selection when the completed pass refreshes the list.
    const uint32_t state = dv_search_learning(user);
    if (state == GTAVI_DCAT_LEARN_S_SILENT || state == GTAVI_DCAT_LEARN_S_RUNNING) {
      static gtavi_menu_item waiting = {.kind = GTAVI_ITEM_INFO,
                                        .flags = GTAVI_ITEM_SELECTABLE | GTAVI_ITEM_NO_PIN};
      const gtavi_menu_item* message = dv_waiting(user);
      waiting.id = k_dv_none.id;
      waiting.label = message->label;
      const char* note =
          state == GTAVI_DCAT_LEARN_S_RUNNING && s_dv->search_note ? s_dv->search_note(user) : 0;
      waiting.desc = note ? note : message->desc;
      return &waiting;
    }
#endif
    return &k_dv_none;
  }
  return dv_entry_row(user, (uint32_t)(r - dv_ctl()));
}
static int32_t dv_entries_first(void* user) {
  (void)user;
  return s_dv_bound && s_dv_search ? 1 : 0;  // Search starts on Type
}
// The answer that arrived, then the visit's order and first page.
static void dv_entries_sync(void* user) {
  dv_take(user);
  if (s_dv_bound) {
    dv_entries_title(user);  // a group's name can arrive, or change language, while it is open
    if (dv_entries_stale(user)) {
      dv_bind_entries(user);
    }
#if GTAVI_WITH_NAMES_RT
    // An empty answer can predate the first names. Check once more when they
    // arrive. Preserve any real selection until the normal settled refresh.
    uint32_t count, learned, missed, total;
    if (!s_dv_probed && s_dv_search && s_dv_query_n && s_dv && s_dv->search_revision &&
        dv_total(&count) && !count &&
        gtavi_dcat_learn_progress(user, &learned, &missed, &total) == GTAVI_DCAT_LEARN_S_RUNNING &&
        learned) {
      dv_bind_entries(user);
      g_dv_entries_page.flags |= GTAVI_PAGE_RESTART_ON_MISS;
      s_dv_probed = 1;
    }
    // Any page's sync can take the answer, so compare with what this one saw last.
    const int answered = dv_total(&total);
    g_dv_entries_page.flags &= (uint16_t)~GTAVI_PAGE_FIRST_ANSWER;
    if (answered && !s_dv_answered) {
      g_dv_entries_page.flags |= GTAVI_PAGE_FIRST_ANSWER;
    }
    s_dv_answered = answered;
#endif
    dv_first_page(user);
  }
}
// The row counter without reading the rows: every row counts here, entries and Search's controls.
// Otherwise the scene would read each row of a page of up to 128 rows to count the selectable ones.
// In a group of more than two daemon pages that asked for a page outside the window every frame,
// which replaced the window's own page, and the rows stayed on "Loading".
static int32_t dv_entries_ordinal(int32_t row, int32_t* total, void* user) {
#if GTAVI_WITH_NAMES_RT
  // The visible matches are usable while the pass is running, but their
  // positions and the size of the result set can still change.
  const uint32_t state = dv_search_learning(user);
  uint32_t count;
  if (state == GTAVI_DCAT_LEARN_S_RUNNING || state == GTAVI_DCAT_LEARN_S_SILENT ||
      (state == GTAVI_DCAT_LEARN_S_DONE && !dv_total(&count))) {
    *total = 0;
    return 0;
  }
#endif
  *total = dv_entries_count(user);
  return row + 1;
}
static const gtavi_menu_page_sync k_dv_entries_sync = {.stale = dv_entries_stale,
                                                       .take = dv_entries_sync};
static gtavi_menu_page g_dv_entries_page = {.title = "Entries",
                                            .flags = GTAVI_PAGE_NO_MEMO,
                                            .on_open = dv_entries_open,
                                            .count = dv_entries_count,
                                            .row = dv_entries_row,
                                            .first_row = dv_entries_first,
                                            .ordinal = dv_entries_ordinal,
                                            .sync = &k_dv_entries_sync};

// The groups page.
#define DV_GROUP_ROW {GTAVI_SUBMENU_F("", &g_dv_entries_page), .flags = GTAVI_ITEM_NO_PIN}
static gtavi_menu_item s_dv_group_ring[4] = {DV_GROUP_ROW, DV_GROUP_ROW, DV_GROUP_ROW,
                                             DV_GROUP_ROW};
static gtavi_menu_item s_dv_search_row = {GTAVI_SUBMENU_F("Search", &g_dv_entries_page),
                                          .flags = GTAVI_ITEM_NO_PIN, .describe = dv_search_help};
// Group i of the catalog over both group pages (NULL past the groups read so far).
GTAVI_SHARED const gtavi_dcat_entry* gtavi_browser_group_at(uint32_t i) {
  for (int k = 0; k < s_dv_gpages; ++k) {
    if (i < s_dv_gpage[k].n) {
      return &s_dv_gpage[k].e[i];
    }
    i -= s_dv_gpage[k].n;
  }
  return 0;
}
static uint32_t dv_groups_read(void) {
  uint32_t n = 0;
  for (int k = 0; k < s_dv_gpages; ++k) {
    n += s_dv_gpage[k].n;
  }
  return n;
}
static int dv_groups_complete(void) {  // every group the cache can hold is in
  return s_dv_gpages && (dv_groups_read() >= s_dv_gpage[0].total || s_dv_gpages == DV_GROUP_PAGES);
}
static int dv_group_listed(const gtavi_dcat_entry* ge) {  // non-empty (flags = the entry count)
  return ge->flags && (!s_dv || !s_dv->groups_max || ge->id < s_dv->groups_max);
}
static int32_t dv_groups_shown(void) {
  int32_t n = 0;
  for (uint32_t g = 0; g < dv_groups_read(); ++g) {
    n += dv_group_listed(gtavi_browser_group_at(g));
  }
  return n;
}
// The answer that arrived, then the next page of groups once the last has answered (or the first
// again when the name cache dropped its answer).
static void dv_groups_sync(void* user) {
  dv_take(user);
  if (s_dv && !gtavi_browser_seq && !dv_groups_complete()) {
    dv_ask(user, GTAVI_DCAT_KIND_GROUPS, 0, dv_groups_read(), -1 - s_dv_gpages);
  }
}
static void dv_groups_open(const gtavi_menu_item* from, void* user) {
  ++gtavi_browser_groups_page.order_rev;
  s_dv_bound = 0;  // a view opened (or again): no entries page of the last visit is bound
  s_dv = from ? (const gtavi_dcat_view*)from->data : 0;
  gtavi_browser_groups_page.title = s_dv ? s_dv->title : "Catalog";
  if (!s_dv) {
    return;
  }
  if (s_dv->catalog != s_dv_query_cat) {  // a query belongs to its catalog: another starts empty
    s_dv_query_cat = s_dv->catalog;
    s_dv_query_n = 0;
    s_dv_query[0] = 0;
  }
  const char* help = dv_search_help(from, user);
  s_dv_kb.desc =
      help ? help
           : "What you typed: the catalog service lists names that contain it. Back to see them.";
  g_dv_entries_page.id = s_dv->page_id + 1;
  if (s_dv->opened_from) {
    s_dv->opened_from(from, user);
  }
  if (!s_dv_gpages || s_dv_gpage[0].status != GTAVI_DCAT_S_OK || s_dv_groups_cat != s_dv->catalog) {
    s_dv_gpages = 0;
    s_dv_groups_cat = s_dv->catalog;
    gtavi_browser_seq = 0;
    dv_ask(user, GTAVI_DCAT_KIND_GROUPS, 0, 0, -1);
  }
}
// The groups page, top to bottom: Search, the view's own first rows, the heading "Categories", then
// the groups ("Loading" until all are in). Search and the heading stand from the first frame, so no
// row moves under the selection when the groups arrive.
static const gtavi_menu_item k_dv_groups_head = {.kind = GTAVI_ITEM_SECTION, .label = "Categories"};
static int32_t dv_groups_top(void) {  // Search and the head rows
  return s_dv ? 1 + s_dv->head_n : 0;
}
static int32_t dv_groups_count(void* user) {
  (void)user;
  if (!s_dv) {
    return 1;  // why it cannot list
  }
  if (!dv_groups_complete()) {
    return dv_groups_top() + 2;  // the heading over "Loading"
  }
  const int32_t shown = dv_groups_shown();
  return dv_groups_top() + (shown ? 1 + shown : 0);
}
static const gtavi_menu_item* dv_groups_row(int32_t r, void* user) {
  if (!s_dv) {
    return dv_waiting(user);
  }
  if (r == 0) {
    s_dv_search_row.id = s_dv->page_id + DV_ROW_SEARCH;
    s_dv_search_row.note = s_dv_query_n ? s_dv_query : 0;
    s_dv_search_row.desc = gtavi_keyboard_search_help();
    return &s_dv_search_row;
  }
  if (r < dv_groups_top()) {
    return &s_dv->head[r - 1];
  }
  if (r == dv_groups_top()) {
    return &k_dv_groups_head;
  }
  r -= dv_groups_top() + 1;
  if (!dv_groups_complete()) {
    return dv_waiting(user);
  }
  int32_t seen = 0;
  for (uint32_t g = 0; g < dv_groups_read(); ++g) {
    const gtavi_dcat_entry* ge = gtavi_browser_group_at(g);
    if (!dv_group_listed(ge)) {
      continue;
    }
    if (seen++ == r) {
      const unsigned k = s_dv_next++ & 3u;
      gtavi_menu_item* it = &s_dv_group_ring[k];
      // Wardrobe headings are searchable data, even when a car part has the same name.
      // A group whose every entry is BETA is tagged before it is opened (group = shared flags).
      it->flags = GTAVI_ITEM_NO_PIN |
                  (s_dv->catalog == GTAVI_DCAT_WARDROBE ? GTAVI_ITEM_VERBATIM : 0) |
                  ((ge->group & s_dv->beta_flags) ? GTAVI_ITEM_EXPERIMENTAL : 0);
      dv_group_words(g, s_dv_label[k], user);
      it->label = s_dv_label[k];
      gtavi_writer w;
      gtavi_writer_init(&w, s_dv_count[k], (int)sizeof(s_dv_count[k]));
      gtavi_put_int(&w, (int32_t)ge->flags);
      it->note = s_dv_count[k];
      it->id = s_dv->page_id + DV_ROW_GROUP_BASE + (uint32_t)ge->id;
      it->desc = "Browse this group.";
      return it;
    }
  }
  return dv_waiting(user);
}
// Back from a page the groups page opened: an entries page's visit is over (it asks nothing more).
static int32_t dv_groups_return(void* user) {
  (void)user;
  s_dv_bound = 0;
  return -1;  // keep the selection
}
static const gtavi_menu_page_sync k_dv_groups_sync = {.take = dv_groups_sync};
GTAVI_SHARED gtavi_menu_page gtavi_browser_groups_page = {.title = "Catalog",
                                                          .on_open = dv_groups_open,
                                                          .count = dv_groups_count,
                                                          .row = dv_groups_row,
                                                          .on_return = dv_groups_return,
                                                          .sync = &k_dv_groups_sync};

// Favourites of daemon catalog entries (menu_favorites.h), for the views whose entries can be
// pinned (gtavi_dview_of). The key is the view's page_id and the entry's 64-bit id. Name and flags
// of such a row come from the ped-name cache, which asks the daemon by id. Until the answer is
// there the row says it is loading and refuses, since the view decides by those flags. Then it runs
// through its view's callbacks, as in the browser.
static int dv_pinnable(const gtavi_dcat_view* v) {
  return v && gtavi_dview_of(v->page_id) == v;
}
typedef struct {
  const gtavi_dcat_view* view;
  uint64_t id;
  char label[GTAVI_SCENE_LABEL];
} dvf_slot;
static dvf_slot s_dvf[GTAVI_FAV_ENTRIES];  // by the favourite's entry slot
_Static_assert(GTAVI_NAME_CACHE >= GTAVI_FAV_ENTRIES,
               "every pinned entry's name fits the name cache");
// The entry once the service has listed it (its flags with it, and its name if it has one), else 0.
static int dvf_entry(const gtavi_dcat_view* v, uint64_t id, gtavi_dcat_entry* e) {
  const gtavi_name_slot* p = gtavi_name_find(v->catalog, id);
  if (!p || (p->state != GTAVI_NAME_NAMED && p->state != GTAVI_NAME_UNNAMED)) {
    return 0;
  }
  e->id = id;
  e->group = 0;
  e->flags = p->flags;
  gtavi_str_copy(e->name, (int)GTAVI_DCAT_NAME, p->state == GTAVI_NAME_NAMED ? p->name : "");
  if (v->catalog == GTAVI_DCAT_WARDROBE) {
    e->group = p->wardrobe_group;
    e->wardrobe.number = p->wardrobe_number;
    gtavi_str_copy(e->wardrobe.heading, (int)sizeof(e->wardrobe.heading),
                   p->state == GTAVI_NAME_UNNAMED ? p->name : "");
  }
  return 1;
}
static const char* dvf_reason(const gtavi_menu_item* it, void* user) {
  const dvf_slot* f = (const dvf_slot*)it->data;
  gtavi_dcat_entry e;
  if (!dvf_entry(f->view, f->id, &e)) {
    const char* why = gtavi_dcat_unavailable(user);
    return why ? why : "Loading";
  }
  return f->view->unavailable ? f->view->unavailable(&e, user) : 0;
}
static void dvf_op(const gtavi_menu_item* it, gtavi_op_state* out, void* user) {
  const dvf_slot* f = (const dvf_slot*)it->data;
  gtavi_dcat_entry e;
  if (f->view->op && dvf_entry(f->view, f->id, &e)) {
    f->view->op(&e, out, user);
  }
}
int gtavi_dview_entry_key(const gtavi_menu_item* it, uint32_t* page_id, uint64_t* entry_id) {
  const gtavi_dcat_entry* e = (it && it->on_change == dv_activate) ? gtavi_browser_entry_of(it) : 0;
  if (!e || !dv_pinnable(s_dv)) {
    return 0;
  }
  *page_id = s_dv->page_id;
  *entry_id = e->id;
  return 1;
}
int gtavi_dview_entry_item(gtavi_menu_item* out, uint32_t page_id, uint64_t entry_id, uint32_t fid,
                           void (*on_change)(int, int32_t, void*), void* user) {
  const gtavi_dcat_view* v = gtavi_dview_of(page_id);
  if (!v || !entry_id || !gtavi_fav_is_entry(fid)) {
    return 0;
  }
  // All pins fit together only when the previous garment window no longer reserves slots.
  gtavi_names_release_drawn();
#if GTAVI_WITH_NAMES_RT
  // A wardrobe name may be made again from the game's text (menu_names.c).
  if ((!gtavi_name_of(v->catalog, entry_id) || v->catalog == GTAVI_DCAT_WARDROBE) && user) {
#else
  if (!gtavi_name_of(v->catalog, entry_id) && user) {
#endif
    gtavi_names_service(user);
  }
  const gtavi_name_slot* p = gtavi_name_find(v->catalog, entry_id);
  if (p && p->state == GTAVI_NAME_UNLISTED) {
    return 0;  // the service does not list it: a missing entry
  }
  dvf_slot* f = &s_dvf[fid & ~GTAVI_FAV_ENTRY_BIT];
  f->view = v;
  f->id = entry_id;
  volatile uint8_t* b = (volatile uint8_t*)out;  // no memset in the freestanding blob
  for (unsigned i = 0; i < sizeof(*out); ++i) {
    b[i] = 0;
  }
  gtavi_dcat_entry e;
  const int named = dvf_entry(v, entry_id, &e);
  if (named && v->label && (!e.name[0] || v->catalog == GTAVI_DCAT_WARDROBE)) {
    v->label(&e, f->label, GTAVI_SCENE_LABEL);
  } else if (named) {
    gtavi_str_copy(f->label, GTAVI_SCENE_LABEL, e.name);
  } else {
    const int n = gtavi_str_copy(f->label, GTAVI_SCENE_LABEL, gtavi_tr(v->title));
    gtavi_str_copy(f->label + n, GTAVI_SCENE_LABEL - n, gtavi_tr(": loading name"));
  }
  out->kind = GTAVI_ITEM_ACTION;
  const int beta = (v->row_flags & GTAVI_ITEM_EXPERIMENTAL) || (named && (e.flags & v->beta_flags));
  out->flags = GTAVI_ITEM_VERBATIM | (beta ? GTAVI_ITEM_EXPERIMENTAL : 0);
  out->label = f->label;
  out->note = named ? v->title : 0;
  out->desc = !named        ? "Reading its name from the catalog service."
              : v->describe ? v->describe(&e, user)
                            : 0;
  out->id = fid;
  out->verb = v->verb;
  out->on_change = on_change;
  out->data = f;
  out->op = v->op ? dvf_op : 0;
  out->reason = dvf_reason;
  return 1;
}
int gtavi_dview_activate(uint32_t page_id, uint64_t entry_id, void* user) {
  const gtavi_dcat_view* v = gtavi_dview_of(page_id);
  gtavi_dcat_entry e;
  if (!v || !v->activate || !dvf_entry(v, entry_id, &e) ||
      (v->unavailable && v->unavailable(&e, user))) {
    return 0;
  }
  if (v->op) {
    gtavi_op_state o;
    o.status = GTAVI_STATUS_NONE;
    o.progress = -1;
    o.text = 0;
    o.count = 0;
    o.total = 0;
    o.cancel_verb = 0;
    v->op(&e, &o, user);
    if (gtavi_op_busy(o.status)) {
      return 0;  // in flight: never requested twice
    }
  }
  v->activate(&e, user);
  return 1;
}
