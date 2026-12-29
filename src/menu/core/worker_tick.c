// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) RaringM
// The worker's tick, called once per frame on the game thread: it reads the pad, steps the menu,
// runs every unit in the order of units.def, and says for each thing the menu changes when its
// release counts as done.

#include "menu/core/worker_internal.h"

#include "menu/features/families.h"
#include "menu/features/menu_pages.h"
#include "menu/features/settings/settings_pages_appearance.h"
#include "menu/features/settings/settings_pages_keep.h"
#include "menu/features/weapons/weapons_pages_loadouts.h"
#include "menu/features/weapons/weapons_stow.h"
#include "menu/present/hud_hook.h"
#include "worker_catalog_link.h"

#ifndef GTAVI_WITH_DIAG_TEX  // the texture key probe: diagnostic blob only (host keeps it)
#define GTAVI_WITH_DIAG_TEX 1
#endif
// The installed-item scan is compiled into the paintscan diagnostic's blob only; every other blob
// is built with GTAVI_WITH_DIAG_PAINTSCAN=0 (the blob table). Host tests keep it (1).
#ifndef GTAVI_WITH_DIAG_PAINTSCAN
#define GTAVI_WITH_DIAG_PAINTSCAN 1
#endif

// What the tick calls in the menu definition binds weakly: a menu that defines it (the pages,
// compiled into the same blob) gets the call; a menu that does not (test menus) links without it
// and the call is skipped (address == 0).
#pragma weak gtavi_menu_release_rows
#pragma weak gtavi_keep_tick  // Keep Features On (settings_pages_keep.c) and its settings range
#pragma weak gtavi_keep_wants_ready
#pragma weak gtavi_clear_question  // Clear Area's wording (world_pages.c)
#pragma weak gtavi_loadouts_tick  // Saved Loadouts (weapons_pages_loadouts.c): applies every frame

// The game thread's id as the native mutex records its owner; the lock reads it from TLS. Sampled
// once a tick on the console, where the loader set the offsets. Host tests set game_tid themselves.
static void gtavi_sample_game_tid(gtavi_worker_mem* m) {
  if (!m->tls_tid_neg || !m->tls_ready_neg) {
    return;
  }
  const uintptr_t base = (uintptr_t)gtavi_thread_base();
  if (base && *(const volatile uint8_t*)(base - m->tls_ready_neg)) {
    m->game_tid = *(const volatile uint64_t*)(base - m->tls_tid_neg);
  }
}

// 1 when another thread holds the native mutex now. A lock would wait, so this tick's parts work is
// put off, but never more than GTAVI_VPARTS_DEFER_MAX ticks in a row, so a busy mutex cannot stop
// the walk for good. Read only: one load of the owner word.
GTAVI_SHARED int gtavi_vp_defer(gtavi_worker_mem* m) {
  int held = 0;
  if (m->native_mutex_addr && m->game_tid) {
    const uint64_t owner =
        *(const volatile uint64_t*)(uintptr_t)(m->native_mutex_addr + GTAVI_NATIVE_MUTEX_OWNER_OFF);
    held = owner != ~0ull && owner != m->game_tid;
  }
  if (held && m->vp_defer_run < GTAVI_VPARTS_DEFER_MAX) {
    m->vp_defer_run++;
    m->vp_rb_deferred++;
    return 1;
  }
  m->vp_defer_run = 0;
  return 0;
}

// What Turn Off All and retirement release that no menu row shows.
GTAVI_SHARED void gtavi_release_unlisted(gtavi_worker_mem* m, uint32_t classes) {
#define GTAVI_RELEASE(unit, id, kind, label, check, fn) \
  if (classes & GTAVI_RELEASE_##kind) {                 \
    fn(m);                                              \
  }
#include "units.def"
  if (m->release_all || !(classes & GTAVI_RELEASE_STOP)) {
    return;  // retirement drops these requests in its own section
  }
#define GTAVI_DROP_PENDING(unit, fn) fn(m);
#include "units.def"
}

// This character's own look was not seen back after the menu changed it.
static int studio_unconfirmed(const gtavi_cs_original* original) {
  return original->unresolved || original->lost;
}

static gtavi_release_outcome release_studio_original(const gtavi_worker_mem* m, uint32_t key,
                                                     int capture) {
  const gtavi_cs_original* original = &m->cs_original[key - 1u];
  const int active = original->held || (m->cs_ap_key == key && m->cs_ap_state != GTAVI_CS_AP_IDLE);
  if (active || !studio_unconfirmed(original)) {
    return gtavi_release_state(active, capture);
  }
  if (!capture && m->cs_ap_key == key && m->cs_ap_kind == GTAVI_CS_AP_K_RESTORE &&
      m->cs_ap_result_tick >= m->release_start_tick && m->cs_ap_result == GTAVI_CS_AR_APPLY) {
    return GTAVI_RELEASE_REFUSED;
  }
  return GTAVI_RELEASE_UNCONFIRMED;
}

static gtavi_release_outcome gtavi_release_watch_lucia(const gtavi_worker_mem* m, int capture) {
  return release_studio_original(m, GTAVI_CHAR_LUCIA, capture);
}

static gtavi_release_outcome gtavi_release_watch_jason(const gtavi_worker_mem* m, int capture) {
  return release_studio_original(m, GTAVI_CHAR_JASON, capture);
}

static gtavi_release_outcome gtavi_release_watch_paint_preview(const gtavi_worker_mem* m,
                                                               int capture) {
  if (capture || m->paint_pv_state != GTAVI_PPV_IDLE) {
    return gtavi_release_state(m->paint_pv_dirty != 0, capture);
  }
  return m->paint_pv_result == GTAVI_PPV_R_PUT_BACK || m->paint_pv_result == GTAVI_PPV_R_NONE
             ? GTAVI_RELEASE_VERIFIED
             : GTAVI_RELEASE_UNCONFIRMED;
}

static gtavi_release_outcome gtavi_release_watch_fade(const gtavi_worker_mem* m, int capture) {
  if (capture || m->fd_held || m->fd_state != GTAVI_FD_IDLE) {
    return gtavi_release_state(m->fd_held || m->fd_state != GTAVI_FD_IDLE, capture);
  }
  return m->fd_result == GTAVI_FD_R_BACK || m->fd_result == GTAVI_FD_R_REHOMED
             ? GTAVI_RELEASE_VERIFIED
             : GTAVI_RELEASE_UNCONFIRMED;
}

static gtavi_release_outcome gtavi_release_watch_lock(const gtavi_worker_mem* m, int capture) {
  if (capture || m->lock_owned || m->lock_release) {
    return gtavi_release_state(m->lock_owned || m->lock_release, capture);
  }
  return m->lock_restore == GTAVI_VEH_RESTORE_OK ? GTAVI_RELEASE_VERIFIED
                                                 : GTAVI_RELEASE_UNCONFIRMED;
}

static gtavi_release_outcome gtavi_release_watch_vehicle_body(const gtavi_worker_mem* m,
                                                              int capture) {
  return gtavi_release_state(m->door_req || m->lock_req || m->whl_req, capture);
}

static gtavi_release_outcome gtavi_release_watch_part_names(const gtavi_worker_mem* m,
                                                            int capture) {
  return gtavi_release_state(m->pn_state != GTAVI_PN_S_IDLE && m->pn_state != GTAVI_PN_S_GAVE_UP,
                             capture);
}

static gtavi_release_outcome gtavi_release_watch_vehicle_controls(const gtavi_worker_mem* m,
                                                                  int capture) {
  return gtavi_release_state(m->vctl_req != 0, capture);
}

