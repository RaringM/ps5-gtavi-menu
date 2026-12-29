// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) RaringM
// Worker unit: World > Objects (PPSA38500 01.002.001). Spawn Object through the creator Task, the
// placed list, Freeze, Move, Rotate, Delete and Delete All, each read back. Contract in spawning.h
// (GTAVI_OBJ_*); the state is in gtavi_worker_mem; the core's helpers are declared in
// worker_internal.h.

#include "menu/core/worker_internal.h"

#include "menu/features/spawning/spawning.h"

// --- World > Objects (contract in spawning.h). ---
// An object is known by the 16-byte result of the Task that created it, never by a search of the
// pool, so another object of the same model can never become "ours". The Task is held by its raw
// address, which does not keep it alive for the game's garbage collector.

// The curated presets. Each full key regenerates from its name with the project's Murmur3 x64.
const uint64_t gtavi_obj_preset_models[GTAVI_OBJ_PRESETS] = {
    0xabbc0cd7075a8806ull,  // prop_am_com_cash_clip_pocket_01a: two stock callers create it with
                            // this creator; key in PS5 data.rpf
    0xcab11d1b3a4d4e2full,  // prop_am_target_comp_06b: stock creates it with this creator
                            // PS5 residency not established
    0x61b308235ca32b37ull,  // prop_am_chair_metal_09a: key in PS5 data.rpf; a map chair stock pins
                            // never created by stock with this creator
    0xefffd54f1d2716a5ull,  // prop_am_com_cash_pile_pocket_01a: key in PS5 data.rpf; stock makes it
                            // a pickup, and one stock script also creates it with this creator
    // Larger props: each key is in PS5 data.rpf and stock references the model, but no stock caller
    // creates it with this creator (the Metal Chair's standing).
    0x776b7556ea60d693ull,  // prop_am_con_crate_02a
    0x3dd76d3c7c458fbcull,  // prop_am_tool_generator_02a
    0xb82f4058e281cd4full,  // prop_am_vending_snacks_01a
};
const char* const gtavi_obj_preset_labels[GTAVI_OBJ_PRESETS] = {
    "Money Clip", "Range Target", "Metal Chair",   "Cash Pile",
    "Crate",      "Generator",          "Snack Kiosk",
};
const uint8_t gtavi_obj_preset_seen[GTAVI_OBJ_PRESETS] = {0, 0, 1, 0, 1, 1, 1};

static const char* const k_obj_why[] = {
    0,
    "Done",
    "Not in this build",
    "Waiting for your character",
    "That object could not be loaded",
    "Object creation is not available here",
    "Checked only: object creation is not confirmed for this build yet",
    "The game refused the object",
    "Check your list. Nothing new was added.",
    "If it appears, the menu can't remove it.",
    "It is no longer there",
    "Sent, but the game did not show the change",
    "Stopped",
    "Delete an object first (8 at most)",
    "If it appears, the menu can't remove it.",
    "Placement unverified. Delete via your list",
    "Different object. The menu won't remove it.",
    "Your character changed: nothing was created",
    "Get out of the vehicle first: nothing was created",
};
_Static_assert(sizeof(k_obj_why) / sizeof(k_obj_why[0]) == GTAVI_OBJ_R_LAST + 1,
               "one reason per GTAVI_OBJ_R_* result");

static int gtavi_obj_natives(const gtavi_worker_mem* m) {
  return GTAVI_NAT(m, CREATE_OBJECT_TASK) && GTAVI_NAT(m, DELETE_OBJECT) &&
         GTAVI_NAT(m, SET_ENTITY_HEADING) && GTAVI_NAT(m, DOES_ENTITY_EXIST) &&
         GTAVI_NAT(m, GET_ENTITY_MODEL) && GTAVI_NAT(m, GET_ENTITY_COORDS) &&
         GTAVI_NAT(m, SET_ENTITY_COORDS) && GTAVI_NAT(m, GET_ENTITY_FORWARD_VECTOR) &&
         GTAVI_NAT(m, GET_ENTITY_HEADING) && GTAVI_NAT(m, FREEZE_ENTITY_POSITION) &&
         GTAVI_NAT(m, IS_ENTITY_FROZEN) && GTAVI_NAT(m, IS_PED_ON_FOOT) &&
         GTAVI_NAT(m, REQUEST_MODEL) && GTAVI_NAT(m, IS_MODEL_LOADED) &&
         GTAVI_NAT(m, RELEASE_MODEL) && GTAVI_NAT(m, IS_MODEL_IN_CDIMAGE);
}

static int gtavi_obj_used(const gtavi_obj_entry* e) {
  return e->handle[0] || e->handle[1];
}

static gtavi_obj_entry* gtavi_obj_by_id(gtavi_worker_mem* m, uint32_t id) {
  for (uint32_t i = 0; id && i < GTAVI_OBJ_MAX; ++i) {
    if (gtavi_obj_used(&m->obj_list[i]) && m->obj_list[i].id == id) {
      return &m->obj_list[i];
    }
  }
  return 0;
}

static void gtavi_obj_drop(gtavi_worker_mem* m, gtavi_obj_entry* e) {
  if (!gtavi_obj_used(e)) {
    return;
  }
  volatile uint8_t* z = (volatile uint8_t*)e;  // no memset call in the freestanding blob
  for (unsigned i = 0; i < sizeof(*e); ++i) {
    z[i] = 0;
  }
  if (m->obj_count) {
    m->obj_count--;
  }
}

// The entry still names an existing object of the model the menu created. Refreshes the readings
// when it does; drops the entry (counted) when it does not: an operation never acts on whatever
// now answers to the handle.
static int gtavi_obj_alive(gtavi_worker_mem* m, gtavi_obj_entry* e) {
  if (!gtavi_entity_exists(m, e->handle) ||
      GTAVI_ECALL0(m, GET_ENTITY_MODEL, e->handle, GTAVI_PLAIN) != e->model) {
    m->obj_vanished++;
    gtavi_obj_drop(m, e);
    return 0;
  }
  float p[3];
  if (gtavi_entity_xyz(m, e->handle, p)) {
    e->pos[0] = p[0];
    e->pos[1] = p[1];
    e->pos[2] = p[2];
    uint64_t player[2];
    float q[3];
    e->distance = -1.0f;
    if (gtavi_player_handle(m, player) && gtavi_entity_xyz(m, player, q)) {
      e->distance = gtavi_dist3(p, q);
    }
  }
  e->heading = bits_f32((uint32_t)GTAVI_ECALL0(m, GET_ENTITY_HEADING, e->handle, GTAVI_PLAIN));
  e->frozen = gtavi_ret_bool(GTAVI_ECALL0(m, IS_ENTITY_FROZEN, e->handle, GTAVI_PLAIN));
  return 1;
}

