// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) RaringM
#pragma once

// The browser for catalogs the daemon serves (menu_dcat.h): lists too large for the worker's
// memory.

#include "menu/core/blob_linkage.h"
#include "menu/core/menu_dcat.h"
#include "menu/ui/menu_item.h"

#include <stdint.h>

// A daemon catalog view: the catalog the browser lists by group and Search, and what its entries
// do.
typedef struct gtavi_dcat_view {
  uint32_t catalog;  // GTAVI_DCAT_*
  uint32_t page_id;  // the groups page; its entries page is page_id + 1, Search page_id + 2
  const char* title;
  const char* verb;
  void (*activate)(const gtavi_dcat_entry* e, void* user);
  const char* (*unavailable)(const gtavi_dcat_entry* e, void* user);
  void (*op)(const gtavi_dcat_entry* e, gtavi_op_state* out, void* user);
  void (*label)(const gtavi_dcat_entry* e, char* out, int cap);  // the row's name
  const char* (*describe)(const gtavi_dcat_entry* e, void* user);
  // Optional: entries open this page instead of acting (its on_open reads the entry's id from the
  // row: the low 32 bits of the entry id folded with the high ones).
  gtavi_menu_page* child;
  // Optional: told which row opened the view (who it acts on, as catalog.opened_from).
  void (*opened_from)(const gtavi_menu_item* from, void* user);
  int32_t no_game_name;  // 1 = the description does not end with "Game name: ..."
  int32_t menu_words;    // 1 = the group names are menu words: shown in the menu's language
  uint32_t row_flags;    // opening row flags for favorites, which bypass that row
  uint32_t beta_flags;   // entries with any of these flags are tagged BETA
  // Optional: rows listed below Search and above the groups (the page's own controls), and a bound
  // on the groups listed (0 = every group; else only those whose index is below it). Search finds
  // every entry.
  const gtavi_menu_item* head;
  int32_t head_n;
  uint32_t groups_max;
  // Optional: entry flags served first (gtavi_dcat_req.prefer); 0 = the catalog's order.
  uint32_t (*prefer)(void* user);
  // Optional: changes when the recipient of an entry action is replaced, even in the same order.
  uint32_t (*subject_generation)(const void* user);
#if GTAVI_WITH_NAMES_RT
  // Optional display override by group id. The buffer starts with the catalog label.
  void (*group_label)(uint64_t id, char* out, int cap, void* user);
  // Optional: the row's name from the game's text, before `label` (1 = written; 0 = use `label`).
  int (*label_rt)(const gtavi_dcat_entry* e, char* out, int cap, void* user);
  // Optional: Search's description while the view says how far its names have been learned.
  const char* (*search_note)(void* user);
  uint32_t (*search_revision)(const void* user);  // reissue an open query at the boundaries of a name pass
#endif
} gtavi_dcat_view;

// The browser's pages and helpers the name cache and the pages use.
GTAVI_SHARED const gtavi_dcat_entry* gtavi_browser_entry_of(const gtavi_menu_item* it);
GTAVI_SHARED const gtavi_dcat_entry* gtavi_browser_group_at(uint32_t i);
// The name cache wants the shared window: 1 when it is free (an answer the browser has not taken is
// dropped; its pages ask again).
GTAVI_SHARED int gtavi_browser_release(void* user);
GTAVI_SHARED void gtavi_browser_shown_name(char* out, int cap, const char* name);
GTAVI_SHARED_DECL gtavi_menu_page gtavi_browser_groups_page;
// The view of `page_id` among those whose entries pin, or NULL: the menu's list of them
// (menu_pages.c), which favourites name by page_id.
GTAVI_SHARED const gtavi_dcat_view* gtavi_dview_of(uint32_t page_id);
