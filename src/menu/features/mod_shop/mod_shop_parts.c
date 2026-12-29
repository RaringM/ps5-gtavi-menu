// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) RaringM
// Worker unit, Vehicle > Mod Shop, parts (PPSA38500 01.002.001): the parts worker's tick. It walks
// the car's parts into the list (mod_shop_parts_list.c), installs, removes and restores one with
// its readback, and reads the paint around a livery change. Contracts in mod_shop.h (GTAVI_VP_*);
// the state is in gtavi_worker_mem. Paint's guards and reads are mod_shop_paint.c's, the names'
// text block is mod_shop_names.c's.

#include "menu/core/worker_internal.h"

#include "generated/catalog_part_names.h"  // the livery categories
#include "menu/features/mod_shop/mod_shop.h"
#include "menu/features/mod_shop/mod_shop_parts_unlisted.h"

// --- Vehicle parts browser ---
// The walk only reads: guarded loads from the game's customization registries, at most
// GTAVI_VPARTS_READS_PER_TICK a tick plus one step, only while the menu is open and the browser
// asked, for the vehicle the player drives. Between ticks it keeps tokens, never pointers into the
// game, and reads the registry headers again each tick; a change there starts it over. Installs and
// restores share paint's one change at a time and are read back. release_all cancels a waiting
// request but never takes a fitted part off: that was the player's choice.

static void gtavi_vp_lv_stop(gtavi_worker_mem* m);

enum { LV_LOST, LV_CHECK };
static const char* const k_vp_lv_warning[] = {
    "Paint unconfirmed after livery restore",
    "Paint unconfirmed. Check the original car",
};

// Only the live retry follows the paint claim. The history and an unresolved result on a
// different car outlive the parts list, even if a later operation takes over the row.
static void gtavi_vp_lv_notice(gtavi_worker_mem* m) {
  if (!m->livery_fix_enabled) return;
  if (m->vp_lv_notice.phase == GTAVI_LV_NOTICE_RETRY && !m->vp_lv_owed) {
    gtavi_toast_dismiss(&m->core.toasts, k_vp_lv_warning[LV_CHECK]);
    m->vp_lv_notice.phase = GTAVI_LV_NOTICE_NONE;
  }
  if (m->vp_lv_notice.phase != GTAVI_LV_NOTICE_PART &&
      m->vp_lv_notice.phase != GTAVI_LV_NOTICE_LOST) return;
  if (m->vp_lv_chain == GTAVI_VP_LV_CHAIN_WAIT || m->vp_lv_chain == GTAVI_VP_LV_CHAIN_RUNNING) return;
  const int retry = m->vp_lv_notice.phase == GTAVI_LV_NOTICE_PART && m->vp_lv_owed;
  m->vp_lv_notice.phase = GTAVI_LV_NOTICE_NONE;
  gtavi_toast_dismiss(&m->core.toasts, k_vp_lv_warning[LV_CHECK]);
  gtavi_toast_dismiss(&m->core.toasts, k_vp_lv_warning[LV_LOST]);
  if (m->vp_lv_chain == GTAVI_VP_LV_CHAIN_FAILED && !m->release_all &&
      !gtavi_all_off_selects(m, GTAVI_RELEASE_STOP) &&
      (m->vp_result == GTAVI_VP_R_DONE || m->vp_result == GTAVI_VP_R_NOTHING)) {
    if (retry) m->vp_lv_notice.phase = GTAVI_LV_NOTICE_RETRY;
    gtavi_worker_toast(m, GTAVI_TOAST_WARN, k_vp_lv_warning[retry ? LV_CHECK : LV_LOST]);
  }
}

GTAVI_SHARED void gtavi_vp_drop(gtavi_worker_mem* m) {
  gtavi_vp_lv_stop(m);
  if (m->livery_fix_enabled) {
    gtavi_toast_dismiss(&m->core.toasts, k_vp_lv_warning[LV_CHECK]);
    if (m->vp_lv_notice.phase == GTAVI_LV_NOTICE_RETRY) m->vp_lv_notice.phase = GTAVI_LV_NOTICE_NONE;
    if (m->vp_lv_notice.phase == GTAVI_LV_NOTICE_PART) m->vp_lv_notice.phase = GTAVI_LV_NOTICE_LOST;
  }
  m->vp_lv_chain_slot = -1;  // slot indices belong to the list
  m->vp_state = GTAVI_VP_IDLE;
  m->vp_n = 0;
  m->vp_ncat = 0;
  m->vp_nslots = 0;
  m->vp_veh[0] = 0;
  m->vp_veh[1] = 0;
  m->vp_ent = 0;
  m->vp_stock_rec = -1;
  m->vp_restarts = 0;
  m->vp_gen++;
}

static void gtavi_vp_fail(gtavi_worker_mem* m, int32_t why) {
  m->vp_state = GTAVI_VP_FAILED;
  m->vp_fail = why;
  m->vp_want = 0;
  m->vp_n = 0;
  m->vp_ncat = 0;
  m->vp_nslots = 0;
  m->vp_gen++;
}