// Who asked for the deletion: the player (Delete All, Turn Off All), an unload, or Restore All.
enum {
  GTAVI_OBJ_BATCH_DELETE = 1,
  GTAVI_OBJ_BATCH_RETIRE = 2,
  GTAVI_OBJ_BATCH_RESTORE = 3,
};

static void gtavi_obj_result(gtavi_worker_mem* m, int32_t kind, uint32_t id, int32_t result) {
  m->obj_op_result = result;
  m->obj_op_result_kind = kind;
  m->obj_op_result_id = id;
  m->obj_op_tick = m->tick_count;
}

// --- Availability and requests (menu side; the worker serves them on its next step).

const char* gtavi_obj_unavailable(void* user) {
  const gtavi_worker_mem* m = (const gtavi_worker_mem*)user;
  return (!m || !gtavi_arm_has(m, GTAVI_ARM_OBJECTS) || !gtavi_obj_natives(m))
             ? "Not in this build"
             : 0;
}

const char* gtavi_obj_spawn_unavailable(void* user) {
  gtavi_worker_mem* m = (gtavi_worker_mem*)user;
  const char* why = gtavi_obj_unavailable(user);
  if (why) {
    return why;
  }
  if (m->obj_state != GTAVI_OBJ_S_IDLE || m->obj_req_preset) {
    return "Another object is being placed";
  }
  if (m->stream_state != GTAVI_STREAM_IDLE) {
    return "Another spawn is loading a model";
  }
  if (m->obj_count >= GTAVI_OBJ_MAX) {
    return k_obj_why[GTAVI_OBJ_R_FULL];
  }
  uint64_t h[2];
  if (m->release_all) {
    return k_obj_why[GTAVI_OBJ_R_STOPPED];
  }
  if (!gtavi_player_handle(m, h)) {
    return "Waiting for your character";
  }
  if (!gtavi_ped_on_foot(m, h)) {
    return "Get out of the vehicle first";
  }
  return 0;
}

int gtavi_obj_spawn(void* user, int32_t preset) {
  gtavi_worker_mem* m = (gtavi_worker_mem*)user;
  if (!m || preset < 0 || preset >= GTAVI_OBJ_PRESETS || gtavi_obj_spawn_unavailable(m)) {
    return 0;
  }
  m->obj_req_preset = preset + 1;
  (void)gtavi_player_handle(m, m->obj_req_h);  // read by spawn_unavailable just above
  m->obj_req_ptr = gtavi_player_ped_ptr(m);
  return 1;
}

const char* gtavi_obj_op_unavailable(void* user, uint32_t id) {
  gtavi_worker_mem* m = (gtavi_worker_mem*)user;
  const char* why = gtavi_obj_unavailable(user);
  if (why) {
    return why;
  }
  if (!gtavi_obj_by_id(m, id)) {
    return "No longer placed";
  }
  if (m->release_all) {
    return k_obj_why[GTAVI_OBJ_R_STOPPED];
  }
  if (m->obj_op_req || m->obj_op || m->obj_batch) {
    return "Another object change is under way";
  }
  return 0;
}

static int gtavi_obj_post(gtavi_worker_mem* m, int32_t op, uint32_t id, int32_t arg) {
  if (!m || (id && gtavi_obj_op_unavailable(m, id)) ||
      (!id && (gtavi_obj_unavailable(m) || m->obj_op_req || m->obj_op || m->obj_batch ||
               m->release_all))) {
    return 0;
  }
  m->obj_op_req = op;
  m->obj_op_req_id = id;
  m->obj_op_req_arg = arg;
  return 1;
}

int gtavi_obj_freeze(void* user, uint32_t id, int on) {
  return id && gtavi_obj_post((gtavi_worker_mem*)user, GTAVI_OBJ_OP_FREEZE, id, on ? 1 : 0);
}

int gtavi_obj_move(void* user, uint32_t id, int32_t dir) {
  return id && dir >= 0 && dir < GTAVI_OBJ_DIRS &&
         gtavi_obj_post((gtavi_worker_mem*)user, GTAVI_OBJ_OP_MOVE, id, dir);
}

int gtavi_obj_rotate(void* user, uint32_t id, int32_t turn) {
  return id && turn >= 0 && turn < GTAVI_OBJ_TURNS &&
         gtavi_obj_post((gtavi_worker_mem*)user, GTAVI_OBJ_OP_ROTATE, id, turn);
}

int gtavi_obj_delete(void* user, uint32_t id) {
  return id && gtavi_obj_post((gtavi_worker_mem*)user, GTAVI_OBJ_OP_DELETE, id, 0);
}

int gtavi_obj_delete_all(void* user) {
  const gtavi_worker_mem* m = (const gtavi_worker_mem*)user;
  return m && m->obj_count &&
         gtavi_obj_post((gtavi_worker_mem*)user, GTAVI_OBJ_OP_DELETE_ALL, 0, 0);
}

