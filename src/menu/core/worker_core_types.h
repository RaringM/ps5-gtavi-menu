// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) RaringM
#pragma once

// The records and limits that the worker's memory (worker_core.h) is made of, where more than one
// unit uses them.

#include <stdint.h>

// Vehicles this menu spawned in this process (Delete Spawned Vehicles, and the exemption from
// Paint's mission gate). The list lives in loader-zeroed memory, so a new process starts empty; an
// entry is dropped once its vehicle is gone. handle 0,0 = a free entry.
#define GTAVI_SPAWN_LIST_MAX 16
typedef struct {
  uint64_t handle[2];    // GUID handle (0x8962f0 mode 2), as GET_VEHICLE_PED_IS_USING returns it
  uint64_t model;        // [[ent+0x20]+0x60] at the find
  uint32_t slot;         // vehicle pool slot
  uint32_t id;           // u32 [ent+0x9c] at the find: the slot reuse guard
  int32_t pop_field;     // population field at the find
  int32_t engine_tried;  // the engine delete was called for it once (never again)
} gtavi_spawned_veh;

// World > Objects: props the menu created and still owns. An entry is known by the creation Task's
// result (both words), never by a pool slot or a nearby object of the same model. Its id counts up
// through the session, and the menu's rows use it. handle 0,0 = a free entry.
#define GTAVI_OBJ_MAX 8u
typedef struct {
  uint64_t handle[2];  // the 16 bytes at Task +0x28 (both identity words)
  uint64_t model;      // the model requested (checked against GET_ENTITY_MODEL before each use)
  uint32_t id;         // 1, 2, ... in this session: what the rows use
  int32_t preset;      // curated preset index (gtavi_obj_preset_models)
  int32_t frozen;      // IS_ENTITY_FROZEN at the last reading (-1 = not read)
  int32_t
      unconfirmed;  // 1 = a delete was requested and the object was still there after the window
  float pos[3];     // GET_ENTITY_COORDS at the last reading
  float heading;    // GET_ENTITY_HEADING at the last reading (radians)
  float distance;   // metres from the player at the last reading (-1 = unknown)
} gtavi_obj_entry;
#define GTAVI_MAP_ICON_UNKNOWN_STYLES 8  // distinct unnamed first styles recorded per walk

// Inventory item info, as the item natives write it (64 bytes, decoded from GET_INVENTORY_ITEM /
// ITEM_IN_SLOT). Word indexes into a uint32_t[16] buffer.
#define GTAVI_INV_INFO_WORDS 16u
#define GTAVI_INV_INFO_GUID 0u       // +0x00 16 bytes: the item's GUID
#define GTAVI_INV_INFO_KEY 4u        // +0x10 u32: item key (definition +8)
#define GTAVI_INV_INFO_PARENT 5u     // +0x14 16 bytes: parent GUID (written only when there is one)
#define GTAVI_INV_INFO_SLOT 9u       // +0x24 u32: the slot the item sits in under its parent
#define GTAVI_INV_INFO_FLAG 10u      // +0x28 u8: item +0x44 bit 0 (meaning Open)
#define GTAVI_INV_INFO_QTY 12u       // +0x30 i64: quantity (words 12, 13)
#define GTAVI_INV_INFO_CHILDREN 14u  // +0x38 u32: child count
#define GTAVI_INV_INFO_IN_SET 15u    // +0x3C u8: 1 if the GUID is in the inventory's +0x150 set
#define GTAVI_Q1C_DUMP_WORDS 16  // trunk item at +0x30 .. +0xb0

// The game's add-item operation, which the menu builds to give a weapon for good and to add
// Pocket Cash (gtavi_inv_add_op_build in weapons_give.c). Offsets from the object's start, from
// shared.ysc.cs func_219DB1 and the marshal 0x6c043c0, which reads 72 bytes: op+0x08 .. op+0x50.
#define GTAVI_WGIVE_OP_SIZE 0x50u
#define GTAVI_WGIVE_ENTRIES_MAX 128u  // catalog entries the hint bitmaps cover
#define GTAVI_WGIVE_BITS (GTAVI_WGIVE_ENTRIES_MAX / 32u)
#define GTAVI_MONEY_BALANCES 4
typedef struct {
  int32_t status;     // GTAVI_MONEY_S_*
  uint32_t inv;       // inventory id read (0 = none)
  uint32_t guid[4];   // the root's GUID (wallet or account root), as GUID_FROM_ITEMID wrote it
  uint32_t boxes;     // containers summed (the wallet = 1)
  uint32_t rows;      // currency_cash rows summed
  int64_t balance;    // dollars (valid when status is OK)
  int64_t capacity;   // sum of the row slots' max counts: > 0, -1 unlimited, 0 unknown
  uint32_t slot;      // the first container's row slot (wallet: expect GTAVI_SLOT_CASH_POCKET)
  uint32_t why;       // GTAVI_MONEY_W_* of a refusal (0 = none)
  uint32_t why_n;     // at the refusal: the container's child count << 16 | the count read
  uint32_t reserved;  // keeps the record 8-byte aligned (64 bytes)
} gtavi_money_balance;
// A change the worker made to one vehicle, with the handle it was made to. It is repeated and
// undone on THAT vehicle, never on the one the player is in later. The natives do nothing on a
// handle that no longer resolves (a deleted vehicle).
typedef struct {
  uint64_t veh[2];  // the vehicle we modified (valid while applied)
  int32_t applied;  // 1 => our modification is on veh (release owed)
  uint32_t calls;   // set / release calls issued
} gtavi_veh_hold;

