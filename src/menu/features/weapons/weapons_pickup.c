// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) RaringM
// World > Weapon Pickup (diagnostic builds): places one of the game's weapon pickups on the ground
// and watches whether the player collects it.

#include "generated/catalog_weapon_pickups.h"
#include "generated/catalog_weapons.h"
#include "menu/core/worker_internal.h"
#include "menu/features/weapons/weapons.h"
#include "menu/ui/menu_catalog.h"

#pragma weak gtavi_weapon_entries
#pragma weak gtavi_weapon_strings

// --- Weapon pickup (DIAGNOSTIC: GTAVI_ARM_DIAG_PICKUP; see weapons.h).

// A kind is a weapon catalog index: the pickup key from the generated table
// (catalog_weapon_pickups.h), the spec its weapon reward awards (the entry id: what HAS is
// asked about) and the entry's fallback label.
_Static_assert(GTAVI_PK_KINDS == GTAVI_WEAPON_COUNT, "a pickup kind is a weapon catalog index");

static uint32_t gtavi_pk_key(int32_t kind) {
  return gtavi_weapon_pickup_keys[kind];
}
static uint32_t gtavi_pk_spec(int32_t kind) {
  return gtavi_weapon_entries[kind].id;
}

// The catalog is weak (host tests that leave it out link): no catalog, no kind.
static int gtavi_pk_kind_ok(int32_t kind) {
  const gtavi_catalog_entry* const e = gtavi_weapon_entries;
  const char* const s = gtavi_weapon_strings;
  return e && s && kind >= 0 && kind < GTAVI_PK_KINDS;
}

const char* gtavi_pickup_name(int32_t kind) {
  return gtavi_pk_kind_ok(kind) ? gtavi_weapon_strings + gtavi_weapon_entries[kind].label : 0;
}

int gtavi_pickup_tested(int32_t kind) {
  return gtavi_pk_kind_ok(kind) && ((gtavi_pk_spec(kind) == GTAVI_PICKUP_AUTORIFLE_CARBINE_SPEC &&
                                     gtavi_pk_key(kind) == GTAVI_PICKUP_AUTORIFLE_CARBINE_KEY) ||
                                    (gtavi_pk_spec(kind) == GTAVI_PICKUP_CARBINE_SPEC &&
                                     gtavi_pk_key(kind) == GTAVI_PICKUP_CARBINE_KEY));
}

static int gtavi_pk_natives(const gtavi_worker_mem* m) {
  return m->pk_enabled && GTAVI_NAT(m, CREATE_PICKUP) && GTAVI_NAT(m, DOES_PICKUP_EXIST) &&
         GTAVI_NAT(m, REMOVE_PICKUP) && GTAVI_NAT(m, HAS_PED_GOT_WEAPON) &&
         GTAVI_NAT(m, GET_ENTITY_COORDS) && GTAVI_NAT(m, GET_ENTITY_HEADING);
}

static void gtavi_pk_report(gtavi_worker_mem* m, int32_t r) {
  m->pk_result = r;
  m->pk_tick = m->tick_count;
}

// The script-holder slot the pinned call writes, or 0 (the create is never sent unpinned).
static uint64_t gtavi_pk_handler_of(uint64_t t) {
  return gtavi_thread_alive(t)
             ? *(const uint64_t*)(uintptr_t)(t + GTAVI_SCRIPT_THREAD_HANDLER_OFFSET)
             : 0;
}

// The script the next pinned call will belong to, if it has a script handler: the home if it is
// still the same live thread, else the live current thread, made the home here so that the pinned
// call cannot choose another one after this check. The home changes only when nothing else depends
// on the old one. 0 = none: send nothing.
static uint64_t gtavi_pk_owner(gtavi_worker_mem* m) {
  uint64_t* const holder = gtavi_script_holder(m);
  if (!holder) {
    return 0;
  }
  const int home_ok = gtavi_thread_alive(m->god_home_thread) &&
                      gtavi_thread_id(m->god_home_thread) == m->god_home_id;
  uint64_t t = m->god_home_thread;
  if (!home_ok) {
    t = holder[1];
    if (!gtavi_pk_handler_of(t) || gtavi_home_in_use(m)) {
      return 0;
    }
    m->god_home_thread = t;
    m->god_home_id = gtavi_thread_id(t);
    m->god_rehomes++;
  }
  return gtavi_pk_handler_of(t) ? t : 0;
}