int gtavi_obj_list(const void* user, gtavi_obj_info* out, int max) {
  const gtavi_worker_mem* m = (const gtavi_worker_mem*)user;
  if (!m || !out || !m->obj_enabled) {
    return 0;
  }
  // Oldest first: by id (ids only grow within a process).
  int n = 0;
  uint32_t after = 0;
  while (n < max) {
    const gtavi_obj_entry* best = 0;
    for (uint32_t i = 0; i < GTAVI_OBJ_MAX; ++i) {
      const gtavi_obj_entry* e = &m->obj_list[i];
      if (gtavi_obj_used(e) && e->id > after && (!best || e->id < best->id)) {
        best = e;
      }
    }
    if (!best) {
      break;
    }
    gtavi_obj_info* o = &out[n++];
    o->id = best->id;
    o->preset = best->preset;
    o->frozen = best->frozen;
    o->unconfirmed = best->unconfirmed;
    o->distance = best->distance;
    float deg = best->heading * (180.0f / 3.14159265f);
    while (deg < 0.0f) {
      deg += 360.0f;
    }
    while (deg >= 360.0f) {
      deg -= 360.0f;
    }
    o->heading_deg = deg;
    after = best->id;
  }
  return n;
}

int gtavi_obj_find(const void* user, uint32_t id, gtavi_obj_info* out) {
  gtavi_obj_info a[GTAVI_OBJ_MAX];
  const int n = gtavi_obj_list(user, a, (int)GTAVI_OBJ_MAX);
  for (int i = 0; i < n; ++i) {
    if (a[i].id == id) {
      if (out) {
        *out = a[i];
      }
      return 1;
    }
  }
  return 0;
}

void gtavi_obj_op(void* user, int32_t kind, uint32_t id, gtavi_op_state* out) {
  const gtavi_worker_mem* m = (const gtavi_worker_mem*)user;
  if (!m || !out || !m->obj_enabled) {
    return;
  }
  if (kind == GTAVI_OBJ_OP_SPAWN) {
    if (m->obj_req_preset) {
      out->status = GTAVI_STATUS_PENDING;
    } else if (m->obj_state == GTAVI_OBJ_S_STREAM) {
      out->status = GTAVI_STATUS_LOADING;
      out->text = "Requesting the model";
    } else if (m->obj_state == GTAVI_OBJ_S_TASK) {
      out->status = GTAVI_STATUS_LOADING;
      out->text = "Creating";
    } else if (m->obj_spawn_result != GTAVI_OBJ_R_NONE && gtavi_recent(m, m->obj_spawn_tick)) {
      out->status = m->obj_spawn_result == GTAVI_OBJ_R_DONE        ? GTAVI_STATUS_DONE
                    : m->obj_spawn_result == GTAVI_OBJ_R_STOPPED   ? GTAVI_STATUS_CANCELLED
                    : m->obj_spawn_result == GTAVI_OBJ_R_ELSEWHERE ? GTAVI_STATUS_PARTIAL
                                                                   : GTAVI_STATUS_FAILED;
      out->text =
          m->obj_spawn_result == GTAVI_OBJ_R_DONE ? "Placed" : k_obj_why[m->obj_spawn_result];
    }
    return;
  }
  if (kind == GTAVI_OBJ_OP_DELETE_ALL) {
    if (m->obj_op_req == kind || (m->obj_batch && m->obj_batch != GTAVI_OBJ_BATCH_RETIRE)) {
      out->status = m->obj_batch ? GTAVI_STATUS_LOADING : GTAVI_STATUS_PENDING;
      return;
    }
  } else if (m->obj_op_req == kind && m->obj_op_req_id == id) {
    out->status = GTAVI_STATUS_PENDING;
    return;
  } else if (m->obj_op == kind && m->obj_op_id == id && !m->obj_batch) {
    out->status = GTAVI_STATUS_LOADING;
    out->text = kind == GTAVI_OBJ_OP_DELETE ? "Checking it is gone" : "Reading it back";
    return;
  }
  if (m->obj_op_result_kind != kind || m->obj_op_result_id != id ||
      m->obj_op_result == GTAVI_OBJ_R_NONE || !gtavi_recent(m, m->obj_op_tick)) {
    return;
  }
  const int32_t r = m->obj_op_result;
  if (kind == GTAVI_OBJ_OP_DELETE_ALL) {
    // Counted over the batch only: what was placed since is not part of it.
    out->count = (int32_t)(m->obj_batch_done + m->obj_batch_gone);
    out->total = (int32_t)m->obj_batch_total;
    out->status = r == GTAVI_OBJ_R_DONE ? GTAVI_STATUS_DONE : GTAVI_STATUS_PARTIAL;
    out->text = r == GTAVI_OBJ_R_STOPPED ? "Stopped before it reached the rest"
                : m->obj_batch_failed    ? "Some were still there after the delete"
                                         : "All of them are gone";
    return;
  }
  out->status = r == GTAVI_OBJ_R_DONE ? GTAVI_STATUS_DONE : GTAVI_STATUS_FAILED;
  out->text = r == GTAVI_OBJ_R_DONE
                  ? (kind == GTAVI_OBJ_OP_DELETE ? "Deleted: it no longer exists" : 0)
              : r == GTAVI_OBJ_R_UNCONFIRMED && kind == GTAVI_OBJ_OP_DELETE
                  ? "Delete requested, not confirmed: it is still there"
                  : k_obj_why[r];
}

// --- Spawn: model request, the creator (pinned) and the Task's result.

static void gtavi_obj_spawn_finish(gtavi_worker_mem* m, int32_t result) {
  gtavi_gc_release(m, &m->obj_task_root);
  // Every exit after the request releases the model (pinned, same owner), unless retirement
  // already did (gtavi_worker_release_requests hands back any outstanding request).
  if (m->stream_state != GTAVI_STREAM_IDLE && m->stream_model == m->obj_model) {
    gtavi_stream_release(m);
  }
  m->obj_state = GTAVI_OBJ_S_IDLE;
  m->obj_spawn_result = result;
  m->obj_spawn_tick = m->tick_count;
  if (result == GTAVI_OBJ_R_DONE || result == GTAVI_OBJ_R_MODEL || result == GTAVI_OBJ_R_REFUSED ||
      result == GTAVI_OBJ_R_MISMATCH || result == GTAVI_OBJ_R_UNRESOLVED ||
      result == GTAVI_OBJ_R_ELSEWHERE || result == GTAVI_OBJ_R_QUARANTINED) {
    gtavi_worker_toast(m, result == GTAVI_OBJ_R_DONE ? GTAVI_TOAST_SUCCESS : GTAVI_TOAST_ERROR,
                       result == GTAVI_OBJ_R_DONE ? "Object placed" : k_obj_why[result]);
  }
}

