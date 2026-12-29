// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) RaringM
// Weapons: gives, adds and the readings of what the character owns and carries. The game keeps
// weapons as records in an inventory, so a give is an "add item" operation built here.

#include "generated/catalog_weapons.h"
#include "menu/core/worker_internal.h"
#include "menu/features/people/people.h"
#include "menu/features/weapons/weapons.h"
#include "menu/ui/menu_catalog.h"

#pragma weak gtavi_weapon_entries

// --- Persistent weapon give (only in builds that enable it) ---
// The menu writes one request (gtavi_wgive_request_entry) and the worker takes it, possibly on the
// next tick for a loadout. Every check runs first, then the add is submitted once, then the result
// is read back for GTAVI_WGIVE_VERIFY_FRAMES. A give stays in the save and has no undo, so when
// something is unclear it is refused.

static const char* const k_wgive_why[] = {
    0,
    "Added and with you",
    "Not in this build",
    "Another weapon is being added",
    "Waiting for your character",
    "Not available for this character",
    "Not while a mission inventory is in use",
    "Firearms only for now",
    "Not in this build",
    "Already in your inventory",
    "The game refused the give",
    "Not confirmed in time",
    "Character changed",
    "Stopped",
    "Weapon storage not readable",
    "Already stored elsewhere",
    "Added to your weapons, not in your inventory",
    "Owned",
};
_Static_assert(sizeof(k_wgive_why) / sizeof(k_wgive_why[0]) == GTAVI_WGIVE_R_LAST + 1,
               "one reason per GTAVI_WGIVE_R_* result");
_Static_assert(GTAVI_WEAPON_COUNT <= GTAVI_WGIVE_ENTRIES_MAX,
               "the hint bitmaps must cover every weapon catalog entry");
_Static_assert(GTAVI_WGIVE_OP_SIZE % 8u == 0 && GTAVI_WGIVE_OP_SUB + 8u == GTAVI_WGIVE_OP_SIZE,
               "the forged op ends with its sub-object pointer");

GTAVI_SHARED int32_t gtavi_wgive_entry_count(void) {
  const gtavi_catalog_entry* const e = gtavi_weapon_entries;
  return e ? (int32_t)GTAVI_WEAPON_COUNT : 0;
}

// Catalog entry i is in a covered class (firearms) and not statically unavailable.
static int gtavi_wgive_covered(int32_t i) {
  if (i < 0 || i >= gtavi_wgive_entry_count()) {
    return 0;
  }
  const gtavi_catalog_entry* e = &gtavi_weapon_entries[i];
  return e->category < GTAVI_WGIVE_CLASS_LIMIT && !(e->flags & GTAVI_CATALOG_UNAVAILABLE);
}

static int32_t gtavi_wgive_index_of(uint32_t spec) {
  const int32_t n = gtavi_wgive_entry_count();
  for (int32_t i = 0; spec && i < n; ++i) {
    if (gtavi_weapon_entries[i].id == spec) {
      return i;
    }
  }
  return -1;
}

static int gtavi_wgive_bit(const uint32_t* b, int32_t i) {
  return (b[(uint32_t)i >> 5] >> ((uint32_t)i & 31u)) & 1u;
}
static void gtavi_wgive_bit_set(uint32_t* b, int32_t i, int on) {
  const uint32_t bit = 1u << ((uint32_t)i & 31u);
  b[(uint32_t)i >> 5] = on ? (b[(uint32_t)i >> 5] | bit) : (b[(uint32_t)i >> 5] & ~bit);
}

GTAVI_SHARED int gtavi_wgive_char_inv(uint32_t inv) {
  return inv >= GTAVI_INV_CHAR_FIRST && inv <= GTAVI_INV_CHAR_LAST;
}
GTAVI_SHARED int gtavi_wgive_mission_inv(uint32_t inv) {
  return inv >= GTAVI_INV_MISSION_FIRST && inv <= GTAVI_INV_MISSION_LAST;
}

static int gtavi_wgive_natives(const gtavi_worker_mem* m) {
  return GTAVI_NAT(m, INV_SUBMIT_ADD_OP) && GTAVI_NAT(m, INVENTORY_GET_INVENTORY_ID_FROM_PED) &&
         GTAVI_NAT(m, INVENTORY_IS_CHARACTER) && GTAVI_NAT(m, INVENTORY_IS_MISSION) &&
         GTAVI_NAT(m, INVENTORY_ITEM_COUNT) && GTAVI_NAT(m, ITEMDATABASE_IS_KEY_VALID) &&
         GTAVI_NAT(m, ITEMDATABASE_GET_ITEM_PATHSET) && GTAVI_NAT(m, HAS_PED_GOT_WEAPON) &&
         GTAVI_NAT(m, PLAYER_IN_MISSION_INVENTORY) && GTAVI_NAT(m, MISSION_INVENTORY_PENDING) &&
         GTAVI_NAT(m, INVENTORY_GET_ROOT_GUID) && GTAVI_NAT(m, INVENTORY_GET_ITEM) &&
         GTAVI_NAT(m, INVENTORY_CHILDREN_IN_SLOT_COUNT) && GTAVI_NAT(m, INVENTORY_ITEM_IN_SLOT) &&
         GTAVI_NAT(m, GET_PLAYER_PED) && m->inv_fail_value_addr && m->player_ped_global;
}

GTAVI_SHARED int gtavi_wgive_busy(const gtavi_worker_mem* m) {
  return m->wgive_state != GTAVI_WGIVE_IDLE || m->wgive_request;
}

int gtavi_wgive_request_entry(gtavi_worker_mem* m, int32_t index) {
  if (!m || !m->wgive_enabled || m->release_all || gtavi_wgive_busy(m) || index < 0 ||
      index >= gtavi_wgive_entry_count()) {
    return 0;
  }
  m->wgive_request = gtavi_weapon_entries[index].id;
  m->wgive_generation = gtavi_weapon_player_generation(m);
  return 1;
}

void gtavi_wgive_op(const gtavi_worker_mem* m, uint32_t entry_id, gtavi_op_state* out) {
  if (!m || !out || !entry_id || !m->wgive_enabled) {
    return;
  }
  if (m->wgive_request == entry_id) {
    out->status = GTAVI_STATUS_PENDING;
    return;
  }
  if (entry_id != m->wgive_spec) {
    return;
  }
  if (m->wgive_state == GTAVI_WGIVE_VERIFY) {
    out->status = GTAVI_STATUS_LOADING;  // submitted; the readback decides
    out->text = "Adding to inventory";
    return;
  }
  const int32_t r = m->wgive_result;
  if (r == GTAVI_WGIVE_R_NONE || r > GTAVI_WGIVE_R_LAST || !gtavi_recent(m, m->wgive_result_tick)) {
    return;
  }
  out->status = (r == GTAVI_WGIVE_R_DONE || r == GTAVI_WGIVE_R_STORED) ? GTAVI_STATUS_DONE
                : r == GTAVI_WGIVE_R_STOPPED                           ? GTAVI_STATUS_CANCELLED
                                                                       : GTAVI_STATUS_FAILED;
  out->text = r > GTAVI_WGIVE_R_DONE ? k_wgive_why[r] : 0;  // STORED: says it is not with you
}

const char* gtavi_wgive_entry_unavailable(const gtavi_worker_mem* m, int32_t index) {
  if (!m || !m->wgive_enabled || index < 0 || index >= gtavi_wgive_entry_count() ||
      !gtavi_wgive_natives(m)) {
    return k_wgive_why[GTAVI_WGIVE_R_DISABLED];
  }
  if (!gtavi_wgive_covered(index)) {
    return k_wgive_why[GTAVI_WGIVE_R_NOT_COVERED];
  }
  const uint32_t id = gtavi_weapon_entries[index].id;
  if (gtavi_wgive_busy(m)) {
    // The pressed entry shows its own progress (its op blocks a repeat); the rest wait.
    const int mine =
        id == m->wgive_request || (m->wgive_state == GTAVI_WGIVE_VERIFY && id == m->wgive_spec);
    return mine ? 0 : k_wgive_why[GTAVI_WGIVE_R_BUSY];
  }
  if (m->release_all) {
    return k_wgive_why[GTAVI_WGIVE_R_STOPPED];
  }
  const uint64_t ped = gtavi_player_ped_ptr(m);
  if (!ped) {
    return k_wgive_why[GTAVI_WGIVE_R_NOT_READY];
  }
  const int scanned = gtavi_weapon_player_generation(m) == m->wgive_scan_generation;
  if (scanned && m->wgive_scan_inv) {
    if (gtavi_wgive_mission_inv(m->wgive_scan_inv)) {
      return k_wgive_why[GTAVI_WGIVE_R_MISSION];
    }
    if (!gtavi_wgive_char_inv(m->wgive_scan_inv)) {
      return k_wgive_why[GTAVI_WGIVE_R_CHARACTER];
    }
  }
  if (gtavi_wgive_bit(m->wgive_dbchecked, index) && !gtavi_wgive_bit(m->wgive_dbok, index)) {
    return k_wgive_why[GTAVI_WGIVE_R_NOT_IN_BUILD];
  }
  if (scanned && gtavi_wgive_bit(m->wgive_scanned, index) &&
      gtavi_wgive_bit(m->wgive_held, index)) {
    return k_wgive_why[GTAVI_WGIVE_R_OWNED];  // a hint: the give rechecks
  }
  return 0;
}