enum { GTAVI_CONTEXT_CLOSED, GTAVI_CONTEXT_LIST, GTAVI_CONTEXT_VEHICLE, GTAVI_CONTEXT_CONTROLS };

typedef struct {
  uint64_t veh[2];
  uint64_t generation;  // played identity when the wheel showed this vehicle
} gtavi_wheel_vehicle;

// One Vehicle > Controls record (Roof, Landing Gear, Anchor). Positions are 0/1: roof 1 = down,
// gear 1 = retracted, anchor 1 = anchored; a roof or gear in motion counts as the position it is
// moving to.
typedef struct {
  uint64_t veh[2];       // the vehicle of the running command, and of our change while owned
  int32_t owned;         // 1 => our change is on veh: a restore is owed
  int32_t base;          // position read before our first change on veh
  int32_t want;          // position the running readback waits for
  uint32_t frames;       // readback ticks left (0 = none running)
  int32_t restoring;     // the running readback is of a restore
  int32_t result;        // GTAVI_VCTL_R_* of the last press
  uint32_t result_tick;  // tick it was reported
  int32_t restore;       // GTAVI_VEH_RESTORE_* of the last restore
  int32_t after;         // raw value read when that restore settled (-1 = none)
  uint32_t sends;        // commands sent (restores included)
} gtavi_vctl_ctl;

// A vehicle as Vehicle > Handling checks it: the handle, the resolver's entity and its id. Another
// entity or id behind the handle is another vehicle (ptr 0 = none).
typedef struct {
  uint64_t h[2];
  uint64_t ptr;
  uint32_t id;
  uint32_t pad;
} gtavi_hdl_rec;

// One Vehicle > Handling control (Engine Power, Gear Limit): one change, bound to the vehicle it
// was selected in. Value words: for Engine Power the f32x4 at comp+0xb8 (lane 0 is the native's
// value); for Gear Limit the highest and lowest gear allowed (+0xe8, +0xec), then two zero words.
typedef struct {
  gtavi_hdl_rec sel;   // the vehicle the selection was made in (ptr 0 = none)
  int32_t state;       // GTAVI_HDL_S_*
  int32_t note;        // GTAVI_HDL_O_* of the last outcome (0 = none)
  int32_t request;     // the selected step (0 = Stock)
  uint8_t token;       // a deliberate selection still awaiting a decision
  uint8_t wanted;      // at the last tick the selection wanted a value on veh
  uint8_t pad[2];
  uint32_t waits;      // release ticks that waited for the game's own flags (power)
  uint32_t miss_walk;  // the release walk a release missed in
  uint32_t sends;      // native calls
  // The obligation, all zero while IDLE: the vehicle (QUARANTINE included) and what is owed there.
  gtavi_hdl_rec veh;
  uint32_t base[4];    // read before our first write on veh
  uint32_t ours[2];    // our value read back (power: lane 0; gears: highest, lowest)
  uint32_t sent[2];    // the value of the last send
  uint32_t has_ours;   // ours holds a value read back
} gtavi_hdl_ctl;
#define GTAVI_HDL_COUNT 2

