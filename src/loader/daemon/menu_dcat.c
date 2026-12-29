// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) RaringM
// The daemon's side of the catalogs it serves (menu_dcat.h): a page of entries for a group or a
// search, the groups, and the names the menu has learned from the game. It runs in the daemon at
// its poll rate, outside the game thread, so it may walk a whole catalog for one page.

#include "menu/core/menu_dcat.h"

#include <string.h>

#include "generated/dcat_heading_words.h"
#include "menu/core/latin_letters.h"


static char gtavi_dcat_lower(char c) {
  return (c >= 'A' && c <= 'Z') ? (char)(c - 'A' + 'a') : c;
}

// ASCII letters match in either case; an empty needle matches everything.
static int gtavi_dcat_contains(const char* hay, const char* needle) {
  if (!needle[0]) {
    return 1;
  }
  for (const char* h = hay; *h; ++h) {
    const char* a = h;
    const char* b = needle;
    while (*a && *b && gtavi_dcat_lower(*a) == gtavi_dcat_lower(*b)) {
      ++a;
      ++b;
    }
    if (!*b) {
      return 1;
    }
  }
  return 0;
}

static void gtavi_dcat_copy_n(char* out, uint32_t cap, const char* in) {
  uint32_t i = 0;
  for (; in[i] && i + 1 < cap; ++i) {
    out[i] = in[i];
  }
  for (; i < cap; ++i) {
    out[i] = 0;
  }
}

static void gtavi_dcat_copy(char* out, const char* in) {
  gtavi_dcat_copy_n(out, GTAVI_DCAT_NAME, in);
}

// The heading of a wardrobe group, or "" when it has none to show. The public table (it has no item
// names) writes "Category <hash>" where only the shop's text would name the group.
static const char* wardrobe_heading(const gtavi_dcat_table* t, uint32_t group) {
  const char* s = t->groups[group];
  if (!t->names[0]) {
    const char* prefix = "Category ";
    for (uint32_t i = 0; prefix[i]; ++i) {
      if (s[i] != prefix[i]) {
        return s;
      }
    }
    return "";
  }
  return s;
}

static uint32_t wardrobe_query_number(const char* query) {
  uint32_t n = 0;
  for (; *query; ++query) {
    if (*query < '0' || *query > '9') {
      return 0;
    }
    n = n * 10u + (uint32_t)(*query - '0');
    if (n > UINT16_MAX) {
      return 0;
    }
  }
  return n;
}

// Takes `word` off the end of text[0..*end) when the text ends with it as a whole word; 1 when it
// did.
static int wardrobe_pop(const char* text, uint32_t* end, const char* word) {
  uint32_t n = 0;
  while (word[n]) {
    ++n;
  }
  if (n > *end || (*end > n && text[*end - n - 1] != ' ' && text[*end - n - 1] != ',')) {
    return 0;
  }
  for (uint32_t i = 0; i < n; ++i) {
    if (gtavi_dcat_lower(text[*end - n + i]) != word[i]) {
      return 0;
    }
  }
  *end -= n;
  return 1;
}

// The number in "Category 12" (or its Spanish form), or 0. A group without a heading is shown by
// its number.
static uint32_t wardrobe_category(const char* text, uint32_t end) {
  while (end && text[end - 1] >= '0' && text[end - 1] <= '9') {
    --end;
  }
  if (!end || text[end - 1] != ' ') {
    return 0;
  }
  const char* digits = text + end;
  --end;
  if ((wardrobe_pop(text, &end, "category") || wardrobe_pop(text, &end, "categoría") ||
       wardrobe_pop(text, &end, "categoria")) &&
      !end) {
    return wardrobe_query_number(digits);
  }
  return 0;
}

static int fold_contains(const char* hay, const char* needle);

static int s_language;

void gtavi_dcat_language(int code) {
  s_language = code;
}

// A heading matches only as the menu shows it: its word in the menu's language, or the English
// heading where that language has none.
static int heading_contains(const char* heading, const char* query) {
  const char* shown = heading;
  for (uint32_t i = 0; i < sizeof(k_heading_words) / sizeof(k_heading_words[0]); ++i) {
    if (k_heading_words[i].language == s_language && !strcmp(k_heading_words[i].heading, heading)) {
      shown = k_heading_words[i].word;
    }
  }
  return gtavi_dcat_contains(shown, query) || fold_contains(shown, query);
}

