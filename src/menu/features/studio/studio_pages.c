// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) RaringM
// Player > Character Studio: its pages (read side, Item Registry, apply side, Wardrobe, Saved
// Outfits). The Wardrobe is a view of the catalog browser, and its names come from the name cache
// (menu_pages.c).
#include "menu/features/studio/studio_pages.h"
#include "menu/features/menu_pages.h"
#include "menu/features/studio/studio.h"
#if GTAVI_GAME_TEXT_BAKED
#include "generated/catalog_wardrobe_categories_text.h"  // every heading, shop sections too: private builds
#endif
#include "generated/catalog_wardrobe_categories.h"  // Character Studio headings
#include "menu/core/worker_access.h"
#include "menu/ui/menu_format.h"
#include "menu/ui/menu_slots.h"

// Player > Character Studio, the pages that only read. The game's registry has no names for items
// or categories. Category headings come from a generated table (the game's own word, where one
// matches the hash), item names from the wardrobe catalog the daemon supplies. Only the diagnostic
// Item Registry falls back to a raw id.
//
// What I'm Wearing reads your current look when opened and on Read Again, grouped by category. Item
// Registry browses the game's items by category. Ids: pages 0x3a00..0x3a30, rows 0x0c01..0x0c05.
static gtavi_cs_row s_cs_rows[GTAVI_CS_ROWS];
static uint32_t s_cs_rowcat[GTAVI_CS_ROWS];    // each row's item category (0 = not in the registry)
static uint16_t s_cs_order[GTAVI_CS_ROWS];     // rows: garments, then details
static uint8_t s_cs_cat_ord[GTAVI_CS_ROWS];    // earlier headings with the same name
// Shown rows: 0x8000 | k = a category heading, CS_DISP_DETAILS = the heading over the base details.
static uint16_t s_cs_disp[2 * GTAVI_CS_ROWS + 1];
static int32_t s_cs_disp_n;
static int32_t s_cs_details_from;  // first base detail among s_cs_order (the garments before it)
#define CS_DISP_DETAILS 0xffffu
// Page row carrying "Name unavailable" this frame (-1 none).
static int32_t s_cs_note_row = -1;
static int32_t s_cs_win_lo;                       // page row index of the cached drawn window
static int32_t s_cs_win_n;                        // cached drawn rows (<= GTAVI_SCENE_ROWS)
static uint32_t s_cs_win_item[GTAVI_SCENE_ROWS];  // item id at s_cs_win_lo + i (0 = non-item)
static uint8_t s_cs_win_nth[GTAVI_SCENE_ROWS];    // 1-based duplicate ordinal in drawn window
static int32_t s_cs_n = -1;                     // rows of the last read (-1 = not read yet)
static int32_t s_cs_marks;                      // of them, condition marks (not listed)
static int32_t s_cs_shapes;                     // and body shape settings (not listed)
static int32_t s_cs_shown;                      // listed rows: s_cs_order[0 .. s_cs_shown)
static gtavi_cs_row s_cs_found[GTAVI_CS_ROWS];  // the as-found look (gtavi_cs_as_found)
static uint32_t s_cs_found_cat[GTAVI_CS_ROWS];
static int32_t s_cs_found_n;
static uint32_t s_cs_was[GTAVI_CS_ROWS];  // unambiguous replaced as-found item per row (0 = none)
static int32_t s_cs_result;               // GTAVI_CS_R_* of the last read
static uint32_t s_cs_cats;                // categories among them
static int s_cs_read_char;                // played character at the last read
static uint32_t s_cs_read_actor;          // studio actor key at the last read
static uint32_t s_cs_read_look_end;       // last completed look job's capture at the last read
static uint32_t s_cs_read_subject;
static uint64_t s_cs_read_hash;  // captured rows digest (detects outside look changes)
static unsigned s_cs_next;
static char s_cs_label[4][GTAVI_SCENE_LABEL];
static char s_cs_note[4][16];
static char s_cs_desc[4][128];
static char s_cs_summary[112];
#if GTAVI_WITH_NAMES_RT && !GTAVI_GAME_TEXT_BAKED
// Each heading's ordinal among those its own label reads the same as; s_cs_cat_ord counts by shop
// section, for the shop's words.
static uint8_t s_cs_cat_alt[GTAVI_CS_ROWS];
#endif

// "Item 9df06b83": the translated prefix (when `tr`) and the hash, for what the game gives no name.
static void cs_hash_label(char* out, int cap, const char* prefix, int tr, uint32_t v) {
  gtavi_writer w;
  gtavi_writer_init(&w, out, cap);
  if (tr) {
    gtavi_put_tr(&w, prefix);
  } else {
    gtavi_put(&w, prefix);
  }
  gtavi_put_hex(&w, v, 8, 0);
}
static uint32_t cs_lower_bound(const uint32_t* sorted, uint32_t n, uint32_t cat) {
  uint32_t lo = 0, hi = n;
  while (lo < hi) {
    const uint32_t mid = (lo + hi) / 2u;
    if (sorted[mid] < cat) {
      lo = mid + 1u;
    } else {
      hi = mid;
    }
  }
  return lo;
}
static GTAVI_OUTLINE int cs_listed_in(const uint32_t* sorted, uint32_t n, uint32_t cat) {
  const uint32_t lo = cs_lower_bound(sorted, n, cat);
  return lo < n && sorted[lo] == cat;
}
// Blood, bruises and cuts: the character's condition, kept in the same registry as what they wear.
static int cs_is_condition(uint32_t cat) {
  return cs_listed_in(gtavi_wardrobe_condition, (uint32_t)GTAVI_WARDROBE_CONDITION_COUNT, cat);
}
// Body shape settings: in the registry beside the clothes, but nothing drawn and nothing to wear.
static int cs_is_bodyshape(uint32_t cat) {
  return cs_listed_in(gtavi_wardrobe_bodyshape, (uint32_t)GTAVI_WARDROBE_BODYSHAPE_COUNT, cat);
}
// The character's own base components (head, eyes, teeth and the like), which the game tags with a
// class of their own, apart from what is worn over them.
static int cs_is_detail(uint32_t cat) {
  return cs_listed_in(gtavi_wardrobe_bodypart, (uint32_t)GTAVI_WARDROBE_BODYPART_COUNT, cat);
}
// Rows sort by this: garments, then base details, each by category.
static uint64_t cs_order_key(uint32_t cat) {
  return ((uint64_t)cs_is_detail(cat) << 32) | cat;
}
// "Shoes", or NULL where the game has no word for it. In English: headings are compared by it.
static const char* cs_category_name(uint32_t cat) {
  uint32_t lo = 0, hi = (uint32_t)GTAVI_WARDROBE_CATEGORY_COUNT;
  while (lo < hi) {
    const uint32_t mid = (lo + hi) / 2u;
    if (gtavi_wardrobe_category_hash[mid] < cat) {
      lo = mid + 1u;
    } else {
      hi = mid;
    }
  }
  if (lo < (uint32_t)GTAVI_WARDROBE_CATEGORY_COUNT && gtavi_wardrobe_category_hash[lo] == cat) {
    return gtavi_wardrobe_category_text + gtavi_wardrobe_category_name[lo];
  }
  return 0;
}
// A heading as the menu's language says it. The context is the wardrobe browser's title: "Skirts"
// there are clothes, not the car part.
static const char* cs_heading_word(const char* name) {
  return gtavi_tr_word("Wardrobe", name);
}
#if GTAVI_WITH_NAMES_RT
static uint8_t cs_shop_section(uint32_t cat) {
  const uint32_t n = sizeof(gtavi_wardrobe_shop_hash) / sizeof(gtavi_wardrobe_shop_hash[0]);
  const uint32_t i = cs_lower_bound(gtavi_wardrobe_shop_hash, n, cat);
  return i < n && gtavi_wardrobe_shop_hash[i] == cat ? gtavi_wardrobe_shop_section[i] : 0;
}

// Copy the first level before the second lookup can evict its cache slot.
static void cs_shop_label(void* user, uint8_t section, char* out, int cap, int nth) {
  if (!section || !gtavi_cs_names_enabled(user)) {
    return;
  }
  const uint32_t* keys = gtavi_wardrobe_shop_keys[section];
  const char* first = gtavi_worker_label_text(user, keys[0]);
  if (first) {
    char name[GTAVI_SCENE_LABEL];
    gtavi_writer w;
    gtavi_writer_init(&w, name, (int)sizeof(name));
    gtavi_put(&w, first);
    const char* second = keys[1] ? gtavi_worker_label_text(user, keys[1]) : 0;
    if (!keys[1] || second) {
      if (second) {
        gtavi_put(&w, ": ");
        gtavi_put(&w, second);
      }
      gtavi_name_label(out, cap, name, nth);
      return;
    }
  }
#if !GTAVI_GAME_TEXT_BAKED
  const uint32_t id = gtavi_wardrobe_shop_identifier[section];
  const char* ident = id ? cs_category_name(id) : 0;
  if (ident) {
    gtavi_name_label(out, cap, cs_heading_word(ident), nth);
  }
#endif
}
// A browse group takes the game's words only. Until they come, it keeps the browser's label: its
// identifier, or "Category N" with its catalogue number, which Search finds and which stays the
// same whichever other headings resolve.
static void wr_group_label(uint64_t id, char* out, int cap, void* user) {
  const uint8_t section = id < GTAVI_WARDROBE_BROWSE_GROUPS ? gtavi_wardrobe_group_section[id] : 0;
  if (!section || !gtavi_cs_names_enabled(user)) {
    return;
  }
  const uint32_t* keys = gtavi_wardrobe_shop_keys[section];
  const char* first = gtavi_worker_label_text(user, keys[0]);
  if (!first) {
    return;
  }
  char name[GTAVI_SCENE_LABEL];
  gtavi_writer w;
  gtavi_writer_init(&w, name, (int)sizeof(name));
  gtavi_put(&w, first);  // copied before the second lookup can evict its cache slot
  const char* second = keys[1] ? gtavi_worker_label_text(user, keys[1]) : 0;
  if (keys[1] && !second) {
    return;
  }
  if (second) {
    gtavi_put(&w, ": ");
    gtavi_put(&w, second);
  }
  gtavi_str_copy(out, cap, name);
}
#endif

