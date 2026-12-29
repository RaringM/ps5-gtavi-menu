// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) RaringM
// Player: the wanted level. Never Wanted, clearing it, setting it, locking it, and what the law
// currently does.

#include "menu/core/worker_internal.h"
#include "menu/features/player/player.h"

// --- Law records shared by Full Clear Wanted and Never Wanted. All plain. Heat bits: 1 = kind 0
// known, 2 = kind 4 known (the law HUD's red-star test).

static uint32_t gtavi_law_heat(gtavi_worker_mem* m, const uint64_t h[2]) {
  if (!GTAVI_NAT(m, LAW_KNOWLEDGE_QUERY)) {
    return 0;
  }
  uint32_t bits =
      gtavi_ret_bool(GTAVI_ECALL4(m, LAW_KNOWLEDGE_QUERY, h, GTAVI_PLAIN, 0, h[0], h[1], 0)) ? 1u
                                                                                             : 0u;
  bits |= gtavi_ret_bool(GTAVI_ECALL4(m, LAW_KNOWLEDGE_QUERY, h, GTAVI_PLAIN, 4, h[0], h[1], 0))
              ? 2u
              : 0u;
  return bits;
}

// The id of the incident the law holds against the player (slot key 0), or -1 for none. `flagged` 1
// also finds a flagged incident; the clears need that and must read it before clearing, which
// resets the slot handles. It tests the same slot as IS_LAW_INCIDENT_ACTIVE(ped, 0, 1), so != -1
// also means an incident is active. `flagged` 0 is what the game's scripts pass before the escape
// time natives, which refuse a flagged incident.
static int32_t gtavi_law_incident_id(gtavi_worker_mem* m, const uint64_t h[2], int flagged) {
  return GTAVI_NAT(m, LAW_INCIDENT_ID)
             ? gtavi_ret_i32(
                   GTAVI_ECALL2(m, LAW_INCIDENT_ID, h, GTAVI_PLAIN, 0, (uint64_t)(flagged ? 1 : 0)))
             : -1;
}

// The heat step: remove the "known to police" records of the player (kinds 0 and 4) and their
// vehicle (kind 0), keyed by the player (the law HUD's own heat clear plus stock sequence 1).
static void gtavi_law_forget_heat(gtavi_worker_mem* m, const uint64_t h[2]) {
  if (GTAVI_NAT(m, LAW_KNOWLEDGE_REMOVE)) {
    GTAVI_ECALL3(m, LAW_KNOWLEDGE_REMOVE, h, GTAVI_PLAIN, 0, h[0], h[1]);
    GTAVI_ECALL3(m, LAW_KNOWLEDGE_REMOVE, h, GTAVI_PLAIN, 4, h[0], h[1]);
    if (GTAVI_NAT(m, GET_VEHICLE_PED_IS_USING)) {
      uint64_t v[2];
      gtavi_ped_vehicle(m, h, v);
      if (v[0] || v[1]) {
        GTAVI_ECALL3(m, LAW_KNOWLEDGE_REMOVE, v, GTAVI_PLAIN, 0, h[0], h[1]);
      }
    }
  }
}

// The steps after the clear in the stock sequence: delete the incident read before it, the heat
// step, and reset both per-player law record blocks. One-way: nothing to restore.
static void gtavi_law_forget(gtavi_worker_mem* m, const uint64_t h[2], int32_t incident) {
  if (incident != -1 && GTAVI_NAT(m, DELETE_INCIDENT)) {
    GTAVI_CALL1(m, DELETE_INCIDENT, GTAVI_PLAIN, (uint64_t)(uint32_t)incident);
  }
  gtavi_law_forget_heat(m, h);
  if (GTAVI_NAT(m, LAW_RECORD_RESET)) {
    GTAVI_ECALL1(m, LAW_RECORD_RESET, h, GTAVI_PLAIN, 1);
    GTAVI_ECALL1(m, LAW_RECORD_RESET, h, GTAVI_PLAIN, 0);
  }
}

// GTAVI_NW_CLEAR_PERIOD and GTAVI_NW_HEAT_PERIOD: the gameplay params header. A heat pass must land
// on a clear frame, so it reads the incident id before that frame's clear.
_Static_assert(GTAVI_NW_HEAT_PERIOD % GTAVI_NW_CLEAR_PERIOD == 0u, "heat pass on a clear frame");

#define GTAVI_HOLD_WANTED \
  (&(const gtavi_hold_policy){0x0102u, GTAVI_HOLD_FOLLOW, GTAVI_HOLD_MISSION_LIFT, GTAVI_HOLDS(GTAVI_HELD_WANTED)})

