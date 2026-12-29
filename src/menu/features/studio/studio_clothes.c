// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) RaringM
// Character Studio: whether the game changed a character's clothes after the menu did (studio.h).
// The menu writes whole looks, so a look made before such a change would take the new clothes off.

#include "generated/catalog_wardrobe_categories.h"
#include "menu/features/studio/studio.h"

static gtavi_cs_row s_clothes_left[2][GTAVI_CS_ROWS];
static uint32_t s_clothes_left_n[2];
static uint64_t s_clothes_first[2];  // under GTAVI_CS_LOST_FIRST

// Headwear, eyewear and handwear come and go in play: a helmet on a motorbike, a hat that falls
// off. A stock script (947D998BD81F7AC1, function 07A7E7, decompiled line 254579) lists
// these; those without a word here have no item in the wardrobe catalog.
static const uint32_t k_clothes_passing[] = {
    0xc2670cd3u,
    0x119f1244u,  // helmets
    0x9925c067u,  // hats
    0x6bc93976u, 0xbc87a0f7u, 0xa490a55au,
    0xbf718b3au,  // wraps
    0xeabe0032u,  // gloves
    0x7a4cdfc3u,  // goggles
    0xd49a5421u,  // sunglasses
    0xaa762282u,  // glasses
    0xfaf8f32fu,
    0x7505ef42u,  // masks
    0xb8f8d0aeu,  // bandanas
    0xf9ad1a06u,
};

static int clothes_listed(const uint32_t* list, uint32_t n, uint32_t category) {
  for (uint32_t i = 0; i < n; ++i) {
    if (list[i] == category) {
      return 1;
    }
  }
  return 0;
}

GTAVI_SHARED GTAVI_OUTLINE int gtavi_cs_no_garment(uint32_t category) {
  return category == 0x83cc4207u ||  // dirt
         clothes_listed(gtavi_wardrobe_condition, GTAVI_WARDROBE_CONDITION_COUNT, category) ||
         clothes_listed(gtavi_wardrobe_bodyshape, GTAVI_WARDROBE_BODYSHAPE_COUNT, category);
}

// The one place that says which rows never count as other clothes: the passing ones above and what
// is nothing to wear.
static int clothes_ignored(uint32_t category) {
  return clothes_listed(k_clothes_passing, sizeof(k_clothes_passing) / sizeof(k_clothes_passing[0]),
                        category) ||
         gtavi_cs_no_garment(category);
}

// 0 for an item the registry does not know. It may be a garment: it counts. Walks the registry.
static uint32_t clothes_category(void* user, uint32_t id) {
  gtavi_cs_item item;
  return gtavi_cs_lookup(user, id, &item) ? item.category : 0u;
}

// Whether `a` has a row without its equal in `b`. Rows pair one to one. With `user`, unpaired rows
// that never count are left out; the registry is walked for those only.
static int clothes_extra(void* user, const gtavi_cs_row* a, uint32_t na, const gtavi_cs_row* b,
                         uint32_t nb) {
  uint8_t used[GTAVI_CS_ROWS];
  for (uint32_t k = 0; k < GTAVI_CS_ROWS; ++k) {
    used[k] = 0;
  }
  for (uint32_t i = 0; i < na; ++i) {
    uint32_t k = 0;
    while (k < nb && (used[k] || b[k].item != a[i].item || b[k].state != a[i].state)) {
      ++k;
    }
    if (k < nb) {
      used[k] = 1;
    } else if (!user || !clothes_ignored(clothes_category(user, a[i].item))) {
      return 1;
    }
  }
  return 0;
}

GTAVI_SHARED int gtavi_cs_rows_same(const gtavi_cs_row* a, uint32_t na, const gtavi_cs_row* b,
                                    uint32_t nb) {
  return na == nb && !clothes_extra(0, a, na, b, nb);
}

static int clothes_differ(void* user, const gtavi_cs_row* a, uint32_t na, const gtavi_cs_row* b,
                          uint32_t nb) {
  return clothes_extra(user, a, na, b, nb) || clothes_extra(user, b, nb, a, na);
}

// The same number for the same garments in any order, 0 without any. The registry is walked once
// per row, so only when the rows are not those of the call before.
static uint64_t clothes_sum(void* user, const gtavi_cs_row* rows, uint32_t n) {
  static uint64_t s_sum[2];  // of every row, of the garments
  uint64_t sum[2] = {0, 0};
  for (int garments = 0; garments < 2; ++garments) {
    for (uint32_t i = 0; i < n; ++i) {
      if (!garments || !gtavi_cs_no_garment(clothes_category(user, rows[i].item))) {
        const uint64_t x = (((uint64_t)rows[i].item << 32) | rows[i].state) * 0xbf58476d1ce4e5b9ull;
        sum[garments] += (x ^ (x >> 29)) * 0x94d049bb133111ebull;
      }
    }
    if (sum[0] == s_sum[0]) {
      return s_sum[1];
    }
  }
  s_sum[0] = sum[0];
  s_sum[1] = sum[1];
  return sum[1];
}