// Start a walk on the vehicle the player drives: the paint guards (driver, not another script's,
// alive, data object present in this frame), the model id, the recipe hash and the registry
// snapshot.
static void gtavi_vp_bind(gtavi_worker_mem* m) {
  m->vp_walks++;
  m->vp_walk_ticks = 0;
  m->vp_reads = 0;
  m->vp_bad_ptr = 0;
  m->vp_walk_incomplete = 0;
  m->vp_comp_seen = 0;
  m->vp_comp_match = 0;
  m->vp_vtable_miss = 0;
  m->vp_hashes = 0;
  m->vp_item_miss = 0;
  m->vp_left_out = 0;
  m->vp_left_tok = 0;
  m->vp_lost_tok = 0;
  m->vp_excluded = 0;
  m->vp_dropped = 0;
  m->vp_drop_cat_tokens = 0;
  m->vp_drop_parts = 0;
  m->vp_drop_slots = 0;
  m->vp_key_ok = 0;
  m->vp_recipe_found = 0;
  m->vp_recipe_parts = 0;
  m->vp_recipe_checked = 0;
  m->vp_recipe_ok = 0;
  m->vp_n = 0;
  m->vp_ncat = 0;
  m->vp_nslots = 0;
  m->vp_list_n = 0;
  m->vp_list_i = 0;
  m->vp_list_from_recipe = 0;
  m->vp_cursor = 0;
  m->vp_rb_next = 0;
  m->vp_veh[0] = m->cur_veh[0];  // a refusal belongs to the vehicle it was made for
  m->vp_veh[1] = m->cur_veh[1];
  m->vp_rf_active = 0;
  m->vp_rf_tick = 0;
  if (!gtavi_same_veh(m->cur_veh, m->vp_bind_last)) {
    m->vp_bind_gen++;  // another vehicle, even if the bind below refuses it
    m->vp_bind_last[0] = m->cur_veh[0];
    m->vp_bind_last[1] = m->cur_veh[1];
    m->vp_bind_last_id = 0;
    m->vp_bind_last_model = 0;
    m->vp_bind_last_ped = 0;
  }
  uint64_t veh[2];
  uint64_t ent = 0;
  const int32_t why = gtavi_custom_target(m, veh, &ent);
  if (why != GTAVI_PAINT_R_NONE) {
    gtavi_vp_fail(m, why);
    return;
  }
  uint64_t info = 0;
  uint64_t model = 0;
  if (!gtavi_vp_rd64(m, ent + GTAVI_ENTITY_INFO_OFFSET, &info) ||
      !gtavi_vp_rd64(m, info + GTAVI_MODEL_INFO_MODEL_OFFSET, &model) || !model) {
    gtavi_vp_fail(m, GTAVI_PAINT_R_NO_DATA);
    return;
  }
  const uint32_t id = *(const uint32_t*)(uintptr_t)(ent + GTAVI_ENTITY_ID_OFFSET);
  const uint64_t data = gtavi_game_lookup(m->veh_data_lookup_fn, id);
  uint32_t recipe = 0;
  if (!data || !gtavi_vp_rd32(m, data + GTAVI_VEH_DATA_RECIPE_OFF, &recipe)) {
    m->vp_walk_incomplete = 1;
    recipe = 0;  // no recipe list: the component lists alone
  }
  if (!gtavi_vp_snapshot(m, 1)) {
    gtavi_vp_fail(m, GTAVI_VP_F_REGISTRY);
    return;
  }
  if (!m->vp_item_sorted) {
    gtavi_vp_fail(m, GTAVI_VP_F_UNSORTED);  // a per-token scan would not fit the budget
    return;
  }
  m->vp_veh[0] = veh[0];
  m->vp_veh[1] = veh[1];
  m->vp_ent = ent;
  m->vp_ped = gtavi_player_ped_ptr(m);
  m->vp_model = model;
  m->vp_id = id;
  if (!gtavi_same_veh(veh, m->vp_bind_last) ||
      (m->vp_bind_last_id && (id != m->vp_bind_last_id || model != m->vp_bind_last_model ||
                              m->vp_ped != m->vp_bind_last_ped))) {
    m->vp_bind_gen++;  // another vehicle or character (a re-walk of the same car keeps it)
  }
  m->vp_bind_last[0] = veh[0];
  m->vp_bind_last[1] = veh[1];
  m->vp_bind_last_id = id;
  m->vp_bind_last_model = model;
  m->vp_bind_last_ped = m->vp_ped;
  m->vp_recipe = recipe;
  m->vp_fail = 0;
  gtavi_vp_stock_bind(m);
  m->vp_state = recipe && m->vp_preset_n ? GTAVI_VP_RECIPE : GTAVI_VP_KITS;
}

// One tick of the registry scans: until the read budget is spent or the scans end.
static void gtavi_vp_scan(gtavi_worker_mem* m) {
  if (!gtavi_vp_snapshot(m, 0)) {
    if (++m->vp_restarts > GTAVI_VPARTS_RESTARTS_MAX) {
      gtavi_vp_fail(m, GTAVI_VP_F_UNSTABLE);
    } else {
      m->vp_state = GTAVI_VP_IDLE;  // the walk starts again (the request stays)
    }
    return;
  }
  while (m->vp_reads_tick < GTAVI_VPARTS_READS_PER_TICK) {
    if (m->vp_state == GTAVI_VP_RESOLVE) {
      if (m->vp_list_i >= m->vp_list_n) {
        m->vp_state = m->vp_ret_state;
        continue;
      }
      uint32_t t = 0;
      if (!gtavi_vp_rd32(m, m->vp_list + 4ull * m->vp_list_i, &t)) {
        m->vp_walk_incomplete = 1;
        m->vp_list_i = m->vp_list_n;
        continue;
      }
      m->vp_list_i++;
      gtavi_vp_add(m, t);
    } else if (m->vp_state == GTAVI_VP_RECIPE) {
      if (m->vp_cursor >= m->vp_preset_n) {
        m->vp_state = GTAVI_VP_KITS;  // no recipe entry: the component lists alone
        m->vp_cursor = 0;
        continue;
      }
      const int r = gtavi_vp_scan_recipe(m, m->vp_cursor++);
      if (r >= 0) {
        m->vp_cursor = 0;
        m->vp_ret_state = GTAVI_VP_KITS;
        m->vp_list_from_recipe = 1;
        m->vp_state = r ? GTAVI_VP_RESOLVE : GTAVI_VP_KITS;
      }
    } else if (m->vp_state == GTAVI_VP_KITS) {
      if (m->vp_cursor >= m->vp_comp_n) {
        m->vp_state = GTAVI_VP_READBACK;
        m->vp_rb_next = 0;
        return;
      }
      m->vp_list_from_recipe = 0;
      if (gtavi_vp_scan_comp(m, m->vp_cursor++)) {
        m->vp_ret_state = GTAVI_VP_KITS;
        m->vp_state = GTAVI_VP_RESOLVE;
      }
    } else {
      return;
    }
  }
}

GTAVI_SHARED GTAVI_OUTLINE int32_t gtavi_vp_readback(gtavi_worker_mem* m, const uint64_t veh[2],
                                                     uint32_t cat) {
  m->vp_last_read = gtavi_item_read(m, veh, cat, &m->vp_readbacks);
  return m->vp_last_read;
}

// Whether this tick, after `calls` readback calls since `started`, has room for another category.
GTAVI_SHARED GTAVI_OUTLINE int gtavi_vp_rb_room(gtavi_worker_mem* m, uint32_t calls,
                                                uint64_t started) {
  if (!calls) {
    return 1;  // at least one a tick, so a pass always progresses
  }
  if (calls >= GTAVI_VPARTS_READBACKS_PER_TICK) {
    return 0;
  }
  if (gtavi_tsc() - started > GTAVI_VPARTS_RB_BUDGET_CYCLES) {
    m->vp_rb_budget_stops++;
    return 0;
  }
  return 1;
}

// Each category's installed token (a read: the readback's lookup is null-checked), a few a tick,
// then the slots.
static void gtavi_vp_readbacks(gtavi_worker_mem* m) {
  if (!GTAVI_NAT(m, VEH_ITEM_GET_INSTALLED)) {
    gtavi_vp_fail(m, GTAVI_PAINT_R_UNBOUND);
    return;
  }
  gtavi_vparts_stock* r = gtavi_vp_rec(m);
  const uint64_t rb_t0 = gtavi_tsc();
  const uint32_t before = m->vp_readbacks;
  while (m->vp_rb_next < m->vp_ncat && gtavi_vp_rb_room(m, m->vp_readbacks - before, rb_t0)) {
    const uint32_t ci = m->vp_rb_next++;
    const int32_t v = gtavi_vp_readback(m, m->vp_veh, m->vp_cat[ci]);
    if (v == -1) {
      gtavi_vp_fail(m, GTAVI_VP_F_READ);
      return;
    }
    m->vp_cat_read[ci] = v;
    uint32_t stock = 0;
    gtavi_vp_ensure(m, ci, (uint32_t)v);
    if (gtavi_vp_stock_get(r, m->vp_cat[ci], &stock)) {
      gtavi_vp_ensure(m, ci, stock);  // as found on an earlier visit, maybe not listed now
    } else if (r) {
      gtavi_vp_coat_found(m, r, m->vp_cat[ci], (uint32_t)v);
    }
  }
  if (m->vp_rb_next >= m->vp_ncat) {
    gtavi_vp_finalize(m);
    m->vp_state = GTAVI_VP_READY;
    m->vp_want = 0;
    m->vp_check_frames = 0;
    m->vp_gen++;
  }
}

