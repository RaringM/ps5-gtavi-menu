// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) RaringM
#pragma once

// Stunt Take reducer. One armed take on one vehicle: ARMED until the
// vehicle leaves the ground, AIRBORNE until it is back on all wheels and stays there, then LANDED
// with the time from takeoff to touchdown. Pure and libc-free: it reduces a sequence of samples and
// holds no game state. Until a wheel contact reading is qualified the worker reports
// GTAVI_TAKE_UNAVAILABLE.
//
// Time is real time in ms (the UI clock), so slow motion does not stretch a take. A sample names
// the vehicle it was read from; another vehicle cancels the take. A bounce (airborne again before
// the landing settled) continues the same flight, so a take completes at most once. A stunt
// challenge award or any other stock outcome is a different thing and is never reported here.

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

enum {
  GTAVI_TAKE_IDLE = 0,
  GTAVI_TAKE_ARMED,        // waiting for takeoff
  GTAVI_TAKE_AIRBORNE,     // off the ground (bounces included)
  GTAVI_TAKE_LANDED,       // done: duration_ms is takeoff -> touchdown
  GTAVI_TAKE_CANCELLED,    // reason says why
  GTAVI_TAKE_UNAVAILABLE,  // no qualified contact reading in this build
};

#define GTAVI_TAKE_AIR_MIN_MS 150u  // off the ground this long before it counts as a takeoff
#define GTAVI_TAKE_SETTLE_MS 500u   // on all wheels this long before a landing is final
#define GTAVI_TAKE_ARM_TIMEOUT_MS 60000u
#define GTAVI_TAKE_AIR_TIMEOUT_MS 30000u
#define GTAVI_TAKE_STALE_MS 500u  // no valid reading this long cancels

typedef struct {
  int32_t valid;        // 0 = no reading this sample (not "on the ground")
  uint64_t veh[2];      // the vehicle the reading came from
  int32_t wheels_down;  // wheels in contact
  int32_t wheels;       // wheels the vehicle has (>= 1)
  uint32_t t_ms;        // real time
} gtavi_take_sample;

typedef struct {
  int32_t state;  // GTAVI_TAKE_*
  uint32_t take_id;
  uint64_t veh[2];
  uint32_t started_ms;     // armed at
  uint32_t airborne_ms;    // takeoff (first sample off the ground of the counted flight)
  uint32_t landed_ms;      // touchdown (first sample on all wheels of the settled landing)
  uint32_t duration_ms;    // landed_ms - airborne_ms (LANDED only)
  uint32_t last_valid_ms;  // last valid reading
  uint32_t pending_ms;     // start of a candidate takeoff or landing (0 = none)
  const char* reason;      // CANCELLED: why
} gtavi_take;

// Arm a take on `veh` at t_ms (any previous take is replaced; take_id counts arms).
void gtavi_take_arm_on(gtavi_take* t, const uint64_t veh[2], uint32_t t_ms);
void gtavi_take_cancel_with(gtavi_take* t, const char* reason);
// Feed one sample; returns the state after it. Terminal states (LANDED, CANCELLED) ignore samples.
int32_t gtavi_take_step(gtavi_take* t, const gtavi_take_sample* s);

#ifdef __cplusplus
}
#endif
