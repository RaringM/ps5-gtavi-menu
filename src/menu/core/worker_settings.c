// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) RaringM
// Moves the menu's settings between the preferences block (menu_prefs.h) and the features that own
// them, at the start and after each change, and tells the player when a change could not be saved.

#include "menu/core/worker_internal.h"
#include "menu/features/people/people.h"
#include "menu/features/player/player.h"
#include "menu/features/settings/settings_pages.h"
#include "menu/features/settings/settings_pages_appearance.h"
#include "menu/features/settings/settings_pages_keep.h"
#include "menu/features/spawning/spawning.h"
#include "menu/ui/menu_catalog.h"
#include "menu/ui/menu_keyboard.h"
#include "worker_catalog_link.h"

_Static_assert(GTAVI_CATALOG_RECENT_FILE == GTAVI_PREFS_FILE_STATE, "Recent is kept in state.ini");

#pragma weak gtavi_setting_show
#pragma weak gtavi_ui_input_settings
#pragma weak gtavi_ui_input_settings_generation
#pragma weak gtavi_keep_settings_export
#pragma weak gtavi_keep_settings_restore
#pragma weak gtavi_keep_settings_generation
// Weapons' table is its page's (weapons_pages.h), in a build that has the row. Such a build
// defines the row for every unit, so the line is compiled, not weak: the default blob would
// otherwise carry a symbol nothing defines.
#if defined(GTAVI_HAVE_DISCOVERY_SETTING) && GTAVI_HAVE_DISCOVERY_SETTING
#define GTAVI_STORES_WEAPON_SETTINGS 1
extern const gtavi_setting_desc gtavi_weapons_settings[];
uint32_t gtavi_weapons_settings_generation(void);
#else
#define GTAVI_STORES_WEAPON_SETTINGS 0
#endif

uint32_t gtavi_prefs_sync_state(const void* user, uint32_t* seq) {
  const gtavi_worker_mem* m = (const gtavi_worker_mem*)user;
  const uint64_t w = m ? *(const volatile uint64_t*)&m->prefs_sync_word : 0;
  if (seq) {
    *seq = (uint32_t)(w >> 32);
  }
  const uint32_t state = (uint32_t)w;
  return state <= GTAVI_PREFS_SYNC_HELD ? state : GTAVI_PREFS_SYNC_NONE;
}

int gtavi_prefs_saved(const void* user, uint32_t seq, int file) {
  const gtavi_worker_mem* m = (const gtavi_worker_mem*)user;
  uint32_t at = 0;
  const uint32_t state = gtavi_prefs_sync_state(user, &at);
  return m && at >= seq &&
         (state == GTAVI_PREFS_SYNC_OK ||
          (state == GTAVI_PREFS_SYNC_HELD && !((m->prefs_held >> file) & 1u)));
}

GTAVI_SHARED GTAVI_OUTLINE const char* gtavi_prefs_failure(uint32_t state) {
  switch (state) {
    case GTAVI_PREFS_SYNC_NEWER:
      return "Save failed: newer file";
    case GTAVI_PREFS_SYNC_CAPACITY:
      return "Save failed: no room";
    case GTAVI_PREFS_SYNC_IO:
      return "Save failed: storage error";
    case GTAVI_PREFS_SYNC_INVALID:
      return "Save failed: invalid data";
    default:
      return 0;
  }
}

const char* gtavi_prefs_unsaved_reason(void* user) {
  return gtavi_prefs_failure(gtavi_prefs_sync_state(user, 0));
}

static const char settings_full[] = "Settings not saved: settings table full";

void gtavi_save_status(const gtavi_menu_item* it, gtavi_op_state* out, void* user) {
  (void)it;
  const gtavi_worker_mem* m = user;
  out->text = m && m->settings_retry ? settings_full : gtavi_prefs_unsaved_reason(user);
  if (out->text) {
    out->status = GTAVI_STATUS_FAILED;
  }
}