static int gtavi_pk_owner_same(const gtavi_worker_mem* m) {
  return gtavi_thread_alive(m->pk_owner) && gtavi_thread_id(m->pk_owner) == m->pk_owner_id &&
         m->god_home_thread == m->pk_owner && gtavi_pk_handler_of(m->pk_owner) == m->pk_handler;
}

static int gtavi_pk_exists(gtavi_worker_mem* m) {
  m->world_call.args[0] = m->pk_h[0];
  m->world_call.args[1] = m->pk_h[1];
  m->pk_exists = gtavi_ret_bool(gtavi_invoke(m, GTAVI_N_DOES_PICKUP_EXIST, 2, GTAVI_PINNED));
  return m->pk_exists;
}

// The pickup's object, apart from its placement (the placement survives collection: after an L1
// pick-up it still read present while nothing was on the ground). 1 present, 0 gone, -1 not
// readable in this build. Pinned like the placement reading.
static int gtavi_pk_object(gtavi_worker_mem* m) {
  if (!GTAVI_NAT(m, DOES_PICKUP_OBJECT_EXIST)) {
    return m->pk_obj_exists = -1;
  }
  m->world_call.args[0] = m->pk_h[0];
  m->world_call.args[1] = m->pk_h[1];
  m->pk_obj_exists =
      gtavi_ret_bool(gtavi_invoke(m, GTAVI_N_DOES_PICKUP_OBJECT_EXIST, 2, GTAVI_PINNED));
  if (m->pk_obj_exists == 1) {
    m->pk_obj_seen = 1;
  }
  return m->pk_obj_exists;
}

static int32_t gtavi_pk_has(gtavi_worker_mem* m) {
  return gtavi_has_spec(m, m->pk_player_h, gtavi_pk_spec(m->pk_kind));
}

static void gtavi_pk_forget(gtavi_worker_mem* m) {
  m->pk_state = GTAVI_PK_S_NONE;
  m->pk_h[0] = m->pk_h[1] = 0;
  m->pk_owner = 0;
  m->pk_owner_id = 0;
  m->pk_handler = 0;
  m->pk_wait = 0;
  m->pk_after = 0;
}

static void gtavi_pk_drop(gtavi_worker_mem* m) {
  if (!gtavi_pk_kind_ok(m->pk_req_kind)) {
    gtavi_pk_report(m, GTAVI_PK_R_REFUSED_PLACE);
    return;
  }
  if (m->pk_state != GTAVI_PK_S_NONE) {
    gtavi_pk_report(m, GTAVI_PK_R_ALREADY);
    return;
  }
  uint64_t h[2];
  if (!gtavi_player_handle(m, h) || !gtavi_player_ped_ptr(m) ||
      (GTAVI_NAT(m, IS_PED_IN_ANY_VEHICLE) &&
       gtavi_ret_bool(GTAVI_ECALL3(m, IS_PED_IN_ANY_VEHICLE, h, GTAVI_PLAIN, 0, 0, 1)))) {
    m->pk_refusals++;
    gtavi_pk_report(m, GTAVI_PK_R_REFUSED_PLACE);
    return;
  }
  float p[3];
  const int ok = gtavi_entity_xyz(m, h, p);
  const float x = p[0], y = p[1], z = p[2];
  const float hd = bits_f32((uint32_t)GTAVI_ECALL0(m, GET_ENTITY_HEADING, h, GTAVI_PLAIN));
  if (!ok || !(hd == hd) || x <= -32768.0f || x >= 32768.0f || y <= -32768.0f || y >= 32768.0f ||
      z <= -2700.0f || z >= 2700.0f) {
    m->pk_refusals++;
    gtavi_pk_report(m, GTAVI_PK_R_REFUSED_PLACE);
    return;
  }
  m->pk_player_h[0] = h[0];
  m->pk_player_h[1] = h[1];
  m->pk_player_ptr = gtavi_player_ped_ptr(m);
  m->pk_kind = m->pk_req_kind;
  m->pk_spec = gtavi_pk_spec(m->pk_kind);
  m->pk_has_before = gtavi_pk_has(m);
  if (m->pk_has_before) {
    m->pk_refusals++;
    gtavi_pk_report(m, GTAVI_PK_R_REFUSED_HAVE);
    return;
  }
  const uint64_t owner = gtavi_pk_owner(m);
  if (!owner) {
    m->pk_refusals++;
    gtavi_pk_report(m, GTAVI_PK_R_REFUSED_OWNER);
    return;
  }
  float s = 0.0f, c = 1.0f;
  gtavi_psp_sincos(hd, &s, &c);  // heading in radians; ahead is (-sin, cos)
  m->pk_xyz[0] = x - s * GTAVI_PK_AHEAD;
  m->pk_xyz[1] = y + c * GTAVI_PK_AHEAD;
  m->pk_xyz[2] = z;
  uint64_t* const a = m->world_call.args;
  a[0] = (uint64_t)(int64_t)(int32_t)gtavi_pk_key(m->pk_kind);  // sign-extended, as stock
  a[1] = vec_xy(m->pk_xyz[0], m->pk_xyz[1]);
  a[2] = f32_bits(m->pk_xyz[2]);
  a[3] = GTAVI_PICKUP_CREATE_FLAGS;
  a[4] = 0xffffffffffffffffull;
  a[5] = 1;
  a[6] = a[7] = a[8] = a[9] = a[10] = a[11] = 0;
  gtavi_invoke(m, GTAVI_N_CREATE_PICKUP, 12, GTAVI_PINNED);
  m->pk_creates++;
  gtavi_ret_handle(m, m->pk_h);
  m->pk_owner = owner;
  m->pk_owner_id = gtavi_thread_id(owner);
  m->pk_handler = gtavi_pk_handler_of(owner);
  m->pk_has_now = 0;
  m->pk_has_early = 0;  // per pickup
  m->pk_obj_seen = 0;
  m->pk_obj_exists = -1;
  m->pk_after = 0;
  if ((m->pk_h[0] || m->pk_h[1]) && gtavi_pk_exists(m)) {
    m->pk_state = GTAVI_PK_S_PLACED;
    gtavi_pk_report(m, GTAVI_PK_R_PLACED);
  } else {
    gtavi_pk_forget(m);
    gtavi_pk_report(m, GTAVI_PK_R_NOT_PLACED);
  }
}

