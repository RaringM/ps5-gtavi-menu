// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) RaringM
// World > Activities: timed courses. The player passes checkpoints in order; the worker reads their
// position each tick and keeps the time.

#include "menu/core/worker_internal.h"
#include "menu/features/teleport/teleport.h"

// --- World > Activities: timed courses (worker_core.h gtavi_course; the model's rules there) -----
// Does the segment a->b pass within r of c?
static int gtavi_course_crosses(const float a[3], const float b[3], const float c[3], float r) {
  const float d[3] = {b[0] - a[0], b[1] - a[1], b[2] - a[2]};
  const float len2 = d[0] * d[0] + d[1] * d[1] + d[2] * d[2];
  if (len2 == 0.0f) {
    return gtavi_dist3(a, c) <= r;
  }
  float t = ((c[0] - a[0]) * d[0] + (c[1] - a[1]) * d[1] + (c[2] - a[2]) * d[2]) / len2;
  t = t < 0.0f ? 0.0f : t > 1.0f ? 1.0f : t;
  const float n[3] = {a[0] + t * d[0], a[1] + t * d[1], a[2] + t * d[2]};
  return gtavi_dist3(n, c) <= r;
}

// Word by word through a volatile pointer: a struct assignment this size would be a memcpy call,
// which the blob does not have.
static void gtavi_course_copy(gtavi_course_def* dst, const gtavi_course_def* src) {
  volatile uint32_t* d = (volatile uint32_t*)dst;
  const uint32_t* s = (const uint32_t*)src;
  for (unsigned i = 0; i < sizeof *dst / sizeof(uint32_t); ++i) {
    d[i] = s[i];
  }
}

static int gtavi_course_finite(const float p[3]) {
  for (int i = 0; i < 3; ++i) {
    if (!(p[i] == p[i]) || p[i] > 1.0e7f || p[i] < -1.0e7f) {
      return 0;
    }
  }
  return 1;
}

// The player's position now, into p. 0 = unreadable (no player, no native, implausible).
static int gtavi_course_where(gtavi_worker_mem* m, float p[3]) {
  uint64_t h[2];
  if (!GTAVI_NAT(m, GET_ENTITY_COORDS) || !gtavi_player_handle(m, h)) {
    return 0;
  }
  GTAVI_ECALL1(m, GET_ENTITY_COORDS, h, GTAVI_PLAIN, 0);  // as the Teleport readers
  gtavi_ret_vec3(m, p);
  return gtavi_course_finite(p) && !(p[0] == 0.0f && p[1] == 0.0f);
}

// The wall clock in ms: the TSC at the loader's rate (not clamped), or the UI clock without a rate
// (host tests).
static uint32_t gtavi_course_wall_ms(const gtavi_worker_mem* m) {
  return m->ui_tsc_per_ms ? (uint32_t)(m->ui_prev_tsc / m->ui_tsc_per_ms) : m->ui_ms;
}

int gtavi_course_time_text(uint32_t ms, char* buf, int cap) {
  const uint32_t tenths = ms / 100u;
  const uint32_t sec = (tenths / 10u) % 60u;
  gtavi_writer w;
  gtavi_writer_init(&w, buf, cap);
  gtavi_put_uint(&w, tenths / 600u, 0);
  gtavi_put(&w, sec < 10u ? ":0" : ":");
  gtavi_put_fixed(&w, (int32_t)(sec * 10u + tenths % 10u), 1);
  return w.len;
}

// Positions within ±1e7 yield at most eight digits and two grouping commas.
#define GTAVI_COURSE_METRES_BYTES 10
#define GTAVI_COURSE_GUIDE_BYTES 31  // two readings and the longer vertical direction
#define GTAVI_COURSE_TIME_BYTES 7    // the run is bounded by 10:00.0

// "<n> m, <d> m down" for the next checkpoint (whole metres; "level" within a metre).
GTAVI_SHARED __attribute__((noinline)) int gtavi_course_distance_text(float distance, float up,
                                                                       char* buf, int cap) {
  gtavi_format_opts plain = {0};
  char metres[GTAVI_COURSE_METRES_BYTES + 1], vertical[GTAVI_COURSE_METRES_BYTES + 1];
  gtavi_format_number(metres, sizeof(metres), (int32_t)(distance + 0.5f), GTAVI_FMT_INT, 0, 0, &plain);
  const int32_t d = (int32_t)((up < 0.0f ? -up : up) + 0.5f);
  gtavi_format_number(vertical, sizeof(vertical), d, GTAVI_FMT_INT, 0, 0, &plain);
  const gtavi_arg args[] = {gtavi_arg_raw(metres, GTAVI_RAW_NUMBER_TEXT),
                            gtavi_arg_raw(vertical, GTAVI_RAW_NUMBER_TEXT)};
  gtavi_writer w;
  gtavi_writer_init(&w, buf, cap);
  gtavi_put_fmt(&w, !d ? "{0} m, level" : up < 0.0f ? "{0} m, {1} m down" : "{0} m, {1} m up", args, 2);
  return w.len;
}

