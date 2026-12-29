// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) RaringM
// Worker unit, Vehicle > Mod Shop, builds (PPSA38500 01.002.001): Saved Builds' requests (what a
// save takes from the car and how it is kept, delete and rename), Spawn This Build's steps, the
// factory preset comparison and the parts page's requests for one part. Contracts in mod_shop.h
// (GTAVI_BS_*, GTAVI_SB_*); the state is in gtavi_worker_mem. A build is put on a car by
// mod_shop_batch.c.

#include "menu/core/worker_internal.h"

#include "generated/catalog_factory.h"
#include "generated/catalog_paint.h"
#include "generated/catalog_vehicles.h"
#include "menu/features/mod_shop/mod_shop.h"
#include "menu/features/mod_shop/mod_shop_parts_unlisted.h"
#include "menu/features/spawning/spawning.h"
#include "menu/features/vehicle/vehicle.h"

// The factory presets, the vehicle catalog and the paint tokens bind weakly, as in
// mod_shop_paint.c.
#pragma weak gtavi_vehicle_entries
#pragma weak gtavi_factory_presets
#pragma weak gtavi_factory_tokens
#pragma weak gtavi_paint_tokens

// --- Spawn This Build: spawn (seated) -> read the parts -> the token-keyed apply on that car. ---

const char* gtavi_build_spawn_unavailable(void* user, int32_t build_index) {
  const gtavi_worker_mem* m = (const gtavi_worker_mem*)user;
  if (!m || !gtavi_vp_bound(m)) {
    return "Not in this build";
  }
  if (build_index < 0 || (uint32_t)build_index >= m->prefs.build_count ||
      (uint32_t)build_index >= GTAVI_PREFS_BUILDS || !m->prefs.builds[build_index].model) {
    return "No such build";
  }
  if (gtavi_prefs_build_incomplete(&m->prefs.builds[build_index])) {
    return GTAVI_BUILD_INCOMPLETE_TEXT;
  }
  if (m->bs_state != GTAVI_BS_IDLE) {
    return "A build is being spawned";
  }
  if (m->vpb_active) {
    return "Another build is being applied";
  }
  return gtavi_spawn_unavailable(m);
}

// Two scratch buffers in the blob's own data, because the game thread's stack is not ours to fill.
//
// gtavi_bs_cat and gtavi_bs_tok: Spawn This Build's copy of the build's parts, written when the
// spawn starts and read when it applies them. One spawn-build at a time.
//
// gtavi_choice_scratch: a list of build choices that a single call fills and uses up: Apply, Spawn
// This Build's apply, or the Saved Builds capture. None of them runs inside another. A capture can
// hold more than a build: every slot, then the recorded categories the car's lists do not name.
static gtavi_vparts_choice gtavi_choice_scratch[2u * GTAVI_VPARTS_MAX_SLOTS];
static uint32_t gtavi_bs_cat[GTAVI_PREFS_BUILD_PARTS];
static uint32_t gtavi_bs_tok[GTAVI_PREFS_BUILD_PARTS];  // 0 = nothing fitted (EMPTY)

int gtavi_build_apply(void* user, int32_t build_index) {
  gtavi_worker_mem* m = (gtavi_worker_mem*)user;
  if (!m || build_index < 0 || (uint32_t)build_index >= m->prefs.build_count) {
    return 0;
  }
  const gtavi_saved_build* b = &m->prefs.builds[build_index];
  gtavi_vparts_choice* const list = gtavi_choice_scratch;  // copied by gtavi_vparts_apply
  if (gtavi_prefs_build_incomplete(b)) {
    return 0;  // its parts would be put on as if they were all of them
  }
  // Every build part, in build order, never filtered: the card's What Happened page reads outcome i
  // as build part i (mod_shop_pages_builds.c, bld_put_report).
  int n = 0;
  for (; (uint32_t)n < b->part_count && n < (int)GTAVI_PREFS_BUILD_PARTS; ++n) {
    const uint32_t token = gtavi_prefs_build_token(&m->prefs, b, (uint32_t)n);
    list[n].cat_hash = gtavi_prefs_build_cat(&m->prefs, b, (uint32_t)n);
    list[n].token = token;
    list[n].kind = token == GTAVI_PREFS_TOKEN_EMPTY ? GTAVI_VPARTS_EMPTY : GTAVI_VPARTS_FIT;
  }
  int32_t paint[2];
  for (int z = 0; z < 2; ++z) {
    const int32_t c = b->paint[z];
    paint[z] = c >= 0 && c < GTAVI_PAINT_COLOUR_COUNT ? c : -1;
  }
  if (!gtavi_vparts_apply(m, list, n, paint)) {
    return 0;
  }
  gtavi_vparts_apply_model(m, b->model);
  return 1;
}

int gtavi_build_spawn(void* user, int32_t build_index) {
  gtavi_worker_mem* m = (gtavi_worker_mem*)user;
  if (!m || m->release_all || gtavi_build_spawn_unavailable(m, build_index)) {
    return 0;
  }
  const gtavi_saved_build* b = &m->prefs.builds[build_index];
  if (!gtavi_spawn_vehicle_entry(m, b->model, 0, 0)) {
    return 0;
  }
  m->spawn_for_build = 1;
  m->bs_model = b->model;
  m->bs_paint[0] = b->paint[0];
  m->bs_paint[1] = b->paint[1];
  // Through the build accessors only (the parts' storage is the prefs schema's business).
  m->bs_n = b->part_count <= GTAVI_PREFS_BUILD_PARTS ? b->part_count : GTAVI_PREFS_BUILD_PARTS;
  for (uint32_t i = 0; i < m->bs_n; ++i) {
    const uint32_t tok = gtavi_prefs_build_token(&m->prefs, b, i);
    gtavi_bs_cat[i] = gtavi_prefs_build_cat(&m->prefs, b, i);
    gtavi_bs_tok[i] = tok == GTAVI_PREFS_TOKEN_EMPTY ? 0u : tok;
  }
  m->bs_veh[0] = 0;
  m->bs_veh[1] = 0;
  m->bs_wait = 0;
  m->bs_result = 0;
  m->bs_spawn_result = 0;
  m->bs_why = GTAVI_BS_W_NONE;
  m->bs_req_tick = m->tick_count ? m->tick_count : 1u;
  m->bs_state = GTAVI_BS_SPAWN;
  return 1;
}