// Credit a removal only after observing presence and submitting the remove under the original owner.
static void gtavi_pk_remove_start(gtavi_worker_mem* m, int32_t after) {
  const int owner_same = gtavi_pk_owner_same(m);
  if (!gtavi_pk_exists(m)) {
    gtavi_pk_forget(m);
    gtavi_pk_report(m, after ? after : owner_same ? GTAVI_PK_R_GONE : GTAVI_PK_R_OWNER_GONE);
    return;
  }
  if (owner_same) {
    m->world_call.args[0] = m->pk_h[0];
    m->world_call.args[1] = m->pk_h[1];
    gtavi_invoke(m, GTAVI_N_REMOVE_PICKUP, 2, GTAVI_PINNED);
    m->pk_removes++;
  }
  m->pk_after = after ? after : owner_same ? GTAVI_PK_R_REMOVED : GTAVI_PK_R_OWNER_GONE;
  m->pk_state = GTAVI_PK_S_REMOVING;
  m->pk_wait = GTAVI_PK_REMOVE_TICKS;
}

GTAVI_SHARED gtavi_job_phase gtavi_pickup_job_state(const gtavi_worker_mem* m) {
  if (m->pk_state != GTAVI_PK_S_NONE) {
    return GTAVI_JOB_RUNNING;
  }
  return m->pk_req == GTAVI_PK_REQ_DROP ? GTAVI_JOB_WAITING : GTAVI_JOB_IDLE;
}

GTAVI_SHARED void gtavi_pickup_job_stop(gtavi_worker_mem* m) {
  if (!m->release_all && m->pk_req == GTAVI_PK_REQ_DROP) {
    m->pk_req = GTAVI_PK_REQ_NONE;
    gtavi_pk_report(m, GTAVI_PK_R_STOPPED);
  }
  // On either stop, a placed pickup goes through the owner-checked removal above.
}