// Never Wanted: hold the global maximum wanted level at 0 while on, and put the game's value back
// after. An existing wanted level is cleared only when it is > 0 and at most every 15 frames,
// because each CLEAR takes a message from a pool that crashes the game when it runs empty. Every
// GTAVI_NW_HEAT_PERIOD frames it also ends the heat state (red stars) when police still know the
// player, an incident is active or the level is > 0. Ending it cannot be undone, so nothing more is
// held.
GTAVI_SHARED void gtavi_worker_never_wanted(gtavi_worker_mem* m) {
  if (!GTAVI_NAT(m, SET_MAX_WANTED_LEVEL) || !GTAVI_NAT(m, GET_MAX_WANTED_LEVEL)) {
    return;
  }
  if (m->nw_requested && m->hold_sample_state == GTAVI_HOLD_SAMPLE_TRANSITION) {
    return;
  }
  // The disable flag is on the character's own record: a character left behind gets it cleared.
  // The disable assert sees nw_frames after the single increment below.
  const uint32_t next_frame = (m->nw_applied ? m->nw_frames : 0u) + 1u;
  int disable = gtavi_hold_step(m, GTAVI_HOLD_WANTED, &m->nw_on, m->nw_disable_applied,
                               m->nw_requested, next_frame % GTAVI_NW_DISABLE_PERIOD == 1);
  if (disable == GTAVI_HOLD_RELEASE_LEFT) {
    GTAVI_ECALL1(m, SET_DISABLE_PLAYER_WANTED_LEVEL, m->nw_on.h, GTAVI_PLAIN, 0);
    m->nw_disable_count++;
  }
  if (gtavi_hold_left_character(disable)) {
    m->nw_disable_applied = 0;
    disable = gtavi_hold_step(m, GTAVI_HOLD_WANTED, &m->nw_on, 0, m->nw_requested, 0);
  }
  if (m->nw_requested) {
    const int32_t max = gtavi_ret_i32(GTAVI_CALL0(m, GET_MAX_WANTED_LEVEL, GTAVI_PLAIN));
    if (!m->nw_applied) {
      m->nw_saved_max = max;
      m->nw_applied = 1;
      m->nw_frames = 0;
    }
    if (max != 0) {
      m->nw_saved_max = max;  // the game's own since: Off gives the latest back
      GTAVI_CALL1(m, SET_MAX_WANTED_LEVEL, GTAVI_PLAIN, 0);
      m->nw_setmax_count++;
    }
    const uint32_t frame = m->nw_frames++;
    const uint64_t* h = m->played_identity.observed.h;
    if (frame % GTAVI_NW_CLEAR_PERIOD == 0 && GTAVI_NAT(m, GET_PLAYER_WANTED_LEVEL) &&
        GTAVI_NAT(m, CLEAR_PLAYER_WANTED_LEVEL) && m->hold_sample_state == GTAVI_HOLD_SAMPLE_READY) {
      const int heat_pass = frame % GTAVI_NW_HEAT_PERIOD == 0;
      const int32_t incident = heat_pass ? gtavi_law_incident_id(m, h, 1) : -1;  // before the clear
      const int32_t level = gtavi_ret_i32(GTAVI_ECALL0(m, GET_PLAYER_WANTED_LEVEL, h, GTAVI_PLAIN));
      if (level > 0) {
        GTAVI_ECALL0(m, CLEAR_PLAYER_WANTED_LEVEL, h, GTAVI_PLAIN);
        m->nw_clear_count++;
      }
      // Heat pass: the law HUD keeps red stars while the player is known to police, which the
      // clear never removes. Forget the records only when something is there to forget.
      if (heat_pass) {
        const uint32_t heat = gtavi_law_heat(m, h);
        m->nw_heat_checks++;
        m->nw_heat_bits = heat;
        m->nw_heat_seen += heat != 0;
        if (heat || incident != -1 || level > 0) {
          gtavi_law_forget(m, h, incident);
          m->nw_heat_clears++;
        }
      }
    }
    // Second, the player's "wanted level disabled" flag, set right
    // after the clear in stock. Asserted on enable and every GTAVI_NW_DISABLE_PERIOD frames.
    if (GTAVI_NAT(m, SET_DISABLE_PLAYER_WANTED_LEVEL) && disable != GTAVI_HOLD_WAIT) {
      GTAVI_ECALL1(m, SET_DISABLE_PLAYER_WANTED_LEVEL, h, GTAVI_PLAIN, 1);
      gtavi_applied_note(&m->nw_on, m->played_identity.observed.ped, h);
      m->nw_disable_applied = 1;
      m->nw_disable_count++;
    }
  } else if (m->nw_applied || m->nw_disable_applied) {
    if (m->nw_applied) {
      GTAVI_CALL1(m, SET_MAX_WANTED_LEVEL, GTAVI_PLAIN, (uint64_t)(uint32_t)m->nw_saved_max);
      m->nw_setmax_count++;
      m->nw_applied = 0;
    }
    if (disable == GTAVI_HOLD_RELEASE) {
      GTAVI_ECALL1(m, SET_DISABLE_PLAYER_WANTED_LEVEL, m->nw_on.h, GTAVI_PLAIN, 0);
      m->nw_disable_applied = 0;
      m->nw_disable_count++;
    }
  }
}

// --- Full Clear Wanted. ---
// The steps the game's scripts take to also end the heat state (the red stars): read the incident
// id, clear the level, delete the incident, remove the "known to police" records of the player
// (kinds 0 and 4) and their vehicle, and reset the player's law records. Nothing is put back. The
// result comes from a reading a few frames later.

// The character a check reads back: a result is proved only on the character the request was sent
// to (the CPed* and both handle words). Read only while its check runs; every request sets it.
static gtavi_applied_ped s_fc_owner;
static gtavi_applied_ped s_set_owner;
static uint32_t s_fc_absent;  // readback frames with no character to read

static int gtavi_wanted_owner_here(const gtavi_applied_ped* k, uint64_t ped, const uint64_t h[2]) {
  return ped == k->ped && h[0] == k->h[0] && h[1] == k->h[1];
}

// Lock Wanted Level holds stars: a clear would be raised back at its next check. A lock not yet
// applied has not read its level, so it counts until it has.
static int gtavi_wlock_holds_stars(const gtavi_worker_mem* m) {
  return m->wlock_requested && !m->nw_requested && (!m->wlock_applied || m->wlock_level > 0);
}