static __attribute__((noinline)) int gtavi_course_guide(const gtavi_course* c, char* buf, int cap) {
  return gtavi_course_distance_text(c->to_next_m, c->to_next_up, buf, cap);
}

static void gtavi_course_state(gtavi_worker_mem* m, int32_t state) {
  m->course.state = state;
  m->course.state_tick = m->tick_count ? m->tick_count : 1u;
  if (state != GTAVI_COURSE_RUNNING) {
    m->course.to_next_valid = 0;
  }
}

static void gtavi_course_aim(gtavi_course* c, const float here[3]) {
  const float* next = c->def.pts[c->done];
  c->to_next_m = gtavi_dist3(here, next);
  c->to_next_up = next[2] - here[2];
  c->to_next_valid = 1;
}

static gtavi_arg gtavi_course_notice_name(const gtavi_course* c, char* name) {
  if (c->def.name) {
    gtavi_str_copy(name, GTAVI_COURSE_NAME_BYTES + 1, c->def.name);
  } else {
    gtavi_writer w;
    gtavi_writer_init(&w, name, GTAVI_COURSE_NAME_BYTES + 1);
    gtavi_put_fmt(&w, "Course", 0, 0);
  }
  return gtavi_arg_raw(name, GTAVI_RAW_DISPLAY_NAME);
}

// A run ends other than by finishing: a warning toast naming why.
static void gtavi_course_end(gtavi_worker_mem* m, int32_t state, const char* why) {
  gtavi_course_state(m, state);
  char text[GTAVI_TOAST_TEXT], name[GTAVI_COURSE_NAME_BYTES + 1];
  char reason[GTAVI_TOAST_TEXT - GTAVI_COURSE_NAME_BYTES - 2];
  gtavi_str_copy(reason, sizeof(reason), gtavi_tr(why));
  const gtavi_arg args[] = {gtavi_course_notice_name(&m->course, name),
                            gtavi_arg_raw(reason, GTAVI_RAW_RESOLVED_TEXT)};
  gtavi_writer w;
  gtavi_writer_init(&w, text, sizeof(text));
  gtavi_put_fmt(&w, "{0}: {1}", args, 2);
  gtavi_worker_toast_formatted(m, GTAVI_TOAST_WARN, text);
}

static void gtavi_course_begin(gtavi_worker_mem* m) {
  gtavi_course* const c = &m->course;
  const int32_t best_id = c->best_id;
  const uint32_t best_ms = c->best_ms;
  float here[3];
  if (!GTAVI_NAT(m, GET_ENTITY_COORDS)) {
    gtavi_course_state(m, GTAVI_COURSE_UNAVAILABLE);
    return;
  }
  const uint64_t actor = gtavi_player_ped_ptr(m);
  if (!actor || !gtavi_course_where(m, here)) {
    gtavi_course_state(m, GTAVI_COURSE_NO_POSITION);
    return;
  }
  gtavi_zero_u32((volatile uint32_t*)c, (unsigned)(sizeof *c / sizeof(uint32_t)));
  gtavi_course_copy(&c->def, &m->course_req_def);
  c->best_id = best_id;
  c->best_ms = best_ms;
  c->actor = actor;
  c->start_ms = c->last_ms = m->ui_ms;
  c->last_wall_ms = gtavi_course_wall_ms(m);
  for (int i = 0; i < 3; ++i) {
    c->prev[i] = c->here[i] = here[i];
  }
  c->have_prev = 1;
  c->first_seg = 1;
  gtavi_course_aim(c, here);
  gtavi_course_state(m, GTAVI_COURSE_RUNNING);
  char text[GTAVI_TOAST_TEXT], name[GTAVI_COURSE_NAME_BYTES + 1], guide[GTAVI_COURSE_GUIDE_BYTES + 1];
  gtavi_course_guide(c, guide, sizeof(guide));
  const gtavi_arg args[] = {gtavi_course_notice_name(c, name),
                            gtavi_arg_raw(guide, GTAVI_RAW_RESOLVED_TEXT)};
  gtavi_writer w;
  gtavi_writer_init(&w, text, sizeof(text));
  gtavi_put_fmt(&w, "{0}: go. First {1}", args, 2);
  gtavi_worker_toast_formatted(m, GTAVI_TOAST_INFO, text);
}

