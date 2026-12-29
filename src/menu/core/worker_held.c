// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) RaringM
// What the menu still has set in the game: the names behind the held bits, and the report the
// player gets after everything was switched off or restored, or the menu unloads. What was not read
// back is reported as unconfirmed.

#include "menu/core/worker_internal.h"
#include "menu/features/world/world.h"

enum { RELEASE_CAPTURED = 1, RELEASE_OFF, RELEASE_RETIRE, RELEASE_COMPLETE };

static int release_still_held(const gtavi_worker_mem* m, const gtavi_release_entry* e) {
  return (e->held_bit & (e->held_word == 1u ? (uint64_t)m->held_mask : m->held_mask_ext)) != 0;
}

static int release_hold_without_readback(unsigned id) {
  switch (id) {
    case GTAVI_RELEASE_ID_HOLD_WANTED:
    case GTAVI_RELEASE_ID_HOLD_AMMO:
    case GTAVI_RELEASE_ID_HOLD_BREATH:
    case GTAVI_RELEASE_ID_HOLD_RAGDOLL:
    case GTAVI_RELEASE_ID_HOLD_VEH_GOD:
    case GTAVI_RELEASE_ID_HOLD_VEH_TYRES:
    case GTAVI_RELEASE_ID_HOLD_CLOCK:
    case GTAVI_RELEASE_ID_HOLD_WANTED_LOCK:
    case GTAVI_RELEASE_ID_HOLD_INVISIBLE:
    case GTAVI_RELEASE_ID_HOLD_TIMESCALE:
    case GTAVI_RELEASE_ID_HOLD_SUPER_JUMP:
    case GTAVI_RELEASE_ID_HOLD_NOCLIP:
    case GTAVI_RELEASE_ID_HOLD_VEH_PROOFS:
    case GTAVI_RELEASE_ID_HOLD_VEH_FUEL:
    case GTAVI_RELEASE_ID_HOLD_BIKE:
    case GTAVI_RELEASE_ID_HOLD_VEH_ENGINE:
    case GTAVI_RELEASE_ID_HOLD_REGEN:
      return 1;
    default:
      return 0;
  }
}

static gtavi_release_outcome release_observe(const gtavi_worker_mem* m, unsigned i, int capture) {
  const gtavi_release_entry* e = &gtavi_release_entries[i];
  if (!e->held_word || i == GTAVI_RELEASE_ID_HOLD_EFFECT || i == GTAVI_RELEASE_ID_HOLD_WEATHER ||
      i == GTAVI_RELEASE_ID_HOLD_FIRST_PERSON || i == GTAVI_RELEASE_ID_HOLD_ACTORS ||
      i == GTAVI_RELEASE_ID_HOLD_GHOST || i == GTAVI_RELEASE_ID_HOLD_GHOST_VEH ||
      i == GTAVI_RELEASE_ID_HOLD_XR || i == GTAVI_RELEASE_ID_HOLD_FIRE ||
      i == GTAVI_RELEASE_ID_HOLD_WAVES || i == GTAVI_RELEASE_ID_HOLD_WATER ||
      i == GTAVI_RELEASE_ID_HOLD_PUDDLES || i == GTAVI_RELEASE_ID_HOLD_WET) {
    return gtavi_worker_release_check(m, i, capture);
  }
  const int held = release_still_held(m, e);
  if (i == GTAVI_RELEASE_ID_HOLD_CLEAR && !held && m->clr.left) {
    return capture ? GTAVI_RELEASE_WAITING : GTAVI_RELEASE_UNCONFIRMED;
  }
  if (!capture && !held &&
      (release_hold_without_readback(i) ||
       (i == GTAVI_RELEASE_ID_HOLD_VEH_SPEED && m->veh_speed_miss_walk == m->release_walk) ||
       (i == GTAVI_RELEASE_ID_HOLD_CLEAR && m->clr.miss_walk == m->release_walk))) {
    return GTAVI_RELEASE_UNCONFIRMED;
  }
  return gtavi_release_state(held, capture);
}