// A refusal before this request streamed anything: another feature's model request is untouched.
static void gtavi_obj_spawn_refuse(gtavi_worker_mem* m, int32_t result) {
  m->obj_state = GTAVI_OBJ_S_IDLE;
  m->obj_spawn_result = result;
  m->obj_spawn_tick = m->tick_count;
}

// The Task's result, checked before the menu owns it. Returns GTAVI_OBJ_R_*.
//
// The entity must exist and be of the model requested; then it is ours, and ours to delete,
// wherever it is. Its place is judged separately: DONE only at the requested point in x, y and z,
// otherwise ELSEWHERE. (The game can put an object far off, 80 m away in one case; if that were not
// owned, nothing would delete it.) An entity of another model is not credible as our object: it is
// recorded for the readout and never moved, frozen or deleted.
static int32_t gtavi_obj_take(gtavi_worker_mem* m, const uint64_t r[2]) {
  if (!gtavi_entity_exists(m, r)) {
    return GTAVI_OBJ_R_MISMATCH;
  }
  const uint64_t model = GTAVI_ECALL0(m, GET_ENTITY_MODEL, r, GTAVI_PLAIN);
  if (model != m->obj_model) {
    m->obj_quarantine[0] = r[0];
    m->obj_quarantine[1] = r[1];
    m->obj_quarantine_model = model;
    m->obj_quarantined++;
    return GTAVI_OBJ_R_QUARANTINED;
  }
  float p[3];
  const int placed = gtavi_entity_xyz(m, r, p) &&
                     gtavi_absf(p[0] - m->obj_target[0]) <= GTAVI_OBJ_MATCH_M &&
                     gtavi_absf(p[1] - m->obj_target[1]) <= GTAVI_OBJ_MATCH_M &&
                     gtavi_absf(p[2] - m->obj_target[2]) <= GTAVI_OBJ_MATCH_Z_M;
  gtavi_obj_entry* free_e = 0;
  for (uint32_t i = 0; i < GTAVI_OBJ_MAX; ++i) {
    gtavi_obj_entry* e = &m->obj_list[i];
    if (gtavi_obj_used(e) && e->handle[0] == r[0] && e->handle[1] == r[1]) {
      return GTAVI_OBJ_R_MISMATCH;  // never two entries for one object
    }
    if (!gtavi_obj_used(e) && !free_e) {
      free_e = e;
    }
  }
  if (!free_e) {
    return GTAVI_OBJ_R_FULL;  // not reachable: the request checked for room
  }
  free_e->handle[0] = r[0];
  free_e->handle[1] = r[1];
  free_e->model = model;  // what it is (GONE if it later becomes something else)
  free_e->id = ++m->obj_next_id;
  free_e->preset = m->obj_preset;
  free_e->frozen = -1;
  free_e->unconfirmed = 0;
  free_e->distance = -1.0f;
  m->obj_count++;
  m->obj_owned_total++;
  (void)gtavi_obj_alive(m, free_e);  // first readings (exists: checked above)
  return placed ? GTAVI_OBJ_R_DONE : GTAVI_OBJ_R_ELSEWHERE;
}

