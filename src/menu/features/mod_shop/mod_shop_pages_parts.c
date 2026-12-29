// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) RaringM
// Vehicle > Mod Shop > Parts: turns the worker's list of parts into rows, and keeps the rows true
// while the car or its list changes.

#include "mod_shop_pages_parts.h"
#include "mod_shop_pages_paint_palette.h"
#include "generated/catalog_paint.h"
#include "generated/catalog_part_prices.h"
#include "generated/catalog_shop_parts.h"
#include "generated/catalog_vehicles.h"
#include "menu/ui/menu_catalog.h"

#include "menu/core/worker_access.h"
#include "menu/features/mod_shop/mod_shop.h"
#include "menu/features/vehicle/vehicle.h"
#include "menu/ui/menu_detail.h"
#include "menu/ui/menu_format.h"
#include "menu/ui/menu_rcat.h"
#include "menu/ui/menu_scene.h"

static gtavi_rcat s_rc;
static int s_bound;
static uint32_t s_parts_more_first;
static int s_parts_shop_order;
static int32_t s_more_slot = -1;
static int32_t s_more_fitted = -2;
static char s_parts_more_note[12];
static const gtavi_menu_page g_parts_more_page;
static int s_placeholder;  // the published table is a placeholder (no real slots yet)
static int32_t s_parts_lang;
#pragma weak gtavi_vparts_category_is_baked
// The placeholder row's description: why there are no slots (parts_none_why).
static const char* s_placeholder_why;
// What the listed rows stand for. A slot or part number means something only until the worker's
// list changes (gtavi_vparts_gen). So the rows keep the generation they match (s_gen), the vehicle
// they were read from (s_bind), and what each slot was: its category, part count and a digest of
// its parts in order.
//
// A new list on the same vehicle (another kit, or getting out and back in) is taken over slot by
// slot. A shown slot follows its category to its new place (s_parts_ws), since the new list can
// have other slots around it, and its rows stay usable while its parts are the same. A slot whose
// parts changed is read again when it is entered. Another vehicle locks every row until Parts is
// opened again.
static uint32_t s_gen;   // gtavi_vparts_gen the rows match
static uint32_t s_bind;  // gtavi_vparts_bind_gen they were published at
static int32_t s_nslots;
// Each published slot's worker slot in s_gen (-1: gone), whether its parts are the ones it was read
// with, and whether the published slots are the worker's list as it is (nothing to republish).
static int16_t s_parts_ws[GTAVI_VPARTS_MAX_SLOTS];
static uint8_t s_parts_same[GTAVI_VPARTS_MAX_SLOTS];
static int s_parts_exact;
// The entered slot shows one locked stand-in row instead of its parts, and the state it stands for
// (replaced in place once that changes: parts_tick).
static int s_parts_standin;
static int s_parts_standin_kind;
static uint32_t s_slot_cat[GTAVI_VPARTS_MAX_SLOTS];
static uint32_t s_slot_count[GTAVI_VPARTS_MAX_SLOTS];
static uint64_t s_slot_digest[GTAVI_VPARTS_MAX_SLOTS];
static uint64_t s_digest_new[GTAVI_VPARTS_MAX_SLOTS];  // a list being compared or published
static int32_t s_req_slot = -1, s_req_index = -1;      // the part asked for last (its state shows)
// Slot names still to look up. The game's text lookups are limited per tick (GTAVI_TEXT_PER_TICK),
// so at first only a few slots have a name and the others show a fallback, until parts_tick has
// looked up theirs and written them in place. After PARTS_NAME_TICKS without an answer it gives up:
// the game has no text for that slot.
static uint32_t s_unnamed_hash[GTAVI_VPARTS_MAX_SLOTS];  // 0 = named (or nothing to look up)
static uint32_t s_unnamed;                               // slots with a nonzero hash above
static uint32_t s_name_ticks;
#define PARTS_NAME_TICKS 120
#define PARTS_LIVERY_HASH 0x805d8f10u      // joaat("livery")
#define PARTS_PLATE_TEXT_HASH 0xa622a940u  // joaat("plate_text")
_Static_assert(GTAVI_RCAT_ENTRIES >= GTAVI_VPARTS_MAX_PARTS,
               "a slot's parts fit the runtime table");
_Static_assert(GTAVI_RCAT_CATEGORIES >= GTAVI_VPARTS_MAX_SLOTS,
               "every slot the worker lists has a category");

// PARTS_NO_LIST: the worker is reading the vehicle's parts, or has been asked to; PARTS_REFUSED:
// it cannot (gtavi_vparts_unavailable says why: not in a vehicle, the read failed).
enum { PARTS_CURRENT = 0, PARTS_VEHICLE_CHANGED, PARTS_LIST_CHANGED, PARTS_NO_LIST, PARTS_REFUSED };

// Whether the published slots still belong to the worker's list. A new generation of the same
// vehicle's list is adopted once (one pass over the worker's token cache for every slot's digest,
// read-only): each published slot finds its category in it (the same order, so the search resumes
// after the last match). Then the answer comes from memory.
static int parts_check(void* user) {
  if (gtavi_vparts_bind_gen(user) != s_bind) {
    return PARTS_VEHICLE_CHANGED;
  }
  const uint32_t g = gtavi_vparts_gen(user);
  if (g == s_gen) {
    return PARTS_CURRENT;
  }
  // Not cached when there is no list: asking again is what requests the walk once the car can be
  // read again.
  const int n = gtavi_vparts_slots(user, gtavi_car_slots, (int)GTAVI_VPARTS_MAX_SLOTS);
  if (n < 0 && n != GTAVI_VPARTS_NOT_READY) {
    return PARTS_REFUSED;
  }
  if (n < 0 || gtavi_vparts_digests(user, s_digest_new, n) != n) {
    return PARTS_NO_LIST;
  }
  s_parts_exact = n == s_nslots;
  for (int32_t i = 0, from = 0; i < s_nslots; ++i) {
    s_parts_ws[i] = -1;
    s_parts_same[i] = 0;
    for (int k = 0; k < n; ++k) {
      const int j = (from + k) % n;
      if (gtavi_car_slots[j].cat_hash == s_slot_cat[i]) {
        s_parts_ws[i] = (int16_t)j;
        s_parts_same[i] =
            gtavi_car_slots[j].part_count == s_slot_count[i] && s_digest_new[j] == s_slot_digest[i];
        from = j + 1;
        break;
      }
    }
    s_parts_exact = s_parts_exact && s_parts_ws[i] == i && s_parts_same[i];
  }
  s_gen = g;
  return PARTS_CURRENT;
}

// The worker's slot for published slot `slot` in the generation the rows match, or -1.
static int32_t parts_ws(int32_t slot) {
  return slot >= 0 && slot < s_nslots && !s_placeholder ? s_parts_ws[slot] : -1;
}

// parts_check for one published slot: a slot that left the list, or whose parts changed since it
// was read, reads as a changed list; an entered slot still on its stand-in row as being read, or
// as refused while the worker refuses its parts. A refusal comes before the changed-parts test:
// the parts of a refused slot cannot be compared, and reopening Parts would not lift the refusal.
static int parts_slot_check(void* user, int32_t slot) {
  const int c = parts_check(user);
  if (c != PARTS_CURRENT) {
    return c;
  }
  if (parts_ws(slot) < 0) {
    return PARTS_LIST_CHANGED;
  }
  const int standin = slot == s_rc.filled && s_parts_standin;
  if (standin && s_parts_standin_kind == PARTS_REFUSED) {
    return PARTS_REFUSED;
  }
  if (!s_parts_same[slot]) {
    return PARTS_LIST_CHANGED;
  }
  return standin ? PARTS_NO_LIST : PARTS_CURRENT;
}

// What entering `slot` shows: its parts as they are now (PARTS_CURRENT, even when they changed), or
// one locked row that says what prevents it. The worker can refuse its parts for a while without a
// new list, when the player moves to a passenger seat or the vehicle cannot be read for a moment.
// The list then stays current, so the slot's own answer decides, and the locked row goes once the
// parts answer again.
static int parts_fill_kind(void* user, int32_t slot) {
  const int c = parts_check(user);
  if (c != PARTS_CURRENT) {
    return c;
  }
  const int32_t ws = parts_ws(slot);
  if (ws < 0) {
    return PARTS_LIST_CHANGED;
  }
  gtavi_vparts_part p;
  const int r = gtavi_vparts_part_at(user, ws, 0, &p);
  return r == GTAVI_VPARTS_NOT_READY ? PARTS_NO_LIST : r < 0 ? PARTS_REFUSED : PARTS_CURRENT;
}

