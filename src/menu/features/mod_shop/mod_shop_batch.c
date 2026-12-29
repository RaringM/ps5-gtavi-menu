// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) RaringM
// Worker unit, Vehicle > Mod Shop, the batch: several changes to the driven car as one job, one
// queued change at a time, each read back. A saved build's apply, Max Upgrade, Random Paint and
// Restore As Found all run on it. Contracts in mod_shop.h (GTAVI_VPB_*); the state is in
// gtavi_worker_mem. It posts its changes through mod_shop_parts_queries.c and paints through
// mod_shop_paint.c.

#include "menu/core/worker_internal.h"

#include "generated/catalog_paint.h"
#include "generated/catalog_part_prices.h"
#include "menu/features/mod_shop/mod_shop.h"

// The paint tokens bind weakly, as in mod_shop_paint.c.
#pragma weak gtavi_paint_tokens
#pragma weak gtavi_paint_layer_tokens

// --- Applying a saved configuration: one change at a time (gtavi_vp_post), then paint. ---
// There is one batch at a time. gtavi_vpb_checked says which steps were read since the last write,
// in saved-step order. Any later install or removal, a rollback too, can push out a part that
// matched before, so it starts again after each write.
static uint32_t gtavi_vpb_checked[(GTAVI_VPARTS_MAX_SLOTS + GTAVI_PAINT_ZONES + 31u) / 32u];
static uint32_t gtavi_vpb_writes, gtavi_vpb_restore_reads;
static uint32_t gtavi_vpb_record_i;  // next as-found record entry the restore's scan reads
static int gtavi_vpb_unsettled_retry;
static int gtavi_vpb_changed;  // a one-press row's run ended because another car is driven now
static uint32_t gtavi_vpb_paint_before, gtavi_vpb_zone_bit, gtavi_vpb_unsettled_zones;

static void gtavi_vpb_sync_checks(const gtavi_worker_mem* m, int reset) {
  const uint32_t writes = m->vp_installs + m->vp_removes + m->paint_installs + m->paint_removes;
  if (reset || writes != gtavi_vpb_writes) {
    gtavi_vpb_writes = writes;
    gtavi_vpb_restore_reads = 0;
    const uint32_t n = sizeof(gtavi_vpb_checked) / sizeof(gtavi_vpb_checked[0]);
    for (uint32_t i = 0; i < n; ++i) gtavi_vpb_checked[i] = 0;
  }
}

// Steps 0..n-1 are the part choices, n and n+1 the paint zones.
static void gtavi_vpb_set(gtavi_worker_mem* m, uint32_t step, uint8_t o, int32_t why) {
  const int match = o == GTAVI_VPC_APPLIED || o == GTAVI_VPC_ALREADY;
  if (step < m->vpb_n) {
    // Only parts get a retry. A refusal replaces the failure but cannot rule out a late install.
    if (!match && m->vpb_retry_i && m->vpb_out[step] == GTAVI_VPC_FAILED) {
      gtavi_vpb_unsettled_retry = 1;
    }
    m->vpb_out[step] = o;
    m->vpb_why[step] = (uint8_t)why;
  } else if (step - m->vpb_n < 2u) {
    m->vpb_paint_out[step - m->vpb_n] = o;
    m->vpb_why[GTAVI_VPARTS_MAX_SLOTS + step - m->vpb_n] = (uint8_t)why;
  }
  if (match) {
    if (m->vpb_origin == GTAVI_VPB_FROM_BUILD || m->vpb_origin == GTAVI_VPB_FROM_MAX_UPGRADE ||
        (m->vpb_origin == GTAVI_VPB_FROM_RESTORE_ALL && step < m->vpb_n)) {
      // A retry can first observe a delayed change, even in the install's own pre-read.
      gtavi_vpb_sync_checks(m, m->vpb_retry_i && !m->vpb_put_back);
      gtavi_vpb_checked[step / 32u] |= 1u << (step % 32u);
    }
    m->vpb_done++;
  } else if (o != GTAVI_VPC_NOT_RUN) {
    if (!m->vpb_failed) m->vpb_first_fail = why;
    m->vpb_failed++;
  }
}

// The outcome of a finished request the batch posted: the parts result (or paint's, same codes
// for the shared refusals).
static uint8_t gtavi_vpc_of(int32_t r, int noop) {
  if (r == GTAVI_VP_R_DONE) return noop ? GTAVI_VPC_ALREADY : GTAVI_VPC_APPLIED;
  if (r == GTAVI_VP_R_NOTHING) return GTAVI_VPC_ALREADY;
  if (r == GTAVI_VP_R_FAILED || r == GTAVI_VP_R_DIFFERENT) return GTAVI_VPC_FAILED;
  if (r == GTAVI_VP_R_CANCELLED) return GTAVI_VPC_NOT_RUN;
  if (r == GTAVI_PAINT_R_BAD_INDEX) return GTAVI_VPC_MISSING;
  return GTAVI_VPC_REFUSED;  // stale list, another vehicle, a guard or a failed pre-read
}

// Paint the menu changed on the batch's car and still owns (Restore Original Paint's mask).
static int gtavi_vpb_paint_owed(const gtavi_worker_mem* m) {
  return gtavi_same_veh(m->paint_veh, m->vpb_veh) && m->paint_veh_ent == m->vpb_ent &&
         m->paint_veh_id == m->vp_id && m->paint_veh_model == m->vp_model && gtavi_paint_owed(m) != 0;
}

static uint32_t gtavi_vpb_steps(const gtavi_worker_mem* m) {
  return m->vpb_n + (m->vpb_paint[0] >= 0) + (m->vpb_paint[1] >= 0) + m->vpb_restore_paint;
}

// Restore As Found put back all it knows of, on a car whose record lacks categories or the paint.
static int gtavi_vpb_unrecorded(const gtavi_worker_mem* m) {
  return m->vpb_origin == GTAVI_VPB_FROM_RESTORE_ALL && m->vpb_result == GTAVI_VPB_INCOMPLETE &&
         !m->vpb_failed;
}
static const char* gtavi_vpb_unrecorded_text(const gtavi_worker_mem* m) {
  return m->vpb_first_fail == GTAVI_VP_R_NO_RECORD ? "Some parts were not recorded"
                                                   : "The paint was not restored";
}

static void gtavi_vpb_finish(gtavi_worker_mem* m, int32_t r) {
  m->vpb_active = 0;
  m->vpb_posted = 0;
  m->vpb_result = r;
  m->vpb_result_tick = m->tick_count ? m->tick_count : 1u;
  const uint32_t steps = gtavi_vpb_steps(m);
  if (r == GTAVI_VPB_DONE) {
    gtavi_worker_toast(
        m, GTAVI_TOAST_SUCCESS,
        m->vpb_origin == GTAVI_VPB_FROM_MAX_UPGRADE    ? "Selected upgrades in place"
        : m->vpb_origin == GTAVI_VPB_FROM_RANDOM_PAINT ? "Painted"
        : m->vpb_origin != GTAVI_VPB_FROM_RESTORE_ALL  ? "Build applied"
        : steps                                        ? "Restore complete"
                                                       : "Nothing changed");
    return;
  }
  if (gtavi_vpb_changed && !m->vpb_done && !m->vpb_failed) {
    gtavi_worker_toast(m, GTAVI_TOAST_WARN, "Vehicle changed");  // before any step had a result
    return;
  }
  if (gtavi_vpb_unrecorded(m)) {
    gtavi_worker_toast(m, GTAVI_TOAST_WARN, gtavi_vpb_unrecorded_text(m));
    return;
  }
  if (!steps) {
    gtavi_worker_toast(
        m, GTAVI_TOAST_WARN,
        m->vpb_origin == GTAVI_VPB_FROM_RESTORE_ALL ? "Restore canceled" : "Canceled");
    return;
  }
  char text[GTAVI_TOAST_TEXT];
  gtavi_writer w;
  gtavi_writer_init(&w, text, (int)sizeof(text));
  const gtavi_arg a[2] = {GTAVI_ARG_INT((int32_t)m->vpb_done), GTAVI_ARG_INT((int32_t)steps)};
  const char* fmt =
      r == GTAVI_VPB_CANCELLED
          ? (m->vpb_origin == GTAVI_VPB_FROM_MAX_UPGRADE    ? "Upgrades stopped: {0}/{1} confirmed"
             : m->vpb_origin == GTAVI_VPB_FROM_RANDOM_PAINT ? "Random Paint stopped: {0}/{1} confirmed"
             : m->vpb_origin == GTAVI_VPB_FROM_RESTORE_ALL  ? "Restore stopped: {0}/{1} confirmed"
                                                            : "Build stopped: {0}/{1} confirmed")
          : (m->vpb_origin == GTAVI_VPB_FROM_MAX_UPGRADE    ? "Upgrades: {0}/{1} confirmed"
             : m->vpb_origin == GTAVI_VPB_FROM_RANDOM_PAINT ? "Random Paint: {0}/{1} confirmed"
             : m->vpb_origin == GTAVI_VPB_FROM_RESTORE_ALL  ? "Restore: {0}/{1} confirmed"
                                                            : "Build: {0}/{1} confirmed");
  gtavi_put_fmt(&w, fmt, a, 2);
  gtavi_worker_toast_formatted(m, r == GTAVI_VPB_CANCELLED ? GTAVI_TOAST_WARN : GTAVI_TOAST_ERROR,
                               text);
}

static int gtavi_vpb_paint_step(const gtavi_worker_mem* m) {
  const uint32_t step = m->vpb_post_step;
  return step >= m->vpb_n || gtavi_paint_cat_part(m->vpb_cat[step], 0, 0);
}

// A later part or colour can displace an earlier one, even after it read back successfully.
static void gtavi_vpb_compare(gtavi_worker_mem* m, uint32_t k, uint32_t got, uint32_t want,
                              int paint) {
  if (got != want) {
    m->vpb_done--;
    m->vpb_paint_lost += paint != 0;
    const int unreadable = got == UINT32_MAX;
    gtavi_vpb_set(m, k, unreadable ? GTAVI_VPC_UNVERIFIED : GTAVI_VPC_FAILED,
                  unreadable ? GTAVI_PAINT_R_READ_FAILED : GTAVI_VP_R_DIFFERENT);
  }
}

