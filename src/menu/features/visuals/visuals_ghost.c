// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) RaringM
// Player > See-Through and Vehicle > See-Through: makes the character or the vehicle translucent.
// The natives are described in gameplay-params.h ("See-Through").

#include "menu/core/worker_internal.h"
#include "menu/features/visuals/visuals.h"

#pragma weak gtavi_menu_ghost_player
#pragma weak gtavi_menu_ghost_vehicle

// Each control holds one alpha on one entity: your character (bound to the CPed* it was put on) or
// the vehicle you are in.
//
// The alpha is read before the first write. Anything but the default 255 is the game's own, such as
// a script's fade, and is left alone. ON means that ours reads back. It is read again every
// GTAVI_GHOST_RECHECK_TICKS, and once it is no longer ours the control is SUPERSEDED and writes
// nothing more.
//
// Off, Turn Off All, unloading, leaving or changing the vehicle, and a character change reset the
// entity with RESET_ENTITY_ALPHA and read 255 back if it still exists. The request itself stays:
// after a character change the new character is read and written like a first request.

static const int32_t k_ghost_alpha[GTAVI_GHOST_STEPS] = {GTAVI_GHOST_OPAQUE, 191, 128, 64};

static int gtavi_ghost_bound(const gtavi_worker_mem* m) {
  return GTAVI_NAT(m, GET_ENTITY_ALPHA) && GTAVI_NAT(m, SET_ENTITY_ALPHA) &&
         GTAVI_NAT(m, RESET_ENTITY_ALPHA) && GTAVI_NAT(m, DOES_ENTITY_EXIST);
}

static void gtavi_ghost_state(gtavi_worker_mem* m, int32_t c, int32_t state) {
  m->ghost[c].state = state;
  m->ghost[c].state_tick = m->tick_count;
}

static int32_t gtavi_ghost_read(gtavi_worker_mem* m, const uint64_t e[2]) {
  return (int32_t)(uint32_t)GTAVI_ECALL0(m, GET_ENTITY_ALPHA, e, GTAVI_PLAIN);
}

// Our alpha is gone from the entity: no retry there until the step or the entity changes.
static void gtavi_ghost_drop(gtavi_worker_mem* m, int32_t c, int32_t state) {
  gtavi_ghost_ctl* const k = &m->ghost[c];
  k->owned = 0;
  k->skip_ent[0] = k->ent[0];
  k->skip_ent[1] = k->ent[1];
  k->skip_step = k->step;
  gtavi_ghost_state(m, c, state);
}

static void gtavi_ghost_release(gtavi_worker_mem* m, int32_t c) {
  gtavi_ghost_ctl* const k = &m->ghost[c];
  if (!gtavi_entity_exists(m, k->ent)) {
    k->owned = 0;
    // Gone: a 255 from a handle that resolves to nothing would prove nothing.
    gtavi_ghost_state(m, c, GTAVI_GHOST_S_GONE);
    return;
  }
  if (gtavi_ghost_read(m, k->ent) != k->ours) {
    k->owned = 0;
    gtavi_ghost_state(m, c, GTAVI_GHOST_S_SUPERSEDED);  // another writer's: not ours to take away
    return;
  }
  GTAVI_ECALL0(m, RESET_ENTITY_ALPHA, k->ent, GTAVI_PLAIN);
  k->resets++;
  k->after = gtavi_ghost_read(m, k->ent);
  if (k->after == k->base) {
    k->owned = 0;
    k->restores++;
    gtavi_ghost_state(m, c, GTAVI_GHOST_S_RESTORED);
  } else {
    // Not read back in the reset's own tick: confirmed on a later tick or reported.
    k->reset_wait = GTAVI_GHOST_RESET_TICKS;
    gtavi_ghost_state(m, c, GTAVI_GHOST_S_RESETTING);
  }
}

// RESETTING, once per tick: RESTORED on the first 255, UNVERIFIED when the window ends without it.
// Nothing else is done on the control meanwhile (a new request waits), and retirement waits for it.
static void gtavi_ghost_confirm(gtavi_worker_mem* m, int32_t c) {
  gtavi_ghost_ctl* const k = &m->ghost[c];
  if (!gtavi_entity_exists(m, k->ent)) {
    k->owned = 0;
    k->reset_wait = 0;
    gtavi_ghost_state(m, c, GTAVI_GHOST_S_GONE);
    return;
  }
  k->after = gtavi_ghost_read(m, k->ent);
  if (k->after == k->base) {
    k->owned = 0;
    k->reset_wait = 0;
    k->restores++;
    gtavi_ghost_state(m, c, GTAVI_GHOST_S_RESTORED);
    return;
  }
  if (!k->reset_wait && k->after != k->ours) {
    k->owned = 0;
    k->reset_wait = 0;
    gtavi_ghost_state(m, c, GTAVI_GHOST_S_SUPERSEDED);
    return;
  }
  if (!k->reset_wait || --k->reset_wait > 0) {
    return;
  }
  k->restore_misses++;
  gtavi_ghost_state(m, c, GTAVI_GHOST_S_UNVERIFIED);
  gtavi_worker_toast(m, GTAVI_TOAST_WARN,
                     c == GTAVI_GHOST_PLAYER ? "See-Through: your look not confirmed back"
                                             : "See-Through: the vehicle not confirmed back");
}

