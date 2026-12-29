// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) RaringM
#pragma once

#include <stdint.h>

#include "menu/core/menu_setting.h"
#include "menu/core/worker_access.h"
#include "menu/features/weapons/weapons.h"
#include "menu/ui/menu_catalog.h"

#ifdef __cplusplus
extern "C" {
#endif

// Where one weapon is, for the played character: the Weapon Browser's status word (In Your Hands,
// Carried, In This Vehicle, Owned, Found, Not Owned). It combines the read of the car trunk and
// weapon records (gtavi_trunk_ctl) with what is in hand and carried. A missing reading is never a
// No: if one the rule needs is absent, stale or cut short, the word is Checking or Unknown, never
// Not Owned.
typedef enum {
  GTAVI_WHERE_UNREAD =
      0,  // the trunk read does not run in this build, or the weapon is not a firearm
  GTAVI_WHERE_CHECKING,  // not sampled yet, or the hand or HAS reading is not in
  GTAVI_WHERE_UNKNOWN,   // the read failed, or it could not hold every record
  GTAVI_WHERE_IN_HANDS,
  GTAVI_WHERE_CARRIED,
  GTAVI_WHERE_IN_VEHICLE,    // a record of it stowed in the vehicle the read asked about
  GTAVI_WHERE_OWNED,         // an owned record, put away
  GTAVI_WHERE_OWNED_STOWED,  // an owned record stowed in some other vehicle
  GTAVI_WHERE_FOUND,         // a record in an unowned slot only: lost when wasted or busted
  GTAVI_WHERE_NOT_OWNED,     // every slot read whole, and none holds it
} gtavi_weapon_where_status;

// The ownership facts of one spec in the latest sample. Each is -1 when it cannot be told.
typedef struct {
  int8_t owned;         // a record in the owned slot
  int8_t owned_away;    // an owned record put away (location 0)
  int8_t found;         // a record in either unowned slot
  int8_t stowed;        // a record of it stowed in the vehicle asked about
  int8_t stowed_found;  // that stowed record is in an unowned slot
  int8_t stowed_other;  // an owned record with a location that is not that vehicle's
  uint8_t veh_src;      // GTAVI_TRUNK_SRC_* of the vehicle asked about
  uint8_t sample;       // GTAVI_WHERE_SAMPLE_*
} gtavi_weapon_where;
#define GTAVI_WHERE_SAMPLE_NONE 0u    // not sampled yet, or a sample is being written
#define GTAVI_WHERE_SAMPLE_OK 1u      // the latest sample walked the container
#define GTAVI_WHERE_SAMPLE_FAILED 2u  // the latest sample stopped at a guard: an empty table

// The facts for `spec` (a weapon of catalog class `category`) from `t`. Returns 0 when they do not
// apply: no read in this build, or a class the read does not cover (melee, throwables and tools,
// whose unowned-slot records are not found weapons). Pure.
int gtavi_weapon_where_read(const gtavi_trunk_ctl* t, uint32_t spec, uint32_t category,
                            gtavi_weapon_where* out);
// The status word's rule over the facts and the two readings: `in_hand` and `with_you` are 1, 0,
// or -1 when not read. First rule that applies, carried before any ownership fact; without HAS it
// is Checking.
gtavi_weapon_where_status gtavi_weapon_where_status_of(const gtavi_weapon_where* w, int in_hand,
                                                       int with_you);
// The card's first sentence for a status (NULL for GTAVI_WHERE_UNREAD).
const char* gtavi_weapon_where_sentence(gtavi_weapon_where_status s, uint8_t veh_src);

// The Weapons page (the root links it) and what other pages share with it.
extern const gtavi_menu_page gtavi_menu_weapons_page;
// The Weapon Browser (pinnable: gtavi_catalog_registry names it).
extern const gtavi_catalog gtavi_weapon_catalog;
// A weapon's display name by its text key (the runtime lookup; NULL = the generated label).
const char* gtavi_weapon_browse_label_text(uint32_t hash, void* user);

// Weapons > Gives Count as Discovered: whether a give lets the game count the weapon as discovered
// in its weapon collection. Off needs the worker's suppressor around every add. A build without the
// suppressor leaves the row out, and there a give always counts.
#ifndef GTAVI_HAVE_DISCOVERY_SETTING
#define GTAVI_HAVE_DISCOVERY_SETTING 0
#endif
#if GTAVI_HAVE_DISCOVERY_SETTING
extern int32_t
    gtavi_gives_discovered;  // 1: a give counts; 0 (the default): the worker suppresses it
extern const gtavi_setting_desc gtavi_weapons_settings[];  // menu_setting.h
uint32_t gtavi_weapons_settings_generation(void);
// The row hands every change to the worker's suppressor service, like any feature row. Only that
// service defines this function, so a build with the row and without the service does not link. A
// value loaded from the settings file does not make this call: the service reads the variable
// itself when a give starts.
void gtavi_feature_gives_discovered(int row, int32_t value, void* user);
#endif

#ifdef __cplusplus
}
#endif