static int gtavi_vpb_unsettled(const gtavi_worker_mem* m, int32_t* last_failed) {
  if (gtavi_vpb_unsettled_retry) return 1;
  for (uint32_t i = 0; i < m->vpb_n; ++i) {
    const uint8_t o = m->vpb_out[i];
    if (o != GTAVI_VPC_FAILED && o != GTAVI_VPC_REFUSED && o != GTAVI_VPC_UNVERIFIED) continue;
    int32_t zone, part;
    if (gtavi_paint_cat_part(m->vpb_cat[i], &zone, &part)) {
      // Even a refused coat or finish can reveal an earlier loss in its zone.
      if (last_failed && part > last_failed[zone]) last_failed[zone] = part;
    } else if (o == GTAVI_VPC_FAILED) {
      return 1;  // the part can still land late and displace any match
    }
  }
  return 0;
}

// Stop cannot sample the car again. Keep only completed checks on the combined build.
static void gtavi_vpb_stop_checks(gtavi_worker_mem* m) {
  // Restore scans in slot order, not in the order of the steps it planned.
  const int restore = m->vpb_origin == GTAVI_VPB_FROM_RESTORE_ALL;
  const uint32_t next = restore ? 0 : m->vpb_verify_i, n = m->vpb_n;
  const uint32_t end = restore ? n : n + GTAVI_PAINT_ZONES;
  int32_t last_failed[GTAVI_PAINT_ALL_ZONE_COUNT] = {0};
  const int final = restore ? m->vpb_put_back && m->vpb_verify_i : next != 0;
  gtavi_vpb_sync_checks(m, !final && gtavi_vpb_unsettled(m, last_failed));
  const int same_list = m->vp_state == GTAVI_VP_READY && m->vpb_bind_gen == m->vp_bind_gen &&
                        m->vpb_ent == m->vp_ent && gtavi_same_veh(m->vpb_veh, m->vp_veh);
  for (uint32_t k = next < n ? next : n; k < end; ++k) {
    const int32_t outcome = k < n ? m->vpb_out[k] : m->vpb_paint_out[k - n];
    if (outcome != GTAVI_VPC_APPLIED && outcome != GTAVI_VPC_ALREADY) continue;
    const uint32_t checked = gtavi_vpb_checked[k / 32u] & (1u << (k % 32u));
    if (!restore && !next && checked) {
      int32_t zone = (int32_t)k - (int32_t)n, part = GTAVI_PAINT_PART_COLOUR;
      if (k < n && !gtavi_paint_cat_part(m->vpb_cat[k], &zone, &part)) continue;
      if (part >= last_failed[zone] && !(gtavi_vpb_unsettled_zones & (1u << zone))) continue;
    }
    if (k >= n) {
      // A palette needs both reads unless the saved coat has its own step.
      const uint32_t base = n + 2u * (k - n);
      if (next > base + 1u || (next == base + 1u && gtavi_vpb_has_coat(m, (int32_t)(k - n))))
        continue;
    } else if (!restore && m->vpb_kind[k] == GTAVI_VPARTS_AS_FOUND) {
      continue;
    } else if (!gtavi_paint_cat_part(m->vpb_cat[k], 0, 0)) {
      const int32_t slot = same_list ? gtavi_vp_slot_of(m, m->vpb_cat[k]) : -1;
      if (restore && slot >= 0 && (uint32_t)slot < gtavi_vpb_restore_reads) {
        gtavi_vpb_compare(m, k, (uint32_t)m->vp_cat_read[m->vp_slot_cat[slot]], m->vpb_tok[k], 0);
        continue;
      }
      if (restore && checked) continue;
      if (slot >= 0) gtavi_vp_record_slot(m, (uint32_t)slot, -1);
    }
    m->vpb_done--;
    gtavi_vpb_set(m, k, GTAVI_VPC_UNVERIFIED, GTAVI_VP_R_CANCELLED);
  }
}

// Stop: the posted step is NOT_RUN when its request never started, UNVERIFIED when the change was
// made and its readback had not settled; later steps stay NOT_RUN.
static void gtavi_vpb_cancel(gtavi_worker_mem* m) {
  if (m->vpb_posted) {
    const uint32_t step = m->vpb_post_step;
    const int paint = gtavi_vpb_paint_step(m);
    const int started =
        paint ? (m->paint_request == GTAVI_PAINT_REQ_NONE) : (m->vp_req == GTAVI_VP_REQ_NONE);
    const int verifying = paint ? m->paint_state == GTAVI_PAINT_VERIFY : m->vp_op_verify;
    const int32_t result = paint ? m->paint_result : m->vp_result;
    const int noop = paint ? (int)m->paint_raw_noop : (int)m->vp_op_noop;
    const uint8_t done = !started ? GTAVI_VPC_NOT_RUN
                         : result == GTAVI_PAINT_R_UNCONFIRMED ? GTAVI_VPC_UNVERIFIED
                                                             : gtavi_vpc_of(result, noop);
    if (started && (verifying || (m->vpb_origin == GTAVI_VPB_FROM_RESTORE_ALL &&
                                  paint && (m->paint_restore_pending & ~m->paint_ours)))) {
      gtavi_vpb_set(m, step, GTAVI_VPC_UNVERIFIED, GTAVI_VP_R_CANCELLED);
    } else if (done) {
      // A step verified before the stop keeps its result. An unresolved undo stays unverified.
      gtavi_vpb_set(m, step, done, result);
    } else if (m->vpb_retry_i && step < m->vpb_n && m->vpb_out[step] == GTAVI_VPC_FAILED) {
      m->vpb_failed++;  // a second try that never ran: the first one's outcome stands
    }
    if (!paint) gtavi_vparts_drop_pending(m);
  }
  if (m->vpb_origin == GTAVI_VPB_FROM_BUILD || m->vpb_origin == GTAVI_VPB_FROM_MAX_UPGRADE ||
      m->vpb_origin == GTAVI_VPB_FROM_RESTORE_ALL)
    gtavi_vpb_stop_checks(m);
  // A local readback does not survive a later paint write. Leave untested bits
  // on the original paint record for reconciliation, without reading a new car.
  if (m->vpb_origin == GTAVI_VPB_FROM_RESTORE_ALL && m->vpb_restore_paint) {
    const uint32_t pending = m->paint_restore_pending & ~m->paint_ours;
    if (pending) {
      m->paint_ours |= pending;
      if (m->paint_restore_result == GTAVI_PAINT_R_DONE && !m->vpb_posted) {
        m->vpb_done--;
      }
      m->paint_restore_result = GTAVI_PAINT_R_UNCONFIRMED;
    }
  }
  gtavi_vpb_finish(m, GTAVI_VPB_CANCELLED);
}

// A step the car cannot take: MISSING, and the first few kept by category for the run's record.
static void gtavi_vpb_miss(gtavi_worker_mem* m, uint32_t k, uint8_t why) {
  gtavi_vpb_set(m, k, GTAVI_VPC_MISSING, GTAVI_VP_R_MISSING);
  if (m->vpb_miss_n < GTAVI_VPB_MISS_KEEP) {
    m->vpb_miss_cat[m->vpb_miss_n] = m->vpb_cat[k];
    m->vpb_miss_why[m->vpb_miss_n] = why;
    m->vpb_miss_tok[m->vpb_miss_n] = m->vpb_kind[k] == GTAVI_VPARTS_FIT ? m->vpb_tok[k] : 0u;
  }
  m->vpb_miss_n++;
}

static int32_t gtavi_vpb_step_of(const gtavi_worker_mem* m, uint32_t cat, uint32_t n) {
  for (uint32_t k = 0; k < n; ++k) {
    if (m->vpb_cat[k] == cat) return (int32_t)k;
  }
  return -1;
}

GTAVI_SHARED int gtavi_vpb_has_coat(const gtavi_worker_mem* m, int32_t zone) {
  const uint32_t cat = gtavi_paint_part_category(zone, GTAVI_PAINT_PART_LAYER);
  return gtavi_vpb_step_of(m, cat, m->vpb_n) >= 0;
}

static int gtavi_vpb_verify(gtavi_worker_mem* m) {
  const uint32_t end = m->vpb_n + GTAVI_PAINT_ZONES * 2u;
  const uint64_t started = gtavi_tsc();
  const uint32_t before = m->vp_readbacks + m->paint_readbacks;
  while (m->vpb_verify_i < end &&
         gtavi_vp_rb_room(m, m->vp_readbacks + m->paint_readbacks - before, started)) {
    const uint32_t k = m->vpb_verify_i++;
    if (k >= m->vpb_n) {
      const uint32_t paint_read = k - m->vpb_n;
      const int32_t z = (int32_t)(paint_read / 2u);
      const int32_t part = (int32_t)(paint_read % 2u);
      const int32_t colour = m->vpb_paint[z];
      const int32_t outcome = m->vpb_paint_out[z];
      if (colour >= 0 && (outcome == GTAVI_VPC_APPLIED || outcome == GTAVI_VPC_ALREADY)) {
        if (part == GTAVI_PAINT_PART_LAYER && gtavi_vpb_has_coat(m, z)) {
          continue;  // the explicit coat has its own outcome, not the palette's default
        }
        const uint32_t want = part == GTAVI_PAINT_PART_COLOUR ? gtavi_paint_tokens[z][colour]
                                                              : gtavi_paint_layer_tokens[z][colour];
        const uint32_t got = gtavi_paint_read_part(m, m->vpb_veh, z, part);
        gtavi_vpb_compare(m, m->vpb_n + (uint32_t)z, got, want, 1);
      }
      continue;
    }
    const uint8_t outcome = m->vpb_out[k];
    if (outcome != GTAVI_VPC_APPLIED && outcome != GTAVI_VPC_ALREADY) {
      continue;
    }
    if (m->vpb_kind[k] == GTAVI_VPARTS_AS_FOUND) {
      continue;
    }
    int32_t z = 0, part = 0;
    const int paint = gtavi_paint_cat_part(m->vpb_cat[k], &z, &part);
    const uint32_t got = paint ? gtavi_paint_read_part(m, m->vpb_veh, z, part)
                               : (uint32_t)gtavi_vp_readback(m, m->vpb_veh, m->vpb_cat[k]);
    if (!paint && got != m->vpb_tok[k]) {
      const int32_t slot = gtavi_vp_slot_of(m, m->vpb_cat[k]);
      if (slot >= 0) {
        gtavi_vp_record_slot(m, (uint32_t)slot, (int32_t)got);
      }
    }
    gtavi_vpb_compare(m, k, got, m->vpb_tok[k], paint);
  }
  return m->vpb_verify_i == end;
}

