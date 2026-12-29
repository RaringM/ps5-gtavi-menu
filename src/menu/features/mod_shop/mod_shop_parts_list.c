// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) RaringM
// Worker unit, Vehicle > Mod Shop, parts: the driven car's parts list. The names and groups of its
// categories, the guarded reads of the game's customization registries, and what the walk adds from
// them: categories, parts, slots and the car's as-found record. Contracts in mod_shop.h
// (GTAVI_VP_*); the state is in gtavi_worker_mem. mod_shop_parts.c runs the walk a few reads a
// tick.

#include "menu/core/worker_internal.h"

#include "generated/catalog_shop_parts.h"
#include "menu/features/mod_shop/mod_shop.h"

_Static_assert(GTAVI_VPARTS_MAX_CATS <= UINT16_MAX,
               "vp_tcat and vp_slot_cat keep a category index in 16 bits");
_Static_assert(GTAVI_VPARTS_MAX_SLOTS == GTAVI_VPARTS_MAX_CATS, "any category can be a slot");
_Static_assert(GTAVI_VPARTS_MAX_PARTS <= UINT16_MAX, "category counts are 16-bit");

// Names of categories: the order of the slots, and the text shown when the game has none for the
// category's hash. A `// name` after an entry is the game identifier that hashes to it; such names
// were found in data.rpf, DrawableList.ini and the community's list of known hashes.
typedef struct {
  uint32_t hash;
  const char* name;
} gtavi_vp_name;
static const gtavi_vp_name k_vp_names[] = {
    {0x5fbd8e4du, "Rims"},
    {0xcd3c05e8u, "Rear Rims"},
    {0x85be39beu, "Tyres"},
    {0x90c4ff07u, "Tyre Presets"},
    {0x9377c44bu, "Rim Layouts"},
    {0x607f6345u, "Rim Liveries"},
    {0x892f1b11u, "Tyre Tread"},       // tyres_tread
    {0xfb87b9b9u, "Rear Tyre Tread"},  // tyres_tread_rear
    {0x17937b6au, "Tyre Walls"},       // tyres_wall
    {0xe8cb93edu, "Rear Tyre Walls"},  // tyres_wall_rear
    {0x805d8f10u, "Livery"},
    {0x46268feeu, "Livery Layer 2"},  // livery_layer_2
    {0x673756c7u, "Roof Livery"},     // livery_roof
    {0x84fc20a8u, "Window Tint"},
    {0x8fa5bfc6u, "Factory Window Tint"},
    {0x8148c386u, "Window Tint Layout"},
    {0x75139cd6u, "Front Window Tint"},
    {0x312aab15u, "Rear Window Tint"},
    {0xe709e2d2u, "Neon"},
    {0x1e614435u, "Front Lights"},
    {0x253270abu, "Roof Lights"},
    {0x1ead7c99u, "Front Light Tint"},  // light_tint_front
    {0x95786aebu, "Rear Light Tint"},   // light_tint_rear
    {0xe6190438u, "Plate"},
    {0xa622a940u, "Plate Text"},  // plate_text
    {0xa239ac32u, "Plate Holders"},
    {0xa49e0f7du, "Plaques"},
    {0x1324c9dau, "Engine"},
    {0x03bc4fb4u, "Transmission"},
    {0xcf237743u, "Boost System"},
    {0x3a25339au, "Brakes"},
    {0x7280f71fu, "Brake Presets"},
    {0x814a6407u, "Brake Discs"},          // brakediscs
    {0xee557cc2u, "Rear Brake Discs"},     // brakediscs_rear
    {0xe2f7859bu, "Calipers"},             // calipers
    {0xc98dbea6u, "Rear Calipers"},        // calipers_rear
    {0xddb76582u, "Caliper Stickers"},     // calipers_sticker
    {0xec1ec086u, "Front Caliper Angle"},  // caliper_front_angle
    {0x13a1a102u, "Rear Caliper Angle"},   // caliper_rear_angle
    {0xe6de018fu, "Suspension"},
    {0x5dabd1feu, "Front Suspension"},  // suspension_front
    {0xd2ba6a19u, "Rear Suspension"},   // suspension_rear
    {0xfb1f80ffu, "Handling"},
    {0x9c0e774cu, "Weight"},
    {0x473253eau, "Drivetrain"},
    {0xf6a0ea1cu, "Aero"},
    {0x3be36a74u, "Camshafts"},
    {0x2b3e2378u, "Pistons"},
    {0xeff9f698u, "Valves"},
    {0x659da09bu, "Hood"},
    {0xb55e9119u, "Trunk"},
    {0x7570e9f7u, "Body Shell"},
    {0xe7a4b1f5u, "Front Bumper"},
    {0x8d48fd33u, "Rear Bumper"},
    {0x87c4912bu, "Doors"},
    {0x473ddc0cu, "Splitter"},
    {0x5a4394abu, "Skirt Splitters"},  // skirt_splitter
    {0xe646752cu, "Diffuser"},         // diffuser
    {0x9bbfb64cu, "Body Kit"},         // body_kit
    {0xd418625eu, "Chassis"},          // chassis
    {0xba5dedeeu, "Intakes"},          // intakes
    {0x80116e55u, "Exhaust"},          // exhaust
    {0x2a1b3fe0u, "Exhaust Effects"},  // exhaust_vfx
    {0x635872aau, "Bull Bar Extras"},  // bullbar_extras
    {0xa0e3ab7fu, "Skirts"},
    {0xbc96a7e5u, "Roof"},
    {0xff4fb4a6u, "Roof Attachments"},  // roof_attachments
    {0xa44b452au, "Roof Scoops"},       // roof_scoops
    {0x8cb81681u, "Spoiler"},
    {0xf977af0du, "Seats"},
    {0x5bf3aa11u, "Left Front Seat"},   // seat_lf
    {0xb05e2751u, "Right Front Seat"},  // seat_rf
    {0x75705483u, "Roll Cage"},         // interior_rollcage
    {0x74d5e091u, "Steering Wheel"},
    {0x6e24e5b7u, "Radio"},
    {0x172feb5au, "Speakers"},
    {0x8a28644cu, "Police Scanner"},
    {0x02c719adu, "Alarm"},
    {0x18824e6bu, "Dirt"},
    {0x75939b79u, "Vehicle Wear"},
    {0x2a69584du, "Engine Wear"},    // wear_engine
    {0x082beb2bu, "Exhaust Wear"},   // wear_exhaust
    {0x542b6530u, "Interior Wear"},  // wear_interior
    {0x5f826643u, "Lock Wear"},      // wear_lock
    {0x2c29ea96u, "Tyre Wear"},      // wear_tires
    {0x369585aau, "Wheel Wear"},     // wear_wheels
    {0xf225a922u, "Cargo"},
    {0x8d608ff1u, "Towing"},  // towing
    {0x46e7a30fu, "Build Presets"},
    {0xd2d6addcu, "Trim Presets"},
};
#define GTAVI_VP_NAMES ((uint32_t)(sizeof(k_vp_names) / sizeof(k_vp_names[0])))