// The number of the one item a query names by its number ("#123", "Item 123", "Hats, Item 123"), or
// 0. The menu shows such a number for an item without a name of its own or with one that several
// items share, so this accepts only those, and what stands before the number has to fit the item.
static uint32_t wardrobe_reference(const gtavi_dcat_table* t, const char* query, uint32_t len) {
  uint32_t end = len;
  while (end && query[end - 1] >= '0' && query[end - 1] <= '9') {
    --end;
  }
  if (end == len || (end && query[end - 1] != '#' && query[end - 1] != ' ')) {
    return 0;
  }
  const uint32_t number = wardrobe_query_number(query + end);
  if (!number || number > t->count) {
    return 0;
  }
  const gtavi_dcat_row* row = &t->rows[number - 1];
  const char* name = t->names + row->name_off;
  char prefix[GTAVI_DCAT_QUERY];
  gtavi_dcat_copy_n(prefix, end + 1, query);
  if (end && prefix[end - 1] == '#') {
    --end;
  } else if (end) {
    --end;
    if (wardrobe_pop(prefix, &end, "item") || wardrobe_pop(prefix, &end, "objeto")) {
      if (end && prefix[end - 1] == ' ') {
        --end;
      }
      if (end && prefix[end - 1] == ',') {
        --end;
      }
    }
  }
  while (end && prefix[end - 1] == ' ') {
    --end;
  }
  prefix[end] = 0;
  if (end) {
    const char* heading = wardrobe_heading(t, row->group);
    if (*name      ? !gtavi_dcat_contains(name, prefix)
        : *heading ? !heading_contains(heading, prefix)
                   : wardrobe_category(prefix, end) != row->group + 1u) {
      return 0;
    }
  }
  if (!*name) {
    return number;
  }
  for (uint32_t i = 0; i < t->count; ++i) {
    if (i != number - 1 && t->rows[i].name_off == row->name_off) {
      return number;
    }
  }
  return 0;
}

static void dcat_keys_of(gtavi_dcat_entry* e, const gtavi_dcat_table* t, uint32_t index) {
  static const gtavi_dcat_keys none;
  e->keys = t && t->keys && index < t->count ? t->keys[index] : none;
  e->spare = 0;
}

static void dcat_item(gtavi_dcat_entry* e, const gtavi_dcat_table* t, uint32_t catalog,
                      uint32_t index) {
  const gtavi_dcat_row* r = &t->rows[index];
  e->id = r->id;
  e->group = r->group;
  e->flags = r->flags;
  dcat_keys_of(e, t, index);
  const char* name = t->names + r->name_off;
  if (catalog != GTAVI_DCAT_WARDROBE) {
    gtavi_dcat_copy(e->name, name);
    return;
  }
  gtavi_dcat_copy_n(e->wardrobe.label, sizeof(e->wardrobe.label), name);
  gtavi_dcat_copy_n(e->wardrobe.heading, sizeof(e->wardrobe.heading),
                    *name ? "" : wardrobe_heading(t, r->group));
  e->wardrobe.number = index + 1;
}

// Leaves the number on a named item only when another row, in any group, has the same name (equal
// names are stored once, so their offsets are equal). The names of the page are put in a small hash
// table, so that one pass over the catalog is enough.
static void wardrobe_duplicates(const gtavi_dcat_table* t, gtavi_dcat_resp* resp) {
  if (!resp->n || !t->names[0]) {
    return;
  }
  uint8_t head[128] = {0}, next[GTAVI_DCAT_PAGE];
  uint32_t index[GTAVI_DCAT_PAGE];
  for (uint32_t k = 0; k < resp->n; ++k) {
    gtavi_dcat_entry* e = &resp->e[k];
    if (!e->name[0]) {
      continue;
    }
    index[k] = e->wardrobe.number - 1u;
    e->wardrobe.number = 0;
    const uint32_t bucket = t->rows[index[k]].name_off % sizeof(head);
    next[k] = head[bucket];
    head[bucket] = (uint8_t)(k + 1u);
  }
  for (uint32_t i = 0; i < t->count; ++i) {
    const uint32_t off = t->rows[i].name_off;
    for (uint32_t link = head[off % sizeof(head)]; link; link = next[link - 1u]) {
      const uint32_t k = link - 1u;
      if (index[k] != i && t->rows[index[k]].name_off == off) {
        resp->e[k].wardrobe.number = index[k] + 1u;
      }
    }
  }
}

// --- Names learned from the game (the learn window of menu_dcat.h) ---