// One See-Through control (Player's or Vehicle's): the entity's alpha, through the plain natives
// GET / SET / RESET_ENTITY_ALPHA (gameplay-params "See-Through"). It is written only over the
// default (255), counts as ours only when it read back, and is given back with RESET_ENTITY_ALPHA
// and a readback of 255.
typedef struct {
  uint64_t ent[2];          // the entity our alpha is on (valid while owned)
  uint64_t skip_ent[2];     // the entity a refusal or a loss is of: no retry there for skip_step
  uint64_t ped;             // player control: the CPed* the alpha was put on (identity)
  int32_t req;              // requested step (0 = Off)
  int32_t owned;            // 1 => our alpha reads back on ent: a restore is owed
  int32_t state;            // GTAVI_GHOST_S_*: the row's reading
  uint32_t state_tick;      // tick it was set
  int32_t step;             // the step our alpha stands for while owned
  int32_t skip_step;        // the step refused or lost on skip_ent (0 = none)
  int32_t ours;             // the alpha we wrote
  int32_t base;             // the alpha read before our first write (255; anything else is left)
  int32_t after;            // the alpha read after the last restore
  int32_t changed;          // unused (kept for the layout)
  uint32_t sends;           // SET_ENTITY_ALPHA calls
  uint32_t resets;          // RESET_ENTITY_ALPHA calls
  uint32_t restores;        // restores read back
  uint32_t restore_misses;  // restores that did not read back
  int32_t reset_wait;       // GTAVI_GHOST_S_RESETTING: ticks left for the 255 to read back
} gtavi_ghost_ctl;
#define GTAVI_GHOST_COUNT 2
#define GTAVI_CLEAR_SKIP_MAX 96  // entities left this run (checked once)
// release_left: what was taken or made, could not be let go and has not been seen to go since.
enum {
  GTAVI_LEFT_RECRUITED = 1u,
  GTAVI_LEFT_SPAWNED = 2u,
  GTAVI_LEFT_CLEAR = 4u,
  GTAVI_LEFT_RIDE = 8u,
  GTAVI_LEFT_STUDIO = 16u
};
typedef struct {
  int32_t req;                            // see above
  int32_t kinds;                          // GTAVI_CLEAR_K_* of this run
  int32_t begun;                          // its first running tick read the whole answer again
  int32_t state;                          // GTAVI_CLEAR_S_*
  int32_t result;                         // GTAVI_CLEAR_R_* of the last run
  uint32_t tick;                          // when it ended
  float at[3];                            // where you were asked (the centre)
  uint64_t player;                        // your CPed* at the press
  uint64_t tgt[2];                        // the entity whose removal is awaited (0 = none)
  uint64_t tgt_ptr;                       // its CEntity*
  uint64_t del_h[2];                      // the handle copy DELETE_* clears
  int32_t tgt_type;                       // GTAVI_CLEAR_T_*
  int32_t wait;                           // frames left to read it gone
  int32_t nskip, nseated;                 // entries used below
  uint64_t skip[GTAVI_CLEAR_SKIP_MAX];    // left this run: someone's, refused or not read gone
  uint64_t seated[GTAVI_CLEAR_SKIP_MAX];  // people not on foot (left to their vehicle)
  uint32_t removed, skipped, failed;      // this run, from read-back
  uint32_t people, vehicles;              // removed, by kind
  uint32_t claims_refused, runs;
  uint32_t released;    // entities claimed and not removed, let go again (the stock release)
  uint64_t generation;  // played_identity.generation at the press: another character stops the run
  uint32_t missed;      // of skipped: ones it meant to remove and could not (the rest protected)
  uint32_t stuck;       // ticks the claim awaited could not be let go
  uint32_t miss_walk;   // release_walk when a claim was last given up
  uint64_t left_ptr;    // the claim given up (CEntity*): watched until gone or no longer ours
  uint32_t left_slot;   // its slot word
  int32_t left_type;    // GTAVI_CLEAR_T_*
  uint32_t left;        // 0 none, 1 that one, 2 more than one: no longer told apart, so it stays
  uint32_t tgt_slot;    // the awaited one's slot word, read before the claim
  uint32_t sent_tick;   // when its delete was sent
  int32_t look;         // GTAVI_CLEAR_LOOK_*: the last read-back
  uint32_t slowest;     // of the removed: most ticks from the delete to the slot read freed
} gtavi_clear_ctl;