// The worker changes the prefs block only between these two: gtavi_prefs_open gives it a valid
// header first (an empty block when the loader never filled one), gtavi_prefs_commit publishes the
// change to the daemon with a new seq.
GTAVI_SHARED void gtavi_prefs_open(gtavi_worker_mem* m) {
  if (m->prefs.magic != GTAVI_PREFS_MAGIC || m->prefs.version != GTAVI_PREFS_VERSION ||
      m->prefs.location_count > GTAVI_PREFS_LOCATIONS ||
      m->prefs.setting_count > GTAVI_PREFS_SETTINGS || m->prefs.build_count > GTAVI_PREFS_BUILDS ||
      m->prefs.loadout_count > GTAVI_PREFS_LOADOUTS ||
      m->prefs.outfit_count > GTAVI_PREFS_OUTFITS) {
    const uint32_t seq = m->prefs.seq;
    for (unsigned i = 0; i < sizeof(m->prefs); ++i) {
      ((volatile uint8_t*)&m->prefs)[i] = 0;  // no memset call in the freestanding blob
    }
    m->prefs.magic = GTAVI_PREFS_MAGIC;
    m->prefs.version = GTAVI_PREFS_VERSION;
    m->prefs.seq = seq;
  }
}

// One file's part of the block, as a checksum (FNV-1a over its counts and records).
static GTAVI_OUTLINE uint32_t prefs_sum(uint32_t h, const void* at, uint32_t n) {
  const volatile uint8_t* b = (const volatile uint8_t*)at;  // no library call in the blob
  for (uint32_t i = 0; i < n; ++i) {
    h = (h ^ b[i]) * 16777619u;
  }
  return h;
}
#define PREFS_SUM(h, field) prefs_sum(h, &p->field, (uint32_t)sizeof(p->field))
static uint32_t prefs_part_sum(const gtavi_prefs* p, int file) {
  uint32_t h = 2166136261u;
  switch (file) {
    case GTAVI_PREFS_FILE_PREFS:
      h = PREFS_SUM(h, setting_count);
      h = PREFS_SUM(h, settings);
      h = PREFS_SUM(h, favorite_count);
      h = PREFS_SUM(h, favorites);
      h = PREFS_SUM(h, entry_catalog);
      h = PREFS_SUM(h, entry_id);
      return PREFS_SUM(h, entry_hi);
    case GTAVI_PREFS_FILE_PLACES:
      h = PREFS_SUM(h, location_count);
      return PREFS_SUM(h, locations);
    case GTAVI_PREFS_FILE_BUILDS:
      h = PREFS_SUM(h, build_count);
      h = PREFS_SUM(h, builds);
      h = PREFS_SUM(h, pool_cat);
      return PREFS_SUM(h, pool_token);
    case GTAVI_PREFS_FILE_LOADOUTS:
      h = PREFS_SUM(h, loadout_count);
      return PREFS_SUM(h, loadouts);
    case GTAVI_PREFS_FILE_OUTFITS:
      h = PREFS_SUM(h, outfit_count);
      return PREFS_SUM(h, outfits);
    default:
      return 0;  // state.ini: Recent is kept as play goes, not asked for
  }
}
#undef PREFS_SUM

// Each held file whose part of the block changed since the last call; the sums move on.
GTAVI_SHARED uint32_t gtavi_prefs_held_changed(gtavi_worker_mem* m) {
  uint32_t changed = 0;
  for (int f = 0; f < GTAVI_PREFS_FILE_COUNT; ++f) {
    if ((m->prefs_held >> f) & 1u) {
      const uint32_t h = prefs_part_sum(&m->prefs, f);
      changed |= h != m->prefs_held_sum[f] ? 1u << f : 0u;
      m->prefs_held_sum[f] = h;
    }
  }
  return changed;
}

GTAVI_SHARED GTAVI_OUTLINE void gtavi_prefs_commit(gtavi_worker_mem* m) {
  m->prefs.seq++;
  if (m->prefs_held) {
    m->prefs_held_unsaid |= gtavi_prefs_held_changed(m);
  }
}

