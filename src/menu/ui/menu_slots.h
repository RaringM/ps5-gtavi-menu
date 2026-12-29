// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) RaringM
#pragma once

#include "menu_item.h"

#include <stdint.h>

// A provider page's rows declared in order as slots, so that no page computes a row's position by
// hand.
// - A slot is a fixed row (`item`), or a run of `count` rows, each from `row(k)` with k counted
//   from 0 in the run. `count` NULL = one row, for a row built when it is asked for. With both,
//   `row(0)` builds one row from the template `item`, and `count` is not read. With neither, the
//   slot has no rows.
// - A slot is left out, and the rows after it move up, when its `offered` returns 0 or this build
//   does not offer its `item` (`.needs`, gtavi_item_offered). What a build can do belongs in
//   `.needs`; `offered` is for rows the page shows only at times.
//
// The page's own count and row callbacks are one-line calls to the two functions below.
typedef struct gtavi_slot {
  const gtavi_menu_item* item;
  int32_t (*count)(void* user);
  const gtavi_menu_item* (*row)(int32_t k, void* user);
  int (*offered)(void* user);  // NULL = always
} gtavi_slot;

// The number of slots in a table declared as an array.
#define GTAVI_SLOT_N(s) ((int)(sizeof(s) / sizeof((s)[0])))

// The rows the slots show now.
int32_t gtavi_slots_count(const gtavi_slot* s, int n, void* user);
// Row r of the slots, or NULL past the end. Walks the slots, calling offered and count each time,
// and keeps nothing: count and row agree within a frame when the callbacks do.
const gtavi_menu_item* gtavi_slots_row(const gtavi_slot* s, int n, int32_t r, void* user);
