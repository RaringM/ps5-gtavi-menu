// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) RaringM
// What the worker's core files (core/worker_*.c) share with each other and with the family units.
// What a family unit shares is declared in its family's header (features/<family>/<family>.h),
// what the game interface offers in game/game.h, which this header includes.
// Not a menu API: menu, catalog and HUD code never include this header, and nothing here is part
// of gtavi_worker_mem's contract with the loader or the live tools. A helper belongs here only
// when a second file calls it; blob_linkage.h says how such a helper is linked (GTAVI_SHARED,
// GTAVI_SHARED_DECL).
#ifndef GTAVI_WORKER_INTERNAL_H
#define GTAVI_WORKER_INTERNAL_H

#include "blob_linkage.h"
#include "target/target.h"
#include "worker_core.h"

// The animation registry's snapshot tables are full size only in the animation diagnostic's blob
// and host tests. Elsewhere they hold one entry and ar_snapshot_on is 0.
#ifndef GTAVI_WITH_ANIM_REG
#define GTAVI_WITH_ANIM_REG 1
#endif
// Wardrobe Witness tables are full size only in the studio diagnostic's blob and host tests.
// Elsewhere csw_on is 0 and gtavi_csw_bound folds to 0 so the tables and code are not linked.
#ifndef GTAVI_WITH_DIAG_WITNESS
#define GTAVI_WITH_DIAG_WITNESS 1
#endif

// The game interface (game/): native calls, the player, entities and pools, the inventory's reads,
// the script's roots and threads, guarded raw reads, game text, model streaming.
#include "menu/game/game.h"

// --- worker_math.c: arithmetic and packing without libm. ---
// A float's bit pattern as a native cell, and back.
GTAVI_SHARED uint32_t f32_bits(float f);
GTAVI_SHARED float bits_f32(uint32_t u);
GTAVI_SHARED uint64_t vec_xy(float x, float y);
GTAVI_SHARED uint64_t gtavi_ptr_cell(const void* p);
GTAVI_SHARED void gtavi_zero_u32(volatile uint32_t* p, unsigned n);
GTAVI_SHARED void gtavi_put_u32(uint8_t* b, uint32_t off, uint32_t v);
GTAVI_SHARED void gtavi_put_f32(uint8_t* b, uint32_t off, float v);
GTAVI_SHARED uint32_t gtavi_bits(uint32_t x);
GTAVI_SHARED float gtavi_absf(float v);
GTAVI_SHARED int32_t gtavi_fraction_pct(float f);
GTAVI_SHARED float gtavi_icon_sqrt(float v);
GTAVI_SHARED float gtavi_dist3(const float a[3], const float b[3]);
GTAVI_SHARED float gtavi_dist3_sq(const float a[3], const float b[3]);
GTAVI_SHARED float gtavi_mv_sin(float x);
GTAVI_SHARED void gtavi_psp_sincos(float rad, float* sin_out, float* cos_out);

// --- worker_notify.c: the load tip, result toasts and a row's outcome. ---
// A result toast (menu_toast.h kinds): SUCCESS only on a real result, ERROR on a refusal or
// timeout, WARN when nothing could be done.
GTAVI_SHARED void gtavi_worker_toast(gtavi_worker_mem* m, int kind, const char* text);
GTAVI_SHARED void gtavi_worker_toast_formatted(gtavi_worker_mem* m, int kind, const char* text);
GTAVI_SHARED void gtavi_worker_toast_formatted_flags(gtavi_worker_mem* m, int kind,
                                                     const char* text, uint8_t flags);
GTAVI_SHARED void gtavi_op_set(gtavi_op_state* out, int32_t status, const char* text);
GTAVI_SHARED void gtavi_op_clear(gtavi_op_state* out);
GTAVI_SHARED uint32_t gtavi_tip_delay(const gtavi_worker_mem* m);
GTAVI_SHARED void gtavi_worker_tip(gtavi_worker_mem* m);

