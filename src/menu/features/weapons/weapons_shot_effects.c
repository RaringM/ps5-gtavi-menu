// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) RaringM
// Explosive Rounds and Fire Rounds: two effects the game can put on the player's shots. The
// natives are described in gameplay-params.h.

#include "menu/core/worker_internal.h"
#include "menu/features/weapons/weapons.h"

#pragma weak gtavi_menu_explosive_rounds
#pragma weak gtavi_menu_fire_rounds

// --- Weapons > Explosive Rounds and Fire Rounds ---
// One control per game setter, with the same rules for both.
// - The effect counts as ours only when our setter call read back on, and only ours is released, on
//   the same character, and read back off.
// - An effect the game set itself is left alone. For Explosive Rounds that is the DOUBLE_SHORT
//   shotgun, so ours is not released either while that shotgun is in hand.
// - If the game clears ours we set it again at most GTAVI_XR_CLEARS_MAX times per window, then
//   stop.
// - Each setter keeps the other's bit.
static const struct {
  int native;        // GTAVI_N_* of the setter
  uint32_t bit;      // its logical bit of the encoded +0x10a pair (active-low in the byte)
  const char* game;  // the row's note while the game's own is on
  const char* not_reset;
  const char* not_off;
  const char* changed;
  const char* stopped;
  const char* not_taken;
  const char* limit;
} k_shot[GTAVI_SHOT_COUNT] = {
    {GTAVI_N_SET_PLAYER_EXPLOSIVE_IMPACTS, 1u, "The Shortstraw's own",
     "Explosive Rounds: former character not reset", "Explosive Rounds did not turn off",
     "Explosive Rounds off: your character changed",
     "Explosive Rounds stopped: the game turns it off", "Explosive Rounds: not taken",
     "Explosive Rounds: 4 resets pending"},
    {GTAVI_N_SET_PLAYER_FIRE_IMPACTS, 2u, "The game's own",
     "Fire Rounds: former character not reset", "Fire Rounds did not turn off",
     "Fire Rounds off: your character changed", "Fire Rounds stopped: the game turns it off",
     "Fire Rounds: not taken", "Fire Rounds: 4 resets pending"},
};

// The row's value (UI-owned, weak: NULL in a worker without the menu).
static int32_t* gtavi_shot_menu(int k) {
  return k == GTAVI_SHOT_FIRE ? &gtavi_menu_fire_rounds : &gtavi_menu_explosive_rounds;
}

static int gtavi_xr_bound(const gtavi_worker_mem* m, int k) {
  return (k != GTAVI_SHOT_FIRE || m->sfx_enabled) && m->ped_effect_row_fn && m->player_ped_global &&
         m->entity_resolver && GTAVI_NAT(m, GET_PLAYER_PED) && m->nat[k_shot[k].native] &&
         GTAVI_NAT(m, GET_PLAYER_INDEX);
}

static uint32_t gtavi_xr_id(const uint8_t* actor) {
  return *(const uint32_t*)(actor + GTAVI_ENTITY_ID_OFFSET);
}

static int gtavi_xr_bit(const uint8_t* comp, int k) {
  const uint32_t logical = gtavi_sfx_decode(comp[GTAVI_PED_EFFECT_FLAGS_OFFSET + 2],
                                            comp[GTAVI_PED_EFFECT_FLAGS_OFFSET + 3]);
  return (logical & k_shot[k].bit) ? 0 : 1;
}

static void gtavi_xr_state(gtavi_worker_mem* m, gtavi_shot_ctl* c, int32_t state) {
  c->state = state;
  c->state_tick = m->tick_count ? m->tick_count : 1u;
}

// One setter call for the current player, then the readback: 1 when `actor` is still the player
// and the control's bit reads `on`.
static int gtavi_xr_send(gtavi_worker_mem* m, int k, int32_t on, uint64_t actor, uint32_t id) {
  const int32_t player = gtavi_ret_i32(GTAVI_CALL0(m, GET_PLAYER_INDEX, GTAVI_PLAIN));
  gtavi_call2(m, k_shot[k].native, GTAVI_PLAIN, 2, (uint64_t)(uint32_t)player,
              (uint64_t)(on ? 1u : 0u));
  m->shot[k].sends++;
  uint64_t now = 0;
  const uint8_t* comp = gtavi_sfx_component(m, &now);
  return comp && now == actor && gtavi_xr_id((const uint8_t*)(uintptr_t)now) == id &&
         gtavi_xr_bit(comp, k) == on;
}

