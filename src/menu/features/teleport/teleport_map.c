// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) RaringM
// Teleport > Map Icons and World > Map Reveal: reads the icons on the game's map, and discovers map
// regions.

#include "generated/map_sweep_gaps.h"
#include "menu/core/worker_internal.h"
#include "menu/features/people/people.h"
#include "menu/features/teleport/teleport.h"
#include "menu/features/teleport/teleport_pages_places.h"
#include "menu/ui/menu_catalog.h"

// --- Teleport > Map Icons. ---
// A list built from the game's live map icons ("blips"): every live, enabled blip with a position,
// each teleporting to where it was when the list was made.
//
// A blip carries a list of styles. It goes in the lowest category among those named in the table
// below, else under Other as "Icon N", and its first style is recorded. The names are
// joaat("blip_style_" + name) of the style names that the game's own text uses for inline icons
// (data_concat.rpf); 16 of them also appear in the game's scripts. Read-only, and on the game
// thread only (the row hook and the browser run there).
#define IC(c) GTAVI_ICON_CAT_##c
typedef struct {
  uint32_t hash;
  uint32_t cat;
  const char* label;  // NULL for modifiers and skipped styles
} gtavi_blip_style_name;
static const gtavi_blip_style_name k_blip_styles[] = {
    {0xae2e41b1u, IC(ACTIVITY), "Racing Drone"},               // act_racing_drone
    {0x76743d16u, IC(ACTIVITY), "Fishing"},                    // activity_fishing
    {0x1418c1ffu, IC(ACTIVITY), "Golf"},                       // activity_golf
    {0x9b6fe598u, IC(ACTIVITY), "Gun Range"},                  // activity_gun_range
    {0xa0bacba5u, IC(ACTIVITY), "Gym"},                        // activity_gym
    {0x7ffb3275u, IC(ACTIVITY), "Meditation"},                 // activity_meditation
    {0xdce5cdf5u, IC(ACTIVITY), "Nightclub"},                  // activity_nightclub
    {0x029ccc7fu, IC(ACTIVITY), "Racing Offroad"},             // activity_racing_offroad
    {0xf6d28198u, IC(ACTIVITY), "Racing Street"},              // activity_racing_street
    {0x69a671f1u, IC(ACTIVITY), "Rusty"},                      // activity_rusty
    {0x871cfc35u, IC(PICKUP), "Ambient Bag"},                  // ambient_bag
    {0xf06fdad8u, IC(MOD), 0},                                 // cash_dollar_sign
    {0x9126ba8eu, IC(MOD), 0},                                 // cash_pay_app_neg
    {0x6dbd411au, IC(PICKUP), "Cash Type Nightclub"},          // cash_type_nightclub
    {0x4ffd8170u, IC(PICKUP), "Cash Type Pay App"},            // cash_type_pay_app
    {0x1ba92d08u, IC(PICKUP), "Cash Type Payment App"},        // cash_type_payment_app
    {0xffed303cu, IC(MOD), 0},                                 // cash_type_payment_app_negative
    {0xba237ff3u, IC(MOD), 0},                                 // cash_type_pckt_neg
    {0xe2d7e646u, IC(PICKUP), "Cash Type Pocket"},             // cash_type_pocket
    {0xd251b5b1u, IC(PICKUP), "Cash Type Robbery"},            // cash_type_robbery
    {0xe4070ebeu, IC(PICKUP), "Cash Type Social"},             // cash_type_social
    {0x6cd4a9afu, IC(PICKUP), "Cash Type Stash"},              // cash_type_stash
    {0x3ea0a440u, IC(SKIP), 0},                                // center
    {0xa41c8e01u, IC(SKIP), 0},                                // north
    {0x000eb4fau, IC(PICKUP), "Collect Kenton Trsr"},          // collect_kenton_trsr
    {0x35fa3557u, IC(PICKUP), "Collectible Card"},             // collectible_card
    {0x0930f23cu, IC(PICKUP), "Collectible Doubloons"},        // collectible_doubloons
    {0x9b46318au, IC(PICKUP), "Collectible Meteorite"},        // collectible_meteorite
    {0x4108b4dfu, IC(PICKUP), "Collectible New"},              // collectible_new
    {0xd3ed2a0eu, IC(PICKUP), "Collectible Vehicle"},          // collectible_vehicle
    {0xb1eb2c1du, IC(PICKUP), "Collectible Vinyl"},            // collectible_vinyl
    {0xa767f7d0u, IC(PICKUP), "Collectible Watch"},            // collectible_watch
    {0x318c617cu, IC(PEOPLE), "Enemy"},                        // enemy
    {0x76c17af4u, IC(STORE), "Fence Hunter"},                  // fence_hunter
    {0x36e3b796u, IC(STORE), "Fence Pawn"},                    // fence_pawn
    {0x5f7bcb15u, IC(STORE), "Fence Summon"},                  // fence_summon
    {0x2fb7127bu, IC(STORE), "Fence Vehicle"},                 // fence_vehicle
    {0xfaab68a9u, IC(PEOPLE), "Friendly"},                     // friendly
    {0x138641c4u, IC(HOME), "Garage"},                         // garage
    {0xc62ecc79u, IC(POLICE), "Heat Appearance"},              // heat_appearance
    {0x0dfc4f13u, IC(POLICE), "Heat Cctv Active"},             // heat_cctv_active
    {0x589e92a8u, IC(POLICE), "Heat Cctv Cloud"},              // heat_cctv_cloud
    {0xa186d16bu, IC(POLICE), "Heat Outfit"},                  // heat_outfit
    {0xd4c3a0acu, IC(POLICE), "Heat Partner"},                 // heat_partner
    {0xf31d9a7fu, IC(POLICE), "Heat Vehicle"},                 // heat_vehicle
    {0x0448800au, IC(POLICE), "Heat Weapon"},                  // heat_weapon
    {0x2302eb23u, IC(ACTIVITY), "Illegal Operation"},          // illegal_operation
    {0x4b5d9662u, IC(MOD), 0},                                 // lock
    {0x8df2b48cu, IC(MOD), 0},                                 // locked_relationshp_broken_02
    {0xa40b0cc4u, IC(HOME), "Mailbox Collect Money"},          // mailbox_collect_money
    {0x149e50a5u, IC(STORE), "Mod Specialist"},                // mod_specialist
    {0xb19d84b1u, IC(MOD), 0},                                 // new_item
    {0x1857a152u, IC(MISSION), "Objective"},                   // objective
    {0x9202e88eu, IC(HOME), "Parking Spot"},                   // parking_spot
    {0x4849ba91u, IC(PEOPLE), "Partner Together"},             // partner_together
    {0xfe6d78acu, IC(MOD), 0},                                 // person_vhcl_stsh_bag
    {0xf104c6d7u, IC(HOME), "Person Weapon Locker"},           // person_weapon_locker
    {0xd5287eccu, IC(VEHICLE), "Personal Vehicle"},            // personal_vehicle
    {0x7af2a916u, IC(MOD), 0},                                 // personal_vehicle_broken
    {0xad99477du, IC(MOD), 0},                                 // personal_vehicle_impounded
    {0xf2edb419u, IC(MOD), 0},                                 // personal_vehicle_stash_bag
    {0xb35c261au, IC(HOME), "Personal Wardrobe"},              // personal_wardrobe
    {0xbd02ac37u, IC(MISSION), "Side Mission"},                // picker_mission_side
    {0x0f92b664u, IC(MISSION), "Story Mission"},               // picker_mission_story
    {0x8853c862u, IC(MISSION), "Optional Mission"},            // picker_mission_story_optional
    {0x0cae480fu, IC(PICKUP), "Pickup Weap Collect"},          // pickup_weap_collect
    {0xf9cbfff2u, IC(PICKUP), "Pickup Weapon Collectible"},    // pickup_weapon_collectible
    {0x3e4a99d5u, IC(SKIP), 0},                                // player_stealth
    {0x310ab280u, IC(SKIP), 0},                                // player_visible
    {0x8b223d35u, IC(SKIP), 0},                                // psi_adrenaline
    {0x5f05fa9du, IC(SKIP), 0},                                // psi_health
    {0x41c5d920u, IC(SKIP), 0},                                // psi_health_adrenaline
    {0x61ba7e32u, IC(SKIP), 0},                                // psi_health_buffed
    {0x6a430ce0u, IC(SKIP), 0},                                // psi_spcl_ablty_buff
    {0x6f3ab728u, IC(SKIP), 0},                                // psi_special_ability
    {0xcc9561d4u, IC(SKIP), 0},                                // psi_special_ability_adrenaline
    {0xd2269062u, IC(SKIP), 0},                                // psi_special_ability_buffed
    {0x878c5e26u, IC(SKIP), 0},                                // psi_stamina
    {0xc05129adu, IC(SKIP), 0},                                // psi_stamina_adrenaline
    {0x0bdbb1cfu, IC(SKIP), 0},                                // psi_stamina_buffed
    {0xfbe1b64eu, IC(ACTIVITY), "Racing Class Offroad"},       // racing_class_offroad
    {0xca06c0c9u, IC(ACTIVITY), "Racing Class Street"},        // racing_class_street
    {0xfa79d23fu, IC(HOME), "Safehouse"},                      // safehouse
    {0x1521fb8fu, IC(HOME), "Safehouse Intimacy"},             // safehouse_intimacy
    {0x3e159d20u, IC(MISSION), "Safehouse Optional Mission"},  // safehouse_mission_optional
    {0x1eb0123au, IC(MISSION), "Safehouse Side Mission"},      // safehouse_mission_side
    {0x5f1cf977u, IC(MISSION), "Safehouse Story Mission"},     // safehouse_mission_story
    {0x39bf93abu, IC(STORE), "Bar"},                           // store_bar
    {0xe05d4f12u, IC(STORE), "Car Highend"},                   // store_car_highend
    {0x5899288du, IC(STORE), "Car Offrd"},                     // store_car_offrd
    {0x627b0d30u, IC(STORE), "Car Vintage"},                   // store_car_vintage
    {0x6fe5414au, IC(STORE), "Clothes"},                       // store_clothes
    {0xe796a576u, IC(STORE), "Convenience"},                   // store_convenience
    {0xf722e126u, IC(STORE), "Electronics"},                   // store_electronics
    {0x50e51b78u, IC(STORE), "Finance Bank"},                  // store_finance_bank
    {0x7fa1d5f3u, IC(STORE), "Finance Bank High Value"},       // store_finance_bank_high_value
    {0xfeaacdfbu, IC(STORE), "Finance Jewelry"},               // store_finance_jewelry
    {0x7cb769abu, IC(STORE), "Finance Loans"},                 // store_finance_loans
    {0xd71e648fu, IC(STORE), "Finance Pawn"},                  // store_finance_pawn
    {0x647798deu, IC(STORE), "Gas Station"},                   // store_gas_station
    {0x4d195bb9u, IC(STORE), "Gun"},                           // store_gun
    {0x3e61f5c6u, IC(STORE), "Liquor"},                        // store_liquor
    {0x7b92431bu, IC(STORE), "Mod Bike"},                      // store_mod_bike
    {0xfae591e8u, IC(STORE), "Mod Bike Amr"},                  // store_mod_bike_amr
    {0x10fceaa1u, IC(STORE), "Mod Bike Racing"},               // store_mod_bike_racing
    {0xd32979d1u, IC(STORE), "Mod Bke Offrd"},                 // store_mod_bke_offrd
    {0x5bcf0523u, IC(STORE), "Mod Bke Race"},                  // store_mod_bke_race
    {0x0c2d251eu, IC(STORE), "Mod Car"},                       // store_mod_car
    {0x09c41f9eu, IC(STORE), "Mod Car Donk"},                  // store_mod_car_donk
    {0x7f91f5beu, IC(STORE), "Mod Car Highend"},               // store_mod_car_highend
    {0x3fdb5061u, IC(STORE), "Mod Car Hotrod"},                // store_mod_car_hotrod
    {0x50ae2a6du, IC(STORE), "Mod Car Lowrdr"},                // store_mod_car_lowrdr
    {0x1df54b75u, IC(STORE), "Mod Car Muscle"},                // store_mod_car_muscle
    {0xb11c1495u, IC(STORE), "Mod Car Race"},                  // store_mod_car_race
    {0xf4f40f9bu, IC(STORE), "Mod Car Street"},                // store_mod_car_street
    {0xb549798bu, IC(STORE), "Mod Car Vinyl"},                 // store_mod_car_vinyl
    {0x4add1059u, IC(MOD), 0},                                 // store_offer
    {0x2aec5b5cu, IC(STORE), "Paynspray"},                     // store_paynspray
    {0xb10e6543u, IC(STORE), "Priority Store"},                // store_priority
    {0x87f0f086u, IC(MOD), 0},                                 // store_priority_mod
    {0x3a9ed049u, IC(STORE), "Tattoo"},                        // store_tattoo
    {0x41b6ed57u, IC(VEHICLE), "Temporary Vehicle"},           // temporary_vehicle
    {0x21cc972fu, IC(MOD), 0},                                 // tooltip_cash_dollar
    {0x28ed283eu, IC(VEHICLE), "Towable Atm"},                 // towable_atm
    {0xe975a031u, IC(MOD), 0},                                 // veh_stat_eng_broken
    {0x2e91b7c6u, IC(MOD), 0},                                 // veh_stat_eng_hi
    {0x2cb1cf26u, IC(MOD), 0},                                 // veh_stat_eng_low
    {0x1bfb8dedu, IC(MOD), 0},                                 // veh_stat_eng_med
    {0x9628d25eu, IC(MOD), 0},                                 // veh_stat_fuel_empty
    {0xbf89a917u, IC(MOD), 0},                                 // veh_stat_fuel_hi
    {0xf82ee5d8u, IC(MOD), 0},                                 // veh_stat_fuel_low
    {0x6c26aae5u, IC(MOD), 0},                                 // veh_stat_key_off
    {0x1accf199u, IC(MOD), 0},                                 // veh_stat_key_on
    {0xc5c9f722u, IC(MOD), 0},                                 // veh_stat_keyless_off
    {0xafa78a36u, IC(MOD), 0},                                 // veh_stat_keyless_on
    {0x2d8bd3eau, IC(MOD), 0},                                 // veh_stat_repair_high
    {0x7f1d13e1u, IC(MOD), 0},                                 // veh_stat_repair_low
    {0xb17946fau, IC(MOD), 0},                                 // veh_stat_repair_med
    {0x4734a707u, IC(MOD), 0},                                 // vehicle_stat_alm_idl
    {0xbca8f263u, IC(MOD), 0},                                 // vehicle_stat_alm_on
    {0xdfaa541du, IC(MOD), 0},                                 // vehicle_stat_bat_emp
    {0x1a9b90dau, IC(MOD), 0},                                 // vehicle_stat_bat_hi
    {0xd087d909u, IC(MOD), 0},                                 // vehicle_stat_bat_low
    {0x65262e8du, IC(MOD), 0},                                 // vehicle_stat_bat_med
    {0xab7163aau, IC(MOD), 0},                                 // vehicle_stat_bst_idl
    {0xa2edb08fu, IC(MOD), 0},                                 // vehicle_stat_bst_on
    {0xd07873fbu, IC(MOD), 0},                                 // vehicle_stat_trk_adv
    {0x3a1f13cdu, IC(MOD), 0},                                 // vehicle_stat_trk_int
    {0xe48f9c7fu, IC(MOD), 0},                                 // vehicle_status_boost_on
    {0x8a7fc59au, IC(MOD), 0},                                 // vehicle_status_fuel_medium
    {0x03540409u, IC(POLICE), "Wanted Heat Unknown"},          // wanted_heat_unknown
    {0x0b2d1beeu, IC(POLICE), "Wanted Star Heat"},             // wanted_star_heat
    {0x71764b84u, IC(POLICE), "Wanted Star Lost Visual"},      // wanted_star_lost_visual
    {0x80904be1u, IC(POLICE), "Wanted Unknown"},               // wanted_unknown
    {0xa6fea4dfu, IC(MOD), 0},                                 // warning_unregistered
    {0x85c4987bu, IC(OTHER), "Waypoint"},                      // waypoint
};
#undef IC
static const char* const k_icon_cat_names[GTAVI_MAP_ICON_CATS] = {
    "Missions", "Home", "Stores", "Activities", "Vehicles", "Pickups", "People", "Police", "Other",
};

