// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) RaringM
// Weapons page: the Weapon Browser with its card and views, ammo rows, quick switch and the loadout
// pages' entry rows.

#include "weapons_pages.h"
#include "menu/ui/menu_catalog.h"

#include "generated/catalog_weapons.h"
#include "menu/core/menu_prefs.h"
#include "menu/core/worker_access.h"
#include "menu/features/menu_pages.h"
#include "menu/features/vehicle/vehicle.h"
#include "menu/ui/menu_format.h"
#include "menu/ui/menu_scene.h"
#include "target/target.h"
#include "weapons_pages_loadouts.h"

// A weapon counts as absent only when the trunk read is complete. That read keeps the two unowned
// slots before the owned one and says per slot how many children it could not keep. If anything was
// dropped, a child failed its check, or a kept record has no definition, the weapon may still sit
// in any slot.
static int where_whole(const gtavi_trunk_ctl* t, uint32_t n) {
  for (uint32_t s = 0; s < GTAVI_TRUNK_SLOTS; s++) {
    if (t->dropped[s]) {
      return 0;
    }
  }
  if (t->bad_children) {
    return 0;
  }
  for (uint32_t i = 0; i < n; i++) {
    if (t->rec[i].flags & GTAVI_TRUNK_REC_NO_DEF) {
      return 0;
    }
  }
  return 1;
}

static int8_t where_fact(int seen, int knowable) {
  return seen ? 1 : knowable ? 0 : -1;
}

int gtavi_weapon_where_read(const gtavi_trunk_ctl* t, uint32_t spec, uint32_t category,
                            gtavi_weapon_where* out) {
  if (!t || !t->enabled || !spec || category >= GTAVI_WGIVE_CLASS_LIMIT) {
    return 0;
  }
  *out = (gtavi_weapon_where){-1, -1, -1, -1, -1, -1, 0, GTAVI_WHERE_SAMPLE_NONE};
  if (t->result != GTAVI_TRUNK_R_OK) {
    out->sample =
        t->result == GTAVI_TRUNK_R_NONE ? GTAVI_WHERE_SAMPLE_NONE : GTAVI_WHERE_SAMPLE_FAILED;
    return 1;
  }
  out->sample = GTAVI_WHERE_SAMPLE_OK;
  out->veh_src = (uint8_t)t->veh_src;
  const uint32_t n = t->rec_n < GTAVI_TRUNK_RECORDS ? t->rec_n : GTAVI_TRUNK_RECORDS;
  int owned = 0, away = 0, found = 0, owned_here = 0, found_here = 0, other = 0, found_other = 0,
      loc_unread = 0;
  for (uint32_t i = 0; i < n; i++) {
    const gtavi_trunk_rec* r = &t->rec[i];
    if (r->spec != spec) {
      continue;
    }
    const int weapon = (r->flags & GTAVI_TRUNK_REC_WEAPON) != 0;
    // STOWED is set only against an id the getter gave (never 0), so a put-away record's location
    // 0 is never taken for a vehicle's.
    const int here = weapon && (r->flags & GTAVI_TRUNK_REC_STOWED);
    if (r->slot == GTAVI_SLOT_OWNED_WEAPONS) {
      owned = 1;
      if (!weapon) {
        loc_unread = 1;
      } else if (here) {
        owned_here = 1;
      } else if (r->location == 0) {
        away = 1;
      } else {
        other = 1;
      }
    } else if (r->slot == GTAVI_SLOT_WEAPONS_ALT || r->slot == GTAVI_SLOT_UNOWNED_1) {
      found = 1;
      if (!weapon) {
        loc_unread = 1;
      } else if (here) {
        found_here = 1;
      } else if (r->location != 0) {
        found_other = 1;
      }
    }
  }
  const int whole = where_whole(t, n);
  // Saying where a record is needs every location read and the vehicle's id known. An id the getter
  // did not give (not bound, no played character, -1) leaves "this vehicle" open, and so does 0,
  // which is also the location of every put-away record. With no vehicle at all, nothing is in this
  // vehicle.
  const int veh_known =
      t->veh_result == GTAVI_TRUNK_VEH_OK || t->veh_result == GTAVI_TRUNK_VEH_NO_VEHICLE;
  const int located = whole && !loc_unread && veh_known;
  const int stowed = owned_here || found_here;
  out->owned = where_fact(owned, whole);
  out->owned_away = where_fact(away && t->veh_result != GTAVI_TRUNK_VEH_ZERO, located);
  out->found = where_fact(found, whole);
  out->stowed = where_fact(stowed, located);
  // The stowed record described is the owned one when both are there (owned beats found).
  out->stowed_found = stowed ? (int8_t)!owned_here : -1;
  // A found record with a nonzero unmatched location cannot prove Stowed: No or another vehicle.
  out->stowed_other = where_fact(other && veh_known, located && !found_other);
  return 1;
}

gtavi_weapon_where_status gtavi_weapon_where_status_of(const gtavi_weapon_where* w, int in_hand,
                                                       int with_you) {
  if (in_hand == 1) {
    return GTAVI_WHERE_IN_HANDS;
  }
  if (with_you == 1) {
    return GTAVI_WHERE_CARRIED;
  }
  // HAS of 0 proves the weapon is not in hand, so a missing hand reading matters only before HAS.
  if (with_you < 0 || w->sample == GTAVI_WHERE_SAMPLE_NONE) {
    return GTAVI_WHERE_CHECKING;
  }
  if (w->sample != GTAVI_WHERE_SAMPLE_OK) {
    return GTAVI_WHERE_UNKNOWN;
  }
  if (w->stowed == 1) {
    return GTAVI_WHERE_IN_VEHICLE;
  }
  if (w->owned == 1) {
    // Only a confirmed put-away location justifies the locker advice.
    if (w->owned_away == 1) {
      return GTAVI_WHERE_OWNED;
    }
    return w->stowed_other == 1 ? GTAVI_WHERE_OWNED_STOWED : GTAVI_WHERE_UNKNOWN;
  }
  if (w->found == 1) {
    return GTAVI_WHERE_FOUND;
  }
  if (w->owned == 0 && w->found == 0) {
    return GTAVI_WHERE_NOT_OWNED;
  }
  return GTAVI_WHERE_UNKNOWN;
}

const char* gtavi_weapon_where_sentence(gtavi_weapon_where_status s, uint8_t veh_src) {
  switch (s) {
    case GTAVI_WHERE_CHECKING:
      return "Checking where it is.";
    case GTAVI_WHERE_UNKNOWN:
      return "Where it is cannot be read now.";
    case GTAVI_WHERE_IN_HANDS:
      return "In your hands.";
    case GTAVI_WHERE_CARRIED:
      return "Carried: on you now.";
    case GTAVI_WHERE_IN_VEHICLE:
      return veh_src == GTAVI_TRUNK_SRC_USING ? "Stowed in this vehicle."
                                              : "Stowed in your last vehicle.";
    case GTAVI_WHERE_OWNED:
      return "Yours, put away: any trunk or weapon locker offers it.";
    case GTAVI_WHERE_OWNED_STOWED:
      return "Yours, stowed in another vehicle.";
    case GTAVI_WHERE_FOUND:
      return "Found, not bought: lost if you are wasted or busted.";
    case GTAVI_WHERE_NOT_OWNED:
      return "Not yours.";
    default:
      return 0;
  }
}