static const char* parts_stale_reason(int c, void* user) {
  const char* why = c == PARTS_REFUSED ? gtavi_vparts_unavailable(user) : 0;
  return c == PARTS_VEHICLE_CHANGED ? "The vehicle changed. Go back and open Parts again"
         : c == PARTS_LIST_CHANGED  ? "The part list changed. Go back and open Parts again"
         : c == PARTS_NO_LIST       ? "Reading the vehicle's parts again"
         : c == PARTS_REFUSED       ? (why ? why : "Not available")
                                    : 0;
}

static void parts_bind(void) {
  if (!s_bound) {
    gtavi_rcat_init(&s_rc, &gtavi_parts_catalog);
    s_bound = 1;
  }
}

static int32_t parts_slot(const gtavi_catalog_entry* e) {
  return e ? (int32_t)(e->id >> 16) : -1;
}
static int32_t parts_index(const gtavi_catalog_entry* e) {
  return e ? (int32_t)(e->id & 0xffffu) : -1;
}

// Two slots whose names read alike would look like one choice. That happens when the game reuses a
// label, two fallbacks agree, two long names differ only past what a narrow row shows, or only in
// letter case. Each such label then starts with the slot's place in the list, "(12) Livery", so the
// number is still seen where the text is cut. Names can change after listing, so the unnumbered
// name is kept per slot, and a rename groups again both the slots it leaves and those it joins.
#define PARTS_NUMBERED 1u  // the label is the "Slot N" fallback (no name)
#define PARTS_NO_KEY 4u    // the slot has no name key at all (fixed at publish: Show Unnamed Slots)
#define PARTS_DUP 2u       // the label leads with "(N) ": another slot's name reads alike
#define PARTS_GAME_TEXT 8u  // the label came from the game's runtime text lookup
static uint8_t s_slot_flags[GTAVI_VPARTS_MAX_SLOTS];
static uint8_t
    s_slot_group[GTAVI_VPARTS_MAX_SLOTS];  // GTAVI_VP_GROUP_* (the slots page's sections)
static char s_slot_base[GTAVI_VPARTS_MAX_SLOTS][GTAVI_RCAT_NAME];  // the name without "(N) "
// The capital letters of a name that the narrowest row layout shows (the presenter's layout sweep
// checks it): names alike this far are numbered.
#define PARTS_KEY_CUT 19
// The bytes of `s` kept within `lim`: whole characters, no space at the end.
static int parts_cut(const char* s, int lim) {
  int n = 0;
  while (s[n]) {
    ++n;
  }
  if (n <= lim) {
    return n;
  }
  int k = lim;
  while (k > 0 && (s[k] & 0xc0) == 0x80) {
    --k;
  }
  while (k > 0 && s[k - 1] == ' ') {
    --k;
  }
  return k;
}
// Byte i of `s` as the presenter capitalises it (ASCII, and the Latin-1 letters after 0xc3).
static uint8_t parts_upper(const char* s, int i) {
  const uint8_t c = (uint8_t)s[i];
  if (c >= 'a' && c <= 'z') {
    return (uint8_t)(c - 32u);
  }
  if (i > 0 && (uint8_t)s[i - 1] == 0xc3u && c >= 0xa0u && c <= 0xbeu && c != 0xb7u) {
    return (uint8_t)(c - 0x20u);
  }
  return c;
}
// Slots a and b read alike cut to `lim` (the same name in another group is told apart by its
// heading).
static int parts_same_cut(int32_t a, int32_t b, int lim) {
  if (s_slot_group[a] != s_slot_group[b]) {
    return 0;
  }
  const int k = parts_cut(s_slot_base[a], lim);
  if (k != parts_cut(s_slot_base[b], lim)) {
    return 0;
  }
  for (int i = 0; i < k; ++i) {
    if (parts_upper(s_slot_base[a], i) != parts_upper(s_slot_base[b], i)) {
      return 0;
    }
  }
  return 1;
}
static void parts_label(int32_t i, int numbered) {
  s_slot_flags[i] =
      (uint8_t)(numbered ? s_slot_flags[i] | PARTS_DUP : s_slot_flags[i] & ~PARTS_DUP);
  gtavi_writer w;
  gtavi_writer_init(&w, s_rc.names[i], GTAVI_RCAT_NAME);
  if (numbered) {
    gtavi_put(&w, "(");
    gtavi_put_uint(&w, (uint32_t)i + 1u, 0);
    gtavi_put(&w, ") ");
    // The number takes room the name had: a name that no longer fits ends on an ellipsis at a
    // whole character, as the presenter would cut it, not mid-word with no mark.
    const int room = GTAVI_RCAT_NAME - 1 - w.len;
    int n = 0;
    while (s_slot_base[i][n]) {
      ++n;
    }
    if (n > room) {
      char cut[GTAVI_RCAT_NAME];
      const int k = parts_cut(s_slot_base[i], room - 3);
      for (int c = 0; c < k; ++c) {
        cut[c] = s_slot_base[i][c];
      }
      cut[k] = 0;
      gtavi_put(&w, cut);
      gtavi_put(&w, "\xe2\x80\xa6");
      return;
    }
  }
  gtavi_put(&w, s_slot_base[i]);
}
// Number slot i and every slot that reads alike when there are two or more, else neither.
static void parts_group(int32_t i) {
  int count = 0;
  for (int32_t j = 0; j < s_nslots && count < 2; ++j) {
    count += parts_same_cut(i, j, PARTS_KEY_CUT);
  }
  for (int32_t j = 0; j < s_nslots; ++j) {
    if (parts_same_cut(i, j, PARTS_KEY_CUT)) {
      parts_label(j, count > 1);
    }
  }
}
// Slot i is named `name` after publishing: the slots it read alike are regrouped, then its new
// group.
static void parts_rename(int32_t i, const char* name) {
  int32_t left = -1;
  for (int32_t j = 0; j < s_nslots && left < 0; ++j) {
    if (j != i && parts_same_cut(i, j, PARTS_KEY_CUT)) {
      left = j;
    }
  }
  gtavi_rcat_rename(&s_rc, i, name);
  gtavi_str_copy(s_slot_base[i], GTAVI_RCAT_NAME, s_rc.names[i]);
  parts_group(i);
  if (left >= 0) {
    parts_group(left);
  }
}

// Why there are no slots for `n` (gtavi_vparts_slots' answer, 0 or below): one fixed string per
// cause, so a change of cause shows as a change of pointer.
static const char* parts_none_why(void* user, int n) {
  const char* why = n == GTAVI_VPARTS_NOT_READY ? "Reading the vehicle's parts"
                    : n == 0                    ? "No parts for this vehicle"
                                                : gtavi_vparts_unavailable(user);
  return why ? why : "Not available";
}