// A Latin letter as Search compares it, plain and in lower case (0 = none), so that "algodon" finds
// "algodón".
static char fold_latin(uint32_t cp) {
  return cp == 0xa0u ? ' ' : gtavi_dcat_lower(gtavi_plain_latin(cp));
}

// The next character of UTF-8 text for matching: ASCII in lower case, a Latin letter without its
// accent, anything else as a byte that no typed query holds. *s moves past it.
static char fold_next(const char** s) {
  const unsigned char* p = (const unsigned char*)*s;
  if (p[0] < 0x80u) {
    *s += 1;
    return gtavi_dcat_lower((char)p[0]);
  }
  if ((p[0] & 0xe0u) == 0xc0u && (p[1] & 0xc0u) == 0x80u) {
    *s += 2;
    const char c = fold_latin(((uint32_t)(p[0] & 0x1fu) << 6) | (p[1] & 0x3fu));
    return c ? c : (char)0x80;
  }
  *s += 1;
  return (char)0x80;
}

// Whether folded `hay` contains `needle` (ASCII, either case).
static int fold_contains(const char* hay, const char* needle) {
  if (!needle[0]) {
    return 1;
  }
  for (const char* h = hay; *h;) {
    const char* a = h;
    const char* b = needle;
    while (*a && *b && fold_next(&a) == gtavi_dcat_lower(*b)) {
      ++b;
    }
    if (!*b) {
      return 1;
    }
    (void)fold_next(&h);
  }
  return 0;
}

static uint32_t learned_find(const gtavi_dcat_learned* l, uint32_t key) {
  uint32_t lo = 0, hi = l->total;
  while (lo < hi) {
    const uint32_t mid = (lo + hi) / 2u;
    if (l->keys[mid] < key) {
      lo = mid + 1u;
    } else {
      hi = mid;
    }
  }
  return lo < l->total && l->keys[lo] == key ? lo : GTAVI_DCAT_ALL;
}

const char* gtavi_dcat_learned_text(const gtavi_dcat_learned* l, uint32_t key) {
  const uint32_t i = key ? learned_find(l, key) : GTAVI_DCAT_ALL;
  return i != GTAVI_DCAT_ALL && l->state[i] == GTAVI_DCAT_L_LEARNED ? l->arena + l->off[i] : 0;
}

// Whether a query is found in what the item is learned to read: its garment, its colourway, or both
// as the menu writes them, "Garment, Colourway".
static int learned_match(const gtavi_dcat_learned* l, const gtavi_dcat_table* t, uint32_t index,
                         const char* query) {
  if (!t->keys || l->catalog != GTAVI_DCAT_WARDROBE) {
    return 0;
  }
  const char* g = gtavi_dcat_learned_text(l, t->keys[index].key[0]);
  const char* c = gtavi_dcat_learned_text(l, t->keys[index].key[1]);
  if ((g && fold_contains(g, query)) || (c && fold_contains(c, query))) {
    return 1;
  }
  if (!g || !c) {
    return 0;
  }
  char both[2u * GTAVI_DCAT_LEARN_TEXT + 3u];
  uint32_t n = 0;
  for (const char* s = g; *s; ++s) {
    both[n++] = *s;
  }
  both[n++] = ',';
  both[n++] = ' ';
  for (const char* s = c; *s; ++s) {
    both[n++] = *s;
  }
  both[n] = 0;
  return fold_contains(both, query);
}

// The keys of the last search's first page. They are asked for first, so that the names on screen
// arrive before the rest of the catalog. This is only the order of asking: a learned name or a
// match never comes from here. One set is enough, because the daemon serves one armed game.
static const gtavi_dcat_learned* priority_store;
static uint32_t priority_keys[2u * GTAVI_DCAT_PAGE];
static uint32_t priority_n;

// Collects every distinct key of the table, sorted. Rows repeat keys, so each new key is inserted
// in place instead of sorting them all.
static void learned_build(gtavi_dcat_learned* l, const gtavi_dcat_table* t, uint32_t catalog) {
  gtavi_dcat_learned_clear(l);
  uint32_t n = 0;
  for (uint32_t i = 0; t->keys && i < t->count; ++i) {
    for (uint32_t k = 0; k < 2u; ++k) {
      const uint32_t key = t->keys[i].key[k];
      uint32_t lo = 0, hi = n;
      while (key && lo < hi) {
        const uint32_t mid = lo + (hi - lo) / 2u;
        if (l->keys[mid] < key) {
          lo = mid + 1u;
        } else {
          hi = mid;
        }
      }
      if (!key || (lo < n && l->keys[lo] == key)) {
        continue;
      }
      if (n == GTAVI_DCAT_LEARN_MAX) {
        return;  // More keys than there is room for: nothing is learned (status NO_CATALOG).
      }
      for (uint32_t m = n; m > lo; --m) {
        l->keys[m] = l->keys[m - 1u];
      }
      l->keys[lo] = key;
      ++n;
    }
  }
  l->total = n;
  l->catalog = catalog;
}

