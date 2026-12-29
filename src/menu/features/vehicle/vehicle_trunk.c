// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) RaringM
// Where the weapon records are (PPSA38500 01.002.001; read only, diagnostic builds). The layout is
// in gameplay-params.h ("Where the weapon records are").
//
// Nothing here writes to the game: plain getters and raw reads of the played character's own
// inventory object. The object comes from the registry under its lock and is used only when it
// carries the asked id and is its own view owner; the weapon container only when its key and GUID
// are the ones the natives give; a child only after its pointer passed, and past +0x48 only when it
// is the weapon-item class. The first guard that fails ends the sample with its own result and an
// empty table.
//
// The vehicle inventory getter answers -1 for anything that is not an entity with an inventory, so
// it is asked of the vehicle in use, else the last vehicle, and of the played character as the
// negative control. A record is stowed when its location is that vehicle's inventory id; 0 is not
// taken as an id, because a put-away record holds 0.

#include "menu/core/worker_internal.h"
#include "menu/features/vehicle/vehicle.h"

#define GTAVI_TRUNK_OBJ_SIZE 0x530u
#define GTAVI_TRUNK_ITEM_SIZE (GTAVI_Q1C_DUMP_OFF + 8u * GTAVI_Q1C_DUMP_WORDS)

// The played character's ped the latest sample read: a new ped (a switch) drops the sample.
static uint64_t s_trunk_ped;

static const uint32_t gtavi_trunk_slots[GTAVI_TRUNK_SLOTS] = {
    GTAVI_SLOT_OWNED_WEAPONS, GTAVI_SLOT_WEAPONS_ALT, GTAVI_SLOT_UNOWNED_1};

static void gtavi_trunk_clear(gtavi_trunk_ctl* t) {
  t->inv = 0;
  t->obj = 0;
  t->wc = 0;
  t->wc_children = 0;
  t->other_n = t->bad_children = t->list_n = 0;
  t->rec_n = t->weapon_n = t->stowed_n = t->control_n = 0;
  for (uint32_t s = 0; s < GTAVI_TRUNK_SLOTS; ++s) {
    t->slot_n[s] = 0;
    t->native_n[s] = 0;
    t->dropped[s] = 0;
  }
  gtavi_zero_u32((volatile uint32_t*)t->rec, sizeof(t->rec) / 4u);
}

// The vehicle the player is in, else the last one, and its inventory id.
static void gtavi_trunk_vehicle(gtavi_worker_mem* m) {
  gtavi_trunk_ctl* const t = &m->trunk;
  uint64_t v[2] = {0, 0}, h[2];
  uint32_t src = GTAVI_TRUNK_SRC_NONE, id = GTAVI_TRUNK_NO_INV, ped = GTAVI_TRUNK_NO_INV;
  int32_t r = GTAVI_TRUNK_VEH_UNBOUND;
  if (GTAVI_NAT(m, VEHICLE_INVENTORY_ID) && GTAVI_NAT(m, GET_VEHICLE_PED_IS_USING) &&
      GTAVI_NAT(m, GET_PLAYERS_LAST_VEHICLE)) {
    r = GTAVI_TRUNK_VEH_NO_PED;
    if (gtavi_player_ped_ptr(m) && gtavi_player_handle(m, h) && gtavi_player_using(m, v)) {
      src = GTAVI_TRUNK_SRC_USING;
      if (!v[0] && !v[1]) {
        GTAVI_CALL0(m, GET_PLAYERS_LAST_VEHICLE, GTAVI_PLAIN);
        gtavi_ret_handle(m, v);
        src = GTAVI_TRUNK_SRC_LAST;
      }
      ped = (uint32_t)GTAVI_ECALL0(m, VEHICLE_INVENTORY_ID, h, GTAVI_PLAIN);
      t->veh_calls++;
      if (!v[0] && !v[1]) {
        src = GTAVI_TRUNK_SRC_NONE;
        r = GTAVI_TRUNK_VEH_NO_VEHICLE;
      } else {
        id = (uint32_t)GTAVI_ECALL0(m, VEHICLE_INVENTORY_ID, v, GTAVI_PLAIN);
        t->veh_calls++;
        r = id == GTAVI_TRUNK_NO_INV ? GTAVI_TRUNK_VEH_NO_INVENTORY
            : id                     ? GTAVI_TRUNK_VEH_OK
                                     : GTAVI_TRUNK_VEH_ZERO;
      }
    }
  }
  t->veh[0] = v[0];
  t->veh[1] = v[1];
  t->veh_src = src;
  t->veh_inv = id;
  t->ped_inv = ped;
  t->veh_result = r;
}