enum wanted_row { WANTED_CLEAR, WANTED_SET };

enum wanted_message {
  WM_IDLE,
  WM_CHECKING,
  WM_LOCK,
  WM_NEVER,
  WM_WAITING,
  WM_LOCKED,
  WM_BUSY,
  WM_CHANGED,
  WM_UNREAD,
  WM_CLEAN,
  WM_RECOGNIZED,
  WM_STILL,
  WM_RELOCK,
  WM_SET,
  WM_FAILED,
  WM_CAPPED
};

typedef struct {
  int status;
  int kind;
  const char* text;
  const char* toast;
} wanted_reason;

static struct {
  gtavi_applied_ped subject;
  enum wanted_row row;
  enum wanted_message message;
  enum wanted_message unlocked;
  int detached;
  uint32_t toast;
} s_wanted_receipt;

static int gtavi_wanted_blocked(const gtavi_worker_mem* m, enum wanted_row row) {
  return row == WANTED_CLEAR ? gtavi_wlock_holds_stars(m) : m->nw_requested || m->wlock_requested;
}

static enum wanted_message gtavi_wanted_receipt_value(const gtavi_worker_mem* m) {
  const enum wanted_message message = s_wanted_receipt.message;
  if (message == WM_RELOCK && !gtavi_wlock_holds_stars(m)) {
    return s_wanted_receipt.unlocked;
  }
  if ((message == WM_LOCKED &&
       (!gtavi_wanted_blocked(m, s_wanted_receipt.row) || m->nw_requested)) ||
      (message == WM_BUSY && !m->nw_requested)) {
    return WM_IDLE;
  }
  return message;
}

static enum wanted_message gtavi_wanted_reason(const gtavi_worker_mem* m, enum wanted_row row) {
  if (!m) {
    return WM_IDLE;
  }
  const int clear = row == WANTED_CLEAR;
  const uint32_t tick = clear ? m->fc_result_tick : m->wanted_set_tick;
  const int recent =
      !s_wanted_receipt.detached && s_wanted_receipt.row == row && gtavi_recent(m, tick);
  const enum wanted_message last = recent ? gtavi_wanted_receipt_value(m) : WM_IDLE;
  if (clear ? (m->self_request & GTAVI_SELF_REQ_CLEAR_WANTED) || m->fc_wait
            : m->wanted_set_request || m->wanted_set_wait) {
    return WM_CHECKING;
  }
  if (last != WM_IDLE && (last == WM_WAITING || tick == m->tick_count)) {
    return last;
  }
  if (last != WM_IDLE && last != WM_CLEAN && last != WM_RECOGNIZED && last != WM_SET) {
    return last;
  }
  if (gtavi_wanted_blocked(m, row)) {
    return m->nw_requested ? WM_NEVER : WM_LOCK;
  }
  return last;
}

// Only withdraw a notification we inserted. History and other features' messages stay intact.
static void gtavi_wanted_dismiss(gtavi_worker_mem* m) {
  gtavi_toasts* t = &m->core.toasts;
  if (s_wanted_receipt.toast) {
    for (int i = 0; i < GTAVI_TOASTS; ++i) {
      if (t->q[i].seq == s_wanted_receipt.toast) {
        gtavi_toast_remove_(t, i);
        t->generation++;
        break;
      }
    }
    s_wanted_receipt.toast = 0;
  }
  s_wanted_receipt.message = WM_IDLE;
}

static void gtavi_wanted_refresh(gtavi_worker_mem* m) {
  if (s_wanted_receipt.message == WM_IDLE) {
    return;
  }
  const enum wanted_message current = gtavi_wanted_receipt_value(m);
  if (current != s_wanted_receipt.message) {
    gtavi_wanted_dismiss(m);
    s_wanted_receipt.message = current;
  }
  if (current == WM_IDLE || s_wanted_receipt.detached) {
    return;
  }
  const gtavi_played_identity* played = &m->played_identity;
  const gtavi_applied_ped* now = &played->observed;
  if (!now->ped || !(now->h[0] || now->h[1]) || (m->entity_resolver && !played->coherent)) {
    return;
  }

  gtavi_applied_ped* key = &s_wanted_receipt.subject;
  if (current == WM_CHANGED) {
    // A switch can deliver the pointer and handle on different ticks. Only the half
    // still belonging to the old character can settle later.
    const gtavi_applied_ped* owner =
        s_wanted_receipt.row == WANTED_CLEAR ? &s_fc_owner : &s_set_owner;
    if (!key->ped && (played->coherent || now->ped != owner->ped)) {
      key->ped = now->ped;
    }
    if (!(key->h[0] || key->h[1]) && (played->coherent || !gtavi_same_veh(now->h, owner->h))) {
      key->h[0] = now->h[0];
      key->h[1] = now->h[1];
    }
  }
  if (current == WM_WAITING || (key->ped && key->ped != now->ped) ||
      ((key->h[0] || key->h[1]) && !gtavi_same_veh(key->h, now->h))) {
    s_wanted_receipt.detached = 1;  // keep tracking the warning until its cause ends
  }
}