GTAVI_SHARED int gtavi_prefs_session_change(const gtavi_worker_mem* m, int file) {
  return (int)((m->prefs_held_unsaid >> file) & 1u);
}

// A full table prevents a commit, so even a successful write cannot clear that warning. A change to
// a held file is reported as lasting this session only at once. Other files wait for the daemon's
// report.
GTAVI_SHARED void gtavi_prefs_feedback(gtavi_worker_mem* m) {
  if (m->settings_retry && !m->settings_warned) {
    gtavi_worker_toast(m, GTAVI_TOAST_WARN, settings_full);
  } else if (!m->settings_retry && m->settings_warned) {
    gtavi_toast_dismiss(&m->core.toasts, settings_full);
  }
  m->settings_warned = m->settings_retry;
  uint32_t seq;
  const uint32_t state = gtavi_prefs_sync_state(m, &seq);
  // The daemon reports the whole batch. A failure cannot identify which file was written.
  m->core.state.save_status = m->settings_retry               ? GTAVI_STATUS_FAILED
                              : !m->prefs.seq                 ? GTAVI_STATUS_NONE
                              : seq != m->prefs.seq || !state ? GTAVI_STATUS_WAITING
                              : gtavi_prefs_failure(state)    ? GTAVI_STATUS_FAILED
                                                              : GTAVI_STATUS_NONE;
  const uint64_t report = GTAVI_PREFS_SYNC_WORD(seq, state);
  if (report != m->prefs_report_seen) {
    gtavi_toast_dismiss(&m->core.toasts, gtavi_prefs_failure((uint32_t)m->prefs_report_seen));
    m->prefs_report_seen = report;
    const char* reason = gtavi_prefs_failure(state);
    if (reason) {
      gtavi_worker_toast(m, GTAVI_TOAST_WARN, reason);
    }
  }
  if (m->prefs_held_unsaid) {
    m->prefs_held_unsaid = 0;
    gtavi_worker_toast(m, GTAVI_TOAST_WARN, "Not saved: this change lasts this session only");
  }
}
GTAVI_SHARED void gtavi_worker_recent(gtavi_worker_mem* m) {
  if (!GTAVI_CATALOG_LINKED) {
    return;
  }
  const uint32_t g = gtavi_catalog_recent_generation();
  if (g == m->recent_generation_seen) {
    return;
  }
  m->recent_generation_seen = g;
  gtavi_prefs_open(m);
  m->prefs.recent_count = (uint32_t)gtavi_catalog_recent_export(
      m->prefs.recent_catalog, m->prefs.recent_id, (int)GTAVI_PREFS_RECENT);
  gtavi_prefs_commit(m);
}

GTAVI_SHARED void gtavi_worker_favorites(gtavi_worker_mem* m) {
  if (m->core.favs.generation == m->fav_generation_seen) {
    return;
  }
  m->fav_generation_seen = m->core.favs.generation;
  gtavi_prefs_open(m);
  int32_t n = m->core.favs.count;
  n = n < 0 ? 0 : (n > GTAVI_PREFS_FAVORITES ? GTAVI_PREFS_FAVORITES : n);
  for (int32_t i = 0; i < n; ++i) {
    m->prefs.favorites[i] = m->core.favs.ids[i];
  }
  m->prefs.favorite_count = (uint32_t)n;
  // Pinned catalog entries: the slot table the ids refer to (unreferenced slots are written as
  // empty, so the file only ever names entries that are listed).
  for (uint32_t k = 0; k < GTAVI_PREFS_ENTRY_FAVORITES; ++k) {
    const int listed = gtavi_fav_index(&m->core.favs, GTAVI_FAV_ENTRY_BIT | k) >= 0;
    m->prefs.entry_catalog[k] = listed ? m->core.favs.entry_cat[k] : 0;
    m->prefs.entry_id[k] = listed ? m->core.favs.entry_id[k] : 0;
    m->prefs.entry_hi[k] = listed ? m->core.favs.entry_hi[k] : 0;
  }
  gtavi_prefs_commit(m);
}
_Static_assert(GTAVI_PREFS_ENTRY_FAVORITES == GTAVI_FAV_ENTRIES &&
                   GTAVI_PREFS_ENTRY_BIT == GTAVI_FAV_ENTRY_BIT &&
                   GTAVI_PREFS_ENTRY_DCAT == GTAVI_FAV_CAT_DCAT,
               "the prefs store's entry table mirrors the favourites' one");