// The first step still not in place, in step order (parts, then paint), names the failure.
static void gtavi_vpb_first_fail(gtavi_worker_mem* m) {
  for (uint32_t k = 0; k < m->vpb_n + 2u; ++k) {
    const int32_t o = k < m->vpb_n ? m->vpb_out[k] : m->vpb_paint_out[k - m->vpb_n];
    if (o > GTAVI_VPC_ALREADY) {
      m->vpb_first_fail =
          k < m->vpb_n ? m->vpb_why[k] : m->vpb_why[GTAVI_VPARTS_MAX_SLOTS + k - m->vpb_n];
      return;
    }
  }
}

// Same-model part already fitted on this vehicle: credit ALREADY without writing.
static int gtavi_vpb_check_fitted(gtavi_worker_mem* m, uint32_t k, int32_t s) {
  if (m->vpb_origin != GTAVI_VPB_FROM_BUILD || !m->vpb_model || m->vpb_model != m->vp_model) {
    return 0;
  }
  uint64_t veh[2];
  uint64_t ent = 0;
  const int32_t why = gtavi_custom_target(m, veh, &ent);
  if (why != GTAVI_PAINT_R_NONE) {
    gtavi_vpb_set(m, k, GTAVI_VPC_REFUSED, why);
    return 1;
  }
  if (!gtavi_same_veh(veh, m->vpb_veh) || ent != m->vpb_ent ||
      *(const uint32_t*)(uintptr_t)(ent + GTAVI_ENTITY_ID_OFFSET) != m->vp_id ||
      gtavi_entity_model_raw((const uint8_t*)(uintptr_t)ent) != m->vp_model ||
      gtavi_player_ped_ptr(m) != m->vp_ped) {
    gtavi_vpb_set(m, k, GTAVI_VPC_REFUSED, GTAVI_PAINT_R_OTHER_VEHICLE);
    return 1;
  }
  const int32_t cur = gtavi_vp_readback(m, veh, m->vpb_cat[k]);
  gtavi_vp_record_slot(m, (uint32_t)s, cur);
  if (cur == -1) {
    gtavi_vpb_set(m, k, GTAVI_VPC_REFUSED, GTAVI_PAINT_R_READ_FAILED);
    return 1;
  }
  if ((uint32_t)cur == m->vpb_tok[k]) {
    gtavi_vpb_set(m, k, GTAVI_VPC_ALREADY, GTAVI_VP_R_DONE);
    return 1;
  }
  return 0;
}

// A part that the car's list does not offer, under buildraw: used when a saved build goes on the
// model it was saved on and the part's item names the saved category. It joins the list as a fitted
// part would, so the ordinary install, check and as-found record cover it.
static int32_t gtavi_vpb_raw_index(gtavi_worker_mem* m, uint32_t k, int32_t s) {
  uint32_t ic = 0, il = 0;
  if (!m->build_raw_enabled || m->vpb_origin != GTAVI_VPB_FROM_BUILD || !m->vpb_model ||
      m->vpb_model != m->vp_model || !gtavi_vp_item_info(m, m->vpb_tok[k], &ic, &il, 0) ||
      ic != m->vpb_cat[k]) {
    return -1;
  }
  gtavi_vp_ensure(m, m->vp_slot_cat[s], m->vpb_tok[k]);
  return gtavi_vp_index_of(m, m->vp_slot_cat[s], m->vpb_tok[k], 0);
}

// Posts part step k on slot s: 1 when posted, 0 when settled without a change (already fitted,
// missing, or refused). Only a first try may count a raw install.
static int gtavi_vpb_post_part(gtavi_worker_mem* m, uint32_t k, int32_t s, int first) {
  int ok = 0;
  if (m->vpb_kind[k] == GTAVI_VPARTS_FIT) {
    int32_t index = gtavi_vp_index_of(m, m->vp_slot_cat[s], m->vpb_tok[k], first);
    if (index < 0 && first) {
      if (gtavi_vpb_check_fitted(m, k, s)) {
        return 0;
      }
      index = gtavi_vpb_raw_index(m, k, s);
      if (index >= 0) {
        m->vpb_raw_mask[k / 32u] |= 1u << (k % 32u);
      }
    }
    if (index < 0) {
      gtavi_vpb_miss(m, k, GTAVI_VPB_MISS_UNLISTED);
      return 0;
    }
    ok = gtavi_vp_post(m, GTAVI_VP_REQ_INSTALL, s, index);
  } else {
    ok = gtavi_vp_post(
        m, m->vpb_kind[k] == GTAVI_VPARTS_EMPTY ? GTAVI_VP_REQ_REMOVE : GTAVI_VP_REQ_RESTORE, s, 0);
  }
  if (!ok) {
    // The step already checked retirement, the list, the vehicle and a running change.
    gtavi_vpb_set(m, k, GTAVI_VPC_REFUSED, GTAVI_VP_R_STALE);
    return 0;
  }
  m->vpb_posted = 1;
  m->vpb_post_step = k;
  m->vpb_raw_tried += (m->vpb_raw_mask[k / 32u] >> (k % 32u)) & 1u;  // a read or not count follows
  return 1;
}

// The slot for step k, or -1 when the step is settled here or is still to be reported missing.
//
// A build was read on its own car, where a category with a single part is a slot because the part
// is fitted. On a car that offers this part but does not have it, the category is no slot until the
// build fits it.
// - An empty step there reads the car. If the category is empty, it is in place without a write,
//   and the final check reads it again. If it holds a part (an earlier step of the build can fill
//   it), it becomes a slot, so the step takes the part off.
// - A category that only the as-found record knows is read too, and is in place when it holds what
//   the step asks for. It never becomes a slot: that would outlast this apply, and the next save
//   would take it for one that the car's lists name.
// - Anything else there, an unreadable category, or one without room for a slot, stays missing.
static int32_t gtavi_vpb_slot(gtavi_worker_mem* m, uint32_t k) {
  const uint32_t cat = m->vpb_cat[k];
  const int32_t s = gtavi_vp_slot_of(m, cat);
  if (s >= 0 || m->vpb_kind[k] == GTAVI_VPARTS_AS_FOUND) {
    return s;
  }
  const int fit = m->vpb_kind[k] == GTAVI_VPARTS_FIT;
  const int32_t listed = fit ? gtavi_vp_add_listed_slot(m, cat, m->vpb_tok[k]) : -1;
  if (listed >= 0) return listed;
  const int32_t read = gtavi_vp_read_single(m, cat);
  if (read == -1) return -1;
  if ((uint32_t)read == m->vpb_tok[k]) gtavi_vpb_set(m, k, GTAVI_VPC_ALREADY, GTAVI_VP_R_DONE);
  const int walked = gtavi_vp_find_cat(m, cat) < m->vp_ncat;
  return read && !fit && walked ? gtavi_vp_add_found_slot(m, cat, read) : -1;
}

GTAVI_SHARED int gtavi_vparts_batch_stopping(const gtavi_worker_mem* m) {
  const int all_off = gtavi_all_off_selects(m, GTAVI_RELEASE_STOP);
  return m->release_all || all_off || m->vp_state != GTAVI_VP_READY ||
         !gtavi_same_veh(m->vp_veh, m->vpb_veh) || m->vp_ent != m->vpb_ent ||
         !gtavi_same_veh(m->cur_veh, m->vpb_veh);
}

GTAVI_SHARED gtavi_job_phase gtavi_build_apply_job_state(const gtavi_worker_mem* m) {
  if (m->vp_op_verify || (m->vpb_active && (m->vpb_posted || m->vpb_i))) {
    return GTAVI_JOB_RUNNING;
  }
  return m->vpb_active || m->vp_req != GTAVI_VP_REQ_NONE ? GTAVI_JOB_WAITING : GTAVI_JOB_IDLE;
}

GTAVI_SHARED void gtavi_build_apply_job_stop(gtavi_worker_mem* m) {
  if (m->release_all) {
    return;  // the existing ordered retirement checks run in the parts and batch ticks
  }
  const int paint_owed = m->vpb_posted && m->paint_saved_step.active &&
                         (m->paint_state == GTAVI_PAINT_VERIFY ||
                          (m->paint_kind == GTAVI_PAINT_KIND_BUILD_ROLLBACK && m->paint_bundle_held));
  if (m->vpb_active && !paint_owed) {
    // Record what was sent before dropping the work that was not.
    gtavi_vpb_cancel(m);
  }
  gtavi_vparts_drop_pending(m);
}

// The UI sample and the parts list both outlive a frame. A recycled handle (even at the
// same address) must not supply a late readback, a final check or a result on the new car.
GTAVI_SHARED int gtavi_vpb_here(gtavi_worker_mem* m) {
  uint64_t veh[2];
  if (m->vpb_bind_gen != m->vp_bind_gen || !m->vpb_ent || !m->entity_resolver ||
      gtavi_player_ped_ptr(m) != m->vp_ped ||
      !gtavi_player_using(m, veh) || !gtavi_same_veh(veh, m->vpb_veh)) {
    return 0;
  }
  return m->vp_ent == m->vpb_ent && gtavi_vp_check_bound(m, veh);
}

// Execution order over vpb_cat[0..vpb_n-1]: non-paint parts first, then paint items by zone in
// colour -> coat -> finish order, while vpb_out[k] keeps build index k for What Happened.
static uint16_t gtavi_vpb_order[GTAVI_VPARTS_MAX_SLOTS];

_Static_assert(GTAVI_VPARTS_MAX_SLOTS <= UINT16_MAX, "one-based part indices fit in 16 bits");
static void gtavi_vpb_build_order(const gtavi_vparts_choice* list, int n) {
  uint16_t paint[GTAVI_PAINT_ALL_ZONE_COUNT][GTAVI_PAINT_PART_FINISH + 1] = {0};
  uint8_t zones[GTAVI_PAINT_ALL_ZONE_COUNT];
  uint32_t out = 0, nz = 0, seen = 0;
  for (int i = 0; i < n; ++i) {
    int32_t z, p;
    if (!gtavi_paint_cat_part(list[i].cat_hash, &z, &p)) {
      gtavi_vpb_order[out++] = (uint16_t)i;
      continue;
    }
    if (!(seen & (1u << z))) {
      seen |= 1u << z;
      zones[nz++] = (uint8_t)z;
    }
    paint[z][p] = (uint16_t)(i + 1);
  }
  for (uint32_t i = 0; i < nz; ++i) {
    for (int32_t p = GTAVI_PAINT_PART_COLOUR; p <= GTAVI_PAINT_PART_FINISH; ++p) {
      const uint16_t index = paint[zones[i]][p];
      if (index) {
        gtavi_vpb_order[out++] = (uint16_t)(index - 1);
      }
    }
  }
}

