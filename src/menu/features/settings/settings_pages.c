// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) RaringM
// Settings page: Turn Off All Features, reset, input and language, the notification history and
// Keep Features On.

#include "menu/features/settings/settings_pages.h"
#include "menu/core/worker_access.h"
#include "menu/features/menu_pages.h"
#include "menu/features/people/people_pages.h"
#include "menu/features/settings/settings_pages_appearance.h"
#include "menu/features/settings/settings_pages_keep.h"
#include "menu/features/spawning/spawning_pages.h"
#include "menu/features/weapons/weapons_pages.h"
#include "menu/features/weapons/weapons_pages_loadouts.h"
#include "menu/features/world/world.h"
#include "menu/ui/menu_catalog.h"
#include "menu/ui/menu_slots.h"

static const char* const k_tip_styles[GTAVI_TIP_STYLE_COUNT] = {"Glyphs", "Buttons", "Plain"};

// Settings > Turn Off All Features: every gameplay toggle that is on goes off through its own
// callback, so the worker releases what it holds in the normal way, and Weather returns to Natural.
// It walks the gameplay pages, so a new toggle is covered without being listed here. Settings and
// Visuals > On-Screen Info are left alone.
static void features_off_page(const gtavi_menu_page* page, void* user, int depth, int all) {
  if (!page || page == &g_settings_page || page == &g_spawn_options_page ||
      page == &gtavi_onscreen_info_page || depth > 4) {
    return;
  }
  for (int32_t i = 0; i < page->item_count; ++i) {
    const gtavi_menu_item* it = &page->items[i];
    if (it->kind == GTAVI_ITEM_SUBMENU) {
      features_off_page(it->child, user, depth + 1, all);
    } else if (it->kind == GTAVI_ITEM_TOGGLE && it->value &&
               (all || gtavi_item_value(it, user))) {
      *it->value = 0;
      gtavi_item_fire(it, i, 0, user);
    } else if ((it->flags & GTAVI_ITEM_HOLDS) && it->value &&
               (it->kind == GTAVI_ITEM_STEPPER || it->kind == GTAVI_ITEM_SLIDER)) {
      // Natural weather / normal speed / stock top speed / opaque / the game's own traffic: ours
      // off. The rest value is option 0 of a stepper and the maximum of a slider (menu_item.h).
      const int32_t rest = it->kind == GTAVI_ITEM_SLIDER ? it->max : 0;
      if (all || gtavi_item_value(it, user) != rest) {
        *it->value = rest;
        gtavi_item_fire(it, i, rest, user);
      }
    }
  }
}
// Every toggle and held row off through its own callback or binding: the one walk Turn Off All and
// retirement share. Retirement passes `all`: a request can be set without its row showing it, so
// every row's callback runs with its rest value, whatever the row shows.
static void gtavi_menu_release_selected(void* user, int all, uint32_t classes) {
#define GTAVI_RELEASE_PAGE_JOB(unit, id, kind, label, state, stop, host_case) \
  if (classes & GTAVI_RELEASE_##kind) {                                       \
    stop(user);                                                               \
  }
#include "menu/core/units.def"
  if (classes & GTAVI_RELEASE_STOP) {
    wr_forget();  // a look row's result is not shown over the restore
    s_people_req_row = s_people_req_actor = 0;  // the dismissal batch is not a person's last order
    features_off_page(&gtavi_menu_root, user, 0, all);
    // Keep Up lives on a provider page the walk does not reach.
    gtavi_feature_keep_up(0, 0, user);
  }
  if (classes & GTAVI_RELEASE_REVERT) {
    // A Weather Types entry may be held while the stepper still reads Natural.
    gtavi_weather_release_ours((gtavi_worker_mem*)user);
    gtavi_feature_effect_clear(0, 0, user);  // ours only, never a game effect
  }
}

void gtavi_menu_release_rows(void* user, int all) {
  gtavi_menu_release_selected(user, all, GTAVI_RELEASE_ALL);
}
// Tip Style is a stored setting: the worker's tip follows, and the input range is mirrored.
static void tip_style_changed(int row, int32_t value, void* user) {
  gtavi_feature_tip_style(row, value, user);
  gtavi_ui_input_settings_changed(row, value, user);
}

