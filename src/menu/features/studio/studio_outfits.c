// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) RaringM
// Character Studio > Saved Outfits: the records and their one writer, what the pages read
// of a job, and the unit's turn in the tick.

#include "menu/core/worker_internal.h"
#include "menu/features/people/people.h"
#include "menu/features/studio/studio.h"

// --- Saved Outfits' records (contract in studio.h; the page is in studio_pages_outfits.c). ---

// Byte copy through volatile pointers: a struct copy would emit a memcpy call, which the
// freestanding blob does not have.
static void gtavi_of_copy(gtavi_saved_outfit* dst, const gtavi_saved_outfit* src) {
  volatile const uint8_t* s = (volatile const uint8_t*)src;
  volatile uint8_t* d = (volatile uint8_t*)dst;
  for (unsigned c = 0; c < sizeof(gtavi_saved_outfit); ++c) {
    d[c] = s[c];
  }
}

// Even identical records are distinct. Only the writer knows which one was removed; move
// the two live references with the records rather than searching for a matching garment set.
typedef struct {
  int32_t at;
  gtavi_saved_outfit record;
} gtavi_of_ref;
static gtavi_of_ref gtavi_of_refs[GTAVI_OF_REFS];
static char gtavi_of_new_name[GTAVI_PREFS_NAME_MAX];

static int gtavi_of_same(const gtavi_saved_outfit* a, const gtavi_saved_outfit* b) {
  if (a->character != b->character || !a->count || a->count != b->count ||
      a->count > GTAVI_PREFS_OUTFIT_ITEMS || a->name.kind != b->name.kind ||
      a->name.source != b->name.source || a->name.hash != b->name.hash) {
    return 0;
  }
  for (uint32_t k = 0; k < a->count; ++k) {
    if (a->item[k] != b->item[k] || a->state[k] != b->state[k]) {
      return 0;
    }
  }
  for (unsigned k = 0; k < GTAVI_PREFS_NAME_MAX; ++k) {
    if (a->name.text[k] != b->name.text[k]) {
      return 0;
    }
    if (!a->name.text[k]) {
      return 1;
    }
  }
  return 0;
}

GTAVI_SHARED void gtavi_outfit_bind(void* user, unsigned ref, int32_t index) {
  const gtavi_prefs* p = user ? &((const gtavi_worker_mem*)user)->prefs : 0;
  gtavi_of_ref* r = &gtavi_of_refs[ref];
  r->at = p && (uint32_t)index < p->outfit_count ? index : -1;
  if (r->at >= 0) {
    gtavi_of_copy(&r->record, &p->outfits[index]);
  }
}

GTAVI_SHARED int32_t gtavi_outfit_index(const void* user, unsigned ref) {
  const gtavi_prefs* p = user ? &((const gtavi_worker_mem*)user)->prefs : 0;
  gtavi_of_ref* r = &gtavi_of_refs[ref];
  if (!p || (uint32_t)r->at >= p->outfit_count || !gtavi_of_same(&r->record, &p->outfits[r->at])) {
    r->at = -1;
  }
  return r->at;
}

GTAVI_SHARED int gtavi_cs_wear_items(const void* user, int32_t index, gtavi_wear_items* out) {
  const gtavi_worker_mem* m = user;
  if (!m || index < 0 || !m->cs_wr_runs || m->cs_wr_phase || m->cs_wr_worn < 0 ||
      gtavi_outfit_index(user, GTAVI_OF_WEAR) != index ||
      gtavi_cs_character(m) != m->prefs.outfits[index].character ||
      m->player_model != m->cs_wr_model || m->played_identity.generation != s_wear_generation) {
    return 0;
  }
  *out = s_wear_items;
  return 1;
}

// The items part of a record (the store checks its name when it loads).
static int gtavi_of_valid(const gtavi_saved_outfit* o) {
  if (!o || (o->character != GTAVI_CHAR_LUCIA && o->character != GTAVI_CHAR_JASON) ||
      o->count == 0 || o->count > GTAVI_PREFS_OUTFIT_ITEMS) {
    return 0;
  }
  for (uint32_t i = 0; i < o->count; ++i) {
    for (uint32_t k = 0; k <= i; ++k) {
      if (!o->item[i] || (k < i && o->item[k] == o->item[i])) {
        return 0;
      }
    }
  }
  return 1;
}

