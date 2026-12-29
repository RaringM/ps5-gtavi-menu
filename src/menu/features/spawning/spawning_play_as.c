// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) RaringM
// People > Play As (take control of a person or a model, return, the control witness): one worker
// unit. Contracts in spawning.h (GTAVI_PA_*); the core's helpers are declared in
// worker_internal.h.

#include "menu/core/worker_internal.h"
#include "menu/features/people/people.h"
#include "menu/features/spawning/spawning.h"
#include "menu/features/teleport/teleport.h"

// --- People > Play As (contracts in spawning.h, GTAVI_PA_*). ---

static char s_pa_block_text[48];  // "Turn off <name> first" (outlives the frame, as op text must)

// Play As a Model creates a person (the copy) for one take, so the copy goes after the return, or
// at once if that take ends without it. It is one of the menu's spawned people, so Dismiss deletes
// it and its departure record proves that. Another take waits while the removal is under way
// (gtavi_play_as_take_unavailable) and never clears it.
//
// This is the time after the return lands before the removal is asked for.
#define GTAVI_PA_BODY_SETTLE_TICKS 15u
// How long it is asked for while nobody reads as the player or another People order waits.
#define GTAVI_PA_BODY_TRY_TICKS GTAVI_ALL_OFF_SETTLE_TICKS
static char s_pa_back_text[72];
static char s_pa_model_why[48];  // "Turn off <feature> first", before a character is created

static void gtavi_pa_copy_clear(gtavi_pa_copy* c) {
  c->id = 0;
  c->model = c->h[0] = c->h[1] = c->ptr = 0;
}

// Actor `id` as a copy: spawned by the menu, wearing the model Play As a Model asked for.
static int gtavi_pa_copy_record(const gtavi_worker_mem* m, uint32_t id, gtavi_pa_copy* c) {
  gtavi_pa_copy_clear(c);
  c->id = id;
  const int s = id ? gtavi_ac_slot(m, id) : -1;
  if (s < 0 || !m->actors[s].spawned || !m->pa_model_hash ||
      m->actors[s].model != m->pa_model_hash) {
    return 0;
  }
  c->model = m->actors[s].model;
  c->h[0] = m->actors[s].h[0];
  c->h[1] = m->actors[s].h[1];
  c->ptr = m->actors[s].ptr;
  return 1;
}

// Copy `c` is still on the roster as the person the menu made: the menu's to remove.
static int gtavi_pa_copy_owned(const gtavi_worker_mem* m, const gtavi_pa_copy* c) {
  const int s = c->id ? gtavi_ac_slot(m, c->id) : -1;
  return s >= 0 && c->model && m->actors[s].spawned && m->actors[s].model == c->model &&
         m->actors[s].h[0] == c->h[0] && m->actors[s].h[1] == c->h[1] && m->actors[s].ptr == c->ptr;
}

// Copy `c` is to go, from `wait` updates on, and is nobody's take any more. A Turn Off All under
// way waits for it as well.
static void gtavi_pa_copy_leave(gtavi_worker_mem* m, gtavi_pa_copy* c, uint32_t wait) {
  if (gtavi_pa_copy_owned(m, c)) {
    gtavi_pa_copy* const l = &m->pa_leaving[gtavi_ac_slot(m, c->id)];
    l->id = c->id;
    l->leave_tick = m->tick_count + wait;
    l->model = c->model;
    l->h[0] = c->h[0];
    l->h[1] = c->h[1];
    l->ptr = c->ptr;
    gtavi_release_play_as_copy(m, c == &m->pa_body);
  }
  gtavi_pa_copy_clear(c);
}

// The copy's departure record, when it has one: the removal's outcome whoever asked for it.
static int gtavi_pa_copy_departed(const gtavi_worker_mem* m, uint32_t id,
                                  gtavi_actor_depart_info* d) {
  d->outcome = GTAVI_DEPART_NONE;  // the one field read: no whole-struct copy in the blob
  return id && gtavi_actor_departure_of(m, id, d);
}

// The removal of copy `id` (0 = of any copy) is still asked for, or sent and not yet confirmed
// either way.
static int gtavi_pa_removing(const gtavi_worker_mem* m, uint32_t id) {
  for (uint32_t s = 0; s < GTAVI_ACTORS_MAX; ++s) {
    const gtavi_pa_copy* const c = &m->pa_leaving[s];
    gtavi_actor_depart_info d;
    if (!c->id || (id && c->id != id)) {
      continue;
    }
    if (gtavi_pa_copy_departed(m, c->id, &d)
            ? d.outcome == GTAVI_DEPART_PENDING
            : gtavi_pa_copy_owned(m, c) &&
                  (int32_t)(m->tick_count - c->leave_tick) < (int32_t)GTAVI_PA_BODY_TRY_TICKS) {
      return 1;
    }
  }
  return 0;
}

// The row text and state of each GTAVI_PA_R_*.
static const struct {
  int32_t status;
  const char* text;
} k_pa_results[] = {
    {GTAVI_STATUS_NONE, 0},
    {GTAVI_STATUS_PENDING, "Taking control"},
    {GTAVI_STATUS_PENDING, "Returning"},
    {GTAVI_STATUS_DONE, "In control"},
    {GTAVI_STATUS_FAILED, "The change did not show"},
    {GTAVI_STATUS_DONE, "Back as your character"},
    {GTAVI_STATUS_FAILED, "Return not confirmed"},
    {GTAVI_STATUS_FAILED, "Your character is gone"},
    {GTAVI_STATUS_FAILED, "Someone else is in control"},
    {GTAVI_STATUS_FAILED, "Nobody suitable nearby"},
    {GTAVI_STATUS_FAILED, "Not on foot"},
    {GTAVI_STATUS_FAILED, "Not while you are down"},
    {GTAVI_STATUS_FAILED, "Turn a feature off first"},
    {GTAVI_STATUS_FAILED, "Already controlling someone"},
    {GTAVI_STATUS_FAILED, "Nothing to return from"},
    {GTAVI_STATUS_FAILED, "Not during a story mission"},
    {GTAVI_STATUS_FAILED, "Not available right now"},
    {GTAVI_STATUS_FAILED, "Back, but your character changed: check them"},
    {GTAVI_STATUS_FAILED, "That person is no longer here"},
    {GTAVI_STATUS_PENDING, "Creating that character"},
    {GTAVI_STATUS_FAILED, "Could not create that character"},
    {GTAVI_STATUS_CANCELLED, "Stopped"},
    {GTAVI_STATUS_FAILED, "Your character was replaced"},
    {GTAVI_STATUS_CANCELLED, "Stopped: your character changed"},
    {GTAVI_STATUS_FAILED, "Could not check your character"},
    {GTAVI_STATUS_FAILED, "Only your own people near: play them from People"},
    {GTAVI_STATUS_FAILED, "Wait: the last change may still show"},
    {GTAVI_STATUS_FAILED, "Wait for the change to show"},
};
_Static_assert(sizeof(k_pa_results) / sizeof(k_pa_results[0]) == GTAVI_PA_R_LAST + 1,
               "a state per result");

// One notification per request (a menu press, an accepted Play As a Model, an automatic return):
// its first refusal or cancellation. Retries say nothing more; the row follows the latest result.
static void gtavi_pa_notify_arm(gtavi_worker_mem* m) {
  m->pa_notify = 1;
}

static void gtavi_pa_refusal_toast(gtavi_worker_mem* m, int32_t r) {
  if (!m->pa_notify || r < 0 || r > GTAVI_PA_R_LAST) {
    return;
  }
  const int32_t status = k_pa_results[r].status;
  if (status != GTAVI_STATUS_FAILED && status != GTAVI_STATUS_CANCELLED) {
    return;
  }
  m->pa_notify = 0;
  gtavi_worker_toast(m, status == GTAVI_STATUS_CANCELLED ? GTAVI_TOAST_WARN : GTAVI_TOAST_ERROR,
                     k_pa_results[r].text);
}

static int gtavi_pa_natives(const gtavi_worker_mem* m) {
  return m->entity_resolver && GTAVI_NAT(m, CHANGE_PLAYER_PED) && GTAVI_NAT(m, GET_PLAYER_PED) &&
         GTAVI_NAT(m, GET_PLAYER_INDEX) && GTAVI_NAT(m, DOES_ENTITY_EXIST) &&
         GTAVI_NAT(m, IS_ENTITY_A_VEHICLE) && GTAVI_NAT(m, IS_PED_HUMAN) &&
         GTAVI_NAT(m, IS_PED_A_PLAYER) && GTAVI_NAT(m, IS_PED_DEAD_OR_DYING) &&
         GTAVI_NAT(m, IS_ENTITY_A_MISSION_ENTITY) && GTAVI_NAT(m, IS_PED_ON_FOOT) &&
         GTAVI_NAT(m, GET_ENTITY_MODEL) && GTAVI_NAT(m, GET_ENTITY_COORDS);
}

static uint32_t gtavi_pa_age(const gtavi_worker_mem* m) {
  return m->tick_count - m->pa_take_at;
}

