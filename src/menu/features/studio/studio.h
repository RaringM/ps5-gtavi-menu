// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) RaringM
#pragma once

// Character Studio: reading, changing and restoring how the player's character looks. A look in
// this game is a collection of {item, state} rows (a garment and its colourway or condition). What
// the pages and the worker share.

#include "menu/core/worker_core.h"

#ifdef __cplusplus
extern "C" {
#endif

// ==== studio ====

// Every fresh, empty collection already holds one auxiliary record with this digest in stream 0,
// and nothing in stream 1; copying a look into it does not change that. Only exactly this counts as
// clean; anything else is DIRTY.
#ifndef GTAVI_CSW_FRESH_AUX_DIGEST  // (a host test defines its fixture record's digest)
#define GTAVI_CSW_FRESH_AUX_DIGEST 0xdad1969be73a22e3ull
#endif

// --- Character Studio, read side. Capture the player's or another person's current or base look
// into a temporary collection, copy its {item, state} rows from the game's collection pool
// (generation checked), and release it in the same tick; one not released would hold a pool slot
// forever. The item registry is only read: a census of its items and categories, a lookup by item
// id, and the items of one category page by page. Available only where the loader sets the pool and
// registry addresses. Nothing here changes a look or writes a character record.
#define GTAVI_CS_STATE_BASE 0x44e21c90u  // the BASE state of an item (menu-facing)
#define GTAVI_CS_ROWS 256u               // rows kept from one capture
#define GTAVI_CS_COMPILED_MAX 255u       // rows a collection compiles at most
#define GTAVI_CS_CATEGORIES 512u   // distinct item categories counted (the offline decode has 438)
#define GTAVI_CS_GROUPS_MAX 8192u  // a larger registry is refused as a bad header
#define GTAVI_CS_SLOTS_MAX 4096u
#define GTAVI_CS_POOL_SLOTS 192u  // the pool as the game makes it
// More than one slot is taken between two readings: the menu takes fewer than 20 looks in a tick.
#define GTAVI_CS_POOL_TAKES 256u
// Collector modes: CURRENT = flagged entries only, BASE = unflagged only, ALL = both (the wardrobe
// witness's full-outfit channel; the apply path's look).
enum { GTAVI_CS_LOOK_CURRENT = 0, GTAVI_CS_LOOK_BASE, GTAVI_CS_LOOK_ALL };
enum {  // capture results (append-only)
  GTAVI_CS_R_NONE = 0,
  GTAVI_CS_R_OK,
  GTAVI_CS_R_UNAVAILABLE,  // not bound in this build
  GTAVI_CS_R_NO_SUBJECT,
  GTAVI_CS_R_ALLOC,  // no free collection
  GTAVI_CS_R_COPY,   // the copy native refused
  GTAVI_CS_R_POOL,   // the handle's pool slot did not match (generation, valid, bounds)
};
typedef struct {
  uint32_t item;
  uint32_t state;
} gtavi_cs_row;
typedef struct {
  uint32_t id, parent, category, states;
} gtavi_cs_item;
typedef struct {
  uint32_t ready;       // the registry header checked out
  uint32_t groups;      // hash map groups
  uint32_t items;       // occupied entries (one per item)
  uint32_t categories;  // distinct categories (counted up to GTAVI_CS_CATEGORIES)
  uint32_t categories_dropped;
} gtavi_cs_census;
#if GTAVI_WITH_NAMES_RT
int gtavi_cs_names_enabled(const void* user);
#endif
const char* gtavi_cs_unavailable(void* user);
// Capture now (game thread): rows copied into the worker's snapshot; returns GTAVI_CS_R_*.
int32_t gtavi_cs_capture(void* user, uint32_t target, int look);
int gtavi_cs_rows(const void* user, gtavi_cs_row* out, int max);     // the last capture's rows
uint32_t gtavi_cs_rows_total(const void* user);                      // rows the collection held
int gtavi_cs_census_get(void* user, gtavi_cs_census* out);           // 1 = the registry is readable
int gtavi_cs_lookup(void* user, uint32_t item, gtavi_cs_item* out);  // 1 = found
// An item's own state ids (registry record +0x10; at most `max`; -1 when the item is not found). An
// item with none inherits its parent's (the fit natives check the parent chain).
int gtavi_cs_item_states(void* user, uint32_t item, uint32_t* out, int max);
// The state Try On should use: BASE when the item offers it or offers none of its own, else its
// first.
uint32_t gtavi_cs_item_default_state(void* user, uint32_t item);
// Category i of the census (its id and item count); 0 past the end.
int gtavi_cs_category(void* user, uint32_t i, uint32_t* category, uint32_t* count);
// Items of `category`, skipping `start` of them: count written (<= max).
int gtavi_cs_items(void* user, uint32_t category, uint32_t start, gtavi_cs_item* out, int max);
#define GTAVI_CS_AUTO_TICK 480u
// Apply. Player only.
//
// The first apply captures the look "as found" into a collection that is never edited. An apply
// then
// - builds a fresh collection from the current look and fits each desc into it (item | state << 32;
//   none = an identity round-trip);
// - streams it (as the home script), waits until it is ready, applies it and releases it in the
//   same tick;
// - captures the look again at +0, +1, +5 and +30 ticks and compares the rows as sets: OK only on a
//   match.
//
// Restore streams and applies the as-found collection in the same way, which uses it up, and
// verifies. Each story character has their own original. Another character being played cancels
// work on the old one. Unloading and Turn Off All restore first when our look is on; a restore that
// could not be verified is reported (cs_unresolved), never a success.
//
// A load that the menu detects ends both originals, because the clothes of the loaded save stand.
// So do clothes the game changed after the menu did: no job applies a look made before them.
//
// PREPARE (diagnostic): streams a fresh copy of the current look until it is ready, then releases
// it without applying. Nothing on the character changes.
enum { GTAVI_CS_AP_K_APPLY = 1, GTAVI_CS_AP_K_RESTORE, GTAVI_CS_AP_K_PREPARE };
// What may be in flight on the job's collection after the stream call (unknown ownership is not
// "nothing in flight").
enum {
  GTAVI_CS_OWN_NONE = 0,  // not streamed, or sampled with neither prepared nor requested set
  GTAVI_CS_OWN_TOKEN,     // the stock getter returned this generation's token: poll and drain by it
  GTAVI_CS_OWN_UNKNOWN,  // streamed, but no token to poll (fallback with a request flag set, or the
                         // slot unreadable): drained by waiting, never by another job's token
};
#define GTAVI_CS_REL_DEFERRED 1u  // +0x7e = 1 on the same generation (release deferred)
#define GTAVI_CS_REL_RESET 2u     // +0x7a..+0x7e = 0,1,0,0,0 on the same generation (reclaimed)
#define GTAVI_CS_REL_REUSED 4u    // another generation in the slot (allocated again)
#define GTAVI_CS_REL_UNREAD 8u    // the slot could not be read
#define GTAVI_CS_REL_LIVE \
  16u  // the watch ended with the slot still live on our generation (not reclaimed)
#define GTAVI_CS_REL_WATCH_TICKS 300u
enum {  // results (append-only)
  GTAVI_CS_AR_NONE = 0,
  GTAVI_CS_AR_OK,
  GTAVI_CS_AR_NO_SUBJECT,
  GTAVI_CS_AR_ALLOC,
  GTAVI_CS_AR_COPY,
  GTAVI_CS_AR_POOL,
  GTAVI_CS_AR_FIT_REFUSED,
  GTAVI_CS_AR_TOKEN,   // the type token could not be derived (module check)
  GTAVI_CS_AR_STREAM,  // the request did not take (flags, generation or a null token)
  GTAVI_CS_AR_TIMEOUT,
  GTAVI_CS_AR_APPLY,     // the apply native refused
  GTAVI_CS_AR_MISMATCH,  // applied, but no recapture matched
  GTAVI_CS_AR_SUBJECT_CHANGED,
  GTAVI_CS_AR_CANCELLED,
  GTAVI_CS_AR_NOTHING_TO_RESTORE,
  GTAVI_CS_AR_TOKEN_UNCONFIRMED,  // the token's type hash is not pinned: recorded, nothing streamed
  GTAVI_CS_AR_RECORD_STALE,       // the as-found collection changed or vanished: dropped
  GTAVI_CS_AR_PREPARED,  // PREPARE: the token polled ready; release requested (reclamation:
                         // cs_rel_seen)
  GTAVI_CS_AR_MISSION,   // APPLY: the player is in a stock mission inventory; nothing applied
  // the press was checked for another character than the one sampled: nothing applied
  GTAVI_CS_AR_CHARACTER,
  GTAVI_CS_AR_GAME_CHANGED,  // the game changed the clothes: nothing applied, no look kept
  // Take Off Everything, nothing applied: the edited list was not proven, or it would stay as it is
  GTAVI_CS_AR_NOT_TAKEN_OFF,
  GTAVI_CS_AR_NOTHING_OFF,
};
#define GTAVI_CS_EDITS_MAX 4u
#define GTAVI_CS_READY_TICKS 600u
#define GTAVI_CS_RESTORE_READY_TICKS 1800u  // a restore waits longer before it gives up
// Updates in a row that must show other clothes before a job believes it: a list the game is still
// filling, as after a switch, looks like a change.
#define GTAVI_CS_CHANGED_READS 15u
#define GTAVI_CS_DRAIN_TICKS 1800u  // an abandoned stream settles before release
#define GTAVI_CS_LOOK_F_CHANGED 1u  // our applied look is on
#define GTAVI_CS_LOOK_F_KEPT 2u     // an as-found record is kept (Restore is possible)
#define GTAVI_CS_LOOK_F_UNRESOLVED \
  4u                               // a restore could not be confirmed (cleared by a confirmed one)
#define GTAVI_CS_LOOK_F_BUSY 8u    // a look job runs
#define GTAVI_CS_LOOK_F_DRAIN 16u  // the job has ended and its stream request is settling
#define GTAVI_CS_LOOK_F_GAME_CHANGED 32u  // a kept look was let go for clothes the game changed
#define GTAVI_CS_LOOK_F_OTHER 64u         // a look is kept, and a page has since read other clothes
#define GTAVI_CS_APPLY_AUTO_TICK (GTAVI_CS_AUTO_TICK + 150u)
// The observed player, including on the read-only arm. Zero while the handle and ped disagree.
GTAVI_SHARED uint32_t gtavi_cs_subject_generation(const void* user);
// Changes on sampled actor or identity transitions, even with Saved Outfits closed.
GTAVI_SHARED uint32_t gtavi_cs_outfit_epoch(void);
const char* gtavi_cs_apply_unavailable(void* user);
const char* gtavi_cs_restore_unavailable(void* user);  // the same without the mission refusal
// Only "Not in this build": the pages that also browse and save stay open while Turn Off All waits.
const char* gtavi_cs_apply_unbound(void* user);
int gtavi_cs_apply(void* user, const uint64_t* descs, int n);  // 1 = accepted
const char* gtavi_cs_look_release_reason(const void* user);
int gtavi_cs_restore(void* user);                              // 1 = accepted
void gtavi_cs_apply_op(void* user, gtavi_op_state* out);
uint32_t gtavi_cs_look_flags(const void* user);  // GTAVI_CS_LOOK_F_*
int gtavi_cs_as_found(const void* user, gtavi_cs_row* out,
                      int max);  // the as-found rows (0 = none)
// gtavi_cs_apply for a row whose item was checked for the character it was offered to. If another
// one is played at the press, the press is taken and ends GTAVI_CS_AR_CHARACTER at once. Its rows
// use gtavi_cs_try_on_unavailable, which also waits for the menu's reading.
int gtavi_cs_try_on(void* user, const uint64_t* descs, int n);
const char* gtavi_cs_try_on_unavailable(void* user);
// Take Off Everything removes listed clothing and accessories, including underwear, from a
// checked copy. Fit would fill gaps with default clothes. Only an exact readback of the
// remaining rows can go on to the usual apply and verification steps.
int gtavi_cs_take_off(void* user);                              // 1 = accepted
int gtavi_cs_takeoff_owns(const void* user);                    // the last look job is its own
void gtavi_cs_takeoff_op(void* user, gtavi_op_state* out);      // only while it owns the job
GTAVI_SHARED void gtavi_cs_takeoff_begin(gtavi_worker_mem* m);  // the job just admitted is its own
GTAVI_SHARED int gtavi_cs_takeoff_runs(const gtavi_worker_mem* m);
// Edits collection `h`, which must hold the rows `seen` of another reading in the same update. On
// GTAVI_CS_AR_OK rows[0 .. *n) is the list to expect (GTAVI_CS_ROWS fit).
GTAVI_SHARED int32_t gtavi_cs_takeoff_edit(gtavi_worker_mem* m, int32_t h, const gtavi_cs_row* seen,
                                           uint32_t seen_n, gtavi_cs_row* rows, uint32_t* n);
// A live handle's rows (up to max kept), and whether the item registry reads; 1 = read.
GTAVI_SHARED int gtavi_cs_slot_rows(const gtavi_worker_mem* m, int32_t h, gtavi_cs_row* out,
                                    uint32_t max, uint32_t* total, uint32_t* kept);
// Shared by the unit's files: the build has the clothing natives; a handle the allocator refused;
// the pool slot of a live handle (0 = none); the buffer a reading of rows goes to.
GTAVI_SHARED int gtavi_cs_bound(const gtavi_worker_mem* m);
GTAVI_SHARED int gtavi_cs_handle_bad(int32_t h);
GTAVI_SHARED uint64_t gtavi_cs_slot(const gtavi_worker_mem* m, int32_t h);
GTAVI_SHARED_DECL gtavi_cs_row gtavi_cs_snap[GTAVI_CS_ROWS];
GTAVI_SHARED int gtavi_cs_map(const gtavi_worker_mem* m, uint64_t* records, uint32_t* ngroups,
                              uint64_t* groups);
// Saved Outfits (Character Studio > Saved Outfits). The page builds a record from a
// capture it takes at the press; the worker, the prefs block's only writer, appends, deletes and
// renames it, one request at a time (1 = queued; 0 = refused: retiring, a request waiting, a bad
// record or index, full). Session effect only: Wear never writes the save.
#define GTAVI_OF_REQ_SAVE 1u
#define GTAVI_OF_REQ_DELETE 2u
#define GTAVI_OF_REQ_RENAME 3u
#define GTAVI_OF_R_NONE 0
#define GTAVI_OF_R_SAVED 1
#define GTAVI_OF_R_DELETED 2
#define GTAVI_OF_R_RENAMED 3
#define GTAVI_OF_R_FULL 4  // all GTAVI_PREFS_OUTFITS are used
// The open page and the last Wear follow their own record through renames and list compaction.
enum { GTAVI_OF_PAGE, GTAVI_OF_WEAR, GTAVI_OF_REFS };
GTAVI_SHARED void gtavi_outfit_bind(void* user, unsigned ref, int32_t index);
GTAVI_SHARED int32_t gtavi_outfit_index(const void* user, unsigned ref);
GTAVI_SHARED int gtavi_outfit_take_shift(uint32_t index);
// A complete fresh look for Save Outfit, or -1 if the subject or the reading is uncertain.
GTAVI_SHARED int gtavi_cs_outfit_rows(void* user, uint32_t character, gtavi_cs_row* rows);
// Multiset equality of two row lists (duplicates must pair one to one).
GTAVI_SHARED int gtavi_cs_rows_same(const gtavi_cs_row* a, uint32_t na, const gtavi_cs_row* b,
                                    uint32_t nb);
// The first original is still owed after a restore that was not confirmed, or while something the
// menu changed may stay on.
// - first_keep remembers it, with its rows, before a later look takes their place, unless an older
//   one is remembered already. It says whether a look is remembered; none is when its rows were
//   lost.
// - first_worn says whether the garments of `now` are exactly that look's (no, when none is
//   remembered).
// - first_back ends what is open.
GTAVI_SHARED int gtavi_cs_first_keep(gtavi_worker_mem* m, uint32_t character,
                                     const gtavi_cs_row* rows);
GTAVI_SHARED int gtavi_cs_first_worn(gtavi_worker_mem* m, uint32_t character,
                                     const gtavi_cs_row* now, uint32_t n);
GTAVI_SHARED void gtavi_cs_first_back(gtavi_cs_original* original);
// Whether the played character's readings showed the same garments GTAVI_CS_CHANGED_READS updates
// in a row, this one the last. Called with each reading: one short list never decides anything.
GTAVI_SHARED int gtavi_cs_clothes_still(gtavi_worker_mem* m, const gtavi_cs_row* now, uint32_t n);
// The look the menu last left on a character, and whether the rows `now` hold other clothes. With
// `original`, which a restore gives, wearing that again is no change: nothing newer is there to
// lose. For a look made from later clothes it is one.
GTAVI_SHARED void gtavi_cs_clothes_left(uint32_t character, const gtavi_cs_row* rows, uint32_t n);
GTAVI_SHARED int gtavi_cs_clothes_changed(void* user, uint32_t character, const gtavi_cs_row* now,
                                          uint32_t n, const gtavi_cs_row* original,
                                          uint32_t original_n);
// The game changed the clothes, which ends the kept look `original`; `now` is worn. Notes, once,
// whether something the menu changed is still there (GTAVI_CS_LOST_STAY). That note ends only with
// the first look, a checked restore of it, or a load, never with later readings and looks.
GTAVI_SHARED void gtavi_cs_clothes_dropped(gtavi_worker_mem* m, uint32_t character,
                                           const gtavi_cs_row* now, uint32_t n,
                                           const gtavi_cs_row* original);
// After a page's complete reading of the played character, for Look to tell whether the kept
// original would still go back. It lets nothing go: only a job does, on readings of its own.
GTAVI_SHARED void gtavi_cs_clothes_seen(void* user);
// Dirt, blood, bruises and cuts, and the body shape settings: nothing to wear, so never part of a
// look or an outfit.
GTAVI_SHARED int gtavi_cs_no_garment(uint32_t category);
int gtavi_outfit_save(void* user, const gtavi_saved_outfit* o);
int gtavi_outfit_delete(void* user, int32_t index);
int gtavi_outfit_rename(void* user, int32_t index, const char* text);  // cleaned, source USER
// The last request's GTAVI_OF_R_* for GTAVI_FEEDBACK_TICKS; *index = the outfit it left (-1 none).
int32_t gtavi_outfit_result(const void* user, int32_t* index);
int gtavi_outfit_busy(const void* user);  // 1 while a request waits
GTAVI_SHARED int gtavi_outfit_saving(const void* user);  // 1 while a save waits
// How a page knows that a job is still the one it started: the number of apply jobs started, with
// the last one's GTAVI_CS_AP_K_* in *kind; the wear chains started; and the captures taken, with
// the last look job's final capture in *look_end. Either pointer may be NULL.
GTAVI_SHARED uint32_t gtavi_studio_apply_runs(const void* user, uint32_t* kind);
GTAVI_SHARED uint32_t gtavi_studio_wear_runs(const void* user);
GTAVI_SHARED uint32_t gtavi_studio_captures(const void* user, uint32_t* look_end);
// 1 when the witness's queued request, or else its last result, is for `label`.
GTAVI_SHARED int gtavi_studio_witness_is(const void* user, int32_t label);
// Wear: puts on a saved outfit, for the player and only on the outfit's own character. A fresh
// capture shows which items are not already worn in their saved state. These are tried on by a
// chain of apply jobs of at most GTAVI_CS_EDITS_MAX edits each, every job verified as Try On is.
//
// The first job takes the as-found record as any apply does, or keeps the one already held, so
// Restore As Found puts back the look from before the first wear. The chain stops at the first job
// that does not end OK, when the character changes, on Turn Off All and on unloading; queued jobs
// are then dropped and the job in flight ends as any job does. What it changed is covered by the
// as-found record, so it holds nothing of its own. The count of worn items is read from a final
// capture, never from the requests.
enum { GTAVI_CS_WEAR_IDLE = 0, GTAVI_CS_WEAR_START, GTAVI_CS_WEAR_JOB };
enum {
  GTAVI_CS_WR_NONE = 0,
  GTAVI_CS_WR_RUNNING,
  GTAVI_CS_WR_WORN,       // every item shows with its state
  GTAVI_CS_WR_PARTIAL,    // every job ended OK, some items do not show
  GTAVI_CS_WR_FAILED,     // a job did not end OK (cs_wr_job_result), or the look was not read
  GTAVI_CS_WR_CHARACTER,  // another character: nothing more is applied
  GTAVI_CS_WR_STOPPED,    // Turn Off All or retirement
};
int gtavi_cs_wear(void* user, const gtavi_saved_outfit* o);  // 1 = accepted
// RUNNING while the chain runs, then its result for GTAVI_FEEDBACK_TICKS (NONE after). *worn = the
// items the final capture shows (-1 = not counted), *total = the outfit's items; either may be
// NULL.
int32_t gtavi_cs_wear_result(const void* user, int32_t* worn, uint32_t* total);
// Last Wear, not a live inventory. A bit refers to the saved item at that index.
// The card may outlast row feedback; no complete, attributable capture returns 0.
typedef struct {
  uint32_t missing;
  uint32_t wrong_state;
} gtavi_wear_items;
GTAVI_SHARED_DECL gtavi_wear_items s_wear_items;
GTAVI_SHARED_DECL uint64_t s_wear_generation;
GTAVI_SHARED int gtavi_cs_wear_items(const void* user, int32_t index, gtavi_wear_items* out);
#define GTAVI_CS_CONTROL_ITEM_A 0x94cb20e2u  // offline decode: category 0x7a4cdfc3
#define GTAVI_CS_CONTROL_ITEM_B 0xa6e45ac6u

// Wardrobe Witness (diagnostic, read only): labelled snapshots A, B, C of the player's appearance
// data. Changing clothes in the game between two of them shows which of the game's reads change
// with what is seen on screen. Nothing is applied, streamed or fitted.
//
// A snapshot, in one tick: the player's identity, then three fresh collections, allocated together
// so that no copy can land in another's slot, each checked to be empty (else F_DIRTY). They are
// filled with copy mode 0, 1 and 2, read (rows in order, duplicates kept, and the two auxiliary
// record streams) and released. With csw_fitted_on the fitted reader's rows are read too. No build
// sets that: its script would have to know the array type, else the native dereferences null, and
// whether it does is not established.
//
// Every channel keeps a digest of everything read up to its scan limit, so two reads can be
// compared even when the kept rows are cut short (F_TRUNC). F_SCAN: the limit was reached and
// equality is unknown. F_OTHER: the player is not the one of label A. Refused, with nothing read,
// when the player cannot be read, three collections cannot be had, or a look job runs.
#define GTAVI_CSW_ROWS 128u        // rows kept per mode (a collection compiles at most 255)
#define GTAVI_CSW_FITTED 96u       // fitted rows kept
#define GTAVI_CSW_RECS 32u         // auxiliary records kept per stream
#define GTAVI_CSW_VALS 224u        // auxiliary values kept per stream
#define GTAVI_CSW_SCAN_ROWS 1024u  // rows / fitted rows / records read for a digest at most
#define GTAVI_CSW_SCAN_VALS 8192u  // values read per stream for its digest at most
enum { GTAVI_CSW_S_NONE = 0, GTAVI_CSW_S_TAKEN, GTAVI_CSW_S_REFUSED };
enum {  // why nothing was read (append-only)
  GTAVI_CSW_REF_NONE = 0,
  GTAVI_CSW_REF_PLAYER,  // no player handle or CPed
  GTAVI_CSW_REF_ALLOC,   // three free collections could not be had (all released again)
  GTAVI_CSW_REF_BUSY,    // a look job runs (Character Studio apply)
};
#define GTAVI_CSW_F_OTHER 1u       // a different player (handle, CPed or model) from label A's
#define GTAVI_CSW_F_NO_A 2u        // label A is not taken: identity not compared
#define GTAVI_CSW_F_TRUNC 4u       // some list was kept in part (its digest is still complete)
#define GTAVI_CSW_F_SCAN 8u        // a scan bound was reached: that digest is partial
#define GTAVI_CSW_F_DIRTY 16u      // a fresh collection was not empty before its copy
#define GTAVI_CSW_F_PARTIAL 32u    // a channel failed (copy refused, slot or array unreadable)
#define GTAVI_CSW_F_AUX_MODES 64u  // the three collections' auxiliary digests differ (information)
enum {                             // fitted reader result (append-only)
  GTAVI_CSW_FR_NONE = 0,
  GTAVI_CSW_FR_OK,
  GTAVI_CSW_FR_OFF,    // not enabled (csw_fitted_on 0) or unbound: not called
  GTAVI_CSW_FR_OWNER,  // no live script to pin it to: not called
  GTAVI_CSW_FR_NULL,   // returned 0
  GTAVI_CSW_FR_SHAPE,  // the array header was not the 16-byte value-element shape
  GTAVI_CSW_FR_READ,   // the array or its elements were out of range
};
enum {  // one auxiliary stream of the mode-2 collection (append-only)
  GTAVI_CSW_AR_NONE = 0,
  GTAVI_CSW_AR_OK,
  GTAVI_CSW_AR_NO_COPY,  // the mode-2 copy failed or its slot was unreadable
  GTAVI_CSW_AR_READ,     // the record array or a value array was out of range (digest partial)
  GTAVI_CSW_AR_SCAN,     // a scan bound was reached (digest partial)
};
enum {  // diff channels
  GTAVI_CSW_CH_MODE0 = 0,
  GTAVI_CSW_CH_MODE1,
  GTAVI_CSW_CH_MODE2,
  GTAVI_CSW_CH_FITTED,
  GTAVI_CSW_CH_AUX0,
  GTAVI_CSW_CH_AUX1,
  GTAVI_CSW_CHANNELS
};
typedef struct {
  uint32_t key, len, cap;  // as read (len may exceed cap: len_over_cap)
  uint16_t first, kept;    // its values in vals[stream][first .. first + kept)
} gtavi_csw_rec;
// One label's rows (the readout reads it at csw_tab_addr + label * sizeof).
typedef struct {
  gtavi_cs_row rows[GTAVI_CSW_MODES][GTAVI_CSW_ROWS];
  uint32_t fitted[GTAVI_CSW_FITTED][4];
  gtavi_csw_rec rec[2][GTAVI_CSW_RECS];
  uint32_t vals[2][GTAVI_CSW_VALS];
} gtavi_csw_table;
typedef struct {
  // Per channel: rows of either label without a match in the other, among the KEPT rows only. Rows
  // compare as multisets, by all words; auxiliary records by stream and key, their values in order.
  // When a side was cut short this says nothing about the real size of the change (two rows swapped
  // across the cut count 2 though nothing changed): read verdict[] first.
  uint32_t changed[GTAVI_CSW_CHANNELS];
  uint32_t digest_differs;  // bit per channel: the complete digests differ (both read OK)
  uint32_t unknown;  // bit per channel: a side failed, was dirty, cut short or scanned in part
  uint32_t other_identity;  // the two labels belong to different players
  // GTAVI_CSW_V_*: CHANGED when the complete digests of two clean reads differ, or both sides are
  // complete and kept rows differ; SAME when both are complete, nothing differs and the digests
  // match; UNKNOWN otherwise (a failed or dirty side, or a side cut short with matching digests).
  uint8_t verdict[GTAVI_CSW_CHANNELS];
} gtavi_csw_diff;
enum { GTAVI_CSW_V_NONE = 0, GTAVI_CSW_V_SAME, GTAVI_CSW_V_CHANGED, GTAVI_CSW_V_UNKNOWN };
const char* gtavi_cs_witness_unavailable(void* user);
int gtavi_cs_witness(void* user, int32_t label);  // 0..2 = A..C; 1 = queued
void gtavi_cs_witness_op(void* user, gtavi_op_state* out);
const gtavi_csw_snap* gtavi_cs_witness_get(const void* user, int32_t label);     // 0 = none taken
const gtavi_csw_table* gtavi_cs_witness_table(const void* user, int32_t label);  // 0 = none
int gtavi_cs_witness_diff(const void* user, int32_t a, int32_t b, gtavi_csw_diff* out);  // 1 = both
// Who the running Performance plays on: 0 = the player, else an Actor Sandbox id (0 when none
// runs).
uint32_t gtavi_anim_target(const void* user);
// What Turn Off All and retirement release of this unit that no row shows.
enum { GTAVI_CS_RELEASE_LOOK = 1u, GTAVI_CS_STOP_JOB = 2u };
GTAVI_SHARED void gtavi_studio_release(gtavi_worker_mem* m);
GTAVI_SHARED void gtavi_studio_job_stop(gtavi_worker_mem* m);
GTAVI_SHARED gtavi_job_phase gtavi_studio_job_state(const gtavi_worker_mem* m);
GTAVI_SHARED void gtavi_worker_cs(gtavi_worker_mem* m);          // the read side, every tick
GTAVI_SHARED void gtavi_worker_cs_apply(gtavi_worker_mem* m);    // the apply / restore job
GTAVI_SHARED void gtavi_worker_cs_witness(gtavi_worker_mem* m);  // the witness snapshots

#ifdef __cplusplus
}
#endif