static void gtavi_wgive_finish(gtavi_worker_mem* m, int32_t r, int toast) {
  m->wgive_state = GTAVI_WGIVE_IDLE;
  m->wgive_wait = 0;
  m->wgive_result = r;
  m->wgive_result_tick = m->tick_count;
  if (toast) {
    gtavi_worker_toast(m,
                       r == GTAVI_WGIVE_R_DONE     ? GTAVI_TOAST_SUCCESS
                       : r == GTAVI_WGIVE_R_STORED ? GTAVI_TOAST_INFO
                                                   : GTAVI_TOAST_ERROR,
                       k_wgive_why[r]);
  }
}

// Telemetry only ("a record exists somewhere"), and the ELSEWHERE refusal: never ownership.
static int32_t gtavi_wgive_count(gtavi_worker_mem* m, uint32_t inv, uint32_t spec) {
  return gtavi_ret_i32(gtavi_inv_count(m, inv, spec, 1));  // the stock flag
}

// The weapon container (root 1), confirmed by its record's key. 1 = wgive_wc_guid is usable.
static int gtavi_wgive_container(gtavi_worker_mem* m, uint32_t inv) {
  m->wgive_wc_key = 0;
  m->wgive_wc_ok = 0;
  if (!gtavi_inv_root_guid(m, inv, GTAVI_INV_ROOT_WEAPONS, m->wgive_wc_guid)) {
    return 0;
  }
  if (gtavi_inv_get_item(m, inv, m->wgive_wc_guid)) {
    m->wgive_wc_key = m->inv_info[GTAVI_INV_INFO_KEY];
  }
  m->wgive_wc_ok = m->wgive_wc_key == GTAVI_ITEM_WEAPON_CONTAINER;
  return m->wgive_wc_ok;
}

// Whether the character owns `spec`, tested the way the game's own script does (shared.ysc.cs
// func_636EB1): a record with that key among the weapon container's children in the owned slot. 1
// found, 0 not among them, -1 unreadable (more children than GTAVI_WGIVE_OWNED_MAX, or a child read
// failed without seeing `spec`). *n_out = child count.
static int gtavi_wgive_owned_slot(gtavi_worker_mem* m, uint32_t inv, uint32_t spec,
                                  uint32_t* n_out) {
  const uint32_t n = gtavi_inv_children(m, inv, m->wgive_wc_guid, GTAVI_SLOT_OWNED_WEAPONS);
  *n_out = n;
  if (n > GTAVI_WGIVE_OWNED_MAX) {
    return -1;
  }
  int unread = 0;
  for (uint32_t i = 0; i < n; ++i) {
    if (!gtavi_inv_item_in_slot(m, inv, m->wgive_wc_guid, GTAVI_SLOT_OWNED_WEAPONS, i)) {
      unread = 1;
      continue;
    }
    if (m->inv_info[GTAVI_INV_INFO_KEY] == spec) {
      return 1;
    }
  }
  return unread ? -1 : 0;
}

// Whether an item's default placement ("pathset", from _ITEMDATABASE_GET_ITEM_PATHSET(key,
// joaat("default"), 0)) can be used, as the game's scripts decide it (func_219DB1,
// shared.ysc.cs:1221740): not -1, and above 0 as an UNSIGNED number. A pathset with the top bit set
// is valid (currency_cash has 0x96f2de61); a signed check would refuse it.
GTAVI_SHARED int gtavi_pathset_ok(uint32_t pathset) {
  return pathset != 0u && pathset != 0xffffffffu;
}

GTAVI_SHARED uint32_t gtavi_wgive_pathset(gtavi_worker_mem* m, uint32_t spec) {
  m->world_call.args[0] = spec;
  m->world_call.args[1] = GTAVI_PATHSET_DEFAULT;
  m->world_call.args[2] = 0;
  return (uint32_t)gtavi_invoke(m, GTAVI_N_ITEMDATABASE_GET_ITEM_PATHSET, 3, GTAVI_PLAIN);
}

// --- The forged add-item op (D21B), shared by the weapon give and Add Cash. The fields func_219DB1
// stores; everything else stays zero (p13, the +0x14 GUID, p11, the sub-object). ---
// gtavi_inv_add: worker_internal.h.

// Zero `op` (GTAVI_WGIVE_OP_SIZE bytes) and `desc` (0x18 bytes), point op +0x00 at desc, whose
// +0x10 holds the add-item type hash, and fill the fields of `a`.
GTAVI_SHARED void gtavi_inv_add_op_build(uint64_t* op_words, uint64_t* desc_words,
                                         const gtavi_inv_add* a) {
  volatile uint64_t* z = op_words;
  for (unsigned i = 0; i < GTAVI_WGIVE_OP_SIZE / 8u; ++i) {
    z[i] = 0;  // volatile: no memset call in the freestanding blob
  }
  volatile uint64_t* d = desc_words;
  d[0] = 0;
  d[1] = 0;
  d[GTAVI_WGIVE_DESC_HASH / 8u] = GTAVI_VMTYPE_INV_ADD_ITEM_OP;
  uint8_t* op = (uint8_t*)op_words;
  *(uint64_t*)(op + GTAVI_WGIVE_OP_TYPE) = (uint64_t)(uintptr_t)desc_words;
  gtavi_put_u32(op, GTAVI_WGIVE_OP_REASON, a->reason);
  gtavi_put_u32(op, GTAVI_WGIVE_OP_TAG, a->tag);
  gtavi_put_u32(op, GTAVI_WGIVE_OP_ITEM, a->item);
  gtavi_put_u32(op, GTAVI_WGIVE_OP_COUNT, (uint32_t)a->count);
  for (uint32_t i = 0; a->parent && i < 4u; ++i) {
    gtavi_put_u32(op, GTAVI_WGIVE_OP_PARENT + 4u * i, a->parent[i]);
  }
  gtavi_put_u32(op, GTAVI_WGIVE_OP_SLOT, a->slot);
  gtavi_put_u32(op, GTAVI_WGIVE_OP_PATHSET, a->pathset);
}

// Submits the add, once, with a script as its caller: 0x89A2(inv, &op). A return equal to
// *fail_out, the u32 at [inv_fail_value_addr] read just before, means refused. Returns the return
// cell.
GTAVI_SHARED uint64_t gtavi_inv_add_op_submit(gtavi_worker_mem* m, uint32_t inv, const uint64_t* op,
                                              uint32_t* fail_out) {
  *fail_out = *(const volatile uint32_t*)(uintptr_t)m->inv_fail_value_addr;
  return GTAVI_CALL2(m, INV_SUBMIT_ADD_OP, GTAVI_PINNED, inv, (uint64_t)(uintptr_t)op);
}

// Fills the add-item operation as the game's scripts do for a weapon (func_219EFB -> func_219DB1):
// count 1, the LOADOUT reason, the progression tag and an explicit place, which is parent = the
// weapon container's GUID, slot = the owned slot, pathset -1. The GUID is exactly the 16 bytes
// ROOT_GUID wrote; the call swaps the dwords back. GTAVI_WGIVE_PATHSET_PLACEMENT builds the form
// the game uses for pocket items instead (empty parent, slot 0, the default pathset).
static void gtavi_wgive_build_op(gtavi_worker_mem* m, uint32_t spec, uint32_t pathset) {
  gtavi_inv_add a = {GTAVI_INV_REASON_LOADOUT, GTAVI_INV_TAG_PROGRESSION, spec, 1, 0, 0, pathset};
#if !GTAVI_WGIVE_PATHSET_PLACEMENT
  a.parent = m->wgive_wc_guid;
  a.slot = GTAVI_SLOT_OWNED_WEAPONS;
  a.pathset = 0xffffffffu;
#endif
  m->wgive_slot = a.slot;
  gtavi_inv_add_op_build(m->wgive_op, m->wgive_desc, &a);
}