// Never listed: paint1..5 colour / type / premix (the Paint page), the game's Respray and Paint
// Type, whose items set the paint of zones 1 to 3, which no parts record holds, and the tracker
// (Remove Tracker).
static const uint32_t k_vp_excluded[] = {
    0xfdb508cbu, 0xc22b0bd3u, 0x6111a819u, 0x96853611u, 0x1fd596cbu, 0x0ee0d415u,
    0x5a3d8325u, 0xdd9e4400u, 0xaf7c31ecu, 0xe2a9482fu, 0x6791dbb5u, 0x6b7cd98du,
    0xca4430c4u, 0xfd5446d9u, 0xfcc27e2bu, 0x45080836u, 0x1b060a0cu, GTAVI_VEH_TRACKER_CATEGORY,
};

static int gtavi_vp_excluded(uint32_t cat) {
  for (uint32_t i = 0; i < sizeof(k_vp_excluded) / sizeof(k_vp_excluded[0]); ++i) {
    if (k_vp_excluded[i] == cat) {
      return 1;
    }
  }
  return 0;
}

#include "generated/catalog_part_names.h"  // additional verified names
#if GTAVI_GAME_TEXT_BAKED
#include "generated/catalog_part_names_text.h"
#endif

static const char* gtavi_vp_fallback(uint32_t cat) {
  for (uint32_t i = 0; i < GTAVI_VP_NAMES; ++i) {
    if (k_vp_names[i].hash == cat) {
      return k_vp_names[i].name;
    }
  }
  return 0;
}

static const char* const k_vp_group_names[GTAVI_VP_GROUP_COUNT] = {
    "Other",         "Paint",    "Body Paint", "Interior Paint", "Wheel Paint", "Engine Paint",
    "Chassis Paint", "Wheels",   "Lights",     "Windows",        "Decals",      "Bodywork",
    "Performance",   "Interior", "Condition",  "Utility",        "Plates",
};

const char* gtavi_vparts_group_name(uint32_t group) {
  return group < GTAVI_VP_GROUP_COUNT ? k_vp_group_names[group] : 0;
}

uint32_t gtavi_vparts_category_number(uint32_t cat) {
  uint32_t lo = 0, hi = GTAVI_PART_GROUPED;
  while (lo < hi) {
    const uint32_t mid = (lo + hi) / 2u;
    if (k_part_group_hash[mid] == cat) {
      return mid + 1;
    }
    if (k_part_group_hash[mid] < cat) {
      lo = mid + 1u;
    } else {
      hi = mid;
    }
  }
  return 0;
}

GTAVI_SHARED uint32_t gtavi_vp_group(uint32_t cat) {
  const uint32_t n = gtavi_vparts_category_number(cat);
  return n && k_part_group[n - 1] < GTAVI_VP_GROUP_COUNT ? k_part_group[n - 1]
                                                         : GTAVI_VP_GROUP_OTHER;
}

static int32_t gtavi_vp_shop_leaf_index(uint32_t cat) {
  uint32_t lo = 0, hi = GTAVI_SHOP_LEAF_COUNT;
  while (lo < hi) {
    const uint32_t mid = (lo + hi) / 2u;
    if (k_shop_leaf_hash[mid] == cat) {
      return (int32_t)mid;
    }
    if (k_shop_leaf_hash[mid] < cat) {
      lo = mid + 1u;
    } else {
      hi = mid;
    }
  }
  return -1;
}

GTAVI_SHARED uint32_t gtavi_vp_slot_label_key(uint32_t cat) {
  const int32_t idx = gtavi_vp_shop_leaf_index(cat);
  return idx >= 0 ? k_shop_leaf_text_key[idx] : cat;
}