// Settings > Input and Language and the Controls Tip's style, stored in
// GTAVI_PREFS_UI_INPUT_FIRST..LAST and mirrored by the worker like Appearance: the generation
// moves on every user change of these rows.
static const uint8_t k_lang_codes[GTAVI_LANGS] = GTAVI_LANG_CODES;
const gtavi_setting_desc gtavi_ui_input_settings[] = {
    GTAVI_SETTINGS_UI_INPUT,
    {0},
};
static uint32_t s_ui_input_gen;
void gtavi_ui_input_settings_changed(int row, int32_t v, void* user) {
  (void)row;
  (void)v;
  (void)user;
  ++s_ui_input_gen;
}
uint32_t gtavi_ui_input_settings_generation(void) {
  return s_ui_input_gen;
}

// Settings > Reset Menu Settings: each setting of every table goes back to its default through
// the row a user would press, so every side effect of a change happens once (language, keyboard,
// the worker's copies), and Reset Appearance gives the look from menu-theme.ini. Saved places,
// builds, loadouts, outfits, favourites and Recent stay; so does a stored id this build does not
// know. No feature is switched off: Turn Off All does that.
static void reset_row(uint32_t id, int32_t value, void* user) {
  int32_t at = -1;
  const gtavi_menu_item* it = gtavi_fav_find(&gtavi_menu_root, id, &at);
  if (!it || !gtavi_item_fires(it)) {
    return;  // a row this build does not offer, or one a page builds at run time
  }
  if (it->value) {
    *it->value = value;
  }
  gtavi_item_fire(it, at, value, user);
}
// After a load, from the worker: the row of one of its settings shows the loaded value.
void gtavi_setting_show(uint32_t row, int32_t value) {
  const gtavi_menu_item* it = gtavi_fav_find(&gtavi_menu_root, row, 0);
  if (it && it->value) {
    *it->value = value;
  }
}
GTAVI_SHARED int32_t s_people_keep_up;  // Keep Up's row lives on a page built per person (below)
static uint32_t s_reset_tick;
static void settings_reset(int row, int32_t value, void* user) {
  (void)row;
  (void)value;
  const gtavi_worker_mem* m = (const gtavi_worker_mem*)user;
  const gtavi_setting_desc* t;
  for (unsigned i = 0; (t = gtavi_settings_table(i)) != 0; ++i) {
    for (; t->id; ++t) {
      reset_row(t->row, t->def, user);
    }
  }
  reset_row(0x910f, 0, user);  // Reset Appearance
  // Two rows live on pages built at run time, so they are set here through their own change path.
  gtavi_keep_on = 0;
  gtavi_keep_switch(0, 0, user);  // Keep Features On: its own Off forgets the kept list
  s_people_keep_up = 0;
  gtavi_feature_keep_up(0, 0, user);
  gtavi_catalog_views_reset();
  s_reset_tick = m && gtavi_tick_of(m) ? gtavi_tick_of(m) : 1u;
}
static void settings_reset_op(const gtavi_menu_item* it, gtavi_op_state* out, void* user) {
  (void)it;
  const gtavi_worker_mem* m = (const gtavi_worker_mem*)user;
  if (m && s_reset_tick && gtavi_recent(m, s_reset_tick)) {
    out->status = GTAVI_STATUS_DONE;
    out->text = "Reset; saved items and favorites kept";
  }
}

static const char* settings_release_unavailable(void* user) {
  return gtavi_release_in_progress(user) ? "Release in progress" : 0;
}

static void features_off(int row, int32_t value, void* user) {
  (void)row;
  (void)value;
  if (settings_release_unavailable(user)) {
    return;
  }
  const uint32_t classes = GTAVI_RELEASE_STOP | GTAVI_RELEASE_REVERT;
  gtavi_release_capture(user, classes);
  gtavi_menu_release_selected(user, 0, classes);
  gtavi_keep_forget_all();
  gtavi_all_off_begin_selected(user, classes);
}

static void restore_all(int row, int32_t value, void* user) {
  (void)row;
  (void)value;
  gtavi_restore_all_begin(user);
}