// Prechecks, then the one pinned submit. Every refusal happens before the call.
static void gtavi_wgive_start(gtavi_worker_mem* m, uint32_t spec) {
  m->wgive_spec = spec;
  m->wgive_ped = 0;
  m->wgive_inv = 0;
  m->wgive_pathset = 0;
  m->wgive_op_addr = 0;
  m->wgive_ret = 0;
  m->wgive_fail_value = 0;
  m->wgive_has_before = -1;
  m->wgive_count_before = -1;
  m->wgive_has_after = -1;
  m->wgive_count_after = -1;
  m->wgive_owned_before = -1;
  m->wgive_owned_after = -1;
  m->wgive_owned_n_before = 0;
  m->wgive_owned_n_after = 0;
  m->wgive_wc_ok = 0;
  m->wgive_wc_key = 0;
  m->wgive_slot = 0;
  gtavi_zero_u32(m->wgive_wc_guid, 4);
  m->wgive_frames = 0;
  if (!gtavi_wgive_natives(m)) {
    gtavi_wgive_finish(m, GTAVI_WGIVE_R_DISABLED, 0);
    return;
  }
  const uint64_t ped = m->played_identity.observed.ped;
  const uint64_t* h = m->played_identity.observed.h;
  if (!m->played_identity.coherent) {
    gtavi_wgive_finish(m, GTAVI_WGIVE_R_NOT_READY, 0);
    return;
  }
  if (m->wgive_generation != m->played_identity.generation) {
    gtavi_wgive_finish(m, GTAVI_WGIVE_R_CHANGED, 0);  // never applied to another character
    return;
  }
  m->wgive_ped = ped;
  const int32_t index = gtavi_wgive_index_of(spec);
  if (!gtavi_wgive_covered(index)) {
    gtavi_wgive_finish(m, GTAVI_WGIVE_R_NOT_COVERED, 0);
    return;
  }
  if (gtavi_ret_bool(GTAVI_CALL0(m, PLAYER_IN_MISSION_INVENTORY, GTAVI_PLAIN)) ||
      gtavi_ret_bool(GTAVI_CALL0(m, MISSION_INVENTORY_PENDING, GTAVI_PLAIN))) {
    gtavi_wgive_finish(m, GTAVI_WGIVE_R_MISSION, 0);
    return;
  }
  const uint32_t inv =
      (uint32_t)GTAVI_ECALL0(m, INVENTORY_GET_INVENTORY_ID_FROM_PED, h, GTAVI_PLAIN);
  m->wgive_inv = inv;
  if (gtavi_wgive_mission_inv(inv)) {
    gtavi_wgive_finish(m, GTAVI_WGIVE_R_MISSION, 0);
    return;
  }
  if (!gtavi_wgive_char_inv(inv) ||
      !gtavi_ret_bool(GTAVI_CALL1(m, INVENTORY_IS_CHARACTER, GTAVI_PLAIN, inv))) {
    gtavi_wgive_finish(m, GTAVI_WGIVE_R_CHARACTER, 0);
    return;
  }
  if (gtavi_ret_bool(GTAVI_CALL1(m, INVENTORY_IS_MISSION, GTAVI_PLAIN, inv))) {
    gtavi_wgive_finish(m, GTAVI_WGIVE_R_MISSION, 0);
    return;
  }
  if (!gtavi_ret_bool(GTAVI_CALL2(m, ITEMDATABASE_IS_KEY_VALID, GTAVI_PLAIN, spec, 0))) {
    gtavi_wgive_finish(m, GTAVI_WGIVE_R_NOT_IN_BUILD, 0);
    return;
  }
  const uint32_t pathset = gtavi_wgive_pathset(m, spec);
  m->wgive_pathset = pathset;
  if (!gtavi_pathset_ok(pathset)) {
    gtavi_wgive_finish(m, GTAVI_WGIVE_R_NOT_IN_BUILD, 0);
    return;
  }
  if (!gtavi_wgive_container(m, inv)) {
    gtavi_wgive_finish(m, GTAVI_WGIVE_R_NO_CONTAINER, 0);
    return;
  }
  m->wgive_has_before = gtavi_has_spec(m, h, spec);
  m->wgive_owned_before = gtavi_wgive_owned_slot(m, inv, spec, &m->wgive_owned_n_before);
  m->wgive_count_before = gtavi_wgive_count(m, inv, spec);
  if (m->wgive_has_before) {
    if (m->wgive_generation == m->wgive_scan_generation) {
      gtavi_wgive_bit_set(m->wgive_held, index, 1);
      gtavi_wgive_bit_set(m->wgive_scanned, index, 1);
    }
    gtavi_wgive_finish(m, GTAVI_WGIVE_R_OWNED, 0);
    return;
  }
  if (m->wgive_owned_before == 1) {  // owned, not with you: never a second record
    gtavi_wgive_finish(m, GTAVI_WGIVE_R_OWNED_STORED, 0);
    return;
  }
  if (m->wgive_owned_before < 0) {
    gtavi_wgive_finish(m, GTAVI_WGIVE_R_NO_CONTAINER, 0);  // cannot rule out a duplicate
    return;
  }
  if (m->wgive_count_before > 0) {
    gtavi_wgive_finish(m, GTAVI_WGIVE_R_ELSEWHERE, 0);  // a record outside the owned slot
    return;
  }
  gtavi_wgive_build_op(m, spec, pathset);
  m->wgive_op_addr = (uint64_t)(uintptr_t)m->wgive_op;
  m->wgive_calls++;
  m->wgive_ret = gtavi_inv_add_op_submit(m, inv, m->wgive_op, &m->wgive_fail_value);
  if ((uint32_t)m->wgive_ret == m->wgive_fail_value) {
    gtavi_wgive_finish(m, GTAVI_WGIVE_R_REFUSED, 1);
    return;
  }
  m->wgive_state = GTAVI_WGIVE_VERIFY;  // the apply is asynchronous: read from the next frame
  m->wgive_wait = GTAVI_WGIVE_VERIFY_FRAMES;
}

// One frame of reading the give back.
// - HAS_PED_GOT_WEAPON says yes: DONE, the weapon is with you, and its ammo is topped up.
// - Only the record is there: keep reading to the end of the window, since the carried state may
//   follow the record; then STORED, added but not with you, no ammo.
// - Another CPed: CHANGED. Neither until the end of the window: TIMEOUT, with no retry, because the
//   give may still land late.
// - A null ped (loading) only uses up the window.
static void gtavi_wgive_verify(gtavi_worker_mem* m) {
  const uint64_t ped = m->played_identity.observed.ped;
  m->wgive_frames++;
  if (ped && m->wgive_generation != gtavi_weapon_player_generation(m)) {
    gtavi_wgive_finish(m, GTAVI_WGIVE_R_CHANGED, 1);
    return;
  }
  if (ped) {
    const uint64_t* h = m->played_identity.observed.h;
    m->wgive_has_after = gtavi_has_spec(m, h, m->wgive_spec);
    m->wgive_owned_after =
        gtavi_wgive_owned_slot(m, m->wgive_inv, m->wgive_spec, &m->wgive_owned_n_after);
    m->wgive_count_after = gtavi_wgive_count(m, m->wgive_inv, m->wgive_spec);
    if (m->wgive_has_after) {
      const int32_t index = gtavi_wgive_index_of(m->wgive_spec);
      if (index >= 0 && m->wgive_generation == m->wgive_scan_generation) {
        gtavi_wgive_bit_set(m->wgive_held, index, 1);
        gtavi_wgive_bit_set(m->wgive_scanned, index, 1);
      }
      gtavi_wgive_finish(m, GTAVI_WGIVE_R_DONE, 1);
      if (m->release_outcomes[GTAVI_RELEASE_ID_GIVE_WEAPON] != GTAVI_RELEASE_WAITING) {
        gtavi_feature_refill_ammo(0, 0, m);
        m->wgive_ammo++;
      }
      return;
    }
  }
  if (m->wgive_wait) {
    m->wgive_wait--;
  }
  if (!m->wgive_wait) {
    gtavi_wgive_finish(m, m->wgive_owned_after == 1 ? GTAVI_WGIVE_R_STORED : GTAVI_WGIVE_R_TIMEOUT,
                       1);
  }
}

// The "already owned" and item-database hints (menu open only). A new pass starts at once for
// another character, then at most once per GTAVI_WGIVE_SCAN_PERIOD frames; the inventory id is read
// first.
#define GTAVI_WGIVE_SCAN_PERIOD 30u
static void gtavi_wgive_scan(gtavi_worker_mem* m) {
  const uint64_t ped = gtavi_player_ped_ptr(m);
  // A loaded save can put another character at the same address.
  const uint64_t who = gtavi_weapon_player_generation(m);
  if (who != m->wgive_scan_generation) {
    for (unsigned w = 0; w < GTAVI_WGIVE_BITS; ++w) {
      m->wgive_scanned[w] = 0;
      m->wgive_held[w] = 0;
    }
    m->wgive_scan_ped = ped;
    m->wgive_scan_generation = who;
    m->wgive_scan_inv = 0;
    m->wgive_scan_cursor = 0;
  }
  const int32_t n = gtavi_wgive_entry_count();
  uint64_t h[2];
  if (!who || !m->core.state.open || m->release_all || n <= 0 || !gtavi_wgive_natives(m)) {
    return;
  }
  if (m->wgive_scan_cursor == 0 && m->wgive_scan_inv &&
      m->tick_count % GTAVI_WGIVE_SCAN_PERIOD != 0) {
    return;
  }
  if (!gtavi_player_handle(m, h)) {
    return;
  }
  if (m->wgive_scan_cursor == 0) {
    m->wgive_scan_inv =
        (uint32_t)GTAVI_ECALL0(m, INVENTORY_GET_INVENTORY_ID_FROM_PED, h, GTAVI_PLAIN);
  }
  for (int k = 0; k < GTAVI_AMMO_SPECS_PER_FRAME && (int32_t)m->wgive_scan_cursor < n;) {
    const int32_t i = (int32_t)m->wgive_scan_cursor++;
    if (!gtavi_wgive_covered(i)) {
      continue;
    }
    ++k;
    const uint32_t spec = gtavi_weapon_entries[i].id;
    if (!gtavi_wgive_bit(m->wgive_dbchecked, i)) {
      const int ok =
          gtavi_ret_bool(GTAVI_CALL2(m, ITEMDATABASE_IS_KEY_VALID, GTAVI_PLAIN, spec, 0)) &&
          gtavi_pathset_ok(gtavi_wgive_pathset(m, spec));
      gtavi_wgive_bit_set(m->wgive_dbok, i, ok);
      gtavi_wgive_bit_set(m->wgive_dbchecked, i, 1);
    }
    gtavi_wgive_bit_set(m->wgive_held, i, gtavi_has_spec(m, h, spec));
    gtavi_wgive_bit_set(m->wgive_scanned, i, 1);
  }
  if ((int32_t)m->wgive_scan_cursor >= n) {
    m->wgive_scan_cursor = 0;
    m->wgive_scan_passes++;
  }
}

// --- Weapon Browser state card (gtavi_weapon_state). Read only; the owned reading reuses the
// give's container and owned-slot reads, so it waits while a give runs (those fields are the
// give's). ---
static void gtavi_wst_reset(gtavi_worker_mem* m) {
  // The Add warning belongs to this card reading and player.
  if (m->wgi_result == GTAVI_WGI_R_ADD_MISSING) m->wgi_tick = 0;
  m->wst_owned = -1;
  m->wst_located = -1;
  m->wst_with_you = -1;
  m->wst_on_wheel = -1;
  m->wst_ready = 0;
  m->wst_next = m->tick_count;
  m->wst_gen++;
}