// Where the weapon records are (GTAVI_ARM_DIAG_TRUNK; read only; vehicle_trunk.c), read every
// GTAVI_TRUNK_PERIOD ticks.
//
// The played character's weapon container is walked in memory, behind the inventory guards: the
// registry object, its id and view owner, the carried list, the container's key and GUID against
// the natives, a bounded child array. Each child in one of the three weapon slots is one record.
// Location and flag byte are read only from a child of the weapon-item class. A failed guard sets
// `result` and publishes an empty table.
//
// At most GTAVI_TRUNK_CHILDREN_MAX children are walked. The two unowned slots fill the table before
// the owned one, so that owned weapons never crowd out the records this read is for; `dropped`
// counts per slot what did not fit.
//
// Beside it stand the inventory id of the vehicle the player is in, else of the last one, and for
// each record that inventory's own count of the weapon. At most GTAVI_TRUNK_CONTROL_RECORDS counts
// are asked a sample: first GTAVI_TRUNK_CONTROL_FIRST records that are stowed or in an unowned
// slot, then the others in turn, so that every record is asked within a few samples.
typedef struct {
  uint32_t slot;      // [item+0x40]: one of the three weapon slots
  uint32_t spec;      // [[item+0x38]+8] (0 with GTAVI_TRUNK_REC_NO_DEF)
  uint32_t location;  // [item+0x58] (GTAVI_TRUNK_REC_WEAPON only): 0, or an inventory id
  uint32_t flag65;    // u8 [item+0x65] (GTAVI_TRUNK_REC_WEAPON only)
  uint32_t flags;     // GTAVI_TRUNK_REC_*
  int32_t count1;     // ITEM_COUNT(vehicle inventory, spec, 1) (GTAVI_TRUNK_REC_CONTROL only)
  int32_t count0;     // ITEM_COUNT(vehicle inventory, spec, 0)
  uint32_t reserved;
} gtavi_trunk_rec;
#define GTAVI_TRUNK_RECORDS 64u          // records kept per sample: unowned slots first, then owned
#define GTAVI_TRUNK_SLOTS 3u             // owned, then the two unowned slots
typedef struct {
  uint64_t obj;          // the inventory object every read used (0 = refused before it)
  uint64_t wc;           // its weapon container
  uint64_t veh[2];       // the vehicle asked about (0 = none)
  uint32_t enabled;      // loader: 1 only with the trunk arm
  uint32_t samples;      // samples finished (whatever their result)
  int32_t result;        // GTAVI_TRUNK_R_* of the latest sample
  uint32_t inv;          // the played character's inventory id
  uint32_t wc_children;  // u16 [wc+0x10]
  uint32_t slot_n[GTAVI_TRUNK_SLOTS];   // children per slot by the raw walk (all, not only kept)
  int32_t native_n[GTAVI_TRUNK_SLOTS];  // CHILDREN_IN_SLOT_COUNT for the same slots
  uint32_t other_n;                     // children in none of the three slots
  uint32_t bad_children;                // child pointers that failed their guard (not read)
  uint32_t list_n;                      // the carried list's length
  uint32_t rec_n;                       // records kept: at most GTAVI_TRUNK_RECORDS
  uint32_t dropped[GTAVI_TRUNK_SLOTS];  // per slot: children past the table (in slot_n, not kept)
  uint32_t weapon_n;                    // kept records that are the weapon-item class
  uint32_t stowed_n;                    // kept records with GTAVI_TRUNK_REC_STOWED
  int32_t veh_result;                   // GTAVI_TRUNK_VEH_* of the latest sample
  uint32_t veh_src;                     // GTAVI_TRUNK_SRC_*
  uint32_t veh_inv;        // the vehicle's inventory id (GTAVI_TRUNK_NO_INV = none, or not asked)
  uint32_t ped_inv;        // the same getter on the played character: expect GTAVI_TRUNK_NO_INV
  uint32_t veh_calls;      // calls of the vehicle inventory getter since arm
  uint32_t control_calls;  // ITEM_COUNT calls on a vehicle inventory since arm
  uint32_t control_n;      // kept records asked for their counts this sample
  uint32_t control_at;     // the record the next sample's turn starts from (kept across samples)
  gtavi_trunk_rec rec[GTAVI_TRUNK_RECORDS];
} gtavi_trunk_ctl;

// Player > Telekinesis (only in a build that arms it; player_telekinesis.c). One vehicle or object
// at a time, held by writing its velocity every frame. Nothing else about it is changed (gravity,
// freeze, collision), so there is nothing to put back.
#define GTAVI_TK_TITLE 32  // the hint's title buffer (= GTAVI_OVERLAY_TEXT)
typedef struct {
  int32_t req;  // the row: 1 while the power is on (written by the menu and by Circle / a release)
  int32_t strength;  // the Throw Strength step + 1 (0 = never chosen: GTAVI_TK_STRENGTH_DEFAULT)
  int32_t state;     // GTAVI_TK_S_*: what the row and the hint say now
  int32_t result;    // GTAVI_TK_R_* of the last grab, throw or let-go (the row's tag)
  uint32_t result_tick;
  int32_t capture;    // 1 while L2 / R2 / L3 / Circle are the power's (pad_capture follows)
  int32_t was_on;     // req at the previous tick (the turn-on toast)
  int32_t wait_up;    // 1 until L2 is seen released (no grab from a button already held)
  uint32_t prev_btn;  // the buttons at the previous tick (press edges)
  // The held entity, bound at the grab: handle, CEntity*, model and Looked At kind. Every frame,
  // before the write, it must still resolve to that pointer, exist, have that model and type, not
  // be a mission entity and not be the vehicle you are in.
  uint64_t h[2];
  uint64_t ptr;
  uint64_t model;
  int32_t kind;       // GTAVI_LA_VEHICLE or GTAVI_LA_OBJECT
  uint64_t ped;       // your CPed* when turned on (any other character turns it off)
  int32_t holding;    // 1 while its velocity is written each frame
  int32_t moved;      // 1 once it has moved GTAVI_TK_MOVE_M from where it was grabbed (it follows)
  int32_t dist_step;  // the hold distance (k_tk_dist index; L3 steps it)
  float start[3];     // where it was at the grab
  float at[3];        // where it was at the last reading
  float target[3];    // where the last write sent it
  uint32_t lag;       // frames it was asked to move and has not (GTAVI_TK_MOVE_TICKS ends the grab)
  int32_t throwing;   // frames left to read a throw's speed back (0 = none)
  float throw_mps;    // the speed the throw sent
  float speed;        // the last speed read after the throw
  char title[GTAVI_TK_TITLE];  // the hint's title (the overlay copies it)
  uint32_t grabs, holds, throws, thrown, drops, lost, refusals, not_moved, writes;
} gtavi_tk_ctl;

