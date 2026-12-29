// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) RaringM
#pragma once

// Player page: god mode, health, wanted level, movement, Focus, money, stats, No-Clip and
// Telekinesis. What its rows and the worker share: requests, states, result codes and limits.

#include "menu/core/worker_core.h"

#include "menu/core/blob_linkage.h"

#ifdef __cplusplus
extern "C" {
#endif

#define GTAVI_GOD_REHOMED_LEFT 2  // god_release_rehomed: restored on the character left behind

// Heal restores full health. It does nothing to a character at 0 health.
#define GTAVI_SELF_REQ_HEAL 1u
#define GTAVI_SELF_R_NONE 0
#define GTAVI_SELF_R_DONE 1
#define GTAVI_SELF_R_NOT_READY 2
#define GTAVI_SELF_R_DEAD 3
void gtavi_feature_heal(int row, int32_t value, void* user);
#define GTAVI_SELF_R_NO_ARMOUR 4
#define GTAVI_SELF_R_NOT_HEALABLE 5  // downed, or a queued heal timed out
#define GTAVI_SELF_R_HEAL_QUEUED 6   // the heal waits for a passing state to clear
#define GTAVI_HEAL_CHECK_FRAMES 30u  // how long a heal has to read back
static inline gtavi_job_phase gtavi_heal_job_state(const gtavi_worker_mem* m) {
  if (m->heal_pending) {
    return GTAVI_JOB_RUNNING;
  }
  return (m->self_request & GTAVI_SELF_REQ_HEAL) ? GTAVI_JOB_WAITING : GTAVI_JOB_IDLE;
}
GTAVI_SHARED void gtavi_heal_job_stop(gtavi_worker_mem* m);
#define GTAVI_SELF_R_CANCELLED 7   // a waiting heal was dropped: another character, or release_all
#define GTAVI_SELF_R_HEAL_SHORT 8  // sent, but health reads below full
#define GTAVI_SELF_R_UNBOUND 9
#define GTAVI_SELF_REQ_CLEAN 8u
void gtavi_feature_clean_player(int row, int32_t value, void* user);
void gtavi_clean_player_op(const gtavi_menu_item* it, gtavi_op_state* out, void* user);
GTAVI_SHARED int32_t gtavi_self_outcome(const gtavi_worker_mem* m, uint32_t action);
#define GTAVI_INVIS_PERIOD 30u
// The character played, as this tick read them, can be written to: an address and a handle that
// name the same ped.
static inline int gtavi_played_ready(const gtavi_worker_mem* m) {
  const gtavi_played_identity* played = &m->played_identity;
  const gtavi_applied_ped* obs = &played->observed;
  return obs->ped && (obs->h[0] || obs->h[1]) && (!m->entity_resolver || played->coherent);
}
// The character played is the one recorded.
static inline int gtavi_played_is(const gtavi_worker_mem* m, uint64_t ped, const uint64_t h[2]) {
  const gtavi_applied_ped* obs = &m->played_identity.observed;
  return obs->ped == ped && obs->h[0] == h[0] && obs->h[1] == h[1];
}
// Where to restore a setting that was put on a recorded character.
enum {
  GTAVI_OWNED_SEND,  // `h` names them (their new handle after a load)
  GTAVI_OWNED_GONE,  // somebody else is played and they no longer exist
  GTAVI_OWNED_OWED,  // neither can be read: nothing is sent, the restore stays owed
};
// `rehandled` (may be NULL) remembers a proven new handle until the release.
GTAVI_SHARED int gtavi_owned_release_to(gtavi_worker_mem* m, uint64_t ped, uint64_t h[2],
                                        const uint64_t seen[2], uint32_t row, uint32_t* rehandled);
// 1 when this reading proves the same character has another handle.
GTAVI_SHARED int gtavi_owned_note(gtavi_worker_mem* m, uint64_t ped, const uint64_t h[2],
                                  uint64_t seen[2]);
// No-Clip's and Invisible's rows: WAITING while their restore is owed.
void gtavi_owed_restore_op(const gtavi_menu_item* it, gtavi_op_state* out, void* user);
int gtavi_status_heal(void* user);
// Heal's row, with a reason.
void gtavi_op_heal(const gtavi_menu_item* it, gtavi_op_state* out, void* user);
int gtavi_status_armour(void* user);
#define GTAVI_SELF_REQ_ARMOUR 4u
void gtavi_feature_refill_armour(int row, int32_t value, void* user);
#define GTAVI_RUN_RESULT_FRAMES 150u  // how long a reason shows
// Stay On Bike: SET_PED_CAN_BE_KNOCKED_OFF_VEHICLE. There is no getter, and the game's scripts
// restore 0, so Off writes 0. It is sent once and again whenever the player gets into a vehicle,
// because scripts write it too: a mission's own value stands until then. When the character
// changes, the one left behind gets 0 and the new one is set.
void gtavi_feature_stay_on_bike(int row, int32_t value, void* user);
void gtavi_stay_on_bike_op(const gtavi_menu_item* it, gtavi_op_state* out, void* user);
extern int32_t gtavi_menu_stay_on_bike;  // the row's value
#define GTAVI_BIKE_MODE_NEVER 1u
#define GTAVI_BIKE_MODE_DEFAULT 0u
#define GTAVI_BIKE_R_NONE 0
#define GTAVI_BIKE_R_ON 1           // on the current character
#define GTAVI_BIKE_R_RELEASED 2     // 0 written on the same character
#define GTAVI_BIKE_R_PAUSED 3       // unused
#define GTAVI_BIKE_R_ACTOR 4        // unused
#define GTAVI_BIKE_R_UNAVAILABLE 5  // the setter is not bound in this build
#define GTAVI_BIKE_R_CHANGED 6      // the character was gone, so no reset was sent
// SET_PLAYER_HEALTH_RECHARGE_MULTIPLIER writes the current character's own record. After a
// switch, reset the previous character with SET_HEALTH_RECHARGE_MULTIPLIER on their ped before
// setting the new rate. There is no getter, so reset to 1.0. A mission can overwrite the rate.
// Send it again on leaving the mission inventory. The effect on healing speed is unknown.
#define GTAVI_REGEN_RATES 4
extern const float
    gtavi_regen_rates[GTAVI_REGEN_RATES];  // 1.0 = Normal, 10.0 = the most the game's scripts use
void gtavi_feature_health_regen(int row, int32_t value, void* user);  // value: rate index
void gtavi_health_regen_op(const gtavi_menu_item* it, gtavi_op_state* out, void* user);
extern int32_t gtavi_menu_health_regen;  // the row's value
#define GTAVI_REGEN_R_NONE 0
#define GTAVI_REGEN_R_ON 1           // the rate is on the player
#define GTAVI_REGEN_R_RELEASED 2     // 1.0 written
#define GTAVI_REGEN_R_PAUSED 3       // unused
#define GTAVI_REGEN_R_UNAVAILABLE 4  // the setter or the player index is not bound
#define GTAVI_REGEN_R_AWAY 5         // unused
#define GTAVI_BREATH_SECONDS 100000.0f
#define GTAVI_SELF_ASSERT_PERIOD 30u
#define GTAVI_HEALTH_SAMPLE_PERIOD 15u

// Focus (gtavi_worker_mem.foc_*).
void gtavi_feature_focus_refill(int row, int32_t value, void* user);    // action
void gtavi_feature_infinite_focus(int row, int32_t value, void* user);  // toggle
void gtavi_focus_refill_op(const gtavi_menu_item* it, gtavi_op_state* out, void* user);
void gtavi_infinite_focus_op(const gtavi_menu_item* it, gtavi_op_state* out, void* user);
const char* gtavi_focus_unavailable(void* user);  // why Focus cannot be changed now (0 = it can)
#define GTAVI_FOCUS_SLOT 0u                       // the slot the game's scripts fill on the player
#define GTAVI_FOCUS_PAGE_ID 0x0140u               // Player > Status
#define GTAVI_FOCUS_SAMPLE_PERIOD 3u   // ticks between readings (menu open or Infinite Focus on)
#define GTAVI_FOCUS_VERIFY_TICKS 20u   // Refill: how long a rise may take to show
#define GTAVI_FOCUS_FULL_SLACK 0.005f  // this close to the full value seen is full
#define GTAVI_FOCUS_MAX_CHARGE 100.0f  // a larger, negative or NaN value is no reading
#define GTAVI_FOCUS_RISE 0.01f         // a rise this large shows a fill took
#define GTAVI_FOCUS_TOPUP_BELOW 0.9f   // Infinite Focus refills below this share of full
#define GTAVI_FOCUS_TOPUP_GAP 15u      // ...at most once every this many ticks
#define GTAVI_FOCUS_TOPUP_MISSES 2u    // after this many without a rise, the wait gets longer
#define GTAVI_FOCUS_RETRY_TICKS (4u * GTAVI_FOCUS_TOPUP_GAP)
#define GTAVI_FOCUS_RESUME_TICKS 15u
enum {
  GTAVI_FOCUS_R_NONE = 0,
  GTAVI_FOCUS_R_PENDING,       // the fill was sent; waiting for a reading
  GTAVI_FOCUS_R_DONE,          // a later reading rose
  GTAVI_FOCUS_R_ALREADY_FULL,  // unused
  GTAVI_FOCUS_R_UNCHANGED,     // no reading rose in GTAVI_FOCUS_VERIFY_TICKS
  GTAVI_FOCUS_R_MAYBE_FULL,    // no rise, but the reading held: it may have been full
  GTAVI_FOCUS_R_NO_READING,    // refused: no usable reading
  GTAVI_FOCUS_R_DEAD,          // refused: dead or dying
  GTAVI_FOCUS_R_MISSION,       // unused
  GTAVI_FOCUS_R_REPLACED,      // stopped: another character
  GTAVI_FOCUS_R_INTERRUPTED,   // stopped: retirement
  GTAVI_FOCUS_R_UNAVAILABLE,   // natives or player not bound
};
enum {
  GTAVI_FOCUS_INF_OFF = 0,
  GTAVI_FOCUS_INF_HOLDING,  // on; the last fill, if any, showed
  GTAVI_FOCUS_INF_PAUSED,   // on, paused: dead or no reading
  GTAVI_FOCUS_INF_FAILING,  // on; the last fill did not show
  GTAVI_FOCUS_INF_ODD,  // on, but stopped: after a fill of ours the charge read outside its range
};
#define GTAVI_SJ_BOOST_FRAMES 6u    // push frames per jump (about 0.2 s at 30 fps)
#define GTAVI_SJ_UP_MPS 16.0f       // upward speed of the push
#define GTAVI_SJ_HORIZ_SCALE 1.5f   // how much of the horizontal speed it keeps
#define GTAVI_SJ_ASSERT_PERIOD 30u  // frames between re-asserts of the fall layer
// How the menu sees a jump. A standing jump can escape either sign alone, so both are checked:
// IS_PED_JUMPING, and a rise from rest past GTAVI_SJ_VZ_JUMP within GTAVI_SJ_RAMP_FRAMES on foot.
// An explosion can trigger the second too. The ground animation may hide our push, so it counts
// only once the velocity reaches GTAVI_SJ_VZ_TAKE, waiting at most GTAVI_SJ_WAIT_FRAMES.
#define GTAVI_SJ_VZ_JUMP 2.5f
#define GTAVI_SJ_VZ_REST 1.0f
#define GTAVI_SJ_RAMP_FRAMES 6u
#define GTAVI_SJ_VZ_TAKE 8.0f
#define GTAVI_SJ_WAIT_FRAMES 20u
GTAVI_SHARED void gtavi_breath_readings(gtavi_worker_mem* m, const uint64_t h[2],
                                        gtavi_readings* r);
GTAVI_SHARED void gtavi_health_set(gtavi_worker_mem* m, int s, int32_t hp);  // s: gtavi_send
GTAVI_SHARED void gtavi_player_drop_focus(gtavi_worker_mem* m);
GTAVI_SHARED void gtavi_player_drop_self(gtavi_worker_mem* m);
GTAVI_SHARED void gtavi_worker_focus(gtavi_worker_mem* m);
GTAVI_SHARED void gtavi_worker_god_read(gtavi_worker_mem* m);
GTAVI_SHARED void gtavi_worker_heal_pending(gtavi_worker_mem* m);
GTAVI_SHARED void gtavi_worker_invisible(gtavi_worker_mem* m);
GTAVI_SHARED void gtavi_worker_self(gtavi_worker_mem* m);
GTAVI_SHARED void gtavi_worker_self_toggles(gtavi_worker_mem* m);
GTAVI_SHARED void gtavi_worker_super_jump(gtavi_worker_mem* m);

// --- Money ---

// A balance is the sum of the currency_cash rows under one root: the wallet, or an account's boxes.
#define GTAVI_MONEY_PAGE_ID 0x1100u  // the Money page: read while it is on top
#define GTAVI_MONEY_POCKET 0
#define GTAVI_MONEY_CHECKING 1
#define GTAVI_MONEY_SAVINGS 2
#define GTAVI_MONEY_FROZEN 3
#define GTAVI_MONEY_BOXES_MAX 16u         // boxes per account; more = unknown
#define GTAVI_MONEY_ROWS_MAX 4u           // rows per box; more = unknown
#define GTAVI_MONEY_QTY_MAX 0x7fffffffLL  // a row or a balance above this is unreadable
// A balance that is not OK is shown as a dash, never as a partial sum.
#define GTAVI_MONEY_S_NONE 0       // not read: the page is not on top
#define GTAVI_MONEY_S_OK 1         // read; capacity > 0, -1 unlimited, 0 unknown
#define GTAVI_MONEY_S_NO_PLAYER 2  // no player ped or handle
#define GTAVI_MONEY_S_UNBOUND 3    // a read native is not bound in this build
#define GTAVI_MONEY_S_NOT_OWN 4    // Pocket Cash: a mission inventory is in use
#define GTAVI_MONEY_S_NOT_FOUND 5  // there is no such account
#define GTAVI_MONEY_S_LAYOUT 6     // the inventory does not look as expected: not summed
#define GTAVI_MONEY_S_QTY 7        // a quantity or the sum is out of range
// Where it did not (gtavi_money_balance.why).
#define GTAVI_MONEY_W_ROOT_INFO 1  // the root
#define GTAVI_MONEY_W_BOXES 2      // the number of boxes
#define GTAVI_MONEY_W_BOX_READ 3   // a box
#define GTAVI_MONEY_W_SLOT 4       // the database has no slot for cash there
#define GTAVI_MONEY_W_ROWS 5       // the number of rows
#define GTAVI_MONEY_W_ROW_READ 6   // a row, or its key
#define GTAVI_MONEY_W_ROW_QTY 7    // a row's amount
#define GTAVI_MONEY_W_SUM 8        // the sum
#define GTAVI_MONEY_W_COUNT 9      // none: OK, Pocket Cash from the game's own count

// Add to Pocket Cash and Set Pocket Cash To: one add-item of currency_cash to the character's own
// inventory. Set To only raises: it adds the difference.
//
// All three balances are read first, and one that cannot be read refuses the change. After it they
// are read again each frame: DONE only when Pocket Cash rose by exactly the amount and both
// accounts are unchanged. Never sent twice. Nothing is held.
#define GTAVI_CASH_ADD 1  // request kinds
#define GTAVI_CASH_SET 2
#define GTAVI_CASH_IDLE 0
#define GTAVI_CASH_VERIFY 1            // sent; reading the balances back
#define GTAVI_CASH_VERIFY_FRAMES 120u  // how long it reads
#define GTAVI_CASH_POCKET_K 0          // index of gtavi_cash_before / _after: Pocket Cash
#define GTAVI_CASH_CHECKING_K 1        // BuckMe Checking
#define GTAVI_CASH_SAVINGS_K 2         // BuckMe Family Savings
#define GTAVI_CASH_R_NONE 0
#define GTAVI_CASH_R_DONE 1           // Pocket Cash rose by exactly the amount
#define GTAVI_CASH_R_DISABLED 2       // not in this build
#define GTAVI_CASH_R_BUSY 3           // another cash change is running
#define GTAVI_CASH_R_NOT_READY 4      // no player
#define GTAVI_CASH_R_CHANGED 5        // another character by the time it ran
#define GTAVI_CASH_R_STOPPED 6        // stopped before it started
#define GTAVI_CASH_R_UNKNOWN 7        // a balance could not be read (unknown is not 0)
#define GTAVI_CASH_R_AMOUNT 8         // the amount is <= 0
#define GTAVI_CASH_R_CAP 9            // pocket + credit would exceed the reported capacity
#define GTAVI_CASH_R_LOWER 10         // Set To at or below the current Pocket Cash
#define GTAVI_CASH_R_MISSION 11       // a mission inventory is in use
#define GTAVI_CASH_R_CHARACTER 12     // not a character's own inventory
#define GTAVI_CASH_R_NO_PATHSET 13    // the database has no place for cash
#define GTAVI_CASH_R_REFUSED 14       // the game refused it
#define GTAVI_CASH_R_NOT_APPLIED 15   // nothing changed in time
#define GTAVI_CASH_R_OTHER_AMOUNT 16  // Pocket Cash changed by another amount
#define GTAVI_CASH_R_ACCOUNT 17       // an account changed too
#define GTAVI_CASH_R_UNRESOLVED 18    // stopped while reading back: outcome not known
#define GTAVI_CASH_R_NO_EVIDENCE 19   // sent, but nothing could be read in time
#define GTAVI_CASH_R_SWITCHED 20      // another character after it was sent
#define GTAVI_CASH_R_UNCONFIRMED 21   // the exact change was seen, but not for long enough
#define GTAVI_CASH_R_UNCLEAR 22      // the character it was asked for could not be read
#define GTAVI_CASH_R_LAST GTAVI_CASH_R_UNCLEAR
// How long the new amount must hold before DONE: money that leaves an account a tick later was
// moved, not added.
#define GTAVI_CASH_SETTLE_FRAMES 30u
// Add `value`, or raise to it (GTAVI_CASH_SET), for the character the question was asked for. 1
// when accepted: one request at a time.
int gtavi_cash_request(gtavi_worker_mem* m, int32_t kind, int32_t value);
// PARTIAL: the amount that changed, or a warning that the outcome could not be verified.
void gtavi_cash_op(const gtavi_worker_mem* m, int32_t kind, gtavi_op_state* out);
// A balance (GTAVI_MONEY_*) as last read; of the last request a balance (GTAVI_CASH_*_K) before and
// after, the Pocket Cash it verified (-1 = none) and the amount it sent.
GTAVI_SHARED const gtavi_money_balance* gtavi_money_of(const void* user, int k);
GTAVI_SHARED int64_t gtavi_cash_before(const void* user, int k);
GTAVI_SHARED int64_t gtavi_cash_after(const void* user, int k);
GTAVI_SHARED int64_t gtavi_cash_verified(const void* user);
GTAVI_SHARED int64_t gtavi_cash_amount(const void* user);
// Why the row cannot be pressed now, or NULL.
const char* gtavi_cash_unavailable(const gtavi_worker_mem* m, int32_t kind);

// Stats: the lasting levels of the current character's maximum Health, Stamina and Focus
// (attributes 30, 31 and 33), read with the character's own key, which must agree with their model.
//
// Raise adds one level, as the game does: it writes C + 1, and only when that reads back also the
// paired value V, keeping their difference. A 0 in either may mean there is no record, so it
// refuses. The character is read once more right before the first write. Never sent twice; there is
// no undo.
#define GTAVI_STATS_PAGE_ID 0x1110u  // the Stats page: read while it is on top
#define GTAVI_STATS_HEALTH 0         // index of the three levels
#define GTAVI_STATS_STAMINA 1
#define GTAVI_STATS_FOCUS 2
#define GTAVI_STATS_COUNT 3
#define GTAVI_STATS_RAISE_HEALTH 1  // requests: index + 1
#define GTAVI_STATS_RAISE_STAMINA 2
#define GTAVI_STATS_RAISE_FOCUS 3
// The game's own maximum: its experience ranks go from 0 to 100, and a higher stored level has no
// effect.
#define GTAVI_STATS_LEVEL_CAP 100
#define GTAVI_STATS_S_NONE 0       // not read: the page is not on top
#define GTAVI_STATS_S_OK 1         // the three levels were read
#define GTAVI_STATS_S_UNBOUND 2    // a native is unbound
#define GTAVI_STATS_S_NO_PLAYER 3  // no player ped or handle
#define GTAVI_STATS_S_CHARACTER 4  // not Lucia or Jason, or the key is not theirs
#define GTAVI_STATS_IDLE 0
#define GTAVI_STATS_VERIFY 1           // written, being read
#define GTAVI_STATS_VERIFY_FRAMES 30u  // readback window after the paired update
#define GTAVI_STATS_R_NONE 0
#define GTAVI_STATS_R_DONE 1        // both read as asked
#define GTAVI_STATS_R_DISABLED 2    // not in this build
#define GTAVI_STATS_R_BUSY 3        // another stats change is running
#define GTAVI_STATS_R_NOT_READY 4   // no player
#define GTAVI_STATS_R_CHANGED 5     // another character before the write
#define GTAVI_STATS_R_STOPPED 6     // stopped before it started
#define GTAVI_STATS_R_CHARACTER 7   // not Lucia or Jason, or the key is not theirs
#define GTAVI_STATS_R_CAP 8         // the level is at its maximum
#define GTAVI_STATS_R_RANGE 9       // a value is outside its range
#define GTAVI_STATS_R_OTHER 10      // the level does not read C + 1 at the end
#define GTAVI_STATS_R_AWAY 11       // the player is dead or dying, or the game is not running
#define GTAVI_STATS_R_PAIR 12       // the level reads right, the paired value does not
#define GTAVI_STATS_R_UNRESOLVED 13   // stopped while reading back: outcome not known
#define GTAVI_STATS_R_NO_EVIDENCE 14  // nothing could be read at the end
#define GTAVI_STATS_R_UNREAD 15       // a value reads 0: level 0 or no record
#define GTAVI_STATS_R_SWITCHED 16     // another character after the write
#define GTAVI_STATS_R_UNCLEAR 17      // the character it was asked for could not be read
#define GTAVI_STATS_R_LAST GTAVI_STATS_R_UNCLEAR
// Raise one level (GTAVI_STATS_RAISE_*) for the character the question was asked for. 1 when
// accepted: one request at a time.
int gtavi_stats_request(gtavi_worker_mem* m, int32_t kind);
// The row of `kind`. For DONE and OTHER the menu writes the text from the readers below.
void gtavi_stats_op(const gtavi_worker_mem* m, int32_t kind, gtavi_op_state* out);
// The last reading's GTAVI_STATS_S_* and a level; a Raise's level before, after and the one it aims
// for.
GTAVI_SHARED int32_t gtavi_stats_status(const void* user);
GTAVI_SHARED int32_t gtavi_stats_level(const void* user, int k);
GTAVI_SHARED int32_t gtavi_stats_cap_before(const void* user);
GTAVI_SHARED int32_t gtavi_stats_cap_after(const void* user);
GTAVI_SHARED int32_t gtavi_stats_cap_target(const void* user);
// Why the row cannot be pressed now, or NULL.
const char* gtavi_stats_unavailable(const gtavi_worker_mem* m, int32_t kind);
// Why there is no reading, or NULL.
const char* gtavi_stats_reading_unavailable(const gtavi_worker_mem* m);
GTAVI_SHARED void gtavi_player_money_drop(gtavi_worker_mem* m);
GTAVI_SHARED void gtavi_worker_money(gtavi_worker_mem* m);  // every tick
GTAVI_SHARED void gtavi_worker_cash(gtavi_worker_mem* m);   // Add and Set Pocket Cash
GTAVI_SHARED void gtavi_worker_stats(gtavi_worker_mem* m);  // the Stats reading and Raise
// End the running change with result r, with a notification when `toast`.
GTAVI_SHARED void gtavi_cash_finish(gtavi_worker_mem* m, int32_t r, int toast);
GTAVI_SHARED void gtavi_stats_finish(gtavi_worker_mem* m, int32_t r, int toast);
// Why a question about this character's cash or level, or about where they stand, is over; NULL =
// it stands. While the character cannot be read (`clear` 0) only a load ends it.
GTAVI_SHARED const char* gtavi_asked_over(gtavi_worker_mem* m, const gtavi_asked* a, int clear);
// Whether the character asked about is still played, alive and in a running game; with `place` also
// still where it was asked. NOWHERE: a place could not be read.
enum {
  GTAVI_STILL_THEM,
  GTAVI_STILL_OTHER,
  GTAVI_STILL_UNCLEAR,
  GTAVI_STILL_AWAY,
  GTAVI_STILL_MOVED,
  GTAVI_STILL_NOWHERE
};
GTAVI_SHARED int gtavi_still_them(gtavi_worker_mem* m, const gtavi_asked* a, int place);
GTAVI_SHARED const char* gtavi_still_why(int still);  // NULL for THEM and NOWHERE

// --- Telekinesis (gtavi_tk_ctl) ---
#define GTAVI_TK_DISTS 4             // hold distances from the camera (L3 steps them)
#define GTAVI_TK_STRENGTHS 3         // Light, Strong, Mighty
#define GTAVI_TK_STRENGTH_DEFAULT 1  // Strong
#define GTAVI_TK_GAIN 6.0f           // speed toward the hold point, per metre away from it
#define GTAVI_TK_MAX_MPS 30.0f       // the hold's speed limit
#define GTAVI_TK_VEH_CLEAR_M 5.0f    // a held vehicle stays this far from you
#define GTAVI_TK_OBJ_CLEAR_M 2.0f    // and an object
#define GTAVI_TK_MOVE_M 0.5f         // moved this far: it follows, so the grab worked
#define GTAVI_TK_SLACK_M 1.0f        // only a frame this far off counts as asked to move
#define GTAVI_TK_MOVE_TICKS 30u      // frames asked to move without moving: "It will not move"
#define GTAVI_TK_THROW_TICKS 6       // frames a throw has to show its speed
#define GTAVI_TK_THROW_SHARE 0.5f    // and the share of it that counts
#define GTAVI_TK_FRESH_TICKS 20u     // a grab uses a Looked At reading no older than this
#define GTAVI_TK_S_OFF 0
#define GTAVI_TK_S_READY 1        // on foot, menu closed: aim and hold L2
#define GTAVI_TK_S_HOLDING 2      // holding something
#define GTAVI_TK_S_IN_VEHICLE 3   // on, but you are in a vehicle
#define GTAVI_TK_S_NOCLIP 4       // on, but No-Clip uses the same buttons
#define GTAVI_TK_S_WAITING 5      // on, no living character to read
#define GTAVI_TK_S_UNAVAILABLE 6  // not in this build
#define GTAVI_TK_R_NONE 0
#define GTAVI_TK_R_GRABBING 1    // waiting for it to move
#define GTAVI_TK_R_HOLDING 2     // it moved
#define GTAVI_TK_R_THROWING 3    // reading the throw's speed
#define GTAVI_TK_R_THROWN 4      // it read
#define GTAVI_TK_R_LET_GO 5      // L2 released, the menu opened, or turned off
#define GTAVI_TK_R_NOTHING 6     // no vehicle or object is looked at
#define GTAVI_TK_R_PERSON 7      // a person: not supported
#define GTAVI_TK_R_STORY 8       // a mission's
#define GTAVI_TK_R_FROZEN 9      // fixed in place
#define GTAVI_TK_R_NOT_MOVED 10  // it did not move
#define GTAVI_TK_R_LOST 11       // gone, or no longer the same thing
#define GTAVI_TK_R_WEAK 12       // the throw's speed did not show
#define GTAVI_TK_R_YOURS 13      // the vehicle you are in or getting into
#define GTAVI_TK_R_CHANGED 14    // another character: let go and turned off
void gtavi_feature_tk_strength(int row, int32_t value, void* user);
const char* gtavi_tk_text(const void* user);
const char* gtavi_tk_unavailable(void* user);
void gtavi_tk_op(const gtavi_menu_item* it, gtavi_op_state* out, void* user);

extern int32_t gtavi_menu_telekinesis;                   // the row's value
GTAVI_SHARED void gtavi_worker_tk(gtavi_worker_mem* m);  // every tick
GTAVI_SHARED int gtavi_tk_capturing(
    const gtavi_worker_mem* m);  // it takes the controller's buttons now

// --- Wanted level ---

#define GTAVI_SELF_REQ_CLEAR_WANTED 16u
void gtavi_feature_clear_wanted(int row, int32_t value, void* user);
#define GTAVI_FC_READBACK_FRAMES 5u
void gtavi_clear_wanted_op(const gtavi_menu_item* it, gtavi_op_state* out, void* user);
#define GTAVI_FC_R_NONE 0
#define GTAVI_FC_R_CLEAN 1  // no stars, no incident, not known to police
#define GTAVI_FC_R_RECOGNIZED \
  2  // no stars, but an incident or police knowledge remains, or did not read
#define GTAVI_FC_R_STILL 3      // still wanted
#define GTAVI_FC_R_LOCKED 4     // refused: Lock Wanted Level holds stars
#define GTAVI_FC_R_CHANGED 5    // another character meanwhile
#define GTAVI_FC_R_UNREAD 6     // no character could be read in time
#define GTAVI_FC_R_RELOCK 7     // cleared, but Lock Wanted Level will raise it again
#define GTAVI_FC_R_NOT_READY 8  // no character
// How long the check waits for a character to read (a load).
#define GTAVI_FC_ABSENT_FRAMES 150u
// Wanted State (gtavi_readings.wanted_state): one of these, plus GTAVI_WS_HEAT.
#define GTAVI_WS_UNKNOWN 0     // the natives are not bound
#define GTAVI_WS_CLEAR 1       // no stars, no active incident, not known
#define GTAVI_WS_RESPONDING 2  // police respond to an incident, no stars yet
#define GTAVI_WS_PURSUIT 3     // stars
#define GTAVI_WS_HEAT 0x100    // known to police (law knowledge kind 0 or 4)
int32_t gtavi_wanted_state(int32_t level, int32_t incident, uint32_t heat);
int gtavi_wanted_state_text(int32_t state, char* buf, int cap);
#define GTAVI_WANTED_R_NONE 0
#define GTAVI_WANTED_R_DONE 1
#define GTAVI_WANTED_R_FAILED 2     // the level never read as asked
#define GTAVI_WANTED_R_CAPPED 3     // above the game's own maximum: not sent
#define GTAVI_WANTED_R_BUSY 4       // Never Wanted is on
#define GTAVI_WANTED_R_NOT_READY 5  // no player
#define GTAVI_WANTED_R_LOCKED 6     // Lock Wanted Level is on
#define GTAVI_WANTED_R_CHANGED 7    // another character meanwhile
#define GTAVI_WANTED_R_UNREAD 8     // no character could be read in time
#define GTAVI_WANTED_VERIFY_FRAMES 30u
#define GTAVI_WLOCK_PERIOD 15u
void gtavi_feature_set_wanted(int row, int32_t value, void* user);  // value 0-6 (stars)
void gtavi_wanted_lock_op(const gtavi_menu_item* it, gtavi_op_state* out, void* user);
void gtavi_set_wanted_op(const gtavi_menu_item* it, gtavi_op_state* out, void* user);
int gtavi_status_set_wanted(void* user);
const char* gtavi_need_wanted_free(void* user);      // Set: Never Wanted and Lock are off
const char* gtavi_need_no_lock(void* user);          // Never Wanted: Lock is off
const char* gtavi_need_no_lock_stars(void* user);    // Clear: Lock holds no stars
const char* gtavi_need_no_never_wanted(void* user);  // Lock: Never Wanted is off
GTAVI_SHARED void gtavi_full_clear_wanted(gtavi_worker_mem* m, const uint64_t h[2]);
GTAVI_SHARED void gtavi_wanted_drop(gtavi_worker_mem* m);
GTAVI_SHARED int32_t gtavi_wanted_sample(gtavi_worker_mem* m, const uint64_t h[2], int32_t level);
GTAVI_SHARED void gtavi_worker_full_clear_readback(gtavi_worker_mem* m);
GTAVI_SHARED void gtavi_worker_never_wanted(gtavi_worker_mem* m);
GTAVI_SHARED void gtavi_worker_wanted(gtavi_worker_mem* m);

// --- No-Clip ---

const char* gtavi_need_noclip(void* user);  // "In a vehicle" while off and in one
#define GTAVI_NC_PERIOD 30u                 // how often frozen and no collision are set again
// The left stick flies where the camera looks and sideways, R2 and L2 rise and sink, L3 is faster,
// also with the menu open. With it closed, Circle turns No-Clip off and Up and Down fly too. The
// pad hook hides those buttons from the game meanwhile.
#define GTAVI_NC_SPEEDS 3            // 0 Slow, 1 Normal, 2 Fast
#define GTAVI_NC_SPEED_NORMAL 0.75f  // metres a frame at full stick
#define GTAVI_NC_SPEED_FAST 2.0f
#define GTAVI_NC_SPEED_SLOW 0.25f
#define GTAVI_NC_RAMP0 0.34f       // a move starts at this share of the speed, so a tap nudges
#define GTAVI_NC_RAMP_STEP 0.066f  // added each frame, up to 1
#define GTAVI_NC_DEADZONE 24       // this close to the centre (0x80) the stick is at rest
// Setting a position puts the character at an offset from it, which is measured first. An offset
// outside this range is not believed.
#define GTAVI_NC_BIAS_MIN -0.25f
#define GTAVI_NC_BIAS_MAX 2.5f
#define GTAVI_NC_SAME 0.01f       // metres: a reading shows this very write
#define GTAVI_NC_NEAR 0.25f       // metres: a reading belongs to one of our writes
#define GTAVI_NC_NUDGE 0.05f      // metres sideways that mark the measuring write
#define GTAVI_NC_SETTLE 3         // updates after which every read shows a write
#define GTAVI_NC_TRIES 5          // how often a write the game refused is repeated at rest
#define GTAVI_NC_WORLD 100000.0f  // metres: no position in the world is further out
enum { GTAVI_NC_P_START, GTAVI_NC_P_MEASURE, GTAVI_NC_P_READY };
GTAVI_SHARED void gtavi_nc_teleported(gtavi_worker_mem* m);
// The two rows' values; the worker clears the first when Circle ends it.
extern int32_t gtavi_menu_noclip;
extern int32_t gtavi_menu_noclip_speed;  // 0 Slow, 1 Normal, 2 Fast
#define GTAVI_NC_TURBO 2.5f              // the speed with L3
void gtavi_feature_noclip_speed(int row, int32_t value, void* user);
extern const gtavi_setting_desc gtavi_noclip_settings[];  // menu_setting.h
#define GTAVI_NC_R_NONE 0
#define GTAVI_NC_R_ON 1
#define GTAVI_NC_R_IN_VEHICLE 2  // refused: not on foot
#define GTAVI_NC_R_RELEASED 3
#define GTAVI_NC_R_UNRESOLVED \
  4  // the release is owed: the recorded handle no longer names the character
static inline int gtavi_nc_bound(const gtavi_worker_mem* m) {
  return GTAVI_NAT(m, FREEZE_ENTITY_POSITION) && GTAVI_NAT(m, IS_ENTITY_FROZEN) &&
         GTAVI_NAT(m, SET_ENTITY_COLLISION) && GTAVI_NAT(m, GET_ENTITY_COLLISION_DISABLED) &&
         GTAVI_NAT(m, IS_PED_ON_FOOT);
}
GTAVI_SHARED void gtavi_worker_noclip(gtavi_worker_mem* m);

#ifdef __cplusplus
}
#endif