// With the cache ready: the same entity, model and recipe (a kit change drops the cache), and, in
// the diagnostic artifact only, the recipe-check native on the recipe tokens (positive control).
static void gtavi_vp_ready_tick(gtavi_worker_mem* m) {
  if (m->vp_diag_walk && GTAVI_NAT(m, VEH_RECIPE_HAS_ITEM) &&
      m->vp_recipe_checked < m->vp_recipe_parts &&
      m->vp_recipe_checked < GTAVI_VPARTS_RECIPE_CHECKS) {
    const uint32_t t = m->vp_tok[m->vp_recipe_checked++];
    m->vp_recipe_ok +=
        gtavi_ret_bool(GTAVI_ECALL1(m, VEH_RECIPE_HAS_ITEM, m->vp_veh, GTAVI_PLAIN, t)) ? 1u : 0u;
  }
  if (++m->vp_check_frames % GTAVI_VPARTS_CHECK_PERIOD != 0 || !m->entity_resolver) {
    return;
  }
  const uint8_t* ent = gtavi_entity_ptr(m, m->vp_veh);
  uint64_t info = 0;
  uint64_t model = 0;
  uint32_t recipe = 0;
  if (!ent || (uint64_t)(uintptr_t)ent != m->vp_ent ||
      ent[GTAVI_ENTITY_TYPE_OFFSET] != GTAVI_ENTITY_TYPE_VEHICLE ||
      *(const uint32_t*)(ent + GTAVI_ENTITY_ID_OFFSET) != m->vp_id ||
      !gtavi_vp_rd64(m, m->vp_ent + GTAVI_ENTITY_INFO_OFFSET, &info) ||
      !gtavi_vp_rd64(m, info + GTAVI_MODEL_INFO_MODEL_OFFSET, &model) || model != m->vp_model) {
    gtavi_vp_drop(m);
    return;
  }
  const uint64_t data = gtavi_game_lookup(m->veh_data_lookup_fn, m->vp_id);
  if (!data || !gtavi_vp_rd32(m, data + GTAVI_VEH_DATA_RECIPE_OFF, &recipe)) {
    recipe = 0;
  }
  if (!data || recipe != m->vp_recipe) {
    gtavi_vp_drop(m);  // another kit (or the data object went away): walk again when asked
  }
}

static const char* const k_vp_why[] = {
    0,
    0,
    "The game did not fit it",
    "Not in a vehicle",
    "Not the driver",
    "Mission vehicle",
    "This vehicle has no parts data",
    0,
    "Not the same vehicle",
    "Already as found",
    "Canceled",
    "Unknown part",
    "The vehicle could not be read",
    "Some parts were not recorded",
    "The list is out of date",
    "The game fitted a different part",
    "Not on this vehicle",
    "Not in this build",
    "Waiting for your character",
    "Not confirmed",
};

GTAVI_SHARED const char* gtavi_vp_why(int32_t r) {
  return r > 0 && r < (int32_t)(sizeof(k_vp_why) / sizeof(k_vp_why[0])) ? k_vp_why[r] : 0;
}

GTAVI_SHARED const char* gtavi_vp_fail_text(int32_t f) {
  if (f == GTAVI_VP_F_READ) {
    return "The vehicle could not be read";
  }
  if (f >= GTAVI_VP_F_REGISTRY) {
    return "The parts list could not be read";
  }
  const char* t = gtavi_vp_why(f);
  return t ? t : "Not available";
}

// The slot whose category is `cat` in the ready cache, or -1.
GTAVI_SHARED int32_t gtavi_vp_slot_of(const gtavi_worker_mem* m, uint32_t cat) {
  for (uint32_t s = 0; s < m->vp_nslots; ++s) {
    if (m->vp_cat[m->vp_slot_cat[s]] == cat) {
      return (int32_t)s;
    }
  }
  return -1;
}

// Category ci becomes a slot at the end of the list, so published slot indexes keep their meaning.
// -1 when its as-found part is not recorded (Restore As Found could not undo a change to it), or
// the slot table is full.
static int32_t gtavi_vp_append_slot(gtavi_worker_mem* m, uint32_t ci) {
  uint32_t stock = 0;
  if (!gtavi_vp_stock_get(gtavi_vp_rec(m), m->vp_cat[ci], &stock)) {
    return -1;
  }
  if (m->vp_nslots >= GTAVI_VPARTS_MAX_SLOTS) {
    m->vp_dropped++;
    m->vp_drop_slots++;
    return -1;
  }
  m->vp_reread_gen += m->vp_reread_gen == m->vp_gen;  // an owed read outlives a longer list
  const uint32_t s = m->vp_nslots++;
  m->vp_slot_cat[s] = (uint16_t)ci;
  gtavi_vp_slot_marks(m, s);
  m->vp_gen++;  // pages adopt the longer list slot by slot (parts_check)
  return (int32_t)s;
}

GTAVI_SHARED uint32_t gtavi_vp_find_cat(const gtavi_worker_mem* m, uint32_t cat) {
  uint32_t ci = 0;
  while (ci < m->vp_ncat && m->vp_cat[ci] != cat) {
    ++ci;
  }
  return ci;  // vp_ncat when the walk did not meet it
}

// The part fitted now in `cat`, a walked category with a single part or one only the as-found
// record knows (0 = none), or -1 when it is neither or cannot be read.
GTAVI_SHARED int32_t gtavi_vp_read_single(gtavi_worker_mem* m, uint32_t cat) {
  const uint32_t ci = gtavi_vp_find_cat(m, cat);
  uint32_t found = 0;
  const int known = ci < m->vp_ncat ? m->vp_cat_count[ci] == 1u
                                    : gtavi_vp_stock_get(gtavi_vp_rec(m), cat, &found);
  return known ? gtavi_vp_readback(m, m->vp_veh, cat) : -1;
}

// A category that is no slot, and was just read as holding `read` (-1 = unreadable), becomes one so
// that part can be changed, listed or not. The new slot, or -1 when there is no room.
GTAVI_SHARED int32_t gtavi_vp_add_found_slot(gtavi_worker_mem* m, uint32_t cat, int32_t read) {
  const int ci = gtavi_vp_cat_index(m, cat);
  if (ci < 0) {
    return -1;
  }
  uint32_t stock = 0;
  gtavi_vp_stock_get(gtavi_vp_rec(m), cat, &stock);
  gtavi_vp_ensure(m, (uint32_t)ci, read == -1 ? 0u : (uint32_t)read);
  gtavi_vp_ensure(m, (uint32_t)ci, stock);
  const int32_t s = gtavi_vp_append_slot(m, (uint32_t)ci);
  if (s >= 0) {
    gtavi_vp_record_slot(m, (uint32_t)s, read);
  }
  return s;
}

