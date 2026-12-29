// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) RaringM
// Three things set on a person or the player and taken back: Ride in Front, Fighting Style and
// Drunk. The rules are in people.h.

#include "menu/core/worker_internal.h"
#include "menu/features/people/people.h"

// --- People > [actor] > Ride in Front (people.h GTAVI_FRONT_*)
enum { GTAVI_FRONT_VERIFIED = 1, GTAVI_FRONT_UNCONFIRMED };

static int gtavi_front_natives(const gtavi_worker_mem* m) {
  return GTAVI_NAT(m, SET_PED_GROUP_MEMBER_PASSENGER_INDEX) && m->ped_transport_comp_fn &&
         m->entity_resolver;
}

// 0 = unavailable (identity / ped type); 1 = read: *decoded = (int8)byte >> 3, or -1 with no
// component (the constructor's negative lane), *have_comp says which.
static int gtavi_front_read(gtavi_worker_mem* m, uint32_t s, int* have_comp, int32_t* decoded) {
  const uint8_t* ent = gtavi_entity_ptr(m, m->actors[s].h);
  if (!ent || (uint64_t)(uintptr_t)ent != m->actors[s].ptr ||
      ent[GTAVI_ENTITY_TYPE_OFFSET] != GTAVI_ENTITY_TYPE_PED) {
    return 0;
  }
  const uint8_t* comp = gtavi_game_lookup_ptr(m->ped_transport_comp_fn,
                                              *(const uint32_t*)(ent + GTAVI_ENTITY_ID_OFFSET));
  *have_comp = comp != 0;
  *decoded =
      comp ? (int32_t)(*(const volatile int8_t*)(comp + GTAVI_PED_TRANSPORT_SEAT_OFFSET)) >> 3 : -1;
  m->front_last_decoded = *decoded;
  return 1;
}

static void gtavi_front_report(gtavi_worker_mem* m, uint32_t id, int32_t r) {
  m->front_result = r;
  m->front_result_actor = id;
  m->front_tick = m->tick_count;
}

static void gtavi_front_drop(gtavi_worker_mem* m, uint32_t s, int32_t why) {
  m->actors[s].front_on = 0;
  if (why == GTAVI_FRONT_R_SUPERSEDED) {
    m->front_superseded++;
  }
  gtavi_front_report(m, m->actors[s].id, why);
}

static int gtavi_front_observe(gtavi_worker_mem* m, uint32_t s, int32_t d) {
  const int pending = m->actors[s].front_on == GTAVI_FRONT_UNCONFIRMED;
  if (d != 1) {
    gtavi_front_drop(m, s, pending && d == m->actors[s].front_before ? GTAVI_FRONT_R_NOT_TAKEN
                                                                    : GTAVI_FRONT_R_SUPERSEDED);
    return 0;
  }
  if (pending) {
    m->actors[s].front_on = GTAVI_FRONT_VERIFIED;
    gtavi_front_report(m, m->actors[s].id, GTAVI_FRONT_R_APPLIED);
  }
  return 1;
}

// Ours goes back: read first (same actor, a component, our 1); the value before; read back.
GTAVI_SHARED void gtavi_front_restore(gtavi_worker_mem* m, uint32_t s) {
  const int stopping = m->release_all || gtavi_all_off_selects(m, GTAVI_RELEASE_STOP);
  if (stopping && (m->release_front_missed & (1u << s))) {
    return;
  }
  if (!gtavi_front_natives(m) || !gtavi_ac_continuing(m, s)) {
    if (stopping && m->actors[s].claim_ended) {  // a script has them: no later try can be ours
      m->release_front_missed |= 1u << s;
    }
    gtavi_front_report(m, m->actors[s].id, GTAVI_FRONT_R_UNRESOLVED);
    return;
  }
  int comp = 0;
  int32_t d = 0;
  if (!gtavi_front_read(m, s, &comp, &d) || !comp) {
    gtavi_front_report(m, m->actors[s].id, GTAVI_FRONT_R_UNRESOLVED);
    return;
  }
  if (!gtavi_front_observe(m, s, d)) {
    return;
  }
  const int scope = gtavi_guard_open(m, (int)s);
  const int32_t before = m->actors[s].front_before;
  GTAVI_ECALL1(m, SET_PED_GROUP_MEMBER_PASSENGER_INDEX, m->actors[s].h, GTAVI_PLAIN,
               (uint64_t)(uint32_t)(before - 1));
  if (gtavi_front_read(m, s, &comp, &d) && comp && d == before) {
    m->actors[s].front_on = 0;
    m->front_restores++;
    gtavi_front_report(m, m->actors[s].id, GTAVI_FRONT_R_RESTORED);
  } else {
    m->front_restore_misses++;
    if (stopping) {
      m->release_front_missed |= 1u << s;
    }
    gtavi_front_report(m, m->actors[s].id, GTAVI_FRONT_R_RESTORE_MISS);
  }
  if (gtavi_guard_close(m, scope)) {
    gtavi_front_report(m, m->actors[s].id, GTAVI_FRONT_R_UNRESOLVED);
  }
}

