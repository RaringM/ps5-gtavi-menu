// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) RaringM
#pragma once

// When the menu goes into the game, decided without I/O or a clock: menu_daemon.c gives this one
// observation per poll and does what it returns.
//
// For each launch of the game (process id + app id):
//
//   WAIT_GAME --title in foreground--> WAIT_READY --N READY in a row--> SETTLE
//   SETTLE --still READY after settle_ms--> ARMING (returns GTAVI_DAEMON_ACT_ARM, exactly once)
//   ARMING --arm ok--> ARMED          ARMING --arm failed / result never reported--> FAILED
//   WAIT_READY / SETTLE --probe says hooked or wrong build--> SKIPPED
//   WAIT_READY / SETTLE --probe not READY--> WAIT_READY (the count starts again)
//   any --title leaves the foreground--> WAIT_GAME;  any --another launch--> WAIT_READY
//
// A launch is armed at most once, because an arm that failed may have left part of its changes in
// the game. So ARMING, ARMED, FAILED and SKIPPED are final for a launch. It is written into a small
// history at the moment the arm is requested; no later poll, brief loss of the foreground or return
// of the same launch can request another. A new start of the game has a new app id, even when its
// process id was used before, and is armed again.

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#ifndef GTAVI_DAEMON_POLL_MS
#define GTAVI_DAEMON_POLL_MS 500u
#endif
#ifndef GTAVI_DAEMON_READY_POLLS
#define GTAVI_DAEMON_READY_POLLS 6u
#endif
#ifndef GTAVI_DAEMON_SETTLE_MS
#define GTAVI_DAEMON_SETTLE_MS 5000u
#endif

#define GTAVI_DAEMON_HISTORY 8

typedef enum {
  GTAVI_DAEMON_WAIT_GAME = 0,  // no target instance in the foreground
  GTAVI_DAEMON_WAIT_READY,     // target instance seen; counting consecutive READY probes
  GTAVI_DAEMON_SETTLE,         // READY N times; waiting settle_ms with readiness held
  GTAVI_DAEMON_ARMING,         // arm requested; result pending (terminal: never re-requested)
  GTAVI_DAEMON_ARMED,          // arm reported success
  GTAVI_DAEMON_FAILED,         // arm reported failure, or its result was never reported
  GTAVI_DAEMON_SKIPPED,        // hook already present or prologue not this build: not armed
} gtavi_daemon_state;

// Result of the daemon's read-only readiness probe for the foreground instance.
typedef enum {
  GTAVI_DAEMON_PROBE_NOT_READY = 0,  // no player CPed, its type byte is not a ped, or no HUD movie
  GTAVI_DAEMON_PROBE_READY,          // CPed of type ped, HUD movie, frame-hook prologue as expected
  GTAVI_DAEMON_PROBE_READ_FAILED,    // a read did not reach the target
  GTAVI_DAEMON_PROBE_HOOKED,         // prologue already carries an E9 (armed by someone else)
  GTAVI_DAEMON_PROBE_UNSUPPORTED,    // prologue differs from the qualified bytes (other build)
} gtavi_daemon_probe;

typedef enum {
  GTAVI_DAEMON_ACT_NONE = 0,
  GTAVI_DAEMON_ACT_ARM,  // call gtavi_arm_menu(out.pid) now, then report via ..._arm_result
} gtavi_daemon_action;

typedef struct {
  uint32_t poll_ms;      // how often the caller polls (kept here so that one struct has all three)
  uint32_t ready_polls;  // consecutive READY probes before SETTLE (0 is treated as 1)
  uint32_t settle_ms;    // readiness must hold this long after the N-th READY before arming
} gtavi_daemon_config;

// What is in the foreground. present = 0 when the question failed or no game or app runs. appid 0 =
// unknown: the launch is then known by its process id alone, so a new process with a used id counts
// as the one already handled and is not armed.
typedef struct {
  int present;
  const char* title;  // may be NULL when !present
  int pid;
  uint64_t appid;
} gtavi_daemon_fg;

typedef struct {
  int pid;
  uint64_t appid;
} gtavi_daemon_instance;

// What one step did. changed = 1 when the state moved (the caller logs from, to and reason).
typedef struct {
  gtavi_daemon_action action;
  int changed;
  gtavi_daemon_state from;
  gtavi_daemon_state to;
  int pid;
  uint64_t appid;
  const char* reason;  // static string
} gtavi_daemon_out;

typedef struct {
  gtavi_daemon_config cfg;
  const char* title;  // target title id, e.g. "PPSA38500"
  gtavi_daemon_state state;
  gtavi_daemon_instance cur;  // valid unless state == WAIT_GAME
  uint32_t ready_count;
  uint64_t settle_start_ms;
  // Launches in a final state, as a ring: the oldest is overwritten.
  gtavi_daemon_instance hist[GTAVI_DAEMON_HISTORY];
  gtavi_daemon_state hist_state[GTAVI_DAEMON_HISTORY];
  uint32_t hist_len;
  uint32_t hist_next;
  uint32_t arms_requested;  // how often ACT_ARM was returned (tests check it)
} gtavi_daemon_sm;

void gtavi_daemon_config_defaults(gtavi_daemon_config* cfg);
void gtavi_daemon_sm_init(gtavi_daemon_sm* sm, const char* title, const gtavi_daemon_config* cfg);

// 1 when the caller should probe `fg` in this poll: it is the target title, and its launch is not
// in a final state. With 0 the probe's result is ignored.
int gtavi_daemon_sm_wants_probe(const gtavi_daemon_sm* sm, const gtavi_daemon_fg* fg);

// One poll. now_ms is a monotonic clock. Fills *out (never NULL).
void gtavi_daemon_sm_step(gtavi_daemon_sm* sm, const gtavi_daemon_fg* fg, gtavi_daemon_probe probe,
                          uint64_t now_ms, gtavi_daemon_out* out);

// The outcome of the arm that the last step requested (ok = 1: armed). Ignored in any state but
// ARMING. Fills *out.
void gtavi_daemon_sm_arm_result(gtavi_daemon_sm* sm, int ok, gtavi_daemon_out* out);

const char* gtavi_daemon_state_name(gtavi_daemon_state s);
const char* gtavi_daemon_probe_name(gtavi_daemon_probe p);

#ifdef __cplusplus
}
#endif