// This update as pa_return_at records it. Odd, so that 0 can mean no return whatever the count is.
static uint32_t gtavi_pa_mark(const gtavi_worker_mem* m) {
  return m->tick_count << 1 | 1u;
}

static uint32_t gtavi_pa_return_age(const gtavi_worker_mem* m) {
  return (gtavi_pa_mark(m) - m->pa_return_at) >> 1;
}

// A return was sent and is still being read back.
static int gtavi_pa_returning(const gtavi_worker_mem* m) {
  return m->pa_return_at && gtavi_pa_return_age(m) < GTAVI_PA_VERIFY_FRAMES;
}

GTAVI_SHARED int gtavi_pa_late(const gtavi_worker_mem* m) {
  return m->pa_route == GTAVI_PA_ROUTE_SENT && gtavi_pa_age(m) < GTAVI_PA_LATE_TICKS;
}

// A return is owed, or one is unanswered. After "home" a missing reading proves nothing either way.
static int gtavi_pa_owed(const gtavi_worker_mem* m) {
  return m->pa_route == GTAVI_PA_ROUTE_SENT || m->pa_route == GTAVI_PA_ROUTE_AWAY ||
         (m->pa_route == GTAVI_PA_ROUTE_REST && m->pa_read == GTAVI_PA_READ_NONE) ||
         gtavi_pa_returning(m);
}

GTAVI_SHARED int gtavi_pa_copy_here(const gtavi_worker_mem* m) {
  for (uint32_t s = 0; s < GTAVI_ACTORS_MAX; ++s) {
    if (gtavi_pa_copy_owned(m, &m->pa_leaving[s])) {
      return 1;
    }
  }
  return 0;
}

GTAVI_SHARED int gtavi_pa_held(const gtavi_worker_mem* m) {
  if (m->release_all) {
    return gtavi_pa_owed(m) && m->tick_count - m->release_start_tick < GTAVI_ALL_OFF_SETTLE_TICKS;
  }
  return m->pa_route == GTAVI_PA_ROUTE_AWAY ||
         (gtavi_pa_late(m) &&
          (gtavi_pa_age(m) < GTAVI_PA_VERIFY_FRAMES || m->pa_read != GTAVI_PA_READ_P));
}

static int32_t gtavi_pa_shown(const gtavi_worker_mem* m) {
  if (m->pa_route == GTAVI_PA_ROUTE_NONE) {
    return GTAVI_PA_S_IDLE;
  }
  if (gtavi_pa_returning(m)) {
    return GTAVI_PA_S_RETURNING;
  }
  if (m->pa_route == GTAVI_PA_ROUTE_SENT && gtavi_pa_age(m) < GTAVI_PA_VERIFY_FRAMES) {
    return GTAVI_PA_S_ENTERING;
  }
  if (m->pa_read == GTAVI_PA_READ_T && !m->pa_return_at) {
    return GTAVI_PA_S_POSSESSED;
  }
  return m->pa_read == GTAVI_PA_READ_P ||
                 (m->pa_route == GTAVI_PA_ROUTE_REST && m->pa_read == GTAVI_PA_READ_SOMEONE)
             ? GTAVI_PA_S_WATCH
             : GTAVI_PA_S_UNRESOLVED;
}

// Why a take or a return cannot be sent now, as a result code (NONE = it can). The rows and the
// worker ask the same question.
static int gtavi_pa_lost_home(const gtavi_worker_mem* m) {
  return m->pa_read == GTAVI_PA_READ_T && m->pa_p_gone;
}

static int32_t gtavi_pa_take_lock(const gtavi_worker_mem* m) {
  // Nobody confirmed as the player may be T under a new handle: another take would store them as
  // the way home, and P would be lost. Return comes first.
  const int unsure = m->pa_route != GTAVI_PA_ROUTE_NONE && m->pa_read == GTAVI_PA_READ_NONE;
  return gtavi_pa_returning(m)                ? GTAVI_PA_R_WAIT
         : gtavi_pa_late(m)                   ? GTAVI_PA_R_LATE
         : m->pa_route != GTAVI_PA_ROUTE_AWAY ? (unsure ? GTAVI_PA_R_UNCONFIRMED : GTAVI_PA_R_NONE)
         : gtavi_pa_lost_home(m)              ? GTAVI_PA_R_GONE
                                              : GTAVI_PA_R_ACTIVE;
}

static int32_t gtavi_pa_return_lock(const gtavi_worker_mem* m) {
  if (gtavi_pa_returning(m) || gtavi_pa_shown(m) == GTAVI_PA_S_ENTERING) {
    return GTAVI_PA_R_WAIT;
  }
  if (gtavi_pa_late(m) && m->pa_read == GTAVI_PA_READ_P) {
    return GTAVI_PA_R_LATE;
  }
  return !gtavi_pa_owed(m)       ? GTAVI_PA_R_NOTHING
         : gtavi_pa_lost_home(m) ? GTAVI_PA_R_GONE
                                 : GTAVI_PA_R_NONE;
}

static void gtavi_pa_end(gtavi_worker_mem* m, int32_t row, int32_t r) {
  m->pa_result = r;
  m->pa_last = row;
  m->pa_tick = m->tick_count ? m->tick_count : 1u;
  gtavi_pa_refusal_toast(m, r);
}

// Everything about P and T is dropped (after a verified return, or with no way back left).
static void gtavi_pa_forget(gtavi_worker_mem* m) {
  m->pa_route = GTAVI_PA_ROUTE_NONE;
  m->pa_read = GTAVI_PA_READ_NONE;
  m->pa_p_gone = 0;
  m->pa_return_at = 0;
  m->pa_return_wait = 0;
  m->pa_auto_sent = 0;
  m->pa_p[0] = m->pa_p[1] = m->pa_p_ptr = 0;
  m->pa_t[0] = m->pa_t[1] = m->pa_t_ptr = 0;
}

static int gtavi_pa_is(const uint64_t h[2], uint64_t ptr, const uint64_t ref[2], uint64_t ref_ptr) {
  return h[0] == ref[0] && h[1] == ref[1] && ptr == ref_ptr;
}

GTAVI_SHARED int gtavi_pa_player_now(gtavi_worker_mem* m, uint64_t h[2], uint64_t* ptr) {
  *ptr = m->entity_resolver ? gtavi_player_ped_ptr(m) : 0;
  return *ptr && gtavi_player_handle(m, h) && gtavi_entity_addr(m, h) == *ptr;
}

// The one transfer: CHANGE_PLAYER_PED(pa_index, ped, 0, 1, 0), as the home script, in the form the
// game's arcade script uses (VM 0586A7). Cell 3 affects how an incoming ped in state 3 is handled,
// cell 4 is passed on to the updates of both peds, cell 5 selects an extra update of the outgoing
// one. None of them guarantees a visible person or free movement. The readback starts on the next
// tick, after a game update.
static void gtavi_pa_send(gtavi_worker_mem* m, const uint64_t ped[2], int back) {
  const uint64_t player = gtavi_player_ped_ptr(m);
  uint64_t* const a = m->world_call.args;
  a[0] = (uint64_t)(int64_t)m->pa_index;
  a[1] = ped[0];
  a[2] = ped[1];
  a[3] = 0;  // the Story handover passes (b, 0, 0) instead
  a[4] = 1;
  a[5] = 0;
  m->pa_last_bool = gtavi_ret_bool(gtavi_invoke(m, GTAVI_N_CHANGE_PLAYER_PED, 6, GTAVI_PINNED));
  gtavi_send_ask_again(m);
  const uint64_t now = gtavi_player_ped_ptr(m);
  if (back) {
    m->pa_return_at = gtavi_pa_mark(m);
  } else {
    m->pa_take_at = m->tick_count;
  }
  m->pa_sw_ticks[back] = 0;
  m->pa_sw_direct[back] = now && now == (back ? m->pa_p_ptr : m->pa_t_ptr) ? GTAVI_PA_SW_ARRIVED
                          : now && now == player                           ? GTAVI_PA_SW_UNCHANGED
                                                                           : GTAVI_PA_SW_OTHER;
  m->pa_sends++;

  // The transfer may already have taken effect. Invalidate the pre-input observation for
  // later units without transferring this tick's presses to a newly controlled character.
  const gtavi_applied_ped* before = &m->played_identity.observed;
  uint64_t live[2];
  if (m->played_identity.coherent &&
      (!gtavi_player_handle(m, live) ||
       !gtavi_pa_is(live, gtavi_player_ped_ptr(m), before->h, before->ped) ||
       gtavi_entity_addr(m, live) != before->ped)) {
    m->played_identity.coherent = 0;
  }
}

