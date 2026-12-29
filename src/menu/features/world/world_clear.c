// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) RaringM
// World > Clear Area: removes the people on foot, the vehicles (with the people in them), or both,
// within GTAVI_CLEAR_RADIUS_M of where the player asked, one removal per tick. The row asks first,
// and a Yes counts only for the character, the place and the kinds it was asked for. The natives
// are described in gameplay-params.h ("World > Clear Area").
//
// Most of this file decides what must not be removed. An entity goes only when nothing else can own
// it:
// - it has an ambient population type and no script extension (both read raw), and the native says
//   it is not a mission entity;
// - it is not you, in your group, your vehicle, your last one, or a trailer either tows;
// - it is not one of the menu's people, nor anything the menu holds a reference to;
// - a person is human (animals are left);
// - a vehicle has nobody inside who could not be removed too, and nobody getting in.
//
// What is left standing is checked once per run. The run stops at GTAVI_CLEAR_MAX removals or a
// full skip list, when you move out of reach of the centre, on Cross and on Turn Off All.
//
// A removal is final, so nothing is restored. But between a claim and its read-back the entity
// belongs to the home script, so that window counts as held (GTAVI_HELD2_CLEAR) until the removal
// or release can be checked, and a stop then only cleans up that claim. Calls into the game are
// counted per tick, and each check is reserved before it runs.
//
// A delete only queues the body. The script's ownership ends at once (population type 5), a
// person's handle with it, a car's a little later, and the pool slot is freed later still. The game
// makes a new handle for a body that has none, so one asked for in between never matches the old
// one. What became of a claim is therefore read from the slot and the body, never by asking for a
// handle.

#include "menu/core/worker_internal.h"
#include "menu/features/people/people.h"
#include "menu/features/player/player.h"
#include "menu/features/spawning/spawning.h"
#include "menu/features/world/world.h"

static int gtavi_clear_bound(const gtavi_worker_mem* m) {
  return m->clear_enabled && m->ped_pool_ptr_addr && m->veh_pool_ptr_addr && m->entity_guid_fn &&
         m->entity_resolver && m->script_ext_type_addr &&
         GTAVI_NAT(m, SET_ENTITY_AS_MISSION_ENTITY) && GTAVI_NAT(m, DELETE_PED) &&
         GTAVI_NAT(m, DELETE_VEHICLE) && GTAVI_NAT(m, DOES_ENTITY_EXIST) &&
         GTAVI_NAT(m, IS_ENTITY_A_MISSION_ENTITY) && GTAVI_NAT(m, GET_PED_IN_VEHICLE_SEAT) &&
         GTAVI_NAT(m, GET_VEHICLE_MAX_NUMBER_OF_PASSENGERS) &&
         GTAVI_NAT(m, GET_VEHICLE_PED_IS_USING) && GTAVI_NAT(m, GET_PLAYERS_LAST_VEHICLE) &&
         GTAVI_NAT(m, GET_PED_GROUP_INDEX) && GTAVI_NAT(m, IS_PED_GROUP_MEMBER) &&
         GTAVI_NAT(m, IS_PED_HUMAN) && GTAVI_NAT(m, GET_VEHICLE_TRAILER_VEHICLE) &&
         GTAVI_NAT(m, GET_ENTITY_COORDS) && GTAVI_NAT(m, GET_PLAYER_PED) &&
         GTAVI_NAT(m, GET_ENTITY_MODEL) && GTAVI_NAT(m, CURRENT_CHARACTER_KEY) &&
         GTAVI_NAT(m, IS_PED_DEAD_OR_DYING) && GTAVI_NAT(m, SET_PED_AS_NO_LONGER_NEEDED) &&
         GTAVI_NAT(m, SET_VEHICLE_AS_NO_LONGER_NEEDED);
}

static int gtavi_clear_in(const uint64_t* list, int32_t n, uint64_t ptr) {
  for (int32_t i = 0; i < n; ++i) {
    if (list[i] == ptr) {
      return 1;
    }
  }
  return 0;
}

// Why an entity is left for the rest of the run.
// - KEPT: protected. It is yours, the menu's, a story's or a script's, or someone like that is in
//   it or getting in.
// - MISSED: the run would have removed it and could not (a refused claim, an owner it could not
//   read, a vehicle it could not check).
//
// KEPT and MISSED both count as skipped. A miss, like a failed removal, makes the run PARTIAL.
// - UNCOUNTED: an animal, or an entity no script can name.
// - FREE: not left; it can be removed.
enum { GTAVI_CLEAR_FREE = -1, GTAVI_CLEAR_UNCOUNTED, GTAVI_CLEAR_KEPT, GTAVI_CLEAR_MISSED };
static void gtavi_clear_leave(gtavi_clear_ctl* c, uint64_t ptr, int why) {
  if (c->nskip < GTAVI_CLEAR_SKIP_MAX && !gtavi_clear_in(c->skip, c->nskip, ptr)) {
    c->skip[c->nskip++] = ptr;
    c->skipped += why != GTAVI_CLEAR_UNCOUNTED ? 1u : 0u;
    c->missed += why == GTAVI_CLEAR_MISSED ? 1u : 0u;
  }
}

// c->wait while no delete is awaited. RELEASE_SENT: a release may show late and must never be sent
// twice, so from here the entity is only watched until the deadline. NOT_DELETED: claimed but no
// delete sent (a partial claim, or a delete refused); it is let go and never counted as cleared.
enum { CLEAR_RELEASE_SENT = -1, CLEAR_NOT_DELETED = -2 };

// The word of the pool slot at ptr: occupied or not, and the generation that freeing it moves on,
// so it stays the same for as long as the same body is there. 0 = the pool cannot be read.
static uint32_t gtavi_clear_slot(const gtavi_worker_mem* m, uint64_t ptr, int32_t type) {
  gtavi_veh_pool pool;
  if (!gtavi_pool_get_at(type == GTAVI_CLEAR_T_PED ? m->ped_pool_ptr_addr : m->veh_pool_ptr_addr,
                         &pool)) {
    return 0;
  }
  const uint64_t offset = ptr - (uint64_t)(uintptr_t)pool.entries;
  return offset < (uint64_t)pool.cap * GTAVI_VEH_POOL_STRIDE && !(offset % GTAVI_VEH_POOL_STRIDE)
             ? pool.flags[offset / GTAVI_VEH_POOL_STRIDE] & GTAVI_VEH_POOL_WORD
             : 0;
}