static void gtavi_front_service(gtavi_worker_mem* m) {
  const uint32_t id = m->front_req_actor;
  const int on = m->front_req == 1;
  m->front_req = 0;
  const int s = gtavi_ac_slot(m, id);
  if (s < 0 || !gtavi_front_natives(m) || !gtavi_ac_continuing(m, (uint32_t)s)) {
    gtavi_front_report(m, id, GTAVI_FRONT_R_REFUSED);
    return;
  }
  int comp = 0;
  int32_t d = 0;
  if (!gtavi_front_read(m, (uint32_t)s, &comp, &d)) {
    gtavi_front_report(m, id, GTAVI_FRONT_R_UNAVAILABLE);
    return;
  }
  if (!on) {
    if (m->actors[s].front_on) {
      gtavi_front_restore(m, (uint32_t)s);
    } else {
      gtavi_front_report(m, id, GTAVI_FRONT_R_ALREADY_OFF);
    }
    return;
  }
  if (m->actors[s].front_on) {
    if (!comp) {
      gtavi_front_report(m, id, GTAVI_FRONT_R_UNRESOLVED);
      return;
    }
    if (d == 1) {
      m->actors[s].front_on = GTAVI_FRONT_VERIFIED;
      gtavi_front_report(m, id, GTAVI_FRONT_R_APPLIED);  // still ours: nothing sent
      return;
    }
    gtavi_front_drop(m, (uint32_t)s, GTAVI_FRONT_R_SUPERSEDED);  // the game's now; taken fresh
  }
  if (!GTAVI_SEND1(m, s, SET_PED_GROUP_MEMBER_PASSENGER_INDEX, GTAVI_PLAIN, 0)) {
    gtavi_front_report(m, id, GTAVI_FRONT_R_REFUSED);
    return;
  }
  m->actors[s].front_before = d;
  m->actors[s].front_on = GTAVI_FRONT_UNCONFIRMED;
  m->front_sets++;
  if (gtavi_ac_continuing(m, (uint32_t)s) && gtavi_front_read(m, (uint32_t)s, &comp, &d) && comp) {
    gtavi_front_observe(m, (uint32_t)s, d);
  } else {
    gtavi_front_report(m, id, GTAVI_FRONT_R_UNCONFIRMED);
  }
}

GTAVI_SHARED void gtavi_worker_front(gtavi_worker_mem* m) {
  const int all_off = m->release_all || gtavi_all_off_selects(m, GTAVI_RELEASE_STOP);
  if (all_off) {
    m->front_req = 0;
  } else if (m->front_req) {
    gtavi_front_service(m);
  }
  if (!all_off && m->tick_count % GTAVI_GAIT_CHECK_TICKS != 0) {
    return;
  }
  for (uint32_t i = 0; i < GTAVI_ACTORS_MAX; ++i) {
    if (!m->actors[i].front_on || m->actors[i].state == GTAVI_ACTOR_FREE) {
      continue;
    }
    if (all_off || gtavi_ac_played(m, i)) {
      gtavi_front_restore(m, i);
      continue;
    }
    int comp = 0;
    int32_t d = 0;
    if (gtavi_front_natives(m) &&
        (m->actors[i].front_on == GTAVI_FRONT_VERIFIED || gtavi_ac_continuing(m, i)) &&
        gtavi_front_read(m, i, &comp, &d) && comp) {
      gtavi_front_observe(m, i, d);
    }
  }
}

const char* gtavi_actor_front_unavailable(void* user, uint32_t actor_id) {
  gtavi_worker_mem* m = (gtavi_worker_mem*)user;
  if (!m || !gtavi_front_natives(m)) {
    return "Not in this build";
  }
  const int s = gtavi_ac_slot(m, actor_id);
  if (s < 0) {
    return "No longer here";
  }
  if (gtavi_ac_played(m, (uint32_t)s)) {
    return "You are playing as them";
  }
  return m->front_req ? "Setting a seat choice" : 0;
}

int gtavi_actor_front_set(void* user, uint32_t actor_id, int on) {
  gtavi_worker_mem* m = (gtavi_worker_mem*)user;
  if (!m || m->release_all || gtavi_actor_front_unavailable(m, actor_id)) {
    return 0;
  }
  m->front_req_actor = actor_id;
  m->front_req = on ? 1 : 2;
  return 1;
}

int32_t gtavi_actor_front(void* user, uint32_t actor_id) {
  const gtavi_worker_mem* m = (const gtavi_worker_mem*)user;
  const int s = m ? gtavi_ac_slot(m, actor_id) : -1;
  return s < 0 || m->actors[s].front_on == GTAVI_FRONT_UNCONFIRMED
             ? -1
             : (int32_t)m->actors[s].front_on;
}

void gtavi_actor_front_op(void* user, uint32_t actor_id, gtavi_op_state* out) {
  const gtavi_worker_mem* m = (const gtavi_worker_mem*)user;
  gtavi_op_clear(out);
  if (!m) {
    return;
  }
  if (m->front_req && m->front_req_actor == actor_id) {
    out->status = GTAVI_STATUS_PENDING;
    out->text = "Setting";
    return;
  }
  if (m->front_result_actor != actor_id || !gtavi_recent(m, m->front_tick)) {
    return;
  }
  static const gtavi_people_result k[] = {
      {GTAVI_FRONT_R_APPLIED, GTAVI_STATUS_DONE,
       "Set; they take the front seat when they get in with you, if it is free"},
      {GTAVI_FRONT_R_NOT_TAKEN, GTAVI_STATUS_FAILED, "The game did not take it"},
      {GTAVI_FRONT_R_UNCONFIRMED, GTAVI_STATUS_PARTIAL, "Not confirmed"},
      {GTAVI_FRONT_R_RESTORED, GTAVI_STATUS_DONE, "Back to their own seat choice"},
      {GTAVI_FRONT_R_RESTORE_MISS, GTAVI_STATUS_FAILED,
       "Could not confirm their own seat choice came back"},
      {GTAVI_FRONT_R_SUPERSEDED, GTAVI_STATUS_CANCELLED, "The game changed their seat choice"},
      {GTAVI_FRONT_R_UNAVAILABLE, GTAVI_STATUS_FAILED, "Not available for this person"},
      {GTAVI_FRONT_R_REFUSED, GTAVI_STATUS_FAILED, "Not available"},
      {GTAVI_FRONT_R_ALREADY_OFF, GTAVI_STATUS_DONE, "Already their own seat choice"},
      {GTAVI_FRONT_R_UNRESOLVED, GTAVI_STATUS_FAILED,
       "Could not read their seat choice; left as it is"},
  };
  for (uint32_t i = 0; i < sizeof(k) / sizeof(k[0]); ++i) {
    if (k[i].r == m->front_result) {
      out->status = k[i].status;
      out->text = k[i].text;
      return;
    }
  }
}