// What the row removes: a build without the weapon pickup feature has none to name.
static char s_restore_ask[96] = "Remove menu-placed props and menu-spawned people?";
static const char* restore_all_desc(const gtavi_menu_item* it, void* user) {
  (void)it;
  if (!gtavi_arm_has(user, GTAVI_ARM_PICKUP)) {
    return 0;
  }
  gtavi_str_copy(s_restore_ask, (int)sizeof(s_restore_ask),
                 "Remove menu-placed props, an uncollected weapon pickup and menu-spawned people?");
  return "Removes placed props, an outstanding weapon pickup and people spawned by the menu.";
}

// The controller keyboard's System Keyboard row (menu_keyboard.h) over the worker's gtavi_syskb_*.
// Its many results map onto the component's five:
// - pending; accepted; closed (the player's back, or we ended it);
// - busy, refused for now: the game's keyboard or another system dialog holds the screen, no
//   foreground user, the game closed ours, or Init answered the firmware's busy code;
// - failed, and will likely fail again: not found, the panel query, any other Init error, an
//   unreadable result, a close that did not release. The worker's status names which.
static int syskb_enabled(void* user) {
  return gtavi_syskb_enabled(user);
}
static const char* syskb_unavailable(void* user) {
  return gtavi_syskb_unavailable(user);
}
static int syskb_passing(void* user) {
  return gtavi_syskb_passing(user);
}
static int syskb_result(void* user, uint32_t token, char* out, int cap) {
  const int r = gtavi_syskb_result(user, token, out, cap);
  switch (r) {
    case GTAVI_SK_R_NONE:
      return GTAVI_KEYBOARD_SYS_PENDING;
    case GTAVI_SK_R_ACCEPTED:
      return GTAVI_KEYBOARD_SYS_ACCEPTED;
    case GTAVI_SK_R_CANCELLED:
    case GTAVI_SK_R_ABORTED:
      return GTAVI_KEYBOARD_SYS_CANCELLED;
    case GTAVI_SK_R_REFUSED_STOCK:
    case GTAVI_SK_R_REFUSED_BUSY:
    case GTAVI_SK_R_REFUSED_USER:
    case GTAVI_SK_R_LOST:
      return GTAVI_KEYBOARD_SYS_BUSY;
    case GTAVI_SK_R_INIT_FAILED:
      return gtavi_syskb_init_busy(user, 0) ? GTAVI_KEYBOARD_SYS_BUSY : GTAVI_KEYBOARD_SYS_FAILED;
    default:
      return GTAVI_KEYBOARD_SYS_FAILED;
  }
}
static int syskb_status(void* user, char* buf, int cap) {
  if (gtavi_syskb_init_busy(user, 1) && cap > 0) {
    return gtavi_str_copy(buf, cap, "System keyboard busy");
  }
  return gtavi_syskb_status(user, buf, cap);
}
const gtavi_keyboard_system gtavi_keyboard_system_hooks = {.enabled = syskb_enabled,
                                                           .unavailable = syskb_unavailable,
                                                           .open = gtavi_syskb_open,
                                                           .result = syskb_result,
                                                           .cancel = gtavi_syskb_cancel,
                                                           .status = syskb_status,
                                                           .passing = syskb_passing};
static const char* const k_keyboard_layouts[GTAVI_KEYBOARD_LAYOUTS] = {"ABC", "QWERTY"};
static const char* const k_text_entries[GTAVI_TEXT_ENTRIES] = {"System", "Controller"};
// The keyboard's fallback note (menu_keyboard.h gtavi_keyboard_toast).
void gtavi_keyboard_toast(void* user, const char* text) {
  if (user) {
    gtavi_menu_core* const c = gtavi_core_of(user);
    gtavi_toast_push_formatted(&c->toasts, c->now_ms, GTAVI_TOAST_WARN, text);
  }
}
void gtavi_keyboard_show_name(void* user, const gtavi_menu_item* from) {
  if (user) {
    gtavi_menu_reset_memo(&gtavi_core_of(user)->state, from, 0);
  }
}
// Each language by its own name (a reader looking for theirs finds it in any language).
static const char* const k_languages[GTAVI_LANGS] = GTAVI_LANG_NAMES;