int gtavi_outfit_save(void* user, const gtavi_saved_outfit* o) {
  gtavi_worker_mem* m = (gtavi_worker_mem*)user;
  if (!m || m->release_all || m->of_req || !gtavi_of_valid(o) ||
      m->prefs.outfit_count >= GTAVI_PREFS_OUTFITS) {
    return 0;
  }
  gtavi_of_copy(&m->of_pending, o);
  m->of_result = GTAVI_OF_R_NONE;
  m->of_req = GTAVI_OF_REQ_SAVE;
  return 1;
}

int gtavi_outfit_delete(void* user, int32_t index) {
  gtavi_worker_mem* m = (gtavi_worker_mem*)user;
  if (!m || m->release_all || m->of_req || index < 0 || (uint32_t)index >= m->prefs.outfit_count) {
    return 0;
  }
  gtavi_of_copy(&m->of_pending, &m->prefs.outfits[index]);
  m->of_result = GTAVI_OF_R_NONE;
  m->of_index = index;
  m->of_req = GTAVI_OF_REQ_DELETE;
  return 1;
}

int gtavi_outfit_rename(void* user, int32_t index, const char* text) {
  gtavi_worker_mem* m = (gtavi_worker_mem*)user;
  if (!m || m->release_all || m->of_req || index < 0 || (uint32_t)index >= m->prefs.outfit_count ||
      !text || gtavi_prefs_name_copy(gtavi_of_new_name, text) == 0) {
    return 0;
  }
  gtavi_of_copy(&m->of_pending, &m->prefs.outfits[index]);
  m->of_result = GTAVI_OF_R_NONE;
  m->of_index = index;
  m->of_req = GTAVI_OF_REQ_RENAME;
  return 1;
}

int32_t gtavi_outfit_result(const void* user, int32_t* index) {
  const gtavi_worker_mem* m = (const gtavi_worker_mem*)user;
  const int fresh = m && !m->of_req && m->of_result && gtavi_recent(m, m->of_result_tick);
  if (index) {
    *index = fresh ? m->of_result_index : -1;
  }
  return fresh ? m->of_result : GTAVI_OF_R_NONE;
}

int gtavi_outfit_busy(const void* user) {
  const gtavi_worker_mem* m = (const gtavi_worker_mem*)user;
  return m && m->of_req;
}
GTAVI_SHARED int gtavi_outfit_saving(const void* user) {
  const gtavi_worker_mem* m = (const gtavi_worker_mem*)user;
  return m && m->of_req == GTAVI_OF_REQ_SAVE;
}
GTAVI_SHARED uint32_t gtavi_studio_apply_runs(const void* user, uint32_t* kind) {
  const gtavi_worker_mem* m = (const gtavi_worker_mem*)user;
  if (kind) {
    *kind = m->cs_ap_kind;
  }
  return m->cs_ap_runs;
}
GTAVI_SHARED uint32_t gtavi_studio_wear_runs(const void* user) {
  return ((const gtavi_worker_mem*)user)->cs_wr_runs;
}
GTAVI_SHARED uint32_t gtavi_studio_captures(const void* user, uint32_t* look_end) {
  const gtavi_worker_mem* m = (const gtavi_worker_mem*)user;
  if (look_end) {
    *look_end = m->cs_ap_end_captures;
  }
  return m->cs_captures;
}
GTAVI_SHARED int gtavi_studio_witness_is(const void* user, int32_t label) {
  const gtavi_worker_mem* m = (const gtavi_worker_mem*)user;
  return m && (m->csw_req ? m->csw_req == label + 1 : m->csw_last == label);
}

static void gtavi_of_report(gtavi_worker_mem* m, int32_t r, int32_t index) {
  m->of_req = 0;
  m->of_result = r;
  m->of_result_index = index;
  m->of_result_tick = m->tick_count ? m->tick_count : 1u;
  static const char* const k_toast[] = {0, "Outfit added", "Outfit deleted", "Outfit renamed"};
  if (r >= GTAVI_OF_R_SAVED && r <= GTAVI_OF_R_RENAMED &&
      !gtavi_prefs_session_change(m, GTAVI_PREFS_FILE_OUTFITS)) {
    gtavi_worker_toast(m, GTAVI_TOAST_SUCCESS, k_toast[r]);
  }
}