static gtavi_catalog_category s_icon_cats[GTAVI_MAP_ICON_CATS];
static gtavi_catalog_entry s_icon_entries[GTAVI_MAP_ICONS_MAX];
static char s_icon_strings[GTAVI_MAP_ICON_STRINGS];
// The sorted rows also back the published catalog. Refresh is refused while it is open.
typedef struct {
  uint32_t handle;
  uint32_t cat;
  uint32_t label_hash;
  int meta_imperial;  // -1 until this slot has been formatted
  const char* label;
  float xyz[3];
  float dist;
} gtavi_icon_row;
static gtavi_icon_row s_icon_rows[GTAVI_MAP_ICONS_MAX];
static char s_icon_meta[GTAVI_MAP_ICONS_MAX][GTAVI_MAP_ICON_META];

static float s_icon_origin[3];  // direction and distance use the same snapshot as the list order

// The browser hands back &s_icon_entries[i]; anything else is not ours.
static int32_t gtavi_icon_index(const gtavi_catalog_entry* e) {
  const uintptr_t offset = (uintptr_t)e - (uintptr_t)s_icon_entries;
  if (offset >= sizeof(*e) * gtavi_map_icon_catalog.entry_count || offset % sizeof(*e)) {
    return -1;
  }
  return (int32_t)(offset / sizeof(*e));
}