// Vehicle > Vehicle Weapons (DIAGNOSTIC; vehicle_weapons.c). Holding L3 while driving fires
// the chosen stock weapon from both front corners (FIRE_SINGLE_BULLET); nothing of the game's is
// owned or held, and hits are not read.
#define GTAVI_VW_TITLE 24
#define GTAVI_VW_PARAM_WORDS 28  // FIRE_SINGLE_BULLET's 112-byte parameter block, as 32-bit words
typedef struct {
  int32_t req;         // the row: 1 while on (the menu writes it; release_all clears it)
  int32_t preset;      // the Vehicle Weapon step + 1 (0 = never chosen: GTAVI_VW_PRESET_DEFAULT)
  int32_t state;       // GTAVI_VW_S_*
  int32_t was_on;      // req at the previous tick (the turn-on toast)
  int32_t wait_up;     // 1 until L3 is seen released (no shot from a button already held)
  uint32_t next_tick;  // no volley before this tick (the preset's cadence)
  uint32_t last_tick;  // the tick of the last volley
  uint64_t veh[2];     // the vehicle of the last volley
  uint32_t volleys;    // volleys sent (two shots each)
  uint32_t shots;      // FIRE_SINGLE_BULLET calls
  uint32_t refusals;   // L3 held but the vehicle gave no usable position
  uint32_t params[GTAVI_VW_PARAM_WORDS];  // the block handed to the native (zeroed, then filled)
  char title[GTAVI_VW_TITLE];
} gtavi_vw_ctl;
// Weapons > shot effects: one control per setter with which the game changes the player's impacts.
// Each owns one bit of the player actor's encoded +0x10a pair, where 0 means on (gameplay-params
// "Explosive Rounds" / "Fire Rounds"): bit 0 Explosive Rounds, bit 1 Fire Rounds. The request is
// bound to the actor it was first served on, and counts as ours only when our setter call read back
// on.
typedef struct {
  int32_t req;          // 1 = the user wants it on
  int32_t poke;         // 1 = act on the next tick, not the next readings period
  uint64_t req_actor;   // the actor the request was first served on (0 = not yet)
  int32_t owned;        // 1 = our call turned the bit on for actor: a release is owed
  uint64_t actor;       // the actor we own it on
  int32_t state;        // GTAVI_XR_*
  uint32_t state_tick;  // tick state was set
  int32_t restore;      // GTAVI_XR_RESTORE_* of the latest release
  uint32_t sends;       // setter calls
  uint32_t reasserts;   // turned back on after the game cleared ours
  uint32_t clear_tick;  // first clear of ours in the current window (0 = none)
  int32_t clears;       // clears of ours inside that window
} gtavi_shot_ctl;
#define GTAVI_SHOT_EXPLOSIVE 0
#define GTAVI_SHOT_FIRE 1
#define GTAVI_SHOT_COUNT 2
#define GTAVI_ATMO_COUNT 4
typedef struct {
  int32_t owned;         // 1 => our value reads back in place: the release is owed
  int32_t opt;           // option index of our value (0 = Natural)
  float want;            // our value while owned
  int32_t tried;         // 1 => this walk wrote its release (valid while atmo_walk is current)
  int32_t result;        // GTAVI_ATMO_R_* of the last request
  uint32_t result_tick;  // tick it was reported
  int32_t restore;       // GTAVI_ATMO_RESTORE_* of the last release
  int32_t seen_on;       // last reading: 1 an override is set, 0 none, -1 not read
  float seen;            // its value (valid when seen_on == 1)
  uint32_t sends;        // writes sent (releases included)
} gtavi_atmo_ctl;