_Static_assert(GTAVI_PREFS_OUTFITS <= 32, "one focus bit per saved outfit");
static uint32_t s_outfit_shifted;
GTAVI_SHARED int gtavi_outfit_take_shift(uint32_t index) {
  const uint32_t bit = 1u << index;
  const int shifted = (s_outfit_shifted & bit) != 0;
  s_outfit_shifted &= ~bit;
  return shifted;
}

static void gtavi_worker_outfits(gtavi_worker_mem* m) {
  const uint32_t req = m->of_req;
  if (!req) {
    return;
  }
  if (m->release_all) {
    m->of_req = 0;
    return;
  }
  gtavi_prefs_open(m);
  gtavi_prefs* p = &m->prefs;
  const uint32_t i = (uint32_t)m->of_index;
  if (req == GTAVI_OF_REQ_SAVE) {
    if (p->outfit_count >= GTAVI_PREFS_OUTFITS) {
      gtavi_of_report(m, GTAVI_OF_R_FULL, -1);
      return;
    }
    gtavi_of_copy(&p->outfits[p->outfit_count], &m->of_pending);
    p->outfit_count++;
    gtavi_prefs_commit(m);
    gtavi_of_report(m, GTAVI_OF_R_SAVED, (int32_t)p->outfit_count - 1);
    return;
  }
  if (i >= p->outfit_count || !gtavi_of_same(&m->of_pending, &p->outfits[i])) {
    m->of_req = 0;  // the list changed under it: nothing to do
    return;
  }
  if (req == GTAVI_OF_REQ_RENAME) {
    gtavi_prefs_name* n = &p->outfits[i].name;
    n->kind = GTAVI_PREFS_KIND_OUTFIT;
    n->source = GTAVI_PREFS_SRC_USER;
    n->hash = 0;
    gtavi_prefs_name_copy(n->text, gtavi_of_new_name);
    for (unsigned j = 0; j < GTAVI_OF_REFS; ++j) {
      gtavi_of_ref* r = &gtavi_of_refs[j];
      if (r->at == (int32_t)i && gtavi_of_same(&r->record, &m->of_pending)) {
        gtavi_of_copy(&r->record, &p->outfits[i]);
      }
    }
    gtavi_prefs_commit(m);
    gtavi_of_report(m, GTAVI_OF_R_RENAMED, (int32_t)i);
    return;
  }
  for (unsigned j = 0; j < GTAVI_OF_REFS; ++j) {
    gtavi_of_ref* r = &gtavi_of_refs[j];
    if (r->at == (int32_t)i) {
      r->at = -1;
    } else if (r->at > (int32_t)i) {
      --r->at;
    }
  }
  for (uint32_t k = i; k + 1 < p->outfit_count; ++k) {
    gtavi_of_copy(&p->outfits[k], &p->outfits[k + 1]);
  }
  p->outfit_count--;
  s_outfit_shifted |= ~0u << i;
  volatile uint8_t* gone = (volatile uint8_t*)&p->outfits[p->outfit_count];
  for (unsigned b = 0; b < sizeof(gtavi_saved_outfit); ++b) {
    gone[b] = 0;
  }
  gtavi_prefs_commit(m);
  gtavi_of_report(m, GTAVI_OF_R_DELETED, -1);
}

GTAVI_SHARED void gtavi_worker_cs(gtavi_worker_mem* m) {
  gtavi_worker_outfits(m);  // Saved Outfits' save, rename and delete, in every build
  // The diagnostic arm's own reading, once: census, two control lookups, the player's current look.
  if (!m->cs_auto || m->cs_auto_done || m->tick_count < GTAVI_CS_AUTO_TICK || m->release_all ||
      !gtavi_cs_bound(m)) {
    return;
  }
  gtavi_cs_census c;
  gtavi_cs_census_get(m, &c);
  gtavi_cs_item it;
  m->cs_ctl_cat[0] = gtavi_cs_lookup(m, GTAVI_CS_CONTROL_ITEM_A, &it) ? it.category : 0;
  m->cs_ctl_cat[1] = gtavi_cs_lookup(m, GTAVI_CS_CONTROL_ITEM_B, &it) ? it.category : 0;
  gtavi_cs_capture(m, 0, GTAVI_CS_LOOK_CURRENT);
  for (uint32_t i = 0; i < 4u && i < m->cs_rows_n; ++i) {
    m->cs_first_rows[i * 2u] = gtavi_cs_snap[i].item;
    m->cs_first_rows[i * 2u + 1u] = gtavi_cs_snap[i].state;
  }
  m->cs_auto_done = 1;
}