// The slots now: published with names (the game's text for the slot, else the worker's fixed
// name, else "Slot N") and part counts; a placeholder saying why when there are none. `st` NULL
// = from on_open (rows not built yet) or replacing a placeholder.
static void parts_publish(void* user, const struct gtavi_menu_state* st) {
  gtavi_worker_mem* m = (gtavi_worker_mem*)user;
  parts_bind();
  const int n = gtavi_vparts_slots(user, gtavi_car_slots, (int)GTAVI_VPARTS_MAX_SLOTS);
  if (n < 0 || n == 0) {
    // A short label (the row translates it when shown; the name buffer holds 31 bytes) and the
    // reason as the row's description.
    const char* label = n == GTAVI_VPARTS_NOT_READY ? "Reading parts"
                        : n == 0                    ? "No parts for this vehicle"
                                                    : "Not available";
    if (gtavi_rcat_placeholder(&s_rc, st, label)) {
      s_placeholder = 1;
      s_placeholder_why = parts_none_why(user, n);
      s_parts_standin = 0;
    }
    return;
  }
  // Every slot's list identity in one pass (the digests the next list is compared with).
  if (gtavi_vparts_digests(user, s_digest_new, n) != n || !gtavi_rcat_slots_begin(&s_rc, st)) {
    return;
  }
  s_unnamed = 0;
  s_name_ticks = 0;
  s_parts_lang = gtavi_menu_language;
  const volatile uintptr_t baked_fn = (uintptr_t)gtavi_vparts_category_is_baked;
  for (int i = 0; i < n; ++i) {
    const char* name = gtavi_car_slots[i].label_hash
                           ? gtavi_worker_label_text(m, gtavi_car_slots[i].label_hash)
                           : 0;
    s_unnamed_hash[i] =
        (gtavi_car_slots[i].label_hash && !name) ? gtavi_car_slots[i].label_hash : 0;
    s_unnamed += s_unnamed_hash[i] != 0;
    char fallback[GTAVI_RCAT_NAME];
    int is_game = name != 0;
    if (!name && gtavi_car_slots[i].fallback) {
      is_game = baked_fn ? gtavi_vparts_category_is_baked(gtavi_car_slots[i].cat_hash) : 0;
      if (is_game) {
        name = gtavi_car_slots[i].fallback;
      } else {
        gtavi_tr_copy(fallback, (int)sizeof(fallback), gtavi_car_slots[i].fallback);
        name = fallback;
      }
    }
    s_slot_flags[i] = is_game ? PARTS_GAME_TEXT : 0u;
    if (!name) {
      gtavi_writer w;
      gtavi_writer_init(&w, fallback, (int)sizeof(fallback));
      const gtavi_arg a = GTAVI_ARG_INT((int32_t)(i + 1));
      gtavi_put_fmt(&w, "Slot {0}", &a, 1);
      name = fallback;
      s_slot_flags[i] = PARTS_NUMBERED | (gtavi_car_slots[i].label_hash ? 0u : PARTS_NO_KEY);
    }
    s_slot_group[i] = (uint8_t)(gtavi_car_slots[i].group < 255u ? gtavi_car_slots[i].group : 0u);
    const int c = gtavi_rcat_slot(&s_rc, name, gtavi_car_slots[i].part_count);
    if (c >= 0) {
      s_rc.cats[c].flags =
          GTAVI_CAT_VERBATIM | (s_slot_group[i] == GTAVI_VP_GROUP_PAINT ||
                                        gtavi_car_slots[i].cat_hash == PARTS_PLATE_TEXT_HASH
                                    ? GTAVI_CAT_WARNING
                                    : 0u);
    }
    s_slot_cat[i] = gtavi_car_slots[i].cat_hash;
    s_slot_count[i] = gtavi_car_slots[i].part_count;
    s_slot_digest[i] = s_digest_new[i];
    s_parts_ws[i] = (int16_t)i;
    s_parts_same[i] = 1;
  }
  gtavi_rcat_slots_end(&s_rc);
  s_nslots = n;
  for (int32_t i = 0; i < n; ++i) {
    gtavi_str_copy(s_slot_base[i], GTAVI_RCAT_NAME, s_rc.names[i]);
  }
  for (int32_t i = 0; i < n; ++i) {
    if (!(s_slot_flags[i] & PARTS_DUP)) {
      parts_group(i);
    }
  }
  s_placeholder = 0;
  s_parts_standin = 0;
  s_gen = gtavi_vparts_gen(user);
  s_bind = gtavi_vparts_bind_gen(user);
  s_parts_exact = 1;
  s_req_slot = -1;  // a request on the previous rows is not shown on these
  s_req_index = -1;
  s_more_slot = -1;
  s_more_fitted = -2;
}

// A few more slot names a tick, within the shared lookup budget, while the rows still name these
// slots (the category rows read rc.names, so the label changes on the next scene).
static void parts_name_tick(gtavi_worker_mem* m) {
  if (!s_unnamed || s_placeholder || ++s_name_ticks > PARTS_NAME_TICKS ||
      parts_check(m) != PARTS_CURRENT) {
    return;
  }
  for (int32_t i = 0; i < s_nslots && i < GTAVI_RCAT_CATEGORIES; ++i) {
    if (!s_unnamed_hash[i]) {
      continue;
    }
    const char* t = gtavi_worker_label_text(m, s_unnamed_hash[i]);
    if (!t) {
      continue;  // not looked up yet (budget) or no text: tried again until the deadline
    }
    s_rc.cats[i].flags |= GTAVI_CAT_VERBATIM;
    s_slot_flags[i] = PARTS_GAME_TEXT;
    s_unnamed_hash[i] = 0;
    s_unnamed--;
    parts_rename(i, t);
  }
}

// The line under the list (catalog.notice): what the list cannot show. Either that it is incomplete
// ("Some parts are not listed": past the menu's room, unreadable, or not in the game), or, for a
// model with factory presets, how many of each preset's parts this car's list offers and has
// fitted. That only counts parts; it says nothing about how the car looks.
static char s_notice[GTAVI_SCENE_DESC];
static const char* parts_notice(const char** desc, void* user) {
  if (s_placeholder || parts_check(user) != PARTS_CURRENT) {
    return 0;
  }
  gtavi_writer w;
  gtavi_writer_init(&w, s_notice, (int)sizeof(s_notice));
  gtavi_vparts_coverage cov;
  const int partial = gtavi_vparts_coverage_get(user, &cov) &&
                      (cov.slots_refused || cov.tokens_refused || cov.unresolved || cov.left_out);
  if (partial) {
    if (cov.unresolved) {
      gtavi_put_tr(&w, "Some of this car's options could not be read.");
      gtavi_put(&w, " ");
    }
    if (cov.left_out) {
      gtavi_put_tr(&w, GTAVI_VPARTS_LEFT_OUT_TEXT);
      gtavi_put(&w, " ");
    }
    if (cov.slots_refused && cov.tokens_refused) {
      const gtavi_arg a[2] = {GTAVI_ARG_INT((int32_t)cov.slots_refused),
                              GTAVI_ARG_INT((int32_t)cov.tokens_refused)};
      gtavi_put_fmt(&w,
                    cov.slots_refused == 1
                        ? (cov.tokens_refused == 1
                               ? "This vehicle has more than the menu can list. Not listed: {0} "
                                 "slot and {1} part. "
                               : "This vehicle has more than the menu can list. Not listed: {0} "
                                 "slot and {1} parts. ")
                        : (cov.tokens_refused == 1
                               ? "This vehicle has more than the menu can list. Not listed: {0} "
                                 "slots and {1} part. "
                               : "This vehicle has more than the menu can list. Not listed: {0} "
                                 "slots and {1} parts. "),
                    a, 2);
    } else if (cov.slots_refused) {
      const gtavi_arg a = GTAVI_ARG_INT((int32_t)cov.slots_refused);
      gtavi_put_fmt(&w,
                    cov.slots_refused == 1
                        ? "This vehicle has more than the menu can list. Not listed: {0} slot. "
                        : "This vehicle has more than the menu can list. Not listed: {0} slots. ",
                    &a, 1);
    } else if (cov.tokens_refused) {
      const gtavi_arg a = GTAVI_ARG_INT((int32_t)cov.tokens_refused);
      gtavi_put_fmt(&w,
                    cov.tokens_refused == 1
                        ? "This vehicle has more than the menu can list. Not listed: {0} part. "
                        : "This vehicle has more than the menu can list. Not listed: {0} parts. ",
                    &a, 1);
    }
  }
  const uint64_t model = gtavi_vehicle_model(user);
  const int presets = model ? gtavi_factory_count(user, model) : 0;
  int shown = 0;
  for (int k = 0; k < presets && k < 2; ++k) {
    gtavi_factory_cmp c;
    if (!gtavi_factory_compare(user, model, k, &c)) {
      continue;
    }
    char hex[12];
    gtavi_writer h;
    gtavi_writer_init(&h, hex, (int)sizeof(hex));
    gtavi_put_hex(&h, c.key, 8, 0);
    const gtavi_arg a[3] = {gtavi_arg_raw(hex, GTAVI_RAW_NUMBER_TEXT),
                            GTAVI_ARG_INT((int32_t)c.matching), GTAVI_ARG_INT((int32_t)c.listed)};
    gtavi_put_fmt(&w,
                  c.listed == 1 ? "Factory preset {0}: {1} of {2} listed part fitted. "
                                : "Factory preset {0}: {1} of {2} listed parts fitted. ",
                  a, 3);
    shown++;
  }
  if (!partial && !shown) {
    return 0;
  }
  *desc = s_notice;
  return partial ? "Some parts are not listed" : "Factory presets";
}

static void parts_on_open(void* user) {
  parts_publish(user, 0);  // entering: no rows built yet
}