// The text shown when the game has no name for a category: the hand table, then the generated
// identifier table, then the stock shop-leaf table.
static const char* gtavi_vp_label_info(uint32_t cat, int* is_baked) {
  if (is_baked) {
    *is_baked = 0;
  }
  const char* name = gtavi_vp_fallback(cat);
  uint32_t lo = 0, hi = GTAVI_PART_NAMES;
  while (!name && lo < hi) {
    const uint32_t mid = (lo + hi) / 2u;
    if (k_part_name_hash[mid] == cat) {
      name = k_part_name_text[mid];
    } else if (k_part_name_hash[mid] < cat) {
      lo = mid + 1u;
    } else {
      hi = mid;
    }
  }
  if (!name) {
    const int32_t idx = gtavi_vp_shop_leaf_index(cat);
    if (idx >= 0) {
#if GTAVI_GAME_TEXT_BAKED
      name = k_shop_leaf_baked[idx];
      if (name && is_baked) {
        *is_baked = 1;
      }
#endif
      if (!name) {
        name = k_shop_leaf_derived[idx];
      }
    }
  }
  return name;
}

GTAVI_SHARED const char* gtavi_vp_label(uint32_t cat) {
  return gtavi_vp_label_info(cat, 0);
}

const char* gtavi_vparts_category_label(uint32_t cat) {
  return gtavi_vp_label(cat);
}

int gtavi_vparts_category_is_baked(uint32_t cat) {
  int baked = 0;
  (void)gtavi_vp_label_info(cat, &baked);
  return baked;
}

// Guarded, counted raw loads: in the user range, naturally aligned. A refused load counts in
// vp_bad_ptr and returns 0 (nothing read); one that was made counts in vp_reads_tick.
static int gtavi_vp_counted(gtavi_worker_mem* m, int made) {
  if (made) {
    m->vp_reads_tick++;
  } else {
    m->vp_bad_ptr++;
  }
  return made;
}

static int gtavi_vp_rd8(gtavi_worker_mem* m, uint64_t p, uint32_t* v) {
  return gtavi_vp_counted(m, gtavi_rd8_at(p, v));
}

GTAVI_SHARED GTAVI_OUTLINE int gtavi_vp_rd32(gtavi_worker_mem* m, uint64_t p, uint32_t* v) {
  return gtavi_vp_counted(m, gtavi_rd32_at(p, v));
}

GTAVI_SHARED GTAVI_OUTLINE int gtavi_vp_rd64(gtavi_worker_mem* m, uint64_t p, uint64_t* v) {
  return gtavi_vp_counted(m, gtavi_rd64_at(p, v));
}

// One registry header through its global: the object, its count (<= max) and offsets array.
// `need` = 0 accepts an empty registry (no offsets array).
static int gtavi_vp_reg(gtavi_worker_mem* m, uint64_t global, uint32_t max, int need, uint64_t* reg,
                        uint32_t* n, uint64_t* offs) {
  uint64_t r = 0;
  uint64_t o = 0;
  uint32_t c = 0;
  if (!gtavi_vp_rd64(m, global, &r) || !gtavi_rd_ptr(r, GTAVI_VREG_SORTED_OFF + 8u) ||
      !gtavi_vp_rd32(m, r + GTAVI_VREG_COUNT_OFF, &c) ||
      !gtavi_vp_rd64(m, r + GTAVI_VREG_OFFSETS_OFF, &o)) {
    return 0;
  }
  if (c > max || (need && !c) || (c && (!gtavi_rd_range(o, (uint64_t)c * 4u) || (o & 3u)))) {
    m->vp_bad_ptr++;
    return 0;
  }
  *reg = r;
  *n = c;
  *offs = c ? o : 0;
  return 1;
}

// Read the resource base and the three registry headers. store = 1 records them (the bind);
// store = 0 returns 1 only when nothing changed since (each walk tick, and a save).
GTAVI_SHARED int gtavi_vp_snapshot(gtavi_worker_mem* m, int store) {
  uint64_t base = 0, ir = 0, io = 0, cr = 0, co = 0, pr = 0, po = 0;
  uint32_t in = 0, cn = 0, pn = 0, s0 = 0, s1 = 0;
  if (!gtavi_vp_rd64(m, m->vp_res_base_addr, &base) || !gtavi_rd_ptr(base, 8) ||
      !gtavi_vp_reg(m, m->vp_item_reg_addr, GTAVI_VPARTS_ITEM_MAX, 1, &ir, &in, &io) ||
      !gtavi_vp_rd8(m, ir + GTAVI_VREG_SORTED_OFF, &s0) ||
      !gtavi_vp_rd8(m, ir + GTAVI_VREG_SORTED_OFF + 1u, &s1) ||
      !gtavi_vp_reg(m, m->vp_comp_reg_addr, GTAVI_VPARTS_COMP_MAX, 0, &cr, &cn, &co) ||
      !gtavi_vp_reg(m, m->vp_preset_reg_addr, GTAVI_VPARTS_COMP_MAX, 0, &pr, &pn, &po)) {
    return 0;
  }
  const int sorted = s0 == 1u && s1 != 1u;  // the game's own binary-search condition
  if (!store) {
    return base == m->vp_base && ir == m->vp_item_reg && io == m->vp_item_offs &&
           in == m->vp_item_n && sorted == m->vp_item_sorted && cr == m->vp_comp_reg &&
           co == m->vp_comp_offs && cn == m->vp_comp_n && pr == m->vp_preset_reg &&
           po == m->vp_preset_offs && pn == m->vp_preset_n;
  }
  m->vp_base = base;
  m->vp_item_reg = ir;
  m->vp_item_offs = io;
  m->vp_item_n = in;
  m->vp_item_sorted = sorted;
  m->vp_comp_reg = cr;
  m->vp_comp_offs = co;
  m->vp_comp_n = cn;
  m->vp_preset_reg = pr;
  m->vp_preset_offs = po;
  m->vp_preset_n = pn;
  return 1;
}