// The request ends (worker side): the row goes back to off.
static void gtavi_xr_drop(gtavi_worker_mem* m, int k, int32_t state) {
  gtavi_shot_ctl* const c = &m->shot[k];
  c->req = 0;
  c->req_actor = 0;
  int32_t* const menu = gtavi_shot_menu(k);
  if (menu) {
    *menu = 0;
  }
  gtavi_xr_state(m, c, state);
}

// The setter addresses only the current character. A refused write waits for a fresh stop.
static int gtavi_xr_clear(gtavi_worker_mem* m, int k, uint64_t actor, uint32_t id, int previous,
                          int retry) {
  uint64_t h[2];
  if (k == GTAVI_SHOT_EXPLOSIVE && GTAVI_NAT(m, GET_CURRENT_PED_WEAPON) &&
      gtavi_player_handle(m, h) && gtavi_wsc_read_hand(m, h) == GTAVI_DOUBLE_SHORT_SPEC) {
    return GTAVI_XR_RESTORE_DOUBLE_SHORT;
  }
  if (previous == GTAVI_XR_RESTORE_MISMATCH && !retry) {
    return previous;
  }
  if (gtavi_xr_send(m, k, 0, actor, id)) {
    return GTAVI_XR_RESTORE_OK;
  }
  gtavi_worker_toast(m, GTAVI_TOAST_WARN, k_shot[k].not_off);
  return GTAVI_XR_RESTORE_MISMATCH;
}

// A missing component on a resolved character is not evidence that the character is gone.
static int gtavi_xr_check_former(gtavi_worker_mem* m, int k, const gtavi_shot_release* r,
                                 uint64_t current, int retry) {
  if (!m->entity_resolver) {
    return GTAVI_XR_RESTORE_UNRESOLVED;
  }
  const uint8_t* actor = gtavi_entity_ptr(m, r->owed_actor.h);
  if (!actor || (uintptr_t)actor != r->owed_actor.ped || gtavi_xr_id(actor) != r->id) {
    return GTAVI_XR_RESTORE_GONE;
  }
  if (!m->ped_effect_row_fn) {
    return GTAVI_XR_RESTORE_UNRESOLVED;
  }
  const uint8_t* row = (const uint8_t*)(uintptr_t)gtavi_game_lookup(m->ped_effect_row_fn, r->id);
  const uint8_t* comp = row ? *(const uint8_t* const*)(row + GTAVI_PED_EFFECT_COMPONENT_OFFSET) : 0;
  if (!comp) {
    return GTAVI_XR_RESTORE_UNRESOLVED;
  }
  if (!gtavi_xr_bit(comp, k)) {
    return GTAVI_XR_RESTORE_OK;
  }
  if (current != r->owed_actor.ped || !gtavi_xr_bound(m, k)) {
    return GTAVI_XR_RESTORE_UNRESOLVED;
  }
  return gtavi_xr_clear(m, k, current, r->id, r->owed_restore, retry);
}

static void gtavi_xr_former(gtavi_worker_mem* m, int k, uint64_t current, int retry) {
  gtavi_shot_history* t = &m->shot_history[k];
  for (uint32_t i = t->count; i > 0; --i) {
    gtavi_shot_release* r = &t->former[i - 1];
    const int before = r->owed_restore;
    r->owed_restore = gtavi_xr_check_former(m, k, r, current, retry);
    if (r->owed_restore == GTAVI_XR_RESTORE_UNRESOLVED) {
      if (before != r->owed_restore) {
        gtavi_worker_toast(m, GTAVI_TOAST_WARN, k_shot[k].not_reset);
      }
    } else if (r->owed_restore != GTAVI_XR_RESTORE_MISMATCH) {
      --t->count;
      if (i <= t->count) {
        *r = t->former[t->count];
      }
    }
  }
}

