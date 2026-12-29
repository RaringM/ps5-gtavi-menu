// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) RaringM
#pragma once

// World page: time, weather, Time-Lapse, traffic, atmosphere, fires, Clear Area. This header holds
// what the menu rows and the worker share: requests, result codes and limits.

#include "menu/core/worker_core.h"

#include "menu/core/blob_linkage.h"

#ifdef __cplusplus
extern "C" {
#endif

// ==== world ====

// world_pages.c supplies these weakly referenced values. The clock sliders follow game time.
// Weather and Atmosphere reflect the menu's overrides. A custom weather type also reads as 0.
extern int32_t gtavi_menu_hour;
extern int32_t gtavi_menu_minute;
extern int32_t gtavi_menu_weather;
extern int32_t gtavi_menu_atmo[GTAVI_ATMO_COUNT];

// Weather stepper: option i's WEATHER.XML type hash (0 at index 0 = Natural: release ours).
#define GTAVI_WEATHER_OPTION_COUNT 8
extern const uint32_t gtavi_weather_hashes[GTAVI_WEATHER_OPTION_COUNT];

// A catalog-only type uses the neutral stepper position and displays as Custom.
static inline int32_t gtavi_weather_option(uint32_t hash, const uint32_t* options) {
  for (int32_t i = 1; hash && i < GTAVI_WEATHER_OPTION_COUNT; ++i) {
    if (options[i] == hash) {
      return i;
    }
  }
  return 0;
}

// World > Extinguish Nearby Fires. The worker counts the fires within GTAVI_FIRE_RADIUS_M of the
// player (the radius the game's own scripts use), stops them with one call, and counts again each
// frame for GTAVI_FIRE_VERIFY_FRAMES. The count is horizontal but the stop is a sphere, so a fire
// on another floor may survive. A fire put out stays out: nothing is held or restored.
#define GTAVI_FIRE_RADIUS_M 30.0f
#define GTAVI_FIRE_VERIFY_FRAMES 30u
enum {
  GTAVI_FIRE_R_NONE = 0,
  GTAVI_FIRE_R_PENDING,
  GTAVI_FIRE_R_OUT,        // DONE: none left in range
  GTAVI_FIRE_R_FEWER,      // PARTIAL: some left (fire_left)
  GTAVI_FIRE_R_UNCHANGED,  // FAILED: as many as before
  GTAVI_FIRE_R_NONE_NEAR,  // nothing to do: no fire counted in range
  GTAVI_FIRE_R_NO_READING,
};
void gtavi_extinguish_request(void* user);
const char* gtavi_extinguish_unavailable(void* user);
void gtavi_extinguish_op(const gtavi_menu_item* it, gtavi_op_state* out,
                         void* user);  // count = put out, total = before
void gtavi_weather_natural_op(const gtavi_menu_item* it, gtavi_op_state* out,
                              void* user);                     // LOADING while it returns
void gtavi_dry_lightning_op(void* user, gtavi_op_state* out);  // which seasonal recipe
#define GTAVI_TIMESCALE_COUNT 4                                // Off, 1/2, 1/4, 1/10
#define GTAVI_TIMESCALE_PERIOD 30u  // frames between re-asserts (a cutscene may reset it)
void gtavi_feature_traffic_density(int row, int32_t value, void* user);  // value: 0-100 %
void gtavi_feature_ped_density(int row, int32_t value, void* user);      // value: 0-100 %
// Crowd Panic: every frame while on, the game's own flee flag is set on the player (Bystanders =
// its neutral variant, Everyone = all random peds). The flag lasts one frame, so stopping is the
// release.
enum { GTAVI_PANIC_OFF = 0, GTAVI_PANIC_BYSTANDERS = 1, GTAVI_PANIC_EVERYONE = 2 };
void gtavi_feature_crowd_panic(int row, int32_t value, void* user);  // value: GTAVI_PANIC_*

// Time of Day slider / Weather stepper callbacks: record the request (user = gtavi_worker_mem*).
void gtavi_feature_time(int row, int32_t value, void* user);
void gtavi_feature_weather(int row, int32_t value, void* user);
void gtavi_feature_time_preset(int row, int32_t value, void* user);  // value = preset index
// Clock minutes: the Minute row (value = minute) and the +1 Hour / -1 Hour actions.
void gtavi_feature_time_minute(int row, int32_t value, void* user);
void gtavi_feature_time_hour_up(int row, int32_t value, void* user);
void gtavi_feature_time_hour_down(int row, int32_t value, void* user);
#define GTAVI_CLOCK_REQ_HOUR 0    // clock_hour, keeping the game's minute (the Time of Day slider)
#define GTAVI_CLOCK_REQ_MINUTE 1  // clock_minute, keeping the game's hour
#define GTAVI_CLOCK_REQ_STEP 2  // the game's hour + clock_step (wraps within the day), same minute
#define GTAVI_CLOCK_REQ_PRESET 3  // clock_hour at minute 0
// Time-Lapse rates: game minutes per real second, by stepper index (0 = off).
#define GTAVI_TL_RATES 4
#define GTAVI_TL_DRIFT_MIN 2  // a read this many minutes from our count is the game's change
void gtavi_feature_timelapse(int row, int32_t value, void* user);
// World > Natural Weather: clear any persisted weather, ours or not (value ignored).
void gtavi_feature_weather_natural(int row, int32_t value, void* user);
// World > Weather Types: apply the type `hash` (a catalog entry id) through the stepper's path; the
// type we hold now (0 = none); and the release Turn Off All Features uses for a held type.
void gtavi_weather_type_request(gtavi_worker_mem* m, uint32_t hash);
// World > Dry Lightning: a lightning storm without rain, in the game's variant for the season. The
// worker reads the season hash on its next tick: joaat("summer") -> AM_Thunder_Lightning_Su,
// joaat("autumn") -> _Au, anything else -> the base recipe. From then on it is held and released
// like any Weather Types entry.
void gtavi_feature_dry_lightning(int row, int32_t value, void* user);
#define GTAVI_SEASON_SUMMER 0x91f6d955u
#define GTAVI_SEASON_AUTUMN 0x6c51f409u
#define GTAVI_WEATHER_DRY_LIGHTNING 0xd3219601u
#define GTAVI_WEATHER_DRY_LIGHTNING_SU 0x5b0fc684u
#define GTAVI_WEATHER_DRY_LIGHTNING_AU 0x437ddd7du
uint32_t gtavi_weather_held(const gtavi_worker_mem* m);
void gtavi_weather_release_ours(gtavi_worker_mem* m);
GTAVI_SHARED void gtavi_world_drop_pending(gtavi_worker_mem* m);
#define GTAVI_WEATHER_R_NONE 0
#define GTAVI_WEATHER_R_NATURAL 1    // the persist index reads -1: the game's own cycle runs
#define GTAVI_WEATHER_R_RELEASING 2  // CLEAR sent; watching the persist index
#define GTAVI_WEATHER_R_TRANSITION \
  3  // still held after the watch: the game ends it after a transition
// someone else (the game or a mission) replaced our weather: left alone
#define GTAVI_WEATHER_R_NOT_OURS 4
// The persist index read -1 at the press, so nothing was cleared. A timed weather the game or a
// mission set reads -1 as well, so this never says that the natural cycle runs.
#define GTAVI_WEATHER_R_NOT_HELD 5
#define GTAVI_WEATHER_WATCH_FRAMES 90u
// After this long on the UI clock a CLEAR that changed nothing may be sent again. The game's own
// change takes 45 s.
#define GTAVI_WEATHER_RESEND_MS 120000u

// Time presets (World > Time Preset): option i sets hour gtavi_time_preset_hours[i].
#define GTAVI_TIME_PRESET_COUNT 6
extern const int32_t gtavi_time_preset_hours[GTAVI_TIME_PRESET_COUNT];
GTAVI_SHARED void gtavi_worker_fire(gtavi_worker_mem* m);
GTAVI_SHARED void gtavi_worker_world(gtavi_worker_mem* m);
GTAVI_SHARED void gtavi_worker_world_extras(gtavi_worker_mem* m);

// ==== world_clear ====

// World > Clear Area (world_clear.c). The menu writes `req` (GTAVI_CLEAR_K_* to start,
// GTAVI_CLEAR_CANCEL to stop); the worker takes it and clears it. The row asks first.
#define GTAVI_CLEAR_K_PEOPLE 1
#define GTAVI_CLEAR_K_VEHICLES 2
#define GTAVI_CLEAR_K_BOTH 3
#define GTAVI_CLEAR_CANCEL (-1)
#define GTAVI_CLEAR_S_IDLE 0
#define GTAVI_CLEAR_S_RUNNING 1
#define GTAVI_CLEAR_R_NONE 0
#define GTAVI_CLEAR_R_DONE 1        // nothing removable left in reach
#define GTAVI_CLEAR_R_CAP 2         // stopped at GTAVI_CLEAR_MAX
#define GTAVI_CLEAR_R_CANCELLED 3   // Cross or Turn Off All
#define GTAVI_CLEAR_R_MOVED 4       // you moved out of reach of where it started
#define GTAVI_CLEAR_R_NO_READING 6  // no player, position or pool
#define GTAVI_CLEAR_R_CHANGED 7     // another character (a switch, a load) during the run
#define GTAVI_CLEAR_R_UNCONFIRMED 8  // a claim could not be let go in time: given up
#define GTAVI_CLEAR_R_AWAY 9         // dead, or the game loading, during the run
// What a read-back found of the claimed one (clr.look).
#define GTAVI_CLEAR_LOOK_UNKNOWN 0
#define GTAVI_CLEAR_LOOK_GONE 1      // its slot was freed since the claim
#define GTAVI_CLEAR_LOOK_OURS 2      // still there and the claim holds
#define GTAVI_CLEAR_LOOK_NOT_OURS 3  // still there, not a script's: queued by the delete, or let go
#define GTAVI_CLEAR_STUCK_TICKS 300u  // ticks a claim waits to be let go (about 10 s)
#define GTAVI_CLEAR_T_PED 1
#define GTAVI_CLEAR_T_VEHICLE 2
// Yes: starts a run of what the question named, for whom and where it was asked (confirm_asked).
void gtavi_clear_request(void* user);
// The question for what the row is set to, and those kinds (GTAVI_CLEAR_K_*) in *kinds.
const char* gtavi_clear_question(int32_t* kinds);
void gtavi_clear_cancel(const gtavi_menu_item* it, void* user);
const char* gtavi_clear_unavailable(void* user);
void gtavi_clear_op(const gtavi_menu_item* it, gtavi_op_state* out,
                    void* user);  // count = removed, total = removed + left
// What Turn Off All and retirement release of this unit that no row shows.
GTAVI_SHARED gtavi_job_phase gtavi_clear_job_state(const gtavi_worker_mem* m);
GTAVI_SHARED void gtavi_world_clear_release(gtavi_worker_mem* m);
GTAVI_SHARED void gtavi_worker_clear(gtavi_worker_mem* m);
GTAVI_SHARED uint32_t gtavi_clear_held(const gtavi_worker_mem* m);  // GTAVI_HELD2_CLEAR

// ==== atmosphere ====

// One World > Atmosphere setting (GTAVI_ATMO_*).
#define GTAVI_ATMO_WAVES 0
#define GTAVI_ATMO_WATER 1
#define GTAVI_ATMO_PUDDLES 2
#define GTAVI_ATMO_WET 3

// World > Atmosphere: waves, water level (an offset in metres), puddles and wet roads (an override,
// < 0 = none). Each is a global of the game that the worker reads before and after every write.
//
// A value already set when we first change one belongs to a story scene: refused, nothing written.
// A value of ours stays ours until Natural, Turn Off All or unloading writes the release and reads
// it back; while the global cannot be read, the release waits. If the reading is no longer ours (a
// scene changed it, or the game cleared the waves), our ownership ends and nothing is written.
#define GTAVI_ATMO_WAVE_OPTIONS 6    // Natural, then Beaufort 0, 3, 6, 9, 12
#define GTAVI_ATMO_WATER_OPTIONS 6   // Natural, then -5, -2, +1, +2, +5 m
#define GTAVI_ATMO_PUDDLE_OPTIONS 4  // Natural, Dry 0, Some 0.6, Soaked 1.0 (the stock values)
#define GTAVI_ATMO_WET_OPTIONS 4     // Natural, Damp 0.2, Wet 0.6, Soaked 0.9 (the stock values)
#define GTAVI_ATMO_R_NONE 0
#define GTAVI_ATMO_R_DONE 2         // the reading shows the value (or Natural)
#define GTAVI_ATMO_R_SCENE 3        // a value was already set by the game: nothing written
#define GTAVI_ATMO_R_NO_CHANGE 4    // sent; the reading still shows what was there before
#define GTAVI_ATMO_R_TAKEN 5        // the game changed our value: ownership ended, nothing written
#define GTAVI_ATMO_R_UNAVAILABLE 6  // a native or the reading is not in this build: nothing written
#define GTAVI_ATMO_RESTORE_NONE 0
#define GTAVI_ATMO_RESTORE_OK 1        // read back at the game's own (no override)
#define GTAVI_ATMO_RESTORE_MISMATCH 2  // the release did not read back: still ours and held
#define GTAVI_ATMO_RESTORE_TAKEN 3     // the game had changed it after us: left as the game set it
// Lightning Strike: the bolt is DONE when the game's state goes from 3 (pending) back to 0.
#define GTAVI_BOLT_R_NONE 0
#define GTAVI_BOLT_R_PENDING 1
#define GTAVI_BOLT_R_DONE 2         // the game dispatched it (state back to 0)
#define GTAVI_BOLT_R_NOT_SEEN 3     // still pending when the window closed
#define GTAVI_BOLT_R_BUSY 4         // another strike was pending: nothing sent
#define GTAVI_BOLT_R_NO_POSITION 5  // the player's position did not read: nothing sent
#define GTAVI_BOLT_R_UNAVAILABLE 6
#define GTAVI_BOLT_R_NOT_TAKEN \
  7  // the state did not read 3 right after the call: no request registered
#define GTAVI_BOLT_VERIFY_TICKS 30u
#define GTAVI_BOLT_METRES 25.0f  // ahead of the player, at the player's height
void gtavi_feature_atmo_waves(int row, int32_t value, void* user);
void gtavi_feature_atmo_water(int row, int32_t value, void* user);
void gtavi_feature_atmo_puddles(int row, int32_t value, void* user);
void gtavi_feature_atmo_wet(int row, int32_t value, void* user);
void gtavi_feature_lightning_strike(int row, int32_t value, void* user);
// The worker's reading of the setting on its last tick, for the row: 1 and *value when an override
// is set, 0 when none (the game's own), -1 when it cannot be read (unavailable or not read yet).
int32_t gtavi_atmo_read(const void* user, int32_t control, float* value);
// 1 while the menu's value is set and its release is owed, else 0. `user` is not null.
GTAVI_SHARED int32_t gtavi_atmo_owned(const void* user, int32_t control);
// 1 when an override reading `value` is the menu's: owned, and the value it set. Not null `user`.
int32_t gtavi_atmo_mine(const void* user, int32_t control, float value);
void gtavi_atmo_op(const void* user, int32_t control, gtavi_op_state* out);
void gtavi_bolt_op(const gtavi_menu_item* it, gtavi_op_state* out, void* user);
GTAVI_SHARED uint32_t gtavi_atmo_held(const gtavi_worker_mem* m);
// The release walk's reading of a control's held entry: unconfirmed once this walk's release was
// written and ours still reads back.
GTAVI_SHARED gtavi_release_outcome gtavi_atmo_release_state(const gtavi_worker_mem* m,
                                                            int32_t control, int capture);
GTAVI_SHARED void gtavi_worker_atmo(gtavi_worker_mem* m);

#ifdef __cplusplus
}
#endif