// What of the actors still refuses a transfer: a bodyguard's player-side guard (applied to whoever
// is the player) or a spawn in flight (its claim stamps the current player). GTAVI_HELD_ACTORS
// when either holds, else 0.
static uint32_t gtavi_pa_actors_block(const gtavi_worker_mem* m) {
  int guard = m->bg_guard_applied != 0 || m->psp_state != GTAVI_PSP_IDLE;
  for (uint32_t i = 0; i < GTAVI_ACTORS_MAX; ++i) {
    guard |= m->actors[i].state != GTAVI_ACTOR_FREE && m->actors[i].bodyguard;
  }
  return guard ? GTAVI_HELD_ACTORS : 0u;
}

static int gtavi_pa_blocked(gtavi_worker_mem* m, int32_t row) {
  const uint32_t b = (m->held_mask & GTAVI_PA_BLOCK_MASK) | gtavi_pa_actors_block(m);
  m->pa_block = b;
  if (b) {
    gtavi_pa_end(m, row, GTAVI_PA_R_BLOCKED);
  }
  return b != 0;
}

// One read-only sample of the item a ped has selected (its GUID, GTAVI_PA_EQ_*); g is zeroed first.
// A failure does not tell empty hands from an unresolved item, and a success with zero words is not
// a normal answer, so both count as unreadable. Nothing here ever reports empty hands.
static int32_t gtavi_pa_eq_read(gtavi_worker_mem* m, const uint64_t h[2], uint32_t g[4]) {
  gtavi_zero_u32(g, 4);
  if (!GTAVI_NAT(m, GET_PED_CURRENT_WEAPON_GUID) ||
      !gtavi_ret_bool(GTAVI_ECALL0(m, DOES_ENTITY_EXIST, h, GTAVI_PLAIN)) ||
      !gtavi_ret_bool(
          GTAVI_ECALL1(m, GET_PED_CURRENT_WEAPON_GUID, h, GTAVI_PLAIN, gtavi_ptr_cell(g)))) {
    gtavi_zero_u32(g, 4);
    return GTAVI_PA_EQ_UNREADABLE;
  }
  return (g[0] | g[1] | g[2] | g[3]) ? GTAVI_PA_EQ_ITEM : GTAVI_PA_EQ_UNREADABLE;
}

static int32_t gtavi_pa_eq_compare(int32_t sa, const uint32_t a[4], int32_t sb,
                                   const uint32_t b[4]) {
  if (sa == GTAVI_PA_EQ_UNREADABLE || sb == GTAVI_PA_EQ_UNREADABLE || !sa || !sb) {
    return GTAVI_PA_EQ_CMP_UNKNOWN;
  }
  return (sa == sb && a[0] == b[0] && a[1] == b[1] && a[2] == b[2] && a[3] == b[3])
             ? GTAVI_PA_EQ_CMP_SAME
             : GTAVI_PA_EQ_CMP_CHANGED;
}

// The settled sample, GTAVI_PA_EQ_SETTLE ticks after a return landed (runs in any state).
static void gtavi_pa_eq_tick(gtavi_worker_mem* m) {
  if (!m->pa_eq_wait || --m->pa_eq_wait) {
    return;
  }
  m->pa_eq_settled_st = gtavi_pa_eq_read(m, m->pa_eq_p, m->pa_eq_settled);
  m->pa_eq_cmp = gtavi_pa_eq_compare(m->pa_eq_before_st, m->pa_eq_before, m->pa_eq_settled_st,
                                     m->pa_eq_settled);
}

// Control witness (read-only). Reset at each take; the readings stay for the readout afterwards.
static int64_t gtavi_pa_story_key(gtavi_worker_mem* m) {
  if (!GTAVI_NAT(m, STORY_CHARACTER_KEY)) {
    return 0;
  }
  m->pa_key_reads++;
  m->world_call.args[0] = (uint64_t)(int64_t)m->pa_index;
  return (int64_t)gtavi_invoke(m, GTAVI_N_STORY_CHARACTER_KEY, 1, GTAVI_PLAIN);
}

static void gtavi_pa_cw_reset(gtavi_worker_mem* m) {
  m->pa_cw_t_player = m->pa_cw_p_player = m->pa_cw_back_t = m->pa_cw_back_p = -1;
  m->pa_cw_samples = m->pa_cw_stick = m->pa_cw_idle = 0;
  m->pa_cw_t_stick = m->pa_cw_t_idle = m->pa_cw_p_stick = 0.0f;
  m->pa_cw_have = 0;
  m->pa_cw_verdict = GTAVI_PA_CW_NONE;
}

static int32_t gtavi_pa_cw_is_player(gtavi_worker_mem* m, const uint64_t h[2]) {
  if (!gtavi_ret_bool(GTAVI_ECALL0(m, DOES_ENTITY_EXIST, h, GTAVI_PLAIN))) {
    return -1;
  }
  return gtavi_ret_bool(GTAVI_ECALL0(m, IS_PED_A_PLAYER, h, GTAVI_PLAIN)) ? 1 : 0;
}

// One step of a ped's path: the distance from its last sample (0 when either is missing or the
// step is a jump, such as a teleport), and the new sample kept.
static float gtavi_pa_cw_step(gtavi_worker_mem* m, const uint64_t h[2], float last[3],
                              uint32_t bit) {
  float xyz[3];
  if (!gtavi_entity_xyz(m, h, xyz)) {
    m->pa_cw_have &= ~bit;
    return 0.0f;
  }
  float d = 0.0f;
  if (m->pa_cw_have & bit) {
    d = gtavi_dist3(xyz, last);
    d = d > GTAVI_PA_CW_STEP_MAX_M ? 0.0f : d;
  }
  last[0] = xyz[0];
  last[1] = xyz[1];
  last[2] = xyz[2];
  m->pa_cw_have |= bit;
  return d;
}

static int32_t gtavi_pa_cw_judge(const gtavi_worker_mem* m) {
  if (!m->pa_cw_stick && !m->pa_cw_idle) {
    return m->pa_cw_samples ? GTAVI_PA_CW_NO_PAD : GTAVI_PA_CW_NONE;
  }
  if (m->pa_cw_stick < GTAVI_PA_CW_MIN_TICKS) {
    return GTAVI_PA_CW_TOO_LITTLE;
  }
  if (m->pa_cw_t_player != 1 || m->pa_cw_p_player != 0) {
    return GTAVI_PA_CW_NOT_PLAYER;
  }
  if (m->pa_cw_t_stick < GTAVI_PA_CW_MIN_M) {
    return GTAVI_PA_CW_NO_RESPONSE;
  }
  if (m->pa_cw_idle < GTAVI_PA_CW_MIN_TICKS) {
    return GTAVI_PA_CW_NEED_IDLE;
  }
  // Rates per tick: centred movement at half the stick rate or more cannot be attributed.
  const float stick_rate = m->pa_cw_t_stick / (float)m->pa_cw_stick;
  const float idle_rate = m->pa_cw_t_idle / (float)m->pa_cw_idle;
  return idle_rate * 2.0f >= stick_rate ? GTAVI_PA_CW_ANYWAY : GTAVI_PA_CW_FOLLOWS;
}

// Every menu-closed tick while T reads as the player: both paths, and both player reads every
// GTAVI_PA_CW_PLAYER_PERIOD samples. Nothing is written to either ped.
static void gtavi_pa_cw_sample(gtavi_worker_mem* m) {
  if (m->core.state.open || m->core.state.wheel) {
    return;  // the menu takes the stick while it is open
  }
  if (m->pa_cw_samples == 0) {
    m->pa_key_in = gtavi_pa_story_key(m);
  }
  if (m->pa_cw_samples++ % GTAVI_PA_CW_PLAYER_PERIOD == 0) {
    m->pa_cw_t_player = gtavi_pa_cw_is_player(m, m->pa_t);
    m->pa_cw_p_player = gtavi_pa_cw_is_player(m, m->pa_p);
  }
  const float dt = gtavi_pa_cw_step(m, m->pa_t, m->pa_cw_t_xyz, 1u);
  const float dp = gtavi_pa_cw_step(m, m->pa_p, m->pa_cw_p_xyz, 2u);
  const uint32_t an = m->pad_analog;  // 0 = nothing published: neither stick nor idle
  if (an) {
    const int32_t x = (int32_t)(an & 0xffu) - 0x80, y = (int32_t)((an >> 8) & 0xffu) - 0x80;
    const int off = x > GTAVI_PA_CW_DEADZONE || x < -GTAVI_PA_CW_DEADZONE ||
                    y > GTAVI_PA_CW_DEADZONE || y < -GTAVI_PA_CW_DEADZONE;
    if (off) {
      m->pa_cw_stick++;
      m->pa_cw_t_stick += dt;
      m->pa_cw_p_stick += dp;
    } else {
      m->pa_cw_idle++;
      m->pa_cw_t_idle += dt;
    }
  }
  m->pa_cw_verdict = gtavi_pa_cw_judge(m);
}

// P as snapshotted: it exists, wears the same model and is not dead or dying.
static int gtavi_pa_p_intact(gtavi_worker_mem* m) {
  return gtavi_ret_bool(GTAVI_ECALL0(m, DOES_ENTITY_EXIST, m->pa_p, GTAVI_PLAIN)) &&
         GTAVI_ECALL0(m, GET_ENTITY_MODEL, m->pa_p, GTAVI_PLAIN) == m->pa_p_model &&
         !gtavi_ret_bool(GTAVI_ECALL1(m, IS_PED_DEAD_OR_DYING, m->pa_p, GTAVI_PLAIN, 1));
}