static void gtavi_worker_shot(gtavi_worker_mem* m, int k) {
  gtavi_shot_ctl* const c = &m->shot[k];
  const int stop = gtavi_stop_starting(m);
  if (m->release_all || stop) {
    c->req = 0;
    c->req_actor = 0;
  }
  // The retirement walk fires the Off callback every tick. Only its first tick is a retry.
  const int retry = stop || (!m->release_all && c->poke);
  c->poke = 0;
  gtavi_shot_history* const t = &m->shot_history[k];
  if (!c->req && !c->owned && !t->count) {
    if (retry && c->state != GTAVI_XR_OFF) {
      gtavi_xr_state(m, c, GTAVI_XR_OFF);
    }
    return;
  }
  if (!retry && m->tick_count % GTAVI_READINGS_PERIOD) {
    return;
  }
  const uint64_t actor = gtavi_player_ped_ptr(m);
  const uint32_t id = actor ? gtavi_xr_id((const uint8_t*)(uintptr_t)actor) : 0;
  const int changed = actor && c->req_actor && (c->req_actor != actor || t->req_id != id);
  if (c->owned && (actor || !c->req) && (actor != c->actor || t->actor_id != id)) {
    // Each acquisition reserves room for its own release before it writes.
    gtavi_shot_release* r = &t->former[t->count++];
    gtavi_applied_note(&r->owed_actor, c->actor, t->handle);
    r->id = t->actor_id;
    r->owed_restore = GTAVI_XR_RESTORE_NONE;
    c->owned = 0;
  }
  gtavi_xr_former(m, k, actor, retry);
  if (changed) {
    gtavi_xr_drop(m, k, GTAVI_XR_CHANGED);
    if (!t->count) {
      gtavi_worker_toast(m, GTAVI_TOAST_WARN, k_shot[k].changed);
    }
    return;
  }
  if (!c->req && !c->owned) {
    if (c->state != GTAVI_XR_OFF && !t->count) {
      gtavi_xr_state(m, c, GTAVI_XR_OFF);
    }
    return;
  }
  if (!gtavi_xr_bound(m, k)) {
    gtavi_xr_drop(m, k, GTAVI_XR_UNAVAILABLE);
    if (c->owned) {
      c->restore = GTAVI_XR_RESTORE_UNRESOLVED;
    }
    return;
  }
  uint64_t now = 0;
  const uint8_t* comp = gtavi_sfx_component(m, &now);
  if (!comp || now != actor) {
    if (!c->req) {
      if (c->restore != GTAVI_XR_RESTORE_UNRESOLVED) {
        gtavi_worker_toast(m, GTAVI_TOAST_WARN, k_shot[k].not_reset);
      }
      c->restore = GTAVI_XR_RESTORE_UNRESOLVED;
    }
    gtavi_xr_state(m, c, GTAVI_XR_WAITING);
    return;
  }
  const int on = gtavi_xr_bit(comp, k);
  if (!c->req) {
    c->restore = on ? gtavi_xr_clear(m, k, actor, id, c->restore, retry) : GTAVI_XR_RESTORE_OK;
    c->owned = c->restore == GTAVI_XR_RESTORE_MISMATCH;
    gtavi_xr_state(m, c, c->owned ? GTAVI_XR_NOT_TAKEN : GTAVI_XR_OFF);
    return;
  }
  c->req_actor = actor;
  t->req_id = id;
  if (c->owned) {
    c->restore = GTAVI_XR_RESTORE_NONE;
    if (on) {
      gtavi_xr_state(m, c, GTAVI_XR_ON);
      return;
    }
    // The game cleared ours (a story script; putting the DOUBLE_SHORT shotgun away clears its own).
    if (!c->clear_tick || m->tick_count - c->clear_tick > GTAVI_XR_CLEAR_WINDOW) {
      c->clear_tick = m->tick_count ? m->tick_count : 1u;
      c->clears = 0;
    }
    if (++c->clears > GTAVI_XR_CLEARS_MAX) {
      c->owned = 0;
      c->restore = GTAVI_XR_RESTORE_OK;  // off, as the game wants it
      gtavi_xr_drop(m, k, GTAVI_XR_TAKEN);
      gtavi_worker_toast(m, GTAVI_TOAST_WARN, k_shot[k].stopped);
      return;
    }
    c->reasserts++;
    if (!gtavi_xr_send(m, k, 1, actor, id)) {
      c->owned = 0;
      gtavi_xr_drop(m, k, GTAVI_XR_NOT_TAKEN);
      return;
    }
    gtavi_xr_state(m, c, GTAVI_XR_ON);
    return;
  }
  if (on) {
    gtavi_xr_state(m, c, GTAVI_XR_GAME);  // the game's own: ours waits for it to end
    return;
  }
  if (t->count == GTAVI_SHOT_FORMER_MAX) {
    gtavi_xr_drop(m, k, GTAVI_XR_NOT_TAKEN);
    gtavi_worker_toast(m, GTAVI_TOAST_ERROR, k_shot[k].limit);
    return;
  }
  if (!gtavi_player_handle(m, t->handle) || (uintptr_t)gtavi_entity_ptr(m, t->handle) != actor ||
      !gtavi_xr_send(m, k, 1, actor, id)) {
    gtavi_xr_drop(m, k, GTAVI_XR_NOT_TAKEN);
    gtavi_worker_toast(m, GTAVI_TOAST_ERROR, k_shot[k].not_taken);
    return;
  }
  c->owned = 1;
  c->actor = actor;
  t->actor_id = id;
  c->restore = GTAVI_XR_RESTORE_NONE;
  c->clear_tick = 0;
  c->clears = 0;
  gtavi_xr_state(m, c, GTAVI_XR_ON);
}