// Opened from Towing > Fit a Tow Hitch: start on the towing slot (a slot index is a category
// index here). From anywhere else: the usual first row.
static int32_t s_parts_focus_slot = -1;
// Mod Shop groups: the group bits each shop row shows (bit = GTAVI_VP_GROUP_*), and the title.
#define PG(g) (1u << (g))
static const struct {
  uint32_t id;
  const char* title;
  uint32_t groups;
} k_parts_shop[] = {
    {GTAVI_PARTS_SHOP_PANEL_PAINT, "Panel Paint",
     PG(GTAVI_VP_GROUP_BODY_PAINT) | PG(GTAVI_VP_GROUP_INTERIOR_PAINT) |
         PG(GTAVI_VP_GROUP_WHEEL_PAINT) | PG(GTAVI_VP_GROUP_ENGINE_PAINT) |
         PG(GTAVI_VP_GROUP_CHASSIS_PAINT)},
    {GTAVI_PARTS_SHOP_LIVERY, "Liveries", PG(GTAVI_VP_GROUP_PAINT)},
    // Wheels and Interior list their paint slots too, as the stock shop does (Panel Paint has all).
    {GTAVI_PARTS_SHOP_WHEELS, "Wheels", PG(GTAVI_VP_GROUP_WHEELS) | PG(GTAVI_VP_GROUP_WHEEL_PAINT)},
    {GTAVI_PARTS_SHOP_BODY, "Bodywork", PG(GTAVI_VP_GROUP_BODY)},
    {GTAVI_PARTS_SHOP_INTERIOR, "Interior",
     PG(GTAVI_VP_GROUP_INTERIOR) | PG(GTAVI_VP_GROUP_INTERIOR_PAINT)},
    {GTAVI_PARTS_SHOP_LIGHTS, "Lights", PG(GTAVI_VP_GROUP_LIGHTS)},
    {GTAVI_PARTS_SHOP_WINDOWS, "Windows", PG(GTAVI_VP_GROUP_WINDOWS)},
    {GTAVI_PARTS_SHOP_STICKERS, "Decals", PG(GTAVI_VP_GROUP_STICKERS)},
    {GTAVI_PARTS_SHOP_PLATES, "Plates", PG(GTAVI_VP_GROUP_PLATES)},
    {GTAVI_PARTS_SHOP_PERFORMANCE, "Performance", PG(GTAVI_VP_GROUP_PERFORMANCE)},
    {GTAVI_PARTS_SHOP_EXTRAS, "Extras", PG(GTAVI_VP_GROUP_UTILITY)},
    {GTAVI_PARTS_SHOP_CONDITION, "Condition", PG(GTAVI_VP_GROUP_CONDITION)},
    {GTAVI_PARTS_SHOP_OTHER, "Other Parts", PG(GTAVI_VP_GROUP_OTHER)},
};
#undef PG
_Static_assert(GTAVI_VP_GROUP_COUNT <= 32, "group bits fit a uint32_t");
static uint32_t s_parts_shown_groups;  // 0 = every group (All Parts, Towing)
static int32_t parts_shop_of(uint32_t id) {
  for (uint32_t k = 0; k < sizeof(k_parts_shop) / sizeof(k_parts_shop[0]); ++k) {
    if (k_parts_shop[k].id == id) {
      return (int32_t)k;
    }
  }
  return -1;
}
static void parts_opened_from(const gtavi_menu_item* from, void* user) {
  const int32_t shop = from ? parts_shop_of(from->id) : -1;
  s_parts_shown_groups = shop >= 0 ? k_parts_shop[shop].groups : 0u;
  gtavi_parts_catalog.title = shop >= 0 ? k_parts_shop[shop].title : "Parts";
  s_parts_focus_slot = -1;
  if (from && from->id == GTAVI_PARTS_SHOP_WHEELS) {
    gtavi_paint_refresh_on_open(from, user);
  }
  if (from && from->id == GTAVI_PARTS_FROM_TOW_HITCH && !s_placeholder) {
    const int slot = gtavi_trailer_hitch_slot(user);
    for (int32_t i = 0; slot >= 0 && i < s_nslots; ++i) {
      s_parts_focus_slot = s_parts_ws[i] == slot ? i : s_parts_focus_slot;
    }
  }
}
static int32_t parts_focus_category(void* user) {
  (void)user;
  return s_parts_focus_slot;
}

// Another script or the shop can change a car's parts after the walk, so a slot's current part is
// read again each time its page or its More page comes to the front, and after a new list.
static int32_t parts_shown_slot(void);
static int32_t s_parts_front = -1;  // the slot last in front, -1 = none
static int s_parts_front_more;      // it was its More page
static uint32_t s_parts_front_gen;  // the list it was in front with
static void parts_in_front(void* user, int32_t slot, int more) {
  s_parts_front = slot;
  s_parts_front_more = more;
  s_parts_front_gen = gtavi_vparts_gen(user);
}
static void parts_reread(void* user, int32_t slot, int more) {
  parts_in_front(user, slot, more);
  if (slot >= 0 && parts_slot_check(user, slot) == PARTS_CURRENT) {
    gtavi_vparts_reread(user, parts_ws(slot));
  }
}
// The slot whose page or More page is on top (-1 = neither). 1 when that, or the list, is not what
// was last recorded.
static int parts_front_moved(void* user, int32_t* front, int* more) {
  gtavi_worker_mem* m = (gtavi_worker_mem*)user;
  const gtavi_menu_state* st = &gtavi_core_of(m)->state;
  *more = st->open && st->depth > 0 && st->stack[st->depth - 1].page == &g_parts_more_page;
  *front = *more || gtavi_catalog_listing(st, s_rc.cats, s_rc.ncat) ? parts_shown_slot() : -1;
  return *front != s_parts_front || *more != s_parts_front_more ||
         gtavi_vparts_gen(user) != s_parts_front_gen;
}
// The scene is published before parts_tick asks, so until then the page claims nothing.
int gtavi_parts_page_unasked(void* user) {
  int32_t front;
  int more;
  return s_bound && parts_front_moved(user, &front, &more) && front >= 0;
}

// A placeholder is replaced once the slots are ready (its single row holds nothing worth keeping);
// real slots are only replaced while the browser is not shown.
static void parts_tick(void* user) {
  if (!s_bound) {
    return;
  }
  gtavi_worker_mem* m = (gtavi_worker_mem*)user;
  gtavi_menu_state* st = &gtavi_core_of(m)->state;
  // Coming back from More runs no hook, and nor does a new list.
  int32_t front;
  int more;
  if (parts_front_moved(user, &front, &more)) {
    parts_reread(user, front, more);
  }
  if (s_parts_standin && !s_placeholder) {
    if (!gtavi_catalog_listing(st, s_rc.cats, s_rc.ncat)) {
      gtavi_rcat_fill_clear(&s_rc);  // the slot's page was left: its stand-in is not a part
      s_parts_standin = 0;
    } else if (parts_fill_kind(user, s_rc.filled) != s_parts_standin_kind) {
      gtavi_catalog_reload_category(&gtavi_parts_catalog, st, user);  // read, failed or back
    }
  }
  if (s_placeholder) {
    gtavi_vparts_slot probe[1];
    const int n = gtavi_vparts_slots(user, probe, 1);
    if (n > 0 || parts_none_why(user, n) != s_placeholder_why) {
      parts_publish(user, 0);  // read, refused, found empty or reading again
    }
  } else if ((parts_check(user) != PARTS_CURRENT || s_parts_lang != gtavi_menu_language ||
              !s_parts_exact) &&
             !gtavi_catalog_in_use(&gtavi_parts_catalog, st)) {
    parts_publish(user, st);
  } else {
    parts_name_tick(m);
  }
}

static uint32_t parts_shop_type(const gtavi_worker_mem* m) {
  for (uint32_t k = 0; k < GTAVI_VEHICLE_COUNT; ++k) {
    if (gtavi_vehicle_models[k] != m->vp_model) {
      continue;
    }
    const uint32_t category = gtavi_vehicle_entries[k].category;
    if (category >= GTAVI_VEHICLE_CLASS_COUNT || (gtavi_vehicle_flags[k] & GTAVI_VEHICLE_F_TOWED)) {
      return 0;
    }
    const char* cls = gtavi_vehicle_classes[category].name;
    if (gtavi_str_eq(cls, "Motorcycles")) {
      return GTAVI_SHOP_BIKE;
    }
    return gtavi_str_eq(cls, "Boats") || gtavi_str_eq(cls, "Helicopters") ||
                   gtavi_str_eq(cls, "Planes") || gtavi_str_eq(cls, "Trains") ||
                   gtavi_str_eq(cls, "Cycles")
               ? 0u
               : GTAVI_SHOP_CAR;
  }
  return 0;
}

static uint32_t parts_shop_split(void* user, int32_t slot) {
  if (!user || slot < 0 || slot >= s_nslots || !s_parts_shown_groups || s_placeholder) {
    return 0;
  }
  return parts_shop_type((const gtavi_worker_mem*)user);
}

static const char* parts_label_text(uint32_t hash, void* user) {
  return gtavi_worker_label_text((gtavi_worker_mem*)user, hash);
}

const char* gtavi_parts_stage_name(uint32_t token) {
  if (!token) {
    return 0;
  }
  uint32_t lo = 0, hi = GTAVI_DERIVED_STAGE_COUNT;
  while (lo < hi) {
    const uint32_t mid = (lo + hi) / 2u;
    if (gtavi_derived_stage_tokens[mid] == token) {
      return gtavi_derived_stage_names[mid];
    }
    if (gtavi_derived_stage_tokens[mid] < token) {
      lo = mid + 1u;
    } else {
      hi = mid;
    }
  }
  return 0;
}

static const char* parts_derived_name(void* user, int32_t slot, int32_t index) {
  return gtavi_parts_stage_name(gtavi_vparts_token(user, parts_ws(slot), index));
}