// Each step of a restore has a recorded category of its own, so there is always room for it.
static void gtavi_vpb_restore_slot(gtavi_worker_mem* m, uint32_t cat, uint32_t want) {
  if (m->vpb_n >= GTAVI_VPARTS_MAX_SLOTS) return;
  const uint32_t k = m->vpb_n++;
  gtavi_vpb_order[k] = (uint16_t)k;
  m->vpb_cat[k] = cat;
  m->vpb_tok[k] = want;
  m->vpb_kind[k] = GTAVI_VPARTS_AS_FOUND;
  m->vpb_out[k] = GTAVI_VPC_NOT_RUN;
}

// The recorded categories that are no slot now: a change can empty a single-part category, or fill
// one that was empty, and the lists can stop naming it. Each is read, and one that differs from its
// record becomes a slot, which the scan of the slots then goes on to read like any other. With no
// room for the slot it is a step of its own, already missing. 1 while there may be more to read.
static int gtavi_vpb_scan_record(gtavi_worker_mem* m) {
  const gtavi_vparts_stock* r = gtavi_vp_rec(m);
  const uint64_t started = gtavi_tsc();
  const uint32_t before = m->vp_readbacks;
  for (; r && gtavi_vpb_record_i < r->n; ++gtavi_vpb_record_i) {
    const uint32_t cat = r->cat[gtavi_vpb_record_i], want = r->tok[gtavi_vpb_record_i];
    if (gtavi_paint_cat_part(cat, 0, 0) || gtavi_vp_slot_of(m, cat) >= 0) {
      continue;
    }
    if (!gtavi_vp_rb_room(m, m->vp_readbacks - before, started)) {
      return 1;
    }
    const int32_t got = gtavi_vp_readback(m, m->vpb_veh, cat);
    if ((uint32_t)got != want && gtavi_vp_add_found_slot(m, cat, got) < 0 &&
        gtavi_vpb_step_of(m, cat, m->vpb_n) < 0) {
      gtavi_vpb_restore_slot(m, cat, want);
      gtavi_vpb_miss(m, m->vpb_n - 1u, GTAVI_VPB_MISS_NO_SLOT);
    }
  }
  return m->vp_readbacks != before;
}

static int gtavi_vpb_scanning(gtavi_worker_mem* m) {
  if (m->vpb_verify_i >= m->vp_nslots) return gtavi_vpb_scan_record(m);
  const uint32_t first = m->vpb_verify_i;
  // Discard uncertain local matches before the first final read, never after it.
  gtavi_vpb_sync_checks(m, !first && m->vpb_put_back && gtavi_vpb_unsettled(m, 0));
  gtavi_vp_read_slots(m, &m->vpb_verify_i);
  // The slot list can disappear before Stop. Keep the latest verdict with each planned step.
  for (uint32_t s = first; s < m->vpb_verify_i; ++s) {
    const uint32_t ci = m->vp_slot_cat[s];
    const int32_t k = gtavi_vpb_step_of(m, m->vp_cat[ci], m->vpb_n);
    if (k < 0) continue;
    const uint32_t bit = 1u << (k % 32u);
    if ((uint32_t)m->vp_cat_read[ci] == m->vpb_tok[k]) gtavi_vpb_checked[k / 32u] |= bit;
    else gtavi_vpb_checked[k / 32u] &= ~bit;
  }
  // The next scan starts at slot zero. Earlier checks still hold until another write.
  if (m->vpb_verify_i > gtavi_vpb_restore_reads) gtavi_vpb_restore_reads = m->vpb_verify_i;
  return 1;
}

// The parts list can outlive a visit to the game's shop. Re-read it on Cross, in the worker,
// even if every cached slot looked unchanged. Finish the scan before posting any writes.
static int gtavi_vpb_plan_restore(gtavi_worker_mem* m) {
  if (gtavi_vpb_scanning(m)) return 0;
  m->vpb_verify_i = 0;
  gtavi_vpb_record_i = 0;
  const gtavi_vparts_stock* stock = gtavi_vp_rec(m);
  const uint32_t planned = m->vpb_n;
  for (uint32_t s = 0; s < m->vp_nslots; ++s) {
    const uint32_t ci = m->vp_slot_cat[s];
    const uint32_t cat = m->vp_cat[ci];
    const uint32_t got = (uint32_t)m->vp_cat_read[ci];
    uint32_t want = 0;
    if (gtavi_paint_cat_part(cat, 0, 0) || !gtavi_vp_stock_get(stock, cat, &want) || got == want ||
        (m->vpb_i && got == UINT32_MAX)) {
      continue;  // on the second pass, leave unreadable slots to the final check
    }
    const int32_t k = gtavi_vpb_step_of(m, cat, planned);
    if (k < 0) {
      gtavi_vpb_restore_slot(m, cat, want);
    } else if (m->vpb_out[k] == GTAVI_VPC_APPLIED || m->vpb_out[k] == GTAVI_VPC_ALREADY) {
      m->vpb_done--;
      m->vpb_out[k] = GTAVI_VPC_NOT_RUN;
    }
  }
  return 1;
}

static int gtavi_vpb_wrote(const gtavi_worker_mem* m) {
  for (uint32_t k = 0; k < m->vpb_n; ++k) {
    const uint8_t o = m->vpb_out[k];
    if (o == GTAVI_VPC_APPLIED || o == GTAVI_VPC_FAILED || o == GTAVI_VPC_UNVERIFIED) return 1;
  }
  return 0;
}

// A change may displace even a slot that matched at the press. Before paint, scan again
// and post one put-back per displaced slot, including new steps. Failed steps stay failed.
// A slot can get a planned write, a retry and a put-back. The final scan catches later losses.
static int gtavi_vpb_put_back(gtavi_worker_mem* m) {
  if (!m->vpb_put_back) {
    if (!gtavi_vpb_wrote(m)) {
      m->vpb_put_back = 1u + m->vpb_n;  // no part was changed: nothing of ours to displace
      return 1;
    }
    if (!gtavi_vpb_plan_restore(m)) return 0;
    m->vpb_put_back = 1;
    m->vpb_i = m->vpb_n + 2u;  // the paint step still follows the last part
    m->vpb_retry_i = m->vpb_n;  // a put-back is the slot's last try
  }
  while (m->vpb_put_back - 1u < m->vpb_n) {
    const uint32_t k = m->vpb_put_back++ - 1u;
    if (m->vpb_out[k] != GTAVI_VPC_NOT_RUN) continue;
    const int32_t s = gtavi_vp_slot_of(m, m->vpb_cat[k]);
    if (s < 0) {
      gtavi_vpb_miss(m, k, GTAVI_VPB_MISS_NO_SLOT);
      continue;
    }
    if (gtavi_vpb_post_part(m, k, s, 0)) return 0;
  }
  return 1;
}

// Even a slot that matched at the press can be displaced. Recheck the whole recorded
// set after the last write. Unchanged slots are not steps; a newly missed one is.
static int gtavi_vpb_check_restore(gtavi_worker_mem* m) {
  if (!m->vpb_n && !m->vpb_restore_paint) return 1;
  if (gtavi_vpb_scanning(m)) return 0;
  if (m->vpb_restore_paint) {
    while (m->vpb_verify_i < m->vp_nslots + 2u * GTAVI_PAINT_TRACKED_ZONES) {
      const uint32_t bit = m->vpb_verify_i++ - m->vp_nslots;
      if (!(m->paint_restore_pending & ~m->paint_ours & (1u << bit))) {
        continue;
      }
      const int32_t why = gtavi_paint_check_restored(m, (int32_t)bit);
      m->paint_restore_pending &= ~(1u << bit);
      if (why != GTAVI_PAINT_R_DONE) {
        m->vpb_paint_lost++;
        if (m->paint_restore_result == GTAVI_PAINT_R_DONE) {
          m->paint_restore_result = m->paint_result = why;
          m->vpb_done--;
          gtavi_vpb_set(m, m->vpb_n + 2u, GTAVI_VPC_UNVERIFIED, why);
        }
      }
      return 0;  // one colour pair or finish per tick
    }
  }
  const gtavi_vparts_stock* stock = gtavi_vp_rec(m);
  const uint32_t planned = m->vpb_n;
  for (uint32_t s = 0; s < m->vp_nslots; ++s) {
    const uint32_t ci = m->vp_slot_cat[s];
    const uint32_t cat = m->vp_cat[ci];
    const uint32_t got = (uint32_t)m->vp_cat_read[ci];
    const int32_t k = gtavi_vpb_step_of(m, cat, planned);
    if (k >= 0) {
      if (m->vpb_out[k] == GTAVI_VPC_APPLIED || m->vpb_out[k] == GTAVI_VPC_ALREADY)
        gtavi_vpb_compare(m, (uint32_t)k, got, m->vpb_tok[k], 0);
      continue;
    }
    uint32_t want;
    if (!gtavi_paint_cat_part(cat, 0, 0) && gtavi_vp_stock_get(stock, cat, &want) && got != want) {
      gtavi_vpb_restore_slot(m, cat, want);
      gtavi_vpb_set(m, m->vpb_n - 1u, got == UINT32_MAX ? GTAVI_VPC_UNVERIFIED : GTAVI_VPC_FAILED,
                    got == UINT32_MAX ? GTAVI_PAINT_R_READ_FAILED : GTAVI_VP_R_DIFFERENT);
    }
  }
  return 1;
}

// A recorded paint category is a coat (the Sheen rows): a slot like the others, but only its own
// row puts it back. 1 when the restore's last scan found one that is not the car's own; one that
// scan could not read is a failed step.
static int gtavi_vpb_coat_left(gtavi_worker_mem* m) {
  const gtavi_vparts_stock* stock = gtavi_vp_rec(m);
  int left = 0;
  for (uint32_t s = 0; s < m->vp_nslots; ++s) {
    const uint32_t ci = m->vp_slot_cat[s];
    const uint32_t got = (uint32_t)m->vp_cat_read[ci];
    uint32_t want;
    int32_t z;
    if (!gtavi_paint_cat_part(m->vp_cat[ci], &z, 0) ||
        !gtavi_vp_stock_get(stock, m->vp_cat[ci], &want) || got == stock->coat[z]) {
      continue;
    }
    if (got == UINT32_MAX) {
      gtavi_vpb_restore_slot(m, m->vp_cat[ci], want);
      gtavi_vpb_set(m, m->vpb_n - 1u, GTAVI_VPC_UNVERIFIED, GTAVI_PAINT_R_READ_FAILED);
    } else {
      left = 1;
    }
  }
  return left;
}