// What IS_ENTITY_A_MISSION_ENTITY tests, read from the body: the native answers no for a dead
// handle.
static int gtavi_clear_script_owned(uint64_t ptr) {
  return gtavi_entity_pop_field((const uint8_t*)(uintptr_t)ptr) >> 1 ==
         GTAVI_CLEAR_POP_CLAIMED >> 1;
}

// The body at ptr against its slot word from before the claim. NOT_OURS: still there, and no script
// owns it: queued by a delete, or let go by a release.
static int gtavi_clear_readback(const gtavi_worker_mem* m, uint64_t ptr, uint32_t slot,
                                int32_t type) {
  const uint32_t now = gtavi_clear_slot(m, ptr, type);
  if (!now) {
    return GTAVI_CLEAR_LOOK_UNKNOWN;
  }
  if (now != slot) {
    return GTAVI_CLEAR_LOOK_GONE;
  }
  return gtavi_clear_script_owned(ptr) ? GTAVI_CLEAR_LOOK_OURS : GTAVI_CLEAR_LOOK_NOT_OURS;
}

// The awaited claim. Ours only while its handle leads to it: a release needs that handle.
static int gtavi_clear_target(gtavi_worker_mem* m) {
  gtavi_clear_ctl* const c = &m->clr;
  c->look = gtavi_clear_readback(m, c->tgt_ptr, c->tgt_slot, c->tgt_type);
  if (c->look == GTAVI_CLEAR_LOOK_OURS &&
      (!m->entity_resolver || gtavi_entity_addr(m, c->tgt) != c->tgt_ptr)) {
    c->look = GTAVI_CLEAR_LOOK_UNKNOWN;
  }
  return c->look;
}

// The claim given up earlier is over once it is gone or no longer ours.
static void gtavi_clear_watch_left(gtavi_worker_mem* m) {
  gtavi_clear_ctl* const c = &m->clr;
  if (c->left != 1 || m->tick_count % GTAVI_ACTOR_CHECK_TICKS) {
    return;
  }
  const int now = gtavi_clear_readback(m, c->left_ptr, c->left_slot, c->left_type);
  if (now == GTAVI_CLEAR_LOOK_GONE || now == GTAVI_CLEAR_LOOK_NOT_OURS) {
    c->left = 0;
  }
}

// Lets go of an entity the claim took, under the home script like the claim, and through a copy of
// the handle because the release clears its argument. Returns 0 when nothing was sent and the claim
// stays: the person is now the played character or cannot be read, or there is no native for it.
static int gtavi_clear_release(gtavi_worker_mem* m, const uint64_t h[2], int32_t type) {
  gtavi_clear_ctl* const c = &m->clr;
  const int ped = type == GTAVI_CLEAR_T_PED;
  if (ped ? !GTAVI_NAT(m, SET_PED_AS_NO_LONGER_NEEDED)
          : !GTAVI_NAT(m, SET_VEHICLE_AS_NO_LONGER_NEEDED)) {
    return 0;
  }
  c->del_h[0] = h[0];
  c->del_h[1] = h[1];
  // Judged in the cells the call is given: nothing runs or changes them in between.
  if (ped && !gtavi_ped_is_other(m, c->del_h, c->tgt_ptr)) {
    return 0;
  }
  if (ped) {
    GTAVI_CALL1(m, SET_PED_AS_NO_LONGER_NEEDED, GTAVI_PINNED, (uint64_t)(uintptr_t)&c->del_h[0]);
  } else {
    GTAVI_CALL1(m, SET_VEHICLE_AS_NO_LONGER_NEEDED, GTAVI_PINNED,
                (uint64_t)(uintptr_t)&c->del_h[0]);
  }
  c->wait = CLEAR_RELEASE_SENT;
  return 1;
}

// The claim could not be let go this tick, or not be seen to be: its person is now the played one,
// a reading failed, or a release has not shown yet. After GTAVI_CLEAR_STUCK_TICKS of this in total
// the claim is given up and the run says so. It then holds nothing any more, and is only watched.
static int32_t gtavi_clear_stuck(gtavi_worker_mem* m) {
  gtavi_clear_ctl* const c = &m->clr;
  if (++c->stuck < GTAVI_CLEAR_STUCK_TICKS) {
    return GTAVI_CLEAR_R_NO_READING;
  }
  c->miss_walk = m->release_walk;
  c->left = !c->left || (c->left == 1 && c->left_ptr == c->tgt_ptr && c->left_slot == c->tgt_slot)
                ? 1u
                : 2u;
  c->left_ptr = c->tgt_ptr;
  c->left_slot = c->tgt_slot;
  c->left_type = c->tgt_type;
  c->tgt[0] = c->tgt[1] = 0;
  c->tgt_ptr = 0;
  return GTAVI_CLEAR_R_UNCONFIRMED;
}

static void gtavi_clear_failed(gtavi_clear_ctl* c) {
  c->failed++;
  gtavi_clear_leave(c, c->tgt_ptr, GTAVI_CLEAR_UNCOUNTED);
}