// --- worker_settings.c: the preferences block, favorites, recent entries, Keep Features On. ---
// The prefs block's write bracket: the worker changes the block only between these two.
GTAVI_SHARED void gtavi_prefs_open(gtavi_worker_mem* m);
GTAVI_SHARED void gtavi_prefs_commit(gtavi_worker_mem* m);
GTAVI_SHARED uint32_t gtavi_prefs_held_changed(gtavi_worker_mem* m);
// 1 when `file` (GTAVI_PREFS_FILE_*) is held, so that a change made this tick lasts this session
// only. The end of the tick tells the player (gtavi_prefs_feedback), so the caller shows no success
// toast.
GTAVI_SHARED int gtavi_prefs_session_change(const gtavi_worker_mem* m, int file);
GTAVI_SHARED const char* gtavi_prefs_failure(uint32_t state);
GTAVI_SHARED void gtavi_prefs_feedback(gtavi_worker_mem* m);
GTAVI_SHARED void gtavi_worker_settings(gtavi_worker_mem* m);
GTAVI_SHARED void gtavi_worker_settings_restore(gtavi_worker_mem* m);
// Write table `t`, one the worker holds, into its range of prefs.settings. 0 when the block had no
// room for it.
GTAVI_SHARED int gtavi_settings_store(gtavi_worker_mem* m, const gtavi_setting_desc* t);
GTAVI_SHARED void gtavi_worker_favorites(gtavi_worker_mem* m);
GTAVI_SHARED void gtavi_worker_recent(gtavi_worker_mem* m);
GTAVI_SHARED int gtavi_keep_ready(gtavi_worker_mem* m);
GTAVI_SHARED int gtavi_player_alive(gtavi_worker_mem* m);

// --- worker_character_hold.c: the per-character hold. ---
// A held row that writes the played character declares what happens when another character is
// played, and while the player is in a mission inventory.
enum {
  GTAVI_HOLD_FOLLOW,  // released on the character left behind, then applied to the played one
  GTAVI_HOLD_STAY,    // stays where it was applied: a change of character sends nothing
  GTAVI_HOLD_DROP,    // released on the character left behind, and the row turns off
};
enum {
  GTAVI_HOLD_MISSION_LIFT,    // applied in a mission inventory as anywhere
  GTAVI_HOLD_MISSION_KEEP,    // not applied or refreshed in a mission inventory; still released
  GTAVI_HOLD_MISSION_NARROW,  // the row checks the entity it writes; the step adds nothing
};
typedef struct {
  uint32_t row;  // the feature id, recorded when a release has to be skipped
  uint8_t on_switch;
  uint8_t in_mission;
  uint8_t holds;  // same held slot as the row that owns this policy
} gtavi_hold_policy;
// What the row does this tick. The row sends the call and keeps its own applied flag: it clears
// the flag on either LEFT answer, so asking again in the same tick answers for the played
// character.
enum {
  GTAVI_HOLD_WAIT,
  GTAVI_HOLD_APPLY,         // not on the played character yet: set it and note the record
  GTAVI_HOLD_REFRESH,       // on the played character and the row's own cadence is due
  GTAVI_HOLD_RELEASE,       // the request is off: release the played character
  GTAVI_HOLD_RELEASE_LEFT,  // another character or a loaded one is played: release the record
  GTAVI_HOLD_FORGET_LEFT,   // another character is played and the one left is gone: send nothing
};

static inline int gtavi_hold_left_character(int step) {
  return step == GTAVI_HOLD_RELEASE_LEFT || step == GTAVI_HOLD_FORGET_LEFT;
}
// The six character holds use held-word slots within the first 64 bits.
static inline uint64_t gtavi_hold_row_mask(uint8_t holds) {
  const unsigned bit = (unsigned)holds - GTAVI_HOLDS_BIT0;
  return bit < 64 ? UINT64_C(1) << bit : 0;
}

GTAVI_SHARED void gtavi_worker_played_identity_sample(gtavi_worker_mem* m);
// Studio's owed look keeps both the retirement observation and the held bit live.
GTAVI_SHARED int gtavi_cs_look_held(const gtavi_worker_mem* m);
GTAVI_SHARED void gtavi_worker_hold_sample(gtavi_worker_mem* m);
// The whole decision. due = the row's cadence wants the setter sent again this tick.
GTAVI_SHARED int gtavi_hold_step(gtavi_worker_mem* m, const gtavi_hold_policy* p,
                                 gtavi_applied_ped* k, int applied, int requested, int due);
GTAVI_SHARED void gtavi_applied_note(gtavi_applied_ped* k, uint64_t ped, const uint64_t h[2]);
GTAVI_SHARED void gtavi_worker_confirm_asked(gtavi_worker_mem* m, uint32_t row);
GTAVI_SHARED int gtavi_follow_loaded(const gtavi_worker_mem* m, uint64_t ped, uint64_t h[2]);