// The slots that the restore's final read found different from the as-found record. They are kept
// as the batch ends, so the row names only what that read showed.
//
// A step still counts as failed, but is not named, when its slot now reads as found (another change
// put it back) or when its final read failed: nothing then says that the part is off. A refusal or
// a missing slot leads with its own reason. When the final read of the leading failure failed, that
// is the reason shown, whatever its write did earlier. Runs after gtavi_vpb_first_fail.
static void gtavi_vpb_note_missed(gtavi_worker_mem* m) {
  m->vpb_missed_cat = m->vpb_missed_more = 0;
  int led = 0;
  for (uint32_t k = 0; k < m->vpb_n; ++k) {
    const uint8_t o = m->vpb_out[k];
    if (o <= GTAVI_VPC_ALREADY) {
      continue;
    }
    if (o != GTAVI_VPC_FAILED && o != GTAVI_VPC_UNVERIFIED) {
      if (!led) {
        return;
      }
      continue;
    }
    const int32_t s = gtavi_vp_slot_of(m, m->vpb_cat[k]);
    const uint32_t got = s < 0 ? UINT32_MAX : (uint32_t)m->vp_cat_read[m->vp_slot_cat[s]];
    if (!led && got == UINT32_MAX) {
      m->vpb_first_fail = GTAVI_PAINT_R_READ_FAILED;
    }
    led = 1;
    if (got == UINT32_MAX || got == m->vpb_tok[k]) {
      continue;
    }
    if (m->vpb_missed_cat) {
      m->vpb_missed_more++;
    } else {
      m->vpb_missed_cat = m->vpb_cat[k];
    }
  }
}

static void gtavi_vpb_post_paint(gtavi_worker_mem* m, uint32_t step, int32_t zone, int32_t req) {
  gtavi_vpb_zone_bit = 1u << zone;
  gtavi_vpb_paint_before = m->paint_installs + m->paint_removes;
  m->paint_req_zone = zone;
  m->paint_req_veh[0] = m->vpb_veh[0];
  m->paint_req_veh[1] = m->vpb_veh[1];
  m->paint_request = req;
  m->vpb_posted = 1;
  m->vpb_post_step = step;
}

static void gtavi_vpb_post_palette(gtavi_worker_mem* m, int32_t z, int explicit_coat) {
  const uint32_t step = m->vpb_n + (uint32_t)z;
  if (explicit_coat) {
    // Older builds can carry a palette base and a separate, different coat.
    m->paint_raw_part = GTAVI_PAINT_PART_COLOUR;
    m->paint_raw_token = gtavi_paint_tokens[z][m->vpb_paint[z]];
    gtavi_vpb_post_paint(m, step, z, GTAVI_PAINT_REQ_RAW);
  } else {
    m->paint_req_index = m->vpb_paint[z];
    gtavi_vpb_post_paint(m, step, z, GTAVI_PAINT_REQ_SET);
  }
}

// Read a run of likely matches together. Only a live read can settle a step. A changed
// token updates the cache, leaving the ordinary request and its own checks for the next tick.
static int gtavi_vpb_read_matches(gtavi_worker_mem* m) {
  if (m->vpb_origin != GTAVI_VPB_FROM_BUILD || !m->vpb_model || m->vpb_model != m->vp_model ||
      !m->vpb_i || m->vpb_i + 1 >= m->vpb_n || m->vp_rf_active || !gtavi_vp_bound(m)) {
    return 0;
  }
  const uint64_t start = gtavi_tsc();
  const uint32_t before = m->vp_readbacks;
  for (uint32_t n = 0; m->vpb_i < m->vpb_n; ++n) {
    const uint32_t k = gtavi_vpb_order[m->vpb_i];
    if (gtavi_paint_cat_part(m->vpb_cat[k], 0, 0) || m->vpb_kind[k] == GTAVI_VPARTS_AS_FOUND) {
      return n != 0;
    }
    const int32_t s = gtavi_vp_slot_of(m, m->vpb_cat[k]);
    if (s < 0) {
      return n != 0;
    }
    const uint32_t ci = m->vp_slot_cat[s], token = m->vpb_tok[k];
    if ((uint32_t)m->vp_cat_read[ci] != token || (token && gtavi_vp_index_of(m, ci, token, 1) < 0)) {
      return n != 0;
    }
    if (n && (gtavi_vparts_batch_stopping(m) || !gtavi_vpb_here(m))) {
      gtavi_vpb_cancel(m);
      return 1;
    }
    if (n && (gtavi_paint_busy(m) || !gtavi_vp_rb_room(m, m->vp_readbacks - before, start))) {
      return 1;
    }
    if (!gtavi_vpb_check_fitted(m, k, s)) {
      return 1;
    }
    ++m->vpb_i;
    if (m->vpb_out[k] != GTAVI_VPC_ALREADY) {
      return 1;
    }
  }
  return 1;
}

// Whether the player now uses another car than the run's, also one behind the same handle.
static int gtavi_vpb_other_car(gtavi_worker_mem* m) {
  uint64_t veh[2];
  if (m->vpb_origin == GTAVI_VPB_FROM_BUILD || m->release_all ||
      gtavi_all_off_selects(m, GTAVI_RELEASE_STOP) || !m->entity_resolver ||
      !gtavi_player_ped_ptr(m) || !gtavi_player_using(m, veh) || !(veh[0] || veh[1])) {
    return 0;
  }
  const uint8_t* ent = gtavi_entity_ptr(m, veh);
  return !gtavi_same_veh(veh, m->vpb_veh) ||
         (ent && ((uintptr_t)ent != m->vpb_ent ||
                  *(const uint32_t*)(ent + GTAVI_ENTITY_ID_OFFSET) != m->vp_id));
}