static void gtavi_bs_finish(gtavi_worker_mem* m, int32_t r) {
  if (r == GTAVI_BS_R_PARTIAL && m->bs_state != GTAVI_BS_APPLY) {
    r = GTAVI_BS_R_NOT_APPLIED;
  }
  m->bs_state = GTAVI_BS_IDLE;
  m->bs_result = r;
  m->bs_result_tick = m->tick_count ? m->tick_count : 1u;
  if (r == GTAVI_BS_R_SPAWNED_STOPPED) {
    gtavi_worker_toast(m, GTAVI_TOAST_WARN, "Spawned; the build was not applied");
  } else if (r == GTAVI_BS_R_NOT_APPLIED) {
    gtavi_worker_toast(
        m, GTAVI_TOAST_WARN,
        m->bs_why == GTAVI_BS_W_NOT_IN_IT
            ? (gtavi_spawn_is_ours(m, m->bs_veh)
                   ? "Not seated in the spawned car; get in it, then Apply"
                   : "Spawned car is gone; build not applied")
        : m->bs_why == GTAVI_BS_W_UNREAD  ? "Spawned; couldn't read parts. Apply when ready"
        : m->bs_why == GTAVI_BS_W_TIMEOUT ? "Spawned; timed out. Apply from the driver's seat"
                                          : "Spawned; the build was not applied");
  }
  // DONE and a batch's PARTIAL already toasted through the apply's own summary.
}

GTAVI_SHARED gtavi_job_phase gtavi_build_spawn_job_state(const gtavi_worker_mem* m) {
  if (m->bs_state == GTAVI_BS_IDLE) {
    return GTAVI_JOB_IDLE;
  }
  return m->bs_state == GTAVI_BS_SPAWN && m->spawn_request ? GTAVI_JOB_WAITING : GTAVI_JOB_RUNNING;
}

GTAVI_SHARED void gtavi_build_spawn_job_stop(gtavi_worker_mem* m) {
  if (m->release_all) {
    return;  // existing retirement runs this after the spawner and parts worker
  }
  if (m->bs_state == GTAVI_BS_WALK) {
    gtavi_bs_finish(m, GTAVI_BS_R_SPAWNED_STOPPED);
  } else if (m->bs_state == GTAVI_BS_SPAWN) {
    if (m->spawn_state == GTAVI_SPAWN_FIND_STOPPED) {
      m->bs_state = GTAVI_BS_STOP_SPAWN;
    } else if (m->spawn_result == GTAVI_SPAWN_R_DONE && m->spawn_result_tick >= m->bs_req_tick) {
      gtavi_bs_finish(m, GTAVI_BS_R_SPAWNED_STOPPED);
    } else {
      gtavi_bs_finish(m, GTAVI_BS_R_CANCELLED);
    }
  }
  // APPLY already observes Turn Off All at the parts dispatcher.
}

GTAVI_SHARED void gtavi_worker_build_spawn(gtavi_worker_mem* m) {
  if (m->bs_state == GTAVI_BS_IDLE) {
    return;
  }
  if (m->bs_state == GTAVI_BS_STOP_SPAWN) {
    if (m->release_all) {
      gtavi_bs_finish(m, GTAVI_BS_R_CANCELLED);
    } else if (!gtavi_spawn_busy(m)) {
      m->bs_spawn_result = m->spawn_result;
      gtavi_bs_finish(m, m->bs_spawn_result == GTAVI_SPAWN_R_OPTIONS_STOPPED
                             ? GTAVI_BS_R_SPAWNED_STOPPED
                             : GTAVI_BS_R_FAILED);
    }
    return;
  }
  if (m->bs_state == GTAVI_BS_SPAWN) {
    if (m->release_all) {
      gtavi_bs_finish(m, GTAVI_BS_R_CANCELLED);
      return;
    }
    if (m->spawn_request || m->spawn_state != GTAVI_SPAWN_IDLE ||
        m->spawn_result_tick < m->bs_req_tick) {
      return;  // still spawning
    }
    m->bs_spawn_result = m->spawn_result;
    if (m->spawn_result != GTAVI_SPAWN_R_DONE) {
      gtavi_bs_finish(m, GTAVI_BS_R_FAILED);
      return;
    }
    m->bs_veh[0] = m->spawn_handle[0];
    m->bs_veh[1] = m->spawn_handle[1];
    m->bs_wait = 0;
    m->bs_state = GTAVI_BS_WALK;
    return;
  }
  if (m->release_all) {
    gtavi_bs_finish(m, GTAVI_BS_R_PARTIAL);  // spawned; what landed stays
    return;
  }
  if (m->bs_state == GTAVI_BS_WALK) {
    if (m->cur_veh_known && !gtavi_same_veh(m->cur_veh, m->bs_veh)) {
      if (++m->bs_wait > GTAVI_SPAWN_PAINT_WAIT_FRAMES) {
        m->bs_why = GTAVI_BS_W_NOT_IN_IT;
        gtavi_bs_finish(m, GTAVI_BS_R_PARTIAL);  // not driving the new car: never applied elsewhere
      }
      return;
    }
    m->vp_want = 1;  // the walk on the new car (it runs while the menu is open)
    if (m->vp_state == GTAVI_VP_FAILED && gtavi_same_veh(m->vp_veh, m->bs_veh)) {
      m->bs_why = GTAVI_BS_W_UNREAD;
      gtavi_bs_finish(m, GTAVI_BS_R_PARTIAL);
      return;
    }
    if (m->vp_state == GTAVI_VP_READY && gtavi_same_veh(m->vp_veh, m->bs_veh)) {
      gtavi_vparts_choice* const list = gtavi_choice_scratch;  // copied by gtavi_vparts_apply
      // Every build part, in build order, never filtered: the card's What Happened page reads
      // outcome i as build part i (mod_shop_pages_builds.c, gtavi_vparts_apply_outcome).
      for (uint32_t i = 0; i < m->bs_n; ++i) {
        list[i].cat_hash = gtavi_bs_cat[i];
        list[i].token = gtavi_bs_tok[i];
        list[i].kind = gtavi_bs_tok[i] ? GTAVI_VPARTS_FIT : GTAVI_VPARTS_EMPTY;
      }
      if (gtavi_vparts_apply(m, list, (int)m->bs_n, m->bs_paint)) {
        gtavi_vparts_apply_model(m, m->bs_model);
        m->bs_state = GTAVI_BS_APPLY;
        return;
      }
    }
    if (++m->bs_wait > GTAVI_BS_WALK_TICKS) {
      m->bs_why = GTAVI_BS_W_TIMEOUT;
      gtavi_bs_finish(m, GTAVI_BS_R_PARTIAL);  // the parts were never read (menu closed?)
    }
    return;
  }
  if (!m->vpb_active) {  // GTAVI_BS_APPLY: the batch has finished
    gtavi_bs_finish(m, m->vpb_result == GTAVI_VPB_DONE ? GTAVI_BS_R_DONE : GTAVI_BS_R_PARTIAL);
  }
}