// Settings live in prefs.settings, one id range per owner (menu_prefs.h). An owner lists its
// settings in a table (menu_setting.h) or, where it stores a set of pairs, gives three functions of
// its own. Restoring runs no action, and storing replaces the owner's range and nothing else.
typedef struct {
  uint32_t first, last;
  const gtavi_setting_desc* t;  // the owner's table, or 0 and the functions below
  int all;                      // a table's every value is stored, its defaults too
  int (*export_fn)(gtavi_setting* out, int cap);
  int (*restore_fn)(const gtavi_setting* in, int n);
  uint32_t (*generation_fn)(void);  // moves on a user change (the worker's own tables: none)
} gtavi_settings_range;

// Restore one range silently, once, right after the menu binds to the arm-time theme; nothing is
// activated and the generation stays. A table gives every setting its default first.
static uint32_t gtavi_settings_range_restore(gtavi_worker_mem* m, const gtavi_settings_range* r,
                                             gtavi_setting* in, int cap) {
  int n = 0;
  if (m->prefs.magic == GTAVI_PREFS_MAGIC && m->prefs.setting_count <= GTAVI_PREFS_SETTINGS) {
    for (uint32_t i = 0; i < m->prefs.setting_count && n < cap; ++i) {
      const gtavi_prefs_setting* s = &m->prefs.settings[i];
      if (s->id >= r->first && s->id <= r->last) {
        in[n++] = *s;
      }
    }
  }
  if (r->t) {
    (void)gtavi_settings_restore(r->t, m, in, n);
  } else if (n) {
    (void)r->restore_fn(in, n);
  }
  return r->generation_fn ? r->generation_fn() : 0;
}

// Write one range into prefs.settings. An empty export (a reset) clears the range, so the ini's
// or the default look wins at the next arm. 0 when the table had no room; a pair with a bad id is
// skipped.
static int gtavi_settings_range_store(gtavi_worker_mem* m, const gtavi_settings_range* r,
                                      gtavi_setting* out, int cap) {
  const int n = r->t ? gtavi_settings_export(r->t, m, r->all, out, cap) : r->export_fn(out, cap);
  if (n < 0) {
    return 0;  // cannot happen while cap is the owner's maximum; never store a partial set
  }
  gtavi_prefs_open(m);
  const int stored = gtavi_prefs_settings_replace(&m->prefs, r->first, r->last, out, n);
  if (stored < 0) {
    return 0;
  }
  gtavi_prefs_commit(m);
  return 1;
}

#define GTAVI_MIRROR_FULL (1u << 31)

// Mirror one range when the user changed it.
static GTAVI_OUTLINE void gtavi_settings_range_mirror(gtavi_worker_mem* m,
                                                      const gtavi_settings_range* r, uint32_t* seen,
                                                      gtavi_setting* out, int cap) {
  const uint32_t gen = r->generation_fn();
  if (gen == *seen) {
    return;
  }
  if (gtavi_settings_range_store(m, r, out, cap)) {
    *seen = gen;
  } else {
    m->settings_retry |= GTAVI_MIRROR_FULL;
  }
}

