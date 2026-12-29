// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) RaringM
// Player: the worker's side of god mode, health, invisibility, stamina, breath, ragdoll, Super Jump
// and Focus, and of putting them back on the right character.

#include "menu/core/worker_access.h"
#include "menu/core/worker_internal.h"
#include "menu/features/player/player.h"
#include "menu/features/settings/settings_pages_keep.h"

#pragma weak gtavi_menu_stay_on_bike
#pragma weak gtavi_menu_health_regen
#pragma weak gtavi_menu_readings

// Turn invincibility on (b != 0) or off for handle h, with SET_PLAYER_INVINCIBLE and
// SET_ENTITY_INVINCIBLE (handle in cells 0-1, BOOL in cell 2). Each adds or removes one reason for
// being invincible, so the game's own reasons are not touched.
static int gtavi_god_invincible(gtavi_worker_mem* m, const uint64_t h[2], uint64_t owner,
                               uint32_t owner_id, int b) {
  uint64_t* const holder = gtavi_script_holder(m);
  if (!holder || !gtavi_thread_alive(owner) || gtavi_thread_id(owner) != owner_id ||
      (!GTAVI_NAT(m, SET_PLAYER_INVINCIBLE) && !GTAVI_NAT(m, SET_ENTITY_INVINCIBLE))) {
    return 0;
  }
  const uint64_t current = holder[1];
  m->god_owner_seen = current;
  holder[1] = owner;
  m->god_inv_call.cells_ptr = (uint64_t)(uintptr_t)&m->god_inv_call.args[0];
  m->god_inv_call.ret_ptr = (uint64_t)(uintptr_t)&m->god_inv_call.ret[0];
  m->god_inv_call.argcount = 3;
  m->god_inv_call.reserved = 0;
  m->god_inv_call.args[0] = h[0];
  m->god_inv_call.args[1] = h[1];
  m->god_inv_call.args[2] = (uint64_t)(b ? 1 : 0);
  if (GTAVI_NAT(m, SET_PLAYER_INVINCIBLE)) {
    gtavi_game_call(GTAVI_NAT(m, SET_PLAYER_INVINCIBLE), &m->god_inv_call);
    m->god_owner_pins++;
    m->god_write_count++;
  }
  if (GTAVI_NAT(m, SET_ENTITY_INVINCIBLE)) {
    gtavi_game_call(GTAVI_NAT(m, SET_ENTITY_INVINCIBLE), &m->god_inv_call);
    m->god_owner_pins++;
    m->god_write_count++;
  }
  m->god_last_bool = b ? 1 : 0;
  holder[1] = current;
  return 1;
}

static void gtavi_god_remember_release(gtavi_worker_mem* m, int left) {
  gtavi_god_release* free_slot = 0;
  for (uint32_t i = 0; i < GTAVI_GOD_RELEASE_SLOTS; ++i) {
    gtavi_god_release* const r = &m->god_release[i];
    if (!r->target.ped && !free_slot) {
      free_slot = r;
    }
    if (r->target.ped == m->god_on.ped && r->owner == m->god_on_owner &&
        r->owner_id == m->god_on_owner_id && r->target.h[0] == m->god_on.h[0] &&
        r->target.h[1] == m->god_on.h[1]) {
      free_slot = r;
      break;
    }
  }
  if (!free_slot) {
    m->god_release_overflow = 1;
  } else {
    gtavi_applied_note(&free_slot->target, m->god_on.ped, m->god_on.h);
    free_slot->owner = m->god_on_owner;
    free_slot->owner_id = m->god_on_owner_id;
    free_slot->left = (uint32_t)left;
  }
  if (left || m->god_release_overflow) {
    m->god_release_rehomed = GTAVI_GOD_REHOMED_LEFT;
  } else if (!m->god_release_rehomed) {
    m->god_release_rehomed = 1;
  }
}

static void gtavi_god_retry_releases(gtavi_worker_mem* m) {
  if (!m->god_release_rehomed || !m->god_handle_ok) {
    return;
  }
  int warning = m->god_release_overflow ? GTAVI_GOD_REHOMED_LEFT : 0;
  for (uint32_t i = 0; i < GTAVI_GOD_RELEASE_SLOTS; ++i) {
    gtavi_god_release* const r = &m->god_release[i];
    if (!r->target.ped) {
      continue;
    }
    const uint64_t resolved = (uintptr_t)gtavi_entity_ptr(m, r->target.h);
    if ((resolved == r->target.ped && resolved == m->god_ped_ptr &&
         gtavi_god_invincible(m, r->target.h, r->owner, r->owner_id, 0)) ||
        (resolved != r->target.ped && GTAVI_NAT(m, DOES_ENTITY_EXIST) &&
         !gtavi_entity_exists(m, r->target.h))) {
      r->target.ped = 0;
    } else {
      r->left |= r->target.ped != m->god_ped_ptr;
      if (r->left) {
        warning = GTAVI_GOD_REHOMED_LEFT;
      } else if (!warning) {
        warning = 1;
      }
    }
  }
  m->god_release_rehomed = warning;
}

static void gtavi_god_release_keys(gtavi_worker_mem* m, int left) {
  // Refused on a loaded character, under a new handle: nearly always because the script it was set
  // under has ended with the load, and that script took its reason along. Nothing is owed then.
  const int loaded = left && m->god_on.ped == m->god_ped_ptr;
  if (!gtavi_god_invincible(m, m->god_on.h, m->god_on_owner, m->god_on_owner_id, 0) && !loaded) {
    gtavi_god_remember_release(m, left);
  }
  m->god_applied = 0;
  m->god_on.ped = 0;
}

static void gtavi_god_assert_keys(gtavi_worker_mem* m) {
  if (m->god_applied &&
      gtavi_god_invincible(m, m->god_handle, m->god_on_owner, m->god_on_owner_id, 1)) {
    gtavi_applied_note(&m->god_on, m->god_ped_ptr, m->god_handle);
    return;
  }
  if (m->god_applied) {
    gtavi_god_remember_release(m, 0);
    m->god_applied = 0;
    m->god_on.ped = 0;
  }
  uint64_t* const holder = gtavi_script_holder(m);
  if (holder && gtavi_pin_home(m, holder[1]) &&
      gtavi_god_invincible(m, m->god_handle, m->god_home_thread, m->god_home_id, 1)) {
    m->god_applied = 1;
    m->god_on_owner = m->god_home_thread;
    m->god_on_owner_id = m->god_home_id;
    gtavi_applied_note(&m->god_on, m->god_ped_ptr, m->god_handle);
  }
}

#define GTAVI_HOLD_GOD \
  (&(const gtavi_hold_policy){0x0101u, GTAVI_HOLD_FOLLOW, GTAVI_HOLD_MISSION_LIFT, GTAVI_HOLDS(GTAVI_HELD_GOD)})

// God Mode's tick: publish who is played, then set or release invincibility on them. Runs while God
// Mode is requested, and for the release frame after it is turned off (god_applied).
GTAVI_SHARED void gtavi_worker_god_read(gtavi_worker_mem* m) {
  if (!m->god_requested && !m->god_applied && !m->god_release_rehomed) {
    m->god_identity_ok = 0;
    m->god_handle_ok = 0;  // a round-trip result is never carried past the frame it was made in
    m->god_ped_ptr = 0;
    m->god_ped_type = -1;
    return;
  }
  m->god_ped_ptr = m->played_identity.observed.ped;
  m->god_ped_type = -1;
  m->god_identity_ok = 0;
  if (m->god_ped_ptr) {
    const uint8_t* ped = (const uint8_t*)(uintptr_t)m->god_ped_ptr;
    m->god_ped_type = ped[GTAVI_ENTITY_TYPE_OFFSET];
    m->god_identity_ok = m->god_ped_type == GTAVI_ENTITY_TYPE_PED;
    const float* pos = (const float*)(ped + GTAVI_ENTITY_POS_OFFSET);
    m->god_pos[0] = pos[0];
    m->god_pos[1] = pos[1];
    m->god_pos[2] = pos[2];
    m->god_read_count++;
  }
  m->god_handle[0] = m->played_identity.observed.h[0];
  m->god_handle[1] = m->played_identity.observed.h[1];
  m->god_resolved_ptr = m->played_identity.resolved;
  m->god_handle_ok = (int32_t)m->played_identity.coherent;
  m->god_handle_count += m->entity_resolver && (m->god_handle[0] || m->god_handle[1]);

  // Asserted each frame while on (the game may re-evaluate its reasons), only with a handle that
  // resolves back to the same ped, and released once when turned off.
  if (!m->god_write_enabled) {
    return;
  }
  gtavi_god_retry_releases(m);
  int released = 0;
  int step = gtavi_hold_step(m, GTAVI_HOLD_GOD, &m->god_on, m->god_applied, m->god_requested,
                            1);
  if (gtavi_hold_left_character(step)) {
    // Take the old character's reason off, under the same owner, before the new write.
    if (step == GTAVI_HOLD_RELEASE_LEFT) {
      gtavi_god_release_keys(m, 1);
    }
    m->god_applied = 0;
    m->god_on.ped = 0;
    released = 1;
    step = gtavi_hold_step(m, GTAVI_HOLD_GOD, &m->god_on, 0, m->god_requested, 1);
  }
  if ((step == GTAVI_HOLD_APPLY || step == GTAVI_HOLD_REFRESH) && m->god_handle_ok) {
    gtavi_god_assert_keys(m);
  } else if (step == GTAVI_HOLD_RELEASE) {
    gtavi_god_release_keys(m, 0);
    released = 1;
  }
  if (released && !m->god_applied) {
    m->god_home_release_pending = 1;
    gtavi_home_finish_release(m);
  }
}

// --- Invisible. ---

// A handle that has worked has ended for good, as after loading a save, only when it names nobody
// (`named`, as just read) and the game does not know its entity. Either alone can be a reading that
// failed.
static int gtavi_handle_ended(gtavi_worker_mem* m, uint64_t named, const uint64_t h[2]) {
  return !named && GTAVI_NAT(m, DOES_ENTITY_EXIST) && !gtavi_entity_exists(m, h);
}

// When a restore may go out, and to whom. The only proof is that the recorded handle names the
// recorded CPed*, or that a loaded character took its place (gtavi_follow_loaded: `h` is then
// theirs). The character is gone only when that handle has ended and somebody else is played. In
// every other case the restore stays owed. A handle kept in `seen` (gtavi_owned_note) that still
// names the recorded CPed* means the character may be alive under it, so they do not count as gone.
GTAVI_SHARED int gtavi_owned_release_to(gtavi_worker_mem* m, uint64_t ped, uint64_t h[2],
                                        const uint64_t seen[2], uint32_t row, uint32_t* rehandled) {
  if (!m->entity_resolver) {
    return GTAVI_OWNED_OWED;  // nothing can be verified
  }
  const gtavi_applied_ped* played = &m->played_identity.observed;
  const int ready = gtavi_played_ready(m);
  const uint64_t named = (uintptr_t)gtavi_entity_ptr(m, h);
  if (named == ped) {
    m->left_releases += played->ped != ped;
    return GTAVI_OWNED_SEND;
  }
  const int ended = gtavi_handle_ended(m, named, h);
  if (ended && gtavi_follow_loaded(m, ped, h)) {
    return GTAVI_OWNED_SEND;
  }
  // Seen under a second handle: gone only when that one has ended too.
  if (rehandled && *rehandled &&
      !gtavi_handle_ended(m, (uintptr_t)gtavi_entity_ptr(m, seen), seen)) {
    return GTAVI_OWNED_OWED;
  }
  // A retained handle can prove a change even while someone else is played. Equal to h it adds
  // nothing but a second read of the same handle, which must not outvote the first.
  if ((seen[0] || seen[1]) && (seen[0] != h[0] || seen[1] != h[1]) &&
      (uintptr_t)gtavi_entity_ptr(m, seen) == ped) {
    if (rehandled) {
      *rehandled = 1;
    }
    return GTAVI_OWNED_OWED;
  }
  if (!ready || !ended) {
    return GTAVI_OWNED_OWED;
  }
  m->left_misses++;
  m->left_miss_row = row;
  return GTAVI_OWNED_GONE;
}

