// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) RaringM
// Reads of the player's inventory, through its natives and from the item registry's table (game.h).

#include "menu/core/worker_internal.h"

// HAS_PED_GOT_WEAPON(ped, spec, -1, 0), with the arguments the game's scripts pass.
GTAVI_SHARED int gtavi_has_spec(gtavi_worker_mem* m, const uint64_t h[2], uint32_t spec) {
  if (!spec) {
    return 0;
  }
  return gtavi_ret_bool(GTAVI_ECALL3(m, HAS_PED_GOT_WEAPON, h, GTAVI_PLAIN, spec, 0xffffffffu, 0));
}

// --- Inventory item reads (plain). Every out pointer is worker memory, zeroed before the call: the
// natives write only the fields of a found item. ---

// ROOT_GUID(inv, idx, &out): 1 when the root exists. idx is a constant 0..12 (a negative one is not
// refused by the native).
GTAVI_SHARED int gtavi_inv_root_guid(gtavi_worker_mem* m, uint32_t inv, uint32_t idx,
                                     uint32_t out[4]) {
  gtavi_zero_u32(out, 4);
  m->world_call.args[0] = inv;
  m->world_call.args[1] = idx;
  m->world_call.args[2] = gtavi_ptr_cell(out);
  return gtavi_ret_bool(gtavi_invoke(m, GTAVI_N_INVENTORY_GET_ROOT_GUID, 3, GTAVI_PLAIN));
}

// GET_ITEM(inv, &guid, &m->inv_info, 0): 1 when the item exists.
GTAVI_SHARED int gtavi_inv_get_item(gtavi_worker_mem* m, uint32_t inv, const uint32_t guid[4]) {
  gtavi_zero_u32(m->inv_info, GTAVI_INV_INFO_WORDS);
  m->world_call.args[0] = inv;
  m->world_call.args[1] = gtavi_ptr_cell(guid);
  m->world_call.args[2] = gtavi_ptr_cell(m->inv_info);
  m->world_call.args[3] = 0;  // unread; the game's scripts pass 0
  return gtavi_ret_bool(gtavi_invoke(m, GTAVI_N_INVENTORY_GET_ITEM, 4, GTAVI_PLAIN));
}

// CHILDREN_IN_SLOT_COUNT(inv, &guid, slot).
GTAVI_SHARED uint32_t gtavi_inv_children(gtavi_worker_mem* m, uint32_t inv, const uint32_t guid[4],
                                         uint32_t slot) {
  m->world_call.args[0] = inv;
  m->world_call.args[1] = gtavi_ptr_cell(guid);
  m->world_call.args[2] = slot;
  return (uint32_t)gtavi_invoke(m, GTAVI_N_INVENTORY_CHILDREN_IN_SLOT_COUNT, 3, GTAVI_PLAIN);
}

// ITEM_IN_SLOT(inv, &guid, slot, index, &m->inv_info): 1 when that child exists.
GTAVI_SHARED int gtavi_inv_item_in_slot(gtavi_worker_mem* m, uint32_t inv, const uint32_t guid[4],
                                        uint32_t slot, uint32_t index) {
  gtavi_zero_u32(m->inv_info, GTAVI_INV_INFO_WORDS);
  m->world_call.args[0] = inv;
  m->world_call.args[1] = gtavi_ptr_cell(guid);
  m->world_call.args[2] = slot;
  m->world_call.args[3] = index;
  m->world_call.args[4] = gtavi_ptr_cell(m->inv_info);
  return gtavi_ret_bool(gtavi_invoke(m, GTAVI_N_INVENTORY_ITEM_IN_SLOT, 5, GTAVI_PLAIN));
}

// GUID_FROM_ITEMID(inv, 0, key, 0, &out): a null parent searches the default pathset, then the
// tree.
GTAVI_SHARED int gtavi_inv_guid_from_key(gtavi_worker_mem* m, uint32_t inv, uint32_t key,
                                         uint32_t out[4]) {
  gtavi_zero_u32(out, 4);
  m->world_call.args[0] = inv;
  m->world_call.args[1] = 0;  // no parent
  m->world_call.args[2] = key;
  m->world_call.args[3] = 0;  // any slot
  m->world_call.args[4] = gtavi_ptr_cell(out);
  return gtavi_ret_bool(gtavi_invoke(m, GTAVI_N_INVENTORY_GUID_FROM_ITEMID, 5, GTAVI_PLAIN));
}

// ITEM_COUNT(inv, key, flag): the 64-bit sum of the matching records' quantities.
GTAVI_SHARED uint64_t gtavi_inv_count(gtavi_worker_mem* m, uint32_t inv, uint32_t key,
                                      uint32_t flag) {
  m->world_call.args[0] = inv;
  m->world_call.args[1] = key;
  m->world_call.args[2] = flag;
  return gtavi_invoke(m, GTAVI_N_INVENTORY_ITEM_COUNT, 3, GTAVI_PLAIN);
}

GTAVI_SHARED void gtavi_guid_copy(uint32_t dst[4], const uint32_t* src) {
  for (int i = 0; i < 4; ++i) {
    dst[i] = src[i];
  }
}

static uint32_t gtavi_q1c_fmix32(uint32_t x) {
  x ^= x >> 16;
  x *= 0x85ebca6bu;
  x ^= x >> 13;
  x *= 0xc2b2ae35u;
  x ^= x >> 16;
  return x;
}

// The registry resolver 0x1c681d0 read raw: the object for `id`, or 0 (miss, or a guard failed).
GTAVI_SHARED uint64_t gtavi_q1c_registry(gtavi_worker_mem* m, uint32_t id) {
  if (!gtavi_rd_ptr(m->inv_registry_addr, 8)) {
    return 0;
  }
  const uint64_t reg = gtavi_rd64(m->inv_registry_addr);
  if (!gtavi_rd_ptr(reg, GTAVI_INV_REG_GROUPS_OFF + 8u)) {
    return 0;
  }
  const uint32_t n = gtavi_rd32(reg + GTAVI_INV_REG_GROUPS_N_OFF);
  const uint64_t groups = gtavi_rd64(reg + GTAVI_INV_REG_GROUPS_OFF);
  if (!n || n > GTAVI_Q1C_REG_GROUPS_MAX || (n & (n - 1u)) ||
      !gtavi_rd_ptr(groups, (uint64_t)n * GTAVI_INV_REG_GROUP_SIZE)) {
    return 0;
  }
  const uint32_t h = gtavi_q1c_fmix32(id);
  const uint8_t tag = (uint8_t)(h & 0x7fu);
  uint32_t g = (h >> 7) & (n - 1u);
  for (uint32_t probe = 0; probe < n && probe < GTAVI_Q1C_REG_PROBES; ++probe) {
    m->q1c_reg_probes = probe + 1;
    const uint64_t grp = groups + (uint64_t)g * GTAVI_INV_REG_GROUP_SIZE;
    int empty = 0;
    for (uint32_t i = 0; i < 16; ++i) {
      const uint8_t c = *(const volatile uint8_t*)(uintptr_t)(grp + i);
      empty |= c == 0x80u;
      if (c == tag && gtavi_rd32(grp + 0x10u + 16u * i) == id) {
        return gtavi_rd64(grp + 0x18u + 16u * i);
      }
    }
    if (empty) {
      return 0;
    }
    g = (g + 1u) & (n - 1u);
  }
  return 0;
}