static void gtavi_pa_home(gtavi_worker_mem* m) {
  float now[3];
  if (!gtavi_entity_xyz(m, m->pa_p, now)) {
    m->pa_home = GTAVI_PA_HOME_UNREAD;
    return;
  }
  m->pa_home_dist = gtavi_dist3(now, m->pa_p_home);
  if (m->pa_home_dist <= GTAVI_PA_HOME_M) {
    m->pa_home = GTAVI_PA_HOME_NEAR;
  } else if (!gtavi_teleport_to_coord(m, m->pa_p_home[0], m->pa_p_home[1], m->pa_p_home[2])) {
    m->pa_home = GTAVI_PA_HOME_BUSY;
  } else {
    m->pa_home = GTAVI_PA_HOME_SENT;
    m->pa_home_sent++;
  }
}

// P reads as the player again: verified (BACK) only when P is still intact; otherwise the transfer
// is over but the result names the change. A take that was never read has moved nobody and has not
// used its copy.
static void gtavi_pa_back(gtavi_worker_mem* m) {
  const int intact = gtavi_pa_p_intact(m);
  const int undo = intact && !m->release_all && m->pa_route == GTAVI_PA_ROUTE_AWAY;
  if (undo) {
    gtavi_pa_home(m);  // P is the player again: the teleport moves P
  }
  m->pa_key_back = gtavi_pa_story_key(m);
  m->pa_cw_back_p = gtavi_pa_cw_is_player(m, m->pa_p);
  m->pa_cw_back_t = gtavi_pa_cw_is_player(m, m->pa_t);
  m->pa_eq_back_st = gtavi_pa_eq_read(m, m->pa_p, m->pa_eq_back);
  m->pa_eq_p[0] = m->pa_p[0];
  m->pa_eq_p[1] = m->pa_p[1];
  m->pa_eq_wait = GTAVI_PA_EQ_SETTLE;
  m->pa_verified += intact ? 1u : 0u;
  if (intact) {
    // P's model was just read. The periodic model sample can lag by GTAVI_HEALTH_SAMPLE_PERIOD
    // ticks. Until it caught up, the menu's people would take the played model for a character
    // change, and every follower would be released along with the body just left.
    m->player_model = m->pa_p_model;
  }
  // A return with no copy of its own says nothing of an earlier one.
  m->pa_back_id = m->pa_route == GTAVI_PA_ROUTE_AWAY ? m->pa_body.id : 0u;
  if (m->pa_route == GTAVI_PA_ROUTE_AWAY) {
    // Whatever became of P, they are the player: the copy is used up.
    gtavi_pa_copy_leave(m, &m->pa_body, GTAVI_PA_BODY_SETTLE_TICKS);
    gtavi_pa_forget(m);
  }
  gtavi_pa_end(m, GTAVI_PA_REQ_RETURN, intact ? GTAVI_PA_R_BACK : GTAVI_PA_R_BACK_CHANGED);
}

// Return to P, by exact handle and CPed*. GONE when P no longer exists, has another model or is
// dead; REPLACED when P's handle leads to another ped. Every return waits for the features that
// block it (GTAVI_PA_BLOCK_MASK). An automatic one that is blocked or refused stays in
// pa_return_wait. No other protagonist is ever picked.
static void gtavi_pa_return(gtavi_worker_mem* m, int32_t cause) {
  if (cause == GTAVI_PA_CAUSE_MENU && gtavi_pa_blocked(m, GTAVI_PA_REQ_RETURN)) {
    return;
  }
  if (cause != GTAVI_PA_CAUSE_MENU && (m->held_mask & GTAVI_PA_BLOCK_MASK)) {
    m->pa_block = m->held_mask & GTAVI_PA_BLOCK_MASK;
    return;
  }
  if (!gtavi_pa_p_intact(m)) {
    gtavi_pa_end(m, GTAVI_PA_REQ_RETURN, GTAVI_PA_R_GONE);
    return;
  }
  // A reused handle can name a new ped of the same model: control would go to someone the
  // readback never accepts as P. Nothing is sent unless the handle resolves to P's own CPed*; an
  // unresolved handle proves no replacement. Return stays offered either way.
  const uint64_t p_now = gtavi_entity_addr(m, m->pa_p);
  if (p_now != m->pa_p_ptr) {
    const int32_t r = p_now ? GTAVI_PA_R_REPLACED : GTAVI_PA_R_UNVERIFIED;
    gtavi_pa_end(m, GTAVI_PA_REQ_RETURN, r);
    return;
  }
  m->pa_cause = cause;
  if (m->pa_read == GTAVI_PA_READ_T) {
    // Sent while T plays, whoever asked: it pays an automatic one that waits.
    m->pa_return_wait = 0;
  }
  gtavi_pa_send(m, m->pa_p, 1);
  m->pa_result = GTAVI_PA_R_RETURNING;
  m->pa_last = GTAVI_PA_REQ_RETURN;
}

// A character created for Play As a Model whose take was refused (a feature turned on during its
// creation, a mission started) or stopped: it was made only for the take, so it goes, and its
// departure record says how.
static void gtavi_pa_body_refused(gtavi_worker_mem* m, gtavi_pa_copy* c) {
  gtavi_pa_copy_leave(m, c, 0);
  m->pa_model_refused++;
}

static void gtavi_pa_body_refused_id(gtavi_worker_mem* m, uint32_t id) {
  gtavi_pa_copy c;
  gtavi_pa_copy_record(m, id, &c);
  gtavi_pa_body_refused(m, &c);
}

