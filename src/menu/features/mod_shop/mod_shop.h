// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) RaringM
#pragma once

// Vehicle > Mod Shop: paint, parts, saved builds and the tracker. What its pages and the worker
// share: requests, result codes and limits.

#include "menu/core/worker_core.h"

#ifdef __cplusplus
extern "C" {
#endif

void gtavi_feature_remove_tracker(int row, int32_t value, void* user);
const char* gtavi_need_tracker(void* user);  // NULL when a fitted tracker can be removed now
void gtavi_tracker_op(const gtavi_menu_item* it, gtavi_op_state* out, void* user);
void gtavi_spawn_untrack_op(const gtavi_menu_item* it, gtavi_op_state* out, void* user);
#define GTAVI_PAINT_R_NO_TRACKER 13  // Remove Tracker: the readback shows none fitted

// Vehicle > Paint. The player must drive the car; a mission's car is not refused. Before the first
// change on a car the paint it has is recorded, and Restore puts that back, only on the same car.
// Each change is confirmed by reading it back. A confirmed change stays until the player restores
// it; stopping drops what waits and ends an unfinished change or preview.
#define GTAVI_PAINT_ZONES 2  // 0 = paint1_colour (primary), 1 = paint2_colour (secondary)
#define GTAVI_PAINT_KIND_RESTORE 2
#define GTAVI_PAINT_KIND_FINISH 3  // + zone: a finish request (kinds 3 and 4)
#define GTAVI_PAINT_REQ_NONE 0
#define GTAVI_PAINT_REQ_SET 1
#define GTAVI_PAINT_REQ_RESTORE 2
#define GTAVI_PAINT_REQ_FINISH 3
#define GTAVI_PAINT_REQ_RAW 4  // a saved build's paint item (paint_raw_*)
#define GTAVI_PAINT_KIND_BODY_COLOUR 10
#define GTAVI_PAINT_KIND_BODY_FINISH 11
#define GTAVI_PAINT_KIND_RIM_COLOUR 12
#define GTAVI_PAINT_REQ_BODY_COLOUR 7
#define GTAVI_PAINT_REQ_BODY_FINISH 8
#define GTAVI_PAINT_REQ_RIM_COLOUR 9
#define GTAVI_PAINT_KIND_BUILD_ROLLBACK 13  // a stopped saved-build paint step
#define GTAVI_PAINT_KIND_RIM_FINISH 14
#define GTAVI_PAINT_KIND_ACCENT_COLOUR 15
#define GTAVI_PAINT_KIND_ACCENT_FINISH 16
#define GTAVI_PAINT_REQ_RIM_FINISH 10
#define GTAVI_PAINT_KIND_RAW 5  // a saved build's paint item: no row shows it
// The three items of a zone's paint: the colour, the second coat that goes with that colour (nearly
// every colour has one) and the finish. A colour request installs the first two.
#define GTAVI_PAINT_PART_COLOUR 0
#define GTAVI_PAINT_PART_LAYER 1
#define GTAVI_PAINT_PART_FINISH 2
#define GTAVI_PAINT_IDLE 0
#define GTAVI_PAINT_VERIFY 1
#define GTAVI_PAINT_R_NONE 0
#define GTAVI_PAINT_R_DONE 1
#define GTAVI_PAINT_R_FAILED 2      // the readback never showed the token
#define GTAVI_PAINT_R_NO_VEHICLE 3  // not in a vehicle
#define GTAVI_PAINT_R_NOT_DRIVER 4  // the player does not drive it
#define GTAVI_PAINT_R_MISSION 5     // unused: a mission's car is not refused
#define GTAVI_PAINT_R_NO_DATA 6     // not a usable vehicle: dead, or no customization data
#define GTAVI_PAINT_R_CHANGED 7        // Remove Tracker: not the car its question was asked in
#define GTAVI_PAINT_R_OTHER_VEHICLE 8  // restore: not the vehicle the originals belong to
#define GTAVI_PAINT_R_NOTHING 9        // restore: nothing of ours to put back
#define GTAVI_PAINT_R_CANCELLED 10     // the menu stopped it
#define GTAVI_PAINT_R_BAD_INDEX 11
#define GTAVI_PAINT_R_READ_FAILED 12  // the readback refused the vehicle before the change
// 13 is GTAVI_PAINT_R_NO_TRACKER (Remove Tracker).
#define GTAVI_PAINT_R_LAYER_FAILED 14  // the colour is on, its second coat never read back
// 15 and 16 are GTAVI_VP_R_DIFFERENT and GTAVI_VP_R_MISSING. The codes stay below GTAVI_VP_F_*.
#define GTAVI_PAINT_R_UNBOUND 17    // a native, the data lookup or the palette is absent
#define GTAVI_PAINT_R_NO_PLAYER 18  // no player character to ask about
#define GTAVI_PAINT_R_UNCONFIRMED 19  // an interrupted change's cleanup could not be verified
#define GTAVI_PAINT_R_RECOVERY_FULL 24
#define GTAVI_PAINT_R_COVERED 25
#define GTAVI_PAINT_R_NO_FINISH 26
void gtavi_feature_paint_finish_primary(int row, int32_t value,
                                        void* user);  // value = finish index
void gtavi_feature_paint_finish_secondary(int row, int32_t value,
                                          void* user);  // value = finish index
void gtavi_feature_paint_finish_accent(int row, int32_t value,
                                       void* user);  // value = finish index, request zone 3
// The finish index the car driven now has in `zone` (0 primary, 1 secondary, 2 the whole car when
// zones 0 to 2 agree, 3 roof & trim, 4 rims), or -1. Zones 3 and 4 are the other way round in
// gtavi_paint_current_index.
int32_t gtavi_paint_finish_current_index(void* user, int32_t zone);
void gtavi_feature_paint_primary(int row, int32_t value, void* user);    // value = palette index
void gtavi_feature_paint_secondary(int row, int32_t value, void* user);  // value = palette index
void gtavi_feature_paint_accent(int row, int32_t value, void* user);     // request zone 3
void gtavi_feature_paint_restore(int row, int32_t value, void* user);
// A row's state, by kind: the zone (0 or 1) or a GTAVI_PAINT_KIND_*.
void gtavi_paint_op(void* user, int32_t kind, gtavi_op_state* out);
#define GTAVI_PAINT_PAL_PER_TICK 8u  // palette reads a tick
#define GTAVI_PAINT_NOW_AGE_TICKS \
  30u  // about 1 s: the "Current" reading is taken again while asked for
#define GTAVI_PAINT_PAL_OK 0x01000000u
#define GTAVI_PAINT_PAL_NONE 0x02000000u
// Ask for the palette: 1 once every entry is read.
int gtavi_paint_palette_ready(void* user);
// A palette entry's colour: 0xRRGGBB, GTAVI_COLOR_PENDING (asks for the palette) or
// GTAVI_COLOR_UNKNOWN.
uint32_t gtavi_paint_palette_color(void* user, int32_t index);
// The palette index of the colour request waiting or last run for `kind`, a zone (0 or 1) or a
// GTAVI_PAINT_KIND_*_COLOUR; -1 = none.
int32_t gtavi_paint_last_index(void* user, int32_t kind);
// For a finish request use the zone of gtavi_paint_finish_current_index, not the colour kind.
int32_t gtavi_paint_last_finish_index(void* user, int32_t zone);
const char* gtavi_need_respray_page(void* user);
const char* gtavi_need_paint(void* user);
const char* gtavi_need_body_respray(void* user);
const char* gtavi_need_rim_respray(void* user);
void gtavi_feature_paint_rim(int row, int32_t value, void* user);
void gtavi_feature_paint_rim_finish(int row, int32_t value, void* user);
void gtavi_feature_paint_body(int row, int32_t value, void* user);
void gtavi_feature_paint_finish_body(int row, int32_t value, void* user);
uint32_t gtavi_paint_owed(const void* user);
// 1 when the car driven was read as a mission's (menu spawns excepted): the Vehicle card says so.
int gtavi_veh_in_mission(void* user);
// Preview (Mod Shop): browsing colours, finishes and materials puts the highlighted one on the car.
//
// Colour: the target (gtavi_paint_picker_target) is read each tick. The first one binds the car and
// reads the colour and second coat it has, kept apart from what Restore Original Paint puts back.
// One that rests GTAVI_PPV_REST_TICKS is sent as an ordinary change without a notification; targets
// never queue, and one that did not read back is not sent again until the highlight moves. Cross
// keeps the colour. Any other end puts back what was read, whoever then drives the car. A car that
// is gone ends it. A revert that does not read back is UNRESOLVED and tried again every
// GTAVI_PPV_RETRY_TICKS, until it reads right, the car is gone or the player changes that zone.
//
// Finish and Material, in zones 0 and 1, work the same and write only the finish. A material known
// not to fit is put on by Cross only, and a change made outside the menu stops the preview's
// writes.
#define GTAVI_PPV_IDLE 0
#define GTAVI_PPV_ON 1      // open: the highlight is followed
#define GTAVI_PPV_ENDING 2  // over: a change in flight or a kept colour finishes, then the revert
#define GTAVI_PPV_REVERT 3  // the revert runs
#define GTAVI_PPV_UNRESOLVED 4  // the revert did not read back: held, retried
#define GTAVI_PPV_REST_TICKS 8u
#define GTAVI_PPV_RETRY_TICKS 120u
#define GTAVI_PPV_R_NONE 0
#define GTAVI_PPV_R_KEPT 1      // Cross kept the colour (an ordinary paint result too)
#define GTAVI_PPV_R_PUT_BACK 2  // the colour from before is back, read back
#define GTAVI_PPV_R_STILL_ON 3  // the revert did not read back: the preview may still show (held)
#define GTAVI_PPV_R_REFUSED 4   // a preview could not open (a paint guard, or the car unread)
#define GTAVI_PPV_R_RETIRE_UNCONFIRMED 5  // retirement's settle window ended without a verified revert
#define GTAVI_PAINT_KIND_PREVIEW 6        // + zone: a preview change (kinds 6 and 7)
#define GTAVI_PAINT_KIND_PV_BACK 8  // + zone: its revert (kinds 8 and 9)
#define GTAVI_PAINT_REQ_PV_SET 5
#define GTAVI_PAINT_REQ_PV_BACK 6
GTAVI_SHARED void gtavi_paint_context(gtavi_worker_mem* m);
GTAVI_SHARED void gtavi_paint_now_tick(gtavi_worker_mem* m);
GTAVI_SHARED int32_t gtavi_finish_index(int32_t zone, uint32_t token);
GTAVI_SHARED uint32_t gtavi_paint_outside_check(gtavi_worker_mem* m, const uint64_t veh[2],
                                                uint64_t ent);
int32_t gtavi_finish_preview_state(const void* user, int32_t zone, int32_t* on);
const char* gtavi_paint_preview_block(const void* user, int32_t zone);
// The preview of `zone`: GTAVI_PPV_*. *on = the index read on the car (-1 none), *back = the index
// put back at the end (-1 when it is off the palette), *result = how the last one ended
// (GTAVI_PPV_R_*, for GTAVI_FEEDBACK_TICKS). Any may be NULL.
int32_t gtavi_paint_preview_state(const void* user, int32_t zone, int32_t* on, int32_t* back,
                                  int32_t* result);
// 1 while a preview is open or its revert is not done; stop ends an open one.
uint32_t gtavi_paint_preview_held(const void* user);
void gtavi_paint_preview_stop(void* user);
GTAVI_SHARED gtavi_job_phase gtavi_paint_job_state(const gtavi_worker_mem* m);
GTAVI_SHARED void gtavi_paint_job_stop(gtavi_worker_mem* m);
GTAVI_SHARED void gtavi_paint_job_revert(gtavi_worker_mem* m);
// 1 when this build previews colours, and the index of the preview change under way in `zone` (-1
// none).
uint32_t gtavi_paint_preview_enabled(const void* user);
int32_t gtavi_paint_preview_sent(const void* user, int32_t zone);
// The previewed colour Cross chose and the worker has not settled yet, or -1.
int32_t gtavi_paint_preview_kept(const void* user, int32_t zone);
// Changes with the car driven, also between two of one model. 0 = not known yet.
uint32_t gtavi_paint_car_generation(const void* user);
// 1 when `zone` was read, even if its colour is not on the palette.
int gtavi_paint_current_sampled(const void* user, int32_t zone);
// On opening a page: read the paint now, it may have been changed outside the menu.
static inline void gtavi_paint_refresh_on_open(const gtavi_menu_item* from, void* user) {
  (void)from;
  gtavi_worker_mem* m = (gtavi_worker_mem*)user;
  if (m) {
    m->paint_now_want = 1;
  }
}
// The palette index the car driven now has in `zone` (0 primary, 1 secondary, 2 the whole car when
// zones 0 to 2 agree, 3 rims when all three agree, 4 roof & trim), or -1. During a preview the
// current colour is the one at open. An old sample can still show while a fresh read is pending.
int32_t gtavi_paint_current_index(void* user, int32_t zone);
const char* gtavi_need_paint_restore(void* user);  // NULL when there is something to restore here
// Part names (pn_*): the game's text block with them (joaat("idb_vehiclemod")) and the name type
// its own shop scripts ask for.
#define GTAVI_PN_BLOCK 0x990cafbcu
#define GTAVI_PN_NAME_TYPE 0x73186832u
#define GTAVI_PN_WAIT_TICKS 300u  // a load that takes longer is given up for this visit
#define GTAVI_PN_LINGER 30u       // ticks without a part list or paint name before the block goes
#define GTAVI_PN_S_IDLE 0
#define GTAVI_PN_S_WAITING 1  // our request is in; is-loaded polled once a tick
#define GTAVI_PN_S_LOADED 2   // our request, loaded
#define GTAVI_PN_S_OTHER 3    // loaded by another holder: used, never requested or deleted by us
#define GTAVI_PN_S_GAVE_UP 4  // refused, no script to ask under, timed out or turned off: none until left
#define GTAVI_PN_END_NONE 0
#define GTAVI_PN_END_DELETED 1  // deleted under the script it was requested with
#define GTAVI_PN_END_REHOMED 2  // that script ended: the entry went with it, no delete
#define GTAVI_PN_END_HELD 3     // deleted, and another holder keeps the block in
// The pages that show paint names and so hold that block (gtavi_worker_names_rt). Favorites,
// Arrange Favorites and the Quick Wheel hold it too while they show a pinned one.
#define GTAVI_PAINT_PAGE_FIRST 0x4300u
#define GTAVI_PAINT_PAGE_LAST 0x43ffu
#define GTAVI_PAINT_PAGE_SPAWN_OPTIONS 0x4400u
#define GTAVI_PAINT_PAGE_SAVED_BUILDS 0x4600u
#define GTAVI_PAINT_PAGE_SAVED_BUILD 0x4650u
// The game's text for a paint name's key, or NULL: the page then shows its own name.
const char* gtavi_paint_game_name(void* user, uint32_t key);

// --- Parts. Every call returns at once: the lists come from a cache that a walk fills a little
// each tick while the menu is open. Slot and part indexes are valid until gtavi_vparts_gen changes.
// Paint and the tracker are never listed. A fitted part stays until the player changes it.
#define GTAVI_VPARTS_NOT_READY (-1)    // the walk has not finished: ask again
#define GTAVI_VPARTS_UNAVAILABLE (-2)  // gtavi_vparts_unavailable says why
#define GTAVI_VPARTS_BAD_SLOT (-3)
#define GTAVI_VPARTS_READS_PER_TICK 960u  // the walk's budget
#define GTAVI_VPARTS_READS_UNIT 48u       // most reads one step takes (one token's lookup)
#define GTAVI_VPARTS_READBACKS_PER_TICK 8u  // calls, and one more when the last category is empty
// Readbacks also stop for the tick after this many TSC cycles (about 2 ms): the native is slow. At
// least one category is read each tick, so a pass always goes on (gtavi_vp_rb_room).
#define GTAVI_VPARTS_RB_BUDGET_CYCLES 3200000ull
#define GTAVI_VPARTS_LIST_MAX 4095u       // tokens in one option list (more = refused)
#define GTAVI_VPARTS_COMP_MAX 131072u     // component / preset registry entries (more = refused)
#define GTAVI_VPARTS_ITEM_MAX 262144u     // item registry entries (more = refused)
#define GTAVI_VPARTS_OFF_MAX 0x40000000u  // registry offsets past this are refused
#define GTAVI_VPARTS_CHECK_PERIOD 60u     // frames between kit-change checks (cache ready)
#define GTAVI_VPARTS_RECIPE_CHECKS 8u     // diagnostic recipe-check calls per walk
#define GTAVI_VPARTS_RESTARTS_MAX 3u
// vp_state.
#define GTAVI_VP_IDLE 0
#define GTAVI_VP_RECIPE 1    // scanning the preset registry for the vehicle's recipe
#define GTAVI_VP_KITS 2      // scanning the component registry for the vehicle's model
#define GTAVI_VP_RESOLVE 3   // resolving one option list's tokens in the item registry
#define GTAVI_VP_READBACK 4  // reading each category's installed token
#define GTAVI_VP_READY 5     // the cache is complete for vp_veh
#define GTAVI_VP_FAILED 6    // vp_fail says why
// vp_fail: these, or a GTAVI_PAINT_R_* refusal.
#define GTAVI_VP_F_REGISTRY 20  // a registry header or pointer failed its guard
#define GTAVI_VP_F_UNSORTED 21  // the item registry is not binary-searchable
#define GTAVI_VP_F_UNSTABLE 22  // the registries kept changing during the walk
#define GTAVI_VP_F_READ 23      // a readback refused the vehicle
// Requests and results.
#define GTAVI_VP_REQ_NONE 0
#define GTAVI_VP_REQ_INSTALL 1
#define GTAVI_VP_REQ_RESTORE 2
#define GTAVI_VP_REQ_REMOVE 3  // take the fitted part off
#define GTAVI_VP_R_NONE 0
#define GTAVI_VP_R_DONE 1
#define GTAVI_VP_R_FAILED 2   // the readback never showed the part
#define GTAVI_VP_R_NOTHING 9  // restore: the slot is already as found (or was never read)
#define GTAVI_VP_R_CANCELLED 10
#define GTAVI_VP_R_NO_RECORD 13  // no as-found part recorded, so a change could not be undone
#define GTAVI_VP_R_STALE 14      // the list is not ready, or belongs to another vehicle
#define GTAVI_VP_R_DIFFERENT 15  // the readback settled on another part (a bundle, or refused)
#define GTAVI_VP_R_MISSING 16    // a saved build's category or part is not on this car
// Reading the paint around a livery change (vp_lv_state): a livery can change it.
#define GTAVI_VP_LV_IDLE 0
#define GTAVI_VP_LV_CHANGING 1  // before read; the change's readback has not settled
#define GTAVI_VP_LV_AFTER 2     // waiting for the after read
#define GTAVI_VP_LV_AGAIN 3     // waiting for another paint reading
#define GTAVI_VP_LV_DONE 4      // the livery paint read settled
#define GTAVI_VP_LV_UNREAD 5    // a read failed (the car gone, or its data unreadable)
#define GTAVI_VP_LV_SPOILED 6   // a paint change ran in between: the reads are not the livery's
#define GTAVI_VP_LV_STOPPED 7   // retirement, another vehicle or another change of the slot
#define GTAVI_VP_LV_SETTLE 30u  // frames after the readback settles, and again, before each read
#define GTAVI_VP_LV_CHAIN_NONE 0
#define GTAVI_VP_LV_CHAIN_WAIT 1  // a livery Restore As Found: waiting for its paint read
#define GTAVI_VP_LV_CHAIN_RUNNING 2  // that paint is being put back
#define GTAVI_VP_LV_CHAIN_DONE 3    // nothing owed, or put back
#define GTAVI_VP_LV_CHAIN_FAILED 4  // not put back (or the read did not settle)
// Values 3-6, 8, 12, 17 and 18 are the shared GTAVI_PAINT_R_* refusals.
#define GTAVI_VP_FIT_UNKNOWN (-2)
#define GTAVI_VP_FIT_UNLISTED (-3)  // something is fitted that the slot's list does not have
typedef struct {
  uint32_t cat_hash;     // the item category (def +0x0c)
  uint32_t label_hash;   // key of the slot's name: the category hash (0 = none)
  const char* fallback;  // the name when the lookup misses, 0 = unknown category
  uint32_t part_count;
  int32_t installed;  // fitted index, -1 = none, or a GTAVI_VP_FIT_* value
  int32_t stock;      // index of the as-found part, -1 = none was fitted
  uint32_t group;     // GTAVI_VP_GROUP_*: its section on the page
  uint32_t shop_mask;  // the shops that offer one of its parts
} gtavi_vparts_slot;
enum {  // sections of the parts page (append only, since k_part_group stores these numbers)
  GTAVI_VP_GROUP_OTHER,
  GTAVI_VP_GROUP_PAINT,
  GTAVI_VP_GROUP_BODY_PAINT,
  GTAVI_VP_GROUP_INTERIOR_PAINT,
  GTAVI_VP_GROUP_WHEEL_PAINT,
  GTAVI_VP_GROUP_ENGINE_PAINT,
  GTAVI_VP_GROUP_CHASSIS_PAINT,
  GTAVI_VP_GROUP_WHEELS,
  GTAVI_VP_GROUP_LIGHTS,
  GTAVI_VP_GROUP_WINDOWS,
  GTAVI_VP_GROUP_STICKERS,
  GTAVI_VP_GROUP_BODY,
  GTAVI_VP_GROUP_PERFORMANCE,
  GTAVI_VP_GROUP_INTERIOR,
  GTAVI_VP_GROUP_CONDITION,
  GTAVI_VP_GROUP_UTILITY,
  GTAVI_VP_GROUP_PLATES,
  GTAVI_VP_GROUP_COUNT,
};
const char* gtavi_vparts_group_name(uint32_t group);  // "Wheels and Tyres", ...; NULL out of range
const char* gtavi_vparts_category_label(uint32_t cat);  // the category's own name, or NULL
int gtavi_vparts_category_is_baked(uint32_t cat);       // 1 when that name is the game's text
// The category's number in this build's table, from 1, for a slot without a name; 0 = unknown.
uint32_t gtavi_vparts_category_number(uint32_t cat);
typedef struct {
  uint32_t label_hash;  // the item's label key (def +0x10), 0 = none (use "Part N")
  uint8_t installed;    // 1 = fitted now
  uint8_t stock;        // 1 = the as-found part
  uint8_t unlisted;     // 1 = not in the lists, only read on the car
  uint8_t shop_mask;    // the shops that offer it
} gtavi_vparts_part;
// Moves when the list is made again or dropped (another car, on foot, another character, new parts
// data): slot and part indexes are valid only until then. A fit, restore or reading does not move
// it.
uint32_t gtavi_vparts_gen(void* user);
// Moves only for another car or character. When the list alone moved it is the same car: find a
// part again by (cat_hash, token).
uint32_t gtavi_vparts_bind_gen(void* user);
// A part's token, which with its slot's cat_hash names the part for good. 0 = bad index. 0 also
// stands for nothing fitted and 0xffffffff for a failed reading. Other high-bit tokens are valid.
uint32_t gtavi_vparts_token(void* user, int slot, int index);
// out[s] = a hash (64-bit FNV-1a) of slot s's part tokens in list order, all in one pass. Returns
// the slots written, or GTAVI_VPARTS_NOT_READY / _UNAVAILABLE.
int gtavi_vparts_digests(void* user, uint64_t* out, int max);
// The last reading of each slot, 0 = empty, UINT32_MAX = unknown. Refuses another car or an
// unfinished pass; starts nothing.
int gtavi_vparts_installed_tokens(void* user, uint32_t* out, int max);
// The slots of the car driven now: their count, or GTAVI_VPARTS_NOT_READY / _UNAVAILABLE. Asking
// starts the walk.
int gtavi_vparts_slots(void* user, gtavi_vparts_slot* out, int max);
// The pages' one buffer for those slots. Whoever reads it fills it in the same call.
extern gtavi_vparts_slot gtavi_car_slots[GTAVI_VPARTS_MAX_SLOTS];
// One slot: 1, or a refusal with `out` untouched.
int gtavi_vparts_slot_at(void* user, int slot, gtavi_vparts_slot* out);
// Read the slot's part again: something else may have changed it. It reads GTAVI_VP_FIT_UNKNOWN
// until then.
void gtavi_vparts_reread(void* user, int slot);
// 1 while the part page in front has not asked for that reading yet.
int gtavi_parts_page_unasked(void* user);
// What the walk found but could not list, so the page can say so. 1 = filled, 0 = no ready list.
typedef struct {
  uint32_t slots;           // slots listed
  uint32_t slots_refused;   // further slots the slot table could not hold
  uint32_t tokens_refused;  // parts of categories or parts the tables could not hold
  uint32_t unresolved;      // a source could not be read, independent of the capacity counts
  uint32_t left_out;        // options the lists name and the game does not have (no part is hidden)
} gtavi_vparts_coverage;
int gtavi_vparts_coverage_get(void* user, gtavi_vparts_coverage* out);
#define GTAVI_VPARTS_LEFT_OUT_TEXT \
  "The game does not have some of the options listed for this car. They are left out."
// The next category from *i on that the car was found with but its lists no longer name: 1 with its
// index and hash, 0 when none is left. Go on from *i + 1. Only a save reads these.
int gtavi_vparts_next_unlisted(void* user, uint32_t* i, uint32_t* cat);
// The N of "Part N" as the page shows it, 0 = not on this list.
int gtavi_vparts_choice_number(void* user, int slot, uint32_t token);
// A slot's parts: their count, or a refusal.
int gtavi_vparts_parts(void* user, int slot, gtavi_vparts_part* out, int max);
// Part i of a slot: 1, 0 past the last, or a refusal. Fast when read in order.
int gtavi_vparts_part_at(void* user, int slot, int i, gtavi_vparts_part* out);
// Requests, one at a time and shared with paint and Remove Tracker: 1 = queued. gtavi_vparts_op
// reports the outcome.
int gtavi_vparts_install(void* user, int slot, int index);
// Back to the part the car was found with, which need not be the factory's.
int gtavi_vparts_restore(void* user, int slot);
// Take the fitted part off ("None"). Only in the part-remove diagnostic. Refused when the slot's
// as-found part was not read: it could not be put back.
int gtavi_vparts_remove(void* user, int slot);
// The state of a slot's request; slot -1 = of the walk itself.
void gtavi_vparts_op(void* user, int slot, gtavi_op_state* out);
// Why the parts cannot be browsed now, or NULL.
const char* gtavi_vparts_unavailable(void* user);
// Why they cannot be changed now: browsing stays open while another change runs.
const char* gtavi_vparts_change_unavailable(void* user);
// --- Saved Builds. A choice names a category by hash and what it should hold.
#define GTAVI_VPARTS_FIT 0       // the part `token`
#define GTAVI_VPARTS_EMPTY 1     // nothing
#define GTAVI_VPARTS_AS_FOUND 2  // apply only: the part the car was found with
#define GTAVI_VPARTS_UNKNOWN 3   // capture only: the slot could not be read
typedef struct {
  uint32_t cat_hash;
  uint32_t token;  // the part for FIT, else 0
  int32_t kind;    // GTAVI_VPARTS_*
} gtavi_vparts_choice;
// What each slot of the car holds now, read from the car: a mark from an earlier reading may be out
// of date. The first call starts the pass and it returns GTAVI_VPARTS_NOT_READY until that is done;
// then the count, first the slots, then the categories the lists do not name that hold or held a
// part. The answer lasts about GTAVI_FEEDBACK_TICKS, after which a call starts another pass.
int gtavi_vparts_capture(void* user, gtavi_vparts_choice* out, int max);
// Apply a saved configuration to the car driven now: the choices, then a palette index per zone (-1
// = leave it, NULL = no paint). One change at a time through the ordinary part and paint paths,
// each read back, with one notification at the end. A saved second coat replaces the one that comes
// with the palette colour. Another car or list cancels the rest; what landed stays. Other changes
// are refused while it runs. 1 = accepted; 0 = busy, not ready, or a bad list
// (gtavi_vparts_apply_refused).
int gtavi_vparts_apply(void* user, const gtavi_vparts_choice* list, int n, const int32_t paint[2]);
// The model the build was saved on, after an accepted apply. Only on that model is a part tried
// that the car's list does not offer, and only in the buildraw diagnostic.
void gtavi_vparts_apply_model(void* user, uint64_t model);
// Why the last apply was refused, while that is recent, else NULL.
enum {
  GTAVI_VPA_X_NONE = 0,
  GTAVI_VPA_X_UNAVAILABLE,  // retiring, or the parts natives are not bound
  GTAVI_VPA_X_BUSY,         // another batch, or a paint change, is running
  GTAVI_VPA_X_NOT_READY,    // this car's parts are not read (yet)
  GTAVI_VPA_X_LIST,         // the list itself: a category named twice, a bad kind or token, empty
};
const char* gtavi_vparts_apply_refused(void* user);
// 1 when `cat` is one of the paint categories (5 zones x colour, second coat, finish), which a
// saved build holds beside its parts.
int gtavi_build_cat_is_paint(uint32_t cat);
// The zone whose colour `cat` holds (0..4), or -1 for any other category.
int32_t gtavi_build_cat_colour_zone(uint32_t cat);
#define GTAVI_VPB_MISS_KEEP 8u
#define GTAVI_VPB_MISS_NO_SLOT 1   // the category is not a slot on this car
#define GTAVI_VPB_MISS_UNLISTED 2  // the slot is there; the token is not on its list
#define GTAVI_VPB_MISS_NOT_ITEM 3  // paint: not an enabled item of the saved category
// Spawn This Build: spawn the build's model with the player in it, read its parts and apply the
// build. The build is copied at the call. The menu must be open while the parts are read. 1 =
// queued.
int gtavi_build_spawn(void* user, int32_t build_index);
// Apply a build of prefs.builds to the car driven now: its parts in order (outcome i is part i),
// then its colours. The caller checks the model. 1 = accepted.
int gtavi_build_apply(void* user, int32_t build_index);
// Why Apply and Spawn This Build refuse a build that gtavi_prefs_build_incomplete marks.
#define GTAVI_BUILD_INCOMPLETE_TEXT "This build may be missing parts"
// Why Spawn This Build cannot run now, or NULL.
const char* gtavi_build_spawn_unavailable(void* user, int32_t build_index);
#define GTAVI_BS_IDLE 0
#define GTAVI_BS_SPAWN 1
#define GTAVI_BS_WALK 2
#define GTAVI_BS_APPLY 3
#define GTAVI_BS_STOP_SPAWN 4  // waiting for a create admitted before the stop
#define GTAVI_BS_R_DONE 1
#define GTAVI_BS_R_PARTIAL 2
#define GTAVI_BS_R_FAILED 3
#define GTAVI_BS_R_CANCELLED 4
#define GTAVI_BS_R_SPAWNED_STOPPED 5
#define GTAVI_BS_R_NOT_APPLIED 6  // spawned, but no parts batch was admitted
// Why NOT_APPLIED: what was seen when it gave up.
#define GTAVI_BS_W_NONE 0
#define GTAVI_BS_W_NOT_IN_IT 1  // the player was seen in no vehicle or another one
#define GTAVI_BS_W_UNREAD 2     // the new car's parts list could not be read
#define GTAVI_BS_W_TIMEOUT 3    // the parts were not read in time (menu closed, no vehicle reading)
#define GTAVI_BS_WALK_TICKS 1800u  // about 60 s
// Factory presets (catalog_factory.c), only compared with the parts read on the car driven now;
// nothing is applied.
typedef struct {
  uint32_t key;        // the preset key
  uint32_t tokens;     // its direct item tokens
  uint32_t listed;     // ... offered on this car
  uint32_t matching;   // ... fitted now in their category
  uint32_t differing;  // ... whose category holds another part (or nothing)
  uint32_t unknown;    // ... whose category's last readback failed
} gtavi_factory_cmp;
// How many presets `model` has.
int gtavi_factory_count(void* user, uint64_t model);
// The n-th preset of `model` against the car driven now: 1 = filled, 0 = no ready list or no
// preset.
int gtavi_factory_compare(void* user, uint64_t model, int n, gtavi_factory_cmp* out);
// Per-step outcome (GTAVI_VPC_*).
#define GTAVI_VPC_NOT_RUN 0  // not reached (cancelled before it), or the change never started
#define GTAVI_VPC_APPLIED 1  // changed and verified by readback
#define GTAVI_VPC_ALREADY 2  // the readback showed it already right: no change
#define GTAVI_VPC_MISSING 3  // the category is not a slot on this car, or the token is not listed
#define GTAVI_VPC_REFUSED 4  // a guard refused it before any change (not the driver, no data, ...)
#define GTAVI_VPC_FAILED 5   // changed, but the readback did not show it (or showed another part)
#define GTAVI_VPC_UNVERIFIED 6  // a step ran but its readback or final check did not settle
// Batch result.
#define GTAVI_VPB_NONE 0
#define GTAVI_VPB_RUNNING 1
#define GTAVI_VPB_DONE 2        // every step applied or already right
#define GTAVI_VPB_INCOMPLETE 3  // finished; some steps missing, refused, failed or unverified
#define GTAVI_VPB_CANCELLED 4   // another car, a dropped list, or stopped
typedef struct {
  int32_t result;  // GTAVI_VPB_* (the last batch's, until another is accepted)
  uint32_t n;      // part choices
  uint32_t applied, already, missing, refused, failed, unverified, not_run;  // over the choices
  int32_t paint_out[2];  // GTAVI_VPC_* per zone, -1 = not requested
} gtavi_vparts_summary;
void gtavi_vparts_apply_summary(void* user, gtavi_vparts_summary* out);
// One choice's outcome (GTAVI_VPC_*), -1 = out of range.
int gtavi_vparts_apply_outcome(void* user, int i);
void gtavi_vparts_apply_op(void* user, gtavi_op_state* out);

// Mod Shop's one-press rows run the same way; each row shows only its own run.
#define GTAVI_VPB_FROM_BUILD 0         // a saved build (Apply, Spawn This Build)
#define GTAVI_VPB_FROM_MAX_UPGRADE 1   // Max Upgrade
#define GTAVI_VPB_FROM_RANDOM_PAINT 2  // Random Paint
#define GTAVI_VPB_FROM_RESTORE_ALL 3   // the whole car's Restore As Found
void gtavi_vparts_origin_op(void* user, int32_t origin, gtavi_op_state* out);
// Max Upgrade: the dearest listed part for engine, transmission, induction and intake, and set
// choices for aero and tyres. 1 = started.
int gtavi_vparts_max_upgrade(void* user);
const char* gtavi_vparts_max_upgrade_unavailable(void* user);
// What it would change, or what its run on this car did.
typedef struct {
  uint32_t cat_hash, label_hash, token, part_label;
  uint8_t outcome;  // GTAVI_VPC_*; in a preview, ALREADY or NOT_RUN
} gtavi_max_upgrade_row;
typedef struct {
  int32_t result;  // GTAVI_VPB_NONE for the preview
  int32_t done;
  gtavi_max_upgrade_row rows[6];
} gtavi_max_upgrade_card;
int gtavi_vparts_max_upgrade_info(void* user, gtavi_max_upgrade_card* card);
// Random Paint: a random colour for primary and secondary, each another than the car has. 1 =
// started.
int gtavi_vparts_random_paint(void* user);
const char* gtavi_vparts_random_paint_unavailable(void* user);
// Restore As Found: reads the slots again, puts back every difference, reads them once more, then
// restores the paint the menu changed on this car. It ends INCOMPLETE with GTAVI_VP_R_NO_RECORD
// when the car's record is known to lack a category, and with GTAVI_PAINT_R_NOTHING when its
// original paint was forgotten for another car's. 1 = started.
int gtavi_vparts_restore_all(void* user);
const char* gtavi_vparts_restore_all_unavailable(void* user);
// While its result shows: the category of the first slot still different at the last reading, its
// name's key in *label and how many more in *others. 0 = none was, or the run ended for another
// reason.
uint32_t gtavi_vparts_restore_missed(void* user, uint32_t* label, int32_t* others);
// Save Current Build: read every slot and the paint of the car driven now and append a build to the
// prefs. A build is whole or not made: a list the walk could not complete, a slot or paint item
// that cannot be read, and a car with more entries than fit are refused (GTAVI_SB_R_*). 1 = queued.
int gtavi_build_save(void* user);
// How many entries a save of the car driven now takes, or -1 while its list is not ready.
int gtavi_build_save_entries(void* user);
// Delete build `index`; the later ones move up. 1 = queued.
int gtavi_build_delete(void* user, int32_t index);
// Follow a build's place in the list when others are deleted. -1 unbinds it.
enum { GTAVI_SB_PAGE, GTAVI_SB_APPLY, GTAVI_SB_SPAWN, GTAVI_SB_REFUSED, GTAVI_SB_REFS };
GTAVI_SHARED void gtavi_build_bind(unsigned ref, int32_t index);
GTAVI_SHARED int32_t gtavi_build_index(unsigned ref);
GTAVI_SHARED int gtavi_build_take_shift(uint32_t index);
// Rename build `index` (gtavi_prefs_name_copy cleans the text). 1 = queued, 0 = no such build,
// nothing left of the name, or another request waiting. Names may repeat.
int gtavi_build_rename(void* user, int32_t index, const char* text);
// The requests and their results: whether one of `which` (GTAVI_SB_WAIT_*) waits, the last
// GTAVI_SB_R_* and its tick, the build it made or renamed, and why a save was refused: the slots it
// could not read, the room in the store, the reason the parts page gives.
#define GTAVI_SB_WAIT_SAVE 1u
#define GTAVI_SB_WAIT_DELETE 2u
#define GTAVI_SB_WAIT_RENAME 4u
GTAVI_SHARED int gtavi_build_waiting(const void* user, uint32_t which);
GTAVI_SHARED int32_t gtavi_build_result(const void* user);
GTAVI_SHARED uint32_t gtavi_build_result_tick(const void* user);
GTAVI_SHARED int32_t gtavi_build_result_index(const void* user, int renamed);
GTAVI_SHARED int32_t gtavi_build_unread(const void* user);
GTAVI_SHARED uint32_t gtavi_build_room(const void* user);
GTAVI_SHARED const char* gtavi_build_reason(const void* user);
#define GTAVI_SB_R_NONE 0
#define GTAVI_SB_R_SAVED 1
#define GTAVI_SB_R_DELETED 2
#define GTAVI_SB_R_FULL 3       // all GTAVI_PREFS_BUILDS are used
#define GTAVI_SB_R_UNREAD 4     // sb_unread slots or paint items could not be read: nothing saved
#define GTAVI_SB_R_REFUSED 5    // the parts browser refused (sb_reason): not the driver, ...
#define GTAVI_SB_R_CHANGED 6    // the vehicle changed during the save
#define GTAVI_SB_R_TIMEOUT 7    // a pass did not finish in time
#define GTAVI_SB_R_CANCELLED 8  // the menu closed or stopped during the save
#define GTAVI_SB_R_NO_MODEL 9   // the model could not be read
#define GTAVI_SB_R_NO_ROOM 10   // the saved-builds part store is short: sb_room parts free
#define GTAVI_SB_R_RENAMED 11
#define GTAVI_SB_R_TOO_MANY 12  // the car takes more entries than one build holds
// How long a save has once the list is ready. A pass reads at least one category a tick, and one
// that has to be repeated starts in the first half.
#define GTAVI_SB_CAPTURE_TICKS (GTAVI_VPARTS_MAX_CATS + GTAVI_VPARTS_MAX_SLOTS + 60u)
GTAVI_SHARED void gtavi_worker_paint(gtavi_worker_mem* m);        // paint and Remove Tracker
GTAVI_SHARED int gtavi_paint_car_gone(gtavi_worker_mem* m, const uint64_t veh[2], uint64_t ent,
                                      uint32_t id);
GTAVI_SHARED void gtavi_vparts_drop_pending(gtavi_worker_mem* m);
GTAVI_SHARED gtavi_job_phase gtavi_build_apply_job_state(const gtavi_worker_mem* m);
GTAVI_SHARED void gtavi_build_apply_job_stop(gtavi_worker_mem* m);
GTAVI_SHARED void gtavi_vparts_batch_step(gtavi_worker_mem* m);   // a saved build's next change
GTAVI_SHARED int gtavi_vparts_batch_stopping(const gtavi_worker_mem* m);
GTAVI_SHARED int gtavi_vpb_here(gtavi_worker_mem* m);
GTAVI_SHARED int gtavi_vpb_has_coat(const gtavi_worker_mem* m, int32_t zone);
GTAVI_SHARED int gtavi_paint_receipt_current(const gtavi_worker_mem* m);
GTAVI_SHARED int32_t gtavi_paint_check_restored(gtavi_worker_mem* m, int32_t bit);
GTAVI_SHARED void gtavi_worker_vparts(gtavi_worker_mem* m);       // the parts walk and requests
GTAVI_SHARED void gtavi_pn_mark(gtavi_worker_mem* m);             // a page that shows them is open
GTAVI_SHARED void gtavi_worker_part_names(gtavi_worker_mem* m);   // the part names' text block
GTAVI_SHARED void gtavi_worker_paint_scan(gtavi_worker_mem* m);   // diagnostic, read only
GTAVI_SHARED void gtavi_worker_names_rt(gtavi_worker_mem* m);     // run-time paint names
GTAVI_SHARED void gtavi_worker_builds(gtavi_worker_mem* m);       // Saved Builds' requests
GTAVI_SHARED gtavi_job_phase gtavi_build_spawn_job_state(const gtavi_worker_mem* m);
GTAVI_SHARED void gtavi_build_spawn_job_stop(gtavi_worker_mem* m);
GTAVI_SHARED void gtavi_worker_build_spawn(gtavi_worker_mem* m);  // Spawn This Build's steps
// 1 while paint, Remove Tracker, a part or a saved build changes the car: one change runs at a
// time.
GTAVI_SHARED int gtavi_user_change_busy(const gtavi_worker_mem* m);
// 0 once the parts list is ready for the car driven now, else a refusal.
GTAVI_SHARED int gtavi_vp_ready_for_ui(gtavi_worker_mem* m);

// --- Between the files of the Mod Shop. ---
GTAVI_SHARED int32_t gtavi_bundle_recovery_at(const gtavi_worker_mem* m, const uint64_t veh[2],
                                              uint64_t ent, uint32_t id);
GTAVI_SHARED int32_t gtavi_bundle_recovery_free(const gtavi_worker_mem* m);
#define GTAVI_RESPRAY_BLOCKED_TEXT "Restore unconfirmed. Try Restore Original Paint."
GTAVI_SHARED_DECL const char k_respray_blocked[sizeof(GTAVI_RESPRAY_BLOCKED_TEXT)];
GTAVI_SHARED_DECL const char* const k_paint_why[GTAVI_PAINT_R_NO_FINISH + 1];
GTAVI_SHARED const char* gtavi_paint_result_text(gtavi_worker_mem* m, int32_t kind, int32_t r);
GTAVI_SHARED void gtavi_paint_cancel(gtavi_worker_mem* m, int32_t reason);
GTAVI_SHARED int32_t gtavi_pv_open(gtavi_worker_mem* m, int32_t z, int finish);
GTAVI_SHARED int gtavi_pv_record_ours(const gtavi_worker_mem* m);
GTAVI_SHARED int gtavi_paint_pair_matches(const gtavi_worker_mem* m, int32_t z, uint32_t base,
                                          uint32_t coat);
GTAVI_SHARED uint32_t gtavi_paint_colour_bit(int32_t zone);
GTAVI_SHARED uint32_t gtavi_paint_finish_bit(int32_t zone);
GTAVI_SHARED void gtavi_paint_claim(gtavi_worker_mem* m, int32_t z, uint32_t bit);
GTAVI_SHARED void gtavi_paint_fitted(gtavi_worker_mem* m, int32_t z, uint32_t bit);
GTAVI_SHARED int gtavi_pv_capture_model(gtavi_worker_mem* m, const uint8_t* ent);
GTAVI_SHARED int gtavi_paint_pressed(const gtavi_worker_mem* m);
GTAVI_SHARED void gtavi_paint_used(const gtavi_worker_mem* m, int32_t kind, int32_t index);
GTAVI_SHARED int gtavi_paint_press_matches(const gtavi_worker_mem* m, const uint8_t* ent);
GTAVI_SHARED int32_t gtavi_paint_bound_entity(const uint8_t* ent, uint64_t bound_ent,
                                              uint32_t bound_id, uint64_t bound_model);
GTAVI_SHARED void gtavi_pv_restore_record(gtavi_worker_mem* m);
GTAVI_SHARED void gtavi_pv_commit_colour(gtavi_worker_mem* m, int32_t z);
GTAVI_SHARED void gtavi_pv_commit_finish(gtavi_worker_mem* m, int32_t z, uint32_t fitted);
GTAVI_SHARED void gtavi_pv_take_pick(gtavi_worker_mem* m, int32_t zone, int finish);
GTAVI_SHARED void gtavi_pv_end(gtavi_worker_mem* m, int32_t result);
GTAVI_SHARED int gtavi_pv_finish_allowed(const gtavi_worker_mem* m, int32_t index);
GTAVI_SHARED void gtavi_pv_take_colour(gtavi_worker_mem* m);
GTAVI_SHARED void gtavi_pv_interrupt_finish(gtavi_worker_mem* m, int32_t why);
GTAVI_SHARED int gtavi_pv_change(const gtavi_worker_mem* m);
GTAVI_SHARED int gtavi_pv_changed(const gtavi_worker_mem* m, uint32_t tok, uint32_t layer,
                                  int reverting);
GTAVI_SHARED int32_t gtavi_pv_identity(const gtavi_worker_mem* m, const uint8_t* ent);
GTAVI_SHARED int32_t gtavi_pv_bound_target(gtavi_worker_mem* m, uint64_t veh[2], uint64_t* ent_out);
GTAVI_SHARED int32_t gtavi_pv_finish_read(gtavi_worker_mem* m, uint32_t* type);
GTAVI_SHARED void gtavi_pv_report(gtavi_worker_mem* m, int32_t r);
GTAVI_SHARED void gtavi_pv_superseded(gtavi_worker_mem* m, int32_t r);
GTAVI_SHARED void gtavi_pv_displaced(gtavi_worker_mem* m);
GTAVI_SHARED void gtavi_pv_lost_colour(gtavi_worker_mem* m);
GTAVI_SHARED void gtavi_pv_restore_feedback(gtavi_worker_mem* m);
GTAVI_SHARED void gtavi_pv_back_service(gtavi_worker_mem* m);
GTAVI_SHARED void gtavi_pv_verify_gap(gtavi_worker_mem* m, int32_t why);
GTAVI_SHARED void gtavi_pv_watch(gtavi_worker_mem* m);
GTAVI_SHARED int gtavi_pv_tick(gtavi_worker_mem* m, int32_t finish_index, int32_t finish_zone);
GTAVI_SHARED void gtavi_paint_zone_receipt(gtavi_worker_mem* m, const uint64_t veh[2], uint64_t ent,
                                           uint32_t id);
GTAVI_SHARED void gtavi_paint_report(gtavi_worker_mem* m, int32_t r);
GTAVI_SHARED void gtavi_paint_put(gtavi_worker_mem* m, const uint64_t veh[2], int32_t zone,
                                  int32_t part, uint32_t want, uint32_t fitted);
GTAVI_SHARED int gtavi_paint_record_here(const gtavi_worker_mem* m, const uint64_t veh[2],
                                         uint64_t ent);
GTAVI_SHARED void gtavi_paint_player_choice(gtavi_worker_mem* m, uint32_t bit);
GTAVI_SHARED void gtavi_paint_restore_step(gtavi_worker_mem* m);
GTAVI_SHARED void gtavi_paint_verified(gtavi_worker_mem* m);
GTAVI_SHARED int gtavi_paint_settle_expired(const gtavi_worker_mem* m, uint32_t tick, uint64_t tsc);
GTAVI_SHARED void gtavi_paint_service(gtavi_worker_mem* m, int32_t req);
#define GTAVI_PAINT_BUNDLE_REVERT (1u << 31)
GTAVI_SHARED void gtavi_bundle_begin(gtavi_worker_mem* m, uint32_t seen, uint32_t retry);
GTAVI_SHARED void gtavi_bundle_tick(gtavi_worker_mem* m, int stopping);
GTAVI_SHARED void gtavi_tracker_report(gtavi_worker_mem* m, int32_t r);
GTAVI_SHARED void gtavi_tracker_service(gtavi_worker_mem* m);
GTAVI_SHARED void gtavi_tracker_verify(gtavi_worker_mem* m);
GTAVI_SHARED int gtavi_paint_preview_here(const gtavi_worker_mem* m);
GTAVI_SHARED int gtavi_paint_busy(const gtavi_worker_mem* m);
// A paint, part or tracker change is running. gtavi_paint_busy is also 1 while a respray of this
// car is unconfirmed, until the player settles it.
GTAVI_SHARED int gtavi_paint_running(const gtavi_worker_mem* m);
GTAVI_SHARED const char* gtavi_need_custom(const gtavi_worker_mem* m, int need_catalog);
GTAVI_SHARED uint32_t gtavi_paint_part_category(int32_t zone, int32_t part);
GTAVI_SHARED int gtavi_paint_cat_part(uint32_t cat, int32_t* zone, int32_t* part);
GTAVI_SHARED int32_t gtavi_item_read(gtavi_worker_mem* m, const uint64_t veh[2], uint32_t cat,
                                     uint32_t* calls);
GTAVI_SHARED uint32_t gtavi_paint_read_part(gtavi_worker_mem* m, const uint64_t veh[2],
                                            int32_t zone, int32_t part);
GTAVI_SHARED uint32_t gtavi_paint_read(gtavi_worker_mem* m, const uint64_t veh[2], int32_t zone);
GTAVI_SHARED int32_t gtavi_custom_target(gtavi_worker_mem* m, uint64_t veh[2], uint64_t* ent_out);
GTAVI_SHARED int32_t gtavi_paint_target(gtavi_worker_mem* m, uint64_t veh[2], uint64_t* ent_out);
GTAVI_SHARED void gtavi_paint_select(gtavi_worker_mem* m, const uint64_t veh[2], uint64_t ent);
GTAVI_SHARED void gtavi_paint_recall(gtavi_worker_mem* m, const uint64_t veh[2], uint64_t ent,
                                      uint32_t id, uint64_t model);
GTAVI_SHARED void gtavi_paint_replace_record(gtavi_worker_mem* m, const uint64_t veh[2],
                                              uint64_t ent, uint32_t id, uint64_t model);
GTAVI_SHARED int gtavi_vp_item_info(gtavi_worker_mem* m, uint32_t token, uint32_t* cat,
                                    uint32_t* label, uint8_t* shop);
GTAVI_SHARED int32_t gtavi_vp_index_of(const gtavi_worker_mem* m, uint32_t ci, uint32_t token,
                                       int listed_only);
GTAVI_SHARED gtavi_vparts_stock* gtavi_vp_rec(gtavi_worker_mem* m);
GTAVI_SHARED void gtavi_vp_coat_found(const gtavi_worker_mem* m, gtavi_vparts_stock* r,
                                      uint32_t cat, uint32_t fitted);
GTAVI_SHARED void gtavi_vp_stock_changed(gtavi_worker_mem* m, const uint64_t veh[2], uint64_t ent,
                                         uint32_t id, uint32_t cat);
GTAVI_SHARED int gtavi_vp_stock_get(const gtavi_vparts_stock* r, uint32_t cat, uint32_t* tok);
GTAVI_SHARED void gtavi_vp_ensure(gtavi_worker_mem* m, uint32_t ci, uint32_t token);
GTAVI_SHARED int32_t gtavi_vp_readback(gtavi_worker_mem* m, const uint64_t veh[2], uint32_t cat);
GTAVI_SHARED int gtavi_vp_rb_room(gtavi_worker_mem* m, uint32_t calls, uint64_t started);
GTAVI_SHARED void gtavi_vp_record_slot(gtavi_worker_mem* m, uint32_t slot, int32_t read);
GTAVI_SHARED int gtavi_vp_check_bound(gtavi_worker_mem* m, const uint64_t veh[2]);
GTAVI_SHARED const char* gtavi_vp_why(int32_t r);
GTAVI_SHARED const char* gtavi_vp_shop_unavailable(gtavi_worker_mem* m);
GTAVI_SHARED const char* gtavi_vp_fail_text(int32_t f);
GTAVI_SHARED int32_t gtavi_vp_slot_of(const gtavi_worker_mem* m, uint32_t cat);
GTAVI_SHARED uint32_t gtavi_vp_find_cat(const gtavi_worker_mem* m, uint32_t cat);
GTAVI_SHARED int32_t gtavi_vp_add_listed_slot(gtavi_worker_mem* m, uint32_t cat, uint32_t token);
GTAVI_SHARED int32_t gtavi_vp_add_found_slot(gtavi_worker_mem* m, uint32_t cat, int32_t read);
GTAVI_SHARED int32_t gtavi_vp_read_single(gtavi_worker_mem* m, uint32_t cat);
GTAVI_SHARED gtavi_vparts_choice gtavi_vp_choice(uint32_t cat, int32_t read);
GTAVI_SHARED int gtavi_vp_snapshot(gtavi_worker_mem* m, int store);
GTAVI_SHARED void gtavi_vp_read_slots(gtavi_worker_mem* m, uint32_t* next);
GTAVI_SHARED int gtavi_vp_fitted_known(gtavi_worker_mem* m, const gtavi_vparts_choice* cap, int n);
GTAVI_SHARED int gtavi_vp_bound(const gtavi_worker_mem* m);
GTAVI_SHARED uint32_t gtavi_vp_slot_label_key(uint32_t cat);
GTAVI_SHARED int gtavi_vp_keep_fitted(uint32_t fitted, uint32_t want);
GTAVI_SHARED int gtavi_vp_post(gtavi_worker_mem* m, int32_t req, int slot, int index);
GTAVI_SHARED void gtavi_vp_drop(gtavi_worker_mem* m);
GTAVI_SHARED void gtavi_vp_refresh(gtavi_worker_mem* m);
GTAVI_SHARED uint32_t gtavi_vp_group(uint32_t cat);
GTAVI_SHARED const char* gtavi_vp_label(uint32_t cat);
// The name key of each listed part, beside vp_tok. Entries from vp_n on are left from an earlier
// list.
GTAVI_SHARED_DECL uint32_t gtavi_vp_part_label[GTAVI_VPARTS_MAX_PARTS];
GTAVI_SHARED int gtavi_vp_rd32(gtavi_worker_mem* m, uint64_t p, uint32_t* v);
GTAVI_SHARED int gtavi_vp_rd64(gtavi_worker_mem* m, uint64_t p, uint64_t* v);
GTAVI_SHARED int gtavi_vp_cat_index(gtavi_worker_mem* m, uint32_t cat);
GTAVI_SHARED void gtavi_vp_add(gtavi_worker_mem* m, uint32_t token);
GTAVI_SHARED int gtavi_vp_scan_recipe(gtavi_worker_mem* m, uint32_t i);
GTAVI_SHARED int gtavi_vp_scan_comp(gtavi_worker_mem* m, uint32_t i);
GTAVI_SHARED int32_t gtavi_vp_nth(const gtavi_worker_mem* m, uint32_t ci, uint32_t index);
GTAVI_SHARED void gtavi_vp_stock_bind(gtavi_worker_mem* m);
GTAVI_SHARED void gtavi_vp_slot_marks(gtavi_worker_mem* m, uint32_t s);
GTAVI_SHARED void gtavi_vp_finalize(gtavi_worker_mem* m);
GTAVI_SHARED int gtavi_vp_same_entity(gtavi_worker_mem* m);
GTAVI_SHARED int32_t gtavi_paint_palette_index(int32_t zone, uint32_t token);
GTAVI_SHARED int32_t gtavi_paint_current(gtavi_worker_mem* m, const uint64_t veh[2], int32_t zone);
GTAVI_SHARED int gtavi_paint_catalog(void);
GTAVI_SHARED void gtavi_paint_rgb_tick(gtavi_worker_mem* m);
GTAVI_SHARED int32_t gtavi_paint_rim_read_index(gtavi_worker_mem* m, const uint64_t veh[2]);
GTAVI_SHARED int32_t gtavi_paint_rim_finish_read_index(gtavi_worker_mem* m, const uint64_t veh[2]);

#ifdef __cplusplus
}
#endif
