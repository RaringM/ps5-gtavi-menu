// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) RaringM
// Worker unit: Put Away and Apply Exactly's list of stows, wherever Put Away is offered.
// See weapons_stow.h and gameplay-params.h (INVENTORY_STOW_ITEM).
//
// A stow sends the played character's owned record of a weapon, carried, to the owned-not-carried
// state a fresh give leaves. Only a record in the weapon container's owned slot is ever asked: the
// stock path destroys a record in an unowned slot. The call only queues the edit, so a stow counts
// as done when HAS reads 0 while the same GUID is still that weapon's owned record.
//
// A list run (Apply Exactly) stows one weapon per tick. A refusal, an unverified stow or a stop
// ends it, and what it had sent away is asked back by its remembered GUID, one retrieve at a time.
// A weapon reads returned only when HAS reads 1 again; one whose readback never comes reads still
// put away. Nothing is asked back for another character, a mission or a player going down: the
// inventory the stow edited is no longer the one in play.
//
// A single Put Away is a finished choice, like a drop: Turn Off All and retirement leave the weapon
// put away. A press not yet sent is dropped; one already sent keeps verifying under the release
// (bounded by the verify window) and reads put away or not seen, from the readback, never silently.

#include "generated/catalog_weapons.h"
#include "menu/core/worker_internal.h"
#include "menu/features/weapons/weapons.h"
#include "menu/ui/menu_catalog.h"
#include "weapons_stow.h"

// Bound weakly, as the core's files do: a worker linked without the weapon catalog has nothing to
// put away.
#pragma weak gtavi_weapon_entries

// Ticks a queued stow or retrieve has for its readback before it counts as not seen.
#define GTAVI_WSTOW_VERIFY_FRAMES 90u
// Ticks the whole ask-back has: a release must always finish, and a weapon left put away is the
// game's own state, still owned. At the cap everything not read back reads still put away.
#define GTAVI_WSTOW_BACK_TICKS 600u

enum { GTAVI_WSTOW_IDLE = 0, GTAVI_WSTOW_VERIFY };
enum { GTAVI_WSTOW_PHASE_STOW = 0, GTAVI_WSTOW_PHASE_BACK };

static struct {
  // The one stow in flight: a press or the list's current weapon.
  uint32_t req;         // a press, taken by the next tick
  uint64_t generation;  // the press or list owns the whole run, including readback and return
  uint32_t spec;
  int32_t result;
  uint32_t tick;  // when the result was set
  uint32_t state;
  uint32_t frames;
  uint32_t inv;
  uint32_t guid[4];
  // The list run.
  uint32_t list[GTAVI_WGI_LIST_MAX];
  int32_t list_r[GTAVI_WGI_LIST_MAX];
  uint32_t list_inv[GTAVI_WGI_LIST_MAX];
  uint32_t list_guid[GTAVI_WGI_LIST_MAX][4];
  uint32_t list_n;
  uint32_t next;  // the next weapon to examine
  uint32_t cur;   // the weapon in flight
  uint32_t list_state;
  uint32_t list_tick;
  uint32_t phase;
  int32_t why;  // what ended the stow phase
  uint64_t list_model;
  // The retrieve in flight while asking back.
  uint32_t back_k;
  uint32_t back_state;
  uint32_t back_frames;
  uint32_t back_ticks;
  uint32_t back_wait;  // ticks the weapon at back_k has waited on a busy add or an open
  uint32_t settled;    // bit k: the k-th weapon's ask-back has its answer
  // Counts and the last hand reading, for the readout only.
  uint32_t hand;
  uint32_t sends;
  uint32_t verified;
  uint32_t unverified;
  uint32_t back_sends;
  uint32_t back_returned;
  uint32_t back_still_away;
} s_ws;
_Static_assert(GTAVI_WGI_LIST_MAX == 16u, "the readout's list arrays");

static uint32_t gtavi_wstow_now(const gtavi_worker_mem* m) {
  return m->tick_count ? m->tick_count : 1u;
}

