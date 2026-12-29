// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) RaringM
#pragma once

// Spawning: vehicles, people and objects the menu creates, their lists, and Play As. What the rows
// and the worker share.

#include "menu/core/worker_core.h"

#ifdef __cplusplus
extern "C" {
#endif

#define GTAVI_SPAWN_IDLE 0
#define GTAVI_SPAWN_STREAM 1  // model streaming (pinned request)
#define GTAVI_SPAWN_CREATE 2  // calling the creator until it accepts
#define GTAVI_SPAWN_FIND 3    // looking for the new vehicle in the pool
#define GTAVI_SPAWN_STOP 4
#define GTAVI_SPAWN_FIND_STOPPED 5  // created before the stop: only found, without its options
#define GTAVI_SPAWN_SEAT 6          // found; waiting for the player to read as its driver
#define GTAVI_SPAWN_R_NONE 0
#define GTAVI_SPAWN_R_DONE 1
#define GTAVI_SPAWN_R_DISABLED 2  // not in this build
#define GTAVI_SPAWN_R_BUSY 3
#define GTAVI_SPAWN_R_NOT_READY 4  // no player / natives
#define GTAVI_SPAWN_R_MODEL 5      // the model did not stream (invalid, timeout)
#define GTAVI_SPAWN_R_POOL 6       // the pool does not look as expected: refused before creating
#define GTAVI_SPAWN_R_REFUSED 7    // the creator refused (status 2/3/4, or 1 past the retry window)
#define GTAVI_SPAWN_R_NOT_FOUND 8  // created, but never found (it may be in the world)
#define GTAVI_SPAWN_R_STOPPED 9    // stopped
#define GTAVI_SPAWN_R_FULL 10      // GTAVI_SPAWN_LIST_MAX tracked vehicles still exist: refused
#define GTAVI_SPAWN_R_OPTIONS_STOPPED 11
#define GTAVI_SPAWN_R_UNSEATED 12
#define GTAVI_SPAWN_R_PASSENGER 13
#define GTAVI_SPAWN_R_DRIVER_UNKNOWN 14

static inline gtavi_job_phase gtavi_spawn_job_state(const gtavi_worker_mem* m) {
  if (m->spawn_state == GTAVI_SPAWN_STOP || m->spawn_state == GTAVI_SPAWN_FIND_STOPPED) {
    return GTAVI_JOB_SETTLING;
  }
  if (m->spawn_state != GTAVI_SPAWN_IDLE) {
    return GTAVI_JOB_RUNNING;
  }
  return (m->spawn_request || m->spawn_paint_wait || m->spawn_untrack_wait) ? GTAVI_JOB_WAITING
                                                                         : GTAVI_JOB_IDLE;
}
GTAVI_SHARED void gtavi_spawn_job_stop(gtavi_worker_mem* m);
// Create a person a few metres ahead. Model 0 takes the model the game last put nearby, else one of
// a short list of nearby people. The request belongs to the character who made it: when somebody
// else plays by the time the creator answers, the person is deleted. GTAVI_PSP_FIND is unused.
enum { GTAVI_PSP_IDLE = 0, GTAVI_PSP_STREAM, GTAVI_PSP_CREATE, GTAVI_PSP_FIND, GTAVI_PSP_TASK, GTAVI_PSP_TASK_STOP };
#define GTAVI_PSP_TASK_TICKS 300u  // how long a spawn waits for the creator (about 10 s)
#define GTAVI_PSP_UNREAD_TICKS 2u  // updates in a row a spawn waits for a reading of who plays
#define GTAVI_ACTOR_SRC_SPAWN 2
#define GTAVI_PSP_AHEAD_M 4.0f
const char* gtavi_actor_spawn_unavailable(void* user);
int gtavi_actor_spawn(void* user, uint64_t model);  // 1 = accepted
// The People rows: 0 for Spawn a Lookalike, else the catalog entry's model.
int gtavi_actor_spawn_entry(void* user, uint64_t model);
void gtavi_actor_spawn_op(void* user, uint64_t model, gtavi_op_state* out);

// From the player's position down to where a vehicle or an object is put. The game keeps a person's
// root 1.0 m above the ground (GroundToRootOffset of both characters in data/pedbounds); we stop
// 0.1 m short of it, so that nothing starts inside the ground.
#define GTAVI_PLAYER_ROOT_M 1.0f
#define GTAVI_ABOVE_GROUND_M 0.1f
#define GTAVI_ROOT_DROP_M (GTAVI_PLAYER_ROOT_M - GTAVI_ABOVE_GROUND_M)

// Create a vehicle by its 64-bit model, `metres` ahead of the player (0 =
// GTAVI_SPAWN_AHEAD_METRES).
void gtavi_spawn_vehicle_at(gtavi_worker_mem* m, uint64_t model, int32_t metres);
// The same for a catalog entry, which gtavi_spawn_op then reports on. 1 when accepted.
int gtavi_spawn_vehicle_entry(gtavi_worker_mem* m, uint64_t model, int32_t metres,
                              uint32_t entry_id);
// The same for an entry nobody can sit in (GTAVI_VEHICLE_F_TOWED: trailers and implements): the
// player is never seated.
int gtavi_spawn_vehicle_entry_unseated(gtavi_worker_mem* m, uint64_t model, int32_t metres,
                                       uint32_t entry_id);
// PARTIAL when the vehicle is there and the player did not read as its driver: Enter Last Spawn
// tries that again.
void gtavi_spawn_op(const gtavi_worker_mem* m, uint32_t entry_id, gtavi_op_state* out);
// Why an entry cannot be spawned now. While a spawn runs, its own entry stays available.
const char* gtavi_spawn_entry_unavailable(const gtavi_worker_mem* m, uint32_t entry_id);
#define GTAVI_DEL_R_NONE 0
#define GTAVI_DEL_R_DONE 1        // at least one deleted, none failed
#define GTAVI_DEL_R_FAILED 2      // at least one still existed after the wait, or was not touched
#define GTAVI_DEL_R_GONE 3        // every tracked vehicle was already gone
#define GTAVI_DEL_R_STOPPED 5     // the remaining vehicles were left in the game
#define GTAVI_DEL_R_IN_VEHICLE 4  // only the one the player is in was left: skipped
#define GTAVI_DEL_VERIFY_FRAMES 30u  // how long each vehicle has to be gone
#define GTAVI_DEL_STAGE_NONE 0
#define GTAVI_DEL_STAGE_STOCK 1  // waiting after the ordinary delete
#define GTAVI_DEL_STAGE_ENGINE 2  // waiting after the engine delete
#define GTAVI_DEL_PATH_NONE 0
#define GTAVI_DEL_PATH_STOCK 1         // claimed as a mission entity, then DELETE_VEHICLE
#define GTAVI_DEL_PATH_ENGINE 2        // only the engine delete: the claim would be refused
#define GTAVI_DEL_PATH_STOCK_ENGINE 3  // the first, then the engine delete
#define GTAVI_DEL_REFUSE_NONE 0
#define GTAVI_DEL_REFUSE_POOL 1     // the pool entry is not the vehicle we made
#define GTAVI_DEL_REFUSE_NO_PATH 2  // neither way is allowed
#define GTAVI_DEL_REFUSE_INSIDE 3   // the player got in before the engine delete
void gtavi_feature_delete_spawned(int row, int32_t value, void* user);
const char* gtavi_need_spawned_vehicle(void* user);  // NULL when there is one to delete now
int gtavi_status_delete_spawned(void* user);
int gtavi_delete_spawned_value(int32_t value, char* buf, int cap, void* user);

// Delete Previous Spawn. A delete that was sent can be checked, not taken back.
enum {
  GTAVI_PREV_NONE,
  GTAVI_PREV_QUEUED,
  GTAVI_PREV_SENT,
  GTAVI_PREV_DRAINING,
  GTAVI_PREV_CANCELLED,
  GTAVI_PREV_DELETED,
  GTAVI_PREV_GONE,
  GTAVI_PREV_FAILED,
  GTAVI_PREV_PARTIAL,
};
int gtavi_spawn_previous_state(const void* user);

#define GTAVI_SPAWN_PAINT_NONE 0
#define GTAVI_SPAWN_PAINT_POSTED 1  // the paint request was made
#define GTAVI_SPAWN_PAINT_EXPIRED 2
#define GTAVI_SPAWN_PAINT_APPLIED 3
#define GTAVI_SPAWN_PAINT_UNCONFIRMED 4
#define GTAVI_SPAWN_PAINT_SKIPPED 5
#define GTAVI_SPAWN_PAINT_LAYER_FAILED 6
#define GTAVI_SPAWN_PAINT_WAITING 7
#define GTAVI_SPAWN_PAINT_WAIT_FRAMES 150u

GTAVI_SHARED int gtavi_spawn_owner(const gtavi_worker_mem* m, uint64_t generation, uint32_t id);
GTAVI_SHARED int gtavi_spawn_option_owner(const gtavi_worker_mem* m);
GTAVI_SHARED const uint8_t* gtavi_spawn_option_entity(gtavi_worker_mem* m, const uint64_t veh[2]);
static inline void gtavi_spawn_untrack_end(gtavi_worker_mem* m, int32_t result) {
  m->spawn_untrack_wait = 0;
  m->spawn_untrack_result = result;
  m->spawn_untrack_tick = m->tick_count;
}
static inline int gtavi_spawn_paint_current(const gtavi_worker_mem* m) {
  return gtavi_spawn_option_owner(m) && m->spawn_colour == m->spawn_paint_index + 1;
}
GTAVI_SHARED void gtavi_spawn_paint_reply(gtavi_worker_mem* m, int32_t result);
// The counts a delete notification names, in the order of its templates.
GTAVI_SHARED unsigned gtavi_pack_delete_counts(gtavi_arg* counts, int slots, int* used);
// A Spawn Option's row is bound to its field (core/worker_access.h); this has the worker store the
// options on the next tick.
#define GTAVI_SPAWN_OPTION .bind_mark = GTAVI_BIND_AT(spawn_prefs_dirty)

extern const gtavi_setting_desc gtavi_spawn_settings[];  // menu_setting.h

// --- World > Objects. A prop is created a few metres ahead of the player. The menu owns only what
// the creator returned, once it exists with the requested model. Every operation checks that
// identity again in the frame it runs and reports what then reads back. Objects stay until deleted;
// Turn Off All and retirement delete them (GTAVI_HELD_OBJECTS until that is verified).
enum {  // spawn states
  GTAVI_OBJ_S_IDLE = 0,
  GTAVI_OBJ_S_STREAM,  // the model loads, by the same request as the vehicle spawner
  GTAVI_OBJ_S_TASK,    // waiting for the creator's answer
};
enum {  // operations (append-only)
  GTAVI_OBJ_OP_NONE = 0,
  GTAVI_OBJ_OP_SPAWN,
  GTAVI_OBJ_OP_FREEZE,  // arg 1 freeze, 0 unfreeze
  GTAVI_OBJ_OP_MOVE,    // arg GTAVI_OBJ_DIR_*
  GTAVI_OBJ_OP_ROTATE,  // arg GTAVI_OBJ_TURN_*
  GTAVI_OBJ_OP_DELETE,
  GTAVI_OBJ_OP_DELETE_ALL,
};
enum {  // Move directions, relative to the object's own facing
  GTAVI_OBJ_DIR_FORWARD = 0,
  GTAVI_OBJ_DIR_BACK,
  GTAVI_OBJ_DIR_LEFT,
  GTAVI_OBJ_DIR_RIGHT,
  GTAVI_OBJ_DIR_UP,
  GTAVI_OBJ_DIR_DOWN,
  GTAVI_OBJ_DIRS,
};
enum {  // Rotate steps
  GTAVI_OBJ_TURN_LEFT_15 = 0,
  GTAVI_OBJ_TURN_RIGHT_15,
  GTAVI_OBJ_TURN_LEFT_90,
  GTAVI_OBJ_TURN_RIGHT_90,
  GTAVI_OBJ_TURNS,
};
enum {  // results (append-only; gtavi_obj_op has a text for each)
  GTAVI_OBJ_R_NONE = 0,
  GTAVI_OBJ_R_DONE,               // spawned and owned / the readback shows the change / deleted
  GTAVI_OBJ_R_DISABLED,           // not in this build
  GTAVI_OBJ_R_NOT_READY,          // no player, or a native unbound
  GTAVI_OBJ_R_MODEL,              // the model did not load
  GTAVI_OBJ_R_TOKEN,              // the type of the creator's task could not be read, or is another
  GTAVI_OBJ_R_TOKEN_UNCONFIRMED,  // the type was read but is not confirmed for this build: nothing
                                  // created
  GTAVI_OBJ_R_REFUSED,            // the creator did not start
  GTAVI_OBJ_R_MISMATCH,           // the creator named nothing that exists
  GTAVI_OBJ_R_UNRESOLVED,         // no answer in time: there may be an object the menu does not own
  GTAVI_OBJ_R_GONE,               // the object no longer exists (or became another model): dropped
  GTAVI_OBJ_R_UNCONFIRMED,        // sent; it did not read back in time
  GTAVI_OBJ_R_STOPPED,            // retirement
  GTAVI_OBJ_R_FULL,               // GTAVI_OBJ_MAX owned
  GTAVI_OBJ_R_EMPTY,      // the creator named nothing: there may be an object the menu does not own
  GTAVI_OBJ_R_ELSEWHERE,  // owned, but away from the point
  GTAVI_OBJ_R_QUARANTINED,  // another model than asked for: recorded, never touched
  GTAVI_OBJ_R_CHANGED,      // another character by the time it was sent: nothing created
  GTAVI_OBJ_R_NOT_ON_FOOT,  // in a vehicle by the time it was sent: nothing created
  GTAVI_OBJ_R_LAST = GTAVI_OBJ_R_NOT_ON_FOOT,
};
#define GTAVI_OBJ_AHEAD_M 3.0f  // placement distance ahead of the player
#define GTAVI_OBJ_MATCH_M 3.0f      // at the point: this close in x and y ...
#define GTAVI_OBJ_MATCH_Z_M 3.0f    // ... and in z
#define GTAVI_OBJ_STEP_M 0.5f      // one Move step
#define GTAVI_OBJ_POS_TOL_M 0.05f  // a Move is done when it reads this close
#define GTAVI_OBJ_TURN_TOL 0.02f   // a Rotate, in radians
#define GTAVI_OBJ_TASK_TICKS 300u  // how long a spawn waits for the creator (about 10 s)
#define GTAVI_OBJ_EMPTY_GRACE 3u   // ticks an ended creator may stay without an answer
#define GTAVI_OBJ_VERIFY_TICKS 15u  // how long Freeze, Move and Rotate have to read back
#define GTAVI_OBJ_DELETE_TICKS 30u  // and a delete
// The props to choose from: model ids and row names, in one order (spawning_objects.c).
#define GTAVI_OBJ_PRESETS 7
extern const uint64_t gtavi_obj_preset_models[GTAVI_OBJ_PRESETS];
extern const char* const gtavi_obj_preset_labels[GTAVI_OBJ_PRESETS];
// 1 = seen placed in the game; the page marks the others untried.
extern const uint8_t gtavi_obj_preset_seen[GTAVI_OBJ_PRESETS];
typedef struct {
  uint32_t id;
  int32_t preset;
  int32_t frozen;       // -1 not read yet
  int32_t unconfirmed;  // a delete was not confirmed
  float distance;       // metres from the player at the last reading (-1 unknown)
  float heading_deg;    // 0..360 at the last reading
} gtavi_obj_info;
int gtavi_obj_list(const void* user, gtavi_obj_info* out, int max);  // owned, oldest first
int gtavi_obj_find(const void* user, uint32_t id, gtavi_obj_info* out);
const char* gtavi_obj_unavailable(void* user);        // the page: NULL when the build has it
const char* gtavi_obj_spawn_unavailable(void* user);  // NULL when a spawn can start
int gtavi_obj_spawn(void* user, int32_t preset);      // 1 = accepted (runs next tick)
// Why object `id` cannot take an operation now, or NULL.
const char* gtavi_obj_op_unavailable(void* user, uint32_t id);
int gtavi_obj_freeze(void* user, uint32_t id, int on);
int gtavi_obj_move(void* user, uint32_t id, int32_t dir);
int gtavi_obj_rotate(void* user, uint32_t id, int32_t turn);
int gtavi_obj_delete(void* user, uint32_t id);
int gtavi_obj_delete_all(void* user);
// How the last operation of `kind` on object `id` (0 for Spawn and Delete All) went.
void gtavi_obj_op(void* user, int32_t kind, uint32_t id, gtavi_op_state* out);
// For the pages: whether this build has the vehicle spawner, how many of GTAVI_SPAWN_LIST_MAX are
// in use, Spawn Inside, and the people creator with the task type it expects (0 = it creates
// nobody).
GTAVI_SHARED int32_t gtavi_spawn_enabled(const void* user);
GTAVI_SHARED uint32_t gtavi_spawn_tracked(const void* user);
GTAVI_SHARED int32_t gtavi_spawn_seat(const void* user);
GTAVI_SHARED uint32_t gtavi_psp_task(const void* user);
GTAVI_SHARED uint64_t gtavi_psp_task_hash_expect(const void* user);
// Retirement drops this unit's pending request.
GTAVI_SHARED void gtavi_spawning_drop(gtavi_worker_mem* m);
GTAVI_SHARED int gtavi_spawn_busy(const gtavi_worker_mem* m);
GTAVI_SHARED void gtavi_worker_spawn_prefs(gtavi_worker_mem* m);
GTAVI_SHARED int gtavi_spawned_used(const gtavi_spawned_veh* e);
GTAVI_SHARED uint8_t* gtavi_spawn_entity(gtavi_worker_mem* m, const gtavi_spawned_veh* e);
GTAVI_SHARED void gtavi_previous_report(const gtavi_worker_mem* m, int state);
GTAVI_SHARED void gtavi_previous_cancel(gtavi_worker_mem* m);
GTAVI_SHARED void gtavi_previous_finish(gtavi_worker_mem* m);
GTAVI_SHARED gtavi_job_phase gtavi_delete_job_state(const gtavi_worker_mem* m);
GTAVI_SHARED void gtavi_delete_job_stop(gtavi_worker_mem* m);
// Inlining this walk makes the enclosing worker tick several KiB larger.
GTAVI_SHARED __attribute__((noinline)) void gtavi_worker_delete_spawned(gtavi_worker_mem* m);
GTAVI_SHARED gtavi_job_phase gtavi_ped_spawn_job_state(const gtavi_worker_mem* m);
GTAVI_SHARED void gtavi_ped_spawn_job_stop(gtavi_worker_mem* m);
GTAVI_SHARED void gtavi_worker_ped_spawn(gtavi_worker_mem* m);
GTAVI_SHARED void gtavi_worker_objects(gtavi_worker_mem* m);
GTAVI_SHARED gtavi_job_phase gtavi_objects_job_state(const gtavi_worker_mem* m);
GTAVI_SHARED void gtavi_objects_job_stop(gtavi_worker_mem* m);
GTAVI_SHARED void gtavi_worker_spawn(gtavi_worker_mem* m);

// The record of a handle. A record is no proof: check the pool entry before using it.
GTAVI_SHARED const gtavi_spawned_veh* gtavi_spawn_record(const gtavi_worker_mem* m,
                                                         const uint64_t h[2]);
// 1 for a handle in the spawn list. This does not check for a reused pool slot.
int gtavi_spawn_is_ours(const gtavi_worker_mem* m, const uint64_t h[2]);
const char* gtavi_spawn_unavailable(const gtavi_worker_mem* m);  // NULL = can spawn now
// Vehicle Weapons refuses a mission entity outside the spawn list while
// the player has a mission inventory. The flag alone also covers ordinary cars the player drove.
GTAVI_SHARED int gtavi_veh_story_owned(gtavi_worker_mem* m, const uint64_t v[2]);
// Spawn This Build's row: "Spawning vehicle", "Reading parts", then the apply's own progress. DONE
// = spawned with every step in place, PARTIAL = spawned, but a step is missing. Returns 1 only
// while the parts summary belongs to this spawn.
int gtavi_build_spawn_op(void* user, gtavi_op_state* out);
// 1 when the last one ended NOT_APPLIED and its car is still there.
int gtavi_build_spawn_unapplied(const gtavi_worker_mem* m);
// Why a spawn ended.
GTAVI_SHARED_DECL const char* const k_spawn_why[GTAVI_SPAWN_R_DRIVER_UNKNOWN + 1];

// --- Play As ---

#define GTAVI_PA_HOME_M 5.0f
enum {
  GTAVI_PA_HOME_NONE = 0,  // not checked
  GTAVI_PA_HOME_NEAR,      // within GTAVI_PA_HOME_M: nothing to do
  GTAVI_PA_HOME_SENT,      // teleported back
  GTAVI_PA_HOME_BUSY,      // another teleport was running
  GTAVI_PA_HOME_UNREAD     // their position could not be read
};

// Play As moves the player into another person T (CHANGE_PLAYER_PED) and back into the original
// character P. Play As a Model creates a separate copy for this and removes it on return.
//
// Take Control: P is recorded (handle, address, model). T is the nearest person Recruit would
// accept, or the one chosen. One transfer is sent, then the player is read for
// GTAVI_PA_VERIFY_FRAMES: POSSESSED only when handle and address are T's. What the native returns
// proves nothing.
//
// Return: one transfer to P, read back the same way. It is refused, and stays offered, when P is
// GONE, REPLACED (the handle names another ped) or UNVERIFIED (it names nothing now); no other
// character is ever chosen instead.
//
// Only the route is stored: P, T, and when the take and the last return were sent. The state
// follows from that and from who plays in this update. An update that cannot read who plays changes
// nothing.
//   SENT  T was asked for and never read. The switch can still come for GTAVI_PA_LATE_TICKS, so
//         even P as the player is not home yet, and no other take is accepted.
//   AWAY  T was the player. It ends when P is again, or when somebody else is and P is shown gone.
//   REST  that time is up and P is the player. P and T stay known for a later switch.
//
// A return is owed in SENT, in AWAY, and in REST while nobody can be read. No take is accepted
// while nobody can be read: it may be T under a new handle, who would then be stored as the way
// home.
//
// T dead or gone, Turn Off All and unloading ask for one return by themselves, sent on the first
// update that reads T. The last two wait GTAVI_ALL_OFF_SETTLE_TICKS for it, then call it
// unconfirmed.
#define GTAVI_PA_VERIFY_FRAMES 60u
// How long a take's switch is still expected. A margin of ours: nothing the game reports says that
// it will not come. No longer than a stop waits, so a stop never ends before the switch could show.
#define GTAVI_PA_LATE_TICKS GTAVI_ALL_OFF_SETTLE_TICKS
// pa_sw_direct: who the player's address named straight after the transfer. It may have been that
// ped before, so a match proves nothing.
#define GTAVI_PA_SW_ARRIVED 1      // the ped the call named
#define GTAVI_PA_SW_UNCHANGED 2    // the player before the call
#define GTAVI_PA_SW_OTHER 3        // neither, or no ped
// The local player's index. A take needs GET_PLAYER_INDEX to read this.
#define GTAVI_PA_PLAYER_INDEX 0
// What a change of player would strand: a changed look, which belongs to one character, and a
// teleport under way. God Mode, Infinite Ammo, Infinite Breath and No Ragdoll move over by
// themselves. People with you stay P's and do not block, except a bodyguard and a spawn under way
// (gtavi_pa_actors_block).
#define GTAVI_PA_BLOCK_MASK (GTAVI_HELD_LOOK | GTAVI_HELD_TELEPORT)
enum { GTAVI_PA_REQ_NONE = 0, GTAVI_PA_REQ_TAKE, GTAVI_PA_REQ_RETURN };
enum { GTAVI_PA_ROUTE_NONE = 0, GTAVI_PA_ROUTE_SENT, GTAVI_PA_ROUTE_AWAY, GTAVI_PA_ROUTE_REST };
// Who the player reads as. P and T need the handle, the address and the one resolving to the other.
// SOMEONE is a third person who resolves (gtavi_pa_reading); anything else is NONE.
enum { GTAVI_PA_READ_NONE = 0, GTAVI_PA_READ_P, GTAVI_PA_READ_T, GTAVI_PA_READ_SOMEONE };
enum {
  GTAVI_PA_S_IDLE = 0,
  GTAVI_PA_S_ENTERING,    // take sent, reading back
  GTAVI_PA_S_POSSESSED,   // the player reads as T
  GTAVI_PA_S_RETURNING,   // return sent, reading back
  GTAVI_PA_S_UNRESOLVED,  // a return is owed and not confirmed
  GTAVI_PA_S_WATCH,       // P plays; the take never showed, and still can
};
enum { GTAVI_PA_CAUSE_MENU = 0, GTAVI_PA_CAUSE_LOST, GTAVI_PA_CAUSE_OFF };
// pa_eq_*_st: NONE before the read, ITEM for a nonzero GUID. Failure and an all-zero GUID are
// both UNREADABLE. Neither proves empty hands, so EMPTY is reserved.
enum { GTAVI_PA_EQ_NONE = 0, GTAVI_PA_EQ_ITEM, GTAVI_PA_EQ_EMPTY, GTAVI_PA_EQ_UNREADABLE };
// pa_eq_cmp: that item before and after.
enum {
  GTAVI_PA_EQ_CMP_NONE = 0,
  GTAVI_PA_EQ_CMP_SAME,
  GTAVI_PA_EQ_CMP_CHANGED,
  GTAVI_PA_EQ_CMP_UNKNOWN
};
#define GTAVI_PA_EQ_SETTLE 30u
// pa_cw_verdict, whether the stick moves T. FOLLOWS requires that only T reads as the player, and
// that T moves more than twice as fast with the stick as with it centred. Do not judge by P's
// movement: during the transfer the game can walk P away and park them at (4000, 4000, 2500).
enum {
  GTAVI_PA_CW_NONE = 0,     // nothing sampled yet
  GTAVI_PA_CW_NO_PAD,       // no stick reading was ever published
  GTAVI_PA_CW_TOO_LITTLE,   // fewer stick ticks than needed: move the stick with the menu closed
  GTAVI_PA_CW_NOT_PLAYER,   // T does not read as a player, or P still does
  GTAVI_PA_CW_ORIGINAL,     // reserved in recorded verdicts
  GTAVI_PA_CW_NO_RESPONSE,  // the stick was held and T hardly moved
  GTAVI_PA_CW_NEED_IDLE,    // T moved with the stick; leave it centred for a moment
  GTAVI_PA_CW_ANYWAY,       // T moves about as much with the stick centred
  GTAVI_PA_CW_FOLLOWS,      // T moves with the stick and not without it
};
#define GTAVI_PA_CW_MIN_TICKS 30u
#define GTAVI_PA_CW_MIN_M 2.0f
#define GTAVI_PA_CW_STEP_MAX_M 5.0f
#define GTAVI_PA_CW_PLAYER_PERIOD 30u  // ticks between the two IS_PED_A_PLAYER reads
#define GTAVI_PA_CW_DEADZONE 24        // stick counts around the centre (0x80) that count as rest
enum {
  GTAVI_PA_R_NONE = 0,
  GTAVI_PA_R_TAKING,         // take sent, reading back
  GTAVI_PA_R_RETURNING,      // return sent, reading back
  GTAVI_PA_R_IN_CONTROL,     // the player reads as T
  GTAVI_PA_R_NOT_SHOWN,      // take: the player never read as T (nothing deleted)
  GTAVI_PA_R_BACK,           // the player reads as P again
  GTAVI_PA_R_UNCONFIRMED,    // return: the player never read as P; take: who plays cannot be read
  GTAVI_PA_R_GONE,           // return refused: P is gone or its model changed (held)
  GTAVI_PA_R_UNEXPECTED,     // the player became someone other than P or T (held)
  GTAVI_PA_R_NO_ONE,         // take: nobody eligible nearby
  GTAVI_PA_R_NOT_ON_FOOT,    // take: you are not on foot
  GTAVI_PA_R_DOWN,           // take: you are dead or dying
  GTAVI_PA_R_BLOCKED,        // something on the character is in the way (pa_block names it)
  GTAVI_PA_R_ACTIVE,         // take: a Play As is active already
  GTAVI_PA_R_NOTHING,        // return: nothing to return from
  GTAVI_PA_R_MISSION,        // take: a story mission is active
  GTAVI_PA_R_UNAVAILABLE,    // not enabled, natives unbound or the player not readable
  GTAVI_PA_R_BACK_CHANGED,   // back in P's handle, but P is dead or wears another model
  GTAVI_PA_R_PERSON_GONE,    // take: the chosen person is gone or no longer the one listed
  GTAVI_PA_R_CREATING,       // Play As a model: the character is being created (then the take)
  GTAVI_PA_R_CREATE_FAILED,  // Play As a model: they did not join in time
  GTAVI_PA_R_STOPPED,        // stopped before it was sent
  GTAVI_PA_R_REPLACED,       // return refused: P's handle names another ped
  GTAVI_PA_R_SWITCHED,       // Play As a model: somebody else played before the take
  GTAVI_PA_R_UNVERIFIED,     // return refused: P's handle names nothing now
  GTAVI_PA_R_ONLY_OURS,      // take: everyone in range is one of your own people
  GTAVI_PA_R_LATE,           // refused: the last take can still show
  GTAVI_PA_R_WAIT,           // refused: a transfer is being read back
  GTAVI_PA_R_LAST = GTAVI_PA_R_WAIT
};
void gtavi_play_as_take_request(void* user);
void gtavi_play_as_return_request(void* user);
// Take Control of the person `np_id` names in Nearby People instead of the nearest. 1 when queued;
// the Take Control row reports it.
int gtavi_play_as_take_person(void* user, uint32_t np_id);
const char* gtavi_play_as_take_person_unavailable(void* user, uint32_t np_id);
int gtavi_play_as_take_person_ref(void* user, const gtavi_person_ref* ref);
const char* gtavi_play_as_take_person_unavailable_ref(void* user, const gtavi_person_ref* ref);
// Take Control of someone with you. They leave the group first (strayed after the return, Follow
// rejoins). While played they get no upkeep and are never released; the others stay P's.
int gtavi_play_as_take_actor(void* user, uint32_t actor_id);
const char* gtavi_play_as_take_actor_unavailable(void* user, uint32_t actor_id);
// Play As a Model: create a person of `model` (gtavi_actor_spawn), then take control of them once
// they joined. (SET_PLAYER_MODEL does not work here: the game never handles its queue.) The Take
// Control row reports it; CREATE_FAILED after GTAVI_PA_MODEL_TICKS.
//
// The request belongs to the character who made it: read as anyone else it ends SWITCHED,
// unreadable it waits. Either end, a refused take, Turn Off All and the return remove the copy, and
// only while it still is that person. Until it is gone every take waits, and Turn Off All is not
// done. 1 when queued.
int gtavi_play_as_model(void* user, uint64_t model);
const char* gtavi_play_as_model_unavailable(void* user);
// How that went, for the entry of `model` that asked; else `out` stays as it is.
void gtavi_play_as_model_op(void* user, uint64_t model, gtavi_op_state* out);
#define GTAVI_PA_MODEL_TICKS 900u  // about 30 s to load, create and join
// Why a row cannot be pressed now, or NULL. The first is for the People row, locked only in a build
// without Play As.
const char* gtavi_play_as_unavailable(void* user);
const char* gtavi_play_as_take_unavailable(void* user);
const char* gtavi_play_as_return_unavailable(void* user);
// `row`: GTAVI_PA_REQ_TAKE or _RETURN.
void gtavi_play_as_op(void* user, int32_t row, gtavi_op_state* out);
// "You", "Taking control", "Controlling <name>", "Returning" or "Return not confirmed". Returns the
// length.
int gtavi_play_as_status(void* user, char* buf, int cap);
GTAVI_SHARED gtavi_job_phase gtavi_play_as_job_state(const gtavi_worker_mem* m);
GTAVI_SHARED void gtavi_play_as_job_stop(gtavi_worker_mem* m);
// The player, by handle and address. 0 when they cannot be read.
GTAVI_SHARED int gtavi_pa_player_now(gtavi_worker_mem* m, uint64_t h[2], uint64_t* ptr);
GTAVI_SHARED void gtavi_worker_play_as(gtavi_worker_mem* m);  // the take / return step, every tick
GTAVI_SHARED int gtavi_pa_held(const gtavi_worker_mem* m);    // 1 while a transfer is ours
// 1 while a copy made for Play As a Model and due to go is still there.
GTAVI_SHARED int gtavi_pa_copy_here(const gtavi_worker_mem* m);
// 1 while a take that never showed still can.
GTAVI_SHARED int gtavi_pa_late(const gtavi_worker_mem* m);

#ifdef __cplusplus
}
#endif
