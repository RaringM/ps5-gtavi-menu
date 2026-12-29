// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) RaringM
// Worker unit, Vehicle > Mod Shop, parts: what the pages, the batch and a save ask of the parts
// list. Whether it can be used and why not, its slots and parts, their digests and tokens, the
// capture of what is fitted, and the request to change one part. Contracts in mod_shop.h
// (gtavi_vparts_*).

#include "menu/core/worker_internal.h"

#include "menu/features/mod_shop/mod_shop.h"
#include "menu/features/mod_shop/mod_shop_parts_unlisted.h"

GTAVI_SHARED GTAVI_OUTLINE int gtavi_vp_bound(const gtavi_worker_mem* m) {
  return m->vp_enabled && m->vp_item_reg_addr && m->vp_comp_reg_addr && m->vp_preset_reg_addr &&
         m->vp_res_base_addr;
}

const char* gtavi_vparts_unavailable(void* user) {
  const gtavi_worker_mem* m = (const gtavi_worker_mem*)user;
  if (!m || !gtavi_vp_bound(m)) {
    return "Not in this build";
  }
  const char* why = gtavi_need_custom(m, 0);
  if (why) {
    return why;
  }
  if (m->vp_state == GTAVI_VP_FAILED && gtavi_same_veh(m->vp_veh, m->cur_veh)) {
    return gtavi_vp_fail_text(m->vp_fail);
  }
  return 0;
}

const char* gtavi_vparts_change_unavailable(void* user) {
  const char* why = gtavi_vparts_unavailable(user);
  return why                            ? why
         : gtavi_user_change_busy(user) ? "Another change to this car is still running"
                                        : 0;
}

uint32_t gtavi_vparts_gen(void* user) {
  const gtavi_worker_mem* m = (const gtavi_worker_mem*)user;
  return m ? m->vp_gen : 0;
}

uint32_t gtavi_vparts_bind_gen(void* user) {
  const gtavi_worker_mem* m = (const gtavi_worker_mem*)user;
  return m ? m->vp_bind_gen : 0;
}

int gtavi_vparts_coverage_get(void* user, gtavi_vparts_coverage* out) {
  const gtavi_worker_mem* m = (const gtavi_worker_mem*)user;
  if (!m || !out || m->vp_state != GTAVI_VP_READY || !gtavi_same_veh(m->vp_veh, m->cur_veh)) {
    return 0;
  }
  out->slots = m->vp_nslots;
  out->slots_refused = m->vp_drop_slots;
  out->tokens_refused = m->vp_drop_cat_tokens + m->vp_drop_parts;
  out->unresolved = m->vp_walk_incomplete;
  out->left_out = m->vp_left_out;
  return 1;
}

// The cache answers only for the vehicle driven now, once complete; else the walk is requested.
GTAVI_SHARED int gtavi_vp_ready_for_ui(gtavi_worker_mem* m) {
  if (gtavi_vparts_unavailable(m)) {
    return GTAVI_VPARTS_UNAVAILABLE;
  }
  if (m->core.state.open && !m->release_all) {
    gtavi_pn_mark(m);  // the part pages are showing: their names are wanted
  }
  if (m->vp_state != GTAVI_VP_READY || !gtavi_same_veh(m->vp_veh, m->cur_veh)) {
    m->vp_want = 1;
    return GTAVI_VPARTS_NOT_READY;
  }
  return 0;
}

// The fitted index a page may claim: none while a read of the slot is owed or not yet asked for,
// or a change of ours to it has not read back.
#pragma weak gtavi_parts_page_unasked
static int32_t gtavi_vp_fit(const gtavi_worker_mem* m, uint32_t slot) {
  const uint32_t cat = m->vp_cat[m->vp_slot_cat[slot]];
  const int owed = m->vp_reread_cat == cat && m->vp_reread_gen == m->vp_gen;
  const int changing =
      m->vp_op_verify && m->vp_op_cat == cat && gtavi_same_veh(m->vp_op_veh, m->vp_veh);
  const int unasked = gtavi_parts_page_unasked && gtavi_parts_page_unasked((void*)m);
  return owed || changing || unasked ? GTAVI_VP_FIT_UNKNOWN : m->vp_slot_inst[slot];
}

