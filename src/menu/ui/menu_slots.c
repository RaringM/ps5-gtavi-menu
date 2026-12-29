// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) RaringM
// Rows of a provider page from a list of slots (menu_slots.h).

#include "menu_slots.h"

static int32_t slot_rows(const gtavi_slot* s, void* user) {
  if ((!s->item && !s->row) || (s->offered && !s->offered(user)) ||
      (s->item && !gtavi_item_offered(s->item, user))) {
    return 0;
  }
  if (s->item || !s->count) {
    return 1;
  }
  const int32_t c = s->count(user);
  return c > 0 ? c : 0;
}

int32_t gtavi_slots_count(const gtavi_slot* s, int n, void* user) {
  int32_t total = 0;
  for (int i = 0; i < n; ++i) {
    total += slot_rows(&s[i], user);
  }
  return total;
}

const gtavi_menu_item* gtavi_slots_row(const gtavi_slot* s, int n, int32_t r, void* user) {
  if (r < 0) {
    return 0;
  }
  for (int i = 0; i < n; ++i) {
    const int32_t c = slot_rows(&s[i], user);
    if (r < c) {
      return s[i].row ? s[i].row(r, user) : s[i].item;
    }
    r -= c;
  }
  return 0;
}