static int8_t gtavi_wst_owned(gtavi_worker_mem* m, const uint64_t h[2], uint32_t spec) {
  if (gtavi_wgive_busy(m)) {
    return m->wst_owned;
  }
  if (!GTAVI_NAT(m, INVENTORY_GET_INVENTORY_ID_FROM_PED) || !GTAVI_NAT(m, INVENTORY_IS_CHARACTER) ||
      !GTAVI_NAT(m, INVENTORY_IS_MISSION) || !GTAVI_NAT(m, INVENTORY_GET_ROOT_GUID) ||
      !GTAVI_NAT(m, INVENTORY_GET_ITEM) || !GTAVI_NAT(m, INVENTORY_CHILDREN_IN_SLOT_COUNT) ||
      !GTAVI_NAT(m, INVENTORY_ITEM_IN_SLOT)) {
    return -1;
  }
  const uint32_t inv =
      (uint32_t)GTAVI_ECALL0(m, INVENTORY_GET_INVENTORY_ID_FROM_PED, h, GTAVI_PLAIN);
  if (gtavi_wgive_mission_inv(inv) || !gtavi_wgive_char_inv(inv) ||
      !gtavi_ret_bool(GTAVI_CALL1(m, INVENTORY_IS_CHARACTER, GTAVI_PLAIN, inv)) ||
      gtavi_ret_bool(GTAVI_CALL1(m, INVENTORY_IS_MISSION, GTAVI_PLAIN, inv)) ||
      !gtavi_wgive_container(m, inv)) {
    return -1;
  }
  uint32_t n = 0;
  return (int8_t)gtavi_wgive_owned_slot(m, inv, spec, &n);
}

static int gtavi_wst_idle(const gtavi_worker_mem* m) {
  return !m->wst_ask_tick || m->tick_count - m->wst_ask_tick > GTAVI_NP_ASK_TICKS;
}

static int gtavi_wst_current(const gtavi_worker_mem* m) {
  return m->wst_idgen && m->wst_idgen == gtavi_weapon_player_generation(m) && !gtavi_wst_idle(m);
}

static int gtavi_wst_sync(gtavi_worker_mem* m) {
  const uint64_t id = gtavi_weapon_player_generation(m);
  if (id != m->wst_idgen) {
    m->wst_idgen = id;
    gtavi_wst_reset(m);
  }
  return id != 0;
}

GTAVI_SHARED void gtavi_worker_wstate(gtavi_worker_mem* m) {
  if (!m->wst_slot || gtavi_wst_idle(m)) {
    return;
  }
  if (!gtavi_wst_sync(m) || m->release_all || (int32_t)(m->tick_count - m->wst_next) < 0) {
    return;
  }
  const uint64_t* const h = m->played_identity.observed.h;
  m->wst_next = m->tick_count + GTAVI_WS_PERIOD;
  const uint32_t spec = gtavi_weapon_entries[m->wst_slot - 1u].id;
  const int8_t with_you = (int8_t)gtavi_has_spec(m, h, spec);
  const int8_t owned = gtavi_wst_owned(m, h, spec);
  if (m->wgi_result == GTAVI_WGI_R_ADD_MISSING && m->wgi_spec == spec &&
      (with_you || (!gtavi_wgive_busy(m) && owned != 0))) {
    m->wgi_tick = 0;
  }
  if (!m->wst_ready || with_you != m->wst_with_you || owned != m->wst_owned) {
    m->wst_gen++;
  }
  m->wst_with_you = with_you;
  m->wst_owned = owned;
  m->wst_ready = 1;
  m->wst_samples++;
}

int gtavi_weapon_state(void* user, int32_t entry, gtavi_weapon_state_info* out) {
  gtavi_worker_mem* m = (gtavi_worker_mem*)user;
  if (out) {
    out->owned = -1;
    out->located = -1;
    out->with_you = -1;
    out->on_wheel = -1;
    out->gen = m ? m->wst_gen : 0u;
  }
  if (!m || entry < 0 || entry >= gtavi_wgive_entry_count() || !gtavi_weapon_entries[entry].id ||
      !GTAVI_NAT(m, HAS_PED_GOT_WEAPON) || !GTAVI_NAT(m, GET_PLAYER_PED)) {
    return -1;
  }
  if (m->wst_ask_tick && gtavi_wst_idle(m)) {
    gtavi_wst_reset(m);
  }
  const int synced = gtavi_wst_sync(m);
  m->wst_ask_tick = m->tick_count ? m->tick_count : 1u;
  if (m->wst_slot != (uint32_t)entry + 1u) {
    m->wst_slot = (uint32_t)entry + 1u;
    gtavi_wst_reset(m);
  }
  if (out) {
    out->gen = m->wst_gen;
  }
  if (!synced || !m->wst_ready) {
    return 0;
  }
  if (out) {
    out->owned = m->wst_owned;
    out->located = m->wst_located;
    out->with_you = m->wst_with_you;
    out->on_wheel = m->wst_on_wheel;
  }
  return 1;
}

int gtavi_weapon_owned_peek(const void* user, int32_t entry) {
  const gtavi_worker_mem* m = (const gtavi_worker_mem*)user;
  if (!m || entry < 0 || m->wst_slot != (uint32_t)entry + 1u || !m->wst_ready ||
      !gtavi_wst_current(m)) {
    return -1;
  }
  return m->wst_owned;
}

// --- Weapon Browser "with you" scan (gtavi_weapon_carried) and Equip (gtavi_weapon_equip_*). ---
static int gtavi_wsc_natives(const gtavi_worker_mem* m) {
  return GTAVI_NAT(m, HAS_PED_GOT_WEAPON) && GTAVI_NAT(m, GET_CURRENT_PED_WEAPON) &&
         GTAVI_NAT(m, GET_PLAYER_PED);
}

static void gtavi_wsc_reset(gtavi_worker_mem* m) {
  for (uint32_t k = 0; k < GTAVI_WGIVE_BITS; ++k) {
    m->wsc_known[k] = 0;
    m->wsc_has[k] = 0;
  }
  m->wsc_cursor = 0;
  m->wsc_next = m->tick_count;
  m->wsc_hand_next = m->tick_count;
  m->wsc_hand_known = 0;
  m->wsc_hand = 0;
  m->wsc_gen++;
}

// The weapon GET_CURRENT_PED_WEAPON(ped, &spec, 0, 0) reports in hand, or 0 for "unknown". Neither
// a 0 return nor a 1 with spec 0 means empty hands: the first is an early refusal that leaves the
// output untouched, the second means part of the item's key is zero. The output starts as a
// sentinel so that an old value cannot pass for an answer.
#define GTAVI_WSC_HAND_SENTINEL 0xffffffffffffffffull
GTAVI_SHARED uint32_t gtavi_wsc_read_hand(gtavi_worker_mem* m, const uint64_t h[2]) {
  uint64_t spec = GTAVI_WSC_HAND_SENTINEL;
  if (!gtavi_ret_bool(
          GTAVI_ECALL3(m, GET_CURRENT_PED_WEAPON, h, GTAVI_PLAIN, gtavi_ptr_cell(&spec), 0u, 0u)) ||
      spec == GTAVI_WSC_HAND_SENTINEL) {
    return 0;
  }
  return (uint32_t)spec;
}

GTAVI_SHARED uint64_t gtavi_weapon_player_generation(const gtavi_worker_mem* m) {
  return m->played_identity.coherent ? m->played_identity.generation : 0;
}

// The scan runs only while something asks. Readings left over from before a gap that stopped it
// are stale, so the first ask after the gap discards them rather than answer from them.
static int gtavi_wsc_idle(const gtavi_worker_mem* m) {
  return !m->wsc_ask_tick || m->tick_count - m->wsc_ask_tick > GTAVI_NP_ASK_TICKS;
}

// Which character is played is sampled before input. So on the tick another character is played,
// the first reader still finds the readings of the one before; they are dropped here, before
// anything reads them. While the player cannot be verified (no handle, or it does not resolve to
// the pointer) nothing is read, and the first pass afterwards starts fresh. 0 = unverified.
static int gtavi_wsc_sync(gtavi_worker_mem* m) {
  if (!m->played_identity.coherent) {
    if (m->wsc_ped) {
      m->wsc_ped = 0;
      m->wsc_h[0] = m->wsc_h[1] = 0;
      gtavi_wsc_reset(m);
    }
    return 0;
  }
  const uint64_t id = m->played_identity.generation;
  if (id != m->wsc_idgen || !m->wsc_ped) {
    const gtavi_applied_ped* const who = &m->played_identity.observed;
    m->wsc_ped = who->ped;
    m->wsc_h[0] = who->h[0];
    m->wsc_h[1] = who->h[1];
    gtavi_wsc_reset(m);
    m->wsc_idgen = id;
  }
  return 1;
}

GTAVI_SHARED void gtavi_worker_wscan(gtavi_worker_mem* m) {
  if (gtavi_wsc_idle(m) || m->release_all || !gtavi_wsc_natives(m)) {
    return;
  }
  if (!gtavi_wsc_sync(m)) {
    return;
  }
  const uint64_t* h = m->wsc_h;
  if ((int32_t)(m->tick_count - m->wsc_hand_next) >= 0) {
    const uint32_t hand = gtavi_wsc_read_hand(m, h);  // 0: no usable answer this time
    if (m->wsc_hand_known != (hand != 0) || hand != m->wsc_hand) {
      m->wsc_gen++;
    }
    m->wsc_hand = hand;
    m->wsc_hand_known = hand != 0;
    m->wsc_hand_next = m->tick_count + GTAVI_WSC_HAND_PERIOD;
  }
  if ((int32_t)(m->tick_count - m->wsc_next) < 0) {
    return;
  }
  const int32_t n = gtavi_wgive_entry_count();
  for (uint32_t k = 0; k < GTAVI_WSC_PER_TICK && (int32_t)m->wsc_cursor < n; ++k) {
    const int32_t i = (int32_t)m->wsc_cursor++;
    const int has = gtavi_has_spec(m, h, gtavi_weapon_entries[i].id);
    if (!gtavi_wgive_bit(m->wsc_known, i) || gtavi_wgive_bit(m->wsc_has, i) != has) {
      m->wsc_gen++;
    }
    gtavi_wgive_bit_set(m->wsc_has, i, has);
    gtavi_wgive_bit_set(m->wsc_known, i, 1);
  }
  if ((int32_t)m->wsc_cursor >= n) {
    m->wsc_cursor = 0;
    m->wsc_passes++;
    m->wsc_next = m->tick_count + GTAVI_WSC_REST;
  }
}