// A category with a single part that is not fitted, and was not as found, is no slot. A saved build
// that fits the part the car's own list offers makes it one. The new slot, or -1 when the list does
// not offer `token` in `cat`, the category is a slot already, or gtavi_vp_append_slot refuses it.
GTAVI_SHARED int32_t gtavi_vp_add_listed_slot(gtavi_worker_mem* m, uint32_t cat, uint32_t token) {
  const uint32_t ci = gtavi_vp_find_cat(m, cat);
  if (m->vp_state != GTAVI_VP_READY || ci == m->vp_ncat || gtavi_vp_slot_of(m, cat) >= 0 ||
      gtavi_vp_index_of(m, ci, token, 1) < 0) {
    return -1;
  }
  return gtavi_vp_append_slot(m, ci);
}

static void gtavi_vp_report(gtavi_worker_mem* m, int32_t r) {
  m->vp_result = r;
  m->vp_result_tick = m->tick_count;
  m->vp_op_verify = 0;
  m->vp_op_wait = 0;
  m->vp_result_gen = m->vp_gen;  // the list it belongs to (a later list change hides it)
  const int restore = m->vp_op == GTAVI_VP_REQ_RESTORE;
  if (m->vpb_active) {
    return;  // a saved-configuration apply reports once, at its end
  }
  if (r == GTAVI_VP_R_DONE) {
    if (m->vp_lv_chain == GTAVI_VP_LV_CHAIN_WAIT) m->vp_lv_notice.phase = GTAVI_LV_NOTICE_PART;
    gtavi_worker_toast(m, GTAVI_TOAST_SUCCESS, restore ? "Part restored" : "Part fitted");
  } else if (r == GTAVI_VP_R_FAILED || r == GTAVI_VP_R_DIFFERENT ||
             r == GTAVI_PAINT_R_READ_FAILED) {
    gtavi_worker_toast(m, GTAVI_TOAST_ERROR,
                       restore ? "The part was not restored" : "The part was not fitted");
  }
}

GTAVI_SHARED void gtavi_vp_record_slot(gtavi_worker_mem* m, uint32_t slot, int32_t read) {
  const uint32_t ci = m->vp_slot_cat[slot];
  if (m->vp_cat_read[ci] != read) {
    m->fc_state[0] = m->fc_state[1] = 0;  // a batch can update marks without a parts receipt
  }
  m->vp_cat_read[ci] = read;  // what capture records (-1 = unknown)
  int32_t fit = GTAVI_VP_FIT_UNKNOWN;
  if (read != -1) {
    fit = gtavi_vp_index_of(m, ci, (uint32_t)read, 0);
    fit = fit < 0 && read ? GTAVI_VP_FIT_UNLISTED : fit;
  }
  m->vp_slot_inst[slot] = (int16_t)fit;
}

// Restore As Found needs fresh tokens, not the last displayed slot indices.
GTAVI_SHARED void gtavi_vp_read_slots(gtavi_worker_mem* m, uint32_t* next) {
  const uint64_t rb_t0 = gtavi_tsc();
  const uint32_t before = m->vp_readbacks;
  while (*next < m->vp_nslots && gtavi_vp_rb_room(m, m->vp_readbacks - before, rb_t0)) {
    const uint32_t s = (*next)++;
    const uint32_t ci = m->vp_slot_cat[s];
    const int32_t v = gtavi_vp_readback(m, m->vp_veh, m->vp_cat[ci]);
    gtavi_vp_record_slot(m, s, v);
  }
}

// Capture's pass reads every category the walk met, slot or not, because fitting one part can bring
// another into a single-part category that was empty at the walk. That one, or one that cannot be
// read, becomes a slot and is captured like the others. Then it reads the ones the lists do not
// name.
GTAVI_SHARED void gtavi_vp_refresh(gtavi_worker_mem* m) {
  const uint64_t rb_t0 = gtavi_tsc();
  const uint32_t before = m->vp_readbacks;
  while (m->vp_rf_next < m->vp_ncat && gtavi_vp_rb_room(m, m->vp_readbacks - before, rb_t0)) {
    const uint32_t cat = m->vp_cat[m->vp_rf_next++];
    const int32_t v = gtavi_vp_readback(m, m->vp_veh, cat);
    const int32_t s = gtavi_vp_slot_of(m, cat);
    if (s >= 0) {
      gtavi_vp_record_slot(m, (uint32_t)s, v);
    } else if (v && gtavi_vp_add_found_slot(m, cat, v) < 0) {
      m->vp_walk_incomplete = 1;  // it cannot be captured: no complete build of this list
    }
  }
  if (m->vp_rf_next >= m->vp_ncat && gtavi_vp_read_unlisted(m, before, rb_t0)) {
    m->vp_rf_active = 0;
    m->vp_rf_gen = m->vp_gen;
    m->vp_rf_tick = m->tick_count ? m->tick_count : 1u;
  }
}

// Each fitted part the car's lists do not name is still an item of its slot's category, so the menu
// can name it and fit it, and an option left out hides nothing. `cap` is the capture: the slots in
// order, then the categories the lists do not name.
GTAVI_SHARED int gtavi_vp_fitted_known(gtavi_worker_mem* m, const gtavi_vparts_choice* cap, int n) {
  for (int i = 0; i < n; ++i) {
    uint32_t cat = 0, label = 0;
    if (cap[i].kind == GTAVI_VPARTS_FIT &&
        (i >= (int)m->vp_nslots || gtavi_vp_index_of(m, m->vp_slot_cat[i], cap[i].token, 1) < 0) &&
        (!gtavi_vp_item_info(m, cap[i].token, &cat, &label, 0) || cat != cap[i].cat_hash)) {
      return 0;
    }
  }
  return 1;
}

// A finished change: the slot's installed mark follows the last readback (cache of that vehicle).
static void gtavi_vp_settle(gtavi_worker_mem* m, int32_t read) {
  if (m->vp_state != GTAVI_VP_READY || !gtavi_same_veh(m->vp_veh, m->vp_op_veh)) {
    return;
  }
  const int32_t s = gtavi_vp_slot_of(m, m->vp_op_cat);
  if (s >= 0) {
    gtavi_vp_record_slot(m, (uint32_t)s, read);
  }
}

// The livery paint read: does changing a livery change the paint? Zones 0 and 1's colour, coat and
// finish are read before the change, GTAVI_VP_LV_SETTLE frames after its readback settled, and as
// long again when those two differ, to tell a late value from a real change. In the livery
// diagnostic build a settled difference becomes owed paint, and a livery's Restore As Found puts
// that paint back after the part.
static int gtavi_vp_is_livery(uint32_t cat) {
  for (uint32_t i = 0; i < GTAVI_PART_LIVERIES; ++i) {
    if (k_part_livery_hash[i] == cat) {
      return 1;
    }
  }
  return 0;
}

static int gtavi_vp_lv_read(gtavi_worker_mem* m, const uint64_t veh[2], uint32_t out[6]) {
  int ok = 1;
  for (int32_t z = 0; z < 2; ++z) {
    out[3 * z] = gtavi_paint_read(m, veh, z);
    out[3 * z + 1] = gtavi_paint_read_part(m, veh, z, GTAVI_PAINT_PART_LAYER);
    out[3 * z + 2] = gtavi_paint_read_part(m, veh, z, GTAVI_PAINT_PART_FINISH);
    for (int i = 0; i < 3; ++i) {
      ok &= out[3 * z + i] != 0xffffffffu;
    }
  }
  return ok;
}