// Weapons > Explosive Rounds (worker gtavi_worker_xr). The row value is
// exposed: the worker turns it off when it drops the request.
int32_t gtavi_menu_explosive_rounds;
static const char* explosive_rounds_describe(const gtavi_menu_item* it, void* user) {
  const gtavi_worker_mem* m = (const gtavi_worker_mem*)user;
  if (!m || !it->value || !*it->value) {
    return 0;
  }
  return gtavi_shot_of(user, GTAVI_SHOT_EXPLOSIVE)->state == GTAVI_XR_GAME
             ? "The Shortstraw in your hands already does this. Yours takes over when you put it "
               "away."
             : 0;
}
// Weapons > Fire Rounds (the same worker control, gtavi_shot_ctl 1).
int32_t gtavi_menu_fire_rounds;
static const char* fire_rounds_describe(const gtavi_menu_item* it, void* user) {
  const gtavi_worker_mem* m = (const gtavi_worker_mem*)user;
  if (!m || !it->value || !*it->value) {
    return 0;
  }
  return gtavi_shot_of(user, GTAVI_SHOT_FIRE)->state == GTAVI_XR_GAME
             ? "The game already has this on for you. Yours takes over when the game turns it off."
             : 0;
}
static void refill_ammo_op(const gtavi_menu_item* it, gtavi_op_state* out, void* user) {
  (void)it;
  gtavi_refill_ammo_op(user, out);
  if (out->status == GTAVI_STATUS_PENDING) {
    out->status = GTAVI_STATUS_LOADING;  // a job over several ticks: the indeterminate look
  }
}

// The stock loadouts People > Give Weapons gives, in the order of its kits
// (gtavi_weapon_kit_names), and for each a weapon spec it holds: a person reads armed only once
// that spec is on them.
const uint32_t gtavi_loadouts[] = {
    0xb3d00361,  // LO_AIR_FINAL_LUCIA_RIFLE
    0xcb9176aa,  // LO_COA_RAID_LUCIA
    0x483e10e1,  // LO_COA_RAID_JASON
    0xb1a12b5e,  // LO_COA_SHIP_JASON
};
const uint32_t gtavi_loadout_probes[] = {
    0x298d4e30,  // WEAPONSPEC_AUTORIFLE_CARBINE_DEFAULT
    0xcf339c0d,  // WEAPONSPEC_TACRIFLE_MARKSMAN_ADV
    0x2f824957,  // WEAPONSPEC_SNIPER_SERVICE_DEFAULT
    0xb371b958,  // WEAPONSPEC_AUTORIFLE_SPECIAL_DEFAULT
};
_Static_assert(sizeof(gtavi_loadout_probes) == sizeof(gtavi_loadouts),
               "every loadout needs a probe spec");
const int32_t gtavi_loadout_count = (int32_t)(sizeof(gtavi_loadouts) / sizeof(gtavi_loadouts[0]));

