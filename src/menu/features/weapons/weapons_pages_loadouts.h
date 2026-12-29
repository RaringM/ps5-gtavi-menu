// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) RaringM
#pragma once

#include <stdint.h>

#include "menu/ui/menu_item.h"
#include "menu/core/menu_prefs.h"
#include "menu/core/worker_access.h"

#ifdef __cplusplus
extern "C" {
#endif

// Weapons > Loadouts > Saved Loadouts: up to GTAVI_PREFS_LOADOUTS saved sets of weapons, kept in
// the settings and never applied by themselves. Ammo and attachments are not saved.
// - Save Current Weapons records the weapons with you (carried, not everything owned) and the one
//   in your hands, and names the set after the character ("Lucia 2"). The worker writes it
//   (gtavi_loadout_save), because only the worker writes the settings block.
// - Apply brings back each saved weapon that is not with you, then puts the saved hand weapon in
//   your hands. It is DONE only when every saved weapon reads with you and the hand weapon is in
//   hand.
// - The page's card lists each weapon with its reading now, or with its result after an Apply.
// - The other character's loadouts stay listed, but Apply on one is refused ("Lucia only").
extern const struct gtavi_menu_page gtavi_loadouts_page;

// Weapons > Loadouts > Put Away: every firearm you carry, one row each; Cross puts it away (still
// yours, not carried, as a fresh give leaves it). Rows stay put while the page is open. It and
// Apply Exactly use the worker's stow service (weapons_stow.h) wherever Put Away is offered
// (GTAVI_ARM_PUT_AWAY).
extern const struct gtavi_menu_page gtavi_put_away_page;

// The Weapon Browser's words for a give-into-the-inventory result (GTAVI_WGI_R_*), and its status
// (GTAVI_STATUS_*): shared by the browser rows and the loadout report. NULL for NONE. Only a HAS
// readback (VERIFIED, GIVEN) is DONE; a transaction id without it stays PARTIAL.
const char* gtavi_weapon_add_words(int32_t r, int32_t* status);
// The kits People > Give Weapons gives, in the order of gtavi_loadouts. Kit k's weapons by the
// game's own names, in the active language's list sentence, written at run time; NULL while any of
// them has no game text (also with no game, on the host). Each kit keeps its own text, valid until
// that kit is written again.
const char* gtavi_weapon_kit_names(int32_t k, void* user);
// The same names joined by " + " into buf (a short value, as the row shows): the length written, or
// 0 with buf empty while any name has no game text or the names do not fit.
int gtavi_weapon_kit_joined(int32_t k, char* buf, int cap, void* user);
// Once per frame from the worker tick, open menu or not: an apply advances, and its result is
// fixed the frame it finishes, whether or not a loadouts page is drawn.
void gtavi_loadouts_tick(void* user);
// Turn Off All and retirement (gtavi_menu_release_rows): an apply in progress ends "Stopped", so no
// equip is asked for afterwards. The worker's list run is stopped by its own cancel.
void gtavi_loadouts_stop(void* user);
gtavi_job_phase gtavi_loadouts_job_state(const gtavi_worker_mem* m);

#ifdef __cplusplus
}
#endif