static int gtavi_wstow_ready(gtavi_worker_mem* m) {
  return gtavi_wgi_natives(m) && GTAVI_NAT(m, INVENTORY_STOW_ITEM) &&
         GTAVI_NAT(m, GET_CURRENT_PED_WEAPON) && GTAVI_NAT(m, IS_PED_DEAD_OR_DYING) &&
         m->played_identity.coherent;
}

static int32_t gtavi_wstow_refusal(gtavi_worker_mem* m) {
  const int32_t r = gtavi_wgi_refusal(m);
  return r == GTAVI_WGI_R_STOPPED   ? GTAVI_WSTOW_R_STOPPED
         : r == GTAVI_WGI_R_MISSION ? GTAVI_WSTOW_R_MISSION
         : r == GTAVI_WGI_R_DEAD    ? GTAVI_WSTOW_R_DEAD
                                    : GTAVI_WSTOW_R_NONE;
}

// Dead or dying, asked directly: under retirement gtavi_wgi_refusal answers STOPPED before it asks.
static int gtavi_wstow_down(gtavi_worker_mem* m, const uint64_t h[2]) {
  return gtavi_ret_bool(GTAVI_ECALL1(m, IS_PED_DEAD_OR_DYING, h, GTAVI_PLAIN, 1));
}

static int gtavi_wstow_add_busy(const gtavi_worker_mem* m) {
  return gtavi_wgive_busy(m) || m->wgi_req || m->wgi_state != GTAVI_WGI_IDLE ||
         m->wgi_all_state == GTAVI_WGI_ALL_RUNNING;
}

static int gtavi_wstow_list_live(void) {
  return s_ws.list_state == GTAVI_WGI_ALL_RUNNING;
}

static void gtavi_wstow_end(gtavi_worker_mem* m, int32_t r) {
  s_ws.state = GTAVI_WSTOW_IDLE;
  s_ws.frames = 0;
  s_ws.result = r;
  s_ws.tick = gtavi_wstow_now(m);
}

// Every check before the stow, then the stow: PENDING when it was queued, else why nothing was sent
// (or REFUSED for a 0 from the game).
static int32_t gtavi_wstow_send(gtavi_worker_mem* m, uint32_t spec) {
  const uint64_t* h = m->played_identity.observed.h;
  s_ws.spec = spec;
  if (!gtavi_arm_has(m, GTAVI_ARM_PUT_AWAY) || !gtavi_wstow_ready(m)) {
    return GTAVI_WSTOW_R_UNAVAILABLE;
  }
  const int32_t refused = gtavi_wstow_refusal(m);
  if (refused) {
    return refused;
  }
  if (gtavi_wstow_add_busy(m)) {
    return GTAVI_WSTOW_R_BUSY;
  }
  if (!gtavi_has_spec(m, h, spec)) {
    return GTAVI_WSTOW_R_NOT_WITH_YOU;
  }
  // Hands that cannot be read may hold this weapon: nothing is stowed from them.
  const uint32_t hand = gtavi_wsc_read_hand(m, h);
  s_ws.hand = hand;
  if (!hand) {
    return GTAVI_WSTOW_R_UNAVAILABLE;
  }
  if (hand == spec) {
    return GTAVI_WSTOW_R_IN_HAND;
  }
  uint32_t inv = 0, guid[4] = {0, 0, 0, 0};
  if (!gtavi_wgi_open(m, h, &inv)) {
    return GTAVI_WSTOW_R_UNAVAILABLE;
  }
  const int n = gtavi_wgi_find(m, inv, spec, guid);
  if (n == 0) {
    return GTAVI_WSTOW_R_NOT_OWNED;
  }
  if (n != 1 || !gtavi_wgi_record_is(m, inv, guid, spec)) {
    return GTAVI_WSTOW_R_UNAVAILABLE;
  }
  if (!(uint32_t)GTAVI_CALL2(m, INVENTORY_STOW_ITEM, GTAVI_PLAIN, inv, gtavi_ptr_cell(guid))) {
    return GTAVI_WSTOW_R_REFUSED;
  }
  s_ws.inv = inv;
  gtavi_guid_copy(s_ws.guid, guid);
  s_ws.state = GTAVI_WSTOW_VERIFY;
  s_ws.frames = GTAVI_WSTOW_VERIFY_FRAMES;
  s_ws.sends++;
  return GTAVI_WSTOW_R_PENDING;
}