// Every tick while a restore is owed, even when the tick cannot tell who is played: if a sampled
// handle differs from the recorded one but leads to the recorded CPed*, it is kept. This only stops
// a restore from being given up; writes still need the recorded identity.
GTAVI_SHARED int gtavi_owned_note(gtavi_worker_mem* m, uint64_t ped, const uint64_t h[2],
                                  uint64_t seen[2]) {
  const gtavi_played_identity* played = &m->played_identity;
  const uint64_t* o = played->observed.h;
  if (ped && played->resolved == ped && (o[0] != h[0] || o[1] != h[1])) {
    seen[0] = o[0];
    seen[1] = o[1];
    return 1;
  }
  return 0;
}

// Shows the hidden character again, only through a handle that still names it. 0 = owed.
static int gtavi_invis_release(gtavi_worker_mem* m) {
  if (m->invis_restore) {
    const int to =
        gtavi_owned_release_to(m, m->invis_ped, m->invis_handle, m->invis_seen, 0x0110u, 0);
    if (to == GTAVI_OWNED_OWED) {
      m->invis_owed = 1;
      return 0;
    }
    if (to == GTAVI_OWNED_SEND) {
      GTAVI_ECALL1(m, SET_ENTITY_VISIBLE, m->invis_handle, GTAVI_PINNED,
                   1);  // same owner as the hide
      m->invis_calls++;
    }
  }
  m->invis_applied = 0;
  m->invis_restore = 0;
  m->invis_owed = 0;
  m->invis_ped = 0;
  m->invis_seen[0] = m->invis_seen[1] = 0;
  return 1;
}

// Returning with the toggle still on resumes the effect instead of restoring the character.
static void character_restore_help(gtavi_op_state* out, int on) {
  out->text = on ? "Turn this off, then play as your previous character. Restore waits for "
                   "verification."
                 : "Restore pending. Play as your previous character so the menu can verify "
                   "their identity.";
}

void gtavi_owed_restore_op(const gtavi_menu_item* it, gtavi_op_state* out, void* user) {
  const gtavi_worker_mem* m = user;
  if (!m || !it) {
    return;
  }
  const int nc = it->id == 0x0112u;
  if (nc ? m->nc_held && m->nc_result == GTAVI_NC_R_UNRESOLVED : m->invis_owed) {
    const int on = nc ? m->nc_requested : m->invis_requested;
    out->status = GTAVI_STATUS_WAITING;
    if (m->core.state.wheel) {
      character_restore_help(out, on);
      return;
    }
    out->text = on ? (nc ? "Your previous character is still held. Turn No-Clip off, then play "
                           "as them again. The restore waits until they are verified."
                         : "Your previous character is still hidden. Turn Invisible off, then "
                           "play as them again. The restore waits until they are verified.")
                   : "Restore pending for your previous character. Play as them again. It is "
                     "sent once they are verified.";
  }
}

GTAVI_SHARED void gtavi_worker_invisible(gtavi_worker_mem* m) {
  if (m->invis_applied) {
    gtavi_owned_note(m, m->invis_ped, m->invis_handle, m->invis_seen);
  }
  if (!GTAVI_NAT(m, SET_ENTITY_VISIBLE) || !GTAVI_NAT(m, IS_ENTITY_VISIBLE)) {
    return;
  }
  const int ready = m->entity_resolver && gtavi_played_ready(m);
  if (m->invis_applied &&
      (!m->invis_requested || (ready && !gtavi_played_is(m, m->invis_ped, m->invis_handle))) &&
      !gtavi_invis_release(m)) {
    return;  // owed: the played character is not hidden meanwhile
  }
  if (!m->invis_requested || !ready) {
    return;
  }
  const uint64_t* const h = m->played_identity.observed.h;
  m->invis_owed = 0;  // past the release check: anything applied is on the played character
  if (!m->invis_applied) {
    m->invis_restore = 0;
    m->invis_ped = m->played_identity.observed.ped;
    m->invis_handle[0] = h[0];
    m->invis_handle[1] = h[1];
    m->invis_seen[0] = m->invis_seen[1] = 0;
    m->invis_applied = 1;
    m->invis_frames = 0;
  }
  // Hidden by another script: that is left alone, and asked every update in case it ends.
  if (gtavi_home_ready(m) && (m->invis_frames++ % GTAVI_INVIS_PERIOD == 0 || !m->invis_restore)) {
    m->invis_restore =
        m->invis_restore || gtavi_ret_bool(GTAVI_ECALL0(m, IS_ENTITY_VISIBLE, h, GTAVI_PLAIN));
    if (m->invis_restore) {
      GTAVI_ECALL1(m, SET_ENTITY_VISIBLE, h, GTAVI_PINNED, 0);
      m->invis_calls++;
    }
  }
}

// A direct notice or a new request for the same action ends the old follow-up. The wheel
// arms a new one only after the action callback returns.
static GTAVI_OUTLINE void self_wheel_end(gtavi_worker_mem* m, uint32_t id) {
  if (m->core.wheel_follow.it && m->core.wheel_follow.it->id == id) {
    m->core.wheel_follow.it = 0;
  }
}

void gtavi_feature_heal(int row, int32_t value, void* user) {
  (void)row;
  (void)value;
  if (user) {
    self_wheel_end(user, 0x0104u);
    ((gtavi_worker_mem*)user)->self_request |= GTAVI_SELF_REQ_HEAL;
  }
}

void gtavi_feature_refill_armour(int row, int32_t value, void* user) {
  (void)row;
  (void)value;
  if (user) {
    self_wheel_end(user, 0x0106u);
    ((gtavi_worker_mem*)user)->self_request |= GTAVI_SELF_REQ_ARMOUR;
  }
}

void gtavi_feature_stay_on_bike(int row, int32_t value, void* user) {
  (void)row;
  gtavi_worker_mem* m = (gtavi_worker_mem*)user;
  if (!m || (m->release_all && value)) {
    return;
  }
  m->bike_requested = value ? 1 : 0;
  int32_t* const menu = &gtavi_menu_stay_on_bike;
  if (menu && !value) {
    *menu = 0;  // the worker's own drops put the row back to Off
  }
}

void gtavi_stay_on_bike_op(const gtavi_menu_item* it, gtavi_op_state* out, void* user) {
  (void)it;
  const gtavi_worker_mem* m = (const gtavi_worker_mem*)user;
  gtavi_op_set(out, GTAVI_STATUS_NONE, 0);
  if (!m) {
    return;
  }
  if (m->bike_owed) {
    out->status = GTAVI_STATUS_WAITING;
    if (m->bike_requested || m->core.state.wheel) {
      character_restore_help(out, m->bike_requested);
      return;
    }
    out->text =
        "Restore pending for your previous character. Play as them again. It is sent "
        "once they are verified.";
    return;
  }
  if (m->bike_requested && !m->bike_applied) {
    out->status = GTAVI_STATUS_PENDING;  // waits for the player's character
    return;
  }
  if (m->bike_requested || (m->bike_result != GTAVI_BIKE_R_UNAVAILABLE &&
                            m->self_frames - m->bike_result_frame > GTAVI_RUN_RESULT_FRAMES)) {
    return;
  }
  switch (m->bike_result) {
    case GTAVI_BIKE_R_RELEASED:
      out->status = GTAVI_STATUS_DONE;
      out->text = "Back to the game's own setting";
      break;
    case GTAVI_BIKE_R_CHANGED:
      out->status = GTAVI_STATUS_CANCELLED;
      out->text = "Character changed";
      break;
    case GTAVI_BIKE_R_UNAVAILABLE:
      out->status = GTAVI_STATUS_FAILED;
      out->text = "Not in this build";
      break;
    default:
      break;
  }
}

void gtavi_feature_health_regen(int row, int32_t value, void* user) {
  (void)row;
  gtavi_worker_mem* m = (gtavi_worker_mem*)user;
  if (!m || (m->release_all && value)) {
    return;
  }
  m->regen_requested = value > 0 && value < GTAVI_REGEN_RATES ? value : 0;
  int32_t* const menu = &gtavi_menu_health_regen;
  if (menu && !m->regen_requested) {
    *menu = 0;  // the worker's own drops put the row back to Normal
  }
}

void gtavi_health_regen_op(const gtavi_menu_item* it, gtavi_op_state* out, void* user) {
  (void)it;
  const gtavi_worker_mem* m = (const gtavi_worker_mem*)user;
  gtavi_op_set(out, GTAVI_STATUS_NONE, 0);
  if (!m) {
    return;
  }
  out->text = gtavi_hold_wait_text(m, GTAVI_HOLDS2(GTAVI_HELD2_REGEN), m->regen_requested);
  if (out->text) {
    out->status = GTAVI_STATUS_WAITING;
    return;
  }
  if (m->regen_requested && m->regen_applied != m->regen_requested) {
    out->status = GTAVI_STATUS_PENDING;
    return;
  }
  if (m->regen_requested || m->self_frames - m->regen_result_frame > GTAVI_RUN_RESULT_FRAMES) {
    return;
  }
  if (m->regen_result == GTAVI_REGEN_R_RELEASED) {
    out->status = GTAVI_STATUS_DONE;
    out->text = "Back to the normal rate";
  } else if (m->regen_result == GTAVI_REGEN_R_UNAVAILABLE) {
    out->status = GTAVI_STATUS_FAILED;
    out->text = "Not in this build";
  }
}

static int32_t gtavi_heal_state(gtavi_worker_mem* m, const uint64_t h[2]) {
  m->heal_last_state = gtavi_ret_i32(GTAVI_ECALL0(m, HEAL_STATE, h, GTAVI_PLAIN));
  return m->heal_last_state;
}

GTAVI_SHARED void gtavi_health_set(gtavi_worker_mem* m, int s, int32_t hp) {
  m->world_call.args[2] = (uint64_t)(uint32_t)hp;
  m->world_call.args[3] = 0;  // source entity (empty)
  m->world_call.args[4] = 0;
  m->world_call.args[5] = 1;  // the stock heal idiom's trailing 1, 1
  m->world_call.args[6] = 1;
  gtavi_send(m, s, GTAVI_N_SET_ENTITY_HEALTH, 7, GTAVI_PLAIN);
}