// The owners with a table. The first three are the worker's: it loads them when the preferences are
// bound, and their units store them when one changes (gtavi_settings_store). The others are the
// menu's and are stored when their generation changes. A build without the pages has no such
// tables, so they come last.
#define GTAVI_WORKER_TABLES 3
static const gtavi_settings_range k_setting_tables[] = {
    {GTAVI_PREFS_VEHICLE_FIRST, GTAVI_PREFS_VEHICLE_LAST, gtavi_spawn_settings, 1, 0, 0, 0},
    {GTAVI_PREFS_NOCLIP_SPEED, GTAVI_PREFS_NOCLIP_SPEED, gtavi_noclip_settings, 1, 0, 0, 0},
    {GTAVI_PREFS_PEOPLE_KEEP_UP, GTAVI_PREFS_PEOPLE_KEEP_UP, gtavi_keep_up_settings, 0, 0, 0, 0},
    {GTAVI_PREFS_UI_INPUT_FIRST, GTAVI_PREFS_UI_INPUT_LAST, gtavi_ui_input_settings, 0, 0, 0,
     gtavi_ui_input_settings_generation},
#if GTAVI_STORES_WEAPON_SETTINGS
    {GTAVI_PREFS_WEAPONS_FIRST, GTAVI_PREFS_WEAPONS_LAST, gtavi_weapons_settings, 0, 0, 0,
     gtavi_weapons_settings_generation},
#endif
};
#define GTAVI_SETTING_TABLES (sizeof(k_setting_tables) / sizeof(k_setting_tables[0]))
#define gtavi_ui_input_range k_setting_tables[GTAVI_WORKER_TABLES]
#define gtavi_weapon_range k_setting_tables[GTAVI_WORKER_TABLES + 1]

GTAVI_SHARED const gtavi_setting_desc* gtavi_settings_table(unsigned i) {
  return i < GTAVI_SETTING_TABLES ? k_setting_tables[i].t : 0;
}

GTAVI_SHARED int gtavi_settings_store(gtavi_worker_mem* m, const gtavi_setting_desc* t) {
  gtavi_setting out[GTAVI_SETTINGS_TABLE_MAX];
  for (const gtavi_settings_range* r = k_setting_tables;
       r <= &k_setting_tables[GTAVI_SETTING_TABLES - 1]; ++r) {
    if (r->t == t) {
      const int ok = gtavi_settings_range_store(m, r, out, GTAVI_SETTINGS_TABLE_MAX);
      const uint32_t bit = 1u << (r - k_setting_tables);
      m->settings_retry = ok ? m->settings_retry & ~bit : m->settings_retry | bit;
      return ok;
    }
  }
  return 0;  // not a table of the store
}

// The owners that store a set, by their functions.
static const gtavi_settings_range gtavi_appearance_range = {
    GTAVI_PREFS_APPEARANCE_FIRST, GTAVI_PREFS_APPEARANCE_LAST,
    .export_fn = gtavi_appearance_settings_export, .restore_fn = gtavi_appearance_settings_restore,
    .generation_fn = gtavi_appearance_settings_generation};
static const gtavi_settings_range gtavi_catalog_views_range = {
    GTAVI_CATALOG_VIEW_SETTING_FIRST, GTAVI_CATALOG_VIEW_SETTING_FIRST + 0xffu,
    .export_fn = gtavi_catalog_views_settings_export,
    .restore_fn = gtavi_catalog_views_settings_restore,
    .generation_fn = gtavi_catalog_views_generation};
_Static_assert(GTAVI_CATALOG_VIEW_SETTINGS <= GTAVI_APPEARANCE_SETTINGS_MAX,
               "the restore and mirror buffers hold every catalog's view");

static const gtavi_settings_range gtavi_keep_range = {
    GTAVI_KEEP_SETTING_FIRST, GTAVI_KEEP_SETTING_LAST, .export_fn = gtavi_keep_settings_export,
    .restore_fn = gtavi_keep_settings_restore, .generation_fn = gtavi_keep_settings_generation};