// Weapons > Weapon Browser: the generated weapon catalog (catalog_weapons.c) in the shared browser.
//
// While it is open the worker reads which weapons are with you and which is in your hands.
// - With you: Cross equips it, in every build. DONE only when the game reports it in hand.
// - Not with you: Cross asks the game to bring an owned one back, if this build enables the add
//   (wgi_enabled). Only a readback that you have it is a success.
// - Not owned: locked, unless this build enables the give (wgive_enabled). A firearm is then given
//   first, after a question of its own, because a give is permanent and the game also counts the
//   weapon as discovered.
// - Not read yet: "Checking your weapons". Unknown is never shown as "not in inventory".
//
// Names come from the game's text, else the generated label. The card shows the game's own ratings
// out of 10.
static int weapon_give_build(const void* user) {
  return user && gtavi_wgive_enabled(user);
}
static int weapon_add_build(const void* user) {
  return user && gtavi_wgi_enabled(user);
}
// Only firearms can be given. Anything else is only ever added back, so it never asks to give.
static int weapon_givable(const gtavi_catalog_entry* e) {
  return e && e->category < GTAVI_WGIVE_CLASS_LIMIT;
}
static void weapon_add_op(const gtavi_catalog_entry* e, gtavi_op_state* out, void* user) {
  out->status = GTAVI_STATUS_NONE;
  out->progress = -1;
  out->text = 0;
  out->count = 0;
  out->total = 0;
  if (!e || !weapon_add_build(user)) {
    return;
  }
  const int32_t r = gtavi_weapon_give_inventory_result(user, e->id);
  out->text = gtavi_weapon_add_words(r, &out->status);
  if (r == GTAVI_WGI_R_NO_RECORD) {
    // The request asked the give first: its own reason says why nothing was created.
    gtavi_op_state g = {GTAVI_STATUS_NONE, -1, 0, 0, 0, 0};
    gtavi_wgive_op((const gtavi_worker_mem*)user, e->id, &g);
    if (g.status == GTAVI_STATUS_FAILED && g.text) {
      out->text = g.text;
    }
  }
}
// Owned (1, 0, or -1 unknown): the one answer that the card's pages, the verb, the reason and the
// question all use. It is the trunk read's where that has one, since it walks the owned slot
// itself, else the card's own reading, sampled for the open entry only. The give's scan bits say
// what is carried, never what is owned.
static int weapon_add_missing(int32_t i, void* user) {
  return gtavi_weapon_give_inventory_result(user, gtavi_weapon_entries[i].id) ==
         GTAVI_WGI_R_ADD_MISSING;
}
static int weapon_owned_now(int32_t i, void* user) {
  if (i >= 0 && i < (int32_t)GTAVI_WEAPON_COUNT && weapon_add_missing(i, user)) {
    return 0;  // the request just found the card or trunk reading stale
  }
  gtavi_weapon_where w;
  if (user && i >= 0 && i < (int32_t)GTAVI_WEAPON_COUNT &&
      gtavi_weapon_where_read(gtavi_trunk_of(user), gtavi_weapon_entries[i].id,
                              gtavi_weapon_entries[i].category, &w) &&
      w.owned >= 0) {
    return w.owned;
  }
  return gtavi_weapon_owned_peek(user, i);
}
static int weapon_owned_hint(const gtavi_catalog_entry* e, void* user) {
  return weapon_owned_now(gtavi_weapon_index(e), user);
}
// The spec of the add request running, 0 when none is.
static uint32_t weapon_add_busy(const void* user) {
  const gtavi_worker_mem* m = (const gtavi_worker_mem*)user;
  return m && (gtavi_wgi_req(user) || gtavi_wgi_state(user) != GTAVI_WGI_IDLE)
             ? gtavi_wgi_spec(user)
             : 0;
}
// 1 when the worker reads the entry's weapon as with you (Cross equips it), 0 not, -1 unknown.
static int weapon_with_you(const gtavi_catalog_entry* e, void* user) {
  return gtavi_weapon_carried(user, gtavi_weapon_index(e));
}
static int weapon_checking(int with, void* user) {
  return with < 0 && weapon_add_build(user) && !gtavi_trunk_of(user)->enabled;
}
// Only the entry being confirmed may ask for the card sample when cards are hidden.
static int weapon_asking(const gtavi_catalog_entry* e, void* user) {
  if (!e || !weapon_add_build(user) || !weapon_give_build(user) || gtavi_trunk_of(user)->enabled)
    return 0;
  const gtavi_menu_core* core = gtavi_core_of(user);
  if (!core->state.confirm || !core->state.depth) return 0;
  const uint32_t id = core->anchor[core->state.depth - 1].id;
  if (!gtavi_fav_is_entry(id)) return id == e->id;
  const uint32_t slot = id & ~GTAVI_FAV_ENTRY_BIT;
  return core->favs.entry_cat[slot] == gtavi_weapon_catalog.page_id &&
         core->favs.entry_id[slot] == e->id;
}
static int weapon_browse_gives(const gtavi_catalog_entry* e, void* user) {
  return weapon_give_build(user) && weapon_givable(e) &&
         (!weapon_add_build(user) || weapon_owned_hint(e, user) != 1);
}
static void weapon_browse_activate(const gtavi_catalog_entry* e, void* user) {
  if (weapon_with_you(e, user) == 1) {
    (void)gtavi_weapon_equip_request(user, gtavi_weapon_index(e));
  } else if (weapon_add_build(user)) {  // unavailable rows never activate
    gtavi_feature_weapon_give_inventory(user, gtavi_weapon_index(e), weapon_browse_gives(e, user));
  } else if (weapon_give_build(user)) {  // unavailable rows never activate
    (void)gtavi_wgive_request_entry((gtavi_worker_mem*)user, gtavi_weapon_index(e));
  }
}
static void weapon_browse_op(const gtavi_catalog_entry* e, gtavi_op_state* out, void* user) {
  if (weapon_asking(e, user) && gtavi_weapon_state(user, gtavi_weapon_index(e), 0) != 1) {
    // Identity can recover one frame before the inventory sample.
    out->status = GTAVI_STATUS_LOADING;
    out->progress = -1;
    out->text = "Checking your weapons";
    return;
  }
  gtavi_weapon_equip_op(user, e ? e->id : 0, out);
  if (out->status == GTAVI_STATUS_NONE) {
    weapon_add_op(e, out, user);
  }
  if (out->status == GTAVI_STATUS_NONE) {
    gtavi_wgive_op((const gtavi_worker_mem*)user, e ? e->id : 0, out);  // NONE outside that build
  }
  if (out->status == GTAVI_STATUS_NONE && e && weapon_give_build(user) &&
      weapon_checking(weapon_with_you(e, user), user)) {
    out->status = GTAVI_STATUS_WAITING;
    out->text = "Checking your weapons";
  }
}
static const char* weapon_browse_verb(const gtavi_catalog_entry* e, void* user) {
  const int with = weapon_with_you(e, user);
  if (with == 1) {
    return 0;  // Equip
  }
  if (weapon_checking(with, user)) {
    return "";
  }
  if (weapon_add_build(user)) {  // Give only where it is known not to be yours
    if (!weapon_give_build(user) || !weapon_givable(e)) {
      return "Add";
    }
    // Until ownership is read, Cross says nothing rather than one verb that turns into the other.
    const int owned = weapon_owned_hint(e, user);
    return owned == 0 ? "Give" : owned == 1 ? "Add" : "";
  }
  return weapon_give_build(user) ? "Give" : 0;
}
// The weapon in your hands (by spec, on a fresh same-ped read): its row reads "In Hand", and a
// first visit opens on it.
static int weapon_browse_marked(const gtavi_catalog_entry* e, void* user) {
  uint32_t spec = 0;
  return e && gtavi_weapon_in_hand(user, &spec) == 1 && spec && spec == e->id;
}
const char* gtavi_weapon_browse_label_text(uint32_t hash, void* user) {
  return gtavi_worker_label_text((gtavi_worker_mem*)user, hash);
}
// That a weapon is not carried does not say whether it is owned. A row says "Owned" or "Not Owned"
// only from the owned reading, which is taken for the open card's entry alone (gtavi_weapon_state).
// Every other such row says "Not in Inventory", which is all that is known.
static const char k_weapon_owned_stored[] = "Owned";
static const char* weapon_not_in_inventory(int owned) {
  return owned == 1 ? k_weapon_owned_stored : owned == 0 ? "Not Owned" : "Not in Inventory";
}
static const char* weapon_browse_unavailable(const gtavi_catalog_entry* e, void* user) {
  const int with = weapon_with_you(e, user);
  if (with == 1) {  // Equip: one at a time, and never over a give in flight
    const uint32_t busy = gtavi_weapon_equip_busy(user);
    return (busy && busy != e->id) ? "Another weapon is being equipped" : 0;
  }
  const int owned_read = weapon_owned_hint(e, user);
  const int owned = owned_read == 1;
  if (weapon_checking(with, user)) {
    // A lock hides the confirmation even while it still takes input. Keep the question
    // visible through a character gap. The owner check consumes Accept until recovery.
    if (weapon_asking(e, user)) {
      return 0;
    }
    if (gtavi_weapon_in_hand(user, 0) < 0) {
      return "Not in this build";
    }
    if (!owned && weapon_give_build(user) &&
        !gtavi_wgive_entry_unavailable(user, gtavi_weapon_index(e))) {
      return 0;  // Cross may ask, never add directly on an unknown reading.
    }
    return "Checking your weapons";
  }
  if (weapon_add_build(user) && with == 0) {
    // Its own progress and results show first; then one request at a time, and Not Owned only
    // where the give arm can create the record.
    gtavi_op_state o;
    weapon_add_op(e, &o, user);
    const uint32_t busy = weapon_add_busy(user);
    if (o.status != GTAVI_STATUS_NONE) {
      return 0;
    }
    if (busy && busy != e->id) {
      return "Another weapon is being added";
    }
    if (owned_read == 0) {
      return weapon_give_build(user)
                 ? gtavi_wgive_entry_unavailable((const gtavi_worker_mem*)user,
                                                 gtavi_weapon_index(e))
                 : "Not owned. Giving new weapons is not in this build";
    }
    return 0;
  }
  if (weapon_give_build(user)) {
    const char* why =
        gtavi_wgive_entry_unavailable((const gtavi_worker_mem*)user, gtavi_weapon_index(e));
    gtavi_op_state o = {GTAVI_STATUS_NONE, -1, 0, 0, 0, 0};
    gtavi_wgive_op((const gtavi_worker_mem*)user, e->id, &o);
    // A give would be refused (OWNED_STORED); its own progress and results still show first.
    return why || o.status != GTAVI_STATUS_NONE || !owned ? why : k_weapon_owned_stored;
  }
  if (with == 0) {
    return weapon_not_in_inventory(owned_read);
  }
  return gtavi_weapon_in_hand(user, 0) < 0 ? "Not in this build"
                                           : "Checking your weapons";
}
// A give is permanent and the game counts the weapon as discovered in its collection, so a give
// asks first and says both. The text must outlive the frame, hence one static buffer; only one
// question is ever open. Its two fixed parts are translated here, since composed text has no key of
// its own. NULL in a build without the give.
static char g_weapon_give_prompt[192];

