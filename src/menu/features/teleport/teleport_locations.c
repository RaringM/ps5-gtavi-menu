// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) RaringM
// Teleport: saved locations (save, name, rename, delete) and the player's position for distances.

#include "generated/catalog_places.h"
#include "generated/catalog_stunts.h"
#include "menu/core/worker_internal.h"
#include "menu/features/teleport/teleport.h"
#include "menu/ui/menu_catalog.h"

#pragma weak gtavi_place_xyz
#pragma weak gtavi_place_entries
#pragma weak gtavi_place_strings
#pragma weak gtavi_stunt_entries
#pragma weak gtavi_stunt_strings

// The player's position for the Places card (same read as Save Location: x and y in the first
// return cell, z in the second). A different CPed than the last read (a character switch) drops
// the old position first; a NaN or all-zero read leaves none.
GTAVI_SHARED void gtavi_worker_player_xyz(gtavi_worker_mem* m, const uint64_t h[2]) {
  const uint64_t ped = (uint64_t)(uintptr_t)*(void* const*)(uintptr_t)m->player_ped_global;
  if (ped != m->ui_player_ped) {
    m->ui_player_ped = ped;
    m->ui_player_xyz_tick = 0;
  }
  if (!GTAVI_NAT(m, GET_ENTITY_COORDS)) {
    m->ui_player_xyz_tick = 0;
    return;
  }
  float p[3];
  if (!gtavi_entity_xyz(m, h, p)) {
    m->ui_player_xyz_tick = 0;
    return;
  }
  m->ui_player_xyz[0] = p[0];
  m->ui_player_xyz[1] = p[1];
  m->ui_player_xyz[2] = p[2];
  m->ui_player_xyz_tick = m->tick_count ? m->tick_count : 1u;
}

int gtavi_place_player_xyz(void* user, float out[3]) {
  const gtavi_worker_mem* m = (const gtavi_worker_mem*)user;
  if (!m || !m->ui_player_xyz_tick || m->tick_count - m->ui_player_xyz_tick > GTAVI_UI_XYZ_FRESH) {
    return 0;
  }
  out[0] = m->ui_player_xyz[0];
  out[1] = m->ui_player_xyz[1];
  out[2] = m->ui_player_xyz[2];
  return 1;
}

// --- Saved locations (Teleport > Saved Locations), persisted through the prefs block.

void gtavi_feature_save_location(int row, int32_t value, void* user) {
  (void)row;
  (void)value;
  if (user) {
    ((gtavi_worker_mem*)user)->loc_save_request = 1;
  }
}

static void gtavi_loc_report(gtavi_worker_mem* m, int32_t r);

void gtavi_saved_location_act(int32_t index, int32_t option, void* user) {
  gtavi_worker_mem* m = (gtavi_worker_mem*)user;
  if (!m || index < 0 || (uint32_t)index >= m->prefs.location_count) {
    return;
  }
  // A request names a row by its index, and a delete moves up the rows after it. So a delete never
  // waits beside another request that uses an index (a rename, a teleport to a saved location): the
  // later one is refused, never applied to the row that moved into its place.
  const int saved_tp = m->tp_request && m->tp_kind == GTAVI_TP_KIND_SAVED;
  if (option == 0) {
    if (m->loc_delete_request) {
      gtavi_loc_report(m, GTAVI_LOC_R_BUSY);
      return;
    }
    if (m->release_all || gtavi_trip_busy(m)) {
      return;
    }
    m->tp_kind = GTAVI_TP_KIND_SAVED;
    m->tp_location = index;
    m->tp_request = 1;
  } else {
    if (m->loc_delete_request || m->loc_rename_request || saved_tp) {
      gtavi_loc_report(m, GTAVI_LOC_R_BUSY);
      return;
    }
    m->loc_delete_request = index + 1;
  }
}

int gtavi_location_rename(void* user, int32_t index, const char* text) {
  gtavi_worker_mem* m = (gtavi_worker_mem*)user;
  if (!m || m->release_all || index < 0 || (uint32_t)index >= m->prefs.location_count || !text ||
      m->loc_save_request || m->loc_delete_request || m->loc_rename_request) {
    return 0;
  }
  if (gtavi_prefs_name_copy(m->loc_rename_text, text) == 0) {
    return 0;
  }
  m->loc_rename_request = index + 1;
  return 1;
}