// A transient state allows one immediate attempt. While waiting, health may recover without
// another write. Settle that request before it can heal a later, unrelated injury.
static int32_t gtavi_heal_step(gtavi_worker_mem* m, const uint64_t h[2], int first) {
  const gtavi_played_identity* played = &m->played_identity;
  if (played->observed.ped != gtavi_player_ped_ptr(m) || !gtavi_same_veh(played->observed.h, h) ||
      (m->entity_resolver && !played->coherent)) {
    return GTAVI_SELF_R_NOT_READY;
  }
  if (!GTAVI_NAT(m, SET_ENTITY_HEALTH) || !GTAVI_NAT(m, GET_ENTITY_HEALTH) ||
      !GTAVI_NAT(m, GET_PED_MAX_HEALTH) || !GTAVI_NAT(m, HEAL_STATE)) {
    return GTAVI_SELF_R_UNBOUND;
  }
  const int32_t state = gtavi_heal_state(m, h);
  if (state == GTAVI_HEAL_STATE_DOWNED) {
    return GTAVI_SELF_R_NOT_HEALABLE;
  }
  const int32_t hp = gtavi_ret_i32(GTAVI_ECALL0(m, GET_ENTITY_HEALTH, h, GTAVI_PLAIN));
  if (hp <= 0) {
    return GTAVI_SELF_R_DEAD;  // never try to revive
  }
  const int32_t max = gtavi_ret_i32(GTAVI_ECALL0(m, GET_PED_MAX_HEALTH, h, GTAVI_PLAIN));
  if (max <= 0) {
    return GTAVI_SELF_R_NOT_READY;
  }
  if (!first) {
    m->heal_hp_checked = hp;
    if (m->heal_check) {
      m->heal_check = 0;
      if (hp >= max) {
        m->heal_transient_held++;
      } else {
        m->heal_transient_lost++;
      }
    }
    if (hp >= max) {
      return GTAVI_SELF_R_DONE;
    }
    if (state) {
      return m->heal_wait_frames < GTAVI_HEAL_WAIT_FRAMES ? GTAVI_SELF_R_HEAL_QUEUED
                                                          : GTAVI_SELF_R_HEAL_SHORT;
    }
    m->heal_waited_frames = m->heal_wait_frames;
  }
  m->heal_last_max = max;
  m->heal_hp_before = m->heal_hp_after = hp;
  if (hp >= max) {
    return GTAVI_SELF_R_DONE;
  }
  m->world_call.args[0] = h[0];
  m->world_call.args[1] = h[1];
  gtavi_health_set(m, GTAVI_SEND_OWN, max);
  m->heal_count++;
  m->heal_wrote = 1;
  m->heal_hp_after = gtavi_ret_i32(GTAVI_ECALL0(m, GET_ENTITY_HEALTH, h, GTAVI_PLAIN));
  if (m->heal_hp_after <= 0) {
    return GTAVI_SELF_R_DEAD;
  }
  if (!state) {
    return m->heal_hp_after >= max ? GTAVI_SELF_R_DONE : GTAVI_SELF_R_HEAL_SHORT;
  }
  m->heal_check = m->heal_hp_after >= max;
  m->heal_transient_lost += !m->heal_check;
  m->heal_pending = 1;
  m->heal_ped = played->observed.ped;
  m->heal_handle[0] = h[0];
  m->heal_handle[1] = h[1];
  m->heal_wait_frames = 0;
  return GTAVI_SELF_R_HEAL_QUEUED;
}

static const char* gtavi_heal_done(const gtavi_worker_mem* m) {
  return m->heal_wrote ? "Health restored" : "Health was already full";
}

static void gtavi_heal_notice(gtavi_worker_mem* m, int32_t result) {
  if (result == GTAVI_SELF_R_DONE) {
    gtavi_worker_toast(m, m->heal_wrote ? GTAVI_TOAST_SUCCESS : GTAVI_TOAST_INFO,
                       gtavi_heal_done(m));
  } else if (result == GTAVI_SELF_R_HEAL_SHORT) {
    gtavi_worker_toast(m, GTAVI_TOAST_WARN, "Health is below full");
  } else if (result == GTAVI_SELF_R_NOT_HEALABLE) {
    gtavi_worker_toast(m, GTAVI_TOAST_ERROR, "Healing was not allowed");
  } else if (result == GTAVI_SELF_R_DEAD) {
    gtavi_worker_toast(m, GTAVI_TOAST_ERROR, "Cannot heal while dead");
  } else {
    return;
  }
  self_wheel_end(m, 0x0104u);
}

// Ends the running heal (queued or being checked): nothing of it is left to fire or read.
static void gtavi_heal_end(gtavi_worker_mem* m) {
  m->heal_pending = 0;
  m->heal_check = 0;
  m->heal_ped = 0;
  m->heal_handle[0] = m->heal_handle[1] = 0;
}

static int self_action_slot(uint32_t action) {
  return action && action < (1u << GTAVI_SELF_RESULT_SLOTS) && !(action & (action - 1u))
             ? __builtin_ctz(action)
             : -1;
}

static void gtavi_self_report(gtavi_worker_mem* m, uint32_t action, int32_t result) {
  const int slot = self_action_slot(action);
  if (slot < 0) {
    return;
  }
  m->self_outcomes[slot].result = result;
  m->self_outcomes[slot].tick = m->tick_count ? m->tick_count : 1u;
}

static void self_legacy_report(gtavi_worker_mem* m, int32_t result) {
  m->self_result = result;
  m->self_result_tick = m->tick_count;
}

static void self_delayed_heal_report(gtavi_worker_mem* m, int32_t result) {
  gtavi_self_report(m, GTAVI_SELF_REQ_HEAL, result);
  self_legacy_report(m, result);
}

GTAVI_SHARED int32_t gtavi_self_outcome(const gtavi_worker_mem* m, uint32_t action) {
  const int slot = self_action_slot(action);
  return m && slot >= 0 && gtavi_recent(m, m->self_outcomes[slot].tick)
             ? m->self_outcomes[slot].result
             : GTAVI_SELF_R_NONE;
}

GTAVI_SHARED void gtavi_heal_job_stop(gtavi_worker_mem* m) {
  const gtavi_job_phase phase = gtavi_heal_job_state(m);
  m->self_request &= ~GTAVI_SELF_REQ_HEAL;
  if (phase == GTAVI_JOB_IDLE || (m->release_all && phase == GTAVI_JOB_WAITING)) {
    return;
  }
  const int checking = m->heal_check;
  gtavi_heal_end(m);
  self_wheel_end(m, 0x0104u);
  if (!m->release_all) {
    m->self_last_req = GTAVI_SELF_REQ_HEAL;
    gtavi_worker_toast(m, GTAVI_TOAST_INFO, checking ? "Heal check stopped" : "Heal stopped");
  }
  self_delayed_heal_report(m, GTAVI_SELF_R_CANCELLED);
}

// A loading gap alone is not a replacement. Compare both handle cells as soon as they return.
GTAVI_SHARED void gtavi_worker_heal_pending(gtavi_worker_mem* m) {
  if (!m->heal_pending) {
    return;
  }
  if (m->self_request & GTAVI_SELF_REQ_HEAL) {
    gtavi_heal_end(m);  // the new press replaces this attempt, even on a poll tick
    return;
  }
  const gtavi_applied_ped* p = &m->played_identity.observed;
  if (p->ped &&
      (p->ped != m->heal_ped || ((p->h[0] || p->h[1]) && !gtavi_same_veh(p->h, m->heal_handle)))) {
    const int healed = m->heal_check;  // the write read full; only its check is cut short
    gtavi_heal_end(m);
    self_wheel_end(m, 0x0104u);
    self_delayed_heal_report(m, GTAVI_SELF_R_CANCELLED);
    gtavi_worker_toast(m, GTAVI_TOAST_INFO,
                       healed ? "Healed, then the character changed before the check"
                              : "Heal canceled: character changed");
    return;
  }
  m->heal_wait_frames++;
  if (m->heal_wait_frames < GTAVI_HEAL_WAIT_FRAMES &&
      (m->heal_wait_frames % GTAVI_HEAL_POLL_PERIOD ||
       (m->heal_check && m->heal_wait_frames < GTAVI_HEAL_CHECK_FRAMES))) {
    return;
  }
  uint64_t h[2];
  if (!p->ped || !gtavi_player_handle(m, h)) {
    if (m->heal_wait_frames < GTAVI_HEAL_WAIT_FRAMES) {
      return;
    }
    gtavi_heal_end(m);
    self_delayed_heal_report(m, GTAVI_SELF_R_NOT_READY);
    return;
  }
  const int32_t result = gtavi_heal_step(m, h, 0);
  if (result != GTAVI_SELF_R_HEAL_QUEUED) {
    gtavi_heal_end(m);
    self_delayed_heal_report(m, result);
    gtavi_heal_notice(m, result);
  }
}

// One tick can service several self actions. Each reports its own result.
GTAVI_SHARED void gtavi_worker_self(gtavi_worker_mem* m) {
  const uint32_t req = m->self_request;
  if (!req) {
    return;
  }
  m->self_request = 0;
  m->self_last_req = req;
  uint64_t h[2];
  if (!gtavi_player_ped_ptr(m) || !gtavi_player_handle(m, h)) {
    for (uint32_t action = 1u; action < (1u << GTAVI_SELF_RESULT_SLOTS); action <<= 1) {
      if (req & action) {
        gtavi_self_report(m, action, GTAVI_SELF_R_NOT_READY);
      }
    }
    if (req & GTAVI_SELF_REQ_CLEAR_WANTED) {
      gtavi_full_clear_wanted(m, 0);
    }
    self_legacy_report(m, GTAVI_SELF_R_NOT_READY);
    return;
  }
  // The existing readout pairs a batch result with the mask. Heal's result takes precedence.
  int32_t legacy_result = GTAVI_SELF_R_DONE;
  if (req & GTAVI_SELF_REQ_HEAL) {
    m->heal_wrote = 0;
    m->heal_waited_frames = 0;
    legacy_result = gtavi_heal_step(m, h, 1);
    gtavi_self_report(m, GTAVI_SELF_REQ_HEAL, legacy_result);
    gtavi_heal_notice(m, legacy_result);
  }
  if (req & GTAVI_SELF_REQ_ARMOUR) {
    self_wheel_end(m, 0x0106u);
  }
  if ((req & GTAVI_SELF_REQ_ARMOUR) && GTAVI_NAT(m, ARMOUR_CAPACITY) &&
      GTAVI_NAT(m, SET_ARMOUR_SLOT)) {
    // The stock pattern: read each slot's capacity, write it back to the slot.
    m->armour_slots_set = 0;
    for (uint64_t slot = 0; slot < 6; ++slot) {
      const uint32_t cap = (uint32_t)GTAVI_ECALL1(m, ARMOUR_CAPACITY, h, GTAVI_PLAIN, slot);
      if (bits_f32(cap) > 0.0f) {
        GTAVI_ECALL2(m, SET_ARMOUR_SLOT, h, GTAVI_PLAIN, cap, slot);
        m->armour_slots_set++;
        m->armour_count++;
      }
    }
    const int32_t result = m->armour_slots_set ? GTAVI_SELF_R_DONE : GTAVI_SELF_R_NO_ARMOUR;
    gtavi_self_report(m, GTAVI_SELF_REQ_ARMOUR, result);
    if (legacy_result == GTAVI_SELF_R_DONE) {
      legacy_result = result;
    }
    if (m->armour_slots_set) {
      gtavi_worker_toast(m, GTAVI_TOAST_SUCCESS, "Armor refill sent");
    } else {
      gtavi_worker_toast(m, GTAVI_TOAST_WARN, "No armor to refill");
    }
  } else if (req & GTAVI_SELF_REQ_ARMOUR) {
    gtavi_self_report(m, GTAVI_SELF_REQ_ARMOUR, GTAVI_SELF_R_UNBOUND);
    gtavi_worker_toast(m, GTAVI_TOAST_WARN, "Not in this build");
  }
  if (req & GTAVI_SELF_REQ_CLEAN) {
    GTAVI_ECALL0(m, CLEAR_PED_BLOOD_DAMAGE, h, GTAVI_PLAIN);
    GTAVI_ECALL0(m, CLEAR_PED_WETNESS, h, GTAVI_PLAIN);
    m->clean_count++;
    gtavi_self_report(m, GTAVI_SELF_REQ_CLEAN, GTAVI_SELF_R_DONE);
    gtavi_worker_toast(m, GTAVI_TOAST_SUCCESS, "Cleanup sent");
  }
  if (req & GTAVI_SELF_REQ_CLEAR_WANTED) {
    gtavi_self_report(m, GTAVI_SELF_REQ_CLEAR_WANTED, GTAVI_SELF_R_NONE);
    gtavi_full_clear_wanted(m, h);
  }
  self_legacy_report(m, legacy_result);
}