// One checkpoint scored at `elapsed`: the next one's toast, or the finish.
static void gtavi_course_score(gtavi_worker_mem* m, uint32_t elapsed, const float here[3]) {
  gtavi_course* const c = &m->course;
  c->split_ms[c->done++] = elapsed;
  char text[GTAVI_TOAST_TEXT], time[GTAVI_COURSE_TIME_BYTES + 1];
  gtavi_course_time_text(elapsed, time, sizeof(time));
  const gtavi_arg clock = gtavi_arg_raw(time, GTAVI_RAW_NUMBER_TEXT);
  gtavi_writer w;
  gtavi_writer_init(&w, text, sizeof(text));
  if (c->done == c->def.count) {
    const int best = !c->best_ms || c->best_id != c->def.id || elapsed < c->best_ms;
    if (best) {
      c->best_id = c->def.id;
      c->best_ms = elapsed;
    }
    c->elapsed_ms = elapsed;
    gtavi_course_state(m, GTAVI_COURSE_COMPLETE);
    char name[GTAVI_COURSE_NAME_BYTES + 1];
    const gtavi_arg args[] = {gtavi_course_notice_name(c, name), clock};
    gtavi_put_fmt(&w, best ? "{0} in {1}, best" : "{0} in {1}", args, 2);
    gtavi_worker_toast_formatted(m, GTAVI_TOAST_SUCCESS, text);
    return;
  }
  gtavi_course_aim(c, here);
  char guide[GTAVI_COURSE_GUIDE_BYTES + 1];
  gtavi_course_guide(c, guide, sizeof(guide));
  const gtavi_arg args[] = {GTAVI_ARG_INT(c->done), GTAVI_ARG_INT(c->def.count), clock,
                            gtavi_arg_raw(guide, GTAVI_RAW_RESOLVED_TEXT)};
  gtavi_put_fmt(&w, "{0}/{1} at {2}. Next {3}", args, 4);
  gtavi_worker_toast_formatted(m, GTAVI_TOAST_INFO, text);
}

// One observation of a running course (TimeTrial.observe).
static void gtavi_course_observe(gtavi_worker_mem* m) {
  gtavi_course* const c = &m->course;
  const uint64_t actor = gtavi_player_ped_ptr(m);
  if (!actor) {
    c->have_prev = 0;  // loading: no position, the segment breaks
    return;
  }
  if (actor != c->actor) {
    gtavi_course_end(m, GTAVI_COURSE_CHANGED, "stopped, your character changed");
    return;
  }
  const uint32_t active = m->ui_ms;
  const uint32_t wall = gtavi_course_wall_ms(m);
  const uint32_t elapsed = active - c->start_ms;
  const int32_t wall_delta = (int32_t)(wall - c->last_wall_ms);
  c->last_wall_ms = wall;
  c->elapsed_ms = elapsed;
  if (elapsed >= c->def.timeout_ms) {
    gtavi_course_end(m, GTAVI_COURSE_TIMED_OUT, "out of time");
    return;
  }
  const int first = c->first_seg;
  c->first_seg = 0;
  float here[3];
  const int have = gtavi_course_where(m, here);
  c->samples++;
  const uint32_t delta = active - c->last_ms;
  c->last_ms = active;
  const int had = c->have_prev;
  float prev[3] = {c->prev[0], c->prev[1], c->prev[2]};
  c->have_prev = have;
  if (have) {
    for (int i = 0; i < 3; ++i) {
      c->prev[i] = c->here[i] = here[i];
    }
    gtavi_course_aim(c, here);
  }
  if (!delta) {
    c->have_prev = 0;  // a frozen clock breaks the segment
    return;
  }
  if (!had || !have || delta > GTAVI_COURSE_GAP_MS || wall_delta <= 0 ||
      wall_delta > (int32_t)GTAVI_COURSE_GAP_MS) {
    return;  // an unverified gap (or the wall clock going back): not scored
  }
  c->segments++;
  if (gtavi_dist3(prev, here) > GTAVI_COURSE_JUMP_M) {
    gtavi_course_end(m, GTAVI_COURSE_LEFT, "stopped, you moved too far at once");
    return;
  }
  const float* cp = c->def.pts[c->done];
  if (!first && gtavi_dist3(prev, cp) <= GTAVI_COURSE_RADIUS) {
    return;  // already inside: a checkpoint is entered, not sat in
  }
  if (gtavi_course_crosses(prev, here, cp, GTAVI_COURSE_RADIUS)) {
    gtavi_course_score(m, elapsed, here);
  }
}