// Before every write to a part: 0 when it is refused, and reported.
static int gtavi_vp_lv_begin(gtavi_worker_mem* m, const uint64_t veh[2], uint64_t ent,
                             uint32_t cat, int32_t req) {
  uint32_t found = 0;
  if (!gtavi_vp_stock_get(gtavi_vp_rec(m), cat, &found)) {
    gtavi_vp_report(m, GTAVI_VP_R_NO_RECORD);  // nothing could put the part back
    return 0;
  }
  if (!gtavi_vp_is_livery(cat)) {
    return 1;
  }
  for (int i = 0; i < 6; ++i) {
    m->vp_lv_after[i] = 0xffffffffu;
    m->vp_lv_again[i] = 0xffffffffu;
  }
  m->vp_lv_cat = cat;
  m->vp_lv_req = req;
  m->vp_lv_slot = m->vp_op_slot;
  m->vp_lv_veh[0] = veh[0];
  m->vp_lv_veh[1] = veh[1];
  m->vp_lv_ent = ent;
  m->vp_lv_paint_tick = m->paint_result_tick;
  m->vp_lv_state =
      gtavi_vp_lv_read(m, veh, m->vp_lv_before) ? GTAVI_VP_LV_CHANGING : GTAVI_VP_LV_UNREAD;
  const int chain = m->livery_fix_enabled && req == GTAVI_VP_REQ_RESTORE && !m->vpb_active;
  // The list can be dropped again before the pending save sees the waiting state.
  if (chain && m->sb_save_request) m->sb_save_livery = 1;
  m->vp_lv_chain = chain ? GTAVI_VP_LV_CHAIN_WAIT : GTAVI_VP_LV_CHAIN_NONE;
  m->vp_lv_chain_slot = chain ? m->vp_op_slot : -1;
  if (m->livery_fix_enabled && !m->vpb_active && m->vp_lv_state == GTAVI_VP_LV_UNREAD) {
    gtavi_vp_lv_stop(m);
    gtavi_vp_report(m, GTAVI_PAINT_R_READ_FAILED);
    return 0;
  }
  return 1;
}

static int gtavi_vp_lv_differs(const uint32_t a[3], const uint32_t b[3], int from, int to) {
  for (int i = from; i < to; ++i) {
    if (a[i] != b[i]) {
      return 1;
    }
  }
  return 0;
}

// A retry may already have the right part. Only its outstanding paint needs another attempt.
static void gtavi_vp_lv_restore(gtavi_worker_mem* m) {
  if (m->sb_save_request) m->sb_save_livery = 1;
  m->vp_lv_chain_slot = m->vp_op_slot;
  gtavi_toast_dismiss(&m->core.toasts, k_vp_lv_warning[LV_CHECK]);
  gtavi_toast_dismiss(&m->core.toasts, k_vp_lv_warning[LV_LOST]);
  m->vp_lv_notice.phase = GTAVI_LV_NOTICE_PART;  // also covers a retry with the part already fitted
  m->vp_lv_owed &= m->paint_ours;
  if (!m->vp_lv_owed) {
    m->vp_lv_chain = m->vp_lv_conflict ? GTAVI_VP_LV_CHAIN_FAILED : GTAVI_VP_LV_CHAIN_DONE;
    m->vp_lv_conflict = 0;  // reported
    return;
  }
  m->paint_restore_only = m->vp_lv_owed;
  m->paint_req_veh[0] = m->paint_veh[0];
  m->paint_req_veh[1] = m->paint_veh[1];
  m->paint_restore_req_ent = m->paint_veh_ent;
  m->paint_req_id = m->paint_veh_id;
  m->paint_request = GTAVI_PAINT_REQ_RESTORE;
  m->vp_lv_chain = GTAVI_VP_LV_CHAIN_RUNNING;
  m->vp_lv_chain_tick = m->paint_result_tick;
}

// Under the livery diagnostic, the settled read: each zone whose colour and coat, or finish, the
// livery change took becomes owed in the paint record (its originals kept from the before read on
// the zone's first change), and a livery Restore As Found asks for that paint back.
static void gtavi_vp_lv_settled(gtavi_worker_mem* m) {
  if (!m->livery_fix_enabled) {
    return;
  }
  const uint32_t* now = m->vp_lv_again[0] != 0xffffffffu ? m->vp_lv_again : m->vp_lv_after;
  // A third token is neither a late return to the baseline nor a confirmed change.
  for (int i = 0; i < 6; ++i) {
    if (now[i] != m->vp_lv_before[i] && now[i] != m->vp_lv_after[i]) {
      gtavi_vp_lv_stop(m);
      m->vp_lv_state = GTAVI_VP_LV_SPOILED;
      return;
    }
  }
  if (!gtavi_same_veh(m->vp_lv_veh, m->paint_veh) || m->vp_lv_ent != m->paint_veh_ent ||
      m->paint_veh_id != m->vp_id || m->paint_veh_model != m->vp_model) {
    if (!gtavi_vp_lv_differs(m->vp_lv_before, now, 0, 6)) {
      if (m->vp_lv_chain == GTAVI_VP_LV_CHAIN_WAIT) {
        m->vp_lv_chain = GTAVI_VP_LV_CHAIN_DONE;
      }
      return;  // a read alone must not evict the painted vehicle
    }
    gtavi_paint_replace_record(m, m->vp_lv_veh, m->vp_lv_ent, m->vp_id, m->vp_model);
  }
  // A zone the player painted keeps the player's original: the livery's change there is not taken,
  // and the next livery Restore As Found reads failed for it.
  const uint32_t player = m->paint_ours & ~m->vp_lv_owed;
  for (int32_t z = 0; z < 2; ++z) {
    const uint32_t* b = m->vp_lv_before + 3 * z;
    const uint32_t* n = now + 3 * z;
    const uint32_t bit = 1u << z;
    if (!gtavi_vp_lv_differs(b, n, 0, 3)) {
      continue;
    }
    // Saving a zone's finish does not own its colour (or vice versa). An outside edit
    // before this change can also be newer than the palette's last sample.
    if (!(m->paint_ours & bit) || ((m->vp_lv_owed & bit) && gtavi_vp_lv_differs(b, n, 0, 2) &&
                                   !gtavi_paint_pair_matches(m, z, b[0], b[1]))) {
      m->paint_orig[z] = b[0];
      m->paint_orig_layer[z] = b[1];
    }
    if (!(m->paint_ours & (bit << 2)) ||
        ((m->vp_lv_owed & (bit << 2)) && b[2] != n[2] && b[2] != m->paint_cur_type[z] &&
         b[2] != m->paint_seen[z][GTAVI_PAINT_PART_FINISH])) {
      m->paint_orig_type[z] = b[2];
    }
    m->paint_saved |= bit;
    if (gtavi_vp_lv_differs(b, n, 0, 2) && (player & bit)) {
      m->vp_lv_conflict |= bit;
    } else if (gtavi_vp_lv_differs(b, n, 0, 2)) {
      m->paint_cur[z] = n[0];
      m->paint_cur_layer[z] = n[1];
      gtavi_paint_fitted(m, z, bit);
      m->vp_lv_owed |= bit;
    }
    if (b[2] != n[2] && (player & (bit << 2))) {
      m->vp_lv_conflict |= bit << 2;
    } else if (b[2] != n[2]) {
      m->paint_cur_type[z] = n[2];
      gtavi_paint_fitted(m, z, bit << 2);
      m->vp_lv_owed |= bit << 2;
    }
  }
  if (m->vp_lv_chain == GTAVI_VP_LV_CHAIN_WAIT) {
    gtavi_vp_lv_restore(m);
  }
}