#if GTAVI_HAVE_DISCOVERY_SETTING
int32_t gtavi_gives_discovered;  // default 0: a give leaves the discovery tally alone
static uint32_t s_weapon_settings_gen;
static const char* const k_discovered_values[2] = {"No", "Yes"};
static void weapon_discovered_changed(int row, int32_t value, void* user) {
  gtavi_gives_discovered = value ? 1 : 0;
  s_weapon_settings_gen++;
  gtavi_feature_gives_discovered(row, gtavi_gives_discovered, user);
}
// The store lists this table (worker_settings.c) and mirrors it when the row changes. Any stored
// value but 1 is the default.
const gtavi_setting_desc gtavi_weapons_settings[] = {GTAVI_SETTINGS_WEAPONS, {0}};
uint32_t gtavi_weapons_settings_generation(void) {
  return s_weapon_settings_gen;
}
static int weapon_gives_count(void) {
  return gtavi_gives_discovered;
}
#else
static int weapon_gives_count(void) {
  return 1;  // without the suppressor every give counts, and the confirmations say so
}
#endif
static const char* weapon_browse_confirm(const gtavi_catalog_entry* e, void* user) {
  gtavi_weapon_state_info st;
  if (weapon_asking(e, user) && gtavi_weapon_state(user, gtavi_weapon_index(e), &st) == 1 &&
      st.with_you == 1) {
    return 0;
  }
  if (!e || weapon_with_you(e, user) == 1 || !weapon_browse_gives(e, user)) {
    return 0;
  }
  const char* name = gtavi_worker_label_text((gtavi_worker_mem*)user, e->label_hash);
  if (!name || !*name) {
    name = gtavi_weapon_strings + e->label;  // the generated label
  }
  char label[GTAVI_SCENE_LABEL];
  gtavi_str_copy(label, sizeof(label), name);
  const gtavi_arg weapon = gtavi_arg_raw(label, GTAVI_RAW_DISPLAY_NAME);
  gtavi_writer w;
  gtavi_writer_init(&w, g_weapon_give_prompt, sizeof(g_weapon_give_prompt));
  gtavi_put_fmt(&w, weapon_gives_count()
                       ? "Give {0}? It stays yours and counts as discovered in the game's weapon "
                         "collection. No undo yet."
                       : "Give {0}? It stays yours and does not count as discovered in the game's "
                         "weapon collection. No undo yet.",
                &weapon, 1);
  return g_weapon_give_prompt;
}
// The card's "You" page (over the worker's gtavi_weapon_state): four separate readings. -1 shows as
// Unknown, never No. "In Inventory" is the carried reading; it does not prove that the weapon can
// be used right now, so it is not called "Usable". The worker samples only the entry asked last, so
// only this page asks.
static const char* weapon_reading(int8_t v) {
  return v < 0 ? "Unknown" : v ? "Yes" : "No";
}
static const char* weapon_stowed_reading(const gtavi_weapon_where* w) {
  if (w->stowed == 1) {
    return w->veh_src == GTAVI_TRUNK_SRC_USING ? "This vehicle" : "Last vehicle";
  }
  if (w->stowed_other == 1) {
    return "Another vehicle";
  }
  return w->stowed == 0 && w->stowed_other == 0 ? "No" : "Unknown";
}
static void weapon_state_page(int32_t i, int rated, const char* cls, gtavi_detail* d, void* user) {
  gtavi_weapon_state_info st;
  const int r = gtavi_weapon_state(user, i, &st);
  static const char* const k_body[2][3] = {
      {"No ratings for this weapon. Your weapons cannot be read in this build.",
       "No ratings for this weapon. Reading your weapons...",
       "No ratings for this weapon. In Inventory is the game's own check, not ownership or proof "
       "it fires. Stowed and found weapons are not read yet."},
      {"Your weapons cannot be read in this build.", "Reading your weapons...",
       "In Inventory is the game's own check, not ownership or proof it fires. Unknown is not "
       "No. Stowed and found weapons are not read yet."}};
  uint32_t hand = 0;
  const int hr = gtavi_weapon_in_hand(user, &hand);
  const int in_hand = hr == 1 ? (hand && hand == gtavi_weapon_entries[i].id) : -1;
  // Where the trunk read runs, the card opens on where the weapon is (one status word's sentence)
  // and gains Found and Stowed; elsewhere it keeps the two readings and says what is not read.
  gtavi_weapon_where w;
  const int where =
      r >= 0 && !weapon_add_missing(i, user) &&
      gtavi_weapon_where_read(gtavi_trunk_of(user), gtavi_weapon_entries[i].id,
                              gtavi_weapon_entries[i].category, &w);
  if (where) {
    const int with = r == 1 ? st.with_you : -1;
    gtavi_detail_text(
        d, 0, cls,
        gtavi_weapon_where_sentence(gtavi_weapon_where_status_of(&w, in_hand, with), w.veh_src));
  } else {
    gtavi_detail_text(d, 0, cls, k_body[rated != 0][r < 0 ? 0 : r == 0 ? 1 : 2]);
  }
  gtavi_detail_word_add(d, "In Your Hands", weapon_reading((int8_t)in_hand));
  // Where the trunk read holds an answer, Owned is its own: the card never says "Stowed in this
  // vehicle" beside "Owned: No".
  gtavi_detail_word_add(d, "Owned", weapon_reading((int8_t)weapon_owned_now(i, user)));
  gtavi_detail_word_add(d, "In Inventory", weapon_reading(st.with_you));
  if (where) {
    gtavi_detail_word_add(d, "Found", weapon_reading(w.found));
    gtavi_detail_word_add(d, "Stowed", weapon_stowed_reading(&w));
  }
  // The weapon wheel is not read, so the card shows no line for it rather than one that always
  // reads Unknown.
}
static int weapon_browse_detail(const gtavi_catalog_entry* e, gtavi_detail* d, void* user) {
  const int32_t i = gtavi_weapon_index(e);
  if (i < 0) {
    return 0;
  }
  const char* cls =
      e->category < GTAVI_WEAPON_CLASS_COUNT ? gtavi_weapon_classes[e->category].name : 0;
  const gtavi_weapon_stat_row* s = &gtavi_weapon_stats[i];
  const int give = weapon_give_build(user);
  // Rated weapons: the ratings, then the "You" page (R3). Unrated ones (melee, throwables, tools:
  // the game rates none) have only the "You" page. Without paging the ratings stay first.
  const int rated = s->rating[0] != GTAVI_WEAPON_NONE;
  const int page = gtavi_detail_pages(d, rated ? 2 : 1);
  if (!rated || page == 1) {
    weapon_state_page(i, rated, cls, d, user);
    return 1;
  }
  // One line of where it is (the scan's reading), then what the numbers are.
  uint32_t hand = 0;
  const int with = weapon_with_you(e, user);
  const int held = gtavi_weapon_in_hand(user, &hand) == 1 && hand && hand == e->id;
  // Columns: still checking, not in inventory, in inventory, in hand, the scan unavailable here,
  // owned, not owned (the open card asks for the owned reading on every page).
  gtavi_weapon_state_info st;
  (void)gtavi_weapon_state(user, i, &st);
  static const char* const k_where[2][7] = {
      {"Checking your weapons. Ratings are the game's own, out of 10.",
       "Not in Inventory. Ratings are the game's own, out of 10.",
       "In Inventory: Cross puts it in your hands. Ratings are the game's own, out of 10.",
       "In your hands. Ratings are the game's own, out of 10.",
       "Not in this build. Ratings are the game's own, out of 10.",
       "Owned, not in your inventory now. Ratings are the game's own, out of 10.",
       "Not Owned. Ratings are the game's own, out of 10."},
      {"Checking your weapons. A give is permanent: no undo yet.",
       "Not in Inventory. A give is permanent: no undo yet.",
       "In Inventory: Cross puts it in your hands. Ratings are the game's own, out of 10.",
       "In your hands. Ratings are the game's own, out of 10.",
       "Can't check your weapons here. A give is permanent: no undo yet.",
       "Owned, not in your inventory now. Ratings are the game's own, out of 10.",
       "Not Owned. A give is permanent: no undo yet."}};
  const int owned = weapon_owned_now(i, user);
  const int away = owned == 1 ? 5 : (owned == 0 ? 6 : 1);
  const int col = held        ? 3
                  : with >= 0 ? (with ? 2 : away)
                              : (gtavi_weapon_in_hand(user, 0) < 0 ? 4 : 0);
  const int can_give =
      give && !gtavi_wgive_entry_unavailable((const gtavi_worker_mem*)user, i);
  if (weapon_add_build(user) && give && (col == 1 || (col == 6 && can_give))) {
    gtavi_detail_text(
        d, 0, cls,
        col == 6 ? "Not Owned: Cross gives it to you. A give stays and counts as discovered "
                   "in the game's weapon collection: no undo yet."
                 : "Not in Inventory: Cross adds it, or gives it if it is not "
                   "yours. A give stays and counts as discovered in the game's weapon "
                   "collection: no undo yet.");
  } else if (weapon_add_build(user) && (col == 1 || col == 5)) {
    gtavi_detail_text(d, 0, cls,
                      col == 5
                          ? "Owned, not in your inventory now: Cross adds it back. Ratings are "
                            "the game's own, out of 10."
                          : "Not in Inventory: Cross adds it if you own it. Ratings are the "
                            "game's own, out of 10.");
  } else {
    gtavi_detail_text(d, 0, cls, k_where[give != 0][col]);
  }
  static const char* const k_names[GTAVI_WEAPON_RATINGS] = {"Damage", "Accuracy", "Handling",
                                                            "Range"};
  static const uint8_t k_tones[GTAVI_WEAPON_RATINGS] = {GTAVI_TONE_WARN, GTAVI_TONE_GOOD,
                                                        GTAVI_TONE_FOCUS, GTAVI_TONE_STAMINA};
  const gtavi_format_opts opts = {0};
  char num[GTAVI_DETAIL_VALUE];
  for (int k = 0; k < GTAVI_WEAPON_RATINGS; ++k) {
    const uint8_t t = s->rating[k];  // tenths of 10
    gtavi_format_number(num, (int)sizeof(num), t, GTAVI_FMT_FIXED, 1, "/ 10", &opts);
    gtavi_detail_meter_add(d, k_names[k], num, (int32_t)t * 100, k_tones[k]);
  }
  if (s->magazine != GTAVI_WEAPON_NONE) {  // the panel's figure, not necessarily the clip
    gtavi_format_number(num, (int)sizeof(num), s->magazine, GTAVI_FMT_INT, 0, 0, &opts);
    gtavi_detail_field_add(d, "Magazine (listed)", num);
  }
  if (s->fire_mode < GTAVI_WEAPON_FIRE_MODE_COUNT) {
    const gtavi_weapon_fire_mode* f = &gtavi_weapon_fire_modes[s->fire_mode];
    const char* text = gtavi_worker_label_text((gtavi_worker_mem*)user, f->label_hash);
    if (text) {
      gtavi_detail_field_add(d, "Fire mode", text);
    } else {
      gtavi_detail_word_add(d, "Fire mode", f->fallback);
    }
  }
  return 1;
}
// Weapon Browser > Browse By > Top Rated (a ranked view): one category per panel rating
// (the game's own /10 display ratings, unitless), each listing every rated weapon best first (equal
// ratings keep the shipped order), then the unrated (melee, throwables, tools). A weapon sits in
// each rating's list; Cross, the card, Recent and pins are still the entry's own.
#define WEAPON_TOP_CATS (GTAVI_WEAPON_RATINGS + 1)
static const char* const k_weapon_top_names[WEAPON_TOP_CATS] = {
    "Highest Damage", "Most Accurate", "Best Handling", "Longest Range", "Not Rated"};