GTAVI_SHARED int gtavi_location_at_matches(const void* user, uint32_t source, const float p[3]) {
  const gtavi_worker_mem* m = (const gtavi_worker_mem*)user;
  return m->loc_at_src == source && m->loc_at[0] == p[0] && m->loc_at[1] == p[1] &&
         m->loc_at[2] == p[2];
}

int gtavi_location_save_at(void* user, float x, float y, float z, float heading, uint32_t name_src,
                           uint32_t name_hash, const char* text) {
  gtavi_worker_mem* m = (gtavi_worker_mem*)user;
  if (!m || m->release_all || m->loc_save_request || m->loc_delete_request ||
      m->loc_rename_request || m->loc_at_request ||
      (name_src != GTAVI_PREFS_SRC_PLACE && name_src != GTAVI_PREFS_SRC_LABEL &&
       !(name_src == GTAVI_PREFS_SRC_NONE && name_hash == 0)) ||
      !gtavi_prefs_location_fits(x, y, z, heading) || (x == 0.0f && y == 0.0f && z == 0.0f)) {
    return 0;
  }
  m->loc_at[0] = x;
  m->loc_at[1] = y;
  m->loc_at[2] = z;
  m->loc_at[3] = heading;
  m->loc_at_src = name_src;
  m->loc_at_hash = name_hash;
  if (!text || gtavi_prefs_name_copy(m->loc_at_text, text) <= 0) {
    m->loc_at_text[0] = 0;
  }
  m->loc_at_request = 1;
  return 1;
}

int gtavi_status_save_location(void* user) {
  const gtavi_worker_mem* m = (const gtavi_worker_mem*)user;
  if (!m) {
    return GTAVI_STATUS_NONE;
  }
  if (m->loc_save_request) {
    return GTAVI_STATUS_PENDING;
  }
  if (m->loc_result == GTAVI_LOC_R_SAVED && m->loc_at_src == UINT32_MAX && m->loc_write_seq) {
    gtavi_op_state op;
    gtavi_location_write_status(&op, user);
    return op.status;
  }
  const int failed = m->loc_result == GTAVI_LOC_R_FULL || m->loc_result == GTAVI_LOC_R_NOT_READY ||
                     m->loc_result == GTAVI_LOC_R_BOUNDS;
  return failed && gtavi_recent(m, m->loc_result_tick) ? GTAVI_STATUS_FAILED : GTAVI_STATUS_NONE;
}

static GTAVI_OUTLINE void gtavi_loc_report(gtavi_worker_mem* m, int32_t r) {
  m->loc_result = r;
  m->loc_result_tick = m->tick_count;
  const int kept = gtavi_prefs_session_change(m, GTAVI_PREFS_FILE_PLACES);  // said at tick's end
  if (r == GTAVI_LOC_R_SAVED || r == GTAVI_LOC_R_DELETED || r == GTAVI_LOC_R_RENAMED) {
    gtavi_toast_dismiss(&m->core.toasts, "Location saved");
    m->loc_write_seq = kept ? 0 : m->prefs.seq;
  } else if (r == GTAVI_LOC_R_FULL) {
    gtavi_worker_toast(m, GTAVI_TOAST_WARN,
                       "Saved locations are full (" GTAVI_PREFS_LOCATIONS_TEXT ")");
  } else if (r == GTAVI_LOC_R_NOT_READY) {
    gtavi_worker_toast(m, GTAVI_TOAST_ERROR, "Could not read your position");
  } else if (r == GTAVI_LOC_R_BOUNDS) {
    gtavi_worker_toast(m, GTAVI_TOAST_ERROR, "Those coordinates are outside the map");
  } else if (r == GTAVI_LOC_R_BUSY) {
    gtavi_worker_toast(m, GTAVI_TOAST_WARN, "Another saved location change is waiting; try again");
  }
}

// The nearest Places catalog entry to (x, y) on the map (-1 when the catalog is not linked).
static int32_t gtavi_nearest_place(float x, float y) {
  const float (*const xyz)[3] = gtavi_place_xyz;
  if (!xyz) {
    return -1;
  }
  int32_t best = -1;
  float best_d = 0.0f;
  for (uint32_t i = 0; i < GTAVI_PLACE_COUNT; ++i) {
    const float dx = xyz[i][0] - x;
    const float dy = xyz[i][1] - y;
    const float d = dx * dx + dy * dy;
    if (best < 0 || d < best_d) {
      best = (int32_t)i;
      best_d = d;
    }
  }
  return best;
}

