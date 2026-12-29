// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) RaringM
// Character Studio > Wardrobe Witness (diagnostic, read only).

#include "menu/core/worker_internal.h"
#include "menu/features/people/people.h"
#include "menu/features/studio/studio.h"

// --- Wardrobe Witness (contract in studio.h; diagnostic, read only). ---

// The rows of each label. Full size only in the studio diagnostic blob (GTAVI_WITH_DIAG_WITNESS);
// every use is behind gtavi_csw_bound, so elsewhere nothing references it and it is not linked.
static gtavi_csw_table gtavi_csw_tab[GTAVI_WITH_DIAG_WITNESS ? GTAVI_CSW_LABELS : 1u];

static int gtavi_csw_bound(const gtavi_worker_mem* m) {
  return GTAVI_WITH_DIAG_WITNESS && m->csw_on && gtavi_cs_bound(m) && GTAVI_NAT(m, CS_COPY_ALL);
}

static uint64_t gtavi_csw_mix(uint64_t x) {  // splitmix64's finalizer
  x ^= x >> 30;
  x *= 0xbf58476d1ce4e5b9ull;
  x ^= x >> 27;
  x *= 0x94d049bb133111ebull;
  return x ^ (x >> 31);
}

static uint64_t gtavi_csw_row_hash(uint32_t a, uint32_t b) {
  return gtavi_csw_mix(((uint64_t)a << 32) | b);
}

static uint64_t gtavi_csw_fit_hash(const uint32_t w[4]) {
  return gtavi_csw_mix(gtavi_csw_row_hash(w[0], w[1]) ^ (((uint64_t)w[2] << 32) | w[3]));
}

// The rows of a live slot: every row (up to the scan bound) into the digest, the first `max` kept.
static int gtavi_csw_rows(uint64_t slot, gtavi_cs_row* out, uint32_t max, gtavi_csw_snap* s,
                          uint32_t mode) {
  uint32_t n = 0;
  uint64_t rows = 0;
  if (!gtavi_rd32_at(slot + GTAVI_CS_SLOT_ROWS_N_OFF, &n) ||
      !gtavi_rd64_at(slot + GTAVI_CS_SLOT_ROWS_OFF, &rows)) {
    return 0;
  }
  const uint32_t scan = n < GTAVI_CSW_SCAN_ROWS ? n : GTAVI_CSW_SCAN_ROWS;
  if (scan && !gtavi_rd_range(rows, (uint64_t)scan * 8u)) {
    return 0;
  }
  uint64_t d = 0;
  uint32_t kept = 0;
  for (uint32_t i = 0; i < scan; ++i) {
    const uint32_t item = gtavi_rd32(rows + (uint64_t)i * 8u);
    const uint32_t state = gtavi_rd32(rows + (uint64_t)i * 8u + 4u);
    d += gtavi_csw_row_hash(item, state);
    if (kept < max) {
      out[kept].item = item;
      out[kept].state = state;
      ++kept;
    }
  }
  s->mode_total[mode] = n;
  s->mode_kept[mode] = kept;
  s->digest[mode] = d;
  s->flags |= (kept < n ? GTAVI_CSW_F_TRUNC : 0u) | (scan < n ? GTAVI_CSW_F_SCAN : 0u);
  return 1;
}

static uint32_t gtavi_csw_aux_count(uint64_t slot, uint32_t stream) {
  const uint64_t p = slot + (stream ? GTAVI_CS_SLOT_AUX1_N_OFF : GTAVI_CS_SLOT_AUX0_N_OFF);
  return gtavi_rd_range(p, 2) ? *(const volatile uint16_t*)(uintptr_t)p : 0u;
}

typedef struct {
  uint32_t n, rec_kept, vals_total, vals_kept, over;
  int32_t result;  // GTAVI_CSW_AR_*
  uint64_t digest;
} gtavi_csw_aux_out;