// Diagnostic Item Registry heading: "Shoes", or "Category 1a2b3c4d" where the game has no word.
static void cs_category_label(char* out, uint32_t cat) {
  const char* name = cs_category_name(cat);
  if (name) {
    gtavi_str_copy(out, 32, cs_heading_word(name));
    return;
  }
  cs_hash_label(out, 32, "Category ", 1, cat);
}
// The browser's "Category N" number of a heading only the shop's text names (0 = none), so a worn
// heading reads what Search finds, whatever else is worn.
static uint32_t cs_numbered_group(uint32_t cat) {
#if !GTAVI_GAME_TEXT_BAKED
  const uint32_t n = (uint32_t)GTAVI_WARDROBE_NUMBERED_COUNT;
  const uint32_t i = cs_lower_bound(gtavi_wardrobe_numbered_hash, n, cat);
  return i < n && gtavi_wardrobe_numbered_hash[i] == cat ? gtavi_wardrobe_numbered_group[i] : 0u;
#else
  (void)cat;
  return 0;
#endif
}
// The fixed N of "Other N" for a category no heading lists: its place in the generated tables
// (0 = a category the catalogue does not hold).
static uint32_t cs_unlisted_number(uint32_t cat) {
  const uint32_t n = (uint32_t)GTAVI_WARDROBE_UNLISTED_COUNT;
  uint32_t i = cs_lower_bound(gtavi_wardrobe_unlisted, n, cat);
  if (i < n && gtavi_wardrobe_unlisted[i] == cat) {
    return i + 1u;
  }
#if !GTAVI_GAME_TEXT_BAKED
  const uint32_t m = (uint32_t)GTAVI_WARDROBE_UNLISTED_TEXT_OFF_COUNT;
  i = cs_lower_bound(gtavi_wardrobe_unlisted_text_off, m, cat);
  if (i < m && gtavi_wardrobe_unlisted_text_off[i] == cat) {
    return n + i + 1u;
  }
#endif
  return 0;
}
// Headings that read the same before any number: the name's offset, a browse number, a fixed
// "Other N", or one key for every category the catalogue does not hold.
static uint16_t cs_heading_key(uint32_t cat) {
  _Static_assert(sizeof(gtavi_wardrobe_category_text) < 0xfe00u,
                 "a name offset is below the other keys");
  _Static_assert(GTAVI_WARDROBE_OTHER_NUMBERED < 0xffu, "an Other number fits below the last key");
  const char* name = cs_category_name(cat);
  if (name) {
    return (uint16_t)(name - gtavi_wardrobe_category_text);
  }
  const uint32_t group = cs_numbered_group(cat);
  return group ? (uint16_t)(0xff00u | group) : (uint16_t)(0xfe00u | cs_unlisted_number(cat));
}
// A category's heading: its name ("Shoes"), "Not in the registry", the browser's "Category 28", or
// "Other 7" for one that no heading lists, with a number fixed by the generated tables. A heading
// that would read the same twice gets " 2". A category the catalogue does not hold is numbered
// after them all.
static void cs_ordinary_category_label(char* out, int cap, uint32_t cat, int32_t nth) {
  if (!cat) {
    gtavi_tr_copy(out, cap, "Not in the registry");
    return;
  }
  const char* name = cs_category_name(cat);
  if (name) {
    gtavi_name_label(out, cap, cs_heading_word(name), nth);
    return;
  }
  const uint32_t group = cs_numbered_group(cat);
  const uint32_t other = group ? 0 : cs_unlisted_number(cat);
  gtavi_writer w;
  gtavi_writer_init(&w, out, cap);
  gtavi_put_tr(&w, group ? "Category " : "Other");
  if (group) {
    gtavi_put_int(&w, (int32_t)group);
    if (nth > 1) {
      gtavi_put(&w, " ");
      gtavi_put_int(&w, nth);
    }
  } else {
    gtavi_put(&w, " ");
    gtavi_put_int(&w, other ? (int32_t)other : (int32_t)GTAVI_WARDROBE_OTHER_NUMBERED + nth);
  }
}
// Diagnostic Item Registry item label: game name, or "Item 9df06b83".
// Peeks only: the page's count asks for the drawn rows (gtavi_names_want_drawn).
static void cs_item_label(char* out, int cap, uint32_t item) {
  const char* name = gtavi_name_peek(GTAVI_DCAT_WARDROBE, item);
  if (name) {
    gtavi_str_copy(out, cap, name);
  } else {
    cs_hash_label(out, cap, "Item ", 1, item);
  }
}
// Keep a complete garment name ahead of its colourway when reserving a suffix.
static int cs_fit_name(char* out, int cap, const char* name, int reserve) {
  int n = 0;
  while (name[n]) {
    ++n;
  }
  int lim = cap - 1 - reserve;
  if (lim < 0) {
    lim = 0;
  }
  if (n > lim) {
    int cut = lim;
    while (cut > 0 && !(name[cut] == ',' && name[cut + 1] == ' ')) {
      --cut;
    }
    n = cut > 0 ? cut : lim;
  }
  const int o = gtavi_str_copy(out, n + 1, name);
  return o;
}
static void cs_fit_label(char* out, int cap, const char* name, int nth, uint32_t number) {
  if (!out || cap <= 0) {
    return;
  }
  if (!number && nth <= 1) {
    cs_fit_name(out, cap, name, 0);
    return;
  }
  char suffix[16];
  gtavi_writer w;
  gtavi_writer_init(&w, suffix, (int)sizeof(suffix));
  if (nth > 1) {
    gtavi_put(&w, " ");
    gtavi_put_int(&w, nth);
  }
  if (number) {
    gtavi_put(&w, " #");
    gtavi_put_uint(&w, number, 0);
  }
  const int o = cs_fit_name(out, cap, name, (int)w.len);
  if (o + w.len < cap) {
    gtavi_str_copy(out + o, cap - o, suffix);
  }
}
// Ordinary UI item fallback: "Item 1" / "Objeto 1" (no hex; stable ordinal across late resolution).
static void cs_ordinal_item_label(char* out, int cap, int32_t ordinal) {
  gtavi_writer w;
  gtavi_writer_init(&w, out, cap);
  gtavi_put_tr(&w, "Item ");
  gtavi_put_int(&w, ordinal);
}
static int cs_name_pending(const void* user, const gtavi_name_slot* slot) {
  return !gtavi_dcat_unavailable(user) &&
         (!slot || slot->state == GTAVI_NAME_WANTED || slot->state == GTAVI_NAME_ASKED);
}
// Only a listed reply gives the number Search and Favorites use. A recycled slot may still
// hold the previous item's number while its new request is pending or after an unlisted reply.
static int cs_listed_item_label(char* out, int cap, const gtavi_name_slot* slot, int nth) {
  if (slot && slot->state == GTAVI_NAME_NAMED) {
    cs_fit_label(out, cap, slot->name, nth, slot->wardrobe_number);
    return 1;
  }
  if (slot && slot->state == GTAVI_NAME_UNNAMED && slot->wardrobe_number) {
    cs_ordinal_item_label(out, cap, slot->wardrobe_number);
    return 1;
  }
  return 0;
}
static void cs_wearing_item_label(char* out, int cap, const void* user, uint32_t item,
                                  int32_t ordinal, int nth) {
  const gtavi_name_slot* slot = gtavi_name_find(GTAVI_DCAT_WARDROBE, item);
  if (!cs_listed_item_label(out, cap, slot, nth)) {
    gtavi_writer w;
    gtavi_writer_init(&w, out, cap);
    gtavi_put_tr(&w, cs_name_pending(user, slot) ? "Loading" : "Unnamed");
    gtavi_put(&w, " ");
    gtavi_put_int(&w, ordinal);
  }
}
static void cs_wearing_clear(int32_t result) {
  s_cs_result = result;
  s_cs_n = 0;
  s_cs_marks = 0;
  s_cs_shapes = 0;
  s_cs_shown = 0;
  s_cs_found_n = 0;
  s_cs_disp_n = 0;
  s_cs_details_from = 0;
  s_cs_win_n = 0;
  s_cs_cats = 0;
  s_cs_read_hash = 0;
  for (int i = 0; i < (int)GTAVI_CS_ROWS; ++i) {
    s_cs_was[i] = 0;
  }
}
// Match a changed item to its replaced as-found item only when one item left and one new item
// entered the same known category; never guess when unchanged, truncated, unknown or ambiguous.
static void cs_compute_was(void) {
  uint8_t found_used[GTAVI_CS_ROWS];
  for (int i = 0; i < s_cs_shown;) {
    const uint32_t cat = s_cs_rowcat[s_cs_order[i]];
    int end = i + 1;
    while (end < s_cs_shown && s_cs_rowcat[s_cs_order[end]] == cat) {
      ++end;
    }
    if (cat) {
      for (int32_t f = 0; f < s_cs_found_n; ++f) {
        found_used[f] = 0;
      }
      int added_n = 0;
      uint16_t added_row = 0;
      for (int j = i; j < end; ++j) {
        const uint16_t row = s_cs_order[j];
        const uint32_t item = s_cs_rows[row].item;
        int matched = 0;
        for (int32_t f = 0; f < s_cs_found_n; ++f) {
          if (!found_used[f] && s_cs_found_cat[f] == cat && s_cs_found[f].item == item) {
            found_used[f] = 1;
            matched = 1;
            break;
          }
        }
        if (!matched) {
          ++added_n;
          added_row = row;
        }
      }
      int removed_n = 0;
      uint32_t removed_item = 0;
      for (int32_t f = 0; f < s_cs_found_n; ++f) {
        if (!found_used[f] && s_cs_found_cat[f] == cat) {
          ++removed_n;
          removed_item = s_cs_found[f].item;
        }
      }
      if (added_n == 1 && removed_n == 1 && s_cs_rows[added_row].item && removed_item &&
          s_cs_rows[added_row].item != removed_item) {
        int dup = 0;
        for (int32_t f = 0; f < s_cs_found_n && !dup; ++f) {
          dup = s_cs_found_cat[f] == cat && s_cs_found[f].item == s_cs_rows[added_row].item;
        }
        for (int j = i; j < end && !dup; ++j) {
          dup = s_cs_rows[s_cs_order[j]].item == removed_item;
        }
        if (!dup) {
          s_cs_was[added_row] = removed_item;
        }
      }
    }
    i = end;
  }
}
static void cs_read_stamp(const void* user) {
  s_cs_read_char = gtavi_player_character((const gtavi_worker_mem*)user);
  s_cs_read_actor = gtavi_cs_character((const gtavi_worker_mem*)user);
  s_cs_read_subject = gtavi_cs_subject_generation(user);
  (void)gtavi_studio_captures(user, &s_cs_read_look_end);
}
static int cs_wearing_stale(const void* user) {
  uint32_t look_end = 0;
  (void)gtavi_studio_captures(user, &look_end);
  return gtavi_player_character((const gtavi_worker_mem*)user) != s_cs_read_char ||
         gtavi_cs_character((const gtavi_worker_mem*)user) != s_cs_read_actor ||
         gtavi_cs_subject_generation(user) != s_cs_read_subject || look_end != s_cs_read_look_end;
}
static void cs_read(void* user) {
  // Mode 2 (both entry classes): the whole outfit, like the as-found record it is compared with;
  // mode 0 omits every unflagged garment.
  const int32_t r = gtavi_cs_subject_generation(user) ? gtavi_cs_capture(user, 0, GTAVI_CS_LOOK_ALL)
                                                      : GTAVI_CS_R_NO_SUBJECT;
  cs_wearing_clear(r);
  cs_read_stamp(user);
  if (r != GTAVI_CS_R_OK) {
    return;
  }
  const int n = gtavi_cs_rows(user, s_cs_rows, (int)GTAVI_CS_ROWS);
  s_cs_n = n;
  uint64_t hash = 14695981039346656037ull;
  for (int i = 0; i < n; ++i) {
    hash = (hash ^ s_cs_rows[i].item) * 1099511628211ull;
    hash = (hash ^ s_cs_rows[i].state) * 1099511628211ull;
    gtavi_cs_item it;
    s_cs_rowcat[i] = gtavi_cs_lookup(user, s_cs_rows[i].item, &it) ? it.category : 0u;
    if (cs_is_condition(s_cs_rowcat[i])) {
      ++s_cs_marks;
      continue;
    }
    if (cs_is_bodyshape(s_cs_rowcat[i])) {
      ++s_cs_shapes;
      continue;
    }
    // Insertion sort by (base detail, category, item): at most 256 rows, once a read.
    uint16_t k = (uint16_t)i;
    const uint64_t key = cs_order_key(s_cs_rowcat[k]);
    int j = s_cs_shown++;
    while (j > 0) {
      const uint16_t prev = s_cs_order[j - 1];
      const uint64_t prev_key = cs_order_key(s_cs_rowcat[prev]);
      if (prev_key < key || (prev_key == key && s_cs_rows[prev].item <= s_cs_rows[k].item)) {
        break;
      }
      s_cs_order[j] = prev;
      --j;
    }
    s_cs_order[j] = k;
  }
  s_cs_read_hash = hash;
  // Compare against the as-found look only when the captured look is complete and the sampled
  // studio actor agrees with the played character.
  if (gtavi_cs_rows_total(user) == (uint32_t)n && s_cs_read_actor != GTAVI_CHAR_ANY &&
      (s_cs_read_char == GTAVI_CHAR_ANY || (uint32_t)s_cs_read_char == s_cs_read_actor)) {
    gtavi_cs_clothes_seen(user);
    s_cs_found_n = gtavi_cs_as_found(user, s_cs_found, (int)GTAVI_CS_ROWS);
    for (int32_t i = 0; i < s_cs_found_n; ++i) {
      gtavi_cs_item it;
      s_cs_found_cat[i] = gtavi_cs_lookup(user, s_cs_found[i].item, &it) ? it.category : 0u;
    }
    if (s_cs_found_n > 0) {
      cs_compute_was();
    }
  }
  _Static_assert(GTAVI_CS_ROWS <= 256u, "heading ordinal fits in uint8_t");
  // A heading's number counts the earlier headings that read the same, so it moves only when one of
  // those comes or goes. Different category hashes can share a string in the generated name pool.
  uint16_t headings[GTAVI_CS_ROWS];
#if GTAVI_WITH_NAMES_RT && !GTAVI_GAME_TEXT_BAKED
  // The shop's words count by section. Different placements can share one heading.
  uint8_t shop_seen[sizeof(gtavi_wardrobe_shop_keys) / sizeof(gtavi_wardrobe_shop_keys[0])] = {0};
#endif
  int named = 0;
  s_cs_details_from = s_cs_shown;
  for (int i = 0; i < s_cs_shown; ++i) {
    if (s_cs_details_from == s_cs_shown && cs_is_detail(s_cs_rowcat[s_cs_order[i]])) {
      s_cs_details_from = i;
      s_cs_disp[s_cs_disp_n++] = CS_DISP_DETAILS;
    }
    if (!i || s_cs_rowcat[s_cs_order[i]] != s_cs_rowcat[s_cs_order[i - 1]]) {
      const uint32_t cat = s_cs_rowcat[s_cs_order[i]];
      if (cat) {
        const uint16_t key = cs_heading_key(cat);
        uint8_t earlier = 0;
        for (int j = 0; j < named; ++j) {
          earlier += headings[j] == key;
        }
        headings[named++] = key;
        s_cs_cat_ord[i] = earlier;
#if GTAVI_WITH_NAMES_RT && !GTAVI_GAME_TEXT_BAKED
        s_cs_cat_alt[i] = earlier;
        const uint8_t section = gtavi_cs_names_enabled(user) ? cs_shop_section(cat) : 0;
        if (section) {
          s_cs_cat_ord[i] = shop_seen[section]++;
        }
#endif
      }
      s_cs_disp[s_cs_disp_n++] = (uint16_t)(0x8000u | (uint32_t)i);
      ++s_cs_cats;
    }
    s_cs_disp[s_cs_disp_n++] = (uint16_t)i;
  }
}
static void cs_read_again(int row, int32_t v, void* user) {
  (void)row;
  (void)v;
  cs_read(user);
}
static void cs_read_op(const gtavi_menu_item* it, gtavi_op_state* out, void* user) {
  (void)it;
  (void)user;
  if (s_cs_n < 0) {
    return;
  }
  out->status = s_cs_result == GTAVI_CS_R_OK ? GTAVI_STATUS_DONE : GTAVI_STATUS_FAILED;
  out->text = s_cs_result == GTAVI_CS_R_OK            ? "Look read"
              : s_cs_result == GTAVI_CS_R_NO_SUBJECT  ? "No character to read"
              : s_cs_result == GTAVI_CS_R_ALLOC       ? "The game had no room to read it now"
              : s_cs_result == GTAVI_CS_R_UNAVAILABLE ? "Not in this build"
                                                      : "The look could not be read";
}
static const char* cs_summary_desc(const gtavi_menu_item* it, void* user) {
  (void)it;
  if (s_cs_n < 0 || s_cs_result != GTAVI_CS_R_OK) {
    return 0;
  }
  const uint32_t total = gtavi_cs_rows_total(user);
  const gtavi_arg a[5] = {GTAVI_ARG_INT(s_cs_shown), GTAVI_ARG_INT((int32_t)s_cs_cats),
                          GTAVI_ARG_INT(s_cs_marks), GTAVI_ARG_INT(s_cs_shapes),
                          GTAVI_ARG_INT((int32_t)total)};
  gtavi_writer w;
  gtavi_writer_init(&w, s_cs_summary, (int)sizeof(s_cs_summary));
  gtavi_put_fmt(&w, "{0} items in {1} categories", a, 2);
  if (s_cs_marks) {
    gtavi_put_fmt(&w, s_cs_marks == 1 ? ", {0} mark not listed" : ", {0} marks not listed", a + 2,
                  1);
  }
  if (s_cs_shapes) {
    gtavi_put_fmt(&w,
                  s_cs_shapes == 1 ? ", {0} body shape setting not listed"
                                   : ", {0} body shape settings not listed",
                  a + 3, 1);
  }
  if (total > (uint32_t)s_cs_n) {
    gtavi_put_fmt(&w, " (of {0})", a + 4, 1);
  }
  gtavi_put(&w, ".");
  return s_cs_summary;
}
static const gtavi_menu_item k_cs_read = {GTAVI_ACTION_F("Read Again", cs_read_again),
                                          .id = 0x0c01,
                                          .verb = "Read",
                                          .flags = GTAVI_ITEM_NO_PIN,
                                          .unavailable = gtavi_cs_unavailable,
                                          .op = cs_read_op,
                                          .describe = cs_summary_desc,
                                          .desc = "Reads what you are wearing now."};
