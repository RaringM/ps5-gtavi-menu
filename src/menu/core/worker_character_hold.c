// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) RaringM
// What the worker set on the played character has to be undone on that same character. This file
// remembers whom a setting was made on, and tells after a load or a switch whether they are still
// there.

#include "menu/core/worker_internal.h"

GTAVI_SHARED void gtavi_applied_note(gtavi_applied_ped* k, uint64_t ped, const uint64_t h[2]) {
  k->ped = ped;
  k->h[0] = h[0];
  k->h[1] = h[1];
}

static int gtavi_character_release_owed(const gtavi_worker_mem* m) {
  return m->god_applied || m->god_release_rehomed || m->ammo_applied ||
         m->nw_disable_applied || m->breath_applied || m->ragdoll_applied || m->regen_applied;
}

static int gtavi_character_hold_requested(const gtavi_worker_mem* m) {
  return m->god_requested || m->ammo_requested || m->nw_requested || m->breath_requested ||
         m->ragdoll_off_requested || m->regen_requested;
}

GTAVI_SHARED int gtavi_cs_look_held(const gtavi_worker_mem* m) {
  return m->cs_ap_state != GTAVI_CS_AP_IDLE || m->cs_original[0].held || m->cs_original[1].held;
}

GTAVI_SHARED uint32_t gtavi_cs_character(const gtavi_worker_mem* m) {
  return m->played_identity.coherent && m->cs_actor_generation == m->played_identity.generation
             ? m->cs_actor_key
             : GTAVI_CHAR_ANY;
}

GTAVI_SHARED void gtavi_worker_played_identity_sample(gtavi_worker_mem* m) {
  const uint64_t ped = gtavi_player_ped_ptr(m);
  // Retirement still needs a checked player for Studio restores and returning stowed items.
  // A held vehicle also needs an unbroken identity: a lost handle would read as a load. A row
  // on the character gives up one that a load replaced only once the next one is read.
  const int need_handle =
      gtavi_character_release_owed(m) || m->nc_held || m->invis_applied || m->bike_applied ||
      m->sj_applied || m->veh_gravity.applied || m->veh_speed.applied ||
      (m->held_mask_ext & (GTAVI_HELD2_POWER | GTAVI_HELD2_GEARS | GTAVI_HELD2_STOW)) ||
      (!m->release_all && (ped || gtavi_character_hold_requested(m))) ||
      (m->release_all && m->cs_apply_on && gtavi_cs_look_held(m));
  m->god_call.ret[0] = 0;
  m->god_call.ret[1] = 0;
  if (need_handle && GTAVI_NAT(m, GET_PLAYER_PED)) {
    m->god_call.cells_ptr = (uintptr_t)m->god_call.args;
    m->god_call.ret_ptr = (uintptr_t)m->god_call.ret;
    m->god_call.argcount = 1;
    m->god_call.reserved = 0;
    m->god_call.args[0] = 0;  // local Story Mode player
    gtavi_game_call(GTAVI_NAT(m, GET_PLAYER_PED), &m->god_call);
  }
  const uint64_t* h = m->god_call.ret;
  const uint64_t resolved =
      (h[0] || h[1]) && m->entity_resolver ? (uintptr_t)gtavi_entity_ptr(m, h) : 0;
  gtavi_played_identity* const played = &m->played_identity;
  const int coherent = ped && resolved == ped;
  if (ped != played->observed.ped || h[0] != played->observed.h[0] ||
      h[1] != played->observed.h[1] || (coherent && !played->coherent)) {
    played->generation++;
  }
  gtavi_applied_note(&played->observed, ped, h);
  played->resolved = resolved;
  played->coherent = (uint32_t)coherent;
}

enum { GTAVI_HOLD_WAIT_LIMIT = 360 };

