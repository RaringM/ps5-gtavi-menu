// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) RaringM
// Character Studio (read side, apply and restore, and an outfit's Wear). Its other files:
// studio_outfits.c (the saved records), studio_witness.c and studio_job.c.
// Contracts in studio.h (GTAVI_CS_*, GTAVI_CSW_*); the core's helpers are declared in
// worker_internal.h.

#include "menu/core/worker_internal.h"
#include "menu/features/people/people.h"
#include "menu/features/spawning/spawning.h"
#include "menu/features/studio/studio.h"

// --- Character Studio, read side (contract in studio.h). ---

GTAVI_SHARED gtavi_cs_row gtavi_cs_snap[GTAVI_CS_ROWS];
static uint32_t gtavi_cs_cat_id[GTAVI_CS_CATEGORIES];
static uint32_t gtavi_cs_cat_n[GTAVI_CS_CATEGORIES];

#if GTAVI_WITH_NAMES_RT
int gtavi_cs_names_enabled(const void* user) {
  return user && ((const gtavi_worker_mem*)user)->names_rt_enabled;
}
#endif

GTAVI_SHARED int gtavi_cs_bound(const gtavi_worker_mem* m) {
  return m->cs_pool_addr && m->cs_registry_addr && GTAVI_NAT(m, CS_ALLOC) &&
         GTAVI_NAT(m, CS_COPY_CURRENT) && GTAVI_NAT(m, CS_COPY_BASE) && GTAVI_NAT(m, CS_RELEASE);
}

const char* gtavi_cs_unavailable(void* user) {
  const gtavi_worker_mem* m = (const gtavi_worker_mem*)user;
  return (!m || !gtavi_cs_bound(m)) ? "Not in this build" : 0;
}

// The low-16 index 0xffff marks a refused allocation, including -1. A generation of
// 0x8000 or more makes a valid handle negative as an int32 (0x80000001), so the sign is
// never the test.
GTAVI_SHARED int gtavi_cs_handle_bad(int32_t h) {
  return ((uint32_t)h & 0xffffu) == 0xffffu;
}

// The pool slot of a live handle (index in the low 16 bits, generation in the high ones), or 0.
GTAVI_SHARED uint64_t gtavi_cs_slot(const gtavi_worker_mem* m, int32_t h) {
  const uint32_t idx = (uint32_t)h & 0xffffu;
  const uint32_t gen = (uint32_t)h >> 16;
  const uint64_t slot = m->cs_pool_addr + 8u + (uint64_t)idx * GTAVI_CS_SLOT_STRIDE;
  uint32_t nslots = 0;
  if (gtavi_cs_handle_bad(h) || !gtavi_rd32_at(m->cs_pool_addr + 4u, &nslots) ||
      nslots > GTAVI_CS_SLOTS_MAX || idx >= nslots || !gtavi_rd_range(slot, GTAVI_CS_SLOT_STRIDE) ||
      *(const volatile uint16_t*)(uintptr_t)(slot + GTAVI_CS_SLOT_GEN_OFF) != gen ||
      *(const volatile uint8_t*)(uintptr_t)(slot + GTAVI_CS_SLOT_VALID_OFF) != 1u) {
    return 0;
  }
  return slot;
}

// A live handle's rows (up to max kept); 1 = read.
GTAVI_SHARED int gtavi_cs_slot_rows(const gtavi_worker_mem* m, int32_t h, gtavi_cs_row* out,
                                    uint32_t max, uint32_t* total, uint32_t* kept) {
  const uint64_t slot = gtavi_cs_slot(m, h);
  uint32_t n = 0;
  uint64_t rows = 0;
  if (!slot || !gtavi_rd32_at(slot + GTAVI_CS_SLOT_ROWS_N_OFF, &n) ||
      !gtavi_rd64_at(slot + GTAVI_CS_SLOT_ROWS_OFF, &rows)) {
    return 0;
  }
  const uint32_t keep = n < max ? n : max;
  if (keep && !gtavi_rd_range(rows, (uint64_t)keep * 8u)) {
    return 0;
  }
  for (uint32_t i = 0; i < keep; ++i) {
    out[i].item = gtavi_rd32(rows + (uint64_t)i * 8u);
    out[i].state = gtavi_rd32(rows + (uint64_t)i * 8u + 4u);
  }
  *total = n;
  *kept = keep;
  return 1;
}

static int32_t gtavi_cs_capture_on(gtavi_worker_mem* m, uint32_t target, int look,
                                   const uint64_t* checked) {
  if (!m || !gtavi_cs_bound(m)) {
    return GTAVI_CS_R_UNAVAILABLE;
  }
  uint64_t subject[2];
  const uint64_t* ped = checked ? checked : subject;
  int32_t r = GTAVI_CS_R_OK;
  if (!checked && !gtavi_anim_subject(m, target, subject)) {
    r = GTAVI_CS_R_NO_SUBJECT;
  }
  int32_t h = -1;
  if (r == GTAVI_CS_R_OK) {
    h = gtavi_ret_i32(GTAVI_CALL0(m, CS_ALLOC, GTAVI_PLAIN));
    if (gtavi_cs_handle_bad(h)) {
      r = GTAVI_CS_R_ALLOC;
    }
  }
  if (r == GTAVI_CS_R_OK) {
    const uint64_t hc = (uint64_t)(uint32_t)h;
    const int copied = gtavi_ret_bool(
        look == GTAVI_CS_LOOK_BASE  ? GTAVI_ECALL1(m, CS_COPY_BASE, ped, GTAVI_PLAIN, hc)
        : look == GTAVI_CS_LOOK_ALL ? GTAVI_ECALL1(m, CS_COPY_ALL, ped, GTAVI_PLAIN, hc)
                                    : GTAVI_ECALL1(m, CS_COPY_CURRENT, ped, GTAVI_PLAIN, hc));
    if (!copied) {
      r = GTAVI_CS_R_COPY;
    }
  }
  m->cs_rows_n = 0;
  m->cs_rows_total = 0;
  if (r == GTAVI_CS_R_OK) {
    uint32_t total = 0, kept = 0;
    if (!gtavi_cs_slot_rows(m, h, gtavi_cs_snap, GTAVI_CS_ROWS, &total, &kept)) {
      r = GTAVI_CS_R_POOL;
    } else {
      m->cs_rows_total = total;
      m->cs_rows_n = kept;
    }
  }
  if (!gtavi_cs_handle_bad(h)) {  // a generation >= 0x8000 is negative as int32, still ours
    GTAVI_CALL1(m, CS_RELEASE, GTAVI_PLAIN, (uint64_t)(uint32_t)h);  // never leak a collection
    m->cs_releases++;
  }
  m->cs_captures++;
  m->cs_result = r;
  m->cs_look = (uint32_t)look;
  m->cs_target = target;
  m->cs_model = target ? 0 : m->player_model;
  return r;
}

int32_t gtavi_cs_capture(void* user, uint32_t target, int look) {
  return gtavi_cs_capture_on(user, target, look, 0);
}

int gtavi_cs_rows(const void* user, gtavi_cs_row* out, int max) {
  const gtavi_worker_mem* m = (const gtavi_worker_mem*)user;
  if (!m || m->cs_result != GTAVI_CS_R_OK) {
    return 0;
  }
  int n = 0;
  for (; n < (int)m->cs_rows_n && n < max; ++n) {
    out[n] = gtavi_cs_snap[n];
  }
  return n;
}

uint32_t gtavi_cs_rows_total(const void* user) {
  const gtavi_worker_mem* m = (const gtavi_worker_mem*)user;
  return m ? m->cs_rows_total : 0u;
}

// Map 0 of the registry: records, group count, groups (0 when the header does not check out).
GTAVI_SHARED int gtavi_cs_map(const gtavi_worker_mem* m, uint64_t* records, uint32_t* ngroups,
                              uint64_t* groups) {
  uint64_t maps = 0;
  if (!gtavi_rd64_at(m->cs_registry_addr, &maps) || !gtavi_rd_ptr(maps, GTAVI_CS_MAP_SIZE) ||
      !gtavi_rd64_at(maps + GTAVI_CS_MAP_RECORDS_OFF, records) ||
      !gtavi_rd_range(*records, GTAVI_CS_RECORD_SIZE) || (*records & 3u) ||
      !gtavi_rd32_at(maps + GTAVI_CS_MAP_GROUPS_N_OFF, ngroups) ||
      !gtavi_rd64_at(maps + GTAVI_CS_MAP_GROUPS_OFF, groups) || *ngroups == 0 ||
      *ngroups > GTAVI_CS_GROUPS_MAX || (*groups & 3u) ||
      !gtavi_rd_range(*groups, (uint64_t)*ngroups * GTAVI_CS_GROUP_SIZE) ||
      !gtavi_rd_range(maps + GTAVI_CS_MAP_READY_OFF, 1) ||
      *(const volatile uint8_t*)(uintptr_t)(maps + GTAVI_CS_MAP_READY_OFF) != 1u) {
    return 0;
  }
  return 1;
}

static uint64_t
    gtavi_cs_last_rec;  // the record of the item gtavi_cs_record last read (game thread)

// One occupied entry's record (0 when the record is out of range).
static int gtavi_cs_record(uint64_t records, uint64_t entry, gtavi_cs_item* out) {
  const uint32_t index = gtavi_rd32(entry + 4u);
  const uint64_t rec = records + (uint64_t)index * GTAVI_CS_RECORD_SIZE;
  if (!gtavi_rd_range(rec, GTAVI_CS_RECORD_SIZE) || (rec & 3u)) {
    return 0;
  }
  out->id = gtavi_rd32(rec);
  out->parent = gtavi_rd32(rec + GTAVI_CS_REC_PARENT_OFF);
  out->states = gtavi_rd32(rec + GTAVI_CS_REC_STATES_N_OFF);
  out->category = gtavi_rd32(rec + GTAVI_CS_REC_CATEGORY_OFF);
  gtavi_cs_last_rec = rec;
  return 1;
}