// Entry i of a registry: base + offsets[i], or 0 (offset 0, past GTAVI_VPARTS_OFF_MAX, or a
// pointer that fails its guard).
static uint64_t gtavi_vp_entry(gtavi_worker_mem* m, uint64_t offs, uint32_t i) {
  uint32_t off = 0;
  if (!gtavi_vp_rd32(m, offs + 4ull * i, &off) || !off) {
    return 0;
  }
  const uint64_t e = m->vp_base + off;
  if (off >= GTAVI_VPARTS_OFF_MAX || !gtavi_rd_ptr(e, GTAVI_VCOMP_MODEL_OFF + 8u)) {
    m->vp_bad_ptr++;
    return 0;
  }
  return e;
}

// The item registry entry for `token`, by binary search, as the game does when the registry says it
// is sorted (at most 20 probes). 0 = the search ended without it, so the game does not have the
// item. GTAVI_VP_ITEM_UNREAD = a read on its path failed, which says nothing about that.
#define GTAVI_VP_ITEM_UNREAD 1ull
static uint64_t gtavi_vp_item(gtavi_worker_mem* m, uint32_t token) {
  int32_t lo = 0;
  int32_t hi = (int32_t)m->vp_item_n - 1;
  for (uint32_t probe = 0; lo <= hi && probe < 20u; ++probe) {
    const int32_t mid = (int32_t)((uint32_t)(lo + hi) >> 1);
    const uint64_t e = gtavi_vp_entry(m, m->vp_item_offs, (uint32_t)mid);
    uint32_t key = 0;
    if (!e || !gtavi_vp_rd32(m, e + GTAVI_VENT_KEY_OFF, &key)) {
      return GTAVI_VP_ITEM_UNREAD;
    }
    if (key == token) {
      return e;
    }
    if (key < token) {
      lo = mid + 1;
    } else {
      hi = mid - 1;
    }
  }
  return 0;  // 20 probes end the search of any registry the snapshot accepts
}

// The name key of item `item` from the game's item database, as the stock shop scripts ask it; 0
// when the catalog has none (the part stays numbered) or outside the part names diagnostic. Asked
// only for a part that is kept, and counted as one of the tick's reads.
static uint32_t gtavi_pn_key(gtavi_worker_mem* m, uint32_t item) {
  if (!m->pn_enabled || !item || !GTAVI_NAT(m, ITEMDATABASE_LOCALIZATION_GET_VALUE)) {
    return item;
  }
  m->vp_reads_tick++;
  m->world_call.args[0] = item;
  m->world_call.args[1] = GTAVI_PN_NAME_TYPE;
  m->world_call.args[2] = 0;
  m->world_call.args[3] = 0;
  const uint32_t key =
      (uint32_t)gtavi_invoke(m, GTAVI_N_ITEMDATABASE_LOCALIZATION_GET_VALUE, 4, GTAVI_PLAIN);
  m->pn_last_item = item;
  m->pn_last_key = key;
  if (key) {
    m->pn_keys++;
  } else {
    m->pn_no_key++;
  }
  return key;
}

// The token's category and label: 1, or 0 when it is missing, disabled, of another kind, or a guard
// failed. `label` is the item definition's id (a catalog key, not a text key); the part names
// diagnostic turns a kept part's into its name key (gtavi_pn_key), elsewhere the rows number it.
static uint32_t gtavi_shop_lower_bound(const uint32_t* keys, uint32_t count, uint32_t key) {
  uint32_t lo = 0, hi = count;
  while (lo < hi) {
    const uint32_t mid = lo + (hi - lo) / 2u;
    if (keys[mid] < key) {
      lo = mid + 1;
    } else {
      hi = mid;
    }
  }
  return lo;
}

#define GTAVI_SHOP_COUNT(table) ((uint32_t)(sizeof(table) / sizeof((table)[0])))
static uint8_t gtavi_vp_shop_mask(gtavi_worker_mem* m, uint64_t def, uint32_t cat, uint32_t item) {
  const uint32_t explicit = gtavi_shop_lower_bound(gtavi_shop_explicit,
                                                    GTAVI_SHOP_COUNT(gtavi_shop_explicit), item);
  uint8_t mask = explicit < GTAVI_SHOP_COUNT(gtavi_shop_explicit) &&
                         gtavi_shop_explicit[explicit] == item
                     ? gtavi_shop_explicit_masks[explicit]
                     : 0;
  const uint32_t priced = gtavi_shop_lower_bound(gtavi_shop_priced_items,
                                                  GTAVI_SHOP_COUNT(gtavi_shop_priced_items), item);
  if (priced == GTAVI_SHOP_COUNT(gtavi_shop_priced_items) || gtavi_shop_priced_items[priced] != item) {
    return mask;
  }
  for (uint32_t i = 0; i < GTAVI_SHOP_COUNT(gtavi_shop_slots); ++i) {
    const gtavi_shop_slot* slot = &gtavi_shop_slots[i];
    if (slot->category > cat) {
      break;
    }
    if (slot->category != cat) {
      continue;
    }
    mask |= slot->direct_mask & GTAVI_SHOP_MASK;
    uint32_t family = 0;
    if (slot->family_count && mask != (GTAVI_SHOP_CAR | GTAVI_SHOP_BIKE) &&
        gtavi_vp_rd32(m, def + GTAVI_VITEM_DEF_FAMILY_OFF, &family)) {
      const uint32_t off = slot->first_family;
      const uint32_t k = gtavi_shop_lower_bound(&gtavi_shop_families[off], slot->family_count, family);
      if (k < slot->family_count && gtavi_shop_families[off + k] == family) {
        mask |= gtavi_shop_family_masks[off + k];
      }
    }
    break;
  }
  return mask;
}