// A stop settles immediately when possible. After an unreadable stop only cleanup
// can resume. A later disappearance earns no credit for the stopped run.
static int32_t gtavi_clear_settle(gtavi_worker_mem* m, int32_t result) {
  gtavi_clear_ctl* const c = &m->clr;
  int target = gtavi_clear_target(m);
  if (c->wait > 0 && result == GTAVI_CLEAR_R_NONE && target != GTAVI_CLEAR_LOOK_GONE &&
      --c->wait > 0) {
    return GTAVI_CLEAR_R_NONE;
  }
  if (target == GTAVI_CLEAR_LOOK_UNKNOWN) {
    return gtavi_clear_stuck(m);
  }
  if (target == GTAVI_CLEAR_LOOK_OURS && c->wait != CLEAR_RELEASE_SENT) {
    const int deleted = c->wait != CLEAR_NOT_DELETED;
    if (!gtavi_clear_release(m, c->tgt, c->tgt_type)) {
      return gtavi_clear_stuck(m);
    }
    if (deleted) {
      gtavi_clear_failed(c);
    }
    target = gtavi_clear_target(m);
  } else if (c->wait >= 0) {
    if (target == GTAVI_CLEAR_LOOK_GONE && c->state == GTAVI_CLEAR_S_RUNNING) {
      c->removed++;
      if (c->tgt_type == GTAVI_CLEAR_T_PED) {
        c->people++;
      } else {
        c->vehicles++;
      }
      const uint32_t ticks = m->tick_count - c->sent_tick;
      c->slowest = ticks > c->slowest ? ticks : c->slowest;
    } else if (result == GTAVI_CLEAR_R_NONE) {
      gtavi_clear_failed(c);  // queued, and still there: nothing of it is held
    }
  }
  if (c->wait == CLEAR_RELEASE_SENT) {
    if (target == GTAVI_CLEAR_LOOK_UNKNOWN || target == GTAVI_CLEAR_LOOK_OURS) {
      return gtavi_clear_stuck(m);
    }
    c->released++;
  }
  c->tgt[0] = c->tgt[1] = 0;
  c->tgt_ptr = 0;
  return result;
}

static void gtavi_clear_finish(gtavi_worker_mem* m, int32_t result) {
  gtavi_clear_ctl* const c = &m->clr;
  if (c->tgt_ptr) {
    result = gtavi_clear_settle(m, result);
  }
  if (result != GTAVI_CLEAR_R_NONE) {
    c->state = GTAVI_CLEAR_S_IDLE;
    c->result = result;
    c->tick = m->tick_count;
  }
}

static int gtavi_clear_near(const gtavi_clear_ctl* c, const uint8_t* ent, float radius_m) {
  const float* pos = (const float*)(ent + GTAVI_ENTITY_POS_OFFSET);
  const int16_t* sector = (const int16_t*)(ent + 0x7c);
  const float dx = pos[0] + (float)sector[0] * 32.0f - c->at[0];
  const float dy = pos[1] + (float)sector[1] * 32.0f - c->at[1];
  return dx * dx + dy * dy <= radius_m * radius_m;
}

static int gtavi_clear_same(const uint64_t a[2], const uint64_t h[2]) {
  return (a[0] || a[1]) && gtavi_same_veh(a, h);
}

// Anything the menu holds a reference to or owes a restore on. Removing it would leave a feature
// with a dead handle, or a restore with nothing to restore. A new feature that holds a person or a
// vehicle must be added here.
static int gtavi_clear_held_ref(const gtavi_worker_mem* m, const uint64_t h[2]) {
  const uint64_t* const refs[] = {
      m->la.h,
      m->la_pick.h,
      m->atk_h,
      m->atk_t,
      m->atk_req_h,
      m->sc_ped,
      m->ch_driver,
      m->ch_veh,
      m->ac_ride_veh,
      m->enter_veh,
      m->trl_truck,
      m->trl_trailer,
      m->trl_own,
      m->tk.h,
      m->cur_veh,
      m->invis_handle,
      m->del_target,
      m->sj_handle,
      m->nc_handle,
      m->wsc_h,
      m->obj_del_target,
      m->trl_req_veh,
      m->lau_h,
      m->go_h,
      m->face_h,
      m->bike_ped,
      m->bike_veh,
      m->lock_own_veh,
      m->paint_veh,
      m->paint_other.paint_veh,
      m->vpb_veh,
      m->vp_op_veh,
      m->vp_veh,
      m->veh_god.veh,
      m->veh_tyres.veh,
      m->veh_fuel.veh,
      m->veh_proofs.veh,
      m->veh_speed.veh,
      m->veh_gravity.veh,
      m->veh_engine_keep.veh,
      m->pa_p,
      m->pa_t,
      m->cst_veh,
      m->paint_pv_veh,
      m->paint_bundle_veh,
      m->god_on.h,
      m->nw_on.h,
      m->ammo_on.h,
      m->breath_on.h,
      m->ragdoll_on.h,
      m->regen_on.h,
      m->drunk_pl_h,
  };
  for (uint32_t i = 0; i < sizeof refs / sizeof refs[0]; ++i) {
    if (gtavi_clear_same(refs[i], h)) {
      return 1;
    }
  }
  for (uint32_t i = 0; i < sizeof m->vctl / sizeof m->vctl[0]; ++i) {
    if (gtavi_clear_same(m->vctl[i].veh, h)) {
      return 1;
    }
  }
  for (int i = 0; i < GTAVI_HDL_COUNT; ++i) {
    if (gtavi_clear_same(m->hdl[i].veh.h, h)) {
      return 1;
    }
  }
  for (int i = 0; i < GTAVI_GHOST_COUNT; ++i) {
    if (gtavi_clear_same(m->ghost[i].ent, h)) {
      return 1;
    }
  }
  for (uint32_t i = 0; i < GTAVI_ACTORS_MAX; ++i) {
    if (m->actors[i].state != GTAVI_ACTOR_FREE && (gtavi_clear_same(m->actors[i].board_veh, h) ||
                                                   gtavi_clear_same(m->actors[i].leave_veh, h))) {
      return 1;
    }
  }
  for (int k = 0; k < GTAVI_SHOT_COUNT; ++k) {
    if (gtavi_clear_same(m->shot_history[k].handle, h)) {
      return 1;
    }
    for (uint32_t i = 0; i < m->shot_history[k].count && i < GTAVI_SHOT_FORMER_MAX; ++i) {
      if (gtavi_clear_same(m->shot_history[k].former[i].owed_actor.h, h)) {
        return 1;
      }
    }
  }
  for (int i = 0; i < GTAVI_PAINT_RECOVERY_MAX; ++i) {
    if (m->paint_recovery[i].entity && gtavi_clear_same(m->paint_recovery[i].vehicle, h)) {
      return 1;
    }
  }
  return 0;
}

