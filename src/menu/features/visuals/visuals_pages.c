// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) RaringM
// Visuals page: its rows and the effect browser.

#include "menu/features/visuals/visuals_pages.h"
#include "menu/features/menu_pages.h"
#include "menu/features/settings/settings_pages_appearance.h"
#include "menu/ui/menu_catalog.h"
#include "menu/ui/menu_format.h"

// The game's timecycle modifiers (catalog_effects.h, generated from the game's common.rpf) in the
// shared browser. An effect the game already has on screen is never replaced. Clear Effect,
// Turn Off All Features and unloading clear only ours.
#include "generated/catalog_effects.h"  // static tables for this file only

static uint32_t s_fx_cached_id;
static const char* s_fx_cached_label;
static char s_fx_browse_desc[160];
static char s_fx_clear_desc[128];
static char s_fx_op_desc[144];

static void effect_activate(const gtavi_catalog_entry* e, void* user) {
  if (e) {
    s_fx_cached_id = e->id;
    s_fx_cached_label = gtavi_catalog_label(&k_effect_catalog, e);
    gtavi_effect_request((gtavi_worker_mem*)user, e->id);
  }
}
static const char* effect_unavailable(const gtavi_catalog_entry* e, void* user) {
  return gtavi_effect_unavailable((const gtavi_worker_mem*)user, e ? e->id : 0);
}
static int effect_marked(const gtavi_catalog_entry* e, void* user) {
  return e && e->id == gtavi_effect_active((const gtavi_worker_mem*)user);
}
static const char* effect_meta(const gtavi_catalog_entry* e, void* user) {
  return effect_marked(e, user) ? "Active" : 0;
}
static const char* effect_entry_desc(const gtavi_catalog_entry* e, void* user) {
  // A clipped label already leads the help panel with its full name.
  return effect_marked(e, user) ? "Clear Effect removes this look." : "Cross applies this look.";
}
GTAVI_SHARED const gtavi_catalog k_effect_catalog = {.title = "Screen Effects",
                                                     .categories = gtavi_effect_classes,
                                                     .category_count = GTAVI_EFFECT_CLASS_COUNT,
                                                     .entries = gtavi_effect_entries,
                                                     .entry_count = GTAVI_EFFECT_COUNT,
                                                     .activate = effect_activate,
                                                     .unavailable = effect_unavailable,
                                                     .verb = "Apply",
                                                     .category_hint = "Category",
                                                     .page_id = 0x6100,
                                                     .strings = gtavi_effect_strings,
                                                     .meta = effect_meta,
                                                     .describe = effect_entry_desc,
                                                     .marked = effect_marked,
                                                     .marked_note = "Active"};

// The cache supplies a static name, never ownership. Direct requests can bypass activation.
static const char* effect_active_name(void* user) {
  const uint32_t id = gtavi_effect_active((const gtavi_worker_mem*)user);
  if (!id) {
    return 0;
  }
  if (id != s_fx_cached_id) {
    s_fx_cached_id = id;
    gtavi_menu_item row;
    s_fx_cached_label =
        gtavi_catalog_entry_item(&row, k_effect_catalog.page_id, id, 0, 0, user) ? row.label : 0;
  }
  return s_fx_cached_label;
}
static int effect_active_value(int32_t value, char* buf, int cap, void* user) {
  (void)value;
  if (!gtavi_effect_active((const gtavi_worker_mem*)user)) {
    return 0;
  }
  const char* name = effect_active_name(user);
  return name ? gtavi_str_copy(buf, cap, name) : gtavi_tr_copy(buf, cap, "Active");
}
static const char* effect_browse_desc(const gtavi_menu_item* it, void* user) {
  (void)it;
  const char* name = effect_active_name(user);
  if (!name) {
    return 0;
  }
  gtavi_writer w;
  gtavi_writer_init(&w, s_fx_browse_desc, (int)sizeof(s_fx_browse_desc));
  const gtavi_arg a = gtavi_arg_raw(name, GTAVI_RAW_DISPLAY_NAME);
  gtavi_put_fmt(&w, "Active: {0}. Effects use the game's internal names.", &a, 1);
  return s_fx_browse_desc;
}
static const char* effect_clear_desc(const gtavi_menu_item* it, void* user) {
  (void)it;
  const char* name = effect_active_name(user);
  if (!name) {
    return 0;
  }
  gtavi_writer w;
  gtavi_writer_init(&w, s_fx_clear_desc, (int)sizeof(s_fx_clear_desc));
  const gtavi_arg a = gtavi_arg_raw(name, GTAVI_RAW_DISPLAY_NAME);
  gtavi_put_fmt(&w, "Removes {0}, the effect the menu applied.", &a, 1);
  return s_fx_clear_desc;
}
static void effect_clear_op(const gtavi_menu_item* it, gtavi_op_state* out, void* user) {
  (void)it;
  out->status = gtavi_status_effect(user);
  if (out->status != GTAVI_STATUS_FAILED) {
    return;
  }
  const char* name = effect_active_name(user);
  if (!name) {
    out->text = "Clear not confirmed. Press Cross to retry.";
    return;
  }
  gtavi_writer w;
  gtavi_writer_init(&w, s_fx_op_desc, (int)sizeof(s_fx_op_desc));
  const gtavi_arg a = gtavi_arg_raw(name, GTAVI_RAW_DISPLAY_NAME);
  gtavi_put_fmt(&w, "Clear not confirmed. Press Cross to retry: {0}.", &a, 1);
  out->text = s_fx_op_desc;
}

// Visuals > Camera.
static int32_t g_first_person;

static const gtavi_menu_item k_visuals_items[] = {
    {GTAVI_CATALOG_ITEM_F("Screen Effects", &k_effect_catalog), .id = 0x0601,
     .value_text = effect_active_value, .describe = effect_browse_desc,
     .desc = "Browse screen effects and color looks by category. Effects use the game's "
             "internal names. Cross applies one."},
    {GTAVI_ACTION_F("Clear Effect", gtavi_feature_effect_clear), .id = 0x0602, .verb = "Clear",
     .unavailable = gtavi_need_effect, .op = effect_clear_op, .value_text = effect_active_value,
     .describe = effect_clear_desc, .desc = "Removes the effect the menu applied."},
    {GTAVI_SUBMENU_F("On-Screen Info", &gtavi_onscreen_info_page), .id = 0x0605,
     .desc = "Readouts over the game, also with the menu closed: speed, position, street, clock, "
             "area, frame rate and the speedometer."},
    GTAVI_SECTION("Camera"),
    {GTAVI_TOGGLE_F("First Person", &g_first_person, gtavi_feature_first_person), .id = 0x0603,
     .holds = GTAVI_HOLDS(GTAVI_HELD_FIRST_PERSON), .target = GTAVI_TARGET_PLAYER,
     .op = gtavi_first_person_op,
     .desc = "Holds the first-person camera on foot and in a vehicle. Turning it off gives the "
             "camera back to you."},
    // No Camera Shake (0x0604) was withdrawn: the shake query it relied on reports only shakes a
    // script starts on the gameplay director, so nothing seen in play was stopped. Its id stays
    // retired.
};
GTAVI_SHARED const gtavi_menu_page g_visuals_page = {GTAVI_PAGE_F("Visuals", k_visuals_items),
                                                     .id = 0x0600, .crumb = "Visuals",
                                                     .hidden = gtavi_rows_hidden};