static gtavi_catalog_category s_weapon_top_cats[WEAPON_TOP_CATS];
static uint16_t s_weapon_top_order[WEAPON_TOP_CATS * GTAVI_WEAPON_COUNT];
// Browse By > Yours: In Inventory, Not in Inventory and Still Checking, following the scan of what
// is carried. Where that scan cannot run here the last one reads Unavailable. Each entry is in
// exactly one. There are always three categories (an empty one stays, greyed), so the page never
// shifts. The lists are rebuilt when the scan moves on, but not while one of them is on screen, so
// that rows never move under the cursor.
#define WEAPON_YOURS_CATS 3
static const char* const k_weapon_yours_names[WEAPON_YOURS_CATS] = {
    "In Inventory", "Not in Inventory", "Still Checking"};
static gtavi_catalog_category s_weapon_yours_cats[WEAPON_YOURS_CATS];
static uint16_t s_weapon_yours_order[GTAVI_WEAPON_COUNT];
static uint32_t s_weapon_yours_gen;
static gtavi_catalog_view s_weapon_views[2] = {{.name = "Top Rated",
                                                .categories = s_weapon_top_cats,
                                                .order = s_weapon_top_order,
                                                .ranked = 1},
                                               {.name = "Yours",
                                                .categories = s_weapon_yours_cats,
                                                .category_count = WEAPON_YOURS_CATS,
                                                .order = s_weapon_yours_order,
                                                .order_count = GTAVI_WEAPON_COUNT}};