// One auxiliary record stream of a live slot (records by key, values in order) with bounded reads;
// records and values are kept only when rec / vals are given (the mode-2 collection).
static void gtavi_csw_aux(uint64_t slot, uint32_t stream, gtavi_csw_rec* rec, uint32_t* vals,
                          gtavi_csw_aux_out* o) {
  o->n = gtavi_csw_aux_count(slot, stream);
  o->rec_kept = o->vals_total = o->vals_kept = o->over = 0;
  o->digest = 0;
  o->result = GTAVI_CSW_AR_OK;
  uint64_t recs = 0;
  if (!o->n) {
    return;
  }
  const uint32_t scan = o->n < GTAVI_CSW_SCAN_ROWS ? o->n : GTAVI_CSW_SCAN_ROWS;
  if (!gtavi_rd64_at(slot + (stream ? GTAVI_CS_SLOT_AUX1_OFF : GTAVI_CS_SLOT_AUX0_OFF), &recs) ||
      !gtavi_rd_ptr(recs, (uint64_t)scan * GTAVI_CS_AUX_REC_SIZE)) {
    o->result = GTAVI_CSW_AR_READ;
    return;
  }
  if (scan < o->n) {
    o->result = GTAVI_CSW_AR_SCAN;
  }
  uint32_t budget = GTAVI_CSW_SCAN_VALS;
  for (uint32_t i = 0; i < scan; ++i) {
    const uint64_t r = recs + (uint64_t)i * GTAVI_CS_AUX_REC_SIZE;
    const uint32_t key = gtavi_rd32(r);
    const uint32_t cap = gtavi_rd32(r + 8u);
    const uint32_t len = gtavi_rd32(r + 0xcu);
    const uint64_t vp = gtavi_rd64(r + 0x10u);
    o->over += len > cap;
    o->vals_total += len;
    uint32_t take = len < budget ? len : budget;
    if (take < len && o->result == GTAVI_CSW_AR_OK) {
      o->result = GTAVI_CSW_AR_SCAN;
    }
    if (take && (!gtavi_rd_range(vp, (uint64_t)take * 4u) || (vp & 3u))) {
      o->result = GTAVI_CSW_AR_READ;
      take = 0;
    }
    budget -= take;
    gtavi_csw_rec* kr = (rec && o->rec_kept < GTAVI_CSW_RECS) ? &rec[o->rec_kept++] : 0;
    if (kr) {
      kr->key = key;
      kr->len = len;
      kr->cap = cap;
      kr->first = (uint16_t)o->vals_kept;
      kr->kept = 0;
    }
    uint64_t h = gtavi_csw_mix(0x9e3779b97f4a7c15ull ^ key);
    for (uint32_t k = 0; k < take; ++k) {
      const uint32_t v = gtavi_rd32(vp + (uint64_t)k * 4u);
      h = gtavi_csw_mix(h + v + 0x9e3779b97f4a7c15ull);
      if (kr && o->vals_kept < GTAVI_CSW_VALS) {
        vals[o->vals_kept++] = v;
        kr->kept++;
      }
    }
    o->digest += gtavi_csw_mix(h ^ ((uint64_t)len << 32));
  }
}

// The script the pinned call will belong to, checked before the call so that it is never made
// without one: the home if it is still the same live thread, else the live current thread, made the
// home here if nothing else depends on the old one. 0 = none: the reader is not called.
static int gtavi_csw_owner(gtavi_worker_mem* m) {
  const uint64_t* holder = gtavi_script_holder(m);
  if (!holder) {
    return 0;
  }
  if (gtavi_thread_alive(m->god_home_thread) &&
      gtavi_thread_id(m->god_home_thread) == m->god_home_id) {
    return 1;
  }
  const uint64_t t = holder[1];
  if (!gtavi_thread_alive(t) || gtavi_home_in_use(m)) {
    return 0;
  }
  m->god_home_thread = t;
  m->god_home_id = gtavi_thread_id(t);
  m->god_rehomes++;
  return 1;
}