static int gtavi_wsc_ask(gtavi_worker_mem* m) {
  if (!m || !gtavi_wsc_natives(m)) {
    return 0;
  }
  if (m->wsc_ask_tick && gtavi_wsc_idle(m)) {
    gtavi_wsc_reset(m);
  }
  gtavi_wsc_sync(m);
  m->wsc_ask_tick = m->tick_count ? m->tick_count : 1u;
  return 1;
}

void gtavi_weapon_scan_restart(void* user) {
  gtavi_worker_mem* m = (gtavi_worker_mem*)user;
  if (gtavi_wsc_ask(m)) {
    gtavi_wsc_reset(m);
  }
}

int gtavi_weapon_carried(void* user, int32_t entry) {
  gtavi_worker_mem* m = (gtavi_worker_mem*)user;
  if (!gtavi_wsc_ask(m) || entry < 0 || entry >= gtavi_wgive_entry_count() || !m->wsc_ped ||
      !gtavi_wgive_bit(m->wsc_known, entry)) {
    return -1;
  }
  return gtavi_wgive_bit(m->wsc_has, entry);
}

int gtavi_weapon_in_hand(void* user, uint32_t* spec) {
  gtavi_worker_mem* m = (gtavi_worker_mem*)user;
  if (spec) {
    *spec = 0;
  }
  if (!gtavi_wsc_ask(m)) {
    return -1;
  }
  if (!m->wsc_ped || !m->wsc_hand_known) {
    return 0;
  }
  if (spec) {
    *spec = m->wsc_hand;
  }
  return 1;
}

uint32_t gtavi_weapon_scan_known(const void* user, uint32_t* gen) {
  const gtavi_worker_mem* m = (const gtavi_worker_mem*)user;
  if (gen) {
    *gen = m ? m->wsc_gen : 0u;
  }
  uint32_t n = 0;
  if (!m || !m->wsc_ped || gtavi_weapon_player_generation(m) != m->wsc_idgen) {
    return 0;
  }
  for (int32_t i = 0; i < gtavi_wgive_entry_count(); ++i) {
    n += (uint32_t)gtavi_wgive_bit(m->wsc_known, i);
  }
  return n;
}

static void gtavi_weq_end(gtavi_worker_mem* m, int32_t r) {
  m->weq_frames = 0;
  m->weq_result = r;
  m->weq_tick = m->tick_count;
}

int gtavi_weapon_equip_request(void* user, int32_t entry) {
  gtavi_worker_mem* m = (gtavi_worker_mem*)user;
  if (!m || m->release_all || m->weq_req || m->weq_frames || entry < 0 ||
      entry >= gtavi_wgive_entry_count() || !gtavi_weapon_entries[entry].id) {
    return 0;
  }
  m->weq_req = gtavi_weapon_entries[entry].id;
  m->weq_spec = m->weq_req;
  m->weq_result = GTAVI_WEQ_R_NONE;
  return 1;
}

uint32_t gtavi_weapon_equip_busy(const void* user) {
  const gtavi_worker_mem* m = (const gtavi_worker_mem*)user;
  return (m && (m->weq_req || m->weq_frames)) ? m->weq_spec : 0u;
}

GTAVI_SHARED void gtavi_worker_wequip(gtavi_worker_mem* m) {
  if (m->release_all) {
    if (m->weq_req || m->weq_frames) {
      m->weq_req = 0;
      gtavi_weq_end(m, GTAVI_WEQ_R_STOPPED);
    }
    return;
  }
  const uint32_t req = m->weq_req;
  m->weq_req = 0;
  if (!req && !m->weq_frames) {
    return;
  }
  const uint64_t* h = m->played_identity.observed.h;
  const uint64_t ped = m->played_identity.observed.ped;
  const int ready =
      gtavi_wsc_natives(m) && GTAVI_NAT(m, SET_CURRENT_PED_WEAPON) && m->played_identity.coherent;
  if (m->weq_frames) {
    if (!ready || ped != m->weq_ped || h[0] != m->weq_h[0] || h[1] != m->weq_h[1]) {
      gtavi_weq_end(m, ready ? GTAVI_WEQ_R_CHARACTER : GTAVI_WEQ_R_UNAVAILABLE);
    } else if (gtavi_wsc_read_hand(m, h) == m->weq_spec) {  // exactly that spec, never a 0
      gtavi_weq_end(m, GTAVI_WEQ_R_DONE);
    } else if (--m->weq_frames == 0) {
      gtavi_weq_end(m, GTAVI_WEQ_R_UNCONFIRMED);
    }
    return;
  }
  if (!ready) {
    gtavi_weq_end(m, GTAVI_WEQ_R_UNAVAILABLE);
    return;
  }
  if (gtavi_wsc_read_hand(m, h) == req) {
    gtavi_weq_end(m, GTAVI_WEQ_R_ALREADY);
    return;
  }
  if (!gtavi_has_spec(m, h, req)) {  // fresh, whatever the scan last read
    gtavi_weq_end(m, GTAVI_WEQ_R_NOT_WITH_YOU);
    return;
  }
  // SET_CURRENT_PED_WEAPON(ped, spec, 0, 0, 0, 0, 4): stock's dominant form (1,819 calls, cell 7
  // always 4); pinned, as this wrapper requires.
  uint64_t* const a = m->world_call.args;
  a[0] = h[0];
  a[1] = h[1];
  a[2] = req;
  a[3] = a[4] = a[5] = a[6] = 0;
  a[7] = 4;
  gtavi_invoke(m, GTAVI_N_SET_CURRENT_PED_WEAPON, 8, GTAVI_PINNED);
  m->weq_sends++;
  m->weq_spec = req;
  m->weq_ped = ped;
  m->weq_h[0] = h[0];
  m->weq_h[1] = h[1];
  m->weq_frames = GTAVI_WEQ_VERIFY_FRAMES;
  m->weq_result = GTAVI_WEQ_R_PENDING;
  m->weq_tick = m->tick_count;
}

void gtavi_weapon_equip_op(const void* user, uint32_t entry_id, gtavi_op_state* out) {
  const gtavi_worker_mem* m = (const gtavi_worker_mem*)user;
  gtavi_op_clear(out);
  if (!m || !entry_id || entry_id != m->weq_spec) {
    return;
  }
  if (m->weq_req) {
    out->status = GTAVI_STATUS_PENDING;
    return;
  }
  const int32_t r = m->weq_result;
  if (r == GTAVI_WEQ_R_NONE || (r != GTAVI_WEQ_R_PENDING && !gtavi_recent(m, m->weq_tick))) {
    return;
  }
  static const struct {
    int32_t status;
    const char* text;
  } k[] = {
      {GTAVI_STATUS_NONE, 0},
      {GTAVI_STATUS_PENDING, "Equipping"},
      {GTAVI_STATUS_DONE, "In your hands"},
      {GTAVI_STATUS_DONE, "Already in your hands"},
      {GTAVI_STATUS_FAILED, "Not in your inventory"},
      {GTAVI_STATUS_FAILED, "The switch did not show"},
      {GTAVI_STATUS_CANCELLED, "Character changed"},
      {GTAVI_STATUS_FAILED, "Not available right now"},
      {GTAVI_STATUS_CANCELLED, "Stopped"},
  };
  _Static_assert(sizeof(k) / sizeof(k[0]) == GTAVI_WEQ_R_STOPPED + 1, "a state per result");
  if (r >= 0 && r <= GTAVI_WEQ_R_STOPPED) {
    out->status = k[r].status;
    out->text = k[r].text;
  }
}

// --- Give into the inventory (weapons.h GTAVI_WGI_*). ---

GTAVI_SHARED int gtavi_wgi_natives(const gtavi_worker_mem* m) {
  return GTAVI_NAT(m, INVENTORY_RETRIEVE_WEAPON) && GTAVI_NAT(m, INVENTORY_WEAPON_HAS_ROOM) &&
         GTAVI_NAT(m, HAS_PED_GOT_WEAPON) && GTAVI_NAT(m, GET_PLAYER_PED) &&
         GTAVI_NAT(m, INVENTORY_GET_INVENTORY_ID_FROM_PED) &&
         GTAVI_NAT(m, INVENTORY_IS_CHARACTER) && GTAVI_NAT(m, INVENTORY_IS_MISSION) &&
         GTAVI_NAT(m, PLAYER_IN_MISSION_INVENTORY) && GTAVI_NAT(m, MISSION_INVENTORY_PENDING) &&
         GTAVI_NAT(m, INVENTORY_GET_ROOT_GUID) && GTAVI_NAT(m, INVENTORY_GET_ITEM) &&
         GTAVI_NAT(m, INVENTORY_CHILDREN_IN_SLOT_COUNT) && GTAVI_NAT(m, INVENTORY_ITEM_IN_SLOT) &&
         m->player_ped_global;
}