static void gtavi_obj_spawn_step(gtavi_worker_mem* m) {
  uint64_t h[2];
  if (m->obj_task_root && m->obj_state != GTAVI_OBJ_S_TASK) {
    gtavi_gc_release(m, &m->obj_task_root);  // a release deferred to a tick of its domain
  }
  if (m->obj_state == GTAVI_OBJ_S_TASK &&
      gtavi_gc_where(m, m->obj_task_root) == GTAVI_GC_ELSEWHERE) {
    return;  // a tick under another VM domain: the Task is polled in one of its own
  }
  switch (m->obj_state) {
    case GTAVI_OBJ_S_IDLE: {
      const int32_t req = m->obj_req_preset;
      if (!req) {
        return;
      }
      m->obj_req_preset = 0;
      const int32_t preset = req - 1;
      if (m->release_all || gtavi_all_off_selects(m, GTAVI_RELEASE_STOP)) {
        gtavi_obj_spawn_refuse(m, GTAVI_OBJ_R_STOPPED);
        return;
      }
      if (preset < 0 || preset >= GTAVI_OBJ_PRESETS || gtavi_obj_unavailable(m)) {
        gtavi_obj_spawn_refuse(m, GTAVI_OBJ_R_DISABLED);
        return;
      }
      if (m->obj_count >= GTAVI_OBJ_MAX) {
        gtavi_obj_spawn_refuse(m, GTAVI_OBJ_R_FULL);
        return;
      }
      if (!gtavi_player_handle(m, h)) {
        gtavi_obj_spawn_refuse(m, GTAVI_OBJ_R_NOT_READY);
        return;
      }
      if (m->stream_state != GTAVI_STREAM_IDLE ||
          gtavi_stream_begin(m, gtavi_obj_preset_models[preset], GTAVI_STREAM_KIND_ANY) !=
              GTAVI_STREAM_R_NONE) {
        gtavi_obj_spawn_refuse(m, GTAVI_OBJ_R_MODEL);  // another spawn's request stays its own
        return;
      }
      m->obj_preset = preset;
      m->obj_model = gtavi_obj_preset_models[preset];
      m->obj_state = GTAVI_OBJ_S_STREAM;
      m->obj_spawn_result = GTAVI_OBJ_R_NONE;
      return;
    }
    case GTAVI_OBJ_S_STREAM: {
      const int32_t st = m->stream_state;  // polled by gtavi_stream_poll each tick
      if (m->release_all || gtavi_all_off_selects(m, GTAVI_RELEASE_STOP)) {
        gtavi_obj_spawn_finish(m, GTAVI_OBJ_R_STOPPED);  // nothing created yet
        return;
      }
      if (st == GTAVI_STREAM_IDLE || m->stream_model != m->obj_model) {
        // Timed out (the poll released it), and perhaps already reused by another spawn.
        gtavi_obj_spawn_refuse(m, GTAVI_OBJ_R_MODEL);
        gtavi_worker_toast(m, GTAVI_TOAST_ERROR, k_obj_why[GTAVI_OBJ_R_MODEL]);
        return;
      }
      if (st != GTAVI_STREAM_READY || !gtavi_player_handle(m, h)) {
        return;  // loading: wait (the stream keeps the model)
      }
      // The press's player and its eligibility, rechecked at the submit (the
      // player got into a vehicle while the model streamed and the creator still ran).
      if (h[0] != m->obj_req_h[0] || h[1] != m->obj_req_h[1] ||
          gtavi_player_ped_ptr(m) != m->obj_req_ptr) {
        gtavi_obj_spawn_finish(m, GTAVI_OBJ_R_CHANGED);
        return;
      }
      if (!gtavi_ped_on_foot(m, h)) {
        gtavi_obj_spawn_finish(m, GTAVI_OBJ_R_NOT_ON_FOOT);
        return;
      }
      // An explicit point ahead of the player, at about ground height (never stock's hidden staging
      // 10 m below the player).
      float p[3];
      if (!gtavi_entity_xyz(m, h, p)) {
        return;
      }
      float f[3];
      GTAVI_ECALL0(m, GET_ENTITY_FORWARD_VECTOR, h, GTAVI_PLAIN);
      gtavi_ret_vec3(m, f);
      m->obj_target[0] = p[0] + f[0] * GTAVI_OBJ_AHEAD_M;
      m->obj_target[1] = p[1] + f[1] * GTAVI_OBJ_AHEAD_M;
      m->obj_target[2] = p[2] - GTAVI_ROOT_DROP_M;
      m->obj_target[3] = bits_f32((uint32_t)GTAVI_ECALL0(m, GET_ENTITY_HEADING, h, GTAVI_PLAIN));
      // The Task type token, derived like the engine at this frame and refused unless the type's
      // live hash is the pinned one (0 pinned = observe only: nothing is created).
      uint32_t fail = 0;
      m->tex2_type_hash = 0;
      m->obj_type_token = gtavi_vm_type_token(m, GTAVI_OBJ_TASK_TYPE_INDEX, &fail);
      m->obj_type_fail = fail;
      m->obj_type_hash = m->obj_type_token ? m->tex2_type_hash : 0;
      if (!m->obj_type_token) {
        gtavi_obj_spawn_finish(m, GTAVI_OBJ_R_TOKEN);
        return;
      }
      if (!m->obj_type_hash_expect) {
        gtavi_obj_spawn_finish(m, GTAVI_OBJ_R_TOKEN_UNCONFIRMED);
        return;
      }
      if (m->obj_type_hash != m->obj_type_hash_expect) {
        gtavi_obj_spawn_finish(m, GTAVI_OBJ_R_TOKEN);
        return;
      }
      if (!gtavi_gc_room(m)) {
        gtavi_obj_spawn_finish(m, GTAVI_OBJ_R_REFUSED);  // the Task could not be rooted: not called
        return;
      }
      // The stock call shape (0x2BD0687AE7793361.ysc.cs:19327): model, position, 1, 1, 0, 0, 1, 0,
      // no cancellation token, the type token. Pinned: the creator registers with the current
      // script.
      uint64_t* a = m->world_call.args;
      a[0] = m->obj_model;
      a[1] = vec_xy(m->obj_target[0], m->obj_target[1]);
      a[2] = vec_xy(m->obj_target[2], 0.0f);
      a[3] = 1;
      a[4] = 1;
      a[5] = 0;
      a[6] = 0;
      a[7] = 1;
      a[8] = 0;
      a[9] = 0;
      a[10] = m->obj_type_token;
      gtavi_world_call_pinned(m, GTAVI_NAT(m, CREATE_OBJECT_TASK), 11);
      m->obj_creates++;
      m->obj_task = m->world_call.ret[0];
      m->obj_result[0] = 0;
      m->obj_result[1] = 0;
      if (!m->obj_task || (m->obj_task & 7u) ||
          !gtavi_rd_range(m->obj_task + GTAVI_OBJ_TASK_RESULT_OFF, 16) ||
          !gtavi_rd_range(m->obj_task + GTAVI_OBJ_TASK_STATE_OFF, 1)) {
        gtavi_obj_spawn_finish(m, GTAVI_OBJ_R_REFUSED);
        return;
      }
      // Rooted before anything else runs: from here it is read only through the root.
      m->obj_task_root = gtavi_gc_pin(m, m->obj_task);
      if (!m->obj_task_root) {  // created but not rootable: an object may appear, unowned
        m->obj_abandoned++;
        gtavi_obj_spawn_finish(m, GTAVI_OBJ_R_UNRESOLVED);
        return;
      }
      m->obj_wait = 0;
      m->obj_done_wait = 0;
      m->obj_state = GTAVI_OBJ_S_TASK;
      return;
    }
    case GTAVI_OBJ_S_TASK: {
      // Runs on after release_all too (bounded): a late result is still taken, then deleted by the
      // retirement batch, rather than left in the world unowned.
      const uint64_t task = gtavi_gc_get(m, m->obj_task_root);  // where the collector has it now
      if (!task || (task & 7u) || !gtavi_rd_range(task + GTAVI_OBJ_TASK_RESULT_OFF, 16)) {
        m->obj_abandoned++;
        gtavi_obj_spawn_finish(m, GTAVI_OBJ_R_UNRESOLVED);
        return;
      }
      m->obj_task = task;
      const volatile uint64_t* r =
          (const volatile uint64_t*)(uintptr_t)(task + GTAVI_OBJ_TASK_RESULT_OFF);
      const uint64_t id[2] = {r[0], r[1]};
      // The Task writes its state before the result, so an identity counts only once the Task has
      // ended. A Task that ended and is still empty after the grace time returned no identity, yet
      // an object may exist. It then stays unresolved, counted with the abandoned ones, and nothing
      // nearby is taken in its place.
      const int done = *(const volatile uint8_t*)(uintptr_t)(task + GTAVI_OBJ_TASK_STATE_OFF) ==
                       GTAVI_OBJ_TASK_STATE_DONE;
      if (done && !id[0] && !id[1] && ++m->obj_done_wait > GTAVI_OBJ_EMPTY_GRACE) {
        m->obj_empty++;
        m->obj_abandoned++;
        gtavi_obj_spawn_finish(m, GTAVI_OBJ_R_EMPTY);
        return;
      }
      if (done && (id[0] || id[1])) {
        m->obj_result[0] = id[0];
        m->obj_result[1] = id[1];
        gtavi_obj_spawn_finish(m, gtavi_obj_take(m, id));
        return;
      }
      if (++m->obj_wait >= GTAVI_OBJ_TASK_TICKS) {
        m->obj_abandoned++;
        gtavi_obj_spawn_finish(m, GTAVI_OBJ_R_UNRESOLVED);
      }
      return;
    }
    default:
      gtavi_obj_spawn_finish(m, GTAVI_OBJ_R_STOPPED);
      return;
  }
}