// The fitted reader (pinned) on the player: its managed array is read at once (it lives in the
// pinned script's GC heap and is never kept).
static void gtavi_csw_fitted(gtavi_worker_mem* m, gtavi_csw_snap* s, gtavi_csw_table* t,
                             const uint64_t ped[2]) {
  if (!m->csw_fitted_on || !GTAVI_NAT(m, CS_FITTED_ROWS)) {
    s->fit_result = GTAVI_CSW_FR_OFF;
    return;
  }
  if (!gtavi_csw_owner(m)) {
    s->fit_result = GTAVI_CSW_FR_OWNER;
    return;
  }
  const uint64_t a = GTAVI_ECALL0(m, CS_FITTED_ROWS, ped, GTAVI_PINNED);
  m->csw_fit_calls++;
  if (!a) {
    s->fit_result = GTAVI_CSW_FR_NULL;
    return;
  }
  if (!gtavi_rd_ptr(a, GTAVI_CS_FIT_ARR_DATA_OFF)) {
    s->fit_result = GTAVI_CSW_FR_READ;
    return;
  }
  const uint32_t n = gtavi_rd32(a + GTAVI_CS_FIT_ARR_COUNT_OFF);
  const uint32_t cap = gtavi_rd32(a + GTAVI_CS_FIT_ARR_CAP_OFF);
  const uint32_t stride = gtavi_rd32(a + GTAVI_CS_FIT_ARR_STRIDE_OFF);
  const uint8_t aflags = *(const volatile uint8_t*)(uintptr_t)(a + GTAVI_CS_FIT_ARR_FLAGS_OFF);
  if (stride != 16u || (aflags & 1u) || n > cap) {
    s->fit_result = GTAVI_CSW_FR_SHAPE;
    return;
  }
  const uint32_t scan = n < GTAVI_CSW_SCAN_ROWS ? n : GTAVI_CSW_SCAN_ROWS;
  const uint64_t e = a + GTAVI_CS_FIT_ARR_DATA_OFF;
  if (scan && !gtavi_rd_range(e, (uint64_t)scan * 16u)) {
    s->fit_result = GTAVI_CSW_FR_READ;
    return;
  }
  uint64_t d = 0;
  uint32_t kept = 0;
  for (uint32_t i = 0; i < scan; ++i) {
    uint32_t w[4];
    for (uint32_t k = 0; k < 4u; ++k) {
      w[k] = gtavi_rd32(e + (uint64_t)i * 16u + k * 4u);
    }
    d += gtavi_csw_fit_hash(w);
    if (kept < GTAVI_CSW_FITTED) {
      for (uint32_t k = 0; k < 4u; ++k) {
        t->fitted[kept][k] = w[k];
      }
      ++kept;
    }
  }
  s->fit_total = n;
  s->fit_kept = kept;
  s->fit_digest = d;
  s->flags |= (kept < n ? GTAVI_CSW_F_TRUNC : 0u) | (scan < n ? GTAVI_CSW_F_SCAN : 0u);
  s->fit_result = GTAVI_CSW_FR_OK;
}

static void gtavi_csw_release(gtavi_worker_mem* m, int32_t h) {
  if (!gtavi_cs_handle_bad(h)) {
    GTAVI_CALL1(m, CS_RELEASE, GTAVI_PLAIN, (uint64_t)(uint32_t)h);  // never leak a collection
    m->csw_releases++;
  }
}

// Auxiliary records before the copy other than the fresh collection's own
// (GTAVI_CSW_FRESH_AUX_DIGEST).
static int gtavi_csw_pre_aux_dirty(const gtavi_csw_snap* s, uint32_t mode) {
  return s->pre_aux[mode] && !((s->pre_aux_fresh >> mode) & 1u);
}