// Row state for Heal: pending while a queued heal waits; failed briefly after a refusal (downed,
// dead, timed out or not ready), or cancelled when the check was stopped.
int gtavi_status_heal(void* user) {
  const gtavi_worker_mem* m = (const gtavi_worker_mem*)user;
  if (!m) {
    return GTAVI_STATUS_NONE;
  }
  if (m->heal_pending || (m->self_request & GTAVI_SELF_REQ_HEAL)) {
    return GTAVI_STATUS_PENDING;
  }
  switch (gtavi_self_outcome(m, GTAVI_SELF_REQ_HEAL)) {
    case GTAVI_SELF_R_DONE:
      return GTAVI_STATUS_DONE;  // health read full after the write (at once or after the wait)
    case GTAVI_SELF_R_HEAL_SHORT:
      return GTAVI_STATUS_PARTIAL;
    case GTAVI_SELF_R_NOT_READY:
    case GTAVI_SELF_R_UNBOUND:
    case GTAVI_SELF_R_DEAD:
    case GTAVI_SELF_R_NOT_HEALABLE:
      return GTAVI_STATUS_FAILED;
    case GTAVI_SELF_R_CANCELLED:
      return GTAVI_STATUS_CANCELLED;
    default:
      return GTAVI_STATUS_NONE;
  }
}

void gtavi_op_heal(const gtavi_menu_item* it, gtavi_op_state* out, void* user) {
  (void)it;
  const gtavi_worker_mem* m = (const gtavi_worker_mem*)user;
  gtavi_op_set(out, gtavi_status_heal(user), 0);
  if (!m) {
    return;
  }
  if (out->status == GTAVI_STATUS_PENDING) {
    // The game holds its own heal state for about 12-15 s (360 frames) after damage.
    out->text = m->heal_check     ? "Healed: checking it held"
                : m->heal_pending ? "Waiting for the game's damage cooldown"
                                  : 0;
  } else if (out->status == GTAVI_STATUS_DONE) {
    out->text = gtavi_heal_done(m);
  } else if (out->status == GTAVI_STATUS_PARTIAL) {
    out->text = "Health is below full";
  } else if (out->status == GTAVI_STATUS_CANCELLED) {
    out->text = "Canceled";
  } else if (out->status == GTAVI_STATUS_FAILED) {
    switch (gtavi_self_outcome(m, GTAVI_SELF_REQ_HEAL)) {
      case GTAVI_SELF_R_UNBOUND:
        out->text = "Not in this build";
        break;
      case GTAVI_SELF_R_DEAD:
        out->text = "Cannot heal while dead";
        break;
      case GTAVI_SELF_R_NOT_HEALABLE:
        out->text = "Healing was not allowed";
        break;
      default:
        out->text = "Could not check your health";
        break;
    }
  }
}

// Row state for Refill Armor: failed briefly when there was nothing to refill or no player.
int gtavi_status_armour(void* user) {
  const gtavi_worker_mem* m = (const gtavi_worker_mem*)user;
  if (m && (m->self_request & GTAVI_SELF_REQ_ARMOUR)) {
    return GTAVI_STATUS_PENDING;
  }
  const int32_t result = gtavi_self_outcome(m, GTAVI_SELF_REQ_ARMOUR);
  return result == GTAVI_SELF_R_NO_ARMOUR || result == GTAVI_SELF_R_NOT_READY ||
                 result == GTAVI_SELF_R_UNBOUND
             ? GTAVI_STATUS_FAILED
             : GTAVI_STATUS_NONE;
}

void gtavi_clean_player_op(const gtavi_menu_item* it, gtavi_op_state* out, void* user) {
  (void)it;
  const gtavi_worker_mem* m = (const gtavi_worker_mem*)user;
  if (m && (m->self_request & GTAVI_SELF_REQ_CLEAN)) {
    gtavi_op_set(out, GTAVI_STATUS_PENDING, 0);
    return;
  }
  switch (gtavi_self_outcome(m, GTAVI_SELF_REQ_CLEAN)) {
    case GTAVI_SELF_R_NOT_READY:
      gtavi_op_set(out, GTAVI_STATUS_FAILED, "Waiting for your character");
      break;
    case GTAVI_SELF_R_DONE:
      gtavi_op_set(out, GTAVI_STATUS_DONE, "Cleanup sent");
      break;
    default:
      gtavi_op_set(out, GTAVI_STATUS_NONE, 0);
      break;
  }
}

static void gtavi_bike_result(gtavi_worker_mem* m, int32_t result) {
  m->bike_result = result;
  m->bike_result_frame = m->self_frames;
}

// The coherent sample requires a bound resolver and the handle naming the played CPed*.
// Who can receive the reset: gtavi_owned_release_to.
static void gtavi_worker_bike(gtavi_worker_mem* m) {
  if (m->bike_applied && gtavi_owned_note(m, m->bike_cped, m->bike_ped, m->bike_seen)) {
    m->bike_rehandled = 1;
  }
  if (!GTAVI_NAT(m, SET_PED_CAN_BE_KNOCKED_OFF_VEHICLE)) {
    if (m->bike_requested) {
      gtavi_feature_stay_on_bike(0, 0, m);
      gtavi_bike_result(m, GTAVI_BIKE_R_UNAVAILABLE);
    }
    return;
  }
  const int ready = m->played_identity.coherent;
  if (m->bike_applied &&
      (!m->bike_requested || (ready && !gtavi_played_is(m, m->bike_cped, m->bike_ped)))) {
    const int to = gtavi_owned_release_to(m, m->bike_cped, m->bike_ped, m->bike_seen, 0x0123u,
                                          &m->bike_rehandled);
    m->bike_owed = to == GTAVI_OWNED_OWED;
    if (m->bike_owed) {
      return;
    }
    if (to == GTAVI_OWNED_SEND) {
      GTAVI_ECALL1(m, SET_PED_CAN_BE_KNOCKED_OFF_VEHICLE, m->bike_ped, GTAVI_PLAIN,
                   GTAVI_BIKE_MODE_DEFAULT);
      m->bike_clears++;
    }
    m->bike_rehandled = 0;
    m->bike_applied = 0;
    if (!m->bike_requested) {
      gtavi_bike_result(m, to == GTAVI_OWNED_SEND ? GTAVI_BIKE_R_RELEASED : GTAVI_BIKE_R_CHANGED);
      return;
    }
    // Another character with the row on: the request is the player's, so it is set below.
  }
  if (!m->bike_requested || !ready) {
    return;
  }
  m->bike_owed = 0;  // past the release check: anything applied is on the played character
  const uint64_t* const h = m->played_identity.observed.h;
  uint64_t v[2] = {0, 0};
  const int in_veh = gtavi_player_using(m, v) && (v[0] || v[1]);
  if (!m->bike_applied || (in_veh && !gtavi_same_veh(v, m->bike_veh))) {
    GTAVI_ECALL1(m, SET_PED_CAN_BE_KNOCKED_OFF_VEHICLE, h, GTAVI_PLAIN, GTAVI_BIKE_MODE_NEVER);
    m->bike_sets++;
    if (!m->bike_applied) {
      gtavi_bike_result(m, GTAVI_BIKE_R_ON);
    }
    m->bike_applied = 1;
    m->bike_cped = m->played_identity.observed.ped;
    m->bike_ped[0] = h[0];
    m->bike_ped[1] = h[1];
  }
  m->bike_veh[0] = in_veh ? v[0] : 0;  // on foot: the next vehicle sends it again
  m->bike_veh[1] = in_veh ? v[1] : 0;
}

const float gtavi_regen_rates[GTAVI_REGEN_RATES] = {1.0f, 2.0f, 5.0f, 10.0f};

static void gtavi_regen_result(gtavi_worker_mem* m, int32_t result) {
  m->regen_result = result;
  m->regen_result_frame = m->self_frames;
}

// The played character's rate. A rate is sent only with that character's handle in hand, so the
// record of where it went can always take the release. 0 = nothing sent.
static void gtavi_regen_send(gtavi_worker_mem* m, int32_t index) {
  if (!index && m->hold_sample_state != GTAVI_HOLD_SAMPLE_READY) {
    GTAVI_ECALL1(m, SET_HEALTH_RECHARGE_MULTIPLIER, m->regen_on.h, GTAVI_PLAIN, f32_bits(1.0f));
  } else {
    const int32_t player = gtavi_ret_i32(GTAVI_CALL0(m, GET_PLAYER_INDEX, GTAVI_PLAIN));
    GTAVI_CALL2(m, SET_PLAYER_HEALTH_RECHARGE_MULTIPLIER, GTAVI_PLAIN, (uint64_t)(uint32_t)player,
                f32_bits(gtavi_regen_rates[index]));
  }
  if (index) {
    m->regen_sets++;
    gtavi_applied_note(&m->regen_on, m->played_identity.observed.ped, m->played_identity.observed.h);
  } else {
    m->regen_resets++;
    gtavi_applied_note(&m->regen_on, 0, (const uint64_t[2]){0, 0});
  }
  m->regen_applied = index;
  m->regen_ped = m->regen_on.ped;
}

#define GTAVI_HOLD_REGEN \
  (&(const gtavi_hold_policy){0x0124u, GTAVI_HOLD_FOLLOW, GTAVI_HOLD_MISSION_LIFT, GTAVI_HOLDS2(GTAVI_HELD2_REGEN)})