static uint8_t gtavi_vp_shop_fee_mask(uint32_t cat) {
  for (uint32_t i = 0; i < GTAVI_SHOP_COUNT(gtavi_shop_slots); ++i) {
    const gtavi_shop_slot* slot = &gtavi_shop_slots[i];
    if (slot->category > cat) {
      break;
    }
    if (slot->category == cat) {
      return (uint8_t)((slot->direct_mask >> GTAVI_SHOP_FEE_SHIFT) & GTAVI_SHOP_MASK);
    }
  }
  return 0;
}
#undef GTAVI_SHOP_COUNT

// Only an option-list lookup can lose a category. A later lookup for an unlisted part's
// label must not change the walk's coverage. 1 resolved, 0 disabled, -1 no such item, -2 it could
// not be read.
static int gtavi_vp_resolve_item(gtavi_worker_mem* m, uint32_t token, uint32_t* cat,
                                 uint32_t* label, uint8_t* shop) {
  const uint64_t e = gtavi_vp_item(m, token);
  uint32_t en = 0;
  if (e <= GTAVI_VP_ITEM_UNREAD || !gtavi_vp_rd8(m, e + GTAVI_VENT_ENABLED_OFF, &en)) {
    m->vp_item_miss++;
    return e ? -2 : -1;
  }
  if (en != 1u) {
    m->vp_item_miss++;
    return 0;
  }
  uint64_t vt = 0;
  if (m->vp_item_vtable && (!gtavi_vp_rd64(m, e, &vt) || vt != m->vp_item_vtable)) {
    m->vp_vtable_miss++;
    return -2;
  }
  uint64_t def = 0;
  uint32_t key = 0;
  if (!gtavi_vp_rd64(m, e + GTAVI_VENT_DEF_OFF, &def) ||
      !gtavi_vp_rd32(m, def + GTAVI_VITEM_DEF_CATEGORY_OFF, cat) ||
      !gtavi_vp_rd32(m, def + GTAVI_VITEM_DEF_LABEL_OFF, label)) {
    m->vp_item_miss++;
    return -2;
  }
  if (shop) {
    *shop = gtavi_vp_shop_mask(m, def, *cat, *label);
  }
  if (gtavi_vp_rd32(m, def + GTAVI_VITEM_DEF_KEY_OFF, &key) && key == token) {
    m->vp_key_ok++;
  }
  return 1;
}

GTAVI_SHARED int gtavi_vp_item_info(gtavi_worker_mem* m, uint32_t token, uint32_t* cat,
                                    uint32_t* label, uint8_t* shop) {
  return gtavi_vp_resolve_item(m, token, cat, label, shop) > 0;
}

GTAVI_SHARED int gtavi_vp_cat_index(gtavi_worker_mem* m, uint32_t cat) {
  for (uint32_t i = 0; i < m->vp_ncat; ++i) {
    if (m->vp_cat[i] == cat) {
      return (int)i;
    }
  }
  if (m->vp_ncat >= GTAVI_VPARTS_MAX_CATS) {
    return -1;
  }
  m->vp_cat[m->vp_ncat] = cat;
  m->vp_cat_count[m->vp_ncat] = 0;
  m->vp_cat_shop[m->vp_ncat] = 0;
  m->vp_cat_read[m->vp_ncat] = 0;
  return (int)m->vp_ncat++;
}

// Places of the category table the walk keeps free: one for each recorded category that held a part
// as found and that no list has named yet. The car's lists can stop naming one, with another kit
// for example, and Restore As Found needs a slot to put that part back.
static uint32_t gtavi_vp_kept_places;

// The index of a category the lists name, or -1 when only kept places are left.
static int gtavi_vp_meet_cat(gtavi_worker_mem* m, uint32_t cat) {
  if (gtavi_vp_find_cat(m, cat) == m->vp_ncat) {
    uint32_t found = 0;
    gtavi_vp_stock_get(gtavi_vp_rec(m), cat, &found);
    if (found) {
      gtavi_vp_kept_places--;  // this one was kept for it
    } else if (m->vp_ncat + gtavi_vp_kept_places >= GTAVI_VPARTS_MAX_CATS) {
      return -1;
    }
  }
  return gtavi_vp_cat_index(m, cat);
}

static int gtavi_vp_listed(const gtavi_worker_mem* m, uint32_t token) {
  for (uint32_t i = 0; i < m->vp_n; ++i) {
    if (m->vp_tok[i] == token) {
      return 1;
    }
  }
  return 0;
}

