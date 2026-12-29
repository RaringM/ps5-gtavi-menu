// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) RaringM
#pragma once

// Vehicle page: repair, holds (god mode, tyres, proofs, gravity, speed), doors and locks, wheels,
// controls, handling, towing. What its rows and the worker share: requests, result codes and
// limits.

#include "menu/core/worker_core.h"

#include "menu/core/blob_linkage.h"

#ifdef __cplusplus
extern "C" {
#endif

#define GTAVI_VEH_SPEED_BASE_NONE 0
#define GTAVI_VEH_SPEED_BASE_READ 1    // veh_speed_base holds the vehicle's own value
#define GTAVI_VEH_SPEED_BASE_UNREAD 2  // it could not be read: no change

// One-shot care of the vehicle the player is using.
#define GTAVI_VEH_REQ_FIX 1u
#define GTAVI_VEH_REQ_WASH 2u
#define GTAVI_VEH_R_NONE 0
#define GTAVI_VEH_R_DONE 1
#define GTAVI_VEH_R_NO_VEHICLE 2
#define GTAVI_VEH_R_NOT_READY 3
void gtavi_feature_vehicle_repair(int row, int32_t value, void* user);
void gtavi_feature_vehicle_wash(int row, int32_t value, void* user);
#define GTAVI_VEH_REQ_FLIP 4u
#define GTAVI_VEH_REQ_ENGINE_ON 8u
#define GTAVI_VEH_REQ_ENGINE_OFF 16u
// Reserve 32u and 64u for the retired lock and unlock requests.
#define GTAVI_VEH_REQ_DIRT 128u  // set the dirt level to veh_dirt_pct
#define GTAVI_VEH_R_FAILED 4     // the operation was missing
void gtavi_feature_vehicle_flip(int row, int32_t value, void* user);
void gtavi_feature_vehicle_engine(int row, int32_t value, void* user);  // value 0 = on, 1 = off
void gtavi_feature_vehicle_dirt(int row, int32_t value, void* user);    // value 0-100 (%)

// Refill and motion requests are one-shot. Only held settings follow the vehicle release path.
#define GTAVI_VEH_REQ_REFILL 256u  // energy stores to full
#define GTAVI_VEH_REQ_BOOST 512u   // one push forward
#define GTAVI_VEH_REQ_STOP 1024u   // Instant Stop
#define GTAVI_VEH_REQ_JUMP 2048u   // Vehicle Jump: one push up, horizontal speed kept
#define GTAVI_VEH_JUMP_MPS 9.0f    // the upward speed it adds
// Read the same car back. Stop needs at most GTAVI_STOP_REST_MPS or a quarter of the old speed.
// Jump needs half the push above the previous upward speed (zero if falling).
#define GTAVI_MOTION_VERIFY_FRAMES 3u
#define GTAVI_STOP_REST_MPS 1.0f
// Flip Upright: long enough for the vehicle to be put down and roll back over if it will, and how
// many of the last frames it has to stand.
#define GTAVI_FLIP_VERIFY_FRAMES 60u
#define GTAVI_FLIP_STEADY_FRAMES 30u
// GET_ENTITY_UPRIGHT_VALUE from which a vehicle counts as upright: it leans less than about 45
// degrees. It says nothing about the wheels touching the ground.
#define GTAVI_FLIP_UPRIGHT 0.7f
#define GTAVI_FLIP_UNREAD -2.0f    // no reading, or not a possible one
#define GTAVI_AUTOFIX_PERIOD 30u   // frames between Auto Repair's health checks
#define GTAVI_AUTOFIX_BELOW 0.98f  // body or engine health (0 to 1) that repairs
#define GTAVI_VEH_R_NO_STORE 5     // Refill: the vehicle has no energy store
// Speed Boost and Horn Boost are DONE when a reading of the same vehicle shows at least half the
// push.
#define GTAVI_VEH_R_BAD_SAMPLE 6  // the speed reading was not a speed: nothing sent
#define GTAVI_VEH_R_NOT_DRIVER 7  // Horn Boost: the player is not the driver
#define GTAVI_VEH_R_UNCHANGED 8   // sent, but no reading showed the push
#define GTAVI_VEH_R_PENDING 9     // sent, being read
#define GTAVI_VEH_R_REPLACED 10   // the player's vehicle changed before the readback
#define GTAVI_VEH_R_AT_CAP 11     // already at boost speed, stopped or upright
// Result 12 (Horn Boost with the menu open) is retired. Do not reuse it.
#define GTAVI_BOOST_VERIFY_FRAMES 3u
#define GTAVI_BOOST_SRC_ROW 1
#define GTAVI_BOOST_SRC_HORN 2
// The horn's button, except in the left-handed layout (gtavi_pad_side). The game still sounds its
// horn.
#define GTAVI_HORN_BOOST_BUTTON 0x0002u  // GTAVI_PAD_L3
void gtavi_feature_horn_boost(int row, int32_t value, void* user);
void gtavi_horn_boost_op(const gtavi_menu_item* it, gtavi_op_state* out, void* user);
void gtavi_vehicle_flip_op(const gtavi_menu_item* it, gtavi_op_state* out, void* user);
void gtavi_vehicle_stop_op(const gtavi_menu_item* it, gtavi_op_state* out, void* user);
void gtavi_vehicle_jump_op(const gtavi_menu_item* it, gtavi_op_state* out, void* user);
extern int32_t gtavi_menu_vehicle_speed;
void gtavi_veh_speed_op(const gtavi_menu_item* it, gtavi_op_state* out, void* user);
const char* gtavi_veh_speed_desc(const gtavi_menu_item* it, void* user);
typedef enum {
  GTAVI_SPEED_UNLOCKED,
  GTAVI_SPEED_RETRY,
  GTAVI_SPEED_UNCERTAIN,
  GTAVI_SPEED_RESTORING
} gtavi_speed_lock;
gtavi_speed_lock gtavi_veh_speed_lock(void* user);
#define GTAVI_TOP_SPEED_STEPS 11  // Stock, +10 % .. +100 %
void gtavi_feature_vehicle_refill(int row, int32_t value, void* user);
// Vehicle > Zero Gravity, on the vehicle in use, checked again every GTAVI_VEH_ASSERT_PERIOD.
#define GTAVI_VG_S_NONE 0
#define GTAVI_VG_S_ON 1              // the vehicle's gravity reads 0
#define GTAVI_VG_S_NOT_APPLIED 2     // written, but it did not read 0
#define GTAVI_VG_S_UNSUPPORTED 3     // the vehicle lacks a component the native needs: not sent
#define GTAVI_VG_S_RESTORED 4        // off: the value before is back
#define GTAVI_VG_S_RESTORED_OTHER 5  // off: nonzero again, but not the value before
#define GTAVI_VG_S_RELEASE_LOST 6    // off: the vehicle was gone
#define GTAVI_VG_S_ALREADY_ZERO 7    // on: it already read 0, so it is not ours
#define GTAVI_VG_S_SUPERSEDED 8      // off: something else had replaced our 0; nothing sent
#define GTAVI_VG_S_UNVERIFIED 9      // off: the release still has to be confirmed
#define GTAVI_VG_S_CHANGED 10
#define GTAVI_VG_S_CHECKING 11
extern int32_t gtavi_menu_vehicle_gravity;
void gtavi_veh_gravity_op(const gtavi_menu_item* it, gtavi_op_state* out, void* user);
const char* gtavi_veh_gravity_unavailable(void* user);
void gtavi_feature_vehicle_zero_gravity(int row, int32_t value, void* user);
const char* gtavi_veh_gravity_text(const void* user);  // the status line, or NULL
void gtavi_feature_vehicle_top_speed(int row, int32_t value, void* user);  // value: step index
// There is no Headlights row: mode 0 of SET_VEHICLE_LIGHTS writes nothing, so a forced Off or On
// could not be undone.
//
// Keep Engine Running stays applied after you get out, until it is turned off or you drive another
// vehicle. A spawned car can still shut its engine off.
void gtavi_feature_vehicle_keep_engine(int row, int32_t value, void* user);
void gtavi_feature_vehicle_boost(int row, int32_t value, void* user);
GTAVI_SHARED_DECL const float gtavi_boost_increment_kmh;
int gtavi_status_vehicle_refill(void* user);
int gtavi_status_vehicle_boost(void* user);
void gtavi_feature_vehicle_stop(int row, int32_t value, void* user);
void gtavi_feature_vehicle_jump(int row, int32_t value, void* user);
// `user` is the gtavi_worker_mem.
const char* gtavi_need_vehicle(void* user);  // "Not in a vehicle" unless the player is in one
const char* gtavi_vehicle_care_desc(const gtavi_menu_item* it, void* user);
void gtavi_vehicle_care_op(const gtavi_menu_item* it, gtavi_op_state* out, void* user);

// --- The vehicle's model, for the pages. ---
// The 64-bit model of the vehicle in use, read while the menu is open; 0 = on foot or not read.
uint64_t gtavi_vehicle_model(void* user);
// A model's name: the game's, else the vehicle catalog's; NULL when the catalog does not list it.
// Valid for this frame.
const char* gtavi_vehicle_model_name(void* user, uint64_t model);
// The catalog entry (index into gtavi_vehicle_entries) of the vehicle in use, or -1. Spawn Vehicle
// opens on it.
int32_t gtavi_vehicle_model_entry(void* user);
GTAVI_SHARED void gtavi_veh_boost_verify(gtavi_worker_mem* m);
GTAVI_SHARED int gtavi_veh_comp_f32(gtavi_worker_mem* m, const uint64_t v[2], uint32_t offset,
                                    float* out);
GTAVI_SHARED void gtavi_veh_motion_verify(gtavi_worker_mem* m);
GTAVI_SHARED int gtavi_veh_toggles_on(const gtavi_worker_mem* m);
GTAVI_SHARED float gtavi_veh_vz(gtavi_worker_mem* m, const uint64_t v[2], float* vx, float* vy);
GTAVI_SHARED int gtavi_vehicle_target(gtavi_worker_mem* m, const gtavi_wheel_vehicle* wheel,
                                      uint64_t v[2]);
GTAVI_SHARED void gtavi_vehicle_drop(gtavi_worker_mem* m);
GTAVI_SHARED void gtavi_vehicle_readings(gtavi_worker_mem* m, gtavi_readings* r);
GTAVI_SHARED void gtavi_worker_horn_boost(gtavi_worker_mem* m);
GTAVI_SHARED void gtavi_worker_vehicle(gtavi_worker_mem* m);
GTAVI_SHARED void gtavi_worker_vehicle_toggles(gtavi_worker_mem* m);
GTAVI_SHARED int32_t gtavi_sb_model_entry(uint64_t model);  // the vehicle catalog entry, or -1

// --- Doors, locks, tyres and Controlled Stop ---

// Doors & Locks. Door 0 to 3 are the side doors, 4 the hood, 5 the trunk. A press reads first and
// sends nothing when there is no such door, it is broken or already there; then it sends once and
// reads how far the door is open. Doors are not put back.
//
// Lock and Unlock are DONE when the status reads so. The status from before the first change on a
// vehicle is the one to put back: on Turn Off All, release_all, or when another vehicle is locked.
// Leaving the vehicle keeps the lock, which is its use.
#define GTAVI_DOOR_COUNT 6
#define GTAVI_DOOR_ALL 6              // Open All and Close All, over the doors the vehicle has
#define GTAVI_DOOR_VERIFY_FRAMES 90u  // about 3 s: Close All sometimes needs more than 1
#define GTAVI_DOOR_OPEN_AT 0.9f
#define GTAVI_DOOR_SHUT_AT 0.1f
#define GTAVI_DOOR_LOCK_MAX 64  // a status above this, or below 0, is not one
enum {
  GTAVI_DOOR_R_NONE = 0,
  GTAVI_DOOR_R_PENDING,      // sent, being read
  GTAVI_DOOR_R_DONE,         // it reads so
  GTAVI_DOOR_R_ALREADY,      // it read so before: nothing sent
  GTAVI_DOOR_R_UNCHANGED,    // sent, no reading showed it
  GTAVI_DOOR_R_PARTIAL,      // all doors: some are in place, not all (door_in / door_mask)
  GTAVI_DOOR_R_REPLACED,     // the player is in another vehicle now
  GTAVI_DOOR_R_LEFT,         // the player left the vehicle
  GTAVI_DOOR_R_CHARACTER,    // another character
  GTAVI_DOOR_R_NO_VEHICLE,   // refused: not in a vehicle
  GTAVI_DOOR_R_NO_DOOR,      // refused: no such door, or none at all
  GTAVI_DOOR_R_BROKEN,       // refused: the door is broken
  GTAVI_DOOR_R_BAD_SAMPLE,   // refused: the lock status did not read
  GTAVI_DOOR_R_UNAVAILABLE,  // refused: natives or the player not readable
  GTAVI_DOOR_R_STOPPED,      // Turn Off All or retirement ended the reading
  GTAVI_DOOR_R_LOST,         // a door went missing or broke meanwhile
};
void gtavi_vehicle_door_request(void* user, int32_t target, int32_t open);  // target 0-5 / _ALL
void gtavi_vehicle_lock_request(void* user, int32_t lock);                  // 1 lock, 0 unlock
// Unlock also works on foot while the menu's lock is on a vehicle: getting out must not lock the
// player out. NULL = available.
const char* gtavi_vehicle_unlock_unavailable(void* user);
const char* gtavi_vehicle_lock_unavailable(void* user);
// A row's state. `open`: 1 or 0 for the All rows, -1 for one door in either direction.
void gtavi_vehicle_door_op(void* user, int32_t target, int32_t open, gtavi_op_state* out);
void gtavi_vehicle_lock_op(void* user, int32_t lock, gtavi_op_state* out);
// Why a door row cannot be pressed now; `open` as above.
const char* gtavi_vehicle_door_reason(void* user, int32_t target, int32_t open);
// The lock status of the vehicle in use, or -1 when not read.
int32_t gtavi_vehicle_lock_status(void* user);

// Wheels. Tyres 0 to 3 here are the game's tyre numbers 0, 1, 4 and 5. Which corner each one is, is
// not known, so the rows say "Tire 1" to "Tire 4".
//
// Pop is DONE when the tyre reads fully flat and PARTIAL when it only reads damaged. A vehicle
// without that wheel reads like an intact one, so UNCHANGED can mean that. Repair also checks the
// wheel part, even if the tyre reads intact, and clears damage that was there before.
#define GTAVI_WHL_TYRES 4
#define GTAVI_WHL_POP_ID 0x4d05u
#define GTAVI_WHL_ALL 4
#define GTAVI_WHL_VERIFY_FRAMES 45u
#define GTAVI_WHL_MAGNITUDE 1000.0f
// A tyre is repaired with its wheel part, as the game's own script does: the part first when its
// raw damage reads at least this, then the tyre. Without that a repaired tyre can still look
// rimless.
#define GTAVI_WHL_PART_RAW_MIN 50.0f
#define GTAVI_WHL_OP_POP 1
#define GTAVI_WHL_OP_REPAIR 2
enum {
  GTAVI_WHL_R_NONE = 0,
  GTAVI_WHL_R_PENDING,
  GTAVI_WHL_R_DONE,
  GTAVI_WHL_R_ALREADY,      // already flat, or not damaged: nothing sent
  GTAVI_WHL_R_PARTIAL,      // Pop: damaged, not flat; Repair All: some cleared
  GTAVI_WHL_R_UNCHANGED,    // sent, no reading showed it
  GTAVI_WHL_R_REPLACED,     // the player is in another vehicle now
  GTAVI_WHL_R_LEFT,         // the player left the vehicle
  GTAVI_WHL_R_CHARACTER,    // another player ped
  GTAVI_WHL_R_NO_VEHICLE,   // refused: not in a vehicle
  GTAVI_WHL_R_BULLETPROOF,  // refused: Bulletproof Tires is on
  GTAVI_WHL_R_UNAVAILABLE,  // refused: natives or the player not readable
  GTAVI_WHL_R_STOPPED,      // a readback stopped by retirement
  GTAVI_WHL_R_SIBLING,      // Pop: another tyre went flat too
};
void gtavi_vehicle_tyre_request(void* user, int32_t op, int32_t tyre);
void gtavi_vehicle_tyre_op(void* user, int32_t op, int32_t tyre, gtavi_op_state* out);
// Bits of the flat and of the damaged tyres of the vehicle in use, or -1 when not read. A missing
// wheel reads intact.
int32_t gtavi_vehicle_tyres_flat(void* user);
int32_t gtavi_vehicle_tyres_damaged(void* user);
// Why a tyre row cannot be pressed now. One change may wait behind another that is being read, not
// two.
const char* gtavi_vehicle_tyre_reason(void* user, int32_t op, int32_t tyre);
// Controlled Stop: brings the vehicle the player drives to a stop within a short or long distance,
// by one halt request. Once stopped, or after GTAVI_CST_MAX_FRAMES, the halt is cancelled and the
// result waits until it reads inactive; still active after GTAVI_CST_RELEASE_FRAMES is UNRESOLVED,
// and the cancel repeats (GTAVI_HELD2_HALT).
#define GTAVI_CST_SHORT 1
#define GTAVI_CST_LONG 2
#define GTAVI_CST_SHORT_M 2.0f
#define GTAVI_CST_LONG_M 40.0f
#define GTAVI_CST_STOPPED_MPS 0.5f
#define GTAVI_CST_MAX_FRAMES 450u
#define GTAVI_CST_RELEASE_FRAMES 60u
enum { GTAVI_CST_S_IDLE = 0, GTAVI_CST_S_BRAKING, GTAVI_CST_S_RELEASING, GTAVI_CST_S_UNRESOLVED };
enum {
  GTAVI_CST_R_NONE = 0,
  GTAVI_CST_R_PENDING,
  GTAVI_CST_R_STOPPED,      // stopped and released
  GTAVI_CST_R_NOT_STOPPED,  // the time ran out
  GTAVI_CST_R_ENDED,        // the halt ended before a stop
  GTAVI_CST_R_ALREADY,      // refused: already stopped
  GTAVI_CST_R_BUSY,         // refused: a halt is already active on this vehicle
  GTAVI_CST_R_NOT_DRIVER,   // refused
  GTAVI_CST_R_NO_VEHICLE,   // refused
  GTAVI_CST_R_UNAVAILABLE,  // refused: natives or the player not readable
  GTAVI_CST_R_LEFT,         // cancelled: the player left the vehicle
  GTAVI_CST_R_REPLACED,     // cancelled: another vehicle
  GTAVI_CST_R_CHARACTER,    // cancelled: another player ped
  GTAVI_CST_R_STOPPED_BY,   // cancelled: Turn Off All or retirement
  GTAVI_CST_R_UNRESOLVED,   // the halt still read active after the cancel
};
void gtavi_vehicle_halt_request(void* user, int32_t kind);
void gtavi_vehicle_halt_op(void* user, int32_t kind, gtavi_op_state* out);
const char* gtavi_vehicle_halt_unavailable(void* user);

// "Locked" or "Unlocked", NULL for any other status.
const char* gtavi_vehicle_lock_word(int32_t status);
GTAVI_SHARED gtavi_job_phase gtavi_halt_job_state(const gtavi_worker_mem* m);
GTAVI_SHARED void gtavi_halt_job_stop(gtavi_worker_mem* m);
GTAVI_SHARED void gtavi_vehicle_body_release(gtavi_worker_mem* m);
GTAVI_SHARED void gtavi_vehicle_locks_release(gtavi_worker_mem* m);
GTAVI_SHARED void gtavi_worker_doors(gtavi_worker_mem* m);
GTAVI_SHARED void gtavi_worker_wheels(gtavi_worker_mem* m);

// --- Vehicle > Controls: roof, landing gear, anchor (index of gtavi_vctl_ctl; the request is bit
// 1 << index) ---
#define GTAVI_VCTL_ROOF 0
#define GTAVI_VCTL_GEAR 1
#define GTAVI_VCTL_ANCHOR 2
#define GTAVI_VCTL_COUNT 3
#define GTAVI_VCTL_K_CONVERTIBLE 1u
#define GTAVI_VCTL_K_PLANE 2u
#define GTAVI_VCTL_K_BOAT 4u
#define GTAVI_VCTL_ROOF_UP 0  // GET_CONVERTIBLE_ROOF_STATE
#define GTAVI_VCTL_ROOF_LOWERING 1
#define GTAVI_VCTL_ROOF_DOWN 2
#define GTAVI_VCTL_ROOF_RAISING 3
#define GTAVI_VCTL_GEAR_DOWN 0  // GET_LANDING_GEAR_STATE; a vehicle without gear reads 0 too
#define GTAVI_VCTL_GEAR_RETRACTING 1
#define GTAVI_VCTL_GEAR_DEPLOYING 2
#define GTAVI_VCTL_GEAR_UP 3
#define GTAVI_VCTL_GEAR_BROKEN 4
#define GTAVI_VCTL_R_NONE 0
#define GTAVI_VCTL_R_PENDING 1       // sent; waiting for the readings
#define GTAVI_VCTL_R_DONE 2          // it reads the new position, or the move to it
#define GTAVI_VCTL_R_NO_VEHICLE 3    // not in a vehicle
#define GTAVI_VCTL_R_NOT_THIS 4      // the vehicle is not a convertible / plane / boat
#define GTAVI_VCTL_R_DAMAGED 5       // the landing gear is broken: nothing sent
#define GTAVI_VCTL_R_BAD_SAMPLE 6    // the position did not read: nothing sent
#define GTAVI_VCTL_R_NO_CHANGE 7     // sent; no change read in time (still ours to put back)
#define GTAVI_VCTL_R_LOST 8          // the vehicle went away
#define GTAVI_VCTL_R_STOPPED 9       // Turn Off All or retirement ended the reading
#define GTAVI_VCTL_R_UNAVAILABLE 10  // a native is not bound in this build
#define GTAVI_VCTL_VERIFY_TICKS 90u  // about 1.5 s at 60 fps
#define GTAVI_VFRIC_NONE 0           // not sampled yet
#define GTAVI_VFRIC_READ 1           // vfric_raw holds the value
#define GTAVI_VFRIC_REFUSED 2        // no readable component or a non-finite value
// veh_proofs_restore: how the last release ended.
#define GTAVI_VEH_RESTORE_NONE 0
#define GTAVI_VEH_RESTORE_OK 1        // it reads as before
#define GTAVI_VEH_RESTORE_MISMATCH 2  // it reads something else
#define GTAVI_VEH_RESTORE_GONE 3      // the vehicle no longer exists
// A press toggles the control on the vehicle in use. gtavi_vctl_read gives its position (0 or 1)
// and the raw value, or -1 with the reason (GTAVI_VCTL_R_*) in *why.
void gtavi_feature_vehicle_roof(int row, int32_t value, void* user);
void gtavi_feature_vehicle_gear(int row, int32_t value, void* user);
void gtavi_feature_vehicle_anchor(int row, int32_t value, void* user);
int32_t gtavi_vctl_read(const void* user, int32_t control, int32_t* raw, int32_t* why);
void gtavi_vctl_op(const void* user, int32_t control, gtavi_op_state* out);
GTAVI_SHARED uint32_t gtavi_vctl_held(const gtavi_worker_mem* m);
GTAVI_SHARED void gtavi_vehicle_controls_release(gtavi_worker_mem* m);
GTAVI_SHARED void gtavi_worker_vctl(gtavi_worker_mem* m);

// --- Vehicle > Handling ---

#define GTAVI_HDL_POWER 0  // gtavi_hdl_ctl index: Engine Power
#define GTAVI_HDL_GEARS 1  // Gear Limit

// Stepper ranges and the states, events and outcomes in k_hdl_table. A hold belongs to the
// vehicle it was made in and never moves to another.
#define GTAVI_HDL_POWER_STEPS 6  // Stock, +25 %, +50 %, +100 %, +150 %, +200 %
#define GTAVI_HDL_GEAR_STEPS 9   // Stock, then the highest forward gear allowed: 1st .. 8th
#define GTAVI_HDL_S_IDLE 0
#define GTAVI_HDL_S_QUARANTINE 1  // a load may have replaced the vehicle: nothing is sent
#define GTAVI_HDL_S_ON 2
#define GTAVI_HDL_S_PENDING 3
#define GTAVI_HDL_S_RETAINED 4
#define GTAVI_HDL_S_AMB_FIRST 5
#define GTAVI_HDL_S_AMB_FIRST_DUE 6
#define GTAVI_HDL_S_AMB_CHANGE 7
#define GTAVI_HDL_S_AMB_CHANGE_DUE 8
#define GTAVI_HDL_S_AMB_RELEASE 9
#define GTAVI_HDL_S_AMB_RELEASE_DUE 10
#define GTAVI_HDL_S_FIRST_SENT 11
#define GTAVI_HDL_S_CHANGE_SENT 12
#define GTAVI_HDL_S_RELEASE_SENT 13
#define GTAVI_HDL_STATES 14
#define GTAVI_HDL_E_GAP 0
#define GTAVI_HDL_E_ALIAS 1
#define GTAVI_HDL_E_R_PARTIAL 2
#define GTAVI_HDL_E_DUE 3
#define GTAVI_HDL_E_ACQUIRE 4
#define GTAVI_HDL_E_ACQUIRE_WAIT 5
#define GTAVI_HDL_E_NO_EFFECT 6
#define GTAVI_HDL_E_CHANGE 7
#define GTAVI_HDL_E_CHANGE_WAIT 8
#define GTAVI_HDL_E_R_OURS 9
#define GTAVI_HDL_E_R_OURS_WAIT 10
#define GTAVI_HDL_E_R_SENT 11
#define GTAVI_HDL_E_R_SENT_WAIT 12
#define GTAVI_HDL_E_R_BASE 13
#define GTAVI_HDL_E_R_OTHER 14
#define GTAVI_HDL_E_R_UNREAD 15
#define GTAVI_HDL_E_V_GONE 16
#define GTAVI_HDL_E_V_UNKNOWN 17
#define GTAVI_HDL_E_B_SENT 18
#define GTAVI_HDL_E_B_PRIOR 19
#define GTAVI_HDL_E_B_BASE 20
#define GTAVI_HDL_E_B_OTHER 21
#define GTAVI_HDL_E_B_UNREAD 22
#define GTAVI_HDL_EVENTS 23
#define GTAVI_HDL_O_NONE 0
#define GTAVI_HDL_O_UNCERTAIN 1
#define GTAVI_HDL_O_CONFIRMED 2
#define GTAVI_HDL_O_REFUSED 3
#define GTAVI_HDL_O_KEPT 4
#define GTAVI_HDL_O_NO_EFFECT 5
#define GTAVI_HDL_O_WAITING 6
#define GTAVI_HDL_O_SUPERSEDED 7
#define GTAVI_HDL_O_DROPPED 8
#define GTAVI_HDL_O_RESTORED 9
#define GTAVI_HDL_O_AT_BASE 10
#define GTAVI_HDL_O_GONE 11
#define GTAVI_HDL_O_RETAINED 12
#define GTAVI_HDL_O_AMBIGUOUS 13
// The table's outcomes fit in four bits, so the selection's own come after them.
#define GTAVI_HDL_O_CANCELLED 14
#define GTAVI_HDL_O_UNKNOWN 15
#define GTAVI_HDL_O_UNAVAILABLE 16
#define GTAVI_HDL_SEND_APPLY 1
#define GTAVI_HDL_SEND_RELEASE 2
// What a row says (gtavi_hdl_row), the first that applies: something still owed, a cancel, the
// selection. A row that repeats the last outcome has its GTAVI_HDL_O_* value.
#define GTAVI_HDL_ROW_OFF 0
#define GTAVI_HDL_ROW_ON 17
#define GTAVI_HDL_ROW_CHANGING 18
#define GTAVI_HDL_ROW_NOT_CONFIRMED 19
#define GTAVI_HDL_ROW_PUTTING_BACK 20
#define GTAVI_HDL_ROW_STILL_HELD 21
#define GTAVI_HDL_ROWS 22
#define GTAVI_HDL_LIVE_UNKNOWN 0  // no reading, including when none was requested
#define GTAVI_HDL_LIVE_NONE 1     // on foot
#define GTAVI_HDL_LIVE_VEH 2      // hdl_live is the vehicle in use
#define GTAVI_HDL_RECHECK_TICKS 30u  // how often our value is read again
// The reading for a row (NULL = nothing to say), the forward gears of the vehicle in use (0 =
// unknown), and why a row is unavailable (NULL = it is not).
const char* gtavi_hdl_text(const void* user, int32_t control);
int32_t gtavi_hdl_gear_count(const void* user);
const char* gtavi_hdl_unavailable(void* user, int32_t control);
// The row's state, and whether Cross applies the shown value again (one that gave way on this
// vehicle).
void gtavi_hdl_op(const void* user, int32_t control, gtavi_op_state* out);
GTAVI_SHARED int32_t gtavi_hdl_row(const gtavi_worker_mem* m, int32_t control);
// What Turn Off All and retirement release that no row shows.
GTAVI_SHARED void gtavi_vehicle_handling_release(gtavi_worker_mem* m);
GTAVI_SHARED void gtavi_worker_handling(gtavi_worker_mem* m);     // the controls' step, every tick
GTAVI_SHARED uint32_t gtavi_hdl_held(const gtavi_worker_mem* m);  // GTAVI_HELD2_POWER / _GEARS
// What the release walk sees of one control (worker_tick.c).
GTAVI_SHARED gtavi_release_outcome gtavi_hdl_walk(const gtavi_worker_mem* m, int32_t control,
                                                  int capture);

// --- The weapons stowed in the vehicle's trunk, read only ---

#define GTAVI_TRUNK_CHILDREN_MAX 256u    // a container with more is refused
#define GTAVI_TRUNK_CONTROL_RECORDS 24u  // records asked for their counts per sample (2 calls each)
#define GTAVI_TRUNK_CONTROL_FIRST 12u    // of those, stowed ones and ones without a slot first
#define GTAVI_TRUNK_PERIOD 30u
#define GTAVI_TRUNK_NO_INV 0xffffffffu
#define GTAVI_TRUNK_R_NONE 0           // not read yet, or being written
#define GTAVI_TRUNK_R_OK 1             // read
#define GTAVI_TRUNK_R_UNBOUND 2        // a native, the registry or its lock is not bound
#define GTAVI_TRUNK_R_NO_PED 3         // no character is played
#define GTAVI_TRUNK_R_NOT_CHARACTER 4  // the inventory id is not a character inventory
#define GTAVI_TRUNK_R_NO_OBJECT 5      // the registry gave no usable object for the id
#define GTAVI_TRUNK_R_BAD_ID 6         // [inv+8] != the inventory id
#define GTAVI_TRUNK_R_BAD_VIEW 7       // [inv+0x198] != inv
#define GTAVI_TRUNK_R_BAD_LIST 8       // bad count, capacity or array in the carried list
#define GTAVI_TRUNK_R_BAD_WC 9         // unreadable weapon container or a key or GUID mismatch
#define GTAVI_TRUNK_R_BAD_CHILDREN 10  // the container's child array is not usable
#define GTAVI_TRUNK_R_TOO_MANY 11      // more than GTAVI_TRUNK_CHILDREN_MAX: none read
#define GTAVI_TRUNK_VEH_NONE 0
#define GTAVI_TRUNK_VEH_OK 1            // the vehicle has an inventory id
#define GTAVI_TRUNK_VEH_UNBOUND 2       // a native is not bound
#define GTAVI_TRUNK_VEH_NO_PED 3        // no played character
#define GTAVI_TRUNK_VEH_NO_VEHICLE 4    // not in a vehicle and no last one
#define GTAVI_TRUNK_VEH_NO_INVENTORY 5  // the game answered -1
#define GTAVI_TRUNK_VEH_ZERO 6          // the game answered 0, which a put-away record also holds
#define GTAVI_TRUNK_SRC_NONE 0u
#define GTAVI_TRUNK_SRC_USING 1u     // the vehicle the player is in
#define GTAVI_TRUNK_SRC_LAST 2u      // the player's last vehicle
#define GTAVI_TRUNK_REC_WEAPON 1u    // a weapon: its location and flag byte were read
#define GTAVI_TRUNK_REC_STOWED 2u    // its location is the vehicle's inventory
#define GTAVI_TRUNK_REC_CONTROL 4u   // its counts were asked of that inventory
#define GTAVI_TRUNK_REC_NO_DEF 8u    // no usable definition: spec 0
#define GTAVI_TRUNK_REC_IN_LIST 16u  // the same item is in the carried list
// The weapon records as last read.
GTAVI_SHARED const gtavi_trunk_ctl* gtavi_trunk_of(const void* user);
GTAVI_SHARED void gtavi_worker_trunk(gtavi_worker_mem* m);
// The inventory object of an id, looked up under the registry's own lock; 0 = none.
GTAVI_SHARED uint64_t gtavi_carry_registry(gtavi_worker_mem* m, uint32_t inv);

// --- Vehicle Weapons ---

#define GTAVI_VW_PRESETS 4  // Rifle Rounds, Shotgun Shells, Sniper Rounds, Rockets
#define GTAVI_VW_PRESET_DEFAULT 0
#define GTAVI_VW_SPEC_RIFLE 0x298d4e30u    // weaponspec_autorifle_carbine_default
#define GTAVI_VW_SPEC_SHOTGUN 0xf238661cu  // weaponspec_shotgun_pumpaction_default
#define GTAVI_VW_SPEC_SNIPER 0xf6f083a9u   // weaponspec_sniper_heavy_default
#define GTAVI_VW_SPEC_ROCKET 0x1fef3cbdu   // weaponspec_launched_rpg_default
#define GTAVI_VW_FLAGS_5C \
  0x01010101u  // bytes +0x5c..+0x5f of the shot, as the game's scripts usually fill them
#define GTAVI_VW_FLAGS_60 0x00000100u  // bytes +0x60..+0x63 = 0, 1, 0, 0
#define GTAVI_VW_AHEAD_M 2.0f          // the muzzles: this far ahead of the vehicle's origin
#define GTAVI_VW_SIDE_M 0.9f           // this far to each side
#define GTAVI_VW_UP_M 0.3f             // this far up
#define GTAVI_VW_RANGE_M 150.0f        // where the shot ends
#define GTAVI_VW_S_OFF 0
#define GTAVI_VW_S_READY 1        // ready to fire once the menu is closed and the horn is pressed
#define GTAVI_VW_S_NOT_DRIVING 2  // on, but not in a driver's seat
#define GTAVI_VW_S_WAITING 3      // on, no live character
#define GTAVI_VW_S_STORY 4        // on, but the vehicle is a mission's
#define GTAVI_VW_S_HORN 5         // on, but Horn Boost is on: it uses the same button
#define GTAVI_VW_S_UNAVAILABLE 6  // not in this build
void gtavi_feature_vw_preset(int row, int32_t value, void* user);
const char* gtavi_vw_text(const void* user);
const char* gtavi_vw_unavailable(void* user);
extern int32_t gtavi_menu_vehicle_weapons;               // the row's value
GTAVI_SHARED void gtavi_worker_vw(gtavi_worker_mem* m);  // every tick

// --- Getting into a vehicle's driver seat ---

void gtavi_feature_enter_last_spawn(int row, int32_t value, void* user);
int gtavi_status_enter_last_spawn(void* user);
const char* gtavi_need_last_spawn(void* user);
#define GTAVI_ENTER_R_NONE 0
#define GTAVI_ENTER_R_DONE 1       // the seat reads the player
#define GTAVI_ENTER_R_GONE 2       // the last spawn no longer exists
#define GTAVI_ENTER_R_TAKEN 3      // someone else drives it
#define GTAVI_ENTER_R_FAILED 4     // sent, but the seat does not read the player
#define GTAVI_ENTER_R_NOT_READY 5  // required game interface unavailable
#define GTAVI_ENTER_R_NO_LAST 6    // Enter Last Vehicle: the game reports no last vehicle
#define GTAVI_ENTER_R_IN_IT 7      // already driving the target
#define GTAVI_ENTER_R_PASSENGER 8
#define GTAVI_ENTER_R_CHANGED 9
#define GTAVI_ENTER_SRC_SPAWN 0    // the menu's last spawn
#define GTAVI_ENTER_SRC_LAST 1     // the player's last vehicle (GET_PLAYERS_LAST_VEHICLE)
#define GTAVI_ENTER_SRC_LOOKED 2   // the vehicle Looked At reads (gtavi_enter_looked_at)
#define GTAVI_ENTER_SRC_INSIDE 3   // Spawn Inside, reported on its catalog entry
// Enter Last Vehicle: the driver's seat of the player's last vehicle.
void gtavi_feature_enter_last_vehicle(int row, int32_t value, void* user);
void gtavi_enter_last_vehicle_op(const gtavi_menu_item* it, gtavi_op_state* out, void* user);
const char* gtavi_need_last_vehicle(void* user);
// Get In: the driver's seat of the vehicle looked at. The press binds that vehicle; a mission's
// vehicle and a seat someone else holds are refused. A trailer hitched to a vehicle nearby sends
// the player to that vehicle, since it has no seat of its own. 1 = queued.
int gtavi_enter_looked_at(void* user);
#define GTAVI_ENTER_CAB_RADIUS_M 30.0f
#define GTAVI_ENTER_CAB_CHECKS 8  // how many nearby vehicles are asked for a trailer
const char* gtavi_enter_looked_at_unavailable(void* user);  // the reason, or NULL
void gtavi_enter_looked_at_op(void* user, gtavi_op_state* out);
GTAVI_SHARED void gtavi_enter_last_spawn_step(gtavi_worker_mem* m);
GTAVI_SHARED int32_t gtavi_spawn_driver_step(gtavi_worker_mem* m);

// --- Vehicle > Towing ---

// Hitch a Trailer: spawn the chosen trailer behind the vehicle in use, then hitch it and read back
// that very trailer. It gets no Spawn Options and is not the "last spawn", but Delete Spawned
// removes it. Detach is DONE when nothing reads attached. Neither is put back.
#define GTAVI_TRL_BEHIND_M \
  (-5)  // behind the vehicle, with its heading, as the game's scripts place it
#define GTAVI_TRL_PAGE_ID 0x4c00u        // Vehicle > Towing: read while it is on top
#define GTAVI_TRL_HITCH_PAGE_ID 0x4c02u  // and its Hitch a Trailer page
//
// The game finishes a hitch only once the vehicle stands still, so nothing is spawned before it
// stops and the reading counts GTAVI_TRL_VERIFY_FRAMES only while it does. While our unhitched
// trailer (trl_own) is within GTAVI_TRL_NEAR_M, no second one is spawned: a hitch of its model
// takes that one when it is within GTAVI_TRL_REACH_M. A vehicle without the towing equipment can be
// hitched too: the equipment is only shown.
#define GTAVI_TRL_VERIFY_FRAMES 90u
#define GTAVI_TRL_STOP_WAIT_FRAMES 600u   // 10 s at 60 fps to come to a stop
#define GTAVI_TRL_HITCH_CAP_FRAMES 1800u  // 30 s overall for the readback
#define GTAVI_TRL_STOPPED_MPS 0.5f        // at or below this it stands still
#define GTAVI_TRL_NEAR_M 30               // our unhitched trailer this close prevents another spawn
#define GTAVI_TRL_REACH_M 10              // and this close can be hitched again
#define GTAVI_TRL_EQUIP_CATEGORY 0x8d608ff1u  // the category of the towing equipment
enum { GTAVI_TRL_REQ_NONE = 0, GTAVI_TRL_REQ_HITCH, GTAVI_TRL_REQ_DETACH, GTAVI_TRL_REQ_REHITCH };
enum {
  GTAVI_TRL_S_IDLE = 0,
  GTAVI_TRL_S_SPAWN,
  GTAVI_TRL_S_HITCH,
  GTAVI_TRL_S_DETACH,
  GTAVI_TRL_S_WAIT_STOP,  // waiting for the vehicle to stop (nothing spawned yet)
  GTAVI_TRL_S_STOP_SPAWN  // the trailer is being created, but must not be hitched
};
enum {  // gtavi_trailer_phase
  GTAVI_TRL_P_NONE = 0,
  GTAVI_TRL_P_WAIT_STOP,  // the vehicle is moving: nothing spawned yet
  GTAVI_TRL_P_SPAWNING,
  GTAVI_TRL_P_HITCHING,      // sent, being read
  GTAVI_TRL_P_HITCH_MOVING,  // sent; the game finishes it once the vehicle stops
  GTAVI_TRL_P_DETACHING
};
enum {
  GTAVI_TRL_R_NONE = 0,
  GTAVI_TRL_R_PENDING,       // running (spawning or reading back)
  GTAVI_TRL_R_HITCHED,       // PEER returned the spawned trailer
  GTAVI_TRL_R_DETACHED,      // IS_ATTACHED read 0 after the detach
  GTAVI_TRL_R_NOT_SHOWN,     // sent, but it never read hitched; the trailer stays
  GTAVI_TRL_R_STILL,         // sent, but still attached
  GTAVI_TRL_R_SPAWN_FAILED,  // the spawn failed (trl_spawn_result says why)
  GTAVI_TRL_R_REPLACED,      // the player is in another vehicle now
  GTAVI_TRL_R_NO_VEHICLE,    // refused: not in a vehicle
  GTAVI_TRL_R_ALREADY,       // refused: a trailer is hitched already
  GTAVI_TRL_R_NOTHING,       // refused: no trailer hitched
  GTAVI_TRL_R_UNAVAILABLE,   // refused: natives, spawner or player not available
  GTAVI_TRL_R_STOPPED,       // retirement stopped it
  GTAVI_TRL_R_TIMED_OUT,     // the vehicle did not stop in time: nothing spawned
  GTAVI_TRL_R_OURS_NEAR,     // refused: our unhitched trailer is nearby (Hitch Your Trailer)
  GTAVI_TRL_R_TOO_FAR,       // refused: our trailer is beyond GTAVI_TRL_REACH_M
  GTAVI_TRL_R_GONE,          // refused: our trailer no longer exists (deleted or gone)
  GTAVI_TRL_R_LAST = GTAVI_TRL_R_GONE
};
void gtavi_trailer_hitch_request(void* user, uint64_t model, uint32_t entry_id);
void gtavi_trailer_detach_request(void* user);
// Hitch Your Trailer: hitch trl_own to the vehicle in use; never spawns.
void gtavi_trailer_rehitch_request(void* user);
const char* gtavi_trailer_rehitch_unavailable(void* user);
void gtavi_trailer_rehitch_op(const gtavi_menu_item* it, gtavi_op_state* out, void* user);
int32_t gtavi_trailer_phase(void* user);  // GTAVI_TRL_P_* of the running operation
uint32_t gtavi_trailer_gen(void* user);   // moves when the Towing rows have to be read again
// The towing equipment of the vehicle in use: 1 fitted (*token = the part), 0 none, -1 not read.
int32_t gtavi_trailer_equipment(void* user, uint32_t* token);
// 1 when our trailer exists and is not on the vehicle in use (*dist_dm in decimetres, -1 =
// unknown).
int gtavi_trailer_ours(void* user, uint64_t* model, int32_t* dist_dm);
// Fit a Tow Hitch: the parts slot of the towing category on the vehicle in use, or
// GTAVI_VPARTS_NOT_READY, _UNAVAILABLE or _BAD_SLOT (the vehicle has no such category).
int gtavi_trailer_hitch_slot(void* user);
// Why it cannot start now, or NULL.
const char* gtavi_trailer_hitch_unavailable(void* user);
const char* gtavi_trailer_detach_unavailable(void* user);
void gtavi_trailer_hitch_op(void* user, uint32_t entry_id, gtavi_op_state* out);
void gtavi_trailer_detach_op(const gtavi_menu_item* it, gtavi_op_state* out, void* user);
// The vehicle in use: 1 a trailer is hitched (*model, or 0), 0 none, -1 not read.
int32_t gtavi_trailer_reading(void* user, uint64_t* model);
GTAVI_SHARED int gtavi_trl_attached(gtavi_worker_mem* m, const uint64_t v[2]);
GTAVI_SHARED int gtavi_trl_peer(gtavi_worker_mem* m, const uint64_t v[2], uint64_t out[2]);
GTAVI_SHARED gtavi_job_phase gtavi_trailer_job_state(const gtavi_worker_mem* m);
GTAVI_SHARED void gtavi_trailer_job_stop(gtavi_worker_mem* m);
GTAVI_SHARED void gtavi_worker_trailer(gtavi_worker_mem* m);

#ifdef __cplusplus
}
#endif