static void gtavi_wgi_end(gtavi_worker_mem* m, int32_t r) {
  if (m->wgi_all_state == GTAVI_WGI_ALL_CANCELLED && m->wgi_all_sent) {
    const uint32_t child = m->wgi_all_next - 1u;
    if (child < m->wgi_list_n && child < GTAVI_WGI_LIST_MAX) {
      m->wgi_list_r[child] = r;
    }
    m->wgi_all_done++;
    m->wgi_all_ok += r == GTAVI_WGI_R_VERIFIED;
    m->wgi_all_sent = 0;
  }
  m->wgi_state = GTAVI_WGI_IDLE;
  m->wgi_frames = 0;
  m->wgi_result = r;
  m->wgi_tick = m->tick_count;
}

static void gtavi_wgi_request(gtavi_worker_mem* m, uint32_t spec, int allow_give) {
  m->wgi_allow_give = allow_give;
  m->wgi_req = spec;
  m->wgi_spec = spec;
  m->wgi_result = GTAVI_WGI_R_NONE;
}

void gtavi_feature_weapon_give_inventory(void* user, int32_t value, int allow_give) {
  gtavi_worker_mem* m = (gtavi_worker_mem*)user;
  if (!m || m->release_all || value < 0 || value >= gtavi_wgive_entry_count() ||
      !gtavi_weapon_entries[value].id) {
    return;
  }
  const uint32_t spec = gtavi_weapon_entries[value].id;
  if (!m->wgi_enabled) {  // a build without the arm: reported, nothing asked of the game
    m->wgi_spec = spec;
    gtavi_wgi_end(m, GTAVI_WGI_R_UNAVAILABLE);
    return;
  }
  if (m->wgi_req || m->wgi_state != GTAVI_WGI_IDLE || m->wgi_all_state == GTAVI_WGI_ALL_RUNNING) {
    m->wgi_busy++;
    m->wgi_busy_spec = spec;
    m->wgi_busy_tick = m->tick_count;
    return;
  }
  gtavi_wgi_request(m, spec, allow_give);
}

int32_t gtavi_weapon_give_inventory_result(const void* user, uint32_t entry_id) {
  const gtavi_worker_mem* m = (const gtavi_worker_mem*)user;
  if (!m || !entry_id) {
    return GTAVI_WGI_R_NONE;
  }
  if (entry_id == m->wgi_spec) {
    if (m->wgi_req || m->wgi_state != GTAVI_WGI_IDLE) {
      return GTAVI_WGI_R_PENDING;
    }
    if (m->wgi_result == GTAVI_WGI_R_ADD_MISSING && !gtavi_wst_current(m)) {
      return GTAVI_WGI_R_NONE;
    }
    if (m->wgi_result != GTAVI_WGI_R_NONE && gtavi_recent(m, m->wgi_tick)) {
      return m->wgi_result;
    }
  }
  return entry_id == m->wgi_busy_spec && gtavi_recent(m, m->wgi_busy_tick) ? GTAVI_WGI_R_BUSY
                                                                           : GTAVI_WGI_R_NONE;
}

// The owned-slot records keyed `spec`: how many, or -1 when the slot is not readable. The first
// one's GUID is copied to `guid` (when given) before the next read reuses the info buffer: the
// four words in the walk's order, which is the order the retrieve reads.
GTAVI_SHARED int gtavi_wgi_find(gtavi_worker_mem* m, uint32_t inv, uint32_t spec, uint32_t* guid) {
  const uint32_t n = gtavi_inv_children(m, inv, m->wgive_wc_guid, GTAVI_SLOT_OWNED_WEAPONS);
  if (n > GTAVI_WGIVE_OWNED_MAX) {
    return -1;
  }
  int found = 0;
  for (uint32_t i = 0; i < n; ++i) {
    if (!gtavi_inv_item_in_slot(m, inv, m->wgive_wc_guid, GTAVI_SLOT_OWNED_WEAPONS, i)) {
      return -1;
    }
    if (m->inv_info[GTAVI_INV_INFO_KEY] == spec && !found++ && guid) {
      gtavi_guid_copy(guid, &m->inv_info[GTAVI_INV_INFO_GUID]);
    }
  }
  return found;
}

// The record wgi_guid names is still that weapon, in the owned slot of the weapon container. A
// GUID the retrieve cannot find makes it write actor state, and the room native's 0 means "no
// room" only for a record that exists.
GTAVI_SHARED int gtavi_wgi_record_is(gtavi_worker_mem* m, uint32_t inv, const uint32_t guid[4],
                                     uint32_t spec) {
  if (!gtavi_inv_get_item(m, inv, guid) || m->inv_info[GTAVI_INV_INFO_KEY] != spec ||
      m->inv_info[GTAVI_INV_INFO_SLOT] != GTAVI_SLOT_OWNED_WEAPONS) {
    return 0;
  }
  for (uint32_t i = 0; i < 4u; ++i) {
    if (m->inv_info[GTAVI_INV_INFO_PARENT + i] != m->wgive_wc_guid[i]) {
      return 0;
    }
  }
  return 1;
}

static int gtavi_wgi_confirmed(gtavi_worker_mem* m, uint32_t inv, uint32_t spec) {
  return gtavi_wgi_record_is(m, inv, m->wgi_guid, spec);
}

// The player's character inventory with its weapon container read (wgive_wc_guid): 1 and the id
// in *inv, or 0 while a mission inventory is in use or pending, for another kind of inventory, or
// without the container.
GTAVI_SHARED int gtavi_wgi_open(gtavi_worker_mem* m, const uint64_t h[2], uint32_t* inv) {
  if (gtavi_ret_bool(GTAVI_CALL0(m, PLAYER_IN_MISSION_INVENTORY, GTAVI_PLAIN)) ||
      gtavi_ret_bool(GTAVI_CALL0(m, MISSION_INVENTORY_PENDING, GTAVI_PLAIN))) {
    return 0;
  }
  *inv = (uint32_t)GTAVI_ECALL0(m, INVENTORY_GET_INVENTORY_ID_FROM_PED, h, GTAVI_PLAIN);
  return gtavi_wgive_char_inv(*inv) &&
         gtavi_ret_bool(GTAVI_CALL1(m, INVENTORY_IS_CHARACTER, GTAVI_PLAIN, *inv)) &&
         !gtavi_ret_bool(GTAVI_CALL1(m, INVENTORY_IS_MISSION, GTAVI_PLAIN, *inv)) &&
         gtavi_wgive_container(m, *inv);
}

// A carried weapon can be borrowed. Give needs an owned record even on a late HAS readback.
static void gtavi_wgi_carried(gtavi_worker_mem* m, const uint64_t h[2], int32_t result) {
  if (m->wgi_allow_give) {
    uint32_t inv;
    const int n = !gtavi_wgive_busy(m) && gtavi_wgi_open(m, h, &inv)
                      ? gtavi_wgi_find(m, inv, m->wgi_spec, 0)
                      : -1;
    if (n != 1) {
      result = n == 0 ? GTAVI_WGI_R_CARRIED_ONLY : GTAVI_WGI_R_UNAVAILABLE;
    }
  }
  gtavi_wgi_end(m, result);
}

// One frame, from the HAS reading to the retrieve. `given`: the give has run for this request, so
// a missing record is final. The retrieve is never sent in the frame of the give's submit: the
// give reads back for frames before it finishes.
static void gtavi_wgi_run(gtavi_worker_mem* m, const uint64_t h[2], int given) {
  const uint32_t spec = m->wgi_spec;
  if (gtavi_has_spec(m, h, spec)) {
    gtavi_wgi_carried(m, h, given ? GTAVI_WGI_R_GIVEN : GTAVI_WGI_R_ALREADY);
    return;
  }
  if (gtavi_wgive_busy(m)) {  // the container reads below are the give's while it runs
    gtavi_wgi_end(m, GTAVI_WGI_R_BUSY);
    return;
  }
  if (!gtavi_wgi_open(m, h, &m->wgi_inv)) {
    gtavi_wgi_end(m, GTAVI_WGI_R_UNAVAILABLE);
    return;
  }
  const uint32_t inv = m->wgi_inv;
  const int n = gtavi_wgi_find(m, inv, spec, m->wgi_guid);
  if (n == 0) {
    if (!m->wgi_allow_give) {
      const int can_give = m->wgive_enabled && gtavi_wgive_covered(gtavi_wgive_index_of(spec));
      gtavi_wgi_end(m,
                    !m->wgi_all_sent && can_give ? GTAVI_WGI_R_ADD_MISSING : GTAVI_WGI_R_NO_RECORD);
      return;
    }
    if (given || !gtavi_wgive_request_entry(m, gtavi_wgive_index_of(spec))) {
      gtavi_wgi_end(m, GTAVI_WGI_R_NO_RECORD);
      return;
    }
    m->wgi_gives++;
    m->wgi_state = GTAVI_WGI_GIVE;
    m->wgi_frames = GTAVI_WGIVE_VERIFY_FRAMES + 4u;  // the give ends itself well inside this
    m->wgi_result = GTAVI_WGI_R_PENDING;
    return;
  }
  if (n != 1 || !gtavi_wgi_confirmed(m, inv, spec)) {
    gtavi_wgi_end(m, GTAVI_WGI_R_RECORD);
    return;
  }
  m->wgi_room = gtavi_ret_bool(
      GTAVI_ECALL1(m, INVENTORY_WEAPON_HAS_ROOM, h, GTAVI_PLAIN, gtavi_ptr_cell(m->wgi_guid)));
  if (!m->wgi_room) {
    gtavi_wgi_end(m, GTAVI_WGI_R_CLASS_FULL);
    return;
  }
  m->wgi_sends++;
  m->wgi_ret =
      GTAVI_CALL2(m, INVENTORY_RETRIEVE_WEAPON, GTAVI_PINNED, inv, gtavi_ptr_cell(m->wgi_guid));
  if (!(uint32_t)m->wgi_ret) {
    gtavi_wgi_end(m, GTAVI_WGI_R_REFUSED);
    return;
  }
  m->wgi_state = GTAVI_WGI_VERIFY;  // the edit is queued: read from the next frame
  m->wgi_frames = GTAVI_WGI_VERIFY_FRAMES;
  m->wgi_result = GTAVI_WGI_R_PENDING;
}