// Settings > Recent Notifications: the toasts that went by or were filtered out, newest first
// (history kept by menu_toast.h). Each row is the toast's text ("x3" when it repeated), with its
// kind as a word and its age as the note; the description holds the whole text. Rows are built on
// demand in a small ring, like the other provider pages, and are never pinned. Clear empties the
// history; it stays outside the rotating row ids.
#define NOTE_ROW_ID GTAVI_ID_RANGE(0x0910u, 0x093fu, "recent notifications, by entry")
#define NOTE_ROW_SLOTS 32u
#define NOTE_EMPTY_ID 0x0908u
#define NOTE_CLEAR_ID 0x090du
_Static_assert(NOTE_ROW_SLOTS >= 2u * GTAVI_TOAST_LOG &&
                   (NOTE_ROW_SLOTS & (NOTE_ROW_SLOTS - 1u)) == 0u,
               "recent notification ids cover two ring generations");
static gtavi_menu_item s_note_ring[4];
static char s_note_label[4][GTAVI_SCENE_LABEL];
static char s_note_note[4][24];
static char s_note_desc[GTAVI_TOAST_TEXT + 96];
static uint32_t s_note_next;

// A burst can replace the whole history between two views. Advance by at most one ring
// so the new rows never reuse a visible or remembered id from the previous view.
static uint32_t note_cursor(const gtavi_toasts* t) {
  static uint32_t head, cursor;
  const uint32_t added = t->log_head - head;
  if (added) {
    head = t->log_head;
    cursor += added < GTAVI_TOAST_LOG ? added : GTAVI_TOAST_LOG;
  }
  return cursor;
}

static uint32_t note_row_id(const gtavi_toasts* t, uint32_t i) {
  return NOTE_ROW_ID + ((note_cursor(t) - 1u - i) & (NOTE_ROW_SLOTS - 1u));
}

static const gtavi_toast_entry* note_entry_for_id(const gtavi_toasts* t, uint32_t id) {
  if (!t || id < NOTE_ROW_ID || id >= NOTE_ROW_ID + NOTE_ROW_SLOTS) {
    return 0;
  }
  const uint32_t slot = id - NOTE_ROW_ID;
  const uint32_t idx = ((note_cursor(t) - 1u) - slot) & (NOTE_ROW_SLOTS - 1u);
  return gtavi_toast_log_at(t, idx);
}

static const char* note_kind_word(int kind) {
  return kind == GTAVI_TOAST_ERROR     ? gtavi_tr("Error")
         : kind == GTAVI_TOAST_WARN    ? gtavi_tr("Warning")
         : kind == GTAVI_TOAST_SUCCESS ? gtavi_tr("Done")
                                       : gtavi_tr("Info");
}

// "<1 min", "12 min", "3 h": minutes, so a row's text holds still while it is read.
static void note_age(gtavi_writer* w, uint32_t age_ms) {
  const uint32_t min = age_ms / 60000u;
  if (!min) {
    gtavi_put(w, "<1 min");
    return;
  }
  gtavi_put_int(w, (int32_t)(min < 60u ? min : min / 60u));
  gtavi_put(w, min < 60u ? " min" : " h");
}

static const gtavi_toasts* note_log(void* user) {
  const gtavi_worker_mem* m = (const gtavi_worker_mem*)user;
  return m ? &gtavi_core_of(m)->toasts : 0;
}

static int32_t notes_count(void* user) {
  const gtavi_toasts* t = note_log(user);
  const uint32_t n = t && t->log_count <= GTAVI_TOAST_LOG ? t->log_count : 0;
  return 1 + (int32_t)n;  // the entries, then Clear (or the empty row)
}