// --- Factory presets: read-only comparison with the car's parts. ---

static const gtavi_factory_preset* gtavi_factory_nth(uint64_t model, int n) {
  const gtavi_factory_preset* const presets = gtavi_factory_presets;
  if (!presets || !model || n < 0) {
    return 0;
  }
  int k = 0;
  for (uint32_t i = 0; i < GTAVI_FACTORY_COUNT; ++i) {
    if (presets[i].model == model && k++ == n) {
      return &presets[i];
    }
  }
  return 0;
}

int gtavi_factory_count(void* user, uint64_t model) {
  (void)user;
  int n = 0;
  while (gtavi_factory_nth(model, n)) {
    ++n;
  }
  return n;
}

int gtavi_factory_compare(void* user, uint64_t model, int n, gtavi_factory_cmp* out) {
  gtavi_worker_mem* m = (gtavi_worker_mem*)user;
  const gtavi_factory_preset* p = gtavi_factory_nth(model, n);
  const uint32_t* const tokens = gtavi_factory_tokens;
  if (!m || !out || !p || !tokens || m->vp_state != GTAVI_VP_READY ||
      !gtavi_same_veh(m->vp_veh, m->cur_veh) ||
      m->vp_model != model ||  // vp_model is the 64-bit id

      (uint32_t)p->first + p->count > GTAVI_FACTORY_TOKENS) {
    return 0;
  }
  // The parts state: the list, the last result and the last capture pass (each can change marks).
  const uint32_t state = (m->vp_gen * 2654435761u) ^ m->vp_result_tick ^ (m->vp_rf_tick << 7) ^
                         ((uint32_t)n << 29) ^ 1u;
  const uint32_t slot = (uint32_t)n & 1u;
  if (!state || m->fc_state[slot] != state) {
    uint32_t c[4] = {0, 0, 0, 0};
    for (uint32_t j = 0; j < p->count; ++j) {
      const uint32_t t = tokens[p->first + j];
      for (uint32_t i = 0; i < m->vp_n; ++i) {
        if (m->vp_tok[i] == t) {
          const int32_t read = m->vp_cat_read[m->vp_tcat[i]];
          c[0]++;
          c[read == -1 ? 3 : ((uint32_t)read == t ? 1 : 2)]++;
          break;
        }
      }
    }
    for (int k = 0; k < 4; ++k) {
      m->fc_counts[slot][k] = c[k];
    }
    m->fc_state[slot] = state;
  }
  out->key = p->key;
  out->tokens = p->count;
  out->listed = m->fc_counts[slot][0];
  out->matching = m->fc_counts[slot][1];
  out->differing = m->fc_counts[slot][2];
  out->unknown = m->fc_counts[slot][3];
  return 1;
}

// User requests wait for a running saved-build apply (it owns the one change).
int gtavi_vparts_install(void* user, int slot, int index) {
  gtavi_worker_mem* m = (gtavi_worker_mem*)user;
  return m && !m->vpb_active && gtavi_vp_post(m, GTAVI_VP_REQ_INSTALL, slot, index);
}

int gtavi_vparts_restore(void* user, int slot) {
  gtavi_worker_mem* m = (gtavi_worker_mem*)user;
  return m && !m->vpb_active && gtavi_vp_post(m, GTAVI_VP_REQ_RESTORE, slot, 0);
}

int gtavi_vparts_remove(void* user, int slot) {
  gtavi_worker_mem* m = (gtavi_worker_mem*)user;
  return m && m->vp_remove_enabled && !m->vpb_active &&
         gtavi_vp_post(m, GTAVI_VP_REQ_REMOVE, slot, 0);
}