// --- People > [actor] > Fighting Style (people.h GTAVI_FIGHT_*)
// The stock keys, named from their setters: no authored display names exist for them, so the labels
// say where they come from.
static const struct {
  const char* name;
  uint32_t key;
} gtavi_fight_table[GTAVI_FIGHT_STYLES] = {
    {"Their Own", 0u},
    {"Melee Expert", 0x6c384cfcu},  // three emergentmeleeexpert setters; one authored context row
    {"Alley Ambush", 0x875d9ee6u},  // the Alley Ambush encounter's style (raw-style grapple rule)
    {"Sparring A", 0x404a5282u},    // emergentmeleeexpertsparring, first of the pair
    {"Sparring B", 0xfd05ca82u},    // emergentmeleeexpertsparring, second of the pair
};

const char* gtavi_fight_name(int32_t style) {
  return style >= 0 && style < GTAVI_FIGHT_STYLES ? gtavi_fight_table[style].name : 0;
}

static int gtavi_fight_natives(const gtavi_worker_mem* m) {
  return GTAVI_NAT(m, PED_BRAWL_SET) && GTAVI_NAT(m, PED_BRAWL_RESET) && m->ped_brawl_comp_fn &&
         m->entity_resolver;
}

// Slot s's ped: 0 = unavailable (no identity / not a ped); 1 = read, with *have_comp 0 when it has
// no style component yet (the select creates one: the context, bit clear).
static int gtavi_fight_read(gtavi_worker_mem* m, uint32_t s, int* have_comp, uint32_t* raw,
                            uint32_t* bit) {
  const uint8_t* ent = gtavi_entity_ptr(m, m->actors[s].h);
  if (!ent || (uint64_t)(uintptr_t)ent != m->actors[s].ptr ||
      ent[GTAVI_ENTITY_TYPE_OFFSET] != GTAVI_ENTITY_TYPE_PED) {
    return 0;
  }
  const uint8_t* comp =
      gtavi_game_lookup_ptr(m->ped_brawl_comp_fn, *(const uint32_t*)(ent + GTAVI_ENTITY_ID_OFFSET));
  *have_comp = comp != 0;
  *raw = comp ? *(const volatile uint32_t*)(comp + GTAVI_PED_BRAWL_KEY_OFFSET) : 0;
  const uint8_t flags = comp ? *(const volatile uint8_t*)(comp + GTAVI_PED_BRAWL_FLAGS_OFFSET) : 0;
  *bit = (flags & GTAVI_PED_BRAWL_OVERRIDE_BIT) != 0;
  m->fight_last_raw = *raw;
  m->fight_last_flags = flags;
  return 1;
}

static void gtavi_fight_report(gtavi_worker_mem* m, uint32_t id, int32_t r) {
  m->fight_result = r;
  m->fight_result_actor = id;
  m->fight_tick = m->tick_count;
}

static void gtavi_fight_drop(gtavi_worker_mem* m, uint32_t s, int32_t why) {
  m->actors[s].fight_style = 0;
  m->actors[s].fight_previous = 0;
  m->actors[s].fight_key = 0;
  if (why == GTAVI_FIGHT_R_SUPERSEDED) {
    m->fight_superseded++;
  }
  gtavi_fight_report(m, m->actors[s].id, why);
}

// A refused replacement can leave the last verified selection in place. Only a complete read
// resolves which selection, if either, we can reset.
static int gtavi_fight_observe(gtavi_worker_mem* m, uint32_t s, uint32_t raw, uint32_t bit) {
  if (m->actors[s].fight_key) {
    if (bit && raw == m->actors[s].fight_key) {
      return 1;
    }
    gtavi_fight_drop(m, s, GTAVI_FIGHT_R_SUPERSEDED);
    return 0;
  }
  const uint16_t previous = m->actors[s].fight_previous;
  m->actors[s].fight_previous = 0;
  if (bit && raw == gtavi_fight_table[m->actors[s].fight_style].key) {
    m->actors[s].fight_key = raw;
    gtavi_fight_report(m, m->actors[s].id, GTAVI_FIGHT_R_APPLIED);
    return 1;
  }
  if (bit && previous && raw == gtavi_fight_table[previous].key) {
    m->actors[s].fight_style = previous;
    m->actors[s].fight_key = raw;
    gtavi_fight_report(m, m->actors[s].id, GTAVI_FIGHT_R_NOT_TAKEN);
    return 1;
  }
  gtavi_fight_drop(m, s, bit ? GTAVI_FIGHT_R_SUPERSEDED : GTAVI_FIGHT_R_NOT_TAKEN);
  return 0;
}