// Put step `req` on entity e (first write: the default is checked first).
static void gtavi_ghost_apply(gtavi_worker_mem* m, int32_t c, const uint64_t e[2], uint64_t ped,
                              int32_t req) {
  gtavi_ghost_ctl* const k = &m->ghost[c];
  const int32_t now = gtavi_ghost_read(m, e);
  if (k->owned ? now != k->ours : now != GTAVI_GHOST_OPAQUE) {
    if (k->owned) {
      gtavi_ghost_drop(m, c, GTAVI_GHOST_S_SUPERSEDED);
    } else {
      k->skip_ent[0] = e[0];
      k->skip_ent[1] = e[1];
      k->skip_step = req;
      gtavi_ghost_state(m, c, GTAVI_GHOST_S_GAME);
    }
    return;
  }
  if (!k->owned) {
    k->base = now;
    k->ent[0] = e[0];
    k->ent[1] = e[1];
    k->ped = ped;
  }
  const int32_t a = k_ghost_alpha[req];
  GTAVI_ECALL2(m, SET_ENTITY_ALPHA, e, GTAVI_PLAIN, (uint64_t)(uint32_t)a, 0);
  k->sends++;
  const int32_t after = gtavi_ghost_read(m, e);
  if (after != a) {
    if (k->owned && after == k->ours) {
      // The previous step is still ours. Roll the row back without replaying the refused change.
      int32_t* row = c == GTAVI_GHOST_PLAYER ? &gtavi_menu_ghost_player : &gtavi_menu_ghost_vehicle;
      if (row) {
        *row = k->step;
      }
      k->req = k->step;
      gtavi_ghost_state(m, c, GTAVI_GHOST_S_NOT_TAKEN);
    } else {
      gtavi_ghost_drop(m, c, GTAVI_GHOST_S_NOT_TAKEN);
      k->skip_step = req;
    }
    return;
  }
  k->skip_step = 0;
  k->step = req;
  k->ours = a;
  k->owned = 1;
  gtavi_ghost_state(m, c, GTAVI_GHOST_S_ON);
}

GTAVI_SHARED int gtavi_ghost_follows(const gtavi_worker_mem* m) {
  return m->ghost[GTAVI_GHOST_VEHICLE].req || m->ghost[GTAVI_GHOST_VEHICLE].owned;
}

GTAVI_SHARED void gtavi_worker_ghost(gtavi_worker_mem* m) {
  for (int32_t c = 0; c < GTAVI_GHOST_COUNT; ++c) {
    gtavi_ghost_ctl* const k = &m->ghost[c];
    if (k->state == GTAVI_GHOST_S_RESETTING) {
      gtavi_ghost_confirm(m, c);
      continue;
    }
    uint64_t e[2] = {0, 0}, ped = 0;
    int have = 0, changed = 0;
    if (c == GTAVI_GHOST_PLAYER) {
      ped = gtavi_player_ped_ptr(m);
      changed = ped && k->owned && ped != k->ped;
      // The handle (a native call) only while requested: an idle row costs nothing per frame.
      have = ped && k->req && !m->release_all && gtavi_player_handle(m, e);
    } else {
      have = m->cur_veh_known && (m->cur_veh[0] || m->cur_veh[1]);
      if (have) {
        e[0] = m->cur_veh[0];
        e[1] = m->cur_veh[1];
      }
      changed = k->owned && m->cur_veh_known && !gtavi_same_veh(k->ent, e);
    }
    const int32_t req = m->release_all ? 0 : k->req;
    if (k->owned && (!req || changed)) {
      // A refused reset is read-only until a new release starts.
      if (k->state == GTAVI_GHOST_S_UNVERIFIED && !gtavi_stop_starting(m)) {
        if (m->tick_count % GTAVI_GHOST_RECHECK_TICKS == 0) {
          gtavi_ghost_confirm(m, c);
        }
        continue;
      }
      gtavi_ghost_release(m, c);  // the request stays: the entity now yours is written next
      continue;
    }
    if (!req) {
      k->skip_step = 0;
      if (k->state == GTAVI_GHOST_S_ON || k->state == GTAVI_GHOST_S_WAITING ||
          k->state == GTAVI_GHOST_S_NO_VEHICLE || k->state == GTAVI_GHOST_S_GAME ||
          k->state == GTAVI_GHOST_S_UNAVAILABLE) {
        gtavi_ghost_state(m, c, GTAVI_GHOST_S_OFF);
      }
      continue;
    }
    if (!gtavi_ghost_bound(m)) {
      if (k->state != GTAVI_GHOST_S_UNAVAILABLE) {
        gtavi_ghost_state(m, c, GTAVI_GHOST_S_UNAVAILABLE);
      }
      continue;
    }
    if (!have) {
      const int32_t s = c == GTAVI_GHOST_PLAYER ? GTAVI_GHOST_S_WAITING : GTAVI_GHOST_S_NO_VEHICLE;
      if (!k->owned && k->state != s && (c == GTAVI_GHOST_PLAYER || m->cur_veh_known)) {
        gtavi_ghost_state(m, c, s);
      }
      continue;
    }
    if (k->owned && k->step == req) {
      if (k->state == GTAVI_GHOST_S_UNVERIFIED || m->tick_count % GTAVI_GHOST_RECHECK_TICKS == 0) {
        if (gtavi_ghost_read(m, k->ent) != k->ours) {
          gtavi_ghost_drop(m, c, GTAVI_GHOST_S_SUPERSEDED);
        } else if (k->state == GTAVI_GHOST_S_UNVERIFIED) {
          gtavi_ghost_state(m, c, GTAVI_GHOST_S_ON);
        }
      }
      continue;
    }
    if (k->skip_step == req && gtavi_same_veh(k->skip_ent, e)) {
      continue;  // refused or lost on this entity at this step: not retried
    }
    gtavi_ghost_apply(m, c, e, ped, req);
  }
}