static void weapon_yours_build(void* user) {
  (void)gtavi_weapon_scan_known(user, &s_weapon_yours_gen);
  const int none = gtavi_weapon_in_hand(user, 0) < 0;
  uint32_t at = 0;
  for (uint32_t k = 0; k < WEAPON_YOURS_CATS; ++k) {
    const uint32_t first = at;
    for (uint32_t i = 0; i < GTAVI_WEAPON_COUNT; ++i) {
      const int c = gtavi_weapon_carried(user, (int32_t)i);
      if ((uint32_t)(c == 1 ? 0 : c == 0 ? 1 : 2) == k) {
        s_weapon_yours_order[at++] = (uint16_t)i;
      }
    }
    s_weapon_yours_cats[k] =
        (gtavi_catalog_category){.name = (none && k == 2) ? "Unavailable" : k_weapon_yours_names[k],
                                 .first = first,
                                 .count = at - first};
  }
}
// While the browser is on screen it keeps the scan asked for (every page of it, not only the rows
// drawn) and follows it in Yours.
static void weapon_browse_tick(void* user) {
  const gtavi_menu_state* st = user ? &gtavi_core_of(user)->state : 0;
  if (!gtavi_catalog_in_use(&gtavi_weapon_catalog, st) || gtavi_weapon_in_hand(user, 0) < 0) {
    return;
  }
  uint32_t gen = 0;
  (void)gtavi_weapon_scan_known(user, &gen);
  if (gen != s_weapon_yours_gen &&
      !gtavi_catalog_listing(st, s_weapon_yours_cats, WEAPON_YOURS_CATS)) {
    weapon_yours_build(user);
  }
}
static void weapon_views_open(void* user) {
  weapon_yours_build(user);
  if (s_weapon_views[0].category_count) {
    return;  // built once: the tables are generated constants
  }
  uint32_t at = 0, ncat = 0;
  for (uint32_t k = 0; k < WEAPON_TOP_CATS; ++k) {
    const uint32_t first = at;
    for (uint32_t i = 0; i < GTAVI_WEAPON_COUNT; ++i) {
      const uint8_t* r = gtavi_weapon_stats[i].rating;
      const int rated = r[0] != GTAVI_WEAPON_NONE;
      if (k < GTAVI_WEAPON_RATINGS ? (!rated || r[k] == GTAVI_WEAPON_NONE) : rated) {
        continue;
      }
      uint32_t j = at++;
      while (k < GTAVI_WEAPON_RATINGS && j > first &&
             gtavi_weapon_stats[s_weapon_top_order[j - 1]].rating[k] < r[k]) {
        s_weapon_top_order[j] = s_weapon_top_order[j - 1];
        --j;
      }
      s_weapon_top_order[j] = (uint16_t)i;
    }
    if (at > first) {
      s_weapon_top_cats[ncat++] = (gtavi_catalog_category){
          .name = k_weapon_top_names[k], .first = first, .count = at - first};
    }
  }
  s_weapon_views[0].order_count = at;
  s_weapon_views[0].category_count = ncat;
}
// In a Top Rated list, each row shows the rating it is ranked by ("9.6"), so the order explains
// itself; elsewhere (and under Not Rated) nothing.
static const char* weapon_browse_meta(const gtavi_catalog_entry* e, void* user) {
  (void)user;
  const gtavi_catalog_category* c = gtavi_catalog_category_shown();
  const int32_t i = gtavi_weapon_index(e);
  if (gtavi_catalog_view_shown() != &s_weapon_views[0] || i < 0 || !c || c < s_weapon_top_cats ||
      c >= s_weapon_top_cats + s_weapon_views[0].category_count) {
    return 0;
  }
  uint32_t k = 0;  // the rating: the category's name is its rating's name
  while (k < GTAVI_WEAPON_RATINGS && c->name != k_weapon_top_names[k]) {
    ++k;
  }
  const uint8_t r = k < GTAVI_WEAPON_RATINGS ? gtavi_weapon_stats[i].rating[k] : GTAVI_WEAPON_NONE;
  if (r == GTAVI_WEAPON_NONE) {
    return 0;
  }
  static char ring[16][8];
  static uint32_t next;
  char* t = ring[next++ % 16u];
  gtavi_writer w;
  gtavi_writer_init(&w, t, (int)sizeof(ring[0]));
  gtavi_put_fixed(&w, r, 1);
  return t;
}
static const gtavi_menu_item* weapon_browse_head(void* user);
const gtavi_catalog gtavi_weapon_catalog = {.title = "Weapon Browser",
                                            .categories = gtavi_weapon_classes,
                                            .category_count = GTAVI_WEAPON_CLASS_COUNT,
                                            .entries = gtavi_weapon_entries,
                                            .entry_count = GTAVI_WEAPON_COUNT,
                                            .activate = weapon_browse_activate,
                                            .unavailable = weapon_browse_unavailable,
                                            .verb = "Equip",
                                            .category_hint = "Category",
                                            .label_text = gtavi_weapon_browse_label_text,
                                            .sort_key = gtavi_menu_catalog_sort_key,
                                            .page_id = 0x5200,
                                            .detail = weapon_browse_detail,
                                            .strings = gtavi_weapon_strings,
                                            .op = weapon_browse_op,
                                            .confirm = weapon_browse_confirm,
                                            .on_open = weapon_views_open,
                                            .meta = weapon_browse_meta,
                                            .views = s_weapon_views,
                                            .view_count = 2,
                                            .tick = weapon_browse_tick,
                                            .marked = weapon_browse_marked,
                                            .marked_note = "In Hand",
                                            .entry_verb = weapon_browse_verb,
                                            .head = weapon_browse_head};

// Return to Remembered Weapon (worker GTAVI_WRET_*).
static int32_t g_wret_zero;
static void wret_remember_press(int row, int32_t value, void* user) {
  (void)row;
  (void)value;
  gtavi_weapon_remember_request(user);
}
static void wret_return_press(int row, int32_t value, void* user) {
  (void)row;
  (void)value;
  gtavi_weapon_return_request(user);
}
static void wret_remember_op(const gtavi_menu_item* it, gtavi_op_state* out, void* user) {
  (void)it;
  gtavi_weapon_return_op(user, GTAVI_WRET_REQ_REMEMBER, out);
}
static void wret_return_op(const gtavi_menu_item* it, gtavi_op_state* out, void* user) {
  (void)it;
  gtavi_weapon_return_op(user, GTAVI_WRET_REQ_RETURN, out);
}
// The remembered weapon's name: the game's text for its spec, else the catalog's fallback label,
// else "A weapon" (a spec the catalog does not name), "None" when nothing is remembered.
static int wret_text(int32_t value, char* buf, int cap, void* user) {
  (void)value;
  int32_t held = 0;
  const uint32_t spec = (uint32_t)gtavi_weapon_remembered(user, &held);
  if (!held) {
    return gtavi_tr_copy(buf, cap, "None");
  }
  const char* name = spec ? gtavi_worker_label_text((gtavi_worker_mem*)user, spec) : 0;
  for (uint32_t i = 0; !name && spec && i < GTAVI_WEAPON_COUNT; ++i) {
    if (gtavi_weapon_entries[i].id == spec) {
      name = gtavi_weapon_strings + gtavi_weapon_entries[i].label;
    }
  }
  return name ? gtavi_str_copy(buf, cap, name) : gtavi_tr_copy(buf, cap, "A weapon");
}