// Visit every occupied entry; fn returns 0 to stop. Returns the occupied count visited.
static uint32_t gtavi_cs_walk(gtavi_worker_mem* m, int (*fn)(void*, const gtavi_cs_item*),
                              void* ctx) {
  uint64_t records = 0, groups = 0;
  uint32_t ngroups = 0;
  if (!gtavi_cs_map(m, &records, &ngroups, &groups)) {
    return 0;
  }
  uint32_t n = 0;
  for (uint32_t g = 0; g < ngroups; ++g) {
    const uint64_t grp = groups + (uint64_t)g * GTAVI_CS_GROUP_SIZE;
    for (uint32_t k = 0; k < 16u; ++k) {
      if (*(const volatile uint8_t*)(uintptr_t)(grp + k) & 0x80u) {
        continue;  // empty or deleted
      }
      gtavi_cs_item it;
      if (!gtavi_cs_record(records, grp + 16u + (uint64_t)k * GTAVI_CS_ENTRY_SIZE, &it)) {
        continue;
      }
      ++n;
      if (fn && !fn(ctx, &it)) {
        return n;
      }
    }
  }
  return n;
}

static int gtavi_cs_count_cat(void* ctx, const gtavi_cs_item* it) {
  gtavi_worker_mem* m = (gtavi_worker_mem*)ctx;
  for (uint32_t i = 0; i < m->cs_ncat; ++i) {
    if (gtavi_cs_cat_id[i] == it->category) {
      gtavi_cs_cat_n[i]++;
      return 1;
    }
  }
  if (m->cs_ncat < GTAVI_CS_CATEGORIES) {
    gtavi_cs_cat_id[m->cs_ncat] = it->category;
    gtavi_cs_cat_n[m->cs_ncat] = 1;
    m->cs_ncat++;
  } else {
    m->cs_cat_dropped++;
  }
  return 1;
}

int gtavi_cs_census_get(void* user, gtavi_cs_census* out) {
  gtavi_worker_mem* m = (gtavi_worker_mem*)user;
  *out = (gtavi_cs_census){0};
  if (!m || !gtavi_cs_bound(m)) {
    return 0;
  }
  uint64_t records = 0, groups = 0;
  uint32_t ngroups = 0;
  if (!gtavi_cs_map(m, &records, &ngroups, &groups)) {
    return 0;
  }
  if (!m->cs_census_done) {  // once per arm: the registry is loaded at boot
    m->cs_ncat = 0;
    m->cs_cat_dropped = 0;
    m->cs_items = gtavi_cs_walk(m, gtavi_cs_count_cat, m);
    m->cs_census_done = 1;
  }
  out->ready = 1;
  out->groups = ngroups;
  out->items = m->cs_items;
  out->categories = m->cs_ncat;
  out->categories_dropped = m->cs_cat_dropped;
  return 1;
}

int gtavi_cs_category(void* user, uint32_t i, uint32_t* category, uint32_t* count) {
  gtavi_worker_mem* m = (gtavi_worker_mem*)user;
  gtavi_cs_census c;
  if (!gtavi_cs_census_get(m, &c) || i >= m->cs_ncat) {
    return 0;
  }
  *category = gtavi_cs_cat_id[i];
  *count = gtavi_cs_cat_n[i];
  return 1;
}

typedef struct {
  uint32_t want;  // lookup id, or category
  uint32_t skip;  // items still to skip (paging)
  int found, n, max;
  gtavi_cs_item* out;
} gtavi_cs_ctx;

static int gtavi_cs_find_id(void* p, const gtavi_cs_item* it) {
  gtavi_cs_ctx* c = (gtavi_cs_ctx*)p;
  if (it->id != c->want) {
    return 1;
  }
  *c->out = *it;
  c->found = 1;
  return 0;
}

static int gtavi_cs_in_cat(void* p, const gtavi_cs_item* it) {
  gtavi_cs_ctx* c = (gtavi_cs_ctx*)p;
  if (it->category != c->want) {
    return 1;
  }
  if (c->skip) {
    c->skip--;
    return 1;
  }
  c->out[c->n++] = *it;
  return c->n < c->max;
}

int gtavi_cs_lookup(void* user, uint32_t item, gtavi_cs_item* out) {
  gtavi_worker_mem* m = (gtavi_worker_mem*)user;
  if (!m || !gtavi_cs_bound(m) || !out) {
    return 0;
  }
  gtavi_cs_ctx c = {item, 0, 0, 0, 1, out};
  gtavi_cs_walk(m, gtavi_cs_find_id, &c);
  return c.found;
}

int gtavi_cs_item_states(void* user, uint32_t item, uint32_t* out, int max) {
  gtavi_worker_mem* m = (gtavi_worker_mem*)user;
  gtavi_cs_item it;
  if (!out || max <= 0 || !gtavi_cs_lookup(m, item, &it)) {
    return -1;
  }
  const uint64_t rec = gtavi_cs_last_rec;  // the walk stopped on this item's record
  uint64_t states = 0;
  if (!it.states || !gtavi_rd64_at(rec + GTAVI_CS_REC_STATES_OFF, &states)) {
    return 0;
  }
  const uint32_t n = it.states < (uint32_t)max ? it.states : (uint32_t)max;
  if (!gtavi_rd_range(states, (uint64_t)n * GTAVI_CS_STATE_STRIDE)) {
    return 0;
  }
  for (uint32_t i = 0; i < n; ++i) {
    out[i] = gtavi_rd32(states + (uint64_t)i * GTAVI_CS_STATE_STRIDE);
  }
  return (int)n;
}

uint32_t gtavi_cs_item_default_state(void* user, uint32_t item) {
  uint32_t st[16];
  const int n = gtavi_cs_item_states(user, item, st, 16);
  for (int i = 0; i < n; ++i) {
    if (st[i] == GTAVI_CS_STATE_BASE) {
      return GTAVI_CS_STATE_BASE;
    }
  }
  return n > 0 ? st[0] : GTAVI_CS_STATE_BASE;
}

int gtavi_cs_items(void* user, uint32_t category, uint32_t start, gtavi_cs_item* out, int max) {
  gtavi_worker_mem* m = (gtavi_worker_mem*)user;
  if (!m || !gtavi_cs_bound(m) || !out || max <= 0) {
    return 0;
  }
  gtavi_cs_ctx c = {category, start, 0, 0, max, out};
  gtavi_cs_walk(m, gtavi_cs_in_cat, &c);
  return c.n;
}

// --- Character Studio apply (contract in studio.h). ---

static gtavi_cs_row gtavi_cs_expect[GTAVI_CS_ROWS];
static gtavi_cs_row gtavi_cs_h0_rows[2][GTAVI_CS_ROWS];
static uint16_t gtavi_cs_pool_gen[GTAVI_CS_POOL_SLOTS];  // each slot's at the last reading
static const uint8_t k_cs_verify_after[4] = {0, 1, 5, 30};

GTAVI_SHARED uint32_t gtavi_cs_subject_generation(const void* user) {
  const gtavi_worker_mem* m = user;
  return m->played_identity.coherent ? m->played_identity.generation : 0;
}

const char* gtavi_cs_look_release_reason(const void* user) {
  const gtavi_worker_mem* m = user;
  if (!m || (!(m->cs_off_request & GTAVI_CS_RELEASE_LOOK) && !m->release_all)) {
    return 0;
  }
  const uint32_t key = gtavi_cs_character(m);
  if (m->cs_original[0].held && key != GTAVI_CHAR_LUCIA) {
    return "Switch to Lucia to restore her look";
  }
  if (m->cs_original[1].held && key != GTAVI_CHAR_JASON) {
    return "Switch to Jason to restore his look";
  }
  return 0;
}

static uint32_t s_outfit_epoch;

GTAVI_SHARED uint32_t gtavi_cs_outfit_epoch(void) {
  return s_outfit_epoch;
}

static void gtavi_cs_sample_character(gtavi_worker_mem* m) {
  const gtavi_played_identity* played = &m->played_identity;
  const uint64_t model = played->coherent && GTAVI_NAT(m, GET_ENTITY_MODEL)
                             ? GTAVI_ECALL0(m, GET_ENTITY_MODEL, played->observed.h, GTAVI_PLAIN)
                             : 0;
  const uint32_t key = model == GTAVI_MODEL_LUCIA   ? GTAVI_CHAR_LUCIA
                       : model == GTAVI_MODEL_JASON ? GTAVI_CHAR_JASON
                                                    : GTAVI_CHAR_ANY;
  // A model switch can leave the played handle and its generation unchanged.
  if (m->cs_actor_generation != played->generation || m->cs_actor_key != key) {
    ++s_outfit_epoch;
  }
  m->cs_actor_generation = played->generation;
  m->cs_actor_key = key;
}

// The played character's whole look, read into the snapshot.
static int gtavi_cs_whole(gtavi_worker_mem* m) {
  return gtavi_cs_capture_on(m, 0, GTAVI_CS_LOOK_ALL, m->played_identity.observed.h) ==
             GTAVI_CS_R_OK &&
         m->cs_rows_total == m->cs_rows_n;
}

// The menu's periodic model reading may still name the previous protagonist at the press.
GTAVI_SHARED int gtavi_cs_outfit_rows(void* user, uint32_t character, gtavi_cs_row* rows) {
  gtavi_worker_mem* m = user;
  gtavi_cs_sample_character(m);
  uint64_t records, groups;
  uint32_t ngroups;
  if (!character || gtavi_cs_character(m) != character ||
      !gtavi_cs_map(m, &records, &ngroups, &groups) || !gtavi_cs_whole(m)) {
    return -1;
  }
  return gtavi_cs_rows(m, rows, (int)GTAVI_CS_ROWS);
}

static const gtavi_cs_original* gtavi_cs_current_original(const gtavi_worker_mem* m) {
  const uint32_t key = gtavi_cs_character(m);
  return key ? &m->cs_original[key - 1] : 0;
}

static gtavi_cs_original* gtavi_cs_job_original(gtavi_worker_mem* m) {
  return &m->cs_original[m->cs_ap_key - 1];
}

static int gtavi_cs_same_subject(const gtavi_worker_mem* m) {
  return gtavi_cs_character(m) == m->cs_ap_key &&
         m->played_identity.generation == m->cs_ap_generation;
}

static int gtavi_cs_apply_bound(const gtavi_worker_mem* m) {
  return m->cs_apply_on && gtavi_cs_bound(m) && GTAVI_NAT(m, CS_COPY_ALL) && GTAVI_NAT(m, CS_FIT) &&
         GTAVI_NAT(m, CS_STREAM) && GTAVI_NAT(m, CS_READY) && GTAVI_NAT(m, CS_APPLY) &&
         GTAVI_NAT(m, CS_PREPARED_TOKEN);
}

