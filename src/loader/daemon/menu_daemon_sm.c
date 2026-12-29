// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) RaringM
// When the daemon arms a launch of the game: menu_daemon_sm.h has the diagram and the rules.

#include "menu_daemon_sm.h"

#include <stddef.h>
#include <string.h>

void gtavi_daemon_config_defaults(gtavi_daemon_config* cfg) {
  cfg->poll_ms = GTAVI_DAEMON_POLL_MS;
  cfg->ready_polls = GTAVI_DAEMON_READY_POLLS;
  cfg->settle_ms = GTAVI_DAEMON_SETTLE_MS;
}

void gtavi_daemon_sm_init(gtavi_daemon_sm* sm, const char* title, const gtavi_daemon_config* cfg) {
  memset(sm, 0, sizeof(*sm));
  if (cfg) {
    sm->cfg = *cfg;
  } else {
    gtavi_daemon_config_defaults(&sm->cfg);
  }
  if (sm->cfg.ready_polls == 0) {
    sm->cfg.ready_polls = 1;
  }
  sm->title = title;
  sm->state = GTAVI_DAEMON_WAIT_GAME;
  sm->cur.pid = -1;
}

// The same launch: the same process id and, when both app ids are known, the same app id. An
// unknown app id counts as equal, so that a doubtful observation is never taken for a new process
// to arm.
static int same_instance(gtavi_daemon_instance a, gtavi_daemon_instance b) {
  if (a.pid != b.pid) {
    return 0;
  }
  return a.appid == 0 || b.appid == 0 || a.appid == b.appid;
}

static int is_target(const gtavi_daemon_sm* sm, const gtavi_daemon_fg* fg) {
  return fg && fg->present && fg->pid > 0 && fg->title && sm->title &&
         strcmp(fg->title, sm->title) == 0;
}

static int is_terminal(gtavi_daemon_state s) {
  return s == GTAVI_DAEMON_ARMING || s == GTAVI_DAEMON_ARMED || s == GTAVI_DAEMON_FAILED ||
         s == GTAVI_DAEMON_SKIPPED;
}

static int hist_find(const gtavi_daemon_sm* sm, gtavi_daemon_instance inst) {
  for (uint32_t i = 0; i < sm->hist_len; ++i) {
    if (same_instance(sm->hist[i], inst)) {
      return (int)i;
    }
  }
  return -1;
}

static void hist_record(gtavi_daemon_sm* sm, gtavi_daemon_instance inst, gtavi_daemon_state s) {
  int i = hist_find(sm, inst);
  if (i < 0) {
    i = (int)sm->hist_next;
    sm->hist_next = (sm->hist_next + 1u) % GTAVI_DAEMON_HISTORY;
    if (sm->hist_len < GTAVI_DAEMON_HISTORY) {
      sm->hist_len++;
    }
  }
  sm->hist[i] = inst;
  sm->hist_state[i] = s;
}

static void out_begin(const gtavi_daemon_sm* sm, gtavi_daemon_out* out) {
  memset(out, 0, sizeof(*out));
  out->action = GTAVI_DAEMON_ACT_NONE;
  out->from = sm->state;
  out->to = sm->state;
  out->pid = sm->cur.pid;
  out->appid = sm->cur.appid;
  out->reason = "";
}

static void go(gtavi_daemon_sm* sm, gtavi_daemon_out* out, gtavi_daemon_state to,
               const char* reason) {
  sm->state = to;
  if (is_terminal(to)) {
    hist_record(sm, sm->cur, to);
  }
  out->changed = 1;
  out->to = to;
  out->pid = sm->cur.pid;
  out->appid = sm->cur.appid;
  out->reason = reason;
}

// Leaves a launch whose arm has not reported its result. The outcome is unknown, so it is recorded
// as FAILED and never requested again.
static void abandon_pending(gtavi_daemon_sm* sm) {
  if (sm->state == GTAVI_DAEMON_ARMING) {
    hist_record(sm, sm->cur, GTAVI_DAEMON_FAILED);
  }
}

static void request_arm(gtavi_daemon_sm* sm, gtavi_daemon_out* out) {
  go(sm, out, GTAVI_DAEMON_ARMING, "ready and settled: arm");
  out->action = GTAVI_DAEMON_ACT_ARM;
  sm->arms_requested++;
}

int gtavi_daemon_sm_wants_probe(const gtavi_daemon_sm* sm, const gtavi_daemon_fg* fg) {
  if (!is_target(sm, fg)) {
    return 0;
  }
  if (sm->state != GTAVI_DAEMON_WAIT_READY && sm->state != GTAVI_DAEMON_SETTLE) {
    return 0;
  }
  gtavi_daemon_instance inst = {fg->pid, fg->appid};
  return same_instance(sm->cur, inst);
}