static void gtavi_vp_read_slot(const gtavi_worker_mem* m, uint32_t slot, gtavi_vparts_slot* out) {
  const uint32_t ci = m->vp_slot_cat[slot];
  const uint32_t cat = m->vp_cat[ci];
  out->cat_hash = cat;
  out->label_hash = gtavi_vp_slot_label_key(cat);
  out->fallback = gtavi_vp_label(cat);
  out->group = gtavi_vp_group(cat);
  out->part_count = m->vp_cat_count[ci];
  out->shop_mask = m->vp_cat_shop[ci];
  out->installed = gtavi_vp_fit(m, slot);
  out->stock = m->vp_slot_stock[slot];
}

// 0 when the parts list can be read and has this slot, otherwise the GTAVI_VPARTS_* reason.
static int gtavi_vp_slot_ready(gtavi_worker_mem* m, int slot) {
  const int rc = gtavi_vp_ready_for_ui(m);
  if (rc) {
    return rc;
  }
  return slot < 0 || slot >= (int)m->vp_nslots ? GTAVI_VPARTS_BAD_SLOT : 0;
}

int gtavi_vparts_slot_at(void* user, int slot, gtavi_vparts_slot* out) {
  gtavi_worker_mem* m = (gtavi_worker_mem*)user;
  if (!m || !out) {
    return GTAVI_VPARTS_UNAVAILABLE;
  }
  const int rc = gtavi_vp_slot_ready(m, slot);
  if (rc) {
    return rc;
  }
  gtavi_vp_read_slot(m, (uint32_t)slot, out);
  return 1;
}

void gtavi_vparts_reread(void* user, int slot) {
  gtavi_worker_mem* m = (gtavi_worker_mem*)user;
  if (m && m->vp_state == GTAVI_VP_READY && slot >= 0 && slot < (int)m->vp_nslots) {
    m->vp_reread_cat = m->vp_cat[m->vp_slot_cat[slot]];
    m->vp_reread_gen = m->vp_gen;
  }
}

gtavi_vparts_slot gtavi_car_slots[GTAVI_VPARTS_MAX_SLOTS];
GTAVI_SHARED uint32_t gtavi_vp_part_label[GTAVI_VPARTS_MAX_PARTS];

int gtavi_vparts_slots(void* user, gtavi_vparts_slot* out, int max) {
  gtavi_worker_mem* m = (gtavi_worker_mem*)user;
  if (!m) {
    return GTAVI_VPARTS_UNAVAILABLE;
  }
  const int rc = gtavi_vp_ready_for_ui(m);
  if (rc) {
    return rc;
  }
  int n = 0;
  for (; (uint32_t)n < m->vp_nslots && out && n < max; ++n) {
    gtavi_vp_read_slot(m, (uint32_t)n, &out[n]);
  }
  return n;
}

int gtavi_vparts_parts(void* user, int slot, gtavi_vparts_part* out, int max) {
  gtavi_worker_mem* m = (gtavi_worker_mem*)user;
  if (!m) {
    return GTAVI_VPARTS_UNAVAILABLE;
  }
  const int rc = gtavi_vp_slot_ready(m, slot);
  if (rc) {
    return rc;
  }
  const uint32_t ci = m->vp_slot_cat[slot];
  int n = 0;
  for (uint32_t i = 0; i < m->vp_n && out && n < max; ++i) {
    if (m->vp_tcat[i] != ci) {
      continue;
    }
    out[n].label_hash = gtavi_vp_part_label[i];
    out[n].installed = n == gtavi_vp_fit(m, (uint32_t)slot);
    out[n].stock = n == m->vp_slot_stock[slot];
    out[n].unlisted = (m->vp_unlisted[i / 32u] >> (i % 32u)) & 1u;
    out[n].shop_mask = m->vp_shop[i];
    ++n;
  }
  return n;
}

// One part of a slot by index: the same fields as gtavi_vparts_parts. Sequential reads (i, i + 1,
// ...) of one slot continue from a cursor, so filling a category part by part costs one pass of the
// cache in total; any other access restarts from the slot's first part.
static const gtavi_worker_mem* s_vp_cur_m;
static uint32_t s_vp_cur_gen;
static int s_vp_cur_slot = -1;
static int s_vp_cur_i = -1;    // part index the cursor stands on
static uint32_t s_vp_cur_pos;  // its vp_tok index