// One copy of `mode` into the fresh collection h, then its rows and auxiliary streams.
static void gtavi_csw_mode(gtavi_worker_mem* m, gtavi_csw_snap* s, gtavi_csw_table* t,
                           const uint64_t ped[2], uint32_t mode, int32_t h) {
  uint64_t slot = gtavi_cs_slot(m, h);
  if (!slot) {
    s->mode_result[mode] = GTAVI_CS_R_POOL;
    s->flags |= GTAVI_CSW_F_PARTIAL;
    return;
  }
  uint32_t pre = 0;
  gtavi_rd32_at(slot + GTAVI_CS_SLOT_ROWS_N_OFF, &pre);
  s->pre_rows[mode] = pre;
  const uint32_t aux0 = gtavi_csw_aux_count(slot, 0);
  const uint32_t aux1 = gtavi_csw_aux_count(slot, 1);
  s->pre_aux[mode] = aux0 + aux1;
  if (aux0 == 1u && !aux1) {
    gtavi_csw_aux_out o;
    gtavi_csw_aux(slot, 0, 0, 0, &o);
    if (o.result == GTAVI_CSW_AR_OK && o.digest == GTAVI_CSW_FRESH_AUX_DIGEST) {
      s->pre_aux_fresh |= 1u << mode;
    }
  }
  if (pre || gtavi_csw_pre_aux_dirty(s, mode)) {
    s->flags |= GTAVI_CSW_F_DIRTY;
  }
  const uint64_t hc = (uint64_t)(uint32_t)h;
  const uint64_t r = mode == 0u   ? GTAVI_ECALL1(m, CS_COPY_CURRENT, ped, GTAVI_PLAIN, hc)
                     : mode == 1u ? GTAVI_ECALL1(m, CS_COPY_BASE, ped, GTAVI_PLAIN, hc)
                                  : GTAVI_ECALL1(m, CS_COPY_ALL, ped, GTAVI_PLAIN, hc);
  if (!gtavi_ret_bool(r)) {
    s->mode_result[mode] = GTAVI_CS_R_COPY;
    s->flags |= GTAVI_CSW_F_PARTIAL;
    return;
  }
  slot = gtavi_cs_slot(m, h);  // the generation is checked again after the copy
  if (!slot || !gtavi_csw_rows(slot, t->rows[mode], GTAVI_CSW_ROWS, s, mode)) {
    s->mode_result[mode] = GTAVI_CS_R_POOL;
    s->flags |= GTAVI_CSW_F_PARTIAL;
    return;
  }
  s->mode_result[mode] = GTAVI_CS_R_OK;
  for (uint32_t k = 0; k < 2u; ++k) {
    gtavi_csw_aux_out o;
    const int keep = mode == 2u;
    gtavi_csw_aux(slot, k, keep ? t->rec[k] : 0, keep ? t->vals[k] : 0, &o);
    s->aux_n[mode][k] = o.n;
    s->aux_digest[mode][k] = o.digest;
    if (o.result != GTAVI_CSW_AR_OK) {
      s->flags |= o.result == GTAVI_CSW_AR_SCAN ? GTAVI_CSW_F_SCAN : GTAVI_CSW_F_PARTIAL;
    }
    if (keep) {
      s->aux_result[k] = o.result;
      s->rec_kept[k] = o.rec_kept;
      s->vals_total[k] = o.vals_total;
      s->vals_kept[k] = o.vals_kept;
      s->len_over_cap[k] = o.over;
      if (o.rec_kept < o.n || o.vals_kept < o.vals_total) {
        s->flags |= GTAVI_CSW_F_TRUNC;
      }
    }
  }
}

// Kept out of the tick, which grows by several times this function's size with it inlined.
static GTAVI_OUTLINE void gtavi_csw_take(gtavi_worker_mem* m, int32_t label) {
  gtavi_csw_snap* s = &m->csw[label];
  gtavi_csw_table* t = &gtavi_csw_tab[GTAVI_WITH_DIAG_WITNESS ? label : 0];
  gtavi_zero_u32((volatile uint32_t*)s, (unsigned)(sizeof(*s) / 4u));
  gtavi_zero_u32((volatile uint32_t*)t, (unsigned)(sizeof(*t) / 4u));
  s->seq = ++m->csw_seq;
  s->tick = m->tick_count;
  s->status = GTAVI_CSW_S_REFUSED;
  for (uint32_t i = 0; i < GTAVI_CSW_MODES; ++i) {
    s->handle[i] = -1;
  }
  m->csw_last = label;
  m->csw_result_tick = m->tick_count ? m->tick_count : 1u;
  m->csw_tab_addr = (uint64_t)(uintptr_t)gtavi_csw_tab;
  if (m->cs_ap_state != GTAVI_CS_AP_IDLE) {
    s->refused = GTAVI_CSW_REF_BUSY;
    return;
  }
  uint64_t ped[2];
  const uint64_t cped = gtavi_player_ped_ptr(m);
  if (!cped || !gtavi_player_handle(m, ped)) {
    s->refused = GTAVI_CSW_REF_PLAYER;
    return;
  }
  // Three fresh collections held together: no copy can reach another's slot.
  int32_t h[GTAVI_CSW_MODES] = {-1, -1, -1};
  uint32_t got = 0;
  for (; got < GTAVI_CSW_MODES; ++got) {
    h[got] = gtavi_ret_i32(GTAVI_CALL0(m, CS_ALLOC, GTAVI_PLAIN));
    if (gtavi_cs_handle_bad(h[got])) {
      break;
    }
    m->csw_allocs++;
  }
  if (got < GTAVI_CSW_MODES) {
    for (uint32_t i = 0; i < got; ++i) {
      gtavi_csw_release(m, h[i]);
    }
    s->refused = GTAVI_CSW_REF_ALLOC;
    return;
  }
  s->status = GTAVI_CSW_S_TAKEN;
  s->ped[0] = ped[0];
  s->ped[1] = ped[1];
  s->cped = cped;
  s->model = GTAVI_NAT(m, GET_ENTITY_MODEL) ? GTAVI_ECALL0(m, GET_ENTITY_MODEL, ped, GTAVI_PLAIN)
                                            : m->player_model;
  for (uint32_t i = 0; i < GTAVI_CSW_MODES; ++i) {
    s->handle[i] = h[i];
    gtavi_csw_mode(m, s, t, ped, i, h[i]);
  }
  gtavi_csw_fitted(m, s, t, ped);
  for (uint32_t i = 0; i < GTAVI_CSW_MODES; ++i) {
    gtavi_csw_release(m, h[i]);
  }
  if (s->mode_result[2] != GTAVI_CS_R_OK) {
    s->aux_result[0] = s->aux_result[1] = GTAVI_CSW_AR_NO_COPY;
  }
  if (s->fit_result != GTAVI_CSW_FR_OK && s->fit_result != GTAVI_CSW_FR_OFF) {
    s->flags |= GTAVI_CSW_F_PARTIAL;
  }
  for (uint32_t i = 1; i < GTAVI_CSW_MODES; ++i) {
    if (s->mode_result[i] == GTAVI_CS_R_OK && s->mode_result[0] == GTAVI_CS_R_OK &&
        (s->aux_digest[i][0] != s->aux_digest[0][0] ||
         s->aux_digest[i][1] != s->aux_digest[0][1])) {
      s->flags |= GTAVI_CSW_F_AUX_MODES;
    }
  }
  if (label) {
    const gtavi_csw_snap* a = &m->csw[0];
    if (a->status != GTAVI_CSW_S_TAKEN) {
      s->flags |= GTAVI_CSW_F_NO_A;
    } else if (a->ped[0] != s->ped[0] || a->ped[1] != s->ped[1] || a->cped != s->cped ||
               a->model != s->model) {
      s->flags |= GTAVI_CSW_F_OTHER;
    }
  }
}

