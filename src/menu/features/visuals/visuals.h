// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) RaringM
#pragma once

// Visuals page: screen effects, first person, See-Through, frame rate. What the menu rows and the
// worker share.

#include "menu/core/worker_core.h"

#include "menu/core/blob_linkage.h"

#ifdef __cplusplus
extern "C" {
#endif

// ==== visuals_ghost ====

#define GTAVI_GHOST_PLAYER 0   // gtavi_ghost_ctl index: your character
#define GTAVI_GHOST_VEHICLE 1  // the vehicle you are in

// See-Through: steps, alphas and the rows' states.
#define GTAVI_GHOST_STEPS 4          // Off, A Little (191), Half (128), Mostly (64)
#define GTAVI_GHOST_OPAQUE 255       // GET_ENTITY_ALPHA of an entity at its default
#define GTAVI_GHOST_S_OFF 0          // nothing of ours on an entity
#define GTAVI_GHOST_S_ON 1           // ours, read back
#define GTAVI_GHOST_S_WAITING 2      // requested; no player right now (loading)
#define GTAVI_GHOST_S_NO_VEHICLE 3   // requested; not in a vehicle (nothing held)
#define GTAVI_GHOST_S_GAME 4         // the game already has its own alpha there: left alone
#define GTAVI_GHOST_S_UNAVAILABLE 5  // an alpha native is not bound in this build
#define GTAVI_GHOST_S_NOT_TAKEN 6    // sent; the readback did not show our alpha
#define GTAVI_GHOST_S_SUPERSEDED 7   // the game replaced ours: dropped, not fought
#define GTAVI_GHOST_S_RESTORED 8     // ours is gone and 255 read back
#define GTAVI_GHOST_S_UNVERIFIED 9   // a reset did not read back 255 (reported)
#define GTAVI_GHOST_S_GONE 10        // the entity no longer exists: nothing to restore
#define GTAVI_GHOST_S_RESETTING 11   // reset sent, 255 not read back yet: read again each tick
// A read in the tick of RESET_ENTITY_ALPHA still gave our 191 while the default look was already
// showing, so the readback gets a window of later ticks before it is reported unverified.
#define GTAVI_GHOST_RESET_TICKS 30
#define GTAVI_GHOST_RECHECK_TICKS 30u  // while owned, our alpha is read again this often
// Player > See-Through and Vehicle > See-Through (steppers): see gtavi_ghost_ctl above. The reading
// for a row (NULL = nothing to say) and why it is unavailable (NULL = available).
void gtavi_feature_ghost_player(int row, int32_t value, void* user);
void gtavi_feature_ghost_vehicle(int row, int32_t value, void* user);
const char* gtavi_ghost_text(const void* user, int32_t control);
const char* gtavi_ghost_unavailable(void* user, int32_t control);
extern int32_t gtavi_menu_ghost_player;  // the row's value (UI-owned; weak in the worker)
extern int32_t gtavi_menu_ghost_vehicle;
GTAVI_SHARED void gtavi_worker_ghost(gtavi_worker_mem* m);          // both controls, every tick
GTAVI_SHARED uint32_t gtavi_ghost_held(const gtavi_worker_mem* m);  // GTAVI_HELD2_GHOST / _VEH
GTAVI_SHARED int gtavi_ghost_follows(const gtavi_worker_mem* m);    // the vehicle one needs cur_veh

// ==== effects ====

// Screen effects: apply the modifier `hash` (a catalog entry id), clear ours, and the row state.
void gtavi_effect_request(gtavi_worker_mem* m, uint32_t hash);
void gtavi_feature_effect_clear(int row, int32_t value, void* user);
const char* gtavi_need_effect(void* user);  // Clear Effect: "No effect applied"
const char* gtavi_effect_unavailable(const gtavi_worker_mem* m, uint32_t hash);
uint32_t gtavi_effect_active(const gtavi_worker_mem* m);  // the applied hash, 0 = none
int gtavi_status_effect(void* user);
#define GTAVI_FX_CLEAR 0xffffffffu  // fx_request: clear our modifier
#define GTAVI_FX_PERIOD 30u  // frames between ownership checks while applied / samples while open
#define GTAVI_FX_R_NONE 0
#define GTAVI_FX_R_APPLIED 1
#define GTAVI_FX_R_CLEARED 2
#define GTAVI_FX_R_NOT_FOUND 3  // the game has no modifier with that hash (the slot stayed free)
#define GTAVI_FX_R_BUSY 4       // a game effect holds the slot: refused, nothing written
#define GTAVI_FX_R_LOST 5       // a script replaced ours; nothing to clear
#define GTAVI_FX_R_CLEAR_UNCONFIRMED 6
GTAVI_SHARED void gtavi_worker_effects(gtavi_worker_mem* m);

// ==== camera ====

// Camera (Visuals). Callbacks record the request; the worker's camera section applies and releases
// (user = gtavi_worker_mem*).
void gtavi_feature_first_person(int row, int32_t value, void* user);  // toggle
void gtavi_first_person_op(const gtavi_menu_item* it, gtavi_op_state* out,
                           void* user);  // "not in this vehicle", else none
#define GTAVI_FP_PERIOD 15u  // frames between on-foot checks and re-asserts while requested
#define GTAVI_FP_R_NONE 0
#define GTAVI_FP_R_ON 1          // set (on foot, or seated where the build carries it)
#define GTAVI_FP_R_IN_VEHICLE 2  // not on foot: released (or not set) until on foot again
#define GTAVI_FP_R_RELEASED 3    // handed back (off, ped change or release_all)
#define GTAVI_FP_R_ALREADY \
  4                               // already first person before any set of ours: nothing sent, held
                                  // or released (rechecked; claimed only once it reads off)
#define GTAVI_FP_R_VEH_REFUSED 5  // this vehicle did not keep it: released until it changes
#define GTAVI_FP_VEH_OFF_LIMIT 2u  // consecutive seated asserts read off before giving up
#define GTAVI_FP_GET_UNREAD 0      // fp_get_*: no read yet
#define GTAVI_FP_GET_OFF 1         // the getter returned 0
#define GTAVI_FP_GET_ON 2          // the getter returned 1 (override 2, or first person current)
// Frames per second over the last full window of at least one second. 0 when unknown: no clock
// rate, the first window not filled yet, or just after a pause.
uint32_t gtavi_worker_fps(const gtavi_worker_mem* m);
// One FPS step at tick end `tsc` (the tick calls it with perf_prev_tsc; tests drive it directly).
void gtavi_worker_fps_sample(gtavi_worker_mem* m, uint64_t tsc);
GTAVI_SHARED void gtavi_worker_camera(gtavi_worker_mem* m);

#ifdef __cplusplus
}
#endif