static void learned_reset(gtavi_dcat_learned* l) {
  for (uint32_t i = 0; i < l->total; ++i) {
    l->state[i] = GTAVI_DCAT_L_NEW;
  }
  l->used = 0;
  l->learned = 0;
  l->missed = 0;
  l->asked_n = 0;
  l->cursor = 0;
}

void gtavi_dcat_learned_clear(gtavi_dcat_learned* l) {
  if (priority_store == l) {
    priority_store = 0;
  }
  l->catalog = 0;
  l->total = 0;
  learned_reset(l);
}

// One result from the worker for a key it was asked: the text, or nothing.
static void learned_take(gtavi_dcat_learned* l, uint32_t key, const uint8_t* text, uint32_t len) {
  const uint32_t i = learned_find(l, key);
  if (i == GTAVI_DCAT_ALL ||
      (l->state[i] != GTAVI_DCAT_L_ASKED && l->state[i] != GTAVI_DCAT_L_ASKED2)) {
    return;  // not asked: late or stray
  }
  if (len && l->used + len + 1u <= GTAVI_DCAT_LEARN_ARENA) {
    l->off[i] = l->used;
    for (uint32_t k = 0; k < len; ++k) {
      l->arena[l->used++] = (char)text[k];
    }
    l->arena[l->used++] = 0;
    l->state[i] = GTAVI_DCAT_L_LEARNED;
    l->learned++;
    return;
  }
  if (len || l->state[i] == GTAVI_DCAT_L_ASKED2) {
    l->state[i] = GTAVI_DCAT_L_SETTLED;  // nothing for the second time, or no room left
    l->missed++;
  } else {
    l->state[i] = GTAVI_DCAT_L_MISSED;  // asked once more after all others
  }
}