// `copy`: the Play As a Model character this take is for (0 = an ordinary take).
static void gtavi_pa_take(gtavi_worker_mem* m, uint32_t copy) {
  // A chosen subject is used by this take only, whatever refuses it.
  const uint64_t c[2] = {m->pa_req_h[0], m->pa_req_h[1]};
  const uint64_t c_ptr = m->pa_req_ptr, c_model = m->pa_req_model;
  const uint32_t requested = m->pa_req_actor;
  m->pa_req_actor = 0;
  m->pa_req_h[0] = m->pa_req_h[1] = 0;
  uint64_t p[2], p_ptr;
  float pxyz[3];
  if (!gtavi_pa_player_now(m, p, &p_ptr) || !gtavi_entity_xyz(m, p, pxyz)) {
    gtavi_pa_end(m, GTAVI_PA_REQ_TAKE, GTAVI_PA_R_UNAVAILABLE);
    return;
  }
  // A copy's take is checked against the character who asked for it, in the reading it uses.
  if (copy && !gtavi_pa_is(p, p_ptr, m->psp_by, m->psp_by_ptr)) {
    gtavi_pa_end(m, GTAVI_PA_REQ_TAKE, GTAVI_PA_R_SWITCHED);
    return;
  }
  // Not the player every readback reads.
  if (gtavi_ret_i32(GTAVI_CALL0(m, GET_PLAYER_INDEX, GTAVI_PLAIN)) != GTAVI_PA_PLAYER_INDEX) {
    gtavi_pa_end(m, GTAVI_PA_REQ_TAKE, GTAVI_PA_R_UNAVAILABLE);
    return;
  }
  if (gtavi_ret_bool(GTAVI_ECALL1(m, IS_PED_DEAD_OR_DYING, p, GTAVI_PLAIN, 1))) {
    gtavi_pa_end(m, GTAVI_PA_REQ_TAKE, GTAVI_PA_R_DOWN);
    return;
  }
  if (!gtavi_ped_on_foot(m, p)) {
    gtavi_pa_end(m, GTAVI_PA_REQ_TAKE, GTAVI_PA_R_NOT_ON_FOOT);
    return;
  }
  // Our guard (stock has none in free roam): the return path replaces the ped a mission tracks.
  if (gtavi_player_in_mission_inventory(m)) {
    gtavi_pa_end(m, GTAVI_PA_REQ_TAKE, GTAVI_PA_R_MISSION);
    return;
  }
  if (gtavi_pa_blocked(m, GTAVI_PA_REQ_TAKE)) {
    return;
  }
  // The person to take: the chosen one, if still that very person, else the nearest suitable person
  // on foot from the ped pool in this same tick. (The game's closest-ped search refuses whenever
  // the single nearest ped is unsuitable, e.g. a companion just dismissed.) The filters are
  // Recruit's, plus on foot. If the pool cannot be read, nobody is taken.
  m->ac_scratch[0] = m->ac_scratch[1] = 0;
  if (c[0] || c[1]) {
    if (!gtavi_np_still(m, c, c_ptr, c_model)) {
      gtavi_pa_end(m, GTAVI_PA_REQ_TAKE, GTAVI_PA_R_PERSON_GONE);
      return;
    }
    m->ac_scratch[0] = c[0];
    m->ac_scratch[1] = c[1];
  } else {
    const int32_t near = gtavi_ac_nearest_person(m, pxyz, p, 1);
    if (near != 0) {
      gtavi_pa_end(m, GTAVI_PA_REQ_TAKE,
                   near < 0                          ? GTAVI_PA_R_UNAVAILABLE
                   : near == GTAVI_ACTOR_R_ONLY_OURS ? GTAVI_PA_R_ONLY_OURS
                                                     : GTAVI_PA_R_NO_ONE);
      return;
    }
  }
  const uint64_t t[2] = {m->ac_scratch[0], m->ac_scratch[1]};
  // One of the menu's actors is a mission entity because we claimed it: chosen, it may be taken.
  const int actor = (c[0] || c[1]) ? gtavi_ac_slot_of(m, t) : -1;
  if (requested || actor >= 0) {
    if (actor < 0 || m->actors[actor].id != requested ||
        !gtavi_ac_continuing(m, (uint32_t)actor)) {
      gtavi_pa_end(m, GTAVI_PA_REQ_TAKE, GTAVI_PA_R_PERSON_GONE);
      return;
    }
  }
  int32_t why = gtavi_ac_refusal(m, 1, t, p);
  if (why == GTAVI_ACTOR_R_TAKEN && actor >= 0) {
    why = GTAVI_ACTOR_R_NONE;
  }
  if (why != GTAVI_ACTOR_R_NONE || !gtavi_ped_on_foot(m, t)) {
    gtavi_pa_end(m, GTAVI_PA_REQ_TAKE, GTAVI_PA_R_NO_ONE);
    return;
  }
  const uint64_t t_ptr = gtavi_entity_addr(m, t);
  if (!t_ptr || t_ptr == p_ptr) {
    gtavi_pa_end(m, GTAVI_PA_REQ_TAKE, GTAVI_PA_R_NO_ONE);
    return;
  }
  if (actor >= 0) {
    // They may become the player by themselves meanwhile: then there is nothing to take.
    if (!gtavi_may_send(m, actor)) {
      gtavi_pa_end(m, GTAVI_PA_REQ_TAKE, GTAVI_PA_R_UNAVAILABLE);
      return;
    }
    if (m->actors[actor].fight_style) {
      gtavi_fight_restore(m, (uint32_t)actor);
    }
    if (m->actors[actor].front_on) {
      gtavi_front_restore(m, (uint32_t)actor);
    }
    if (m->actors[actor].fight_style || m->actors[actor].front_on ||
        !gtavi_ac_continuing(m, (uint32_t)actor) || !gtavi_ac_p_release_slot(m, (uint32_t)actor)) {
      gtavi_pa_end(m, GTAVI_PA_REQ_TAKE, GTAVI_PA_R_UNAVAILABLE);
      return;
    }
    if (m->actors[actor].state == GTAVI_ACTOR_FOLLOWING ||
        m->actors[actor].state == GTAVI_ACTOR_STRAYED) {
      // Out of the group before it leads it; it reads as strayed after the return (Follow rejoins).
      GTAVI_SEND0(m, actor, REMOVE_PED_FROM_GROUP, GTAVI_PLAIN);
      m->actors[actor].state = GTAVI_ACTOR_STRAYED;
      m->actors[actor].since_tick = m->tick_count;
    }
  }
  // Nothing refuses it from here. Until now an earlier take, its way back and its place in a Turn
  // Off All are as they were.
  gtavi_release_play_as(m, gtavi_pa_owed(m), gtavi_pa_held(m), 1);
  m->pa_p[0] = p[0];
  m->pa_p[1] = p[1];
  m->pa_p_ptr = p_ptr;
  m->pa_p_model = GTAVI_ECALL0(m, GET_ENTITY_MODEL, p, GTAVI_PLAIN);
  m->pa_p_home[0] = pxyz[0];
  m->pa_p_home[1] = pxyz[1];
  m->pa_p_home[2] = pxyz[2];
  m->pa_home = GTAVI_PA_HOME_NONE;
  m->pa_home_dist = 0.0f;
  m->pa_t[0] = t[0];
  m->pa_t[1] = t[1];
  m->pa_t_ptr = t_ptr;
  m->pa_t_model = GTAVI_ECALL0(m, GET_ENTITY_MODEL, t, GTAVI_PLAIN);
  m->pa_auto_sent = 0;
  m->pa_return_wait = 0;
  m->pa_return_at = 0;
  m->pa_index = GTAVI_PA_PLAYER_INDEX;
  m->pa_eq_before_st = gtavi_pa_eq_read(m, p, m->pa_eq_before);
  m->pa_eq_back_st = m->pa_eq_settled_st = GTAVI_PA_EQ_NONE;
  m->pa_eq_cmp = GTAVI_PA_EQ_CMP_NONE;
  m->pa_eq_wait = 0;
  gtavi_pa_cw_reset(m);
  m->pa_key_take = gtavi_pa_story_key(m);
  m->pa_key_in = m->pa_key_back = 0;
  // An earlier take's copy that never became the player (its take did not show) goes, unless it
  // is the one taken now.
  const uint32_t mine = copy ? copy : (m->pa_body.id == requested ? requested : 0u);
  if (m->pa_body.id && m->pa_body.id != mine) {
    gtavi_pa_body_refused(m, &m->pa_body);
  }
  if (copy) {
    gtavi_pa_copy_record(m, copy, &m->pa_body);
  } else if (!mine) {
    gtavi_pa_copy_clear(&m->pa_body);
  }
  gtavi_pa_send(m, t, 0);
  m->pa_route = GTAVI_PA_ROUTE_SENT;
  m->pa_read = GTAVI_PA_READ_P;
  m->pa_p_gone = 0;
  m->pa_result = GTAVI_PA_R_TAKING;
  m->pa_last = GTAVI_PA_REQ_TAKE;
}

static void gtavi_pa_model_step(gtavi_worker_mem* m);
static void gtavi_pa_model_drop(gtavi_worker_mem* m, int slot, int32_t why);

// Copy `c` neither plays nor can be the player the next moment, and this update's reading says so.
static int gtavi_pa_copy_free(gtavi_worker_mem* m, const gtavi_pa_copy* c) {
  uint64_t h[2], ptr;
  return gtavi_pa_player_now(m, h, &ptr) && ptr != c->ptr && !gtavi_same_veh(h, c->h) &&
         !(gtavi_pa_owed(m) && gtavi_pa_is(c->h, c->ptr, m->pa_t, m->pa_t_ptr));
}

// The removal of every copy that is to go, asked for until it leaves the roster or its time is
// over; a new Turn Off All gives it that time again. Whoever else releases it first (Turn Off All,
// Dismiss All) removes it just as well, and so does the release of the actors in retirement.
static void gtavi_pa_body_step(gtavi_worker_mem* m) {
  for (uint32_t s = 0; s < GTAVI_ACTORS_MAX && !m->release_all; ++s) {
    gtavi_pa_copy* const c = &m->pa_leaving[s];
    if (!gtavi_pa_copy_owned(m, c) || m->actors[s].p_rel_defer) {
      continue;
    }
    if (gtavi_stop_starting(m) && (int32_t)(m->tick_count - c->leave_tick) > 0) {
      c->leave_tick = m->tick_count;
    }
    if (m->tick_count - c->leave_tick < GTAVI_PA_BODY_TRY_TICKS && gtavi_pa_copy_free(m, c)) {
      gtavi_actor_dismiss(m, c->id);
    }
  }
}

static void gtavi_pa_stop_pending(gtavi_worker_mem* m) {
  const uint32_t row = m->pa_model_wait ? GTAVI_PA_REQ_TAKE : m->pa_req;
  if (row) {
    if (!m->pa_model_wait) {
      gtavi_pa_notify_arm(m);  // stopped before the worker could consume the press
    } else if (gtavi_ac_slot(m, m->pa_model_id) >= 0) {
      gtavi_pa_body_refused_id(m, m->pa_model_id);  // created, and not taken yet
    }
    m->pa_model_wait = 0;
    m->pa_req = GTAVI_PA_REQ_NONE;
    gtavi_pa_end(m, (int32_t)row, GTAVI_PA_R_STOPPED);
  }
}

// Who the player is, by every part of the identity. A load can put a new character at the address P
// or T had: there it is somebody else once the old handle is shown to name nobody. At T's address
// only with another model: T under a new handle would still need the way back.
static uint32_t gtavi_pa_reading(gtavi_worker_mem* m) {
  uint64_t h[2], ptr;
  if (!gtavi_pa_player_now(m, h, &ptr)) {
    return GTAVI_PA_READ_NONE;
  }
  m->pa_seen[0] = h[0];
  m->pa_seen[1] = h[1];
  m->pa_seen_ptr = ptr;
  if (gtavi_pa_is(h, ptr, m->pa_p, m->pa_p_ptr)) {
    return GTAVI_PA_READ_P;
  }
  if (gtavi_pa_is(h, ptr, m->pa_t, m->pa_t_ptr)) {
    return GTAVI_PA_READ_T;
  }
  if (ptr == m->pa_p_ptr) {
    return gtavi_task_ped_gone(m, m->pa_p) ? GTAVI_PA_READ_SOMEONE : GTAVI_PA_READ_NONE;
  }
  if (ptr == m->pa_t_ptr) {
    const uint64_t model = GTAVI_ECALL0(m, GET_ENTITY_MODEL, h, GTAVI_PLAIN);
    return model && m->pa_t_model && model != m->pa_t_model && gtavi_task_ped_gone(m, m->pa_t)
               ? GTAVI_PA_READ_SOMEONE
               : GTAVI_PA_READ_NONE;
  }
  return GTAVI_PA_READ_SOMEONE;
}