// One readback tick of the stow in flight: PENDING, or its result.
static int32_t gtavi_wstow_verify(gtavi_worker_mem* m) {
  const uint64_t* h = m->played_identity.observed.h;
  if (!gtavi_wstow_ready(m) || s_ws.generation != m->played_identity.generation) {
    return GTAVI_WSTOW_R_CHARACTER;
  }
  if (!gtavi_has_spec(m, h, s_ws.spec) && gtavi_wgi_record_is(m, s_ws.inv, s_ws.guid, s_ws.spec)) {
    s_ws.verified++;
    return GTAVI_WSTOW_R_VERIFIED;
  }
  if (s_ws.frames == 0 || --s_ws.frames == 0) {
    s_ws.unverified++;
    return GTAVI_WSTOW_R_UNVERIFIED;
  }
  return GTAVI_WSTOW_R_PENDING;
}

// --- The list run ---

// Whether the k-th weapon may be away because of this run: put away, or sent and never read back.
static int gtavi_wstow_sent_away(int32_t r) {
  return r == GTAVI_WSTOW_R_VERIFIED || r == GTAVI_WSTOW_R_UNVERIFIED || r == GTAVI_WSTOW_R_PENDING;
}

// The run's end. Its weapons went through the one-stow slot: cleared, so the Put Away page never
// shows a result no press of its own asked for.
static void gtavi_wstow_list_done(gtavi_worker_mem* m, uint32_t state) {
  s_ws.list_state = state;
  s_ws.list_tick = gtavi_wstow_now(m);
  if (state != GTAVI_WGI_ALL_RUNNING) {
    s_ws.spec = 0;
    s_ws.result = GTAVI_WSTOW_R_NONE;
  }
}

// The stow phase ends for `why`. The weapon in flight keeps PENDING (sent, unread) for the
// ask-back, the weapons not yet examined take `why`. `back`: ask back what was sent away; otherwise
// what was put away reads still put away.
static void gtavi_wstow_list_stop(gtavi_worker_mem* m, int32_t why, int back) {
  if (s_ws.state == GTAVI_WSTOW_VERIFY) {
    s_ws.state = GTAVI_WSTOW_IDLE;
    s_ws.frames = 0;
    s_ws.result = why;
    s_ws.tick = gtavi_wstow_now(m);
    s_ws.list_r[s_ws.cur] = GTAVI_WSTOW_R_PENDING;
    // The queued stow may still land: the ask-back needs its record to send a retrieve.
    s_ws.list_inv[s_ws.cur] = s_ws.inv;
    gtavi_guid_copy(s_ws.list_guid[s_ws.cur], s_ws.guid);
  }
  for (uint32_t k = s_ws.next; k < s_ws.list_n; ++k) {
    s_ws.list_r[k] = why;
  }
  s_ws.next = s_ws.list_n;
  s_ws.why = why;
  if (back) {
    s_ws.phase = GTAVI_WSTOW_PHASE_BACK;
    s_ws.back_state = GTAVI_WSTOW_IDLE;
    s_ws.back_ticks = 0;
    s_ws.back_wait = 0;
    s_ws.settled = 0;
    return;
  }
  for (uint32_t k = 0; k < s_ws.list_n; ++k) {
    if (s_ws.list_r[k] == GTAVI_WSTOW_R_VERIFIED) {
      s_ws.list_r[k] = GTAVI_WSTOW_R_STILL_AWAY;
    } else if (s_ws.list_r[k] == GTAVI_WSTOW_R_PENDING) {
      s_ws.list_r[k] = why;
    }
  }
  gtavi_wstow_list_done(m, GTAVI_WGI_ALL_CANCELLED);
}

