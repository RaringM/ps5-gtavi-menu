// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) RaringM
#pragma once

#include "menu/core/blob_linkage.h"
#include "menu/core/menu_dcat.h"
#include "menu/ui/menu_nav.h"
#include "menu/ui/menu_scene.h"

#include <stdint.h>

// The name cache: names of catalog entries by id, asked of the daemon's catalog service a few at a
// time and kept in a small ring (ui/menu_names.c has how and when it asks).
#define GTAVI_NAME_CACHE 32
#define GTAVI_NAME_CAP GTAVI_SCENE_LABEL  // a full row label (menu_pages.h PEOPLE_NAME_CAP)
// GTAVI_NAME_UNNAMED: listed without a name, as every wardrobe item is in a build without game
// text. Its flags count; its name reads as missing, so each caller's own fallback names it.
enum {
  GTAVI_NAME_WANTED = 1,
  GTAVI_NAME_ASKED,
  GTAVI_NAME_NAMED,
  GTAVI_NAME_UNLISTED,
  GTAVI_NAME_UNNAMED
};
// The same cache names wardrobe items (GTAVI_DCAT_WARDROBE): slots are keyed by catalog and id, and
// one request asks one catalog.
typedef struct {
  uint64_t model;
  uint8_t state;  // 0 = empty, PN_*
  uint8_t catalog;
  uint16_t drawn;  // the gtavi_names_want_drawn call that last found it in the drawn window
  uint8_t flags;   // the entry's flags from the answer that named it (a favourite's entry)
  char name[GTAVI_NAME_CAP];  // for an unnamed wardrobe entry, its public heading instead
  uint8_t wardrobe_group;
  uint16_t wardrobe_number;
#if GTAVI_WITH_NAMES_RT
  uint8_t rt;            // last settled game text lookup (PN_RT_*)
  uint32_t rt_epoch;     // gtavi_dcat_key_epoch when it was made
  gtavi_dcat_keys keys;  // a wardrobe entry's keys, from the answer that listed it
#endif
} gtavi_name_slot;
GTAVI_SHARED gtavi_name_slot* gtavi_name_find(uint32_t catalog, uint64_t model);
GTAVI_SHARED uint32_t gtavi_name_flags(uint32_t catalog, uint64_t id);
GTAVI_SHARED void gtavi_name_label(char* out, int cap, const char* name, int nth);
GTAVI_SHARED const char* gtavi_ped_name(uint64_t model);
GTAVI_SHARED const char* gtavi_name_of(uint32_t catalog, uint64_t model);
GTAVI_SHARED const char* gtavi_ped_name_peek(uint64_t model);
GTAVI_SHARED const char* gtavi_name_peek(uint32_t catalog, uint64_t model);
GTAVI_SHARED void gtavi_names_retry(void);
GTAVI_SHARED int gtavi_name_same(const char* a, const char* b);
GTAVI_SHARED void gtavi_names_service(void* user);
GTAVI_SHARED void gtavi_names_superseded(void);
GTAVI_SHARED void gtavi_names_release_drawn(void);
#if GTAVI_WITH_NAMES_RT
// A wardrobe item's name from the game's text for its keys (names_rt): "Garment, Colourway", with
// its place among colourways that read alike (" (2 of 3)"). A name too long for `cap` - 1 bytes is
// cut at a word with "..." and keeps its place as " 2/3", as the catalog generator does it. Returns
// 1 when written, 0 while a key is still being looked up, -1 when no key gave text or `cap` has no
// room for a cut name. The caller then keeps its fallback, so a partial or made-up name never
// shows.
GTAVI_SHARED int gtavi_wardrobe_rt_name(void* user, const gtavi_dcat_keys* k, char* out, int cap);
#endif
GTAVI_SHARED void gtavi_names_want_drawn(
    const gtavi_menu_state* st, const gtavi_menu_page* page, int32_t n, uint32_t catalog,
    int (*ids_of)(int32_t first, int count, uint64_t* out, void* user), void* user);
