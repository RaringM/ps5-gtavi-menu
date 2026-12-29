// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) RaringM
// Game functions the worker calls by address: one type per signature and one caller per type.
// An address is a field of the worker's memory that the loader bound for the exact build. The
// cast of an address to a function stands here and nowhere else in the worker, so a signature is
// stated once; the callers are inlined, so a call costs what the cast cost. Whether the address
// is bound, and what the call means, is the caller's business.
#ifndef GTAVI_GAME_CALLS_H
#define GTAVI_GAME_CALLS_H

#include <stdint.h>

// The game's functions follow the platform's C calling convention.
#define GTAVI_GAME_ABI

// From a handle to its entity. `handle` points at the two cells, which the game may write.
typedef const uint8_t*(GTAVI_GAME_ABI* gtavi_game_resolve_fn)(void* handle);
static inline const uint8_t* gtavi_game_resolve(uint64_t fn, void* handle) {
  return ((gtavi_game_resolve_fn)(uintptr_t)fn)(handle);
}

// A lookup by an entity's id (a component, a table's row) or by another 32-bit key: 0 = none.
typedef uint64_t(GTAVI_GAME_ABI* gtavi_game_lookup_fn)(uint32_t id);
static inline uint64_t gtavi_game_lookup(uint64_t fn, uint32_t id) {
  return ((gtavi_game_lookup_fn)(uintptr_t)fn)(id);
}

static inline const uint8_t* gtavi_game_lookup_ptr(uint64_t fn, uint32_t id) {
  return (const uint8_t*)(uintptr_t)gtavi_game_lookup(fn, id);
}

// One pointer in, nothing out: a native on its call context, a mutex function on its mutex.
typedef void(GTAVI_GAME_ABI* gtavi_game_call_fn)(void* arg);
static inline void gtavi_game_call(uint64_t fn, void* arg) {
  ((gtavi_game_call_fn)(uintptr_t)fn)(arg);
}

// An entity's script handle into `cells` 32-bit cells.
typedef void(GTAVI_GAME_ABI* gtavi_game_guid_fn)(const void* entity, uint32_t* guid, int cells);
static inline void gtavi_game_guid(uint64_t fn, const void* entity, uint32_t* guid, int cells) {
  ((gtavi_game_guid_fn)(uintptr_t)fn)(entity, guid, cells);
}

// A text label's string by hash.
typedef const char*(GTAVI_GAME_ABI* gtavi_game_text_fn)(uint64_t* ctx, uint32_t hash);
static inline const char* gtavi_game_text(uint64_t fn, uint64_t* ctx, uint32_t hash) {
  return ((gtavi_game_text_fn)(uintptr_t)fn)(ctx, hash);
}

// Where the text label of a road number stands, 0 for an unknown one.
typedef const uint32_t*(GTAVI_GAME_ABI* gtavi_game_street_label_fn)(uint32_t road);
static inline uint64_t gtavi_game_street_label(uint64_t fn, uint32_t road) {
  return (uint64_t)(uintptr_t)((gtavi_game_street_label_fn)(uintptr_t)fn)(road);
}

// The script VM's root slots: pin an object (returns a slot, or a negative status), release a slot.
typedef int32_t(GTAVI_GAME_ABI* gtavi_game_gc_pin_fn)(uint64_t object);
static inline int32_t gtavi_game_gc_pin(uint64_t fn, uint64_t object) {
  return ((gtavi_game_gc_pin_fn)(uintptr_t)fn)(object);
}

typedef void(GTAVI_GAME_ABI* gtavi_game_gc_release_fn)(int32_t slot);
static inline void gtavi_game_gc_release(uint64_t fn, int32_t slot) {
  ((gtavi_game_gc_release_fn)(uintptr_t)fn)(slot);
}

// The help text of the HUD object.
typedef void(GTAVI_GAME_ABI* gtavi_game_help_text_fn)(uint64_t hud, const char* text);
static inline void gtavi_game_help_text(uint64_t fn, uint64_t hud, const char* text) {
  ((gtavi_game_help_text_fn)(uintptr_t)fn)(hud, text);
}

// A vehicle's creation from a request and its closures, and a vehicle's deletion.
typedef int32_t(GTAVI_GAME_ABI* gtavi_game_veh_create_fn)(void* request, void* closures,
                                                          int32_t* status);
static inline int32_t gtavi_game_veh_create(uint64_t fn, void* request, void* closures,
                                            int32_t* status) {
  return ((gtavi_game_veh_create_fn)(uintptr_t)fn)(request, closures, status);
}

typedef uint8_t(GTAVI_GAME_ABI* gtavi_game_veh_delete_fn)(void* vehicle);
static inline uint8_t gtavi_game_veh_delete(uint64_t fn, void* vehicle) {
  return ((gtavi_game_veh_delete_fn)(uintptr_t)fn)(vehicle);
}

#endif