// One child of the container that sits in slot s.
static void gtavi_trunk_record(gtavi_worker_mem* m, uint64_t c, uint32_t slot, uint64_t list,
                               uint32_t list_n) {
  gtavi_trunk_ctl* const t = &m->trunk;
  gtavi_trunk_rec* const r = &t->rec[t->rec_n++];
  uint32_t flags = 0;
  r->slot = slot;
  const uint64_t def = gtavi_rd64(c + 0x38);
  if (gtavi_rd_range(def, 0x10) && !(def & 3u)) {
    r->spec = gtavi_rd32(def + 8);
  } else {
    flags |= GTAVI_TRUNK_REC_NO_DEF;
  }
  if (m->inv_weapon_vtable && gtavi_rd64(c) == m->inv_weapon_vtable &&
      gtavi_rd_ptr(c, GTAVI_TRUNK_ITEM_SIZE)) {
    flags |= GTAVI_TRUNK_REC_WEAPON;
    r->location = gtavi_rd32(c + 0x58);
    r->flag65 = gtavi_rd8(c + 0x65);
    t->weapon_n++;
    if (t->veh_result == GTAVI_TRUNK_VEH_OK && r->location == t->veh_inv) {
      flags |= GTAVI_TRUNK_REC_STOWED;
      t->stowed_n++;
    }
  }
  for (uint32_t k = 0; k < list_n; ++k) {
    if (gtavi_rd64(list + 8u * k) == c) {
      flags |= GTAVI_TRUNK_REC_IN_LIST;
      break;
    }
  }
  r->flags = flags;
}

// The object for `inv`, looked up under the registry's own lock as the stock resolver does (no
// lock functions: no lookup).
GTAVI_SHARED uint64_t gtavi_carry_registry(gtavi_worker_mem* m, uint32_t inv) {
  if (!m->native_lock_fn || !m->native_unlock_fn || !gtavi_rd_ptr(m->inv_registry_addr, 8)) {
    return 0;
  }
  const uint64_t reg = gtavi_rd64(m->inv_registry_addr);
  if (!gtavi_rd_ptr(reg, GTAVI_INV_REG_LOCK_OFF + GTAVI_INV_REG_LOCK_SIZE)) {
    return 0;
  }
  void* const lock = (void*)(uintptr_t)(reg + GTAVI_INV_REG_LOCK_OFF);
  gtavi_game_call(m->native_lock_fn, lock);
  const uint64_t o = gtavi_q1c_registry(m, inv);
  gtavi_game_call(m->native_unlock_fn, lock);
  return o;
}