GTAVI_SHARED void gtavi_vparts_batch_step(gtavi_worker_mem* m) {
  if (!m->vpb_active) {
    // Retain the last summary, but retire its row feedback when it stops describing this car.
    if (m->core.state.open && !m->release_all && m->vpb_result_tick &&
        m->vpb_result != GTAVI_VPB_CANCELLED && gtavi_recent(m, m->vpb_result_tick) &&
        !gtavi_vpb_here(m)) {
      m->vpb_result_tick = 0;
    }
    return;
  }
  const int posted_paint = m->vpb_posted && gtavi_vpb_paint_step(m);
  const int undo_paint = posted_paint && !m->paint_request &&
                         m->paint_kind == GTAVI_PAINT_KIND_BUILD_ROLLBACK;
  if (undo_paint && m->paint_bundle_held) {
    return;  // the in-flight paint step has not settled its rollback
  }
  if (undo_paint || gtavi_vparts_batch_stopping(m)) {
    gtavi_vpb_changed = gtavi_vpb_other_car(m);
    gtavi_vpb_cancel(m);
    return;
  }
  if (gtavi_paint_busy(m)) {
    return;  // ours (or another request) still running: one change at a time
  }
  // A parts poll happens after this tick's batch. Its interrupted receipt still counts if
  // the original vehicle returns before the batch can consume it on the following tick.
  if ((m->vpb_posted && !posted_paint && m->vp_result == GTAVI_PAINT_R_UNCONFIRMED) ||
      !gtavi_vpb_here(m)) {
    gtavi_vpb_changed = gtavi_vpb_other_car(m);
    gtavi_vpb_cancel(m);
    return;
  }
  if (m->vpb_origin == GTAVI_VPB_FROM_RESTORE_ALL && !m->vpb_i && !gtavi_vpb_plan_restore(m)) {
    return;
  }
  if (m->vpb_posted) {
    m->vpb_posted = 0;
    const uint32_t step = m->vpb_post_step;
    if (!posted_paint) {
      const uint8_t o = gtavi_vpc_of(m->vp_result, m->vp_op_noop);
      if (m->vpb_raw_mask[step / 32u] & (1u << (step % 32u))) {
        if (o == GTAVI_VPC_APPLIED || o == GTAVI_VPC_ALREADY) {
          m->vpb_raw_read++;
        } else {
          m->vpb_raw_not++;
        }
      }
      gtavi_vpb_set(m, step, o, m->vp_result);
    } else {
      const uint8_t o = gtavi_vpc_of(m->paint_result, (int)m->paint_raw_noop);
      // Only a submitted change can arrive late and undo a later match in its zone.
      if (m->vpb_origin == GTAVI_VPB_FROM_BUILD && o != GTAVI_VPC_APPLIED && o != GTAVI_VPC_ALREADY &&
          m->paint_installs + m->paint_removes != gtavi_vpb_paint_before) {
        gtavi_vpb_unsettled_zones |= gtavi_vpb_zone_bit;
      }
      gtavi_vpb_set(m, step, o, m->paint_result);
    }
  }
  if (gtavi_vpb_read_matches(m)) return;
  const uint32_t before = m->vp_readbacks;
  const uint64_t rb_t0 = gtavi_tsc();
  while (m->vpb_i < m->vpb_n) {
    const uint32_t reads = m->vp_readbacks - before;
    // A raw install can need a second read in this tick after the unlisted check.
    if (reads && (reads + !!m->build_raw_enabled >= GTAVI_VPARTS_READBACKS_PER_TICK ||
                  gtavi_tsc() - rb_t0 > GTAVI_VPARTS_RB_BUDGET_CYCLES)) {
      return;
    }
    const uint32_t k = gtavi_vpb_order[m->vpb_i];
    int32_t pz = 0, pp = 0;
    if (gtavi_paint_cat_part(m->vpb_cat[k], &pz, &pp)) {
      if (reads) {
        return;
      }
      if (pz < GTAVI_PAINT_ZONES && m->vpb_paint_out[pz] == GTAVI_VPC_NOT_RUN) {
        gtavi_vpb_post_palette(m, pz, pp == GTAVI_PAINT_PART_LAYER);
        return;  // base before the first coat or finish, without consuming that item
      }
      m->vpb_i++;
      if (m->vpb_kind[k] == GTAVI_VPARTS_AS_FOUND) {
        gtavi_vpb_set(m, k, GTAVI_VPC_MISSING, GTAVI_VP_R_MISSING);  // paint keeps no as-found
        continue;
      }
      // A saved list is user data: install files a token under its own category, so one that is
      // not an enabled item of the saved category would change another category untracked.
      uint32_t ic = 0, il = 0;
      if (m->vpb_kind[k] == GTAVI_VPARTS_FIT &&
          (!gtavi_vp_item_info(m, m->vpb_tok[k], &ic, &il, 0) || ic != m->vpb_cat[k])) {
        gtavi_vpb_miss(m, k, GTAVI_VPB_MISS_NOT_ITEM);
        continue;
      }
      m->paint_raw_part = pp;
      m->paint_raw_token = m->vpb_kind[k] == GTAVI_VPARTS_FIT ? m->vpb_tok[k] : 0u;
      gtavi_vpb_post_paint(m, k, pz, GTAVI_PAINT_REQ_RAW);
      return;
    }
    m->vpb_i++;
    const int32_t s = gtavi_vpb_slot(m, k);
    if (s < 0) {
      if (m->vpb_out[k] == GTAVI_VPC_NOT_RUN) {
        gtavi_vpb_miss(m, k, GTAVI_VPB_MISS_NO_SLOT);
      }
      continue;
    }
    if (gtavi_vpb_post_part(m, k, s, 1)) {
      return;
    }
  }
  if (m->vp_readbacks != before) {
    return;  // palette, retries and final verification start with a fresh budget
  }
  while (m->vpb_i < m->vpb_n + 2u) {
    const uint32_t z = m->vpb_i++ - m->vpb_n;
    if (m->vpb_paint_out[z] != GTAVI_VPC_NOT_RUN) {
      continue;
    }
    gtavi_vpb_post_palette(m, (int32_t)z, 0);
    return;
  }
  // Each part step whose change did not read back is read once more (a late readback counts) and
  // otherwise goes on once more; a buildraw install is never repeated.
  while (m->vpb_retry_i < m->vpb_n) {
    const uint32_t k = m->vpb_retry_i++;
    if (m->vpb_out[k] != GTAVI_VPC_FAILED || gtavi_paint_cat_part(m->vpb_cat[k], 0, 0) ||
        (m->vpb_raw_mask[k / 32u] & (1u << (k % 32u)))) {
      continue;
    }
    const int32_t s = gtavi_vp_slot_of(m, m->vpb_cat[k]);
    if (s < 0) {
      continue;
    }
    m->vpb_failed--;  // re-tallied by its new outcome
    m->vpb_retries++;
    const uint32_t expected = m->vpb_kind[k] == GTAVI_VPARTS_FIT ? m->vpb_tok[k] : 0u;
    if (m->vpb_kind[k] != GTAVI_VPARTS_AS_FOUND &&
        (uint32_t)gtavi_vp_readback(m, m->vpb_veh, m->vpb_cat[k]) == expected) {
      gtavi_vp_record_slot(m, (uint32_t)s, (int32_t)expected);
      m->vpb_late++;
      gtavi_vpb_set(m, k, GTAVI_VPC_APPLIED, GTAVI_VP_R_DONE);
    } else {
      gtavi_vpb_post_part(m, k, s, 0);
    }
    // A late match also spent a read. Resume retries or final verification on a fresh tick.
    return;
  }
  if (m->vpb_i == m->vpb_n + 2u) {
    if (m->vpb_origin == GTAVI_VPB_FROM_RESTORE_ALL && !gtavi_vpb_put_back(m)) return;
    m->vpb_i++;
    // The whole car's restore ends with the paint the menu still owns on this car.
    if (m->vpb_origin == GTAVI_VPB_FROM_RESTORE_ALL && m->vpb_restore_paint) {
      if (gtavi_vpb_paint_owed(m)) {
        m->paint_restore_only = 0;
        m->paint_request = GTAVI_PAINT_REQ_RESTORE;
        m->vpb_posted = 1;
        m->vpb_post_step = m->vpb_n + 2u;
        return;
      }
      m->vpb_restore_paint = 0;  // nothing owed any more: not a step
    }
  }
  if (m->vpb_origin == GTAVI_VPB_FROM_RESTORE_ALL ? !gtavi_vpb_check_restore(m)
                                                  : !gtavi_vpb_verify(m)) {
    return;
  }
  const int coat_left = m->vpb_origin == GTAVI_VPB_FROM_RESTORE_ALL && gtavi_vpb_coat_left(m);
  if (m->vpb_failed) {
    gtavi_vpb_first_fail(m);  // a retried step that came right no longer names the failure
    if (m->vpb_origin == GTAVI_VPB_FROM_RESTORE_ALL) {
      gtavi_vpb_note_missed(m);
    }
  }
  int complete = !m->vpb_failed;
  if (complete && m->vpb_origin == GTAVI_VPB_FROM_RESTORE_ALL) {
    const uint32_t lacks = gtavi_vp_rec(m)->incomplete;
    if (lacks & GTAVI_VPARTS_LACKS_PARTS) {
      m->vpb_first_fail = GTAVI_VP_R_NO_RECORD;
      complete = 0;
    } else if (coat_left || (lacks && gtavi_vpb_steps(m))) {
      // Without a step or a coat that differs, "Nothing changed" is true.
      m->vpb_first_fail = GTAVI_PAINT_R_NOTHING;
      complete = 0;
    }
  }
  gtavi_vpb_finish(m, complete ? GTAVI_VPB_DONE : GTAVI_VPB_INCOMPLETE);
}

static int32_t gtavi_vpa_refusal(const gtavi_worker_mem* m, const gtavi_vparts_choice* list, int n,
                                 int32_t p0, int32_t p1) {
  if (m->release_all || !gtavi_vp_bound(m)) {
    return GTAVI_VPA_X_UNAVAILABLE;
  }
  if (n < 0 || n > (int)GTAVI_VPARTS_MAX_SLOTS || (n > 0 && !list) ||
      (n == 0 && p0 < 0 && p1 < 0) || p0 >= GTAVI_PAINT_COLOUR_COUNT ||
      p1 >= GTAVI_PAINT_COLOUR_COUNT) {
    return GTAVI_VPA_X_LIST;
  }
  for (int i = 0; i < n; ++i) {
    const int32_t kind = list[i].kind;
    const uint32_t tok = list[i].token;
    if (kind < GTAVI_VPARTS_FIT || kind > GTAVI_VPARTS_AS_FOUND ||
        (kind == GTAVI_VPARTS_FIT && (tok == 0 || tok == 0xffffffffu))) {
      return GTAVI_VPA_X_LIST;  // UNKNOWN is never applied; a FIT needs a real token
    }
    for (int j = 0; j < i; ++j) {
      if (list[j].cat_hash == list[i].cat_hash) {
        return GTAVI_VPA_X_LIST;  // one choice per category
      }
    }
  }
  if (m->vpb_active || gtavi_paint_busy(m)) {
    return GTAVI_VPA_X_BUSY;
  }
  if (m->vp_state != GTAVI_VP_READY || !m->vp_ent || !gtavi_same_veh(m->vp_veh, m->cur_veh)) {
    return GTAVI_VPA_X_NOT_READY;
  }
  return GTAVI_VPA_X_NONE;
}

const char* gtavi_vparts_apply_refused(void* user) {
  const gtavi_worker_mem* m = (const gtavi_worker_mem*)user;
  if (!m || !m->vpb_refusal || !gtavi_recent(m, m->vpb_refusal_tick)) {
    return 0;
  }
  return m->vpb_refusal == GTAVI_VPA_X_BUSY        ? "Another change to this car is still running"
         : m->vpb_refusal == GTAVI_VPA_X_NOT_READY ? "This car's parts are not read yet; try again"
         : m->vpb_refusal == GTAVI_VPA_X_LIST      ? "This build's saved list cannot be applied"
                                                   : "Not available now";
}

void gtavi_vparts_apply_model(void* user, uint64_t model) {
  gtavi_worker_mem* m = (gtavi_worker_mem*)user;
  if (m->vpb_active && m->vpb_origin == GTAVI_VPB_FROM_BUILD && !m->vpb_posted && !m->vpb_i) {
    m->vpb_model = model;  // only before the batch's first step
  }
}

static void gtavi_vpb_start(gtavi_worker_mem* m, const gtavi_vparts_choice* list, int n, int32_t p0,
                            int32_t p1);

// A batch must not take a temporary preview as the original paint for Restore.
static int gtavi_vpb_preview_here(const gtavi_worker_mem* m) {
  return m->paint_pv_state != GTAVI_PPV_IDLE && gtavi_same_veh(m->vp_veh, m->paint_pv_veh);
}

int gtavi_vparts_apply(void* user, const gtavi_vparts_choice* list, int n, const int32_t paint[2]) {
  gtavi_worker_mem* m = (gtavi_worker_mem*)user;
  const int32_t p0 = paint ? paint[0] : -1;
  const int32_t p1 = paint ? paint[1] : -1;
  if (!m) {
    return 0;
  }
  int32_t why = gtavi_vpa_refusal(m, list, n, p0, p1);
  if (!why && gtavi_vpb_preview_here(m)) {
    int paints = p0 >= 0 || p1 >= 0;
    for (int i = 0; i < n && !paints; ++i) {
      paints = gtavi_paint_cat_part(list[i].cat_hash, 0, 0);
    }
    if (paints) {
      why = GTAVI_VPA_X_BUSY;
    }
  }
  if (why) {
    m->vpb_refusal = why;
    m->vpb_refusal_tick = m->tick_count ? m->tick_count : 1u;
    return 0;
  }
  gtavi_vpb_start(m, list, n, p0, p1);
  return 1;
}

