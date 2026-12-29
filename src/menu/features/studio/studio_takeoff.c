// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) RaringM
// Character Studio > Take Off Everything. Edit only the working copy of the look.

#include "menu/features/studio/studio.h"
#include "menu/game/game.h"

// Unlisted categories stay, including hair, skin, tattoos, wounds and unnamed categories.
// So do bag straps (36f78b53), which the game's own copy of a look leaves out.
static const uint32_t k_takeoff[] = {
    0x768bc00au,  // undies
    0x1d4c528au,  // pants
    0x917311a8u,  // shorts
    0xa0e3ab7fu,  // skirts
    0x4e347dc1u,  // base bottoms
    0xa997270cu,  // bras
    0x96b79275u,  // bodice
    0x3f50f104u,  // tank tops
    0xb7174333u,  // t-shirts
    0xc2f6269au,  // t-shirt
    0x1b3e549cu,  // shirts
    0xac641c9au,  // gilets
    0x70d4be6au,  // hoodies
    0x690ffee0u,  // sweatshirts
    0x485ee834u,  // vests
    0xb82d0dbau,  // jackets
    0x34596ce1u,  // base tops
    0xf8bb65beu,  // armor torso
    0xe067789fu,  // dress
    0xac82ad6bu,  // full body
    0x908852afu,  // bodysuit
    0x1fa32872u,  // swimsuit
    0x596dbab8u,  // costume
    0xb26e035du,  // lingerie
    0x93d8d754u,  // towel
    0xd26c92ccu,  // cape
    0xd7c6baddu,  // shoes
    0x777ec6efu,  // boots
    0x7b420f92u,  // socks
    0x9925c067u,  // hats
    0x119f1244u,  // helmets
    0xf9ad1a06u,  // headwear
    0x7505ef42u,  // masks
    0xb8f8d0aeu,  // bandanas
    0xbf718b3au,  // wraps
    0x7a4cdfc3u,  // goggles
    0xd49a5421u,  // sunglasses
    0xaa762282u,  // glasses
    0xbcc9a791u,  // headphones
    0xeabe0032u,  // gloves
    0x5fc29285u,  // neckwear
    0x7fe84e9eu,  // watches
    0xe42fa6f7u,  // bracelets
    0x192e2c0bu,  // bracelet left
    0x284f1925u,  // necklaces
    0x7939aa29u,  // rings
    0xc612ee21u,  // anklets
    0x30a19102u,  // body chains
    0x23858dceu,  // armor arm
    0x8e88bcdeu,  // armor leg
    0xe193801eu,  // holsters leg
    0xa0d27180u,  // backpacks
};

static uint32_t s_takeoff_run = ~0u;  // the row's last job (cs_ap_runs)

static __attribute__((noinline)) int takeoff_registry(const gtavi_worker_mem* m) {
  uint64_t records, groups;
  uint32_t ngroups;
  return gtavi_cs_map(m, &records, &ngroups, &groups);
}

// A lookup miss can also mean the registry did not read. Keep unknown items only on a
// repeatable miss with a readable registry.
static int takeoff_category(gtavi_worker_mem* m, uint32_t id) {
  gtavi_cs_item item;
  if (!gtavi_cs_lookup(m, id, &item)) {
    return takeoff_registry(m) && !gtavi_cs_lookup(m, id, &item) ? 0 : -1;
  }
  for (uint32_t i = 0; i < sizeof(k_takeoff) / sizeof(k_takeoff[0]); ++i) {
    if (k_takeoff[i] == item.category) {
      return 1;
    }
  }
  return 0;
}

static int takeoff_read(gtavi_worker_mem* m, int32_t h, gtavi_cs_row* rows, uint32_t* n) {
  uint32_t total = 0;
  return gtavi_cs_slot_rows(m, h, rows, GTAVI_CS_ROWS, &total, n) && *n && total == *n;
}

GTAVI_SHARED void gtavi_cs_takeoff_begin(gtavi_worker_mem* m) {
  s_takeoff_run = m->cs_ap_runs;
}

GTAVI_SHARED int gtavi_cs_takeoff_runs(const gtavi_worker_mem* m) {
  return m->cs_ap_runs == s_takeoff_run;
}

GTAVI_SHARED int32_t gtavi_cs_takeoff_edit(gtavi_worker_mem* m, int32_t h, const gtavi_cs_row* seen,
                                           uint32_t seen_n, gtavi_cs_row* rows, uint32_t* n) {
  gtavi_cs_row want[GTAVI_CS_ROWS];
  uint32_t before = 0;
  // Refuse a look we could not put back, even if the edited list would fit.
  if (!GTAVI_NAT(m, CS_REMOVE) || m->cs_original[m->cs_ap_key - 1u].count > GTAVI_CS_COMPILED_MAX ||
      !takeoff_read(m, h, want, &before) || !gtavi_cs_rows_same(want, before, seen, seen_n)) {
    return GTAVI_CS_AR_NOT_TAKEN_OFF;
  }
  uint32_t kept = 0;
  for (uint32_t i = 0; i < before; ++i) {
    const gtavi_cs_row row = want[i];
    const int remove = takeoff_category(m, row.item);
    if (remove < 0) {
      return GTAVI_CS_AR_NOT_TAKEN_OFF;
    }
    if (!remove) {
      want[kept++] = row;
    } else if (!gtavi_ret_bool(GTAVI_CALL2(m, CS_REMOVE, GTAVI_PLAIN, (uint32_t)h, row.item))) {
      return GTAVI_CS_AR_NOT_TAKEN_OFF;
    }
  }
  if (!takeoff_registry(m) || !takeoff_read(m, h, rows, n) ||
      !gtavi_cs_rows_same(want, kept, rows, *n)) {
    return GTAVI_CS_AR_NOT_TAKEN_OFF;
  }
  return kept == before ? GTAVI_CS_AR_NOTHING_OFF : GTAVI_CS_AR_OK;
}

int gtavi_cs_takeoff_owns(const void* user) {
  const gtavi_worker_mem* m = user;
  const uint32_t key = gtavi_cs_character(m);
  return gtavi_cs_takeoff_runs(m) && (!key || key == m->cs_ap_key);
}

void gtavi_cs_takeoff_op(void* user, gtavi_op_state* out) {
  const gtavi_worker_mem* m = user;
  gtavi_cs_apply_op(user, out);
  if (out->status == GTAVI_STATUS_NONE || gtavi_op_busy(out->status)) {
    return;
  }
  const int32_t r = m->cs_ap_result;
  if (r == GTAVI_CS_AR_NOTHING_OFF) {
    out->status = GTAVI_STATUS_CANCELLED;
    out->text = "Nothing left to take off";
  } else if (r == GTAVI_CS_AR_NOT_TAKEN_OFF) {
    out->text = "Could not check the clothes. Nothing was changed.";
  } else if (r == GTAVI_CS_AR_OK) {
    out->text = "Clothes removed (checked)";
  }
}