// A missing component is not proof that the game changed the style.
static int gtavi_fight_still_ours(gtavi_worker_mem* m, uint32_t s) {
  int comp = 0;
  uint32_t raw = 0, bit = 0;
  if (!gtavi_fight_read(m, s, &comp, &raw, &bit) || !comp) {
    gtavi_fight_report(m, m->actors[s].id, GTAVI_FIGHT_R_UNRESOLVED);
    return 0;
  }
  return gtavi_fight_observe(m, s, raw, bit);
}

// Ours goes back to the context: read first; the reset; the bit reads clear.
GTAVI_SHARED void gtavi_fight_restore(gtavi_worker_mem* m, uint32_t s) {
  const int stopping = m->release_all || gtavi_all_off_selects(m, GTAVI_RELEASE_STOP);
  if (stopping && (m->release_fight_missed & (1u << s))) {
    return;
  }
  if (!gtavi_fight_natives(m) || !gtavi_ac_continuing(m, s)) {
    if (stopping && m->actors[s].claim_ended) {  // a script has them: no later try can be ours
      m->release_fight_missed |= 1u << s;
    }
    gtavi_fight_report(m, m->actors[s].id, GTAVI_FIGHT_R_UNRESOLVED);
    return;
  }
  if (!gtavi_fight_still_ours(m, s)) {
    return;
  }
  const int scope = gtavi_guard_open(m, (int)s);
  GTAVI_ECALL0(m, PED_BRAWL_RESET, m->actors[s].h, GTAVI_PLAIN);
  int comp = 0;
  uint32_t raw = 0, bit = 1;
  if (gtavi_fight_read(m, s, &comp, &raw, &bit) && comp && !bit) {
    m->actors[s].fight_style = 0;
    m->actors[s].fight_key = 0;
    m->fight_restores++;
    gtavi_fight_report(m, m->actors[s].id, GTAVI_FIGHT_R_RESTORED);
  } else {
    m->fight_restore_misses++;
    if (stopping) {
      m->release_fight_missed |= 1u << s;
    }
    gtavi_fight_report(m, m->actors[s].id, GTAVI_FIGHT_R_RESTORE_MISS);
  }
  if (gtavi_guard_close(m, scope)) {
    gtavi_fight_report(m, m->actors[s].id, GTAVI_FIGHT_R_UNRESOLVED);
  }
}

static void gtavi_fight_service(gtavi_worker_mem* m) {
  const uint32_t id = m->fight_req_actor;
  const int32_t style = m->fight_req_style;
  m->fight_req = 0;
  const int s = gtavi_ac_slot(m, id);
  if (s < 0 || !gtavi_fight_natives(m) || !gtavi_ac_continuing(m, (uint32_t)s) || style < 0 ||
      style >= GTAVI_FIGHT_STYLES) {
    gtavi_fight_report(m, id, GTAVI_FIGHT_R_REFUSED);
    return;
  }
  int comp = 0;
  uint32_t raw = 0, bit = 0;
  if (!gtavi_fight_read(m, (uint32_t)s, &comp, &raw, &bit)) {
    gtavi_fight_report(m, id, GTAVI_FIGHT_R_UNAVAILABLE);
    return;
  }
  if (style == 0) {
    if (m->actors[s].fight_style) {
      gtavi_fight_restore(m, (uint32_t)s);
    } else {
      gtavi_fight_report(m, id, GTAVI_FIGHT_R_OWN);
    }
    return;
  }
  if (m->actors[s].fight_style) {
    if (!comp) {
      gtavi_fight_report(m, id, GTAVI_FIGHT_R_UNRESOLVED);
      return;
    }
    if (gtavi_fight_observe(m, (uint32_t)s, raw, bit) && m->actors[s].fight_style == style) {
      gtavi_fight_report(m, id, GTAVI_FIGHT_R_APPLIED);
      return;
    }
  }
  // An explicit style that is not ours (a scenario's, say) is left alone.
  if (!m->actors[s].fight_style && bit) {
    m->fight_game_owned++;
    gtavi_fight_report(m, id, GTAVI_FIGHT_R_GAME_OWNED);
    return;
  }
  if (!GTAVI_SEND1(m, s, PED_BRAWL_SET, GTAVI_PLAIN, gtavi_fight_table[style].key)) {
    gtavi_fight_report(m, id, GTAVI_FIGHT_R_REFUSED);
    return;
  }
  m->actors[s].fight_previous = m->actors[s].fight_style;
  m->actors[s].fight_style = (uint16_t)style;
  m->actors[s].fight_key = 0;
  m->fight_sets++;
  if (gtavi_ac_continuing(m, (uint32_t)s) &&
      gtavi_fight_read(m, (uint32_t)s, &comp, &raw, &bit) && comp) {
    gtavi_fight_observe(m, (uint32_t)s, raw, bit);
  } else {
    gtavi_fight_report(m, id, GTAVI_FIGHT_R_UNCONFIRMED);
  }
}

GTAVI_SHARED void gtavi_worker_fight(gtavi_worker_mem* m) {
  const int all_off = m->release_all || gtavi_all_off_selects(m, GTAVI_RELEASE_STOP);
  if (all_off) {
    m->fight_req = 0;
  } else if (m->fight_req) {
    gtavi_fight_service(m);
  }
  if (!all_off && m->tick_count % GTAVI_GAIT_CHECK_TICKS != 0) {
    return;
  }
  for (uint32_t i = 0; i < GTAVI_ACTORS_MAX; ++i) {
    if (!m->actors[i].fight_style || m->actors[i].state == GTAVI_ACTOR_FREE) {
      continue;
    }
    if (all_off || gtavi_ac_played(m, i)) {
      gtavi_fight_restore(m, i);
      continue;
    }
    int comp = 0;
    uint32_t raw = 0, bit = 0;
    if (gtavi_fight_natives(m) && (m->actors[i].fight_key || gtavi_ac_continuing(m, i)) &&
        gtavi_fight_read(m, i, &comp, &raw, &bit) && comp) {
      gtavi_fight_observe(m, i, raw, bit);
    }
  }
}