// The raw ownership test: 1 = an ambient population type and no script extension; 0 = owned;
// -1 = ambient, but whether a script extension is present cannot be read (never claimed, and a
// miss, not a protected one).
static int gtavi_clear_unowned(const gtavi_worker_mem* m, const uint8_t* ent) {
  if (!gtavi_pop_claimable(gtavi_entity_pop_field(ent))) {
    return 0;
  }
  const int ext = gtavi_entity_script_ext(m, ent);
  return ext == 0 ? 1 : ext < 0 ? -1 : 0;
}

// The per-tick native budget: `spent` counts the calls this tick; an entity is looked at only when
// its next check still fits, else the walk resumes next tick.
static int gtavi_clear_affords(int spent, int cost) {
  return spent + cost <= GTAVI_CLEAR_CALLS;
}

// Handle conversion includes an existence check.
static int gtavi_clear_handle(gtavi_worker_mem* m, const uint8_t* ent, uint64_t h[2], int* spent) {
  ++*spent;
  return gtavi_np_handle(m, ent, h);
}

// The player is not using vehicle v now. A reading that fails is not an answer: no.
static int gtavi_clear_unused(gtavi_worker_mem* m, const uint64_t v[2]) {
  const uint64_t* const player = m->played_identity.observed.h;
  uint64_t u[2];
  gtavi_ped_vehicle(m, player, u);
  return gtavi_entity_addr(m, player) == m->clr.player &&
         gtavi_player_ped_ptr(m) == m->clr.player && !gtavi_same_veh(u, v);
}

// The claim, then the delete through a copy of the handle, both under the home script (the stock
// sequence). Stop scanning for the tick if a deletion or a partial claim's release needs checking.
static int gtavi_clear_remove(gtavi_worker_mem* m, const uint64_t h[2], uint64_t ptr, int32_t type,
                              int* spent) {
  gtavi_clear_ctl* const c = &m->clr;
  const int ped = type == GTAVI_CLEAR_T_PED;
  *spent += ped;
  const uint32_t slot = gtavi_clear_slot(m, ptr, type);
  if (!slot || gtavi_entity_addr(m, h) != ptr || (ped && !gtavi_ped_is_other(m, h, ptr))) {
    gtavi_clear_leave(c, ptr, GTAVI_CLEAR_MISSED);
    return 0;
  }
  GTAVI_ECALL2(m, SET_ENTITY_AS_MISSION_ENTITY, h, GTAVI_PINNED, 1, 1);
  ++*spent;
  const int converted =
      gtavi_entity_pop_field((const uint8_t*)(uintptr_t)ptr) == GTAVI_CLEAR_POP_CLAIMED;
  if (!converted) {
    c->claims_refused++;
    gtavi_clear_leave(c, ptr, GTAVI_CLEAR_MISSED);
    if (!gtavi_clear_script_owned(ptr)) {
      return 0;
    }
  }
  c->tgt[0] = h[0];
  c->tgt[1] = h[1];
  c->tgt_ptr = ptr;  // held from here until settled
  c->tgt_slot = slot;
  c->tgt_type = type;
  c->wait = converted ? GTAVI_CLEAR_VERIFY_FRAMES : CLEAR_NOT_DELETED;
  c->stuck = 0;
  *spent += 2;  // the last look at the player, then the call that ends it
  if (!converted) {
    (void)gtavi_clear_release(m, h, type);
    return 1;
  }
  c->del_h[0] = h[0];
  c->del_h[1] = h[1];
  if (ped ? !gtavi_ped_is_other(m, c->del_h, ptr) : !gtavi_clear_unused(m, c->del_h)) {
    c->wait = CLEAR_NOT_DELETED;  // the next tick lets it go, once it may
    gtavi_clear_leave(c, ptr, GTAVI_CLEAR_MISSED);
    return 1;
  }
  c->sent_tick = m->tick_count;
  if (type == GTAVI_CLEAR_T_PED) {
    GTAVI_CALL1(m, DELETE_PED, GTAVI_PINNED, (uint64_t)(uintptr_t)&c->del_h[0]);
  } else {
    GTAVI_CALL1(m, DELETE_VEHICLE, GTAVI_PINNED, (uint64_t)(uintptr_t)&c->del_h[0]);
  }
  return 1;
}

// A person (pooled ped `ent`, handle h) nothing else owns or the menu holds; at most 3 calls.
// FREE, or why it is left (an animal is not counted: Clear Area removes people and traffic only).
static int gtavi_clear_person_free(gtavi_worker_mem* m, const uint8_t* ent, const uint64_t h[2],
                                   const uint64_t group[2], int* spent) {
  const int unowned = gtavi_clear_unowned(m, ent);
  if (!unowned || gtavi_np_is_actor(m, h) || gtavi_clear_held_ref(m, h)) {
    return GTAVI_CLEAR_KEPT;
  }
  // Dismissal vacates the roster before release or task cancellation is confirmed.
  for (uint32_t i = 0; i < GTAVI_ACTOR_DEPARTS; ++i) {
    const uint32_t outcome = m->ac_departs[i].outcome;
    if ((outcome == GTAVI_DEPART_PENDING || outcome == GTAVI_DEPART_UNRESOLVED) &&
        gtavi_clear_same(m->ac_departs[i].h, h)) {
      return GTAVI_CLEAR_KEPT;
    }
  }
  for (uint32_t i = 0; i < GTAVI_ACTOR_FOLLOW_STOPS; ++i) {
    if (m->ac_follow_stops[i].active && gtavi_clear_same(m->ac_follow_stops[i].h, h)) {
      return GTAVI_CLEAR_KEPT;
    }
  }
  if (unowned < 0) {
    return GTAVI_CLEAR_MISSED;
  }
  ++*spent;
  if (gtavi_ret_bool(GTAVI_ECALL0(m, IS_ENTITY_A_MISSION_ENTITY, h, GTAVI_PLAIN))) {
    return GTAVI_CLEAR_KEPT;
  }
  ++*spent;
  if (!gtavi_ret_bool(GTAVI_ECALL0(m, IS_PED_HUMAN, h, GTAVI_PLAIN))) {
    return GTAVI_CLEAR_UNCOUNTED;
  }
  if (!(group[0] || group[1])) {
    return GTAVI_CLEAR_FREE;
  }
  ++*spent;
  return gtavi_ret_bool(
             GTAVI_ECALL3(m, IS_PED_GROUP_MEMBER, h, GTAVI_PINNED, group[0], group[1], 0))
             ? GTAVI_CLEAR_KEPT
             : GTAVI_CLEAR_FREE;
}