// The rings' labels are the game's names, or text already in the menu's language.
#define CS_SEC_ROW {GTAVI_SECTION_F(""), .flags = GTAVI_ITEM_VERBATIM}
static gtavi_menu_item s_cs_sec_ring[4] = {CS_SEC_ROW, CS_SEC_ROW, CS_SEC_ROW, CS_SEC_ROW};
#define CS_INFO_ROW         \
  {.kind = GTAVI_ITEM_INFO, \
   .flags = GTAVI_ITEM_SELECTABLE | GTAVI_ITEM_NO_PIN | GTAVI_ITEM_VERBATIM}
static gtavi_menu_item s_cs_info_ring[4] = {CS_INFO_ROW, CS_INFO_ROW, CS_INFO_ROW, CS_INFO_ROW};
// Ordinary UI state label (no hex): "Base", "State N" when the registry lists the state (on the
// item or its inherited parent), else "Unknown". Sets *is_word = 1 for untranslated dictionary
// keys.
static const char* cs_ordinary_state_text(char* buf, int cap, void* user, uint32_t item,
                                          uint32_t state, int* is_word, int32_t* total) {
  // A child with no states of its own must use the same record for its ordinal and count.
  if (total || state != GTAVI_CS_STATE_BASE) {
    gtavi_cs_item info;
    const int known = gtavi_cs_lookup(user, item, &info);
    if (known && !info.states && info.parent) {
      gtavi_cs_item parent;
      if (gtavi_cs_lookup(user, info.parent, &parent)) {
        info = parent;
        item = parent.id;
      }
    }
    if (total) {
      *total = known ? (int32_t)info.states : -1;
    }
  }
  if (state == GTAVI_CS_STATE_BASE) {
    if (is_word) {
      *is_word = 1;
    }
    return "Base";
  }
  uint32_t states[16];
  const int n = gtavi_cs_item_states(user, item, states, 16);
  for (int i = 0; i < n; ++i) {
    if (states[i] == state) {
      gtavi_writer w;
      gtavi_writer_init(&w, buf, cap);
      const gtavi_arg a = GTAVI_ARG_INT(i + 1);
      gtavi_put_fmt(&w, "State {0}", &a, 1);
      if (is_word) {
        *is_word = 0;
      }
      return buf;
    }
  }
  if (is_word) {
    *is_word = 1;
  }
  return "Unknown";
}
static gtavi_menu_page g_cs_wearing_page;
static void cs_wearing_open(const gtavi_menu_item* from, void* user) {
  const int had = s_cs_n >= 0;
  const int32_t prev_res = s_cs_result;
  const int32_t prev_n = s_cs_n;
  const uint64_t prev_hash = s_cs_read_hash;
  const int stale = had && cs_wearing_stale(user);
  gtavi_names_retry();
  if (gtavi_cs_unavailable(user)) {
    cs_wearing_clear(GTAVI_CS_R_UNAVAILABLE);
    cs_read_stamp(user);
  } else {
    cs_read(user);  // a fresh read each visit
  }
  if (had && from && from->child == &g_cs_wearing_page &&
      (stale || prev_res != s_cs_result || prev_n != s_cs_n || prev_hash != s_cs_read_hash)) {
    gtavi_menu_reset_memo(&gtavi_core_of(user)->state, from, 0);
  }
}
static int cs_wearing_ids(int32_t first, int count, uint64_t* out, void* user) {
  (void)user;
  const gtavi_name_slot* slots[GTAVI_SCENE_ROWS];
  const int lim = count > GTAVI_SCENE_ROWS ? GTAVI_SCENE_ROWS : count;
  s_cs_win_lo = first;
  s_cs_win_n = lim;
  for (int k = 0; k < count; ++k) {  // Read Again and headings have no id
    const int32_t r = first + k;
    const uint32_t item = (r < 1 || r > s_cs_disp_n || (s_cs_disp[r - 1] & 0x8000u))
                              ? 0u
                              : s_cs_rows[s_cs_order[s_cs_disp[r - 1] & 0x7fffu]].item;
    out[k] = item;
    if (k < lim) {
      s_cs_win_item[k] = item;
      const gtavi_name_slot* slot = item ? gtavi_name_find(GTAVI_DCAT_WARDROBE, item) : 0;
      slots[k] = slot && slot->state == GTAVI_NAME_NAMED ? slot : 0;
      uint8_t nth = 1u;
      // Distinct numbers separate names, but one item can recur in two states.
      if (slots[k]) {
        for (int p = 0; p < k; ++p) {
          if (slots[p] && slots[p]->wardrobe_number == slots[k]->wardrobe_number &&
              gtavi_name_same(slots[p]->name, slots[k]->name)) {
            ++nth;
          }
        }
      }
      s_cs_win_nth[k] = nth;
    }
  }
  return count;
}
// A heading per category and the worn items under it, in display order (s_cs_disp).
static int32_t cs_disp_count(void* user) {
  (void)user;
  return s_cs_disp_n;
}
// A worn item whose name is settled as missing (not still being asked); call it for names-window
// rows only, whose slots are resident.
static int cs_item_nameless(const void* user, uint32_t item) {
  const gtavi_name_slot* slot = gtavi_name_find(GTAVI_DCAT_WARDROBE, item);
  return (!slot || slot->state != GTAVI_NAME_NAMED) && !cs_name_pending(user, slot);
}
static const gtavi_menu_item* cs_disp_row(int32_t r, void* user) {
  const uint16_t d = s_cs_disp[r];
  const unsigned k = s_cs_next++ & 3u;
  const uint16_t pos = d == CS_DISP_DETAILS ? (uint16_t)s_cs_details_from : (uint16_t)(d & 0x7fffu);
  const uint16_t row = s_cs_order[pos];
  const uint32_t cat = s_cs_rowcat[row];
  if (d & 0x8000u) {
    gtavi_menu_item* it = &s_cs_sec_ring[k];
    if (d == CS_DISP_DETAILS) {  // not a category: no hash stands for it
      gtavi_tr_copy(s_cs_label[k], GTAVI_SCENE_LABEL, "Character details");
      it->label = s_cs_label[k];
      return it;
    }
#if GTAVI_WITH_NAMES_RT && !GTAVI_GAME_TEXT_BAKED
    cs_ordinary_category_label(s_cs_label[k], 32, cat, (int32_t)s_cs_cat_alt[pos] + 1);
#else
    cs_ordinary_category_label(s_cs_label[k], 32, cat, (int32_t)s_cs_cat_ord[pos] + 1);
#endif
#if GTAVI_WITH_NAMES_RT
    cs_shop_label(user, cs_shop_section(cat), s_cs_label[k], GTAVI_SCENE_LABEL,
                  s_cs_cat_ord[pos] + 1);
#endif
    it->label = s_cs_label[k];
    return it;
  }
  gtavi_menu_item* it = &s_cs_info_ring[k];
  int dup_nth = 1;
  const int32_t wi = (r + 1) - s_cs_win_lo;
  if (wi >= 0 && wi < s_cs_win_n && s_cs_win_item[wi] == s_cs_rows[row].item) {
    dup_nth = (int)s_cs_win_nth[wi];
  }
  // Only placeholders use a local number, counted inside the item's own heading.
  int first = pos;
  while (first > 0 && s_cs_rowcat[s_cs_order[first - 1]] == cat) {
    --first;
  }
  cs_wearing_item_label(s_cs_label[k], GTAVI_SCENE_LABEL, user, s_cs_rows[row].item,
                        (int32_t)(pos - first) + 1, dup_nth);
  it->label = s_cs_label[k];
  int32_t total;
  it->note = cs_ordinary_state_text(s_cs_note[k], (int)sizeof(s_cs_note[k]), user,
                                    s_cs_rows[row].item, s_cs_rows[row].state, 0, &total);
  it->id = 0x00c10000u + (uint32_t)row;
  gtavi_writer w;
  gtavi_writer_init(&w, s_cs_desc[k], (int)sizeof(s_cs_desc[k]));
  if (total >= 0) {
    const gtavi_arg a = GTAVI_ARG_INT(total);
    gtavi_put_fmt(&w, total == 1 ? "{0} state" : "{0} states", &a, 1);
    gtavi_put(&w, ".");
    if (s_cs_was[row]) {
      const gtavi_name_slot* slot = gtavi_name_find(GTAVI_DCAT_WARDROBE, s_cs_was[row]);
      char prev[GTAVI_SCENE_LABEL];
      if (cs_listed_item_label(prev, (int)sizeof(prev), slot, 1)) {
        const gtavi_arg wa = gtavi_arg_raw(prev, GTAVI_RAW_DISPLAY_NAME);
        gtavi_put_fmt(&w, " Was: {0}.", &wa, 1);
      } else {
        const int pending = cs_name_pending(user, slot);
        const gtavi_arg wa = GTAVI_ARG_WORD(pending ? "Loading" : "Unknown");
        gtavi_put_fmt(&w, " Was: {0}.", &wa, 1);
      }
    }
  } else {
    gtavi_put_tr(&w, "Not found in the item registry.");
  }
  if (s_cs_note_row == r + 1) {
    gtavi_put(&w, " ");
    gtavi_put_tr(&w, "Name unavailable.");
  }
  it->desc = s_cs_desc[k];
  return it;
}
static const gtavi_slot k_cs_wearing_slots[] = {
    {.item = &k_cs_read},
    {.count = cs_disp_count, .row = cs_disp_row},
};
static int32_t cs_wearing_count(void* user) {
  const gtavi_menu_state* st = &gtavi_core_of(user)->state;
  const int open = st->open && st->depth > 0 && st->stack[st->depth - 1].page == &g_cs_wearing_page;
  if (gtavi_cs_unavailable(user)) {
    if (s_cs_disp_n > 0 || (s_cs_n >= 0 && s_cs_result != GTAVI_CS_R_UNAVAILABLE)) {
      cs_wearing_clear(GTAVI_CS_R_UNAVAILABLE);
      cs_read_stamp(user);
    }
  } else if (open && s_cs_n >= 0 &&
             (s_cs_result == GTAVI_CS_R_UNAVAILABLE || cs_wearing_stale(user))) {
    cs_read(user);
  }
  gtavi_names_service(user);
  const int32_t n = gtavi_slots_count(k_cs_wearing_slots, GTAVI_SLOT_N(k_cs_wearing_slots), user);
  s_cs_win_n = 0;
  gtavi_names_want_drawn(st, &g_cs_wearing_page, n, GTAVI_DCAT_WARDROBE, cs_wearing_ids, user);
  // The page's one "Name unavailable" stands on the first drawn item whose name is known to be
  // missing. Only rows that are both drawn and in the window of requested names are judged; the
  // scene's scroll can start above that window, where a cache slot may be stale.
  s_cs_note_row = -1;
  if (open && s_cs_win_n > 0) {
    int32_t vis = gtavi_core_of(user)->theme.visible_rows;
    vis = vis < 1 ? 1 : vis > GTAVI_SCENE_ROWS ? GTAVI_SCENE_ROWS : vis;
    int32_t first = st->stack[st->depth - 1].scroll;
    first = first > n - vis ? n - vis : first;
    first = first < 0 ? 0 : first;
    for (int k = 0; k < s_cs_win_n && s_cs_note_row < 0; ++k) {
      const int32_t row = s_cs_win_lo + k;
      if (row >= first && row < first + vis && s_cs_win_item[k] &&
          cs_item_nameless(user, s_cs_win_item[k])) {
        s_cs_note_row = row;
      }
    }
  }
  if (open) {
    const int32_t sel = st->stack[st->depth - 1].selected;
    if (sel >= 1 && sel <= s_cs_disp_n && !(s_cs_disp[sel - 1] & 0x8000u)) {
      const uint32_t prev = s_cs_was[s_cs_order[s_cs_disp[sel - 1] & 0x7fffu]];
      if (prev) {
        (void)gtavi_name_of(GTAVI_DCAT_WARDROBE, prev);
      }
    }
  }
  return n;
}
static const gtavi_menu_item* cs_wearing_row(int32_t r, void* user) {
  return gtavi_slots_row(k_cs_wearing_slots, GTAVI_SLOT_N(k_cs_wearing_slots), r, user);
}
// The "n / total" counter counts Read Again and the worn items, never category headings.
static int32_t cs_wearing_ordinal(int32_t row, int32_t* total, void* user) {
  (void)user;
  *total = 1 + s_cs_shown;
  if (row <= 0) {
    return 1;
  }
  if (row > s_cs_disp_n) {
    return 1 + s_cs_shown;
  }
  const uint16_t d = s_cs_disp[row - 1];
  const int32_t pos = d == CS_DISP_DETAILS ? s_cs_details_from : (int32_t)(d & 0x7fffu);
  return (d & 0x8000u) ? (1 + pos) : (2 + pos);
}
static gtavi_menu_page g_cs_wearing_page = {.title = "What I'm Wearing",
                                            .crumb = "Wearing",
                                            .id = 0x3a10,
                                            .on_open = cs_wearing_open,
                                            .count = cs_wearing_count,
                                            .row = cs_wearing_row,
                                            .ordinal = cs_wearing_ordinal};