GTAVI_SHARED void gtavi_worker_xr(gtavi_worker_mem* m) {
  for (int k = 0; k < GTAVI_SHOT_COUNT; ++k) {
    gtavi_worker_shot(m, k);
  }
}

static void gtavi_shot_request(void* user, int k, int32_t value) {
  gtavi_worker_mem* m = (gtavi_worker_mem*)user;
  if (!m || (m->release_all && value)) {
    return;
  }
  m->shot[k].req = value ? 1 : 0;
  m->shot[k].req_actor = 0;  // a new request: bound to whoever is the player when it is served
  m->shot[k].poke = 1;
}

static const char* gtavi_shot_unavailable(void* user, int k) {
  const gtavi_worker_mem* m = (const gtavi_worker_mem*)user;
  return m && gtavi_xr_bound(m, k) ? 0 : "Not in this build";
}

static void gtavi_shot_op(const void* user, int k, gtavi_op_state* out) {
  const gtavi_worker_mem* m = (const gtavi_worker_mem*)user;
  gtavi_op_set(out, GTAVI_STATUS_NONE, 0);
  if (!m) {
    return;
  }
  const gtavi_shot_ctl* const c = &m->shot[k];
  if (c->req && (c->poke || c->state == GTAVI_XR_OFF)) {
    out->status = GTAVI_STATUS_PENDING;
    return;
  }
  if (!c->req && c->owned && c->restore != GTAVI_XR_RESTORE_NONE) {
    out->status = GTAVI_STATUS_FAILED;
    out->text =
        c->restore == GTAVI_XR_RESTORE_MISMATCH ? "Did not turn off" : "Former character not reset";
    return;
  }
  if (!c->req && m->shot_history[k].count) {
    out->status = GTAVI_STATUS_FAILED;
    out->text = m->shot_history[k].count == GTAVI_SHOT_FORMER_MAX ? "Switch back to reset"
                                                                  : "Former character not reset";
    return;
  }
  switch (c->state) {
    case GTAVI_XR_ON:
      out->status = GTAVI_STATUS_DONE;
      out->text = "On";
      break;
    case GTAVI_XR_GAME:
      out->status = GTAVI_STATUS_PENDING;
      out->text = k_shot[k].game;
      break;
    case GTAVI_XR_WAITING:
      out->status = GTAVI_STATUS_PENDING;
      out->text = "Waiting for your character";
      break;
    case GTAVI_XR_NOT_TAKEN:
      out->status = GTAVI_STATUS_FAILED;
      out->text = "Not taken";
      break;
    case GTAVI_XR_TAKEN:
      out->status = GTAVI_STATUS_FAILED;
      out->text = "Turned off by the game";
      break;
    case GTAVI_XR_UNAVAILABLE:
      out->status = GTAVI_STATUS_FAILED;
      out->text = "Not in this build";
      break;
    case GTAVI_XR_CHANGED:
      out->status = GTAVI_STATUS_FAILED;
      out->text = "Character changed";
      break;
    default:
      break;
  }
}

void gtavi_feature_explosive_rounds(int row, int32_t value, void* user) {
  (void)row;
  gtavi_shot_request(user, GTAVI_SHOT_EXPLOSIVE, value);
}
const char* gtavi_explosive_rounds_unavailable(void* user) {
  return gtavi_shot_unavailable(user, GTAVI_SHOT_EXPLOSIVE);
}
void gtavi_explosive_rounds_op(const gtavi_menu_item* it, gtavi_op_state* out, void* user) {
  (void)it;
  gtavi_shot_op(user, GTAVI_SHOT_EXPLOSIVE, out);
}
void gtavi_feature_fire_rounds(int row, int32_t value, void* user) {
  (void)row;
  gtavi_shot_request(user, GTAVI_SHOT_FIRE, value);
}
const char* gtavi_fire_rounds_unavailable(void* user) {
  return gtavi_shot_unavailable(user, GTAVI_SHOT_FIRE);
}
void gtavi_fire_rounds_op(const gtavi_menu_item* it, gtavi_op_state* out, void* user) {
  (void)it;
  gtavi_shot_op(user, GTAVI_SHOT_FIRE, out);
}

GTAVI_SHARED const gtavi_shot_ctl* gtavi_shot_of(const void* user, int k) {
  return &((const gtavi_worker_mem*)user)->shot[k];
}