GTAVI_SHARED int gtavi_cs_clothes_still(gtavi_worker_mem* m, const gtavi_cs_row* now, uint32_t n) {
  static uint64_t s_sum;
  static uint32_t s_tick, s_reads;
  const uint64_t sum = clothes_sum(m, now, n) + gtavi_cs_outfit_epoch();  // of one character
  s_reads = sum == s_sum && m->tick_count == s_tick + 1u ? s_reads + 1u : 1u;
  s_sum = sum;
  s_tick = m->tick_count;
  return s_reads >= GTAVI_CS_CHANGED_READS;
}

GTAVI_SHARED int gtavi_cs_first_keep(gtavi_worker_mem* m, uint32_t character,
                                     const gtavi_cs_row* rows) {
  gtavi_cs_original* original = &m->cs_original[character - 1u];
  if ((original->unresolved || (original->lost & GTAVI_CS_LOST_STAY)) &&
      !(original->lost & GTAVI_CS_LOST_FIRST)) {
    s_clothes_first[character - 1u] = clothes_sum(m, rows, original->count);
    original->lost |= GTAVI_CS_LOST_FIRST;
  }
  return (original->lost & GTAVI_CS_LOST_FIRST) && s_clothes_first[character - 1u];
}

GTAVI_SHARED int gtavi_cs_first_worn(gtavi_worker_mem* m, uint32_t character,
                                     const gtavi_cs_row* now, uint32_t n) {
  const uint64_t sum = clothes_sum(m, now, n);
  return sum && sum == s_clothes_first[character - 1u];
}

GTAVI_SHARED void gtavi_cs_first_back(gtavi_cs_original* original) {
  original->unresolved = 0;
  original->lost &= (uint8_t)~(GTAVI_CS_LOST_FIRST | GTAVI_CS_LOST_STAY);
  original->changed = 0;
}

GTAVI_SHARED void gtavi_cs_clothes_left(uint32_t character, const gtavi_cs_row* rows, uint32_t n) {
  for (uint32_t i = 0; i < n; ++i) {
    s_clothes_left[character - 1u][i] = rows[i];
  }
  s_clothes_left_n[character - 1u] = n;
}

GTAVI_SHARED int gtavi_cs_clothes_changed(void* user, uint32_t character, const gtavi_cs_row* now,
                                          uint32_t n, const gtavi_cs_row* original,
                                          uint32_t original_n) {
  return clothes_differ(user, now, n, s_clothes_left[character - 1u],
                        s_clothes_left_n[character - 1u]) &&
         !(original && !clothes_differ(user, now, n, original, original_n));
}

static __attribute__((noinline)) int clothes_row_in(const gtavi_cs_row* rows, uint32_t n,
                                                    const gtavi_cs_row* row, int any_state) {
  for (uint32_t i = 0; i < n; ++i) {
    if (rows[i].item == row->item && (any_state || rows[i].state == row->state)) {
      return 1;
    }
  }
  return 0;
}

static int clothes_category_worn(void* user, const gtavi_cs_row* now, uint32_t n,
                                 uint32_t category) {
  for (uint32_t i = 0; category && i < n; ++i) {
    if (clothes_category(user, now[i].item) == category) {
      return 1;
    }
  }
  return 0;
}

// Whether something the menu did to `original` is still there. An item new with the menu's look
// counts in any state, one of the original's own only in the state the menu gave it. What the menu
// took off counts while nothing of its category is worn.
static int clothes_menu_change(void* user, uint32_t character, const gtavi_cs_row* now, uint32_t n,
                               const gtavi_cs_row* original, uint32_t original_n) {
  const gtavi_cs_row* left = s_clothes_left[character - 1u];
  const uint32_t left_n = s_clothes_left_n[character - 1u];
  for (uint32_t i = 0; i < n; ++i) {
    const int fresh = !clothes_row_in(original, original_n, &now[i], 1);
    if (clothes_row_in(left, left_n, &now[i], fresh) &&
        !clothes_row_in(original, original_n, &now[i], 0) &&
        !gtavi_cs_no_garment(clothes_category(user, now[i].item))) {
      return 1;
    }
  }
  for (uint32_t i = 0; i < original_n; ++i) {
    if (!clothes_row_in(left, left_n, &original[i], 1) &&
        !clothes_row_in(now, n, &original[i], 1)) {
      const uint32_t category = clothes_category(user, original[i].item);
      if (!gtavi_cs_no_garment(category) && !clothes_category_worn(user, now, n, category)) {
        return 1;
      }
    }
  }
  return 0;
}

GTAVI_SHARED void gtavi_cs_clothes_dropped(gtavi_worker_mem* m, uint32_t character,
                                           const gtavi_cs_row* now, uint32_t n,
                                           const gtavi_cs_row* original) {
  gtavi_cs_original* kept = &m->cs_original[character - 1u];
  if (clothes_menu_change(m, character, now, n, original, kept->count)) {
    kept->lost |= GTAVI_CS_LOST_STAY;
    gtavi_cs_first_keep(m, character, original);
  }
}