// --- Item Registry: the census, its categories, a category's items (read page by page).
static gtavi_cs_census s_cs_census;
static uint32_t s_cs_open_cat, s_cs_open_count;
static void cs_registry_open(const gtavi_menu_item* from, void* user) {
  (void)from;
  if (!gtavi_cs_census_get(user, &s_cs_census)) {
    s_cs_census.ready = 0;
  }
}
static int cs_items_text(int32_t v, char* buf, int cap, void* user) {
  (void)v;
  (void)user;
  if (!s_cs_census.ready) {
    return gtavi_tr_copy(buf, cap, "Not readable");
  }
  gtavi_writer w;
  gtavi_writer_init(&w, buf, cap);
  gtavi_put_int(&w, (int32_t)s_cs_census.items);
  return 1;
}
static const gtavi_menu_item k_cs_census = {
    GTAVI_INFO_F("Items", 0, cs_items_text), .id = 0x0c03,
    .flags = GTAVI_ITEM_SELECTABLE | GTAVI_ITEM_NO_PIN,
    .desc =
        "Every appearance item the game registers, by category. Names are the game's own; an "
        "item or category it names nowhere shows its id."};
static void cs_items_open(const gtavi_menu_item* from, void* user) {
  gtavi_names_retry();
  const uint32_t i = (from && from->id >= 0x00c20000u) ? from->id - 0x00c20000u : 0xffffffffu;
  if (!gtavi_cs_category(user, i, &s_cs_open_cat, &s_cs_open_count)) {
    s_cs_open_cat = 0;
    s_cs_open_count = 0;
  }
}
static int cs_items_ids(int32_t first, int count, uint64_t* out, void* user) {
  gtavi_cs_item items[GTAVI_SCENE_ROWS];  // one registry walk for the whole window
  const int n = gtavi_cs_items(user, s_cs_open_cat, (uint32_t)first, items, count);
  for (int k = 0; k < n; ++k) {
    out[k] = items[k].id;
  }
  return n;
}
static gtavi_menu_page g_cs_items_page;
static int32_t cs_items_count(void* user) {
  gtavi_names_service(user);
  gtavi_names_want_drawn(&gtavi_core_of(user)->state, &g_cs_items_page, (int32_t)s_cs_open_count,
                         GTAVI_DCAT_WARDROBE, cs_items_ids, user);
  return (int32_t)s_cs_open_count;
}
// --- Changing the look (only in the build that can apply): Try On an item in its base state,
// Restore As Found, and an identity round-trip. Each result shows on the row that asked. The look's
// status (ours on, as found kept, restore unverified, a job running) comes from the worker's
// gtavi_cs_look_flags.
enum { CS_REQ_NONE = 0, CS_REQ_TRY, CS_REQ_RESTORE, CS_REQ_IDENTITY };
static int32_t s_cs_req;        // the kind of the last request the menu made
static uint32_t s_cs_req_item;  // its item (Try On)
static uint32_t s_cs_req_run;   // the worker's job it started (cs_ap_runs); 0 = none
// The worker's current job is the one the studio page asked for, of the kind it asked: a restore
// Turn Off All starts, or another page's apply, is another job.
static int cs_req_owns(const void* user, int32_t req) {
  const uint32_t kind = req == CS_REQ_RESTORE ? GTAVI_CS_AP_K_RESTORE : GTAVI_CS_AP_K_APPLY;
  uint32_t now = 0;
  return s_cs_req == req && s_cs_req_run && gtavi_studio_apply_runs(user, &now) == s_cs_req_run &&
         now == kind;
}
// Why a look row cannot start a job now: the last one is still being cleaned up, or another row's
// job runs. The row that asked gets no reason, because a reason would replace its failure text in
// the description. Its Cross starts nothing anyway: the worker refuses a job while one is being
// cleaned up.
static const char* cs_job_reason(const void* user, int own) {
  const uint32_t f = gtavi_cs_look_flags(user);
  if (f & GTAVI_CS_LOOK_F_DRAIN) {
    return own ? 0 : "Cleaning up the last look change";
  }
  return (f & GTAVI_CS_LOOK_F_BUSY) && !own ? "Another look change is under way" : 0;
}
// A look job cancelled by a character change can lock its own row for the whole receipt: keep its
// recent result in place of the lock (as of_wear_reason does), except during a release wait.
static const char* cs_row_reason(const void* user, int own, const char* why) {
  why = why ? why : cs_job_reason(user, own);
  if (!why || !own || gtavi_cs_look_release_reason(user)) {
    return why;
  }
  gtavi_op_state o;
  gtavi_cs_apply_op((void*)user, &o);
  return o.status == GTAVI_STATUS_CANCELLED ? o.text : why;
}
typedef struct {
  int changed, kept, unresolved, busy, game_changed, other;
} cs_look_status;
static cs_look_status cs_look(const void* user) {
  const uint32_t f = gtavi_cs_look_flags(user);
  const cs_look_status st = {
      (f & GTAVI_CS_LOOK_F_CHANGED) != 0,      (f & GTAVI_CS_LOOK_F_KEPT) != 0,
      (f & GTAVI_CS_LOOK_F_UNRESOLVED) != 0,   (f & GTAVI_CS_LOOK_F_BUSY) != 0,
      (f & GTAVI_CS_LOOK_F_GAME_CHANGED) != 0, (f & GTAVI_CS_LOOK_F_OTHER) != 0};
  return st;
}
static void cs_try(int row, int32_t v, void* user) {
  (void)v;
  gtavi_cs_item item;
  if (row < 0 || gtavi_cs_items(user, s_cs_open_cat, (uint32_t)row, &item, 1) != 1) {
    return;
  }
  // The item's default state (BASE when it offers it, else its first own state; many items lack
  // BASE): looked up on Cross only, since it walks the registry.
  const uint64_t d =
      (uint64_t)item.id | ((uint64_t)gtavi_cs_item_default_state(user, item.id) << 32);
  if (gtavi_cs_try_on(user, &d, 1)) {
    s_cs_req = CS_REQ_TRY;
    s_cs_req_item = item.id;
    s_cs_req_run = gtavi_studio_apply_runs(user, 0);
  }
}
static void cs_try_op(const gtavi_menu_item* it, gtavi_op_state* out, void* user) {
  if (cs_req_owns(user, CS_REQ_TRY) && it->id == s_cs_req_item) {
    gtavi_cs_apply_op(user, out);
  }
}
static const char* cs_try_reason(const gtavi_menu_item* it, void* user) {
  return cs_row_reason(user, cs_req_owns(user, CS_REQ_TRY) && it->id == s_cs_req_item,
                       gtavi_cs_try_on_unavailable(user));
}
#define CS_TRY_ROW                                                                                 \
  {GTAVI_ACTION_F("", cs_try), .flags = GTAVI_ITEM_NO_PIN | GTAVI_ITEM_VERBATIM, .verb = "Try On", \
   .reason = cs_try_reason, .op = cs_try_op}