// A game name longer than a stored name ends on its last whole word ("South Leonard County
// Railroad", not "... Railroad N"); a name another saved location already has gets the next free
// number ("Vespucci Beach 2"), its words cut further if the number would not fit. A typed name is
// the player's and is never changed.
static int gtavi_loc_len(const char* t) {
  int n = 0;
  while (t[n]) {
    ++n;
  }
  return n;
}
GTAVI_SHARED const char* gtavi_location_text(const gtavi_worker_mem* m, const gtavi_prefs_name* n) {
  const gtavi_catalog_entry* const entries = gtavi_stunt_entries;
  const char* const strings = gtavi_stunt_strings;
  if (n->source != GTAVI_PREFS_SRC_LABEL || !entries || !strings) {
    return n->text;
  }
  for (uint32_t i = 0; i < GTAVI_STUNT_COUNT; ++i) {
    if (entries[i].label_hash == n->hash && gtavi_str_eq(strings + entries[i].label, n->text)) {
      const char* const game = gtavi_worker_label_text((gtavi_worker_mem*)(uintptr_t)m, n->hash);
      return game ? game : n->text;
    }
  }
  return n->text;
}
static int gtavi_loc_taken(const gtavi_worker_mem* m, const char* t) {
  for (uint32_t i = 0; i < m->prefs.location_count; ++i) {
    const gtavi_prefs_name* const n = &m->prefs.locations[i].name;
    if (gtavi_str_eq(n->text, t) || gtavi_str_eq(gtavi_location_text(m, n), t)) {
      return 1;
    }
  }
  return 0;
}
static int gtavi_loc_word_cut(char* t, int cap) {
  int n = gtavi_loc_len(t);
  if (n <= cap) {
    return n;
  }
  int w = cap;
  while (w > 0 && t[w] != ' ') {
    --w;  // t[cap] is a space when the cut falls between words
  }
  n = w > 0 ? w : cap;
  while (n > 0 && ((unsigned char)t[n] & 0xc0) == 0x80) {
    --n;  // never inside a multi-byte character
  }
  while (n > 0 && t[n - 1] == ' ') {
    --n;
  }
  t[n] = 0;
  return n;
}
static void gtavi_loc_fit(const gtavi_worker_mem* m, gtavi_prefs_name* n, const char* full) {
  if (!n->text[0] || n->source == GTAVI_PREFS_SRC_USER) {
    return;
  }
  char t[GTAVI_PREFS_NAME_MAX * 2];
  while (full && (*full == ' ' || *full == '\t')) {
    ++full;
  }
  if (full && gtavi_loc_len(full) > gtavi_loc_len(n->text)) {
    gtavi_str_copy(t, (int)sizeof t, full);  // the copy was cut: cut it again on a word
    for (int k = 0; t[k]; ++k) {
      t[k] = ((unsigned char)t[k] < 0x20 || t[k] == 0x7f) ? ' ' : t[k];
    }
    gtavi_loc_word_cut(t, GTAVI_PREFS_NAME_MAX - 1);
    gtavi_prefs_name_copy(n->text, t);
  }
  if (!gtavi_loc_taken(m, n->text)) {
    return;
  }
  for (uint32_t k = 2; k <= GTAVI_PREFS_LOCATIONS + 1; ++k) {
    const int nd = k >= 10 ? 2 : 1;
    gtavi_str_copy(t, (int)sizeof t, n->text);
    const int base = gtavi_loc_word_cut(t, GTAVI_PREFS_NAME_MAX - 2 - nd);
    gtavi_writer w;
    gtavi_writer_init(&w, t + base, (int)sizeof t - base);
    gtavi_put(&w, " ");
    gtavi_put_uint(&w, k, 0);
    if (!gtavi_loc_taken(m, t)) {
      gtavi_prefs_name_copy(n->text, t);
      return;
    }
  }
}