static int release_selected(const gtavi_worker_mem* m, unsigned i, uint32_t classes) {
  const gtavi_release_entry* e = &gtavi_release_entries[i];
  if (!e->held_word) {
    return (classes & e->kind) != 0;
  }
  if (!m->release_all && e->held_word == 1 && !(e->held_bit & GTAVI_ALL_OFF_MASK)) {
    return 0;
  }
  if (i == GTAVI_RELEASE_ID_HOLD_ACTORS) {
    // Stop and remove can leave different members of the group in place.
    return (classes & (GTAVI_RELEASE_STOP | GTAVI_RELEASE_REMOVE)) ==
           (GTAVI_RELEASE_STOP | GTAVI_RELEASE_REMOVE);
  }
  if (i == GTAVI_RELEASE_ID_HOLD_OBJECTS || i == GTAVI_RELEASE_ID_HOLD_PICKUP) {
    return (classes & GTAVI_RELEASE_REMOVE) != 0;
  }
  if (i == GTAVI_RELEASE_ID_HOLD_LOOK || i == GTAVI_RELEASE_ID_HOLD_VEH_LOCK ||
      i == GTAVI_RELEASE_ID_HOLD_ROOF || i == GTAVI_RELEASE_ID_HOLD_GEAR ||
      i == GTAVI_RELEASE_ID_HOLD_ANCHOR || i == GTAVI_RELEASE_ID_HOLD_POWER ||
      i == GTAVI_RELEASE_ID_HOLD_GEARS || i == GTAVI_RELEASE_ID_HOLD_FADE ||
      i == GTAVI_RELEASE_ID_HOLD_DRUNK) {
    return (classes & GTAVI_RELEASE_REVERT) != 0;
  }
  return (classes & GTAVI_RELEASE_STOP) != 0;
}

GTAVI_SHARED void gtavi_release_capture(gtavi_worker_mem* m, uint32_t classes) {
  if (!m) {
    return;
  }
  gtavi_worker_release_snapshot(m, classes);
  m->release_tracking = RELEASE_CAPTURED;
  m->release_start_tick = m->tick_count;
  m->release_walk++;
  gtavi_release_claim_departs(m, 1);
  for (unsigned i = 0; i < GTAVI_RELEASE_COUNT; ++i) {
    m->release_outcomes[i] =
        release_selected(m, i, classes) ? release_observe(m, i, 1) : GTAVI_RELEASE_NOTHING;
  }
  m->release_play_as = (classes & GTAVI_RELEASE_STOP) != 0;
}

GTAVI_SHARED void gtavi_release_capture_retirement(gtavi_worker_mem* m) {
  if (m->release_tracking != RELEASE_RETIRE) {
    gtavi_release_capture(m, GTAVI_RELEASE_ALL);
    m->release_tracking = RELEASE_RETIRE;
  }
}

static int release_failed(gtavi_release_outcome outcome) {
  return outcome == GTAVI_RELEASE_UNCONFIRMED || outcome == GTAVI_RELEASE_REFUSED;
}

static int release_update_one(uint8_t* recorded, gtavi_release_outcome now, int expired) {
  if (now == GTAVI_RELEASE_WAITING && expired) {
    now = GTAVI_RELEASE_UNCONFIRMED;
  }
  *recorded = now;
  return now == GTAVI_RELEASE_WAITING;
}

static int release_summary(const gtavi_worker_mem* m, char* text, int cap);
static int release_recent(const gtavi_worker_mem* m);
static __attribute__((noinline)) void restore_all_report(const gtavi_worker_mem* m,
                                                         gtavi_op_state* out,
                                                         gtavi_worker_mem* toast_m);

static void release_record_held(gtavi_worker_mem* m) {
  uint32_t held = 0;
  uint64_t held_ext = 0;
  for (unsigned i = 0; i < GTAVI_RELEASE_COUNT; ++i) {
    if (!release_failed(m->release_outcomes[i]) || !release_still_held(m, &gtavi_release_entries[i])) {
      continue;
    }
    if (gtavi_release_entries[i].held_word == 1u) {
      held |= (uint32_t)gtavi_release_entries[i].held_bit;
    } else {
      held_ext |= gtavi_release_entries[i].held_bit;
    }
  }
  m->all_off_left = held;
  m->all_off_left_ext = held_ext;
}

static int release_is_play_as(unsigned i) {
  return i == GTAVI_RELEASE_ID_PLAY_AS || i == GTAVI_RELEASE_ID_HOLD_PLAY_AS;
}