// The next person on foot to remove. 1 = sent; 0 = none sent this tick (*more: the budget ran out
// before the pool did).
static int gtavi_clear_people(gtavi_worker_mem* m, const gtavi_veh_pool* pool,
                              const uint64_t group[2], int* spent, int* more) {
  gtavi_clear_ctl* const c = &m->clr;
  for (uint32_t i = 0; i < pool->cap; ++i) {
    if (!gtavi_veh_pool_occupied(pool, i)) {
      continue;
    }
    const uint8_t* ent = gtavi_veh_pool_entity(pool, i);
    const uint64_t ptr = (uint64_t)(uintptr_t)ent;
    if (ent[GTAVI_ENTITY_TYPE_OFFSET] != GTAVI_ENTITY_TYPE_PED || ptr == c->player ||
        gtavi_clear_in(c->skip, c->nskip, ptr) || gtavi_clear_in(c->seated, c->nseated, ptr) ||
        !gtavi_clear_near(c, ent, GTAVI_CLEAR_RADIUS_M)) {
      continue;
    }
    if (!gtavi_clear_affords(*spent, GTAVI_CLEAR_COST_PERSON)) {
      *more = 1;
      return 0;
    }
    uint64_t h[2];
    if (!gtavi_clear_handle(m, ent, h, spent)) {
      gtavi_clear_leave(c, ptr, GTAVI_CLEAR_UNCOUNTED);  // not script-visible: never removed
      continue;
    }
    ++*spent;
    if (!gtavi_ped_on_foot(m, h)) {
      if (c->nseated < GTAVI_CLEAR_SKIP_MAX) {
        c->seated[c->nseated++] = ptr;  // goes with its vehicle, if vehicles are cleared
      }
      continue;
    }
    const int why = gtavi_clear_person_free(m, ent, h, group, spent);
    if (why != GTAVI_CLEAR_FREE) {
      gtavi_clear_leave(c, ptr, why);
      continue;
    }
    if (gtavi_clear_remove(m, h, ptr, GTAVI_CLEAR_T_PED, spent)) {
      return 1;
    }
  }
  return 0;
}

// Someone near vehicle `ent` (handle v) who is getting in: a pooled person within
// GTAVI_CLEAR_ENTER_M, not in a seat, whose vehicle in use is v.
enum {
  CLEAR_ENTER_NONE = 0,
  CLEAR_ENTER_YES = 1,
  CLEAR_ENTER_UNCHECKED = -1,
  CLEAR_ENTER_BUDGET = -2
};
static int gtavi_clear_entering(gtavi_worker_mem* m, const gtavi_veh_pool* peds, const uint8_t* ent,
                                const uint64_t v[2], const uint64_t* seated, int32_t nseat,
                                int* spent) {
  const float* vp = (const float*)(ent + GTAVI_ENTITY_POS_OFFSET);
  const int16_t* vs = (const int16_t*)(ent + 0x7c);
  const float vx = vp[0] + (float)vs[0] * 32.0f, vy = vp[1] + (float)vs[1] * 32.0f;
  int asked = 0;
  for (uint32_t i = 0; i < peds->cap; ++i) {
    if (!gtavi_veh_pool_occupied(peds, i)) {
      continue;
    }
    const uint8_t* p = gtavi_veh_pool_entity(peds, i);
    const uint64_t ptr = (uint64_t)(uintptr_t)p;
    if (p[GTAVI_ENTITY_TYPE_OFFSET] != GTAVI_ENTITY_TYPE_PED ||
        gtavi_clear_in(seated, nseat, ptr)) {
      continue;
    }
    const float* pp = (const float*)(p + GTAVI_ENTITY_POS_OFFSET);
    const int16_t* ps = (const int16_t*)(p + 0x7c);
    const float dx = pp[0] + (float)ps[0] * 32.0f - vx, dy = pp[1] + (float)ps[1] * 32.0f - vy;
    if (!(dx * dx + dy * dy <= GTAVI_CLEAR_ENTER_M * GTAVI_CLEAR_ENTER_M)) {
      continue;
    }
    if (++asked > GTAVI_CLEAR_ENTER_ASKS) {
      return CLEAR_ENTER_UNCHECKED;
    }
    if (!gtavi_clear_affords(*spent, 2)) {
      return CLEAR_ENTER_BUDGET;
    }
    uint64_t h[2];
    if (!gtavi_clear_handle(m, p, h, spent)) {
      return CLEAR_ENTER_UNCHECKED;
    }
    uint64_t u[2];
    gtavi_ped_vehicle(m, h, u);
    ++*spent;
    if (gtavi_same_veh(u, v)) {
      return CLEAR_ENTER_YES;
    }
  }
  return CLEAR_ENTER_NONE;
}