// P or T, while the player reads as another: no longer in the game. Their handle names nobody and
// the game says so, or it names whoever plays now.
static int gtavi_pa_gone(gtavi_worker_mem* m, const uint64_t h[2]) {
  return gtavi_entity_addr(m, h) == m->pa_seen_ptr || gtavi_task_ped_gone(m, h);
}

// T reads as the player for the first time, however late.
static void gtavi_pa_arrived(gtavi_worker_mem* m) {
  if (m->pa_model_wait) {  // the older take owns this reading: the newer model's ends
    gtavi_pa_model_drop(m, gtavi_ac_slot(m, m->pa_model_id), GTAVI_PA_R_SWITCHED);
  }
  if (m->pa_model_entry && m->pa_last == GTAVI_PA_REQ_TAKE && m->pa_result != GTAVI_PA_R_TAKING &&
      m->pa_result != GTAVI_PA_R_NOT_SHOWN && m->pa_result != GTAVI_PA_R_UNEXPECTED) {
    m->pa_model_saved = m->pa_result;
    m->pa_model_saved_tick = m->pa_tick;
  }
  m->pa_verified++;
  m->pa_route = GTAVI_PA_ROUTE_AWAY;
  m->pa_sw_ticks[0] = gtavi_pa_age(m);
  gtavi_pa_end(m, GTAVI_PA_REQ_TAKE, GTAVI_PA_R_IN_CONTROL);
}

// What this update's reading says about the take in hand. 1 when it has settled what a Return
// pressed now would ask for.
static int gtavi_pa_observe(gtavi_worker_mem* m) {
  const uint32_t before = m->pa_read;
  const uint32_t now = m->pa_read = gtavi_pa_reading(m);
  const int away = m->pa_route == GTAVI_PA_ROUTE_AWAY;
  const int late = gtavi_pa_late(m);
  int settled = 0;
  m->pa_p_gone =
      (now == GTAVI_PA_READ_T || now == GTAVI_PA_READ_SOMEONE) && gtavi_pa_gone(m, m->pa_p);
  if (now == GTAVI_PA_READ_P) {
    const uint32_t asked = m->pa_return_at;
    if (asked) {
      m->pa_sw_ticks[1] = gtavi_pa_return_age(m);
    }
    m->pa_return_at = 0;
    if (away || (asked && !late)) {
      gtavi_pa_back(m);  // T stays in the world as it is (its AI state may differ)
    } else if (asked) {
      m->pa_result = GTAVI_PA_R_NONE;  // P plays, and the take can still show: not back yet
    }
    if (m->pa_route == GTAVI_PA_ROUTE_SENT && !late) {
      m->pa_route = GTAVI_PA_ROUTE_REST;
    }
    settled = asked != 0 || away;
  } else if (now == GTAVI_PA_READ_SOMEONE && m->pa_p_gone &&
             (away || (m->pa_route == GTAVI_PA_ROUTE_SENT && !late && gtavi_pa_gone(m, m->pa_t)))) {
    // A replaced session: nobody to go back to. The take has been seen, or T is gone as well.
    gtavi_pa_copy_leave(m, &m->pa_body, 0);
    gtavi_pa_forget(m);
    gtavi_pa_end(m, GTAVI_PA_REQ_RETURN, GTAVI_PA_R_GONE);
    settled = 1;
  } else if (now == GTAVI_PA_READ_T) {
    if (!away) {
      gtavi_pa_arrived(m);
    }
    if (!gtavi_ret_bool(GTAVI_ECALL0(m, DOES_ENTITY_EXIST, m->pa_t, GTAVI_PLAIN)) ||
        gtavi_ret_bool(GTAVI_ECALL1(m, IS_PED_DEAD_OR_DYING, m->pa_t, GTAVI_PLAIN, 1))) {
      if (!m->pa_auto_sent) {
        m->pa_auto_sent = 1;
        m->pa_return_wait = 1 + GTAVI_PA_CAUSE_LOST;
        gtavi_pa_notify_arm(m);
      }
    } else if (away && !m->pa_return_at) {
      gtavi_pa_cw_sample(m);
    }
  } else if (away && now == GTAVI_PA_READ_SOMEONE && before != now && !gtavi_pa_returning(m)) {
    gtavi_pa_end(m, GTAVI_PA_REQ_RETURN, GTAVI_PA_R_UNEXPECTED);  // Return stays your choice
  }
  if (m->pa_result == GTAVI_PA_R_TAKING && gtavi_pa_age(m) >= GTAVI_PA_VERIFY_FRAMES) {
    gtavi_pa_end(m, GTAVI_PA_REQ_TAKE,
                 now == GTAVI_PA_READ_SOMEONE ? GTAVI_PA_R_UNEXPECTED : GTAVI_PA_R_NOT_SHOWN);
  }
  if (m->pa_result == GTAVI_PA_R_RETURNING && !gtavi_pa_returning(m)) {
    gtavi_pa_end(m, GTAVI_PA_REQ_RETURN, GTAVI_PA_R_UNCONFIRMED);
  }
  return settled;
}

GTAVI_SHARED GTAVI_OUTLINE void gtavi_worker_play_as(gtavi_worker_mem* m) {
  if (m->release_all && (m->pa_model_wait || m->pa_req == GTAVI_PA_REQ_TAKE)) {
    gtavi_pa_stop_pending(m);
  }
  if (m->pa_enabled) {
    gtavi_pa_eq_tick(m);
  }
  // First what the game did, then what is asked: a press is answered with this update's reading,
  // and a switch that shows late is never taken for the newer request's.
  const int settled = m->pa_route != GTAVI_PA_ROUTE_NONE && gtavi_pa_observe(m);
  if (gtavi_stop_starting(m) && m->pa_route != GTAVI_PA_ROUTE_NONE) {
    m->pa_return_wait = 1 + GTAVI_PA_CAUSE_OFF;
    gtavi_pa_notify_arm(m);
  }
  // Made for this take only: a Turn Off All since then has waited for its time to end.
  if (m->pa_body.id && m->pa_route == GTAVI_PA_ROUTE_REST && m->pa_return_wait) {
    gtavi_pa_body_refused(m, &m->pa_body);
  }
  gtavi_pa_model_step(m);
  const uint32_t req = m->pa_req;
  const uint32_t copy = req == GTAVI_PA_REQ_TAKE ? m->pa_copy_req : 0u;
  m->pa_req = GTAVI_PA_REQ_NONE;
  m->pa_copy_req = 0;
  if (req && !copy) {
    gtavi_pa_notify_arm(m);  // a copy's take belongs to its Play As a Model request
  }
  if (req && (!m->pa_enabled || !gtavi_pa_natives(m))) {
    gtavi_pa_end(m, (int32_t)req, GTAVI_PA_R_UNAVAILABLE);
  } else if (req == GTAVI_PA_REQ_TAKE) {
    const int32_t lock = gtavi_pa_take_lock(m);
    if (lock) {
      gtavi_pa_end(m, GTAVI_PA_REQ_TAKE, lock);
    } else {
      gtavi_pa_take(m, copy);
    }
  } else if (req && !settled) {
    const int32_t lock = gtavi_pa_return_lock(m);
    if (!lock) {
      gtavi_pa_return(m, GTAVI_PA_CAUSE_MENU);
    } else if (lock != GTAVI_PA_R_WAIT) {
      gtavi_pa_end(m, GTAVI_PA_REQ_RETURN, lock);
    }
  }
  // A character created for a take that was refused, whatever refused it.
  if (copy && m->pa_body.id != copy) {
    gtavi_pa_body_refused_id(m, copy);
  }
  // An automatic return is sent only over T: somebody else is never replaced.
  if (m->pa_return_wait && m->pa_read == GTAVI_PA_READ_T && !gtavi_pa_returning(m)) {
    gtavi_pa_return(m, m->pa_return_wait - 1);
  }
  gtavi_pa_body_step(m);
  const int32_t shown = gtavi_pa_shown(m);
  m->pa_state = shown;
  m->pa_frames = shown == GTAVI_PA_S_ENTERING    ? GTAVI_PA_VERIFY_FRAMES - gtavi_pa_age(m)
                 : shown == GTAVI_PA_S_RETURNING ? GTAVI_PA_VERIFY_FRAMES - gtavi_pa_return_age(m)
                                                 : 0u;
  gtavi_release_play_as(m, gtavi_pa_owed(m), gtavi_pa_held(m), 0);
}