static const char* notes_clear_reason(void* user) {
  const gtavi_toasts* t = note_log(user);
  return t && t->log_count ? 0 : "Nothing to clear";
}
static void notes_clear(int row, int32_t value, void* user) {
  (void)row;
  (void)value;
  gtavi_worker_mem* m = (gtavi_worker_mem*)user;
  if (!m) {
    return;
  }
  gtavi_menu_core* c = gtavi_core_of(m);
  if (c->log_seen != c->toasts.log_rev) {
    return;  // an unseen result or repeat arrived since the player last saw the list
  }
  gtavi_toast_log_clear(&c->toasts);
}
static void notes_open(const gtavi_menu_item* from, void* user) {
  gtavi_worker_mem* m = (gtavi_worker_mem*)user;
  if (!m || !from || !from->child) {
    return;
  }
  gtavi_menu_core* c = gtavi_core_of(m);
  // Keep focus on a still-retained notification across reopen; never reopen onto Clear, the empty
  // row, or an evicted entry's old position.
  for (int i = 0; i < GTAVI_MENU_MEMO; ++i) {
    const gtavi_menu_memo* memo = &c->state.memo[i];
    if (memo->page == from->child && memo->from == from->id) {
      if (!note_entry_for_id(&c->toasts, memo->row_id)) {
        gtavi_menu_reset_memo(&c->state, from, 0);
      }
      break;
    }
  }
}
static const gtavi_menu_item k_notes_empty = {
    GTAVI_INFO_F("No notifications yet", 0, 0), .id = NOTE_EMPTY_ID,
    .desc =
        "Results the menu reports are listed here as they come, newest first, even with "
        "Notifications set to Important or Off."};
static const gtavi_menu_item k_notes_clear = {
    GTAVI_ACTION_F("Clear List", notes_clear),
    .id = NOTE_CLEAR_ID,
    .verb = "Clear List",
    .flags = GTAVI_ITEM_NO_PIN,
    .unavailable = notes_clear_reason,
    .desc = "Empties this list. Notifications on the screen stay until they fade."};

static const char* notes_describe(const gtavi_menu_item* it, void* user) {
  const gtavi_toasts* t = note_log(user);
  const gtavi_toast_entry* e = note_entry_for_id(t, it->id);
  if (!e) {
    return 0;
  }
  gtavi_writer w;
  gtavi_writer_init(&w, s_note_desc, (int)sizeof(s_note_desc));
  const gtavi_arg text = e->formatted ? gtavi_arg_raw(e->text, GTAVI_RAW_RESOLVED_TEXT)
                                      : (gtavi_arg)GTAVI_ARG_WORD(e->text);
  const gtavi_arg a[3] = {gtavi_arg_raw(note_kind_word(e->kind), GTAVI_RAW_RESOLVED_TEXT), text,
                          GTAVI_ARG_INT(e->count)};
  gtavi_put_fmt(&w, e->count > 1 ? "{0}: {1} ({2} times in a row)." : "{0}: {1}.", a, 3);
  return s_note_desc;
}

static const gtavi_menu_item* notes_row(int32_t i, void* user) {
  const gtavi_toasts* t = note_log(user);
  const gtavi_toast_entry* e = gtavi_toast_log_at(t, (uint32_t)i);
  if (!e) {
    return t && t->log_count ? &k_notes_clear : &k_notes_empty;
  }
  const uint32_t k = s_note_next++ & 3u;
  gtavi_menu_item* it = &s_note_ring[k];
  const int reserve = e->count > 9 ? 4 : e->count > 1 ? 3 : 0;
  const int text_cap = GTAVI_SCENE_LABEL - reserve;
  const int o = e->formatted ? gtavi_str_copy(s_note_label[k], text_cap, e->text)
                             : gtavi_tr_copy(s_note_label[k], text_cap, e->text);
  if (e->count > 1) {
    gtavi_writer w;
    gtavi_writer_init(&w, s_note_label[k] + o, GTAVI_SCENE_LABEL - o);
    gtavi_put(&w, " x");
    gtavi_put_int(&w, e->count);
  }
  gtavi_writer nw;
  gtavi_writer_init(&nw, s_note_note[k], (int)sizeof(s_note_note[k]));
  gtavi_put(&nw, note_kind_word(e->kind));
  gtavi_put(&nw, ", ");
  note_age(&nw, gtavi_core_of(user)->now_ms - e->ms);
  const gtavi_menu_item row = {
      GTAVI_INFO_F(s_note_label[k], 0, 0),
      .id = note_row_id(t, (uint32_t)i),
      .flags = GTAVI_ITEM_SELECTABLE | GTAVI_ITEM_NO_PIN | GTAVI_ITEM_VERBATIM,
      .note = s_note_note[k],
      .icon = e->kind == GTAVI_TOAST_SUCCESS ? GTAVI_ICON_CHECK
              : e->kind >= GTAVI_TOAST_WARN  ? GTAVI_ICON_WARNING
                                             : GTAVI_ICON_INFO,
      .describe = notes_describe};
  *it = row;
  return it;
}
static const gtavi_menu_page g_notes_page = {.title = "Recent Notifications",
                                             .crumb = "Notifications",
                                             .id = 0x0907,
                                             .flags = GTAVI_PAGE_TOAST_LOG,
                                             .on_open = notes_open,
                                             .count = notes_count,
                                             .row = notes_row};