// A mission may set the player's look, and what is changed under it has no checked way back once
// the mission dresses the character again. So a new change is refused, as weapon gives are. Restore
// As Found stays offered: it only puts back what the menu itself changed.
static const char k_cs_why_mission[] = "Not while a mission inventory is in use";
static const char k_cs_game_changed[] = "The game changed the clothes. They stay.";

const char* gtavi_cs_apply_unbound(void* user) {
  const gtavi_worker_mem* m = (const gtavi_worker_mem*)user;
  return (!m || !gtavi_cs_apply_bound(m)) ? "Not in this build" : 0;
}

// Why a look job may not start now. The rows show this reason and the jobs are admitted on it, so a
// row is never offered while its Cross would be refused.
// - Unloading or Turn Off All still owes a stop or a restore, until it clears its request; one job
//   ending does not mean the stop has ended.
// - A Play As that shows late would leave a new look on somebody no longer played, and that look
//   would bar the way back.
// - The character is the model this unit read on the tick the HUD showed. A row checked by the
//   menu's periodic reading (Try On, Wear) waits until that names the same character.
// - A mission refuses the rows and Wear; an apply already late ends refused and says so.
enum { CS_REF_MISSION = 1, CS_REF_READING = 2 };
static const char* gtavi_cs_look_refusal(gtavi_worker_mem* m, int refs) {
  const char* why = gtavi_cs_apply_unbound(m);
  if (!why && (m->release_all || m->cs_off_request)) {
    why = gtavi_cs_look_release_reason(m);
    why = why ? why : "Cleaning up the last look change";
  }
  why = why || !gtavi_pa_late(m) ? why : "Wait: the last change may still show";
  why = why || m->cs_actor_key ? why : "Play as Lucia or Jason to change the look";
  const int other =
      !why && (refs & CS_REF_READING) && gtavi_player_character(m) != (int)m->cs_actor_key;
  why = why || !other ? why : "Waiting for your character";
  const int mission = !why && (refs & CS_REF_MISSION) && gtavi_player_in_mission_inventory(m);
  return mission ? k_cs_why_mission : why;
}

const char* gtavi_cs_restore_unavailable(void* user) {
  return gtavi_cs_look_refusal((gtavi_worker_mem*)user, 0);
}

const char* gtavi_cs_apply_unavailable(void* user) {
  return gtavi_cs_look_refusal((gtavi_worker_mem*)user, CS_REF_MISSION);
}

const char* gtavi_cs_try_on_unavailable(void* user) {
  return gtavi_cs_look_refusal((gtavi_worker_mem*)user, CS_REF_MISSION | CS_REF_READING);
}

static GTAVI_OUTLINE void gtavi_cs_free(gtavi_worker_mem* m, int32_t h) {
  GTAVI_CALL1(m, CS_RELEASE, GTAVI_PLAIN, (uint64_t)(uint32_t)h);
  m->cs_releases++;
}

// The raw phase of a handle's slot: +0x7a..+0x7e in bytes 0..4 and the generation in bits 48-63,
// checked by index (sentinel included), bounds and generation only. 1 = read. Unlike
// gtavi_cs_slot it does not require the editable byte, which a successful prepare clears.
static int gtavi_cs_phase(const gtavi_worker_mem* m, int32_t h, uint64_t* out) {
  const uint32_t idx = (uint32_t)h & 0xffffu;
  const uint64_t slot = m->cs_pool_addr + 8u + (uint64_t)idx * GTAVI_CS_SLOT_STRIDE;
  uint32_t nslots = 0;
  *out = 0;
  if (gtavi_cs_handle_bad(h) || !gtavi_rd32_at(m->cs_pool_addr + 4u, &nslots) ||
      nslots > GTAVI_CS_SLOTS_MAX || idx >= nslots || !gtavi_rd_range(slot, GTAVI_CS_SLOT_STRIDE)) {
    return 0;
  }
  const volatile uint8_t* b = (const volatile uint8_t*)(uintptr_t)slot;
  const uint16_t gen = *(const volatile uint16_t*)(uintptr_t)(slot + GTAVI_CS_SLOT_GEN_OFF);
  for (uint32_t k = 0; k < 5u; ++k) {
    *out |= (uint64_t)b[GTAVI_CS_SLOT_ALLOCATED_OFF + k] << (8u * k);
  }
  *out |= (uint64_t)gen << 48;
  return gen == (uint16_t)((uint32_t)h >> 16);
}

// What the game did with a streamed collection's slot after we released it. Read-only, one slot,
// for a limited time. If the generation differs, the slot was taken again and is no longer ours.
static void gtavi_cs_rel_watch(gtavi_worker_mem* m) {
  if (!m->cs_rel_wait) {
    return;
  }
  m->cs_rel_wait--;
  uint64_t phase = 0;
  const int32_t h = (int32_t)((m->cs_rel_gen << 16) | m->cs_rel_idx);
  if (gtavi_cs_phase(m, h, &phase)) {
    const uint32_t bytes = (uint32_t)phase;  // +0x7a..+0x7d
    const uint32_t deferred = (uint32_t)(phase >> 32) & 0xffu;
    if (deferred == 1u) {
      m->cs_rel_seen |= GTAVI_CS_REL_DEFERRED;
    }
    if (bytes == 0x00000100u && deferred == 0u) {  // the stock reset's 0,1,0,0,0
      m->cs_rel_seen |= GTAVI_CS_REL_RESET;
      m->cs_rel_wait = 0;
    } else if (!m->cs_rel_wait) {  // watched to the end, never reset: still live (protected,
                                   // vetoed)
      m->cs_rel_seen |= GTAVI_CS_REL_LIVE;
    }
  } else if (phase) {
    m->cs_rel_seen |= GTAVI_CS_REL_REUSED;  // read, another generation: allocated again
    m->cs_rel_wait = 0;
  } else {
    m->cs_rel_seen |= GTAVI_CS_REL_UNREAD;
    m->cs_rel_wait = 0;
  }
}

// The job's collection is released only when no stream on it can still be running: at once if none
// was started, else when the request is ready or the waiting time is over. Releasing one that is
// still streaming may leave the engine's request entry behind. The as-found record is released
// after its apply, or when its collection can no longer be used.
static void gtavi_cs_ap_release_h(gtavi_worker_mem* m) {
  if (!m->cs_ap_held) {
    return;
  }
  gtavi_cs_free(m, m->cs_ap_h);
  m->cs_ap_held = 0;
  if (m->cs_ap_streamed) {  // watch what the title does with the slot (release is only a request)
    m->cs_rel_job = m->cs_ap_runs;
    m->cs_rel_idx = (uint32_t)m->cs_ap_h & 0xffffu;
    m->cs_rel_gen = (uint32_t)m->cs_ap_h >> 16;
    m->cs_rel_wait = GTAVI_CS_REL_WATCH_TICKS;
    m->cs_rel_seen = 0;
  }
  if (m->cs_ap_is_h0) {
    gtavi_cs_job_original(m)->held = 0;
    m->cs_ap_is_h0 = 0;
  }
}

static void gtavi_cs_ap_end(gtavi_worker_mem* m, int32_t r) {
  m->cs_ap_result = r;
  m->cs_ap_end_captures = m->cs_captures;  // the snapshot is the job's own while this still holds
  m->cs_ap_result_tick = m->tick_count ? m->tick_count : 1u;
  if (r == GTAVI_CS_AR_SUBJECT_CHANGED && !m->release_all && !m->cs_off_request &&
      !m->cs_apply_auto) {
    gtavi_worker_toast(m, GTAVI_TOAST_WARN, "Character changed");
  }
  if (m->cs_ap_held && m->cs_ap_streamed) {
    m->cs_ap_drain_wait = 0;
    m->cs_ap_state = GTAVI_CS_AP_DRAIN;  // released once the request settles
  } else {
    if (m->cs_ap_is_h0) {
      m->cs_ap_held = 0;  // not streamed: the record stays the as-found record
      m->cs_ap_is_h0 = 0;
    }
    gtavi_cs_ap_release_h(m);
    m->cs_ap_state = GTAVI_CS_AP_IDLE;
  }
  if (m->cs_ap_key) {
    gtavi_cs_original* original = gtavi_cs_job_original(m);
    if (m->cs_ap_h0_new && original->held && !original->changed) {
      gtavi_cs_free(m, original->collection);
      original->held = 0;
    }
    if (!original->held && original->changed) {
      original->unresolved = 1;
    }
  }
  m->cs_ap_h0_new = 0;
}

static void gtavi_cs_ap_drain(gtavi_worker_mem* m) {
  // Only this job's own token is ever polled; with none (ownership unknown) the drain just waits.
  const int own_token = m->cs_ap_own == GTAVI_CS_OWN_TOKEN && m->cs_ap_sample_job == m->cs_ap_runs;
  const int ready =
      own_token && gtavi_ret_bool(GTAVI_CALL2(m, CS_READY, GTAVI_PLAIN, m->cs_ap_q, m->cs_ap_d));
  if (!ready && ++m->cs_ap_drain_wait < GTAVI_CS_DRAIN_TICKS) {
    return;
  }
  if (!ready) {
    m->cs_drain_timeouts++;  // released unsettled: counted, reported in the readout
    m->cs_drain_blind += own_token ? 0u : 1u;
  }
  gtavi_cs_original* original = gtavi_cs_job_original(m);
  if (ready && m->cs_ap_is_h0 &&
      (m->cs_ap_result == GTAVI_CS_AR_SUBJECT_CHANGED || !original->auto_tried)) {
    // A restore that timed out or was stopped can leave its original prepared too. A new press on
    // the right character may use this settled request after checking the slot and token again.
    // An automatic restore tries once: kept after its timeout, a stop might never end.
    original->prepared_q = m->cs_ap_q;
    original->prepared_d = m->cs_ap_d;
    original->auto_tried = 0;
    m->cs_ap_held = 0;
    m->cs_ap_is_h0 = 0;
  }
  gtavi_cs_ap_release_h(m);
  m->cs_ap_state = GTAVI_CS_AP_IDLE;
  if (m->cs_ap_result != GTAVI_CS_AR_OK) {
    // A drain can outlast the feedback window: the failure shows again once cleanup is over.
    m->cs_ap_result_tick = m->tick_count ? m->tick_count : 1u;
  }
  if (!original->held && original->changed) {
    original->unresolved = 1;
  }
}

