// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) RaringM
// Remember Weapon and Return to Remembered Weapon: the worker's side.

#include "menu/core/worker_internal.h"
#include "menu/features/weapons/weapons.h"

// --- Weapons > Return to Remembered Weapon (weapons.h GTAVI_WRET_*). ---

static int gtavi_wret_natives(const gtavi_worker_mem* m) {
  return GTAVI_NAT(m, GET_PED_CURRENT_WEAPON_GUID) && GTAVI_NAT(m, CAN_PED_EQUIP_WEAPON_GUID) &&
         GTAVI_NAT(m, SET_CURRENT_PED_WEAPON_BY_GUID) && GTAVI_NAT(m, GET_CURRENT_PED_WEAPON);
}

// The selected item's GUID into g (zeroed first). 1 when the game reported one.
static int gtavi_wret_read(gtavi_worker_mem* m, const uint64_t h[2], uint32_t g[4]) {
  gtavi_zero_u32(g, 4);
  return gtavi_ret_bool(
             GTAVI_ECALL1(m, GET_PED_CURRENT_WEAPON_GUID, h, GTAVI_PLAIN, gtavi_ptr_cell(g))) &&
         (g[0] | g[1] | g[2] | g[3]);
}

static int gtavi_wret_same(const uint32_t a[4], const uint32_t b[4]) {
  return a[0] == b[0] && a[1] == b[1] && a[2] == b[2] && a[3] == b[3];
}

static void gtavi_wret_end(gtavi_worker_mem* m, int32_t row, int32_t r) {
  m->wret_frames = 0;
  m->wret_result = r;
  m->wret_last = row;
  m->wret_tick = m->tick_count;
}

void gtavi_weapon_remember_request(void* user) {
  gtavi_worker_mem* m = (gtavi_worker_mem*)user;
  if (m && !m->release_all && !m->wret_frames) {
    m->wret_req = GTAVI_WRET_REQ_REMEMBER;
  }
}

void gtavi_weapon_return_request(void* user) {
  gtavi_worker_mem* m = (gtavi_worker_mem*)user;
  if (m && !m->release_all && !m->wret_frames) {
    m->wret_req = GTAVI_WRET_REQ_RETURN;
  }
}

uint64_t gtavi_weapon_remembered(void* user, int32_t* held) {
  const gtavi_worker_mem* m = (const gtavi_worker_mem*)user;
  const int v = m && m->wret_valid;
  if (held) {
    *held = v;
  }
  return v ? m->wret_spec : 0;
}

const char* gtavi_weapon_return_unavailable(void* user) {
  const gtavi_worker_mem* m = (const gtavi_worker_mem*)user;
  if (!m || !gtavi_wret_natives(m)) {
    return "Not in this build";
  }
  return m->wret_valid ? 0 : "Remember a weapon first";
}

GTAVI_SHARED gtavi_job_phase gtavi_weapon_return_job_state(const gtavi_worker_mem* m) {
  if (m->wret_frames) {
    return GTAVI_JOB_RUNNING;
  }
  return m->wret_req ? GTAVI_JOB_WAITING : GTAVI_JOB_IDLE;
}

GTAVI_SHARED void gtavi_weapon_return_job_stop(gtavi_worker_mem* m) {
  if (!m->release_all && m->wret_req) {
    gtavi_wret_end(m, (int32_t)m->wret_req, GTAVI_WRET_R_STOPPED);
    m->wret_req = 0;
  }
  // If the select was already sent, its ordinary readback can still confirm it.
}

