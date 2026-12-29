// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) RaringM
// A persisted setting, stated once.
//
// The preferences hold settings as {id, value} pairs (core/menu_prefs.h). An owner lists its
// settings in one table of the type below, ended by a line whose id is 0. What is stored, what a
// load takes, what Reset Menu Settings puts back and the note beside the id in prefs.ini are all
// read from that line. Each owner's array expands one macro from generated/menu_settings_tables.h.
// Only that header uses the macros below to construct the rows.
//
// Appearance keeps a table of its own (settings_pages_appearance.c): its defaults come from the
// theme file, not from the source. Keep Features On and a catalog's Browse By store a set of pairs,
// not one value each, and keep their own functions.
#pragma once

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
  uint32_t id;
  int32_t value;
} gtavi_setting;

typedef struct {
  uint32_t id;           // what it is stored under: never renumbered, never given to another
  uint32_t mem;          // the worker's: the offset of its field in the worker memory
  int32_t* value;        //   ...unless this is set: the menu's variable, the one its row changes
  const uint8_t* codes;  // what value lo + i is stored as (NULL: as itself)
  uint16_t row;          // the row that shows it (0: no row of any build)
  int16_t def;           // the default: what a load without the id gives and Reset puts back
  int16_t lo, hi;        // the valid values, both included
} gtavi_setting_desc;
_Static_assert(sizeof(gtavi_setting_desc) == 32, "a table line is 32 bytes of the blob");
// A line, in the order it is read: for a variable of the menu, and for a field of the worker
// memory.
#define GTAVI_SETTING(id, row, variable, def, lo, hi, codes) \
  {id, 0, variable, codes, row, def, lo, hi}
// The store reads and writes a worker's field as int32_t: a field of another width does not
// compile.
#define GTAVI_SETTING_FIELD(field)     \
  (offsetof(gtavi_worker_mem, field) + \
   0 * sizeof(char[sizeof(((gtavi_worker_mem*)0)->field) == sizeof(int32_t) ? 1 : -1]))
#define GTAVI_SETTING_WORKER(id, row, field, def, lo, hi) \
  {id, GTAVI_SETTING_FIELD(field), 0, 0, row, def, lo, hi}
#define GTAVI_SETTINGS_TABLE_MAX 8  // the most settings in one table (the store's buffers)

// Where the value is: `mem` is the worker memory, for a setting of the worker. Only the worker
// passes one: a page gives 0, and its rows are shown a worker's setting by the worker.
static inline int32_t* gtavi_setting_at(const gtavi_setting_desc* d, void* mem) {
  return d->value ? d->value : (int32_t*)(void*)((uint8_t*)mem + d->mem);
}

// What `v` is stored as. A value outside the range is stored as the default's.
static inline int32_t gtavi_setting_code(const gtavi_setting_desc* d, int32_t v) {
  v = v >= d->lo && v <= d->hi ? v : d->def;
  return d->codes ? d->codes[v - d->lo] : v;
}

// The value a stored number stands for, into *v; 0 when no valid value is stored as it (a number
// past the range, or a code this build does not offer), and *v is left.
static inline int gtavi_setting_take(const gtavi_setting_desc* d, int32_t stored, int32_t* v) {
  for (int32_t i = d->lo; d->codes && i <= d->hi; ++i) {
    if (d->codes[i - d->lo] == stored) {
      *v = i;
      return 1;
    }
  }
  if (d->codes || stored < d->lo || stored > d->hi) {
    return 0;
  }
  *v = stored;
  return 1;
}

// The pairs of table `t` to store: every setting with `all`, else those that differ from their
// default. The count, or -1 when `cap` is too small (nothing partial is a success).
static inline int gtavi_settings_export(const gtavi_setting_desc* t, void* mem, int all,
                                        gtavi_setting* out, int cap) {
  int n = 0;
  for (; t->id; ++t) {
    const int32_t v = *gtavi_setting_at(t, mem);
    if (!all && gtavi_setting_code(t, v) == gtavi_setting_code(t, t->def)) {
      continue;
    }
    if (!out || n >= cap) {
      return -1;
    }
    out[n].id = t->id;
    out[n++].value = gtavi_setting_code(t, v);
  }
  return n;
}

// Every setting of `t` to its default, then each of the `n` pairs with an id of the table and a
// valid value is taken. Silent: no row callback runs. The pairs taken.
static inline int gtavi_settings_restore(const gtavi_setting_desc* t, void* mem,
                                         const gtavi_setting* in, int n) {
  int taken = 0;
  for (; t->id; ++t) {
    int32_t* const p = gtavi_setting_at(t, mem);
    *p = t->def;
    for (int j = 0; in && j < n; ++j) {
      if (in[j].id == t->id) {
        taken += gtavi_setting_take(t, in[j].value, p);
      }
    }
  }
  return taken;
}

#ifdef __cplusplus
}
#endif