GTAVI_SHARED void gtavi_worker_pickup(gtavi_worker_mem* m) {
  const int32_t req = m->pk_req;
  m->pk_req = GTAVI_PK_REQ_NONE;
  if (!gtavi_pk_natives(m)) {
    return;
  }
  if (req == GTAVI_PK_REQ_DROP && !m->release_all) {
    gtavi_pk_drop(m);
    return;
  }
  const int remove = m->release_all || gtavi_all_off_selects(m, GTAVI_RELEASE_KIND_PLACED_PICKUP);
  if (m->pk_state == GTAVI_PK_S_PLACED && (req == GTAVI_PK_REQ_REMOVE || remove)) {
    gtavi_pk_remove_start(m, 0);
    return;
  }
  if (m->pk_state == GTAVI_PK_S_REMOVING) {
    if (!gtavi_pk_exists(m)) {
      const int32_t r = m->pk_after ? m->pk_after : GTAVI_PK_R_REMOVED;
      gtavi_pk_forget(m);
      gtavi_pk_report(m, r);
    } else if (!--m->pk_wait) {
      m->pk_state = GTAVI_PK_S_UNCONFIRMED;
      m->pk_unconfirmed++;
      gtavi_pk_report(m, GTAVI_PK_R_UNCONFIRMED);
    }
    return;
  }
  if (m->pk_state == GTAVI_PK_S_UNCONFIRMED) {
    if (m->tick_count % GTAVI_PK_CHECK_TICKS == 0 && !gtavi_pk_exists(m)) {
      const int32_t r = m->pk_after ? m->pk_after : GTAVI_PK_R_REMOVED;
      gtavi_pk_forget(m);
      gtavi_pk_report(m, r);  // a late disappearance settles it
    }
    return;
  }
  if (m->pk_state != GTAVI_PK_S_PLACED || m->tick_count % GTAVI_PK_CHECK_TICKS != 0) {
    return;
  }
  // Placed: the player's side first (the same player only), then ours.
  const int same_player = gtavi_entity_addr(m, m->pk_player_h) == m->pk_player_ptr &&
                          gtavi_player_ped_ptr(m) == m->pk_player_ptr;
  if (same_player) {
    m->pk_has_now = gtavi_pk_has(m);
  }
  const int owner_same = gtavi_pk_owner_same(m);
  const int exists = gtavi_pk_exists(m);
  // Taken: the placement still reads present but its object, seen since the drop, is gone. Only
  // with the weapon then with you is it judged (an object can also stream out with distance).
  const int taken = exists && gtavi_pk_object(m) == 0 && m->pk_obj_seen;
  if (same_player && m->pk_has_now && exists && !taken) {
    m->pk_has_early++;  // with you while ours is still out: the order is kept for the result
  }
  if (same_player && m->pk_has_now && (!exists || taken)) {
    int32_t r;
    if (owner_same && m->pk_has_early) {
      r = GTAVI_PK_R_GONE_HAD;
    } else if (owner_same) {
      m->pk_collected++;
      r = GTAVI_PK_R_COLLECTED;
    } else {
      m->pk_owner_gone++;  // the owner's teardown could have removed it: reported as read
      r = GTAVI_PK_R_GONE_HAS;
    }
    if (taken && owner_same) {
      // The leftover placement is ours to remove: the result stands once it reads gone, and an
      // unconfirmed removal is reported as such (the pickup stays held).
      gtavi_pk_report(m, r);
      gtavi_pk_remove_start(m, r);
    } else if (taken) {
      m->pk_state = GTAVI_PK_S_UNCONFIRMED;  // not ours to remove under another owner
      m->pk_after = r;
      gtavi_pk_report(m, r);
    } else {
      gtavi_pk_forget(m);
      gtavi_pk_report(m, r);
    }
  } else if (!exists) {
    gtavi_pk_forget(m);
    if (!owner_same) {
      m->pk_owner_gone++;
      gtavi_pk_report(m, GTAVI_PK_R_OWNER_GONE);
    } else {
      m->pk_gone++;
      gtavi_pk_report(m, same_player ? GTAVI_PK_R_GONE : GTAVI_PK_R_PLAYER_CHANGED);
    }
  } else if (!owner_same) {
    // Still present, but its owner script has changed, so the script's end did not take it (yet)
    // and it is not ours to remove. Kept as unconfirmed until it reads gone.
    m->pk_state = GTAVI_PK_S_UNCONFIRMED;
    m->pk_after = GTAVI_PK_R_OWNER_GONE;
    m->pk_owner_gone++;
    gtavi_pk_report(m, GTAVI_PK_R_OWNER_GONE);
  } else if (!same_player && m->pk_result != GTAVI_PK_R_PLAYER_CHANGED) {
    gtavi_pk_report(m, GTAVI_PK_R_PLAYER_CHANGED);
  }
}