// The k-th weapon's result after a stow phase that ended: one that would stop the run asks back.
static void gtavi_wstow_list_take(gtavi_worker_mem* m, int32_t r) {
  s_ws.list_r[s_ws.cur] = r;
  if (r == GTAVI_WSTOW_R_VERIFIED) {
    s_ws.list_inv[s_ws.cur] = s_ws.inv;
    gtavi_guid_copy(s_ws.list_guid[s_ws.cur], s_ws.guid);
    return;
  }
  if (r == GTAVI_WSTOW_R_PENDING || r == GTAVI_WSTOW_R_NOT_WITH_YOU ||
      r == GTAVI_WSTOW_R_NOT_OWNED || r == GTAVI_WSTOW_R_IN_HAND) {
    return;
  }
  if (r == GTAVI_WSTOW_R_UNVERIFIED) {
    s_ws.list_inv[s_ws.cur] = s_ws.inv;
    gtavi_guid_copy(s_ws.list_guid[s_ws.cur], s_ws.guid);
  }
  const int other =
      r == GTAVI_WSTOW_R_CHARACTER || r == GTAVI_WSTOW_R_MISSION || r == GTAVI_WSTOW_R_DEAD;
  gtavi_wstow_list_stop(m, r, !other);
}

static void gtavi_wstow_list_step(gtavi_worker_mem* m) {
  if (s_ws.state == GTAVI_WSTOW_VERIFY) {
    const int32_t r = gtavi_wstow_verify(m);
    if (r != GTAVI_WSTOW_R_PENDING) {
      gtavi_wstow_end(m, r);
      gtavi_wstow_list_take(m, r);
    }
    return;
  }
  if (!gtavi_wstow_ready(m) || s_ws.generation != m->played_identity.generation ||
      s_ws.list_model != m->player_model) {
    gtavi_wstow_list_stop(m, GTAVI_WSTOW_R_CHARACTER, 0);
    return;
  }
  if (s_ws.next >= s_ws.list_n) {
    gtavi_wstow_list_done(m, GTAVI_WGI_ALL_FINISHED);
    return;
  }
  s_ws.cur = s_ws.next++;
  const int32_t r = gtavi_wstow_send(m, s_ws.list[s_ws.cur]);
  if (r != GTAVI_WSTOW_R_PENDING) {
    gtavi_wstow_end(m, r);
  }
  gtavi_wstow_list_take(m, r);
}

// Everything still possibly away reads still put away: the ask-back cannot go on.
static void gtavi_wstow_back_abandon(gtavi_worker_mem* m) {
  for (uint32_t k = 0; k < s_ws.list_n; ++k) {
    if (!((s_ws.settled >> k) & 1u) && gtavi_wstow_sent_away(s_ws.list_r[k])) {
      s_ws.list_r[k] = GTAVI_WSTOW_R_STILL_AWAY;
    }
  }
  s_ws.back_state = GTAVI_WSTOW_IDLE;
  gtavi_wstow_list_done(m, GTAVI_WGI_ALL_CANCELLED);
}

// The k-th weapon's ask-back answer: final, and the scan moves past it.
static void gtavi_wstow_back_settle(uint32_t k, int32_t r) {
  s_ws.back_returned += r == GTAVI_WSTOW_R_RETURNED;
  s_ws.back_still_away += r == GTAVI_WSTOW_R_STILL_AWAY;
  s_ws.list_r[k] = r;
  s_ws.settled |= 1u << k;
  s_ws.back_wait = 0;
  s_ws.back_state = GTAVI_WSTOW_IDLE;
}

// What the k-th weapon reads when HAS already shows it with you before anything is asked back:
// returned when it had been seen put away, else (sent, never seen away) what it read, or the stop's
// reason for one in flight.
static int32_t gtavi_wstow_with_you_again(int32_t r) {
  return r == GTAVI_WSTOW_R_VERIFIED  ? GTAVI_WSTOW_R_RETURNED
         : r == GTAVI_WSTOW_R_PENDING ? s_ws.why
                                      : r;
}