static gtavi_release_outcome release_control(const gtavi_vctl_ctl* control, int capture) {
  if (!capture && !control->owned && control->restore == GTAVI_VEH_RESTORE_MISMATCH) {
    return GTAVI_RELEASE_UNCONFIRMED;
  }
  return gtavi_release_state(control->owned || control->restoring, capture);
}

static gtavi_release_outcome gtavi_release_watch_roof(const gtavi_worker_mem* m, int capture) {
  return release_control(&m->vctl[GTAVI_VCTL_ROOF], capture);
}

static gtavi_release_outcome gtavi_release_watch_gear(const gtavi_worker_mem* m, int capture) {
  return release_control(&m->vctl[GTAVI_VCTL_GEAR], capture);
}

static gtavi_release_outcome gtavi_release_watch_anchor(const gtavi_worker_mem* m, int capture) {
  return release_control(&m->vctl[GTAVI_VCTL_ANCHOR], capture);
}

static gtavi_release_outcome gtavi_release_watch_handling(const gtavi_worker_mem* m, int capture) {
  return gtavi_release_state(m->hdl_req[GTAVI_HDL_POWER] || m->hdl_req[GTAVI_HDL_GEARS], capture);
}

static gtavi_release_outcome gtavi_release_watch_power(const gtavi_worker_mem* m, int capture) {
  return gtavi_hdl_walk(m, GTAVI_HDL_POWER, capture);
}

static gtavi_release_outcome gtavi_release_watch_gear_limit(const gtavi_worker_mem* m,
                                                            int capture) {
  return gtavi_hdl_walk(m, GTAVI_HDL_GEARS, capture);
}

static gtavi_release_outcome gtavi_release_watch_respray(const gtavi_worker_mem* m, int capture) {
  const int build = m->paint_kind == GTAVI_PAINT_KIND_BUILD_ROLLBACK;
  if (!capture && !build && m->paint_bundle_unconfirmed &&
      m->paint_bundle_unconfirmed_tick >= m->release_start_tick) {
    return GTAVI_RELEASE_UNCONFIRMED;
  }
  return gtavi_release_state(m->paint_bundle_held && !build, capture);
}

static gtavi_release_outcome gtavi_release_watch_build_paint(const gtavi_worker_mem* m, int capture) {
  const int rollback = m->paint_kind == GTAVI_PAINT_KIND_BUILD_ROLLBACK;
  // Only a captured build step is polled. A retry reports as Restore once it settles,
  // so its final kind no longer identifies the rollback we are waiting for.
  if (!capture && m->paint_bundle_unconfirmed &&
      m->paint_bundle_unconfirmed_tick >= m->release_start_tick) {
    return GTAVI_RELEASE_UNCONFIRMED;
  }
  return gtavi_release_state((rollback && m->paint_bundle_held) ||
                       (m->vpb_posted && m->paint_saved_step.active &&
                        m->paint_state == GTAVI_PAINT_VERIFY), capture);
}

static int restore_all_settling(const gtavi_worker_mem* m, int capture) {
  return !capture && !m->release_all && m->all_off_classes == GTAVI_RELEASE_REMOVE;
}

static gtavi_release_outcome gtavi_release_watch_pickup(const gtavi_worker_mem* m, int capture) {
  if (!capture && m->pk_state == GTAVI_PK_S_UNCONFIRMED) {
    return GTAVI_RELEASE_UNCONFIRMED;
  }
  if (restore_all_settling(m, capture) && m->pk_state == GTAVI_PK_S_NONE &&
      m->pk_result != GTAVI_PK_R_REMOVED) {
    return GTAVI_RELEASE_NOTHING;
  }
  return gtavi_release_state(m->pk_state != GTAVI_PK_S_NONE, capture);
}

static gtavi_release_outcome gtavi_release_watch_objects(const gtavi_worker_mem* m, int capture) {
  const int batch_finished = !capture && !m->obj_batch &&
                             m->obj_all_off_tick >= m->release_start_tick;
  if (batch_finished && m->obj_batch_failed) {
    return GTAVI_RELEASE_UNCONFIRMED;
  }
  if (batch_finished && restore_all_settling(m, capture) && m->obj_batch_gone &&
      !m->obj_batch_done && !m->obj_count) {
    return GTAVI_RELEASE_NOTHING;
  }
  return gtavi_release_state(m->obj_count || m->obj_batch || m->obj_state == GTAVI_OBJ_S_TASK, capture);
}

// A departure still owed when a Turn Off All or retirement begins, or made during it, belongs to it
// until the next one begins, however it settles.
GTAVI_SHARED void gtavi_release_claim_departs(gtavi_worker_mem* m, int begin) {
  for (unsigned i = 0; i < GTAVI_ACTOR_DEPARTS; ++i) {
    if (gtavi_ac_depart_owed(m, i, 1)) {
      m->ac_departs[i].in_release = 1;
    } else if (begin) {
      m->ac_departs[i].in_release = 0;
    }
  }
}

static int release_depart_unconfirmed(const gtavi_worker_mem* m, unsigned i) {
  const uint32_t outcome = m->ac_departs[i].outcome;
  return m->ac_departs[i].in_release &&
         (outcome == GTAVI_DEPART_UNRESOLVED ||
          (outcome == GTAVI_DEPART_UNCLAIMED && m->ac_departs[i].spawned) ||
          (outcome == GTAVI_DEPART_RELEASED && !m->ac_departs[i].sent));
}

// Record i is about to be reused or can no longer improve: a person of this release who is not
// confirmed stays so without it.
GTAVI_SHARED void gtavi_release_keep_depart(gtavi_worker_mem* m, unsigned i) {
  if (release_depart_unconfirmed(m, i)) {
    m->release_people_missed |= (uint8_t)(1u << !!m->ac_departs[i].spawned);
  }
}

// The result is out. From here only a release that was sent can still be confirmed: whoever was
// never sent away stays not confirmed, even if they are dismissed or disappear later.
GTAVI_SHARED void gtavi_release_finish(gtavi_worker_mem* m) {
  for (unsigned i = 0; i < GTAVI_ACTORS_MAX; ++i) {
    if (m->actors[i].state != GTAVI_ACTOR_FREE &&
        (!m->actors[i].spawned || (m->all_off_classes & GTAVI_RELEASE_REMOVE))) {
      m->release_people_missed |= (uint8_t)(1u << !!m->actors[i].spawned);
    }
  }
  for (unsigned i = 0; i < GTAVI_ACTOR_DEPARTS; ++i) {
    if (!m->ac_departs[i].sent) {
      gtavi_release_keep_depart(m, i);
    }
  }
  if (m->psp_state == GTAVI_PSP_TASK_STOP) {
    m->release_people_missed |= 1u << 1;
  }
  if (m->clr.left) {
    m->clr.miss_walk = m->release_walk;
  }
}

// What the menu took or made, could not let go and has not seen go since. Nothing waits for it.
GTAVI_SHARED uint8_t gtavi_release_left_now(const gtavi_worker_mem* m) {
  uint8_t left = m->release_left_lost | (m->clr.left ? GTAVI_LEFT_CLEAR : 0u);
  if (m->ac_ride_flag_held && !gtavi_ac_ride_flag_waits(m)) {
    left |= GTAVI_LEFT_RIDE;
  }
  if (studio_unconfirmed(&m->cs_original[0]) || studio_unconfirmed(&m->cs_original[1])) {
    left |= GTAVI_LEFT_STUDIO;
  }
  for (unsigned i = 0; i < GTAVI_ACTOR_DEPARTS; ++i) {
    if (gtavi_ac_depart_owed(m, i, 1) && !gtavi_ac_depart_owed(m, i, 0)) {
      left |= m->ac_departs[i].spawned ? GTAVI_LEFT_SPAWNED : GTAVI_LEFT_RECRUITED;
    }
  }
  return left;
}