static int parts_is_derived_label(const gtavi_catalog_entry* e, void* user) {
  if (!e || e->id == 0xffffffffu) {
    return 0;
  }
  if (e->label_hash && parts_label_text(e->label_hash, user)) {
    return 0;
  }
  return parts_derived_name(user, parts_slot(e), parts_index(e)) != 0;
}

int gtavi_parts_is_removal_token(uint32_t token) {
  if (!token) {
    return 0;
  }
  uint32_t lo = 0, hi = GTAVI_SHOP_REMOVAL_COUNT;
  while (lo < hi) {
    const uint32_t mid = (lo + hi) / 2u;
    if (gtavi_shop_removal_tokens[mid] == token) {
      return 1;
    }
    if (gtavi_shop_removal_tokens[mid] < token) {
      lo = mid + 1u;
    } else {
      hi = mid;
    }
  }
  return 0;
}

static int parts_is_removal_label(const gtavi_catalog_entry* e, void* user) {
  if (!e || e->id == 0xffffffffu) {
    return 0;
  }
  return gtavi_parts_is_removal_token(
      gtavi_vparts_token(user, parts_ws(parts_slot(e)), parts_index(e)));
}

static void parts_add_choice(void* user, int32_t slot, int32_t index,
                             const gtavi_vparts_part* part) {
  const uint32_t id = ((uint32_t)slot << 16) | (uint32_t)index;
  const char* derived = parts_derived_name(user, slot, index);
  if (derived) {
    gtavi_rcat_entry(&s_rc, id, part->label_hash, gtavi_tr(derived), 0);
  } else if (gtavi_parts_is_removal_token(gtavi_vparts_token(user, parts_ws(slot), index))) {
    gtavi_rcat_entry(&s_rc, id, part->label_hash, gtavi_tr("Remove Part"), 0);
  } else {
    gtavi_rcat_numbered(&s_rc, id, part->label_hash, (uint32_t)index + 1u, 0);
  }
}

// Show corroborated shop choices first. Keep the original fit index of every entry, including
// any other compatible parts in the same bounded list for the More page.
static void parts_on_category(const gtavi_catalog_category* c, void* user) {
  s_parts_shop_order = 0;
  s_parts_more_first = 0;
  if (s_placeholder) {
    return;  // the placeholder category has no parts
  }
  const int32_t slot = (int32_t)(c - s_rc.cats);
  // One locked row says why the slot's parts cannot be shown: another vehicle's list, no list read,
  // or a slot gone from it. Fitting by the old numbers would put on other parts. It is replaced in
  // place once that changes (parts_tick). A slot still in the same vehicle's list is read as it is
  // now. The parts are read one by one from the worker's cache, in order (then each costs the
  // same), so no copy of the list is needed here.
  const int kind = parts_fill_kind(user, slot);
  const int32_t ws = kind == PARTS_CURRENT ? parts_ws(slot) : -1;
  parts_in_front(user, slot, 0);
  gtavi_vparts_reread(user, ws);  // ws -1: nothing to read
  gtavi_vparts_slot live;
  if (ws >= 0 && !s_parts_same[slot] && gtavi_vparts_slot_at(user, ws, &live) == 1 &&
      gtavi_vparts_digests(user, s_digest_new, ws + 1) == ws + 1) {
    s_slot_count[slot] = live.part_count;
    s_slot_digest[slot] = s_digest_new[ws];
    s_rc.shown_count[slot] = live.part_count;
    s_parts_same[slot] = 1;
  }
  gtavi_vparts_part p;
  int r = ws >= 0 && s_parts_same[slot] ? gtavi_vparts_part_at(user, ws, 0, &p) : -1;
  gtavi_rcat_fill_begin(&s_rc, c);
  s_parts_standin = r != 1;
  s_parts_standin_kind = kind;
  if (s_parts_standin) {
    gtavi_rcat_entry(&s_rc, 0xffffffffu, 0,
                     gtavi_tr(kind == PARTS_NO_LIST ? "Reading parts" : "Not available"),
                     GTAVI_CATALOG_UNAVAILABLE);
  }
  const uint32_t shop = parts_shop_split(user, slot);
  s_parts_shop_order = shop && r == 1;
  int labelled = 0;
  if (s_parts_shop_order) {
    for (int32_t i = 0; gtavi_vparts_part_at(user, ws, i, &p) == 1; ++i) {
      if (!p.unlisted && (p.shop_mask & shop)) {
        parts_add_choice(user, slot, i, &p);
      }
    }
  }
  s_parts_more_first = s_rc.n;
  if (s_parts_shop_order) {
    r = gtavi_vparts_part_at(user, ws, 0, &p);
  }
  for (int32_t i = 0; r == 1 && i < (int32_t)GTAVI_RCAT_ENTRIES;
       r = gtavi_vparts_part_at(user, ws, ++i, &p)) {
    const int in_first = !p.unlisted && (p.shop_mask & shop);
    if (!in_first) {
      parts_add_choice(user, slot, i, &p);
    }
    labelled |= p.label_hash != 0;
  }
  gtavi_rcat_fill_end(&s_rc);
  if (s_parts_shop_order) {
    // Keep the full count on the slot row. The catalog lists only the shop prefix,
    // while More reads the remaining entries directly from s_rc.
    gtavi_parts_catalog.entry_count = s_parts_more_first;
    if (s_parts_more_first < s_rc.n) {
      gtavi_format_opts plain = {0};
      gtavi_format_number(s_parts_more_note, (int)sizeof(s_parts_more_note),
                          (int32_t)(s_rc.n - s_parts_more_first), GTAVI_FMT_INT, 0, 0, &plain);
    }
  } else {
    s_parts_more_first = s_rc.n;  // All Parts and vehicles without a known shop class
  }
  gtavi_parts_catalog.no_letters = s_parts_shop_order || !labelled;
}

static const char* parts_unavailable(const gtavi_catalog_entry* e, void* user) {
  const char* stale = parts_stale_reason(
      parts_slot_check(user, e->id == 0xffffffffu ? s_rc.filled : parts_slot(e)), user);
  return stale ? stale : gtavi_vparts_change_unavailable(user);
}

// Live marks from the worker's slots (an install moves "Installed" at once, on the same list).
static int parts_marked(const gtavi_catalog_entry* e, void* user) {
  const int32_t slot = parts_slot(e);
  if (e->id == 0xffffffffu || parts_slot_check(user, slot) != PARTS_CURRENT) {
    return 0;
  }
  gtavi_vparts_slot live;
  return gtavi_vparts_slot_at(user, parts_ws(slot), &live) == 1 && live.installed == parts_index(e);
}
// The part the slot had when the menu first saw this vehicle, which may itself be a custom part.
static const char* parts_meta(const gtavi_catalog_entry* e, void* user) {
  const int32_t slot = parts_slot(e);
  if (e->id == 0xffffffffu || parts_slot_check(user, slot) != PARTS_CURRENT) {
    return 0;
  }
  gtavi_vparts_slot live;
  if (gtavi_vparts_slot_at(user, parts_ws(slot), &live) == 1 && live.stock == parts_index(e)) {
    return "As Found";
  }
  if (parts_is_removal_label(e, user)) {
    return "Removes part";
  }
  return parts_is_derived_label(e, user) ? "Menu name" : 0;
}