void gtavi_dcat_learn_serve(const gtavi_dcat_table* const* tables, uint32_t table_count,
                            gtavi_dcat_learned* l, const gtavi_dcat_learn_req* req,
                            gtavi_dcat_learn_resp* resp) {
  resp->version = GTAVI_DCAT_VERSION;
  resp->status = GTAVI_DCAT_S_OK;
  resp->n = 0;
  resp->reserved = 0;
  const gtavi_dcat_table* t =
      req->catalog < table_count && tables ? tables[req->catalog] : (const gtavi_dcat_table*)0;
  if (req->version != GTAVI_DCAT_VERSION) {
    resp->status = GTAVI_DCAT_S_BAD_VERSION;
  } else if (!t || !t->keys) {
    resp->status = GTAVI_DCAT_S_NO_CATALOG;
  } else if (req->n > GTAVI_DCAT_LEARN_KEYS || req->used > GTAVI_DCAT_LEARN_BYTES) {
    resp->status = GTAVI_DCAT_S_BAD_REQUEST;
  } else {
    if (l->catalog != req->catalog) {
      learned_build(l, t, req->catalog);
      learned_reset(l);
    }
    if (!l->catalog) {
      resp->status = GTAVI_DCAT_S_NO_CATALOG;
    }
  }
  if (resp->status != GTAVI_DCAT_S_OK) {
    resp->total = resp->learned = resp->missed = 0;
    return;
  }
  if (req->flags & GTAVI_DCAT_LEARN_RESET) {
    learned_reset(l);
  }
  // The results. One that does not lie inside `used` ends the reading.
  for (uint32_t k = 0, at = 0; !(req->flags & GTAVI_DCAT_LEARN_RESET) && k < req->n; ++k) {
    if (at + 5u > req->used) {
      break;
    }
    const uint32_t key = (uint32_t)req->buf[at] | (uint32_t)req->buf[at + 1u] << 8 |
                         (uint32_t)req->buf[at + 2u] << 16 | (uint32_t)req->buf[at + 3u] << 24;
    const uint32_t len = req->buf[at + 4u];
    if (at + 5u + len > req->used) {
      break;
    }
    learned_take(l, key, req->buf + at + 5u, len);
    at += 5u + len;
  }
  // Keys that were handed out and not answered are asked again.
  for (uint32_t k = 0; k < l->asked_n; ++k) {
    const uint32_t i = learned_find(l, l->asked[k]);
    if (i != GTAVI_DCAT_ALL && l->state[i] == GTAVI_DCAT_L_ASKED) {
      l->state[i] = GTAVI_DCAT_L_NEW;
    } else if (i != GTAVI_DCAT_ALL && l->state[i] == GTAVI_DCAT_L_ASKED2) {
      l->state[i] = GTAVI_DCAT_L_MISSED;
    }
  }
  if (req->flags & GTAVI_DCAT_LEARN_RETRY) {
    for (uint32_t i = 0; i < l->total; ++i) {
      if (l->state[i] == GTAVI_DCAT_L_SETTLED) {
        l->state[i] = GTAVI_DCAT_L_MISSED;
        l->missed--;
      }
    }
  }
  // The next keys: first those of the page on screen, then those never asked, then a second try for
  // those without a text.
  l->asked_n = 0;
  if (priority_store == l) {
    // An answer can end in the middle of a page, so the page's open keys stay ahead of the rest. A
    // garment's key repeats among its colourways; marking it as asked also skips the repeats.
    for (uint32_t k = 0; k < priority_n && l->asked_n < GTAVI_DCAT_LEARN_KEYS; ++k) {
      const uint32_t i = learned_find(l, priority_keys[k]);
      if (i != GTAVI_DCAT_ALL && l->state[i] == GTAVI_DCAT_L_NEW) {
        l->state[i] = GTAVI_DCAT_L_ASKED;
        l->asked[l->asked_n++] = l->keys[i];
      }
    }
  }
  for (uint32_t pass = 0; pass < 2u && l->asked_n < GTAVI_DCAT_LEARN_KEYS; ++pass) {
    const uint8_t from = pass ? GTAVI_DCAT_L_MISSED : GTAVI_DCAT_L_NEW;
    for (uint32_t i = 0; i < l->total && l->asked_n < GTAVI_DCAT_LEARN_KEYS; ++i) {
      if (l->state[i] == from) {
        l->state[i] = pass ? GTAVI_DCAT_L_ASKED2 : GTAVI_DCAT_L_ASKED;
        l->asked[l->asked_n++] = l->keys[i];
      }
    }
  }
  for (uint32_t k = 0; k < l->asked_n; ++k) {
    resp->keys[k] = l->asked[k];
  }
  resp->n = l->asked_n;
  resp->total = l->total;
  resp->learned = l->learned;
  resp->missed = l->missed;
}

void gtavi_dcat_serve(const gtavi_dcat_table* const* tables, uint32_t table_count,
                      const gtavi_dcat_req* req, gtavi_dcat_resp* resp) {
  gtavi_dcat_serve_learned(tables, table_count, 0, req, resp);
}

// Hair is in the wardrobe catalog for its names only and is never offered.
static int row_offered(uint32_t catalog, const gtavi_dcat_row* r) {
  return catalog != GTAVI_DCAT_WARDROBE || !(r->flags & GTAVI_DCAT_F_HAIR);
}