static gtavi_release_outcome release_actors(const gtavi_worker_mem* m, int capture, int spawned) {
  for (unsigned i = 0; i < GTAVI_ACTORS_MAX; ++i) {
    if (m->actors[i].state != GTAVI_ACTOR_FREE && !!m->actors[i].spawned == spawned) {
      return GTAVI_RELEASE_WAITING;
    }
  }
  if (spawned && m->psp_state == GTAVI_PSP_TASK_STOP) {
    return GTAVI_RELEASE_WAITING;  // somebody made and not kept, still to be removed
  }
  int unconfirmed = ((m->release_people_missed | m->release_left_lost) >> spawned) & 1;
  for (unsigned i = 0; i < GTAVI_ACTOR_DEPARTS; ++i) {
    if (!m->ac_departs[i].in_release || !!m->ac_departs[i].spawned != spawned) {
      continue;
    }
    if (m->ac_departs[i].outcome == GTAVI_DEPART_PENDING) {
      return GTAVI_RELEASE_WAITING;
    }
    unconfirmed |= release_depart_unconfirmed(m, i);
  }
  return unconfirmed && !capture ? GTAVI_RELEASE_UNCONFIRMED : gtavi_release_state(unconfirmed, capture);
}

static gtavi_release_outcome gtavi_release_watch_people(const gtavi_worker_mem* m, int capture) {
  const gtavi_release_outcome outcome = release_actors(m, capture, 1);
  if (outcome != GTAVI_RELEASE_VERIFIED || !restore_all_settling(m, capture)) {
    return outcome;
  }
  // When the removal of the last spawned character started this cleanup, Restore All still has to
  // report how it ended.
  int any_other = 0;
  for (unsigned i = 0; i < GTAVI_ACTORS_MAX; ++i) {
    any_other |= m->actors[i].state != GTAVI_ACTOR_FREE;
  }
  if (!any_other) {
    if (m->ac_p120_held || m->ac_sep_held) {
      return GTAVI_RELEASE_WAITING;
    }
    for (unsigned i = 0; i < GTAVI_ACTOR_FOLLOW_STOPS; ++i) {
      if (m->ac_follow_stops[i].active) {
        return GTAVI_RELEASE_WAITING;
      }
    }
  }
  if ((m->ac_p_follow_unconfirmed_tick && m->ac_p_follow_unconfirmed_tick >= m->release_start_tick) ||
      (m->ac_p_comp_unconfirmed_tick && m->ac_p_comp_unconfirmed_tick >= m->release_start_tick) ||
      (m->ac_p_flee_unconfirmed_tick && m->ac_p_flee_unconfirmed_tick >= m->release_start_tick) ||
      (m->ac_p_ally_unconfirmed_tick && m->ac_p_ally_unconfirmed_tick >= m->release_start_tick)) {
    return GTAVI_RELEASE_UNCONFIRMED;
  }
  for (unsigned i = 0; i < GTAVI_ACTOR_DEPARTS; ++i) {
    // Nobody is unconfirmed here: a delete that was sent has been seen done, in time or late.
    if (m->ac_departs[i].spawned && m->ac_departs[i].in_release && m->ac_departs[i].sent) {
      return GTAVI_RELEASE_VERIFIED;
    }
  }
  return GTAVI_RELEASE_NOTHING;
}

static gtavi_release_outcome gtavi_release_watch_recruited(const gtavi_worker_mem* m, int capture) {
  return release_actors(m, capture, 0);
}

static gtavi_release_outcome gtavi_release_watch_spawned_protection(const gtavi_worker_mem* m,
                                                                    int capture) {
  for (unsigned i = 0; i < GTAVI_ACTORS_MAX; ++i) {
    if (m->actors[i].state != GTAVI_ACTOR_FREE && m->actors[i].spawned &&
        m->actors[i].protected_on) {
      return GTAVI_RELEASE_WAITING;
    }
  }
  // With the spawned person retained there is only the setter to witness the release.
  return !capture && !m->release_all ? GTAVI_RELEASE_UNCONFIRMED : gtavi_release_state(0, capture);
}

static gtavi_release_outcome gtavi_release_watch_bodyguard(const gtavi_worker_mem* m, int capture) {
  if (m->bg_guard_applied) {
    return GTAVI_RELEASE_WAITING;
  }
  for (unsigned i = 0; i < GTAVI_ACTORS_MAX; ++i) {
    if (m->actors[i].state != GTAVI_ACTOR_FREE && m->actors[i].bodyguard) {
      return GTAVI_RELEASE_WAITING;
    }
  }
  return capture ? GTAVI_RELEASE_NOTHING : GTAVI_RELEASE_UNCONFIRMED;
}

static gtavi_release_outcome gtavi_release_watch_fight(const gtavi_worker_mem* m, int capture) {
  for (unsigned i = 0; i < GTAVI_ACTORS_MAX; ++i) {
    if (m->actors[i].fight_style && !(m->release_fight_missed & (1u << i))) {
      return GTAVI_RELEASE_WAITING;
    }
  }
  return m->release_fight_missed ? GTAVI_RELEASE_UNCONFIRMED : gtavi_release_state(0, capture);
}

static gtavi_release_outcome gtavi_release_watch_front(const gtavi_worker_mem* m, int capture) {
  for (unsigned i = 0; i < GTAVI_ACTORS_MAX; ++i) {
    if (m->actors[i].front_on && !(m->release_front_missed & (1u << i))) {
      return GTAVI_RELEASE_WAITING;
    }
  }
  return m->release_front_missed ? GTAVI_RELEASE_UNCONFIRMED : gtavi_release_state(0, capture);
}

static int gtavi_release_actor_awaiting(const gtavi_worker_mem* m, uint32_t i) {
  return m->actors[i].p_rel_defer || !m->actors[i].p_stopped || m->release_all;
}

static gtavi_release_outcome gtavi_release_watch_people_follow(const gtavi_worker_mem* m,
                                                               int capture) {
  for (unsigned i = 0; i < GTAVI_ACTORS_MAX; ++i) {
    if (m->actors[i].state != GTAVI_ACTOR_FREE && gtavi_release_actor_awaiting(m, i) &&
        m->actors[i].p_follow_active) {
      return GTAVI_RELEASE_WAITING;
    }
  }
  for (unsigned i = 0; i < GTAVI_ACTOR_FOLLOW_STOPS; ++i) {
    if (m->ac_follow_stops[i].active) {
      return GTAVI_RELEASE_WAITING;
    }
  }
  if (!capture && m->ac_p_follow_unconfirmed_tick &&
      m->ac_p_follow_unconfirmed_tick >= m->release_start_tick) {
    return GTAVI_RELEASE_UNCONFIRMED;
  }
  for (unsigned i = 0; i < GTAVI_ACTORS_MAX; ++i) {
    if (m->actors[i].state != GTAVI_ACTOR_FREE && m->actors[i].p_follow_active) {
      return GTAVI_RELEASE_WAITING;
    }
  }
  const int p_armed = m->ac_p_follow_on || m->ac_p_companion_on || m->ac_p_flee_on ||
                      m->ac_p_ally_on || m->ac_p_spawn_nogroup_on;
  if (p_armed) {
    for (unsigned i = 0; i < GTAVI_ACTORS_MAX; ++i) {
      if (m->actors[i].state != GTAVI_ACTOR_FREE && m->actors[i].spawned &&
          (m->actors[i].group[0] || m->actors[i].group[1])) {
        return GTAVI_RELEASE_WAITING;
      }
    }
  }
  return gtavi_release_state(0, capture);
}