int gtavi_vparts_part_at(void* user, int slot, int i, gtavi_vparts_part* out) {
  gtavi_worker_mem* m = (gtavi_worker_mem*)user;
  if (!m) {
    return GTAVI_VPARTS_UNAVAILABLE;
  }
  const int rc = gtavi_vp_slot_ready(m, slot);
  if (rc) {
    return rc;
  }
  const uint32_t ci = m->vp_slot_cat[slot];
  if (i < 0 || i >= (int)m->vp_cat_count[ci]) {
    return 0;
  }
  const uint32_t gen = gtavi_vparts_gen(m);
  uint32_t pos = 0;
  int k = 0;
  if (s_vp_cur_m == m && s_vp_cur_gen == gen && s_vp_cur_slot == slot && s_vp_cur_i >= 0 &&
      s_vp_cur_i <= i) {
    pos = s_vp_cur_pos;
    k = s_vp_cur_i;
  }
  for (; pos < m->vp_n; ++pos) {
    if (m->vp_tcat[pos] != ci) {
      continue;
    }
    if (k == i) {
      break;
    }
    ++k;
  }
  if (pos >= m->vp_n) {
    s_vp_cur_slot = -1;
    return 0;
  }
  s_vp_cur_m = m;
  s_vp_cur_gen = gen;
  s_vp_cur_slot = slot;
  s_vp_cur_i = i;
  s_vp_cur_pos = pos;
  out->label_hash = gtavi_vp_part_label[pos];
  out->installed = i == gtavi_vp_fit(m, (uint32_t)slot);
  out->stock = i == m->vp_slot_stock[slot];
  out->unlisted = (m->vp_unlisted[pos / 32u] >> (pos % 32u)) & 1u;
  out->shop_mask = m->vp_shop[pos];
  return 1;
}

GTAVI_SHARED int gtavi_vp_post(gtavi_worker_mem* m, int32_t req, int slot, int index) {
  if (!m || !gtavi_vp_bound(m) || m->release_all || gtavi_paint_busy(m) ||
      m->vp_state != GTAVI_VP_READY || !gtavi_same_veh(m->vp_veh, m->cur_veh) || slot < 0 ||
      slot >= (int)m->vp_nslots || index < 0 ||
      (req == GTAVI_VP_REQ_INSTALL && index >= (int)m->vp_cat_count[m->vp_slot_cat[slot]])) {
    return 0;
  }
  m->vp_req_slot = slot;
  m->vp_req_index = (uint32_t)index;
  m->vp_req = req;
  return 1;
}

// The token of a slot's part, 0 for a bad slot or index (or a list that is not ready).
uint32_t gtavi_vparts_token(void* user, int slot, int index) {
  const gtavi_worker_mem* m = (const gtavi_worker_mem*)user;
  if (!m || m->vp_state != GTAVI_VP_READY || slot < 0 || slot >= (int)m->vp_nslots || index < 0) {
    return 0;
  }
  const int32_t k = gtavi_vp_nth(m, m->vp_slot_cat[slot], (uint32_t)index);
  return k < 0 ? 0 : m->vp_tok[k];
}

// Category to slot for the digest pass. Refuse an unfinished list.
#define GTAVI_VP_NOT_A_SLOT UINT16_MAX
_Static_assert(GTAVI_VPARTS_MAX_SLOTS <= GTAVI_VP_NOT_A_SLOT, "no slot index is the marker");
static int gtavi_vp_slot_map(gtavi_worker_mem* m, uint16_t slot_of[GTAVI_VPARTS_MAX_CATS],
                             int* rc) {
  if (gtavi_vparts_unavailable(m)) {
    *rc = GTAVI_VPARTS_UNAVAILABLE;
    return 0;
  }
  if (m->vp_state != GTAVI_VP_READY) {
    *rc = GTAVI_VPARTS_NOT_READY;
    return 0;
  }
  for (uint32_t c = 0; c < GTAVI_VPARTS_MAX_CATS; ++c) {
    slot_of[c] = GTAVI_VP_NOT_A_SLOT;
  }
  for (uint32_t sl = 0; sl < m->vp_nslots && sl < GTAVI_VPARTS_MAX_SLOTS; ++sl) {
    if (m->vp_slot_cat[sl] < GTAVI_VPARTS_MAX_CATS) {
      slot_of[m->vp_slot_cat[sl]] = (uint16_t)sl;
    }
  }
  m->vp_digest_calls++;
  m->vp_digest_visits += m->vp_n;
  return 1;
}