// Health Regeneration (contract in player.h). Sent once per change, and once more when the
// player leaves a mission inventory, where the game writes 1.0.
static void gtavi_worker_regen(gtavi_worker_mem* m) {
  if (!GTAVI_NAT(m, SET_PLAYER_HEALTH_RECHARGE_MULTIPLIER) || !GTAVI_NAT(m, GET_PLAYER_INDEX) ||
      !GTAVI_NAT(m, SET_HEALTH_RECHARGE_MULTIPLIER)) {
    if (m->regen_requested) {
      gtavi_feature_health_regen(0, 0, m);
      gtavi_regen_result(m, GTAVI_REGEN_R_UNAVAILABLE);
    }
    return;
  }
  int resend = 0;
  if (m->hold_sample_state == GTAVI_HOLD_SAMPLE_READY && m->played_identity.observed.ped) {
    const int in_mission = gtavi_player_in_mission_inventory(m);
    resend = m->regen_in_mission && !in_mission;
    m->regen_in_mission = in_mission ? 1u : 0u;
  }
  const int want = m->regen_requested && !m->release_all;
  const int due = m->regen_applied != m->regen_requested || resend;
  int step = gtavi_hold_step(m, GTAVI_HOLD_REGEN, &m->regen_on, m->regen_applied, want, due);
  const int left = step == GTAVI_HOLD_RELEASE_LEFT;
  if (left) {
    // The player-index setter reaches only the played one. Use the old handle for the release.
    GTAVI_ECALL1(m, SET_HEALTH_RECHARGE_MULTIPLIER, m->regen_on.h, GTAVI_PLAIN, f32_bits(1.0f));
    m->regen_resets++;
  }
  if (gtavi_hold_left_character(step)) {
    m->regen_aways++;
    m->regen_applied = 0;
    m->regen_ped = 0;
    m->regen_on.ped = 0;
    step = gtavi_hold_step(m, GTAVI_HOLD_REGEN, &m->regen_on, 0, want, due);
  }
  if (!want) {
    if (step == GTAVI_HOLD_RELEASE) {
      gtavi_regen_send(m, 0);
      gtavi_regen_result(m, GTAVI_REGEN_R_RELEASED);
    } else if (left) {
      gtavi_regen_result(m, GTAVI_REGEN_R_RELEASED);
    } else if (m->regen_result == GTAVI_REGEN_R_ON) {
      gtavi_regen_result(m, GTAVI_REGEN_R_NONE);
    }
    return;
  }
  if (step != GTAVI_HOLD_WAIT && m->played_identity.observed.ped) {
    gtavi_regen_send(m, m->regen_requested);
    gtavi_regen_result(m, GTAVI_REGEN_R_ON);
  }
}

// A compound literal, not a file-scope constant: the policy folds into the row's tick.
#define GTAVI_HOLD_BREATH \
  (&(const gtavi_hold_policy){0x0108u, GTAVI_HOLD_FOLLOW, GTAVI_HOLD_MISSION_LIFT, GTAVI_HOLDS(GTAVI_HELD_BREATH)})

#define GTAVI_HOLD_RAGDOLL \
  (&(const gtavi_hold_policy){0x0109u, GTAVI_HOLD_FOLLOW, GTAVI_HOLD_MISSION_LIFT, GTAVI_HOLDS(GTAVI_HELD_RAGDOLL)})

// The toggles on the character: stamina (sent every frame while on, nothing to put back), and
// breath and ragdoll (set once, sent again every GTAVI_SELF_ASSERT_PERIOD frames, put back on off).
// Also reads the player's health.
GTAVI_SHARED void gtavi_worker_self_toggles(gtavi_worker_mem* m) {
  const gtavi_applied_ped* played = &m->played_identity.observed;
  const int periodic = (m->self_frames % GTAVI_SELF_ASSERT_PERIOD) == 0;
  int breath = gtavi_hold_step(m, GTAVI_HOLD_BREATH, &m->breath_on, m->breath_applied,
                              m->breath_requested, periodic);
  if (breath == GTAVI_HOLD_RELEASE_LEFT) {
    GTAVI_ECALL1(m, SET_PED_MAX_TIME_UNDERWATER, m->breath_on.h, GTAVI_PLAIN, f32_bits(-1.0f));
    m->breath_count++;
  }
  if (gtavi_hold_left_character(breath)) {
    m->breath_applied = 0;
    breath = gtavi_hold_step(m, GTAVI_HOLD_BREATH, &m->breath_on, 0, m->breath_requested, periodic);
  }
  int ragdoll = gtavi_hold_step(m, GTAVI_HOLD_RAGDOLL, &m->ragdoll_on, m->ragdoll_applied,
                               m->ragdoll_off_requested, periodic);
  if (ragdoll == GTAVI_HOLD_RELEASE_LEFT) {
    GTAVI_ECALL1(m, SET_PED_CAN_RAGDOLL, m->ragdoll_on.h, GTAVI_PINNED, 1);
    m->ragdoll_count++;
  }
  if (gtavi_hold_left_character(ragdoll)) {
    m->god_home_release_pending = 1;
    m->ragdoll_applied = 0;
    ragdoll = gtavi_hold_step(m, GTAVI_HOLD_RAGDOLL, &m->ragdoll_on, 0,
                             m->ragdoll_off_requested, periodic);
  }
  const int breath_call =
      GTAVI_NAT(m, SET_PED_MAX_TIME_UNDERWATER) && (m->breath_requested || m->breath_applied);
  const int ragdoll_call =
      GTAVI_NAT(m, SET_PED_CAN_RAGDOLL) && (m->ragdoll_off_requested || m->ragdoll_applied);
  const int stamina_call = GTAVI_NAT(m, RESTORE_PED_STAMINA) && m->stamina_requested;
  const int regen_call = m->regen_requested || m->regen_applied;
  const int sample =
      GTAVI_NAT(m, GET_ENTITY_HEALTH) && (m->self_frames % GTAVI_HEALTH_SAMPLE_PERIOD) == 0;
  m->self_frames++;
  if (regen_call) {
    gtavi_worker_regen(m);
  }
  uint64_t unheld_h[2];
  const uint64_t* h = 0;
  if (m->hold_sample_state == GTAVI_HOLD_SAMPLE_READY && played->ped) {
    h = played->h;
  } else if (m->hold_sample_state == GTAVI_HOLD_SAMPLE_IDLE &&
             (stamina_call || sample) && gtavi_player_ped_ptr(m) &&
             gtavi_player_handle(m, unheld_h)) {
    h = unheld_h;
  }
  if (stamina_call && h) {
    GTAVI_ECALL1(m, RESTORE_PED_STAMINA, h, GTAVI_PLAIN, f32_bits(1.0f));
    m->stamina_count++;
  }
  if (m->bike_requested || m->bike_applied) {
    gtavi_worker_bike(m);
  }
  if (breath_call && breath != GTAVI_HOLD_WAIT) {
    const int on = breath != GTAVI_HOLD_RELEASE;
    const uint64_t* target = on ? played->h : m->breath_on.h;
    GTAVI_ECALL1(m, SET_PED_MAX_TIME_UNDERWATER, target, GTAVI_PLAIN,
                 f32_bits(on ? GTAVI_BREATH_SECONDS : -1.0f));
    if (on) {
      gtavi_applied_note(&m->breath_on, played->ped, target);
    }
    m->breath_applied = on;
    m->breath_count++;
  }
  if (ragdoll_call && ragdoll != GTAVI_HOLD_WAIT) {
    // can ragdoll = !No Ragdoll
    const int on = ragdoll != GTAVI_HOLD_RELEASE;
    const uint64_t* target = on ? played->h : m->ragdoll_on.h;
    GTAVI_ECALL1(m, SET_PED_CAN_RAGDOLL, target, GTAVI_PINNED, !on);
    if (on) {
      gtavi_applied_note(&m->ragdoll_on, played->ped, target);
    } else {
      m->god_home_release_pending = 1;
    }
    m->ragdoll_applied = on;
    m->ragdoll_count++;
  }
  // The diagnostic reads can report the handle returned by the game during a transition.
  // The hold setters above require the confirmed pair.
  const uint64_t* observed = h;
  if (!observed && m->hold_sample_state == GTAVI_HOLD_SAMPLE_TRANSITION && played->ped &&
      (played->h[0] || played->h[1])) {
    observed = played->h;
  }
  if (sample && observed) {
    const int32_t hp = gtavi_ret_i32(GTAVI_ECALL0(m, GET_ENTITY_HEALTH, observed, GTAVI_PLAIN));
    if (m->health_samples == 0) {
      m->health_min = hp;
      m->health_max_seen = hp;
    } else {
      if (hp < m->health_now) {
        m->health_drops++;
      }
      m->health_min = hp < m->health_min ? hp : m->health_min;
      m->health_max_seen = hp > m->health_max_seen ? hp : m->health_max_seen;
    }
    m->health_now = hp;
    m->health_samples++;
    if (GTAVI_NAT(m, GET_ENTITY_MODEL)) {
      m->player_model = GTAVI_ECALL0(m, GET_ENTITY_MODEL, observed, GTAVI_PLAIN);
      m->model_samples++;
    }
  }
}

// --- Callbacks: they record the request, and the worker carries it out after the menu tick.

void gtavi_feature_clean_player(int row, int32_t value, void* user) {
  (void)row;
  (void)value;
  if (user) {
    self_wheel_end(user, 0x010du);
    ((gtavi_worker_mem*)user)->self_request |= GTAVI_SELF_REQ_CLEAN;
  }
}

// Player > Status > Breath: both breath getters in the same update, on the player's handle `h`
// (already checked by the caller). Each returns 0 when the actor or its component is missing. A
// used amount above 0 means underwater. At the surface nothing is used and the remainder is the
// full reserve, never 0. Missing natives, two zeros, a value that is not a number or a total that
// is not positive are all unknown, never "at the surface" and never 0 %.
GTAVI_SHARED void gtavi_breath_readings(gtavi_worker_mem* m, const uint64_t h[2],
                                        gtavi_readings* r) {
  r->breath_valid = 0;
  r->breath_pct = -1;
  if (!GTAVI_NAT(m, PED_BREATH_REMAINING) || !GTAVI_NAT(m, PED_BREATH_USED)) {
    return;
  }
  const float left = bits_f32((uint32_t)GTAVI_ECALL0(m, PED_BREATH_REMAINING, h, GTAVI_PLAIN));
  const float used = bits_f32((uint32_t)GTAVI_ECALL0(m, PED_BREATH_USED, h, GTAVI_PLAIN));
  m->br_remaining = left;
  m->br_used = used;
  m->br_samples++;
  const float total = left + used;
  if (!(used >= 0.0f) || !(left == left) || !(total > 0.0f) || total > 1.0e9f) {
    return;
  }
  if (!(used > 0.0f)) {
    r->breath_valid = GTAVI_BREATH_SURFACED;
    return;
  }
  m->br_under++;
  const float f = left / total;
  r->breath_pct = f <= 0.0f ? 0 : f >= 1.0f ? 100 : (int32_t)(f * 100.0f + 0.5f);
  r->breath_valid = GTAVI_BREATH_UNDER;
}

// --- Movement: Super Jump. ---
// Every property is read first with the game's own getter and written back exactly on release (off,
// a ped change, release_all). Nothing here writes game memory directly.

enum { GTAVI_SJ_AWAIT_REST = 2 };

