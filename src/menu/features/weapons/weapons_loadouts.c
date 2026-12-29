// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) RaringM
// Saved weapon loadouts: writing, renaming and deleting them in the settings block.

#include "menu/core/worker_internal.h"
#include "menu/features/weapons/weapons.h"

// --- Saved weapon loadouts (contract in weapons.h; the page is weapons_pages_loadouts.c).

// Byte copy through volatile pointers: a struct copy would emit a memcpy call, which the
// freestanding blob does not have.
static void gtavi_lo_copy(gtavi_saved_loadout* dst, const gtavi_saved_loadout* src) {
  volatile const uint8_t* s = (volatile const uint8_t*)src;
  volatile uint8_t* d = (volatile uint8_t*)dst;
  for (unsigned c = 0; c < sizeof(gtavi_saved_loadout); ++c) {
    d[c] = s[c];
  }
}

// The weapons part of a record (the store checks its name when it loads).
static int gtavi_lo_valid(const gtavi_saved_loadout* l) {
  if (!l || (l->character != GTAVI_CHAR_LUCIA && l->character != GTAVI_CHAR_JASON) ||
      l->count == 0 || l->count > GTAVI_PREFS_LOADOUT_WEAPONS) {
    return 0;
  }
  for (uint32_t i = 0; i < l->count; ++i) {
    for (uint32_t k = 0; k <= i; ++k) {
      if (!l->spec[i] || (k < i && l->spec[k] == l->spec[i])) {
        return 0;
      }
    }
  }
  return 1;
}

int gtavi_loadout_save(void* user, const gtavi_saved_loadout* l) {
  gtavi_worker_mem* m = (gtavi_worker_mem*)user;
  if (!m || m->release_all || m->lo_req || !gtavi_lo_valid(l) ||
      m->prefs.loadout_count >= GTAVI_PREFS_LOADOUTS) {
    return 0;
  }
  gtavi_lo_copy(&m->lo_pending, l);
  m->lo_req = GTAVI_LO_REQ_SAVE;
  return 1;
}

int gtavi_loadout_delete(void* user, int32_t index) {
  gtavi_worker_mem* m = (gtavi_worker_mem*)user;
  if (!m || m->release_all || m->lo_req || index < 0 || (uint32_t)index >= m->prefs.loadout_count) {
    return 0;
  }
  m->lo_index = index;
  m->lo_req = GTAVI_LO_REQ_DELETE;
  return 1;
}

int gtavi_loadout_rename(void* user, int32_t index, const char* text) {
  gtavi_worker_mem* m = (gtavi_worker_mem*)user;
  if (!m || m->release_all || m->lo_req || index < 0 || (uint32_t)index >= m->prefs.loadout_count ||
      !text || gtavi_prefs_name_copy(m->lo_pending.name.text, text) == 0) {
    return 0;
  }
  m->lo_index = index;
  m->lo_req = GTAVI_LO_REQ_RENAME;
  return 1;
}

int32_t gtavi_loadout_result(const void* user, int32_t* index) {
  const gtavi_worker_mem* m = (const gtavi_worker_mem*)user;
  const int fresh = m && !m->lo_req && m->lo_result && gtavi_recent(m, m->lo_result_tick);
  if (index) {
    *index = fresh ? m->lo_result_index : -1;
  }
  return fresh ? m->lo_result : GTAVI_LO_R_NONE;
}

int gtavi_loadout_busy(const void* user) {
  const gtavi_worker_mem* m = (const gtavi_worker_mem*)user;
  return m && m->lo_req;
}
GTAVI_SHARED int gtavi_loadout_saving(const void* user) {
  const gtavi_worker_mem* m = (const gtavi_worker_mem*)user;
  return m && m->lo_req == GTAVI_LO_REQ_SAVE;
}

static void gtavi_lo_report(gtavi_worker_mem* m, int32_t r, int32_t index) {
  m->lo_req = 0;
  m->lo_result = r;
  m->lo_result_index = index;
  m->lo_result_tick = m->tick_count ? m->tick_count : 1u;
  static const char* const k_toast[] = {0, "Loadout added", "Loadout deleted", "Loadout renamed"};
  if (r >= GTAVI_LO_R_SAVED && r <= GTAVI_LO_R_RENAMED &&
      !gtavi_prefs_session_change(m, GTAVI_PREFS_FILE_LOADOUTS)) {
    gtavi_worker_toast(m, GTAVI_TOAST_SUCCESS, k_toast[r]);
  }
}

GTAVI_SHARED void gtavi_worker_loadouts(gtavi_worker_mem* m) {
  const uint32_t req = m->lo_req;
  if (!req) {
    return;
  }
  if (m->release_all) {
    m->lo_req = 0;
    return;
  }
  gtavi_prefs_open(m);
  gtavi_prefs* p = &m->prefs;
  const uint32_t i = (uint32_t)m->lo_index;
  if (req == GTAVI_LO_REQ_SAVE) {
    if (p->loadout_count >= GTAVI_PREFS_LOADOUTS) {
      gtavi_lo_report(m, GTAVI_LO_R_FULL, -1);
      return;
    }
    gtavi_lo_copy(&p->loadouts[p->loadout_count], &m->lo_pending);
    p->loadout_count++;
    gtavi_prefs_commit(m);
    gtavi_lo_report(m, GTAVI_LO_R_SAVED, (int32_t)p->loadout_count - 1);
    return;
  }
  if (i >= p->loadout_count) {
    m->lo_req = 0;  // the list changed under it: nothing to do
    return;
  }
  if (req == GTAVI_LO_REQ_RENAME) {
    gtavi_prefs_name* n = &p->loadouts[i].name;
    n->kind = GTAVI_PREFS_KIND_LOADOUT;
    n->source = GTAVI_PREFS_SRC_USER;
    n->hash = 0;
    gtavi_prefs_name_copy(n->text, m->lo_pending.name.text);
    gtavi_prefs_commit(m);
    gtavi_lo_report(m, GTAVI_LO_R_RENAMED, (int32_t)i);
    return;
  }
  for (uint32_t k = i; k + 1 < p->loadout_count; ++k) {
    gtavi_lo_copy(&p->loadouts[k], &p->loadouts[k + 1]);
  }
  p->loadout_count--;
  volatile uint8_t* gone = (volatile uint8_t*)&p->loadouts[p->loadout_count];
  for (unsigned b = 0; b < sizeof(gtavi_saved_loadout); ++b) {
    gone[b] = 0;
  }
  gtavi_prefs_commit(m);
  gtavi_lo_report(m, GTAVI_LO_R_DELETED, -1);
}