// Settings > Keep Features On (settings_pages_keep.h): the switch, then one row per kept feature
// with what the restore at load did. The rows are never pinned; Turn Off All Features empties the
// list.
// The base + the kept entry's place
#define KEEP_ROW_ID GTAVI_ID_RANGE(0x0950u, 0x097fu, "a kept feature, by place")
#define KEEP_UNKNOWN_ID 0x094fu
static gtavi_menu_item s_keep_ring[4];
static char s_keep_label[4][48];
static uint32_t s_keep_next;
static char s_keep_desc[160];
static const gtavi_menu_item k_keep_switch = {
    GTAVI_TOGGLE_F("Keep Features On", &gtavi_keep_on, gtavi_keep_switch), .id = 0x0941,
    .holds = GTAVI_HOLDS_OPTION,
    .desc =
        "Features left on for you or the world come back when the menu loads, once allowed, but "
        "only the ones listed here. Off forgets the list; settings still save."};
static const gtavi_menu_item k_keep_unknown = {
    GTAVI_INFO_F("Kept features no longer in the menu", 0, 0), .id = KEEP_UNKNOWN_ID,
    .flags = GTAVI_ITEM_SELECTABLE | GTAVI_ITEM_NO_PIN,
    .desc = "Saved by another version of the menu. They are left out when the list is saved next."};