GTAVI_SHARED uint32_t gtavi_ghost_held(const gtavi_worker_mem* m) {
  const gtavi_ghost_ctl* const you = &m->ghost[GTAVI_GHOST_PLAYER];
  const gtavi_ghost_ctl* const veh = &m->ghost[GTAVI_GHOST_VEHICLE];
  return (you->owned ? GTAVI_HELD2_GHOST : 0u) | (veh->owned ? GTAVI_HELD2_GHOST_VEH : 0u);
}

static void gtavi_ghost_request(void* user, int32_t c, int32_t value) {
  if (user) {
    ((gtavi_worker_mem*)user)->ghost[c].req = value > 0 && value < GTAVI_GHOST_STEPS ? value : 0;
  }
}

void gtavi_feature_ghost_player(int row, int32_t value, void* user) {
  (void)row;
  gtavi_ghost_request(user, GTAVI_GHOST_PLAYER, value);
}

void gtavi_feature_ghost_vehicle(int row, int32_t value, void* user) {
  (void)row;
  gtavi_ghost_request(user, GTAVI_GHOST_VEHICLE, value);
}

const char* gtavi_ghost_unavailable(void* user, int32_t c) {
  const gtavi_worker_mem* m = (const gtavi_worker_mem*)user;
  (void)c;
  return m && !gtavi_ghost_bound(m) ? "Not in this build" : 0;
}

const char* gtavi_ghost_text(const void* user, int32_t c) {
  const gtavi_worker_mem* m = (const gtavi_worker_mem*)user;
  if (!m || c < 0 || c >= GTAVI_GHOST_COUNT) {
    return 0;
  }
  const int you = c == GTAVI_GHOST_PLAYER;
  const gtavi_ghost_ctl* const k = &m->ghost[c];
  switch (k->state) {
    case GTAVI_GHOST_S_ON:
      return you ? "On: your character is see-through"
                 : "On: the vehicle you are in is see-through";
    case GTAVI_GHOST_S_WAITING:
      return "Waiting for your character";
    case GTAVI_GHOST_S_NO_VEHICLE:
      return "Get in a vehicle to use it";
    case GTAVI_GHOST_S_GAME:
      return you ? "The game is already fading your character: left alone"
                 : "The game is already fading this vehicle: left alone";
    case GTAVI_GHOST_S_NOT_TAKEN:
      return k->owned ? "Change failed. Previous setting still active."
                      : "The game did not take it";
    case GTAVI_GHOST_S_SUPERSEDED:
      return "The game changed it back; not forced";
    case GTAVI_GHOST_S_RESTORED:
      return you ? "Off: your character was put back" : "Off: the vehicle was put back";
    case GTAVI_GHOST_S_RESETTING:
      return "Putting it back";
    case GTAVI_GHOST_S_UNVERIFIED:
      return "Putting it back was not confirmed";
    case GTAVI_GHOST_S_GONE:
      return you ? "That character is gone; nothing to put back"
                 : "That vehicle is gone; nothing to put back";
    default:
      return 0;
  }
}