GTAVI_SHARED void gtavi_worker_cs_witness(gtavi_worker_mem* m) {
  const int32_t req = m->csw_req;
  if (!req) {
    return;
  }
  m->csw_req = 0;
  if (gtavi_csw_bound(m) && !m->release_all && req >= 1 && req <= (int32_t)GTAVI_CSW_LABELS) {
    gtavi_csw_take(m, req - 1);
  }
}

const char* gtavi_cs_witness_unavailable(void* user) {
  const gtavi_worker_mem* m = (const gtavi_worker_mem*)user;
  if (!m || !gtavi_csw_bound(m)) {
    return "Not in this build";
  }
  if (m->release_all) {
    return "Menu is shutting down";
  }
  if (m->csw_req) {
    return "Working";
  }
  return m->cs_ap_state != GTAVI_CS_AP_IDLE ? "A look change is running" : 0;
}

int gtavi_cs_witness(void* user, int32_t label) {
  gtavi_worker_mem* m = (gtavi_worker_mem*)user;
  if (!m || label < 0 || label >= (int32_t)GTAVI_CSW_LABELS || gtavi_cs_witness_unavailable(m)) {
    return 0;
  }
  m->csw_req = label + 1;
  return 1;
}

void gtavi_cs_witness_op(void* user, gtavi_op_state* out) {
  static const char* const k_pending[GTAVI_CSW_LABELS] = {"Taking snapshot A", "Taking snapshot B",
                                                          "Taking snapshot C"};
  static const char* const k_done[GTAVI_CSW_LABELS] = {"Snapshot A taken", "Snapshot B taken",
                                                       "Snapshot C taken"};
  const gtavi_worker_mem* m = (const gtavi_worker_mem*)user;
  gtavi_op_clear(out);
  if (!m) {
    return;
  }
  if (m->csw_req >= 1 && m->csw_req <= (int32_t)GTAVI_CSW_LABELS) {
    out->status = GTAVI_STATUS_PENDING;
    out->text = k_pending[m->csw_req - 1];
    return;
  }
  if (m->csw_last < 0 || m->csw_last >= (int32_t)GTAVI_CSW_LABELS ||
      !gtavi_recent(m, m->csw_result_tick)) {
    return;
  }
  const gtavi_csw_snap* s = &m->csw[m->csw_last];
  if (s->status == GTAVI_CSW_S_REFUSED) {
    out->status = GTAVI_STATUS_FAILED;
    out->text = s->refused == GTAVI_CSW_REF_BUSY    ? "A look change is running; nothing read"
                : s->refused == GTAVI_CSW_REF_ALLOC ? "No free appearance collection; nothing read"
                                                    : "Not ready: no player to read; nothing read";
  } else if (s->status == GTAVI_CSW_S_TAKEN) {
    if (s->flags & GTAVI_CSW_F_OTHER) {
      out->status = GTAVI_STATUS_PARTIAL;
      out->text = "Taken, but you are a different character from A";
    } else if (s->flags & (GTAVI_CSW_F_PARTIAL | GTAVI_CSW_F_SCAN | GTAVI_CSW_F_DIRTY)) {
      out->status = GTAVI_STATUS_PARTIAL;
      out->text = "Taken; some reads are incomplete";
    } else {
      out->status = GTAVI_STATUS_DONE;
      out->text = k_done[m->csw_last];
    }
  }
}