static const wanted_reason* gtavi_wanted_report(gtavi_worker_mem* m, enum wanted_row row,
                                                int announce) {
  static const wanted_reason k_text[] = {
      [WM_IDLE] = {GTAVI_STATUS_NONE, 0, 0, 0},
      [WM_CHECKING] = {GTAVI_STATUS_PENDING, 0, "Checking the level", 0},
      [WM_LOCK] = {GTAVI_STATUS_NONE, 0, "Lock Wanted Level is on", 0},
      [WM_NEVER] = {GTAVI_STATUS_NONE, 0, "Never Wanted is on", 0},
      [WM_WAITING] = {GTAVI_STATUS_FAILED, GTAVI_TOAST_WARN, "Waiting for your character", 0},
      [WM_LOCKED] = {GTAVI_STATUS_FAILED, GTAVI_TOAST_WARN, "Turn off Lock Wanted Level first", 0},
      [WM_BUSY] = {GTAVI_STATUS_FAILED, GTAVI_TOAST_WARN, "Turn off Never Wanted first", 0},
      [WM_CHANGED] = {GTAVI_STATUS_PARTIAL, GTAVI_TOAST_WARN,
                      "Not confirmed: your character changed", 0},
      [WM_UNREAD] = {GTAVI_STATUS_PARTIAL, GTAVI_TOAST_WARN,
                     "Not confirmed: your character could not be read", 0},
      [WM_CLEAN] = {GTAVI_STATUS_DONE, GTAVI_TOAST_SUCCESS, "Wanted level and search cleared",
                    "Wanted level and police search cleared"},
      [WM_RECOGNIZED] = {GTAVI_STATUS_DONE, GTAVI_TOAST_WARN,
                         "Cleared; police may still recognize you",
                         "Wanted level cleared; police may still recognize you"},
      [WM_STILL] = {GTAVI_STATUS_FAILED, GTAVI_TOAST_ERROR, "Still wanted", 0},
      [WM_RELOCK] = {GTAVI_STATUS_FAILED, GTAVI_TOAST_WARN,
                     "Lock Wanted Level will restore the stars", 0},
      [WM_SET] = {GTAVI_STATUS_DONE, GTAVI_TOAST_SUCCESS, "Wanted level set", 0},
      [WM_FAILED] = {GTAVI_STATUS_FAILED, GTAVI_TOAST_ERROR,
                     "The game did not apply the wanted level", 0},
      [WM_CAPPED] = {GTAVI_STATUS_FAILED, GTAVI_TOAST_ERROR,
                     "Above the game's maximum wanted level", 0},
  };
  const enum wanted_message message = gtavi_wanted_reason(m, row);
  const wanted_reason* reason = &k_text[message];
  if (announce && reason->kind) {
    const uint32_t before = m->core.toasts.next_seq;
    if (reason->toast) {
      gtavi_worker_toast(m, reason->kind, k_text[message].toast);
    } else {
      gtavi_worker_toast(m, reason->kind, k_text[message].text);
    }
    if (message != WM_RELOCK && m->core.toasts.next_seq != before) {
      s_wanted_receipt.toast = m->core.toasts.next_seq;
    }
  }
  return reason;
}

static void gtavi_wanted_finish(gtavi_worker_mem* m, enum wanted_row row, int32_t result) {
  static const enum wanted_message clear[] = {
      [GTAVI_FC_R_CLEAN] = WM_CLEAN,     [GTAVI_FC_R_RECOGNIZED] = WM_RECOGNIZED,
      [GTAVI_FC_R_STILL] = WM_STILL,     [GTAVI_FC_R_LOCKED] = WM_LOCKED,
      [GTAVI_FC_R_CHANGED] = WM_CHANGED, [GTAVI_FC_R_UNREAD] = WM_UNREAD,
      [GTAVI_FC_R_RELOCK] = WM_RELOCK,   [GTAVI_FC_R_NOT_READY] = WM_WAITING,
  };
  static const enum wanted_message set[] = {
      [GTAVI_WANTED_R_DONE] = WM_SET,          [GTAVI_WANTED_R_FAILED] = WM_FAILED,
      [GTAVI_WANTED_R_CAPPED] = WM_CAPPED,     [GTAVI_WANTED_R_BUSY] = WM_BUSY,
      [GTAVI_WANTED_R_NOT_READY] = WM_WAITING, [GTAVI_WANTED_R_LOCKED] = WM_LOCKED,
      [GTAVI_WANTED_R_CHANGED] = WM_CHANGED,   [GTAVI_WANTED_R_UNREAD] = WM_UNREAD,
  };
  const enum wanted_message message = row == WANTED_CLEAR ? clear[result] : set[result];
  if (row == WANTED_CLEAR) {
    m->fc_result = result;
    m->fc_result_tick = m->tick_count;
    m->fc_wait = 0;
  } else {
    m->wanted_set_result = result;
    m->wanted_set_tick = m->tick_count;
    m->wanted_set_wait = 0;
  }
  if (s_wanted_receipt.message != message) {
    gtavi_wanted_dismiss(m);
  }
  s_wanted_receipt.row = row;
  s_wanted_receipt.detached = 0;
  s_wanted_receipt.message = message;
  const gtavi_applied_ped* owner = row == WANTED_CLEAR ? &s_fc_owner : &s_set_owner;
  const gtavi_applied_ped* now = &m->played_identity.observed;
  const int refusal =
      message == WM_LOCKED || message == WM_BUSY || message == WM_CAPPED || message == WM_WAITING;
  const gtavi_applied_ped* key = refusal || message == WM_CHANGED ? now : owner;
  gtavi_applied_note(&s_wanted_receipt.subject, key->ped, key->h);
  if (message == WM_CHANGED && !m->played_identity.coherent) {
    if (now->ped == owner->ped) {
      s_wanted_receipt.subject.ped = 0;
    }
    if (gtavi_same_veh(now->h, owner->h)) {
      s_wanted_receipt.subject.h[0] = s_wanted_receipt.subject.h[1] = 0;
    }
  }
  gtavi_wanted_report(m, row, 1);
}