GTAVI_SHARED void gtavi_worker_hold_sample(gtavi_worker_mem* m) {
  const uint32_t previous = m->hold_sample_state;
  m->hold_resumed = 0;
  m->hold_left_pending = 0;
  if (!gtavi_character_hold_requested(m) && !gtavi_character_release_owed(m)) {
    m->hold_sample_state = GTAVI_HOLD_SAMPLE_IDLE;
    m->hold_wait_ticks = 0;
    return;
  }
  const gtavi_played_identity* const played = &m->played_identity;
  const uint64_t ped = played->observed.ped;
  const int have_handle = played->observed.h[0] || played->observed.h[1];
  if (played->coherent) {
    m->hold_sample_state = GTAVI_HOLD_SAMPLE_READY;
  } else if (!have_handle && !ped) {
    m->hold_sample_state = GTAVI_HOLD_SAMPLE_LOADING;
#ifndef GTAVI_WORKER_BLOB
  } else if (have_handle && !m->entity_resolver && (ped || !m->player_ped_global)) {
    // Minimal host fixtures can model GET_PLAYER_PED without a game entity resolver.
    m->hold_sample_state = GTAVI_HOLD_SAMPLE_READY;
#endif
  } else {
    m->hold_sample_state = GTAVI_HOLD_SAMPLE_TRANSITION;
  }
  if (m->hold_sample_state == GTAVI_HOLD_SAMPLE_READY) {
    m->hold_resumed = previous == GTAVI_HOLD_SAMPLE_TRANSITION;
    m->hold_wait_ticks = 0;
  } else if (m->hold_wait_ticks < GTAVI_HOLD_WAIT_LIMIT) {
    m->hold_wait_ticks++;
  }
}

// Asked once the handle `h` of a setting on `ped` has ended. A loaded character can be at the same
// CPed* under a new handle and still have the setting: then `h` becomes theirs, and the setting is
// undone through it. Only the address is compared, so another person loaded there gets that release
// too. 0 = somebody else is played, and the one it was set on is gone.
GTAVI_SHARED int gtavi_follow_loaded(const gtavi_worker_mem* m, uint64_t ped, uint64_t h[2]) {
  const gtavi_played_identity* const played = &m->played_identity;
  if (!ped || !played->coherent || played->observed.ped != ped) {
    return 0;
  }
  h[0] = played->observed.h[0];
  h[1] = played->observed.h[1];
  return 1;
}

GTAVI_SHARED int gtavi_hold_step(gtavi_worker_mem* m, const gtavi_hold_policy* p,
                                 gtavi_applied_ped* k, int applied, int requested, int due) {
  if (m->hold_sample_state != GTAVI_HOLD_SAMPLE_READY) {
    if (!requested && applied && m->entity_resolver && k->ped &&
        (m->hold_sample_state == GTAVI_HOLD_SAMPLE_TRANSITION ||
         (m->release_all && m->hold_wait_ticks == GTAVI_HOLD_WAIT_LIMIT)) &&
        (uintptr_t)gtavi_entity_ptr(m, k->h) == k->ped) {
      return GTAVI_HOLD_RELEASE;
    }
    return GTAVI_HOLD_WAIT;
  }
  const gtavi_applied_ped* played = &m->played_identity.observed;
  if (applied && k->ped && p->on_switch != GTAVI_HOLD_STAY &&
      (k->ped != played->ped || k->h[0] != played->h[0] || k->h[1] != played->h[1])) {
    const int can_check = GTAVI_NAT(m, DOES_ENTITY_EXIST) != 0;
    const int exists = can_check && gtavi_entity_exists(m, k->h);
    const uint64_t due_to = exists ? k->ped : 0;
    // Keep the release owed until the handle names the recorded character, or has ended for good:
    // the game does not know it and it names nobody. Either alone can be a reading that failed.
    if (!can_check || (m->entity_resolver && (uintptr_t)gtavi_entity_ptr(m, k->h) != due_to)) {
      m->hold_left_pending |= gtavi_hold_row_mask(p->holds);
      return GTAVI_HOLD_WAIT;
    }
    if (exists || gtavi_follow_loaded(m, k->ped, k->h)) {
      m->left_releases++;
      return GTAVI_HOLD_RELEASE_LEFT;
    }
    m->left_misses++;
    m->left_miss_row = p->row;
    return GTAVI_HOLD_FORGET_LEFT;
  }
  if (!requested) {
    return applied ? GTAVI_HOLD_RELEASE : GTAVI_HOLD_WAIT;
  }
  if (p->in_mission == GTAVI_HOLD_MISSION_KEEP && gtavi_player_in_mission_inventory(m)) {
    return GTAVI_HOLD_WAIT;
  }
  if (!applied) {
    return GTAVI_HOLD_APPLY;
  }
  return due || m->hold_resumed ? GTAVI_HOLD_REFRESH : GTAVI_HOLD_WAIT;
}