const char* gtavi_actor_fight_unavailable(void* user, uint32_t actor_id) {
  gtavi_worker_mem* m = (gtavi_worker_mem*)user;
  if (!m || !gtavi_fight_natives(m)) {
    return "Not in this build";
  }
  const int s = gtavi_ac_slot(m, actor_id);
  if (s < 0) {
    return "No longer here";
  }
  if (gtavi_ac_played(m, (uint32_t)s)) {
    return "You are playing as them";
  }
  return m->fight_req ? "Setting a fighting style" : 0;
}

int gtavi_actor_fight_set(void* user, uint32_t actor_id, int32_t style) {
  gtavi_worker_mem* m = (gtavi_worker_mem*)user;
  if (!m || m->release_all || style < 0 || style >= GTAVI_FIGHT_STYLES ||
      gtavi_actor_fight_unavailable(m, actor_id)) {
    return 0;
  }
  m->fight_req_actor = actor_id;
  m->fight_req_style = style;
  m->fight_req = 1;
  return 1;
}

int32_t gtavi_actor_fight(void* user, uint32_t actor_id) {
  const gtavi_worker_mem* m = (const gtavi_worker_mem*)user;
  const int s = m ? gtavi_ac_slot(m, actor_id) : -1;
  return s < 0 || (m->actors[s].fight_style && !m->actors[s].fight_key)
             ? -1
             : (int32_t)m->actors[s].fight_style;
}

void gtavi_actor_fight_op(void* user, uint32_t actor_id, gtavi_op_state* out) {
  const gtavi_worker_mem* m = (const gtavi_worker_mem*)user;
  gtavi_op_clear(out);
  if (!m) {
    return;
  }
  if (m->fight_req && m->fight_req_actor == actor_id) {
    out->status = GTAVI_STATUS_PENDING;
    out->text = "Setting";
    return;
  }
  if (m->fight_result_actor != actor_id || !gtavi_recent(m, m->fight_tick)) {
    return;
  }
  static const gtavi_people_result k[] = {
      {GTAVI_FIGHT_R_APPLIED, GTAVI_STATUS_DONE, "Set; it shows in a brawl, if at all"},
      {GTAVI_FIGHT_R_NOT_TAKEN, GTAVI_STATUS_FAILED, "The game did not take it"},
      {GTAVI_FIGHT_R_UNCONFIRMED, GTAVI_STATUS_PARTIAL, "Not confirmed"},
      {GTAVI_FIGHT_R_RESTORED, GTAVI_STATUS_DONE, "Back to how they fight here"},
      {GTAVI_FIGHT_R_RESTORE_MISS, GTAVI_STATUS_FAILED,
       "Could not confirm their own style came back"},
      {GTAVI_FIGHT_R_SUPERSEDED, GTAVI_STATUS_CANCELLED, "The game changed how they fight"},
      {GTAVI_FIGHT_R_UNAVAILABLE, GTAVI_STATUS_FAILED, "Not available for this person"},
      {GTAVI_FIGHT_R_REFUSED, GTAVI_STATUS_FAILED, "Not available"},
      {GTAVI_FIGHT_R_OWN, GTAVI_STATUS_DONE, "Already their own style"},
      {GTAVI_FIGHT_R_GAME_OWNED, GTAVI_STATUS_FAILED, "The game set how they fight; left alone"},
      {GTAVI_FIGHT_R_UNRESOLVED, GTAVI_STATUS_FAILED, "Could not read their style; left as it is"},
  };
  for (uint32_t i = 0; i < sizeof(k) / sizeof(k[0]); ++i) {
    if (k[i].r == m->fight_result) {
      out->status = k[i].status;
      out->text = k[i].text;
      return;
    }
  }
}

// --- Drunk (contract in people.h).
static const struct {
  const char* name;
  float strength;
} gtavi_drunk_table[GTAVI_DRUNK_STAGES] = {{"Sober", 0.0f},
                                           {"Tipsy", 0.25f},
                                           {"Slightly Drunk", 0.5f},
                                           {"Drunk", 0.75f},
                                           {"Smashed", 1.0f}};
#define GTAVI_DRUNK_EPS 0.01f

const char* gtavi_drunk_name(int32_t stage) {
  return (stage >= 0 && stage < GTAVI_DRUNK_STAGES) ? gtavi_drunk_table[stage].name : 0;
}

static int gtavi_drunk_natives(const gtavi_worker_mem* m) {
  return GTAVI_NAT(m, SET_PED_DRUNKNESS) && GTAVI_NAT(m, GET_PED_DRUNKNESS) &&
         GTAVI_NAT(m, GET_PED_DRUNK_STAGE) && GTAVI_NAT(m, SET_PED_SOBER) && m->entity_resolver;
}

GTAVI_SHARED int gtavi_drunk_held(const gtavi_worker_mem* m) {
  if (m->drunk_pl_stage) {
    return 1;
  }
  for (uint32_t i = 0; i < GTAVI_ACTORS_MAX; ++i) {
    if (m->actors[i].state != GTAVI_ACTOR_FREE && m->actors[i].drunk_stage) {
      return 1;
    }
  }
  return 0;
}