int gtavi_vparts_digests(void* user, uint64_t* out, int max) {
  gtavi_worker_mem* m = (gtavi_worker_mem*)user;
  uint16_t slot_of[GTAVI_VPARTS_MAX_CATS];
  int rc = GTAVI_VPARTS_UNAVAILABLE;
  if (!m || !out || !gtavi_vp_slot_map(m, slot_of, &rc)) {
    return rc;
  }
  const int n = (int)m->vp_nslots < max ? (int)m->vp_nslots : max;
  for (int sl = 0; sl < n; ++sl) {
    out[sl] = 0xcbf29ce484222325ull;
  }
  for (uint32_t i = 0; i < m->vp_n && i < GTAVI_VPARTS_MAX_PARTS; ++i) {
    const uint32_t sl =
        m->vp_tcat[i] < GTAVI_VPARTS_MAX_CATS ? slot_of[m->vp_tcat[i]] : GTAVI_VP_NOT_A_SLOT;
    if (sl >= (uint32_t)n) {
      continue;
    }
    const uint32_t t = m->vp_tok[i];
    uint64_t h = out[sl];
    for (int b = 0; b < 4; ++b) {
      h = (h ^ ((t >> (8 * b)) & 0xffu)) * 0x100000001b3ull;
    }
    out[sl] = h;
  }
  return n;
}

GTAVI_SHARED gtavi_vparts_choice gtavi_vp_choice(uint32_t cat, int32_t read) {
  gtavi_vparts_choice c;
  c.cat_hash = cat;
  c.token = read == -1 ? 0u : (uint32_t)read;
  c.kind = read == -1 ? GTAVI_VPARTS_UNKNOWN : read == 0 ? GTAVI_VPARTS_EMPTY : GTAVI_VPARTS_FIT;
  return c;
}

int gtavi_vparts_capture(void* user, gtavi_vparts_choice* out, int max) {
  gtavi_worker_mem* m = (gtavi_worker_mem*)user;
  if (!m) {
    return GTAVI_VPARTS_UNAVAILABLE;
  }
  const int rc = gtavi_vp_ready_for_ui(m);
  if (rc) {
    return rc;
  }
  // Any change in flight (a part, paint, Remove Tracker or a batch): never capture mid-change,
  // since a saved build also reads the paint right after.
  const int busy = gtavi_paint_busy(m) || m->vpb_active;
  if (busy) {
    // What the pass has read is the car before this change, and one change can fit several parts:
    // it starts over after it, so a build never mixes the two.
    m->vp_rf_active = 0;
    m->vp_rf_tick = 0;
  }
  if (busy || m->vp_rf_active || !m->vp_rf_tick || m->vp_rf_gen != m->vp_gen ||
      !gtavi_recent(m, m->vp_rf_tick)) {
    if (!busy && !m->vp_rf_active) {
      m->vp_rf_active = 1;  // the worker reads every slot again (menu open)
      m->vp_rf_next = 0;
      m->vp_check_frames = GTAVI_VPARTS_CHECK_PERIOD - 1u;  // the pass's first tick checks the kit
    }
    return GTAVI_VPARTS_NOT_READY;
  }
  int n = 0;
  for (uint32_t s = 0; s < m->vp_nslots && out && n < max; ++s, ++n) {
    const uint32_t ci = m->vp_slot_cat[s];
    out[n] = gtavi_vp_choice(m->vp_cat[ci], m->vp_cat_read[ci]);
  }
  return out ? gtavi_vp_capture_unlisted(m, out, n, max) : n;
}

int gtavi_vparts_installed_tokens(void* user, uint32_t* out, int max) {
  gtavi_worker_mem* m = (gtavi_worker_mem*)user;
  if (!out || gtavi_vparts_unavailable(m)) {
    return GTAVI_VPARTS_UNAVAILABLE;
  }
  if (m->vp_state != GTAVI_VP_READY || !m->cur_veh_known ||
      !gtavi_same_veh(m->cur_veh, m->vp_veh) || m->vp_rf_active || m->vpb_active ||
      gtavi_paint_busy(m) || m->release_all || gtavi_player_ped_ptr(m) != m->vp_ped ||
      !gtavi_vp_same_entity(m)) {
    return GTAVI_VPARTS_NOT_READY;
  }
  const int n = (int)m->vp_nslots < max ? (int)m->vp_nslots : max;
  for (int sl = 0; sl < n; ++sl) {
    // Keep the raw readback: a new unlisted token may have no browser index.
    out[sl] = (uint32_t)m->vp_cat_read[m->vp_slot_cat[sl]];
  }
  return n;
}

int gtavi_vparts_choice_number(void* user, int slot, uint32_t token) {
  const gtavi_worker_mem* m = user;
  if (!m || m->vp_state != GTAVI_VP_READY || slot < 0 || slot >= (int)m->vp_nslots) {
    return 0;
  }
  return gtavi_vp_index_of(m, m->vp_slot_cat[slot], token, 1) + 1;
}