// Name a new saved location (there is no keyboard): the game's street name at the spot when the
// path data names one and the text lookup resolves it, else the nearest Places entry (the game's
// text, else the catalog's own label). Plain calls; the outputs live in worker memory.
static void gtavi_loc_name(gtavi_worker_mem* m, gtavi_saved_location* l) {
  gtavi_prefs_name* const n = &l->name;
  n->kind = GTAVI_PREFS_KIND_NONE;
  n->source = GTAVI_PREFS_SRC_NONE;
  n->hash = 0;
  gtavi_prefs_name_copy(n->text, "");
  m->loc_name_source = GTAVI_LOC_NAME_NONE;
  m->loc_street_hash = 0;
  m->loc_place_index = -1;
  if (GTAVI_NAT(m, GET_STREET_NAME_AT_COORD)) {
    m->loc_street_out[0] = 0;  // written only when a path node is found
    m->loc_street_out[1] = 0;
    m->world_call.args[0] = vec_xy(l->x, l->y);
    m->world_call.args[1] = vec_xy(l->z, 0.0f);
    m->world_call.args[2] = (uint64_t)(uintptr_t)&m->loc_street_out[0];
    m->world_call.args[3] = (uint64_t)(uintptr_t)&m->loc_street_out[1];
    gtavi_invoke(m, GTAVI_N_GET_STREET_NAME_AT_COORD, 4, GTAVI_PLAIN);
    m->loc_street_hash = m->loc_street_out[0];
    const uint32_t label = gtavi_street_label(m, m->loc_street_hash);
    const char* street = gtavi_worker_label_text(m, label);
    if (street && gtavi_prefs_name_copy(n->text, street) > 0) {
      n->kind = GTAVI_PREFS_KIND_LOCATION;
      n->source = GTAVI_PREFS_SRC_STREET;
      n->hash = label;
      m->loc_name_source = GTAVI_LOC_NAME_STREET;
      gtavi_loc_fit(m, n, street);
      return;
    }
  }
  const gtavi_catalog_entry* const entries = gtavi_place_entries;
  const char* const strings = gtavi_place_strings;
  const int32_t i = gtavi_nearest_place(l->x, l->y);
  if (i < 0 || !entries || !strings) {
    return;
  }
  m->loc_place_index = i;
  const char* text = gtavi_worker_label_text(m, entries[i].label_hash);
  if (!text && entries[i].label < GTAVI_PLACE_STRINGS_SIZE) {
    text = strings + entries[i].label;
  }
  if (text && gtavi_prefs_name_copy(n->text, text) > 0) {
    n->kind = GTAVI_PREFS_KIND_LOCATION;
    n->source = GTAVI_PREFS_SRC_PLACE;
    n->hash = entries[i].label_hash;  // the game's key for the place's name
    m->loc_name_source = GTAVI_LOC_NAME_PLACE;
    gtavi_loc_fit(m, n, text);
  }
}

// A detail page can still be open when its slot shifts. Forget that slot's focus on next open,
// after Back has written its memo, not at the instant of deletion.
_Static_assert(GTAVI_PREFS_LOCATIONS <= 32, "one focus bit per saved location");
static uint32_t s_loc_shifted;
GTAVI_SHARED int gtavi_location_take_shift(uint32_t index) {
  const uint32_t bit = 1u << index;
  const int shifted = (s_loc_shifted & bit) != 0;
  s_loc_shifted &= ~bit;
  return shifted;
}

GTAVI_SHARED void gtavi_location_write_status(gtavi_op_state* out, void* user) {
  const gtavi_worker_mem* m = user;
  if (m->loc_write_seq) {
    uint32_t seq;
    const uint32_t state = gtavi_prefs_sync_state(m, &seq);
    const char* reason = seq >= m->loc_write_seq ? gtavi_prefs_failure(state) : 0;
    out->status = reason ? GTAVI_STATUS_FAILED : GTAVI_STATUS_WAITING;
    out->text = reason ? reason : "Saving";
  }
}