static int gtavi_cs_ap_start(gtavi_worker_mem* m, uint32_t kind, const uint64_t* d, int n) {
  if (!m || !gtavi_cs_apply_bound(m) || m->cs_ap_state != GTAVI_CS_AP_IDLE || n < 0 ||
      n > (int)GTAVI_CS_EDITS_MAX || (n && !d)) {
    return 0;
  }
  m->cs_ap_kind = kind;
  m->cs_ap_key = gtavi_cs_character(m);
  m->cs_ap_generation = m->played_identity.generation;
  m->cs_ap_streamed = 0;
  m->cs_ap_held = 0;
  m->cs_ap_is_h0 = 0;
  m->cs_ap_wait = 0;
  // A new job starts with no sample: nothing measured for an earlier job can stand for this one.
  m->cs_ap_q = 0;
  m->cs_ap_d = 0;
  m->cs_ap_flags = 0;
  m->cs_ap_phase = 0;
  m->cs_ap_sample_job = 0;
  m->cs_ap_own = GTAVI_CS_OWN_NONE;
  if (!m->cs_ap_key) {
    gtavi_cs_ap_end(m, GTAVI_CS_AR_NO_SUBJECT);
    return 0;
  }
  if (kind == GTAVI_CS_AP_K_RESTORE && !gtavi_cs_job_original(m)->held) {
    gtavi_cs_ap_end(m, GTAVI_CS_AR_NOTHING_TO_RESTORE);
    return 0;
  }
  m->cs_ap_edit_n = (uint32_t)n;
  for (int i = 0; i < n; ++i) {
    m->cs_ap_edits[i] = d[i];
  }
  m->cs_ap_match_after = -1;
  m->cs_ap_match_mask = 0;
  m->cs_ap_state = GTAVI_CS_AP_REQUESTED;
  m->cs_ap_runs++;
  if (!m->cs_wr_phase && m->cs_wr_worn >= 0) {
    gtavi_outfit_bind(m, GTAVI_OF_WEAR, -1);
  }
  return 1;
}

// Every look change a row asks for (Try On, Wear, Identity Check, Restore) is admitted here, first
// by the refusal the row showed, then by the character's model at the press. 1 = taken.
// - Nobody known at the press: never started, and a toast warns. The toast matters because the
//   row's own result is hidden behind the lock the change brings, and the same tick sorts the
//   wardrobe again.
// - Another character than the row was offered for: also a toast, and the press is taken and
//   cancelled. With CS_REF_READING the item was checked for the first one, and Restore names them.
// - Kind 0 (Wear) starts nothing here: its chain's first step, in the same tick, checks the
//   character again.
static int gtavi_cs_admit(gtavi_worker_mem* m, uint32_t kind, int refs, const uint64_t* descs,
                          int n) {
  if (gtavi_cs_look_refusal(m, refs) || m->cs_wr_phase) {
    return 0;
  }
  const uint32_t offered = m->cs_actor_key;
  gtavi_cs_sample_character(m);
  const uint32_t key = gtavi_cs_character(m);
  const int other =
      !key || ((kind == GTAVI_CS_AP_K_RESTORE || (refs & CS_REF_READING)) && key != offered);
  if (other) {
    gtavi_worker_toast(m, GTAVI_TOAST_WARN, "Character changed");
  }
  if (!kind) {
    return 1;
  }
  if (!gtavi_cs_ap_start(m, kind, descs, n)) {
    return 0;
  }
  if (other) {
    gtavi_cs_ap_end(m, GTAVI_CS_AR_CHARACTER);
  }
  return 1;
}

int gtavi_cs_try_on(void* user, const uint64_t* descs, int n) {
  return gtavi_cs_admit((gtavi_worker_mem*)user, GTAVI_CS_AP_K_APPLY, CS_REF_READING, descs, n);
}

int gtavi_cs_apply(void* user, const uint64_t* descs, int n) {
  return gtavi_cs_admit((gtavi_worker_mem*)user, GTAVI_CS_AP_K_APPLY, 0, descs, n);
}

int gtavi_cs_take_off(void* user) {
  gtavi_worker_mem* m = (gtavi_worker_mem*)user;
  if (!gtavi_cs_admit(m, GTAVI_CS_AP_K_APPLY, CS_REF_READING, 0, 0)) {
    return 0;
  }
  gtavi_cs_takeoff_begin(m);
  return 1;
}

int gtavi_cs_restore(void* user) {
  return gtavi_cs_admit((gtavi_worker_mem*)user, GTAVI_CS_AP_K_RESTORE, 0, 0, 0);
}

uint32_t gtavi_cs_look_flags(const void* user) {
  const gtavi_worker_mem* m = (const gtavi_worker_mem*)user;
  if (!m) {
    return 0;
  }
  const gtavi_cs_original* original = gtavi_cs_current_original(m);
  return (original && original->changed ? GTAVI_CS_LOOK_F_CHANGED : 0u) |
         (original && original->held ? GTAVI_CS_LOOK_F_KEPT : 0u) |
         (original && original->unresolved ? GTAVI_CS_LOOK_F_UNRESOLVED : 0u) |
         (original && original->game_changed ? GTAVI_CS_LOOK_F_GAME_CHANGED : 0u) |
         (original && original->held && original->other_seen ? GTAVI_CS_LOOK_F_OTHER : 0u) |
         ((m->cs_ap_state != GTAVI_CS_AP_IDLE || m->cs_wr_phase != GTAVI_CS_WEAR_IDLE)
              ? GTAVI_CS_LOOK_F_BUSY
              : 0u) |
         (m->cs_ap_state == GTAVI_CS_AP_DRAIN ? GTAVI_CS_LOOK_F_DRAIN : 0u);
}

int gtavi_cs_as_found(const void* user, gtavi_cs_row* out, int max) {
  const gtavi_worker_mem* m = (const gtavi_worker_mem*)user;
  const gtavi_cs_original* original = m ? gtavi_cs_current_original(m) : 0;
  if (!original || !original->held || !out || max <= 0) {
    return 0;
  }
  const gtavi_cs_row* rows = gtavi_cs_h0_rows[m->cs_actor_key - 1];
  int n = 0;
  for (; n < (int)original->count && n < max; ++n) {
    out[n] = rows[n];
  }
  return n;
}

// A fresh collection holding the subject's whole look: copy mode 2, both kinds of entry (-1 on
// failure, the result set). Mode 0 leaves out every unflagged entry, and applying such a copy would
// strip the worn outfit; it also misses some garment changes. The as-found record and every job's
// collection use this copy.
static int32_t gtavi_cs_ap_copy(gtavi_worker_mem* m, const uint64_t* ped, int32_t* r) {
  const int32_t h = gtavi_ret_i32(GTAVI_CALL0(m, CS_ALLOC, GTAVI_PLAIN));
  if (gtavi_cs_handle_bad(h)) {
    *r = GTAVI_CS_AR_ALLOC;
    return -1;
  }
  if (!gtavi_ret_bool(GTAVI_ECALL1(m, CS_COPY_ALL, ped, GTAVI_PLAIN, (uint64_t)(uint32_t)h))) {
    gtavi_cs_free(m, h);
    *r = GTAVI_CS_AR_COPY;
    return -1;
  }
  return h;
}

static void gtavi_cs_ap_drop_h0(gtavi_worker_mem* m, gtavi_cs_original* original) {
  gtavi_cs_free(m, original->collection);
  original->held = 0;
  m->cs_dropped++;
  original->unresolved |= original->changed;
}

// Whether the job may go on: the character still wears what the menu left on them. While that
// cannot be read, or the clothes keep changing, the job waits, as long as a restore waits for its
// look. When the game changed the clothes, the kept look is dropped and nothing is applied. Only a
// look not yet built goes on, from the new clothes, and then only as the first part of what was
// asked for.
static int gtavi_cs_ap_clothes(gtavi_worker_mem* m) {
  gtavi_cs_original* original = gtavi_cs_job_original(m);
  const gtavi_cs_row* original_rows = gtavi_cs_h0_rows[m->cs_ap_key - 1];
  uint64_t records, groups;
  uint32_t ngroups;
  const int read =
      gtavi_cs_map(m, &records, &ngroups, &groups) && gtavi_cs_whole(m) && m->cs_rows_n;
  const int changed =
      read && gtavi_cs_clothes_changed(m, m->cs_ap_key, gtavi_cs_snap, m->cs_rows_n,
                                       m->cs_ap_kind == GTAVI_CS_AP_K_RESTORE ? original_rows : 0,
                                       original->count);
  if (read && !changed && !original->other_seen) {
    return 1;
  }
  // Once other clothes were read, one reading decides nothing: it can miss the new garment.
  original->other_seen |= (uint8_t)changed;
  if (!read || !gtavi_cs_clothes_still(m, gtavi_cs_snap, m->cs_rows_n)) {
    if (++m->cs_ap_wait >= GTAVI_CS_RESTORE_READY_TICKS) {
      gtavi_cs_ap_end(m, GTAVI_CS_AR_POOL);
    }
    return 0;
  }
  original->other_seen = 0;
  if (!changed) {
    return 1;
  }
  gtavi_cs_clothes_dropped(m, m->cs_ap_key, gtavi_cs_snap, m->cs_rows_n, original_rows);
  const int built = m->cs_ap_state == GTAVI_CS_AP_POLL;
  if (built) {
    gtavi_cs_ap_release_h(m);  // settled, and never applied
  }
  if (original->held) {
    gtavi_cs_free(m, original->collection);
    original->held = 0;
  }
  m->cs_dropped++;
  original->game_changed |= original->changed;
  original->changed = 0;
  gtavi_worker_toast(m, GTAVI_TOAST_WARN, k_cs_game_changed);
  if (!built && m->cs_ap_kind == GTAVI_CS_AP_K_APPLY && !(m->cs_wr_phase && m->cs_wr_jobs > 1)) {
    return 1;
  }
  gtavi_cs_ap_end(m, GTAVI_CS_AR_GAME_CHANGED);
  return 0;
}