const char* gtavi_pickup_unavailable(void* user) {
  gtavi_worker_mem* m = (gtavi_worker_mem*)user;
  if (!m || !gtavi_pk_natives(m)) {
    return "Not in this build";
  }
  if (m->release_all) {
    return "Menu is shutting down";
  }
  return m->pk_req ? "Working" : 0;
}

int gtavi_pickup_drop(void* user, int32_t kind) {
  gtavi_worker_mem* m = (gtavi_worker_mem*)user;
  if (!m || !gtavi_pickup_name(kind) || gtavi_pickup_unavailable(m) ||
      m->pk_state != GTAVI_PK_S_NONE) {
    return 0;
  }
  m->pk_req_kind = kind;
  m->pk_req = GTAVI_PK_REQ_DROP;
  return 1;
}

int gtavi_pickup_remove(void* user) {
  gtavi_worker_mem* m = (gtavi_worker_mem*)user;
  if (!m || gtavi_pickup_unavailable(m) || m->pk_state != GTAVI_PK_S_PLACED) {
    return 0;
  }
  m->pk_req = GTAVI_PK_REQ_REMOVE;
  return 1;
}

int32_t gtavi_pickup_state(void* user) {
  const gtavi_worker_mem* m = (const gtavi_worker_mem*)user;
  return m ? m->pk_state : GTAVI_PK_S_NONE;
}

void gtavi_pickup_op(void* user, gtavi_op_state* out) {
  const gtavi_worker_mem* m = (const gtavi_worker_mem*)user;
  gtavi_op_clear(out);
  if (!m) {
    return;
  }
  if (m->pk_req) {
    out->status = GTAVI_STATUS_PENDING;
    out->text = m->pk_req == GTAVI_PK_REQ_DROP ? "Placing" : "Removing";
    return;
  }
  if (m->pk_state == GTAVI_PK_S_REMOVING) {
    out->status = GTAVI_STATUS_PENDING;
    out->text = "Removing";
    return;
  }
  if (!m->pk_result || (m->pk_state == GTAVI_PK_S_NONE && !gtavi_recent(m, m->pk_tick))) {
    return;
  }
  static const struct {
    int32_t r;
    int32_t status;
    const char* text;
  } k[] = {
      {GTAVI_PK_R_PLACED, GTAVI_STATUS_DONE, "Placed ahead of you; walk over it to pick it up"},
      {GTAVI_PK_R_NOT_PLACED, GTAVI_STATUS_FAILED, "The game did not place it"},
      {GTAVI_PK_R_COLLECTED, GTAVI_STATUS_DONE,
       "Pickup gone; the weapon now reads in your inventory"},
      {GTAVI_PK_R_GONE, GTAVI_STATUS_FAILED, "It is gone, and the weapon is not in your inventory"},
      {GTAVI_PK_R_REMOVED, GTAVI_STATUS_DONE, "Removed"},
      {GTAVI_PK_R_STOPPED, GTAVI_STATUS_CANCELLED, "Stopped"},
      {GTAVI_PK_R_UNCONFIRMED, GTAVI_STATUS_FAILED, "Removal not confirmed: it may still be there"},
      {GTAVI_PK_R_OWNER_GONE, GTAVI_STATUS_CANCELLED,
       "Its game script ended; check whether it is there"},
      {GTAVI_PK_R_REFUSED_OWNER, GTAVI_STATUS_FAILED, "Not possible right now; nothing placed"},
      {GTAVI_PK_R_REFUSED_HAVE, GTAVI_STATUS_FAILED, "You already carry that weapon; pick another"},
      {GTAVI_PK_R_REFUSED_PLACE, GTAVI_STATUS_FAILED, "Only on foot; nothing placed"},
      {GTAVI_PK_R_ALREADY, GTAVI_STATUS_FAILED, "One is already out"},
      {GTAVI_PK_R_PLAYER_CHANGED, GTAVI_STATUS_CANCELLED, "You are someone else now; not judged"},
      {GTAVI_PK_R_GONE_HAS, GTAVI_STATUS_PARTIAL,
       "Pickup gone with its game script; the weapon now reads in your inventory"},
      {GTAVI_PK_R_GONE_HAD, GTAVI_STATUS_PARTIAL,
       "Pickup gone; the weapon already read with you before it went"},
  };
  for (uint32_t i = 0; i < sizeof(k) / sizeof(k[0]); ++i) {
    if (k[i].r == m->pk_result) {
      out->status = k[i].status;
      out->text = k[i].text;
      return;
    }
  }
}