void gtavi_vparts_op(void* user, int slot, gtavi_op_state* out) {
  const gtavi_worker_mem* m = (const gtavi_worker_mem*)user;
  if (!m || !out) {
    return;
  }
  if (slot < 0) {
    if (m->vp_state >= GTAVI_VP_RECIPE && m->vp_state <= GTAVI_VP_READBACK) {
      out->status = GTAVI_STATUS_LOADING;
      out->progress = -1;
      // The walk pauses when the list closes, unless a row on the wheel reads the parts. Busy
      // text takes precedence over a lock, so keep the lock visible when the player cannot
      // resume the walk.
      if (m->core.state.wheel && !m->core.state.open && m->vp_prev_open != 2 && !m->release_all &&
          gtavi_same_veh(m->vp_veh, m->cur_veh) && !gtavi_vparts_unavailable(user)) {
        out->text = "Reopen the menu to finish reading parts";
      }
    } else if (m->vp_state == GTAVI_VP_FAILED) {
      out->status = GTAVI_STATUS_FAILED;
      out->text = gtavi_vp_fail_text(m->vp_fail);
    }
    return;
  }
  if ((m->vp_req != GTAVI_VP_REQ_NONE && m->vp_req_slot == slot) ||
      (m->vp_op_verify && m->vp_op_slot == slot) ||
      (m->livery_fix_enabled && !m->vpb_active && m->vp_op_slot == slot &&
       (m->vp_lv_state == GTAVI_VP_LV_AFTER || m->vp_lv_state == GTAVI_VP_LV_AGAIN)) ||
      (m->vp_lv_chain_slot == slot &&
       (m->vp_lv_chain == GTAVI_VP_LV_CHAIN_WAIT || m->vp_lv_chain == GTAVI_VP_LV_CHAIN_RUNNING))) {
    out->status = GTAVI_STATUS_PENDING;  // a livery restore: the part, then the paint it took
    return;
  }
  if (m->vp_op_slot != slot || m->vp_result == GTAVI_VP_R_NONE || m->vp_result_gen != m->vp_gen ||
      !gtavi_recent(m, m->vp_result_tick)) {
    return;
  }
  const int32_t r = m->vp_result;
  // Already satisfied (NOTHING: the slot is as found) is a neutral success, not a failure.
  out->status = (r == GTAVI_VP_R_DONE || r == GTAVI_VP_R_NOTHING) ? GTAVI_STATUS_DONE
                : r == GTAVI_VP_R_CANCELLED                       ? GTAVI_STATUS_CANCELLED
                                                                  : GTAVI_STATUS_FAILED;
  out->text = gtavi_vp_why(r);
  if (m->vp_lv_chain_slot == slot && m->vp_lv_chain == GTAVI_VP_LV_CHAIN_FAILED &&
      out->status == GTAVI_STATUS_DONE) {
    out->status = GTAVI_STATUS_FAILED;
    out->text = "Part back; the paint it changed is not";
  }
}

// --- Saved builds. The page is mod_shop_pages_builds.c. The worker is the prefs block's only
// writer, so it serves the page's save and delete requests here; apply is the parts worker's
// gtavi_vparts_apply.

static int sb_livery_restoring(const gtavi_worker_mem* m) {
  return m->livery_fix_enabled &&
         (m->vp_lv_chain == GTAVI_VP_LV_CHAIN_WAIT || m->vp_lv_chain == GTAVI_VP_LV_CHAIN_RUNNING);
}

int gtavi_build_save(void* user) {
  gtavi_worker_mem* m = (gtavi_worker_mem*)user;
  if (!m || m->release_all || m->sb_save_request || m->prefs.build_count >= GTAVI_PREFS_BUILDS) {
    return 0;
  }
  // Even a recent pass may predate this press or contain a failed read.
  m->vp_rf_active = 0;
  m->vp_rf_tick = 0;
  m->sb_save_request = 1;
  m->sb_save_livery = sb_livery_restoring(m);
  m->sb_save_veh[0] = m->cur_veh[0];
  m->sb_save_veh[1] = m->cur_veh[1];
  m->sb_save_generation = m->sb_driver_generation;
  m->sb_save_car = gtavi_paint_car_generation(m);
  m->sb_save_model = gtavi_same_veh(m->sb_model_veh, m->cur_veh) ? m->sb_model : 0;
  m->sb_save_ticks = 0;
  m->sb_unread = 0;
  m->sb_result = GTAVI_SB_R_NONE;
  return 1;
}

// The writer knows which copy was deleted. Move live references with their records, but
// invalidate remembered actions by slot on next open, after Back has written its memo.
_Static_assert(GTAVI_PREFS_BUILDS <= 32, "one focus bit per saved build");
static uint32_t s_build_shifted;
static int32_t s_build_refs[GTAVI_SB_REFS];  // index + 1, zero when unbound
GTAVI_SHARED void gtavi_build_bind(unsigned ref, int32_t index) {
  s_build_refs[ref] = index + 1;
}
GTAVI_SHARED int32_t gtavi_build_index(unsigned ref) {
  return s_build_refs[ref] - 1;
}
GTAVI_SHARED int gtavi_build_take_shift(uint32_t index) {
  const uint32_t bit = 1u << index;
  const int shifted = (s_build_shifted & bit) != 0;
  s_build_shifted &= ~bit;
  return shifted;
}

int gtavi_build_delete(void* user, int32_t index) {
  gtavi_worker_mem* m = (gtavi_worker_mem*)user;
  if (!m || m->release_all || index < 0 || (uint32_t)index >= m->prefs.build_count ||
      m->sb_delete_request || m->sb_rename_request) {
    return 0;
  }
  m->sb_delete_request = index + 1;
  return 1;
}

int gtavi_build_rename(void* user, int32_t index, const char* text) {
  gtavi_worker_mem* m = (gtavi_worker_mem*)user;
  if (!m || m->release_all || index < 0 || (uint32_t)index >= m->prefs.build_count || !text ||
      m->sb_save_request || m->sb_delete_request || m->sb_rename_request) {
    return 0;
  }
  if (gtavi_prefs_name_copy(m->sb_rename_text, text) == 0) {
    return 0;
  }
  m->sb_rename_request = index + 1;
  return 1;
}
GTAVI_SHARED int gtavi_build_waiting(const void* user, uint32_t which) {
  const gtavi_worker_mem* m = (const gtavi_worker_mem*)user;
  return ((which & GTAVI_SB_WAIT_SAVE) && m->sb_save_request) ||
         ((which & GTAVI_SB_WAIT_DELETE) && m->sb_delete_request) ||
         ((which & GTAVI_SB_WAIT_RENAME) && m->sb_rename_request);
}
GTAVI_SHARED int32_t gtavi_build_result(const void* user) {
  return ((const gtavi_worker_mem*)user)->sb_result;
}
GTAVI_SHARED uint32_t gtavi_build_result_tick(const void* user) {
  return ((const gtavi_worker_mem*)user)->sb_result_tick;
}
GTAVI_SHARED int32_t gtavi_build_result_index(const void* user, int renamed) {
  const gtavi_worker_mem* m = (const gtavi_worker_mem*)user;
  return renamed ? m->sb_rename_index : m->sb_result_index;
}
GTAVI_SHARED int32_t gtavi_build_unread(const void* user) {
  return ((const gtavi_worker_mem*)user)->sb_unread;
}
GTAVI_SHARED uint32_t gtavi_build_room(const void* user) {
  return ((const gtavi_worker_mem*)user)->sb_room;
}
GTAVI_SHARED const char* gtavi_build_reason(const void* user) {
  return ((const gtavi_worker_mem*)user)->sb_reason;
}