// One option-list token: resolved, kept once, unless its category is excluded.
GTAVI_SHARED void gtavi_vp_add(gtavi_worker_mem* m, uint32_t token) {
  m->vp_hashes++;
  if (!token || token == 0xffffffffu || gtavi_vp_listed(m, token)) {  // reserved values
    return;
  }
  uint32_t cat = 0;
  uint32_t label = 0;
  uint8_t shop = 0;
  const int found = gtavi_vp_resolve_item(m, token, &cat, &label, &shop);
  if (found == -1) {
    // The game cannot fit an option it does not have, so leaving it out hides no part of the car.
    if (!m->vp_left_out++) {
      m->vp_left_tok = token;
    }
    return;
  }
  if (found <= 0) {
    // One that could not be read may be the fitted part, in a category nothing else names.
    if (found && !m->vp_lost_tok) {
      m->vp_lost_tok = token;
    }
    m->vp_walk_incomplete |= found < 0;
    return;
  }
  if (gtavi_vp_excluded(cat)) {
    m->vp_excluded++;
    return;
  }
  const int ci = gtavi_vp_meet_cat(m, cat);
  if (ci < 0 || m->vp_n >= GTAVI_VPARTS_MAX_PARTS) {
    m->vp_dropped++;
    if (ci < 0) {
      m->vp_drop_cat_tokens++;
    } else {
      m->vp_drop_parts++;
    }
    return;
  }
  m->vp_tok[m->vp_n] = token;
  gtavi_vp_part_label[m->vp_n] = gtavi_pn_key(m, label);
  m->vp_shop[m->vp_n] = shop;
  m->vp_cat_shop[ci] |= shop;
  m->vp_tcat[m->vp_n] = (uint16_t)ci;
  m->vp_unlisted[m->vp_n / 32u] &= ~(1u << (m->vp_n % 32u));
  m->vp_n++;
  m->vp_cat_count[ci]++;
  if (m->vp_list_from_recipe) {
    m->vp_recipe_parts++;
  }
}

// Point the resolver at an entry's definition array {cap, count, u32* data} at list_off: 1, or 0
// for an empty list or a failed guard.
static int gtavi_vp_list(gtavi_worker_mem* m, uint64_t entry, uint32_t list_off) {
  uint64_t def = 0;
  uint64_t data = 0;
  uint32_t n = 0;
  if (!gtavi_vp_rd64(m, entry + GTAVI_VENT_DEF_OFF, &def)) {
    m->vp_walk_incomplete = 1;
    return 0;
  }
  if (!gtavi_rd_ptr(def, list_off + 16u)) {
    m->vp_bad_ptr++;
    m->vp_walk_incomplete = 1;
    return 0;
  }
  if (!gtavi_vp_rd32(m, def + list_off + 4u, &n) || !gtavi_vp_rd64(m, def + list_off + 8u, &data)) {
    m->vp_walk_incomplete = 1;
    return 0;
  }
  if (!n) {
    return 0;
  }
  if (n > GTAVI_VPARTS_LIST_MAX || !gtavi_rd_range(data, (uint64_t)n * 4u) || (data & 3u)) {
    m->vp_bad_ptr++;
    m->vp_walk_incomplete = 1;
    return 0;
  }
  m->vp_list = data;
  m->vp_list_n = n;
  m->vp_list_i = 0;
  return 1;
}

// Preset-registry entry i: -1 not the vehicle's recipe, 0 the recipe without a usable list, 1 the
// recipe with its list queued.
GTAVI_SHARED int gtavi_vp_scan_recipe(gtavi_worker_mem* m, uint32_t i) {
  const uint64_t e = gtavi_vp_entry(m, m->vp_preset_offs, i);
  uint32_t key = 0;
  uint32_t en = 0;
  uint64_t vt = 0;
  if (!e || !gtavi_vp_rd32(m, e + GTAVI_VENT_KEY_OFF, &key)) {
    m->vp_walk_incomplete = 1;
    return -1;
  }
  if (key != m->vp_recipe) {
    return -1;
  }
  if (!gtavi_vp_rd8(m, e + GTAVI_VENT_ENABLED_OFF, &en)) {
    m->vp_walk_incomplete = 1;
    return -1;
  }
  if (en != 1u) {
    return -1;
  }
  if (m->vp_preset_vtable && (!gtavi_vp_rd64(m, e, &vt) || vt != m->vp_preset_vtable)) {
    m->vp_vtable_miss++;
    m->vp_walk_incomplete = 1;
    return -1;
  }
  m->vp_recipe_found = 1;
  return gtavi_vp_list(m, e, GTAVI_VPRESET_DEF_LIST_OFF);
}

// Component-registry entry i: 1 when it belongs to the vehicle's model and its list is queued.
GTAVI_SHARED int gtavi_vp_scan_comp(gtavi_worker_mem* m, uint32_t i) {
  m->vp_comp_seen++;
  const uint64_t e = gtavi_vp_entry(m, m->vp_comp_offs, i);
  uint64_t model = 0;
  if (!e || !gtavi_vp_rd64(m, e + GTAVI_VCOMP_MODEL_OFF, &model)) {
    m->vp_walk_incomplete = 1;
    return 0;
  }
  if (model != m->vp_model) {
    return 0;
  }
  uint64_t vt = 0;
  uint32_t en = 0;
  if (m->vp_comp_vtable && (!gtavi_vp_rd64(m, e, &vt) || vt != m->vp_comp_vtable)) {
    m->vp_vtable_miss++;
    m->vp_walk_incomplete = 1;
    return 0;
  }
  if (!gtavi_vp_rd8(m, e + GTAVI_VENT_ENABLED_OFF, &en)) {
    m->vp_walk_incomplete = 1;
    return 0;
  }
  if (en != 1u) {
    return 0;
  }
  m->vp_comp_match++;
  return gtavi_vp_list(m, e, GTAVI_VCOMP_DEF_LIST_OFF);
}