// --- Operations: one at a time, each read back over a short window.

static float gtavi_obj_wrap(float a) {
  const float two_pi = 6.28318531f;
  while (a < 0.0f) {
    a += two_pi;
  }
  while (a >= two_pi) {
    a -= two_pi;
  }
  return a;
}

// First DELETE_OBJECT for one entry, as the home script and through a copy of the handle (the
// native clears the words it is given when the owner does not match). Then wait for the saved
// identity to disappear.
static void gtavi_obj_delete_start(gtavi_worker_mem* m, gtavi_obj_entry* e, int32_t kind) {
  m->obj_del_target[0] = e->handle[0];
  m->obj_del_target[1] = e->handle[1];
  m->obj_del_handle[0] = e->handle[0];
  m->obj_del_handle[1] = e->handle[1];
  GTAVI_CALL1(m, DELETE_OBJECT, GTAVI_PINNED, (uint64_t)(uintptr_t)&m->obj_del_handle[0]);
  m->obj_deletes++;
  m->obj_op = kind;
  m->obj_op_id = e->id;
  m->obj_op_wait = GTAVI_OBJ_DELETE_TICKS;
}

static void gtavi_obj_batch_finish(gtavi_worker_mem* m) {
  const int32_t batch = m->obj_batch;
  m->obj_batch = 0;
  m->obj_batch_mask = 0;
  if (batch == GTAVI_OBJ_BATCH_RETIRE) {
    return;  // retirement: counters only
  }
  // A stop (Turn Off All without removal) ends the batch before it reaches every member. Those
  // and the ones it could not confirm are still listed; whether the unreached are there is unread.
  const uint32_t listed = m->obj_batch_total - m->obj_batch_done - m->obj_batch_gone;
  const int stopped = listed > m->obj_batch_failed;
  gtavi_obj_result(m, GTAVI_OBJ_OP_DELETE_ALL, 0,
                   stopped               ? GTAVI_OBJ_R_STOPPED
                   : m->obj_batch_failed ? GTAVI_OBJ_R_UNCONFIRMED
                                         : GTAVI_OBJ_R_DONE);
  char text[GTAVI_TOAST_TEXT];
  gtavi_writer w;
  gtavi_writer_init(&w, text, (int)sizeof(text));
  if (stopped) {
    const gtavi_arg n[] = {GTAVI_ARG_INT((int32_t)(m->obj_batch_total - listed)),
                           GTAVI_ARG_INT((int32_t)listed)};
    gtavi_put_fmt(&w, "Stopped: {0} gone, {1} still listed", n, 2);
    gtavi_worker_toast_formatted(m, GTAVI_TOAST_WARN, text);
    return;
  }
  static const char* const k_obj_templates[] = {
      "Nothing placed was left",
      GTAVI_COUNT_FORMAT("Deleted {0}"),
      GTAVI_COUNT_FORMAT("{0} already gone"),
      GTAVI_COUNT_FORMAT("Deleted {0}, {1} already gone"),
      GTAVI_COUNT_FORMAT("{0} not confirmed"),
      GTAVI_COUNT_FORMAT("Deleted {0}, {1} not confirmed"),
      GTAVI_COUNT_FORMAT("{0} already gone, {1} not confirmed"),
      GTAVI_COUNT_FORMAT("Deleted {0}, {1} already gone, {2} not confirmed"),
  };
  const unsigned done = m->obj_batch_done, gone = m->obj_batch_gone, failed = m->obj_batch_failed;
  gtavi_arg counts[] = {GTAVI_ARG_INT(done), GTAVI_ARG_INT(gone), GTAVI_ARG_INT(failed)};
  int used;
  const unsigned shape = gtavi_pack_delete_counts(counts, 3, &used);
  if (used) {
    gtavi_put_count_fmt(&w, k_obj_templates[shape], (unsigned)counts[0].v, counts, used);
  } else {
    gtavi_put_fmt(&w, k_obj_templates[0], 0, 0);
  }
  if (batch == GTAVI_OBJ_BATCH_DELETE) {
    gtavi_worker_toast_formatted(m, failed ? GTAVI_TOAST_ERROR : GTAVI_TOAST_SUCCESS, text);
  } else if (used > 1 || gone) {
    gtavi_worker_toast_formatted_flags(
        m, failed ? GTAVI_TOAST_ERROR : done ? GTAVI_TOAST_SUCCESS : GTAVI_TOAST_INFO, text,
        GTAVI_TOAST_F_LOG_ONLY);
  }
}