static void gtavi_vp_lv_stop(gtavi_worker_mem* m) {
  if (m->vp_lv_state >= GTAVI_VP_LV_CHANGING && m->vp_lv_state <= GTAVI_VP_LV_AGAIN) {
    m->vp_lv_state = GTAVI_VP_LV_STOPPED;
  }
  if (m->vp_lv_chain == GTAVI_VP_LV_CHAIN_WAIT || m->vp_lv_chain == GTAVI_VP_LV_CHAIN_RUNNING) {
    if (m->vp_lv_chain == GTAVI_VP_LV_CHAIN_RUNNING &&
        m->paint_request == GTAVI_PAINT_REQ_RESTORE) {
      m->paint_request = GTAVI_PAINT_REQ_NONE;
      m->paint_req_veh[0] = m->paint_req_veh[1] = m->paint_restore_req_ent = 0;
    }
    m->vp_lv_chain = GTAVI_VP_LV_CHAIN_FAILED;
    m->paint_restore_only = 0;
  }
}

static void gtavi_vp_lv_tick(gtavi_worker_mem* m) {
  if (m->livery_fix_enabled && gtavi_all_off_selects(m, GTAVI_RELEASE_STOP)) {
    gtavi_vp_lv_stop(m);
    return;
  }
  if (m->vp_lv_chain == GTAVI_VP_LV_CHAIN_RUNNING && m->paint_request == GTAVI_PAINT_REQ_NONE &&
      m->paint_state == GTAVI_PAINT_IDLE && m->paint_result_tick != m->vp_lv_chain_tick) {
    m->paint_restore_only = 0;
    m->vp_lv_owed &= m->paint_ours;
    // The last check can yield the whole claim to a known outside respray.
    const int settled = m->paint_result == GTAVI_PAINT_R_DONE ||
                        m->paint_result == GTAVI_PAINT_R_NOTHING;
    m->vp_lv_chain = m->paint_kind == GTAVI_PAINT_KIND_RESTORE && settled && !m->vp_lv_owed &&
                             !m->vp_lv_conflict
                         ? GTAVI_VP_LV_CHAIN_DONE
                         : GTAVI_VP_LV_CHAIN_FAILED;
    m->vp_lv_conflict = 0;  // reported
  }
  const int32_t st = m->vp_lv_state;
  if (st == GTAVI_VP_LV_CHANGING) {
    if (!m->vp_op_verify) {
      if (m->livery_fix_enabled && m->vp_result != GTAVI_VP_R_DONE) {
        gtavi_vp_lv_stop(m);
        return;
      }
      m->vp_lv_state = GTAVI_VP_LV_AFTER;
      m->vp_lv_wait = GTAVI_VP_LV_SETTLE;
    }
    return;
  }
  if (st != GTAVI_VP_LV_AFTER && st != GTAVI_VP_LV_AGAIN) {
    return;
  }
  if (--m->vp_lv_wait) {
    return;
  }
  uint64_t veh[2];
  uint64_t ent = 0;
  if (gtavi_custom_target(m, veh, &ent) != GTAVI_PAINT_R_NONE ||
      !gtavi_same_veh(veh, m->vp_lv_veh) || ent != m->vp_lv_ent ||
      *(const uint32_t*)(uintptr_t)(ent + GTAVI_ENTITY_ID_OFFSET) != m->vp_id) {
    if (m->vp_lv_notice.phase == GTAVI_LV_NOTICE_PART) m->vp_lv_notice.phase = GTAVI_LV_NOTICE_LOST;
    gtavi_vp_lv_stop(m);
    return;
  }
  if (gtavi_entity_model_raw((const uint8_t*)(uintptr_t)ent) != m->vp_model) {
    gtavi_vp_lv_stop(m);
    return;
  }
  if (m->paint_result_tick != m->vp_lv_paint_tick || m->paint_state != GTAVI_PAINT_IDLE ||
      m->paint_request != GTAVI_PAINT_REQ_NONE || m->paint_pv_state != GTAVI_PPV_IDLE) {
    m->vp_lv_state = GTAVI_VP_LV_SPOILED;
    if (m->vp_lv_chain == GTAVI_VP_LV_CHAIN_WAIT) {
      m->vp_lv_chain = GTAVI_VP_LV_CHAIN_FAILED;
    }
    return;
  }
  uint32_t* dst = st == GTAVI_VP_LV_AFTER ? m->vp_lv_after : m->vp_lv_again;
  if (!gtavi_vp_lv_read(m, m->vp_lv_veh, dst)) {
    m->vp_lv_state = GTAVI_VP_LV_UNREAD;
    if (m->vp_lv_chain == GTAVI_VP_LV_CHAIN_WAIT) {
      m->vp_lv_chain = GTAVI_VP_LV_CHAIN_FAILED;
    }
    return;
  }
  if (st == GTAVI_VP_LV_AFTER && gtavi_vp_lv_differs(m->vp_lv_before, m->vp_lv_after, 0, 6)) {
    m->vp_lv_state = GTAVI_VP_LV_AGAIN;
    m->vp_lv_wait = GTAVI_VP_LV_SETTLE;
    return;
  }
  if (m->livery_fix_enabled && !m->vpb_active) {
    const int32_t fitted = gtavi_vp_readback(m, m->vp_lv_veh, m->vp_lv_cat);
    if (fitted == -1 || (uint32_t)fitted != m->vp_op_expect) {
      gtavi_vp_lv_stop(m);
      gtavi_vp_settle(m, fitted);
      gtavi_vp_report(m, fitted == -1 ? GTAVI_PAINT_R_READ_FAILED : GTAVI_VP_R_DIFFERENT);
      return;
    }
  }
  gtavi_vp_lv_settled(m);
  if (m->vp_lv_state != GTAVI_VP_LV_SPOILED) {
    m->vp_lv_state = GTAVI_VP_LV_DONE;
    m->vp_lv_brackets++;
  }
}