void gtavi_play_as_take_request(void* user) {
  gtavi_worker_mem* m = (gtavi_worker_mem*)user;
  if (m && !m->release_all && !m->pa_model_wait && !gtavi_pa_removing(m, 0) &&
      gtavi_pa_take_lock(m) < GTAVI_PA_R_LATE) {
    m->pa_model_entry = 0;  // the result is this take's, not a model entry's
    m->pa_req = GTAVI_PA_REQ_TAKE;
    m->pa_req_actor = 0;
    m->pa_req_h[0] = m->pa_req_h[1] = 0;  // the nearest
  }
}

static const char* gtavi_pa_take_entry_unavailable(void* user, const gtavi_np_entry* e) {
  const char* why = gtavi_play_as_take_unavailable(user);
  if (why) {
    return why;
  }
  if (!e) {
    return "No longer nearby";
  }
  if (!(e->flags & GTAVI_NP_F_HUMAN)) {
    return "People only for now";
  }
  if (e->flags & GTAVI_NP_F_DEAD) {
    return "They are not alive";
  }
  if (e->flags & GTAVI_NP_F_ACTOR) {
    return "Take them from People";  // a menu actor: gtavi_play_as_take_actor
  }
  if (e->flags & GTAVI_NP_F_SCRIPT) {
    return gtavi_np_script_reason(e->flags);
  }
  if (e->flags & GTAVI_NP_F_VEHICLE) {
    return "Only someone on foot";
  }
  return 0;
}

const char* gtavi_play_as_take_person_unavailable(void* user, uint32_t np_id) {
  const gtavi_worker_mem* m = (const gtavi_worker_mem*)user;
  return gtavi_pa_take_entry_unavailable(user, m ? gtavi_np_find(m, np_id) : 0);
}

const char* gtavi_play_as_take_person_unavailable_ref(void* user, const gtavi_person_ref* ref) {
  const gtavi_worker_mem* m = (const gtavi_worker_mem*)user;
  return gtavi_pa_take_entry_unavailable(user, m ? gtavi_np_find_ref(m, ref) : 0);
}

const char* gtavi_play_as_take_actor_unavailable(void* user, uint32_t actor_id) {
  const char* why = gtavi_play_as_take_unavailable(user);
  if (why) {
    return why;
  }
  const gtavi_worker_mem* m = (const gtavi_worker_mem*)user;
  const int s = gtavi_ac_slot(m, actor_id);
  if (s < 0) {
    return "No longer here";
  }
  const uint32_t st = m->actors[s].state;
  if (!gtavi_actor_settled(st)) {
    return "Wait for them to join";
  }
  if (m->actors[s].boarding) {
    return "Wait for them to get in";
  }
  // Nothing is sent to the player's body: what runs on them could not be ended before the return,
  // and would hold up the same order for everybody else.
  if (gtavi_ch_driving_slot(m, (uint32_t)s) || gtavi_atk_busy(m, actor_id) ||
      (m->go_state != GTAVI_GO_S_IDLE && m->go_actor == actor_id) ||
      (m->face_state != GTAVI_FACE_S_IDLE && m->face_actor == actor_id) ||
      (m->sc_state != GTAVI_SC_IDLE && m->sc_target == actor_id) ||
      (m->anim_state != GTAVI_ANIM_IDLE && m->anim_target == actor_id)) {
    return "They are busy: call that off first";
  }
  if (gtavi_pa_actors_block(m)) {
    return "Turn bodyguards off first";
  }
  return 0;
}

static int gtavi_pa_take_actor(gtavi_worker_mem* m, uint32_t actor_id) {
  if (!m || m->release_all || gtavi_play_as_take_actor_unavailable(m, actor_id)) {
    return 0;
  }
  const int s = gtavi_ac_slot(m, actor_id);
  m->pa_req = GTAVI_PA_REQ_TAKE;
  m->pa_req_actor = actor_id;
  m->pa_req_h[0] = m->actors[s].h[0];
  m->pa_req_h[1] = m->actors[s].h[1];
  m->pa_req_ptr = m->actors[s].ptr;
  m->pa_req_model = m->actors[s].model;
  return 1;
}

int gtavi_play_as_take_actor(void* user, uint32_t actor_id) {
  gtavi_worker_mem* m = (gtavi_worker_mem*)user;
  if (!gtavi_pa_take_actor(m, actor_id)) {
    return 0;
  }
  m->pa_model_entry = 0;
  return 1;
}

const char* gtavi_play_as_model_unavailable(void* user) {
  const char* why = gtavi_play_as_take_unavailable(user);
  if (why) {
    return why;
  }
  const gtavi_worker_mem* m = (const gtavi_worker_mem*)user;
  // The take's own block, checked before anything is created: refused afterwards, the character
  // would be left behind as a follower.
  const uint32_t block = m->held_mask & GTAVI_PA_BLOCK_MASK;
  if (block) {
    const char* name = gtavi_held_name(block);
    if (!name) {
      return "Turn a feature off first";
    }
    gtavi_writer w;
    gtavi_writer_init(&w, s_pa_model_why, (int)sizeof(s_pa_model_why));
    const gtavi_arg a = GTAVI_ARG_WORD(name);
    gtavi_put_fmt(&w, "Turn off {0} first", &a, 1);
    return s_pa_model_why;
  }
  why = gtavi_actor_spawn_unavailable(user);
  if (why) {
    return why;
  }
  return gtavi_pa_actors_block(m) ? "Turn bodyguards off first" : 0;
}

int gtavi_play_as_model(void* user, uint64_t model) {
  gtavi_worker_mem* m = (gtavi_worker_mem*)user;
  if (!m || m->release_all || !model || gtavi_play_as_model_unavailable(m)) {
    return 0;
  }
  // A lock refusal is the row's own reason and leaves the Take Control result to the entry that
  // made it. Past the lock, the result is this entry's.
  m->pa_model_entry = model;
  m->pa_model_saved = GTAVI_PA_R_NONE;
  gtavi_pa_notify_arm(m);
  const uint32_t id = m->ac_next_id ? m->ac_next_id : 1u;  // recruits wait while a spawn runs
  if (!gtavi_actor_spawn(m, model)) {
    gtavi_pa_end(m, GTAVI_PA_REQ_TAKE, GTAVI_PA_R_UNAVAILABLE);
    return 0;
  }
  m->pa_model_hash = model;
  m->pa_model_wait = 1;
  m->pa_model_id = id;
  m->pa_model_tick = m->tick_count;
  gtavi_pa_end(m, GTAVI_PA_REQ_TAKE, GTAVI_PA_R_CREATING);
  return 1;
}

// The request ends without its take, and so does what it started: a running spawn is stopped (a
// creation already submitted is deleted when it lands) and a created character is dismissed.
static void gtavi_pa_model_drop(gtavi_worker_mem* m, int slot, int32_t why) {
  m->pa_model_wait = 0;
  if (slot >= 0) {
    gtavi_pa_body_refused_id(m, m->pa_model_id);
  } else if (m->psp_state != GTAVI_PSP_IDLE) {
    gtavi_ped_spawn_job_stop(m);  // still this request's spawn: no other can start meanwhile
  }
  gtavi_pa_end(m, GTAVI_PA_REQ_TAKE, why);
}

// Play As a model, each tick before the Play As request is read: the take once the created actor
// has joined and the spawn has settled; a spawn that ends without that actor, or the time limit,
// ends it. Another character read as the player (a switch or a new session) ends it too, before the
// take.
static void gtavi_pa_model_step(gtavi_worker_mem* m) {
  if (!m->pa_model_wait || m->pa_req) {  // a Return pressed meanwhile is answered first
    return;
  }
  const int s = gtavi_ac_slot(m, m->pa_model_id);
  const int settled = m->psp_state == GTAVI_PSP_IDLE;
  if (s >= 0 && settled && gtavi_actor_settled(m->actors[s].state)) {
    m->pa_model_wait = 0;
    gtavi_pa_copy c;
    if (!gtavi_pa_copy_record(m, m->pa_model_id, &c)) {
      gtavi_pa_end(m, GTAVI_PA_REQ_TAKE, GTAVI_PA_R_CREATE_FAILED);  // that id is not our creation
    } else if (gtavi_pa_take_actor(m, m->pa_model_id)) {
      m->pa_copy_req = m->pa_model_id;  // the take checks who asks in its own reading
      m->pa_model_takes++;
    } else {
      gtavi_pa_end(m, GTAVI_PA_REQ_TAKE, GTAVI_PA_R_UNAVAILABLE);
      gtavi_pa_body_refused(m, &c);
    }
    return;
  }
  uint64_t now[2], now_ptr;
  if (gtavi_pa_player_now(m, now, &now_ptr) &&
      !gtavi_pa_is(now, now_ptr, m->psp_by, m->psp_by_ptr)) {
    gtavi_pa_model_drop(m, s, GTAVI_PA_R_SWITCHED);
    return;
  }
  if ((settled && s < 0 && m->tick_count != m->pa_model_tick) ||
      m->tick_count - m->pa_model_tick > GTAVI_PA_MODEL_TICKS) {
    gtavi_pa_model_drop(m, s, GTAVI_PA_R_CREATE_FAILED);
  }
}