// The result is out: what comes up from now on can only change it.
static int release_over(const gtavi_worker_mem* m) {
  return !m->release_tracking || m->release_tracking == RELEASE_COMPLETE;
}

// Play As has two entries, set after each of its steps: `owed`, whether the return to the player's
// own character is still to come, and `held`, its held bit as of now (held_mask_ext is older). The
// outcome can show after everything else has settled, so they follow it while the result is on
// screen. `sent`: a new take was sent since. That one is not part of this release, and what was
// owed before it stays unconfirmed.
GTAVI_SHARED void gtavi_release_play_as(gtavi_worker_mem* m, int owed, int held, int sent) {
  if (!m->release_play_as) {
    return;
  }
  const int over = release_over(m);
  if (over && !release_recent(m)) {
    m->release_play_as = 0;
    return;
  }
  const gtavi_release_outcome was = m->release_outcomes[GTAVI_RELEASE_ID_PLAY_AS];
  const gtavi_release_outcome now =
      !owed ? (was == GTAVI_RELEASE_NOTHING ? was : GTAVI_RELEASE_VERIFIED)
      : over || sent || m->tick_count - m->release_start_tick >= GTAVI_ALL_OFF_SETTLE_TICKS
          ? GTAVI_RELEASE_UNCONFIRMED
          : GTAVI_RELEASE_WAITING;
  m->release_outcomes[GTAVI_RELEASE_ID_PLAY_AS] = now;
  m->release_outcomes[GTAVI_RELEASE_ID_HOLD_PLAY_AS] = now;
  m->release_play_as = !sent;
  if (over) {
    m->all_off_left_ext &= ~(uint64_t)GTAVI_HELD2_PLAY_AS;
    if (now == GTAVI_RELEASE_UNCONFIRMED && held) {
      m->all_off_left_ext |= GTAVI_HELD2_PLAY_AS;
    }
    release_summary(m, m->all_off_text, (int)sizeof(m->all_off_text));
  }
}

// The character created for Play As is to be removed from now on. Until here Play As's own entries
// spoke for them; now the release those entries follow waits for the removal too. A result already
// on screen is about the character its take was for (`taken`), not about one created later and
// refused before a take.
GTAVI_SHARED void gtavi_release_play_as_copy(gtavi_worker_mem* m, int taken) {
  if (m->release_play_as && (taken || !release_over(m))) {
    m->release_outcomes[GTAVI_RELEASE_ID_PED_CREATE] =
        release_over(m) ? GTAVI_RELEASE_UNCONFIRMED : GTAVI_RELEASE_WAITING;
  }
}

GTAVI_SHARED void gtavi_release_update(gtavi_worker_mem* m) {
  if (!m->release_tracking || m->release_tracking == RELEASE_CAPTURED) {
    return;
  }
  const int complete = m->release_tracking == RELEASE_COMPLETE;
  const int retirement = m->release_tracking == RELEASE_RETIRE;
  if (complete && !release_recent(m)) {
    return;
  }
  const int expired =
      !retirement && m->tick_count - m->release_start_tick >= GTAVI_ALL_OFF_SETTLE_TICKS;
  if (!complete) {
    gtavi_release_claim_departs(m, 0);
  }
  int waiting = 0;
  int settled = 0;
  int unconfirmed = 0;
  for (unsigned i = 0; i < GTAVI_RELEASE_COUNT; ++i) {
    if (release_is_play_as(i)) {
      waiting |= m->release_outcomes[i] == GTAVI_RELEASE_WAITING;
    } else if (m->release_outcomes[i] == GTAVI_RELEASE_WAITING) {
      const gtavi_release_outcome now = release_observe(m, i, 0);
      if (i == GTAVI_RELEASE_ID_ACTOR_ORDERS && expired && now == GTAVI_RELEASE_WAITING) {
        m->release_orders_timeout = 1;
      }
      waiting |= release_update_one(&m->release_outcomes[i], now, expired);
    } else if (m->release_outcomes[i] == GTAVI_RELEASE_UNCONFIRMED &&
               release_observe(m, i, 0) == GTAVI_RELEASE_VERIFIED) {
      m->release_outcomes[i] = GTAVI_RELEASE_VERIFIED;
      settled = 1;
    }
    unconfirmed |= m->release_outcomes[i] == GTAVI_RELEASE_UNCONFIRMED;
  }
  if (retirement || waiting || (complete && !settled)) {
    return;
  }
  if (!complete) {
    gtavi_release_finish(m);
  }
  release_record_held(m);
  m->all_off_done_tick = m->tick_count ? m->tick_count : 1u;
  m->all_off_done_ms = m->core.now_ms;
  release_summary(m, m->all_off_text, (int)sizeof(m->all_off_text));
  if (m->all_off_classes == GTAVI_RELEASE_REMOVE) {
    restore_all_report(m, 0, m);
  }
  m->release_tracking = unconfirmed ? RELEASE_COMPLETE : 0;
}