// One tick of the ask-back: a retrieve sent, one read back, or the next weapon examined.
static void gtavi_wstow_back_step(gtavi_worker_mem* m) {
  const uint64_t* h = m->played_identity.observed.h;
  if (++s_ws.back_ticks > GTAVI_WSTOW_BACK_TICKS || !gtavi_wstow_ready(m) ||
      s_ws.generation != m->played_identity.generation || s_ws.list_model != m->player_model ||
      gtavi_player_in_mission_inventory(m) || gtavi_wstow_down(m, h)) {
    gtavi_wstow_back_abandon(m);
    return;
  }
  const uint32_t k = s_ws.back_k;
  if (s_ws.back_state == GTAVI_WSTOW_VERIFY) {
    if (gtavi_has_spec(m, h, s_ws.list[k])) {  // asked back and read back
      gtavi_wstow_back_settle(k, GTAVI_WSTOW_R_RETURNED);
    } else if (s_ws.back_frames == 0 || --s_ws.back_frames == 0) {
      gtavi_wstow_back_settle(k, GTAVI_WSTOW_R_STILL_AWAY);
    }
    return;
  }
  uint32_t i = 0;
  while (i < s_ws.list_n &&
         (((s_ws.settled >> i) & 1u) || !gtavi_wstow_sent_away(s_ws.list_r[i]))) {
    ++i;
  }
  if (i >= s_ws.list_n) {
    gtavi_wstow_list_done(m, GTAVI_WGI_ALL_CANCELLED);
    return;
  }
  const uint32_t spec = s_ws.list[i];
  if (gtavi_has_spec(m, h, spec)) {
    // A stow sent before the stop may still land: it is waited on within its own window, then
    // asked back if it went.
    if (s_ws.list_r[i] == GTAVI_WSTOW_R_PENDING && ++s_ws.back_wait < GTAVI_WSTOW_VERIFY_FRAMES) {
      s_ws.back_k = i;
      return;
    }
    gtavi_wstow_back_settle(i, gtavi_wstow_with_you_again(s_ws.list_r[i]));
    return;
  }
  uint32_t inv = 0;
  // A busy add or an inventory that cannot be opened this tick is waited on, within the weapon's
  // own window.
  if (gtavi_wstow_add_busy(m) || !gtavi_wgi_open(m, h, &inv)) {
    s_ws.back_k = i;
    if (++s_ws.back_wait >= GTAVI_WSTOW_VERIFY_FRAMES) {
      gtavi_wstow_back_settle(i, GTAVI_WSTOW_R_STILL_AWAY);
    }
    return;
  }
  // The same inventory and the same GUID, still that weapon's owned record, room for it, then the
  // retrieve: any check that fails leaves it put away, and says so.
  if (inv != s_ws.list_inv[i] || !gtavi_wgi_record_is(m, inv, s_ws.list_guid[i], spec) ||
      !gtavi_ret_bool(GTAVI_ECALL1(m, INVENTORY_WEAPON_HAS_ROOM, h, GTAVI_PLAIN,
                                   gtavi_ptr_cell(s_ws.list_guid[i]))) ||
      !(uint32_t)GTAVI_CALL2(m, INVENTORY_RETRIEVE_WEAPON, GTAVI_PINNED, inv,
                             gtavi_ptr_cell(s_ws.list_guid[i]))) {
    gtavi_wstow_back_settle(i, GTAVI_WSTOW_R_STILL_AWAY);
    return;
  }
  s_ws.back_k = i;
  s_ws.back_wait = 0;
  s_ws.back_state = GTAVI_WSTOW_VERIFY;
  s_ws.back_frames = GTAVI_WSTOW_VERIFY_FRAMES;
  s_ws.back_sends++;
}

// --- The menu's entries (weapons_stow.h) ---

void gtavi_feature_weapon_stow(int row, int32_t entry, void* user) {
  (void)row;
  gtavi_worker_mem* m = (gtavi_worker_mem*)user;
  const gtavi_catalog_entry* const entries = gtavi_weapon_entries;
  if (!m || m->release_all || !entries || entry < 0 || entry >= (int32_t)GTAVI_WEAPON_COUNT ||
      !entries[entry].id) {
    return;
  }
  if (s_ws.req || s_ws.state != GTAVI_WSTOW_IDLE || gtavi_wstow_list_live()) {
    return;  // one stow at a time: the rows read the one in flight as pending
  }
  s_ws.req = entries[entry].id;
  s_ws.generation = gtavi_weapon_player_generation(m);
  s_ws.spec = s_ws.req;
  s_ws.result = GTAVI_WSTOW_R_NONE;
}

