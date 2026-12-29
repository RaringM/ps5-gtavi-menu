// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) RaringM
// Loading a vehicle's or person's model before it is created. The worker has one request at a time.

#include "menu/core/worker_internal.h"

// --- Request and release are pinned to the home script (game.h). ---

GTAVI_SHARED int gtavi_model_query(gtavi_worker_mem* m, uint64_t fn, uint64_t model) {
  m->world_call.args[0] = model;
  gtavi_world_call(m, fn, 1);
  return (m->world_call.ret[0] & 0xff) ? 1 : 0;
}

int32_t gtavi_stream_begin(gtavi_worker_mem* m, uint64_t model, int32_t kind) {
  if (!GTAVI_NAT(m, REQUEST_MODEL) || !GTAVI_NAT(m, IS_MODEL_LOADED) ||
      !GTAVI_NAT(m, RELEASE_MODEL) || !GTAVI_NAT(m, IS_MODEL_IN_CDIMAGE)) {
    return m->stream_result = GTAVI_STREAM_R_UNAVAILABLE;
  }
  if (m->stream_state != GTAVI_STREAM_IDLE) {
    return GTAVI_STREAM_R_BUSY;  // the outstanding request keeps its own result
  }
  if (!model || !gtavi_model_query(m, GTAVI_NAT(m, IS_MODEL_IN_CDIMAGE), model) ||
      (kind == GTAVI_STREAM_KIND_VEHICLE &&
       (!GTAVI_NAT(m, IS_MODEL_A_VEHICLE) ||
        !gtavi_model_query(m, GTAVI_NAT(m, IS_MODEL_A_VEHICLE), model)))) {
    return m->stream_result = GTAVI_STREAM_R_INVALID;
  }
  m->world_call.args[0] = model;
  m->world_call.args[1] = 0;
  gtavi_world_call_pinned(m, GTAVI_NAT(m, REQUEST_MODEL), 2);
  m->stream_requests++;
  m->stream_model = model;
  m->stream_state = GTAVI_STREAM_LOADING;
  m->stream_frames = 0;
  return m->stream_result = GTAVI_STREAM_R_NONE;
}

int32_t gtavi_stream_poll(gtavi_worker_mem* m) {
  if (m->stream_state == GTAVI_STREAM_LOADING) {
    if (gtavi_model_query(m, GTAVI_NAT(m, IS_MODEL_LOADED), m->stream_model)) {
      m->stream_state = GTAVI_STREAM_READY;
      m->stream_result = GTAVI_STREAM_R_LOADED;
    } else if (++m->stream_frames >= GTAVI_STREAM_TIMEOUT_FRAMES) {
      gtavi_stream_release(m);
      m->stream_result = GTAVI_STREAM_R_TIMEOUT;
    }
  }
  return m->stream_state;
}

void gtavi_stream_release(gtavi_worker_mem* m) {
  if (m->stream_state == GTAVI_STREAM_IDLE) {
    return;
  }
  m->world_call.args[0] = m->stream_model;
  gtavi_world_call_pinned(m, GTAVI_NAT(m, RELEASE_MODEL), 1);
  m->stream_releases++;
  m->stream_model = 0;
  m->stream_state = GTAVI_STREAM_IDLE;
}