static void gtavi_icon_activate(const gtavi_catalog_entry* e, void* user) {
  gtavi_worker_mem* m = (gtavi_worker_mem*)user;
  const int32_t i = gtavi_icon_index(e);
  if (!m || i < 0) {
    return;
  }
  const float* p = s_icon_rows[i].xyz;
  if (gtavi_teleport_to_coord(m, p[0], p[1], p[2])) {
    m->tp_coord_probe = !(p[2] > 1.0f);  // a 2-D blip: probe the ground on arrival
    m->map_icons_last_handle = e->id;
  }
}

// "850 m" / "12.3 km" (or "820 ft" / "7.6 mi" in Imperial) formatted on read in the chosen units;
// empty without a player position or past 99,999 m.
static const char* gtavi_icon_meta(const gtavi_catalog_entry* e, void* user) {
  const int32_t i = gtavi_icon_index(e);
  if (i < 0) {
    return 0;
  }
  gtavi_icon_row* row = &s_icon_rows[i];
  const float d = row->dist;
  if (!(d >= 0.0f) || d > 99999.0f) {
    return 0;
  }
  const int imperial = gtavi_units_imperial(user);
  if (row->meta_imperial != imperial) {
    gtavi_writer w;
    gtavi_writer_init(&w, s_icon_meta[i], GTAVI_MAP_ICON_META);
    gtavi_put_distance(&w, d, imperial);
    row->meta_imperial = imperial;
  }
  return s_icon_meta[i];
}