GTAVI_SHARED GTAVI_OUTLINE void gtavi_worker_locations(gtavi_worker_mem* m) {
  if (m->loc_write_seq && gtavi_prefs_saved(m, m->loc_write_seq, GTAVI_PREFS_FILE_PLACES)) {
    m->loc_write_seq = 0;
    const int r = m->loc_result;
    if (r == GTAVI_LOC_R_SAVED || r == GTAVI_LOC_R_DELETED || r == GTAVI_LOC_R_RENAMED) {
      gtavi_worker_toast(m, GTAVI_TOAST_SUCCESS,
                         r == GTAVI_LOC_R_SAVED     ? "Location saved"
                         : r == GTAVI_LOC_R_DELETED ? "Location deleted"
                                                    : "Location renamed");
    }
  }
  if (m->loc_delete_request) {
    const uint32_t i = (uint32_t)(m->loc_delete_request - 1);
    m->loc_delete_request = 0;
    gtavi_prefs_open(m);
    if (i < m->prefs.location_count) {
      for (uint32_t k = i; k + 1 < m->prefs.location_count; ++k) {
        m->prefs.locations[k] = m->prefs.locations[k + 1];
      }
      m->prefs.location_count--;
      s_loc_shifted |= ~0u << i;
      gtavi_prefs_commit(m);
      gtavi_loc_report(m, GTAVI_LOC_R_DELETED);
    }
  }
  if (m->loc_rename_request) {
    const uint32_t i = (uint32_t)(m->loc_rename_request - 1);
    m->loc_rename_request = 0;
    gtavi_prefs_open(m);
    if (i < m->prefs.location_count) {
      gtavi_prefs_name* n = &m->prefs.locations[i].name;
      n->kind = GTAVI_PREFS_KIND_LOCATION;
      n->source = GTAVI_PREFS_SRC_USER;
      n->hash = 0;
      gtavi_prefs_name_copy(n->text, m->loc_rename_text);
      gtavi_prefs_commit(m);
      m->loc_rename_index = (int32_t)i;
      gtavi_loc_report(m, GTAVI_LOC_R_RENAMED);
    }
  }
  if (m->loc_at_request) {
    m->loc_at_request = 0;
    gtavi_prefs_open(m);
    if (m->prefs.location_count >= GTAVI_PREFS_LOCATIONS) {
      gtavi_loc_report(m, GTAVI_LOC_R_FULL);
    } else {
      gtavi_saved_location l;
      l.x = m->loc_at[0];
      l.y = m->loc_at[1];
      l.z = m->loc_at[2];
      l.heading = m->loc_at[3];
      if (m->loc_at_text[0]) {
        l.name.kind = GTAVI_PREFS_KIND_LOCATION;
        l.name.source = m->loc_at_src;
        l.name.hash = m->loc_at_hash;
        gtavi_prefs_name_copy(l.name.text, m->loc_at_text);
        gtavi_loc_fit(m, &l.name, m->loc_at_text);
      } else {
        gtavi_loc_name(m, &l);
      }
      m->prefs.locations[m->prefs.location_count++] = l;
      gtavi_prefs_commit(m);
      gtavi_loc_report(m, GTAVI_LOC_R_SAVED);
    }
  }
  if (!m->loc_save_request) {
    return;
  }
  m->loc_save_request = 0;
  m->loc_at_src = UINT32_MAX;  // SAVED and FULL now belong to Save Current Location
  gtavi_prefs_open(m);
  if (m->prefs.location_count >= GTAVI_PREFS_LOCATIONS) {
    gtavi_loc_report(m, GTAVI_LOC_R_FULL);
    return;
  }
  uint64_t h[2];
  if (!GTAVI_NAT(m, GET_ENTITY_COORDS) || !GTAVI_NAT(m, GET_ENTITY_HEADING) ||
      !m->player_ped_global || !*(void* const*)(uintptr_t)m->player_ped_global ||
      !gtavi_player_handle(m, h)) {
    gtavi_loc_report(m, GTAVI_LOC_R_NOT_READY);
    return;
  }
  float p[3];
  const int ok = gtavi_entity_xyz(m, h, p);
  gtavi_saved_location l;
  l.x = p[0];
  l.y = p[1];
  l.z = p[2];
  l.heading = bits_f32((uint32_t)GTAVI_ECALL0(m, GET_ENTITY_HEADING, h, GTAVI_PLAIN));
  if (!ok) {
    gtavi_loc_report(m, GTAVI_LOC_R_NOT_READY);  // no usable position
    return;
  }
  if (!gtavi_prefs_location_fits(l.x, l.y, l.z, l.heading)) {
    gtavi_loc_report(m, GTAVI_LOC_R_BOUNDS);
    return;
  }
  gtavi_loc_name(m, &l);
  m->prefs.locations[m->prefs.location_count++] = l;
  gtavi_prefs_commit(m);
  gtavi_loc_report(m, GTAVI_LOC_R_SAVED);
}