static void gtavi_vp_service(gtavi_worker_mem* m) {
  if (m->vp_lv_chain != GTAVI_VP_LV_CHAIN_WAIT && m->vp_lv_chain != GTAVI_VP_LV_CHAIN_RUNNING) {
    m->vp_lv_chain = GTAVI_VP_LV_CHAIN_NONE;  // an ended chain's word belongs to its own change
    m->vp_lv_chain_slot = -1;
  }
  const int32_t req = m->vp_req;
  m->vp_req = GTAVI_VP_REQ_NONE;
  m->vp_op = req;
  m->vp_op_slot = m->vp_req_slot;
  m->vp_op_noop = 0;
  const int32_t slot = m->vp_req_slot;
  if (m->vp_state != GTAVI_VP_READY || slot < 0 || slot >= (int32_t)m->vp_nslots) {
    gtavi_vp_report(m, GTAVI_VP_R_STALE);
    return;
  }
  uint64_t veh[2];
  uint64_t ent = 0;
  const int32_t why = gtavi_custom_target(m, veh, &ent);
  if (why != GTAVI_PAINT_R_NONE) {
    gtavi_vp_report(m, why);
    return;
  }
  if (!gtavi_same_veh(veh, m->vp_veh) || ent != m->vp_ent ||
      *(const uint32_t*)(uintptr_t)(ent + GTAVI_ENTITY_ID_OFFSET) != m->vp_id ||
      gtavi_player_ped_ptr(m) != m->vp_ped) {
    gtavi_vp_report(m, GTAVI_PAINT_R_OTHER_VEHICLE);  // never on another vehicle than listed
    return;
  }
  const uint32_t ci = m->vp_slot_cat[slot];
  const uint32_t cat = m->vp_cat[ci];
  if (m->livery_fix_enabled && gtavi_vp_is_livery(cat)) {
    gtavi_paint_recall(m, veh, ent, m->vp_id, m->vp_model);
  }
  m->vp_op_veh[0] = veh[0];
  m->vp_op_veh[1] = veh[1];
  m->vp_op_cat = cat;
  uint32_t found = 0;
  // None on a part that could not be put back: refused before the part is read, so that a wrong
  // reading cannot call it off already.
  if (req == GTAVI_VP_REQ_REMOVE && !m->vpb_active &&
      !gtavi_vp_stock_get(gtavi_vp_rec(m), cat, &found)) {
    gtavi_vp_report(m, GTAVI_VP_R_NO_RECORD);
    return;
  }
  const int32_t cur = gtavi_vp_readback(m, veh, cat);
  m->vp_op_before = cur;
  if (cur == -1) {
    gtavi_vp_record_slot(m, (uint32_t)slot, cur);
    gtavi_vp_report(m, GTAVI_PAINT_R_READ_FAILED);
    return;
  }
  uint32_t want = 0;
  if (req == GTAVI_VP_REQ_INSTALL) {
    const int32_t k = gtavi_vp_nth(m, ci, m->vp_req_index);
    if (k < 0) {
      gtavi_vp_report(m, GTAVI_PAINT_R_BAD_INDEX);
      return;
    }
    want = m->vp_tok[k];
    // Use the install's own read, including on retries. Verify the spared part, not the proposal.
    if (m->vpb_active && m->vpb_posted && m->vpb_origin == GTAVI_VPB_FROM_MAX_UPGRADE &&
        gtavi_vp_keep_fitted((uint32_t)cur, want)) {
      want = (uint32_t)cur;
      m->vpb_tok[m->vpb_post_step] = want;
    }
    if ((uint32_t)cur == want) {
      gtavi_vp_settle(m, cur);
      m->vp_op_noop = 1;
      gtavi_vp_report(m, GTAVI_VP_R_DONE);  // already fitted: nothing to change
      return;
    }
    if (!gtavi_vp_lv_begin(m, veh, ent, cat, req)) {
      return;
    }
    GTAVI_ECALL1(m, VEH_ITEM_INSTALL, veh, GTAVI_PLAIN, want);  // replaces the category's part
    m->vp_installs++;
    m->vp_op_token = want;
  } else if (req == GTAVI_VP_REQ_REMOVE) {
    if (cur == 0) {
      gtavi_vp_settle(m, cur);
      m->vp_op_noop = 1;
      gtavi_vp_report(m, GTAVI_VP_R_DONE);  // nothing fitted already
      return;
    }
    if (!gtavi_vp_lv_begin(m, veh, ent, cat, req)) {
      return;
    }
    GTAVI_ECALL1(m, VEH_ITEM_REMOVE, veh, GTAVI_PLAIN, (uint32_t)cur);  // want stays 0
    m->vp_removes++;
    m->vp_op_token = (uint32_t)cur;
  } else {
    const int known = gtavi_vp_stock_get(gtavi_vp_rec(m), cat, &want);
    if (!known || (uint32_t)cur == want) {
      gtavi_vp_settle(m, cur);
      gtavi_vp_report(m, GTAVI_VP_R_NOTHING);
      if (known && m->livery_fix_enabled && !m->vpb_active && m->vp_lv_owed &&
          gtavi_vp_is_livery(cat) && gtavi_same_veh(veh, m->paint_veh) &&
          ent == m->paint_veh_ent && m->vp_id == m->paint_veh_id && m->vp_model == m->paint_veh_model) {
        gtavi_vp_lv_restore(m);
      }
      return;
    }
    if (!gtavi_vp_lv_begin(m, veh, ent, cat, req)) {
      return;
    }
    if (want) {
      GTAVI_ECALL1(m, VEH_ITEM_INSTALL, veh, GTAVI_PLAIN, want);
      m->vp_installs++;
      m->vp_op_token = want;
    } else {
      GTAVI_ECALL1(m, VEH_ITEM_REMOVE, veh, GTAVI_PLAIN, (uint32_t)cur);  // nothing was fitted
      m->vp_removes++;
      m->vp_op_token = (uint32_t)cur;
    }
  }
  gtavi_vp_stock_changed(m, veh, ent, m->vp_id, 0);
  m->vp_op_expect = want;
  m->vp_op_verify = 1;
  m->vp_op_wait = GTAVI_PAINT_VERIFY_FRAMES;
}

GTAVI_SHARED int gtavi_vp_same_entity(gtavi_worker_mem* m) {
  const uint8_t* ent = m->entity_resolver ? gtavi_entity_ptr(m, m->vp_veh) : 0;
  return ent && (uint64_t)(uintptr_t)ent == m->vp_ent &&
         ent[GTAVI_ENTITY_TYPE_OFFSET] == GTAVI_ENTITY_TYPE_VEHICLE &&
         *(const uint32_t*)(ent + GTAVI_ENTITY_ID_OFFSET) == m->vp_id &&
         gtavi_entity_model_raw(ent) == m->vp_model;
}

// A batch can detect a recycled handle before the periodic parts walk does.
// Discard that list immediately, never a newer binding's list.
GTAVI_SHARED int gtavi_vp_check_bound(gtavi_worker_mem* m, const uint64_t veh[2]) {
  if (!m->vp_ent || !gtavi_same_veh(veh, m->vp_veh)) {
    return 0;
  }
  if (!gtavi_vp_same_entity(m)) {
    gtavi_vp_drop(m);
    return 0;
  }
  return 1;
}

// The readback poll on the vehicle the change ran on (never whichever one the player is in now).
static void gtavi_vp_verify(gtavi_worker_mem* m) {
  const int livery = m->livery_fix_enabled && m->vp_lv_state == GTAVI_VP_LV_CHANGING;
  if (m->vpb_active || livery) {
    if (!gtavi_vp_check_bound(m, m->vp_op_veh) || gtavi_player_ped_ptr(m) != m->vp_ped) {
      if (livery) {
        gtavi_vp_lv_stop(m);
      }
      gtavi_vp_report(m, GTAVI_PAINT_R_UNCONFIRMED);
      return;
    }
  }
  const int32_t v = gtavi_vp_readback(m, m->vp_op_veh, m->vp_op_cat);
  if ((uint32_t)v == m->vp_op_expect && v != -1) {
    gtavi_vp_settle(m, v);
    gtavi_vp_report(m, GTAVI_VP_R_DONE);
  } else if (--m->vp_op_wait == 0) {
    gtavi_vp_settle(m, v);
    gtavi_vp_report(m, v != -1 && v != m->vp_op_before ? GTAVI_VP_R_DIFFERENT : GTAVI_VP_R_FAILED);
  }
}