int32_t gtavi_weapon_stow_result(const void* user, uint32_t entry_id) {
  const gtavi_worker_mem* m = (const gtavi_worker_mem*)user;
  if (!m || !entry_id || entry_id != s_ws.spec) {
    return GTAVI_WSTOW_R_NONE;
  }
  if (s_ws.req == entry_id || s_ws.state != GTAVI_WSTOW_IDLE) {
    return GTAVI_WSTOW_R_PENDING;
  }
  return s_ws.result && gtavi_recent(m, s_ws.tick) ? s_ws.result : GTAVI_WSTOW_R_NONE;
}

int32_t gtavi_weapon_stow_list(void* user, const uint32_t* specs, uint32_t n) {
  gtavi_worker_mem* m = (gtavi_worker_mem*)user;
  if (!m || !gtavi_arm_has(m, GTAVI_ARM_PUT_AWAY) || m->release_all || !specs || n == 0 ||
      n > GTAVI_WGI_LIST_MAX) {
    return GTAVI_WSTOW_R_UNAVAILABLE;
  }
  for (uint32_t i = 0; i < n; ++i) {
    if (!specs[i]) {
      return GTAVI_WSTOW_R_UNAVAILABLE;
    }
    for (uint32_t k = 0; k < i; ++k) {
      if (specs[k] == specs[i]) {
        return GTAVI_WSTOW_R_UNAVAILABLE;
      }
    }
  }
  if (s_ws.req || s_ws.state != GTAVI_WSTOW_IDLE || gtavi_wstow_list_live() ||
      gtavi_wstow_add_busy(m)) {
    return GTAVI_WSTOW_R_BUSY;
  }
  if (gtavi_player_in_mission_inventory(m)) {
    return GTAVI_WSTOW_R_MISSION;
  }
  // The run is for the character played at the request: a switch before its first step stops it.
  if (!gtavi_wstow_ready(m)) {
    return GTAVI_WSTOW_R_UNAVAILABLE;
  }
  for (uint32_t i = 0; i < GTAVI_WGI_LIST_MAX; ++i) {
    s_ws.list[i] = i < n ? specs[i] : 0;
    s_ws.list_r[i] = GTAVI_WSTOW_R_NONE;
    s_ws.list_inv[i] = 0;
    gtavi_zero_u32((volatile uint32_t*)s_ws.list_guid[i], 4u);
  }
  s_ws.list_n = n;
  s_ws.next = 0;
  s_ws.cur = 0;
  s_ws.phase = GTAVI_WSTOW_PHASE_STOW;
  s_ws.why = GTAVI_WSTOW_R_NONE;
  s_ws.generation = m->played_identity.generation;
  s_ws.list_model = m->player_model;
  s_ws.back_state = GTAVI_WSTOW_IDLE;
  gtavi_wstow_list_done(m, GTAVI_WGI_ALL_RUNNING);
  return GTAVI_WSTOW_R_NONE;
}

int32_t gtavi_weapon_stow_list_state(const void* user) {
  const gtavi_worker_mem* m = (const gtavi_worker_mem*)user;
  if (!m || (!gtavi_wstow_list_live() && !gtavi_recent(m, s_ws.list_tick))) {
    return GTAVI_WGI_ALL_IDLE;
  }
  return (int32_t)s_ws.list_state;
}

int32_t gtavi_weapon_stow_list_result(const void* user, uint32_t k) {
  return user && k < s_ws.list_n ? s_ws.list_r[k] : GTAVI_WSTOW_R_NONE;
}

// --- The worker's hooks ---