GTAVI_SHARED void gtavi_cs_clothes_seen(void* user) {
  gtavi_worker_mem* m = user;
  const uint32_t key = gtavi_cs_character(m);
  uint64_t records, groups;
  uint32_t ngroups;
  // While a job runs, what the menu leaves on them is not settled.
  if (key && m->cs_original[key - 1].held && m->cs_original[key - 1].changed &&
      m->cs_ap_state == GTAVI_CS_AP_IDLE && m->cs_rows_n &&
      gtavi_cs_map(m, &records, &ngroups, &groups)) {
    m->cs_original[key - 1].other_seen =
        (uint8_t)gtavi_cs_clothes_changed(m, key, gtavi_cs_snap, m->cs_rows_n,
                                          gtavi_cs_h0_rows[key - 1], m->cs_original[key - 1].count);
  }
}

// Whether a stop goes on reading. What is still open about a look ends when its first original is
// worn again, seen on updates in a row: one reading that misses the menu's hat can look like it.
static int gtavi_cs_first_look(gtavi_worker_mem* m, uint32_t key) {
  gtavi_cs_original* original = &m->cs_original[key - 1];
  if (!gtavi_cs_first_keep(m, key, gtavi_cs_h0_rows[key - 1]) || !gtavi_cs_whole(m) ||
      !gtavi_cs_first_worn(m, key, gtavi_cs_snap, m->cs_rows_n)) {
    return 0;
  }
  if (!gtavi_cs_clothes_still(m, gtavi_cs_snap, m->cs_rows_n)) {
    return 1;
  }
  gtavi_cs_first_back(original);
  return 0;
}

static void gtavi_cs_ap_sample_stream(gtavi_worker_mem* m, const gtavi_cs_original* retained) {
  // What the request did, measured for this job only: the raw phase bytes (checked by index, bounds
  // and generation), and the token through the game's getter, which also accepts the prepared and
  // requested phases that the accessor for editable slots refuses.
  uint64_t phase = 0;
  const int sampled = gtavi_cs_phase(m, m->cs_ap_h, &phase);
  m->world_call.args[0] = (uint64_t)(uint32_t)m->cs_ap_h;
  gtavi_world_call(m, GTAVI_NAT(m, CS_PREPARED_TOKEN), 1);
  m->cs_ap_q = m->world_call.ret[0];
  m->cs_ap_d = (uint32_t)m->world_call.ret[1];
  if (retained && (m->cs_ap_q != retained->prepared_q || m->cs_ap_d != retained->prepared_d)) {
    gtavi_cs_ap_release_h(m);
    m->cs_dropped++;
    gtavi_cs_ap_end(m, GTAVI_CS_AR_RECORD_STALE);
    return;
  }
  m->cs_ap_phase = phase;
  m->cs_ap_sample_job = m->cs_ap_runs;
  const uint32_t prepared = (uint32_t)(phase >> 16) & 0xffu;
  const uint32_t requested = (uint32_t)(phase >> 24) & 0xffu;
  const uint32_t deferred = (uint32_t)(phase >> 32) & 0xffu;
  m->cs_ap_flags = sampled ? prepared | (requested << 8) | (deferred << 16) : 0u;
  const int token_null = !m->cs_ap_d || (!m->cs_ap_q && m->cs_ap_d == GTAVI_CS_TOKEN_NULL_D);
  if (!token_null) {
    m->cs_ap_own = GTAVI_CS_OWN_TOKEN;
  } else if (!sampled || prepared || requested) {
    m->cs_ap_own = GTAVI_CS_OWN_UNKNOWN;  // something may be in flight that we cannot poll
  } else {
    m->cs_ap_own = GTAVI_CS_OWN_NONE;  // the slot shows neither phase: the request did not take
  }
  // From here a request may be in flight: the collection drains before release.
  m->cs_ap_streamed = m->cs_ap_own != GTAVI_CS_OWN_NONE;
  if (m->cs_ap_own != GTAVI_CS_OWN_TOKEN) {
    gtavi_cs_ap_end(m, GTAVI_CS_AR_STREAM);
    return;
  }
  m->cs_ap_wait = 0;
  m->cs_ap_state = GTAVI_CS_AP_POLL;
}

// Whether every garment the job asked for is among the look's rows.
static int gtavi_cs_ap_fitted(const gtavi_worker_mem* m, uint32_t rows) {
  for (uint32_t i = 0; i < m->cs_ap_edit_n; ++i) {
    uint32_t k = 0;
    while (k < rows && gtavi_cs_expect[k].item != (uint32_t)m->cs_ap_edits[i]) {
      ++k;
    }
    if (k == rows) {
      return 0;
    }
  }
  return 1;
}

static void gtavi_cs_ap_request(gtavi_worker_mem* m) {
  if (!gtavi_cs_same_subject(m)) {
    gtavi_cs_job_original(m)->auto_tried = 0;
    gtavi_cs_ap_end(m, GTAVI_CS_AR_SUBJECT_CHANGED);
    return;
  }
  if (m->cs_ap_kind == GTAVI_CS_AP_K_APPLY && gtavi_player_in_mission_inventory(m)) {
    gtavi_cs_ap_end(m, GTAVI_CS_AR_MISSION);
    return;
  }
  const uint64_t* ped = m->played_identity.observed.h;
  m->cs_ap_ped = ped[0];
  m->cs_ap_ped_hi = ped[1];
  gtavi_cs_original* original = gtavi_cs_job_original(m);
  gtavi_cs_row* original_rows = gtavi_cs_h0_rows[m->cs_ap_key - 1];
  int32_t r = GTAVI_CS_AR_OK;
  uint32_t total = 0, kept = 0;
  m->cs_ap_h0_new = 0;
  if (original->held && !gtavi_cs_ap_clothes(m)) {
    return;
  }
  if (m->cs_ap_kind == GTAVI_CS_AP_K_PREPARE) {
    // A no-edit copy of the current look, streamed and released: no as-found record (nothing will
    // change), no fit, no expected rows.
    const int32_t h = gtavi_cs_ap_copy(m, ped, &r);
    if (gtavi_cs_handle_bad(h)) {
      gtavi_cs_ap_end(m, r);
      return;
    }
    m->cs_ap_h = h;
    m->cs_ap_held = 1;
    m->cs_ap_expect_n = 0;
  } else if (m->cs_ap_kind == GTAVI_CS_AP_K_APPLY) {
    if (!original->held) {  // "as found", before the first change
      gtavi_cs_first_keep(m, m->cs_ap_key, original_rows);
      const int32_t h0 = gtavi_cs_ap_copy(m, ped, &r);
      if (gtavi_cs_handle_bad(h0)) {
        gtavi_cs_ap_end(m, r);
        return;
      }
      // An empty list is no look.
      if (!gtavi_cs_slot_rows(m, h0, original_rows, GTAVI_CS_ROWS, &total, &kept) || !kept ||
          total > kept) {
        gtavi_cs_free(m, h0);
        gtavi_cs_ap_end(m, GTAVI_CS_AR_POOL);
        return;
      }
      original->collection = h0;
      original->held = 1;
      original->changed = 0;  // of an earlier look, never put back: `unresolved` tells that
      original->other_seen = 0;
      original->prepared_d = 0;
      original->auto_tried = 0;
      original->count = kept;
      gtavi_cs_clothes_left(m->cs_ap_key, original_rows, kept);
      m->cs_ap_h0_new = 1;
    }
    const int32_t h = gtavi_cs_ap_copy(m, ped, &r);
    if (gtavi_cs_handle_bad(h)) {
      gtavi_cs_ap_end(m, r);
      return;
    }
    m->cs_ap_h = h;
    m->cs_ap_held = 1;
    for (uint32_t i = 0; i < m->cs_ap_edit_n; ++i) {
      m->world_call.args[0] = (uint64_t)(uint32_t)h;
      m->world_call.args[1] = m->cs_ap_edits[i];
      m->world_call.args[2] = ped[0];
      m->world_call.args[3] = ped[1];
      m->world_call.args[4] = 0;
      gtavi_world_call(m, GTAVI_NAT(m, CS_FIT), 5);
      if (!(m->world_call.ret[0] & 0xffu)) {
        m->cs_ap_fit_refused++;
        gtavi_cs_ap_end(m, GTAVI_CS_AR_FIT_REFUSED);  // nothing partial is applied
        return;
      }
    }
    if (gtavi_cs_takeoff_runs(m)) {
      const int fresh = m->cs_ap_h0_new;  // read in this update, as the other one is
      r = gtavi_cs_takeoff_edit(m, h, fresh ? original_rows : gtavi_cs_snap,
                                fresh ? original->count : m->cs_rows_n, gtavi_cs_expect, &kept);
      if (r != GTAVI_CS_AR_OK) {
        gtavi_cs_ap_end(m, r);
        return;
      }
    } else if (!gtavi_cs_slot_rows(m, h, gtavi_cs_expect, GTAVI_CS_ROWS, &total, &kept) ||
               total > kept) {
      gtavi_cs_ap_end(m, GTAVI_CS_AR_POOL);
      return;
    }
    // Fit can answer yes without adding the garment. Wear must go on with the rest of its outfit:
    // it counts what is worn at its end.
    if (!m->cs_wr_phase && !gtavi_cs_ap_fitted(m, kept)) {
      m->cs_ap_fit_refused++;
      gtavi_cs_ap_end(m, GTAVI_CS_AR_FIT_REFUSED);
      return;
    }
    m->cs_ap_expect_n = kept;
  } else {
    // Restore: the record must still be live and unchanged before anything streams it.
    if (original->prepared_d) {
      uint64_t phase;
      if (!gtavi_cs_phase(m, original->collection, &phase) ||
          ((phase >> 16) & 0xffffffu) != 0x0101u) {
        gtavi_cs_ap_drop_h0(m, original);
        gtavi_cs_ap_end(m, GTAVI_CS_AR_RECORD_STALE);
        return;
      }
      for (uint32_t i = 0; i < original->count; ++i) {
        gtavi_cs_expect[i] = original_rows[i];
      }
      m->cs_ap_expect_n = original->count;
      m->cs_ap_h = original->collection;
      m->cs_ap_held = 1;
      m->cs_ap_is_h0 = 1;
      m->cs_ap_task = 0;
      gtavi_cs_ap_sample_stream(m, original);
      return;
    }
    if (!gtavi_cs_slot_rows(m, original->collection, gtavi_cs_expect, GTAVI_CS_ROWS, &total,
                            &kept) ||
        total > kept ||
        !gtavi_cs_rows_same(gtavi_cs_expect, kept, original_rows, original->count)) {
      gtavi_cs_ap_drop_h0(m, original);
      gtavi_cs_ap_end(m, GTAVI_CS_AR_RECORD_STALE);
      return;
    }
    m->cs_ap_expect_n = kept;
    m->cs_ap_h = original->collection;  // still the as-found record until it is applied
    m->cs_ap_held = 1;
    m->cs_ap_is_h0 = 1;
  }
  // The stream's type token, refused unless its descriptor hash is the pinned one.
  uint32_t fail = 0;
  m->tex2_type_hash = 0;
  m->cs_ap_type = gtavi_vm_type_token(m, GTAVI_CS_STREAM_TYPE_INDEX, &fail);
  m->cs_ap_type_fail = fail;
  m->cs_ap_type_hash = m->tex2_type_hash;
  if (!m->cs_ap_type) {
    gtavi_cs_ap_end(m, GTAVI_CS_AR_TOKEN);
    return;
  }
  if (!m->cs_type_hash_expect) {
    gtavi_cs_ap_end(m, GTAVI_CS_AR_TOKEN_UNCONFIRMED);  // observed only: nothing streamed
    return;
  }
  if (m->cs_ap_type_hash != m->cs_type_hash_expect) {
    gtavi_cs_ap_end(m, GTAVI_CS_AR_TOKEN);
    return;
  }
  m->world_call.args[0] = (uint64_t)(uint32_t)m->cs_ap_h;
  m->world_call.args[1] = 0;  // no cancellation
  m->world_call.args[2] = m->cs_ap_type;
  gtavi_world_call_pinned(m, GTAVI_NAT(m, CS_STREAM), 3);
  m->cs_ap_task = m->world_call.ret[0];
  gtavi_cs_ap_sample_stream(m, 0);
}

