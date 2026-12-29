// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) RaringM
#pragma once

#include "menu/core/blob_linkage.h"

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

// Put Away (stow): the worker service behind the menu's Put Away and Apply Exactly rows. It does
// what the game's own stow does: a weapon the character owns and carries becomes owned but not
// carried, the state a fresh give leaves.
//
// Never stowed: a record in an unowned slot (the game's own path would destroy it), a weapon tagged
// as a tool, and unarmed. "Owned" here is only what the walk over the records found; "with you" is
// only what HAS_PED_GOT_WEAPON says.
//
// Single stows and a list run need the Put Away capability.
enum {
  GTAVI_WSTOW_R_NONE = 0,
  GTAVI_WSTOW_R_PENDING,       // sent, reading back
  GTAVI_WSTOW_R_NOT_WITH_YOU,  // HAS read 0 at the start: nothing sent
  GTAVI_WSTOW_R_NOT_OWNED,     // no owned record (a found weapon is never stowed): nothing sent
  GTAVI_WSTOW_R_REFUSED,       // the native returned 0
  GTAVI_WSTOW_R_VERIFIED,      // HAS read 0 and the record is still in the owned walk
  GTAVI_WSTOW_R_UNVERIFIED,    // a transaction id; HAS never read 0, or the record left the walk
  GTAVI_WSTOW_R_BUSY,          // a stow, an add or a run was running: nothing sent
  GTAVI_WSTOW_R_UNAVAILABLE,   // no service, a native, the player or a character inventory missing
  GTAVI_WSTOW_R_CHARACTER,     // the played character changed while it ran
  GTAVI_WSTOW_R_STOPPED,       // retirement or Turn Off All
  GTAVI_WSTOW_R_MISSION,       // a mission holds the player's weapons: nothing sent
  GTAVI_WSTOW_R_DEAD,          // dead or dying
  GTAVI_WSTOW_R_IN_HAND,       // the weapon is in the player's hands: nothing sent
  GTAVI_WSTOW_R_RETURNED,      // a list run put it away, then asked it back: HAS reads 1 again
  GTAVI_WSTOW_R_STILL_AWAY,    // a list run put it away and it was not read back: still put away
};
// One weapon: gtavi_weapon_entries[entry] (an item's on_change; `row` unused).
void gtavi_feature_weapon_stow(int row, int32_t entry, void* user);
// GTAVI_WSTOW_R_* for the entry with id `entry_id` (the spec): PENDING while it runs, then its
// result for GTAVI_FEEDBACK_TICKS; NONE otherwise.
int32_t gtavi_weapon_stow_result(const void* user, uint32_t entry_id);
// A list (Apply Exactly): each of `specs` (distinct, nonzero, at most GTAVI_WGI_LIST_MAX) in the
// order given, one per tick. A refusal, an unverified stow or a stop ends the run there and what it
// had sent away is asked back: RETURNED or STILL_AWAY, by readback. Returns NONE when the run
// started, else UNAVAILABLE, BUSY or MISSION.
int32_t gtavi_weapon_stow_list(void* user, const uint32_t* specs, uint32_t n);
// The last list run: GTAVI_WGI_ALL_* (RUNNING, then FINISHED or CANCELLED, then IDLE), and its k-th
// spec's GTAVI_WSTOW_R_* (NONE before it is examined, PENDING while it runs).
int32_t gtavi_weapon_stow_list_state(const void* user);
int32_t gtavi_weapon_stow_list_result(const void* user, uint32_t k);

// What the worker calls (user: the worker's memory): one step a tick; nonzero while a list run may
// still hold weapons away (while it stows or asks back); and a stop (unloading, Turn Off All),
// which ends a single stow, or ends a list run as STOPPED and asks back what it had put away.
void gtavi_worker_weapon_stow(void* user);
uint32_t gtavi_weapon_stow_held(const void* user);
void gtavi_weapon_stow_stop(void* user);
GTAVI_SHARED gtavi_job_phase gtavi_stow_job_state(const gtavi_worker_mem* m);

#ifdef __cplusplus
}
#endif