// The next vehicle (or the first of the people in it) to remove; 1 = sent, *more as above.
static int gtavi_clear_vehicles(gtavi_worker_mem* m, const gtavi_veh_pool* pool,
                                const gtavi_veh_pool* peds, const uint64_t group[2],
                                const uint64_t mine[4][2], int* spent, int* more) {
  gtavi_clear_ctl* const c = &m->clr;
  for (uint32_t i = 0; i < pool->cap; ++i) {
    if (!gtavi_veh_pool_occupied(pool, i)) {
      continue;
    }
    const uint8_t* ent = gtavi_veh_pool_entity(pool, i);
    const uint64_t ptr = (uint64_t)(uintptr_t)ent;
    if (ent[GTAVI_ENTITY_TYPE_OFFSET] != GTAVI_ENTITY_TYPE_VEHICLE ||
        gtavi_clear_in(c->skip, c->nskip, ptr) || !gtavi_clear_near(c, ent, GTAVI_CLEAR_RADIUS_M)) {
      continue;
    }
    const int start = *spent;
    if (!gtavi_clear_affords(start, GTAVI_CLEAR_COST_VEHICLE_MIN + 1)) {
      *more = 1;
      return 0;
    }
    uint64_t v[2];
    if (!gtavi_clear_handle(m, ent, v, spent)) {
      gtavi_clear_leave(c, ptr, GTAVI_CLEAR_UNCOUNTED);
      continue;
    }
    const int unowned = gtavi_clear_unowned(m, ent);
    if (!unowned || gtavi_clear_same(mine[0], v) || gtavi_clear_same(mine[1], v) ||
        gtavi_clear_same(mine[2], v) || gtavi_clear_same(mine[3], v) || gtavi_spawn_is_ours(m, v) ||
        gtavi_clear_held_ref(m, v)) {
      gtavi_clear_leave(c, ptr, GTAVI_CLEAR_KEPT);
      continue;
    }
    if (unowned < 0) {
      gtavi_clear_leave(c, ptr, GTAVI_CLEAR_MISSED);
      continue;
    }
    ++*spent;
    if (gtavi_ret_bool(GTAVI_ECALL0(m, IS_ENTITY_A_MISSION_ENTITY, v, GTAVI_PLAIN))) {
      gtavi_clear_leave(c, ptr, GTAVI_CLEAR_KEPT);
      continue;
    }
    ++*spent;
    const int32_t seats =
        gtavi_ret_i32(GTAVI_ECALL0(m, GET_VEHICLE_MAX_NUMBER_OF_PASSENGERS, v, GTAVI_PLAIN));
    if (seats < 0 || seats > 15) {
      gtavi_clear_leave(c, ptr, GTAVI_CLEAR_MISSED);
      continue;
    }
    // The people in it: each one must be removable too, and goes first.
    uint64_t seated[16];
    int32_t nseat = 0, budget = 0;
    uint64_t first[2] = {0, 0}, first_ptr = 0;
    int why = GTAVI_CLEAR_FREE;
    for (int32_t s = -1; s < seats; ++s) {
      if (!gtavi_clear_affords(*spent, 4)) {
        budget = 1;
        break;
      }
      uint64_t p[2];
      GTAVI_ECALL1(m, GET_PED_IN_VEHICLE_SEAT, v, GTAVI_PLAIN, (uint64_t)(uint32_t)s);
      gtavi_ret_handle(m, p);
      ++*spent;
      if (!p[0] && !p[1]) {
        continue;
      }
      const uint64_t pp = gtavi_entity_addr(m, p);
      const int who =
          !pp ? GTAVI_CLEAR_MISSED  // one it could not read
          : pp == c->player || gtavi_clear_in(c->skip, c->nskip, pp)
              ? GTAVI_CLEAR_KEPT
              : gtavi_clear_person_free(m, (const uint8_t*)(uintptr_t)pp, p, group, spent);
      if (who != GTAVI_CLEAR_FREE) {
        why = who;  // the car is left for the same reason as the one in it
        break;
      }
      seated[nseat++] = pp;
      if (!first_ptr) {
        first[0] = p[0];
        first[1] = p[1];
        first_ptr = pp;
      }
    }
    if (why != GTAVI_CLEAR_FREE) {
      gtavi_clear_leave(c, ptr, why);
      continue;
    }
    const int entering =
        budget ? CLEAR_ENTER_BUDGET : gtavi_clear_entering(m, peds, ent, v, seated, nseat, spent);
    if (entering == CLEAR_ENTER_BUDGET ||
        (entering == CLEAR_ENTER_NONE && !gtavi_clear_affords(*spent, GTAVI_CLEAR_COST_REMOVE))) {
      if (start > GTAVI_CLEAR_COST_TICK) {
        *more = 1;  // a fresh tick may afford it: looked at again from the start then
        return 0;
      }
      gtavi_clear_leave(c, ptr, GTAVI_CLEAR_MISSED);
      continue;
    }
    if (entering != CLEAR_ENTER_NONE) {
      gtavi_clear_leave(c, ptr,
                        entering == CLEAR_ENTER_UNCHECKED ? GTAVI_CLEAR_MISSED : GTAVI_CLEAR_KEPT);
      continue;
    }
    if (first_ptr ? gtavi_clear_remove(m, first, first_ptr, GTAVI_CLEAR_T_PED, spent)
                  : gtavi_clear_remove(m, v, ptr, GTAVI_CLEAR_T_VEHICLE, spent)) {
      return 1;
    }
  }
  return 0;
}

// The trailer v tows into out, or zeros (the getter writes only on success).
static void gtavi_clear_trailer(gtavi_worker_mem* m, const uint64_t v[2], uint64_t out[2]) {
  out[0] = out[1] = 0;
  if (!v[0] && !v[1]) {
    return;
  }
  uint32_t g[4];
  gtavi_zero_u32(g, 4);
  if (gtavi_ret_bool(
          GTAVI_ECALL1(m, GET_VEHICLE_TRAILER_VEHICLE, v, GTAVI_PLAIN, gtavi_ptr_cell(g)))) {
    out[0] = (uint64_t)g[0] | ((uint64_t)g[1] << 32);
    out[1] = (uint64_t)g[2] | ((uint64_t)g[3] << 32);
  }
}

// Your vehicle in use (entering included), your last one, and a trailer either tows (hitched in
// the game, not only through the menu): never removed.
static void gtavi_clear_mine(gtavi_worker_mem* m, const uint64_t player[2], uint64_t mine[4][2]) {
  gtavi_ped_vehicle(m, player, mine[0]);
  GTAVI_CALL0(m, GET_PLAYERS_LAST_VEHICLE, GTAVI_PLAIN);
  gtavi_ret_handle(m, mine[1]);
  gtavi_clear_trailer(m, mine[0], mine[2]);
  gtavi_clear_trailer(m, mine[1], mine[3]);
}