// The played character's inventory, guard by guard, then the container's children.
static int32_t gtavi_trunk_walk(gtavi_worker_mem* m, const uint64_t h[2]) {
  gtavi_trunk_ctl* const t = &m->trunk;
  const uint32_t inv =
      (uint32_t)GTAVI_ECALL0(m, INVENTORY_GET_INVENTORY_ID_FROM_PED, h, GTAVI_PLAIN);
  t->inv = inv;
  if (inv < GTAVI_INV_CHAR_FIRST || inv > GTAVI_INV_CHAR_LAST) {
    return GTAVI_TRUNK_R_NOT_CHARACTER;
  }
  const uint64_t o = gtavi_carry_registry(m, inv);
  if (!gtavi_rd_ptr(o, GTAVI_TRUNK_OBJ_SIZE)) {
    return GTAVI_TRUNK_R_NO_OBJECT;
  }
  t->obj = o;
  if (gtavi_rd32(o + 8) != inv) {
    return GTAVI_TRUNK_R_BAD_ID;
  }
  if (gtavi_rd64(o + 0x198) != o) {
    return GTAVI_TRUNK_R_BAD_VIEW;
  }
  const uint32_t list_cap = gtavi_rd32(o + 0x3b0), list_n = gtavi_rd32(o + 0x3b4);
  const uint64_t list = gtavi_rd64(o + 0x3b8);
  if (list_n > list_cap || list_cap > GTAVI_Q1C_LIST_CAP_MAX ||
      (list_n && !gtavi_rd_ptr(list, 8u * (uint64_t)list_n))) {
    return GTAVI_TRUNK_R_BAD_LIST;
  }
  t->list_n = list_n;
  const uint64_t wc = gtavi_rd64(o + 0x78 + 8u * GTAVI_INV_ROOT_WEAPONS);
  t->wc = wc;
  if (!gtavi_rd_ptr(wc, 0x48)) {
    return GTAVI_TRUNK_R_BAD_WC;
  }
  // The container the natives name: the same key and the same GUID, or nothing under it is read.
  uint32_t guid[4];
  if (!gtavi_inv_root_guid(m, inv, GTAVI_INV_ROOT_WEAPONS, guid) ||
      !gtavi_inv_get_item(m, inv, guid) ||
      m->inv_info[GTAVI_INV_INFO_KEY] != GTAVI_ITEM_WEAPON_CONTAINER) {
    return GTAVI_TRUNK_R_BAD_WC;
  }
  const uint64_t def = gtavi_rd64(wc + 0x38);
  const uint64_t q0 = gtavi_rd64(wc + 0x20), q1 = gtavi_rd64(wc + 0x28);
  if (!gtavi_rd_range(def, 0x10) || (def & 3u) ||
      gtavi_rd32(def + 8) != GTAVI_ITEM_WEAPON_CONTAINER || !(q0 | q1) ||
      (uint32_t)(q0 >> 32) != guid[0] || (uint32_t)q0 != guid[1] ||
      (uint32_t)(q1 >> 32) != guid[2] || (uint32_t)q1 != guid[3]) {
    return GTAVI_TRUNK_R_BAD_WC;
  }
  const uint32_t nc = gtavi_rd16(wc + 0x10);
  const uint64_t arr = gtavi_rd64(wc + 8);
  t->wc_children = nc;
  if (nc > GTAVI_TRUNK_CHILDREN_MAX) {
    return GTAVI_TRUNK_R_TOO_MANY;
  }
  if (nc && !gtavi_rd_ptr(arr, 8u * (uint64_t)nc)) {
    return GTAVI_TRUNK_R_BAD_CHILDREN;
  }
  // Two passes over the same array: the unowned slots take their records first, the owned slot
  // the entries left. Every guard runs in both; the counts are taken in the first.
  for (uint32_t pass = 0; pass < 2; ++pass) {
    for (uint32_t i = 0; i < nc; ++i) {
      const uint64_t c = gtavi_rd64(arr + 8u * i);
      if (!gtavi_rd_ptr(c, 0x48)) {
        t->bad_children += !pass;
        continue;
      }
      const uint32_t slot = gtavi_rd32(c + 0x40);
      uint32_t s = 0;
      while (s < GTAVI_TRUNK_SLOTS && gtavi_trunk_slots[s] != slot) {
        ++s;
      }
      if (s == GTAVI_TRUNK_SLOTS) {
        t->other_n += !pass;
        continue;
      }
      t->slot_n[s] += !pass;
      if ((s == 0) != (pass == 1)) {
        continue;
      }
      if (t->rec_n >= GTAVI_TRUNK_RECORDS) {
        t->dropped[s]++;
        continue;
      }
      gtavi_trunk_record(m, c, slot, list, list_n);
    }
  }
  for (uint32_t s = 0; s < GTAVI_TRUNK_SLOTS; ++s) {
    t->native_n[s] = (int32_t)gtavi_inv_children(m, inv, guid, gtavi_trunk_slots[s]);
  }
  return GTAVI_TRUNK_R_OK;
}