static gtavi_release_outcome gtavi_release_watch_people_companion(const gtavi_worker_mem* m,
                                                                  int capture) {
  for (unsigned i = 0; i < GTAVI_ACTORS_MAX; ++i) {
    if (m->actors[i].state != GTAVI_ACTOR_FREE && gtavi_release_actor_awaiting(m, i) &&
        m->actors[i].p_comp_held) {
      return GTAVI_RELEASE_WAITING;
    }
  }
  if (!capture && m->ac_p_comp_unconfirmed_tick &&
      m->ac_p_comp_unconfirmed_tick >= m->release_start_tick) {
    return GTAVI_RELEASE_UNCONFIRMED;
  }
  if (m->ac_p120_held || m->ac_sep_held) {
    return GTAVI_RELEASE_WAITING;
  }
  for (unsigned i = 0; i < GTAVI_ACTORS_MAX; ++i) {
    if (m->actors[i].state != GTAVI_ACTOR_FREE && m->actors[i].p_comp_held) {
      return GTAVI_RELEASE_WAITING;
    }
  }
  return gtavi_release_state(0, capture);
}

static gtavi_release_outcome gtavi_release_watch_people_flee(const gtavi_worker_mem* m,
                                                             int capture) {
  for (unsigned i = 0; i < GTAVI_ACTORS_MAX; ++i) {
    if (m->actors[i].state != GTAVI_ACTOR_FREE && gtavi_release_actor_awaiting(m, i) &&
        m->actors[i].p_flee_held) {
      return GTAVI_RELEASE_WAITING;
    }
  }
  if (!capture && m->ac_p_flee_unconfirmed_tick &&
      m->ac_p_flee_unconfirmed_tick >= m->release_start_tick) {
    return GTAVI_RELEASE_UNCONFIRMED;
  }
  for (unsigned i = 0; i < GTAVI_ACTORS_MAX; ++i) {
    if (m->actors[i].state != GTAVI_ACTOR_FREE && m->actors[i].p_flee_held) {
      return GTAVI_RELEASE_WAITING;
    }
  }
  return gtavi_release_state(0, capture);
}

static gtavi_release_outcome gtavi_release_watch_people_ally(const gtavi_worker_mem* m,
                                                             int capture) {
  for (unsigned i = 0; i < GTAVI_ACTORS_MAX; ++i) {
    if (m->actors[i].state != GTAVI_ACTOR_FREE && gtavi_release_actor_awaiting(m, i) &&
        m->actors[i].p_ally_held) {
      return GTAVI_RELEASE_WAITING;
    }
  }
  if (!capture && m->ac_p_ally_unconfirmed_tick &&
      m->ac_p_ally_unconfirmed_tick >= m->release_start_tick) {
    return GTAVI_RELEASE_UNCONFIRMED;
  }
  for (unsigned i = 0; i < GTAVI_ACTORS_MAX; ++i) {
    if (m->actors[i].state != GTAVI_ACTOR_FREE && m->actors[i].p_ally_held) {
      return GTAVI_RELEASE_WAITING;
    }
  }
  return gtavi_release_state(0, capture);
}

static gtavi_release_outcome gtavi_release_watch_god(const gtavi_worker_mem* m, int capture) {
  if (m->god_release_rehomed) {
    return capture ? GTAVI_RELEASE_WAITING : GTAVI_RELEASE_UNCONFIRMED;
  }
  return gtavi_release_state(m->god_applied, capture);
}

static gtavi_release_outcome gtavi_release_watch_drunk(const gtavi_worker_mem* m, int capture) {
  if (!capture && m->drunk_release_issue_tick &&
      m->drunk_release_issue_tick >= m->release_start_tick) {
    return GTAVI_RELEASE_UNCONFIRMED;
  }
  return gtavi_release_state(gtavi_drunk_held(m), capture);
}

static gtavi_release_outcome release_edit(int pending, int settled, int capture) {
  if (pending || capture) {
    return gtavi_release_state(pending, capture);
  }
  return settled ? GTAVI_RELEASE_VERIFIED : GTAVI_RELEASE_UNCONFIRMED;
}

static gtavi_release_outcome gtavi_release_watch_give(const gtavi_worker_mem* m, int capture) {
  return release_edit(gtavi_wgive_busy(m), m->wgive_result == GTAVI_WGIVE_R_STOPPED ||
                      m->wgive_result == GTAVI_WGIVE_R_DONE || m->wgive_result == GTAVI_WGIVE_R_STORED,
                      capture);
}

static gtavi_release_outcome gtavi_release_watch_retrieve(const gtavi_worker_mem* m, int capture) {
  return release_edit(m->wgi_req || m->wgi_state != GTAVI_WGI_IDLE,
                      m->wgi_result == GTAVI_WGI_R_STOPPED || m->wgi_result == GTAVI_WGI_R_VERIFIED,
                      capture);
}

static gtavi_release_outcome gtavi_release_watch_cash(const gtavi_worker_mem* m, int capture) {
  return release_edit(m->cash_req_kind || m->cash_state == GTAVI_CASH_VERIFY,
                      m->cash_result == GTAVI_CASH_R_STOPPED || m->cash_result == GTAVI_CASH_R_DONE,
                      capture);
}

// A raise holds nothing, so once its request or its check has ended nothing is left to release. Its
// own row and notification say when the level was not confirmed.
static gtavi_release_outcome gtavi_release_watch_stats(const gtavi_worker_mem* m, int capture) {
  return gtavi_release_state(m->stats_req_kind || m->stats_state == GTAVI_STATS_VERIFY, capture);
}

#define RELEASE_JOB_CHECK(id, state)                                                            \
  static gtavi_release_outcome gtavi_release_job_##id(const gtavi_worker_mem* m, int capture) { \
    return gtavi_release_state(state(m) != GTAVI_JOB_IDLE, capture);                                  \
  }
#define GTAVI_RELEASE_JOB(unit, id, kind, label, state, stop, host_case) \
  RELEASE_JOB_CHECK(id, state)
#define GTAVI_RELEASE_PAGE_JOB(unit, id, kind, label, state, stop, host_case) \
  RELEASE_JOB_CHECK(id, state)
#include "units.def"
#undef RELEASE_JOB_CHECK