// The run belongs to the character it started on: same CPed*, handle and generation as at the
// press. A character switch or a load stops it, because the addresses it noted mean nothing
// afterwards.
static int gtavi_clear_same_player(const gtavi_worker_mem* m) {
  const gtavi_played_identity* const p = &m->played_identity;
  return p->coherent && p->generation == m->clr.generation && p->observed.ped == m->clr.player;
}

// Why the run stops now: the character the question was asked for, read again before anybody is
// looked at. Its first tick reads the place too; from then on the run has its own, wider limit.
static int32_t gtavi_clear_stop(gtavi_worker_mem* m) {
  switch (gtavi_still_them(m, &m->clear_asked, !m->clr.begun)) {
    case GTAVI_STILL_THEM:
      return GTAVI_CLEAR_R_NONE;
    case GTAVI_STILL_OTHER:
      return GTAVI_CLEAR_R_CHANGED;
    case GTAVI_STILL_AWAY:
      return GTAVI_CLEAR_R_AWAY;
    case GTAVI_STILL_MOVED:
      return GTAVI_CLEAR_R_MOVED;
    default:
      return GTAVI_CLEAR_R_NO_READING;
  }
}

static void gtavi_clear_start(gtavi_worker_mem* m, int32_t kinds) {
  gtavi_clear_ctl* const c = &m->clr;
  const gtavi_asked* const asked = &m->clear_asked;
  const gtavi_played_identity* const played = &m->played_identity;
  c->result = GTAVI_CLEAR_R_NONE;
  c->removed = c->skipped = c->missed = c->failed = c->people = c->vehicles = 0;
  c->nskip = c->nseated = 0;
  c->look = GTAVI_CLEAR_LOOK_UNKNOWN;
  c->slowest = 0;
  c->tgt[0] = c->tgt[1] = 0;
  c->tgt_ptr = 0;
  c->begun = 0;
  c->player = played->coherent && played->observed.ped == asked->who.ped ? asked->who.ped : 0;
  c->generation = played->generation;
  for (int i = 0; i < 3; ++i) {
    c->at[i] = asked->at[i];
  }
  // The last thing read, so nothing runs in the game between it and the start.
  const int still = gtavi_still_them(m, asked, 1);
  const char* const why = gtavi_still_why(still);
  if (why) {
    gtavi_worker_toast(m, GTAVI_TOAST_WARN, why);
    return;
  }
  if (still != GTAVI_STILL_THEM || !c->player) {
    gtavi_clear_finish(m, GTAVI_CLEAR_R_NO_READING);
    return;
  }
  c->runs++;
  c->kinds = kinds;
  c->state = GTAVI_CLEAR_S_RUNNING;
}

GTAVI_SHARED void gtavi_worker_clear(gtavi_worker_mem* m) {
  gtavi_clear_ctl* const c = &m->clr;
  const int32_t req = c->req;
  c->req = 0;
  if (c->tgt_ptr && c->state == GTAVI_CLEAR_S_IDLE) {
    gtavi_clear_finish(m, GTAVI_CLEAR_R_NO_READING);
    return;
  }
  if (c->state == GTAVI_CLEAR_S_IDLE) {
    gtavi_clear_watch_left(m);
  }
  if (!gtavi_clear_bound(m) || m->release_all) {
    if (c->state == GTAVI_CLEAR_S_RUNNING) {
      gtavi_clear_finish(m, m->release_all ? GTAVI_CLEAR_R_CANCELLED : GTAVI_CLEAR_R_NO_READING);
    }
    return;
  }
  if (req == GTAVI_CLEAR_CANCEL) {
    if (c->state == GTAVI_CLEAR_S_RUNNING) {
      gtavi_clear_finish(m, GTAVI_CLEAR_R_CANCELLED);
    }
    return;
  }
  if (req > 0 && c->state != GTAVI_CLEAR_S_RUNNING) {
    gtavi_clear_start(m, req);
    return;
  }
  if (c->state != GTAVI_CLEAR_S_RUNNING) {
    return;
  }
  if (!gtavi_clear_same_player(m)) {
    gtavi_clear_finish(m, GTAVI_CLEAR_R_CHANGED);
    return;
  }
  const int32_t stop = gtavi_clear_stop(m);
  if (stop) {
    gtavi_clear_finish(m, stop);
    return;
  }
  c->begun = 1;
  if (c->tgt_ptr) {
    gtavi_clear_finish(m, GTAVI_CLEAR_R_NONE);
    return;
  }
  const uint64_t player[2] = {m->played_identity.observed.h[0], m->played_identity.observed.h[1]};
  float p[3];
  if (!gtavi_entity_xyz(m, player, p)) {
    gtavi_clear_finish(m, GTAVI_CLEAR_R_NO_READING);
    return;
  }
  const float dx = p[0] - c->at[0], dy = p[1] - c->at[1];
  if (dx * dx + dy * dy > GTAVI_CLEAR_RADIUS_M * GTAVI_CLEAR_RADIUS_M) {
    gtavi_clear_finish(m, GTAVI_CLEAR_R_MOVED);
    return;
  }
  // A full skip or seated list stops the run too: what it could not record would be met again
  // every tick, and the run would never get past it.
  if (c->removed + c->failed >= GTAVI_CLEAR_MAX || c->nskip >= GTAVI_CLEAR_SKIP_MAX ||
      c->nseated >= GTAVI_CLEAR_SKIP_MAX) {
    gtavi_clear_finish(m, GTAVI_CLEAR_R_CAP);
    return;
  }
  gtavi_veh_pool peds, vehs;
  if (!gtavi_pool_get_at(m->ped_pool_ptr_addr, &peds) ||
      !gtavi_pool_get_at(m->veh_pool_ptr_addr, &vehs) || peds.cap > GTAVI_NP_POOL_CAP_MAX ||
      vehs.cap > GTAVI_NP_POOL_CAP_MAX) {
    gtavi_clear_finish(m, GTAVI_CLEAR_R_NO_READING);
    return;
  }
  uint64_t group[2], mine[4][2];
  gtavi_ped_group(m, player, group);
  gtavi_clear_mine(m, player, mine);
  int spent = GTAVI_CLEAR_COST_TICK, more = 0;
  if ((c->kinds & GTAVI_CLEAR_K_PEOPLE) && gtavi_clear_people(m, &peds, group, &spent, &more)) {
    return;
  }
  if (more) {
    return;  // more to look at next tick
  }
  if ((c->kinds & GTAVI_CLEAR_K_VEHICLES) &&
      gtavi_clear_vehicles(m, &vehs, &peds, group, (const uint64_t (*)[2])mine, &spent, &more)) {
    return;
  }
  if (!more) {
    gtavi_clear_finish(m, GTAVI_CLEAR_R_DONE);  // a whole pass found nothing more to remove
  }
}