static gtavi_menu_item s_cs_try_ring[4] = {CS_TRY_ROW, CS_TRY_ROW, CS_TRY_ROW, CS_TRY_ROW};
static const gtavi_menu_item* cs_items_row(int32_t r, void* user) {
  const unsigned k = s_cs_next++ & 3u;
  gtavi_cs_item item;
  if (r < 0 || gtavi_cs_items(user, s_cs_open_cat, (uint32_t)r, &item, 1) != 1) {
    gtavi_menu_item* it = &s_cs_info_ring[k];
    gtavi_tr_copy(s_cs_label[k], 32, "Not readable now");
    it->label = s_cs_label[k];
    it->note = 0;
    it->desc = 0;
    return it;
  }
  gtavi_menu_item* it = &s_cs_try_ring[k];
  cs_item_label(s_cs_label[k], GTAVI_SCENE_LABEL, item.id);
  it->label = s_cs_label[k];
  gtavi_writer w;
  gtavi_writer_init(&w, s_cs_note[k], (int)sizeof(s_cs_note[k]));
  const gtavi_arg a[1] = {GTAVI_ARG_INT((int32_t)item.states)};
  gtavi_put_fmt(&w, item.states == 1 ? "{0} state" : "{0} states", a, 1);
  it->note = s_cs_note[k];
  it->id = item.id;
  it->desc =
      "Cross tries it on in its default state. Keeps this character's original. Use Restore As "
      "Found before saving. Turn Off All Features can also put it back.";
  return it;
}
static gtavi_menu_page g_cs_items_page = {.title = "Items",
                                          .crumb = "Items",
                                          .id = 0x3a30,
                                          .on_open = cs_items_open,
                                          .count = cs_items_count,
                                          .row = cs_items_row};
#define CS_CAT_ROW \
  {GTAVI_SUBMENU_F("", &g_cs_items_page), .flags = GTAVI_ITEM_NO_PIN | GTAVI_ITEM_VERBATIM}
static gtavi_menu_item s_cs_cat_ring[4] = {CS_CAT_ROW, CS_CAT_ROW, CS_CAT_ROW, CS_CAT_ROW};
static int32_t cs_registry_count(void* user) {
  (void)user;
  return 1 + (s_cs_census.ready ? (int32_t)s_cs_census.categories : 0);
}
static const gtavi_menu_item* cs_registry_row(int32_t r, void* user) {
  if (r == 0) {
    return &k_cs_census;
  }
  uint32_t cat = 0, count = 0;
  const unsigned k = s_cs_next++ & 3u;
  gtavi_menu_item* it = &s_cs_cat_ring[k];
  if (!gtavi_cs_category(user, (uint32_t)(r - 1), &cat, &count)) {
    return &k_cs_census;
  }
  cs_category_label(s_cs_label[k], cat);
#if GTAVI_WITH_NAMES_RT
  const uint8_t section = cs_shop_section(cat);
#if !GTAVI_GAME_TEXT_BAKED
  if (section && gtavi_cs_names_enabled(user)) {
    gtavi_tr_copy(s_cs_label[k], GTAVI_SCENE_LABEL, "Other");  // until the shop's words come
  }
#endif
  cs_shop_label(user, section, s_cs_label[k], GTAVI_SCENE_LABEL, 1);
#endif
  it->label = s_cs_label[k];
  gtavi_writer w;
  gtavi_writer_init(&w, s_cs_note[k], (int)sizeof(s_cs_note[k]));
  gtavi_put_int(&w, (int32_t)count);
  it->note = s_cs_note[k];
  it->id = 0x00c20000u + (uint32_t)(r - 1);
  it->desc = "Browse its items.";
  return it;
}
static gtavi_menu_page g_cs_registry_page = {.title = "Item Registry",
                                             .crumb = "Registry",
                                             .id = 0x3a20,
                                             .on_open = cs_registry_open,
                                             .count = cs_registry_count,
                                             .row = cs_registry_row};