static void gtavi_vpb_start(gtavi_worker_mem* m, const gtavi_vparts_choice* list, int n, int32_t p0,
                            int32_t p1) {
  // The shared outcomes belong only to the newly admitted batch. The caller binds its row.
  gtavi_build_bind(GTAVI_SB_APPLY, -1);
  if (m->bs_result == GTAVI_BS_R_DONE || m->bs_result == GTAVI_BS_R_PARTIAL) {
    m->bs_result = 0;
  }
  m->vpb_refusal = GTAVI_VPA_X_NONE;
  m->vpb_restore_paint = 0;
  m->vpb_put_back = 0;
  m->vpb_missed_cat = m->vpb_missed_more = 0;
  for (int i = 0; i < n; ++i) {
    m->vpb_cat[i] = list[i].cat_hash;
    m->vpb_tok[i] = list[i].kind == GTAVI_VPARTS_FIT ? list[i].token : 0u;
    m->vpb_kind[i] = (uint8_t)list[i].kind;
    m->vpb_out[i] = GTAVI_VPC_NOT_RUN;
  }
  gtavi_vpb_build_order(list, n);
  // A build that kept a zone's colour as an item puts that back as saved: its palette step (the
  // older form, which an off-palette colour could not carry) is not run as well.
  int32_t pal[2] = {p0 < 0 ? -1 : p0, p1 < 0 ? -1 : p1};
  for (int i = 0; i < n; ++i) {
    int32_t z = 0, part = 0;
    if (gtavi_paint_cat_part(list[i].cat_hash, &z, &part) && part == GTAVI_PAINT_PART_COLOUR &&
        z < 2) {
      pal[z] = -1;
    }
  }
  m->vpb_paint[0] = pal[0];
  m->vpb_paint[1] = pal[1];
  m->vpb_paint_out[0] = pal[0] < 0 ? -1 : GTAVI_VPC_NOT_RUN;
  m->vpb_paint_out[1] = pal[1] < 0 ? -1 : GTAVI_VPC_NOT_RUN;
  m->vpb_miss_n = 0;
  m->vpb_n = (uint32_t)n;
  m->vpb_i = 0;
  m->vpb_verify_i = 0;
  gtavi_vpb_record_i = 0;
  m->vpb_retry_i = 0;
  m->vpb_model = 0;
  for (uint32_t w = 0; w < (GTAVI_VPARTS_MAX_SLOTS + 31u) / 32u; ++w) m->vpb_raw_mask[w] = 0;
  gtavi_vpb_unsettled_zones = 0;
  gtavi_vpb_unsettled_retry = 0;
  gtavi_vpb_changed = 0;
  gtavi_vpb_sync_checks(m, 1);
  m->vpb_done = 0;
  m->vpb_failed = 0;
  m->vpb_first_fail = 0;
  m->vpb_result = 0;
  m->vpb_posted = 0;
  m->vpb_veh[0] = m->vp_veh[0];
  m->vpb_veh[1] = m->vp_veh[1];
  m->vpb_ent = m->vp_ent;
  m->vpb_bind_gen = m->vp_bind_gen;
  m->vpb_origin = GTAVI_VPB_FROM_BUILD;
  m->vpb_active = 1;
}

void gtavi_vparts_apply_summary(void* user, gtavi_vparts_summary* out) {
  const gtavi_worker_mem* m = (const gtavi_worker_mem*)user;
  if (!out) {
    return;
  }
  gtavi_vparts_summary z = {0};
  z.paint_out[0] = -1;
  z.paint_out[1] = -1;
  if (m && (m->vpb_active || m->vpb_result)) {
    z.result = m->vpb_active ? GTAVI_VPB_RUNNING : m->vpb_result;
    z.n = m->vpb_n;
    for (uint32_t i = 0; i < m->vpb_n && i < GTAVI_VPARTS_MAX_SLOTS; ++i) {
      const uint8_t o = m->vpb_out[i];
      z.applied += o == GTAVI_VPC_APPLIED;
      z.already += o == GTAVI_VPC_ALREADY;
      z.missing += o == GTAVI_VPC_MISSING;
      z.refused += o == GTAVI_VPC_REFUSED;
      z.failed += o == GTAVI_VPC_FAILED;
      z.unverified += o == GTAVI_VPC_UNVERIFIED;
      z.not_run += o == GTAVI_VPC_NOT_RUN;
    }
    z.paint_out[0] = m->vpb_paint_out[0];
    z.paint_out[1] = m->vpb_paint_out[1];
  }
  *out = z;
}

int gtavi_vparts_apply_outcome(void* user, int i) {
  const gtavi_worker_mem* m = (const gtavi_worker_mem*)user;
  return (m && i >= 0 && (uint32_t)i < m->vpb_n) ? m->vpb_out[i] : -1;
}

void gtavi_vparts_apply_op(void* user, gtavi_op_state* out) {
  gtavi_vparts_origin_op(user, GTAVI_VPB_FROM_BUILD, out);
}

static int gtavi_max_upgrade_here(const gtavi_worker_mem* m) {
  return m->vpb_ent == m->vp_ent && m->vpb_bind_gen == m->vp_bind_gen &&
         gtavi_same_veh(m->vpb_veh, m->cur_veh);
}

void gtavi_vparts_origin_op(void* user, int32_t origin, gtavi_op_state* out) {
  const gtavi_worker_mem* m = (const gtavi_worker_mem*)user;
  if (!m || !out || m->vpb_origin != origin) {
    return;
  }
  if (origin == GTAVI_VPB_FROM_MAX_UPGRADE && !gtavi_max_upgrade_here(m)) {
    return;
  }
  if (m->vpb_active) {
    if (m->paint_bundle_held && m->paint_kind == GTAVI_PAINT_KIND_BUILD_ROLLBACK) {
      out->status = GTAVI_STATUS_LOADING;
      out->progress = -1;
      out->text = "Putting the paint back";
      return;
    }
    if (origin == GTAVI_VPB_FROM_RESTORE_ALL && !m->vpb_i) {
      return;  // the press's read shows nothing: a car already as found never looks restored
    }
    // A saved build can have every step in place and still lose one on the final walk.
    // Count both passes on one scale, keeping the result tied to the final readbacks.
    const int build = origin == GTAVI_VPB_FROM_BUILD;
    const uint32_t steps = gtavi_vpb_steps(m);
    const uint32_t checks = origin == GTAVI_VPB_FROM_RESTORE_ALL
                                ? m->vp_nslots + 2u * GTAVI_PAINT_TRACKED_ZONES
                                : m->vpb_n + GTAVI_PAINT_ZONES * 2u;
    if (m->vpb_verify_i) {
      out->status = GTAVI_STATUS_LOADING;
      const uint32_t prior = build ? steps : 0u;
      out->progress = (int32_t)((prior + m->vpb_verify_i) * 1000u / (prior + checks));
      out->text = "Checking the fitted parts and paint";
      return;
    }
    const uint32_t total = build ? steps + checks : steps;
    out->status = m->vpb_i == 0 ? GTAVI_STATUS_PENDING : GTAVI_STATUS_LOADING;
    out->progress = total ? (int32_t)(m->vpb_done * 1000u / total) : -1;
    const int paint = m->vpb_posted && gtavi_vpb_paint_step(m);
    out->text = origin == GTAVI_VPB_FROM_RESTORE_ALL
                    ? (paint ? "Putting the paint back" : "Putting parts back")
                : paint ? "Applying paint"
                        : "Applying parts";
    return;
  }
  if (!m->vpb_result || !gtavi_recent(m, m->vpb_result_tick)) {
    return;
  }
  if (gtavi_vpb_unrecorded(m)) {
    out->status = GTAVI_STATUS_PARTIAL;
    out->text = gtavi_vpb_unrecorded_text(m);
    return;
  }
  out->status = m->vpb_result == GTAVI_VPB_DONE        ? GTAVI_STATUS_DONE
                : m->vpb_result == GTAVI_VPB_CANCELLED ? GTAVI_STATUS_CANCELLED
                                                       : GTAVI_STATUS_FAILED;
  out->text = m->vpb_result == GTAVI_VPB_INCOMPLETE ? gtavi_vp_why(m->vpb_first_fail) : 0;
  if (m->vpb_result == GTAVI_VPB_CANCELLED && gtavi_vpb_changed) {
    out->text = "Vehicle changed";
  }
  if (origin != GTAVI_VPB_FROM_BUILD && m->vpb_result == GTAVI_VPB_INCOMPLETE) {
    out->status = m->vpb_done ? GTAVI_STATUS_PARTIAL : GTAVI_STATUS_FAILED;
    const uint32_t steps = gtavi_vpb_steps(m);
    if (steps < 10u) {  // "PARTIAL 9/9" fills the row tag; the toast carries larger counts.
      out->count = (int32_t)m->vpb_done;
      out->total = (int32_t)steps;
    }
    if (origin == GTAVI_VPB_FROM_RANDOM_PAINT) {
      if (m->vpb_first_fail == GTAVI_VP_R_DIFFERENT || m->vpb_first_fail == GTAVI_PAINT_R_FAILED) {
        out->text = m->vpb_paint_out[0] > GTAVI_VPC_ALREADY ? "Primary color not confirmed"
                                                            : "Secondary color not confirmed";
      } else {
        const int32_t f = m->vpb_first_fail;
        const char* why =
            f > 0 && f < (int32_t)(sizeof(k_paint_why) / sizeof(k_paint_why[0])) ? k_paint_why[f]
                                                                                 : 0;
        out->text = why ? why : "The game did not apply it";
      }
    } else if (origin == GTAVI_VPB_FROM_RESTORE_ALL && m->vpb_first_fail == GTAVI_VP_R_FAILED) {
      out->text = "The game did not apply it";
    } else if (origin == GTAVI_VPB_FROM_RESTORE_ALL && m->vpb_first_fail == GTAVI_VP_R_MISSING) {
      // The car's own category, with no place in its list.
      out->text = "Some parts are not listed";
    }
  }
}

uint32_t gtavi_vparts_restore_missed(void* user, uint32_t* label, int32_t* others) {
  const gtavi_worker_mem* m = (const gtavi_worker_mem*)user;
  if (!m || m->vpb_active || m->vpb_origin != GTAVI_VPB_FROM_RESTORE_ALL ||
      m->vpb_result != GTAVI_VPB_INCOMPLETE || !gtavi_recent(m, m->vpb_result_tick) ||
      !m->vpb_missed_cat) {
    return 0;
  }
  if (label) {
    *label = gtavi_vp_slot_label_key(m->vpb_missed_cat);
  }
  if (others) {
    *others = (int32_t)m->vpb_missed_more;
  }
  return m->vpb_missed_cat;
}

// --- Mod Shop's one-press rows, over the batch. ---

// The stock shop's cash price of a part (catalog_part_prices.h), 0 when it has none.
static uint32_t gtavi_part_price(uint32_t token) {
  uint32_t lo = 0, hi = GTAVI_PART_PRICE_COUNT;
  while (lo < hi) {
    const uint32_t mid = lo + (hi - lo) / 2u;
    if (gtavi_part_price_tokens[mid] < token) {
      lo = mid + 1u;
    } else {
      hi = mid;
    }
  }
  return lo < GTAVI_PART_PRICE_COUNT && gtavi_part_price_tokens[lo] == token ? gtavi_part_prices[lo]
                                                                             : 0u;
}