void gtavi_daemon_sm_step(gtavi_daemon_sm* sm, const gtavi_daemon_fg* fg, gtavi_daemon_probe probe,
                          uint64_t now_ms, gtavi_daemon_out* out) {
  out_begin(sm, out);

  if (!is_target(sm, fg)) {
    if (sm->state != GTAVI_DAEMON_WAIT_GAME) {
      abandon_pending(sm);
      sm->ready_count = 0;
      go(sm, out, GTAVI_DAEMON_WAIT_GAME,
         (fg && fg->present) ? "target left the foreground" : "no foreground app");
      sm->cur.pid = -1;
      sm->cur.appid = 0;
    }
    return;
  }

  gtavi_daemon_instance inst = {fg->pid, fg->appid};
  if (sm->state == GTAVI_DAEMON_WAIT_GAME || !same_instance(sm->cur, inst)) {
    const int fresh = sm->state == GTAVI_DAEMON_WAIT_GAME;
    abandon_pending(sm);
    sm->cur = inst;
    sm->ready_count = 0;
    int h = hist_find(sm, inst);
    if (h >= 0) {
      // Seen before and final (for example after the foreground question failed once): not armed
      // again.
      go(sm, out, sm->hist_state[h], "instance already handled");
    } else {
      go(sm, out, GTAVI_DAEMON_WAIT_READY, fresh ? "target in foreground" : "new instance");
    }
    return;
  }

  switch (sm->state) {
    case GTAVI_DAEMON_ARMING:
      // A step while the arm is pending: its result was never reported, so nobody knows how far it
      // got.
      go(sm, out, GTAVI_DAEMON_FAILED, "arm result not reported");
      return;
    case GTAVI_DAEMON_ARMED:
    case GTAVI_DAEMON_FAILED:
    case GTAVI_DAEMON_SKIPPED:
    case GTAVI_DAEMON_WAIT_GAME:
      return;
    case GTAVI_DAEMON_WAIT_READY:
    case GTAVI_DAEMON_SETTLE:
      break;
  }

  switch (probe) {
    case GTAVI_DAEMON_PROBE_HOOKED:
      go(sm, out, GTAVI_DAEMON_SKIPPED, "frame hook already present: not arming");
      return;
    case GTAVI_DAEMON_PROBE_UNSUPPORTED:
      go(sm, out, GTAVI_DAEMON_SKIPPED, "prologue mismatch (not 01.002.001): not arming");
      return;
    case GTAVI_DAEMON_PROBE_NOT_READY:
    case GTAVI_DAEMON_PROBE_READ_FAILED:
      sm->ready_count = 0;
      if (sm->state == GTAVI_DAEMON_SETTLE) {
        go(sm, out, GTAVI_DAEMON_WAIT_READY,
           probe == GTAVI_DAEMON_PROBE_NOT_READY ? "readiness lost" : "probe read failed");
      }
      return;
    case GTAVI_DAEMON_PROBE_READY:
      break;
  }

  if (sm->state == GTAVI_DAEMON_WAIT_READY) {
    sm->ready_count++;
    if (sm->ready_count < sm->cfg.ready_polls) {
      return;
    }
    sm->settle_start_ms = now_ms;
    if (sm->cfg.settle_ms != 0) {
      go(sm, out, GTAVI_DAEMON_SETTLE, "ready: settling");
      return;
    }
    request_arm(sm, out);
    return;
  }

  // SETTLE, and still ready.
  if (now_ms >= sm->settle_start_ms && now_ms - sm->settle_start_ms >= sm->cfg.settle_ms) {
    request_arm(sm, out);
  }
}

void gtavi_daemon_sm_arm_result(gtavi_daemon_sm* sm, int ok, gtavi_daemon_out* out) {
  out_begin(sm, out);
  if (sm->state != GTAVI_DAEMON_ARMING) {
    return;
  }
  if (ok) {
    go(sm, out, GTAVI_DAEMON_ARMED, "arm succeeded");
  } else {
    go(sm, out, GTAVI_DAEMON_FAILED, "arm failed: never retried for this instance");
  }
}

const char* gtavi_daemon_state_name(gtavi_daemon_state s) {
  switch (s) {
    case GTAVI_DAEMON_WAIT_GAME:
      return "WAIT_GAME";
    case GTAVI_DAEMON_WAIT_READY:
      return "WAIT_READY";
    case GTAVI_DAEMON_SETTLE:
      return "SETTLE";
    case GTAVI_DAEMON_ARMING:
      return "ARMING";
    case GTAVI_DAEMON_ARMED:
      return "ARMED";
    case GTAVI_DAEMON_FAILED:
      return "FAILED";
    case GTAVI_DAEMON_SKIPPED:
      return "SKIPPED";
  }
  return "?";
}

const char* gtavi_daemon_probe_name(gtavi_daemon_probe p) {
  switch (p) {
    case GTAVI_DAEMON_PROBE_NOT_READY:
      return "not-ready";
    case GTAVI_DAEMON_PROBE_READY:
      return "ready";
    case GTAVI_DAEMON_PROBE_READ_FAILED:
      return "read-failed";
    case GTAVI_DAEMON_PROBE_HOOKED:
      return "hooked";
    case GTAVI_DAEMON_PROBE_UNSUPPORTED:
      return "unsupported";
  }
  return "?";
}