static int gtavi_pa_take_entry(gtavi_worker_mem* m, const gtavi_np_entry* e) {
  if (!m || m->release_all || gtavi_pa_take_entry_unavailable(m, e)) {
    return 0;
  }
  m->pa_model_entry = 0;
  m->pa_req = GTAVI_PA_REQ_TAKE;
  m->pa_req_actor = 0;
  m->pa_req_h[0] = e->h[0];
  m->pa_req_h[1] = e->h[1];
  m->pa_req_ptr = e->ptr;
  m->pa_req_model = e->model;
  return 1;
}

int gtavi_play_as_take_person(void* user, uint32_t np_id) {
  gtavi_worker_mem* m = (gtavi_worker_mem*)user;
  return gtavi_pa_take_entry(m, m ? gtavi_np_find(m, np_id) : 0);
}

int gtavi_play_as_take_person_ref(void* user, const gtavi_person_ref* ref) {
  gtavi_worker_mem* m = (gtavi_worker_mem*)user;
  return gtavi_pa_take_entry(m, m ? gtavi_np_find_ref(m, ref) : 0);
}

// Allowed during retirement too: a manual Return is the way out of an unresolved hold.
void gtavi_play_as_return_request(void* user) {
  gtavi_worker_mem* m = (gtavi_worker_mem*)user;
  if (m) {
    m->pa_req = GTAVI_PA_REQ_RETURN;
  }
}

const char* gtavi_play_as_unavailable(void* user) {
  const gtavi_worker_mem* m = (const gtavi_worker_mem*)user;
  return (!m || !gtavi_arm_has(m, GTAVI_ARM_PLAYAS) || !gtavi_pa_natives(m))
             ? "Not in this build"
             : 0;
}

const char* gtavi_play_as_take_unavailable(void* user) {
  const char* why = gtavi_play_as_unavailable(user);
  if (why) {
    return why;
  }
  const gtavi_worker_mem* m = (const gtavi_worker_mem*)user;
  if (m->pa_model_wait) {
    return "Already creating one";
  }
  const char* const lock = k_pa_results[gtavi_pa_take_lock(m)].text;
  return lock ? lock : gtavi_pa_removing(m, 0) ? "Wait: removing the character you played" : 0;
}

const char* gtavi_play_as_return_unavailable(void* user) {
  const gtavi_worker_mem* m = (const gtavi_worker_mem*)user;
  const char* why = gtavi_play_as_unavailable(user);
  if (why) {
    return why;
  }
  const int32_t lock = gtavi_pa_return_lock(m);
  if (lock != GTAVI_PA_R_NOTHING) {
    return k_pa_results[lock].text;
  }
  // The return itself explains the lock until its receipt expires.
  if (m->pa_result == GTAVI_PA_R_BACK || m->pa_result == GTAVI_PA_R_BACK_CHANGED) {
    gtavi_op_state op;
    gtavi_play_as_op(user, GTAVI_PA_REQ_RETURN, &op);
    if (op.text) {
      return op.text;
    }
  }
  return k_pa_results[GTAVI_PA_R_NOTHING].text;
}

void gtavi_play_as_op(void* user, int32_t row, gtavi_op_state* out) {
  const gtavi_worker_mem* m = (const gtavi_worker_mem*)user;
  gtavi_op_clear(out);
  if (!m) {
    return;
  }
  if (m->pa_req == (uint32_t)row) {
    out->status = GTAVI_STATUS_PENDING;
    return;
  }
  const int32_t r = m->pa_result;
  gtavi_actor_depart_info d;
  d.outcome = GTAVI_DEPART_NONE;  // the one field read: no whole-struct copy in the blob
  const int body = r == GTAVI_PA_R_BACK && row == GTAVI_PA_REQ_RETURN && m->pa_back_id;
  if (body) {
    gtavi_pa_copy_departed(m, m->pa_back_id, &d);
  }
  const int removing = body && gtavi_pa_removing(m, m->pa_back_id);
  const int busy = r == GTAVI_PA_R_TAKING || r == GTAVI_PA_R_RETURNING ||
                   (r == GTAVI_PA_R_CREATING && m->pa_model_wait) || removing ||
                   (body && gtavi_ac_slot(m, m->pa_back_id) >= 0);  // said for as long as they stay
  if (m->pa_last != row || r == GTAVI_PA_R_NONE || (!busy && !gtavi_recent(m, m->pa_tick))) {
    return;
  }
  if (r < 0 || r > GTAVI_PA_R_LAST) {
    return;
  }
  out->status = k_pa_results[r].status;
  out->text = k_pa_results[r].text;
  if (r == GTAVI_PA_R_BACK) {
    out->text = m->pa_p_model == GTAVI_MODEL_LUCIA   ? "Back as Lucia"
                : m->pa_p_model == GTAVI_MODEL_JASON ? "Back as Jason"
                                                     : out->text;
    if (body) {  // what became of the created character, from its departure record
      const char* how = removing ? "{0}; removing the character you played"
                        : d.outcome == GTAVI_DEPART_DELETED
                            ? "{0}; the character you played is removed"
                            : "{0}; the character you played may still be there";
      out->status = removing                            ? GTAVI_STATUS_PENDING
                    : d.outcome == GTAVI_DEPART_DELETED ? GTAVI_STATUS_DONE
                                                        : GTAVI_STATUS_FAILED;
      gtavi_writer w;
      gtavi_writer_init(&w, s_pa_back_text, (int)sizeof(s_pa_back_text));
      const gtavi_arg who = GTAVI_ARG_WORD(out->text);
      gtavi_put_fmt(&w, how, &who, 1);
      out->text = s_pa_back_text;
    }
  } else if (r == GTAVI_PA_R_BLOCKED) {
    const char* name = gtavi_held_name(m->pa_block);
    if (name) {
      gtavi_writer w;
      gtavi_writer_init(&w, s_pa_block_text, (int)sizeof(s_pa_block_text));
      const gtavi_arg a = GTAVI_ARG_WORD(name);
      gtavi_put_fmt(&w, "Turn off {0} first", &a, 1);
      out->text = s_pa_block_text;
    }
  }
}

void gtavi_play_as_model_op(void* user, uint64_t model, gtavi_op_state* out) {
  const gtavi_worker_mem* m = (const gtavi_worker_mem*)user;
  if (m && model && m->pa_model_entry == model) {
    const int32_t saved = m->pa_model_saved;
    if (!saved) {
      gtavi_play_as_op(user, GTAVI_PA_REQ_TAKE, out);
    } else if (saved > 0 && saved <= GTAVI_PA_R_LAST && gtavi_recent(m, m->pa_model_saved_tick)) {
      gtavi_op_set(out, k_pa_results[saved].status, k_pa_results[saved].text);
    }
  }
}

int gtavi_play_as_status(void* user, char* buf, int cap) {
  const gtavi_worker_mem* m = (const gtavi_worker_mem*)user;
  if (!buf || cap <= 0) {
    return 0;
  }
  const int32_t s = m ? gtavi_pa_shown(m) : GTAVI_PA_S_IDLE;
  gtavi_writer w;
  gtavi_writer_init(&w, buf, cap);
  if (s == GTAVI_PA_S_POSSESSED) {
    const gtavi_arg who =
        m->pa_t_model == GTAVI_MODEL_LUCIA   ? gtavi_arg_raw("Lucia", GTAVI_RAW_DISPLAY_NAME)
        : m->pa_t_model == GTAVI_MODEL_JASON ? gtavi_arg_raw("Jason", GTAVI_RAW_DISPLAY_NAME)
                                             : (gtavi_arg)GTAVI_ARG_WORD("someone");
    gtavi_put_fmt(&w, "Controlling {0}", &who, 1);
    return w.len;
  }
  gtavi_put_tr(&w, s == GTAVI_PA_S_ENTERING     ? "Taking control"
                   : s == GTAVI_PA_S_RETURNING  ? "Returning"
                   : s == GTAVI_PA_S_UNRESOLVED ? "Return not confirmed"
                                                : "You");
  return w.len;
}

GTAVI_SHARED gtavi_job_phase gtavi_play_as_job_state(const gtavi_worker_mem* m) {
  if (gtavi_pa_owed(m) || (m->pa_model_wait && m->psp_frames)) {
    return GTAVI_JOB_RUNNING;
  }
  return m->pa_req || m->pa_model_wait ? GTAVI_JOB_WAITING : GTAVI_JOB_IDLE;
}

GTAVI_SHARED void gtavi_play_as_job_stop(gtavi_worker_mem* m) {
  if (m->release_all) {
    return;  // retirement drops a request in the unit's own step
  }
  gtavi_pa_stop_pending(m);  // the return itself is asked for in the unit's step
}