static void gtavi_sj_interrupt(gtavi_worker_mem* m) {
  m->sj_boost = 0;
  m->sj_pushed = 0;
  m->sj_was_jumping = GTAVI_SJ_AWAIT_REST;
  m->sj_rest_age = GTAVI_SJ_RAMP_FRAMES + 1u;
}

static void gtavi_sj_release(gtavi_worker_mem* m) {
  gtavi_sj_interrupt(m);
  int send = 1;
  const uint64_t named =
      m->entity_resolver ? (uintptr_t)gtavi_entity_ptr(m, m->sj_handle) : m->sj_ped;
  if (named != m->sj_ped) {
    // A recycled handle must not receive another actor's baseline. Keep release owed until the
    // actor is gone for good.
    if (!gtavi_played_ready(m) || !gtavi_handle_ended(m, named, m->sj_handle)) {
      return;
    }
    // Of a loaded character only our own flag is taken off.
    send = gtavi_follow_loaded(m, m->sj_ped, m->sj_handle) && !m->sj_flag_before;
  }
  if (send) {
    GTAVI_ECALL2(m, SET_PED_CONFIG_FLAG, m->sj_handle, GTAVI_PLAIN, GTAVI_PED_FLAG_FALL_SAFETY,
                 m->sj_flag_before ? 1 : 0);
    m->sj_calls++;
  }
  m->sj_applied = 0;
  m->sj_ped = 0;
  if (!m->sj_requested) m->sj_was_jumping = 0;
}

// Super Jump. While it is on, a ped config flag (1049, the fall layer) is held on the player and
// sent again every GTAVI_SJ_ASSERT_PERIOD frames. When a jump starts (IS_PED_JUMPING turning on, or
// the vertical velocity) the velocity is read once, then the ped is pushed up for
// GTAVI_SJ_BOOST_FRAMES counted frames, its horizontal velocity kept and scaled. Frames before the
// push takes effect do not count (GTAVI_SJ_VZ_TAKE). Without the natives for the fall layer there
// is no jump either.
GTAVI_SHARED void gtavi_worker_super_jump(gtavi_worker_mem* m) {
  if (!GTAVI_NAT(m, SET_PED_CONFIG_FLAG) || !GTAVI_NAT(m, GET_PED_CONFIG_FLAG) ||
      !GTAVI_NAT(m, IS_PED_JUMPING) || !GTAVI_NAT(m, GET_ENTITY_VELOCITY) ||
      !GTAVI_NAT(m, SET_ENTITY_VELOCITY)) {
    return;
  }
  if (!m->sj_requested) {
    if (m->sj_applied) gtavi_sj_release(m);
    return;
  }
  const uint64_t ped = m->played_identity.observed.ped;
  const uint64_t* h = m->played_identity.observed.h;
  if (!gtavi_played_ready(m)) {
    gtavi_sj_interrupt(m);
    return;
  }
  if (m->sj_applied && (ped != m->sj_ped || h[0] != m->sj_handle[0] || h[1] != m->sj_handle[1])) {
    gtavi_sj_release(m);
    if (m->sj_applied) return;
  }
  if (!m->sj_applied) {
    m->sj_flag_before = gtavi_ret_bool(
        GTAVI_ECALL1(m, GET_PED_CONFIG_FLAG, h, GTAVI_PLAIN, GTAVI_PED_FLAG_FALL_SAFETY));
    m->sj_ped = ped;
    m->sj_handle[0] = h[0];
    m->sj_handle[1] = h[1];
    m->sj_applied = 1;
    m->sj_frames = 0;
    m->sj_rest_age = GTAVI_SJ_RAMP_FRAMES + 1u;  // re-arm only from a reading at rest
    m->sj_vz_max = 0.0f;
  }
  if (m->sj_frames++ % GTAVI_SJ_ASSERT_PERIOD == 0) {
    GTAVI_ECALL2(m, SET_PED_CONFIG_FLAG, h, GTAVI_PLAIN, GTAVI_PED_FLAG_FALL_SAFETY, 1);
    m->sj_calls++;
  }
  if (!GTAVI_NAT(m, IS_PED_ON_FOOT) || !gtavi_ped_on_foot(m, h)) {
    gtavi_sj_interrupt(m);
    return;
  }
  const int jumping = gtavi_ret_bool(GTAVI_ECALL0(m, IS_PED_JUMPING, h, GTAVI_PLAIN));
  const int awaiting = m->sj_was_jumping == GTAVI_SJ_AWAIT_REST;
  const int recent_rest = m->sj_rest_age <= GTAVI_SJ_RAMP_FRAMES;
  int vel_jump = 0;
  if (!jumping && m->sj_boost <= 0) {
    GTAVI_ECALL1(m, GET_ENTITY_VELOCITY, h, GTAVI_PLAIN, 0xffffffffu);
    const float vz = bits_f32((uint32_t)m->world_call.ret[1]);
    if (!(vz == vz)) {
      gtavi_sj_interrupt(m);
      return;
    }
    vel_jump = vz > GTAVI_SJ_VZ_JUMP && recent_rest;
    if (vz <= -GTAVI_SJ_VZ_REST) {
      m->sj_rest_age = GTAVI_SJ_RAMP_FRAMES + 1u;
    } else if (vz < GTAVI_SJ_VZ_REST) {
      m->sj_rest_age = 0;
    } else if (recent_rest) {
      m->sj_rest_age++;
    }
    m->sj_vz_max = vz > m->sj_vz_max ? vz : m->sj_vz_max;
    m->sj_vz_prev = vz;
  } else {
    m->sj_rest_age = GTAVI_SJ_RAMP_FRAMES + 1u;
  }
  int launch =
      vel_jump || (jumping && !m->sj_boost && (!m->sj_was_jumping || (awaiting && recent_rest)));
  float v[3];
  if (launch) {
    if (!vel_jump) GTAVI_ECALL1(m, GET_ENTITY_VELOCITY, h, GTAVI_PLAIN, 0xffffffffu);
    gtavi_ret_vec3(m, v);
    // Crossing zero at the apex is not a landing. Even after a flat stretch, a late
    // signal on the way down is no evidence of a second take-off.
    if (awaiting && !vel_jump && !(v[2] >= 0.0f && v[2] >= m->sj_vz_prev)) {
      launch = 0;
    }
  }
  if ((launch || m->sj_boost) &&
      (!GTAVI_NAT(m, IS_PED_DEAD_OR_DYING) ||
       gtavi_ret_bool(GTAVI_ECALL1(m, IS_PED_DEAD_OR_DYING, h, GTAVI_PLAIN, 1)))) {
    gtavi_sj_interrupt(m);
    return;
  }
  if (launch) {
    m->sj_jumps_vel += vel_jump ? 1u : 0u;
    m->sj_vx = v[0] * GTAVI_SJ_HORIZ_SCALE;
    m->sj_vy = v[1] * GTAVI_SJ_HORIZ_SCALE;
    if (!(m->sj_vx == m->sj_vx) || !(m->sj_vy == m->sj_vy)) {
      m->sj_vx = 0.0f;
      m->sj_vy = 0.0f;
    }
    m->sj_boost = (int32_t)GTAVI_SJ_BOOST_FRAMES;
    m->sj_wait = 0;
    m->sj_jumps++;
    m->sj_pushed = 0;
  }
  // A late jumping signal after a velocity take-off is still the same jump.
  if (vel_jump) {
    m->sj_was_jumping = GTAVI_SJ_AWAIT_REST;
  } else if (launch || !awaiting) {
    m->sj_was_jumping = jumping;
  }
  if (m->sj_boost > 0) {
    // From the second push frame on, the previous write's survival decides whether this frame
    // counts: until a reading shows the push took, the ped is still on the ground.
    int counts = 1;
    if (m->sj_pushed) {
      GTAVI_ECALL1(m, GET_ENTITY_VELOCITY, h, GTAVI_PLAIN, 0xffffffffu);
      const float vz = bits_f32((uint32_t)m->world_call.ret[1]);
      if (vz >= GTAVI_SJ_VZ_TAKE) {
        if (m->sj_pushed != 2u) {
          m->sj_took++;
          m->sj_pushed = 2u;  // took: the rest of the push counts down
        }
      } else if (m->sj_pushed != 2u && m->sj_wait < GTAVI_SJ_WAIT_FRAMES) {
        m->sj_wait++;
        counts = 0;
      }
    }
    if (counts) {
      m->sj_boost--;
    }
    if (!m->sj_pushed) {
      m->sj_pushed = 1u;
    }
    GTAVI_ECALL2(m, SET_ENTITY_VELOCITY, h, GTAVI_PLAIN, vec_xy(m->sj_vx, m->sj_vy),
                 vec_xy(GTAVI_SJ_UP_MPS, 0.0f));
    m->sj_calls++;
    if (m->sj_boost <= 0) {
      m->sj_last_wait = m->sj_wait;
    }
  }
}

// --- Player > Focus (contract at gtavi_worker_mem.foc_*). ---

void gtavi_feature_focus_refill(int row, int32_t value, void* user) {
  (void)row;
  (void)value;
  gtavi_worker_mem* m = (gtavi_worker_mem*)user;
  if (!m || m->release_all || m->foc_rf_req || m->foc_rf_wait) {
    return;
  }
  m->foc_rf_req = 1;
  m->foc_rf_req_wheel = m->core.fire_src == GTAVI_FIRE_WHEEL && m->core.fire_id == 0x011f &&
                        m->core.fire_count != m->act_count;
}

void gtavi_feature_infinite_focus(int row, int32_t value, void* user) {
  (void)row;
  if (user && !((gtavi_worker_mem*)user)->release_all) {
    ((gtavi_worker_mem*)user)->foc_inf_requested = value ? 1 : 0;
  }
}

static int gtavi_focus_bound(const gtavi_worker_mem* m) {
  return GTAVI_NAT(m, SPECIAL_ABILITY_GET_CHARGE) && GTAVI_NAT(m, IS_SPECIAL_ABILITY_ACTIVE) &&
         GTAVI_NAT(m, SPECIAL_ABILITY_ADD_FRACTION) && GTAVI_NAT(m, IS_PED_DEAD_OR_DYING);
}

// The charge of `slot` on h: 1 with *v set when it reads as a number within [0,
// GTAVI_FOCUS_MAX_CHARGE]. That bound only rejects garbage; a real charge can be as high as 20. A
// charge is not a fraction: see gtavi_focus_cap. A lookup that failed also reads 0, so 0 is no
// proof of an empty meter on a ped we did not verify; the caller ties every reading to the player's
// CPed* and handle.
static int gtavi_focus_charge(gtavi_worker_mem* m, const uint64_t h[2], uint32_t slot, float* v) {
  *v = bits_f32((uint32_t)GTAVI_ECALL1(m, SPECIAL_ABILITY_GET_CHARGE, h, GTAVI_PLAIN, slot));
  return *v == *v && *v >= 0.0f && *v <= GTAVI_FOCUS_MAX_CHARGE;
}