const gtavi_csw_snap* gtavi_cs_witness_get(const void* user, int32_t label) {
  const gtavi_worker_mem* m = (const gtavi_worker_mem*)user;
  return (m && label >= 0 && label < (int32_t)GTAVI_CSW_LABELS &&
          m->csw[label].status == GTAVI_CSW_S_TAKEN)
             ? &m->csw[label]
             : 0;
}

const gtavi_csw_table* gtavi_cs_witness_table(const void* user, int32_t label) {
  return (GTAVI_WITH_DIAG_WITNESS && gtavi_cs_witness_get(user, label)) ? &gtavi_csw_tab[label] : 0;
}

// Entries of a (na entries of `width` words) without a match in b, plus b's without one in a:
// multisets, every word compared. At most 128 entries a side (the kept tables are no larger).
static uint32_t gtavi_csw_multiset_diff(const uint32_t* a, uint32_t na, const uint32_t* b,
                                        uint32_t nb, uint32_t width) {
  uint64_t used[2] = {0, 0};
  uint32_t unmatched = 0;
  for (uint32_t i = 0; i < na; ++i) {
    uint32_t j = 0;
    for (; j < nb; ++j) {
      if (used[j >> 6] & (1ull << (j & 63u))) {
        continue;
      }
      uint32_t k = 0;
      while (k < width && a[i * width + k] == b[j * width + k]) {
        ++k;
      }
      if (k == width) {
        break;
      }
    }
    if (j < nb) {
      used[j >> 6] |= 1ull << (j & 63u);
    } else {
      ++unmatched;
    }
  }
  for (uint32_t j = 0; j < nb; ++j) {
    unmatched += (used[j >> 6] & (1ull << (j & 63u))) ? 0u : 1u;
  }
  return unmatched;
}

// Records of stream k (by key, values in order) in one label without an equal one in the other.
static uint32_t gtavi_csw_aux_diff(const gtavi_csw_table* ta, uint32_t na,
                                   const gtavi_csw_table* tb, uint32_t nb, uint32_t k) {
  uint64_t used = 0;  // GTAVI_CSW_RECS <= 64
  uint32_t unmatched = 0;
  for (uint32_t i = 0; i < na; ++i) {
    const gtavi_csw_rec* ra = &ta->rec[k][i];
    uint32_t j = 0;
    for (; j < nb; ++j) {
      const gtavi_csw_rec* rb = &tb->rec[k][j];
      if ((used & (1ull << j)) || rb->key != ra->key || rb->len != ra->len ||
          rb->kept != ra->kept) {
        continue;
      }
      uint32_t v = 0;
      while (v < ra->kept && ta->vals[k][ra->first + v] == tb->vals[k][rb->first + v]) {
        ++v;
      }
      if (v == ra->kept) {
        break;
      }
    }
    if (j < nb) {
      used |= 1ull << j;
    } else {
      ++unmatched;
    }
  }
  for (uint32_t j = 0; j < nb; ++j) {
    unmatched += (used & (1ull << j)) ? 0u : 1u;
  }
  return unmatched;
}