static void gtavi_sb_report(gtavi_worker_mem* m, int32_t r) {
  m->sb_save_request = 0;
  m->sb_save_livery = 0;
  m->sb_result = r;
  m->sb_result_tick = m->tick_count;
  const int kept = gtavi_prefs_session_change(m, GTAVI_PREFS_FILE_BUILDS);  // said at tick's end
  if (r == GTAVI_SB_R_DELETED && !kept) {
    gtavi_worker_toast(m, GTAVI_TOAST_SUCCESS, "Build deleted");
  } else if (r == GTAVI_SB_R_RENAMED && !kept) {
    gtavi_worker_toast(m, GTAVI_TOAST_SUCCESS, "Build renamed");
  } else if (r == GTAVI_SB_R_UNREAD || r == GTAVI_SB_R_TIMEOUT || r == GTAVI_SB_R_NO_MODEL) {
    gtavi_worker_toast(m, GTAVI_TOAST_ERROR, "The build was not saved");
  }
  // A save's success toast names the build (gtavi_worker_builds); refusals stay on the row.
}

int gtavi_build_save_entries(void* user) {
  gtavi_worker_mem* m = (gtavi_worker_mem*)user;
  gtavi_vparts_coverage cov;
  if (!gtavi_vparts_coverage_get(m, &cov)) {
    return -1;
  }
  uint32_t n = gtavi_vp_unlisted_taken(m);
  for (uint32_t s = 0; s < cov.slots; ++s) {
    n += !gtavi_paint_cat_part(m->vp_cat[m->vp_slot_cat[s]], 0, 0);
  }
  return (int)(n + (gtavi_paint_catalog()
                        ? GTAVI_PAINT_ALL_ZONE_COUNT * (GTAVI_PAINT_PART_FINISH + 1u)
                        : 0u));
}

static int gtavi_sb_name_taken(const gtavi_worker_mem* m, const char* text) {
  for (uint32_t i = 0; i < m->prefs.build_count && i < GTAVI_PREFS_BUILDS; ++i) {
    const char* a = m->prefs.builds[i].name.text;
    int k = 0;
    while (a[k] && a[k] == text[k]) {
      ++k;
    }
    if (a[k] == text[k]) {
      return 1;
    }
  }
  return 0;
}

// Name a new build after its model (there is no keyboard): the game's name for it, else the
// catalog's own label, else "Vehicle"; "Buffalo 2", "Buffalo 3" ... when the name is taken.
static void gtavi_sb_name(gtavi_worker_mem* m, uint64_t model, gtavi_prefs_name* n) {
  const int32_t i = gtavi_sb_model_entry(model);
  const char* text = gtavi_vehicle_model_name(m, model);
  n->kind = GTAVI_PREFS_KIND_VEHICLE;
  n->source = GTAVI_PREFS_SRC_NONE;
  n->hash = 0;
  if (i >= 0 && gtavi_vehicle_entries) {
    n->source = GTAVI_PREFS_SRC_LABEL;
    n->hash = gtavi_vehicle_entries[i].label_hash;  // the game's key for the vehicle's name
  }
  char base[GTAVI_PREFS_NAME_MAX];
  if (gtavi_prefs_name_copy(base, text ? text : "Vehicle") == 0) {
    gtavi_prefs_name_copy(base, "Vehicle");
  }
  int len = 0;
  while (base[len]) {
    ++len;
  }
  if (len > GTAVI_PREFS_NAME_MAX - 3) {
    len = GTAVI_PREFS_NAME_MAX - 3;  // room for " 9"
    while (len > 0 && ((unsigned char)base[len] & 0xc0) == 0x80) {
      --len;  // never split a UTF-8 sequence
    }
  }
  gtavi_prefs_name_copy(n->text, base);
  base[len] = 0;
  for (int k = 2; k <= GTAVI_PREFS_BUILDS + 1 && gtavi_sb_name_taken(m, n->text); ++k) {
    char t[GTAVI_PREFS_NAME_MAX];
    gtavi_writer w;
    gtavi_writer_init(&w, t, (int)sizeof(t));
    gtavi_put(&w, base);
    gtavi_put(&w, " ");
    gtavi_put_uint(&w, (uint32_t)k, 0);
    gtavi_prefs_name_copy(n->text, t);
  }
}

GTAVI_SHARED int32_t gtavi_paint_palette_index(int32_t zone, uint32_t t) {
  if (!t || t == UINT32_MAX) {
    return -1;
  }
  for (int32_t i = 0; i < GTAVI_PAINT_COLOUR_COUNT; ++i) {
    if (gtavi_paint_tokens[zone][i] == t) {
      return i;
    }
  }
  return -1;
}

GTAVI_SHARED int32_t gtavi_paint_current(gtavi_worker_mem* m, const uint64_t veh[2], int32_t zone) {
  return gtavi_paint_palette_index(zone, gtavi_paint_read(m, veh, zone));
}