GTAVI_SHARED void gtavi_vparts_drop_pending(gtavi_worker_mem* m) {
  if (m->vp_req != GTAVI_VP_REQ_NONE) {
    m->vp_op = m->vp_req;
    m->vp_op_slot = m->vp_req_slot;
    m->vp_req = GTAVI_VP_REQ_NONE;
    gtavi_vp_report(m, GTAVI_VP_R_CANCELLED);
  } else if (m->vpb_active && m->vpb_posted && m->vp_op_verify) {
    // Once the batch ends, a surviving poll would report a standalone fit on a reused handle.
    if (m->vpb_bind_gen == m->vp_bind_gen && m->vpb_ent == m->vp_ent &&
        gtavi_same_veh(m->vpb_veh, m->vp_op_veh)) {
      gtavi_vp_settle(m, -1);
    }
    if (m->vp_lv_state == GTAVI_VP_LV_CHANGING) gtavi_vp_lv_stop(m);
    m->vp_op_slot = -1;
    gtavi_vp_report(m, GTAVI_VP_R_CANCELLED);
  }
}

// One slot's current part, read for the page showing it. It waits out whatever of ours may still
// change a part, so a part halfway in is not what gets recorded, and a save's capture, whose
// readings it would otherwise replace.
static void gtavi_vp_reread(gtavi_worker_mem* m) {
  const int32_t slot = gtavi_vp_slot_of(m, m->vp_reread_cat);
  if (m->vp_reread_gen != m->vp_gen || slot < 0) {
    m->vp_reread_cat = 0;
    return;
  }
  const int preview =
      m->paint_pv_state != GTAVI_PPV_IDLE && m->paint_pv_state != GTAVI_PPV_UNRESOLVED;
  if (gtavi_paint_running(m) || m->vpb_active || preview || m->sb_save_request ||
      gtavi_vp_defer(m)) {
    return;
  }
  uint64_t veh[2];
  uint64_t ent = 0;
  // Only from the listed car while it is the one driven; a replaced car drops the list here.
  if (gtavi_custom_target(m, veh, &ent) != GTAVI_PAINT_R_NONE || !gtavi_vp_check_bound(m, veh)) {
    return;
  }
  const uint32_t cat = m->vp_reread_cat;
  m->vp_reread_cat = 0;
  gtavi_vp_record_slot(m, (uint32_t)slot, gtavi_vp_readback(m, veh, cat));
}

GTAVI_SHARED void gtavi_worker_vparts(gtavi_worker_mem* m) {
  m->vp_reads_tick = 0;
  if (!m->vp_enabled) {
    return;
  }
  // The Quick Wheel counts as open only while it shows a row that asks for the parts.
  const int wheel = m->menu_wheel && m->vp_shop_tick == m->tick_count;
  const int open = m->core.state.open ? 1 : wheel ? 2 : 0;
  const int opened = open && open != m->vp_prev_open;
  m->vp_prev_open = open;
  if (m->release_all) {
    // Retirement: drop what has not run and stop a readback; never take a fitted part off.
    gtavi_vparts_drop_pending(m);
    if (m->vp_op_verify) {
      gtavi_vp_report(m, GTAVI_VP_R_CANCELLED);
    }
    if (m->vp_state != GTAVI_VP_READY && m->vp_state != GTAVI_VP_FAILED) {
      m->vp_state = GTAVI_VP_IDLE;  // a walk stops between ticks (it holds no game state)
    }
    m->vp_want = 0;
    gtavi_vp_lv_stop(m);
    m->vp_lv_notice.phase = GTAVI_LV_NOTICE_NONE;
    return;
  }
  // Another vehicle (or none) or another character: the cache goes; it is never applied there.
  if (m->vp_state != GTAVI_VP_IDLE) {
    const uint64_t ped = gtavi_player_ped_ptr(m);
    if ((m->cur_veh_known && !gtavi_same_veh(m->cur_veh, m->vp_veh)) ||
        (ped && m->vp_ped && ped != m->vp_ped)) {
      gtavi_vp_drop(m);
    }
  }
  if (m->vp_op_verify) {
    gtavi_vp_verify(m);
  } else if (m->vp_req != GTAVI_VP_REQ_NONE) {
    gtavi_vp_service(m);
  }
  gtavi_vp_lv_tick(m);
  gtavi_vp_lv_notice(m);
  if (!open) {
    return;
  }
  if (opened && m->vp_state == GTAVI_VP_FAILED) {
    m->vp_state = GTAVI_VP_IDLE;  // a failed walk is tried again on the next open
    m->vp_restarts = 0;
  }
  if (opened && open == 2) {
    m->vp_check_frames = GTAVI_VPARTS_CHECK_PERIOD - 1u;  // a kept list is checked before a press
  }
  if (m->vp_diag_walk && m->vp_state == GTAVI_VP_IDLE && (m->cur_veh[0] || m->cur_veh[1])) {
    m->vp_want = 1;
  }
  if (m->vp_state == GTAVI_VP_IDLE) {
    if (!m->vp_want || gtavi_need_custom(m, 0)) {
      return;
    }
    gtavi_vp_bind(m);
    if (m->vp_state == GTAVI_VP_FAILED) {
      return;
    }
  }
  if (m->vp_state >= GTAVI_VP_RECIPE && m->vp_state <= GTAVI_VP_READBACK) {
    m->vp_walk_ticks++;
  }
  if ((m->vp_state >= GTAVI_VP_RECIPE && m->vp_state <= GTAVI_VP_READBACK) || m->vp_rf_active) {
    if (gtavi_vp_defer(m)) {
      return;  // another thread holds the native mutex: the walk or the pass waits a tick
    }
  }
  if (m->vp_state >= GTAVI_VP_RECIPE && m->vp_state <= GTAVI_VP_RESOLVE) {
    // Under the native mutex every native wrapper takes before it reads these registries
    // (recursive; the scan calls no native).
    gtavi_native_lock(m);
    gtavi_vp_scan(m);
    gtavi_native_unlock(m);
  } else if (m->vp_state == GTAVI_VP_READBACK) {
    gtavi_vp_readbacks(m);
  } else if (m->vp_state == GTAVI_VP_READY) {
    gtavi_vp_ready_tick(m);
    if (m->vp_state == GTAVI_VP_READY && m->vp_rf_active) {
      gtavi_vp_refresh(m);  // capture's pass (reads only)
    } else if (m->vp_state == GTAVI_VP_READY && m->vp_reread_cat) {
      gtavi_vp_reread(m);  // never on top of a tick of the pass
    }
  }
  m->vp_reads += m->vp_reads_tick;
  if (m->vp_reads_tick > m->vp_reads_max) {
    m->vp_reads_max = m->vp_reads_tick;
  }
}
