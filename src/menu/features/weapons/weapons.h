// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) RaringM
#pragma once

// Weapons page: what its rows and the worker share. In this family "with you" (carried) and "owned"
// are two different readings: the game keeps a record of every weapon a character owns, and only
// some of those are carried.

#include "menu/core/worker_core.h"

#include "menu/core/blob_linkage.h"

#ifdef __cplusplus
extern "C" {
#endif

// --- Weapon Browser: give, carry, equip ---
// The add-item operation the game's scripts submit for a weapon (offsets in the block):

#define GTAVI_WGIVE_OP_TYPE 0x00u    // its type ([desc + 0x10] = type hash)
#define GTAVI_WGIVE_OP_REASON 0x08u  // u32: GTAVI_INV_REASON_LOADOUT
#define GTAVI_WGIVE_OP_P13 0x0cu     // u32: zero in every stock caller
#define GTAVI_WGIVE_OP_TAG 0x10u     // u32: GTAVI_INV_TAG_PROGRESSION
#define GTAVI_WGIVE_OP_GUID 0x14u    // 16 bytes: empty, skipped by the marshal
#define GTAVI_WGIVE_OP_ITEM 0x24u    // u32: the weapon's spec hash
#define GTAVI_WGIVE_OP_COUNT 0x28u   // i32: 1
#define GTAVI_WGIVE_OP_PARENT 0x2cu  // 16 bytes: the weapon container's GUID
#define GTAVI_WGIVE_OP_SLOT 0x3cu    // u32: GTAVI_SLOT_OWNED_WEAPONS
#define GTAVI_WGIVE_OP_PATHSET 0x40u  // i32: -1 with a parent given
#define GTAVI_WGIVE_OP_P11 0x44u      // u8: 0
#define GTAVI_WGIVE_OP_SUB 0x48u      // pointer: 0
#define GTAVI_WGIVE_DESC_HASH 0x10u   // offset of the type hash in the 0x18-byte type
#define GTAVI_WGIVE_OWNED_MAX 128u    // owned weapons read per check; more = refused
// 0: into the weapon container's owned slot, as the game's scripts do. 1, which no build uses: no
// parent, placed by the item's default pathset.
#ifndef GTAVI_WGIVE_PATHSET_PLACEMENT
#define GTAVI_WGIVE_PATHSET_PLACEMENT 0
#endif

#define GTAVI_AMMO_SPECS_PER_FRAME 8
#define GTAVI_WGIVE_IDLE 0
#define GTAVI_WGIVE_VERIFY 1           // sent; reading it back
#define GTAVI_WGIVE_VERIFY_FRAMES 60u  // how long it reads
#define GTAVI_WGIVE_R_NONE 0
#define GTAVI_WGIVE_R_DONE 1          // you carry it (the ammo refill follows)
#define GTAVI_WGIVE_R_DISABLED 2      // not in this build
#define GTAVI_WGIVE_R_BUSY 3          // another give is running
#define GTAVI_WGIVE_R_NOT_READY 4     // no player
#define GTAVI_WGIVE_R_CHARACTER 5     // not a character's own inventory
#define GTAVI_WGIVE_R_MISSION 6       // a mission inventory is in use
#define GTAVI_WGIVE_R_NOT_COVERED 7   // not a firearm
#define GTAVI_WGIVE_R_NOT_IN_BUILD 8  // invalid item key or no usable default pathset
#define GTAVI_WGIVE_R_OWNED 9         // you carry it already
#define GTAVI_WGIVE_R_REFUSED 10      // the game refused it
#define GTAVI_WGIVE_R_TIMEOUT 11      // nothing changed in time
#define GTAVI_WGIVE_R_CHANGED 12      // another character
#define GTAVI_WGIVE_R_STOPPED 13      // release_all
#define GTAVI_WGIVE_R_NO_CONTAINER 14  // the character's weapons could not be read
#define GTAVI_WGIVE_R_ELSEWHERE 15     // not owned, but a record of it exists somewhere
// Owned and carried are two things: only a weapon that is carried can be used.
#define GTAVI_WGIVE_R_STORED 16        // owned now, but not carried
#define GTAVI_WGIVE_R_OWNED_STORED 17  // refused: owned already, not carried
#define GTAVI_WGIVE_R_LAST GTAVI_WGIVE_R_OWNED_STORED
// Give catalog entry `index`. 1 when accepted. What it adds is saved with the game and has no undo.
int gtavi_wgive_request_entry(gtavi_worker_mem* m, int32_t index);
// The state of an entry's give, by its id (the spec).
void gtavi_wgive_op(const gtavi_worker_mem* m, uint32_t entry_id, gtavi_op_state* out);
// The Weapon Browser's card. Each reading is -1 unknown, 0 or 1, and none follows from another.
typedef struct {
  int8_t owned;     // the character's own inventory has it; -1 in a mission inventory
  int8_t located;   // always -1: not read
  int8_t with_you;  // carried (HAS_PED_GOT_WEAPON)
  int8_t on_wheel;  // always -1: not read
  uint32_t gen;     // moves when a reading changes
} gtavi_weapon_state_info;
#define GTAVI_WS_PERIOD 15u  // ticks between samples
// The card for catalog entry `entry`. Only the entry asked for last is read, so ask for the open
// card, not for rows. 1 = read, 0 = not yet, -1 = unavailable.
int gtavi_weapon_state(void* user, int32_t entry, gtavi_weapon_state_info* out);
// Its owned reading, without asking; -1 when another entry is the one read.
int gtavi_weapon_owned_peek(const void* user, int32_t entry);

// Moves with the character played; 0 = not known now.
GTAVI_SHARED uint64_t gtavi_weapon_player_generation(const gtavi_worker_mem* m);

// Which weapons are carried. While asked for, the whole catalog is read GTAVI_WSC_PER_TICK entries
// a tick, again GTAVI_WSC_REST ticks after a full pass, and the weapon in hand every
// GTAVI_WSC_HAND_PERIOD ticks. Another character resets every reading to unknown.
#define GTAVI_WSC_PER_TICK 8u
#define GTAVI_WSC_REST 30u
#define GTAVI_WSC_HAND_PERIOD 5u
// Is `entry` carried: 1, 0, or -1 unknown. Asks.
int gtavi_weapon_carried(void* user, int32_t entry);
// The weapon in hand: 1 with its spec, 0 unknown (which does not mean empty hands), -1 unavailable.
// Asks.
int gtavi_weapon_in_hand(void* user, uint32_t* spec);
// Forget the readings and start over: for a page whose action depends on what is carried now.
void gtavi_weapon_scan_restart(void* user);
// How many entries are read, and the readings' generation.
uint32_t gtavi_weapon_scan_known(const void* user, uint32_t* gen);

// Equip: take a carried weapon in hand, as the weapon wheel does. DONE when it reads in hand.
// Nothing is put back.
#define GTAVI_WEQ_VERIFY_FRAMES 60u
enum {
  GTAVI_WEQ_R_NONE = 0,
  GTAVI_WEQ_R_PENDING,       // sent, being read
  GTAVI_WEQ_R_DONE,          // it reads in hand
  GTAVI_WEQ_R_ALREADY,       // it was in hand already: nothing sent
  GTAVI_WEQ_R_NOT_WITH_YOU,  // not carried: nothing sent
  GTAVI_WEQ_R_UNCONFIRMED,   // sent; it never read in hand
  GTAVI_WEQ_R_CHARACTER,     // another character
  GTAVI_WEQ_R_UNAVAILABLE,   // natives or the player not readable
  GTAVI_WEQ_R_STOPPED,       // retirement
};
// Equip a catalog entry. 1 when accepted.
int gtavi_weapon_equip_request(void* user, int32_t entry);
// The state of an entry's equip, by its id (the spec).
void gtavi_weapon_equip_op(const void* user, uint32_t entry_id, gtavi_op_state* out);
// The spec being equipped, 0 = none.
uint32_t gtavi_weapon_equip_busy(const void* user);

// Add: carry a weapon the character owns, by asking the game to retrieve it from its record. Only a
// give the player confirmed may first create a missing record. A full weapon class refuses. The
// game only queues the retrieve, so the result is VERIFIED when the weapon reads as carried,
// whatever the call returned. Nothing is put back.
#define GTAVI_WGI_VERIFY_FRAMES 60u
enum { GTAVI_WGI_IDLE = 0, GTAVI_WGI_GIVE, GTAVI_WGI_VERIFY };
enum {
  GTAVI_WGI_R_NONE = 0,
  GTAVI_WGI_R_PENDING,       // waiting for the give, or sent and being read
  GTAVI_WGI_R_ALREADY,       // carried already: nothing sent
  GTAVI_WGI_R_NO_RECORD,     // not owned, and no give created it
  GTAVI_WGI_R_CLASS_FULL,    // no room in its weapon class: nothing sent
  GTAVI_WGI_R_REFUSED,       // the game refused it
  GTAVI_WGI_R_VERIFIED,      // sent, and carried
  GTAVI_WGI_R_UNVERIFIED,    // sent, but never read as carried
  GTAVI_WGI_R_BUSY,          // another request or give was running
  GTAVI_WGI_R_UNAVAILABLE,   // a native, the player or their own inventory is missing
  GTAVI_WGI_R_RECORD,        // its record is not clear: several, or it did not read
  GTAVI_WGI_R_GIVEN,         // carried once the give had finished: nothing more sent
  GTAVI_WGI_R_CHARACTER,     // another character meanwhile
  GTAVI_WGI_R_STOPPED,       // retirement
  GTAVI_WGI_R_MISSION,       // a mission holds the player's weapons: nothing sent
  GTAVI_WGI_R_DEAD,          // the player is dead or dying: a list run stops there
  GTAVI_WGI_R_ADD_MISSING,   // Add found no owned record; a give can create one
  GTAVI_WGI_R_CARRIED_ONLY,  // carried, but not owned
};
// `allow_give`: the player confirmed that a missing record may be created.
void gtavi_feature_weapon_give_inventory(void* user, int32_t value, int allow_give);
// The state of an entry's Add (GTAVI_WGI_R_*), by its id (the spec).
int32_t gtavi_weapon_give_inventory_result(const void* user, uint32_t entry_id);
// Add All Owned: the same for every owned weapon, one after the other. Another character, Turn Off
// All and retirement cancel the rest.
enum {
  GTAVI_WGI_ALL_IDLE = 0,
  GTAVI_WGI_ALL_RUNNING,
  GTAVI_WGI_ALL_FINISHED,
  GTAVI_WGI_ALL_CANCELLED,
};
void gtavi_feature_weapon_give_inventory_all(int row, int32_t value, void* user);
// GTAVI_WGI_ALL_* and the last run's counters; each pointer may be NULL.
int32_t gtavi_weapon_give_inventory_all_state(const void* user, uint32_t* total, uint32_t* done,
                                              uint32_t* ok, int32_t* last_fail);
// Give All: Add All Owned that first gives the firearms the character does not own. A weapon whose
// class is full is then owned but not carried (gtavi_wgi_all_full counts them).
void gtavi_feature_weapon_give_all(int row, int32_t value, void* user);
// 1 when the run, running or just ended, is a Give All.
int gtavi_weapon_give_all_mode(const void* user);
// The same run over a list (a saved loadout): the given specs in order, never creating one. Returns
// NONE when it started, else why not.
#define GTAVI_WGI_LIST_MAX 16u
// Why the player may not be handed weapons now (GTAVI_WGI_R_STOPPED, _MISSION or _DEAD), or NONE.
// Calls natives: game thread only.
int32_t gtavi_wgi_refusal(gtavi_worker_mem* m);
int32_t gtavi_weapon_add_list(void* user, const uint32_t* specs, uint32_t n);
// The result for the k-th spec of the last list run, NONE when not reached.
int32_t gtavi_weapon_add_list_result(const void* user, uint32_t k);

// Why entry `index` cannot be given now, or NULL. Only for a build with the give.
const char* gtavi_wgive_entry_unavailable(const gtavi_worker_mem* m, int32_t index);
GTAVI_SHARED void gtavi_weapon_give_drop(gtavi_worker_mem* m);
GTAVI_SHARED gtavi_job_phase gtavi_weapon_give_job_state(const gtavi_worker_mem* m);
GTAVI_SHARED void gtavi_weapon_give_release(gtavi_worker_mem* m);
GTAVI_SHARED int32_t gtavi_wgive_entry_count(void);
GTAVI_SHARED void gtavi_worker_wequip(gtavi_worker_mem* m);
GTAVI_SHARED void gtavi_worker_wgi(gtavi_worker_mem* m);
GTAVI_SHARED void gtavi_worker_wgi_all(gtavi_worker_mem* m);
GTAVI_SHARED void gtavi_worker_wgive(gtavi_worker_mem* m);
GTAVI_SHARED void gtavi_worker_wscan(gtavi_worker_mem* m);
GTAVI_SHARED void gtavi_worker_wstate(gtavi_worker_mem* m);
// For the pages: whether Give and Add are in this build, Add's request, and the counters of a run.
GTAVI_SHARED int32_t gtavi_wgive_enabled(const void* user);
GTAVI_SHARED int32_t gtavi_wgi_enabled(const void* user);
GTAVI_SHARED uint32_t gtavi_wgi_req(const void* user);
GTAVI_SHARED uint32_t gtavi_wgi_state(const void* user);
GTAVI_SHARED uint32_t gtavi_wgi_spec(const void* user);
GTAVI_SHARED uint32_t gtavi_wgi_all_runs(const void* user);
GTAVI_SHARED uint32_t gtavi_wgi_all_full(const void* user);
GTAVI_SHARED uint32_t gtavi_wgi_all_unowned(const void* user);
// The two kinds of inventory id.
GTAVI_SHARED int gtavi_wgive_char_inv(uint32_t inv);
GTAVI_SHARED int gtavi_wgive_mission_inv(uint32_t inv);
// Shared with the weapon stow: a give is running; the natives are bound; the character's inventory
// and its weapon container (wgive_wc_guid); how many records of `spec` it has, and the GUID when it
// is one; whether a GUID is still that weapon's record.
GTAVI_SHARED int gtavi_wgive_busy(const gtavi_worker_mem* m);
GTAVI_SHARED int gtavi_wgi_natives(const gtavi_worker_mem* m);
GTAVI_SHARED int gtavi_wgi_open(gtavi_worker_mem* m, const uint64_t h[2], uint32_t* inv);
GTAVI_SHARED int gtavi_wgi_find(gtavi_worker_mem* m, uint32_t inv, uint32_t spec, uint32_t* guid);
GTAVI_SHARED int gtavi_wgi_record_is(gtavi_worker_mem* m, uint32_t inv, const uint32_t guid[4],
                                     uint32_t spec);
// The game's own test for a usable pathset: neither 0 nor -1.
GTAVI_SHARED int gtavi_pathset_ok(uint32_t pathset);
// An item's default pathset.
GTAVI_SHARED uint32_t gtavi_wgive_pathset(gtavi_worker_mem* m, uint32_t spec);
// An add-item operation, for a weapon give and for Add to Pocket Cash. The other fields are zero.
typedef struct {
  uint32_t reason;
  uint32_t tag;
  uint32_t item;           // item key
  int32_t count;           // at least 1
  const uint32_t* parent;  // the parent's GUID, 4 words; NULL = empty
  uint32_t slot;           // 0 when a pathset places it
  uint32_t pathset;        // -1 when a parent is given
} gtavi_inv_add;
// Fill the operation (GTAVI_WGIVE_OP_SIZE bytes) and its type (0x18 bytes) from `a`.
GTAVI_SHARED void gtavi_inv_add_op_build(uint64_t* op_words, uint64_t* desc_words,
                                         const gtavi_inv_add* a);
// Submit it. The return value is a refusal when it equals *fail_out.
GTAVI_SHARED uint64_t gtavi_inv_add_op_submit(gtavi_worker_mem* m, uint32_t inv, const uint64_t* op,
                                              uint32_t* fail_out);
// The weapon in hand of ped h; 0 = no answer, which does not mean empty hands.
GTAVI_SHARED uint32_t gtavi_wsc_read_hand(gtavi_worker_mem* m, const uint64_t h[2]);

#define GTAVI_WGIVE_CLASS_LIMIT 8u  // catalog classes below this are firearms, which a give covers

// --- Saved Loadouts. The page makes the record from its own readings; the worker stores, deletes
// and renames it. One request at a time: 1 = queued, 0 = refused.
#define GTAVI_LO_REQ_SAVE 1u
#define GTAVI_LO_REQ_DELETE 2u
#define GTAVI_LO_REQ_RENAME 3u
#define GTAVI_LO_R_NONE 0
#define GTAVI_LO_R_SAVED 1
#define GTAVI_LO_R_DELETED 2
#define GTAVI_LO_R_RENAMED 3
#define GTAVI_LO_R_FULL 4                // all GTAVI_PREFS_LOADOUTS are used
int gtavi_loadout_save(void* user, const gtavi_saved_loadout* l);
int gtavi_loadout_delete(void* user, int32_t index);
// The text is cleaned first; nothing left refuses.
int gtavi_loadout_rename(void* user, int32_t index, const char* text);
// The last request's result while recent, and in *index (may be NULL) the loadout it left, -1 =
// none.
int32_t gtavi_loadout_result(const void* user, int32_t* index);
int gtavi_loadout_busy(const void* user);
GTAVI_SHARED int gtavi_loadout_saving(const void* user);  // 1 while a save waits
GTAVI_SHARED void gtavi_worker_loadouts(gtavi_worker_mem* m);

// --- Refill Ammo and the stock loadouts ---

void gtavi_refill_ammo_op(void* user, gtavi_op_state* out);
#define GTAVI_REFILL_R_NONE 0
#define GTAVI_REFILL_R_DONE 1
#define GTAVI_REFILL_R_NONE_HELD 2  // no firearm carried
#define GTAVI_REFILL_R_NOT_READY 3  // the natives are unbound
#define GTAVI_REFILL_R_PARTIAL 4    // some filled, some maximums did not read
#define GTAVI_REFILL_R_UNREAD 5     // no maximum could be read
#define GTAVI_REFILL_R_CHANGED 6    // another character meanwhile: stopped there
#define GTAVI_REFILL_R_NO_PLAYER 7  // no character when it was asked for
extern const int32_t gtavi_firearm_spec_count;
extern const uint32_t gtavi_loadouts[];
extern const int32_t gtavi_loadout_count;
extern const uint32_t gtavi_loadout_probes[];  // a weapon each loadout gives, to check it by
void gtavi_feature_refill_ammo(int row, int32_t value, void* user);
GTAVI_SHARED uint32_t gtavi_loadout_probe(uint32_t lo);
GTAVI_SHARED void gtavi_weapon_refill_drop(gtavi_worker_mem* m);
GTAVI_SHARED void gtavi_worker_infinite_ammo(gtavi_worker_mem* m);
GTAVI_SHARED void gtavi_worker_refill(gtavi_worker_mem* m);

// --- Return to Remembered Weapon ---
// Remember keeps the very item in hand, not only its type. Return selects that item if the game
// says it can be equipped, and is DONE when it reads in hand; another weapon of the same type does
// not count. Playing another character forgets it. Nothing is created or put back.
#define GTAVI_WRET_VERIFY_FRAMES 60u
enum { GTAVI_WRET_REQ_NONE = 0, GTAVI_WRET_REQ_REMEMBER, GTAVI_WRET_REQ_RETURN };
enum {
  GTAVI_WRET_R_NONE = 0,
  GTAVI_WRET_R_PENDING,      // selected, being read
  GTAVI_WRET_R_REMEMBERED,   // it was read
  GTAVI_WRET_R_RETURNED,     // it reads in hand
  GTAVI_WRET_R_ALREADY,      // it was selected already: nothing sent
  GTAVI_WRET_R_EMPTY_HAND,   // remember: nothing in hand
  GTAVI_WRET_R_NOTHING,      // return: nothing remembered
  GTAVI_WRET_R_GONE,         // return: it cannot be equipped now
  GTAVI_WRET_R_UNCONFIRMED,  // return: selected, but it never read in hand
  GTAVI_WRET_R_CHARACTER,    // another character: forgotten
  GTAVI_WRET_R_UNAVAILABLE,  // natives or the player not readable
  GTAVI_WRET_R_STOPPED,      // retirement
};
void gtavi_weapon_remember_request(void* user);
void gtavi_weapon_return_request(void* user);
// `row`: GTAVI_WRET_REQ_REMEMBER or _RETURN.
void gtavi_weapon_return_op(void* user, int32_t row, gtavi_op_state* out);
// The remembered weapon's spec; 0 = none, or unknown when *held is 1.
uint64_t gtavi_weapon_remembered(void* user, int32_t* held);
const char* gtavi_weapon_return_unavailable(void* user);
GTAVI_SHARED void gtavi_worker_weapon_return(gtavi_worker_mem* m);
GTAVI_SHARED gtavi_job_phase gtavi_weapon_return_job_state(const gtavi_worker_mem* m);
GTAVI_SHARED void gtavi_weapon_return_job_stop(gtavi_worker_mem* m);

// --- Explosive Rounds and Fire Rounds (gtavi_shot_ctl) ---

#define GTAVI_XR_OFF 0          // off
#define GTAVI_XR_ON 1           // on, and it reads so
#define GTAVI_XR_GAME 2         // asked for, but a script already has it on: left alone
#define GTAVI_XR_WAITING 3      // asked for, but the character cannot be read now
#define GTAVI_XR_NOT_TAKEN 4    // set, but it did not read so: dropped
#define GTAVI_XR_TAKEN 5        // the game kept turning it off: dropped
#define GTAVI_XR_UNAVAILABLE 6  // not in this build
#define GTAVI_XR_CHANGED 7      // another character: dropped, never carried over
#define GTAVI_XR_RESTORE_NONE 0
#define GTAVI_XR_RESTORE_OK 1            // off, on the same character
#define GTAVI_XR_RESTORE_MISMATCH 2      // cleared, but it still reads on
#define GTAVI_XR_RESTORE_UNRESOLVED 3    // the character could not be read
#define GTAVI_XR_RESTORE_DOUBLE_SHORT 4  // left on: the shotgun in hand has the effect itself
#define GTAVI_XR_RESTORE_GONE 5          // the character no longer exists
#define GTAVI_XR_CLEARS_MAX 3  // how often the game may turn it off in the window before we stop
#define GTAVI_XR_CLEAR_WINDOW 900u           // ticks
#define GTAVI_DOUBLE_SHORT_SPEC 0xdd26fa33u  // WEAPONSPEC_SHOTGUN_DOUBLE_SHORT
// How the game encodes a flag byte b with its key byte k: with r = ror8(k, 1) and n = (r & 3) + 5,
// the value is rol8(b ^ r, n).
static inline uint32_t gtavi_sfx_decode(uint8_t b, uint8_t k) {
  const uint8_t r = (uint8_t)((k >> 1) | (k << 7));
  const uint8_t x = (uint8_t)(b ^ r);
  const uint32_t n = (4u + (r & 3u) + 1u) & 7u;
  return (uint8_t)((x << n) | (x >> ((8u - n) & 7u)));
}
void gtavi_feature_explosive_rounds(int row, int32_t value, void* user);
void gtavi_explosive_rounds_op(const gtavi_menu_item* it, gtavi_op_state* out, void* user);
const char* gtavi_explosive_rounds_unavailable(void* user);
void gtavi_feature_fire_rounds(int row, int32_t value, void* user);
void gtavi_fire_rounds_op(const gtavi_menu_item* it, gtavi_op_state* out, void* user);
const char* gtavi_fire_rounds_unavailable(void* user);
extern int32_t gtavi_menu_explosive_rounds;  // the row's value
extern int32_t gtavi_menu_fire_rounds;       // the row's value
// One of the two (GTAVI_SHOT_EXPLOSIVE, GTAVI_SHOT_FIRE), read only.
GTAVI_SHARED const gtavi_shot_ctl* gtavi_shot_of(const void* user, int k);
GTAVI_SHARED void gtavi_worker_xr(gtavi_worker_mem* m);  // every tick

// --- Weapon pickup, a diagnostic (GTAVI_ARM_DIAG_PICKUP) ---

// A placed pickup is created and removed under the same live home script, because the game ties it
// to the script that made it and may remove it when that script ends.
//
// The placement can outlast the object on the ground. A collection is credited only if the same
// player first reads as carrying the weapon when the placement, or its object seen before,
// disappears while the owner script is still there. Removing a pickup does not take back a
// collected weapon.
enum { GTAVI_PK_REQ_NONE = 0, GTAVI_PK_REQ_DROP, GTAVI_PK_REQ_REMOVE };
enum { GTAVI_PK_S_NONE = 0, GTAVI_PK_S_PLACED, GTAVI_PK_S_REMOVING, GTAVI_PK_S_UNCONFIRMED };
enum {
  GTAVI_PK_R_NONE = 0,
  GTAVI_PK_R_PLACED,          // created, and it exists
  GTAVI_PK_R_NOT_PLACED,      // it was not created
  GTAVI_PK_R_COLLECTED,       // ours went, and the player now carries the weapon
  GTAVI_PK_R_GONE,            // ours went, and the player does not carry it
  GTAVI_PK_R_REMOVED,         // removed
  GTAVI_PK_R_UNCONFIRMED,     // removed, but it still exists after the wait
  GTAVI_PK_R_OWNER_GONE,      // its owner script ended
  GTAVI_PK_R_REFUSED_OWNER,   // no owner script to create it under
  GTAVI_PK_R_REFUSED_HAVE,    // you already carry that weapon
  GTAVI_PK_R_REFUSED_PLACE,   // no player, in a vehicle, or no position
  GTAVI_PK_R_ALREADY,         // one of ours is already out
  GTAVI_PK_R_PLAYER_CHANGED,  // another character: no longer judged
  GTAVI_PK_R_GONE_HAS,  // carried, but the owner script ended too: that alone would look the same
  GTAVI_PK_R_GONE_HAD,  // carried before ours went: it came from something else
  GTAVI_PK_R_STOPPED,   // stopped before it was created
};
#define GTAVI_PK_CHECK_TICKS 15u
#define GTAVI_PK_REMOVE_TICKS 60u
#define GTAVI_PK_AHEAD 2.0f
#define GTAVI_PK_KINDS 95                     // = GTAVI_WEAPON_COUNT
const char* gtavi_pickup_name(int32_t kind);  // 0 = no such kind
int gtavi_pickup_tested(int32_t kind);        // 1 = placed and taken in the game before
const char* gtavi_pickup_unavailable(void* user);
int gtavi_pickup_drop(void* user, int32_t kind);
int gtavi_pickup_remove(void* user);
int32_t gtavi_pickup_state(void* user);  // GTAVI_PK_S_*
void gtavi_pickup_op(void* user, gtavi_op_state* out);
GTAVI_SHARED void gtavi_worker_pickup(gtavi_worker_mem* m);
GTAVI_SHARED gtavi_job_phase gtavi_pickup_job_state(const gtavi_worker_mem* m);
GTAVI_SHARED void gtavi_pickup_job_stop(gtavi_worker_mem* m);

#ifdef __cplusplus
}
#endif