// The display sample can be older than the press, and the parts walk can outlive both.
// Check the live driver and car before capture and again after the last optional paint read.
static int32_t gtavi_sb_save_target(gtavi_worker_mem* m, int prepare) {
  const gtavi_played_identity* played = &m->played_identity;
  if (!m->sb_save_generation || !played->coherent || played->generation != m->sb_save_generation) {
    return GTAVI_PAINT_R_NO_PLAYER;
  }
  if (!m->sb_save_car || m->sb_save_car != gtavi_paint_car_generation(m) ||
      !gtavi_same_veh(m->cur_veh, m->sb_save_veh)) {
    return GTAVI_PAINT_R_OTHER_VEHICLE;
  }
  uint64_t veh[2], ent = 0;
  const int32_t why = gtavi_custom_target(m, veh, &ent);
  if (why != GTAVI_PAINT_R_NONE) {
    return why;
  }
  if (!gtavi_same_veh(veh, m->sb_save_veh) || ent != m->paint_ctx_ent ||
      *(const uint32_t*)(uintptr_t)(ent + GTAVI_ENTITY_ID_OFFSET) != m->paint_ctx_id) {
    return GTAVI_PAINT_R_OTHER_VEHICLE;
  }
  uint64_t h[2];
  if (!gtavi_player_handle(m, h) || !gtavi_same_veh(h, played->observed.h) ||
      gtavi_player_ped_ptr(m) != played->observed.ped ||
      (uintptr_t)gtavi_entity_ptr(m, h) != played->observed.ped) {
    return GTAVI_PAINT_R_NO_PLAYER;
  }
  // Capture waits while another change owns the list. Checking a batch binding here
  // could discard the list and interrupt a pending paint restore on a missing model.
  if (prepare && (m->vp_state != GTAVI_VP_READY || m->vpb_active || gtavi_paint_busy(m))) {
    return GTAVI_PAINT_R_NONE;
  }
  const uint8_t* live = gtavi_entity_ptr(m, veh);
  if (!live || (uintptr_t)live != ent ||
      live[GTAVI_ENTITY_TYPE_OFFSET] != GTAVI_ENTITY_TYPE_VEHICLE ||
      *(const uint32_t*)(live + GTAVI_ENTITY_ID_OFFSET) != m->paint_ctx_id ||
      m->vp_state != GTAVI_VP_READY || !gtavi_same_veh(veh, m->vp_veh)) {
    return GTAVI_PAINT_R_OTHER_VEHICLE;
  }
  // Only a proven replacement before the fresh pass can retire an older list.
  if (m->vp_ent != ent || m->vp_id != m->paint_ctx_id) {
    if (prepare && !m->vp_rf_active && !m->vp_rf_tick) {
      gtavi_vp_drop(m);
      return GTAVI_PAINT_R_NONE;
    }
    return GTAVI_PAINT_R_OTHER_VEHICLE;
  }
  if (m->vp_ped != played->observed.ped || gtavi_entity_model_raw(live) != m->vp_model) {
    return GTAVI_PAINT_R_OTHER_VEHICLE;
  }
  return GTAVI_PAINT_R_NONE;
}

static int gtavi_sb_save_here(gtavi_worker_mem* m, int prepare) {
  const int32_t why = gtavi_sb_save_target(m, prepare);
  if (why == GTAVI_PAINT_R_NONE) {
    return 1;
  }
  m->sb_reason = gtavi_vp_fail_text(why);
  gtavi_sb_report(m, why == GTAVI_PAINT_R_OTHER_VEHICLE ? GTAVI_SB_R_CHANGED : GTAVI_SB_R_REFUSED);
  return 0;
}

// A finished pass left `unread` readings missing. The game leaves one unanswered (-1) when it
// cannot reach the car, before it looks at the category; what the car does not have reads as
// nothing fitted. So a new pass asks again, and a car the game can reach is never refused for good.
// In the second half of the save's time a new pass might not finish: this one's count is the
// reason.
static void gtavi_sb_ask_again(gtavi_worker_mem* m, int unread) {
  if (m->sb_save_ticks >= GTAVI_SB_CAPTURE_TICKS / 2u) {
    m->sb_unread = unread;
    gtavi_sb_report(m, GTAVI_SB_R_UNREAD);
    return;
  }
  m->sb_save_ticks++;
  m->vp_rf_tick = 0;
  (void)gtavi_vparts_capture(m, 0, 0);  // starts the pass
}

// The driven model, once per vehicle, only while the menu is open (the page's lock needs it).
static void gtavi_sb_model_watch(gtavi_worker_mem* m) {
  const uint32_t car = gtavi_paint_car_generation(m);
  if (!m->cur_veh[0] && !m->cur_veh[1]) {
    m->sb_model = 0;
    m->sb_model_car = 0;
    m->sb_model_veh[0] = 0;
    m->sb_model_veh[1] = 0;
  } else if (GTAVI_NAT(m, GET_ENTITY_MODEL) &&
             (!gtavi_same_veh(m->sb_model_veh, m->cur_veh) || (car && car != m->sb_model_car) ||
              (m->vp_state == GTAVI_VP_READY && !m->vp_check_frames &&
               gtavi_same_veh(m->vp_veh, m->cur_veh) && m->vp_model != m->sb_model))) {
    // The driver sample can detect a reused handle before a new parts walk begins.
    m->sb_model = GTAVI_ECALL0(m, GET_ENTITY_MODEL, m->cur_veh, GTAVI_PLAIN);
    m->sb_model_car = car;
    m->sb_model_veh[0] = m->cur_veh[0];
    m->sb_model_veh[1] = m->cur_veh[1];
    m->sb_model_reads++;
  }
}

static void gtavi_sb_delete(gtavi_worker_mem* m) {
  const uint32_t i = (uint32_t)(m->sb_delete_request - 1);
  m->sb_delete_request = 0;
  gtavi_prefs_open(m);
  if (i < m->prefs.build_count) {
    for (uint32_t k = i; k + 1 < m->prefs.build_count; ++k) {
      // Byte copy through volatile pointers: a 584-byte struct copy would emit a memcpy call,
      // which the freestanding blob does not have.
      volatile const uint8_t* src = (volatile const uint8_t*)&m->prefs.builds[k + 1];
      volatile uint8_t* dst = (volatile uint8_t*)&m->prefs.builds[k];
      for (unsigned c = 0; c < sizeof(gtavi_saved_build); ++c) {
        dst[c] = src[c];
      }
    }
    m->prefs.build_count--;
    s_build_shifted |= ~0u << i;
    for (unsigned j = 0; j < GTAVI_SB_REFS; ++j) {
      const int32_t at = gtavi_build_index(j);
      if (at >= (int32_t)i) {
        gtavi_build_bind(j, at == (int32_t)i ? -1 : at - 1);
      }
    }
    volatile uint8_t* gone = (volatile uint8_t*)&m->prefs.builds[m->prefs.build_count];
    for (unsigned b = 0; b < sizeof(gtavi_saved_build); ++b) {
      gone[b] = 0;
    }
    gtavi_prefs_commit(m);
    gtavi_sb_report(m, GTAVI_SB_R_DELETED);
  }
}