// The full value the meter and the thresholds use: the fullest reading seen on this character since
// a change or a death (extra capacity ends at death), and at least 1, which the game's own test
// against 0.25 implies. A reading that only stayed the same, or a rise that stopped below 1, never
// sets it: a refused fill at 0.4 must not become "full".
static float gtavi_focus_cap(const gtavi_worker_mem* m) {
  return m->foc_cap > 1.0f ? m->foc_cap : 1.0f;
}

static void gtavi_focus_rf_end(gtavi_worker_mem* m, int32_t r) {
  m->foc_rf_wait = 0;
  m->foc_rf_result = r;
  m->foc_rf_tick = m->tick_count ? m->tick_count : UINT32_MAX;  // zero means no recent result
  const int notify = m->foc_rf_wheel || m->foc_rf_req_wheel || !m->core.state.open;
  m->foc_rf_wheel = 0;
  m->foc_rf_req_wheel = 0;
  self_wheel_end(m, 0x011fu);
  if (!notify || m->release_all) {
    return;
  }
  switch (r) {
    case GTAVI_FOCUS_R_MAYBE_FULL:
      gtavi_worker_toast(m, GTAVI_TOAST_WARN, "Focus may already be full");
      break;
    case GTAVI_FOCUS_R_DEAD:
      gtavi_worker_toast(m, GTAVI_TOAST_ERROR, "Cannot refill Focus while dead");
      break;
    case GTAVI_FOCUS_R_REPLACED:
      gtavi_worker_toast(m, GTAVI_TOAST_WARN, "Focus refill canceled: character changed");
      break;
    case GTAVI_FOCUS_R_INTERRUPTED:
      gtavi_worker_toast(m, GTAVI_TOAST_WARN, "Focus refill interrupted");
      break;
    case GTAVI_FOCUS_R_UNAVAILABLE:
      gtavi_worker_toast(m, GTAVI_TOAST_ERROR, "Focus unavailable");
      break;
    default: {
      gtavi_op_state op;
      gtavi_focus_refill_op(0, &op, m);
      gtavi_worker_toast(m, op.status == GTAVI_STATUS_DONE ? GTAVI_TOAST_SUCCESS : GTAVI_TOAST_ERROR,
                         op.text);
    }
  }
}

// One top-up. With both last cells 0 the fill is additive: it adds up to the ordinary limit and
// keeps a charge above it. The other form replaces the charge and can go past the limit (20 where
// 10 is full).
static void gtavi_focus_fill(gtavi_worker_mem* m, const uint64_t h[2]) {
  GTAVI_ECALL4(m, SPECIAL_ABILITY_ADD_FRACTION, h, GTAVI_PLAIN, GTAVI_FOCUS_SLOT, f32_bits(1.0f),
               0u, 0u);
  m->foc_fills++;
  m->foc_filled = 1;
}

// A fill of ours added nothing at reading v. If a fill has risen on this ped before, fills work
// here, so v is the ordinary limit, the game's full value. Before any rise it proves nothing, since
// a refused fill also adds nothing. Below 1 it sets no limit (0.4 or 0.6 is never "full").
static void gtavi_focus_saturated(gtavi_worker_mem* m, float v) {
  if (m->foc_fill_rose && v >= 1.0f) {
    m->foc_cap = v;
    m->foc_cap_known = 1;
  }
}

// A rejected reading, kept for the readout: what it was, never used for the meter.
static void gtavi_focus_bad(gtavi_worker_mem* m, float v) {
  m->foc_out_of_range++;
  m->foc_bad_bits = f32_bits(v);
  if (!(v == v)) {
    m->foc_bad_nan++;
  } else if (v < 0.0f) {
    m->foc_bad_neg++;
  } else {
    m->foc_bad_big++;
    m->foc_bad_max = v > m->foc_bad_max ? v : m->foc_bad_max;
  }
  m->foc_bad_after_fill += m->foc_filled ? 1u : 0u;
}

static void gtavi_focus_publish(gtavi_worker_mem* m) {
  gtavi_readings* const r = &gtavi_menu_readings;
  if (!r) {
    return;
  }
  r->focus_valid = m->foc_valid;
  r->focus_active = m->foc_valid && m->foc_active[0] > 0;
  if (m->foc_valid) {
    // A percentage only once a full charge has been seen; otherwise the raw charge, with the
    // maximum stated as unknown.
    const float cap = gtavi_focus_cap(m);
    const float v = m->foc_val[0] >= cap ? cap : m->foc_val[0];
    r->focus_pct = m->foc_cap_known ? (int32_t)(v * 100.0f / cap + 0.5f) : -1;
    r->focus_tenths = (int32_t)(m->foc_val[0] * 10.0f + 0.5f);
  } else {
    r->focus_pct = -1;
    r->focus_tenths = 0;
  }
}

static uint64_t s_foc_h[2];  // handle paired with m->foc_ped while m->foc_samples > 0

static int gtavi_focus_on_status(const gtavi_worker_mem* m) {
  const int32_t d = m->core.state.depth;
  const gtavi_menu_page* top = (m->core.state.open && d > 0 && d <= GTAVI_MENU_MAX_DEPTH)
                                   ? m->core.state.stack[d - 1].page
                                   : 0;
  return top && top->id == GTAVI_FOCUS_PAGE_ID;
}

static void gtavi_focus_reset_attempts(gtavi_worker_mem* m) {
  m->foc_inf_misses = 0;
  m->foc_inf_last_fill = 0;
  m->foc_inf_held = 0;
  m->foc_inf_miss_tick = 0;
  m->foc_inf_unready = 0;
  m->foc_inf_resume = 0;
  m->foc_inf_confirmed = 0;
}

static void gtavi_focus_reset_ped(gtavi_worker_mem* m, uint64_t ped, const uint64_t h[2]) {
  m->foc_valid = 0;
  gtavi_focus_reset_attempts(m);
  if (ped != m->foc_ped || h[0] != s_foc_h[0] || h[1] != s_foc_h[1]) {
    m->foc_inf_warned = 0;
  }
  m->foc_cap = 0.0f;
  m->foc_cap_known = 0;
  m->foc_fill_rose = 0;
  m->foc_filled = 0;
  m->foc_ped = ped;
  s_foc_h[0] = h[0];
  s_foc_h[1] = h[1];
}

static int gtavi_focus_restoring(const gtavi_worker_mem* m) {
  return gtavi_keep_job_state(m) == GTAVI_JOB_RUNNING;
}

static void gtavi_focus_warn(gtavi_worker_mem* m) {
  if (m->foc_inf_warned) {
    return;
  }
  m->foc_inf_warned = 1;
  const gtavi_menu_level* level = gtavi_menu_cur(&m->core.state);
  if ((level && level->page && level->page->id == 0x0100) || gtavi_focus_restoring(m)) {
    return;
  }
  gtavi_op_state op;
  gtavi_infinite_focus_op(0, &op, m);
  gtavi_worker_toast(m, m->foc_inf_stop ? GTAVI_TOAST_ERROR : GTAVI_TOAST_WARN, op.text);
}