// A part's card: its slot, where it sits in the slot's list, what the slot holds now and what it
// held when first seen, and whether the part came only from the car's readback (not the walked
// lists). Built from the worker's cached marks, so it never claims more than the rows do.
static int parts_detail(const gtavi_catalog_entry* e, gtavi_detail* d, void* user) {
  const int32_t slot = parts_slot(e);
  const int32_t idx = parts_index(e);
  if (e->id == 0xffffffffu || slot < 0 || slot >= s_nslots || slot != s_rc.filled ||
      (uint32_t)idx >= s_rc.n || parts_slot_check(user, slot) != PARTS_CURRENT) {
    return 0;
  }
  gtavi_vparts_slot live;
  if (gtavi_vparts_slot_at(user, parts_ws(slot), &live) != 1) {
    return 0;
  }
  // Standing alone (the card), a name says its group: names are only distinct within one.
  const char* g = s_slot_group[slot] ? gtavi_vparts_group_name(s_slot_group[slot]) : 0;
  gtavi_writer w;
  gtavi_writer_init(&w, d->subtitle, GTAVI_DETAIL_SUBTITLE);
  if (!g) {
    gtavi_put(&w, s_rc.names[slot]);
  } else {
    char grp[GTAVI_DETAIL_SUBTITLE];
    const int glen = gtavi_tr_copy(grp, (int)sizeof(grp), g);
    const int sep_len = 4;  // " \xc2\xb7 "
    // The card cuts the name to fit its subtitle and capitalises it: a numbered row keeps its
    // number, and so does a name another slot's card would show alike.
    int avail = GTAVI_DETAIL_SUBTITLE - 1 - sep_len - glen;
    int numbered = (s_slot_flags[slot] & PARTS_DUP) != 0;
    for (int32_t j = 0; !numbered && j < s_nslots; ++j) {
      numbered = j != slot && parts_same_cut(slot, j, avail);
    }
    if (numbered) {
      const int before = w.len;
      gtavi_put(&w, "(");
      gtavi_put_uint(&w, (uint32_t)slot + 1u, 0);
      gtavi_put(&w, ") ");
      avail -= w.len - before;
    }
    if (avail > 0) {
      char base[GTAVI_DETAIL_SUBTITLE];
      const int k = parts_cut(s_slot_base[slot], avail);
      for (int i = 0; i < k; ++i) {
        base[i] = s_slot_base[slot][i];
      }
      base[k] = 0;
      gtavi_put(&w, base);
    }
    gtavi_put(&w, " \xc2\xb7 ");
    gtavi_put(&w, grp);
  }
  char v[GTAVI_DETAIL_VALUE];
  gtavi_writer_init(&w, v, (int)sizeof(v));
  const gtavi_arg a[2] = {GTAVI_ARG_INT((int32_t)idx + 1), GTAVI_ARG_INT((int32_t)live.part_count)};
  gtavi_put_fmt(&w, "{0} of {1}", a, 2);
  gtavi_detail_field_add(d, "In this slot", v);
  const int unknown = live.installed == GTAVI_VP_FIT_UNKNOWN;
  const int installed = live.installed == idx;
  const int found = live.stock == idx;
  gtavi_detail_word_add(d, "Now", unknown ? "Not read" : installed ? "Fitted" : "Not fitted");
  gtavi_detail_word_add(d, "When first seen", found ? "This part" : "Another part or none");
  gtavi_vparts_part p;
  if (gtavi_vparts_part_at(user, parts_ws(slot), idx, &p) == 1 && p.unlisted) {
    gtavi_detail_word_add(d, "Listed", "Read from the car only");
  }
  const int removal = parts_is_removal_label(e, user);
  const int derived = !removal && parts_is_derived_label(e, user);
  if (removal) {
    gtavi_detail_word_add(d, "Effect", "Removes part");
  } else if (derived) {
    gtavi_detail_word_add(d, "Name", "Menu-derived");
  }
  gtavi_detail_text(
      d, 0, 0,
      // Left and Right change the slot without passing its row, so the part says it too.
      s_slot_cat[slot] == PARTS_PLATE_TEXT_HASH && !installed && !removal
          ? GTAVI_PARTS_PLATE_TEXT_WARNING
      : unknown ? "The current part is unconfirmed."
      : removal
          ? (installed ? "This removal choice is active now."
                       : "Cross removes the part in this slot; Restore As Found puts back the "
                         "first part.")
      : derived ? (installed ? "This part is on the car now. Named by the menu from shop data."
                             : "Cross fits it; Restore As Found puts back the first part. Named by "
                               "the menu from shop data.")
                : (installed ? "This part is on the car now."
                             : "Cross fits it in place of the slot's current part; Restore As "
                               "Found puts back the part first seen."));
  return 1;
}

static void parts_activate(const gtavi_catalog_entry* e, void* user) {
  if (e->id == 0xffffffffu || parts_slot_check(user, parts_slot(e)) != PARTS_CURRENT) {
    return;
  }
  if (gtavi_vparts_install(user, parts_ws(parts_slot(e)), parts_index(e))) {
    s_req_slot = parts_slot(e);
    s_req_index = parts_index(e);
    s_more_fitted = -2;
  }
}
static void parts_op(const gtavi_catalog_entry* e, gtavi_op_state* out, void* user) {
  if (parts_slot(e) == s_req_slot && parts_index(e) == s_req_index && parts_ws(s_req_slot) >= 0) {
    gtavi_vparts_op(user, parts_ws(s_req_slot), out);
  }
}

static int32_t parts_cat_slot(const gtavi_catalog_category* c) {
  return (c >= s_rc.cats && c < s_rc.cats + s_rc.ncat) ? (int32_t)(c - s_rc.cats) : -1;
}
// A livery or Plate Text slot's warning, else why a slot reads as it does
// (catalog.category_describe): its name still being read, a game with no name for it, or a name
// another slot shares; on the placeholder, why there are no slots. NULL = the browser's "Browse N
// entries." (or "Nothing in this category yet." for a slot with no parts).
static const char* parts_category_describe(const gtavi_catalog_category* c, void* user) {
  const int32_t slot = parts_cat_slot(c);
  if (s_placeholder) {
    return slot == 0 ? s_placeholder_why : 0;
  }
  if (slot < 0 || slot >= s_nslots || !c->count) {
    return 0;
  }
  if (c->flags & GTAVI_CAT_WARNING) {
    return s_slot_cat[slot] == PARTS_PLATE_TEXT_HASH ? GTAVI_PARTS_PLATE_TEXT_WARNING
                                                     : GTAVI_PARTS_LIVERY_WARNING;
  }
  if ((s_slot_flags[slot] & PARTS_NUMBERED) && s_unnamed_hash[slot]) {
    return s_name_ticks > PARTS_NAME_TICKS
               ? "The game gave no name for this slot, so it shows its place in the list."
               : "Reading this slot's name from the game. Its place in the list shows meanwhile.";
  }
  if (s_slot_flags[slot] & PARTS_NUMBERED) {
    return "This slot has no name, so it shows its place in the list.";
  }
  if (s_slot_flags[slot] & PARTS_DUP) {
    return "Another slot's name is similar or is cut the same way. The number is this slot's place "
           "in the list.";
  }
  if (s_slot_cat[slot] == 0xae729cc4u) {
    return "Named by the menu from the bike shop's Wheels section; the game gives no name.";
  }
  if (s_parts_shown_groups) {
    return parts_shop_split(user, slot) ? "Shop choices first. Other compatible parts, when available, are under More."
                                        : "Lists all compatible parts this vehicle supplies for this slot.";
  }
  return 0;
}
static void parts_restore(const gtavi_catalog_category* c, void* user) {
  const int32_t slot = parts_cat_slot(c);
  if (parts_slot_check(user, slot) == PARTS_CURRENT && gtavi_vparts_restore(user, parts_ws(slot))) {
    s_req_slot = slot;
    s_req_index = -1;  // the slot's action row shows it
    s_more_fitted = -2;
  }
}
static void parts_restore_op(const gtavi_catalog_category* c, gtavi_op_state* out, void* user) {
  const int32_t slot = parts_cat_slot(c);
  if (parts_ws(slot) >= 0 && slot == s_req_slot && s_req_index == -1) {  // not None's (-2)
    gtavi_vparts_op(user, parts_ws(slot), out);
  }
}
static const char* parts_restore_unavailable(const gtavi_catalog_category* c, void* user) {
  if (s_placeholder) {
    return "Nothing to restore yet";
  }
  const char* stale = parts_stale_reason(parts_slot_check(user, parts_cat_slot(c)), user);
  return stale ? stale : gtavi_vparts_change_unavailable(user);
}

// A livery category's "None" (the part-remove diagnostic only): takes the fitted
// livery off the way the stock scripts do. Restore As Found above puts back what the car had.
#define PARTS_NONE_INDEX (-2)          // s_req_index while the None request's state shows
static int32_t parts_shown_slot(void) {
  return s_placeholder ? -1 : parts_cat_slot(gtavi_catalog_category_shown());
}
static void parts_none_fire(int row, int32_t value, void* user) {
  (void)row;
  (void)value;
  const int32_t slot = parts_shown_slot();
  if (parts_slot_check(user, slot) == PARTS_CURRENT && gtavi_vparts_remove(user, parts_ws(slot))) {
    s_req_slot = slot;
    s_req_index = PARTS_NONE_INDEX;
    s_more_fitted = -2;
  }
}
static void parts_none_op(const gtavi_menu_item* it, gtavi_op_state* out, void* user) {
  (void)it;
  const int32_t slot = parts_shown_slot();
  if (parts_ws(slot) >= 0 && slot == s_req_slot && s_req_index == PARTS_NONE_INDEX) {
    gtavi_vparts_op(user, parts_ws(slot), out);
  }
}
static const char* parts_none_reason(const gtavi_menu_item* it, void* user) {
  (void)it;
  const int32_t slot = parts_shown_slot();
  const char* stale = parts_stale_reason(parts_slot_check(user, slot), user);
  if (stale) {
    return stale;
  }
  const char* why = gtavi_vparts_change_unavailable(user);
  gtavi_vparts_slot live;
  if (why || gtavi_vparts_slot_at(user, parts_ws(slot), &live) != 1) {
    return why ? why : "Nothing to change yet";
  }
  if (live.installed == GTAVI_VP_FIT_UNKNOWN) {
    return "The current part is unconfirmed.";
  }
  return live.installed == -1 ? "No livery is fitted now" : 0;
}
static const gtavi_menu_item k_parts_none = {
    GTAVI_ACTION_F("None", parts_none_fire),
    .id = 0x45fc,
    .verb = "Remove",
    .flags = GTAVI_ITEM_NO_PIN | GTAVI_ITEM_EXPERIMENTAL,
    .op = parts_none_op,
    .reason = parts_none_reason,
    .desc =
        "Takes the livery off. Restore As Found puts back the one the car had when the menu "
        "first saw it."};