// Index of `token` among category ci's parts, or -1.
GTAVI_SHARED int32_t gtavi_vp_index_of(const gtavi_worker_mem* m, uint32_t ci, uint32_t token,
                                       int listed_only) {
  if (!token) {
    return -1;
  }
  int32_t k = 0;
  for (uint32_t i = 0; i < m->vp_n; ++i) {
    if (m->vp_tcat[i] == ci) {
      if (m->vp_tok[i] == token) {
        return listed_only && (m->vp_unlisted[i / 32u] & (1u << (i % 32u))) ? -1 : k;
      }
      ++k;
    }
  }
  return -1;
}

// The vp_tok index of category ci's part `index`, or -1.
GTAVI_SHARED int32_t gtavi_vp_nth(const gtavi_worker_mem* m, uint32_t ci, uint32_t index) {
  uint32_t k = 0;
  for (uint32_t i = 0; i < m->vp_n; ++i) {
    if (m->vp_tcat[i] == ci && k++ == index) {
      return (int32_t)i;
    }
  }
  return -1;
}

GTAVI_SHARED gtavi_vparts_stock* gtavi_vp_rec(gtavi_worker_mem* m) {
  return m->vp_stock_rec >= 0 && m->vp_stock_rec < (int32_t)GTAVI_VPARTS_STOCK_VEH
             ? &m->vp_stock[m->vp_stock_rec]
             : 0;
}

// Paint can run without the parts list open. Only count a body coat if this list recorded it.
GTAVI_SHARED void gtavi_vp_stock_changed(gtavi_worker_mem* m, const uint64_t veh[2], uint64_t ent,
                                         uint32_t id, uint32_t cat) {
  for (uint32_t i = 0; i < GTAVI_VPARTS_STOCK_VEH; ++i) {
    gtavi_vparts_stock* stock = &m->vp_stock[i];
    uint32_t found;
    if (!stock->changed && stock->ent == ent && stock->id == id &&
        gtavi_same_veh(stock->veh, veh) && (!cat || gtavi_vp_stock_get(stock, cat, &found))) {
      stock->changed = 1;
    }
  }
}

// Prefer a free entry, then the oldest car the menu has not changed.
GTAVI_SHARED void gtavi_vp_stock_bind(gtavi_worker_mem* m) {
  uint32_t pick = 0;
  gtavi_vp_kept_places = 0;
  for (uint32_t i = 0; i < GTAVI_VPARTS_STOCK_VEH; ++i) {
    gtavi_vparts_stock* r = &m->vp_stock[i];
    if (gtavi_same_veh(r->veh, m->vp_veh) && r->ent == m->vp_ent && r->id == m->vp_id &&
        r->model == m->vp_model) {
      r->used_tick = m->tick_count;
      m->vp_stock_rec = (int32_t)i;
      for (uint32_t k = 0; k < r->n; ++k) {
        gtavi_vp_kept_places += r->tok[k] != 0;
      }
      return;
    }
    const gtavi_vparts_stock* oldest = &m->vp_stock[pick];
    if (!(oldest->veh[0] || oldest->veh[1])) {
      continue;
    }
    if (!(r->veh[0] || r->veh[1]) ||
        (r->changed == oldest->changed ? r->used_tick < oldest->used_tick : !r->changed)) {
      pick = i;
    }
  }
  gtavi_vparts_stock* r = &m->vp_stock[pick];
  r->veh[0] = m->vp_veh[0];
  r->veh[1] = m->vp_veh[1];
  r->ent = m->vp_ent;
  r->model = m->vp_model;
  r->id = m->vp_id;
  r->used_tick = m->tick_count;
  r->n = 0;
  r->incomplete = 0;
  r->changed = 0;
  m->vp_stock_rec = (int32_t)pick;
}

GTAVI_SHARED int gtavi_vp_stock_get(const gtavi_vparts_stock* r, uint32_t cat, uint32_t* tok) {
  for (uint32_t i = 0; r && i < r->n && i < GTAVI_VPARTS_MAX_SLOTS; ++i) {
    if (r->cat[i] == cat) {
      *tok = r->tok[i];
      return 1;
    }
  }
  return 0;
}

// Make sure `token` (a readback or an as-found part) is in category ci's list: appended as
// unlisted when the walked lists did not name it. Its label is looked up while the tick's read
// budget lasts (0 otherwise).
GTAVI_SHARED void gtavi_vp_ensure(gtavi_worker_mem* m, uint32_t ci, uint32_t token) {
  if (!token || gtavi_vp_index_of(m, ci, token, 0) >= 0) {
    return;
  }
  if (m->vp_n >= GTAVI_VPARTS_MAX_PARTS) {
    m->vp_dropped++;
    m->vp_drop_parts++;
    return;
  }
  uint32_t cat = 0;
  uint32_t label = 0;
  if (m->vp_reads_tick >= GTAVI_VPARTS_READS_PER_TICK ||
      !gtavi_vp_item_info(m, token, &cat, &label, 0) || cat != m->vp_cat[ci]) {
    label = 0;
  } else {
    label = gtavi_pn_key(m, label);
  }
  m->vp_tok[m->vp_n] = token;
  gtavi_vp_part_label[m->vp_n] = label;
  m->vp_shop[m->vp_n] = 0;
  m->vp_tcat[m->vp_n] = (uint16_t)ci;
  m->vp_unlisted[m->vp_n / 32u] |= 1u << (m->vp_n % 32u);
  m->vp_n++;
  m->vp_cat_count[ci]++;
}

