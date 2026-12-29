// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) RaringM
#pragma once

#include <stdint.h>

#include "menu/core/menu_setting.h"
#include "menu/core/worker_access.h"
#include "menu/ui/menu_core.h"
#include "menu/ui/menu_item.h"
#include "settings_pages_appearance.h"  // GTAVI_APPEARANCE_SETTINGS_MAX

#ifdef __cplusplus
extern "C" {
#endif

// Keep Features On. With the setting on, the player-owned rows the
// player turns on are remembered by stable id with their value, and turned back on once per
// process, after the game is ready, through gtavi_menu_item_set like a press. Only the player's
// own presses change the set: a row the game or a mission switches off stays in it. Turn Off All
// and turning the setting off empty it.
//
// A row can be kept when it holds a gameplay effect (menu_item.h `holds`: a held bit, NOTHING or
// UNTRACKED), acts on the played character or the world (`target`), is not BETA (nor under a BETA
// submenu), is offered by this build and is not No-Clip. The rule is checked when a value is
// stored and again at restore.

// Settings pairs, one range: the switch at FIRST, each kept row at FIRST + its id.
#define GTAVI_KEEP_SETTING_FIRST 0x00960000u
#define GTAVI_KEEP_SETTING_LAST 0x0096ffffu
#define GTAVI_KEEP_MAX 40  // kept rows (about 30 can be kept today); the switch adds one pair
_Static_assert(GTAVI_KEEP_MAX + 1 <= GTAVI_APPEARANCE_SETTINGS_MAX,
               "the worker's restore and mirror buffers hold every kept pair");
#define GTAVI_KEEP_SETTLE_TICKS 60  // ready ticks in a row before the first row is restored
#define GTAVI_KEEP_BUSY_TICKS 120  // a row whose operation is busy is tried this long, then skipped
#define GTAVI_KEEP_CONFIRM_TICKS 120  // after the last row, how long asked rows may take to confirm

enum {
  GTAVI_KEEP_PENDING = 0,   // not tried yet in this process
  GTAVI_KEEP_RESTORED,      // turned on by the restore
  GTAVI_KEEP_ALREADY_ON,    // already at its kept value when its turn came (not named)
  GTAVI_KEEP_WAITING,       // its operation was busy; tried again on a later tick
  GTAVI_KEEP_REFUSED,       // the row refused (a reason now): it stays kept for the next load
  GTAVI_KEEP_NOT_ADMITTED,  // BETA, withheld or no longer keepable: dropped at the next write
  // Its callback ran, and its operation state has not confirmed it (none to read, or not in time):
  // named as asked, never as on.
  GTAVI_KEEP_ASKED,
  // Its operation state still read failed or cancelled when the confirm time ended (a row may read
  // failed until the game gives it a reading): it stays kept for next time.
  GTAVI_KEEP_FAILED,
};

// Run states.
enum {
  GTAVI_KEEP_RUN_IDLE = 0,  // waiting for the game
  GTAVI_KEEP_RUN_RUNNING,   // one row per tick
  GTAVI_KEEP_RUN_DONE,      // finished, or nothing to do: never again in this process
  GTAVI_KEEP_RUN_CANCELLED  // Turn Off All, retirement or a character change stopped it
};

typedef struct {
  uint32_t id;
  int32_t value;  // the row's requested value (1, a stepper's step, a slider's value)
  uint8_t result;
  uint8_t failing;  // asked, and its last reading failed: final only when the confirm time ends
} gtavi_keep_entry;

typedef struct {
  gtavi_keep_entry e[GTAVI_KEEP_MAX];
  int32_t n;
  int32_t unknown;      // ids at load the menu no longer knows (dropped at the next write)
  uint32_t generation;  // moves on every change the store must mirror
  uint32_t fire_seen;   // the core's fire_count last seen
  int32_t fire_synced;
  int32_t run;
  int32_t next;     // the entry the run tries next
  int32_t settled;  // ready ticks in a row
  int32_t busy_ticks;
  uint64_t player;  // the played character the run started on
  int32_t restored, refused;
  int32_t confirm_ticks;  // ticks spent waiting for asked rows after the last one was tried
} gtavi_keep_state;

extern gtavi_keep_state gtavi_keep;
// Settings > Keep Features On (the toggle's bound value; off by default).
extern int32_t gtavi_keep_on;

// Whether `it` can be kept now (the rule above; `user` reads this build's offered rows).
int gtavi_keep_admits(const gtavi_menu_item* it, void* user);
// The kept entry for `id`, or NULL.
// The toggle's callback: on keeps the rows that are on now, off forgets the set.
void gtavi_keep_switch(int row, int32_t value, void* user);
// A player's choice of `id`'s value made through another row (Natural Weather, a Weather Types
// pick): noted as a press of that row would be. Never called by a restore.
void gtavi_keep_note_choice(uint32_t id, int32_t value, void* user);
// Turn Off All: the set is emptied (and a restore in flight stops).
void gtavi_keep_forget_all(void);
// Retirement, disarm: a restore in flight stops; the set stays for the next load.
void gtavi_keep_cancel(void* user);
gtavi_job_phase gtavi_keep_job_state(const gtavi_worker_mem* m);

// Every menu tick, on the game thread. `ready`: the worker's readiness for a restore (the game
// ready, a living played character, its handle round trip this tick); `player` identifies the
// played character (its CPed*), so a change stops a restore in flight. Records the player's own
// presses into the set and runs the restore.
void gtavi_keep_tick(gtavi_menu_core* c, int ready, uint64_t player, void* user);
// Whether the next gtavi_keep_tick reads `ready` (a restore is waiting to start, or running): the
// worker skips the readiness natives otherwise.
int gtavi_keep_wants_ready(void);

// The worker's settings range (worker_settings.c gtavi_settings_range).
int gtavi_keep_settings_export(gtavi_setting* out, int cap);
int gtavi_keep_settings_restore(const gtavi_setting* in, int n);
uint32_t gtavi_keep_settings_generation(void);

#ifdef __cplusplus
}
#endif
