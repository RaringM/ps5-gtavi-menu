// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) RaringM
#pragma once

// Teleport page: trips to a point, return to departure, saved locations, map icons, map reveal,
// timed courses. What its rows and the worker share.

#include "menu/core/worker_core.h"
#include "menu/ui/menu_catalog.h"

#include "menu/core/blob_linkage.h"
#include "menu/features/teleport/teleport_stunt_take.h"  // GTAVI_TAKE_* only: the reducer stays host only until contact qualifies

#ifdef __cplusplus
extern "C" {
#endif

// ==== teleport ====

// --- Stunt Take: timing a vehicle's flight. ---
// States are GTAVI_TAKE_* (teleport_stunt_take.h; append-only, fixed values). This build has no
// reliable reading of whether the wheels touch the ground, so every take reports
// GTAVI_TAKE_UNAVAILABLE with the reason and arming is refused.
typedef struct {
  int32_t state;  // GTAVI_TAKE_*
  uint32_t take_id;
  uint64_t model;        // the armed vehicle's model (0 = none)
  int32_t same_vehicle;  // 1 = the player is still in the armed vehicle
  uint32_t started_ms, airborne_ms, landed_ms, duration_ms;
  const char* reason;  // static text: why CANCELLED / UNAVAILABLE / the last refused arm
} gtavi_take_status;
int gtavi_take_arm(void* user);  // 1 = armed; 0 = refused (gtavi_take_get's reason says why)
void gtavi_take_get(void* user, gtavi_take_status* out);

// Teleport state / results.
#define GTAVI_TP_IDLE 0
#define GTAVI_TP_STARTED 1
#define GTAVI_TP_POLLING 2
#define GTAVI_TP_R_NONE 0
#define GTAVI_TP_R_DONE 1
#define GTAVI_TP_R_NO_WAYPOINT 2
#define GTAVI_TP_R_REFUSED 3
#define GTAVI_TP_R_TIMEOUT 4
#define GTAVI_TP_R_NOT_READY 5
#define GTAVI_TP_R_STOPPED 6
#define GTAVI_TP_TIMEOUT_FRAMES 600u
#define GTAVI_TP_PLACED_M 5.0f  // this near the target, a trip cut short had placed the player
#define GTAVI_TP_R_BAD_LOCATION 7
#define GTAVI_TP_KIND_WAYPOINT 0
#define GTAVI_TP_KIND_LOCATION 1
#define GTAVI_TP_KIND_SAVED 2      // tp_location indexes prefs.locations
#define GTAVI_TP_KIND_COORD 3      // tp_coord (a catalog place)
#define GTAVI_TP_KIND_OBJECTIVE 4  // the active objective blip (blip pool + GET_BLIP_COORDS)
#define GTAVI_TP_R_NO_OBJECTIVE 8  // no objective blip with a position (the row explains)
// Screen fade around a trip (fade_enabled; diagnostic builds only): black before START, back after
// arrival. A fade is a key in the game's shared, counted fade table. Ours is (home script id,
// GTAVI_FADE_ID), so both calls must be made as the home script. Every way out of a trip calls the
// fade-in, which does nothing when our key is absent.
#define GTAVI_TP_FADING 3          // our fade-out is running; START waits for the black screen
#define GTAVI_TP_R_FADE 9          // the screen did not go black in time: nothing moved
#define GTAVI_TP_R_SCREEN_BUSY 10  // the screen was not faded in (a game fade): nothing sent
#define GTAVI_FADE_ID 0x6d656e75u  // our key's id ("menu"); never 0 (the engine's own owner)
#define GTAVI_FADE_MS 500          // the stock modal duration, both ways
#define GTAVI_FADE_CURVE 21        // the curve index stock passes; an index into an unchecked table
#define GTAVI_FADE_OUT_FRAMES 45u  // frames to wait for the black screen before giving up
#define GTAVI_FADE_SETTLE_FRAMES 10u  // frames after arrival before the fade-in starts
#define GTAVI_FADE_WATCH_FRAMES 60u   // frames to see the screen come back after the fade-in
enum { GTAVI_FD_IDLE = 0, GTAVI_FD_SETTLE, GTAVI_FD_RETURN };
// Which trips fade: only those whose destination still has to load. At the request the player's
// position is read once and the ground at the target is probed once; the probe uses its own
// outputs, so the trip itself is not affected. No ground found means "unknown", and unknown fades:
// that is always so over water and wherever there is no collision. A position that cannot be read
// fades too. A hop shorter than GTAVI_TP_FADE_NEAR_M never fades; that distance is a guess, not a
// measurement.
#define GTAVI_TP_FADE_NEAR_M 50.0f
enum {
  GTAVI_TP_FW_NONE = 0,     // no trip has asked yet
  GTAVI_TP_FW_UNUSABLE,     // the fade is not usable (the default build): no fade, nothing read
  GTAVI_TP_FW_NEAR,         // within GTAVI_TP_FADE_NEAR_M: no fade
  GTAVI_TP_FW_LOADED,       // the probe hit ground at the target: no fade
  GTAVI_TP_FW_FADE,         // farther, and the probe missed: fade
  GTAVI_TP_FW_NO_POSITION,  // the player's position did not read: fade
};
enum {
  GTAVI_FD_R_NONE = 0,
  GTAVI_FD_R_BACK,        // the fade-in ran and the screen read fading in or faded in
  GTAVI_FD_R_UNVERIFIED,  // the fade-in ran; the screen never read back in the window
  GTAVI_FD_R_REHOMED,     // the home thread changed: its end already released our key
};
#define GTAVI_TP_KIND_RETURN 5  // Return to Departure: ret_xyz / ret_heading
// Return to Departure: a one-shot back to where the last resolved trip started.
#define GTAVI_RET_R_NONE 0
#define GTAVI_RET_R_PENDING 1   // requested or running
#define GTAVI_RET_R_DONE 2      // the trip resolved: back at the departure
#define GTAVI_RET_R_FAILED 3    // the return failed or retirement ended it (the point is kept)
#define GTAVI_RET_R_NO_POINT 4  // nothing to return to (or it belonged to another character)
#define GTAVI_RET_R_STOPPED 5   // the player stopped the trip, keeping the return point
void gtavi_feature_return_departure(int row, int32_t value, void* user);
const char* gtavi_need_return(void* user);  // NULL when Return to Departure can run now
void gtavi_return_op(const gtavi_menu_item* it, gtavi_op_state* out, void* user);
// The current return point, if any, for the current actor: 1 with xyz, heading (radians) and the
// GTAVI_TP_KIND_* of the trip that set it (Places, Stunt Spots and Map Icons are all _COORD);
// 0 when there is none. Any out pointer may be NULL.
int gtavi_return_point(void* user, float xyz[3], float* heading, uint32_t* source);
typedef struct {
  uint64_t base;
  uint64_t gen;
  uint32_t stride;
  uint32_t count;
  uint32_t mask;
} gtavi_blip_pool;

enum { GTAVI_BLIP_POOL_SHOWN = -1 };
// A usable blip-pool header (1), unavailable (0), or the optional catalog is already shown.
GTAVI_SHARED int gtavi_blip_pool_read(gtavi_worker_mem* m, const gtavi_catalog* catalog,
                                     gtavi_blip_pool* out);
// Teleport to Objective: the walk, its row availability ("No objective") and the action.
void gtavi_feature_teleport_objective(int row, int32_t value, void* user);
const char* gtavi_need_objective(void* user);
int gtavi_objective_find(gtavi_worker_mem* m, float out[3]);  // 1 = found (out = its position)
// A waiting or active trip owns its destination until completion or cancellation.
GTAVI_SHARED const char* gtavi_trip_busy(void* user);
GTAVI_SHARED const char* gtavi_trip_entry_busy(const gtavi_catalog_entry* e, void* user);
// Returns 1 only if this destination was accepted. With an explicit height, the trip starts
// GTAVI_TP_LIFT above z. On foot the game looks for ground from higher still and can choose
// a low roof or an awning.
#define GTAVI_TP_LIFT 1.0f
int gtavi_teleport_to_coord(gtavi_worker_mem* m, float x, float y, float z);
// The teleport request waiting (0 = none) and its GTAVI_TP_KIND_*.
GTAVI_SHARED int32_t gtavi_teleport_request(const void* user);
GTAVI_SHARED int32_t gtavi_teleport_kind(const void* user);
// The bounds a coordinate teleport accepts: a target on or past them is refused.
#define GTAVI_TP_XY_LIMIT 32768.0f
#define GTAVI_TP_Z_LIMIT 2700.0f
// A typed position: "x y z" or "x, y, z" as plain decimals (a leading minus, no exponent), with
// spaces or one comma between the numbers. The height may be left out: the arrival then probes the
// ground as a map icon without a height does. GTAVI_COORD_TEXT is the caller's buffer size; a text
// that fills it is refused as too long, since it may have been cut.
#define GTAVI_COORD_TEXT 48
enum {
  GTAVI_COORD_XYZ = 0,  // out holds x, y, z
  GTAVI_COORD_XY,       // out holds x, y and 0: no height was typed
  GTAVI_COORD_EMPTY,    // nothing typed
  GTAVI_COORD_BAD,      // not two or three numbers
  GTAVI_COORD_RANGE,    // a number outside the bounds above
  GTAVI_COORD_LONG,     // too long to be read whole
};
// `out` is written only for GTAVI_COORD_XYZ and GTAVI_COORD_XY.
int gtavi_coord_parse(const char* text, float out[3]);
// Returns the parse result, not admission. A valid position requests a trip only when idle.
int gtavi_teleport_to_typed(gtavi_worker_mem* m, const char* text);
void gtavi_feature_teleport_waypoint(int row, int32_t value, void* user);

// Named teleport locations, defined next to their menu rows (teleport_pages.c): row i of the
// Locations page teleports to gtavi_teleport_locations[i]. Bound weakly, like the weather table:
// a menu without them links and the action reports GTAVI_TP_R_BAD_LOCATION.
typedef struct {
  float x, y, z;  // authored landmark position (game units)
} gtavi_teleport_location;
extern const gtavi_teleport_location gtavi_teleport_locations[];
extern const int32_t gtavi_teleport_location_count;
void gtavi_feature_teleport_location(int row, int32_t value, void* user);
#define GTAVI_TP_SKY 1000.0f      // a ground probe from here finds the top surface
#define GTAVI_TP_GAME_REACH 1.0f  // the game's own ground check for a vehicle, up and down
#define GTAVI_TP_SETTLE_MS 1000   // game time a vehicle gets to come down by itself after a trip
#define GTAVI_TP_STILL 0.05f      // moved less than this on every axis: it did not come down
#define GTAVI_TP_GAP_MIN 0.25f    // less than this under the wheels: it stands
#define GTAVI_TP_SETTLE_MAX 8.0f  // more than this under a known height: the height was meant
#define GTAVI_TP_NEAR 5.0f        // farther from its target than this, a vehicle did not arrive
#define GTAVI_TP_UP_METRES 30.0f
#define GTAVI_TP_UP_SMALL_METRES 10.0f  // survivable fall (30 m judged lethal)
// value: the row's number, as far as gtavi_step_metres (ui/menu_format.h) says.
void gtavi_feature_teleport_up_by(int row, int32_t value, void* user);
void gtavi_feature_teleport_forward(int row, int32_t value, void* user);
const char* gtavi_need_waypoint(void* user);  // "No waypoint set" unless one is set
GTAVI_SHARED void gtavi_teleport_drop(gtavi_worker_mem* m);
GTAVI_SHARED gtavi_job_phase gtavi_teleport_job_state(const gtavi_worker_mem* m);
GTAVI_SHARED void gtavi_teleport_job_stop(gtavi_worker_mem* m);
GTAVI_SHARED void gtavi_teleport_drop_up(gtavi_worker_mem* m);
GTAVI_SHARED void gtavi_worker_fade(gtavi_worker_mem* m);
GTAVI_SHARED void gtavi_worker_objective_sample(gtavi_worker_mem* m);
GTAVI_SHARED void gtavi_worker_teleport(gtavi_worker_mem* m);
GTAVI_SHARED void gtavi_worker_teleport_up(gtavi_worker_mem* m);

// ==== locations ====

// Saved locations (Teleport > Saved Locations; persisted through the prefs block).
#define GTAVI_LOC_R_NONE 0
#define GTAVI_LOC_R_SAVED 1
#define GTAVI_LOC_R_FULL 2       // GTAVI_PREFS_LOCATIONS already saved
#define GTAVI_LOC_R_NOT_READY 3  // no player / position
#define GTAVI_LOC_R_DELETED 4
#define GTAVI_LOC_R_RENAMED 5    // loc_rename_index says which
#define GTAVI_LOC_R_BUSY 6       // refused: another request naming a row by index is waiting
#define GTAVI_LOC_R_BOUNDS 7
#define GTAVI_LOC_NAME_NONE 0    // unnamed (no street, no catalog entry)
#define GTAVI_LOC_NAME_STREET 1  // the game's street name at the spot
#define GTAVI_LOC_NAME_PLACE 2   // the nearest Places catalog entry
void gtavi_feature_save_location(int row, int32_t value, void* user);
// Saved location `index`: option 0 teleports there, option 1 deletes it.
void gtavi_saved_location_act(int32_t index, int32_t option, void* user);
int gtavi_status_save_location(void* user);
GTAVI_SHARED void gtavi_location_write_status(gtavi_op_state* out, void* user);
// Rename saved location `index` to `text`, cleaned by gtavi_prefs_name_copy. Afterwards its name
// counts as typed by the player (kind LOCATION, source USER, no key). 1 = queued; 0 = refused:
// unloading, no such location, nothing left after cleaning, or a save, delete or rename still
// waiting. The result is GTAVI_LOC_R_RENAMED with the toast "Location renamed".
int gtavi_location_rename(void* user, int32_t index, const char* text);
// The name a saved location shows. A stunt spot saved before the game's name for it was read is
// stored under the catalog's code and shows the game's name once there is one. Any other name, a
// typed one above all, shows as stored.
GTAVI_SHARED const char* gtavi_location_text(const gtavi_worker_mem* m, const gtavi_prefs_name* n);
// Save a given spot (a Places entry, a map icon, a stunt spot) as a saved location: position in
// game units, heading in radians.
//
// The name is `text`, cleaned by gtavi_prefs_name_copy. `name_src` says where it comes from
// (GTAVI_PREFS_SRC_PLACE or _LABEL with the key `name_hash`, or _NONE with key 0 for the menu's own
// text, e.g. a map icon's style name). NULL, or text that is empty after cleaning, is named as Save
// Current Location names it (street, else the nearest place).
//
// 1 = queued; 0 = refused: unloading, another source, invalid coordinates or ones the file cannot
// hold, or a save, delete or rename still waiting. The result is GTAVI_LOC_R_SAVED / _FULL, as for
// a save.
int gtavi_location_save_at(void* user, float x, float y, float z, float heading, uint32_t name_src,
                           uint32_t name_hash, const char* text);
// Match the pending or last catalog save, not a subsequent Save Current Location.
GTAVI_SHARED int gtavi_location_at_matches(const void* user, uint32_t source, const float p[3]);
// What the pages read of the list's requests: gtavi_locations_waiting is 1 when one of the
// GTAVI_LOC_WAIT_* requests in `which` waits; the last GTAVI_LOC_R_*, the tick it was set, and the
// location the last rename went to.
#define GTAVI_LOC_WAIT_SAVE 1u
#define GTAVI_LOC_WAIT_DELETE 2u
#define GTAVI_LOC_WAIT_RENAME 4u
#define GTAVI_LOC_WAIT_AT 8u  // a save of a given spot (gtavi_location_save_at)
GTAVI_SHARED int gtavi_locations_waiting(const void* user, uint32_t which);
GTAVI_SHARED int32_t gtavi_locations_result(const void* user);
GTAVI_SHARED uint32_t gtavi_locations_result_tick(const void* user);
GTAVI_SHARED int32_t gtavi_locations_renamed_index(const void* user);
GTAVI_SHARED int gtavi_location_take_shift(uint32_t index);
#define GTAVI_UI_XYZ_FRESH 30u  // ticks a player position read stays usable (two samples)
// Area name for the info readout: the nearest area label to (x, y) in catalog_areas.c, generated
// from the game's minimap labels. It is the game's text, else the table's own; NULL when the
// position is not finite. z is ignored, because the table's heights are those of the labels, not of
// the ground. The text is valid until the next text lookup: copy it at once. Game thread only (the
// text lookup is an engine call).
const char* gtavi_worker_area_name(gtavi_worker_mem* m, float x, float y, float z);
// Map card: game label only, without changing the player's area observation.
GTAVI_SHARED const char* gtavi_map_area_label(gtavi_worker_mem* m, float x, float y);
GTAVI_SHARED void gtavi_locations_drop(gtavi_worker_mem* m);
GTAVI_SHARED void gtavi_worker_locations(gtavi_worker_mem* m);
GTAVI_SHARED void gtavi_worker_player_xyz(gtavi_worker_mem* m, const uint64_t h[2]);

// ==== map ====

// Teleport > Map Icons: table capacity and the telemetry of unnamed styles.
#define GTAVI_MAP_ICONS_MAX 64          // entries listed (the nearest first in each category)
#define GTAVI_MAP_ICON_CATS 9           // GTAVI_ICON_CAT_* (Other last)
#define GTAVI_MAP_ICON_LABEL_CAP 32     // fallback label bytes including NUL
#define GTAVI_MAP_ICON_STRINGS (GTAVI_MAP_ICONS_MAX * GTAVI_MAP_ICON_LABEL_CAP)  // fallback label bytes
#define GTAVI_MAP_ICON_META 10          // "12.3 km" plus NUL
#define GTAVI_MAP_ICONS_PERIOD 30u      // frames between refreshes while the row is drawn
#define GTAVI_OBJECTIVE_SCAN_MAX 4096u  // pool slots walked at most (the pool reports its count)
#define GTAVI_OBJECTIVE_STYLES_MAX 16u  // a longer style list is treated as unreadable
// Teleport > Map Icons: a runtime catalog of the blips on the map (read-only pool walk). Each entry
// teleports through gtavi_teleport_to_coord to where the blip was at the refresh; a blip without a
// height (z <= 1) gets the waypoint's ground probe. The row's availability hook asks for refreshes
// while it is drawn ("No map icons" when the last walk found none).
extern gtavi_catalog gtavi_map_icon_catalog;
// The position of a Map Icons entry from the current table (e from gtavi_map_icon_catalog). 1 =
// written; 0 = not a current entry, or a 2-D blip (no height: only a teleport's ground probe could
// place it). Map icon names are the menu's own style names, not game labels: save them with
// gtavi_location_save_at(..., GTAVI_PREFS_SRC_NONE, 0, text).
int gtavi_map_icon_xyz(const gtavi_catalog_entry* e, float out[3]);
// The same for a ride: x, y always, z = the height or NaN for a 2-D blip (a chauffeur destination
// with a NaN height drives at the car's own: gtavi_chauffeur_request_to). 0 = not a current entry.
// Not for saved places: their teleport has no ground probe.
int gtavi_map_icon_xy(const gtavi_catalog_entry* e, float out[3]);
const char* gtavi_need_map_icons(void* user);
int gtavi_map_icons_refresh(gtavi_worker_mem* m);  // 1 = a table was published
// Style categories, in the browser's order (a blip takes the lowest one among its styles).
#define GTAVI_ICON_CAT_MISSION 0
#define GTAVI_ICON_CAT_HOME 1
#define GTAVI_ICON_CAT_STORE 2
#define GTAVI_ICON_CAT_ACTIVITY 3
#define GTAVI_ICON_CAT_VEHICLE 4
#define GTAVI_ICON_CAT_PICKUP 5
#define GTAVI_ICON_CAT_PEOPLE 6
#define GTAVI_ICON_CAT_POLICE 7
#define GTAVI_ICON_CAT_OTHER 8
#define GTAVI_ICON_CAT_MOD 0xfe   // a modifier (vehicle status, lock, tooltip): never a category
#define GTAVI_ICON_CAT_SKIP 0xff  // the player's own blip and its status rings: not listed
// World > Map Reveal > Reveal at Waypoint: discovers the one Story map region at the waypoint, as
// the game does it.
//
// The game's "is it revealed" check is read first. It answers true for a revealed region, but also
// for a missing group, an empty table or a point outside every region, so on true nothing is sent
// (ALREADY, worded as either). After the one send it is read every frame for
// GTAVI_MAP_CONFIRM_FRAMES: true is REVEALED, else UNCONFIRMED, with no retry and no reset.
//
// The game saves this state, so the reveal stays in later saves and one region cannot be undone. A
// script of the game reads discovery as a condition, so this may affect progression.
enum {
  GTAVI_MAP_R_NONE = 0,
  GTAVI_MAP_R_SENT,         // PENDING: sent; reading it committed
  GTAVI_MAP_R_REVEALED,     // the observer read false before and true after
  GTAVI_MAP_R_ALREADY,      // the observer read true first: nothing sent
  GTAVI_MAP_R_UNCONFIRMED,  // sent; never read committed in the window
  GTAVI_MAP_R_NO_POINT,     // no waypoint, or its place could not be read
  GTAVI_MAP_R_NOT_READY,    // the map is not initialized
  GTAVI_MAP_R_STOPPED,      // stopped while queued, before the reveal was sent
  GTAVI_MAP_R_CHANGED,      // the character it was asked as is gone or unread: nothing sent
};
#define GTAVI_MAP_CONFIRM_FRAMES 150u
// Reveal by Sweep: reveals the Story map group point by point, on a square grid
// GTAVI_MAP_SWEEP_STEP m apart over +-GTAVI_MAP_SWEEP_HALF m, a few points per frame. (On group 0
// the calls most likely write nothing.)
//
// Each point is checked first, and only one that reads false (a region of the map, not revealed) is
// sent, once. After GTAVI_MAP_SWEEP_SETTLE frames the sent points are read again: count = those
// that now read revealed, total = those sent. A region that the grid steps over or that lies
// outside it has a point of its own (generated/map_sweep_gaps.h), sent after the grid. The counts
// are points, not regions: several points can share one. Stop ends the sending; what was sent is
// still read again. It stays in later saves, with no undo.
#define GTAVI_MAP_SWEEP_HALF 8000.0f
#define GTAVI_MAP_SWEEP_STEP 200.0f
#define GTAVI_MAP_SWEEP_PER_FRAME 32u
#define GTAVI_MAP_SWEEP_SETTLE 90u
enum {
  GTAVI_MAP_SW_R_NONE = 0,
  GTAVI_MAP_SW_R_DONE,     // swept; count of total read revealed (0 sent: nothing to reveal)
  GTAVI_MAP_SW_R_PARTIAL,  // swept; some sent points never read revealed
  GTAVI_MAP_SW_R_STOPPED,  // Stop: what was sent was re-read
  GTAVI_MAP_SW_R_LOST,     // the map went away mid-sweep
  GTAVI_MAP_SW_R_NOT_READY,
  GTAVI_MAP_SW_R_CHANGED,  // another character (a switch, a load) or none read: nothing more sent
};
int gtavi_map_sweep(void* user);       // 1 = queued
int gtavi_map_sweep_stop(void* user);  // 1 = stop asked
GTAVI_SHARED void gtavi_map_sweep_release(gtavi_worker_mem* m);
static inline gtavi_job_phase gtavi_map_sweep_job_state(const gtavi_worker_mem* m) {
  if (m->msw_state == 1 && m->msw_req >= 0) {
    return GTAVI_JOB_RUNNING;
  }
  if (m->msw_state) {
    return GTAVI_JOB_SETTLING;
  }
  return m->msw_req == 1 ? GTAVI_JOB_WAITING : GTAVI_JOB_IDLE;
}
const char* gtavi_map_sweep_unavailable(void* user);
void gtavi_map_sweep_op(const gtavi_menu_item* it, gtavi_op_state* out, void* user);
int gtavi_map_reveal(void* user);  // 1 = queued
const char* gtavi_map_reveal_unavailable(void* user);
void gtavi_map_reveal_op(void* user, gtavi_op_state* out);
GTAVI_SHARED void gtavi_map_drop_pending(gtavi_worker_mem* m);
GTAVI_SHARED void gtavi_worker_map(gtavi_worker_mem* m);
GTAVI_SHARED void gtavi_worker_map_icons(gtavi_worker_mem* m);

// ==== course ====

#define GTAVI_COURSE_RADIUS 4.0f
#define GTAVI_COURSE_JUMP_M 20.0f
#define GTAVI_COURSE_GAP_MS 250u
#define GTAVI_COURSE_TIMEOUT_MAX_MS 600000u
#define GTAVI_COURSE_NAME_BYTES 11
#define GTAVI_COURSE_IDLE 0  // never run
#define GTAVI_COURSE_RUNNING 1
#define GTAVI_COURSE_COMPLETE 2   // every checkpoint scored in order
#define GTAVI_COURSE_CANCELLED 3  // stopped from the menu or by retirement (Turn Off All leaves it)
#define GTAVI_COURSE_CHANGED 4    // the player's character changed
#define GTAVI_COURSE_TIMED_OUT 5
#define GTAVI_COURSE_LEFT 6         // moved more than GTAVI_COURSE_JUMP_M between two samples
#define GTAVI_COURSE_NO_POSITION 7  // the start could not read the player's position
#define GTAVI_COURSE_UNAVAILABLE 8  // GET_ENTITY_COORDS is not bound
#define GTAVI_COURSE_REQ_NONE 0
#define GTAVI_COURSE_REQ_START 1
#define GTAVI_COURSE_REQ_STOP 2
// Timed courses: start (1 when the definition is valid and the request was queued: count 1..16,
// timeout 1..600 s, finite points, neighbouring checkpoints more than two radii apart), stop, the
// row state, and "m:ss.t" for a time in ms.
int gtavi_course_start(void* user, const gtavi_course_def* def);
void gtavi_course_stop(const gtavi_menu_item* it, void* user);
void gtavi_course_op(const gtavi_menu_item* it, gtavi_op_state* out, void* user);
int gtavi_course_time_text(uint32_t ms, char* buf, int cap);
GTAVI_SHARED int gtavi_course_distance_text(float distance, float up, char* buf, int cap);
GTAVI_SHARED void gtavi_worker_course(gtavi_worker_mem* m);
// The course's state, read only.
GTAVI_SHARED const gtavi_course* gtavi_course_of(const void* user);

#ifdef __cplusplus
}
#endif