// Whether the ped wears the look the job expects, on a fresh capture.
static int gtavi_cs_wears_expected(gtavi_worker_mem* m) {
  return gtavi_cs_whole(m) &&
         gtavi_cs_rows_same(gtavi_cs_expect, m->cs_ap_expect_n, gtavi_cs_snap, m->cs_rows_n);
}

static void gtavi_cs_ap_poll(gtavi_worker_mem* m) {
  if (!gtavi_cs_same_subject(m)) {
    gtavi_cs_ap_end(m, GTAVI_CS_AR_SUBJECT_CHANGED);
    return;
  }
  if (!gtavi_ret_bool(GTAVI_CALL2(m, CS_READY, GTAVI_PLAIN, m->cs_ap_q, m->cs_ap_d))) {
    const uint32_t budget = m->cs_ap_kind == GTAVI_CS_AP_K_RESTORE ? GTAVI_CS_RESTORE_READY_TICKS
                                                                   : GTAVI_CS_READY_TICKS;
    if (++m->cs_ap_wait >= budget) {
      gtavi_cs_ap_end(m, GTAVI_CS_AR_TIMEOUT);
    }
    return;
  }
  m->cs_ap_ready_ticks = m->cs_ap_wait;
  if (m->cs_ap_kind == GTAVI_CS_AP_K_PREPARE) {
    gtavi_cs_ap_release_h(m);  // settled: released at once, never applied
    gtavi_cs_ap_end(m, GTAVI_CS_AR_PREPARED);
    return;
  }
  if (!gtavi_cs_ap_clothes(m)) {
    return;  // not what the look was made for, or no reading yet
  }
  // On the reading just taken: afterwards a restore that changed nothing looks like any other.
  m->cs_ap_was_on =
      m->cs_ap_kind == GTAVI_CS_AP_K_RESTORE &&
      gtavi_cs_rows_same(gtavi_cs_expect, m->cs_ap_expect_n, gtavi_cs_snap, m->cs_rows_n);
  // A mission can begin while the look loads: the change is refused as it is at the request.
  if (m->cs_ap_kind == GTAVI_CS_AP_K_APPLY && gtavi_player_in_mission_inventory(m)) {
    gtavi_cs_ap_end(m, GTAVI_CS_AR_MISSION);
    return;
  }
  m->cs_ap_apply_ret = (uint32_t)gtavi_ret_bool(GTAVI_ECALL3(
      m, CS_APPLY, m->played_identity.observed.h, GTAVI_PLAIN, m->cs_ap_q, m->cs_ap_d, 0));
  gtavi_cs_ap_release_h(
      m);  // in the apply tick (the engine's pattern); a restore's record goes too
  if (!m->cs_ap_apply_ret) {
    gtavi_cs_ap_end(m, GTAVI_CS_AR_APPLY);
    return;
  }
  // Any accepted apply may have changed the look, edits or not. A restore still needs verification.
  gtavi_cs_job_original(m)->changed = m->cs_ap_kind == GTAVI_CS_AP_K_APPLY;
  gtavi_cs_job_original(m)->other_seen = 0;
  gtavi_cs_clothes_left(m->cs_ap_key, gtavi_cs_expect, m->cs_ap_expect_n);
  m->cs_ap_apply_tick = m->tick_count;
  m->cs_ap_verify_i = 0;
  m->cs_ap_state = GTAVI_CS_AP_VERIFY;
}

static void gtavi_cs_ap_verify(gtavi_worker_mem* m) {
  const uint32_t since = m->tick_count - m->cs_ap_apply_tick;
  if (since < k_cs_verify_after[m->cs_ap_verify_i]) {
    return;
  }
  if (!gtavi_cs_same_subject(m)) {
    if (m->cs_ap_kind == GTAVI_CS_AP_K_RESTORE) {
      gtavi_cs_job_original(m)->unresolved = 1;
    }
    gtavi_cs_ap_end(m, GTAVI_CS_AR_SUBJECT_CHANGED);
    return;
  }
  // Every scheduled check runs (+0, +1, +5, +30) on a mode-2 recapture. +0 and +1 may still be
  // settling; OK needs the +5 and the +30 checks to match (079 stopped at the first equal mode-0
  // recapture and never looked again).
  const uint32_t i = m->cs_ap_verify_i;
  if (gtavi_cs_wears_expected(m)) {
    m->cs_ap_match_mask |= 1u << i;
    if (m->cs_ap_match_after < 0) {
      m->cs_ap_match_after = (int32_t)since;
    }
  }
  // A look that was never seen as asked: what the game made of it, once settled, is what the menu
  // left. After a match, what differs is the game's own change.
  if (i == sizeof(k_cs_verify_after) - 2u && !m->cs_ap_match_mask &&
      m->cs_result == GTAVI_CS_R_OK && m->cs_rows_total == m->cs_rows_n && m->cs_rows_n) {
    gtavi_cs_clothes_left(m->cs_ap_key, gtavi_cs_snap, m->cs_rows_n);
  }
  if (++m->cs_ap_verify_i < sizeof(k_cs_verify_after)) {
    return;
  }
  const uint32_t settled = (1u << (sizeof(k_cs_verify_after) - 2u)) |
                           (1u << (sizeof(k_cs_verify_after) - 1u));  // +5 and +30
  if ((m->cs_ap_match_mask & settled) == settled) {
    if (m->cs_ap_kind == GTAVI_CS_AP_K_RESTORE) {
      gtavi_cs_original* original = gtavi_cs_job_original(m);
      if (!(original->lost & GTAVI_CS_LOST_FIRST) ||
          gtavi_cs_first_worn(m, m->cs_ap_key, gtavi_cs_snap, m->cs_rows_n)) {
        gtavi_cs_first_back(original);  // put back and checked
      }
    }
    gtavi_cs_ap_end(m, GTAVI_CS_AR_OK);
    return;
  }
  if (m->cs_ap_kind == GTAVI_CS_AP_K_RESTORE) {
    gtavi_cs_job_original(m)->unresolved = 1;  // applied but not confirmed; the record is gone
  } else {
    gtavi_cs_job_original(m)->changed =
        1;  // something changed that we cannot confirm: a restore is owed
  }
  gtavi_cs_ap_end(m, GTAVI_CS_AR_MISMATCH);
}

// --- Saved Outfits' Wear (contract in studio.h). ---

_Static_assert(GTAVI_PREFS_OUTFIT_ITEMS <= 32, "one bit per saved garment");
GTAVI_SHARED gtavi_wear_items s_wear_items;
GTAVI_SHARED uint64_t s_wear_generation;

// A repeated item can have more than one state. Any exact match wins.
static int gtavi_cs_wear_match(gtavi_worker_mem* m, uint32_t k, gtavi_wear_items* misses) {
  int present = 0;
  for (uint32_t i = 0; i < m->cs_rows_n; ++i) {
    if (gtavi_cs_snap[i].item == m->cs_wr_item[k]) {
      if (gtavi_cs_snap[i].state == m->cs_wr_state[k]) {
        return 1;
      }
      present = 1;
    }
  }
  // An older outfit can hold dirt: it is never put on, and nothing is missing without it.
  gtavi_cs_item item;
  if (gtavi_cs_lookup(m, m->cs_wr_item[k], &item) && gtavi_cs_no_garment(item.category)) {
    return 1;
  }
  if (misses) {
    if (present) {
      misses->wrong_state |= 1u << k;
    } else {
      misses->missing |= 1u << k;
    }
  }
  return 0;
}

static int gtavi_cs_wear_same(gtavi_worker_mem* m) {
  const uint64_t* ped = m->played_identity.observed.h;
  return m->played_identity.coherent && m->played_identity.generation == s_wear_generation &&
         ped[0] == m->cs_wr_ped && ped[1] == m->cs_wr_ped_hi &&
         gtavi_player_ped_ptr(m) == m->cs_wr_ptr && m->player_model == m->cs_wr_model &&
         gtavi_cs_character(m) == (uint32_t)gtavi_player_character(m);
}

static void gtavi_cs_wear_end(gtavi_worker_mem* m, int32_t r) {
  m->cs_wr_phase = GTAVI_CS_WEAR_IDLE;
  m->cs_wr_result = r;
  m->cs_wr_result_tick = m->tick_count ? m->tick_count : 1u;
}