// The unit's state into the readout's stow_* fields.
static void gtavi_wstow_publish(gtavi_worker_mem* m) {
  m->stow_spec = s_ws.spec;
  m->stow_result = s_ws.result;
  m->stow_state = s_ws.state;
  m->stow_hand = s_ws.hand;
  m->stow_sends = s_ws.sends;
  m->stow_verified = s_ws.verified;
  m->stow_unverified = s_ws.unverified;
  m->stow_list_state = s_ws.list_state;
  m->stow_list_n = s_ws.list_n;
  m->stow_list_next = s_ws.next;
  m->stow_phase = s_ws.phase;
  m->stow_why = s_ws.why;
  m->stow_back_sends = s_ws.back_sends;
  m->stow_back_returned = s_ws.back_returned;
  m->stow_back_still_away = s_ws.back_still_away;
  m->stow_settled = s_ws.settled;
  for (uint32_t k = 0; k < GTAVI_WGI_LIST_MAX; ++k) {
    m->stow_list_spec[k] = s_ws.list[k];
    m->stow_list_r[k] = s_ws.list_r[k];
  }
}

static void gtavi_wstow_tick(gtavi_worker_mem* m);

void gtavi_worker_weapon_stow(void* user) {
  gtavi_worker_mem* m = (gtavi_worker_mem*)user;
  if (!m) {
    return;
  }
  gtavi_wstow_tick(m);
  gtavi_wstow_publish(m);
}

static void gtavi_wstow_tick(gtavi_worker_mem* m) {
  if (gtavi_wstow_list_live()) {
    if (m->release_all && s_ws.phase == GTAVI_WSTOW_PHASE_STOW) {
      gtavi_wstow_list_stop(m, GTAVI_WSTOW_R_STOPPED, 1);
    }
    if (s_ws.phase == GTAVI_WSTOW_PHASE_BACK) {
      gtavi_wstow_back_step(m);
    } else {
      gtavi_wstow_list_step(m);
    }
    return;
  }
  if (m->release_all && s_ws.req) {
    s_ws.req = 0;
    gtavi_wstow_end(m, GTAVI_WSTOW_R_STOPPED);  // never sent
    return;
  }
  if (s_ws.state == GTAVI_WSTOW_VERIFY) {
    const int32_t r = gtavi_wstow_verify(m);
    if (r != GTAVI_WSTOW_R_PENDING) {
      gtavi_wstow_end(m, r);
    }
    return;
  }
  if (m->release_all) {
    return;
  }
  const uint32_t req = s_ws.req;
  s_ws.req = 0;
  if (req && s_ws.generation != m->played_identity.generation) {
    gtavi_wstow_end(m, GTAVI_WSTOW_R_CHARACTER);  // a switch since the press: nothing sent
    return;
  }
  if (req) {
    const int32_t r = gtavi_wstow_send(m, req);
    if (r != GTAVI_WSTOW_R_PENDING) {
      gtavi_wstow_end(m, r);
    }
  }
}

// A list run, or a single stow still verifying: the release waits for either to read back.
uint32_t gtavi_weapon_stow_held(const void* user) {
  return user && (gtavi_wstow_list_live() || s_ws.state == GTAVI_WSTOW_VERIFY) ? 1u : 0u;
}

GTAVI_SHARED gtavi_job_phase gtavi_stow_job_state(const gtavi_worker_mem* m) {
  if (s_ws.req || (gtavi_wstow_list_live() && !s_ws.next && s_ws.phase == GTAVI_WSTOW_PHASE_STOW &&
                   s_ws.state == GTAVI_WSTOW_IDLE)) {
    return GTAVI_JOB_WAITING;
  }
  return gtavi_weapon_stow_held(m) ? GTAVI_JOB_RUNNING : GTAVI_JOB_IDLE;
}

void gtavi_weapon_stow_stop(void* user) {
  gtavi_worker_mem* m = (gtavi_worker_mem*)user;
  if (!m) {
    return;
  }
  if (gtavi_wstow_list_live()) {
    if (s_ws.phase == GTAVI_WSTOW_PHASE_STOW) {
      gtavi_wstow_list_stop(m, GTAVI_WSTOW_R_STOPPED, 1);
    }
    return;
  }
  if (s_ws.req) {
    s_ws.req = 0;
    // Never sent; a stow already in verify finishes from the readback.
    gtavi_wstow_end(m, GTAVI_WSTOW_R_STOPPED);
  }
}