GTAVI_SHARED void gtavi_full_clear_wanted(gtavi_worker_mem* m, const uint64_t h[2]) {
  if (!h) {
    gtavi_wanted_finish(m, WANTED_CLEAR, GTAVI_FC_R_NOT_READY);
    return;
  }
  if (gtavi_wlock_holds_stars(m)) {
    gtavi_wanted_finish(m, WANTED_CLEAR, GTAVI_FC_R_LOCKED);  // nothing sent
    return;
  }
  m->fc_incident = gtavi_law_incident_id(m, h, 1);  // before the clear
  m->fc_heat_before = gtavi_law_heat(m, h);
  if (gtavi_ret_i32(GTAVI_ECALL0(m, GET_PLAYER_WANTED_LEVEL, h, GTAVI_PLAIN)) > 0) {
    // Plain; only when wanted (each clear takes a message from a pool).
    GTAVI_ECALL0(m, CLEAR_PLAYER_WANTED_LEVEL, h, GTAVI_PLAIN);
    m->clear_wanted_count++;
  }
  gtavi_law_forget(m, h, m->fc_incident);
  m->fc_count++;
  gtavi_applied_note(&s_fc_owner, gtavi_player_ped_ptr(m), h);
  s_fc_absent = 0;
  gtavi_wanted_dismiss(m);
  m->fc_result = GTAVI_FC_R_NONE;
  m->fc_wait = GTAVI_FC_READBACK_FRAMES;
}

// The readback: the level, the incident and the heat records a few frames after the clear, on the
// character the clear was sent to.
GTAVI_SHARED void gtavi_worker_full_clear_readback(gtavi_worker_mem* m) {
  if (!m->fc_wait || --m->fc_wait) {
    return;
  }
  uint64_t h[2];
  const uint64_t ped = gtavi_player_ped_ptr(m);
  if (!ped || !gtavi_player_handle(m, h)) {
    if (++s_fc_absent < GTAVI_FC_ABSENT_FRAMES) {
      m->fc_wait = 1;  // no player this frame (loading): read back on the next one
    } else {
      gtavi_wanted_finish(m, WANTED_CLEAR, GTAVI_FC_R_UNREAD);
    }
    return;
  }
  if (!gtavi_wanted_owner_here(&s_fc_owner, ped, h)) {
    gtavi_wanted_finish(m, WANTED_CLEAR, GTAVI_FC_R_CHANGED);
    return;
  }
  m->fc_level_after = gtavi_ret_i32(GTAVI_ECALL0(m, GET_PLAYER_WANTED_LEVEL, h, GTAVI_PLAIN));
  m->fc_active_after =
      GTAVI_NAT(m, IS_LAW_INCIDENT_ACTIVE)
          ? gtavi_ret_bool(GTAVI_ECALL2(m, IS_LAW_INCIDENT_ACTIVE, h, GTAVI_PLAIN, 0, 1))
          : 0;
  m->fc_heat_after = gtavi_law_heat(m, h);
  // Only claim the search ended when the queries could actually be read.
  const int clean = m->fc_level_after == 0 && !m->fc_active_after && !m->fc_heat_after &&
                    GTAVI_NAT(m, LAW_KNOWLEDGE_QUERY) && GTAVI_NAT(m, IS_LAW_INCIDENT_ACTIVE);
  s_wanted_receipt.unlocked = clean ? WM_CLEAN : WM_RECOGNIZED;
  // A lock turned on after the send can have captured the stars the clear removed: it raises them
  // again at its next check.
  gtavi_wanted_finish(m, WANTED_CLEAR,
                      m->fc_level_after > 0        ? GTAVI_FC_R_STILL
                      : gtavi_wlock_holds_stars(m) ? GTAVI_FC_R_RELOCK
                      : clean                      ? GTAVI_FC_R_CLEAN
                                                   : GTAVI_FC_R_RECOGNIZED);
}

void gtavi_clear_wanted_op(const gtavi_menu_item* it, gtavi_op_state* out, void* user) {
  (void)it;
  const wanted_reason* r = gtavi_wanted_report(user, WANTED_CLEAR, 0);
  gtavi_op_set(out, r->status, r->text);
}

void gtavi_set_wanted_op(const gtavi_menu_item* it, gtavi_op_state* out, void* user) {
  (void)it;
  const wanted_reason* r = gtavi_wanted_report(user, WANTED_SET, 0);
  gtavi_op_set(out, r->status, r->text);
}

// Stars can remain after the police lose sight of you or stop chasing you.
int32_t gtavi_wanted_state(int32_t level, int32_t incident, uint32_t heat) {
  const int32_t base = level > 0  ? GTAVI_WS_PURSUIT
                       : incident ? GTAVI_WS_RESPONDING
                                  : GTAVI_WS_CLEAR;
  return base | (heat ? GTAVI_WS_HEAT : 0);
}

int gtavi_wanted_state_text(int32_t state, char* buf, int cap) {
  const int heat = (state & GTAVI_WS_HEAT) != 0;
  const int32_t base = state & 0xff;
  return gtavi_tr_copy(buf, cap,
                       base == GTAVI_WS_PURSUIT      ? (heat ? "Stars + Heat" : "Stars")
                       : base == GTAVI_WS_RESPONDING ? (heat ? "Incident + Heat" : "Incident")
                       : base == GTAVI_WS_CLEAR      ? (heat ? "Heat" : "None")
                                                     : "Unknown");
}