GTAVI_SHARED int gtavi_vp_keep_fitted(uint32_t fitted, uint32_t want) {
  if (!fitted || fitted == UINT32_MAX) return 0;
  if (fitted == want) return 1;
  const uint32_t price = gtavi_part_price(want);
  return price && gtavi_part_price(fitted) >= price;
}

#define GTAVI_MAX_UPGRADE_CAP (GTAVI_UPGRADE_SLOT_COUNT + GTAVI_UPGRADE_CHOSEN_COUNT)
_Static_assert(GTAVI_MAX_UPGRADE_CAP <= GTAVI_VPARTS_MAX_SLOTS, "one batch fits Max Upgrade");
_Static_assert(GTAVI_MAX_UPGRADE_CAP ==
                   sizeof(((gtavi_max_upgrade_card*)0)->rows) / sizeof(gtavi_max_upgrade_row),
               "show every upgrade");

// One pass over the token list for all six slots, in the same order for preview and apply.
// The availability query needs only the first match. Unlisted parts can be kept, never offered.
static int gtavi_vp_max_upgrade_list(const gtavi_worker_mem* m, gtavi_vparts_choice* out,
                                     gtavi_max_upgrade_card* card) {
  // Large aggregate initializers can emit a libc memset in the freestanding worker.
  uint32_t words[(GTAVI_VPARTS_MAX_CATS + 3u) / 4u];
  gtavi_zero_u32(words, (m->vp_ncat + 3u) / 4u);
  uint8_t* slot = (uint8_t*)words;  // category index to one-based offer
  struct {
    uint32_t cat, fitted, fitted_label, token, label, price;
  } offer[GTAVI_MAX_UPGRADE_CAP];
  for (uint32_t u = 0; u < GTAVI_MAX_UPGRADE_CAP; ++u) {
    offer[u].token = 0;
    const uint32_t cat = u < GTAVI_UPGRADE_SLOT_COUNT
                             ? gtavi_upgrade_slots[u]
                             : gtavi_upgrade_chosen[u - GTAVI_UPGRADE_SLOT_COUNT][0];
    const int32_t s = gtavi_vp_slot_of(m, cat);
    if (s < 0) continue;
    const uint32_t ci = m->vp_slot_cat[s];
    slot[ci] = (uint8_t)(u + 1);
    offer[u].cat = cat;
    offer[u].fitted = (uint32_t)m->vp_cat_read[ci];
    offer[u].fitted_label = 0;
    offer[u].price = 0;
  }
  for (uint32_t i = 0; i < m->vp_n; ++i) {
    const uint32_t idx = slot[m->vp_tcat[i]];
    if (!idx) continue;
    const uint32_t u = idx - 1;
    const uint32_t token = m->vp_tok[i];
    const int fitted = token == offer[u].fitted;
    if (fitted && card) offer[u].fitted_label = gtavi_vp_part_label[i];
    if (m->vp_unlisted[i / 32u] & (1u << (i % 32u))) continue;
    if (u < GTAVI_UPGRADE_SLOT_COUNT) {
      const uint32_t price = gtavi_part_price(token);
      if (!price || price < offer[u].price || (price == offer[u].price && !fitted)) continue;
      offer[u].price = price;
    } else if (token != gtavi_upgrade_chosen[u - GTAVI_UPGRADE_SLOT_COUNT][1]) {
      continue;
    }
    if (!out && !card) return 1;
    offer[u].token = token;
    offer[u].label = gtavi_vp_part_label[i];
  }
  int n = 0;
  for (uint32_t u = 0; u < GTAVI_MAX_UPGRADE_CAP; ++u) {
    const uint32_t target = offer[u].token;
    if (!target) continue;
    const uint32_t cat = offer[u].cat;
    if (card) {
      const int keep = gtavi_vp_keep_fitted(offer[u].fitted, target);
      card->rows[n] = (gtavi_max_upgrade_row){cat, gtavi_vp_slot_label_key(cat),
                                              keep ? offer[u].fitted : target,
                                              keep ? offer[u].fitted_label : offer[u].label,
                                              keep ? GTAVI_VPC_ALREADY : GTAVI_VPC_NOT_RUN};
    } else {
      out[n].cat_hash = cat;
      out[n].token = target;
      out[n].kind = GTAVI_VPARTS_FIT;
    }
    ++n;
  }
  return n;
}

// These rows need the car's parts read (the batch runs on that list): asking starts the read, and
// on the Quick Wheel, which asks for every slot it shows, keeps it going.
GTAVI_SHARED const char* gtavi_vp_shop_unavailable(gtavi_worker_mem* m) {
  m->vp_shop_tick = m->tick_count + 1u;
  const char* why = gtavi_vparts_unavailable(m);
  if (why) {
    return why;
  }
  if (m->vpb_active) {
    return "Another change to this car is still running";
  }
  if (m->vp_state != GTAVI_VP_READY || !gtavi_same_veh(m->vp_veh, m->cur_veh)) {
    m->vp_want = 1;
    return "Reading this vehicle's parts";
  }
  return 0;
}

const char* gtavi_vparts_max_upgrade_unavailable(void* user) {
  gtavi_worker_mem* m = (gtavi_worker_mem*)user;
  if (!m) {
    return "Not available now";
  }
  if (m->vpb_active && m->vpb_origin == GTAVI_VPB_FROM_MAX_UPGRADE) {
    return 0;  // its own run: the row shows it
  }
  const char* why = gtavi_vp_shop_unavailable(m);
  if (why) {
    return why;
  }
  return gtavi_vp_max_upgrade_list(m, 0, 0) ? 0 : "No listed parts match Max Upgrade";
}

int gtavi_vparts_max_upgrade(void* user) {
  gtavi_worker_mem* m = (gtavi_worker_mem*)user;
  if (!m || gtavi_vp_shop_unavailable(m)) {
    return 0;
  }
  gtavi_vparts_choice list[GTAVI_MAX_UPGRADE_CAP];
  const int n = gtavi_vp_max_upgrade_list(m, list, 0);
  if (!n || !gtavi_vparts_apply(m, list, n, 0)) {
    return 0;
  }
  m->vpb_origin = GTAVI_VPB_FROM_MAX_UPGRADE;
  return 1;
}

int gtavi_vparts_max_upgrade_info(void* user, gtavi_max_upgrade_card* card) {
  const gtavi_worker_mem* m = (const gtavi_worker_mem*)user;
  if (!card || gtavi_vparts_unavailable(user) || m->vp_state != GTAVI_VP_READY ||
      !gtavi_same_veh(m->vp_veh, m->cur_veh))
    return 0;
  if (m->vpb_origin == GTAVI_VPB_FROM_MAX_UPGRADE && gtavi_max_upgrade_here(m) &&
      (m->vpb_active || (m->vpb_result && gtavi_recent(m, m->vpb_result_tick)))) {
    card->result = m->vpb_active ? GTAVI_VPB_RUNNING : m->vpb_result;
    card->done = (int32_t)m->vpb_done;
    int n = 0;
    // Put problems first without changing the batch's step indices.
    for (int problems = 1; problems >= 0; --problems) {
      for (uint32_t k = 0; k < m->vpb_n; ++k) {
        const uint8_t o = m->vpb_out[k];
        const int issue = o > GTAVI_VPC_ALREADY || (!m->vpb_active && o == GTAVI_VPC_NOT_RUN);
        if (issue != problems) continue;
        const uint32_t cat = m->vpb_cat[k];
        card->rows[n++] = (gtavi_max_upgrade_row){cat, gtavi_vp_slot_label_key(cat), 0, 0, o};
      }
    }
    return n;
  }
  if (m->vpb_active) return 0;
  card->result = GTAVI_VPB_NONE;
  return gtavi_vp_max_upgrade_list(m, 0, card);
}

const char* gtavi_vparts_random_paint_unavailable(void* user) {
  gtavi_worker_mem* m = (gtavi_worker_mem*)user;
  if (!m) {
    return "Not available now";
  }
  if (m->vpb_active && m->vpb_origin == GTAVI_VPB_FROM_RANDOM_PAINT) {
    return 0;
  }
  const char* why = gtavi_need_custom(m, 1);
  if (!why) {
    why = gtavi_vp_shop_unavailable(m);
  }
  if (why || !gtavi_vpb_preview_here(m)) {
    return why;
  }
  const char* blocked = gtavi_paint_preview_block(m, m->paint_pv_zone);
  return blocked ? blocked : "Another change to this car is still running";
}

int gtavi_vparts_random_paint(void* user) {
  gtavi_worker_mem* m = (gtavi_worker_mem*)user;
  if (!m || gtavi_vparts_random_paint_unavailable(m) || m->vpb_active) {
    return 0;
  }
  uint32_t x = (uint32_t)gtavi_tsc() ^ (m->tick_count * 2654435761u);
  int32_t pick[2];
  for (int32_t z = 0; z < 2; ++z) {
    x = x * 1664525u + 1013904223u;
    pick[z] = (int32_t)((x >> 8) % (uint32_t)GTAVI_PAINT_COLOUR_COUNT);
  }
  if (!gtavi_vparts_apply(m, 0, 0, pick)) {
    return 0;
  }
  m->vpb_origin = GTAVI_VPB_FROM_RANDOM_PAINT;
  return 1;
}

const char* gtavi_vparts_restore_all_unavailable(void* user) {
  gtavi_worker_mem* m = (gtavi_worker_mem*)user;
  if (!m) {
    return "Not available now";
  }
  if (m->vpb_active && m->vpb_origin == GTAVI_VPB_FROM_RESTORE_ALL) {
    return 0;
  }
  return gtavi_vp_shop_unavailable(m);
}

int gtavi_vparts_restore_all(void* user) {
  gtavi_worker_mem* m = (gtavi_worker_mem*)user;
  if (gtavi_vparts_restore_all_unavailable(m) || m->vpb_active) return 0;
  // The scan determines which slots differ. A palette index only admits the empty initial list.
  const int32_t why = gtavi_vpa_refusal(m, 0, 0, 0, -1);
  if (why) {
    m->vpb_refusal = why;
    m->vpb_refusal_tick = m->tick_count ? m->tick_count : 1u;
    return 0;
  }
  m->vp_rf_active = 0;
  m->vp_rf_tick = 0;
  gtavi_vpb_start(m, 0, 0, -1, -1);
  m->vpb_origin = GTAVI_VPB_FROM_RESTORE_ALL;
  gtavi_paint_recall(m, m->vpb_veh, m->vpb_ent, m->vp_id, m->vp_model);
  m->vpb_restore_paint = gtavi_vpb_paint_owed(m);
  return 1;
}