// --- Add all owned weapons (weapons.h GTAVI_WGI_ALL_*). ---

static void gtavi_wgi_all_set(gtavi_worker_mem* m, uint32_t state) {
  m->wgi_all_state = state;
  m->wgi_all_spec = 0;
  m->wgi_all_sent = 0;
  m->wgi_all_tick = m->tick_count ? m->tick_count : 1u;
}

// Stop cancels the unsubmitted entries. A retrieve already accepted by the game can finish its
// bounded readback after Stop, while retirement ends the readback too.
static void gtavi_wgi_all_cancel(gtavi_worker_mem* m, int32_t why) {
  if (m->wgi_all_state != GTAVI_WGI_ALL_RUNNING) {
    return;
  }
  const int reading = why == GTAVI_WGI_R_STOPPED && !m->release_all && m->wgi_all_sent &&
                      m->wgi_state == GTAVI_WGI_VERIFY;
  if (!reading && m->wgi_all_sent && (m->wgi_req || m->wgi_state != GTAVI_WGI_IDLE)) {
    m->wgi_req = 0;
    gtavi_wgi_end(m, why);
  }
  for (uint32_t k = 0; k < m->wgi_list_n && k < GTAVI_WGI_LIST_MAX; ++k) {
    if ((!reading || k + 1u != m->wgi_all_next) &&
        (m->wgi_list_r[k] == GTAVI_WGI_R_NONE || m->wgi_list_r[k] == GTAVI_WGI_R_PENDING)) {
      m->wgi_list_r[k] = why;
    }
  }
  m->wgi_all_last_fail = why;
  m->wgi_all_last_fail_spec = m->wgi_all_spec;
  gtavi_wgi_all_set(m, GTAVI_WGI_ALL_CANCELLED);
  m->wgi_all_sent = (uint32_t)reading;
}

int32_t gtavi_wgi_refusal(gtavi_worker_mem* m) {
  if (!m || m->release_all) {
    return GTAVI_WGI_R_STOPPED;
  }
  if (gtavi_player_in_mission_inventory(m)) {
    return GTAVI_WGI_R_MISSION;
  }
  const uint64_t* h = m->played_identity.observed.h;
  if (GTAVI_NAT(m, IS_PED_DEAD_OR_DYING) && m->played_identity.coherent &&
      gtavi_ret_bool(GTAVI_ECALL1(m, IS_PED_DEAD_OR_DYING, h, GTAVI_PLAIN, 1))) {
    return GTAVI_WGI_R_DEAD;
  }
  return GTAVI_WGI_R_NONE;
}

static int32_t gtavi_wgi_all_start(gtavi_worker_mem* m, uint32_t give) {
  if (m->wgi_all_state == GTAVI_WGI_ALL_RUNNING || m->wgi_req || m->wgi_state != GTAVI_WGI_IDLE) {
    m->wgi_all_busy++;
    return GTAVI_WGI_R_BUSY;
  }
  m->wgi_all_runs++;
  m->wgi_list_n = 0;
  m->wgi_all_next = 0;
  m->wgi_all_total = 0;
  m->wgi_all_done = 0;
  m->wgi_all_ok = 0;
  m->wgi_all_last_fail = GTAVI_WGI_R_NONE;
  m->wgi_all_last_fail_spec = 0;
  m->wgi_all_ped = 0;
  m->wgi_all_give = give;
  m->wgi_all_full = 0;
  m->wgi_all_unowned = 0;
  if (gtavi_player_in_mission_inventory(m)) {
    m->wgi_all_last_fail = GTAVI_WGI_R_MISSION;
    gtavi_wgi_all_set(m, GTAVI_WGI_ALL_CANCELLED);
    return GTAVI_WGI_R_MISSION;
  }
  gtavi_wgi_all_set(m, GTAVI_WGI_ALL_RUNNING);
  return GTAVI_WGI_R_NONE;
}

void gtavi_feature_weapon_give_inventory_all(int row, int32_t value, void* user) {
  (void)row;
  (void)value;
  gtavi_worker_mem* m = (gtavi_worker_mem*)user;
  if (m && !m->release_all && m->wgi_enabled) {
    (void)gtavi_wgi_all_start(m, 0);
  }
}

void gtavi_feature_weapon_give_all(int row, int32_t value, void* user) {
  (void)row;
  (void)value;
  gtavi_worker_mem* m = (gtavi_worker_mem*)user;
  if (m && !m->release_all && m->wgi_enabled && m->wgive_enabled) {
    (void)gtavi_wgi_all_start(m, 1);
  }
}

int32_t gtavi_weapon_add_list(void* user, const uint32_t* specs, uint32_t n) {
  gtavi_worker_mem* m = (gtavi_worker_mem*)user;
  if (!m || m->release_all || !m->wgi_enabled || !specs || n == 0 || n > GTAVI_WGI_LIST_MAX) {
    return GTAVI_WGI_R_UNAVAILABLE;
  }
  for (uint32_t i = 0; i < n; ++i) {
    for (uint32_t k = 0; k < i; ++k) {
      if (!specs[i] || specs[k] == specs[i]) {
        return GTAVI_WGI_R_UNAVAILABLE;
      }
    }
  }
  if (!specs[0]) {
    return GTAVI_WGI_R_UNAVAILABLE;
  }
  if (!gtavi_weapon_player_generation(m)) {
    return GTAVI_WGI_R_CHARACTER;
  }
  const int32_t r = gtavi_wgi_all_start(m, 0);
  if (r != GTAVI_WGI_R_NONE) {
    return r;
  }
  for (uint32_t i = 0; i < GTAVI_WGI_LIST_MAX; ++i) {
    m->wgi_list[i] = i < n ? specs[i] : 0;
    m->wgi_list_r[i] = GTAVI_WGI_R_NONE;
  }
  // The list can be queued after this tick's service. Never adopt the next tick's player.
  m->wgi_all_ped = m->played_identity.observed.ped;
  m->wgi_all_generation = m->played_identity.generation;
  m->wgi_all_model = m->player_model;
  m->wgi_list_n = n;
  return GTAVI_WGI_R_NONE;
}

int32_t gtavi_weapon_add_list_result(const void* user, uint32_t k) {
  const gtavi_worker_mem* m = (const gtavi_worker_mem*)user;
  return (m && k < m->wgi_list_n && k < GTAVI_WGI_LIST_MAX) ? m->wgi_list_r[k] : GTAVI_WGI_R_NONE;
}

int gtavi_weapon_give_all_mode(const void* user) {
  const gtavi_worker_mem* m = (const gtavi_worker_mem*)user;
  return m && m->wgi_all_give;
}

int32_t gtavi_weapon_give_inventory_all_state(const void* user, uint32_t* total, uint32_t* done,
                                              uint32_t* ok, int32_t* last_fail) {
  const gtavi_worker_mem* m = (const gtavi_worker_mem*)user;
  if (total) {
    *total = m ? m->wgi_all_total : 0;
  }
  if (done) {
    *done = m ? m->wgi_all_done : 0;
  }
  if (ok) {
    *ok = m ? m->wgi_all_ok : 0;
  }
  if (last_fail) {
    *last_fail = m ? m->wgi_all_last_fail : GTAVI_WGI_R_NONE;
  }
  if (!m || (m->wgi_all_state != GTAVI_WGI_ALL_RUNNING && !gtavi_recent(m, m->wgi_all_tick))) {
    return GTAVI_WGI_ALL_IDLE;
  }
  return (int32_t)m->wgi_all_state;
}

// A list run's walk: one spec per frame, requested when it has an owned record (never from HAS).
static void gtavi_worker_wgi_list(gtavi_worker_mem* m, const uint64_t* h) {
  if (m->wgi_all_next >= m->wgi_list_n || m->wgi_all_next >= GTAVI_WGI_LIST_MAX) {
    gtavi_wgi_all_set(m, GTAVI_WGI_ALL_FINISHED);
    return;
  }
  if (gtavi_wgive_busy(m)) {
    return;
  }
  const uint32_t spec = m->wgi_list[m->wgi_all_next];
  uint32_t inv = 0;
  const int found = gtavi_wgi_open(m, h, &inv) ? gtavi_wgi_find(m, inv, spec, 0) : -1;
  if (found < 0) {
    gtavi_wgi_all_cancel(m, GTAVI_WGI_R_UNAVAILABLE);
    return;
  }
  m->wgi_all_total++;
  if (!found) {
    m->wgi_list_r[m->wgi_all_next] = GTAVI_WGI_R_NO_RECORD;
    m->wgi_all_done++;
    m->wgi_all_last_fail = GTAVI_WGI_R_NO_RECORD;
    m->wgi_all_last_fail_spec = spec;
  } else {
    m->wgi_all_spec = spec;
  }
  m->wgi_all_next++;
}