int gtavi_cs_witness_diff(const void* user, int32_t a, int32_t b, gtavi_csw_diff* out) {
  const gtavi_csw_snap* sa = gtavi_cs_witness_get(user, a);
  const gtavi_csw_snap* sb = gtavi_cs_witness_get(user, b);
  const gtavi_csw_table* ta = gtavi_cs_witness_table(user, a);
  const gtavi_csw_table* tb = gtavi_cs_witness_table(user, b);
  gtavi_zero_u32((volatile uint32_t*)out, (unsigned)(sizeof(*out) / 4u));
  if (!sa || !sb || !ta || !tb) {
    return 0;
  }
  uint32_t clean = 0;  // bit per channel: both reads OK and neither collection dirty
  out->other_identity = sa->ped[0] != sb->ped[0] || sa->ped[1] != sb->ped[1] ||
                        sa->cped != sb->cped || sa->model != sb->model;
  for (uint32_t i = 0; i < GTAVI_CSW_MODES; ++i) {
    const int ok = sa->mode_result[i] == GTAVI_CS_R_OK && sb->mode_result[i] == GTAVI_CS_R_OK;
    const int pre_dirty = sa->pre_rows[i] || sb->pre_rows[i] || gtavi_csw_pre_aux_dirty(sa, i) ||
                          gtavi_csw_pre_aux_dirty(sb, i);
    if (!ok || pre_dirty || sa->mode_kept[i] < sa->mode_total[i] ||
        sb->mode_kept[i] < sb->mode_total[i]) {
      out->unknown |= 1u << i;
    }
    clean |= (ok && !pre_dirty) ? 1u << i : 0u;
    if (ok) {
      out->digest_differs |= (sa->digest[i] != sb->digest[i]) ? 1u << i : 0u;
      out->changed[i] = gtavi_csw_multiset_diff(&ta->rows[i][0].item, sa->mode_kept[i],
                                                &tb->rows[i][0].item, sb->mode_kept[i], 2u);
    }
  }
  const int fok = sa->fit_result == GTAVI_CSW_FR_OK && sb->fit_result == GTAVI_CSW_FR_OK;
  if (!fok || sa->fit_kept < sa->fit_total || sb->fit_kept < sb->fit_total) {
    out->unknown |= 1u << GTAVI_CSW_CH_FITTED;
  }
  clean |= fok ? 1u << GTAVI_CSW_CH_FITTED : 0u;
  if (fok) {
    out->digest_differs |= (sa->fit_digest != sb->fit_digest) ? 1u << GTAVI_CSW_CH_FITTED : 0u;
    out->changed[GTAVI_CSW_CH_FITTED] = gtavi_csw_multiset_diff(
        &ta->fitted[0][0], sa->fit_kept, &tb->fitted[0][0], sb->fit_kept, 4u);
  }
  for (uint32_t k = 0; k < 2u; ++k) {
    const uint32_t ch = GTAVI_CSW_CH_AUX0 + k;
    const int ok = sa->aux_result[k] == GTAVI_CSW_AR_OK && sb->aux_result[k] == GTAVI_CSW_AR_OK;
    const int pre_dirty = gtavi_csw_pre_aux_dirty(sa, 2) || gtavi_csw_pre_aux_dirty(sb, 2);
    if (!ok || pre_dirty || sa->rec_kept[k] < sa->aux_n[2][k] ||
        sb->rec_kept[k] < sb->aux_n[2][k] || sa->vals_kept[k] < sa->vals_total[k] ||
        sb->vals_kept[k] < sb->vals_total[k]) {
      out->unknown |= 1u << ch;
    }
    clean |= (ok && !pre_dirty) ? 1u << ch : 0u;
    if (ok) {
      out->digest_differs |= (sa->aux_digest[2][k] != sb->aux_digest[2][k]) ? 1u << ch : 0u;
      out->changed[ch] = gtavi_csw_aux_diff(ta, sa->rec_kept[k], tb, sb->rec_kept[k], k);
    }
  }
  for (uint32_t ch = 0; ch < GTAVI_CSW_CHANNELS; ++ch) {
    const uint32_t bit = 1u << ch;
    const int complete = !(out->unknown & bit);
    out->verdict[ch] =
        ((clean & bit) && (out->digest_differs & bit)) || (complete && out->changed[ch])
            ? GTAVI_CSW_V_CHANGED
        : complete ? GTAVI_CSW_V_SAME
                   : GTAVI_CSW_V_UNKNOWN;
  }
  return 1;
}