// Timed checkpoint courses (World > Activities). The checkpoints are taken in order.
// - One is reached when the segment between two position samples passes within GTAVI_COURSE_RADIUS
//   of it. The radius is 4 m because nothing marks a checkpoint in the world: only the row and the
//   toasts guide the player.
// - A segment counts only when both its UI-clock step and its wall-clock step are 1..250 ms, so a
//   pause, a load or a stall scores nothing. A wall clock that runs backwards (the thread moved to
//   a core with another counter) drops the segment, not the run.
// - A jump of more than GTAVI_COURSE_JUMP_M between two counted samples (a teleport), or another
//   player actor, ends the run.
// - The time is the UI clock: real time, not slow motion. A pause adds at most GTAVI_UI_STEP_MAX_MS
//   per tick.
#define GTAVI_COURSE_MAX 16
typedef struct {
  int32_t id;        // the menu's stable course id (best times are kept per id)
  const char* name;  // static text in the same blob, for toasts
  int32_t count;     // checkpoints, 1..GTAVI_COURSE_MAX
  uint32_t timeout_ms;
  float pts[GTAVI_COURSE_MAX][3];
} gtavi_course_def;
typedef struct {
  gtavi_course_def def;
  int32_t state;  // GTAVI_COURSE_*
  uint32_t state_tick;
  int32_t done;  // checkpoints scored
  uint32_t split_ms[GTAVI_COURSE_MAX];
  uint64_t actor;  // the player CPed* the run belongs to
  uint32_t start_ms, last_ms, last_wall_ms, elapsed_ms;
  float prev[3];
  int32_t have_prev, first_seg;
  float here[3];     // the latest position read
  float to_next_m;   // straight-line distance to the next checkpoint (valid while running)
  float to_next_up;  // the next checkpoint's height above the player (negative = below)
  int32_t to_next_valid;
  int32_t best_id;  // the course the best time is for (0 = none)
  uint32_t best_ms;
  uint32_t samples;   // positions read while running
  uint32_t segments;  // samples whose segment counted
} gtavi_course;

// Runtime display names: one cached copy of a game text label.
#define GTAVI_TEXT_SLOTS 128
#define GTAVI_TEXT_LEN 64
typedef struct {
  uint32_t hash;  // 0 = empty
  int32_t state;  // 1 resolved, 2 miss
  char text[GTAVI_TEXT_LEN];
} gtavi_text_slot;

// Vehicle parts browser. Capacities: parts kept per vehicle (without paint and tracker), categories
// met during a walk, and slots (one runtime-catalog category each, GTAVI_RCAT_CATEGORIES). Any
// category can be a slot, so the last two are the same size. The largest car in the game's files
// has 260 categories, and a car can have a dozen or two more at run time.
#define GTAVI_VPARTS_MAX_PARTS 2048u
#define GTAVI_VPARTS_MAX_CATS 320u
#define GTAVI_VPARTS_MAX_SLOTS 320u
// People > Nearby People: the people around the player, from a read-only walk of the ped pool
// (the vehicle pool's layout and guard), nearest first.
#define GTAVI_NP_MAX 12u
typedef struct {
  uint64_t h[2];  // the script handle (both words)
  uint64_t ptr;   // the CPed* it resolved to at the scan
  uint64_t model;
  float distance;  // metres from the player at the scan
  uint32_t flags;  // GTAVI_NP_F_*
} gtavi_np_entry;
enum {
  GTAVI_PERSON_SRC_NONE = 0,
  GTAVI_PERSON_SRC_NEARBY = 1,
  GTAVI_PERSON_SRC_PICK = 2,
};
typedef struct {
  uint32_t id;   // first member so *(const uint32_t*)row->data remains the list id
  uint32_t src;  // GTAVI_PERSON_SRC_*
  uint64_t h[2];
  uint64_t ptr;
  uint64_t model;
} gtavi_person_ref;
#define GTAVI_VPARTS_STOCK_VEH 4u  // vehicles whose "as found" parts are remembered
// gtavi_vparts_stock.incomplete: what a restore of the whole car cannot put back.
#define GTAVI_VPARTS_LACKS_PARTS 1u  // it has, or can have, a category that is not recorded
#define GTAVI_VPARTS_LACKS_PAINT 2u  // its original paint was forgotten for another car's
// One vehicle's "as found" parts: the readback of each slot the first time the worker read it,
// bound to the vehicle's handle, address, entity id and model.
typedef struct {
  uint64_t veh[2];  // 0,0 = free
  uint64_t ent;
  uint64_t model;
  uint32_t id;
  uint32_t used_tick;  // LRU
  uint32_t n;          // categories recorded
  uint32_t incomplete;  // GTAVI_VPARTS_LACKS_*
  uint32_t changed;     // a part change was sent to this car
  uint32_t coat[8];     // per paint zone, for a recorded coat: the one before the menu's paint
  uint32_t cat[GTAVI_VPARTS_MAX_SLOTS];
  uint32_t tok[GTAVI_VPARTS_MAX_SLOTS];  // 0 = nothing was fitted
} gtavi_vparts_stock;

#define GTAVI_SP_COMBOS 8u   // nearest-ped search probe: flag combinations (diagnostic only)

