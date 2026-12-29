// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) RaringM
// Character Studio: what the tick, Turn Off All and retirement ask of its jobs, and whom
// the running animation is for.

#include "menu/core/worker_internal.h"
#include "menu/features/people/people.h"
#include "menu/features/studio/studio.h"

uint32_t gtavi_anim_target(const void* user) {
  const gtavi_worker_mem* m = (const gtavi_worker_mem*)user;
  return (m && m->anim_state != GTAVI_ANIM_IDLE) ? m->anim_target : 0u;
}

GTAVI_SHARED gtavi_job_phase gtavi_studio_job_state(const gtavi_worker_mem* m) {
  if (m->cs_ap_state > GTAVI_CS_AP_REQUESTED || m->cs_wr_phase == GTAVI_CS_WEAR_JOB) {
    return GTAVI_JOB_RUNNING;
  }
  return m->cs_ap_state == GTAVI_CS_AP_REQUESTED || m->cs_wr_phase == GTAVI_CS_WEAR_START
             ? GTAVI_JOB_WAITING
             : GTAVI_JOB_IDLE;
}

GTAVI_SHARED void gtavi_studio_release(gtavi_worker_mem* m) {
  if (m->cs_apply_on) {
    m->cs_off_request |= GTAVI_CS_RELEASE_LOOK;
  }
}

GTAVI_SHARED void gtavi_studio_job_stop(gtavi_worker_mem* m) {
  if (m->cs_apply_on) {
    m->cs_off_request |= GTAVI_CS_STOP_JOB;
  }
  if (!m->release_all) {
    m->cs_apply_auto = 0;
    m->cs_auto = 0;
    m->csw_req = 0;
  }
}