// The readback of the operation in flight (from the tick after it was sent).
static void gtavi_obj_verify(gtavi_worker_mem* m) {
  const int32_t kind = m->obj_op;
  gtavi_obj_entry* e = gtavi_obj_by_id(m, m->obj_op_id);
  if (kind == GTAVI_OBJ_OP_DELETE || kind == GTAVI_OBJ_OP_DELETE_ALL) {
    if (!gtavi_entity_exists(m, m->obj_del_target)) {
      m->obj_delete_confirmed++;
      if (e && e->handle[0] == m->obj_del_target[0] && e->handle[1] == m->obj_del_target[1]) {
        gtavi_obj_drop(m, e);
      }
      m->obj_op = GTAVI_OBJ_OP_NONE;
      if (m->obj_batch) {
        m->obj_batch_done++;
      } else {
        gtavi_obj_result(m, kind, m->obj_op_id, GTAVI_OBJ_R_DONE);
      }
      return;
    }
    if (--m->obj_op_wait) {
      return;
    }
    m->obj_delete_unconfirmed++;
    m->obj_op = GTAVI_OBJ_OP_NONE;
    if (e) {
      if (m->obj_batch == GTAVI_OBJ_BATCH_RETIRE) {
        m->obj_retire_unconfirmed++;  // retirement does not retry: reported, then forgotten
        gtavi_obj_drop(m, e);
      } else {
        e->unconfirmed = 1;  // stays listed: the player can try again
      }
    }
    if (m->obj_batch) {
      m->obj_batch_failed++;
    } else {
      gtavi_obj_result(m, kind, m->obj_op_id, GTAVI_OBJ_R_UNCONFIRMED);
    }
    return;
  }
  if (!e || !gtavi_obj_alive(m, e)) {
    m->obj_op = GTAVI_OBJ_OP_NONE;
    gtavi_obj_result(m, kind, m->obj_op_id, GTAVI_OBJ_R_GONE);
    return;
  }
  int ok = 0;
  if (kind == GTAVI_OBJ_OP_FREEZE) {
    ok = e->frozen == (int32_t)m->obj_op_target[0];
  } else if (kind == GTAVI_OBJ_OP_MOVE) {
    ok = gtavi_absf(e->pos[0] - m->obj_op_target[0]) <= GTAVI_OBJ_POS_TOL_M &&
         gtavi_absf(e->pos[1] - m->obj_op_target[1]) <= GTAVI_OBJ_POS_TOL_M &&
         gtavi_absf(e->pos[2] - m->obj_op_target[2]) <= GTAVI_OBJ_POS_TOL_M;
  } else if (kind == GTAVI_OBJ_OP_ROTATE) {
    float d = gtavi_obj_wrap(e->heading) - m->obj_op_target[3];
    d = d > 3.14159265f ? d - 6.28318531f : d < -3.14159265f ? d + 6.28318531f : d;
    ok = gtavi_absf(d) <= GTAVI_OBJ_TURN_TOL;
  }
  if (ok) {
    m->obj_op = GTAVI_OBJ_OP_NONE;
    gtavi_obj_result(m, kind, m->obj_op_id, GTAVI_OBJ_R_DONE);
  } else if (--m->obj_op_wait == 0) {
    m->obj_op = GTAVI_OBJ_OP_NONE;
    gtavi_obj_result(m, kind, m->obj_op_id, GTAVI_OBJ_R_UNCONFIRMED);
  }
}

// Send one operation on a re-checked entry. Freeze is pinned (FREEZE_ENTITY_POSITION reaches the
// current-script lookup); Move (SET_ENTITY_COORDS, the stock majority flags) and Rotate
// (SET_ENTITY_HEADING, radians) are plain.
static void gtavi_obj_start(gtavi_worker_mem* m, int32_t kind, uint32_t id, int32_t arg) {
  gtavi_obj_entry* e = gtavi_obj_by_id(m, id);
  if (!e || !gtavi_obj_alive(m, e)) {
    gtavi_obj_result(m, kind, id, GTAVI_OBJ_R_GONE);
    return;
  }
  if (kind == GTAVI_OBJ_OP_DELETE) {
    gtavi_obj_delete_start(m, e, kind);
    return;
  }
  if (kind == GTAVI_OBJ_OP_FREEZE) {
    GTAVI_ECALL1(m, FREEZE_ENTITY_POSITION, e->handle, GTAVI_PINNED, (uint64_t)(arg ? 1 : 0));
    m->obj_op_target[0] = arg ? 1.0f : 0.0f;
  } else if (kind == GTAVI_OBJ_OP_MOVE) {
    float f[3];
    GTAVI_ECALL0(m, GET_ENTITY_FORWARD_VECTOR, e->handle, GTAVI_PLAIN);
    gtavi_ret_vec3(m, f);
    const float fx = f[0], fy = f[1];
    // Forward (fx, fy); right is (fy, -fx), left (-fy, fx), from above.
    const float dx = arg == GTAVI_OBJ_DIR_FORWARD ? fx
                     : arg == GTAVI_OBJ_DIR_BACK  ? -fx
                     : arg == GTAVI_OBJ_DIR_LEFT  ? -fy
                     : arg == GTAVI_OBJ_DIR_RIGHT ? fy
                                                  : 0.0f;
    const float dy = arg == GTAVI_OBJ_DIR_FORWARD ? fy
                     : arg == GTAVI_OBJ_DIR_BACK  ? -fy
                     : arg == GTAVI_OBJ_DIR_LEFT  ? fx
                     : arg == GTAVI_OBJ_DIR_RIGHT ? -fx
                                                  : 0.0f;
    const float dz = arg == GTAVI_OBJ_DIR_UP ? 1.0f : arg == GTAVI_OBJ_DIR_DOWN ? -1.0f : 0.0f;
    m->obj_op_target[0] = e->pos[0] + dx * GTAVI_OBJ_STEP_M;
    m->obj_op_target[1] = e->pos[1] + dy * GTAVI_OBJ_STEP_M;
    m->obj_op_target[2] = e->pos[2] + dz * GTAVI_OBJ_STEP_M;
    uint64_t* a = m->world_call.args;
    a[0] = e->handle[0];
    a[1] = e->handle[1];
    a[2] = vec_xy(m->obj_op_target[0], m->obj_op_target[1]);
    a[3] = vec_xy(m->obj_op_target[2], 0.0f);
    a[4] = 0;  // stock majority (..., 0, 1, 1, 0, -1.0f), as Teleport Up and Bring to Me
    a[5] = 1;
    a[6] = 1;
    a[7] = 0;
    a[8] = f32_bits(-1.0f);
    gtavi_world_call(m, GTAVI_NAT(m, SET_ENTITY_COORDS), 9);
  } else {
    // Left turns raise the heading: GET_ENTITY_HEADING is radians with forward (-sin h, cos h).
    const float turn = arg == GTAVI_OBJ_TURN_LEFT_15    ? 0.26179939f
                       : arg == GTAVI_OBJ_TURN_RIGHT_15 ? -0.26179939f
                       : arg == GTAVI_OBJ_TURN_LEFT_90  ? 1.57079633f
                                                        : -1.57079633f;
    m->obj_op_target[3] = gtavi_obj_wrap(e->heading + turn);
    GTAVI_ECALL1(m, SET_ENTITY_HEADING, e->handle, GTAVI_PLAIN,
                 (uint64_t)f32_bits(m->obj_op_target[3]));
  }
  m->obj_op = kind;
  m->obj_op_id = id;
  m->obj_op_wait = GTAVI_OBJ_VERIFY_TICKS;
}