static void gtavi_trunk_ask(gtavi_worker_mem* m, gtavi_trunk_rec* r) {
  gtavi_trunk_ctl* const t = &m->trunk;
  r->count1 = gtavi_ret_i32(gtavi_inv_count(m, t->veh_inv, r->spec, 1));
  r->count0 = gtavi_ret_i32(gtavi_inv_count(m, t->veh_inv, r->spec, 0));
  r->flags |= GTAVI_TRUNK_REC_CONTROL;
  t->control_calls += 2;
  t->control_n++;
}

// The test of the other explanation: what the vehicle's own inventory holds of a recorded weapon.
// The whole table would take two calls a record in one tick, so a sample asks a bounded number:
// first the records the question is about, then the rest in turn. The first group may use only part
// of the bound, so the turn always moves on and no record waits for ever.
static void gtavi_trunk_control(gtavi_worker_mem* m) {
  gtavi_trunk_ctl* const t = &m->trunk;
  if (t->veh_result != GTAVI_TRUNK_VEH_OK || !GTAVI_NAT(m, INVENTORY_ITEM_COUNT)) {
    return;
  }
  for (uint32_t i = 0; i < t->rec_n && t->control_n < GTAVI_TRUNK_CONTROL_FIRST; ++i) {
    gtavi_trunk_rec* const r = &t->rec[i];
    if (r->spec && (r->slot != GTAVI_SLOT_OWNED_WEAPONS || (r->flags & GTAVI_TRUNK_REC_STOWED))) {
      gtavi_trunk_ask(m, r);
    }
  }
  uint32_t i = t->control_at < t->rec_n ? t->control_at : 0;
  for (uint32_t k = 0; k < t->rec_n && t->control_n < GTAVI_TRUNK_CONTROL_RECORDS; ++k) {
    gtavi_trunk_rec* const r = &t->rec[i];
    i = i + 1 < t->rec_n ? i + 1 : 0;
    if (r->spec && !(r->flags & GTAVI_TRUNK_REC_CONTROL)) {
      gtavi_trunk_ask(m, r);
      t->control_at = i;
    }
  }
}

GTAVI_SHARED void gtavi_worker_trunk(gtavi_worker_mem* m) {
  gtavi_trunk_ctl* const t = &m->trunk;
  if (!t->enabled) {
    return;
  }
  // A sample describes the character it read: after a switch (a new ped) it is dropped at once,
  // not shown for the rest of the period as the new character's.
  if (t->result != GTAVI_TRUNK_R_NONE && gtavi_player_ped_ptr(m) != s_trunk_ped) {
    t->result = GTAVI_TRUNK_R_NONE;
    gtavi_trunk_clear(t);
  }
  if (m->release_all || m->tick_count % GTAVI_TRUNK_PERIOD != 0) {
    return;
  }
  uint64_t h[2];
  int32_t r;
  // The table is rewritten in place: no result while it is, so a reader never takes a half-filled
  // table for a finished sample.
  t->result = GTAVI_TRUNK_R_NONE;
  gtavi_trunk_clear(t);
  s_trunk_ped = gtavi_player_ped_ptr(m);
  gtavi_trunk_vehicle(m);
  if (!GTAVI_NAT(m, INVENTORY_GET_INVENTORY_ID_FROM_PED) ||
      !GTAVI_NAT(m, INVENTORY_GET_ROOT_GUID) || !GTAVI_NAT(m, INVENTORY_GET_ITEM) ||
      !GTAVI_NAT(m, INVENTORY_CHILDREN_IN_SLOT_COUNT) || !m->inv_registry_addr ||
      !m->native_lock_fn || !m->native_unlock_fn) {
    r = GTAVI_TRUNK_R_UNBOUND;
  } else if (!gtavi_player_ped_ptr(m) || !gtavi_player_handle(m, h)) {
    r = GTAVI_TRUNK_R_NO_PED;
  } else {
    r = gtavi_trunk_walk(m, h);
    if (r == GTAVI_TRUNK_R_OK) {
      gtavi_trunk_control(m);
    }
  }
  t->result = r;
  t->samples++;
}

GTAVI_SHARED const gtavi_trunk_ctl* gtavi_trunk_of(const void* user) {
  return &((const gtavi_worker_mem*)user)->trunk;
}