static const char* gtavi_icon_label_text(uint32_t hash, void* user) {
  return gtavi_worker_label_text((gtavi_worker_mem*)user, hash);
}

static int gtavi_icon_search_ready(void* user) {
  // Warm the complete snapshot under the ordinary text budget, including retryable misses.
  _Static_assert(GTAVI_MAP_ICONS_MAX <= GTAVI_TEXT_SLOTS, "icon names must fit the text cache");
  int ready = 1;
  for (uint32_t i = 0; i < gtavi_map_icon_catalog.entry_count; ++i) {
    ready &= gtavi_worker_label_ready(user, s_icon_entries[i].label_hash);
  }
  return ready;
}

static int gtavi_icon_detail(const gtavi_catalog_entry* e, gtavi_detail* out, void* user) {
  const int32_t i = gtavi_icon_index(e);
  if (i < 0 || !out) {
    return 0;
  }
  gtavi_detail_text(
      out, 0, gtavi_catalog_fallback_text(&gtavi_map_icon_catalog, s_icon_cats[e->category].name),
      0);
  const float* p = s_icon_rows[i].xyz;
  const char* area = gtavi_map_area_label(user, p[0], p[1]);
  if (area) {
    gtavi_detail_field_add(out, "Area", area);
  }
  float me[3];
  const char* distance = gtavi_icon_meta(e, user);
  if (distance && gtavi_place_player_xyz(user, me)) {
    gtavi_detail_field_add(out, "Distance", distance);
    const char* dir = gtavi_place_direction(p[0] - s_icon_origin[0], p[1] - s_icon_origin[1]);
    if (dir) {
      gtavi_detail_word_add(out, "Direction", dir);
    }
  }
  gtavi_place_position_field(out, p, p[2] > 1.0f);
  return 1;
}

int gtavi_map_icon_xyz(const gtavi_catalog_entry* e, float out[3]) {
  const int32_t i = gtavi_icon_index(e);
  if (i < 0 || !out || !(s_icon_rows[i].xyz[2] > 1.0f)) {
    return 0;
  }
  out[0] = s_icon_rows[i].xyz[0];
  out[1] = s_icon_rows[i].xyz[1];
  out[2] = s_icon_rows[i].xyz[2];
  return 1;
}

int gtavi_map_icon_xy(const gtavi_catalog_entry* e, float out[3]) {
  const int32_t i = gtavi_icon_index(e);
  if (i < 0 || !out) {
    return 0;
  }
  const float* p = s_icon_rows[i].xyz;
  out[0] = p[0];
  out[1] = p[1];
  out[2] = p[2] > 1.0f ? p[2] : __builtin_nanf("");  // 2-D blip: no height
  return 1;
}

gtavi_catalog gtavi_map_icon_catalog = {.title = "Map Icons",
                                        .categories = s_icon_cats,
                                        .entries = s_icon_entries,
                                        .activate = gtavi_icon_activate,
                                        .unavailable = gtavi_trip_entry_busy,
                                        .verb = "Teleport",
                                        .page_id = 0x3400,
                                        .search_base = 0x3480,  // bit 7 excludes handles
                                        .category_hint = "Category",
                                        .label_text = gtavi_icon_label_text,
                                        .search_ready = gtavi_icon_search_ready,
                                        .strings = s_icon_strings,
                                        .detail = gtavi_icon_detail,
                                        .meta = gtavi_icon_meta,
                                        .no_letters = 1,
                                        .no_pin = 1,
                                        .menu_words = 1};  // k_blip_styles' own names

// The category of a blip from its style list (read with the objective walk's checks): the lowest
// named category, GTAVI_ICON_CAT_SKIP for the player's own blip, else Other. *first = its first
// style (0 when the list is empty or unreadable), *label = the chosen style's label or NULL.
static uint32_t gtavi_icon_classify(const uint8_t* e, uint32_t* first, const char** label) {
  const uint32_t n = *(const volatile uint32_t*)(e + GTAVI_BLIP_STYLE_COUNT_OFFSET);
  const uint64_t list = *(const volatile uint64_t*)(e + GTAVI_BLIP_STYLE_LIST_OFFSET);
  uint32_t best = GTAVI_ICON_CAT_OTHER;
  *first = 0;
  *label = 0;
  if (!n || n > GTAVI_OBJECTIVE_STYLES_MAX || !list || (list & 3u) || list >> 47) {
    return best;
  }
  *first = ((const volatile uint32_t*)(uintptr_t)list)[0];
  for (uint32_t k = 0; k < n; ++k) {
    const uint32_t s = ((const volatile uint32_t*)(uintptr_t)list)[k];
    for (uint32_t t = 0; t < sizeof(k_blip_styles) / sizeof(k_blip_styles[0]); ++t) {
      if (k_blip_styles[t].hash != s) {
        continue;
      }
      const uint32_t c = k_blip_styles[t].cat;
      if (c == GTAVI_ICON_CAT_SKIP) {
        return c;
      }
      if (k_blip_styles[t].label && (c < best || !*label)) {
        best = c;
        *label = k_blip_styles[t].label;
      }
      break;
    }
  }
  return best;
}