static const char* keep_note_word(uint8_t r) {
  switch (r) {
    case GTAVI_KEEP_RESTORED:
      return "Restored";
    case GTAVI_KEEP_WAITING:
      return "Waiting";
    case GTAVI_KEEP_REFUSED:
    case GTAVI_KEEP_FAILED:
      return "Not restored";
    case GTAVI_KEEP_ASKED:
      return "Asked";
    case GTAVI_KEEP_NOT_ADMITTED:
      return "No longer kept";
    default:
      return "Kept";
  }
}
static const char* keep_describe(const gtavi_menu_item* row, void* user) {
  const int32_t i = (int32_t)(row->id - KEEP_ROW_ID);
  if (i < 0 || i >= gtavi_keep.n) {
    return 0;
  }
  int32_t src;
  const gtavi_menu_item* it = gtavi_fav_find(&gtavi_menu_root, gtavi_keep.e[i].id, &src);
  const char* why = it ? gtavi_item_unavailable(it, user) : 0;
  char* o = s_keep_desc;
  char* const end = s_keep_desc + sizeof(s_keep_desc) - 1;
  switch (gtavi_keep.e[i].result) {
    case GTAVI_KEEP_RESTORED:
      o += gtavi_str_copy(o, (int)(end - o + 1), gtavi_tr("Turned back on when the menu loaded."));
      break;
    case GTAVI_KEEP_REFUSED:
      o += gtavi_str_copy(o, (int)(end - o + 1), gtavi_tr("Not turned back on at load:"));
      o += gtavi_str_copy(o, (int)(end - o + 1), " ");
      o += gtavi_str_copy(o, (int)(end - o + 1),
                          gtavi_tr(why && why[0] ? why : "it was busy or asked first."));
      o += gtavi_str_copy(o, (int)(end - o + 1), " ");
      o += gtavi_str_copy(o, (int)(end - o + 1), gtavi_tr("It is tried again next time."));
      break;
    case GTAVI_KEEP_FAILED:
      o += gtavi_str_copy(o, (int)(end - o + 1),
                          gtavi_tr("Turned on at load, but it did not take effect. It is tried "
                                   "again next time."));
      break;
    case GTAVI_KEEP_ASKED:
      o += gtavi_str_copy(o, (int)(end - o + 1),
                          gtavi_tr("Asked to turn back on when the menu loaded; the menu could "
                                   "not confirm it took effect."));
      break;
    case GTAVI_KEEP_NOT_ADMITTED:
      o += gtavi_str_copy(o, (int)(end - o + 1),
                          gtavi_tr("This build no longer offers it as a kept feature (test "
                                   "version, or not available here). It is left out from now on."));
      break;
    default:
      o += gtavi_str_copy(o, (int)(end - o + 1),
                          gtavi_tr("Turned back on the next time the menu loads. Turn it off on "
                                   "its own page to stop keeping it."));
      break;
  }
  *o = 0;
  return s_keep_desc;
}
static int32_t keep_kept_count(void* user) {
  (void)user;
  return gtavi_keep.n;
}
static int keep_unknown_shown(void* user) {
  (void)user;
  return gtavi_keep.unknown != 0;
}
static const gtavi_menu_item* keep_kept_row(int32_t i, void* user) {
  (void)user;
  const gtavi_keep_entry* e = &gtavi_keep.e[i];
  int32_t src;
  const gtavi_menu_item* it = gtavi_fav_find(&gtavi_menu_root, e->id, &src);
  const uint32_t k = s_keep_next++ & 3u;
  char* l = s_keep_label[k];
  char* const le = l + sizeof(s_keep_label[k]) - 1;
  l += gtavi_str_copy(l, (int)(le - l + 1), it ? gtavi_tr(it->label) : "?");
  const int stepper =
      it && it->kind == GTAVI_ITEM_STEPPER && e->value > 0 && e->value < it->option_count;
  if (stepper || (it && it->kind == GTAVI_ITEM_SLIDER)) {
    l += gtavi_str_copy(l, (int)(le - l + 1), ": ");
    const int room = (int)(le - l + 1);
    if (it->value_text) {
      it->value_text(e->value, l, room, 0);
    } else if (stepper) {
      gtavi_str_copy(l, room, gtavi_tr(it->options[e->value]));
    } else {
      gtavi_format_number(l, room, e->value, it->fmt, it->decimals, it->suffix, 0);
    }
    *le = 0;
  }
  const gtavi_menu_item row = {GTAVI_INFO_F(s_keep_label[k], 0, 0),
                               .id = KEEP_ROW_ID + (uint32_t)i,
                               .flags = GTAVI_ITEM_SELECTABLE | GTAVI_ITEM_NO_PIN,
                               .note = keep_note_word(e->result),
                               .icon = e->result == GTAVI_KEEP_RESTORED ? GTAVI_ICON_CHECK
                                       : e->result == GTAVI_KEEP_REFUSED ||
                                               e->result == GTAVI_KEEP_FAILED ||
                                               e->result == GTAVI_KEEP_NOT_ADMITTED
                                           ? GTAVI_ICON_WARNING
                                           : GTAVI_ICON_INFO,
                               .describe = keep_describe};
  s_keep_ring[k] = row;
  return &s_keep_ring[k];
}
// The switch, the kept rows, then a note for kept ids the menu no longer has.
static const gtavi_slot k_keep_slots[] = {
    {.item = &k_keep_switch},
    {.count = keep_kept_count, .row = keep_kept_row},
    {.item = &k_keep_unknown, .offered = keep_unknown_shown},
};
static int32_t keep_count(void* user) {
  return gtavi_slots_count(k_keep_slots, GTAVI_SLOT_N(k_keep_slots), user);
}
static const gtavi_menu_item* keep_row(int32_t r, void* user) {
  return gtavi_slots_row(k_keep_slots, GTAVI_SLOT_N(k_keep_slots), r, user);
}
static const gtavi_menu_page g_keep_page = {.title = "Keep Features On",
                                            .crumb = "Keep On",
                                            .id = 0x0940,
                                            .count = keep_count,
                                            .row = keep_row};