// --- worker_context.c: the info readout, the speedometer and the context sample. ---
// Caller has checked GET_ENTITY_SPEED. Unrounded for the chosen units, NaN if unreadable.
GTAVI_SHARED float gtavi_read_speed_kmh(gtavi_worker_mem* m, const uint64_t entity[2]);
GTAVI_SHARED void gtavi_worker_info(gtavi_worker_mem* m);
GTAVI_SHARED void gtavi_worker_speedo(gtavi_worker_mem* m);
GTAVI_SHARED void gtavi_worker_context(gtavi_worker_mem* m);
GTAVI_SHARED uint32_t gtavi_wheel_flags(const gtavi_menu_state* state);
// Refresh waypoint_active (0 unless the HUD's waypoint state is safe to ask).
GTAVI_SHARED void gtavi_waypoint_sample(gtavi_worker_mem* m);

// --- worker_tick.c: the tick and the release walk. ---
typedef gtavi_release_outcome (*gtavi_release_check)(const gtavi_worker_mem*, int);
typedef struct {
  const char* name;
  gtavi_release_check check;
  uint32_t kind;
  uint32_t held_word;
  uint64_t held_bit;
} gtavi_release_entry;

GTAVI_SHARED_DECL const gtavi_release_entry gtavi_release_entries[GTAVI_RELEASE_COUNT];
GTAVI_SHARED void gtavi_worker_release_snapshot(gtavi_worker_mem* m, uint32_t classes);
GTAVI_SHARED gtavi_release_outcome gtavi_worker_release_check(const gtavi_worker_mem* m,
                                                            unsigned i, int capture);

// 1 in the one tick a release of `classes` (GTAVI_RELEASE_STOP, _REVERT or both) starts: the first
// tick of unloading, or the tick after the Settings page selected one of them. The page records
// what is held before the tick increments, unloading does it inside the tick.
static inline int gtavi_release_starting(const gtavi_worker_mem* m, uint32_t classes) {
  return m->release_all
             ? m->tick_count == m->release_start_tick
             : gtavi_all_off_selects(m, classes) && m->tick_count - m->release_start_tick == 1u;
}

static inline int gtavi_stop_starting(const gtavi_worker_mem* m) {
  return gtavi_release_starting(m, GTAVI_RELEASE_STOP);
}

static inline gtavi_release_outcome gtavi_release_state(int outstanding, int capture) {
  return outstanding ? GTAVI_RELEASE_WAITING
         : capture   ? GTAVI_RELEASE_NOTHING
                     : GTAVI_RELEASE_VERIFIED;
}

GTAVI_SHARED void gtavi_release_unlisted(gtavi_worker_mem* m, uint32_t classes);
GTAVI_SHARED void gtavi_release_capture_retirement(gtavi_worker_mem* m);
GTAVI_SHARED void gtavi_release_claim_departs(gtavi_worker_mem* m, int begin);
GTAVI_SHARED void gtavi_release_keep_depart(gtavi_worker_mem* m, unsigned i);
GTAVI_SHARED void gtavi_release_finish(gtavi_worker_mem* m);
GTAVI_SHARED void gtavi_release_update(gtavi_worker_mem* m);
GTAVI_SHARED void gtavi_release_play_as(gtavi_worker_mem* m, int owed, int held, int sent);
GTAVI_SHARED void gtavi_release_play_as_copy(gtavi_worker_mem* m, int taken);
GTAVI_SHARED void gtavi_worker_held_words(gtavi_worker_mem* m, int sf_held);
#define GTAVI_RELEASE_PENDING(unit, id, kind, label, check) \
  enum { GTAVI_RELEASE_KIND_##id = GTAVI_RELEASE_##kind };
#include "units.def"
GTAVI_SHARED int gtavi_vp_defer(gtavi_worker_mem* m);  // 1 = the native mutex is held: wait

// --- worker_pictures.c: vehicle pictures. ---
GTAVI_SHARED void gtavi_worker_preview(gtavi_worker_mem* m);
GTAVI_SHARED void gtavi_worker_tex_probe(gtavi_worker_mem* m);
GTAVI_SHARED void gtavi_worker_tex_request(gtavi_worker_mem* m);

// --- worker_diag.c: diagnostics, read only. ---
// The player actor into *actor_out and its ped effect component (gameplay-params.h); NULL when the
// actor, its row or the component is missing. The caller checks ped_effect_row_fn is bound.
GTAVI_SHARED const uint8_t* gtavi_sfx_component(const gtavi_worker_mem* m, uint64_t* actor_out);
GTAVI_SHARED void gtavi_worker_aim_diag(gtavi_worker_mem* m);
GTAVI_SHARED void gtavi_worker_pool_check(gtavi_worker_mem* m);
GTAVI_SHARED void gtavi_worker_search_probe(gtavi_worker_mem* m);
GTAVI_SHARED void gtavi_worker_sfx_sample(gtavi_worker_mem* m);

#endif