// Once a tick, after Super Jump. Reads only while Player > Status is on top, Infinite Focus is on
// or a Refill waits for its reading; writes only for a press or a top-up.
GTAVI_SHARED void gtavi_worker_focus(gtavi_worker_mem* m) {
  const uint32_t req = m->foc_rf_req;
  m->foc_rf_req = 0;
  if (m->release_all || !m->foc_inf_requested) {
    gtavi_focus_reset_attempts(m);
    m->foc_inf_requested = 0;
    m->foc_inf_state = GTAVI_FOCUS_INF_OFF;
    m->foc_inf_stop = 0;
    m->foc_inf_warned = 0;
  }
  if (m->release_all) {
    m->foc_rf_req_wheel = 0;
    if (m->foc_rf_wait) {
      gtavi_focus_rf_end(m, GTAVI_FOCUS_R_INTERRUPTED);
    }
    if (m->foc_valid) {
      m->foc_valid = 0;
      gtavi_focus_publish(m);
    }
    return;
  }
  if (m->foc_inf_confirmed && !gtavi_focus_restoring(m)) {
    m->foc_inf_confirmed = 0;
  }
  const uint32_t f = m->foc_frames++;
  const uint64_t ped = m->played_identity.observed.ped;
  const uint64_t* h = m->played_identity.observed.h;
  const int ready = gtavi_played_ready(m);
  const int changed = ready && (ped != m->foc_ped || h[0] != s_foc_h[0] || h[1] != s_foc_h[1]);
  // Count missing player identity every tick. Losing a native binding cannot earn a retry.
  if (m->foc_inf_requested && !ready) {
    m->foc_inf_resume = 0;
    if (m->foc_inf_unready < GTAVI_FOCUS_RESUME_TICKS) {
      m->foc_inf_unready++;
    }
  } else if (m->foc_inf_unready) {
    m->foc_inf_resume = !changed && m->foc_inf_unready >= GTAVI_FOCUS_RESUME_TICKS &&
                        m->foc_inf_held && m->foc_inf_misses == GTAVI_FOCUS_TOPUP_MISSES;
    m->foc_inf_unready = 0;
  }
  const int on_page = gtavi_focus_on_status(m);
  const int periodic = (f % GTAVI_FOCUS_SAMPLE_PERIOD) == 0;
  if (!req && !m->foc_rf_wait && !((on_page || m->foc_inf_requested) && periodic)) {
    const int idle = !on_page && !m->foc_inf_requested;
    const int was_valid = m->foc_valid;
    if (idle) {
      m->foc_frames = 0;  // sample immediately on the next open or enable edge
      // Natural maxima and fill evidence both affect top-ups. Neither survives a death.
      if (ready && !changed && (m->foc_filled || m->foc_cap > 1.0f) &&
          m->tick_count % GTAVI_FOCUS_SAMPLE_PERIOD == 0 && GTAVI_NAT(m, IS_PED_DEAD_OR_DYING) &&
          gtavi_ret_bool(GTAVI_ECALL1(m, IS_PED_DEAD_OR_DYING, h, GTAVI_PLAIN, 1))) {
        gtavi_focus_reset_ped(m, ped, h);
      }
    }
    // Notice even a one-tick switch between samples, without polling either ability slot.
    if (changed && m->foc_samples) {
      gtavi_focus_reset_ped(m, ped, h);
    }
    if ((!ready || changed) && m->foc_inf_requested) {
      m->foc_inf_state = m->foc_inf_stop ? GTAVI_FOCUS_INF_ODD : GTAVI_FOCUS_INF_PAUSED;
    }
    if ((idle || !ready || changed) && was_valid) {
      m->foc_valid = 0;
      gtavi_focus_publish(m);
    }
    return;
  }
  const int resume = m->foc_inf_resume;
  m->foc_inf_resume = 0;  // the first sample spends the edge even if it cannot write
  if (!ready || !gtavi_focus_bound(m)) {
    m->foc_valid = 0;
    gtavi_focus_publish(m);
    if (req || m->foc_rf_wait) {
      gtavi_focus_rf_end(m, m->foc_rf_wait ? GTAVI_FOCUS_R_INTERRUPTED : GTAVI_FOCUS_R_UNAVAILABLE);
    }
    if (m->foc_inf_requested) {
      m->foc_inf_state = m->foc_inf_stop ? GTAVI_FOCUS_INF_ODD : GTAVI_FOCUS_INF_PAUSED;
    }
    return;
  }
  if (changed) {
    gtavi_focus_reset_ped(m, ped, h);
  }
  // The reading: both slots for the readout, slot 0 for everything the rows say.
  float v = 0.0f;
  const int ok = gtavi_focus_charge(m, h, GTAVI_FOCUS_SLOT, &v);
  float v1 = 0.0f;
  m->foc_val[1] = gtavi_focus_charge(m, h, 1u, &v1) ? v1 : -1.0f;
  m->foc_active[0] =
      gtavi_ret_bool(GTAVI_ECALL1(m, IS_SPECIAL_ABILITY_ACTIVE, h, GTAVI_PLAIN, GTAVI_FOCUS_SLOT));
  m->foc_active[1] = gtavi_ret_bool(GTAVI_ECALL1(m, IS_SPECIAL_ABILITY_ACTIVE, h, GTAVI_PLAIN, 1u));
  m->foc_samples++;
  const int dead = gtavi_ret_bool(GTAVI_ECALL1(m, IS_PED_DEAD_OR_DYING, h, GTAVI_PLAIN, 1));
  if (dead) {
    gtavi_focus_reset_ped(m, ped, h);
  }
  m->foc_valid = ok;
  if (ok) {
    m->foc_val[0] = v;
    // The meter learns its full value only from readings that no fill of ours came before on this
    // character: a rise is the fill's gain, not proof of full. So a character first seen below full
    // reads too high until they are naturally full once. Reading the ordinary limit itself (+0x50)
    // would avoid that.
    if (!dead && (!m->foc_filled || m->foc_cap_known)) {
      m->foc_cap = v > m->foc_cap ? v : m->foc_cap;  // a known full still grows with training
    }
  } else {
    gtavi_focus_bad(m, v);
  }
  gtavi_focus_publish(m);

  const int verifying = m->foc_rf_wait != 0;
  if (verifying) {
    if (ped != m->foc_rf_ped || h[0] != m->foc_rf_h[0] || h[1] != m->foc_rf_h[1]) {
      gtavi_focus_rf_end(m, GTAVI_FOCUS_R_REPLACED);
    } else if (dead) {
      gtavi_focus_rf_end(m, GTAVI_FOCUS_R_INTERRUPTED);
    } else if (ok && v >= m->foc_rf_before + GTAVI_FOCUS_RISE) {
      gtavi_focus_rf_end(m, GTAVI_FOCUS_R_DONE);  // a rise: the fill showed (never what full reads)
      m->foc_fill_rose = 1;
    } else if (--m->foc_rf_wait == 0) {
      // No rise. Unchanged from a nonzero reading may mean it was full already (the first press
      // cannot tell); a drop or an empty meter that stayed empty did not take.
      const int held =
          ok && m->foc_rf_before > 0.0f && v >= m->foc_rf_before - GTAVI_FOCUS_FULL_SLACK;
      gtavi_focus_rf_end(m, held ? GTAVI_FOCUS_R_MAYBE_FULL : GTAVI_FOCUS_R_UNCHANGED);
      if (held) {
        gtavi_focus_saturated(m, v);
      }
    }
  }
  if (req) {
    if (dead) {
      gtavi_focus_rf_end(m, GTAVI_FOCUS_R_DEAD);
    } else if (!ok) {
      gtavi_focus_rf_end(m, GTAVI_FOCUS_R_NO_READING);
    } else {
      // Always one bounded fill: the additive form adds nothing at the ordinary limit, so a press
      // is never refused on a guessed full (3 -> 8 at gain 0.25 is not full).
      gtavi_focus_fill(m, h);
      m->foc_rf_wheel = m->foc_rf_req_wheel;
      m->foc_rf_req_wheel = 0;
      m->foc_rf_ped = ped;
      m->foc_rf_h[0] = h[0];
      m->foc_rf_h[1] = h[1];
      m->foc_rf_before = v;
      m->foc_rf_wait = GTAVI_FOCUS_VERIFY_TICKS;
      m->foc_rf_result = GTAVI_FOCUS_R_PENDING;
      m->foc_rf_tick = m->tick_count;
    }
  }

  // Infinite Focus: judge the last top-up by this reading, then top up again if low.
  if (!m->foc_inf_requested) {
    return;
  }
  if (!ok && m->foc_filled) {
    // Out of range after one of our fills: the fill's effect is not understood, so no more top-ups;
    // latched across pauses, subject loss and character changes until switched off (a one-tick
    // subject loss must not re-arm it).
    m->foc_inf_stop = 1;
  }
  if (m->foc_inf_stop) {
    m->foc_inf_state = GTAVI_FOCUS_INF_ODD;
    m->foc_inf_last_fill = 0;
    gtavi_focus_warn(m);
    return;
  }
  if (dead || !ok) {
    m->foc_inf_state = GTAVI_FOCUS_INF_PAUSED;
    m->foc_inf_last_fill = 0;  // nothing to judge after a pause
    return;
  }
  const int manual_rise = verifying && m->foc_rf_result == GTAVI_FOCUS_R_DONE;
  const int automatic_rise = !verifying && m->foc_inf_last_fill &&
                              v >= m->foc_inf_before + GTAVI_FOCUS_RISE;
  if (manual_rise || automatic_rise ||
      (m->foc_inf_held && v >= m->foc_inf_hold + GTAVI_FOCUS_RISE)) {
    if (automatic_rise) {
      m->foc_fill_rose = 1;
      m->foc_inf_confirmed = gtavi_focus_restoring(m);
    }
    m->foc_inf_misses = 0;
    m->foc_inf_held = 0;
    m->foc_inf_last_fill = 0;
    m->foc_inf_warned = 0;
  } else if (m->foc_inf_last_fill && !verifying && !req &&
             m->tick_count - m->foc_inf_last_fill >= GTAVI_FOCUS_TOPUP_GAP) {
    if (m->foc_inf_misses < GTAVI_FOCUS_TOPUP_MISSES) {
      m->foc_inf_misses++;
    }
    m->foc_inf_miss_tick = m->tick_count;
    m->foc_inf_last_fill = 0;
    m->foc_inf_held = 1;
    m->foc_inf_hold = v;
    if (v >= m->foc_inf_before - GTAVI_FOCUS_FULL_SLACK) {
      gtavi_focus_saturated(m, v);
    }
  }
  m->foc_inf_state = m->foc_inf_misses ? GTAVI_FOCUS_INF_FAILING : GTAVI_FOCUS_INF_HOLDING;
  if (m->foc_inf_misses) {
    gtavi_focus_warn(m);
  }
  if (!periodic || req || verifying || m->foc_inf_last_fill ||
      v >= GTAVI_FOCUS_TOPUP_BELOW * gtavi_focus_cap(m)) {
    return;
  }
  if (m->foc_inf_held) {
    // A flat reading at or above the base scale can be full even after a higher reading.
    const int retry = m->foc_inf_misses == 1 && v < 1.0f &&
                      m->tick_count - m->foc_inf_miss_tick >= GTAVI_FOCUS_RETRY_TICKS;
    if (!retry && !(resume && v == 0.0f) && v >= m->foc_inf_hold - GTAVI_FOCUS_RISE) {
      return;
    }
    m->foc_inf_held = 0;
  }
  gtavi_focus_fill(m, h);
  m->foc_inf_before = v;
  m->foc_inf_last_fill = m->tick_count ? m->tick_count : 1u;
}

const char* gtavi_focus_unavailable(void* user) {
  const gtavi_worker_mem* m = (const gtavi_worker_mem*)user;
  if (!m || !gtavi_focus_bound(m)) {
    return "Not available";
  }
  return ((gtavi_focus_on_status(m) || m->foc_inf_requested) && !m->foc_valid) ? "No Focus reading"
                                                                               : 0;
}

void gtavi_focus_refill_op(const gtavi_menu_item* it, gtavi_op_state* out, void* user) {
  (void)it;
  const gtavi_worker_mem* m = (const gtavi_worker_mem*)user;
  gtavi_op_set(out, GTAVI_STATUS_NONE, 0);
  if (!m) {
    return;
  }
  if (m->foc_rf_req || m->foc_rf_wait) {
    out->status = GTAVI_STATUS_PENDING;
    return;
  }
  if (m->foc_rf_result == GTAVI_FOCUS_R_NONE || !gtavi_recent(m, m->foc_rf_tick)) {
    return;
  }
  static const struct {
    int32_t r;
    int32_t status;
    const char* text;
  } k[] = {
      {GTAVI_FOCUS_R_DONE, GTAVI_STATUS_DONE, "Focus refilled"},
      {GTAVI_FOCUS_R_ALREADY_FULL, GTAVI_STATUS_DONE, "Already full"},
      {GTAVI_FOCUS_R_MAYBE_FULL, GTAVI_STATUS_PARTIAL, "No change: it may already be full"},
      {GTAVI_FOCUS_R_UNCHANGED, GTAVI_STATUS_FAILED, "Focus did not refill"},
      {GTAVI_FOCUS_R_NO_READING, GTAVI_STATUS_FAILED, "No Focus reading"},
      {GTAVI_FOCUS_R_DEAD, GTAVI_STATUS_FAILED, "Not while dead"},
      {GTAVI_FOCUS_R_REPLACED, GTAVI_STATUS_CANCELLED, "Character changed"},
      {GTAVI_FOCUS_R_INTERRUPTED, GTAVI_STATUS_CANCELLED, "Interrupted"},
  };
  out->status = GTAVI_STATUS_FAILED;
  out->text = "Not available right now";
  for (uint32_t i = 0; i < sizeof(k) / sizeof(k[0]); ++i) {
    if (k[i].r == m->foc_rf_result) {
      out->status = k[i].status;
      out->text = k[i].text;
    }
  }
}

void gtavi_infinite_focus_op(const gtavi_menu_item* it, gtavi_op_state* out, void* user) {
  (void)it;
  const gtavi_worker_mem* m = (const gtavi_worker_mem*)user;
  gtavi_op_set(out, GTAVI_STATUS_NONE, 0);
  if (!m || !m->foc_inf_requested) {
    return;
  }
  // Never PENDING or LOADING: the menu treats those as a request in flight and ignores presses, so
  // a paused toggle could not be switched off. Paused reads as FAILED with why.
  if (m->foc_inf_state == GTAVI_FOCUS_INF_PAUSED) {
    out->status = GTAVI_STATUS_FAILED;
    out->text = m->foc_valid ? "Paused while dead" : "Paused: no Focus reading";
  } else if (m->foc_inf_state == GTAVI_FOCUS_INF_ODD) {
    out->status = GTAVI_STATUS_FAILED;
    out->text = "Stopped: Focus read an unexpected value";
  } else if (m->foc_inf_state == GTAVI_FOCUS_INF_FAILING) {
    out->status = GTAVI_STATUS_FAILED;
    out->text = "Focus is not refilling";
  } else if (m->foc_inf_confirmed) {
    out->status = GTAVI_STATUS_ACTIVE;
  }
}

GTAVI_SHARED void gtavi_player_drop_self(gtavi_worker_mem* m) {
  m->self_request = 0;
}

GTAVI_SHARED void gtavi_player_drop_focus(gtavi_worker_mem* m) {
  m->foc_rf_req = 0;
  m->foc_rf_req_wheel = 0;
}
