// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) RaringM
#pragma once

// Names taken from the game's own text while it runs. Paint names are in every build.
// GTAVI_WITH_NAMES_RT adds Character Studio's garment names, Search over them and the Studio
// headings; the diag-studio and hud-probe blobs leave these out.
//
// m->names_rt_enabled decides at run time whether anything is looked up. When it is off, every row
// shows what a build without these names shows. With GTAVI_WITH_NAMES_RT, on or off, names from the
// game's text also follow a change of the game's language while the menu is open; without it they
// follow at the next opening.
#ifndef GTAVI_WITH_NAMES_RT
#define GTAVI_WITH_NAMES_RT 1
#endif
// The readout's text residency sample: the names-rt blob only.
#ifndef GTAVI_WITH_NAMES_SAMPLE
#define GTAVI_WITH_NAMES_SAMPLE 0
#endif

// names_rt_resident: which of the game's text tables were loaded at the last sample (read only: one
// is-loaded read per table, and one lookup of a key that only that table holds). The sample bit
// marks a reading.
//
// The table bits (0x01..0x08) are read afresh at every sample. The key bits are the text cache's
// answer, and only a set one means something:
// - A set key bit can outlive its table. The cache is cleared only when the menu opens (a sample
//   due on that tick waits one tick for it) or the game's language changes; otherwise an entry goes
//   when other lookups replace it.
// - A clear key bit is no evidence that the table is absent. The lookup budget may be spent, a
//   retry pending or a miss settled.
#define GTAVI_NAMES_RT_R_VEHICLEMOD 0x01u     // idb_vehiclemod loaded (on demand: held by pn_*)
#define GTAVI_NAMES_RT_R_CLOTHING 0x02u       // idb_clothing loaded (with its Story Mode part)
#define GTAVI_NAMES_RT_R_COSMETIC 0x04u       // idb_cosmetic loaded
#define GTAVI_NAMES_RT_R_SHOP_MENU 0x08u      // idb_shop_menu loaded
#define GTAVI_NAMES_RT_R_CLOTHING_KEY 0x10u   // a Story Mode clothing key's text, cache-backed
#define GTAVI_NAMES_RT_R_COSMETIC_KEY 0x20u   // a cosmetic key's text, cache-backed
#define GTAVI_NAMES_RT_R_SHOP_MENU_KEY 0x40u  // a shop heading key's text, cache-backed
#define GTAVI_NAMES_RT_R_SAMPLED 0x80u        // a sample was taken
#define GTAVI_NAMES_RT_PERIOD 30u             // ticks between residency samples
// The tables sampled (joaat of their names) and the key each is asked for. The clothing key is
// held only by the Story Mode part attached to idb_clothing, so its text proves that part in.
#define GTAVI_NAMES_RT_TABLE_CLOTHING 0x8868de77u   // idb_clothing
#define GTAVI_NAMES_RT_TABLE_COSMETIC 0x59ca1380u   // idb_cosmetic
#define GTAVI_NAMES_RT_TABLE_SHOP_MENU 0xfa0954f4u  // idb_shop_menu
#define GTAVI_NAMES_RT_KEY_CLOTHING 0x0e4ce3c3u
#define GTAVI_NAMES_RT_KEY_COSMETIC 0x5b204000u
#define GTAVI_NAMES_RT_KEY_SHOP_MENU 0x48f89121u

#if GTAVI_WITH_NAMES_RT
#include "menu/core/blob_linkage.h"

#include <stdint.h>

struct gtavi_worker_mem;
// One lookup of `hash` against the tick's budget, cleaned into `out` and never stored in the text
// cache the visible rows use (game_text.c): its length, 0 for a miss, -1 when the budget is spent.
int gtavi_worker_text_fetch(struct gtavi_worker_mem* m, uint32_t hash, char* out, uint32_t cap);
// The wardrobe learning pass (worker_daemon_catalogs.c), after the scene is published.
GTAVI_SHARED void gtavi_dcat_learn_tick(struct gtavi_worker_mem* m);
#endif