static uint32_t gtavi_icon_label_hash(const uint8_t* e, uint32_t first_style) {
  _Static_assert(GTAVI_BLIP_LABEL_HASH_OFFSET + sizeof(uint32_t) <= GTAVI_BLIP_DISABLED_OFFSET,
                 "label key must fit inside the checked blip stride");
  if ((uintptr_t)e % _Alignof(uint32_t)) {
    return 0;
  }
  const uint32_t key = *(const volatile uint32_t*)(e + GTAVI_BLIP_LABEL_HASH_OFFSET);
  if (key) {
    return key == 0xd13f4c9cu ? 0 : key;  // default sprite's generic Person label
  }
  // Destination has a vetted name on this exact style. Shared sprite names are too broad.
  return first_style == 0xd9819535u ? 0xb8131b07u : 0;
}

// `s`, or "Icon <num>" in the menu's language when there is none, into out[0 .. cap-1]: the length
// written.
static uint32_t gtavi_icon_label(char* out, uint32_t cap, const char* s, uint32_t num) {
  gtavi_writer w;
  gtavi_writer_init(&w, out, (int)cap);
  if (s) {
    gtavi_put(&w, s);
  } else {
    const gtavi_arg n = GTAVI_ARG_INT((int32_t)num);
    gtavi_put_fmt(&w, "Icon {0}", &n, 1);
  }
  return w.len;
}

// Walk the icons and publish a new table. Refused (0) while the browser shows the catalog, or when
// the pool, the HUD or the coordinate native is not there; the old table then stays. Categories
// keep the GTAVI_ICON_CAT_* order, empty ones are left out, and each lists the nearest blip first
// (slot order without a player position). At most GTAVI_MAP_ICONS_MAX entries; the rest are
// counted.
int gtavi_map_icons_refresh(gtavi_worker_mem* m) {
  gtavi_blip_pool pool;
  const int read = gtavi_blip_pool_read(m, &gtavi_map_icon_catalog, &pool);
  if (read <= 0) {
    if (read == GTAVI_BLIP_POOL_SHOWN) {
      m->map_icons_skipped++;
    }
    return 0;
  }
  const int have_me = gtavi_place_player_xyz(m, s_icon_origin);
  gtavi_icon_row* rows = s_icon_rows;
  uint32_t n = 0;
  uint32_t live = 0;
  uint32_t dropped = 0;
  uint32_t unknown_styles = 0;
  for (uint32_t k = 0; k < GTAVI_MAP_ICON_UNKNOWN_STYLES; ++k) {
    m->map_icons_unknown_style[k] = 0;
  }
  for (uint32_t i = 0; i < pool.count; ++i) {
    const uint32_t g = ((const volatile uint32_t*)(uintptr_t)pool.gen)[i];
    if ((g & pool.mask) != pool.mask || (g >> 24) >= 0x80u) {
      continue;  // a free slot, or a generation no handle can name
    }
    const uint8_t* e = (const uint8_t*)(uintptr_t)(pool.base + (uint64_t)pool.stride * i);
    const uint32_t h = (i << 8) | (g >> 24);
    if (e[GTAVI_BLIP_DISABLED_OFFSET] || (int32_t)h <= 0) {
      continue;
    }
    live++;
    uint32_t first;
    const char* label;
    const uint32_t cat = gtavi_icon_classify(e, &first, &label);
    if (cat == GTAVI_ICON_CAT_SKIP) {
      continue;
    }
    if (n == GTAVI_MAP_ICONS_MAX) {
      dropped++;
      continue;
    }
    const uint32_t label_hash = gtavi_icon_label_hash(e, first);
    m->world_call.args[0] = h;
    gtavi_invoke(m, GTAVI_N_GET_BLIP_COORDS, 1, GTAVI_PLAIN);
    float p[3];
    gtavi_ret_vec3(m, p);
    const float x = p[0], y = p[1], z = p[2];
    if (x - x != 0.0f || y - y != 0.0f || z - z != 0.0f || (x == 0.0f && y == 0.0f)) {
      continue;  // refused handle (zero) or no position
    }
    gtavi_icon_row* r = &rows[n++];
    r->handle = h;
    r->cat = cat;
    r->label_hash = label_hash;
    r->meta_imperial = -1;
    r->label = label;
    r->xyz[0] = x;
    r->xyz[1] = y;
    r->xyz[2] = z;
    r->dist = -1.0f;
    if (have_me) {
      const float dx = x - s_icon_origin[0];
      const float dy = y - s_icon_origin[1];
      r->dist = gtavi_icon_sqrt(dx * dx + dy * dy);
    }
    if (!label && first) {
      uint32_t k = 0;
      while (k < unknown_styles && m->map_icons_unknown_style[k] != first) {
        ++k;
      }
      if (k == unknown_styles && unknown_styles < GTAVI_MAP_ICON_UNKNOWN_STYLES) {
        m->map_icons_unknown_style[unknown_styles++] = first;
      }
    }
  }
  // Insertion sort by (category, distance); stable, so slot order breaks ties (and is the order
  // without a position, where every distance is -1).
  for (uint32_t i = 1; i < n; ++i) {
    const gtavi_icon_row t = rows[i];
    uint32_t j = i;
    while (j &&
           (rows[j - 1].cat > t.cat || (rows[j - 1].cat == t.cat && rows[j - 1].dist > t.dist))) {
      rows[j] = rows[j - 1];
      --j;
    }
    rows[j] = t;
  }
  // Publish: categories with entries, labels into the strings buffer ("Icon N" for unnamed ones;
  // 64 labels of at most GTAVI_MAP_ICON_LABEL_CAP bytes always fit).
  _Static_assert(GTAVI_MAP_ICONS_MAX * GTAVI_MAP_ICON_LABEL_CAP <= GTAVI_MAP_ICON_STRINGS,
                 "labels must fit");
  uint32_t ncat = 0;
  uint32_t last_cat = GTAVI_ICON_CAT_SKIP;
  uint32_t at = 0;
  uint32_t unknown = 0;
  for (uint32_t i = 0; i < n; ++i) {
    const gtavi_icon_row* r = &rows[i];
    if (!ncat || r->cat != last_cat) {
      s_icon_cats[ncat].name = k_icon_cat_names[r->cat];
      s_icon_cats[ncat].icon = 0;
      s_icon_cats[ncat].first = i;
      s_icon_cats[ncat].count = 0;
      last_cat = r->cat;
      ncat++;
    }
    s_icon_cats[ncat - 1].count++;
    const uint32_t len =
        gtavi_icon_label(s_icon_strings + at, GTAVI_MAP_ICON_LABEL_CAP, r->label,
                         r->label ? 0u : ++unknown) +
        1u;
    gtavi_catalog_entry* ce = &s_icon_entries[i];
    ce->id = r->handle;
    ce->label_hash = r->label_hash;
    ce->label = at;
    ce->category = (uint16_t)(ncat - 1);
    ce->flags = 0;
    at += len;
  }
  gtavi_map_icon_catalog.category_count = ncat;
  gtavi_map_icon_catalog.entry_count = n;
  m->map_icons_count = n;
  m->map_icons_live = live;
  m->map_icons_dropped = dropped;
  m->map_icons_unknown = unknown;
  m->map_icons_refreshes++;
  return 1;
}

