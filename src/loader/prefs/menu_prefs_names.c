// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) RaringM
// The names written as comments beside the ids in prefs.ini, so that a person reading the file
// knows which row an id is. The tables are generated and sorted by id.

#include "menu/core/menu_prefs.h"

#include "generated/menu_prefs_names.h"

#include <stddef.h>

static const char* note_find(const gtavi_prefs_note* table, size_t n, uint32_t id) {
  size_t lo = 0;
  while (lo < n) {
    const size_t mid = lo + (n - lo) / 2;
    if (table[mid].id == id) {
      return table[mid].note;
    }
    if (table[mid].id < id) {
      lo = mid + 1;
    } else {
      n = mid;
    }
  }
  return NULL;
}

const char* gtavi_prefs_row_note(uint32_t id) {
  return note_find(k_prefs_row_notes, sizeof(k_prefs_row_notes) / sizeof(k_prefs_row_notes[0]), id);
}

const char* gtavi_prefs_setting_note(uint32_t id) {
  if (id > GTAVI_PREFS_FEATURES_FIRST &&
      id <= GTAVI_PREFS_FEATURES_FIRST + GTAVI_PREFS_FEATURES_ROW_MAX) {
    return gtavi_prefs_row_note(id - GTAVI_PREFS_FEATURES_FIRST);
  }
  return note_find(k_prefs_setting_notes,
                   sizeof(k_prefs_setting_notes) / sizeof(k_prefs_setting_notes[0]), id);
}

int gtavi_prefs_row_is_toggle(uint32_t id) {
  for (size_t i = 0; i < sizeof(k_prefs_toggle_rows) / sizeof(k_prefs_toggle_rows[0]); ++i) {
    if (k_prefs_toggle_rows[i] == id) {
      return 1;
    }
  }
  return 0;
}