GTAVI_SHARED const gtavi_release_entry gtavi_release_entries[GTAVI_RELEASE_COUNT] = {
#define GTAVI_RELEASE(unit, id, kind, label, check, fn) \
  [GTAVI_RELEASE_ID_##id] = {label, check, GTAVI_RELEASE_##kind, 0, 0},
#define GTAVI_RELEASE_PENDING(unit, id, kind, label, check) \
  GTAVI_RELEASE(unit, id, kind, label, check, 0)
#define GTAVI_RELEASE_PAGE_JOB(unit, id, kind, label, state, stop, host_case) \
  GTAVI_RELEASE(unit, id, kind, label, gtavi_release_job_##id, 0)
#include "units.def"
#define GTAVI_HELD_BIT(word, bit, id, name, tool) \
  [GTAVI_RELEASE_ID_HOLD_##id] = {name, 0, GTAVI_RELEASE_STOP, word, 1ull << bit},
#include "worker_held.def"
#undef GTAVI_HELD_BIT
};

GTAVI_SHARED void gtavi_worker_release_snapshot(gtavi_worker_mem* m, uint32_t classes) {
  gtavi_worker_held_words(m, (m->held_mask & GTAVI_HELD_SCALEFORM) != 0);
  m->release_stand = 0;
  m->release_wheel = 0;
  m->release_orders_timeout = 0;
  m->release_ride = m->ac_ride_flag_held;
  m->release_fight_missed = m->release_front_missed = m->release_people_missed = 0;
  if ((classes & GTAVI_RELEASE_STOP) && !(classes & GTAVI_RELEASE_REMOVE)) {
    for (uint32_t i = 0; i < GTAVI_ACTORS_MAX; ++i) {
      m->release_stand |= gtavi_ac_retained_hold(m, i);
      m->release_wheel |= m->actors[i].spawned &&
                          (m->actors[i].at_wheel || m->actors[i].wheel_uncertain);
    }
  }
}

GTAVI_SHARED gtavi_release_outcome gtavi_worker_release_check(const gtavi_worker_mem* m,
                                                            unsigned i, int capture) {
  if (i == GTAVI_RELEASE_ID_PED_CREATE && m->psp_state == GTAVI_PSP_IDLE) {
    // The creator can be idle while somebody it made is still ours or was never seen removed.
    // No departure yet: a dismissal still queued, and a character Play As has no use for any more.
    if (gtavi_ac_removal_queued(m) || gtavi_pa_copy_here(m)) return GTAVI_RELEASE_WAITING;
    int unconfirmed = (m->release_people_missed >> 1) & 1;
    for (unsigned d = 0; d < GTAVI_ACTOR_DEPARTS; ++d) {
      if (!m->ac_departs[d].spawned) continue;
      if (m->ac_departs[d].outcome == GTAVI_DEPART_PENDING) return GTAVI_RELEASE_WAITING;
      unconfirmed |= gtavi_ac_depart_owed(m, d, 1) || release_depart_unconfirmed(m, d);
    }
    if (unconfirmed) return capture ? GTAVI_RELEASE_WAITING : GTAVI_RELEASE_UNCONFIRMED;
  }
  if (i == GTAVI_RELEASE_ID_ACTOR_ORDERS &&
      (m->release_stand || m->release_wheel || m->release_ride)) {
    return capture || gtavi_actor_orders_job_state(m) != GTAVI_JOB_IDLE ||
                   (m->release_ride && gtavi_ac_ride_flag_waits(m))
               ? GTAVI_RELEASE_WAITING
               : GTAVI_RELEASE_UNCONFIRMED;
  }
  if (i == GTAVI_RELEASE_ID_HOLD_GHOST || i == GTAVI_RELEASE_ID_HOLD_GHOST_VEH) {
    const int k = i == GTAVI_RELEASE_ID_HOLD_GHOST ? GTAVI_GHOST_PLAYER : GTAVI_GHOST_VEHICLE;
    const gtavi_ghost_ctl* g = &m->ghost[k];
    if (!capture && g->owned && g->state == GTAVI_GHOST_S_UNVERIFIED) {
      return GTAVI_RELEASE_UNCONFIRMED;
    }
    return gtavi_release_state(g->owned, capture);
  }
  if (i == GTAVI_RELEASE_ID_HOLD_XR || i == GTAVI_RELEASE_ID_HOLD_FIRE) {
    const int k = i == GTAVI_RELEASE_ID_HOLD_XR ? GTAVI_SHOT_EXPLOSIVE : GTAVI_SHOT_FIRE;
    const gtavi_shot_ctl* c = &m->shot[k];
    const int former = m->shot_history[k].count != 0;
    if (!capture && (former || (c->owned && (c->restore == GTAVI_XR_RESTORE_MISMATCH ||
                                             c->restore == GTAVI_XR_RESTORE_UNRESOLVED)))) {
      return GTAVI_RELEASE_UNCONFIRMED;
    }
    return gtavi_release_state(c->owned || former, capture);
  }
  if (i == GTAVI_RELEASE_ID_HOLD_EFFECT) {
    if (!capture && m->fx_hash && m->fx_result == GTAVI_FX_R_CLEAR_UNCONFIRMED) {
      return GTAVI_RELEASE_UNCONFIRMED;
    }
    return gtavi_release_state(m->fx_hash != 0, capture);
  }
  if (i == GTAVI_RELEASE_ID_HOLD_WEATHER) {
    const int held = (m->held_mask & GTAVI_HELD_WEATHER) != 0;
    if (!capture && (m->weather_release_result == GTAVI_WEATHER_R_TRANSITION ||
                     (!held && m->weather_release_result == GTAVI_WEATHER_R_NONE))) {
      return GTAVI_RELEASE_UNCONFIRMED;
    }
    return gtavi_release_state(held, capture);
  }
  if (i == GTAVI_RELEASE_ID_HOLD_FIRST_PERSON) {
    // An on reading can come from the camera director even after the override was cleared.
    if (!capture && !m->fp_applied && m->fp_get_release != GTAVI_FP_GET_OFF) {
      return GTAVI_RELEASE_UNCONFIRMED;
    }
    return gtavi_release_state(m->fp_applied, capture);
  }
  if (i == GTAVI_RELEASE_ID_HOLD_ACTORS) {
    if (m->held_mask & GTAVI_HELD_ACTORS) {
      return GTAVI_RELEASE_WAITING;
    }
    if (!capture && (release_actors(m, 0, 0) == GTAVI_RELEASE_UNCONFIRMED ||
                     release_actors(m, 0, 1) == GTAVI_RELEASE_UNCONFIRMED)) {
      return GTAVI_RELEASE_UNCONFIRMED;
    }
    return gtavi_release_state(0, capture);
  }
  if (i == GTAVI_RELEASE_ID_HOLD_WAVES || i == GTAVI_RELEASE_ID_HOLD_WATER ||
      i == GTAVI_RELEASE_ID_HOLD_PUDDLES || i == GTAVI_RELEASE_ID_HOLD_WET) {
    return gtavi_atmo_release_state(m,
                                    i == GTAVI_RELEASE_ID_HOLD_WAVES   ? GTAVI_ATMO_WAVES
                                    : i == GTAVI_RELEASE_ID_HOLD_WATER ? GTAVI_ATMO_WATER
                                    : i == GTAVI_RELEASE_ID_HOLD_WET   ? GTAVI_ATMO_WET
                                                                       : GTAVI_ATMO_PUDDLES,
                                    capture);
  }
  if (i == GTAVI_RELEASE_ID_WEAPON_PICKUP) {
    // Cancelling placement is separate from removing a pickup that already exists.
    return gtavi_release_state(m->pk_req == GTAVI_PK_REQ_DROP, capture);
  }
  if (i == GTAVI_RELEASE_ID_TELEPORT) {
    return gtavi_release_state(m->tp_request > 0 || m->tp_state != GTAVI_TP_IDLE, capture);
  }
  if (i == GTAVI_RELEASE_ID_DRUNK_CHANGE) {
    return gtavi_release_state(m->drunk_req != 0, capture);
  }
  return gtavi_release_entries[i].check(m, capture);
}

static void gtavi_core_drop_wheel(gtavi_worker_mem* m) {
  if (m->core.state.wheel) {
    gtavi_menu_core_wheel_open(&m->core, 0);  // nothing is used from the wheel after retirement
  }
}

static void gtavi_core_drop_overlays(gtavi_worker_mem* m) {
  gtavi_menu_core_clear_overlay(&m->core);  // a gameplay hint never outlives retirement
  gtavi_menu_core_clear_info(&m->core);     // nor the info readout
  gtavi_menu_core_clear_speedo(&m->core);   // nor the speedometer
}

GTAVI_SHARED void gtavi_worker_held_words(gtavi_worker_mem* m, int sf_held) {
  // First: whoever reads the held words as empty must find here what was given up to empty them.
  m->release_left = gtavi_release_left_now(m);
  __atomic_thread_fence(__ATOMIC_RELEASE);
  // The held words: the units' terms in units.def, then a statement for each one-field bit of
  // worker_held.def (smaller code than one more term of the expression).
#define GTAVI_HELD_BIT(word, bit, id, name, tool)
#define GTAVI_HELD_BIT_BY(word, bit, id, name, tool, unit, field) GTAVI_HELD_BY##word(id, field)
#define GTAVI_HELD_BY1(id, field) m->held_mask |= m->field ? GTAVI_HELD_##id : 0u;
#define GTAVI_HELD_BY2(id, field)
#define GTAVI_HELD(word, unit, expr) GTAVI_HELD_WORD##word(expr)
#define GTAVI_HELD_WORD1(expr) | (expr)
#define GTAVI_HELD_WORD2(expr)
  m->held_mask = 0u
#include "units.def"
      ;
#undef GTAVI_HELD_WORD1
#define GTAVI_HELD_THEN(word, unit, expr) GTAVI_HELD_WORD##word(expr)
#define GTAVI_HELD_WORD1(expr) m->held_mask |= (expr);
#include "units.def"
#include "worker_held.def"
#undef GTAVI_HELD_WORD1
#undef GTAVI_HELD_WORD2
#undef GTAVI_HELD_BY1
#undef GTAVI_HELD_BY2
#define GTAVI_HELD_BIT_BY(word, bit, id, name, tool, unit, field) GTAVI_HELD_BY##word(id, field)
#define GTAVI_HELD_BY1(id, field)
#define GTAVI_HELD_BY2(id, field) m->held_mask_ext |= m->field ? GTAVI_HELD2_##id : 0u;
#define GTAVI_HELD(word, unit, expr) GTAVI_HELD_WORD##word(expr)
#define GTAVI_HELD_WORD2(expr) | (expr)
#define GTAVI_HELD_WORD1(expr)
  m->held_mask_ext = 0u
#include "units.def"
      ;
#undef GTAVI_HELD_WORD2
#define GTAVI_HELD_THEN(word, unit, expr) GTAVI_HELD_WORD##word(expr)
#define GTAVI_HELD_WORD2(expr) m->held_mask_ext |= (expr);
#include "units.def"
#include "worker_held.def"
#undef GTAVI_HELD_WORD2
#undef GTAVI_HELD_WORD1
#undef GTAVI_HELD_BY1
#undef GTAVI_HELD_BY2
#undef GTAVI_HELD_BIT
}

// Unloading, every tick while release_all is set, so that a row switched on afterwards goes off
// again in the same tick. Rows, and what no row shows, go through the walk Turn Off All uses. The
// rest here are pending one-shot requests and overlays, which nothing else drops.
static void gtavi_worker_release_requests(gtavi_worker_mem* m) {
  if (!m->release_all) {
    return;
  }
  gtavi_release_capture_retirement(m);
  if (gtavi_menu_release_rows) {
    gtavi_menu_release_rows(m, 1);
  }
  gtavi_release_unlisted(m, GTAVI_RELEASE_ALL);
#define GTAVI_DROP(unit, fn) fn(m);
#include "units.def"
}

static void gtavi_worker_tick_body(gtavi_worker_mem* m, int suspended);

// One step of the UI clock (worker_core.h): the real time since the previous tick, clamped, from
// the TSC at the loader's fixed rate, or 33 ms per tick without a rate. A lower count (the thread
// moved to another core) adds nothing. The clock starts at 1 s, so nobody sees 0, which means "not
// started".
static void gtavi_worker_ui_clock(gtavi_worker_mem* m) {
  const uint64_t rate = m->ui_tsc_per_ms;
  if (!rate) {
    m->ui_ms = m->ui_ms ? m->ui_ms + 33u : 1000u;
    return;
  }
  const uint64_t t = gtavi_tsc();
  if (!m->ui_prev_tsc) {
    m->ui_cycles = 1000u * rate;
  } else if (t > m->ui_prev_tsc) {
    const uint64_t max = (uint64_t)GTAVI_UI_STEP_MAX_MS * rate;
    const uint64_t d = t - m->ui_prev_tsc;
    m->ui_cycles += d < max ? d : max;
  }
  m->ui_prev_tsc = t;
  m->ui_ms = (uint32_t)(m->ui_cycles / rate);
}

// The hook's entry: the tick, timed (telemetry only).
_Static_assert(GTAVI_PAD_RAW_N == GTAVI_PAD_RAW_LEN, "the readout window matches the params");
_Static_assert(GTAVI_PAD_RSTICK_OFFSET >= GTAVI_PAD_RAW_OFFSET &&
                   GTAVI_PAD_RSTICK_OFFSET + 2 <= GTAVI_PAD_RAW_OFFSET + GTAVI_PAD_RAW_LEN,
               "the right stick lies inside the readout window");

// Pad readout: publishes what this tick reads from the pad hook. Telemetry only.
static void gtavi_worker_pad_readout(gtavi_worker_mem* m) {
  m->pad_valid = 0;
  const volatile uint32_t* const seq = &m->pad_raw_seq;
  const uint32_t s0 = *seq;
  if (!m->buttons || (s0 & 1u) || s0 == m->pad_seq_seen) {
    return;
  }
  uint8_t raw[GTAVI_PAD_RAW_N];
  volatile const uint8_t* const src = m->pad_raw_live;
  for (unsigned i = 0; i < GTAVI_PAD_RAW_N; ++i) {
    raw[i] = src[i];
  }
  const uint32_t buttons = *m->buttons;
  const uint32_t an = m->pad_analog;
  if (*seq != s0) {
    return;  // a pad read ran meanwhile: the next tick takes it
  }
  volatile uint8_t* const dst = m->pad_raw;
  for (unsigned i = 0; i < GTAVI_PAD_RAW_N; ++i) {
    dst[i] = raw[i];
  }
  m->pad_buttons = buttons;
  m->pad_lx = (uint8_t)an;
  m->pad_ly = (uint8_t)(an >> 8);
  m->pad_l2 = (uint8_t)(an >> 16);
  m->pad_r2 = (uint8_t)(an >> 24);
  m->pad_rx = raw[GTAVI_PAD_RSTICK_OFFSET - GTAVI_PAD_RAW_OFFSET];
  m->pad_ry = raw[GTAVI_PAD_RSTICK_OFFSET - GTAVI_PAD_RAW_OFFSET + 1];
  m->pad_seq_seen = s0;
  m->pad_tick = m->tick_count;
  m->pad_samples++;
  m->pad_valid = 1;
}

void gtavi_worker_tick(gtavi_worker_mem* m) {
  if (!m) {
    return;
  }
  const uint64_t t0 = gtavi_tsc();
  gtavi_sample_game_tid(m);  // the owner id the native mutex would record for this thread
  if (m->initialized && m->perf_prev_tsc && t0 > m->perf_prev_tsc &&
      t0 - m->perf_prev_tsc > GTAVI_PAUSE_GAP_CYCLES) {
    m->input_gap = 1;  // the first tick after a pause or stall: held buttons are not presses
  }
  // A paused HUD can precede a long frame gap. It owns input without implying a stalled worker.
  const gtavi_hud_presenter* p = gtavi_hud_hook_ctx_g.presenter;
  const int suspended = m->initialized && p && p->suspended;
  if (m->core.state.wheel && (suspended || m->input_gap)) {
    gtavi_menu_core_wheel_open(&m->core, 0);
    m->wheel_pause_closes++;
  }
  m->input_paused = (uint32_t)suspended;
  gtavi_worker_tick_body(m, suspended);
  gtavi_send_ask_again(m);
  const uint64_t t1 = gtavi_tsc();
  gtavi_perf_add(&m->tick_perf, t0, t1);
  m->perf_prev_tsc = t1;
  if (m->game_timer_ms_addr) {
    const uint32_t ms = *(const volatile uint32_t*)(uintptr_t)m->game_timer_ms_addr;
    if (!m->perf_cal_tsc0) {
      m->perf_cal_tsc0 = t1;
      m->perf_cal_ms0 = ms;
    }
    m->perf_cal_tsc = t1;
    m->perf_cal_ms = ms;
  }
}

// The parts worker's step, timed on the ticks that had parts work.
static void gtavi_worker_vparts_timed(gtavi_worker_mem* m) {
  const uint64_t vp_t0 = gtavi_tsc();
  gtavi_worker_vparts(m);
  if (m->vp_enabled && (m->vp_state != GTAVI_VP_IDLE || m->vp_rf_active || m->vpb_active)) {
    gtavi_perf_add(&m->vp_tick_perf, vp_t0, gtavi_tsc());  // only ticks with parts work
  }
}

// A question is answered only for the character it was asked for: the one played when it opened,
// read with a handle that names their CPed. During a load that is nobody, so settings and recovery
// can still ask then.
//
// This is checked before the menu step. The question closes on the tick that first reads another
// character, a handle that names another one, or unloading. The buttons held on that tick count as
// already held, so an Accept then neither answers the question nor asks it again.
//
// While the reading is unclear (the handle does not resolve, a partial sample) the question stays.
// A Cross is used up without answering, and the question says so until it closes (Turn Off All's
// says that nothing stopped). Once the same character reads clearly, a new press answers.
//
// Turn Off All must always be possible. After GTAVI_CONFIRM_GAP_TICKS of an unclear reading it
// answers a new Confirm whatever the reading; every release it starts still checks its own
// character.
//
// A question about the character's own cash or level, or about the area around them, also ends when
// they are dead or loading, or have another model or story key; the area's also when they are
// somewhere else (gtavi_asked_over).
#define GTAVI_ROW_TURN_OFF_ALL 0x0904u  // Settings > Turn Off All Features
#define GTAVI_ROW_CLEAR_AREA 0x0223u    // World > Clear Area
#define GTAVI_CONFIRM_GAP_TICKS 300u
static GTAVI_OUTLINE void gtavi_worker_confirm_owner(gtavi_worker_mem* m, uint32_t buttons) {
  const gtavi_played_identity* played = &m->played_identity;
  const gtavi_applied_ped* now = &played->observed;
  const gtavi_applied_ped* own = &m->confirm_owner;
  const int other = own->ped != now->ped || own->h[0] != now->h[0] || own->h[1] != now->h[1];
  const int held = (now->h[0] | now->h[1]) != 0;
  const int named = played->resolved && played->resolved != own->ped;  // the handle names another
  const int clear = ((now->ped != 0) & held & (!m->entity_resolver | (played->coherent != 0))) |
                    (!now->ped & !held);
  const char* why = "Character changed";
  const char* over = 0;
  int keep = 0;
  m->confirm_gap = (m->confirm_gap + 1) & (0u - !clear);  // 0 while it is clear who is played
  if (!m->core.state.confirm) {
    m->core.state.confirm_text = 0;
    if (clear) {
      gtavi_applied_note(&m->confirm_owner, now->ped, now->h);
    }
    return;
  }
  // The asked row by the id the core recorded, not by its slot: a list update before this tick's
  // step may have moved it.
  const int stop = m->core.anchor[m->core.state.depth - 1].id == GTAVI_ROW_TURN_OFF_ALL;
  if (m->release_all) {
    why = 0;
  } else if (stop && m->confirm_gap > GTAVI_CONFIRM_GAP_TICKS) {
    return;
  } else if (!named && !(other && clear) &&
             (over = gtavi_asked_over(m, &m->confirm_asked, clear)) != 0) {
    why = over;
  } else if (!named && !(other && clear)) {
    if (clear || !(buttons & m->core.masks.select & ~m->core.input.prev)) {
      return;  // the character it was asked for, or no new Cross
    }
    why = "No reading yet";
    keep = 1;  // only the Cross is used up: the focus still moves
    m->core.state.confirm_text = stop ? "Not stopped: character unclear. Press again"
                                      : "Not confirmed: your character could not be read";
  }
  if (!keep) {
    m->core.state.confirm = GTAVI_CONFIRM_NONE;
  }
  gtavi_menu_core_resync(&m->core, buttons);
  if (why) {
    gtavi_worker_toast(m, GTAVI_TOAST_WARN, why);
  }
}

// Row `row` just opened its question. For the played character's own cash (add, set) or level (the
// three raises), or the area around them, this keeps exactly whom it was asked for, because the
// model and the story character's key can change under the same CPed* and handle. Clear Area also
// keeps where they are and what it names, and its text follows that.
//
// Nobody is kept when the reading is unclear, they are dead, the game is loading, or the question
// belongs to another row.
GTAVI_SHARED void gtavi_worker_confirm_asked(gtavi_worker_mem* m, uint32_t row) {
  gtavi_asked* a = &m->confirm_asked;
  *a = (gtavi_asked){0};
  const int area = row == GTAVI_ROW_CLEAR_AREA;
  const int own = area || row == 0x1107u || row == 0x1108u || (row >= 0x1114u && row <= 0x1116u);
  if (area && gtavi_clear_question) {
    m->core.state.confirm_text = gtavi_clear_question(&a->clear_kinds);
  }
  if (own && m->confirm_owner.ped && !m->confirm_gap && gtavi_player_alive(m)) {
    a->who = m->confirm_owner;
    a->model = GTAVI_ECALL0(m, GET_ENTITY_MODEL, a->who.h, GTAVI_PLAIN);
    a->key = (uint32_t)GTAVI_CALL0(m, CURRENT_CHARACTER_KEY, GTAVI_PLAIN);
    a->placed = area && gtavi_entity_xyz(m, a->who.h, a->at);
  }
}

// The menu as the settings files left it: buttons, theme, favourites, recent entries, settings.
static void gtavi_worker_first_tick(gtavi_worker_mem* m) {
  gtavi_menu_masks mk;
  mk.up = m->mask_up;
  mk.down = m->mask_down;
  mk.left = m->mask_left;
  mk.right = m->mask_right;
  mk.select = m->mask_select;
  mk.back = m->mask_back;
  mk.toggle = m->mask_toggle;
  gtavi_menu_core_init(&m->core, &gtavi_menu_root, &mk);
  if (m->theme_cfg_set) {
    // Byte copy through volatile pointers so the freestanding blob emits no memcpy call.
    volatile const uint8_t* src = (volatile const uint8_t*)&m->theme_cfg;
    volatile uint8_t* dst = (volatile uint8_t*)&m->core.theme;
    for (unsigned i = 0; i < sizeof(gtavi_menu_theme); ++i) {
      dst[i] = src[i];
    }
    gtavi_menu_input_init(&m->core.input, m->core.theme.repeat_delay, m->core.theme.repeat_rate);
  }
  gtavi_appearance_bind(&m->core.theme);  // Settings > Appearance restyles from this base
  // Favourites: Square pins (when mapped), and the list comes back from the prefs store.
  gtavi_menu_core_set_fav_button(&m->core, m->mask_fav);
  gtavi_menu_core_set_card_button(&m->core, m->mask_card);   // detail card pages (R3)
  gtavi_menu_core_set_wheel_chord(&m->core, m->mask_wheel);  // Quick Wheel
  gtavi_menu_core_set_section_buttons(&m->core, m->mask_sect_prev, m->mask_sect_next);
  if (m->prefs.magic == GTAVI_PREFS_MAGIC && m->prefs.favorite_count <= GTAVI_PREFS_FAVORITES) {
    for (uint32_t k = 0; k < GTAVI_FAV_ENTRIES; ++k) {  // the slots pinned entries refer to
      m->core.favs.entry_cat[k] = m->prefs.entry_catalog[k];
      m->core.favs.entry_id[k] = m->prefs.entry_id[k];
      m->core.favs.entry_hi[k] = m->prefs.entry_hi[k];
    }
    gtavi_menu_core_set_favorites(&m->core, m->prefs.favorites, (int32_t)m->prefs.favorite_count);
  }
  m->fav_generation_seen = m->core.favs.generation;
  // Catalog Recent lists come back too (listing only: nothing is activated).
  if (GTAVI_CATALOG_LINKED) {
    if (m->prefs.magic == GTAVI_PREFS_MAGIC && m->prefs.recent_count <= GTAVI_PREFS_RECENT) {
      gtavi_catalog_recent_restore(m->prefs.recent_catalog, m->prefs.recent_id,
                                   (int)m->prefs.recent_count);
    }
    m->recent_generation_seen = gtavi_catalog_recent_generation();
  }
  gtavi_worker_settings_restore(m);  // after bind: every stored setting comes back silently
  // What each held file keeps, as loaded: no change to say yet.
  (void)gtavi_prefs_held_changed(m);
  m->initialized = 1;
}

// For the readout outside the game: what the player did last.
static void gtavi_worker_say_last_act(gtavi_worker_mem* m) {
  if (m->core.fire_count != m->act_count) {
    m->act_count = m->core.fire_count;
    m->act_id = m->core.fire_id;
    m->act_value = m->core.fire_value;
    m->act_src = m->core.fire_src;
    m->act_tick = m->tick_count;
  }
  m->act_wheel_opens = m->core.wheel_opens;
}

// For the same readout: the selected row. A question it no longer asks is taken back.
static void gtavi_worker_selected_row(gtavi_worker_mem* m) {
  m->menu_selected = (m->core.state.open && m->core.state.depth > 0)
                         ? m->core.state.stack[m->core.state.depth - 1].selected
                         : -1;
  m->menu_row_id = 0;
  m->menu_row_value = 0;
  if (m->menu_selected >= 0) {
    const gtavi_menu_page* const pg = m->core.state.stack[m->core.state.depth - 1].page;
    if (pg && m->menu_selected < gtavi_page_count(pg, m)) {
      const gtavi_menu_item* const it = gtavi_page_row(pg, m->menu_selected, m);
      m->menu_row_id = it->id;
      m->menu_row_value = gtavi_item_value(it, m);
      // A fresh reading can replace the action without changing the row id.
      if (m->core.state.confirm && !gtavi_menu_needs_confirm(it)) {
        m->core.state.confirm = GTAVI_CONFIRM_NONE;
        m->core.state.confirm_text = 0;
        m->menu_confirm = 0;
      }
    }
  }
}

static void gtavi_worker_tick_body(gtavi_worker_mem* m, int suspended) {
  if (!m->initialized) {
    gtavi_worker_first_tick(m);
  }

  const int menu_was_open = m->core.state.open;
  gtavi_worker_text_tick(m);
  m->worker_thread_tag = gtavi_thread_base();  // compared against the HUD hook's caller thread tags
  gtavi_worker_pad_readout(m);
  gtavi_worker_played_identity_sample(m);
  // While the system keyboard is up it owns the text; the menu takes no buttons (diagnostic build).
  const int withheld = m->sk_state != GTAVI_SK_S_IDLE || m->sk_req;
  const uint32_t buttons = (m->buttons && !withheld) ? *m->buttons : 0u;
  // The keyboard's synthetic zero must not complete a Back tap on entry.
  const int handoff = withheld ? m->core.back_held : m->input_withheld != 0;
  if (suspended || m->input_gap || handoff) {
    gtavi_menu_core_resync(&m->core, buttons);  // held through the gap: not a new press
    m->input_resyncs++;
  }
  m->tick_gap = m->input_gap;
  m->input_gap = 0;
  m->input_withheld = (uint32_t)withheld;
  // The UI clock (real time, not the scaled game timer): toasts expire by it.
  gtavi_worker_ui_clock(m);
  gtavi_menu_core_set_time(&m->core, m->ui_ms);
  m->core.session = (uint32_t)m->played_identity.generation;
  gtavi_worker_confirm_owner(m, buttons);
  const int asking = m->core.state.confirm != GTAVI_CONFIRM_NONE;
  {
    const uint64_t menu_t0 = gtavi_tsc();
    gtavi_menu_core_step(&m->core, buttons, m);
    gtavi_perf_add(&m->menu_perf, menu_t0, gtavi_tsc());
  }
  if (!asking && m->core.state.confirm) {
    gtavi_worker_confirm_asked(m, m->core.anchor[m->core.state.depth - 1].id);
  }
  gtavi_worker_say_last_act(m);
  if (gtavi_keep_tick) {
    const uint64_t you = m->player_ped_global
                             ? (uint64_t)(uintptr_t)*(void* const*)(uintptr_t)m->player_ped_global
                             : 0;
    // The readiness natives run only while a restore waits to start or runs.
    const int ready = gtavi_keep_wants_ready && gtavi_keep_wants_ready() && gtavi_keep_ready(m);
    gtavi_keep_tick(&m->core, ready, you, m);
  }
  m->tick_count++;
  m->menu_open = m->core.state.open;
  m->menu_depth = m->core.state.depth;
  m->menu_confirm = (uint32_t)m->core.state.confirm;
  m->menu_wheel = m->core.state.wheel ? 1u : 0u;

  // The units' steps, in the order of units.def.
#define GTAVI_TICK(unit, fn) fn(m);
#define GTAVI_TICK_IF(unit, cond, fn) \
  if (cond) {                         \
    fn(m);                            \
  }
#define GTAVI_TICK_WEAK(unit, fn) \
  if (fn) {                       \
    fn(m);                        \
  }
#include "units.def"
  // A dependent can release after God Mode has already finished its own step.
  gtavi_home_finish_release(m);
  gtavi_prefs_feedback(m);
  gtavi_menu_core_sync_history(&m->core, m);
  gtavi_worker_selected_row(m);
  // With prefs.ini held, settings and favourites (which any page can change) are kept for this
  // session only, so every page says so.
  m->core.state.held_files =
      m->prefs_held |
      (((m->prefs_held >> GTAVI_PREFS_FILE_PREFS) & 1u) ? GTAVI_SESSION_EVERY_PAGE : 0u);
  if (GTAVI_CATALOG_LINKED) {
    gtavi_catalog_recent_held((int)((m->prefs_held >> GTAVI_PREFS_FILE_STATE) & 1u));
  }
  const int sf_held = gtavi_hud_publish(&m->scene, &m->scene_build, &m->core.state, &m->core.theme,
                                        m, &m->scene_fmt, m->release_all);
  if (m->core.state.open && !m->release_all && GTAVI_CATALOG_LINKED) {
    gtavi_catalog_tick(m, menu_was_open ? 0 : &m->core.state);
  }
#if GTAVI_WITH_NAMES_RT
  gtavi_dcat_learn_tick(m);  // wardrobe names for Search, from what is left after that
#endif
  gtavi_worker_held_words(m, sf_held);
  // Which feature takes the pad (the pad hook then hides its buttons from the game): No-Clip, or,
  // in a build with it, Telekinesis while it is on, on foot and nothing has released it. When it is
  // released nothing is held any more: no velocity is written after release_all, and the pad goes
  // back in that tick.
  m->pad_capture = m->nc_applied || gtavi_tk_capturing(m);
  gtavi_release_update(m);
}