// Row availability, and the refresh request: the Teleport page builds this row while it is on
// screen, so the walk runs only then (see gtavi_worker_map_icons).
const char* gtavi_need_map_icons(void* user) {
  gtavi_worker_mem* m = (gtavi_worker_mem*)user;
  if (!m || !m->blip_pool_ptr_addr || !GTAVI_NAT(m, GET_BLIP_COORDS)) {
    return "Not in this build";
  }
  m->map_icons_want = 1;
  if (!m->map_icons_refreshes) {
    return "Reading the map";
  }
  return gtavi_map_icon_catalog.entry_count ? 0 : "No map icons";
}

// Refresh at once when the row comes on screen, then every GTAVI_MAP_ICONS_PERIOD frames while it
// stays; never with the menu closed, during retirement, or while the browser shows the catalog.
GTAVI_SHARED void gtavi_worker_map_icons(gtavi_worker_mem* m) {
  const int want = m->map_icons_want && m->core.state.open && !m->release_all;
  m->map_icons_want = 0;
  const int edge = want && !m->map_icons_wanted_prev;
  m->map_icons_wanted_prev = want;
  if (!want) {
    m->map_icons_frames = 0;
    return;
  }
  if (edge || ++m->map_icons_frames >= GTAVI_MAP_ICONS_PERIOD) {
    m->map_icons_frames = 0;
    (void)gtavi_map_icons_refresh(m);
  }
}

// --- World > Map Reveal > Reveal at Waypoint (teleport.h GTAVI_MAP_*)
static int gtavi_map_natives(const gtavi_worker_mem* m) {
  return GTAVI_NAT(m, MAP_DISCOVER_AT) && GTAVI_NAT(m, MAP_IS_DISCOVERED_AT) && m->map_fog_init;
}

static int gtavi_map_ready(const gtavi_worker_mem* m) {
  return *(const volatile uint8_t*)(uintptr_t)m->map_fog_init != 0;
}

// A reveal is permanent in the save it lands in, so it belongs to the character it was pressed as:
// a load replaces that character. A switch in one save ends it too (nothing read here tells them
// apart); a new sweep skips what is revealed already.
static int gtavi_map_same_player(const gtavi_worker_mem* m) {
  return m->played_identity.coherent && m->played_identity.generation == m->map_generation;
}

static void gtavi_map_report(gtavi_worker_mem* m, int32_t r) {
  m->map_result = r;
  m->map_tick = m->tick_count;
}

static int gtavi_map_committed(gtavi_worker_mem* m, uint64_t xy) {
  const uint64_t e[2] = {xy, 0};  // x, y packed; z (unused by the region lookup)
  return gtavi_ret_bool(gtavi_ecall(m, GTAVI_N_MAP_IS_DISCOVERED_AT, e, GTAVI_PLAIN, 1,
                                    GTAVI_MAP_STORY_GROUP, 0, 0, 0));
}

_Static_assert(sizeof(gtavi_map_sweep_gaps) / sizeof(gtavi_map_sweep_gaps[0]) ==
                   GTAVI_MAP_SWEEP_GAPS,
               "the sweep sends every gap point");
static uint64_t gtavi_msw_point(uint32_t k) {
  const uint32_t grid = GTAVI_MAP_SWEEP_N * GTAVI_MAP_SWEEP_N;
  if (k >= grid) {
    const int16_t* const gap = gtavi_map_sweep_gaps[k - grid];
    return vec_xy((float)gap[0], (float)gap[1]);
  }
  const uint32_t ix = k % GTAVI_MAP_SWEEP_N, iy = k / GTAVI_MAP_SWEEP_N;
  return vec_xy(-GTAVI_MAP_SWEEP_HALF + GTAVI_MAP_SWEEP_STEP * (float)ix,
                -GTAVI_MAP_SWEEP_HALF + GTAVI_MAP_SWEEP_STEP * (float)iy);
}

static const char* const k_msw_end[] = {
    0,
    "Map sweep finished",
    "Some map spots did not show revealed",
    0,  // only the row says it
    "The map went away; part of it may be revealed",
    "The map is not ready",
    "Sweep ended: your character changed or was not read",
};
static void gtavi_msw_finish(gtavi_worker_mem* m, int32_t r) {
  m->msw_state = 0;
  m->msw_result = r;
  m->msw_tick = m->tick_count;
  // It runs on with the menu closed, so its end is also a notice, unless a stop was asked for.
  if (k_msw_end[r] && !m->msw_stopped && !m->release_all) {
    gtavi_worker_toast(m,
                       r == GTAVI_MAP_SW_R_DONE ? GTAVI_TOAST_SUCCESS
                       : r == GTAVI_MAP_SW_R_PARTIAL || r == GTAVI_MAP_SW_R_CHANGED
                           ? GTAVI_TOAST_WARN
                           : GTAVI_TOAST_ERROR,
                       k_msw_end[r]);
  }
}