static const gtavi_menu_item k_settings_items[] = {
    {GTAVI_ACTION_F("Turn Off All Features", features_off), .id = 0x0904, .verb = "Turn Off",
     .flags = GTAVI_ITEM_DESTRUCTIVE,
     .confirm = "Turn off features? Spawned people stay and may still follow.",
     .unavailable = settings_release_unavailable, .op = gtavi_all_off_op,
     .desc = "Stops active features, restores temporary effects and empties the Keep Features On "
             "list. Spawned people stay until you remove them."},
    {GTAVI_ACTION_F("Remove Spawned People and Objects", restore_all), .id = 0x090e,
     .verb = "Remove", .flags = GTAVI_ITEM_DESTRUCTIVE, .confirm = s_restore_ask,
     .unavailable = settings_release_unavailable, .op = gtavi_restore_all_op,
     .describe = restore_all_desc, .desc = "Removes placed props and people spawned by the menu."},
    {GTAVI_SUBMENU_F("Appearance", &gtavi_appearance_page), .id = 0x0903,
     .desc = "Restyle the menu: theme, accent, size, position and more. Changes apply live."},
    {GTAVI_SUBMENU_F("Recent Notifications", &g_notes_page), .id = 0x0909, .op = gtavi_save_status,
     .desc = "The results the menu reported lately, newest first, including ones you missed or "
             "filtered out."},
    {GTAVI_SUBMENU_F("Keep Features On", &g_keep_page), .id = 0x090b,
     .desc = "Restores features left on for you or the world when the menu loads (once, not on a "
             "later save), but only the ones listed inside, and says what happened."},
    {GTAVI_ACTION_F("Reset Menu Settings", settings_reset), .id = 0x090c, .verb = "Reset",
     .flags = GTAVI_ITEM_DESTRUCTIVE, .confirm = "Reset every menu setting?",
     .op = settings_reset_op,
     .desc = "Appearance, input, language, spawn options, No-Clip Speed, Keep Up, Browse By views "
             "and Keep Features On go back to defaults. Saved items and favorites stay."},
    GTAVI_SECTION("Controls Tip"),
    {GTAVI_STEPPER_F("Tip Style", &gtavi_tip_style, k_tip_styles, GTAVI_TIP_STYLE_COUNT,
                     tip_style_changed),
     .flags = GTAVI_ITEM_CHOICE, .id = 0x0901, .desc = "How the controls tip names the buttons."},
    {GTAVI_ACTION_F("Show Tip", gtavi_feature_show_tip), .id = 0x0902, .verb = "Show",
     .desc = "Shows the controls tip again when the menu closes."},
    GTAVI_SECTION("Input and Language"),
    {GTAVI_STEPPER_F("Text Entry", &gtavi_text_entry, k_text_entries, GTAVI_TEXT_ENTRIES,
                     gtavi_ui_input_settings_changed),
     .flags = GTAVI_ITEM_CHOICE, .id = 0x090a,
     .desc = "How you type: System opens the console's keyboard at once; Controller types on the "
             "controller keyboard here (also used when the console's cannot open)."},
    {GTAVI_STEPPER_F("Keyboard", &gtavi_keyboard_layout, k_keyboard_layouts, GTAVI_KEYBOARD_LAYOUTS,
                     gtavi_ui_input_settings_changed),
     .flags = GTAVI_ITEM_CHOICE, .id = 0x0905,
     .desc = "The controller keyboard's layout: ABC in alphabetical rows of seven, or QWERTY like "
             "a computer keyboard."},
    {GTAVI_STEPPER_F("Language", &gtavi_menu_language, k_languages, GTAVI_LANGS_OFFERED,
                     gtavi_ui_input_settings_changed),
     .flags = GTAVI_ITEM_CHOICE, .id = 0x0906,
     .desc = "The language of the menu's own labels and messages."},
};
GTAVI_SHARED const gtavi_menu_page g_settings_page = {
    GTAVI_PAGE_F("Settings", k_settings_items), .id = 0x0900, .crumb = "Settings",
    .flags = GTAVI_PAGE_SAVED_IN(GTAVI_PREFS_FILE_PREFS)};