static float gtavi_drunk_level(gtavi_worker_mem* m, const uint64_t h[2]) {
  const float v = bits_f32((uint32_t)GTAVI_ECALL0(m, GET_PED_DRUNKNESS, h, GTAVI_PLAIN));
  m->drunk_last_level = v;
  return v >= 0.0f && __builtin_isfinite(v) ? v : __builtin_nanf("");
}

static void gtavi_drunk_report(gtavi_worker_mem* m, uint32_t target, int32_t r) {
  m->drunk_result = r;
  m->drunk_result_target = target;
  m->drunk_tick = m->tick_count;
}

// The model of whoever a handle names now, 0 = not read. Asked of the handle itself: the sampled
// m->player_model still names the character left for a moment after a switch.
static uint64_t gtavi_drunk_model(gtavi_worker_mem* m, const uint64_t h[2]) {
  return GTAVI_NAT(m, GET_ENTITY_MODEL) ? GTAVI_ECALL0(m, GET_ENTITY_MODEL, h, GTAVI_PLAIN) : 0;
}

// The target's handle as ours was bound: the player's record (the same handle words, CPed* and
// model as when it was set), or the actor's. 0 when it no longer resolves to that identity. A model
// that could not be read, then or now, proves nothing either way.
static int gtavi_drunk_bound(gtavi_worker_mem* m, uint32_t target, int s, uint64_t h[2]) {
  if (target == GTAVI_DRUNK_PLAYER) {
    h[0] = m->drunk_pl_h[0];
    h[1] = m->drunk_pl_h[1];
    if (!(h[0] || h[1]) || gtavi_entity_addr(m, h) != m->drunk_pl_ptr) {
      return 0;
    }
    const uint64_t model = m->drunk_pl_model ? gtavi_drunk_model(m, h) : 0;
    return !model || model == m->drunk_pl_model;
  }
  h[0] = m->actors[s].h[0];
  h[1] = m->actors[s].h[1];
  return gtavi_ac_continuing(m, (uint32_t)s);
}

static void gtavi_drunk_forget(gtavi_worker_mem* m, uint32_t target, int s) {
  if (target == GTAVI_DRUNK_PLAYER) {
    m->drunk_pl_stage = 0;
    m->drunk_pl_h[0] = m->drunk_pl_h[1] = 0;
    m->drunk_pl_ptr = 0;
    m->drunk_pl_model = 0;
  } else {
    m->actors[s].drunk_stage = 0;
  }
}

// Recheck ownership immediately before Sober too. A drink added since the last
// sample belongs to the game, and an unknown level proves neither ownership nor sobriety.
static void gtavi_drunk_settle(gtavi_worker_mem* m, uint32_t target, int s, int sober) {
  const int releasing = m->release_all || gtavi_all_off_selects(m, GTAVI_RELEASE_REVERT);
  uint64_t h[2];
  if (!gtavi_drunk_bound(m, target, s, h)) {
    if (target == GTAVI_DRUNK_PLAYER) {
      gtavi_drunk_forget(m, target, s);
    } else if (!sober) {
      return;
    }
    m->drunk_dropped++;
    if (releasing) m->drunk_release_issue_tick = m->tick_count;
    gtavi_drunk_report(m, target, GTAVI_DRUNK_R_DROPPED);
    return;
  }
  const uint32_t stage =
      target == GTAVI_DRUNK_PLAYER ? m->drunk_pl_stage : m->actors[s].drunk_stage;
  const float level = gtavi_drunk_level(m, h);
  if (level <= GTAVI_DRUNK_EPS) {
    gtavi_drunk_forget(m, target, s);
    m->drunk_wore_off++;
    gtavi_drunk_report(m, target, GTAVI_DRUNK_R_WORE_OFF);
  } else if (level > gtavi_drunk_table[stage].strength + GTAVI_DRUNK_EPS) {
    gtavi_drunk_forget(m, target, s);
    m->drunk_game_owned++;
    gtavi_drunk_report(m, target, GTAVI_DRUNK_R_GAME_OWNED);
  } else if (sober) {
    if (level > GTAVI_DRUNK_EPS) {
      GTAVI_ECALL0(m, SET_PED_SOBER, h, GTAVI_PLAIN);
      if (gtavi_drunk_level(m, h) <= GTAVI_DRUNK_EPS) {
        gtavi_drunk_forget(m, target, s);
        m->drunk_sobers++;
        gtavi_drunk_report(m, target, GTAVI_DRUNK_R_SOBERED);
        return;
      }
    }
    m->drunk_sober_misses++;
    if (releasing) m->drunk_release_issue_tick = m->tick_count;
    // Retirement has no next press. The release watcher retains the unresolved result.
    if (m->release_all) gtavi_drunk_forget(m, target, s);
    gtavi_drunk_report(m, target, GTAVI_DRUNK_R_SOBER_MISS);
  }
}

static void gtavi_drunk_check(gtavi_worker_mem* m, uint32_t target, int s, int sober) {
  const int scope = gtavi_guard_open(m, sober ? s : -1);
  gtavi_drunk_settle(m, target, s, sober);
  if (gtavi_guard_close(m, scope)) {
    m->ac_sober_owed |= (uint8_t)(1u << s);
    gtavi_drunk_report(m, target, GTAVI_DRUNK_R_REFUSED);
  }
}

GTAVI_SHARED void gtavi_drunk_release_actor(gtavi_worker_mem* m, uint32_t s) {
  // The revert pass already tried before dismissal, unless it was refused.
  if (!gtavi_all_off_selects(m, GTAVI_RELEASE_REVERT) || (m->ac_sober_owed & (1u << s))) {
    gtavi_drunk_check(m, m->actors[s].id, (int)s, 1);
  }
}