static void gtavi_sb_rename(gtavi_worker_mem* m) {
  const uint32_t i = (uint32_t)(m->sb_rename_request - 1);
  m->sb_rename_request = 0;
  gtavi_prefs_open(m);
  if (i < m->prefs.build_count && !m->release_all) {
    gtavi_prefs_name* n = &m->prefs.builds[i].name;
    n->kind = GTAVI_PREFS_KIND_VEHICLE;
    n->source = GTAVI_PREFS_SRC_USER;
    n->hash = 0;
    gtavi_prefs_name_copy(n->text, m->sb_rename_text);
    gtavi_prefs_commit(m);
    m->sb_rename_index = (int32_t)i;
    gtavi_sb_report(m, GTAVI_SB_R_RENAMED);
  }
}

static void gtavi_sb_refuse(gtavi_worker_mem* m, const char* why) {
  m->sb_reason = why;
  gtavi_sb_report(m, GTAVI_SB_R_REFUSED);
}

// What the build holds: the parts in `cap`, then the paint. Returns how many paint items the car
// did not tell.
static int gtavi_sb_collect(gtavi_worker_mem* m, const gtavi_vparts_choice* cap, int n,
                            uint32_t* cats, uint32_t* toks, uint32_t* take) {
  // A build of the menu without the palette saves the parts alone.
  m->sb_paint_read[0] = -1;
  m->sb_paint_read[1] = -1;
  const int paint_ok = gtavi_paint_catalog();
  // Keep the walk's fresh paint readings, but group them with the other paint items.
  uint16_t captured[GTAVI_PAINT_ALL_ZONE_COUNT][GTAVI_PAINT_PART_FINISH + 1] = {0};
  for (int i = 0; i < n; ++i) {
    int32_t zone, part;
    if (paint_ok && gtavi_paint_cat_part(cap[i].cat_hash, &zone, &part)) {
      captured[zone][part] = (uint16_t)(i + 1);
      continue;
    }
    cats[*take] = cap[i].cat_hash;
    toks[*take] = cap[i].kind == GTAVI_VPARTS_FIT ? cap[i].token : GTAVI_PREFS_TOKEN_EMPTY;
    ++*take;
  }
  // Palette fallback and explicit colour must describe the same observation.
  uint32_t base[GTAVI_PAINT_ZONES];
  for (int32_t z = 0; paint_ok && z < GTAVI_PAINT_ZONES; ++z) {
    const uint16_t saved = captured[z][GTAVI_PAINT_PART_COLOUR];
    base[z] = saved ? cap[saved - 1].token : gtavi_paint_read(m, m->sb_save_veh, z);
    m->sb_paint_read[z] = gtavi_paint_palette_index(z, base[z]);
  }
  // Then the paint as items, read from the car (5 zones x colour, second coat, finish/material):
  // what the palette index cannot hold (a colour off the palette, the coat, the finish and the
  // material) is carried as it is.
  const uint32_t slots = *take;
  int missing = 0;
  for (int32_t z = 0; z < GTAVI_PAINT_ALL_ZONE_COUNT && paint_ok; ++z) {
    for (int32_t p = GTAVI_PAINT_PART_COLOUR; p <= GTAVI_PAINT_PART_FINISH; ++p) {
      const uint32_t cat = gtavi_paint_part_category(z, p);
      // Use the same fresh slot snapshot as the other parts, including an empty coat.
      const uint16_t saved = captured[z][p];
      const uint32_t v = z < GTAVI_PAINT_ZONES && p == GTAVI_PAINT_PART_COLOUR ? base[z]
                         : saved ? cap[saved - 1].token
                                 : gtavi_paint_read_part(m, m->sb_save_veh, z, p);
      missing += v == UINT32_MAX;
      cats[*take] = cat;
      toks[*take] = v ? v : GTAVI_PREFS_TOKEN_EMPTY;
      ++*take;
    }
  }
  if (!missing) {
    m->sb_paint_items = *take - slots;
  }
  return missing;
}

static void gtavi_sb_store(gtavi_worker_mem* m, int32_t index, uint64_t model, const uint32_t* cats,
                           const uint32_t* toks, uint32_t take) {
  gtavi_saved_build* b = &m->prefs.builds[index];
  volatile uint8_t* clear = (volatile uint8_t*)b;
  for (unsigned k = 0; k < sizeof(*b); ++k) {
    clear[k] = 0;
  }
  b->model = model;
  b->paint[0] = m->sb_paint_read[0];
  b->paint[1] = m->sb_paint_read[1];
  if (!gtavi_prefs_build_set_parts(&m->prefs, index, cats, toks, take)) {
    b->model = 0;  // not stored: the slot stays free
    m->sb_room = gtavi_prefs_build_parts_room(&m->prefs, index);
    gtavi_sb_report(m, GTAVI_SB_R_NO_ROOM);
    return;
  }
  gtavi_sb_name(m, model, &b->name);
  m->sb_result_index = (int32_t)m->prefs.build_count;
  m->prefs.build_count++;
  gtavi_prefs_commit(m);
  m->sb_saves++;
  gtavi_sb_report(m, GTAVI_SB_R_SAVED);
  char t[GTAVI_PREFS_NAME_MAX + 32];
  gtavi_writer w;
  gtavi_writer_init(&w, t, (int)sizeof(t));
  const gtavi_arg a = GTAVI_ARG_TEXT(b->name.text);
  gtavi_put_fmt(&w, "Added: {0}", &a, 1);
  if (!gtavi_prefs_session_change(m, GTAVI_PREFS_FILE_BUILDS)) {
    gtavi_worker_toast(m, GTAVI_TOAST_SUCCESS, t);  // the toast keeps its own copy
  }
}