// The outfit's items a final capture of the same character shows with their saved state.
static void gtavi_cs_wear_count(gtavi_worker_mem* m, int32_t r) {
  m->cs_wr_worn = -1;
  if (gtavi_cs_whole(m)) {
    int32_t worn = 0;
    s_wear_items = (gtavi_wear_items){0};
    for (uint32_t k = 0; k < m->cs_wr_n; ++k) {
      worn += gtavi_cs_wear_match(m, k, &s_wear_items);
    }
    m->cs_wr_worn = worn;
  }
  if (r == GTAVI_CS_WR_WORN && m->cs_wr_worn != (int32_t)m->cs_wr_n) {
    r = m->cs_wr_worn < 0 ? GTAVI_CS_WR_FAILED : GTAVI_CS_WR_PARTIAL;
  }
  gtavi_cs_wear_end(m, r);
}

int gtavi_cs_wear(void* user, const gtavi_saved_outfit* o) {
  gtavi_worker_mem* m = (gtavi_worker_mem*)user;
  uint64_t ped[2];
  if (!o || m->cs_ap_state != GTAVI_CS_AP_IDLE || o->count == 0 ||
      o->count > GTAVI_PREFS_OUTFIT_ITEMS || (int)o->character != gtavi_player_character(m)) {
    return 0;
  }
  // A press for no one or another character is taken, so the row owns its result, and warned of
  // here: the chain's first step, in this tick, ends it on the character it does not dress.
  if (!gtavi_cs_admit(m, 0, CS_REF_MISSION | CS_REF_READING, 0, 0) ||
      !gtavi_anim_subject(m, 0, ped)) {
    return 0;
  }
  gtavi_outfit_bind(m, GTAVI_OF_WEAR, -1);
  s_wear_generation = m->played_identity.generation;
  volatile uint32_t* const wi = m->cs_wr_item;  // no memcpy idiom in the blob
  volatile uint32_t* const ws = m->cs_wr_state;
  for (uint32_t k = 0; k < o->count; ++k) {
    wi[k] = o->item[k];
    ws[k] = o->state[k];
  }
  m->cs_wr_n = o->count;
  m->cs_wr_edit_n = 0;
  m->cs_wr_next = 0;
  m->cs_wr_job = 0;
  m->cs_wr_jobs = 0;
  m->cs_wr_ped = ped[0];
  m->cs_wr_ped_hi = ped[1];
  m->cs_wr_ptr = gtavi_player_ped_ptr(m);
  m->cs_wr_model = m->player_model;
  m->cs_wr_job_result = GTAVI_CS_AR_NONE;
  m->cs_wr_worn = -1;
  m->cs_wr_result = GTAVI_CS_WR_RUNNING;
  m->cs_wr_phase = GTAVI_CS_WEAR_START;
  m->cs_wr_runs++;
  return 1;
}

int32_t gtavi_cs_wear_result(const void* user, int32_t* worn, uint32_t* total) {
  const gtavi_worker_mem* m = (const gtavi_worker_mem*)user;
  const int32_t r = !m                                      ? GTAVI_CS_WR_NONE
                    : m->cs_wr_phase                        ? GTAVI_CS_WR_RUNNING
                    : gtavi_recent(m, m->cs_wr_result_tick) ? m->cs_wr_result
                                                            : GTAVI_CS_WR_NONE;
  if (worn) {
    *worn = m ? m->cs_wr_worn : -1;
  }
  if (total) {
    *total = m ? m->cs_wr_n : 0u;
  }
  return r;
}

// One step of the chain, before the job dispatch: a job starts and makes its request in the same
// tick, on the character this step has just checked.
static void gtavi_cs_wear_step(gtavi_worker_mem* m) {
  if (m->cs_wr_phase == GTAVI_CS_WEAR_IDLE) {
    return;
  }
  if (m->cs_wr_phase == GTAVI_CS_WEAR_JOB && m->cs_ap_state != GTAVI_CS_AP_IDLE) {
    // The job only recaptures at scheduled offsets. A different subject even for one
    // intervening tick ends the chain, not the posted job's verification or drain.
    if (!gtavi_cs_same_subject(m) || m->player_model != m->cs_wr_model) {
      gtavi_cs_wear_end(m, GTAVI_CS_WR_CHARACTER);
    }
    return;
  }
  if (!gtavi_cs_wear_same(m)) {
    gtavi_cs_wear_end(m, GTAVI_CS_WR_CHARACTER);  // nothing more for a replacement character
    return;
  }
  if (m->cs_wr_phase == GTAVI_CS_WEAR_JOB &&
      (m->cs_ap_runs != m->cs_wr_job || m->cs_ap_result != GTAVI_CS_AR_OK)) {
    m->cs_wr_job_result = m->cs_ap_runs == m->cs_wr_job ? m->cs_ap_result : GTAVI_CS_AR_NONE;
    gtavi_cs_wear_count(m, GTAVI_CS_WR_FAILED);
    return;
  }
  if (m->cs_wr_phase == GTAVI_CS_WEAR_START) {
    // Only what this capture does not show with its saved state needs an edit.
    if (!gtavi_cs_whole(m)) {
      gtavi_cs_wear_end(m, GTAVI_CS_WR_FAILED);
      return;
    }
    for (uint32_t k = 0; k < m->cs_wr_n; ++k) {
      if (!gtavi_cs_wear_match(m, k, 0)) {
        m->cs_wr_edit[m->cs_wr_edit_n++] =
            (uint64_t)m->cs_wr_item[k] | ((uint64_t)m->cs_wr_state[k] << 32);
      }
    }
  }
  if (m->cs_wr_next >= m->cs_wr_edit_n) {
    gtavi_cs_wear_count(m, GTAVI_CS_WR_WORN);
    return;
  }
  const uint32_t left = m->cs_wr_edit_n - m->cs_wr_next;
  const uint32_t n = left < GTAVI_CS_EDITS_MAX ? left : GTAVI_CS_EDITS_MAX;
  if (!gtavi_cs_ap_start(m, GTAVI_CS_AP_K_APPLY, &m->cs_wr_edit[m->cs_wr_next], (int)n)) {
    gtavi_cs_wear_count(m, GTAVI_CS_WR_FAILED);
    return;
  }
  m->cs_wr_next += n;
  m->cs_wr_job = m->cs_ap_runs;
  m->cs_wr_jobs++;
  m->cs_wr_phase = GTAVI_CS_WEAR_JOB;
}

// Unloading / Turn Off All: cancel an apply (waiting for a running stream), put the as-found look
// back when ours is on, then let the record go. A restore runs to its end. A wear's queued jobs are
// dropped; its job in flight ends here as any job does. Without `start` it only finishes, so that a
// job that just ended keeps its result on screen for a tick before a restore follows.
static void gtavi_cs_stop_step(gtavi_worker_mem* m, int start) {
  const int revert = m->release_all || (m->cs_off_request & GTAVI_CS_RELEASE_LOOK);
  if (m->cs_wr_phase != GTAVI_CS_WEAR_IDLE) {
    gtavi_cs_wear_end(m, GTAVI_CS_WR_STOPPED);
  }
  if ((!revert || m->cs_ap_kind == GTAVI_CS_AP_K_APPLY) &&
      (m->cs_ap_state == GTAVI_CS_AP_REQUESTED || m->cs_ap_state == GTAVI_CS_AP_POLL)) {
    gtavi_cs_ap_end(m, GTAVI_CS_AR_CANCELLED);
  }
  const uint32_t key = gtavi_cs_character(m);
  if (revert && key && m->cs_ap_state == GTAVI_CS_AP_IDLE) {
    gtavi_cs_original* original = &m->cs_original[key - 1];
    if (original->held) {
      if (original->changed && !original->auto_tried) {
        if (start) {
          original->auto_tried = 1;
          gtavi_cs_ap_start(m, GTAVI_CS_AP_K_RESTORE, 0, 0);
        }
      } else {
        gtavi_cs_free(m, original->collection);
        original->held = 0;
        original->unresolved |= original->changed;
        original->changed = 0;
      }
    }
  }
  if (!start && m->cs_ap_state == GTAVI_CS_AP_IDLE && (!revert || !gtavi_cs_look_held(m)) &&
      (!revert || m->release_all || !key || !gtavi_cs_first_look(m, key))) {
    m->cs_off_request = 0;  // an unload reads no more
  }
}

// How a load is noticed: it builds the pool of looks anew, so every slot's generation starts at 0
// again, while each time a slot is taken adds one. This is read from the game's code; whether every
// load does it is not known.
//
// By the next reading some slots may have climbed again, so one that fell is enough: the kept looks
// are gone, and their handles may name looks of the game. A load goes unseen if no slot shows a
// fall beyond the wrap allowance and every held handle still matches its slot. Read on every tick,
// so a look is never kept before the first reading.
enum { GTAVI_CS_POOL_UNREAD, GTAVI_CS_POOL_SAME, GTAVI_CS_POOL_REBUILT };

static int gtavi_cs_slot_left(int held, int32_t h) {
  const uint32_t idx = (uint32_t)h & 0xffffu;
  return held && (idx >= GTAVI_CS_POOL_SLOTS || gtavi_cs_pool_gen[idx] != (uint32_t)h >> 16);
}

// Whether a slot's generation went down. It has 16 bits and wraps past 0xffff, and one tick can
// take a slot more than once (a wear frees the look it has read and takes the slot again for the
// original). So a short way forward counts as no fall, across the wrap too.
static int gtavi_cs_slot_fell(uint16_t before, uint16_t now) {
  return now < before && (uint16_t)(now - before) >= GTAVI_CS_POOL_TAKES;
}

static int gtavi_cs_pool_read(const gtavi_worker_mem* m) {
  const uint64_t slots = m->cs_pool_addr + 8u;
  uint32_t nslots = 0;
  if (!gtavi_rd32_at(m->cs_pool_addr + 4u, &nslots) || nslots != GTAVI_CS_POOL_SLOTS ||
      !gtavi_rd_range(slots, (uint64_t)nslots * GTAVI_CS_SLOT_STRIDE)) {
    return GTAVI_CS_POOL_UNREAD;  // says nothing: the last generations stand
  }
  int left = 0;
  for (uint32_t i = 0; i < GTAVI_CS_POOL_SLOTS; ++i) {
    const uint16_t gen =
        gtavi_rd16(slots + (uint64_t)i * GTAVI_CS_SLOT_STRIDE + GTAVI_CS_SLOT_GEN_OFF);
    left |= gtavi_cs_slot_fell(gtavi_cs_pool_gen[i], gen);
    gtavi_cs_pool_gen[i] = gen;
  }
  left |= gtavi_cs_slot_left(m->cs_original[0].held, m->cs_original[0].collection) ||
          gtavi_cs_slot_left(m->cs_original[1].held, m->cs_original[1].collection) ||
          gtavi_cs_slot_left(m->cs_ap_held, m->cs_ap_h);
  return left ? GTAVI_CS_POOL_REBUILT : GTAVI_CS_POOL_SAME;
}