static void gtavi_drunk_service(gtavi_worker_mem* m) {
  const uint32_t target = m->drunk_req_target;
  const int32_t stage = m->drunk_req_stage;
  m->drunk_req = 0;
  const int s = target == GTAVI_DRUNK_PLAYER ? -1 : gtavi_ac_slot(m, target);
  uint64_t h[2] = {0, 0};
  const int have = target == GTAVI_DRUNK_PLAYER ? gtavi_player_handle(m, h)
                                                : (s >= 0 && gtavi_ac_continuing(m, (uint32_t)s));
  if (!have || !gtavi_drunk_natives(m) || stage < 0 || stage >= GTAVI_DRUNK_STAGES ||
      (target == GTAVI_DRUNK_PLAYER && !gtavi_player_ped_ptr(m))) {
    gtavi_drunk_report(m, target, GTAVI_DRUNK_R_REFUSED);
    return;
  }
  uint32_t* const ours =
      target == GTAVI_DRUNK_PLAYER ? &m->drunk_pl_stage : &m->actors[s].drunk_stage;
  if (*ours && target == GTAVI_DRUNK_PLAYER &&
      (h[0] != m->drunk_pl_h[0] || h[1] != m->drunk_pl_h[1] ||
       gtavi_player_ped_ptr(m) != m->drunk_pl_ptr)) {
    gtavi_drunk_report(m, target, GTAVI_DRUNK_R_DROPPED);
    return;
  }
  if (stage == 0) {
    if (*ours) {
      gtavi_drunk_check(m, target, s, 1);
    } else {
      gtavi_drunk_report(m, target, GTAVI_DRUNK_R_ALREADY);
    }
    return;
  }
  if (target != GTAVI_DRUNK_PLAYER) {
    h[0] = m->actors[s].h[0];
    h[1] = m->actors[s].h[1];
  } else if (*ours && !gtavi_drunk_bound(m, target, s, h)) {
    gtavi_drunk_forget(m, target, s);  // ours was on another character: not this one's
    m->drunk_dropped++;
    gtavi_player_handle(m, h);
  }
  const float before = gtavi_drunk_level(m, h);
  if (!(before >= 0.0f)) {
    gtavi_drunk_report(m, target, GTAVI_DRUNK_R_REFUSED);
    return;
  }
  if (before > gtavi_drunk_table[*ours].strength + GTAVI_DRUNK_EPS) {
    gtavi_drunk_forget(m, target, s);
    m->drunk_game_owned++;
    gtavi_drunk_report(m, target, GTAVI_DRUNK_R_GAME_OWNED);
    return;
  }
  const float want = gtavi_drunk_table[stage].strength;
  m->world_call.args[0] = h[0];
  m->world_call.args[1] = h[1];
  if (!GTAVI_SEND2(m, target == GTAVI_DRUNK_PLAYER ? GTAVI_SEND_OWN : s, SET_PED_DRUNKNESS,
                   GTAVI_PLAIN, 1, f32_bits(want))) {
    gtavi_drunk_report(m, target, GTAVI_DRUNK_R_REFUSED);
    return;
  }
  m->drunk_sets++;
  const float now = gtavi_drunk_level(m, h);
  if (now >= want - GTAVI_DRUNK_EPS && now <= want + GTAVI_DRUNK_EPS) {
    *ours = (uint32_t)stage;
    if (target == GTAVI_DRUNK_PLAYER) {
      m->drunk_pl_h[0] = h[0];
      m->drunk_pl_h[1] = h[1];
      m->drunk_pl_ptr = gtavi_player_ped_ptr(m);
      m->drunk_pl_model = gtavi_drunk_model(m, h);
    }
    gtavi_drunk_report(m, target, GTAVI_DRUNK_R_APPLIED);
  } else {
    // A missing read after a write cannot rule out a level we still owe a Sober for.
    if (now <= GTAVI_DRUNK_EPS) {
      gtavi_drunk_forget(m, target, s);
    } else if (!*ours) {
      *ours = (uint32_t)stage;
      if (target == GTAVI_DRUNK_PLAYER) {
        m->drunk_pl_h[0] = h[0];
        m->drunk_pl_h[1] = h[1];
        m->drunk_pl_ptr = gtavi_player_ped_ptr(m);
        m->drunk_pl_model = gtavi_drunk_model(m, h);
      }
    }
    gtavi_drunk_report(m, target, GTAVI_DRUNK_R_NOT_TAKEN);
  }
}

GTAVI_SHARED gtavi_job_phase gtavi_drunk_job_state(const gtavi_worker_mem* m) {
  return gtavi_drunk_held(m) ? GTAVI_JOB_RUNNING : m->drunk_req ? GTAVI_JOB_WAITING : GTAVI_JOB_IDLE;
}

GTAVI_SHARED void gtavi_drunk_job_stop(gtavi_worker_mem* m) {
  if (m->drunk_req) {
    m->drunk_req = 0;
    gtavi_drunk_report(m, m->drunk_req_target, GTAVI_DRUNK_R_CANCELLED);
  }
}