static void gtavi_sb_save(gtavi_worker_mem* m) {
  if (m->release_all || !m->core.state.open) {
    gtavi_sb_report(m, GTAVI_SB_R_CANCELLED);  // the capture pass runs only while the menu is open
    return;
  }
  if (m->paint_pv_state != GTAVI_PPV_IDLE) {
    gtavi_sb_refuse(m, "Another change to this car is still running");  // the capture would save it
    return;
  }
  if (!gtavi_sb_save_here(m, 1)) {
    return;
  }
  // A conflict or unreadable settle can leave a repaint even with no zones owed.
  // Only a fresh press can choose that appearance after an unconfirmed restore.
  if (m->sb_save_livery && !sb_livery_restoring(m)) {
    if (m->vp_lv_chain != GTAVI_VP_LV_CHAIN_DONE) {
      gtavi_sb_refuse(m, "Restore not confirmed");
      gtavi_worker_toast(m, GTAVI_TOAST_ERROR, "The build was not saved");
      return;
    }
    m->sb_save_livery = 0;
    m->vp_rf_active = 0;  // read every slot after the restore, including the livery
    m->vp_rf_tick = 0;
  }
  gtavi_prefs_open(m);
  if (m->prefs.build_count >= GTAVI_PREFS_BUILDS) {
    gtavi_sb_report(m, GTAVI_SB_R_FULL);
    return;
  }
  gtavi_vparts_choice* const cap = gtavi_choice_scratch;  // consumed in this call
  const int n = gtavi_vparts_capture(m, cap, (int)(2u * GTAVI_VPARTS_MAX_SLOTS));
  if (n == GTAVI_VPARTS_NOT_READY) {
    gtavi_vparts_slot probe[1];
    // The walk itself may still be running (it can take seconds); only the pass is timed.
    if (gtavi_vparts_slots(m, probe, 1) >= 0 && ++m->sb_save_ticks > GTAVI_SB_CAPTURE_TICKS) {
      gtavi_sb_report(m, GTAVI_SB_R_TIMEOUT);
    }
    return;
  }
  if (n < 0) {
    gtavi_sb_refuse(m, gtavi_vparts_unavailable(m));
    return;
  }
  // Lost sources, or an item list changed since the walk, can hide entire categories.
  if (!gtavi_vp_snapshot(m, 0) || m->vp_walk_incomplete || m->vp_drop_cat_tokens ||
      m->vp_drop_parts || m->vp_drop_slots ||
      (m->vp_left_out && !gtavi_vp_fitted_known(m, cap, n))) {
    gtavi_sb_refuse(m, "Some parts are not listed");
    gtavi_worker_toast(m, GTAVI_TOAST_ERROR, "The build was not saved");
    gtavi_vp_drop(m);  // retry discovery on the next request
    return;
  }
  int unread = 0;
  for (int i = 0; i < n; ++i) {
    unread += cap[i].kind != GTAVI_VPARTS_FIT && cap[i].kind != GTAVI_VPARTS_EMPTY;
  }
  if (unread) {
    gtavi_sb_ask_again(m, unread);
    return;
  }
  const uint64_t model = GTAVI_NAT(m, GET_ENTITY_MODEL)
                             ? GTAVI_ECALL0(m, GET_ENTITY_MODEL, m->cur_veh, GTAVI_PLAIN)
                             : 0;
  if (!model) {
    gtavi_sb_report(m, GTAVI_SB_R_NO_MODEL);
    return;
  }
  if (model != m->vp_model || (m->sb_save_model && model != m->sb_save_model)) {
    gtavi_sb_report(m, GTAVI_SB_R_CHANGED);
    return;
  }
  // Every part and paint item of the car, or no build.
  const int32_t index = (int32_t)m->prefs.build_count;
  const uint32_t room = gtavi_prefs_build_parts_room(&m->prefs, index);
  const uint32_t entries = (uint32_t)gtavi_build_save_entries(m);
  if (entries > room) {
    m->sb_room = room;
    gtavi_sb_report(m,
                    entries > GTAVI_PREFS_BUILD_PARTS ? GTAVI_SB_R_TOO_MANY : GTAVI_SB_R_NO_ROOM);
    return;
  }
  // The parts go in through the schema's writer (its store may be shared by every build): collect
  // them, write once.
  static uint32_t cats[GTAVI_PREFS_BUILD_PARTS], toks[GTAVI_PREFS_BUILD_PARTS];
  uint32_t take = 0;
  const int missing = gtavi_sb_collect(m, cap, n, cats, toks, &take);
  if (missing) {
    gtavi_sb_ask_again(m, missing);  // never a build without them
    return;
  }
  if (!take && m->sb_paint_read[0] < 0 && m->sb_paint_read[1] < 0) {
    gtavi_sb_refuse(m, "Nothing was saved in this build");
    return;
  }
  if (!gtavi_sb_save_here(m, 0)) {
    return;
  }
  gtavi_sb_store(m, index, model, cats, toks, take);
}

GTAVI_SHARED void gtavi_worker_builds(gtavi_worker_mem* m) {
  if (m->paint_ctx_frames == 1) {
    m->sb_driver_generation =
        m->paint_ctx_driver && m->played_identity.coherent ? m->played_identity.generation : 0;
  }
  if (m->core.state.open && m->cur_veh_known && !m->release_all) {
    gtavi_sb_model_watch(m);
  }
  if (m->sb_delete_request) {
    gtavi_sb_delete(m);
  }
  if (m->sb_rename_request) {
    gtavi_sb_rename(m);
  }
  if (m->sb_save_request) {
    gtavi_sb_save(m);
  }
}