// One frame of the Give All / Add All run, before the request's own frame. To keep a frame short it
// does one of three things: takes the finished request's result, hands an entry found owned to the
// request, or examines one catalog entry. Each costs at most one walk over the owned slot.
GTAVI_SHARED void gtavi_worker_wgi_all(gtavi_worker_mem* m) {
  if (m->wgi_all_state != GTAVI_WGI_ALL_RUNNING) {
    return;
  }
  if (m->release_all) {
    gtavi_wgi_all_cancel(m, GTAVI_WGI_R_STOPPED);
    return;
  }
  const uint64_t* h = m->played_identity.observed.h;
  const uint64_t ped = m->played_identity.observed.ped;
  const int ready = gtavi_wgi_natives(m) && m->played_identity.coherent;
  if (!m->wgi_all_ped) {
    if (!ready) {
      gtavi_wgi_all_cancel(m, GTAVI_WGI_R_UNAVAILABLE);
      return;
    }
    m->wgi_all_ped = ped;
    m->wgi_all_generation = m->played_identity.generation;
  } else if (!ready || m->wgi_all_generation != m->played_identity.generation ||
             (m->wgi_list_n && m->wgi_all_model != m->player_model)) {
    gtavi_wgi_all_cancel(m, GTAVI_WGI_R_CHARACTER);
    return;
  }
  // A list run (Saved Loadouts) checks the start's refusals at every step: a mission may take the
  // weapons, or the player go down, while it runs.
  const int32_t refused = m->wgi_list_n ? gtavi_wgi_refusal(m) : GTAVI_WGI_R_NONE;
  if (refused) {
    gtavi_wgi_all_cancel(m, refused);
    return;
  }
  if (m->wgi_all_sent) {
    if (m->wgi_req || m->wgi_state != GTAVI_WGI_IDLE) {
      return;
    }
    const int32_t r = m->wgi_result;
    if (r == GTAVI_WGI_R_CHARACTER || r == GTAVI_WGI_R_STOPPED) {
      gtavi_wgi_all_cancel(m, r);
      return;
    }
    m->wgi_all_done++;
    if (m->wgi_list_n && m->wgi_all_next > 0) {
      m->wgi_list_r[m->wgi_all_next - 1u] = r;  // the list's spec handed to this request
    }
    if (r == GTAVI_WGI_R_VERIFIED || r == GTAVI_WGI_R_GIVEN || r == GTAVI_WGI_R_ALREADY) {
      m->wgi_all_ok++;
    } else {
      m->wgi_all_full += r == GTAVI_WGI_R_CLASS_FULL;
      m->wgi_all_unowned += r == GTAVI_WGI_R_CARRIED_ONLY;
      m->wgi_all_last_fail = r;
      m->wgi_all_last_fail_spec = m->wgi_all_spec;
    }
    m->wgi_all_spec = 0;
    m->wgi_all_sent = 0;
    return;
  }
  if (m->wgi_all_spec) {
    gtavi_wgi_request(m, m->wgi_all_spec, m->wgi_all_give);
    m->wgi_all_sent = 1;
    if (m->wgi_list_n && m->wgi_all_next > 0) {
      m->wgi_list_r[m->wgi_all_next - 1u] = GTAVI_WGI_R_PENDING;
    }
    return;
  }
  if (m->wgi_list_n) {
    gtavi_worker_wgi_list(m, h);
    return;
  }
  const uint32_t n = (uint32_t)gtavi_wgive_entry_count();
  while (m->wgi_all_next < n && !gtavi_weapon_entries[m->wgi_all_next].id) {
    m->wgi_all_next++;
  }
  if (m->wgi_all_next >= n) {
    gtavi_wgi_all_set(m, GTAVI_WGI_ALL_FINISHED);
    return;
  }
  if (gtavi_wgive_busy(m)) {  // the container reads below are the give's while it runs
    return;
  }
  const uint32_t spec = gtavi_weapon_entries[m->wgi_all_next].id;
  uint32_t inv = 0;
  // Owned is the owned-slot record, never the HAS reading.
  const int found = gtavi_wgi_open(m, h, &inv) ? gtavi_wgi_find(m, inv, spec, 0) : -1;
  if (found < 0) {
    gtavi_wgi_all_cancel(m, GTAVI_WGI_R_UNAVAILABLE);
    return;
  }
  m->wgi_all_next++;
  if (found || (m->wgi_all_give && gtavi_wgive_covered((int32_t)m->wgi_all_next - 1))) {
    m->wgi_all_total++;
    m->wgi_all_spec = spec;
  }
}

GTAVI_SHARED void gtavi_worker_wgi(gtavi_worker_mem* m) {
  if (!m->wgi_enabled) {
    return;
  }
  if (m->release_all) {
    if (m->wgi_req || m->wgi_state != GTAVI_WGI_IDLE) {
      m->wgi_req = 0;
      gtavi_wgi_end(m, GTAVI_WGI_R_STOPPED);
    }
    return;
  }
  const uint32_t req = m->wgi_req;
  m->wgi_req = 0;
  if (!req && m->wgi_state == GTAVI_WGI_IDLE) {
    return;
  }
  const uint64_t* h = m->played_identity.observed.h;
  const uint64_t ped = m->played_identity.observed.ped;
  const int ready = gtavi_wgi_natives(m) && m->played_identity.coherent;
  if (m->wgi_state == GTAVI_WGI_IDLE) {
    m->wgi_inv = 0;
    gtavi_zero_u32(m->wgi_guid, 4);
    m->wgi_room = -1;
    m->wgi_ret = 0;
    m->wgi_waited = 0;
    if (!ready) {
      gtavi_wgi_end(m, GTAVI_WGI_R_UNAVAILABLE);
      return;
    }
    m->wgi_ped = ped;
    m->wgi_h[0] = h[0];
    m->wgi_h[1] = h[1];
    gtavi_wgi_run(m, h, 0);
    return;
  }
  if (!ready || ped != m->wgi_ped || h[0] != m->wgi_h[0] || h[1] != m->wgi_h[1]) {
    gtavi_wgi_end(m, GTAVI_WGI_R_CHARACTER);
    return;
  }
  if (m->wgi_state == GTAVI_WGI_GIVE) {
    if (!gtavi_wgive_busy(m)) {
      gtavi_wgi_run(m, h, 1);
    } else if (--m->wgi_frames == 0) {
      gtavi_wgi_end(m, GTAVI_WGI_R_NO_RECORD);
    }
    return;
  }
  m->wgi_waited++;
  if (gtavi_has_spec(m, h, m->wgi_spec)) {
    gtavi_wgi_carried(m, h, GTAVI_WGI_R_VERIFIED);
  } else if (--m->wgi_frames == 0) {
    gtavi_wgi_end(m, GTAVI_WGI_R_UNVERIFIED);
  }
}

GTAVI_SHARED void gtavi_worker_wgive(gtavi_worker_mem* m) {
  if (!m->wgive_enabled) {
    return;  // every artifact but the give diagnostic: inert
  }
  gtavi_wgive_scan(m);
  if (m->wgive_state == GTAVI_WGIVE_VERIFY) {
    gtavi_wgive_verify(m);
    return;
  }
  const uint32_t spec = m->wgive_request;
  if (!spec) {
    return;
  }
  m->wgive_request = 0;
  gtavi_wgive_start(m, spec);
}

GTAVI_SHARED void gtavi_weapon_give_drop(gtavi_worker_mem* m) {
  if (m->wgive_request) {
    m->wgive_spec = m->wgive_request;
    m->wgive_request = 0;
    m->wgive_generation = 0;
    gtavi_wgive_finish(m, GTAVI_WGIVE_R_STOPPED, 0);
  }
  if (m->release_all && m->wgive_state == GTAVI_WGIVE_VERIFY) {
    gtavi_wgive_finish(m, GTAVI_WGIVE_R_STOPPED, 0);  // the readback stops; the give is not undone
  }
  if (m->wgi_req || m->wgi_state == GTAVI_WGI_GIVE) {
    m->wgi_req = 0;
    gtavi_wgi_end(m, GTAVI_WGI_R_STOPPED);
  }
}

GTAVI_SHARED gtavi_job_phase gtavi_weapon_give_job_state(const gtavi_worker_mem* m) {
  if (m->wgi_all_state != GTAVI_WGI_ALL_RUNNING) {
    return GTAVI_JOB_IDLE;
  }
  return m->wgi_all_ped ? GTAVI_JOB_RUNNING : GTAVI_JOB_WAITING;
}

GTAVI_SHARED void gtavi_weapon_give_release(gtavi_worker_mem* m) {
  gtavi_wgi_all_cancel(m, GTAVI_WGI_R_STOPPED);  // Add all owned weapons: the run ends
}

GTAVI_SHARED int32_t gtavi_wgive_enabled(const void* user) {
  return ((const gtavi_worker_mem*)user)->wgive_enabled;
}
GTAVI_SHARED int32_t gtavi_wgi_enabled(const void* user) {
  return ((const gtavi_worker_mem*)user)->wgi_enabled;
}
GTAVI_SHARED uint32_t gtavi_wgi_req(const void* user) {
  return ((const gtavi_worker_mem*)user)->wgi_req;
}
GTAVI_SHARED uint32_t gtavi_wgi_state(const void* user) {
  return ((const gtavi_worker_mem*)user)->wgi_state;
}
GTAVI_SHARED uint32_t gtavi_wgi_spec(const void* user) {
  return ((const gtavi_worker_mem*)user)->wgi_spec;
}
GTAVI_SHARED uint32_t gtavi_wgi_all_runs(const void* user) {
  return ((const gtavi_worker_mem*)user)->wgi_all_runs;
}
GTAVI_SHARED uint32_t gtavi_wgi_all_full(const void* user) {
  return ((const gtavi_worker_mem*)user)->wgi_all_full;
}
GTAVI_SHARED uint32_t gtavi_wgi_all_unowned(const void* user) {
  return ((const gtavi_worker_mem*)user)->wgi_all_unowned;
}