// What the law is doing, read while the menu is open, every GTAVI_READINGS_PERIOD frames. The
// incident's phase and the "time since seen" value are only recorded; they do not change what the
// page shows.
GTAVI_SHARED int32_t gtavi_wanted_sample(gtavi_worker_mem* m, const uint64_t h[2], int32_t level) {
  if (!GTAVI_NAT(m, IS_LAW_INCIDENT_ACTIVE) || !GTAVI_NAT(m, LAW_KNOWLEDGE_QUERY)) {
    return GTAVI_WS_UNKNOWN;
  }
  m->ws_level = level;
  m->ws_incident = gtavi_ret_bool(GTAVI_ECALL2(m, IS_LAW_INCIDENT_ACTIVE, h, GTAVI_PLAIN, 0, 1));
  m->ws_heat = gtavi_law_heat(m, h);
  m->ws_phase = GTAVI_NAT(m, LAW_INCIDENT_PHASE)
                    ? gtavi_ret_i32(GTAVI_ECALL2(m, LAW_INCIDENT_PHASE, h, GTAVI_PLAIN, 0, 1))
                    : 0;
  m->ws_seen_bits = GTAVI_NAT(m, LAW_TIME_SINCE_SEEN)
                        ? (uint32_t)GTAVI_ECALL2(m, LAW_TIME_SINCE_SEEN, h, GTAVI_PLAIN, 0, 1)
                        : 0u;
  m->ws_samples++;
  return gtavi_wanted_state(level, m->ws_incident, m->ws_heat);
}

// --- Set and Lock Wanted Level. ---

void gtavi_feature_set_wanted(int row, int32_t value, void* user) {
  (void)row;
  if (user) {
    ((gtavi_worker_mem*)user)->wanted_set_request = (value < 0 ? 0 : (value > 6 ? 6 : value)) + 1;
  }
}

const char* gtavi_need_wanted_free(void* user) {
  return user && gtavi_wanted_blocked(user, WANTED_SET)
             ? gtavi_wanted_report(user, WANTED_SET, 0)->text
             : 0;
}

const char* gtavi_need_no_lock(void* user) {
  const gtavi_worker_mem* m = (const gtavi_worker_mem*)user;
  return (m && m->wlock_requested && !m->nw_requested) ? "Lock Wanted Level is on" : 0;
}

const char* gtavi_need_no_lock_stars(void* user) {
  return user && gtavi_wanted_blocked(user, WANTED_CLEAR)
             ? gtavi_wanted_report(user, WANTED_CLEAR, 0)->text
             : 0;
}

const char* gtavi_need_no_never_wanted(void* user) {
  const gtavi_worker_mem* m = (const gtavi_worker_mem*)user;
  return (m && m->nw_requested && !m->wlock_requested) ? "Never Wanted is on" : 0;
}

int gtavi_status_set_wanted(void* user) {
  return gtavi_wanted_report(user, WANTED_SET, 0)->status;
}

// The cap follows the player. Only compare readings and hold an incident on the same character.
static gtavi_applied_ped s_wlock_owner;

// Keep a missed live check visible until the next check succeeds, including the ticks
// between periodic checks.
static int s_wlock_waiting;

static int gtavi_wlock_current(gtavi_worker_mem* m) {
  uint64_t h[2];
  if (m->entity_resolver && gtavi_player_handle(m, h)) {
    const uint64_t ped = gtavi_player_ped_ptr(m);
    if (gtavi_played_is(m, ped, h) && (uintptr_t)gtavi_entity_ptr(m, h) == ped) {
      return 1;
    }
  }
  s_wlock_waiting = 1;
  return 0;
}

// Above the game's max the setter would raise the max for good. For a lock reassertion,
// check the character again after the last getter before sending the pinned raise.
static int gtavi_wanted_raise(gtavi_worker_mem* m, const uint64_t h[2], int32_t level) {
  if (level > gtavi_ret_i32(GTAVI_CALL0(m, GET_MAX_WANTED_LEVEL, GTAVI_PLAIN)) ||
      (m->wlock_applied && !gtavi_wlock_current(m))) {
    return 0;
  }
  GTAVI_ECALL1(m, SET_PLAYER_WANTED_LEVEL, h, GTAVI_PINNED, (uint64_t)(uint32_t)level);
  return 1;
}

// A later incident's reset cannot confirm an earlier one. Keep the warning until unlock,
// then give it a full feedback window.
static uint32_t s_wlock_unconfirmed;

void gtavi_wanted_lock_op(const gtavi_menu_item* it, gtavi_op_state* out, void* user) {
  const gtavi_worker_mem* m = user;
  (void)it;
  gtavi_op_clear(out);
  if (m && m->wlock_requested &&
      (!m->wlock_applied || !m->played_identity.coherent || s_wlock_waiting)) {
    gtavi_op_set(out, GTAVI_STATUS_WAITING, "Waiting for your character");
  } else if (m && s_wlock_unconfirmed &&
             (m->wlock_applied || gtavi_recent(m, s_wlock_unconfirmed))) {
    gtavi_op_set(out, GTAVI_STATUS_PARTIAL, "Restore not confirmed");
  }
}