// Reveal by Sweep: a bounded number of points per frame; one send per point read false.
static void gtavi_worker_map_sweep(gtavi_worker_mem* m) {
  enum { N = GTAVI_MAP_SWEEP_POINTS };
  if (m->msw_req == 1 && !m->msw_state) {
    m->msw_req = 0;
    m->msw_i = m->msw_sent = m->msw_already = m->msw_confirmed = m->msw_stopped = 0;
    if (!gtavi_map_natives(m) || !gtavi_map_ready(m)) {
      gtavi_msw_finish(m, GTAVI_MAP_SW_R_NOT_READY);
      return;
    }
    for (uint32_t w = 0; w < sizeof(m->msw_bits) / sizeof(m->msw_bits[0]); ++w) {
      m->msw_bits[w] = 0;
    }
    m->msw_result = GTAVI_MAP_SW_R_NONE;
    m->msw_state = 1;
  }
  if (!m->msw_state) {
    m->msw_req = 0;
    return;
  }
  if (m->msw_req == -1 && m->msw_state == 1) {  // Stop: no more sends; what was sent is re-read
    m->msw_req = 0;
    m->msw_stopped = 1;
    m->msw_state = 2;
    m->msw_wait = GTAVI_MAP_SWEEP_SETTLE;
  }
  if (m->release_all || !gtavi_map_ready(m)) {
    gtavi_msw_finish(m, GTAVI_MAP_SW_R_LOST);
    return;
  }
  if (!gtavi_map_same_player(m)) {
    m->msw_req = 0;
    gtavi_msw_finish(m, GTAVI_MAP_SW_R_CHANGED);
    return;
  }
  if (m->msw_state == 1) {
    for (uint32_t n = 0; n < GTAVI_MAP_SWEEP_PER_FRAME && m->msw_i < N; ++n, ++m->msw_i) {
      const uint64_t xy = gtavi_msw_point(m->msw_i);
      if (gtavi_map_committed(m, xy)) {
        m->msw_already++;
        continue;
      }
      const uint64_t e[2] = {xy, 0};
      gtavi_ecall(m, GTAVI_N_MAP_DISCOVER_AT, e, GTAVI_PLAIN, 1, GTAVI_MAP_STORY_GROUP, 0, 0, 0);
      m->msw_bits[m->msw_i / 32] |= 1u << (m->msw_i % 32);
      m->msw_sent++;
    }
    if (m->msw_i >= N) {
      m->msw_state = 2;
      m->msw_wait = GTAVI_MAP_SWEEP_SETTLE;
    }
    return;
  }
  if (m->msw_state == 2) {
    if (--m->msw_wait == 0) {
      m->msw_state = 3;
      m->msw_i = 0;
    }
    return;
  }
  for (uint32_t n = 0; n < GTAVI_MAP_SWEEP_PER_FRAME && m->msw_i < N; ++m->msw_i) {
    if (!(m->msw_bits[m->msw_i / 32] & (1u << (m->msw_i % 32)))) {
      continue;
    }
    ++n;
    if (gtavi_map_committed(m, gtavi_msw_point(m->msw_i))) {
      m->msw_confirmed++;
    }
  }
  if (m->msw_i >= N) {
    gtavi_msw_finish(m, m->msw_stopped                    ? GTAVI_MAP_SW_R_STOPPED
                        : m->msw_confirmed == m->msw_sent ? GTAVI_MAP_SW_R_DONE
                                                          : GTAVI_MAP_SW_R_PARTIAL);
  }
}

const char* gtavi_map_sweep_unavailable(void* user) {
  gtavi_worker_mem* m = (gtavi_worker_mem*)user;
  if (!m || !gtavi_map_natives(m)) {
    return "Not in this build";
  }
  if (!gtavi_map_ready(m)) {
    return "The map is not ready";
  }
  return m->map_req || m->map_state ? "Revealing an area" : 0;
}

int gtavi_map_sweep(void* user) {
  gtavi_worker_mem* m = (gtavi_worker_mem*)user;
  if (!m || m->release_all || m->msw_state || m->msw_req || gtavi_map_sweep_unavailable(m)) {
    return 0;
  }
  m->map_generation = m->played_identity.generation;
  m->msw_req = 1;
  return 1;
}

int gtavi_map_sweep_stop(void* user) {
  gtavi_worker_mem* m = (gtavi_worker_mem*)user;
  if (!m || m->msw_state != 1) {
    return 0;
  }
  m->msw_req = -1;
  return 1;
}

GTAVI_SHARED void gtavi_map_sweep_release(gtavi_worker_mem* m) {
  if (m->msw_req == 1 && !m->msw_state) {
    m->msw_req = 0;
  } else {
    gtavi_map_sweep_stop(m);
  }
}