static const char* parts_more_reason(void* user) {
  const char* stale = parts_stale_reason(parts_slot_check(user, parts_shown_slot()), user);
  return stale ? stale : s_parts_more_first >= s_rc.n ? "All compatible parts are already shown" : 0;
}

static int32_t parts_more_count(void* user) {
  return parts_more_reason(user) ? 0 : (int32_t)(s_rc.n - s_parts_more_first);
}

static const gtavi_catalog_entry* parts_more_entry(int32_t row, void* user) {
  return row >= 0 && row < parts_more_count(user) ? &s_rc.entries[s_parts_more_first + (uint32_t)row] : 0;
}

static const char* parts_more_fit_reason(const gtavi_menu_item* it, void* user) {
  const char* stale = parts_more_reason(user);
  return stale ? stale : parts_unavailable(it->data, user);
}

static void parts_more_fit(int32_t row, int32_t value, void* user) {
  (void)value;
  const gtavi_catalog_entry* e = parts_more_entry(row, user);
  if (e) {
    parts_activate(e, user);
  }
}

static void parts_more_op(const gtavi_menu_item* it, gtavi_op_state* op, void* user) {
  if (!parts_more_reason(user)) {
    parts_op(it->data, op, user);
  }
}

static int parts_more_detail(const gtavi_menu_item* it, gtavi_detail* detail, void* user) {
  return !parts_more_reason(user) && parts_detail(it->data, detail, user);
}

static const gtavi_menu_item* parts_more_row(int32_t row, void* user) {
  static gtavi_menu_item rows[4];
  static unsigned next;
  gtavi_menu_item* it = &rows[next++ & 3u];
  const gtavi_catalog_entry* e = parts_more_entry(row, user);
  if (!e) {
    return 0;
  }
  const char* label = e->label_hash ? parts_label_text(e->label_hash, user) : 0;
  *it = (gtavi_menu_item){
      GTAVI_ACTION_F("", parts_more_fit),
      .id = e->id,
      .flags = GTAVI_ITEM_NO_PIN | GTAVI_ITEM_VERBATIM,
      .verb = "Fit",
      .data = e,
      .reason = parts_more_fit_reason,
      .detail = parts_more_detail,
      .op = parts_more_op,
      .desc = "Another compatible choice for this slot.",
  };
  it->label = label ? label : gtavi_catalog_label(&gtavi_parts_catalog, e);
  it->note = parts_marked(e, user) ? "Installed" : parts_meta(e, user);
  return it;
}

// Binary search over More's ascending fit indices (parts_on_category appends them in index order).
static int32_t parts_more_fitted_at(void* user) {
  const int32_t slot = parts_slot(&s_rc.entries[s_parts_more_first]);
  gtavi_vparts_slot live;
  if (gtavi_vparts_slot_at(user, parts_ws(slot), &live) != 1 || live.installed < 0) {
    return -1;
  }
  const int32_t fitted = live.installed;
  int32_t lo = 0;
  int32_t hi = (int32_t)(s_rc.n - s_parts_more_first) - 1;
  while (lo <= hi) {
    const int32_t mid = lo + (hi - lo) / 2;
    const gtavi_catalog_entry* e = &s_rc.entries[s_parts_more_first + (uint32_t)mid];
    const int32_t idx = e->id == 0xffffffffu ? -1 : parts_index(e);
    if (idx == fitted) {
      return parts_slot(e) == slot ? mid : -1;
    }
    if (idx < fitted) {
      lo = mid + 1;
    } else {
      hi = mid - 1;
    }
  }
  return -1;
}

static int32_t parts_more_fitted_row(void* user) {
  return parts_more_reason(user) ? -1 : parts_more_fitted_at(user);
}

static int32_t parts_more_first_row(void* user) {
  (void)user;
  return s_more_slot == parts_shown_slot() && s_more_fitted >= 0 ? s_more_fitted : 0;
}

// Reuse More's remembered place. Deleting it consumes another memo slot on each return,
// eventually evicting unrelated pages even when only this slot was visited.
static void parts_more_open(const gtavi_menu_item* from, void* user) {
  const int32_t slot = parts_shown_slot();
  parts_in_front(user, slot, 1);
  const int32_t fitted = parts_more_fitted_row(user);  // for the cursor, before the read hides it
  parts_reread(user, slot, 1);
  if (s_more_slot == slot && s_more_fitted == fitted) {
    return;
  }
  const uint32_t from_id = from ? from->id : 0x45fbu;
  gtavi_menu_core* core = user ? gtavi_core_of(user) : 0;
  if (core) {
    gtavi_menu_state* st = &core->state;
    for (int i = 0; i < GTAVI_MENU_MEMO; ++i) {
      if (st->memo[i].page == &g_parts_more_page && st->memo[i].from == from_id) {
        st->memo[i].selected = fitted >= 0 ? fitted : 0;
        st->memo[i].scroll = 0;
        st->memo[i].row_id = 0;
        break;
      }
    }
  }
  s_more_slot = slot;
  s_more_fitted = fitted;
}

static const gtavi_menu_page g_parts_more_page = {
    .title = "More Compatible Parts",
    .crumb = "More",
    .id = 0x4510,
    .on_open = parts_more_open,
    .count = parts_more_count,
    .row = parts_more_row,
    .first_row = parts_more_first_row,
};
static const char* parts_more_describe(const gtavi_menu_item* it, void* user) {
  (void)it;
  (void)user;
  return s_parts_more_first == 0
             ? "No shop choices identified for this slot."
             : "Other parts listed for this vehicle. Their availability in the game's shop can vary.";
}

static gtavi_menu_item s_parts_more = {
    GTAVI_SUBMENU_F("More Compatible Parts", &g_parts_more_page),
    .id = 0x45fbu,
    .flags = GTAVI_ITEM_EXPERIMENTAL | GTAVI_ITEM_NO_PIN,
    .unavailable = parts_more_reason,
    .describe = parts_more_describe,
};

static const gtavi_menu_item* parts_category_row(const gtavi_catalog_category* c, void* user) {
  const int32_t slot = parts_cat_slot(c);
  if (slot >= 0 && slot < s_nslots && gtavi_arm_has(user, GTAVI_ARM_PARTREMOVE) &&
      s_slot_cat[slot] == PARTS_LIVERY_HASH) {
    return &k_parts_none;
  }
  return 0;
}

static const gtavi_menu_item* parts_category_row_next(const gtavi_catalog_category* c, void* user) {
  (void)c;
  if (!s_parts_shop_order || s_parts_more_first >= s_rc.n) {
    return 0;
  }
  s_parts_more.note = parts_more_reason(user)
                          ? 0
                          : (parts_more_fitted_at(user) >= 0 ? "Installed" : s_parts_more_note);
  return &s_parts_more;
}

static int parts_category_actions_last(const gtavi_catalog_category* c, void* user) {
  (void)c;
  (void)user;
  return s_parts_shop_order;
}

// Show Unnamed Slots: a car can list well over a hundred slots, mostly without a name. Those with
// no name key at all are left out unless this first row is on. Which these are is fixed when the
// slots are listed, so rows never come and go while a name is looked up. A slot's remembered place
// keeps its own row id.
static int32_t s_parts_show_unnamed;
// Outside the shop row's groups (never the placeholder, which stands for every group).
static int parts_outside_groups(int32_t i) {
  return s_parts_shown_groups && !s_placeholder && i >= 0 && i < s_nslots &&
         !(s_parts_shown_groups & (1u << s_slot_group[i]));
}
static char s_parts_unnamed_desc[96];
static int32_t parts_unnamed_count(void) {
  int32_t n = 0;
  for (int32_t i = 0; !s_placeholder && i < s_nslots && i < (int32_t)GTAVI_VPARTS_MAX_SLOTS; ++i) {
    n += (s_slot_flags[i] & PARTS_NO_KEY) && !parts_outside_groups(i) ? 1 : 0;
  }
  return n;
}
static int parts_wheels_open(void) {
  const uint32_t groups = (1u << GTAVI_VP_GROUP_WHEELS) | (1u << GTAVI_VP_GROUP_WHEEL_PAINT);
  return s_parts_shown_groups == groups;
}