GTAVI_SHARED void gtavi_worker_weapon_return(gtavi_worker_mem* m) {
  if (m->release_all) {
    m->wret_req = 0;
    if (m->wret_frames) {
      gtavi_wret_end(m, GTAVI_WRET_REQ_RETURN, GTAVI_WRET_R_STOPPED);
    }
    m->wret_valid = 0;
    return;
  }
  const uint32_t req = m->wret_req;
  m->wret_req = 0;
  if (!req && !m->wret_frames && !m->wret_valid) {
    return;  // nothing to do: no reads
  }
  uint64_t h[2];
  const uint64_t ped = gtavi_player_ped_ptr(m);
  const int ready = gtavi_wret_natives(m) && ped && gtavi_player_handle(m, h);
  // A remembered item belongs to the ped it was read on (a switch or a new ped forgets it).
  if (m->wret_valid && ready &&
      (ped != m->wret_ped || h[0] != m->wret_h[0] || h[1] != m->wret_h[1])) {
    m->wret_valid = 0;
    if (m->wret_frames || req == GTAVI_WRET_REQ_RETURN) {
      gtavi_wret_end(m, GTAVI_WRET_REQ_RETURN, GTAVI_WRET_R_CHARACTER);
      return;
    }
  }
  if (m->wret_frames) {
    uint32_t g[4];
    if (ready && gtavi_wret_read(m, h, g) && gtavi_wret_same(g, m->wret_guid)) {
      gtavi_wret_end(m, GTAVI_WRET_REQ_RETURN, GTAVI_WRET_R_RETURNED);
    } else if (--m->wret_frames == 0) {
      gtavi_wret_end(m, GTAVI_WRET_REQ_RETURN, GTAVI_WRET_R_UNCONFIRMED);
    }
    return;
  }
  if (!req) {
    return;
  }
  if (!ready) {
    gtavi_wret_end(m, (int32_t)req, GTAVI_WRET_R_UNAVAILABLE);
    return;
  }
  uint32_t g[4];
  const int have = gtavi_wret_read(m, h, g);
  if (req == GTAVI_WRET_REQ_REMEMBER) {
    if (!have) {
      gtavi_wret_end(m, (int32_t)req, GTAVI_WRET_R_EMPTY_HAND);  // the old one stays remembered
      return;
    }
    uint64_t spec = 0;
    m->wret_spec = gtavi_ret_bool(GTAVI_ECALL3(m, GET_CURRENT_PED_WEAPON, h, GTAVI_PLAIN,
                                               gtavi_ptr_cell(&spec), 0u, 0u))
                       ? (spec & 0xffffffffu)
                       : 0;
    for (int i = 0; i < 4; ++i) {
      m->wret_guid[i] = g[i];
    }
    m->wret_ped = ped;
    m->wret_h[0] = h[0];
    m->wret_h[1] = h[1];
    m->wret_valid = 1;
    gtavi_wret_end(m, (int32_t)req, GTAVI_WRET_R_REMEMBERED);
    return;
  }
  if (!m->wret_valid) {
    gtavi_wret_end(m, (int32_t)req, GTAVI_WRET_R_NOTHING);
    return;
  }
  if (have && gtavi_wret_same(g, m->wret_guid)) {
    gtavi_wret_end(m, (int32_t)req, GTAVI_WRET_R_ALREADY);
    return;
  }
  if (!gtavi_ret_bool(GTAVI_ECALL1(m, CAN_PED_EQUIP_WEAPON_GUID, h, GTAVI_PLAIN,
                                   gtavi_ptr_cell(m->wret_guid)))) {
    gtavi_wret_end(m, (int32_t)req, GTAVI_WRET_R_GONE);
    return;
  }
  // BY_GUID(ped, &guid, 0, 0, 0, 0, 4): the stock form (coastguardcargoship 061c1c), 8 cells.
  uint64_t* const a = m->world_call.args;
  a[0] = h[0];
  a[1] = h[1];
  a[2] = gtavi_ptr_cell(m->wret_guid);
  a[3] = 0;
  a[4] = 0;
  a[5] = 0;
  a[6] = 0;
  a[7] = 4;
  gtavi_invoke(m, GTAVI_N_SET_CURRENT_PED_WEAPON_BY_GUID, 8, GTAVI_PLAIN);
  m->wret_selects++;
  m->wret_frames = GTAVI_WRET_VERIFY_FRAMES;
  m->wret_result = GTAVI_WRET_R_PENDING;
  m->wret_last = GTAVI_WRET_REQ_RETURN;
}

void gtavi_weapon_return_op(void* user, int32_t row, gtavi_op_state* out) {
  const gtavi_worker_mem* m = (const gtavi_worker_mem*)user;
  gtavi_op_clear(out);
  if (!m) {
    return;
  }
  if (m->wret_req == (uint32_t)row) {
    out->status = GTAVI_STATUS_PENDING;
    return;
  }
  const int32_t r = m->wret_result;
  if (m->wret_last != row || r == GTAVI_WRET_R_NONE ||
      (r != GTAVI_WRET_R_PENDING && !gtavi_recent(m, m->wret_tick))) {
    return;
  }
  static const struct {
    int32_t status;
    const char* text;
  } k[] = {
      {GTAVI_STATUS_NONE, 0},
      {GTAVI_STATUS_PENDING, "Switching back"},
      {GTAVI_STATUS_DONE, "Remembered"},
      {GTAVI_STATUS_DONE, "Back to the remembered weapon"},
      {GTAVI_STATUS_DONE, "Already holding it"},
      {GTAVI_STATUS_FAILED, "No weapon selected"},
      {GTAVI_STATUS_FAILED, "Remember a weapon first"},
      {GTAVI_STATUS_FAILED, "That weapon is not available now"},
      {GTAVI_STATUS_FAILED, "The switch did not show"},
      {GTAVI_STATUS_CANCELLED, "Character changed"},
      {GTAVI_STATUS_FAILED, "Not available right now"},
      {GTAVI_STATUS_CANCELLED, "Stopped"},
  };
  _Static_assert(sizeof(k) / sizeof(k[0]) == GTAVI_WRET_R_STOPPED + 1, "a state per result");
  if (r >= 0 && r <= GTAVI_WRET_R_STOPPED) {
    out->status = k[r].status;
    out->text = k[r].text;
  }
}