void gtavi_map_sweep_op(const gtavi_menu_item* it, gtavi_op_state* out, void* user) {
  (void)it;
  const gtavi_worker_mem* m = (const gtavi_worker_mem*)user;
  gtavi_op_clear(out);
  if (!m) {
    return;
  }
  enum { N = GTAVI_MAP_SWEEP_POINTS };
  if (m->msw_req == 1 || m->msw_state) {
    out->status = m->msw_state ? GTAVI_STATUS_LOADING : GTAVI_STATUS_PENDING;
    if (m->msw_state == 1) {
      out->text = "Sweeping the map";
      out->progress = (int32_t)(m->msw_i * 1000u / N);
      out->cancel_verb = "Stop";
    } else if (m->msw_state >= 2) {
      out->text = "Checking what changed";
    } else {
      out->text = "Starting";
    }
    return;
  }
  if (!m->msw_result || !gtavi_recent(m, m->msw_tick)) {
    return;
  }
  out->count = (int32_t)m->msw_confirmed;
  out->total = (int32_t)m->msw_sent;
  switch (m->msw_result) {
    case GTAVI_MAP_SW_R_DONE:
      out->status = GTAVI_STATUS_DONE;
      out->text = m->msw_sent ? "Every spot now shows revealed. It stays in later saves"
                              : "Nothing left to reveal at these spots";
      break;
    case GTAVI_MAP_SW_R_PARTIAL:
      out->status = GTAVI_STATUS_PARTIAL;
      out->text = k_msw_end[m->msw_result];
      break;
    case GTAVI_MAP_SW_R_STOPPED:
      out->status = GTAVI_STATUS_CANCELLED;
      out->text = "Stopped. Check the map for changes.";
      break;
    case GTAVI_MAP_SW_R_CHANGED:
      out->status = GTAVI_STATUS_CANCELLED;
      out->text = k_msw_end[m->msw_result];
      break;
    default:
      out->status = GTAVI_STATUS_FAILED;
      out->text = k_msw_end[m->msw_result];
      break;
  }
}

GTAVI_SHARED void gtavi_worker_map(gtavi_worker_mem* m) {
  gtavi_worker_map_sweep(m);
  if (m->map_state) {
    if (m->release_all || !gtavi_map_ready(m) || !gtavi_map_same_player(m)) {
      m->map_state = 0;
      m->map_unconfirmed++;
      gtavi_map_report(m, GTAVI_MAP_R_UNCONFIRMED);
    } else if (gtavi_map_committed(m, m->map_xy)) {
      m->map_state = 0;
      m->map_revealed++;
      gtavi_map_report(m, GTAVI_MAP_R_REVEALED);
    } else if (--m->map_wait == 0) {
      m->map_state = 0;
      m->map_unconfirmed++;
      gtavi_map_report(m, GTAVI_MAP_R_UNCONFIRMED);
    }
    return;
  }
  if (!m->map_req) {
    return;
  }
  m->map_req = 0;
  if (!gtavi_map_natives(m) || !gtavi_map_ready(m)) {
    gtavi_map_report(m, GTAVI_MAP_R_NOT_READY);
    return;
  }
  if (!gtavi_map_same_player(m)) {
    gtavi_map_report(m, GTAVI_MAP_R_CHANGED);
    return;
  }
  float x = 0.0f, y = 0.0f;
  if (!gtavi_ch_waypoint(m, &x, &y)) {
    gtavi_map_report(m, GTAVI_MAP_R_NO_POINT);
    return;
  }
  const uint64_t xy = vec_xy(x, y);
  if (gtavi_map_committed(m, xy)) {  // not a baseline: revealed, or nothing the map can tell
    m->map_already++;
    gtavi_map_report(m, GTAVI_MAP_R_ALREADY);
    return;
  }
  const uint64_t e[2] = {xy, 0};
  gtavi_ecall(m, GTAVI_N_MAP_DISCOVER_AT, e, GTAVI_PLAIN, 1, GTAVI_MAP_STORY_GROUP, 0, 0, 0);
  m->map_sends++;
  m->map_xy = xy;
  m->map_wait = GTAVI_MAP_CONFIRM_FRAMES;
  m->map_state = 1;
  gtavi_map_report(m, GTAVI_MAP_R_SENT);
}

const char* gtavi_map_reveal_unavailable(void* user) {
  gtavi_worker_mem* m = (gtavi_worker_mem*)user;
  if (!m || !gtavi_map_natives(m)) {
    return "Not in this build";
  }
  if (!gtavi_map_ready(m)) {
    return "The map is not ready";
  }
  return m->map_req || m->map_state || m->msw_state || m->msw_req == 1 ? "Revealing an area" : 0;
}

int gtavi_map_reveal(void* user) {
  gtavi_worker_mem* m = (gtavi_worker_mem*)user;
  if (!m || m->release_all || gtavi_map_reveal_unavailable(m)) {
    return 0;
  }
  m->map_generation = m->played_identity.generation;
  m->map_req = 1;
  return 1;
}

GTAVI_SHARED void gtavi_map_drop_pending(gtavi_worker_mem* m) {
  if (m->map_req) {
    m->map_req = 0;
    gtavi_map_report(m, GTAVI_MAP_R_STOPPED);
  }
}

void gtavi_map_reveal_op(void* user, gtavi_op_state* out) {
  const gtavi_worker_mem* m = (const gtavi_worker_mem*)user;
  gtavi_op_clear(out);
  if (!m) {
    return;
  }
  if (m->map_req) {
    out->status = GTAVI_STATUS_PENDING;
    out->text = "Checking the map";
    return;
  }
  if (m->map_state) {
    out->status = GTAVI_STATUS_PENDING;
    out->text = "Revealing";
    return;
  }
  if (!gtavi_recent(m, m->map_tick)) {
    return;
  }
  static const struct {
    int32_t r;
    int32_t status;
    const char* text;
  } k[] = {
      {GTAVI_MAP_R_REVEALED, GTAVI_STATUS_DONE, "Revealed; it stays on the map and in later saves"},
      {GTAVI_MAP_R_ALREADY, GTAVI_STATUS_DONE, "Already revealed here, or not part of the map"},
      {GTAVI_MAP_R_UNCONFIRMED, GTAVI_STATUS_FAILED, "Sent; the map did not confirm it"},
      {GTAVI_MAP_R_NO_POINT, GTAVI_STATUS_FAILED, "No readable waypoint"},
      {GTAVI_MAP_R_NOT_READY, GTAVI_STATUS_FAILED, "The map is not ready"},
      {GTAVI_MAP_R_STOPPED, GTAVI_STATUS_CANCELLED, "Stopped"},
      {GTAVI_MAP_R_CHANGED, GTAVI_STATUS_CANCELLED,
       "Nothing revealed: your character changed or was not read"},
  };
  for (uint32_t i = 0; i < sizeof(k) / sizeof(k[0]); ++i) {
    if (k[i].r == m->map_result) {
      out->status = k[i].status;
      out->text = k[i].text;
      return;
    }
  }
}