// Weapons > Quick Switch: Remember, the remembered weapon and Return as one tool.
static const gtavi_menu_item k_quick_switch_items[] = {
    {GTAVI_ACTION_F("Remember Current Weapon", wret_remember_press), .id = 0x0506,
     .verb = "Remember", .op = wret_remember_op, .flags = GTAVI_ITEM_WHEEL_REPORT,
     .desc = "Notes the exact weapon in your hands, so you can switch back to it later."},
    {GTAVI_INFO_F("Remembered Weapon", &g_wret_zero, wret_text), .id = 0x0507,

     .desc = "The weapon Remember noted. Forgotten when your character changes."},
    {GTAVI_ACTION_F("Return to Remembered Weapon", wret_return_press), .id = 0x0508,
     .verb = "Switch", .op = wret_return_op, .flags = GTAVI_ITEM_WHEEL_REPORT,
     .unavailable = gtavi_weapon_return_unavailable,
     .desc = "Switches back to that very weapon if you still have it. Another weapon of the "
             "same type does not count."},
};
static const gtavi_menu_page g_quick_switch_page = {
    GTAVI_PAGE_F("Quick Switch", k_quick_switch_items), .id = 0x5000, .crumb = "Quick Switch"};
// The Weapons page: ammo first without a heading, then what you carry. Explosive Rounds changes the
// ammo, so it is in the ammo group. The Quick Switch rows have a page of their own to keep this one
// inside the default window.
//
// Weapon Browser > Add All Owned Weapons: the worker adds every owned weapon, one request at a
// time. DONE only when every one ended in your inventory, those already there included; a full
// weapon class can leave one out. In builds with the give the row is Give All Weapons, the same run
// that also gives what is missing. A firearm you carry without owning it stays that way.
static char s_add_all_text[GTAVI_SCENE_DESC];
// The run these rows started (the worker's wgi_all_runs after the press): the worker's run state is
// shared with Saved Loadouts' list runs, and the rows show only their own.
static uint32_t s_add_all_run;
static void weapon_add_all_started(void* user, uint32_t before) {
  const uint32_t now = gtavi_wgi_all_runs(user);
  if (now != before) {
    s_add_all_run = now;  // a BUSY press starts nothing and keeps the last one
  }
}
static void weapon_add_all_fn(int row, int32_t value, void* user) {
  const uint32_t before = gtavi_wgi_all_runs(user);
  gtavi_feature_weapon_give_inventory_all(row, value, user);
  weapon_add_all_started(user, before);
}
static void weapon_give_all_fn(int row, int32_t value, void* user) {
  const uint32_t before = gtavi_wgi_all_runs(user);
  gtavi_feature_weapon_give_all(row, value, user);
  weapon_add_all_started(user, before);
}
static void weapon_add_all_op(const gtavi_menu_item* it, gtavi_op_state* out, void* user) {
  (void)it;
  if (!s_add_all_run || gtavi_wgi_all_runs(user) != s_add_all_run) {
    out->status = GTAVI_STATUS_NONE;  // not started here, or another run (a loadout's) came after
    out->progress = -1;
    out->text = 0;
    out->count = out->total = 0;
    return;
  }
  uint32_t total = 0, done = 0, ok = 0;
  int32_t fail = 0;
  const int32_t st = gtavi_weapon_give_inventory_all_state(user, &total, &done, &ok, &fail);
  out->status = GTAVI_STATUS_NONE;
  out->progress = -1;
  out->text = 0;
  out->count = (int32_t)(st == GTAVI_WGI_ALL_RUNNING ? done : ok);
  out->total = (int32_t)total;
  if (st == GTAVI_WGI_ALL_IDLE) {
    out->count = out->total = 0;
    return;
  }
  const int give = gtavi_weapon_give_all_mode(user);
  if (st == GTAVI_WGI_ALL_RUNNING) {
    out->status = GTAVI_STATUS_PENDING;
    out->text = give ? "Giving your weapons" : "Adding your weapons";
    return;
  }
  if (st == GTAVI_WGI_ALL_FINISHED && !total) {
    out->status = GTAVI_STATUS_CANCELLED;
    out->text = give ? "No weapons to give: nothing sent" : "No owned weapons found: nothing sent";
    return;
  }
  if (st == GTAVI_WGI_ALL_FINISHED && ok >= total) {
    out->status = GTAVI_STATUS_DONE;
    out->text = "All in your inventory";
    return;
  }
  const uint32_t full = give ? gtavi_wgi_all_full(user) : 0;
  gtavi_writer w;
  gtavi_writer_init(&w, s_add_all_text, (int)sizeof(s_add_all_text));
  out->text = s_add_all_text;
  if (st == GTAVI_WGI_ALL_FINISHED && full && ok + full >= total) {
    // Give All: everything is yours; the game's carry limit left some out of the inventory.
    out->status = GTAVI_STATUS_DONE;
    const gtavi_arg a[3] = {GTAVI_ARG_INT((int32_t)ok), GTAVI_ARG_INT((int32_t)total),
                            GTAVI_ARG_INT((int32_t)full)};
    gtavi_put_fmt(&w, "{0} of {1} carried; {2} yours, no room to carry", a, 3);
    return;
  }
  const uint32_t unowned = give ? gtavi_wgi_all_unowned(user) : 0;
  int32_t ws = GTAVI_STATUS_NONE;
  const char* why = gtavi_weapon_add_words(fail, &ws);
  out->status = st == GTAVI_WGI_ALL_CANCELLED ? GTAVI_STATUS_CANCELLED : GTAVI_STATUS_PARTIAL;
  if (unowned) {
    out->count = (int32_t)(ok + full);
    const gtavi_arg counts[] = {GTAVI_ARG_INT(out->count), GTAVI_ARG_INT(out->total),
                                GTAVI_ARG_INT((int32_t)unowned)};
    gtavi_put_fmt(&w, "{0} of {1} owned. With you but not yours: {2}", counts, 3);
    if (why && fail != GTAVI_WGI_R_CARRIED_ONLY && fail != GTAVI_WGI_R_CLASS_FULL) {
      gtavi_put(&w, ". ");
      gtavi_put_tr(&w, why);
    }
  } else {
    const gtavi_arg a[3] = {GTAVI_ARG_INT((int32_t)ok), GTAVI_ARG_INT((int32_t)total),
                            GTAVI_ARG_WORD(why)};
    gtavi_put_fmt(&w, why ? "{0} of {1}. {2}" : "{0} of {1} added", a, 3);
  }
  if (give && st == GTAVI_WGI_ALL_CANCELLED) {
    gtavi_put_fmt(&w, "; what was given stays yours", 0, 0);  // a give has no undo
  }
}
static const char* weapon_add_all_unavailable(void* user) {
  uint32_t total = 0;
  if (gtavi_weapon_give_inventory_all_state(user, &total, 0, 0, 0) == GTAVI_WGI_ALL_RUNNING) {
    // Its own run shows on the row; another one (a loadout's) only blocks it.
    return gtavi_wgi_all_runs(user) == s_add_all_run ? 0 : "Other weapons are being added";
  }
  return weapon_add_busy(user) ? "Another weapon is being added" : 0;
}
// The Weapon Browser's head row, so the Weapons page keeps its first window.
static const gtavi_menu_item k_weapon_add_all = {
    GTAVI_ACTION_F("Add All Owned Weapons", weapon_add_all_fn),
    .id = 0x0511,
    .verb = "Add All",
    .op = weapon_add_all_op,
    .unavailable = weapon_add_all_unavailable,
    .flags = GTAVI_ITEM_EXPERIMENTAL | GTAVI_ITEM_NO_PIN,
    .desc =
        "Brings every weapon you own back into your inventory, one at a time. Weapons you do "
        "not own are not added."};