// Mirror the menu's favourites into the prefs block when they change (the daemon persists it).
// Catalog Recent lists into prefs, once per change (an activation in a catalog), like favourites.
_Static_assert(GTAVI_PREFS_RECENT == GTAVI_CATALOG_RECENT_TOTAL, "prefs hold every Recent entry");

// The area table (generated; its only user is this file, so it is compiled here rather than as
// its own line of the worker amalgam).
#include "generated/catalog_areas.c"

static uint32_t gtavi_nearest_area(float x, float y) {
  if (x - x != 0.0f || y - y != 0.0f) {
    return GTAVI_AREA_COUNT;
  }
  uint32_t best = GTAVI_AREA_COUNT;
  float best_d = 0.0f;
  for (uint32_t i = 0; i < GTAVI_AREA_COUNT; ++i) {
    const gtavi_area_entry* e = &gtavi_area_entries[i];
    if (!(e->flags & GTAVI_AREA_F_LOOKUP)) {
      continue;
    }
    const float dx = e->xyz[0] - x;
    const float dy = e->xyz[1] - y;
    const float d = dx * dx + dy * dy;
    if (best == GTAVI_AREA_COUNT || d < best_d) {
      best = i;
      best_d = d;
    }
  }
  return best;
}

GTAVI_SHARED const char* gtavi_map_area_label(gtavi_worker_mem* m, float x, float y) {
  // Cache only the selected anchor, never its text: a cold game label can resolve later.
  static float last_x, last_y;
  static uint32_t key;
  if (x != last_x || y != last_y) {
    const uint32_t i = gtavi_nearest_area(x, y);
    key = i < GTAVI_AREA_COUNT ? gtavi_area_entries[i].label_hash : 0;
    last_x = x;
    last_y = y;
  }
  return gtavi_worker_label_text(m, key);
}

const char* gtavi_worker_area_name(gtavi_worker_mem* m, float x, float y, float z) {
  (void)z;  // the table's heights are label anchors, not ground
  const uint32_t best = gtavi_nearest_area(x, y);
  if (best == GTAVI_AREA_COUNT) {
    return 0;
  }
  const gtavi_area_entry* e = &gtavi_area_entries[best];
  const char* text = 0;
  if (m) {
    m->area_index = (int32_t)best + 1;
    m->area_lookups++;
    text = gtavi_worker_label_text(m, e->label_hash);
  }
  return text ? text : &gtavi_area_strings[e->label];
}

GTAVI_SHARED void gtavi_locations_drop(gtavi_worker_mem* m) {
  m->loc_save_request = 0;  // a pending save, delete or rename is dropped
  m->loc_delete_request = 0;
  m->loc_rename_request = 0;
  m->loc_at_request = 0;
  m->loc_at_src = UINT32_MAX;
  m->ui_player_xyz_tick = 0;  // the Places card's position goes with the session
}

GTAVI_SHARED int gtavi_locations_waiting(const void* user, uint32_t which) {
  const gtavi_worker_mem* m = (const gtavi_worker_mem*)user;
  return ((which & GTAVI_LOC_WAIT_SAVE) && m->loc_save_request) ||
         ((which & GTAVI_LOC_WAIT_DELETE) && m->loc_delete_request) ||
         ((which & GTAVI_LOC_WAIT_RENAME) && m->loc_rename_request) ||
         ((which & GTAVI_LOC_WAIT_AT) && m->loc_at_request);
}
GTAVI_SHARED int32_t gtavi_locations_result(const void* user) {
  return ((const gtavi_worker_mem*)user)->loc_result;
}
GTAVI_SHARED uint32_t gtavi_locations_result_tick(const void* user) {
  return ((const gtavi_worker_mem*)user)->loc_result_tick;
}
GTAVI_SHARED int32_t gtavi_locations_renamed_index(const void* user) {
  return ((const gtavi_worker_mem*)user)->loc_rename_index;
}