void gtavi_all_off_begin_selected(void* user, uint32_t classes) {
  gtavi_worker_mem* m = (gtavi_worker_mem*)user;
  if (m && (classes & GTAVI_RELEASE_ALL)) {
    if (m->release_tracking != RELEASE_CAPTURED) {
      gtavi_release_capture(m, classes);
    }
    m->release_tracking = RELEASE_OFF;
    m->all_off_classes = classes & GTAVI_RELEASE_ALL;
    m->all_off_tick = m->tick_count ? m->tick_count : 1u;
    gtavi_release_unlisted(m, m->all_off_classes);
    m->all_off_done_tick = 0;
    m->all_off_done_ms = 0;
    m->all_off_left = 0;
    m->all_off_left_ext = 0;
  }
}

void gtavi_all_off_begin(void* user) {
  gtavi_all_off_begin_selected(user, GTAVI_RELEASE_ALL);
}

GTAVI_SHARED int gtavi_release_in_progress(const void* user) {
  const gtavi_worker_mem* m = user;
  return !m || m->release_all || gtavi_all_off_selects(m, GTAVI_RELEASE_ALL);
}

GTAVI_SHARED void gtavi_restore_all_begin(void* user) {
  gtavi_worker_mem* m = user;
  if (gtavi_release_in_progress(m)) {
    return;
  }
  gtavi_all_off_begin_selected(m, GTAVI_RELEASE_REMOVE);
  for (unsigned i = 0; i < GTAVI_RELEASE_COUNT; ++i) {
    if (m->release_outcomes[i] != GTAVI_RELEASE_NOTHING) {
      return;
    }
  }
  gtavi_release_update(m);
}

static const struct {
  uint32_t bit;
  const char* name;
} k_held_names[] = {
#define GTAVI_HELD_BIT(word, bit, id, name, tool) GTAVI_HELD_NAME##word(id, name)
#define GTAVI_HELD_NAME1(id, name) {GTAVI_HELD_##id, name},
#define GTAVI_HELD_NAME2(id, name)
#include "worker_held.def"
#undef GTAVI_HELD_NAME1
#undef GTAVI_HELD_NAME2
#undef GTAVI_HELD_BIT
};

const char* gtavi_held_name(uint32_t mask) {
  for (uint32_t i = 0; i < sizeof(k_held_names) / sizeof(k_held_names[0]); ++i) {
    if (mask & k_held_names[i].bit) {
      return k_held_names[i].name;
    }
  }
  return 0;
}