// System keyboard (gtavi_syskb_*): the platform functions the loader resolves in the game process
// (kernel_dynlib_dlsym), in sk_fn order, and the text bound.
enum {
  GTAVI_SK_FN_INIT = 0,     // sceImeDialogInit(param*, ext*) -> rc
  GTAVI_SK_FN_STATUS,       // sceImeDialogGetStatus() -> 0 none, 1 running, 2 finished, < 0 error
  GTAVI_SK_FN_RESULT,       // sceImeDialogGetResult(result*) -> rc; result +0 outcome
  GTAVI_SK_FN_TERM,         // sceImeDialogTerm() -> rc
  GTAVI_SK_FN_ABORT,        // sceImeDialogAbort() -> rc (stock never imports it)
  GTAVI_SK_FN_PANEL,        // sceImeDialogGetPanelSize(param*, u32* w, u32* h) -> rc
  GTAVI_SK_FN_DIALOG_USED,  // sceCommonDialogIsUsed() -> bool
  GTAVI_SK_FN_USER,         // sceUserServiceGetForegroundUser(i32*) -> rc
  GTAVI_SK_FNS
};
#define GTAVI_SK_MAX_UNITS \
  127u  // characters (the stock open allows 511; menu names are far shorter)

// Wardrobe Witness (gtavi_cs_witness_*; contract with the API below): one labelled snapshot's
// summary, kept in worker memory. The rows themselves are in the diagnostic blob's table
// (gtavi_csw_table, address csw_tab_addr).
#define GTAVI_CSW_LABELS 3u  // A, B, C
#define GTAVI_CSW_MODES 3u   // copy modes 0 (current), 1 (base), 2 (both row classes)
typedef struct {
  uint32_t status;         // GTAVI_CSW_S_*
  uint32_t refused;        // GTAVI_CSW_REF_* (status REFUSED: nothing was read)
  uint32_t flags;          // GTAVI_CSW_F_*
  uint32_t tick;           // tick_count when taken
  uint32_t seq;            // csw_seq of this snapshot (1, 2, ...)
  uint32_t pre_aux_fresh;  // bit per mode: the pre-copy aux was the fresh collection's own record
  uint64_t model;          // GET_ENTITY_MODEL on the player at the snapshot (else the last sample)
  uint64_t ped[2];         // the player handle, both words
  uint64_t cped;           // the CPed* the player global held
  int32_t handle[GTAVI_CSW_MODES];          // each mode's fresh collection (gen << 16 | index)
  int32_t mode_result[GTAVI_CSW_MODES];     // GTAVI_CS_R_*
  uint32_t mode_total[GTAVI_CSW_MODES];     // rows the collection held
  uint32_t mode_kept[GTAVI_CSW_MODES];      // rows kept in the table (<= GTAVI_CSW_ROWS)
  uint32_t pre_rows[GTAVI_CSW_MODES];       // rows in the fresh collection before its copy (0)
  uint32_t pre_aux[GTAVI_CSW_MODES];        // auxiliary records before its copy, both streams (0)
  uint32_t aux_n[GTAVI_CSW_MODES][2];       // auxiliary records after the copy, per stream
  uint64_t digest[GTAVI_CSW_MODES];         // every row read, order free (a multiset digest)
  uint64_t aux_digest[GTAVI_CSW_MODES][2];  // per stream: records order free, values in order
  int32_t fit_result;                       // GTAVI_CSW_FR_*
  uint32_t fit_total, fit_kept;
  uint32_t fit_reserved;
  uint64_t fit_digest;       // every four-word row read, order free
  int32_t aux_result[2];     // the mode-2 collection's streams (kept in the table): GTAVI_CSW_AR_*
  uint32_t rec_kept[2];      // records kept (<= GTAVI_CSW_RECS)
  uint32_t vals_total[2];    // values over every record read
  uint32_t vals_kept[2];     // values kept (<= GTAVI_CSW_VALS)
  uint32_t len_over_cap[2];  // records whose length exceeded their capacity
} gtavi_csw_snap;

// The character a held per-character setter was last sent to: its CPed* (identity) and its handle
// (the release target once another character is played). ped 0 = not recorded.
typedef struct {
  uint64_t ped;
  uint64_t h[2];
} gtavi_applied_ped;

// Whom a question about the character's own cash or level, or about the area around them, was asked
// for: the character played when it opened, with the model and the story character key of that
// moment. All 0 = it could not be read, so nothing may be answered. The key alone is 0 for a player
// without a story record (a person off the street).
typedef struct {
  gtavi_applied_ped who;
  uint64_t model;
  uint32_t key;
  int32_t clear_kinds;  // Clear Area: the GTAVI_CLEAR_K_* the question names (0 = another question)
  int32_t placed;       // Clear Area: 1 = `at` was read
  float at[3];          // where the character stood when it opened
} gtavi_asked;