// Both characters' originals and the job in flight are forgotten; nothing is restored and nothing
// released. After a load the loaded clothes stand, and no earlier result stays on a row. Without a
// load (a stop gave up on an unreadable pool) what the menu changed is unresolved, and every look
// it still holds is lost: taken from the pool and never given back.
static void gtavi_cs_forget(gtavi_worker_mem* m, int loaded) {
  if (m->cs_ap_state == GTAVI_CS_AP_VERIFY && m->cs_ap_kind == GTAVI_CS_AP_K_RESTORE) {
    gtavi_cs_job_original(m)->unresolved = 1;
  }
  for (uint32_t i = 0; i < 2u; ++i) {
    gtavi_cs_original* original = &m->cs_original[i];
    const uint32_t unresolved = !loaded && (original->unresolved || original->changed);
    const uint32_t job = m->cs_ap_held && m->cs_ap_key == i + 1u;
    const uint32_t lost = !loaded && (original->lost || original->held || job);
    m->cs_dropped += original->held;
    *original = (gtavi_cs_original){.unresolved = unresolved, .lost = lost};
  }
  m->cs_ap_held = 0;
  m->cs_ap_is_h0 = 0;
  if (m->cs_ap_state != GTAVI_CS_AP_IDLE && m->cs_ap_state != GTAVI_CS_AP_DRAIN) {
    gtavi_cs_ap_end(m, GTAVI_CS_AR_CANCELLED);
  }
  m->cs_ap_state = GTAVI_CS_AP_IDLE;
  gtavi_cs_wear_end(m, m->cs_wr_phase ? GTAVI_CS_WR_STOPPED : m->cs_wr_result);
  m->cs_ap_result_tick = 0;
  m->cs_wr_result_tick = 0;
  m->cs_rel_wait = 0;
}

// Whether this tick may use a kept handle. With an unread pool it may not: a load can have gone
// unseen. Everything waits for the next reading, and a stop with something to put back only as
// long as Turn Off All waits before it reports.
static int gtavi_cs_pool_step(gtavi_worker_mem* m) {
  const int pool = gtavi_cs_pool_read(m);
  if (pool == GTAVI_CS_POOL_REBUILT) {
    gtavi_cs_forget(m, 1);
  }
  if (pool != GTAVI_CS_POOL_UNREAD || !(m->release_all || m->cs_off_request)) {
    m->cs_pool_unread = 0;
    return pool != GTAVI_CS_POOL_UNREAD;
  }
  if (gtavi_cs_look_held(m) && ++m->cs_pool_unread < GTAVI_ALL_OFF_SETTLE_TICKS) {
    return 0;
  }
  if (gtavi_cs_look_held(m)) {
    gtavi_cs_forget(m, 0);
  }
  return 1;
}

static void gtavi_cs_step(gtavi_worker_mem* m) {
  if (m->release_all || m->cs_off_request) {
    gtavi_cs_stop_step(m, 1);
  } else {
    gtavi_cs_wear_step(m);
    if (m->cs_apply_auto && !m->cs_apply_auto_done && m->tick_count >= GTAVI_CS_APPLY_AUTO_TICK &&
        m->cs_ap_state == GTAVI_CS_AP_IDLE) {
      m->cs_apply_auto_done = 1;
      // The identity round-trip, or (prepare-only artifact) the no-edit preparation observation.
      gtavi_cs_ap_start(m, m->cs_apply_prepare_only ? GTAVI_CS_AP_K_PREPARE : GTAVI_CS_AP_K_APPLY,
                        0, 0);
    }
  }
  gtavi_cs_rel_watch(m);
  if (m->cs_ap_state == GTAVI_CS_AP_REQUESTED) {
    gtavi_cs_ap_request(m);
  } else if (m->cs_ap_state == GTAVI_CS_AP_POLL) {
    gtavi_cs_ap_poll(m);
    if (m->cs_ap_state == GTAVI_CS_AP_VERIFY) {
      gtavi_cs_ap_verify(m);  // the +0 check in the apply tick
    }
  } else if (m->cs_ap_state == GTAVI_CS_AP_VERIFY) {
    gtavi_cs_ap_verify(m);
  } else if (m->cs_ap_state == GTAVI_CS_AP_DRAIN) {
    gtavi_cs_ap_drain(m);
  }
  // A stop whose last job ended in this tick ends with it, before the HUD offers the rows again:
  // the next Cross is read before this unit runs.
  if ((m->release_all || m->cs_off_request) && m->cs_ap_state == GTAVI_CS_AP_IDLE) {
    gtavi_cs_stop_step(m, 0);
  }
}

GTAVI_SHARED void gtavi_worker_cs_apply(gtavi_worker_mem* m) {
  if (!m->cs_apply_on) {
    return;
  }
  const int pool_known = gtavi_cs_pool_step(m);
  gtavi_cs_sample_character(m);
  // Latch even a one-tick switch: returning to this model can't revive a receipt.
  if (!m->cs_wr_phase && m->cs_wr_runs && m->cs_wr_worn >= 0 &&
      (s_wear_generation != m->played_identity.generation || m->player_model != m->cs_wr_model ||
       gtavi_cs_character(m) != (uint32_t)gtavi_player_character(m))) {
    gtavi_outfit_bind(m, GTAVI_OF_WEAR, -1);
  }
  if (pool_known) {
    gtavi_cs_step(m);
  }
  const gtavi_cs_original* current = gtavi_cs_current_original(m);
  m->cs_h0_held = current && current->held;
  m->cs_h0 = current ? current->collection : 0;
  m->cs_h0_n = current ? current->count : 0;
  m->cs_changed = current && current->changed;
  m->cs_unresolved = current && current->unresolved;
}

void gtavi_cs_apply_op(void* user, gtavi_op_state* out) {
  const gtavi_worker_mem* m = (const gtavi_worker_mem*)user;
  out->status = GTAVI_STATUS_NONE;
  out->progress = -1;
  out->text = 0;
  if (!m) {
    return;
  }
  // Draining, the job has its result (set before the drain began): shown now, not after cleanup.
  const int draining = m->cs_ap_state == GTAVI_CS_AP_DRAIN && m->cs_ap_result != GTAVI_CS_AR_NONE;
  if (m->cs_ap_state != GTAVI_CS_AP_IDLE && !draining) {
    out->status = m->cs_ap_state == GTAVI_CS_AP_POLL ? GTAVI_STATUS_LOADING : GTAVI_STATUS_PENDING;
    out->text = m->cs_ap_state == GTAVI_CS_AP_POLL     ? "Loading the look"
                : m->cs_ap_state == GTAVI_CS_AP_VERIFY ? "Checking the look"
                                                       : "Preparing";
    return;
  }
  if (m->cs_ap_result == GTAVI_CS_AR_NONE ||
      (!draining && !gtavi_recent(m, m->cs_ap_result_tick))) {
    return;
  }
  if (m->cs_ap_kind == GTAVI_CS_AP_K_RESTORE && m->cs_ap_result != GTAVI_CS_AR_CANCELLED &&
      m->cs_ap_result != GTAVI_CS_AR_SUBJECT_CHANGED &&
      (!gtavi_cs_same_subject(m) || m->cs_ap_key != (uint32_t)gtavi_player_character(m))) {
    return;
  }
  switch (m->cs_ap_result) {
    case GTAVI_CS_AR_OK:
      out->status = GTAVI_STATUS_DONE;
      out->text = m->cs_ap_kind != GTAVI_CS_AP_K_RESTORE ? "Applied (checked)"
                  : m->cs_ap_was_on ? "Original look already restored (checked)"
                                    : "Restored (checked)";
      break;
    case GTAVI_CS_AR_FIT_REFUSED:
      out->status = GTAVI_STATUS_FAILED;
      out->text = "That item does not fit this character";
      break;
    case GTAVI_CS_AR_TIMEOUT:
      out->status = GTAVI_STATUS_FAILED;
      out->text = draining ? "Timed out loading: not applied; cleaning up"
                           : "Timed out loading: not applied";
      break;
    case GTAVI_CS_AR_MISMATCH:
      out->status = GTAVI_STATUS_FAILED;
      out->text = m->cs_ap_kind == GTAVI_CS_AP_K_RESTORE ? "Restore not confirmed"
                                                         : "Applied, but not confirmed";
      break;
    case GTAVI_CS_AR_NO_SUBJECT:
      out->status = GTAVI_STATUS_FAILED;
      out->text = "Play as Lucia or Jason to change the look";
      break;
    case GTAVI_CS_AR_NOTHING_TO_RESTORE:
      out->status = GTAVI_STATUS_FAILED;
      out->text = "No original look saved for this character";
      break;
    case GTAVI_CS_AR_TOKEN_UNCONFIRMED:
      out->status = GTAVI_STATUS_FAILED;
      out->text = "Checked the game, applied nothing (diagnostic)";
      break;
    case GTAVI_CS_AR_RECORD_STALE:
      out->status = GTAVI_STATUS_FAILED;
      out->text = "The saved look is gone: not restored";
      break;
    case GTAVI_CS_AR_PREPARED:
      out->status = GTAVI_STATUS_DONE;
      out->text = "Prepared, release requested (diagnostic, nothing applied)";
      break;
    case GTAVI_CS_AR_MISSION:
      out->status = GTAVI_STATUS_FAILED;
      out->text = k_cs_why_mission;
      break;
    case GTAVI_CS_AR_CHARACTER:
      out->status = GTAVI_STATUS_CANCELLED;
      out->text = "Character changed";
      break;
    case GTAVI_CS_AR_GAME_CHANGED:
      out->status = GTAVI_STATUS_CANCELLED;
      out->text = k_cs_game_changed;
      break;
    case GTAVI_CS_AR_CANCELLED:
    case GTAVI_CS_AR_SUBJECT_CHANGED:
      out->status = GTAVI_STATUS_CANCELLED;
      out->text = "Stopped";
      break;
    default:
      out->status = GTAVI_STATUS_FAILED;
      out->text = "Could not apply";
      break;
  }
}