GTAVI_SHARED void gtavi_worker_course(gtavi_worker_mem* m) {
  const int32_t req = m->course_req;
  m->course_req = GTAVI_COURSE_REQ_NONE;
  if (m->release_all) {
    if (m->course.state == GTAVI_COURSE_RUNNING) {
      gtavi_course_state(m, GTAVI_COURSE_CANCELLED);
    }
    return;
  }
  if (req == GTAVI_COURSE_REQ_STOP && m->course.state == GTAVI_COURSE_RUNNING) {
    gtavi_course_state(m, GTAVI_COURSE_CANCELLED);
    return;
  }
  if (req == GTAVI_COURSE_REQ_START) {
    gtavi_course_begin(m);
    return;
  }
  if (m->course.state == GTAVI_COURSE_RUNNING) {
    gtavi_course_observe(m);
  }
}

int gtavi_course_start(void* user, const gtavi_course_def* def) {
  gtavi_worker_mem* m = (gtavi_worker_mem*)user;
  if (!m || !def || m->release_all || def->count < 1 || def->count > GTAVI_COURSE_MAX ||
      !def->timeout_ms || def->timeout_ms > GTAVI_COURSE_TIMEOUT_MAX_MS) {
    return 0;
  }
  for (int32_t i = 0; i < def->count; ++i) {
    if (!gtavi_course_finite(def->pts[i]) ||
        (i && gtavi_dist3(def->pts[i - 1], def->pts[i]) <= 2.0f * GTAVI_COURSE_RADIUS)) {
      return 0;  // neighbouring spheres must not overlap
    }
  }
  gtavi_course_copy(&m->course_req_def, def);
  m->course_req = GTAVI_COURSE_REQ_START;
  return 1;
}

void gtavi_course_stop(const gtavi_menu_item* it, void* user) {
  (void)it;
  gtavi_worker_mem* m = (gtavi_worker_mem*)user;
  if (m) {
    m->course_req = GTAVI_COURSE_REQ_STOP;
  }
}

void gtavi_course_op(const gtavi_menu_item* it, gtavi_op_state* out, void* user) {
  (void)it;
  const gtavi_worker_mem* m = (const gtavi_worker_mem*)user;
  gtavi_op_set(out, GTAVI_STATUS_NONE, 0);
  if (!m) {
    return;
  }
  const gtavi_course* c = &m->course;
  if (m->course_req == GTAVI_COURSE_REQ_START) {
    out->status = GTAVI_STATUS_PENDING;
    return;
  }
  switch (c->state) {
    case GTAVI_COURSE_RUNNING:
      out->status = GTAVI_STATUS_PENDING;
      out->count = c->done;
      out->total = c->def.count;
      out->cancel_verb = "Stop";
      break;
    case GTAVI_COURSE_COMPLETE:
      if (gtavi_recent(m, c->state_tick)) {
        out->status = GTAVI_STATUS_DONE;
        out->text = "Finished";
      }
      break;
    case GTAVI_COURSE_CANCELLED:
      if (gtavi_recent(m, c->state_tick)) {
        out->status = GTAVI_STATUS_CANCELLED;
      }
      break;
    case GTAVI_COURSE_CHANGED:
    case GTAVI_COURSE_TIMED_OUT:
    case GTAVI_COURSE_LEFT:
    case GTAVI_COURSE_NO_POSITION:
    case GTAVI_COURSE_UNAVAILABLE:
      if (gtavi_recent(m, c->state_tick)) {
        out->status = GTAVI_STATUS_FAILED;
        out->text = c->state == GTAVI_COURSE_CHANGED       ? "Character changed"
                    : c->state == GTAVI_COURSE_TIMED_OUT   ? "Out of time"
                    : c->state == GTAVI_COURSE_LEFT        ? "Moved too far at once"
                    : c->state == GTAVI_COURSE_NO_POSITION ? "Position unknown"
                                                           : "Not in this build";
      }
      break;
    default:
      break;
  }
}

GTAVI_SHARED const gtavi_course* gtavi_course_of(const void* user) {
  return &((const gtavi_worker_mem*)user)->course;
}