#define GTAVI_SHOT_FORMER_MAX 4u
typedef struct {
  gtavi_applied_ped owed_actor;
  uint32_t id;
  int32_t owed_restore;
} gtavi_shot_release;

typedef struct {
  uint64_t handle[2];
  uint32_t actor_id, req_id;  // the pool can reuse a character's address
  uint32_t count;
  gtavi_shot_release former[GTAVI_SHOT_FORMER_MAX];
} gtavi_shot_history;

// One observation per worker tick, available by the start of menu input. A generation can
// identify a display cache only while coherent; a pending release keeps its own original target.
typedef struct {
  gtavi_applied_ped observed;
  uint64_t resolved;
  uint64_t generation;
  uint32_t coherent;
} gtavi_played_identity;

// Play As a Model's copy as it was identified at its take: removal is sent to that actor id only
// while it still is this spawned person (model, both handle words, CPed*).
typedef struct {
  uint32_t id;
  uint32_t leave_tick;  // once it is to go: the first update its removal is asked for in
  uint64_t model;
  uint64_t h[2];
  uint64_t ptr;
} gtavi_pa_copy;

typedef struct {
  uint64_t identity_generation;
  uint32_t tick;
  uint32_t player_id;
  uint32_t player_token;
  int32_t slot0_kind;
  uint32_t slot0_leader;
  int32_t player_group_count;
  int32_t player_group_index;
  uint64_t group[2];
} gtavi_regroup_read;

enum {
  GTAVI_HOLD_SAMPLE_IDLE,
  GTAVI_HOLD_SAMPLE_READY,
  GTAVI_HOLD_SAMPLE_LOADING,
  GTAVI_HOLD_SAMPLE_TRANSITION,
};

#define GTAVI_GOD_RELEASE_SLOTS 4u
typedef struct {
  gtavi_applied_ped target;
  uint64_t owner;
  uint32_t owner_id;
  uint32_t left;
} gtavi_god_release;

#define GTAVI_PAD_RAW_N 32  // GTAVI_PAD_RAW_LEN (input-params.h; checked in worker_tick.c)

#define GTAVI_SELF_RESULT_SLOTS 6  // indexed by the bit in GTAVI_SELF_REQ_*

// Only ownership travels with the other car. The one running change stays in the worker.
typedef struct {
  uint64_t paint_veh[2], paint_veh_ent, paint_veh_model;
  uint32_t paint_veh_id, paint_saved, paint_ours, paint_restore_pending;
  uint32_t vp_lv_owed, vp_lv_conflict;
  uint32_t paint_orig[8], paint_cur[8], paint_orig_layer[8], paint_cur_layer[8];
  uint32_t paint_orig_type[8], paint_cur_type[8], paint_seen[8][3];
} gtavi_paint_record;

// One saved-build paint step may write its base and coat on separate ticks.
typedef struct {
  int32_t zone;
  uint32_t active;
  uint16_t posted, seen;  // three part bits each
  uint32_t before[3], want[3], cur[3], ours;
} gtavi_saved_paint_step;

// Respray settlement is local to a vehicle. Keep unfinished originals available for a later retry.
#define GTAVI_PAINT_RECOVERY_MAX 4
typedef struct {
  uint64_t vehicle[2];
  uint64_t entity;
  uint32_t entity_id;
  int32_t kind;
  int32_t index;
  uint32_t seen;
  uint32_t before[3][3];
  gtavi_saved_paint_step saved_step;
} gtavi_paint_recovery;

typedef struct {
  int32_t collection;
  uint32_t count;
  uint8_t held;
  uint8_t changed;
  uint8_t unresolved;
  uint8_t auto_tried;
  uint64_t prepared_q;
  uint32_t prepared_d;  // nonzero while an unapplied restore's request is retained
  uint8_t lost;           // a look of this character's was never given back: no stop is clean
#define GTAVI_CS_LOST_FIRST 2u  // of `lost`: its first original, remembered (gtavi_cs_first_keep)
#define GTAVI_CS_LOST_STAY 4u   // of `lost`: the menu's change may stay (gtavi_cs_clothes_dropped)
  uint8_t game_changed;   // a kept look was let go: the game had changed the clothes
  uint8_t other_seen;     // other clothes than the menu left were read: Look says so
} gtavi_cs_original;

enum {
  GTAVI_CS_AP_IDLE = 0,
  GTAVI_CS_AP_REQUESTED,
  GTAVI_CS_AP_POLL,
  GTAVI_CS_AP_VERIFY,
  GTAVI_CS_AP_DRAIN,  // a stream that will not be applied settles before its collection is released
};

typedef enum {
  GTAVI_RELEASE_NOTHING,
  GTAVI_RELEASE_WAITING,
  GTAVI_RELEASE_VERIFIED,
  GTAVI_RELEASE_UNCONFIRMED,
  GTAVI_RELEASE_REFUSED,
} gtavi_release_outcome;
