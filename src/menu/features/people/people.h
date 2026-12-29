// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) RaringM
#pragma once

// People page: the people with you (called actors), Nearby People, Looked At, rides, performances
// and scenarios. What the rows and the worker share: requests, states, result codes and limits.

#include "menu/core/worker_core.h"

#include "menu/core/blob_linkage.h"

#ifdef __cplusplus
extern "C" {
#endif

// --- Nearby People and the people with you ---

#define GTAVI_NP_RADIUS_M 40.0f  // distance from the player, the height included
#define GTAVI_NP_PERIOD 30u      // ticks between scans while the list is asked for
#define GTAVI_NP_ASK_TICKS 90u   // the list counts as asked for this long after a read
#define GTAVI_NP_POOL_CAP_MAX 4096u
enum {
  GTAVI_ACTOR_REQ_NONE = 0,
  GTAVI_ACTOR_REQ_RECRUIT,
  GTAVI_ACTOR_REQ_HOLD,
  GTAVI_ACTOR_REQ_FOLLOW,
  GTAVI_ACTOR_REQ_DISMISS,
  GTAVI_ACTOR_REQ_DISMISS_ALL,
  GTAVI_ACTOR_REQ_PROTECT,
  GTAVI_ACTOR_REQ_UNPROTECT,
  GTAVI_ACTOR_REQ_BRING,
  GTAVI_ACTOR_REQ_BODYGUARD_ON,
  GTAVI_ACTOR_REQ_BODYGUARD_OFF,
  GTAVI_ACTOR_REQ_ARM,
  GTAVI_ACTOR_REQ_BOARD,
  GTAVI_ACTOR_REQ_WHEEL,
  GTAVI_ACTOR_REQ_RIDE,
  GTAVI_ACTOR_REQ_STROLL,
  GTAVI_ACTOR_REQ_LET_DRIVE,
  GTAVI_ACTOR_REQ_HEAL,
};

// The people with you, called actors: recruited from the street, or made by the menu. Someone can
// be recruited when they are human, alive, no player's ped and held by no script. The worker claims
// them as the home script's mission entity and asks them to join the player's group.
//
// A dismissed actor leaves the group, wanders off and is released, or deleted when the menu made
// them; GTAVI_ACTOR_R_LEAVING shows until that is read back. Death ends their stay, a change of
// character or retirement releases everyone, and Turn Off All releases the recruited ones only. An
// id is never used again in a session.
#define GTAVI_ACTOR_RADIUS 10.0f     // nearest: search radius around the player (metres)
#define GTAVI_ACTOR_CHECK_TICKS 15u  // liveness / identity check period
#define GTAVI_ACTOR_HOLD_MS 10000    // Hold: TASK_STAND_STILL duration, re-asserted before it ends
#define GTAVI_ACTOR_HOLD_TICKS 240u  // ... every this many ticks
#define GTAVI_ACTOR_JOIN_WINDOW_TICKS 30u  // a join must show within this many ticks
#define GTAVI_ACTOR_JOIN_STREAK_MAX 3u     // failed joins in a row before recruits pause
// Whether the group setup ran after an empty group read (ac_regroup_why).
#define GTAVI_REGROUP_NONE 0      // no empty read yet
#define GTAVI_REGROUP_CALLED 1    // the setup ran
#define GTAVI_REGROUP_OFF 2       // not in this build
#define GTAVI_REGROUP_NO_PED 3    // no player ped
#define GTAVI_REGROUP_NO_OWNER 4  // the ped has no owner component, or it names another ped
#define GTAVI_REGROUP_WAIT 5      // called less than GTAVI_ACTOR_REGROUP_GAP_TICKS ago
#define GTAVI_REGROUP_PLAY_AS 6   // Play As holds: the player's ped is a played body
#define GTAVI_REGROUP_OTHER_ID 7  // the handle the join was asked for is not the player's ped
#define GTAVI_REGROUP_NOT_LEADER 8
#define GTAVI_RG_FOLLOW_MIN_SAMPLES 6u
#define GTAVI_RG_FOLLOW_LIMIT_TICKS 3600u
#define GTAVI_ACTOR_JOIN_PAUSE_TICKS 600u  // ... for this long (a press then says why)
#define GTAVI_ACTOR_ARM_WAIT_TICKS 90u     // Give Pistol: ticks to see the loadout on them
#define GTAVI_ACTOR_REJOIN_MAX 3u          // automatic rejoins per stray (then Follow by hand)
#define GTAVI_ACTOR_REJOIN_TICKS 120u      // ... at most one per this many ticks
// ... and only within GTAVI_ACTOR_JOIN_RANGE_M: the game keeps no member farther from the leader
// than GTAVI_PED_GROUP_SEPARATION_M, and every join tried from beyond it failed. The margin allows
// for the player walking away meanwhile. From farther, Bring To Me is the way back.
#define GTAVI_ACTOR_JOIN_RANGE_M 25.0f
// Keep Up: a follower on foot farther away than this from a player on foot is placed as Bring To Me
// does, and joins again if strayed. Never while they hold, board, drive, leave, walk somewhere or
// attack, or this soon after the last time.
#define GTAVI_ACTOR_KEEP_UP_M 80.0f
#define GTAVI_ACTOR_KEEP_UP_TICKS 300u
// Take the Wheel. A driver left without a task gets out, so they get a wait at the wheel, as the
// game's own scripts do (TASK_VEHICLE_TEMP_ACTION(ped, vehicle, 33, -1); what 33 and -1 mean is not
// known). Found out of the seat, they are sent back at most GTAVI_ACTOR_WHEEL_RESEATS times.
#define GTAVI_ACTOR_WHEEL_ACTION 33u
#define GTAVI_ACTOR_WHEEL_TASK 219u  // the script task that wait runs as
#define GTAVI_ACTOR_WHEEL_RESEATS 3u
enum { GTAVI_ACTOR_SRC_NEAREST = 0, GTAVI_ACTOR_SRC_AIMED };
#define GTAVI_ACTOR_SRC_PERSON 3  // a person chosen in Nearby People (gtavi_actor_recruit_person)
enum {                            // an actor's state (append-only)
  GTAVI_ACTOR_FREE = 0,
  GTAVI_ACTOR_JOINING,    // claimed and asked to join; verified next tick
  GTAVI_ACTOR_FOLLOWING,  // group member, or following directly; says nothing about motion
  GTAVI_ACTOR_HOLDING,    // Hold order (also the base state while walking or at the wheel)
  GTAVI_ACTOR_STRAYED,    // no longer a member, or the join was not confirmed; Follow tries again
  GTAVI_ACTOR_STOPPING,   // Hold waits for earlier movement to end; also shown during Stop
  // Shown for someone the menu made after a stop. A stopped order is not a stand-still task.
  GTAVI_ACTOR_STOP_INCOMPLETE,
  GTAVI_ACTOR_STOPPED,
  GTAVI_ACTOR_STROLL_STARTING,
  GTAVI_ACTOR_HOLD_UNCONFIRMED,    // the last stand-still task may still run
  GTAVI_ACTOR_FOLLOW_UNCONFIRMED,  // neither control nor membership could be read after Follow
  GTAVI_ACTOR_WHEEL_UNCONFIRMED,   // an earlier entry or wait may still be active
  // Shown only: the worker keeps these as HOLDING.
  GTAVI_ACTOR_GO_STARTING,
  GTAVI_ACTOR_WALKING,
  GTAVI_ACTOR_STROLLING,
  GTAVI_ACTOR_WHEEL_ENTERING,
  GTAVI_ACTOR_WHEEL_MISSED,
  GTAVI_ACTOR_AT_WHEEL,
  GTAVI_ACTOR_WHEEL_LEAVING,
  GTAVI_ACTOR_BOARDING,  // shown only: reading the passenger seat
  GTAVI_ACTOR_IDLE,      // no Hold or Follow asked for; an earlier movement may still be stopping
};

static inline int gtavi_actor_settled(uint32_t state) {
  return state == GTAVI_ACTOR_FOLLOWING || state == GTAVI_ACTOR_STRAYED ||
         state == GTAVI_ACTOR_HOLDING || state == GTAVI_ACTOR_IDLE;
}

enum {  // the last action's result (append-only)
  GTAVI_ACTOR_R_NONE = 0,
  GTAVI_ACTOR_R_RECRUITED,
  GTAVI_ACTOR_R_NO_ONE,  // nobody suitable nearby / not aiming at a person
  GTAVI_ACTOR_R_NOT_HUMAN,
  GTAVI_ACTOR_R_PLAYER,
  GTAVI_ACTOR_R_DEAD,
  GTAVI_ACTOR_R_TAKEN,       // already a mission entity (a story script's, or ours)
  GTAVI_ACTOR_R_FULL,        // GTAVI_ACTORS_MAX actors already
  GTAVI_ACTOR_R_UNVERIFIED,  // the claim or the group join did not show; undone
  GTAVI_ACTOR_R_HOLDING,
  GTAVI_ACTOR_R_FOLLOWING,
  GTAVI_ACTOR_R_DISMISSED,           // released, and no longer a mission entity
  GTAVI_ACTOR_R_RELEASE_UNVERIFIED,  // released, but still a mission entity on the check
  GTAVI_ACTOR_R_GONE,                // it died or disappeared (released)
  GTAVI_ACTOR_R_ALL_RELEASED,        // a character change, Turn Off All or retirement
  GTAVI_ACTOR_R_BAD_ID,              // no actor with that id
  GTAVI_ACTOR_R_SPAWNED,             // created, found, registered and given a Follow order
  GTAVI_ACTOR_R_SPAWN_MODEL,         // the requested model did not load
  GTAVI_ACTOR_R_SPAWN_ROOM,          // unused
  GTAVI_ACTOR_R_SPAWN_REFUSED,       // the creator was not asked, or gave no Task to follow
  GTAVI_ACTOR_R_SPAWN_NOT_FOUND,     // submitted, never found (a ped may still appear, unowned)
  GTAVI_ACTOR_R_DELETED,             // a spawned actor deleted and gone
  GTAVI_ACTOR_R_DELETE_UNVERIFIED,   // deleted, but still exists on the check
  GTAVI_ACTOR_R_PROTECTED,
  GTAVI_ACTOR_R_UNPROTECTED,
  GTAVI_ACTOR_R_BROUGHT,
  GTAVI_ACTOR_R_BODYGUARD_ON,
  GTAVI_ACTOR_R_BODYGUARD_OFF,
  GTAVI_ACTOR_R_ARMED,
  GTAVI_ACTOR_R_ARM_REFUSED,      // the loadout gave nothing (some peds have no inventory)
  GTAVI_ACTOR_R_LEAVING,          // a dismissal sent; its release check has not finished
  GTAVI_ACTOR_R_STRAYED,          // a following actor is no longer in the player's group
  GTAVI_ACTOR_R_BORROWED,         // unused
  GTAVI_ACTOR_R_SPAWN_AMBIGUOUS,  // unused
  GTAVI_ACTOR_R_BUSY,             // a release is still being checked: no record for another actor
  GTAVI_ACTOR_R_SPAWN_OBSERVED,   // someone matching appeared; not taken (identity unproven)
  GTAVI_ACTOR_R_BOARDING,         // Get In sent; reading the seat
  GTAVI_ACTOR_R_BOARDED,          // the seat's occupant reads as them
  GTAVI_ACTOR_R_NOT_IN_VEHICLE,   // the player is on foot
  GTAVI_ACTOR_R_VEHICLE_CHANGED,  // not the vehicle the press was for: nothing sent
  GTAVI_ACTOR_R_NO_SEAT,          // no passenger seat reads empty (or every one is reserved)
  GTAVI_ACTOR_R_SEAT_TAKEN,       // someone else took the seat first
  GTAVI_ACTOR_R_NOT_BOARDED,      // they never showed in the seat
  GTAVI_ACTOR_R_SPAWN_TOKEN,  // the creator's type is not confirmed for this build: nothing created
  GTAVI_ACTOR_R_SPAWN_NO_IDENTITY,  // the creator finished without an identity (someone may exist)
  GTAVI_ACTOR_R_PLAYED,             // refused: you are playing as them (Play As)
  GTAVI_ACTOR_R_NO_CAR,             // Take the Wheel: no vehicle in use and no last vehicle near
  GTAVI_ACTOR_R_YOU_DRIVE,          // Take the Wheel: you are in the driver's seat
  GTAVI_ACTOR_R_DRIVER_SEAT,        // Take the Wheel: someone else is in the driver's seat
  GTAVI_ACTOR_R_OCCUPIED,           // refused: driving you (Chauffeur) or attacking; nothing sent
  GTAVI_ACTOR_R_NONE_NEAR,  // Recruit Nearest: no ped within GTAVI_ACTOR_RADIUS (pool reading)
  GTAVI_ACTOR_R_ONLY_OURS,  // Recruit Nearest: everyone in range is already one of yours
  GTAVI_ACTOR_R_ARM_UNCONFIRMED,   // the loadout was given; it never read on them in the window
  GTAVI_ACTOR_R_JOINS_FAILING,     // GTAVI_ACTOR_JOIN_STREAK_MAX joins failed in a row: a pause
  GTAVI_ACTOR_R_REJOIN_FAILED,     // Follow / a rejoin did not show: kept, not following
  GTAVI_ACTOR_R_ARMING,            // Give Pistol sent; reading it on them
  GTAVI_ACTOR_R_TOO_FAR,           // Follow did not show and they are beyond the rejoin range
  GTAVI_ACTOR_R_NO_GROUP,          // the game gives the player no group: no join was sent
  GTAVI_ACTOR_R_RIDE_SEATING,      // Ride With Them: the seat call ran; reading it back
  GTAVI_ACTOR_R_RIDING,            // Ride With Them: the seat reads the player
  GTAVI_ACTOR_R_RIDE_NO_DRIVER,    // Ride With Them: they do not read at the wheel of their car
  GTAVI_ACTOR_R_RIDE_FAR,          // Ride With Them: their car is beyond GTAVI_CH_WHEEL_NEAR_M
  GTAVI_ACTOR_R_RIDE_FAILED,       // Ride With Them: the seat never read the player
  GTAVI_ACTOR_R_STROLLING,         // Stroll: out of the group, the stock wander sent
  GTAVI_ACTOR_R_NOT_ON_FOOT,       // Stroll: refused while they sit in a vehicle
  GTAVI_ACTOR_R_STROLL_STARTING,   // Stroll: the wander sent; reading task 252 active
  GTAVI_ACTOR_R_LET_LEAVING,       // Let Me Drive: the stock leave sent; reading the seat
  GTAVI_ACTOR_R_STAYED_SEATED,     // Let Me Drive: still in seat -1 after the window
  GTAVI_ACTOR_R_NOT_SEATED,        // Let Me Drive: not in the driver's seat when asked
  GTAVI_ACTOR_R_STROLL_NOT_TAKEN,  // Stroll: task 252 never read active (they hold again)
  GTAVI_ACTOR_R_KEPT_UP,           // Keep Up: brought back from far away (rejoining if strayed)
  GTAVI_ACTOR_R_CALL_LEAVING,  // Call Back from the wheel: the stock leave sent; reading the seat
  GTAVI_ACTOR_R_REFUSED,       // an Everyone order: that actor's own request refused it
  GTAVI_ACTOR_R_HEALED,        // Heal: their health reads full after the call
  GTAVI_ACTOR_R_HEALTH_FULL,   // Heal: already full, nothing sent
  GTAVI_ACTOR_R_HEAL_UNSEEN,   // Heal: sent, but their health did not read full
  GTAVI_ACTOR_R_KIT_MISSING,   // Give Weapons: sent; the kit's first weapon never read on them
  GTAVI_ACTOR_R_RECRUIT_FAR,   // refused: farther than GTAVI_ACTOR_JOIN_RANGE_M
  GTAVI_ACTOR_R_LEADS_GROUP,   // refused: they lead a group that has a follower
  GTAVI_ACTOR_R_RG_WANTED,
  GTAVI_ACTOR_R_RG_NOT_READY,
  GTAVI_ACTOR_R_RG_NOT_RESTORED,
  GTAVI_ACTOR_R_RG_CHECKING,
  GTAVI_ACTOR_R_RG_RELEASING,
  GTAVI_ACTOR_R_RG_RELEASED,
  GTAVI_ACTOR_R_RG_RELEASE_UNRESOLVED,
  GTAVI_ACTOR_R_SPAWN_STOPPED,    // no actor was admitted to the group
  GTAVI_ACTOR_R_RECRUIT_STOPPED,  // no recruit order was sent
  GTAVI_ACTOR_R_SPAWNED_HOLDING,  // created, found, registered and holding position
  GTAVI_ACTOR_R_STOPPING,
  GTAVI_ACTOR_R_STOP_INCOMPLETE,
  GTAVI_ACTOR_R_HOLD_REFUSED,
  GTAVI_ACTOR_R_ORDER_UNVERIFIED,
  GTAVI_ACTOR_R_HOLD_FIRST,
  GTAVI_ACTOR_R_NO_COPY_MODEL,
  GTAVI_ACTOR_R_SPAWN_LOAD_REFUSED,
  GTAVI_ACTOR_R_LEAVE_UNCERTAIN,
  GTAVI_ACTOR_R_UPKEEP_RESUMED,
  GTAVI_ACTOR_R_SEAT_UNCONFIRMED,
  GTAVI_ACTOR_R_NO_POSITION,      // the player could not be read
  GTAVI_ACTOR_R_LEADER_REPLACED,  // a new ped under the handle they joined: upkeep ends until
                                  // Follow
  GTAVI_ACTOR_R_ON_ROSTER,
  GTAVI_ACTOR_R_RIDE_UNCONFIRMED,
  GTAVI_ACTOR_R_AWAITED,      // Dismiss or Bodyguard refused: Play As may still switch to them
  GTAVI_ACTOR_R_AREA_UNREAD,  // no ped pool reading, who is near is unknown
};
typedef struct {
  uint32_t id;     // session serial (1, 2, ...)
  uint32_t state;  // GTAVI_ACTOR_*
  uint64_t model;  // the ped's model id
  float distance;  // metres from the player at the last check (-1 = unknown)
  uint32_t recruited_tick;
  uint32_t spawned;       // 1 = created by the menu (dismissing deletes them), 0 = recruited
  uint32_t protected_on;  // 1 = Protect is on (they cannot be hurt)
  uint32_t bodyguard;     // 1 = fights for you
  uint32_t armed;         // 1 = armed by the menu
  uint32_t played;        // 1 = you are playing as them (Play As): no upkeep, no release
  uint32_t at_wheel;      // Take the Wheel intent, including entry; state distinguishes seating
  uint32_t ride_state;    // GTAVI_CH_S_* for this driver only
  uint8_t far;            // STRAYED and beyond GTAVI_ACTOR_JOIN_RANGE_M: Bring to Me, not Follow
  uint8_t keep_up;        // enabled and not paused for this person
  uint32_t animal;        // 1 = an animal companion (Attack is the animal charge: "Sic 'Em")

  uint8_t group_member;     // FOLLOWING establishes membership only without the direct-task option
  uint8_t resume_follow;    // retained group member whose automatic rejoins were turned off
  uint16_t regroup_prompt;  // recovery check during a join, or a replaced leader needing Follow Me
} gtavi_actor_info;
int gtavi_actor_list(const void* user, gtavi_actor_info* out,
                     int max);                            // live actors, recruit order
const char* gtavi_actor_recruit_unavailable(void* user);  // NULL when a recruit can start
// Recruit the person `np_id` names in Nearby People, checked again first. 1 when queued; the
// outcome is in gtavi_actor_recruit_op.
int gtavi_actor_recruit_person(void* user, uint32_t np_id);
int gtavi_actor_recruit_person_ref(void* user, const gtavi_person_ref* ref);
enum {                           // gtavi_np_info.flags / gtavi_np_entry.flags
  GTAVI_NP_F_HUMAN = 1u,         // IS_PED_HUMAN
  GTAVI_NP_F_DEAD = 2u,          // dead or dying
  GTAVI_NP_F_SCRIPT = 4u,        // held by the game or by the menu
  GTAVI_NP_F_VEHICLE = 8u,       // not on foot
  GTAVI_NP_F_ACTOR = 16u,        // one of the menu's actors (People list)
  GTAVI_NP_F_UNCONFIRMED = 32u,  // Looked At only: held or behind a closer surface (not actionable)
  GTAVI_NP_F_STORY = 64u,        // with SCRIPT: a script owns the ped (it has a script extension)
};
typedef struct {
  uint32_t id;
  uint32_t flags;  // GTAVI_NP_F_*
  uint64_t model;
  float distance;  // metres at the last scan
} gtavi_np_info;
int gtavi_nearby_people(void* user, gtavi_np_info* out, int max);
int gtavi_nearby_person(void* user, uint32_t id, gtavi_np_info* out);  // 1 when listed
int gtavi_person_ref_from_nearby(const void* user, uint32_t id, gtavi_person_ref* out);
int gtavi_person_ref_from_pick(const void* user, gtavi_person_ref* out);
int gtavi_person_lookup(void* user, const gtavi_person_ref* ref, gtavi_np_info* out);
const char* gtavi_nearby_people_unavailable(void* user);
int gtavi_actor_recruit(void* user, int source);  // 1 = accepted (runs next tick)
const char* gtavi_actor_order_unavailable(void* user);
int gtavi_actor_hold(void* user, uint32_t id);
int gtavi_actor_follow(void* user, uint32_t id);
#define PEOPLE_ROW_ID GTAVI_ID_RANGE(0x00b10000u, 0x00b1ffffu, "a person, by actor id")
#define GTAVI_ACTOR_FOLLOW_ID 0x0b18u
// Follow Me for one person: a new join, or `resume` when their automatic rejoins were turned off.
int gtavi_actor_retry_follow(void* user, uint32_t id, int resume);
int gtavi_actor_dismiss(void* user, uint32_t id);
void gtavi_actor_dismiss_all(void* user);
// An order (GTAVI_ACTOR_REQ_*) for everyone with you at the press but the one you play as, one a
// tick through each one's own request. Someone who left meanwhile counts as failed. 1 when
// accepted: one at a time, and only with somebody there.
#define GTAVI_AC_ALL_IDLE 0u
#define GTAVI_AC_ALL_RUNNING 1u
#define GTAVI_AC_ALL_FINISHED 2u
#define GTAVI_AC_ALL_CANCELLED 3u
int gtavi_actor_all(void* user, int32_t req);

// One line of a table that turns an order's result code into what its row says.
typedef struct {
  int32_t r;       // the result code of that order (GTAVI_*_R_*)
  int32_t status;  // GTAVI_STATUS_*
  const char* text;
} gtavi_people_result;

// What the menu says for a GTAVI_ACTOR_R_* result. Its status goes in *status.
const char* gtavi_actor_result_text(int32_t r, int32_t* status);
void gtavi_actor_all_cancel(void* user);
// Protect: they cannot be hurt. Checked and set again while on.
int gtavi_actor_protect(void* user, uint32_t id, int on);
// Heal to full health; never revives. HEALED only when their health then reads full.
int gtavi_actor_heal(void* user, uint32_t id);
// Move them GTAVI_ACTOR_BRING_M ahead of the player.
int gtavi_actor_bring(void* user, uint32_t id);
// Get In: send them to a passenger seat, of the vehicle the menu showed, that reads empty and that
// nobody else of ours is boarding. The seat number is always given: the game's "any passenger" (-2)
// always reads empty. BOARDED only when that seat of that vehicle reads them.
int gtavi_actor_board(void* user, uint32_t id);
const char* gtavi_actor_board_unavailable(void* user);
#define GTAVI_ACTOR_BOARD_TICKS 750u  // the task's own 20 s, and the walk
#define GTAVI_ACTOR_BOARD_SEATS 15    // seats 0 to 14, what the seat reader can tell apart
#define GTAVI_ACTOR_BRING_M 2.0f
// Bodyguard: the settings the game's scripts give a fighting ally, and the ally group, so the
// player cannot be hurt by that group while there is one. When the player is in combat and not
// wanted, an idle bodyguard is told to fight nearby enemies. Off restores accuracy, movement and
// range. Follow can still own the group and flee settings. Combat ability and some fighting
// habits stay with a recruit after dismissal (gtavi_actor_borrowed_note).
int gtavi_actor_bodyguard(void* user, uint32_t id, int on);
// Give Pistol replaces their weapons with the mission loadout. Dismissal cannot restore their kit.
int gtavi_actor_arm(void* user, uint32_t id);
// The same with another loadout of gtavi_loadouts; one outside that table is refused.
int gtavi_actor_arm_with(void* user, uint32_t id, uint32_t loadout);
void gtavi_actor_op(void* user, gtavi_op_state* out);  // the last action's outcome
void gtavi_actor_recruit_op(void* user, int32_t source, gtavi_op_state* out);
void gtavi_actor_order_op(void* user, uint32_t id, gtavi_op_state* out);
// NULL when `id` can be given a weapon or made a bodyguard, else the reason.
const char* gtavi_actor_disposable_reason(void* user, uint32_t id);
// For a recruited person, who goes back to the street: what a release does not put back. NULL for
// one the menu made, who is deleted.
const char* gtavi_actor_borrowed_note(void* user, uint32_t id);
// When a departure record is available, check it for up to GTAVI_DEPART_CHECK_TICKS. A recruit
// must lose the mission flag or disappear. A person the menu created must disappear.
// Missing confirmation leaves the result UNRESOLVED. Retirement waits while one is PENDING
// (GTAVI_HELD_ACTORS). A spawn asked for and never found is UNCLAIMED: there may be a person the
// menu did not take and will not remove.
#define GTAVI_ACTOR_DEPARTS 8u
#define GTAVI_DEPART_CHECK_TICKS 30u  // about 1 s at 30 ticks per second
enum {                                // a departure's outcome (append-only)
  GTAVI_DEPART_NONE = 0,
  GTAVI_DEPART_PENDING,     // released; not yet observed
  GTAVI_DEPART_RELEASED,    // observed no longer a mission entity, or gone (by us only if `sent`)
  GTAVI_DEPART_DELETED,     // a spawned actor observed gone
  GTAVI_DEPART_UNRESOLVED,  // still a mission entity (still existing, if deleted) after the window
  GTAVI_DEPART_LOST,        // it had disappeared already: there was nothing to release
  GTAVI_DEPART_UNCLAIMED,   // a spawn never claimed: a ped may exist, not ours to remove
};
enum {  // why it left (append-only)
  GTAVI_DEPART_WHY_DISMISSED = 1,
  GTAVI_DEPART_WHY_DISMISS_ALL,  // Dismiss All / Turn Off All
  GTAVI_DEPART_WHY_DIED,
  GTAVI_DEPART_WHY_VANISHED,         // the handle no longer resolves to the same entity
  GTAVI_DEPART_WHY_CHARACTER,        // another player character (model or handle)
  GTAVI_DEPART_WHY_MISSION,          // unused
  GTAVI_DEPART_WHY_RETIRE,           // release_all
  GTAVI_DEPART_WHY_JOIN_FAILED,      // the claim or the group join did not show
  GTAVI_DEPART_WHY_SPAWN_TIMEOUT,    // submitted, never found
  GTAVI_DEPART_WHY_SPAWN_AMBIGUOUS,  // unused
  GTAVI_DEPART_WHY_TABLE_FULL,       // found, but the table filled meanwhile: deleted
  GTAVI_DEPART_WHY_SPAWN_OBSERVED,   // a candidate passed every check: observed, not taken
};
typedef struct {
  uint32_t serial;   // the record's identity (rows key by it)
  uint32_t id;       // the actor's id (0 = a spawn that never became an actor)
  uint32_t outcome;  // GTAVI_DEPART_*
  uint32_t why;      // GTAVI_DEPART_WHY_*
  uint32_t spawned;
  uint32_t sent;  // 0 = nothing was sent to them: never "released" or "dismissed"
  uint32_t tick;
  uint64_t model;
} gtavi_actor_depart_info;
int gtavi_actor_departures(const void* user, gtavi_actor_depart_info* out,
                           int max);  // newest first
// The newest record for actor `id`: 1 with *out, 0 when it never left.
int gtavi_actor_departure_of(const void* user, uint32_t id, gtavi_actor_depart_info* out);
// The actor's handle if `id` is with you, for other features (Performances).
int gtavi_actor_handle(const void* user, uint32_t id, uint64_t h[2]);
// Take the Wheel: they get into the driver's seat of the vehicle you use or, on foot, of your last
// one within GTAVI_CH_WHEEL_NEAR_M. Refused when you or someone else sits there.
int gtavi_actor_take_wheel(void* user, uint32_t id);
const char* gtavi_actor_take_wheel_unavailable(void* user, uint32_t id);
// Ride With Them: puts the player straight into the first free passenger seat of the car this actor
// drives. Getting in by the door instead puts the player at the wheel and the driver out. Done when
// both seats read right within GTAVI_ACTOR_RIDE_TICKS.
int gtavi_actor_ride(void* user, uint32_t id);
const char* gtavi_actor_ride_unavailable(void* user, uint32_t id);
#define GTAVI_ACTOR_RIDE_TICKS 15u
#define GTAVI_CH_WHEEL_NEAR_M 30.0f
#define GTAVI_ACTOR_STROLL_TASK 252u  // the script task of TASK_WANDER_STANDARD
#define GTAVI_ACTOR_STROLL_START_FRAMES 30u
// Let Me Drive: they get out of the driver's seat and, once it reads free, join your group again.
// Still there after GTAVI_ACTOR_LEAVE_FRAMES is STAYED_SEATED. Moving over is yours to do.
#define GTAVI_ACTOR_LEAVE_FRAMES 300u
int gtavi_actor_let_me_drive(void* user, uint32_t actor_id);  // 1 = queued
const char* gtavi_actor_let_me_drive_unavailable(void* user, uint32_t actor_id);
// Stroll: they leave the group and wander until the next movement order.
int gtavi_actor_stroll(void* user, uint32_t actor_id);  // 1 = queued
const char* gtavi_actor_stroll_unavailable(void* user, uint32_t actor_id);
uint32_t gtavi_actor_strolling(void* user, uint32_t actor_id);
#define GTAVI_RIDE_PCF_MAX 8u
// Turn Off All clears the saved Keep Up choice. Retirement stops it for this run only.
void gtavi_feature_keep_up(int row, int32_t value, void* user);
extern const gtavi_setting_desc gtavi_keep_up_settings[];  // menu_setting.h
int gtavi_actor_keep_up(const void* user);
// 1 while the player has a mission inventory: automatic rejoins and Keep Up wait. Orders by hand do
// not.
int gtavi_actor_follow_paused(void* user);
GTAVI_SHARED void gtavi_ac_hold_at_wheel(gtavi_worker_mem* m, uint32_t s, const uint64_t v[2]);
GTAVI_SHARED void gtavi_ac_live_pass(gtavi_worker_mem* m);
GTAVI_SHARED int gtavi_ac_order_owned(gtavi_worker_mem* m, uint32_t s);
GTAVI_SHARED int gtavi_ac_stand(gtavi_worker_mem* m, uint32_t s);
GTAVI_SHARED int gtavi_ac_continuing(gtavi_worker_mem* m, uint32_t s);
// A new movement order: check once, then commit after its own checks pass.
GTAVI_SHARED int gtavi_ac_fresh_order(gtavi_worker_mem* m, uint32_t s);
GTAVI_SHARED int gtavi_ac_commit_movement(gtavi_worker_mem* m, uint32_t s);
enum { GTAVI_AC_TASK_WAIT, GTAVI_AC_TASK_GONE, GTAVI_AC_TASK_OBSERVE, GTAVI_AC_TASK_OWNED };
GTAVI_SHARED int gtavi_ac_task_access(gtavi_worker_mem* m, uint32_t s, uint32_t id,
                                      const uint64_t h[2]);
GTAVI_SHARED int gtavi_ac_task_settled(int32_t status, uint8_t* admit);
GTAVI_SHARED int gtavi_ac_member(gtavi_worker_mem* m, uint32_t s);
GTAVI_SHARED int gtavi_ac_pending(const gtavi_worker_mem* m);
// The seat setting of a ride is in use, or was owed back only a moment ago. After that it is still
// tried, but nothing waits for it.
static inline int gtavi_ac_ride_flag_waits(const gtavi_worker_mem* m) {
  return m->ac_ride_flag_held && m->ac_ride_origin.restore_wait < GTAVI_DEPART_CHECK_TICKS;
}
GTAVI_SHARED int gtavi_ac_played(const gtavi_worker_mem* m, uint32_t i);
GTAVI_SHARED void gtavi_ac_wheel_wait(gtavi_worker_mem* m, uint32_t s, const uint64_t v[2]);
// Returns zero if the vehicle could not be resolved. An empty seat requires a successful read.
GTAVI_SHARED int gtavi_board_occupant(gtavi_worker_mem* m, const uint64_t v[2], int32_t seat,
                                      uint64_t out[2]);
GTAVI_SHARED int gtavi_task_ped_gone(gtavi_worker_mem* m, const uint64_t h[2]);
GTAVI_SHARED void gtavi_worker_actors(gtavi_worker_mem* m);
GTAVI_SHARED int gtavi_ac_retained_hold(const gtavi_worker_mem* m, uint32_t s);
GTAVI_SHARED gtavi_job_phase gtavi_actor_orders_job_state(const gtavi_worker_mem* m);
GTAVI_SHARED void gtavi_actor_orders_job_stop(gtavi_worker_mem* m);
GTAVI_SHARED void gtavi_actor_remove_spawned(gtavi_worker_mem* m);
GTAVI_SHARED void gtavi_worker_nearby(gtavi_worker_mem* m);
GTAVI_SHARED void gtavi_np_fill(gtavi_worker_mem* m, gtavi_np_entry* e, const uint64_t h[2],
                                uint64_t ptr, const float p[3]);
GTAVI_SHARED uint32_t gtavi_np_id(const uint64_t h[2]);
GTAVI_SHARED void gtavi_np_info_of(const gtavi_np_entry* e, gtavi_np_info* out);
GTAVI_SHARED int gtavi_np_natives(const gtavi_worker_mem* m);
// Everyone: dispatch, settled results, and the first actor still awaiting a Follow check.
GTAVI_SHARED int32_t gtavi_ac_all_req(const void* user);
GTAVI_SHARED uint32_t gtavi_ac_all_state(const void* user);
GTAVI_SHARED uint32_t gtavi_ac_all_total(const void* user);
GTAVI_SHARED uint32_t gtavi_ac_all_next(const void* user);
GTAVI_SHARED uint32_t gtavi_ac_all_ok(const void* user);
GTAVI_SHARED uint32_t gtavi_ac_all_failed(const void* user);
GTAVI_SHARED int32_t gtavi_ac_all_fail_r(const void* user);
GTAVI_SHARED uint32_t gtavi_ac_all_tick(const void* user);
GTAVI_SHARED uint32_t gtavi_ac_all_pending_id(const void* user);
GTAVI_SHARED const char* gtavi_np_script_reason(uint32_t flags);
GTAVI_SHARED const gtavi_np_entry* gtavi_np_find(const gtavi_worker_mem* m, uint32_t id);
GTAVI_SHARED const gtavi_np_entry* gtavi_np_find_ref(const gtavi_worker_mem* m,
                                                     const gtavi_person_ref* ref);
GTAVI_SHARED int gtavi_np_still(gtavi_worker_mem* m, const uint64_t c[2], uint64_t ptr,
                                uint64_t model);
GTAVI_SHARED int gtavi_ac_slot(const gtavi_worker_mem* m, uint32_t id);
GTAVI_SHARED int32_t gtavi_ac_order_block(const gtavi_worker_mem* m, uint32_t s);
// One release or stop of the person in slot s, done whole or not at all.
//
// From open to close no native runs once that person is the player (gtavi_ped_is_other is asked
// before each). When that happens, close puts back the slot and the state between guarded_begin and
// guarded_end and returns 1: everything is still owed and the caller sends it again later. So every
// write inside may be repeated: a value set to what it was before, a cancel of one task, a group or
// a task list left. What the game counts (a loaded dictionary) is given back outside.
//
// An open inside another belongs to the outer one, and its close returns 0. s < 0 (the player's
// own) guards nothing.
#define GTAVI_GUARD_FROM __builtin_offsetof(gtavi_worker_mem, guarded_begin)
#define GTAVI_GUARD_TO __builtin_offsetof(gtavi_worker_mem, guarded_end)
#define GTAVI_GUARD_BYTES \
  (sizeof(((gtavi_worker_mem*)0)->actors[0]) + GTAVI_GUARD_TO - GTAVI_GUARD_FROM)
GTAVI_SHARED int gtavi_guard_open(gtavi_worker_mem* m, int s);  // what close takes
GTAVI_SHARED int gtavi_guard_close(gtavi_worker_mem* m, int scope);
GTAVI_SHARED int gtavi_ac_slot_of(const gtavi_worker_mem* m, const uint64_t h[2]);
// Bounded nearest-first shortlist, or -1 without a usable pool. Resolve each with gtavi_np_handle.
GTAVI_SHARED int gtavi_np_candidates(gtavi_worker_mem* m, const float pxyz[3], float radius,
                                     const uint8_t* best[GTAVI_NP_MAX]);
GTAVI_SHARED int32_t gtavi_ac_refusal(gtavi_worker_mem* m, int found, const uint64_t c[2],
                                      const uint64_t player[2]);
GTAVI_SHARED int32_t gtavi_ac_nearest_person(gtavi_worker_mem* m, const float pxyz[3],
                                             const uint64_t player[2], int on_foot);
GTAVI_SHARED int gtavi_np_is_actor(const gtavi_worker_mem* m, const uint64_t h[2]);
GTAVI_SHARED int gtavi_np_handle(gtavi_worker_mem* m, const uint8_t* ent, uint64_t h[2]);
GTAVI_SHARED int gtavi_ac_natives(const gtavi_worker_mem* m);
GTAVI_SHARED void gtavi_ac_report(gtavi_worker_mem* m, int32_t r, uint32_t id);
GTAVI_SHARED void gtavi_ac_result_op(const gtavi_worker_mem* m, int32_t r, gtavi_op_state* out);
GTAVI_SHARED int gtavi_ac_used(const gtavi_worker_mem* m);
GTAVI_SHARED int gtavi_ac_identity_changed(const gtavi_worker_mem* m, const uint64_t player[2]);
// Is the player the group's owner: 1 yes, -1 another character, 0 not known now.
GTAVI_SHARED int gtavi_ac_owner_reads(const gtavi_worker_mem* m);
GTAVI_SHARED uint32_t gtavi_ac_owner_generation(const gtavi_worker_mem* m);
// Tie `s`'s automatic upkeep to the player they joined.
GTAVI_SHARED void gtavi_ac_bind_leader(gtavi_worker_mem* m, uint32_t s, const uint64_t player[2]);
GTAVI_SHARED int gtavi_ac_record_room(const gtavi_worker_mem* m);
GTAVI_SHARED int gtavi_ac_depart_owed(const gtavi_worker_mem* m, uint32_t i, int keep_unresolved);
// 1 while someone the menu made is asked to go and has no departure record yet.
GTAVI_SHARED int gtavi_ac_removal_queued(const gtavi_worker_mem* m);
// Whether h still names the entity recorded with ptr and model (0 = not recorded). An unreadable
// answer is no proof that it is gone.
enum {
  GTAVI_AC_ID_GONE = 0,        // proven absent, or another address or model
  GTAVI_AC_ID_UNREADABLE = 1,  // exists, but its address or model reads 0
  GTAVI_AC_ID_SAME = 2,        // exists and matches both
};
GTAVI_SHARED int gtavi_ac_identity_state(gtavi_worker_mem* m, const uint64_t h[2], uint64_t ptr,
                                         uint64_t model);
GTAVI_SHARED int gtavi_ac_depart_new(gtavi_worker_mem* m, uint32_t id, uint64_t model, uint32_t why,
                                     uint32_t batch, uint32_t outcome);
GTAVI_SHARED int gtavi_ac_release(gtavi_worker_mem* m, uint32_t s, int wander, uint32_t why,
                                  uint32_t batch);
GTAVI_SHARED void gtavi_ac_release_all(gtavi_worker_mem* m, uint32_t why);
GTAVI_SHARED int gtavi_ac_join(gtavi_worker_mem* m, uint32_t s, const uint64_t player[2]);
GTAVI_SHARED int gtavi_ac_join_existing(gtavi_worker_mem* m, uint32_t s, const uint64_t player[2]);
GTAVI_SHARED int gtavi_ac_is_animal(gtavi_worker_mem* m, const uint64_t c[2]);
GTAVI_SHARED void gtavi_ac_p_apply(gtavi_worker_mem* m, uint32_t s, const uint64_t player[2]);
GTAVI_SHARED int gtavi_ac_p_follow_start(gtavi_worker_mem* m, uint32_t s, const uint64_t player[2]);
GTAVI_SHARED int gtavi_ac_p_release_slot(gtavi_worker_mem* m, uint32_t s);
GTAVI_SHARED const char* gtavi_actor_recruit_unavailable_core(void* user, int check_join_pause);
// Queue the one request: 0 when another is under way. src is its ac_req_src.
GTAVI_SHARED int gtavi_ac_post(gtavi_worker_mem* m, int32_t req, uint32_t id, int32_t src);
// OWED: it could not be undone, so a release has to.
enum { GTAVI_AC_EFFECT_ON = 1, GTAVI_AC_EFFECT_OWED = 2 };
// A release without a departure record.
enum { GTAVI_AC_NO_RECORD = -1, GTAVI_AC_NOT_OURS = -2, GTAVI_AC_GONE = -3 };
// How far the release behind a departure record got (p_release_pending).
enum {
  GTAVI_AC_WAIT_REL_NONE = 0,        // none owed
  GTAVI_AC_WAIT_REL_DEFERRED = 1,    // they could not be read; sent once they can
  GTAVI_AC_WAIT_REL_SENT = 2,        // sent; reading that they are let go
  GTAVI_AC_WAIT_REL_UNRESOLVED = 3,  // sent, not confirmed in time
  GTAVI_AC_WAIT_REL_LEFT = 4,        // never sent in time
  GTAVI_AC_WAIT_REL_OVER = 5,        // not ours any more and nothing to put back: only watched
};
enum { AC_FOLLOW_REJOIN = 1, AC_FOLLOW_RESUME };  // ac_req_src of a Follow order
// A vehicle by address and id: either handle word can be used again.
typedef struct {
  uint64_t ptr;
  uint32_t id;
} gtavi_ac_car;
// Shared by the people_*.c files, most of it for people_actors_tick.c.
GTAVI_SHARED int gtavi_ac_in_flight(int32_t r);
GTAVI_SHARED int gtavi_ac_play_as(const gtavi_worker_mem* m);
GTAVI_SHARED int gtavi_ac_used_unplayed(const gtavi_worker_mem* m);
GTAVI_SHARED int gtavi_ac_depart_watched(const gtavi_worker_mem* m, uint32_t i);
GTAVI_SHARED int gtavi_ac_depart_count(const gtavi_worker_mem* m, int watched);
GTAVI_SHARED int gtavi_ac_p_any_stopping(const gtavi_worker_mem* m);
GTAVI_SHARED int gtavi_ac_retire_release_unconfirmed(const gtavi_worker_mem* m);
GTAVI_SHARED void gtavi_ac_disarm_effects(gtavi_worker_mem* m, uint32_t s);
GTAVI_SHARED int gtavi_bg_natives(const gtavi_worker_mem* m);
GTAVI_SHARED int32_t gtavi_ac_heal(gtavi_worker_mem* m, uint32_t s);
GTAVI_SHARED void gtavi_ac_arm_step(gtavi_worker_mem* m, uint32_t i);
GTAVI_SHARED uint16_t gtavi_ac_regroup_prompt(const gtavi_worker_mem* m, uint32_t id);
// Seats, driving and rides.
// Driver entry can fail between wheel checks. Only reuse board_seat after boarding ends.
enum { GTAVI_AC_DRIVER_MISSED = -2 };

GTAVI_SHARED void gtavi_ac_board(gtavi_worker_mem* m, uint32_t s, uint32_t id);
GTAVI_SHARED gtavi_ac_car gtavi_ac_resolve_car(gtavi_worker_mem* m, const uint64_t v[2]);
GTAVI_SHARED int gtavi_ac_read_driver(gtavi_worker_mem* m, const uint64_t v[2], gtavi_ac_car car,
                                      uint64_t driver[2]);
GTAVI_SHARED int gtavi_ac_bound_driver(gtavi_worker_mem* m, uint32_t s, const uint64_t v[2],
                                       uint64_t driver[2]);
GTAVI_SHARED void gtavi_ac_board_step(gtavi_worker_mem* m, uint32_t i);
GTAVI_SHARED void gtavi_ac_wheel_settle(gtavi_worker_mem* m, uint32_t s);
GTAVI_SHARED void gtavi_ac_disarm_wheel(gtavi_worker_mem* m, uint32_t s);
GTAVI_SHARED int gtavi_ac_wheel_end(gtavi_worker_mem* m, uint32_t s);
GTAVI_SHARED void gtavi_ac_wheel_undo(gtavi_worker_mem* m, uint32_t s);
GTAVI_SHARED void gtavi_ac_leave_seat(gtavi_worker_mem* m, uint32_t s, const uint64_t v[2]);
GTAVI_SHARED int gtavi_ac_wheel_enter(gtavi_worker_mem* m, uint32_t s, int reseat);
GTAVI_SHARED int32_t gtavi_ac_handback_check(gtavi_worker_mem* m, uint32_t s);
GTAVI_SHARED void gtavi_ac_wheel(gtavi_worker_mem* m, uint32_t s, uint32_t id);
GTAVI_SHARED void gtavi_ac_ride(gtavi_worker_mem* m, uint32_t s, uint32_t id);
GTAVI_SHARED void gtavi_ac_ride_flag_step(gtavi_worker_mem* m);
GTAVI_SHARED void gtavi_ac_ride_finish(gtavi_worker_mem* m, int32_t result);
GTAVI_SHARED void gtavi_ac_ride_check(gtavi_worker_mem* m);
// Orders to everyone, and who they leave out.
GTAVI_SHARED int gtavi_ac_awaited(const gtavi_worker_mem* m);
GTAVI_SHARED int gtavi_ac_awaited_spawn(const gtavi_worker_mem* m);
GTAVI_SHARED void gtavi_ac_batch_add(gtavi_worker_mem* m, uint32_t s);
GTAVI_SHARED uint32_t gtavi_ac_batch_of(const gtavi_worker_mem* m, uint32_t s);
GTAVI_SHARED int gtavi_ac_release_takes(const gtavi_worker_mem* m, uint32_t s, uint32_t classes);
GTAVI_SHARED void gtavi_ac_batch_begin(gtavi_worker_mem* m, uint32_t classes);
GTAVI_SHARED void gtavi_actor_queue_dismiss(gtavi_worker_mem* m, uint32_t classes);
GTAVI_SHARED void gtavi_ac_all_settle(gtavi_worker_mem* m, uint32_t k);
GTAVI_SHARED void gtavi_ac_all_follow_step(gtavi_worker_mem* m);
GTAVI_SHARED void gtavi_ac_all_read(gtavi_worker_mem* m);
GTAVI_SHARED void gtavi_ac_all_step(gtavi_worker_mem* m);
// Recruiting results, bodyguards, whether someone is still ours, what moves them, and what is set
// on them and put back.
GTAVI_SHARED int32_t gtavi_ac_recruit_settled(int32_t reply, uint32_t outcome);
GTAVI_SHARED void gtavi_ac_recruit_receipt(gtavi_worker_mem* m);
GTAVI_SHARED void gtavi_ac_join_report(gtavi_worker_mem* m, int32_t result, uint32_t id);
GTAVI_SHARED void gtavi_bg_apply(gtavi_worker_mem* m, uint32_t s);
GTAVI_SHARED void gtavi_bg_restore(gtavi_worker_mem* m, uint32_t s);
GTAVI_SHARED int gtavi_ac_p_any_armed(const gtavi_worker_mem* m);
GTAVI_SHARED int gtavi_ac_p_saved_ped_alive(gtavi_worker_mem* m, const uint64_t h[2], uint64_t ped);
GTAVI_SHARED int gtavi_ac_movement_request(int32_t req);
GTAVI_SHARED int gtavi_ac_claimed(gtavi_worker_mem* m, uint32_t s);
GTAVI_SHARED int gtavi_ac_p_actor_owned(gtavi_worker_mem* m, uint32_t s);
GTAVI_SHARED int gtavi_ac_movement_owned(gtavi_worker_mem* m, uint32_t s);
GTAVI_SHARED void gtavi_ac_p_follow_stop_clear(gtavi_worker_mem* m, const uint64_t h[2]);
GTAVI_SHARED int gtavi_ac_p_follow_stopping_for(const gtavi_worker_mem* m, const uint64_t h[2]);
GTAVI_SHARED void gtavi_ac_p_follow_cancel(gtavi_worker_mem* m, uint32_t s);
GTAVI_SHARED void gtavi_ac_p_follow_stop_poll_all(gtavi_worker_mem* m);
// The flee settings we changed and have to put back (p_flee_mask, p_bg_orig_saved).
enum {
  GTAVI_AC_FLEE_2 = 1,
  GTAVI_AC_FLEE_KEEP = 2,
  GTAVI_AC_FLEE_BLOCK = 4,
  GTAVI_AC_FLEE_ALL = 7
};
GTAVI_SHARED uint8_t gtavi_ac_flee_owned(const gtavi_worker_mem* m, uint32_t s);
GTAVI_SHARED void gtavi_ac_flee_let_go(gtavi_worker_mem* m, uint32_t s);
// What of ours a follower can hold: the follow task, and the companion, flee and ally settings.
#define GTAVI_AC_P_MASK_FOLLOW 1u
#define GTAVI_AC_P_MASK_COMP 2u
#define GTAVI_AC_P_MASK_FLEE 4u
#define GTAVI_AC_P_MASK_ALLY 8u
#define GTAVI_AC_P_MASK_ALL (GTAVI_AC_P_MASK_FOLLOW | GTAVI_AC_P_MASK_COMP | GTAVI_AC_P_MASK_FLEE | GTAVI_AC_P_MASK_ALLY)
GTAVI_SHARED uint32_t gtavi_ac_p_held_mask(const gtavi_worker_mem* m, uint32_t s);
GTAVI_SHARED int gtavi_ac_carries(const gtavi_worker_mem* m, uint32_t s);
GTAVI_SHARED int gtavi_ac_walking(const gtavi_worker_mem* m, uint32_t s);
GTAVI_SHARED uint32_t gtavi_ac_order_state(const gtavi_worker_mem* m, uint32_t s);
GTAVI_SHARED int gtavi_ac_p_strict_actor(const gtavi_worker_mem* m, uint32_t s);
GTAVI_SHARED void gtavi_ac_p_commit_misses(gtavi_worker_mem* m, uint32_t missed);
GTAVI_SHARED void gtavi_ac_p_report_skipped(gtavi_worker_mem* m, uint32_t s);
GTAVI_SHARED uint32_t gtavi_ac_p_release_actor(gtavi_worker_mem* m, uint32_t s, uint32_t scope,
                                               int defer_report, int keep_owed);
GTAVI_SHARED void gtavi_ac_p_player_step(gtavi_worker_mem* m);
GTAVI_SHARED void gtavi_ac_p_undo_join(gtavi_worker_mem* m, uint32_t s);
GTAVI_SHARED void gtavi_ac_p_follow_step(gtavi_worker_mem* m, uint32_t i, const uint64_t* player,
                                         float dist, int upkeep_paused);
// Loadouts, letting someone go, and stopping what they were told.
GTAVI_SHARED void gtavi_ac_give(gtavi_worker_mem* m, uint32_t s, uint32_t lo);
GTAVI_SHARED void gtavi_ac_vacate(gtavi_worker_mem* m, uint32_t s);
GTAVI_SHARED int gtavi_ac_leaving(const gtavi_worker_mem* m, uint32_t id);
GTAVI_SHARED int gtavi_ac_find_deferred_depart(const gtavi_worker_mem* m, uint32_t id);
GTAVI_SHARED void gtavi_ac_p_defer_step_all(gtavi_worker_mem* m);
GTAVI_SHARED void gtavi_ac_rg_cancel_join(gtavi_worker_mem* m, uint32_t s);
GTAVI_SHARED void gtavi_ac_lose(gtavi_worker_mem* m, uint32_t s);
GTAVI_SHARED void gtavi_ac_jobs_lost(gtavi_worker_mem* m, uint32_t id, int refused);
GTAVI_SHARED void gtavi_ac_jobs_left(gtavi_worker_mem* m);
GTAVI_SHARED int gtavi_ac_gone_now(const gtavi_worker_mem* m, uint32_t id);
GTAVI_SHARED void gtavi_ac_cancel_regroup(gtavi_worker_mem* m);
GTAVI_SHARED int gtavi_ac_p_remove_group_checked(gtavi_worker_mem* m, uint32_t s);
GTAVI_SHARED void gtavi_ac_stop_stroll(gtavi_worker_mem* m, uint32_t s);
GTAVI_SHARED int gtavi_ac_replace_motion(gtavi_worker_mem* m, uint32_t s, int32_t req);
GTAVI_SHARED void gtavi_ac_stop_kept(gtavi_worker_mem* m, uint32_t i);
GTAVI_SHARED void gtavi_ac_release_selected(gtavi_worker_mem* m, uint32_t why, uint32_t classes);
GTAVI_SHARED void gtavi_ac_verify(gtavi_worker_mem* m);
// The player's group, placing someone beside the player, and who can be recruited and when.
GTAVI_SHARED int gtavi_ac_rg_pending(const gtavi_worker_mem* m);
GTAVI_SHARED int gtavi_ac_rg_proof_changed(const gtavi_worker_mem* m);
GTAVI_SHARED int32_t gtavi_ac_rg_gate(gtavi_worker_mem* m, const uint64_t player[2]);
GTAVI_SHARED int gtavi_ac_join_player(gtavi_worker_mem* m, uint64_t player[2]);
GTAVI_SHARED int gtavi_ac_follow_player(gtavi_worker_mem* m, uint64_t player[2]);
GTAVI_SHARED int32_t gtavi_ac_prepare_group(gtavi_worker_mem* m, const uint64_t player[2],
                                            uint64_t group[2]);
GTAVI_SHARED void gtavi_ac_send_join(gtavi_worker_mem* m, uint32_t s, const uint64_t group[2]);
GTAVI_SHARED void gtavi_ac_player_state_watch(gtavi_worker_mem* m, const uint64_t player[2]);
GTAVI_SHARED void gtavi_ac_p_sep_apply(gtavi_worker_mem* m, const uint64_t group[2]);
GTAVI_SHARED int gtavi_ac_back_in_group(gtavi_worker_mem* m, uint32_t s, const uint64_t player[2]);
GTAVI_SHARED void gtavi_ac_place_by(gtavi_worker_mem* m, uint32_t s, const uint64_t player[2],
                                    const float p[3]);
GTAVI_SHARED int gtavi_ac_p_recruit_admit(gtavi_worker_mem* m, uint32_t s, const uint64_t player[2],
                                          int have_ready_group, const uint64_t ready_group[2],
                                          const float* pxyz);
GTAVI_SHARED void gtavi_ac_join_check(gtavi_worker_mem* m, uint32_t i, const float* pxyz,
                                      const uint64_t* player);
GTAVI_SHARED int gtavi_ac_join_paused(const gtavi_worker_mem* m);
GTAVI_SHARED int gtavi_ac_leads_group(const gtavi_worker_mem* m, uint64_t ptr);
GTAVI_SHARED int gtavi_ac_on_roster(const gtavi_worker_mem* m, const uint64_t h[2], uint64_t ptr);
#define GTAVI_ACTOR_FOLLOW_STOP_FRAMES 60u
#define GTAVI_ACTOR_FOLLOW_PACE_TICKS 45u
#define GTAVI_ACTOR_FOLLOW_STALL_TICKS 60u
#define GTAVI_ACTOR_FOLLOW_STOP_RANGE_M 1.75f

// --- What one person is told to do ---

// Attack: one of your people attacks one chosen person (TASK_COMBAT_PED, script task 21). The
// target is checked again first: the same person, alive, in no story scene, not one of yours. DONE
// when the target reads dead or dying, PARTIAL when the task ends first. Stop, a lost target or
// attacker and the time limit cancel that task only, and it must then read inactive (else
// UNRESOLVED, and the cancel repeats).
#define GTAVI_ATK_TASK 21u
// An animal's attack: TASK_COMBAT_ANIMAL_CHARGE_PED, script task 22, the same rules.
#define GTAVI_ATK_ANIMAL_TASK 22u
#define GTAVI_ATK_START_FRAMES 30u
#define GTAVI_ATK_MAX_FRAMES 1800u  // 1 min at 30 fps
#define GTAVI_ATK_RELEASE_FRAMES 60u
enum { GTAVI_ATK_REQ_NONE = 0, GTAVI_ATK_REQ_START, GTAVI_ATK_REQ_STOP };
enum {
  GTAVI_ATK_S_IDLE = 0,
  GTAVI_ATK_S_STARTING,
  GTAVI_ATK_S_ACTIVE,
  GTAVI_ATK_S_STOPPING,
  GTAVI_ATK_S_UNRESOLVED,
};
enum {
  GTAVI_ATK_R_NONE = 0,
  GTAVI_ATK_R_PENDING,
  GTAVI_ATK_R_DOWN,         // DONE: the target reads dead or dying
  GTAVI_ATK_R_ENDED,        // PARTIAL: the task ended by itself, the target alive
  GTAVI_ATK_R_NOT_TAKEN,    // FAILED: never read active
  GTAVI_ATK_R_TIMED_OUT,    // FAILED: GTAVI_ATK_MAX_FRAMES
  GTAVI_ATK_R_REFUSED,      // FAILED: the person or the actor changed since the press
  GTAVI_ATK_R_STOPPED,      // CANCELLED: Stop
  GTAVI_ATK_R_TARGET_GONE,  // CANCELLED: the target no longer resolves
  GTAVI_ATK_R_LOST,         // CANCELLED: the attacker is no longer ours
  GTAVI_ATK_R_CHANGED,      // CANCELLED: another character
  GTAVI_ATK_R_STOPPED_BY,   // CANCELLED: Turn Off All or retirement
  GTAVI_ATK_R_UNRESOLVED,   // the task still read active after the cancel
  GTAVI_ATK_R_JOINED,       // CANCELLED: the target became one of your actors
};
int gtavi_actor_attack(void* user, uint32_t actor_id, uint32_t np_id);  // 1 = queued
const char* gtavi_actor_attack_unavailable(void* user, uint32_t actor_id, uint32_t np_id);
int gtavi_actor_attack_ref(void* user, uint32_t actor_id, const gtavi_person_ref* ref);
const char* gtavi_actor_attack_unavailable_ref(void* user, uint32_t actor_id,
                                               const gtavi_person_ref* ref);
void gtavi_actor_attack_stop(void* user);
void gtavi_actor_attack_op(const gtavi_menu_item* it, gtavi_op_state* out, void* user);
uint32_t gtavi_actor_attacker(void* user);  // the actor id attacking now, or 0
GTAVI_SHARED int gtavi_atk_busy(const gtavi_worker_mem* m, uint32_t actor_id);
// Face Me: TASK_TURN_PED_TO_FACE_ENTITY for GTAVI_FACE_MS (script task 188). Nothing is sent when
// they already face the player (IS_PED_FACING_PED within GTAVI_FACE_ANGLE); DONE when they do, and
// a turn still on is then cancelled.
#define GTAVI_FACE_TASK 188u
#define GTAVI_FACE_MS 3000u
#define GTAVI_FACE_ANGLE 1.04719758f  // 60 degrees, what the game's scripts ask for
#define GTAVI_FACE_START_FRAMES 30u
#define GTAVI_FACE_MAX_FRAMES 240u
#define GTAVI_FACE_RELEASE_FRAMES 60u
enum { GTAVI_FACE_REQ_NONE = 0, GTAVI_FACE_REQ_START };
enum {
  GTAVI_FACE_S_IDLE = 0,
  GTAVI_FACE_S_TURNING,
  GTAVI_FACE_S_STOPPING,
  GTAVI_FACE_S_UNRESOLVED,
};
enum {
  GTAVI_FACE_R_NONE = 0,
  GTAVI_FACE_R_PENDING,
  GTAVI_FACE_R_FACING,      // DONE: reads as facing you
  GTAVI_FACE_R_ALREADY,     // DONE: already facing you, nothing sent
  GTAVI_FACE_R_NOT_TURNED,  // FAILED: the turn ended (or never started) without facing you
  GTAVI_FACE_R_TIMED_OUT,   // FAILED: GTAVI_FACE_MAX_FRAMES
  GTAVI_FACE_R_REFUSED,     // FAILED: the actor changed or became busy since the press
  GTAVI_FACE_R_LOST,        // CANCELLED: no longer ours, or you are playing as them
  GTAVI_FACE_R_CHANGED,     // CANCELLED: another character
  GTAVI_FACE_R_STOPPED_BY,  // CANCELLED: Turn Off All or retirement
  GTAVI_FACE_R_UNRESOLVED,  // the turn still read active after the cancel
};
const char* gtavi_actor_face_me_unavailable(void* user, uint32_t actor_id);
int gtavi_actor_face_me(void* user, uint32_t actor_id);  // 1 = queued
void gtavi_actor_face_me_op(void* user, gtavi_op_state* out);
// Come Here: Go There to where the player stands when it starts. Only while you are on foot.
const char* gtavi_actor_come_here_unavailable(void* user, uint32_t actor_id);
int gtavi_actor_come_here(void* user, uint32_t actor_id, int32_t pace);  // op: Go There's
// Change the pace of a walk under way (GTAVI_GO_WALK or _RUN): the same task again at the new
// speed. 1 when queued.
int gtavi_actor_go_pace(void* user, uint32_t actor_id, int32_t pace);
int32_t gtavi_actor_go_pace_now(void* user);  // GTAVI_GO_WALK / RUN while someone walks, else -1
// Go There: they leave the group, walk to the point Looked At hit at the press and hold there
// (TASK_GO_TO_COORD_ANY_MEANS, script task 81). DONE within GTAVI_GO_ARRIVE_M of the point, the
// height included; a stop elsewhere is PARTIAL. A new order for them ends it. The end cancels the
// task as Attack does.
#define GTAVI_GO_TASK 81u
#define GTAVI_GO_WALK 0  // speed 1.0
#define GTAVI_GO_RUN 1   // speed 3.0
#define GTAVI_GO_ARRIVE_M 2.0f
#define GTAVI_GO_FAR_M 100.0f  // the point may be at most this far from the actor
#define GTAVI_GO_START_FRAMES 30u
#define GTAVI_GO_MAX_FRAMES 1800u
#define GTAVI_GO_RELEASE_FRAMES 60u
enum { GTAVI_GO_REQ_NONE = 0, GTAVI_GO_REQ_START, GTAVI_GO_REQ_COME, GTAVI_GO_REQ_PACE };
enum {
  GTAVI_GO_S_IDLE = 0,
  GTAVI_GO_S_STARTING,
  GTAVI_GO_S_WALKING,
  GTAVI_GO_S_STOPPING,
  GTAVI_GO_S_UNRESOLVED,
  GTAVI_GO_S_DRAIN_START,  // stopped before the first active read
};
enum {
  GTAVI_GO_R_NONE = 0,
  GTAVI_GO_R_PENDING,
  GTAVI_GO_R_ARRIVED,     // DONE
  GTAVI_GO_R_SHORT,       // PARTIAL: the task ended away from the point (they hold there)
  GTAVI_GO_R_NOT_TAKEN,   // FAILED
  GTAVI_GO_R_TIMED_OUT,   // FAILED (cancelled; they hold where they are)
  GTAVI_GO_R_REFUSED,     // FAILED: the actor changed since the press
  GTAVI_GO_R_NEW_ORDER,   // CANCELLED: another order for that actor
  GTAVI_GO_R_LOST,        // CANCELLED: no longer ours
  GTAVI_GO_R_CHANGED,     // CANCELLED: another character
  GTAVI_GO_R_STOPPED_BY,  // CANCELLED: Turn Off All or retirement
  GTAVI_GO_R_UNRESOLVED,
};
int gtavi_actor_go_there(void* user, uint32_t actor_id, int32_t pace);  // 1 = queued
const char* gtavi_actor_go_there_unavailable(void* user, uint32_t actor_id);
void gtavi_actor_go_there_op(void* user, gtavi_op_state* out);  // progress = % of the way
uint32_t gtavi_actor_going(void* user);                         // the actor id walking, or 0
// With `cancel`, returns 0 when the cancel was refused and the job is as it was.
GTAVI_SHARED int gtavi_atk_end(gtavi_worker_mem* m, int32_t outcome, int cancel);
GTAVI_SHARED void gtavi_face_end(gtavi_worker_mem* m, int32_t outcome, int cancel);
GTAVI_SHARED void gtavi_go_end(gtavi_worker_mem* m, int32_t outcome, int cancel);
GTAVI_SHARED void gtavi_worker_attack(gtavi_worker_mem* m);
GTAVI_SHARED gtavi_job_phase gtavi_attack_job_state(const gtavi_worker_mem* m);
GTAVI_SHARED void gtavi_attack_job_stop(gtavi_worker_mem* m);
GTAVI_SHARED void gtavi_worker_face(gtavi_worker_mem* m);
GTAVI_SHARED gtavi_job_phase gtavi_face_job_state(const gtavi_worker_mem* m);
GTAVI_SHARED void gtavi_face_job_stop(gtavi_worker_mem* m);
GTAVI_SHARED void gtavi_worker_go(gtavi_worker_mem* m);
GTAVI_SHARED gtavi_job_phase gtavi_go_job_state(const gtavi_worker_mem* m);
GTAVI_SHARED void gtavi_go_job_stop(gtavi_worker_mem* m);

// --- Chauffeur ---

// Someone with you, in the driver's seat of the car you ride in, drives you to the waypoint
// (TASK_VEHICLE_DRIVE_TO_DESTINATION, script task 205, whose speed the game keeps between 10 and
// 30).
//
// Arrival is DONE only in the same car with the same driver, within GTAVI_CH_ARRIVE_M and stopped.
// A ride also ends when you get out, the driver leaves, the car or character changes, you stop it,
// or after GTAVI_CH_MAX_FRAMES. During one, a new destination sends the task again and a new pace
// uses SET_DRIVE_TASK_CRUISE_SPEED, but only while 205 reads active: that native writes the
// driver's current vehicle task whatever its kind.
//
// Ending a ride needs care, because cancelling task 205 on the driver alone can leave the car
// driving:
// - Clear the car's tasks first, and only if the original driver is still in its driver's seat.
// - Cancel 205 before handing the driver a wait in the same frame, or the cancel can catch the
//   wait.
// - Without a vehicle clear, send only the wait if possible, otherwise only the cancel.
// - Either way check that 205 ends. With CLEAR_VEHICLE_TASKS bound, STOPPED also requires the car
//   to read at rest.
//
// A missing driver reading can extend a ride by GTAVI_CH_SETTLE_FRAMES. A driver who cannot be read
// gets no orders. Even after UNRESOLVED, cleanup can still be owed.
#define GTAVI_CH_NORMAL 0  // 15 m/s
#define GTAVI_CH_FAST 1    // 30 m/s, the most the task takes
// The task starts at 30 and the cruise speed then raises it. Whether the drive keeps to it above 30
// is not known.
#define GTAVI_CH_VERY_FAST 2  // 45 m/s
#define GTAVI_CH_TASK 205u
enum {                     // ride trace codes (rt_* in gtavi_worker_mem)
  GTAVI_RT_ENTER = 1,      // TASK_ENTER_VEHICLE to seat -1 sent (value: actor id)
  GTAVI_RT_WAIT = 2,       // the wheel wait (219) sent
  GTAVI_RT_RIDE = 3,       // the player placed beside them (value: seat)
  GTAVI_RT_YIELD = 4,      // seat -1 read free with the player in that car: the wheel ended
  GTAVI_RT_RESEAT = 5,     // seat -1 read free: sent back to it
  GTAVI_RT_DRIVE = 6,      // 205 sent (value: pace)
  GTAVI_RT_CRUISE = 7,     // the cruise speed sent (value: m/s)
  GTAVI_RT_DRIVE_END = 8,  // the ride ended (value: outcome GTAVI_CH_R_*)
  GTAVI_RT_HANDBACK = 9,   // the wheel wait sent as the ride ended
  GTAVI_RT_SEAT_DRV = 16,  // seat -1: 1 = the actor, 0 = empty, 2 = someone else
  GTAVI_RT_SEAT_PLY = 17,  // the player in that car: seat + 2 (1 = using it, not seated; 0 = not)
  GTAVI_RT_T219 = 18,      // GET_SCRIPT_TASK_STATUS 219 on the actor
  GTAVI_RT_T205 = 19,      // GET_SCRIPT_TASK_STATUS 205 on the actor
  GTAVI_RT_MEMBER = 20,    // IS_PED_GROUP_MEMBER of their join group (-1 = no group recorded)
  GTAVI_RT_PCF51 = 21,     // the player's no-auto-shuffle flag as it reads (-1 = no player reading)
  GTAVI_RT_SUBJECT = 22,   // a new sampled actor or car: value = actor id, then RT_SUBJECT_VEH
  GTAVI_RT_SUBJECT_VEH = 23,  // the sampled car handle's low 24 bits (the trial boundary)
  GTAVI_RT_DRV_INVEH = 24,    // IS_PED_IN_ANY_VEHICLE(driver, 0, 0, 1) as it reads
  // When PCF 51 reads 0 after 1: which flags of gtavi_rt_pf_one / _zero (bit k = flag k) read 1
  // before
  // and which now. Several moving at once means the game reset them all, none a script clearing 51.
  GTAVI_RT_PF_ONE_BASE = 25,
  GTAVI_RT_PF_ZERO_BASE = 26,
  GTAVI_RT_PF_ONE_EDGE = 27,
  GTAVI_RT_PF_ZERO_EDGE = 28,
  GTAVI_RT_HANDBACK_SKIPPED = 29,  // diagnostic: the ride ended by itself, no wheel wait sent
  GTAVI_RT_PCF_ARM =
      30,  // diagnostic: a hold on PCF 51 started (value 1 = set again, 0 = only read)
  GTAVI_RT_PCF_REASSERT =
      31,  // diagnostic: it read 0 while riding and was set again (value: count)
  GTAVI_RT_PCF_DROP_READ = 32,  // diagnostic: it read 0 while riding, only read (value: count)
};
#define GTAVI_CH_ARRIVE_M 25.0f
#define GTAVI_CH_START_FRAMES 30u
#define GTAVI_CH_MAX_FRAMES 36000u  // 20 min at 30 fps; five are too short for a ride across the map
#define GTAVI_CH_RELEASE_FRAMES 60u
#define GTAVI_CH_SETTLE_FRAMES 300u  // a stopped ride's car coming to rest
enum {
  GTAVI_CH_REQ_NONE = 0,
  GTAVI_CH_REQ_WAYPOINT,
  GTAVI_CH_REQ_STOP,
  GTAVI_CH_REQ_TO,
  GTAVI_CH_REQ_SPEED
};
enum {
  GTAVI_CH_S_IDLE = 0,
  GTAVI_CH_S_STARTING,
  GTAVI_CH_S_DRIVING,
  GTAVI_CH_S_STOPPING,
  GTAVI_CH_S_UNRESOLVED,
};
enum {
  GTAVI_CH_R_NONE = 0,
  GTAVI_CH_R_PENDING,      // starting / driving / cancelling
  GTAVI_CH_R_ARRIVED,      // DONE
  GTAVI_CH_R_ENDED,        // the drive ended away from the destination (PARTIAL)
  GTAVI_CH_R_NOT_TAKEN,    // the task never read active (FAILED)
  GTAVI_CH_R_TIMED_OUT,    // GTAVI_CH_MAX_FRAMES (FAILED)
  GTAVI_CH_R_ALREADY,      // refused: already at the destination
  GTAVI_CH_R_NO_WAYPOINT,  // refused
  GTAVI_CH_R_NO_DRIVER,    // refused: none of the menu's actors drives this vehicle
  GTAVI_CH_R_YOU_DRIVE,    // refused: you are the driver
  GTAVI_CH_R_NO_VEHICLE,   // refused
  GTAVI_CH_R_UNAVAILABLE,  // refused: natives or readings missing
  GTAVI_CH_R_STOPPED,      // CANCELLED: Stop the Ride
  GTAVI_CH_R_LEFT,         // CANCELLED: you got out
  GTAVI_CH_R_DRIVER_LEFT,  // CANCELLED: the driver left the seat or was released
  GTAVI_CH_R_CHANGED,      // CANCELLED: another vehicle or character
  GTAVI_CH_R_STOPPED_BY,   // CANCELLED: Turn Off All or retirement
  GTAVI_CH_R_UNRESOLVED,   // the task still read active after the cancel
  GTAVI_CH_R_ROLLING,      // PARTIAL: Stop the Ride ended the task, the car did not come to rest
  GTAVI_CH_R_NO_POSITION,  // PARTIAL: the drive ended without a current vehicle position
};
void gtavi_chauffeur_request(void* user, int32_t speed);  // GTAVI_CH_NORMAL / _FAST
void gtavi_chauffeur_stop(void* user);
// A ride to a chosen point (z NaN = the car's height). During a ride both requests change where it
// goes. 1 = queued.
int gtavi_chauffeur_request_to(void* user, float x, float y, float z, int32_t speed);
int gtavi_chauffeur_set_speed(void* user, int32_t speed);  // 1 = queued (a ride is on)
int32_t gtavi_chauffeur_speed(void* user);  // the pace last sent onto the running drive, -1 = none
int32_t gtavi_chauffeur_speed_requested(void* user);  // the pace asked for, -1 = no ride
const char* gtavi_chauffeur_unavailable(void* user);
// An ended ride whose task is still being read off: 1 = ending, 2 = it still reads active.
int gtavi_chauffeur_ending(void* user);
// The ride's state in words; progress = percent of the start distance covered while driving.
void gtavi_chauffeur_op(const gtavi_menu_item* it, gtavi_op_state* out, void* user);
// The one of yours in the driver's seat of the vehicle you ride in, at the last reading, or 0.
uint32_t gtavi_chauffeur_driver(void* user);
// The driver of the ride under way, even while they cannot be read.
uint32_t gtavi_chauffeur_owner(void* user);
const char* gtavi_chauffeur_read_error(void* user);
GTAVI_SHARED int gtavi_ch_driving_slot(const gtavi_worker_mem* m, uint32_t s);
GTAVI_SHARED int gtavi_ch_keeps_wheel(const gtavi_worker_mem* m, uint32_t s);
GTAVI_SHARED int gtavi_ch_end(gtavi_worker_mem* m, int32_t outcome, int cancel);
GTAVI_SHARED int gtavi_ch_riding(const gtavi_worker_mem* m);
GTAVI_SHARED void gtavi_ch_sample(gtavi_worker_mem* m);
GTAVI_SHARED int gtavi_ch_task_active(int32_t status);
GTAVI_SHARED void gtavi_rt_log(gtavi_worker_mem* m, uint32_t code, int32_t value);
GTAVI_SHARED void gtavi_rt_sample(gtavi_worker_mem* m, const uint64_t* player);
GTAVI_SHARED void gtavi_worker_chauffeur(gtavi_worker_mem* m);
GTAVI_SHARED gtavi_job_phase gtavi_chauffeur_job_state(const gtavi_worker_mem* m);
GTAVI_SHARED void gtavi_chauffeur_job_stop(gtavi_worker_mem* m);
GTAVI_SHARED int gtavi_ch_waypoint(gtavi_worker_mem* m, float* x, float* y);

// --- Fighting style, seat choice, drunkenness ---

// How often a fighting style or seat choice of ours is read back. While it cannot be read it counts
// as possibly changed, also before a reset.
#define GTAVI_GAIT_CHECK_TICKS 30u
// Ride in Front: they take the front passenger seat when they get in with you. It sets the group's
// passenger index the game's own boarding uses; it seats nobody and frees no seat. Off sends the
// value from before, but only while the field still reads ours: one the game changed is left
// (SUPERSEDED).
enum {
  GTAVI_FRONT_R_NONE = 0,
  GTAVI_FRONT_R_APPLIED,
  GTAVI_FRONT_R_NOT_TAKEN,
  GTAVI_FRONT_R_RESTORED,
  GTAVI_FRONT_R_RESTORE_MISS,
  GTAVI_FRONT_R_SUPERSEDED,
  GTAVI_FRONT_R_UNAVAILABLE,
  GTAVI_FRONT_R_REFUSED,
  GTAVI_FRONT_R_ALREADY_OFF,
  GTAVI_FRONT_R_UNRESOLVED,
  GTAVI_FRONT_R_UNCONFIRMED,
};
int gtavi_actor_front_set(void* user, uint32_t actor_id, int on);  // 1 = queued
int32_t gtavi_actor_front(void* user, uint32_t actor_id);  // 1 ours, 0 not, -1 unknown or absent
const char* gtavi_actor_front_unavailable(void* user, uint32_t actor_id);
void gtavi_actor_front_op(void* user, uint32_t actor_id, gtavi_op_state* out);
// Fighting Style: the game's own style select, on one of your people only (it gives the player a
// type of their own before it reads any style). The four styles are the game's keys whose setters
// name them. A style is refused while one the game set is on. Their Own is sent only while the same
// person still reads our key and the override bit, and counts once the bit reads clear; a changed
// key or a cleared bit is the game's, and nothing is written. The game selecting the same key
// again is indistinguishable from our override. The key alone proves no change in fighting.
#define GTAVI_FIGHT_STYLES 5
enum {
  GTAVI_FIGHT_R_NONE = 0,
  GTAVI_FIGHT_R_APPLIED,       // the key and the bit read ours
  GTAVI_FIGHT_R_NOT_TAKEN,     // sent; the key or the bit does not read it
  GTAVI_FIGHT_R_RESTORED,      // reset sent and the bit reads clear
  GTAVI_FIGHT_R_RESTORE_MISS,  // reset sent; the bit still reads set or could not be read
  GTAVI_FIGHT_R_SUPERSEDED,    // the game changed the key or cleared the bit (left alone)
  GTAVI_FIGHT_R_UNAVAILABLE,   // no identity or not a ped
  GTAVI_FIGHT_R_REFUSED,       // no such actor, played, or natives missing
  GTAVI_FIGHT_R_OWN,           // Their Own with no style of ours on them: nothing sent
  GTAVI_FIGHT_R_GAME_OWNED,    // an explicit style not ours is on: nothing sent
  GTAVI_FIGHT_R_UNRESOLVED,    // ours could not be read before the reset: nothing sent
  GTAVI_FIGHT_R_UNCONFIRMED,  // sent; neither the new nor a previous selection could be verified
};
int gtavi_actor_fight_set(void* user, uint32_t actor_id, int32_t style);  // 1 = queued
int32_t gtavi_actor_fight(void* user, uint32_t actor_id);  // ours (0 = none), -1 unknown or absent
// Drunk: the game's own drunkenness, on the player (GTAVI_DRUNK_PLAYER) or an actor. A stage is
// sent once and APPLIED when GET_PED_DRUNKNESS reads it back. The game lets it wear off by itself
// (WORE_OFF). Refused while a level that is not ours reads above zero, since sobering would also
// discard the drinks the game still counts, and a level that rose above ours is the game's from
// then on. Sober acts only on ours. Whether a stage shows in how they walk is not known.
#define GTAVI_DRUNK_STAGES 5
#define GTAVI_DRUNK_PLAYER 0u
#define GTAVI_DRUNK_CHECK_TICKS 30u
enum {
  GTAVI_DRUNK_R_NONE = 0,
  GTAVI_DRUNK_R_APPLIED,     // the level reads the stage's strength
  GTAVI_DRUNK_R_NOT_TAKEN,   // sent; the level does not read it
  GTAVI_DRUNK_R_SOBERED,     // the sober operation sent; the level reads zero
  GTAVI_DRUNK_R_SOBER_MISS,  // zero unconfirmed; retry while the identity is still ours
  GTAVI_DRUNK_R_GAME_OWNED,  // a level not ours is on (or rose above ours): left alone
  GTAVI_DRUNK_R_ALREADY,     // Sober with none of ours on: nothing sent
  GTAVI_DRUNK_R_WORE_OFF,    // ours read zero: the game wore it off
  GTAVI_DRUNK_R_DROPPED,     // ours, but the identity no longer resolves: nothing sent
  GTAVI_DRUNK_R_REFUSED,     // no such target, played, natives missing or no player
  GTAVI_DRUNK_R_CANCELLED,   // stop dropped the queued stage before it was sent
};
int gtavi_drunk_set(void* user, uint32_t target, int32_t stage);  // 1 = queued
int32_t gtavi_drunk_ours(void* user,
                         uint32_t target);  // the stage we set (0 = none), -1 = no target
// The stage read on that target (for an actor, while ours is on); -1 = not read.
int32_t gtavi_drunk_stage(void* user, uint32_t target);
const char* gtavi_drunk_name(int32_t stage);  // 0 = "Sober"; NULL out of range
const char* gtavi_drunk_unavailable(void* user, uint32_t target);
void gtavi_drunk_op(void* user, uint32_t target, gtavi_op_state* out);
const char* gtavi_fight_name(int32_t style);  // 0 = "Their Own"; NULL out of range
const char* gtavi_actor_fight_unavailable(void* user, uint32_t actor_id);
void gtavi_actor_fight_op(void* user, uint32_t actor_id, gtavi_op_state* out);
GTAVI_SHARED int gtavi_drunk_held(const gtavi_worker_mem* m);
GTAVI_SHARED void gtavi_drunk_release_actor(gtavi_worker_mem* m, uint32_t s);
GTAVI_SHARED void gtavi_fight_restore(gtavi_worker_mem* m, uint32_t s);
GTAVI_SHARED void gtavi_front_restore(gtavi_worker_mem* m, uint32_t s);
GTAVI_SHARED void gtavi_worker_drunk(gtavi_worker_mem* m);
GTAVI_SHARED gtavi_job_phase gtavi_drunk_job_state(const gtavi_worker_mem* m);
GTAVI_SHARED void gtavi_drunk_job_stop(gtavi_worker_mem* m);
GTAVI_SHARED void gtavi_worker_fight(gtavi_worker_mem* m);
GTAVI_SHARED void gtavi_worker_front(gtavi_worker_mem* m);

// --- Nearby People and Looked At ---

// Nearby People. Calling it keeps the worker scanning for GTAVI_NP_ASK_TICKS. Returns the count,
// nearest first, or one of the two below. An id stays with the same person while listed.
#define GTAVI_NP_NOT_READY (-1)
#define GTAVI_NP_UNAVAILABLE (-2)
// Looked At: what the gameplay camera points at, by a line probe every GTAVI_LA_PERIOD while asked
// for. Returns GTAVI_LA_*, or one of the two above. A person's id works wherever a Nearby id does
// while they are looked at or picked; every action checks the person again.
#define GTAVI_LA_RANGE_M 60.0f
#define GTAVI_LA_MASK 95u  // what the game's scripts probe with
#define GTAVI_LA_PERIOD 10u
// The aim drifts off a thin target, so a miss right after an entity keeps it for this many results
// (about 1 s) while it still is the same entity.
#define GTAVI_LA_HOLD_RESULTS 3u
// The probe names an entity in only about one hit of five. Otherwise the person or vehicle nearest
// the camera ray is taken from the pools: within the larger of a radius and GTAVI_LA_CONE_SLOPE
// times the distance, no farther than the probe's hit plus GTAVI_LA_CONE_BEHIND_M, the smallest
// angle first.
#define GTAVI_LA_CONE_PED_M 0.9f
#define GTAVI_LA_CONE_VEH_M 2.2f
#define GTAVI_LA_CONE_SLOPE 0.07f  // about 4 degrees
#define GTAVI_LA_CONE_BEHIND_M 1.5f
// What is shown may stand behind the hit or be the last entity kept, which does not prove it is
// visible. Actions need a fresh reading no more than this behind the hit (about a body's radius);
// any other carries GTAVI_NP_F_UNCONFIRMED.
#define GTAVI_LA_ACT_BEHIND_M 0.5f
enum {
  GTAVI_LA_NOTHING = 0,  // nothing within GTAVI_LA_RANGE_M
  GTAVI_LA_SURFACE,      // the world, or an entity the menu cannot use
  GTAVI_LA_PERSON,
  GTAVI_LA_VEHICLE,
  GTAVI_LA_OBJECT,
};
int gtavi_looked_at(void* user, gtavi_np_info* out);
// Keep the person looked at now: their id stays usable while they are the same person. 0 when
// nobody is looked at.
uint32_t gtavi_looked_at_pick(void* user);
int gtavi_looked_at_picked(void* user, gtavi_np_info* out);  // 1 while a pick holds
// Launch It: one upward push on the vehicle looked at (APPLY_FORCE_TO_ENTITY_CENTER_OF_MASS, scaled
// by its mass), after a question. The vehicle is checked again first. DONE when its upward speed
// rose by GTAVI_LAUNCH_MIN_DVZ within GTAVI_LAUNCH_VERIFY_FRAMES.
#define GTAVI_LAUNCH_ID 0x0b5cu
#define GTAVI_LAUNCH_IMPULSE 12.0f
#define GTAVI_LAUNCH_MIN_DVZ 2.0f
#define GTAVI_LAUNCH_VERIFY_FRAMES 10u
enum {
  GTAVI_LAUNCH_R_NONE = 0,
  GTAVI_LAUNCH_R_PENDING,
  GTAVI_LAUNCH_R_DONE,
  GTAVI_LAUNCH_R_NO_RISE,
  GTAVI_LAUNCH_R_GONE,
  GTAVI_LAUNCH_R_NO_READING,
};
int gtavi_launch_looked_at(void* user);  // 1 = queued for the vehicle bound by the prompt
const char* gtavi_launch_looked_at_unavailable(void* user);
void gtavi_launch_looked_at_op(void* user, gtavi_op_state* out);
GTAVI_SHARED int gtavi_la_natives(const gtavi_worker_mem* m);
GTAVI_SHARED void gtavi_worker_launch(gtavi_worker_mem* m);
GTAVI_SHARED void gtavi_worker_looked_at(gtavi_worker_mem* m);
GTAVI_SHARED void gtavi_la_ask(gtavi_worker_mem* m);  // keep Looked At probing

// --- Performances and scenarios ---

// Performances: one animation clip at a time. Its dictionary is requested for the home script and
// waited for, the clip played, and its playing read back. It ends by itself or by Stop, a vehicle,
// another character or retirement; then the dictionary is removed, and
// GTAVI_HELD_ANIM stays set until it is.
enum {
  GTAVI_ANIM_IDLE = 0,
  GTAVI_ANIM_LOADING,   // dictionary requested, waiting for it
  GTAVI_ANIM_PLAYING,   // clip started; readback polled
  GTAVI_ANIM_STOPPING,  // stop sent; waiting for the readback to clear, then remove
};
enum {
  GTAVI_ANIM_R_NONE = 0,
  GTAVI_ANIM_R_PLAYING,      // the readback showed the clip
  GTAVI_ANIM_R_FINISHED,     // it ended by itself; dictionary removed
  GTAVI_ANIM_R_STOPPED,      // stopped on request; dictionary removed
  GTAVI_ANIM_R_NO_DICT,      // the dictionary does not exist in this build
  GTAVI_ANIM_R_TIMEOUT,      // the dictionary did not load in time (request released)
  GTAVI_ANIM_R_NOT_SEEN,     // played, but the readback never showed it
  GTAVI_ANIM_R_CANCELLED,    // another actor, vehicle entry or a story mission: stopped and removed
  GTAVI_ANIM_R_UNAVAILABLE,  // natives not bound
};
#define GTAVI_ANIM_LOAD_TICKS 300u  // about 10 s
#define GTAVI_ANIM_SEEN_TICKS 30u   // the readback must show the clip within this
#define GTAVI_ANIM_STOP_TICKS 30u   // after a stop, remove at the latest after this
#define GTAVI_ANIM_POLL_TICKS 10u   // readback period while playing
enum {  // gtavi_anim_entry.group (append-only): the catalog's categories
  GTAVI_ANIM_GROUP_IDLE = 0,
  GTAVI_ANIM_GROUP_GESTURES,
  GTAVI_ANIM_GROUP_DANCES,
  GTAVI_ANIM_GROUP_SCENARIOS,
  GTAVI_ANIM_GROUP_ACTIONS,
  GTAVI_ANIM_GROUPS,
};
enum {  // gtavi_anim_entry.ends (append-only): how a clip finishes, from its stock flags
  GTAVI_ANIM_ENDS_SELF = 0,  // plays once and ends by itself
  GTAVI_ANIM_ENDS_TIMED,     // loops for duration_ms, then ends
  GTAVI_ANIM_ENDS_LOOP,      // loops until stopped (flags bit 0, no duration)
  GTAVI_ANIM_ENDS_HOLD,      // holds its last frame until stopped (flags bit 1)
};
// One clip with the values the game's own script plays it with, copied from there. The fields go
// into the 144-byte parameter block; what they mean past the hashes is inferred.
typedef struct {
  uint32_t dict;         // dictionary hash (+0x08)
  uint32_t clip;         // clip hash (+0x0c)
  uint32_t female_dict;  // the female variant's dictionary, played for Lucia (0 = none)
  uint32_t female_clip;
  float blend_in;       // +0x20
  float blend_out;      // +0x24
  int32_t duration_ms;  // +0x28 (-1 = the clip's own length)
  uint32_t flags;       // +0x38 (bit 0 loop, bit 1 hold the last frame, bit 2 reposition)
  uint32_t f40;         // +0x40 (unknown)
  uint32_t f48;         // +0x48 (unknown)
  float phase;          // +0x10 start phase
  int32_t f34;          // +0x34 (unknown)
  const char* label;    // fallback name
  uint8_t group;        // GTAVI_ANIM_GROUP_*
  uint8_t ends;         // GTAVI_ANIM_ENDS_*
  const char* source;   // the program and line of the script it comes from
} gtavi_anim_entry;
#define GTAVI_ANIM_ENTRIES 15
extern const gtavi_anim_entry gtavi_anim_entries[GTAVI_ANIM_ENTRIES];
void gtavi_anim_stop(void* user);
// The entry this player can stop, or -1. A previous character may still be cleaning up.
int32_t gtavi_anim_current(const void* user);
// 1 when the last attempt, refused or not, was `entry`; a clip from the animation lists must also
// match `target`, `dict` and `clip`.
int gtavi_anim_attempt_is(const void* user, int32_t entry, uint32_t target, uint32_t dict,
                          uint32_t clip);
// Performances on a target: 0 = the player, else an actor's id. An actor must be alive and on foot
// and gets the base clip: their sex is not read.
int gtavi_anim_play_on(void* user, uint32_t target, int32_t entry);
const char* gtavi_anim_unavailable_on(void* user, uint32_t target);

// Scenarios: one at a time, on a target as above, never together with a Performance
// (TASK_START_SCENARIO_IN_PLACE_HASH, read back with IS_PED_USING_SCENARIO_HASH, stopped by
// clearing the ped's tasks).
enum { GTAVI_SC_IDLE = 0, GTAVI_SC_STARTING, GTAVI_SC_ACTIVE, GTAVI_SC_STOPPING };
enum {
  GTAVI_SC_R_NONE = 0,
  GTAVI_SC_R_ACTIVE,    // the readback showed it
  GTAVI_SC_R_FINISHED,  // it ended by itself
  GTAVI_SC_R_STOPPED,
  GTAVI_SC_R_NOT_SEEN,   // started, the readback never showed it (cleared)
  GTAVI_SC_R_CANCELLED,  // the subject was lost, a vehicle, the player in a mission inventory
  GTAVI_SC_R_NOT_OURS,   // refused at the press: the follower is no longer in your group
};
#define GTAVI_SC_SEEN_TICKS 90u  // enter animations take a moment
#define GTAVI_SC_POLL_TICKS 10u
#define GTAVI_SC_STOP_TICKS 45u
int gtavi_scenario_play_on(void* user, uint32_t target, uint32_t hash);  // 1 = started
void gtavi_scenario_stop(void* user);
uint32_t gtavi_scenario_current(const void* user);  // the scenario hash running, 0 = none
const char* gtavi_scenario_unavailable_on(void* user, uint32_t target);
void gtavi_scenario_op(void* user, gtavi_op_state* out);
void gtavi_anim_op(void* user, gtavi_op_state* out);
GTAVI_SHARED int gtavi_anim_begin(gtavi_worker_mem* m, int32_t entry, uint32_t dict, uint32_t clip,
                                  uint32_t target);
GTAVI_SHARED_DECL gtavi_anim_entry gtavi_anim_reg_fill;
GTAVI_SHARED gtavi_job_phase gtavi_anim_job_state(const gtavi_worker_mem* m);
GTAVI_SHARED gtavi_job_phase gtavi_scenario_job_state(const gtavi_worker_mem* m);
GTAVI_SHARED void gtavi_anim_release(gtavi_worker_mem* m);
GTAVI_SHARED void gtavi_anim_unload(gtavi_worker_mem* m, uint32_t s);
GTAVI_SHARED void gtavi_anim_leave_actor(gtavi_worker_mem* m, uint32_t s);
GTAVI_SHARED void gtavi_anim_remove(gtavi_worker_mem* m, int32_t result);
GTAVI_SHARED void gtavi_sc_report(gtavi_worker_mem* m, int32_t r);
GTAVI_SHARED void gtavi_worker_anim(gtavi_worker_mem* m);
GTAVI_SHARED void gtavi_worker_scenario(gtavi_worker_mem* m);
GTAVI_SHARED int gtavi_anim_subject(gtavi_worker_mem* m, uint32_t target, uint64_t h[2]);

// --- The game's animation dictionaries ---

// Which dictionaries the game has registered and which are in memory. A dictionary's name and clips
// are read only while the worker holds a request on it, and each name is checked against its hash.
// A list index belongs to one generation; a call with another one is refused.
enum { GTAVI_AR_IDLE = 0, GTAVI_AR_SCANNING, GTAVI_AR_READY, GTAVI_AR_FAILED };
enum {  // why a snapshot failed (append-only)
  GTAVI_AR_F_NONE = 0,
  GTAVI_AR_F_NOT_READY,  // the store is not initialised yet (+0xa0)
  GTAVI_AR_F_HEADER,     // the header does not have the expected shape (stride, counts, pointers)
  GTAVI_AR_F_READ,       // a guarded read was refused during the scan
};
enum {  // a listed dictionary's state
  GTAVI_AR_E_UNNAMED = 0,
  GTAVI_AR_E_QUEUED,
  GTAVI_AR_E_READING,
  GTAVI_AR_E_NAMED,
  GTAVI_AR_E_REFUSED,  // its name or hash did not verify (shown by hash only)
  GTAVI_AR_E_TIMEOUT,  // it did not load in time
};
enum { GTAVI_AR_JOB_NAME = 1, GTAVI_AR_JOB_CLIPS };
#define GTAVI_AR_NAME_LEN 64u    // a longer name is kept cut (its hash is still verified)
#define GTAVI_AR_NAME_READ 255u  // longest name read (and hashed)
#define GTAVI_AR_CLIP_NAME 48u
#define GTAVI_AR_CLIP_VISITS 1024u     // clip map nodes visited at most
#define GTAVI_AR_MAP_BUCKETS 4096u     // a larger clip map is refused
#define GTAVI_AR_READS_PER_TICK 1024u  // guarded reads per scan tick
#define GTAVI_AR_SLOTS_MAX (1u << 20)  // a larger slot count is refused as a bad header
#define GTAVI_AR_LOAD_TICKS 300u
#define GTAVI_AR_AUTO_TICK 450u
#define GTAVI_AR_AUTO_NAMES 8u
#define GTAVI_ANIM_ENTRY_REGISTRY (-2)  // anim_entry for a clip from Animations in Memory
#define GTAVI_ANIM_ENTRY_DICT (-3)      // and for one from All Animations
typedef struct {
  uint32_t state;  // GTAVI_AR_*
  uint32_t generation;
  uint32_t fail;  // GTAVI_AR_F_*
  uint32_t registered, resident, listed, dropped;
  uint32_t scanned, slots;  // progress while scanning
} gtavi_anim_reg_info;
typedef struct {
  uint32_t hash;
  const char* name;  // NULL until read (then valid until the name cache replaces it)
  int32_t clips;     // -1 = unknown
  uint32_t status;   // GTAVI_AR_E_*
} gtavi_anim_reg_dict;
typedef struct {
  uint32_t hash;
  const char* name;  // NULL when its name did not verify (shown by hash)
  float seconds;     // the clip's length (inferred field; 0 = unknown)
} gtavi_anim_reg_clip;
const char* gtavi_anim_reg_unavailable(void* user);  // NULL when a snapshot can be taken
int gtavi_anim_reg_refresh(void* user);              // start a snapshot (1 = started)
void gtavi_anim_reg_info_get(const void* user, gtavi_anim_reg_info* out);
int gtavi_anim_reg_dict_get(const void* user, uint32_t gen, int32_t i, gtavi_anim_reg_dict* out);
int gtavi_anim_reg_name(void* user, uint32_t gen,
                        int32_t i);  // queue a name read (1 = queued/named)
int gtavi_anim_reg_open(void* user, uint32_t gen,
                        int32_t i);  // list its clips (1 = started/listed)
// The open dictionary's clips: count written (<= max), or -1 while not read / another entry.
int gtavi_anim_reg_clips(const void* user, uint32_t gen, int32_t i, gtavi_anim_reg_clip* out,
                         int max);
// Play clip `c` of the open dictionary on the player through Performances (loop: until stopped).
int gtavi_anim_reg_play(void* user, uint32_t gen, int32_t i, int32_t c, int loop);
int gtavi_anim_reg_play_on(void* user, uint32_t target, uint32_t gen, int32_t i, int32_t c,
                           int loop);
// Any registered dictionary by hash, "the focus": open requests it, checks its name, lists its
// clips and lets it go. Clips returns -1 while reading or for another dictionary, -2 when it
// failed, else the count. Opening a failed one again retries it.
enum {
  GTAVI_AR_FOCUS_IDLE = 0,
  GTAVI_AR_FOCUS_REQUESTED,
  GTAVI_AR_FOCUS_READY,
  GTAVI_AR_FOCUS_FAILED
};
enum {
  GTAVI_AR_FOCUS_F_NONE = 0,
  GTAVI_AR_FOCUS_F_ABSENT,   // the registrar was read through: it does not have the hash
  GTAVI_AR_FOCUS_F_REFUSED,  // loaded, but its record did not verify
  GTAVI_AR_FOCUS_F_TIMEOUT,  // requested, never loaded (retry)
  GTAVI_AR_FOCUS_F_LOOKUP,   // the registrar lookup did not finish (unreadable, bad chain; retry)
  GTAVI_AR_FOCUS_F_STOPPED   // the menu released the pending request (retry)
};
int gtavi_anim_dict_open(void* user, uint32_t hash);
int gtavi_anim_dict_clips(const void* user, uint32_t hash, gtavi_anim_reg_clip* out, int max);
const char* gtavi_anim_dict_name(const void* user, uint32_t hash);  // the verified name, or NULL
int gtavi_anim_dict_play_on(void* user, uint32_t target, uint32_t hash, int32_t clip, int loop);
// 1 when the clip running, or the last one run, is clip `clip` of the focus `hash` on `target`.
int gtavi_anim_dict_is(const void* user, uint32_t target, uint32_t hash, int32_t clip);
// Why the focus could not be read: GTAVI_AR_FOCUS_F_* (0 = it did not fail, or is another).
uint32_t gtavi_anim_dict_fail(const void* user, uint32_t hash);
// Is `hash` registered now: 1 yes, 0 no, -1 unknown (the lookup did not finish): ask again, unknown
// is never an absence. Cheap enough for a page's visible rows.
int gtavi_anim_dict_registered(const void* user, uint32_t hash);
// What those answers belong to: it changes with the registrar and with the player. 0 = none,
// remember nothing.
uint32_t gtavi_anim_dict_context(const void* user);
GTAVI_SHARED void gtavi_worker_anim_reg(gtavi_worker_mem* m);
GTAVI_SHARED gtavi_job_phase gtavi_anim_reg_job_state(const gtavi_worker_mem* m);
GTAVI_SHARED void gtavi_anim_reg_job_stop(gtavi_worker_mem* m);

#ifdef __cplusplus
}
#endif