GTAVI_SHARED void gtavi_worker_settings_restore(gtavi_worker_mem* m) {
  gtavi_setting in[GTAVI_APPEARANCE_SETTINGS_MAX];
  m->appearance_generation_seen =
      gtavi_settings_range_restore(m, &gtavi_appearance_range, in, GTAVI_APPEARANCE_SETTINGS_MAX);
  if (gtavi_ui_input_settings_generation) {
    m->ui_input_generation_seen =
        gtavi_settings_range_restore(m, &gtavi_ui_input_range, in, GTAVI_SETTINGS_TABLE_MAX);
  }
  m->tip_style = gtavi_tip_style;  // Tip Style is stored with the input range
#if GTAVI_STORES_WEAPON_SETTINGS
  m->weapon_generation_seen =
      gtavi_settings_range_restore(m, &gtavi_weapon_range, in, GTAVI_SETTINGS_TABLE_MAX);
#endif
  m->catalog_views_generation_seen =
      gtavi_settings_range_restore(m, &gtavi_catalog_views_range, in, GTAVI_CATALOG_VIEW_SETTINGS);
  if (gtavi_keep_settings_generation) {
    m->keep_generation_seen =
        gtavi_settings_range_restore(m, &gtavi_keep_range, in, GTAVI_KEEP_MAX + 1);
  }
  // A table's load gives every setting its default before what is stored, so a variable's
  // initial value need not repeat its default.
  for (unsigned i = 0; i < GTAVI_WORKER_TABLES; ++i) {
    const gtavi_settings_range* r = &k_setting_tables[i];
    (void)gtavi_settings_range_restore(m, r, in, GTAVI_SETTINGS_TABLE_MAX);
    for (const gtavi_setting_desc* d = r->t; gtavi_setting_show && d->id; ++d) {
      gtavi_setting_show(d->row, *gtavi_setting_at(d, m));  // its row shows what was loaded
    }
  }
}

GTAVI_SHARED void gtavi_worker_settings(gtavi_worker_mem* m) {
  gtavi_setting out[GTAVI_APPEARANCE_SETTINGS_MAX];
  m->settings_retry &= ~GTAVI_MIRROR_FULL;
  for (unsigned i = 0; m->settings_retry && !m->release_all && i < GTAVI_WORKER_TABLES; ++i) {
    if (m->settings_retry & (1u << i)) {
      (void)gtavi_settings_store(m, k_setting_tables[i].t);
    }
  }
  gtavi_settings_range_mirror(m, &gtavi_appearance_range, &m->appearance_generation_seen, out,
                              GTAVI_APPEARANCE_SETTINGS_MAX);
  if (gtavi_ui_input_settings_generation) {
    gtavi_settings_range_mirror(m, &gtavi_ui_input_range, &m->ui_input_generation_seen, out,
                                GTAVI_SETTINGS_TABLE_MAX);
  }
#if GTAVI_STORES_WEAPON_SETTINGS
  gtavi_settings_range_mirror(m, &gtavi_weapon_range, &m->weapon_generation_seen, out,
                              GTAVI_SETTINGS_TABLE_MAX);
#endif
  gtavi_settings_range_mirror(m, &gtavi_catalog_views_range, &m->catalog_views_generation_seen, out,
                              GTAVI_CATALOG_VIEW_SETTINGS);
  if (gtavi_keep_settings_generation) {
    gtavi_settings_range_mirror(m, &gtavi_keep_range, &m->keep_generation_seen, out,
                                GTAVI_KEEP_MAX + 1);
  }
}

// The game is ready and the played character lives, its handle round trip on this tick: neither
// dead nor loading.
GTAVI_SHARED int gtavi_player_alive(gtavi_worker_mem* m) {
  if (m->release_all || !gtavi_game_ready(m) || !m->entity_resolver ||
      !GTAVI_NAT(m, IS_PED_DEAD_OR_DYING)) {
    return 0;
  }
  uint64_t h[2];
  if (!gtavi_player_handle(m, h)) {
    return 0;
  }
  const void* p = *(void* const*)(uintptr_t)m->player_ped_global;
  if ((const void*)gtavi_entity_ptr(m, h) != p) {
    return 0;
  }
  return !gtavi_ret_bool(GTAVI_ECALL1(m, IS_PED_DEAD_OR_DYING, h, GTAVI_PLAIN, 1));
}

// Keep Features On's restore may start: after the tip's delay too.
GTAVI_SHARED int gtavi_keep_ready(gtavi_worker_mem* m) {
  return m->tick_count >= gtavi_tip_delay(m) && gtavi_player_alive(m);
}