GTAVI_SHARED uint32_t gtavi_clear_held(const gtavi_worker_mem* m) {
  return m->clr.tgt_ptr ? GTAVI_HELD2_CLEAR : 0u;
}

void gtavi_clear_request(void* user) {
  gtavi_worker_mem* m = (gtavi_worker_mem*)user;
  if (m && !m->release_all && m->confirm_asked.clear_kinds && !m->clr.tgt_ptr &&
      !gtavi_clear_unavailable(m) && m->clr.state != GTAVI_CLEAR_S_RUNNING) {
    m->clear_asked = m->confirm_asked;
    m->clr.req = m->clear_asked.clear_kinds;
  }
}

void gtavi_clear_cancel(const gtavi_menu_item* it, void* user) {
  (void)it;
  gtavi_worker_mem* m = (gtavi_worker_mem*)user;
  if (m && (m->clr.state == GTAVI_CLEAR_S_RUNNING || m->clr.req > 0)) {
    m->clr.req = GTAVI_CLEAR_CANCEL;
  }
}

const char* gtavi_clear_unavailable(void* user) {
  const gtavi_worker_mem* m = (const gtavi_worker_mem*)user;
  return m && gtavi_clear_bound(m) ? 0 : "Not in this build";
}

void gtavi_clear_op(const gtavi_menu_item* it, gtavi_op_state* out, void* user) {
  (void)it;
  const gtavi_worker_mem* m = (const gtavi_worker_mem*)user;
  gtavi_op_clear(out);
  if (!m) {
    return;
  }
  const gtavi_clear_ctl* const c = &m->clr;
  if (c->req > 0 || c->state == GTAVI_CLEAR_S_RUNNING) {
    out->status = GTAVI_STATUS_PENDING;
    out->text = "Clearing the area";
    out->count = (int32_t)c->removed;
    out->cancel_verb = "Stop";
    return;
  }
  if (c->result == GTAVI_CLEAR_R_NONE || !gtavi_recent(m, c->tick)) {
    return;
  }
  // Protected ones are not misses. A pass that removed nothing had nothing to do: CANCELLED, not
  // DONE. Only a finished pass knows how many it meant to remove (removed + missed + failed); a
  // stop does not.
  const uint32_t missed = c->missed + c->failed;
  const uint32_t kept = c->skipped - c->missed;
  out->count = (int32_t)c->removed;
  out->total = c->result == GTAVI_CLEAR_R_DONE ? (int32_t)(c->removed + missed) : 0;
  switch (c->result) {
    case GTAVI_CLEAR_R_DONE:
      out->status = missed       ? GTAVI_STATUS_PARTIAL
                    : c->removed ? GTAVI_STATUS_DONE
                                 : GTAVI_STATUS_CANCELLED;
      // A people run leaves anyone seated in a vehicle: they go with that vehicle under Vehicles.
      const int seated = c->kinds == GTAVI_CLEAR_K_PEOPLE && c->nseated > 0;
      if (missed) {
        out->text = c->removed ? "Cleared; some did not go (still there)"
                               : "Nothing cleared; some did not go (still there)";
      } else if (!c->removed && !kept) {
        out->text = seated ? "Nobody on foot nearby; people in vehicles go with Vehicles"
                           : "Nothing to clear nearby";
      } else if (!c->removed) {
        out->text = seated ? "Nothing to clear; only protected ones nearby. People in vehicles go "
                             "with Vehicles"
                           : "Nothing to clear; only protected ones nearby";
      } else if (kept) {
        out->text = seated ? "Cleared; protected ones stay. People in vehicles go with Vehicles"
                           : "Cleared; protected ones stay";
      } else {
        out->text = seated ? "Cleared; people in vehicles go with Vehicles" : "Cleared";
      }
      break;
    case GTAVI_CLEAR_R_CAP:
      out->status = GTAVI_STATUS_PARTIAL;
      out->text = "Stopped at the most one press clears; press again for more";
      break;
    case GTAVI_CLEAR_R_CANCELLED:
      out->status = GTAVI_STATUS_CANCELLED;
      out->text = "Stopped; what was cleared stays cleared";
      break;
    case GTAVI_CLEAR_R_MOVED:
      out->status = GTAVI_STATUS_PARTIAL;
      out->text = "Stopped: you moved away";
      break;
    case GTAVI_CLEAR_R_CHANGED:
      out->status = GTAVI_STATUS_PARTIAL;
      out->text = "Stopped: your character changed";
      break;
    case GTAVI_CLEAR_R_AWAY:
      out->status = GTAVI_STATUS_PARTIAL;
      out->text = gtavi_still_why(GTAVI_STILL_AWAY);
      break;
    case GTAVI_CLEAR_R_UNCONFIRMED:
      out->status = GTAVI_STATUS_FAILED;
      out->text = "Release not confirmed";
      break;
    default:
      out->status = GTAVI_STATUS_FAILED;
      out->text = "Could not read the area";
      break;
  }
}

GTAVI_SHARED gtavi_job_phase gtavi_clear_job_state(const gtavi_worker_mem* m) {
  if (m->clr.state == GTAVI_CLEAR_S_RUNNING) {
    return GTAVI_JOB_RUNNING;
  }
  return m->clr.req > 0 ? GTAVI_JOB_WAITING : GTAVI_JOB_IDLE;
}

GTAVI_SHARED void gtavi_world_clear_release(gtavi_worker_mem* m) {
  gtavi_clear_cancel(0, m);  // Clear Area: the run stops; a claimed entity is let go
}