void gtavi_dcat_serve_learned(const gtavi_dcat_table* const* tables, uint32_t table_count,
                              const gtavi_dcat_learned* learned, const gtavi_dcat_req* req,
                              gtavi_dcat_resp* resp) {
  resp->version = GTAVI_DCAT_VERSION;
  resp->status = GTAVI_DCAT_S_OK;
  resp->total = 0;
  resp->n = 0;
  resp->start = req->start;
  resp->reserved = 0;
  if (req->version != GTAVI_DCAT_VERSION) {
    resp->status = GTAVI_DCAT_S_BAD_VERSION;
    return;
  }
  const gtavi_dcat_table* t =
      (req->catalog < table_count && tables) ? tables[req->catalog] : (const gtavi_dcat_table*)0;
  if (!t) {
    resp->status = GTAVI_DCAT_S_NO_CATALOG;
    return;
  }
  if (req->kind == GTAVI_DCAT_KIND_IDS) {
    if (req->group == 0 || req->group > GTAVI_DCAT_IDS) {
      resp->status = GTAVI_DCAT_S_BAD_REQUEST;
      return;
    }
    for (uint32_t k = 0; k < req->group; ++k) {
      uint64_t id = 0;
      for (uint32_t b = 0; b < 8; ++b) {
        id |= (uint64_t)(uint8_t)req->query[k * 8u + b] << (8u * b);
      }
      gtavi_dcat_entry* e = &resp->e[resp->n++];
      e->id = id;
      e->group = GTAVI_DCAT_ALL;
      e->flags = 0;
      dcat_keys_of(e, 0, 0);
      gtavi_dcat_copy(e->name, "");
      for (uint32_t i = 0; id && i < t->count; ++i) {
        if (t->rows[i].id == id) {
          dcat_item(e, t, req->catalog, i);
          resp->total++;
          break;
        }
      }
    }
    if (req->catalog == GTAVI_DCAT_WARDROBE) {
      wardrobe_duplicates(t, resp);
    }
    return;
  }
  // A query must be NUL-terminated inside its field.
  char query[GTAVI_DCAT_QUERY];
  uint32_t ql = 0;
  for (; ql < GTAVI_DCAT_QUERY && req->query[ql]; ++ql) {
    query[ql] = req->query[ql];
  }
  if (ql == GTAVI_DCAT_QUERY) {
    resp->status = GTAVI_DCAT_S_BAD_REQUEST;
    return;
  }
  query[ql] = 0;
  if (req->kind == GTAVI_DCAT_KIND_GROUPS) {
    resp->total = t->group_count;
    for (uint32_t g = req->start; g < t->group_count && resp->n < GTAVI_DCAT_PAGE; ++g) {
      gtavi_dcat_entry* e = &resp->e[resp->n++];
      e->id = g;
      dcat_keys_of(e, 0, 0);
      uint32_t count = 0;
      uint32_t shared = 0xffu;
      for (uint32_t i = 0; i < t->count; ++i) {
        if (t->rows[i].group == g && row_offered(req->catalog, &t->rows[i])) {
          ++count;
          shared &= t->rows[i].flags;
        }
      }
      e->flags = count;
      e->group = count ? shared : 0;
      gtavi_dcat_copy(e->name,
                      req->catalog == GTAVI_DCAT_WARDROBE ? wardrobe_heading(t, g) : t->groups[g]);
    }
    return;
  }
  if (req->kind != GTAVI_DCAT_KIND_ENTRIES ||
      (req->group != GTAVI_DCAT_ALL && req->group >= t->group_count)) {
    resp->status = GTAVI_DCAT_S_BAD_REQUEST;
    return;
  }
  const uint32_t prefer = req->prefer & t->prefer_mask;
  const int wardrobe = req->catalog == GTAVI_DCAT_WARDROBE;
  const uint32_t category = wardrobe && !t->names[0] ? wardrobe_category(query, ql) : 0;
  const uint32_t number = wardrobe && !category ? wardrobe_reference(t, query, ql) : 0;
  // With a preference the table is walked twice, first the preferred rows (and those no preference
  // applies to), then the others. The order is always the same for one `prefer`, so a start index
  // names the same row in every request.
  for (uint32_t i = 0; i < (prefer ? 2u : 1u) * t->count; ++i) {
    const uint32_t index = i % t->count;
    const gtavi_dcat_row* r = &t->rows[index];
    const char* name = t->names + r->name_off;
    const int first = !(r->flags & t->prefer_mask) || (r->flags & prefer);
    if ((prefer && first != (i < t->count)) || !row_offered(req->catalog, r) ||
        (req->group != GTAVI_DCAT_ALL && r->group != req->group)) {
      continue;
    }
    if (number != index + 1 && !gtavi_dcat_contains(name, query) &&
        !(wardrobe && learned && learned_match(learned, t, index, query))) {
      if (!wardrobe || *name) {
        continue;
      }
      const char* heading = wardrobe_heading(t, r->group);
      if (*heading ? !heading_contains(heading, query) : category != r->group + 1u) {
        continue;
      }
    }
    if (resp->total >= req->start && resp->n < GTAVI_DCAT_PAGE) {
      gtavi_dcat_entry* e = &resp->e[resp->n++];
      dcat_item(e, t, req->catalog, index);
    }
    resp->total++;
  }
  if (wardrobe) {
    wardrobe_duplicates(t, resp);
    if (learned && learned->catalog == req->catalog && req->group == GTAVI_DCAT_ALL &&
        ql && !req->start && resp->n) {
      priority_store = learned;
      priority_n = 0;
      for (uint32_t k = 0; k < resp->n; ++k) {
        priority_keys[priority_n++] = resp->e[k].keys.key[0];
        priority_keys[priority_n++] = resp->e[k].keys.key[1];
      }
    }
  }
}