static int cs_look_text(int32_t v, char* buf, int cap, void* user) {
  (void)v;
  const cs_look_status st = cs_look(user);  // without a known character, only `busy` can be set
  const int lucia = gtavi_cs_character((const gtavi_worker_mem*)user) == GTAVI_CHAR_LUCIA;
  return gtavi_tr_copy(buf, cap,
                       st.unresolved ? "Restore not confirmed"
                       : st.busy     ? "Working"
                       : st.other    ? (lucia ? "Lucia: clothes changed" : "Jason: clothes changed")
                       : st.changed && st.kept
                           ? (lucia ? "Lucia: original kept" : "Jason: original kept")
                       : st.game_changed ? "No original kept"
                                         : "Your own");
}
static const char* cs_look_desc(const gtavi_menu_item* it, void* user) {
  (void)it;
  const char* waiting = gtavi_cs_look_release_reason(user);
  if (waiting) {
    return waiting;
  }
  const cs_look_status st = cs_look(user);
  return st.unresolved && !st.kept ? "The original look is unavailable. Change clothes in the game."
         : st.other ? "The game changed the clothes after the menu did. Restore As Found will "
                      "leave them on and drop the original."
         : st.unresolved ? "An earlier restore was not confirmed. Restore As Found puts back what "
                           "you wore after it."
         : st.changed && st.kept
             ? "Original kept for this character. Use Restore As Found before saving. Turn Off "
               "All Features can also put it back unless the game changes the clothes first."
         : st.game_changed ? "The game changed the clothes after the menu did. They stay. The "
                             "menu's own changes may stay too."
                           : "Nothing the menu changed.";
}
static const char* cs_restore_desc(const gtavi_menu_item* it, void* user) {
  (void)it;
  const uint32_t key = gtavi_cs_character((const gtavi_worker_mem*)user);
  return key == GTAVI_CHAR_LUCIA
             ? "Puts Lucia's original look back, and takes off a hat, helmet, mask, glasses or "
               "gloves put on since. If the game changed other clothes, nothing is put back."
         : key == GTAVI_CHAR_JASON
             ? "Puts Jason's original look back, and takes off a hat, helmet, mask, glasses or "
               "gloves put on since. If the game changed other clothes, nothing is put back."
             : "Puts the original look back, and takes off a hat, helmet, mask, glasses or gloves "
               "put on since. If the game changed other clothes, nothing is put back.";
}
static void cs_restore(int row, int32_t v, void* user) {
  (void)row;
  (void)v;
  if (gtavi_cs_restore(user)) {
    s_cs_req = CS_REQ_RESTORE;
    s_cs_req_run = gtavi_studio_apply_runs(user, 0);
  }
}
static void cs_identity(int row, int32_t v, void* user) {
  (void)row;
  (void)v;
  if (gtavi_cs_apply(user, 0, 0)) {
    s_cs_req = CS_REQ_IDENTITY;
    s_cs_req_run = gtavi_studio_apply_runs(user, 0);
  }
}
static void cs_restore_op(const gtavi_menu_item* it, gtavi_op_state* out, void* user) {
  (void)it;
  if (cs_req_owns(user, CS_REQ_RESTORE)) {
    gtavi_cs_apply_op(user, out);
  }
}
static void cs_identity_op(const gtavi_menu_item* it, gtavi_op_state* out, void* user) {
  (void)it;
  if (cs_req_owns(user, CS_REQ_IDENTITY)) {
    gtavi_cs_apply_op(user, out);
  }
}
static const char* cs_identity_reason(const gtavi_menu_item* it, void* user) {
  (void)it;
  return cs_row_reason(user, cs_req_owns(user, CS_REQ_IDENTITY),
                       gtavi_cs_apply_unavailable(user));
}
static const char* cs_restore_reason(const gtavi_menu_item* it, void* user) {
  const char* why =
      cs_row_reason(user, cs_req_owns(user, CS_REQ_RESTORE), gtavi_cs_restore_unavailable(user));
  const cs_look_status look = cs_look(user);
  if (why || look.kept) {
    return why;
  }
  gtavi_op_state receipt = {0};
  cs_restore_op(it, &receipt, user);
  if (receipt.status == GTAVI_STATUS_DONE || receipt.status == GTAVI_STATUS_FAILED ||
      receipt.status == GTAVI_STATUS_CANCELLED) {
    return receipt.text;
  }
  return look.unresolved ? "The original look is unavailable. Change clothes in the game."
                         : "No original look saved for this character";
}
static void cs_take_off(int row, int32_t v, void* user) {
  (void)row;
  (void)v;
  gtavi_cs_take_off(user);
}
static void cs_take_off_op(const gtavi_menu_item* it, gtavi_op_state* out, void* user) {
  (void)it;
  if (gtavi_cs_takeoff_owns(user)) {
    gtavi_cs_takeoff_op(user, out);
  }
}
static const char* cs_take_off_reason(const gtavi_menu_item* it, void* user) {
  (void)it;
  return cs_row_reason(user, gtavi_cs_takeoff_owns(user), gtavi_cs_try_on_unavailable(user));
}
// Wardrobe Witness (studio diagnostic build only; elsewhere its rows are left out). Snapshot A/B/C
// take the worker's labelled snapshots; "B vs A" and "C vs B" show its verdict per channel. A count
// shows only for a changed channel whose two sides are both complete, because the count of a
// cut-short side says nothing about the real change. The fitted reader is off unless the loader
// enables it, so "off" there does not mean unknown. Nothing is applied or stored.
#define CSW_ROW_A 0x0c09u
#define CSW_ROW_BA 0x0c0cu
static void csw_take(int32_t label, void* user) {
  (void)gtavi_cs_witness(user, label);
}
static void csw_take_a(int row, int32_t v, void* user) {
  (void)row;
  (void)v;
  csw_take(0, user);
}
static void csw_take_b(int row, int32_t v, void* user) {
  (void)row;
  (void)v;
  csw_take(1, user);
}
static void csw_take_c(int row, int32_t v, void* user) {
  (void)row;
  (void)v;
  csw_take(2, user);
}
// The worker's op is about the last label asked: shown only on that label's row.
static void csw_take_op(const gtavi_menu_item* it, gtavi_op_state* out, void* user) {
  const int32_t label = (int32_t)(it->id - CSW_ROW_A);
  const gtavi_op_state none = {0};
  *out = none;
  if (gtavi_studio_witness_is(user, label)) {
    gtavi_cs_witness_op(user, out);
  }
}
// The page locks only where the witness is not offered; "Working" and a running look change
// lock the snapshot rows, not the page.
static const char* csw_page_reason(const gtavi_menu_item* it, void* user) {
  (void)it;
  const char* r = gtavi_cs_witness_unavailable(user);
  return r && (gtavi_str_eq(r, "Not in this build") ||
               gtavi_str_eq(r, "Menu is shutting down"))
             ? r
             : 0;
}
typedef struct {
  int ready;       // both labels taken
  int other;       // different characters
  int fitted_off;  // the fitted reader did not run on a side
  uint32_t changed, same, unknown;
  gtavi_csw_diff d;
} csw_cmp;
static csw_cmp csw_compare(uint32_t id, void* user) {
  csw_cmp c = {0};
  const int32_t b = (int32_t)(id - CSW_ROW_BA) + 1;  // B vs A, C vs B
  const gtavi_csw_snap* sa = gtavi_cs_witness_get(user, b - 1);
  const gtavi_csw_snap* sb = gtavi_cs_witness_get(user, b);
  if (!sa || !sb || !gtavi_cs_witness_diff(user, b - 1, b, &c.d)) {
    return c;
  }
  c.ready = 1;
  c.other = c.d.other_identity != 0;
  c.fitted_off = sa->fit_result == GTAVI_CSW_FR_OFF || sb->fit_result == GTAVI_CSW_FR_OFF;
  for (uint32_t ch = 0; ch < GTAVI_CSW_CHANNELS; ++ch) {
    if (ch == GTAVI_CSW_CH_FITTED && c.fitted_off) {
      continue;
    }
    c.changed += c.d.verdict[ch] == GTAVI_CSW_V_CHANGED;
    c.same += c.d.verdict[ch] == GTAVI_CSW_V_SAME;
    c.unknown += c.d.verdict[ch] != GTAVI_CSW_V_CHANGED && c.d.verdict[ch] != GTAVI_CSW_V_SAME;
  }
  return c;
}
static int csw_cmp_text(uint32_t id, char* buf, int cap, void* user) {
  const csw_cmp c = csw_compare(id, user);
  const gtavi_format_opts plain = {0};
  if (!c.ready) {
    return gtavi_str_copy(buf, cap, id == CSW_ROW_BA ? "Take A and B" : "Take B and C");
  }
  if (c.other) {
    return gtavi_str_copy(buf, cap, "Different characters");
  }
  if (!c.changed && !c.unknown) {
    return gtavi_str_copy(buf, cap, "All same");
  }
  int n = 0;
  if (c.changed) {
    n += gtavi_format_number(buf, cap, (int32_t)c.changed, GTAVI_FMT_INT, 0, 0, &plain);
    n += gtavi_str_copy(buf + n, cap - n, " changed");
  }
  if (c.unknown) {
    n += gtavi_str_copy(buf + n, cap - n, c.changed ? ", " : "");
    n += gtavi_format_number(buf + n, cap - n, (int32_t)c.unknown, GTAVI_FMT_INT, 0, 0, &plain);
    n += gtavi_str_copy(buf + n, cap - n, " unknown");
  }
  return n;
}
static int32_t g_csw_zero;
static int csw_ba_text(int32_t v, char* buf, int cap, void* user) {
  (void)v;
  return csw_cmp_text(CSW_ROW_BA, buf, cap, user);
}
static int csw_cb_text(int32_t v, char* buf, int cap, void* user) {
  (void)v;
  return csw_cmp_text(CSW_ROW_BA + 1u, buf, cap, user);
}
// Per channel: "Current: changed (3 rows). Base: same. ..." in one buffer.
static const char* csw_cmp_desc(const gtavi_menu_item* it, void* user) {
  static const char* const k_ch[GTAVI_CSW_CHANNELS] = {"Current", "Base",  "Both classes",
                                                       "Fitted",  "Aux 1", "Aux 2"};
  static char buf[320];
  const csw_cmp c = csw_compare(it->id, user);
  const gtavi_format_opts plain = {0};
  if (!c.ready) {
    return it->id == CSW_ROW_BA ? "Take Snapshot A, change one garment in the game, then take B."
                                : "Take Snapshot C after a second change to compare it with B.";
  }
  if (c.other) {
    return "The two snapshots are of different characters: nothing is compared.";
  }
  int n = 0;
  for (uint32_t ch = 0; ch < GTAVI_CSW_CHANNELS; ++ch) {
    n += gtavi_str_copy(buf + n, (int)sizeof(buf) - n, k_ch[ch]);
    const uint8_t v = c.d.verdict[ch];
    const char* word = (ch == GTAVI_CSW_CH_FITTED && c.fitted_off) ? ": off"
                       : v == GTAVI_CSW_V_CHANGED                  ? ": changed"
                       : v == GTAVI_CSW_V_SAME                     ? ": same"
                                                                   : ": unknown";
    n += gtavi_str_copy(buf + n, (int)sizeof(buf) - n, word);
    if (v == GTAVI_CSW_V_CHANGED && !(c.d.unknown & (1u << ch)) && c.d.changed[ch] &&
        !(ch == GTAVI_CSW_CH_FITTED && c.fitted_off)) {
      n += gtavi_str_copy(buf + n, (int)sizeof(buf) - n, " (");
      n += gtavi_format_number(buf + n, (int)sizeof(buf) - n, (int32_t)c.d.changed[ch],
                               GTAVI_FMT_INT, 0, 0, &plain);
      n += gtavi_str_copy(buf + n, (int)sizeof(buf) - n,
                          ch >= GTAVI_CSW_CH_AUX0 ? " records)" : " rows)");
    }
    n += gtavi_str_copy(buf + n, (int)sizeof(buf) - n, ". ");
  }
  if (c.unknown) {
    gtavi_str_copy(buf + n, (int)sizeof(buf) - n,
                   "Unknown: a side failed or was cut short with nothing proving a change.");
  }
  return buf;
}
static const gtavi_menu_item k_csw_items[] = {
    {GTAVI_ACTION_F("Snapshot A", csw_take_a), .id = 0x0c09, .needs = GTAVI_ARM_WITNESS,
     .verb = "Take", .flags = GTAVI_ITEM_EXPERIMENTAL | GTAVI_ITEM_NO_PIN,
     .unavailable = gtavi_cs_witness_unavailable, .op = csw_take_op,
     .desc = "Reads your appearance state as snapshot A. Read only: nothing changes."},
    {GTAVI_ACTION_F("Snapshot B", csw_take_b), .id = 0x0c0a, .needs = GTAVI_ARM_WITNESS,
     .verb = "Take", .flags = GTAVI_ITEM_EXPERIMENTAL | GTAVI_ITEM_NO_PIN,
     .unavailable = gtavi_cs_witness_unavailable, .op = csw_take_op,
     .desc = "Reads it again as B, after one ordinary wardrobe change in the game."},
    {GTAVI_ACTION_F("Snapshot C", csw_take_c), .id = 0x0c0b, .needs = GTAVI_ARM_WITNESS,
     .verb = "Take", .flags = GTAVI_ITEM_EXPERIMENTAL | GTAVI_ITEM_NO_PIN,
     .unavailable = gtavi_cs_witness_unavailable, .op = csw_take_op,
     .desc = "A third reading, C, after another change."},
    {GTAVI_INFO_F("B vs A", &g_csw_zero, csw_ba_text), .id = 0x0c0c,
     .flags = GTAVI_ITEM_SELECTABLE | GTAVI_ITEM_NO_PIN, .describe = csw_cmp_desc},
    {GTAVI_INFO_F("C vs B", &g_csw_zero, csw_cb_text), .id = 0x0c0d,
     .flags = GTAVI_ITEM_SELECTABLE | GTAVI_ITEM_NO_PIN, .describe = csw_cmp_desc},
};
static const gtavi_menu_page g_csw_page = {GTAVI_PAGE_F("Wardrobe Witness", k_csw_items),
                                           .crumb = "Witness", .id = 0x3a40,
                                           .hidden = gtavi_rows_hidden};