// A coat read for the first time: the car's own, or the one from before the menu's paint. Asked
// with the reading: that paint can go on or come off before the list is complete.
GTAVI_SHARED void gtavi_vp_coat_found(const gtavi_worker_mem* m, gtavi_vparts_stock* r,
                                      uint32_t cat, uint32_t fitted) {
  const gtavi_paint_record* other = &m->paint_other;
  int32_t z;
  if (!gtavi_paint_cat_part(cat, &z, 0)) return;
  const uint32_t bit = gtavi_paint_colour_bit(z);
  r->coat[z] = fitted;
  if ((m->paint_ours & bit) && r->ent == m->paint_veh_ent && r->id == m->paint_veh_id &&
      gtavi_same_veh(r->veh, m->paint_veh)) {
    r->coat[z] = m->paint_orig_layer[z];
  } else if ((other->paint_ours & bit) && r->ent == other->paint_veh_ent &&
             r->id == other->paint_veh_id && gtavi_same_veh(r->veh, other->paint_veh)) {
    r->coat[z] = other->paint_orig_layer[z];
  }
}

// What each category held the first time it was read on this vehicle: as found. Kept also for a
// category that is no slot, because a part fitted there later was not found on the car. If the walk
// lost a category or the record has no room for it, the record stays incomplete: another part can
// change that category, so a later reading would not be what the car had.
static void gtavi_vp_record_found(gtavi_worker_mem* m) {
  gtavi_vparts_stock* r = gtavi_vp_rec(m);
  if (!r) {
    return;
  }
  if (m->vp_walk_incomplete || m->vp_drop_cat_tokens) {
    r->incomplete |= GTAVI_VPARTS_LACKS_PARTS;
  }
  uint32_t tok = 0;
  for (uint32_t ci = 0; ci < m->vp_ncat; ++ci) {
    if (gtavi_vp_stock_get(r, m->vp_cat[ci], &tok)) {
      continue;
    }
    if (r->n == GTAVI_VPARTS_MAX_SLOTS) {
      r->incomplete |= GTAVI_VPARTS_LACKS_PARTS;
      return;
    }
    r->cat[r->n] = m->vp_cat[ci];
    r->tok[r->n] = (uint32_t)m->vp_cat_read[ci];
    r->n++;
  }
}

// A slot's installed and as-found indexes.
GTAVI_SHARED void gtavi_vp_slot_marks(gtavi_worker_mem* m, uint32_t s) {
  const uint32_t ci = m->vp_slot_cat[s];
  const uint32_t cur = (uint32_t)m->vp_cat_read[ci];
  uint32_t stock = cur;
  gtavi_vp_stock_get(gtavi_vp_rec(m), m->vp_cat[ci], &stock);
  m->vp_slot_inst[s] = (int16_t)gtavi_vp_index_of(m, ci, cur, 0);
  m->vp_slot_stock[s] = (int16_t)gtavi_vp_index_of(m, ci, stock, 0);
}

// The categories that belong to the car's build are its slots: the ones that offer two or more
// parts, hold a part now, or held one as found.
static void gtavi_vp_add_slot(gtavi_worker_mem* m, uint32_t ci) {
  uint32_t found = 0;
  gtavi_vp_stock_get(gtavi_vp_rec(m), m->vp_cat[ci], &found);
  if (m->vp_cat_count[ci] < 2u && !m->vp_cat_read[ci] && !found) {
    return;
  }
  if (m->vp_nslots >= GTAVI_VPARTS_MAX_SLOTS) {
    m->vp_dropped++;
    m->vp_drop_slots++;
    return;
  }
  m->vp_slot_cat[m->vp_nslots++] = (uint16_t)ci;
}

// The walk's end: slots (known categories in k_vp_names order, then the rest as met), their
// as-found parts recorded once per vehicle, installed and as-found indexes.
GTAVI_SHARED void gtavi_vp_finalize(gtavi_worker_mem* m) {
  gtavi_vp_record_found(m);
  // Row-fee shop leaves whose parts carry no per-item cash price (such as Window Tints): keep
  // their walked parts in the shop list whenever no part in the slot matched a per-item price.
  for (uint32_t ci = 0; ci < m->vp_ncat; ++ci) {
    const uint8_t fee = gtavi_vp_shop_fee_mask(m->vp_cat[ci]);
    const uint8_t missing = fee & (uint8_t)~m->vp_cat_shop[ci];
    if (!missing) {
      continue;
    }
    m->vp_cat_shop[ci] |= missing;
    for (uint32_t i = 0; i < m->vp_n; ++i) {
      if (m->vp_tcat[i] == ci && !(m->vp_unlisted[i / 32u] & (1u << (i % 32u)))) {
        m->vp_shop[i] |= missing;
      }
    }
  }
  m->vp_nslots = 0;
  for (uint32_t k = 0; k < GTAVI_VP_NAMES; ++k) {
    for (uint32_t ci = 0; ci < m->vp_ncat; ++ci) {
      if (m->vp_cat[ci] == k_vp_names[k].hash) {
        gtavi_vp_add_slot(m, ci);
      }
    }
  }
  for (uint32_t ci = 0; ci < m->vp_ncat; ++ci) {
    if (!gtavi_vp_fallback(m->vp_cat[ci])) {
      gtavi_vp_add_slot(m, ci);
    }
  }
  for (uint32_t s = 0; s < m->vp_nslots; ++s) {
    gtavi_vp_slot_marks(m, s);
  }
}