GTAVI_SHARED void gtavi_worker_drunk(gtavi_worker_mem* m) {
  if (m->drunk_req) {
    gtavi_drunk_service(m);
  }
  if (!gtavi_drunk_natives(m)) {
    return;
  }
  const int all_off = m->release_all || gtavi_all_off_selects(m, GTAVI_RELEASE_REVERT);
  // The revert pass sobers once, and after that only whoever refused it.
  const uint32_t owed = m->ac_sober_owed;
  const int again = all_off && !m->release_all && !gtavi_release_starting(m, GTAVI_RELEASE_REVERT);
  if (again ? !owed : !all_off && m->tick_count % GTAVI_DRUNK_CHECK_TICKS != 0) {
    return;
  }
  if (m->drunk_pl_stage && !again) {
    gtavi_drunk_check(m, GTAVI_DRUNK_PLAYER, -1, all_off);
  }
  for (uint32_t i = 0; i < GTAVI_ACTORS_MAX; ++i) {
    // A release under way sobers them itself.
    if (m->actors[i].drunk_stage && m->actors[i].state != GTAVI_ACTOR_FREE &&
        !m->actors[i].p_rel_defer && (!again || (owed & (1u << i))) &&
        !(all_off && gtavi_ac_played(m, i))) {
      m->ac_sober_owed &= (uint8_t)~(1u << i);
      gtavi_drunk_check(m, m->actors[i].id, (int)i, all_off);
    }
  }
  // The player's committed stage, while the menu asks (a reading, not a hold).
  uint64_t h[2];
  if (m->drunk_pl_watch && m->tick_count - m->drunk_pl_watch < 4u * GTAVI_DRUNK_CHECK_TICKS &&
      gtavi_player_handle(m, h)) {
    m->drunk_pl_seen = gtavi_ret_i32(GTAVI_ECALL0(m, GET_PED_DRUNK_STAGE, h, GTAVI_PLAIN));
  }
}

const char* gtavi_drunk_unavailable(void* user, uint32_t target) {
  gtavi_worker_mem* m = (gtavi_worker_mem*)user;
  if (!m || !gtavi_drunk_natives(m)) {
    return "Not in this build";
  }
  if (target != GTAVI_DRUNK_PLAYER) {
    const int s = gtavi_ac_slot(m, target);
    if (s < 0) {
      return "No longer here";
    }
    if (gtavi_ac_played(m, (uint32_t)s)) {
      return "You are playing as them";
    }
  }
  if (m->release_all) {
    return "Menu is shutting down";
  }
  return m->drunk_req ? "Setting" : 0;
}

int gtavi_drunk_set(void* user, uint32_t target, int32_t stage) {
  gtavi_worker_mem* m = (gtavi_worker_mem*)user;
  if (!m || stage < 0 || stage >= GTAVI_DRUNK_STAGES || gtavi_drunk_unavailable(m, target)) {
    return 0;
  }
  m->drunk_req_target = target;
  m->drunk_req_stage = stage;
  m->drunk_req = 1;
  return 1;
}

int32_t gtavi_drunk_ours(void* user, uint32_t target) {
  const gtavi_worker_mem* m = (const gtavi_worker_mem*)user;
  if (!m) {
    return -1;
  }
  if (target == GTAVI_DRUNK_PLAYER) {
    return (int32_t)m->drunk_pl_stage;
  }
  const int s = gtavi_ac_slot(m, target);
  return s < 0 ? -1 : (int32_t)m->actors[s].drunk_stage;
}

int32_t gtavi_drunk_stage(void* user, uint32_t target) {
  gtavi_worker_mem* m = (gtavi_worker_mem*)user;
  if (!m || target != GTAVI_DRUNK_PLAYER) {
    return -1;  // actors: only ours is known (gtavi_drunk_ours)
  }
  const int seen = m->drunk_pl_watch != 0;
  m->drunk_pl_watch = m->tick_count ? m->tick_count : 1u;
  return seen ? m->drunk_pl_seen : -1;
}

void gtavi_drunk_op(void* user, uint32_t target, gtavi_op_state* out) {
  const gtavi_worker_mem* m = (const gtavi_worker_mem*)user;
  gtavi_op_clear(out);
  if (!m) {
    return;
  }
  if (m->drunk_req && m->drunk_req_target == target) {
    out->status = GTAVI_STATUS_PENDING;
    out->text = "Setting";
    return;
  }
  if (m->drunk_result_target != target || !gtavi_recent(m, m->drunk_tick)) {
    return;
  }
  static const gtavi_people_result k[] = {
      {GTAVI_DRUNK_R_APPLIED, GTAVI_STATUS_DONE, "Set; it wears off as the game decides"},
      {GTAVI_DRUNK_R_NOT_TAKEN, GTAVI_STATUS_FAILED, "The game did not take it"},
      {GTAVI_DRUNK_R_SOBERED, GTAVI_STATUS_DONE, "Sober again"},
      {GTAVI_DRUNK_R_SOBER_MISS, GTAVI_STATUS_FAILED, "Sober not confirmed. Try Sober again."},
      {GTAVI_DRUNK_R_GAME_OWNED, GTAVI_STATUS_FAILED, "The game's own drinks are on; left alone"},
      {GTAVI_DRUNK_R_ALREADY, GTAVI_STATUS_DONE, "No menu effect to end"},
      {GTAVI_DRUNK_R_WORE_OFF, GTAVI_STATUS_DONE, "It wore off"},
      {GTAVI_DRUNK_R_DROPPED, GTAVI_STATUS_CANCELLED, "That character changed; left as it is"},
      {GTAVI_DRUNK_R_REFUSED, GTAVI_STATUS_FAILED, "Not available"},
      {GTAVI_DRUNK_R_CANCELLED, GTAVI_STATUS_CANCELLED, "Stopped"},
  };
  for (uint32_t i = 0; i < sizeof(k) / sizeof(k[0]); ++i) {
    if (k[i].r == m->drunk_result) {
      out->status = k[i].status;
      out->text = k[i].text;
      return;
    }
  }
}