// Character Studio > Wardrobe (only in the build that can apply): the catalog's named garments
// under the clothing shop's headings, one row per colourway. Cross tries one on in its default
// state. The result names what the try-on took off, found by comparing the look at the press with
// the capture the job itself checked. Without both it says so.
#define WR_RESULT 128
static uint32_t s_wr_before[GTAVI_CS_ROWS];    // items at press; compacted in place to removed ids
static int32_t s_wr_before_n = -1;             // -1 = not read
static int32_t s_wr_removed_n = -2;            // -2 = not captured, -1 = after unread, >= 0 = count
static uint32_t s_wr_captures;                 // the worker's capture count after that read
static gtavi_cs_row s_wr_rows[GTAVI_CS_ROWS];  // scratch: one capture's rows
static uint32_t s_wr_item;                     // the item of the press the worker accepted
static uint32_t s_wr_run;                      // its apply job (cs_ap_runs); 0 = none
static int s_wr_char;                          // who played at that press
static char s_wr_result[WR_RESULT];  // rebuilt from s_wr_before[0..3) so late names arrive
GTAVI_SHARED void wr_forget(void) {
  s_wr_run = 0;
  s_wr_removed_n = -2;
  s_wr_result[0] = 0;
  s_cs_req_run = 0;
}
// Whether the worker's current job is the one this page asked for (and, given an entry, for its
// item). A restore, a job of Item Registry or Identity Check, and a later press are other jobs. The
// result belongs to the character who pressed: for the other one the same garment may be locked.
static int wr_owns(const gtavi_dcat_entry* e, const void* user) {
  uint32_t kind = 0;
  const int c = gtavi_player_character((const gtavi_worker_mem*)user);
  if (c && c != s_wr_char) {
    return 0;
  }
  return s_wr_run && gtavi_studio_apply_runs(user, &kind) == s_wr_run &&
         kind == GTAVI_CS_AP_K_APPLY && (!e || (uint32_t)e->id == s_wr_item);
}
// The played body, as the wardrobe's flags name it: Jason's the male one, Lucia's the female one
// (the ped catalog's flags for the two models); 0 for anyone else, whose body the menu does not
// know.
static uint32_t wr_body(void* user) {
  const int c = gtavi_player_character((const gtavi_worker_mem*)user);
  return c == GTAVI_CHAR_JASON   ? GTAVI_DCAT_F_MALE
         : c == GTAVI_CHAR_LUCIA ? GTAVI_DCAT_F_FEMALE
                                 : 0u;
}
// An item made only for the other body: the game would draw it, floating, on this one.
static const char* wr_misfit(const gtavi_dcat_entry* e, void* user) {
  const uint32_t body = wr_body(user);
  if (!body || !(e->flags & (GTAVI_DCAT_F_MALE | GTAVI_DCAT_F_FEMALE)) || (e->flags & body)) {
    return 0;
  }
  return body == GTAVI_DCAT_F_MALE ? "Made for a female body: it does not fit a male character."
                                   : "Made for a male body: it does not fit a female character.";
}
static void wr_try(const gtavi_dcat_entry* e, void* user) {
  const uint32_t item = (uint32_t)e->id;
  const int c = gtavi_player_character((const gtavi_worker_mem*)user);  // the body checked below
  if (wr_misfit(e, user)) {
    return;
  }
  if (gtavi_cs_look_flags(user) & GTAVI_CS_LOOK_F_BUSY) {
    return;  // no read while another look job runs: the press would be refused anyway
  }
  // Read before the apply is asked for (it runs from the next tick), kept only if it is accepted:
  // a refused press leaves the accepted one's reading alone.
  const int n = gtavi_cs_capture(user, 0, GTAVI_CS_LOOK_ALL) == GTAVI_CS_R_OK
                    ? gtavi_cs_rows(user, s_wr_rows, (int)GTAVI_CS_ROWS)
                    : -1;
  const uint32_t captures = gtavi_studio_captures(user, 0);
  const uint64_t d = (uint64_t)item | ((uint64_t)gtavi_cs_item_default_state(user, item) << 32);
  if (!gtavi_cs_try_on(user, &d, 1)) {
    return;
  }
  for (int i = 0; i < n; ++i) {
    s_wr_before[i] = s_wr_rows[i].item;
  }
  s_wr_before_n = n;
  s_wr_removed_n = -2;
  s_wr_captures = captures;
  s_wr_item = item;
  s_wr_run = gtavi_studio_apply_runs(user, 0);
  s_wr_char = c;
  s_wr_result[0] = 0;
  s_cs_req = CS_REQ_NONE;  // none of the studio page's rows shows this press
}
// The snapshot still holds the job's last check: taken after the press, and no capture since it
// ended (What I'm Wearing reading the look meanwhile replaces it).
static int wr_after_is_the_checks(const void* user) {
  uint32_t look_end = 0;
  const uint32_t captures = gtavi_studio_captures(user, &look_end);
  return captures != s_wr_captures && captures == look_end;
}
static void wr_removed_capture(void* user) {
  const int n = (s_wr_before_n >= 0 && wr_after_is_the_checks(user))
                    ? gtavi_cs_rows(user, s_wr_rows, (int)GTAVI_CS_ROWS)
                    : 0;
  if (n <= 0) {
    s_wr_removed_n = -1;
    return;
  }
  int32_t out = 0;
  for (int32_t i = 0; i < s_wr_before_n; ++i) {
    const uint32_t item = s_wr_before[i];
    int kept = item == s_wr_item;
    for (int k = 0; k < n && !kept; ++k) {
      kept = s_wr_rows[k].item == item;
    }
    if (!kept) {
      s_wr_before[out++] = item;
    }
  }
  s_wr_removed_n = out;
}
static void wr_removed_label(char* out, int cap, void* user, int32_t idx) {
  const uint32_t item = s_wr_before[idx];
  const gtavi_name_slot* slot = gtavi_name_find(GTAVI_DCAT_WARDROBE, item);
  if (slot && slot->state == GTAVI_NAME_NAMED) {
    int nth = 1;
    for (int32_t j = 0; j < idx; ++j) {
      const gtavi_name_slot* earlier = gtavi_name_find(GTAVI_DCAT_WARDROBE, s_wr_before[j]);
      if (earlier && earlier->state == GTAVI_NAME_NAMED &&
          earlier->wardrobe_number == slot->wardrobe_number &&
          gtavi_name_same(earlier->name, slot->name)) {
        ++nth;
      }
    }
    const int lim = slot->wardrobe_number && cap > GTAVI_SCENE_LABEL ? GTAVI_SCENE_LABEL : cap;
    cs_fit_label(out, lim, slot->name, nth, slot->wardrobe_number);
    return;
  }
  if (cs_listed_item_label(out, cap, slot, 1)) {
    return;
  }
  gtavi_cs_item it;
  const char* cat = gtavi_cs_lookup(user, item, &it) ? cs_category_name(it.category) : 0;
  if (cat) {
    int nth = 1;
    for (int32_t j = 0; j < idx; ++j) {
      const gtavi_name_slot* earlier = gtavi_name_find(GTAVI_DCAT_WARDROBE, s_wr_before[j]);
      if (earlier &&
          (earlier->state == GTAVI_NAME_NAMED ||
           (earlier->state == GTAVI_NAME_UNNAMED && earlier->wardrobe_number))) {
        if (earlier->state == GTAVI_NAME_NAMED && !earlier->wardrobe_number &&
            gtavi_name_same(earlier->name, cat)) {
          ++nth;
        }
        continue;
      }
      gtavi_cs_item prev;
      const char* pcat =
          gtavi_cs_lookup(user, s_wr_before[j], &prev) ? cs_category_name(prev.category) : 0;
      if (pcat && gtavi_name_same(pcat, cat)) {
        ++nth;
      }
    }
    gtavi_name_label(out, cap, cs_heading_word(cat), nth);
    return;
  }
  cs_wearing_item_label(out, cap, user, item, idx + 1, 1);
}
static void wr_removed(void* user) {
  if (s_wr_removed_n == -2) {
    wr_removed_capture(user);
  }
  if (s_wr_removed_n < 0) {
    gtavi_str_copy(s_wr_result, WR_RESULT, "Worn; what it replaced was not read");
    return;
  }
  if (s_wr_removed_n == 0) {
    gtavi_str_copy(s_wr_result, WR_RESULT, "Worn; nothing removed");
    return;
  }
  const int32_t limit = s_wr_removed_n < 3 ? s_wr_removed_n : 3;
  for (int32_t i = 0; i < limit; ++i) {
    (void)gtavi_name_of(GTAVI_DCAT_WARDROBE, s_wr_before[i]);
  }
  gtavi_names_service(user);
  const char* const head = gtavi_tr("Worn; removed:");
  char* const end = s_wr_result + WR_RESULT - 1;
  char* o = s_wr_result;
  int32_t listed = 0;
  for (int32_t i = 0; i < limit; ++i) {
    char name[GTAVI_SCENE_LABEL + 8];
    wr_removed_label(name, (int)sizeof(name), user, i);
    int len = 0;
    while (name[len]) {
      ++len;
    }
    const int need = 2 + len + 8;  // separator, name and room for the remaining count
    if (listed == 0 || end - o > need) {
      o += gtavi_str_copy(o, (int)(end - o + 1), listed ? ", " : head);
      if (!listed) {
        o += gtavi_str_copy(o, (int)(end - o + 1), " ");
      }
      o += gtavi_str_copy(o, (int)(end - o + 1), name);
      ++listed;
    } else {
      break;
    }
  }
  const int32_t more = s_wr_removed_n - listed;
  if (more && end - o > 6) {
    gtavi_writer w;  // the list's tail, not a sentence
    gtavi_writer_init(&w, o, (int)(end - o + 1));
    gtavi_put(&w, " +");
    gtavi_put_int(&w, more);
  }
}
static void wr_op(const gtavi_dcat_entry* e, gtavi_op_state* out, void* user) {
  if (!wr_owns(e, user)) {
    return;
  }
  gtavi_cs_apply_op(user, out);
  if (out->status == GTAVI_STATUS_DONE) {
    wr_removed(user);
    out->text = s_wr_result;
  }
}
static const char* wr_unavailable(const gtavi_dcat_entry* e, void* user) {
  const char* why = gtavi_cs_try_on_unavailable(user);
  // The menu lets Cross through on a row whose own result is idle: while any look job runs, the
  // other rows say so instead of being refused without a word.
  return cs_row_reason(user, wr_owns(e, user), why ? why : wr_misfit(e, user));
}
// The reference follows the catalog item, not its position in the current body order.
static void wr_label(const gtavi_dcat_entry* e, char* out, int cap) {
  if (e->name[0]) {
    char shown[GTAVI_SCENE_LABEL];
    gtavi_browser_shown_name(shown, (int)sizeof(shown), e->name);
    if (!e->wardrobe.number) {
      gtavi_str_copy(out, cap, shown);
      return;
    }
    cs_fit_label(out, cap, shown, 1, e->wardrobe.number);
    return;
  }
  if (!e->wardrobe.number) {
    if (e->wardrobe.heading[0]) {
      gtavi_str_copy(out, cap, cs_heading_word(e->wardrobe.heading));
    } else {
      gtavi_tr_copy(out, cap, "Garment");
    }
    return;
  }
  gtavi_writer w;
  gtavi_writer_init(&w, out, cap);
  if (e->wardrobe.heading[0]) {
    gtavi_put(&w, cs_heading_word(e->wardrobe.heading));
    gtavi_put(&w, ", ");
  } else if (e->group != GTAVI_DCAT_ALL) {
    gtavi_put_tr(&w, "Category ");
    gtavi_put_uint(&w, e->group + 1u, 0);
    gtavi_put(&w, ", ");
  }
  gtavi_put_tr(&w, "Item ");
  gtavi_put_uint(&w, e->wardrobe.number, 0);
}
#if GTAVI_WITH_NAMES_RT
// names_rt: the game's text for the item's keys while it is there; the label above otherwise.
static int wr_label_rt(const gtavi_dcat_entry* e, char* out, int cap, void* user) {
  gtavi_dcat_entry named;  // the row, named: wr_label numbers it as it numbers a baked name
  if (!gtavi_cs_names_enabled(user) ||
      gtavi_wardrobe_rt_name(user, &e->keys, named.wardrobe.label, (int)GTAVI_SCENE_LABEL) != 1) {
    return 0;
  }
  named.group = e->group;
  named.wardrobe.number = e->keys.alike ? e->wardrobe.number : 0u;
  wr_label(&named, out, cap);
  return 1;
}
// Search matches the names the learning pass has handed the catalog service so far. Until the
// service has answered (or while it is silent) Search says what it always says.
static char s_wr_note[192];
static const char* wr_search_note(void* user) {
  uint32_t learned = 0, missed = 0, total = 0;
  const uint32_t state =
      gtavi_cs_names_enabled(user) ? gtavi_dcat_learn_progress(user, &learned, &missed, &total) : 0;
  gtavi_writer w;
  gtavi_writer_init(&w, s_wr_note, (int)sizeof(s_wr_note));
  const gtavi_arg a[2] = {GTAVI_ARG_INT((int32_t)(learned + missed)),
                          GTAVI_ARG_INT((int32_t)total)};
  if (state == GTAVI_DCAT_LEARN_S_RUNNING && total) {
    gtavi_put_fmt(&w,
                  "Learning item names from the game: {0} of {1}. Until then, Search finds the "
                  "rest by heading or number.",
                  a, 2);
  } else if (state == GTAVI_DCAT_LEARN_S_DONE) {
    gtavi_put_tr(&w, missed ? "Search finds items by the game's names, by heading or by number. "
                              "Some items have no name in the game."
                            : "Search finds items by the game's names, by heading or by number.");
  } else if (state == GTAVI_DCAT_LEARN_S_REFUSED) {
    gtavi_put_tr(&w,
                 "Name search is unavailable: the catalog service is out of date. Search "
                 "finds items by heading or number.");
  } else {
    return 0;
  }
  return s_wr_note;
}
#endif
static const char* wr_describe(const gtavi_dcat_entry* e, void* user) {
  (void)e;
  (void)user;
  return "The menu doesn't save this outfit, but the game may. Use Restore As Found "
         "before saving. Turn Off All Features can also restore the original.";
}
static const gtavi_menu_item k_wr_head[] = {
    {GTAVI_INFO_F("Look", 0, cs_look_text), .id = 0x0c10,
     .flags = GTAVI_ITEM_SELECTABLE | GTAVI_ITEM_NO_PIN, .describe = cs_look_desc},
    {GTAVI_ACTION_F("Restore As Found", cs_restore), .id = 0x0c11, .verb = "Restore",
     .flags = GTAVI_ITEM_LOCK_RECEIPT, .reason = cs_restore_reason, .op = cs_restore_op,
     .describe = cs_restore_desc},
};
GTAVI_SHARED const gtavi_dcat_view k_wardrobe_view = {
    .catalog = GTAVI_DCAT_WARDROBE,
    .page_id = 0x3e00,
    .title = "Wardrobe",
    .menu_words = 1,
    .verb = "Try On",
    .label = wr_label,
    .activate = wr_try,
    .unavailable = wr_unavailable,
    .op = wr_op,
    .describe = wr_describe,
    .no_game_name = 1,
    .head = k_wr_head,
    .head_n = (int32_t)(sizeof(k_wr_head) / sizeof(k_wr_head[0])),
    .groups_max = GTAVI_WARDROBE_BROWSE_GROUPS,
#if GTAVI_WITH_NAMES_RT
    .group_label = wr_group_label,
    .label_rt = wr_label_rt,
    .search_note = wr_search_note,
    .search_revision = gtavi_dcat_search_revision,
#endif
    .subject_generation = gtavi_cs_subject_generation,
    .prefer = wr_body};