static uint32_t gtavi_obj_used_mask(const gtavi_worker_mem* m) {
  uint32_t mask = 0;
  for (uint32_t i = 0; i < GTAVI_OBJ_MAX; ++i) {
    mask |= gtavi_obj_used(&m->obj_list[i]) ? 1u << i : 0u;
  }
  return mask;
}

// Each batch counts only for itself: a Delete All result already shown is withdrawn before its
// counters start over. Retirement's count is over the entries listed when it took over.
static void gtavi_obj_batch_begin(gtavi_worker_mem* m, int32_t batch) {
  if (m->obj_op_result_kind == GTAVI_OBJ_OP_DELETE_ALL) {
    m->obj_op_result = GTAVI_OBJ_R_NONE;
  }
  m->obj_batch = batch;
  m->obj_batch_mask = gtavi_obj_used_mask(m);
  m->obj_batch_total = m->obj_count;
  m->obj_batch_done = 0;
  m->obj_batch_gone = 0;
  m->obj_batch_failed = 0;
}

static void gtavi_obj_op_step(gtavi_worker_mem* m) {
  if (m->obj_op) {
    gtavi_obj_verify(m);
    return;
  }
  if (m->release_all) {
    m->obj_op_req = GTAVI_OBJ_OP_NONE;  // nothing new after retirement was requested
    if (m->obj_batch != GTAVI_OBJ_BATCH_RETIRE && m->obj_count) {
      // A running Delete All hands over: retirement visits every entry.
      gtavi_obj_batch_begin(m, GTAVI_OBJ_BATCH_RETIRE);
    }
  } else if (gtavi_all_off_selects(m, GTAVI_RELEASE_KIND_PLACED_OBJECTS)) {
    // The Turn Off All that also removes deletes what was placed (the plain one does not), once per
    // press, as Delete All does. An object it cannot confirm stays listed and keeps the held bit,
    // so the row names Objects as still held. A spawn waiting on its Task is taken first, so its
    // object goes with the rest.
    m->obj_op_req = GTAVI_OBJ_OP_NONE;
    if (m->obj_all_off_tick != m->all_off_tick && !m->obj_batch &&
        m->obj_state == GTAVI_OBJ_S_IDLE) {
      m->obj_all_off_tick = m->all_off_tick;
      if (m->obj_count) {
        gtavi_obj_batch_begin(m, m->all_off_classes == GTAVI_RELEASE_REMOVE
                                 ? GTAVI_OBJ_BATCH_RESTORE
                                 : GTAVI_OBJ_BATCH_DELETE);
      }
    }
  } else if (m->obj_op_req && !m->obj_batch) {
    const int32_t kind = m->obj_op_req;
    const uint32_t id = m->obj_op_req_id;
    const int32_t arg = m->obj_op_req_arg;
    m->obj_op_req = GTAVI_OBJ_OP_NONE;
    if (kind != GTAVI_OBJ_OP_DELETE_ALL) {
      gtavi_obj_start(m, kind, id, arg);
      return;
    }
    gtavi_obj_batch_begin(m, GTAVI_OBJ_BATCH_DELETE);
  }
  if (m->obj_batch) {
    // One delete per frame; the readback follows over the next frames.
    while (m->obj_batch_mask) {
      const uint32_t i = (uint32_t)__builtin_ctz(m->obj_batch_mask);
      m->obj_batch_mask &= m->obj_batch_mask - 1u;
      gtavi_obj_entry* e = &m->obj_list[i];
      if (!gtavi_obj_used(e) || !gtavi_obj_alive(m, e)) {
        m->obj_batch_gone++;
        continue;
      }
      gtavi_obj_delete_start(m, e, GTAVI_OBJ_OP_DELETE_ALL);
      return;
    }
    gtavi_obj_batch_finish(m);
    return;
  }
  // Readings: one entry every GTAVI_READINGS_PERIOD ticks, round robin (drops vanished ones).
  if (!m->obj_count || m->tick_count % GTAVI_READINGS_PERIOD != 0) {
    return;
  }
  for (uint32_t n = 0; n < GTAVI_OBJ_MAX; ++n) {
    gtavi_obj_entry* e = &m->obj_list[m->obj_prune_next++ % GTAVI_OBJ_MAX];
    if (gtavi_obj_used(e)) {
      (void)gtavi_obj_alive(m, e);
      return;
    }
  }
}

GTAVI_SHARED gtavi_job_phase gtavi_objects_job_state(const gtavi_worker_mem* m) {
  if (m->obj_state != GTAVI_OBJ_S_IDLE || m->obj_op || m->obj_batch) {
    return GTAVI_JOB_RUNNING;
  }
  return m->obj_req_preset || m->obj_op_req ? GTAVI_JOB_WAITING : GTAVI_JOB_IDLE;
}

GTAVI_SHARED void gtavi_objects_job_stop(gtavi_worker_mem* m) {
  m->obj_op_req = GTAVI_OBJ_OP_NONE;
  if (!m->release_all && !(m->all_off_classes & GTAVI_RELEASE_KIND_PLACED_OBJECTS)) {
    m->obj_batch_mask = 0;  // finish observing the admitted deletion without starting the next one
  }
  // The spawn tick drops a queued or streaming create and drains an admitted one before deletion.
}

GTAVI_SHARED void gtavi_worker_objects(gtavi_worker_mem* m) {
  if (!m->obj_enabled) {
    return;
  }
  gtavi_obj_spawn_step(m);
  gtavi_obj_op_step(m);
}