static void gtavi_wlock_escape_release(gtavi_worker_mem* m) {
  if (!m->wlock_escape_held) {
    return;
  }
  m->wlock_escape_reset_ret = gtavi_ret_i32(
      GTAVI_CALL2(m, LAW_RESET_ESCAPE_TIME, GTAVI_PLAIN, (uint64_t)(uint32_t)m->wlock_incident, 0));
  if (m->wlock_escape_reset_ret == -2) {
    s_wlock_unconfirmed = m->tick_count;
  }
  m->wlock_escape_resets++;
  m->wlock_escape_held = 0;
}

// Counts each fall of the wanted level below the locked level, with the incident held at that
// moment and how long it had run, to tell whether holding the escape time is enough. Runs before
// the hold's own pass, which drops an incident that has ended.
static void gtavi_wlock_watch_level(gtavi_worker_mem* m, int32_t now) {
  if (!s_wlock_owner.ped) {
    s_wlock_owner = m->played_identity.observed;
  } else if (now < m->wlock_level && m->wlock_level_now >= m->wlock_level) {
    m->wlock_drops++;
    m->wlock_drop_incident = m->wlock_escape_held ? m->wlock_incident : -1;
    m->wlock_drop_escape =
        m->wlock_escape_held && GTAVI_NAT(m, LAW_GET_ESCAPE_TIME)
            ? gtavi_ret_i32(GTAVI_CALL2(m, LAW_GET_ESCAPE_TIME, GTAVI_PLAIN,
                                        (uint64_t)(uint32_t)m->wlock_incident, 0))
            : 0;
  }
  m->wlock_level_now = now;
}

static void gtavi_wlock_escape_hold(gtavi_worker_mem* m, const uint64_t h[2]) {
  if (!GTAVI_NAT(m, LAW_SET_ESCAPE_TIME) || !GTAVI_NAT(m, LAW_RESET_ESCAPE_TIME)) {
    return;  // never set what could not be reset
  }
  const int32_t id = gtavi_law_incident_id(m, h, 0);
  if (!gtavi_wlock_current(m)) {
    return;
  }
  if (id == -1) {
    if (m->wlock_escape_held) {
      m->wlock_escape_held = 0;  // it ended on its own: nothing to reset
      m->wlock_incident_ends++;
    }
    return;
  }
  if (!m->wlock_escape_held || id != m->wlock_incident) {
    // A replaced incident is gone or no longer the player's: only the new one is set.
    m->world_call.args[0] = (uint64_t)(uint32_t)id;
    m->world_call.args[1] = 0xffffffffu;  // -1
    m->world_call.args[2] = 0;
    gtavi_invoke(m, GTAVI_N_LAW_SET_ESCAPE_TIME, 3, GTAVI_PLAIN);
    m->wlock_escape_sets++;
    m->wlock_incident = id;
    m->wlock_ped = s_wlock_owner.ped;
    m->wlock_escape_held = 1;
  }
  if (GTAVI_NAT(m, LAW_GET_ESCAPE_TIME)) {
    m->wlock_escape_now =
        gtavi_ret_i32(GTAVI_CALL2(m, LAW_GET_ESCAPE_TIME, GTAVI_PLAIN, (uint64_t)(uint32_t)id, 0));
  }
}

// The lock's backstop: the stars fell below the locked level anyway, so raise them back. Only
// ever up to wlock_level, never while the player is in a mission inventory, and never on two
// checks in a row.
static void gtavi_wlock_reassert(gtavi_worker_mem* m, const uint64_t h[2]) {
  if (m->wlock_reassert_rest) {
    m->wlock_reassert_rest = 0;
    return;
  }
  if (m->wlock_level_now >= m->wlock_level || !GTAVI_NAT(m, SET_PLAYER_WANTED_LEVEL) ||
      gtavi_player_in_mission_inventory(m)) {
    return;
  }
  if (gtavi_wanted_raise(m, h, m->wlock_level)) {
    // The zero-star readback predates this write. Unlocking cannot confirm it again.
    if (s_wanted_receipt.message == WM_RELOCK) {
      s_wanted_receipt.unlocked = WM_IDLE;
    }
    m->wlock_reasserts++;
    m->wlock_reassert_tick = m->tick_count;
    m->wlock_reassert_rest = 1;
  }
}

static void gtavi_wlock_check(gtavi_worker_mem* m, const uint64_t h[2]) {
  const int32_t level = gtavi_ret_i32(GTAVI_ECALL0(m, GET_PLAYER_WANTED_LEVEL, h, GTAVI_PLAIN));
  const int32_t max = gtavi_ret_i32(GTAVI_CALL0(m, GET_MAX_WANTED_LEVEL, GTAVI_PLAIN));
  if (!gtavi_wlock_current(m)) {
    return;
  }
  if (!m->wlock_applied) {
    s_wlock_unconfirmed = 0;
    m->wlock_saved_max = max;
    m->wlock_level = level < 0 ? 0 : (level > 6 ? 6 : level);
    m->wlock_applied = 1;
    m->wlock_frames = 1;
    m->wlock_level_now = m->wlock_level;
    m->wlock_drop_incident = -1;
    m->wlock_drop_escape = 0;
    m->wlock_reassert_rest = 0;
    s_wlock_owner = m->played_identity.observed;
  }
  if (max != m->wlock_level) {
    m->wlock_overridden += m->wlock_frames > 1;  // a script moved it after we set it
    // The game's latest, but not a 0: the level that ends it can be the locked one, unseen here.
    if (max) {
      m->wlock_saved_max = max;
    }
    GTAVI_CALL1(m, SET_MAX_WANTED_LEVEL, GTAVI_PLAIN, (uint64_t)(uint32_t)m->wlock_level);
    m->wlock_setmax_count++;
  }
  gtavi_wlock_watch_level(m, level);
  if (m->wlock_level > 0) {
    gtavi_wlock_escape_hold(m, h);
    if (!s_wlock_waiting) {
      gtavi_wlock_reassert(m, h);
    }
  }
}