#include "menu/features/studio/studio_pages_outfits.c"

static const gtavi_menu_item k_cs_items[] = {
    {GTAVI_INFO_F("Look", 0, cs_look_text), .id = 0x0c05,
     .flags = GTAVI_ITEM_SELECTABLE | GTAVI_ITEM_NO_PIN, .describe = cs_look_desc},
    {GTAVI_SUBMENU_F("Wardrobe", &gtavi_browser_groups_page), .data = &k_wardrobe_view,
     .id = 0x0c12, .unavailable = gtavi_cs_apply_unbound,
     .desc = "Clothes by category, named when available. Use Restore As Found before saving. "
             "Turn Off All Features can also put the original back unless the game changes your "
             "clothes."},
    {GTAVI_SUBMENU_F("Saved Outfits", &g_of_list_page), .id = 0x0c13,
     .unavailable = gtavi_cs_apply_unbound,
     .desc = "Save the items you wear now, head and eyes too, and try them on again later, for "
             "this character."},
    {GTAVI_SUBMENU_F("What I'm Wearing", &g_cs_wearing_page), .id = 0x0c02,
     .unavailable = gtavi_cs_unavailable,
     .desc = "Your current look, item by item, grouped by category. Read only."},
    {GTAVI_SUBMENU_F("Item Registry", &g_cs_registry_page), .id = 0x0c04,
     .needs = GTAVI_ARM_WITNESS, .flags = GTAVI_ITEM_EXPERIMENTAL,
     .unavailable = gtavi_cs_unavailable,
     .desc = "Every appearance item the game registers, by category. Try one on from there."},
    {GTAVI_ACTION_F("Take Off Everything", cs_take_off), .id = 0x0c0e, .verb = "Take Off",
     .reason = cs_take_off_reason, .op = cs_take_off_op,
     .desc = "Removes clothes, including underwear, and accessories. A shop or mission outfit "
             "change can prevent Restore As Found."},
    {GTAVI_ACTION_F("Restore As Found", cs_restore), .id = 0x0c06, .verb = "Restore",
     .pin_label = "Restore Look", .flags = GTAVI_ITEM_PIN_LABEL | GTAVI_ITEM_LOCK_RECEIPT,
     .reason = cs_restore_reason, .op = cs_restore_op, .describe = cs_restore_desc},
    {GTAVI_ACTION_F("Identity Check", cs_identity), .id = 0x0c07, .needs = GTAVI_ARM_WITNESS,
     .verb = "Check", .flags = GTAVI_ITEM_EXPERIMENTAL | GTAVI_ITEM_NO_PIN,
     .reason = cs_identity_reason, .op = cs_identity_op,
     .desc = "Reads your look and writes it back, then checks the rows. Matching rows have lost an "
             "outfit before, so Restore As Found stays offered afterwards."},
    {GTAVI_SUBMENU_F("Wardrobe Witness", &g_csw_page), .id = 0x0c08, .needs = GTAVI_ARM_WITNESS,
     .flags = GTAVI_ITEM_EXPERIMENTAL | GTAVI_ITEM_NO_PIN, .reason = csw_page_reason,
     .desc = "Diagnostic: snapshots of your appearance state before and after a change in the "
             "game, to see which reading follows the garment. Read only."},
};
GTAVI_SHARED const gtavi_menu_page g_cs_page = {GTAVI_PAGE_F("Character Studio", k_cs_items),
                                                .crumb = "Studio", .id = 0x3a00,
                                                .hidden = gtavi_rows_hidden};