static int parts_rim_channels(uint32_t category) {
  for (int i = 0; i < GTAVI_PAINT_RIM_ZONE_COUNT; ++i) {
    if (category == gtavi_rim_paint_categories[i][0] ||
        category == gtavi_rim_paint_categories[i][1] ||
        category == gtavi_rim_finish_categories[i]) {
      return 1;
    }
  }
  return 0;
}

static int parts_category_hidden(const gtavi_catalog_category* c, void* user) {
  (void)user;
  const int32_t i = (int32_t)(c - s_rc.cats);
  if (s_placeholder || i < 0 || i >= s_nslots) {
    return 0;
  }
  if (parts_outside_groups(i)) {
    return 1;
  }
  if (parts_wheels_open() && parts_rim_channels(s_slot_cat[i])) {
    return 1;
  }
  return !s_parts_show_unnamed && (s_slot_flags[i] & PARTS_NO_KEY);
}
static const char* parts_unnamed_describe(const gtavi_menu_item* it, void* user) {
  (void)it;
  (void)user;
  gtavi_writer w;
  gtavi_writer_init(&w, s_parts_unnamed_desc, (int)sizeof(s_parts_unnamed_desc));
  const gtavi_arg a = GTAVI_ARG_INT(parts_unnamed_count());
  gtavi_put_fmt(&w,
                s_parts_show_unnamed
                    ? "{0} slots the game gives no name are listed as Slot N."
                    : "{0} slots the game gives no name are hidden. On lists them as Slot N.",
                &a, 1);
  return s_parts_unnamed_desc;
}
static gtavi_menu_item s_parts_unnamed_row = {
    GTAVI_TOGGLE_F("Show Unnamed Slots", &s_parts_show_unnamed, 0), .id = 0x4410,
    .flags = GTAVI_ITEM_NO_PIN, .holds = GTAVI_HOLDS_OPTION, .describe = parts_unnamed_describe};
// The slots page under the worker's group headings (Paint, Wheels and Tyres, Lights...): names are
// part-first and only distinct within their group.
static uint32_t parts_category_group(const gtavi_catalog_category* c, void* user) {
  (void)user;
  const int32_t i = (int32_t)(c - s_rc.cats);
  return (!s_placeholder && i >= 0 && i < s_nslots) ? s_slot_group[i] : 0u;
}
static void rim_paint_op(const gtavi_menu_item* it, gtavi_op_state* out, void* user) {
  (void)it;
  gtavi_paint_op(user, GTAVI_PAINT_KIND_RIM_COLOUR, out);
}
static uint32_t rim_paint_swatch(const gtavi_menu_item* it, void* user) {
  (void)it;
  if (gtavi_need_body_respray(user)) {
    return GTAVI_COLOR_UNKNOWN;
  }
  const int32_t i = gtavi_paint_current_index(user, 3);
  return i < 0 ? GTAVI_COLOR_UNKNOWN : gtavi_paint_palette_color(user, i);
}
static int rim_paint_text(int32_t v, char* buf, int cap, void* user) {
  (void)v;
  const int32_t i = gtavi_paint_current_index(user, 3);
  if (i < 0) {
    buf[0] = 0;
    return 0;
  }
  return gtavi_paint_colour_text(i, buf, cap, user);
}
static void rim_finish_op(const gtavi_menu_item* it, gtavi_op_state* out, void* user) {
  (void)it;
  gtavi_paint_op(user, GTAVI_PAINT_KIND_RIM_FINISH, out);
}
static int rim_finish_text(int32_t v, char* buf, int cap, void* user) {
  (void)v;
  const int32_t i = gtavi_paint_finish_current_index(user, 4);
  if (i < 0) {
    buf[0] = 0;
    return 0;
  }
  return gtavi_rim_finish_name(i, buf, cap, user);
}

static const char* rim_warning_help(const gtavi_menu_item* it, void* user) {
  (void)user;
  return it->id == 0x4430
             ? "Paint can stay on your car after a save. Applies one color to all paintable areas "
               "of the rims. The rim and its layout control where the color shows."
             : "Paint can stay on your car after a save. Applies one shop finish to all paintable "
               "areas of the rims.";
}

static const gtavi_menu_item k_rim_color = {GTAVI_SUBMENU_F("Rim Color", &gtavi_paint_picker_rim),
                                            .id = 0x4430,
                                            .flags = GTAVI_ITEM_NO_PIN | GTAVI_ITEM_WARNING,
                                            .unavailable = gtavi_need_rim_respray,
                                            .op = rim_paint_op,
                                            .swatch = rim_paint_swatch,
                                            .value_text = rim_paint_text,
                                            .describe = rim_warning_help,
                                            .desc = "Paint can stay on your car after a save."};

static const gtavi_menu_item k_rim_finish = {
    GTAVI_SUBMENU_F("Rim Finish", &gtavi_paint_rim_finish_page),
    .id = 0x4431,
    .flags = GTAVI_ITEM_NO_PIN | GTAVI_ITEM_WARNING,
    .unavailable = gtavi_need_rim_respray,
    .op = rim_finish_op,
    .value_text = rim_finish_text,
    .describe = rim_warning_help,
    .desc = "Paint can stay on your car after a save."};

static const gtavi_menu_item* parts_head(void* user) {
  (void)user;
  return parts_wheels_open() ? &k_rim_color : 0;
}

static const gtavi_menu_item* parts_head_next(void* user) {
  (void)user;
  return parts_wheels_open() ? &k_rim_finish : 0;
}

static const gtavi_menu_item* parts_head_third(void* user) {
  (void)user;
  return parts_unnamed_count() > 0 ? &s_parts_unnamed_row : 0;  // only when there are some
}

gtavi_catalog gtavi_parts_catalog = {
    .title = "Parts",
    .activate = parts_activate,
    .unavailable = parts_unavailable,
    .verb = "Fit",
    .page_id = 0x4500,
    .label_text = parts_label_text,
    .category_hint = "Slot",
    .meta = parts_meta,
    .op = parts_op,
    .no_pin = 1,
    .number_prefix = "Part",
    .head = parts_head,
    .head_next = parts_head_next,
    .head_third = parts_head_third,
    .category_hidden = parts_category_hidden,
    .category_group = parts_category_group,
    .group_name = gtavi_vparts_group_name,
    .marked = parts_marked,
    .category_action = "Restore As Found",
    .category_action_verb = "Restore",
    .category_action_desc =
        "Puts back the part this slot had when the menu first saw this vehicle "
        "(which may itself be a custom part).",
    .category_activate = parts_restore,
    .category_op = parts_restore_op,
    .category_unavailable = parts_restore_unavailable,
    .category_row = parts_category_row,
    .category_row_next = parts_category_row_next,
    .category_actions_last = parts_category_actions_last,
    .on_category = parts_on_category,
    .on_open = parts_on_open,
    .opened_from = parts_opened_from,
    .focus_category = parts_focus_category,
    .tick = parts_tick,
    .notice = parts_notice,
    .detail = parts_detail,
    .category_describe = parts_category_describe,
};

// The groups the vehicle's walked slots fall in (bit = GTAVI_VP_GROUP_*), refreshed when the list
// generation moves; `known` = 0 while the walk has not listed this vehicle (asking starts it).
static uint32_t s_offer_gen;
static uint32_t s_offer_groups;
static int s_offer_known;
static uint32_t parts_offered_groups(void* user, int* known) {
  const uint32_t gen = gtavi_vparts_gen(user);
  if (!s_offer_known || gen != s_offer_gen) {
    const int n = gtavi_vparts_slots(user, gtavi_car_slots, (int)GTAVI_VPARTS_MAX_SLOTS);
    s_offer_known = n >= 0;
    s_offer_gen = gen;
    s_offer_groups = 0;
    for (int i = 0; i < n; ++i) {
      s_offer_groups |= gtavi_car_slots[i].group < 32u ? 1u << gtavi_car_slots[i].group : 0u;
    }
  }
  *known = s_offer_known;
  return s_offer_groups;
}
const char* gtavi_parts_shop_reason(const gtavi_menu_item* it, void* user) {
  const char* why = gtavi_parts_row_unavailable(user);
  const int32_t shop = it ? parts_shop_of(it->id) : -1;
  if (why || shop < 0) {
    return why;
  }
  int known = 0;
  const uint32_t offered = parts_offered_groups(user, &known);
  return known && !(offered & k_parts_shop[shop].groups) ? "This vehicle has none" : 0;
}

// The Parts row: a build without the parts walk says where the player can act instead.
const char* gtavi_parts_row_unavailable(void* user) {
  return gtavi_vparts_unavailable(user);
}

void gtavi_parts_row_op(const gtavi_menu_item* it, gtavi_op_state* out, void* user) {
  (void)it;
  gtavi_vparts_op(user, -1, out);  // the walk: loading while it runs, failed with its reason
}