GTAVI_SHARED void gtavi_worker_wanted(gtavi_worker_mem* m) {
  gtavi_wanted_refresh(m);
  if (!GTAVI_NAT(m, SET_MAX_WANTED_LEVEL) || !GTAVI_NAT(m, GET_MAX_WANTED_LEVEL) ||
      !GTAVI_NAT(m, GET_PLAYER_WANTED_LEVEL)) {
    return;
  }
  uint64_t h[2];
  const int have = gtavi_player_handle(m, h);
  // Lock: hold the max at the level it had when locked (the stock idiom: compare, then set).
  if (m->wlock_requested && !m->nw_requested) {
    // A verified departure ends the old incident hold, even if the live handle
    // changes again before the next level check.
    if (m->wlock_applied && s_wlock_owner.ped && m->played_identity.coherent &&
        !gtavi_played_is(m, s_wlock_owner.ped, s_wlock_owner.h)) {
      gtavi_wlock_escape_release(m);
      s_wlock_owner.ped = 0;
    }
    if (!have || !m->played_identity.coherent || !gtavi_played_is(m, gtavi_player_ped_ptr(m), h)) {
      s_wlock_waiting = 1;
    } else if (!m->wlock_applied || m->wlock_frames++ % GTAVI_WLOCK_PERIOD == 0) {
      s_wlock_waiting = 0;
      gtavi_wlock_check(m, h);
    }
  } else if (m->wlock_applied) {
    gtavi_wlock_escape_release(m);
    if (s_wlock_unconfirmed) {
      s_wlock_unconfirmed = m->tick_count;
    }
    GTAVI_CALL1(m, SET_MAX_WANTED_LEVEL, GTAVI_PLAIN, (uint64_t)(uint32_t)m->wlock_saved_max);
    m->wlock_setmax_count++;
    m->wlock_applied = 0;
    if (gtavi_ret_i32(GTAVI_CALL0(m, GET_MAX_WANTED_LEVEL, GTAVI_PLAIN)) != m->wlock_saved_max) {
      m->wlock_restore_bad++;
      s_wlock_unconfirmed = m->tick_count;
    }
  }
  // Set: verify the last request by readback (from the frame after the call), on the character it
  // was sent to.
  const uint64_t ped = gtavi_player_ped_ptr(m);
  const int readable = have && ped;
  if (m->wanted_set_wait) {
    if (readable && !gtavi_wanted_owner_here(&s_set_owner, ped, h)) {
      gtavi_wanted_finish(m, WANTED_SET, GTAVI_WANTED_R_CHANGED);
    } else if (readable && gtavi_ret_i32(GTAVI_ECALL0(m, GET_PLAYER_WANTED_LEVEL, h,
                                                      GTAVI_PLAIN)) == m->wanted_set_target) {
      gtavi_wanted_finish(m, WANTED_SET, GTAVI_WANTED_R_DONE);
    } else if (--m->wanted_set_wait == 0) {
      gtavi_wanted_finish(m, WANTED_SET, readable ? GTAVI_WANTED_R_FAILED : GTAVI_WANTED_R_UNREAD);
    }
  }
  if (!m->wanted_set_request) {
    return;
  }
  const int32_t level = m->wanted_set_request - 1;
  m->wanted_set_request = 0;
  if (!readable) {
    gtavi_wanted_finish(m, WANTED_SET, GTAVI_WANTED_R_NOT_READY);
    return;
  }
  if (m->nw_requested || m->wlock_requested) {
    gtavi_wanted_finish(m, WANTED_SET,
                        m->nw_requested ? GTAVI_WANTED_R_BUSY : GTAVI_WANTED_R_LOCKED);
    return;
  }
  if (level == 0) {
    // Never the setter for 0: its clear branch reads an unchecked script holder (static finding).
    if (!GTAVI_NAT(m, CLEAR_PLAYER_WANTED_LEVEL)) {
      return;
    }
    GTAVI_ECALL0(m, CLEAR_PLAYER_WANTED_LEVEL, h, GTAVI_PLAIN);
  } else {
    if (!GTAVI_NAT(m, SET_PLAYER_WANTED_LEVEL)) {
      return;
    }
    if (!gtavi_wanted_raise(m, h, level)) {
      gtavi_wanted_finish(m, WANTED_SET, GTAVI_WANTED_R_CAPPED);
      return;
    }
  }
  gtavi_wanted_dismiss(m);
  m->wanted_set_calls++;
  gtavi_applied_note(&s_set_owner, ped, h);
  m->wanted_set_target = level;
  m->wanted_set_wait = GTAVI_WANTED_VERIFY_FRAMES;
  m->wanted_set_result = GTAVI_WANTED_R_NONE;
}

void gtavi_feature_clear_wanted(int row, int32_t value, void* user) {
  (void)row;
  (void)value;
  if (user) {
    ((gtavi_worker_mem*)user)->self_request |= GTAVI_SELF_REQ_CLEAR_WANTED;
  }
}

GTAVI_SHARED void gtavi_wanted_drop(gtavi_worker_mem* m) {
  m->wanted_set_request = 0;  // nothing new; a readback in progress still completes
}