// With the give as well: every firearm, owned or not, into the inventory where it fits.
static const gtavi_menu_item k_weapon_give_all = {
    GTAVI_ACTION_F("Give All Weapons", weapon_give_all_fn),
    .id = 0x0512,
    .verb = "Give All",
    .op = weapon_add_all_op,
    .unavailable = weapon_add_all_unavailable,
    .confirm =
        "Give firearms? Skips those you carry but don't own. New ones stay yours and count as "
        "discovered in the game's weapon collection. No undo yet.",
    .flags = GTAVI_ITEM_NO_PIN,
    .desc =
        "Each new firearm counts as discovered in the game's weapon collection. Skips those you "
        "carry but don't own. Adds yours back if there's room."};
#if GTAVI_HAVE_DISCOVERY_SETTING
static const gtavi_menu_item k_weapon_give_all_silent = {
    GTAVI_ACTION_F("Give All Weapons", weapon_give_all_fn),
    .id = 0x0512,
    .verb = "Give All",
    .op = weapon_add_all_op,
    .unavailable = weapon_add_all_unavailable,
    .confirm =
        "Give firearms? Skips those you carry but don't own. New ones stay yours but none counts "
        "as discovered in the game's weapon collection. No undo yet.",
    .flags = GTAVI_ITEM_NO_PIN,
    .desc =
        "Skips firearms you carry but don't own. New ones stay yours without counting as discovered. "
        "Adds your weapons back if there's room."};
#endif
static const gtavi_menu_item* weapon_browse_head(void* user) {
  if (!weapon_add_build(user)) {
    return 0;
  }
#if GTAVI_HAVE_DISCOVERY_SETTING
  if (weapon_give_build(user) && !gtavi_gives_discovered) {
    return &k_weapon_give_all_silent;
  }
#endif
  return weapon_give_build(user) ? &k_weapon_give_all : &k_weapon_add_all;
}
// Weapons > Loadouts: the player's saved loadouts, and Put Away where the build offers it.
static const gtavi_menu_item k_loadouts_group_items[] = {
    {GTAVI_SUBMENU_F("Saved Loadouts", &gtavi_loadouts_page), .id = 0x0513,
     .desc = "Save the weapons with you and bring them back later, one set per press."},
    {GTAVI_SUBMENU_F("Put Away", &gtavi_put_away_page), .id = 0x0516, .needs = GTAVI_ARM_PUT_AWAY,
     .desc = "Put a gun of yours away without a trunk or a locker: it stays yours, not carried."},
};
static const gtavi_menu_page g_loadouts_group_page = {
    GTAVI_PAGE_F("Loadouts", k_loadouts_group_items), .id = 0x0520, .crumb = "Loadouts",
    .hidden = gtavi_rows_hidden};
static const gtavi_menu_item k_weapons_items[] = {
    {GTAVI_TOGGLE_BOUND_F("Infinite Ammo", ammo_requested), .id = 0x0103,
     .holds = GTAVI_HOLDS(GTAVI_HELD_AMMO), .target = GTAVI_TARGET_PLAYER, .op = gtavi_hold_op,
     .desc = "Keeps your weapon's ammunition full while on."},
    {GTAVI_ACTION_F("Refill Ammo", gtavi_feature_refill_ammo), .id = 0x0105, .verb = "Refill",
     .op = refill_ammo_op,
     .desc = "Fills the reserve ammunition of every gun you carry; the loaded magazine stays as it "
             "is until you reload."},
    {GTAVI_TOGGLE_F("Explosive Rounds", &gtavi_menu_explosive_rounds,
                    gtavi_feature_explosive_rounds),
     .id = 0x0509, .op = gtavi_explosive_rounds_op, .describe = explosive_rounds_describe,
     .holds = GTAVI_HOLDS2(GTAVI_HELD2_XR), .target = GTAVI_TARGET_PLAYER,
     .unavailable = gtavi_explosive_rounds_unavailable,
     .desc = "Your bullets and arrows explode where they hit, with any gun. Rubber bullets, melee "
             "and thrown weapons are unchanged. Turns off when your character changes."},
    {GTAVI_TOGGLE_F("Fire Rounds", &gtavi_menu_fire_rounds, gtavi_feature_fire_rounds),
     .id = 0x050a, .needs = GTAVI_ARM_SFX, .op = gtavi_fire_rounds_op,
     .describe = fire_rounds_describe, .holds = GTAVI_HOLDS2(GTAVI_HELD2_FIRE),
     .target = GTAVI_TARGET_PLAYER, .unavailable = gtavi_fire_rounds_unavailable,
     .flags = GTAVI_ITEM_EXPERIMENTAL,
     .desc =
         "Your shots set fire where they hit. Experimental: which weapons it covers is not known "
         "yet. Turns off when your character changes."},
    GTAVI_SECTION("Inventory"),
    {GTAVI_CATALOG_ITEM_F("Weapon Browser", &gtavi_weapon_catalog), .id = 0x0505,
     .desc = "Every weapon with the game's ratings. Equip one you carry, add back one you own, "
             "or give a firearm: a give stays and counts as discovered in the game's weapon "
             "collection."},
    {GTAVI_SUBMENU_F("Loadouts", &g_loadouts_group_page), .id = 0x0514,
     .desc = "Save the weapons you carry and bring them back, or put a gun away."},
#if GTAVI_HAVE_DISCOVERY_SETTING
    {GTAVI_STEPPER_F("Gives Count as Discovered", &gtavi_gives_discovered, k_discovered_values, 2,
                     weapon_discovered_changed),
     .id = 0x0515, .flags = GTAVI_ITEM_CHOICE | GTAVI_ITEM_EXPERIMENTAL,
     .desc = "Whether a weapon you give yourself counts as discovered in the game's weapon "
             "collection, with its notice. Your own weapons added back are unchanged."},
#endif
    {GTAVI_SUBMENU_F("Quick Switch", &g_quick_switch_page), .id = 0x0510,
     .desc = "Remember the weapon in your hands and switch back to that very one later."},
};
const gtavi_menu_page gtavi_menu_weapons_page = {GTAVI_PAGE_F("Weapons", k_weapons_items),
                                                 .id = 0x0500, .crumb = "Weapons",
                                                 .hidden = gtavi_rows_hidden};