// Word 1 is 32 bits and word 2 is 64. The unit contributors return 32 bits: one that holds a bit
// from 32 up is widened where it joins held_mask_ext.
#define GTAVI_HELD_BIT(word, bit, id, name, tool) \
  _Static_assert((bit) < ((word) == 2 ? 64 : 32), "held bit " #id " does not fit its word");
#include "worker_held.def"
#undef GTAVI_HELD_BIT

const char* gtavi_held_ext_name(uint64_t mask) {
  return
#define GTAVI_HELD_BIT(word, bit, id, name, tool) GTAVI_HELD_NAME##word(id, name)
#define GTAVI_HELD_NAME1(id, name)
#define GTAVI_HELD_NAME2(id, name) (mask & GTAVI_HELD2_##id) ? name:
#include "worker_held.def"
#undef GTAVI_HELD_NAME1
#undef GTAVI_HELD_NAME2
#undef GTAVI_HELD_BIT
      0;
}

GTAVI_SHARED int gtavi_held_bit(const void* user, uint32_t h) {
  const gtavi_worker_mem* m = (const gtavi_worker_mem*)user;
  if (h < GTAVI_HOLDS2_BIT0) {
    return (m->held_mask >> (h - GTAVI_HOLDS_BIT0)) & 1u;
  }
  return (int)((m->held_mask_ext >> (h - GTAVI_HOLDS2_BIT0)) & 1u);
}

static void release_add_name(gtavi_writer* w, const char* name, int* names) {
  if (!name) {
    return;
  }
  if ((*names)++) {
    gtavi_put(w, ", ");
  }
  gtavi_put_tr(w, name);
}

// What stays open of one character's look. It goes back on its own character only: say whom to
// switch to, once the one played reads.
static const char* release_look_name(const gtavi_worker_mem* m, uint32_t owner) {
  const gtavi_cs_original* original = &m->cs_original[owner - 1u];
  if (m->cs_original[owner - 1u].held && m->played_identity.coherent &&
      gtavi_cs_character(m) != owner) {
    return owner == GTAVI_CHAR_LUCIA ? "Character Studio: switch to Lucia"
                                     : "Character Studio: switch to Jason";
  }
  return !original->held && !original->unresolved && (original->lost & GTAVI_CS_LOST_STAY)
             ? "Character Studio: changes may stay"
             : "Character Studio";
}

static int release_summary(const gtavi_worker_mem* m, char* text, int cap) {
  gtavi_writer w;
  gtavi_writer_init(&w, text, cap);
  int failed = 0;
  int play_as = 0;
  int incomplete = 0;
  for (unsigned i = 0; i < GTAVI_RELEASE_COUNT; ++i) {
    const gtavi_release_entry* entry = &gtavi_release_entries[i];
    if (release_failed(m->release_outcomes[i])) {
      ++failed;
      play_as += release_is_play_as(i);
      incomplete |= entry->check != 0 || !release_still_held(m, entry);
    }
  }
  if (!failed) {
    return 0;
  }
  // The job and its hold are one thing to say: who is played, and the way back. Not of a take that
  // a newer one has replaced: Return no longer leads back from it.
  if (failed == play_as && m->release_play_as) {
    gtavi_put_tr(&w, m->pa_p_gone
                         ? "Your character is gone"
                         : "Play As unconfirmed. If you are not back, use Return to My Character.");
    return 1;
  }
  if (failed == 1 && incomplete) {
    if (release_failed(m->release_outcomes[GTAVI_RELEASE_ID_GOD_RELEASE])) {
      gtavi_put_tr(&w, "God Mode release unconfirmed. Restart the game if it persists.");
      return 1;
    }
  }
  gtavi_put_tr(&w, incomplete ? "Release incomplete for" : "Still held:");
  gtavi_put(&w, " ");
  int names = 0;
  for (unsigned i = 0; i < GTAVI_RELEASE_COUNT; ++i) {
    if (!release_failed(m->release_outcomes[i])) {
      continue;
    }
    if (i == GTAVI_RELEASE_ID_ACTOR_ORDERS &&
        (m->release_stand || m->release_wheel || m->release_ride)) {
      if (m->release_ride) {
        release_add_name(&w, "Ride With Them", &names);
      }
      if (m->release_stand) {
        release_add_name(&w, "Hold Position", &names);
      }
      if (m->release_wheel) {
        release_add_name(&w, "Take the Wheel", &names);
      }
      if (m->release_orders_timeout) {
        release_add_name(&w, "Other People orders", &names);
      }
      continue;
    }
    if (i == GTAVI_RELEASE_ID_HOLD_XR || i == GTAVI_RELEASE_ID_HOLD_FIRE) {
      const int k = i == GTAVI_RELEASE_ID_HOLD_XR ? GTAVI_SHOT_EXPLOSIVE : GTAVI_SHOT_FIRE;
      if (m->shot_history[k].count) {
        release_add_name(&w,
                         k == GTAVI_SHOT_EXPLOSIVE ? "Explosive Rounds: former character not reset"
                                                   : "Fire Rounds: former character not reset",
                         &names);
        if (!m->shot[k].owned) {
          continue;
        }
      }
    }
    if (i == GTAVI_RELEASE_ID_STUDIO_LUCIA || i == GTAVI_RELEASE_ID_STUDIO_JASON) {
      const char* lucia = release_failed(m->release_outcomes[GTAVI_RELEASE_ID_STUDIO_LUCIA])
                              ? release_look_name(m, GTAVI_CHAR_LUCIA)
                              : "";
      const char* name =
          i == GTAVI_RELEASE_ID_STUDIO_LUCIA ? lucia : release_look_name(m, GTAVI_CHAR_JASON);
      if (i == GTAVI_RELEASE_ID_STUDIO_LUCIA || !gtavi_str_eq(name, lucia)) {
        release_add_name(&w, name, &names);
      }
      continue;
    }
    // The hold is the same look, named by its character's line.
    if (i == GTAVI_RELEASE_ID_HOLD_LOOK &&
        (release_failed(m->release_outcomes[GTAVI_RELEASE_ID_STUDIO_LUCIA]) ||
         release_failed(m->release_outcomes[GTAVI_RELEASE_ID_STUDIO_JASON]))) {
      continue;
    }
    unsigned first = 0;
    while (first < i &&
           (!release_failed(m->release_outcomes[first]) ||
            !gtavi_str_eq(gtavi_release_entries[i].name, gtavi_release_entries[first].name))) {
      ++first;
    }
    if (first == i) {
      release_add_name(&w, gtavi_release_entries[i].name, &names);
    }
  }
  return 1;
}

// When all that stays open are holds the menu let go of and nothing read afterwards: says that with
// the first names, and returns 1. It must not say the effect is gone, because a hold also ends with
// its character, without a reset being sent. Anything else open is left to release_summary, also
// the two listed holds that do read back.
static int release_only_unasked(const gtavi_worker_mem* m, char* text, int cap) {
  char list[128];
  gtavi_writer names;
  gtavi_writer_init(&names, list, (int)sizeof(list));
  int named = 0;
  int32_t more = 0;
  for (unsigned i = 0; i < GTAVI_RELEASE_COUNT; ++i) {
    if (m->release_outcomes[i] == GTAVI_RELEASE_REFUSED) {
      return 0;
    }
    if (m->release_outcomes[i] != GTAVI_RELEASE_UNCONFIRMED) {
      continue;
    }
    const gtavi_release_entry* e = &gtavi_release_entries[i];
    // The weather was let go of as well, but the game takes up to a minute to end it.
    const int changing = i == GTAVI_RELEASE_ID_HOLD_WEATHER &&
                         m->weather_release_result == GTAVI_WEATHER_R_TRANSITION;
    if (!changing &&
        (!release_hold_without_readback(i) || i == GTAVI_RELEASE_ID_HOLD_VEH_PROOFS ||
         i == GTAVI_RELEASE_ID_HOLD_WANTED_LOCK || release_still_held(m, e))) {
      return 0;
    }
    if (named < 3) {
      release_add_name(&names, e->name, &named);
    } else {
      ++more;
    }
  }
  if (!named) {
    return 0;
  }
  if (more) {
    const gtavi_arg count = GTAVI_ARG_INT(more);
    gtavi_put_fmt(&names, " and {0} more", &count, 1);
  }
  const gtavi_arg arg = gtavi_arg_raw(list, GTAVI_RAW_RESOLVED_TEXT);
  gtavi_writer w;
  gtavi_writer_init(&w, text, cap);
  gtavi_put_fmt(&w, "Stopped. Not confirmed by the game: {0}.", &arg, 1);
  return 1;
}

void gtavi_all_off_op(const gtavi_menu_item* it, gtavi_op_state* out, void* user) {
  (void)it;
  const gtavi_worker_mem* m = (const gtavi_worker_mem*)user;
  if (!m || !out || !m->all_off_tick || m->all_off_classes == GTAVI_RELEASE_REMOVE) {
    return;
  }
  if (!m->all_off_done_tick) {
    out->status = GTAVI_STATUS_LOADING;
    out->progress = -1;
    out->text = "Releasing features";
    return;
  }
  if (!gtavi_recent(m, m->all_off_done_tick)) {
    return;
  }
  static char text[320];
  if (release_only_unasked(m, text, (int)sizeof(text))) {
    out->status = GTAVI_STATUS_NONE;  // neither a failure nor verified: the text says it all
    out->text = text;
  } else if (release_summary(m, text, (int)sizeof(text))) {
    out->status = GTAVI_STATUS_PARTIAL;
    out->text = text;
  } else {
    out->status = GTAVI_STATUS_DONE;
  }
}

static int release_recent(const gtavi_worker_mem* m) {
  if (m->all_off_classes == GTAVI_RELEASE_REMOVE && m->all_off_done_ms && m->core.now_ms) {
    return (uint32_t)(m->core.now_ms - m->all_off_done_ms) < GTAVI_TOAST_MS_READ;
  }
  return gtavi_recent(m, m->all_off_done_tick);
}

static __attribute__((noinline)) void restore_all_report(const gtavi_worker_mem* m,
                                                         gtavi_op_state* out,
                                                         gtavi_worker_mem* toast_m) {
  static const uint8_t entries[3] = {
      GTAVI_RELEASE_ID_PLACED_OBJECTS,
      GTAVI_RELEASE_ID_PLACED_PICKUP,
      GTAVI_RELEASE_ID_PLACED_PEOPLE,
  };
  static const char* const names[3] = {"Props", "Pickup", "Spawned People"};
  // Nothing-to-remove covers an item that was never placed and one that was already gone.
  static const char* const groups[3] = {"Removed", "Nothing to remove", "Unresolved"};
  static const uint8_t kinds[3] = {GTAVI_TOAST_SUCCESS, GTAVI_TOAST_INFO, GTAVI_TOAST_WARN};
  static char text[160];
  uint8_t group_of[3];
  uint8_t in_group[3] = {0};
  for (unsigned i = 0; i < 3; ++i) {
    const gtavi_release_outcome o = m->release_outcomes[entries[i]];
    group_of[i] = o == GTAVI_RELEASE_VERIFIED ? 0u : o == GTAVI_RELEASE_NOTHING ? 1u : 2u;
    if (group_of[i] == 1u && entries[i] == GTAVI_RELEASE_ID_PLACED_PICKUP &&
        !gtavi_arm_has(m, GTAVI_ARM_PICKUP)) {
      group_of[i] = 3u;  // this build places none: not named
      continue;
    }
    ++in_group[group_of[i]];
  }
  if (out) {
    out->status = in_group[2] ? GTAVI_STATUS_PARTIAL : GTAVI_STATUS_DONE;
    out->text = text;
  }
  if (toast_m) {
    gtavi_toast_drop_flag(&toast_m->core.toasts, GTAVI_TOAST_F_RESTORE_ALL);
  }
  gtavi_writer w;
  gtavi_writer_init(&w, text, (int)sizeof(text));
  if (!in_group[0] && !in_group[2]) {
    gtavi_put_tr(&w, groups[1]);
    if (toast_m) {
      gtavi_worker_toast_formatted_flags(toast_m, GTAVI_TOAST_INFO, text,
                                         GTAVI_TOAST_F_READ | GTAVI_TOAST_F_RESTORE_ALL);
    }
    return;
  }
  for (unsigned g = 0; g < 3; ++g) {
    if (!in_group[g]) {
      continue;
    }
    if (w.len) {
      gtavi_put(&w, ". ");
    }
    const int start = w.len;
    gtavi_put_tr(&w, groups[g]);
    gtavi_put(&w, ": ");
    int first = 1;
    for (unsigned i = 0; i < 3; ++i) {
      if (group_of[i] == g) {
        gtavi_put(&w, first ? "" : ", ");
        first = 0;
        gtavi_put_tr(&w, names[i]);
      }
    }
    if (toast_m) {
      gtavi_worker_toast_formatted_flags(toast_m, kinds[g], text + start,
                                         GTAVI_TOAST_F_READ | GTAVI_TOAST_F_RESTORE_ALL);
    }
  }
}

void gtavi_restore_all_op(const gtavi_menu_item* it, gtavi_op_state* out, void* user) {
  (void)it;
  const gtavi_worker_mem* m = user;
  if (!m || !out || m->release_all || !m->all_off_tick ||
      m->all_off_classes != GTAVI_RELEASE_REMOVE) {
    return;
  }
  if (!m->all_off_done_tick) {
    out->status = GTAVI_STATUS_LOADING;
    out->progress = -1;
    out->text = "Removing menu-placed items";
    return;
  }
  if (!release_recent(m)) {
    return;
  }
  restore_all_report(m, out, 0);
}
