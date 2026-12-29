// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) RaringM
// The paint rows bind the car shown when pressed. The worker checks that binding again after
// sampling the vehicle, before sending a change.
#include "generated/catalog_paint.h"
#include "menu/core/worker_internal.h"
#include "menu/features/mod_shop/mod_shop.h"
#include "menu/features/spawning/spawning.h"
#include "menu/features/vehicle/vehicle.h"

#include "menu/core/worker_catalog_link.h"

#pragma weak gtavi_paint_all_tokens
#pragma weak gtavi_paint_type_tokens

GTAVI_SHARED int32_t gtavi_bundle_recovery_at(const gtavi_worker_mem* m, const uint64_t veh[2],
                                              uint64_t ent, uint32_t id) {
  for (int32_t i = 0; i < GTAVI_PAINT_RECOVERY_MAX; ++i) {
    const gtavi_paint_recovery* r = &m->paint_recovery[i];
    if (r->entity && (!ent || (ent == r->entity && id == r->entity_id)) &&
        gtavi_same_veh(veh, r->vehicle)) {
      return i;
    }
  }
  return -1;
}

static GTAVI_OUTLINE int gtavi_paint_ctx_here(const gtavi_worker_mem* m) {
  return gtavi_same_veh(m->paint_ctx_veh, m->cur_veh);
}

static int32_t gtavi_bundle_recovery_here(const gtavi_worker_mem* m) {
  const uint64_t ent = gtavi_paint_ctx_here(m) ? m->paint_ctx_ent : 0;
  return m->paint_bundle_unconfirmed
             ? gtavi_bundle_recovery_at(m, m->cur_veh, ent, m->paint_ctx_id)
             : -1;
}

GTAVI_SHARED int32_t gtavi_bundle_recovery_free(const gtavi_worker_mem* m) {
  for (int32_t i = 0; i < GTAVI_PAINT_RECOVERY_MAX; ++i) {
    if (!m->paint_recovery[i].entity) {
      return i;
    }
  }
  return -1;
}

GTAVI_SHARED const char k_respray_blocked[] = GTAVI_RESPRAY_BLOCKED_TEXT;
static const char k_respray_recovery_full[] =
    "Earlier resprays are unconfirmed. Return to those vehicles and try Restore Original Paint.";

GTAVI_SHARED int gtavi_paint_running(const gtavi_worker_mem* m) {
  return m->paint_request != GTAVI_PAINT_REQ_NONE || m->paint_state != GTAVI_PAINT_IDLE ||
         m->paint_bundle_held || m->paint_restore_mask != 0 || m->tracker_request || m->tracker_state != GTAVI_PAINT_IDLE ||
         m->vp_req != GTAVI_VP_REQ_NONE || m->vp_op_verify ||
         (m->livery_fix_enabled &&  // under the livery fix a livery change ends with its paint
          ((m->vp_lv_state >= GTAVI_VP_LV_CHANGING && m->vp_lv_state <= GTAVI_VP_LV_AGAIN) ||
           m->vp_lv_chain == GTAVI_VP_LV_CHAIN_WAIT ||
           m->vp_lv_chain == GTAVI_VP_LV_CHAIN_RUNNING));
}

GTAVI_SHARED int gtavi_paint_busy(const gtavi_worker_mem* m) {
  return gtavi_paint_running(m) || gtavi_bundle_recovery_here(m) >= 0;
}

// A user request (paint row, Remove Tracker, a part, Spawn Colour) also waits for a running
// saved-build apply: the batch owns the one change until it ends.
GTAVI_SHARED int gtavi_user_change_busy(const gtavi_worker_mem* m) {
  return gtavi_paint_busy(m) || m->vpb_active ||
         (m->paint_pv_state != GTAVI_PPV_IDLE && m->paint_pv_state != GTAVI_PPV_UNRESOLVED);
}

// Colour and finish share one preview slot. A retry keeps it until the rollback settles.
const char* gtavi_paint_preview_block(const void* user, int32_t zone) {
  const gtavi_worker_mem* m = user;
  if (!m || zone < 0 || zone >= GTAVI_PAINT_ZONES || m->paint_pv_state != GTAVI_PPV_UNRESOLVED) {
    return 0;
  }
  return m->paint_pv_finish ? "Finish preview restoration could not be confirmed"
                            : "Color preview restoration could not be confirmed";
}

// The paint rows and the single pending press can straddle a vehicle sample.
static uint64_t s_paint_car_model, s_paint_req_model;
static int s_paint_model_sampled;

// Cross on the picker (the palette's own set): while a preview of that zone is on, the colour is
// kept rather than asked for again; while one ends, the press says so. 1 = taken.
static int gtavi_pv_ask(gtavi_worker_mem* m, int32_t req, int32_t zone, int32_t value) {
  if (req != (m->paint_pv_finish ? GTAVI_PAINT_REQ_FINISH : GTAVI_PAINT_REQ_SET) ||
      m->release_all || zone != m->paint_pv_zone || value < 0 ||
      value >= (m->paint_pv_finish ? GTAVI_PAINT_TYPE_COUNT : GTAVI_PAINT_COLOUR_COUNT)) {
    return 0;
  }
  if (m->paint_pv_state == GTAVI_PPV_ON) {
    if (m->paint_pv_keep || (m->paint_pv_sent >= 0 && m->paint_pv_failed == m->paint_pv_sent)) {
      gtavi_worker_toast(m, GTAVI_TOAST_WARN, "Wait for the change to show");
      return 1;
    }
    if (!m->paint_ctx_frames || !gtavi_paint_preview_here(m)) {
      m->paint_pv_state = GTAVI_PPV_ENDING;
      gtavi_worker_toast(m, GTAVI_TOAST_WARN, "Vehicle changed");
      return 1;
    }
    if (m->paint_pv_finish && !gtavi_pv_finish_allowed(m, value) &&
        (m->paint_pv_dirty || m->paint_pv_sent >= 0 || value != m->paint_pv_on)) {
      if (m->paint_pv_dirty || m->paint_pv_sent >= 0) {
        // Restore the compatible preview first. Only a fresh press can install the material.
        m->paint_pv_state = GTAVI_PPV_ENDING;
        gtavi_worker_toast(m, GTAVI_TOAST_WARN, "Another vehicle change is running: try again");
        return 1;
      }
      gtavi_pv_end(m, GTAVI_PPV_R_NONE);
      return 0;  // explicit-only material: the ordinary finish request owns its result
    }
    // A new press may already have replaced the row index of the previous result.
    m->paint_result = GTAVI_PAINT_R_NONE;
    m->paint_pv_keep = value + 1;
    if (!m->paint_pv_finish && m->paint_pv_sent == value) {
      gtavi_paint_used(m, zone, value);  // the preview has written it already
    }
    m->paint_pv_failed = -1;  // a press is asked once more, even for a colour that failed
    return 1;
  }
  if (m->paint_pv_state == GTAVI_PPV_ENDING || m->paint_pv_state == GTAVI_PPV_REVERT) {
    gtavi_worker_toast(m, GTAVI_TOAST_WARN,
                       m->paint_pv_finish ? "Wait for the change to show"
                                          : "The previewed color is being put back: try again");
    return 1;
  }
  return 0;
}

// The worker can still refuse what a press asks for: Recent waits for gtavi_paint_used.
static void gtavi_paint_defer_recent(void) {
  if (GTAVI_CATALOG_LINKED) {
    gtavi_catalog_recent_defer();
  }
}

static void gtavi_paint_ask(void* user, int32_t req, int32_t zone, int32_t value) {
  gtavi_worker_mem* m = (gtavi_worker_mem*)user;
  gtavi_paint_defer_recent();
  if (m && gtavi_bundle_recovery_here(m) < 0 && gtavi_pv_ask(m, req, zone, value)) {
    return;  // the colour preview took it
  }
  if (!m || m->release_all) {
    return;
  }
  if (gtavi_user_change_busy(m)) {
    gtavi_worker_toast(m, GTAVI_TOAST_WARN, "Another vehicle change is running: try again");
    return;
  }
  if (req == GTAVI_PAINT_REQ_FINISH && gtavi_paint_preview_block(m, zone)) {
    return;
  }
  m->paint_req_zone = zone;
  m->paint_req_index = value;
  // Cross precedes this tick's vehicle sample. Bind the car the row showed, not the next
  // one the worker finds. Zero means unbound to the service; a missing sample must fail closed.
  const int ctx_here = m->paint_ctx_frames && gtavi_paint_ctx_here(m);
  m->paint_req_veh[0] = m->cur_veh[0];
  m->paint_req_veh[1] = m->cur_veh[1];
  m->paint_restore_req_ent = ctx_here && m->paint_ctx_ent ? m->paint_ctx_ent : 1u;
  m->paint_req_id = m->paint_ctx_id;
  s_paint_req_model = s_paint_car_model;
  m->paint_request = req;
}

GTAVI_SHARED int gtavi_pv_capture_model(gtavi_worker_mem* m, const uint8_t* ent) {
  m->paint_pv_model = s_paint_car_model;
  return m->paint_pv_model && gtavi_entity_model_raw(ent) == m->paint_pv_model;
}

// The change under way is one the player pressed for: Spawn Color and a batch post their own.
GTAVI_SHARED int gtavi_paint_pressed(const gtavi_worker_mem* m) {
  return m->spawn_paint_result != GTAVI_SPAWN_PAINT_POSTED && !(m->vpb_active && m->vpb_posted);
}

GTAVI_SHARED int gtavi_paint_press_matches(const gtavi_worker_mem* m, const uint8_t* ent) {
  // Spawn and batch requests bind their own targets independently of the picker.
  return !m->paint_pv_enabled || !gtavi_paint_pressed(m) ||
         (s_paint_req_model && gtavi_entity_model_raw(ent) == s_paint_req_model);
}

// Check identity before any customization lookup. A gap can recover, a replacement cannot.
GTAVI_SHARED int32_t gtavi_paint_bound_entity(const uint8_t* ent, uint64_t bound_ent,
                                              uint32_t bound_id, uint64_t bound_model) {
  if (!ent) {
    return GTAVI_PAINT_R_READ_FAILED;
  }
  if ((uint64_t)(uintptr_t)ent != bound_ent ||
      ent[GTAVI_ENTITY_TYPE_OFFSET] != GTAVI_ENTITY_TYPE_VEHICLE ||
      *(const uint32_t*)(ent + GTAVI_ENTITY_ID_OFFSET) != bound_id) {
    return GTAVI_PAINT_R_NO_DATA;
  }
  if (bound_model) {
    const uint64_t model = gtavi_entity_model_raw(ent);
    if (!model) {
      return GTAVI_PAINT_R_READ_FAILED;
    }
    if (model != bound_model) {
      return GTAVI_PAINT_R_NO_DATA;
    }
  }
  return GTAVI_PAINT_R_NONE;
}

// The original two zones keep their bit positions for the livery and preview records.
// Five body zones, then three rims. Each colour bit also owns the zone's coat.
_Static_assert(GTAVI_PAINT_TRACKED_ZONES == 8, "restore bits cover five body zones and three rims");
GTAVI_SHARED uint32_t gtavi_paint_colour_bit(int32_t zone) {
  static const uint8_t bits[GTAVI_PAINT_TRACKED_ZONES] = {0, 1, 4, 9, 14, 6, 7, 8};
  return 1u << bits[zone];
}

GTAVI_SHARED uint32_t gtavi_paint_finish_bit(int32_t zone) {
  static const uint8_t bits[GTAVI_PAINT_TRACKED_ZONES] = {2, 3, 5, 10, 15, 11, 12, 13};
  return 1u << bits[zone];
}

// The menu is about to change `bit` of zone `z`: from here its Restore owes the original, which is
// what a zone not ours until now shows.
GTAVI_SHARED void gtavi_paint_claim(gtavi_worker_mem* m, int32_t z, uint32_t bit) {
  if (m->paint_ours & bit) {
    return;
  }
  if (bit == gtavi_paint_finish_bit(z)) {
    m->paint_seen[z][GTAVI_PAINT_PART_FINISH] = m->paint_orig_type[z];
  } else {
    m->paint_seen[z][GTAVI_PAINT_PART_COLOUR] = m->paint_orig[z];
    m->paint_seen[z][GTAVI_PAINT_PART_LAYER] = m->paint_orig_layer[z];
  }
  m->paint_ours |= bit;
}

// The car shows the menu's current values for `bit`: nothing older can come back by itself.
GTAVI_SHARED void gtavi_paint_fitted(gtavi_worker_mem* m, int32_t z, uint32_t bit) {
  if (bit == gtavi_paint_finish_bit(z)) {
    m->paint_seen[z][GTAVI_PAINT_PART_FINISH] = m->paint_cur_type[z];
  } else {
    m->paint_seen[z][GTAVI_PAINT_PART_COLOUR] = m->paint_cur[z];
    m->paint_seen[z][GTAVI_PAINT_PART_LAYER] = m->paint_cur_layer[z];
  }
  m->paint_ours |= bit;
}

// An install can arrive after Stop or a timeout. Keep both baselines without deciding from
// a single read that the last install failed. A third car replaces the record not in use.
static GTAVI_OUTLINE void gtavi_paint_swap(gtavi_worker_mem* m) {
  gtavi_paint_record* other = &m->paint_other;
  if (m->paint_pv_state == GTAVI_PPV_UNRESOLVED) {
    gtavi_pv_restore_record(m);  // the preview will settle its own temporary claim
  }
#define SWAP_PAINT(field)          \
  do {                             \
    const uint64_t tmp = m->field; \
    m->field = other->field;       \
    other->field = tmp;            \
  } while (0)
  SWAP_PAINT(paint_veh[0]);
  SWAP_PAINT(paint_veh[1]);
  SWAP_PAINT(paint_veh_ent);
  SWAP_PAINT(paint_veh_model);
  SWAP_PAINT(paint_veh_id);
  SWAP_PAINT(paint_saved);
  SWAP_PAINT(paint_ours);
  SWAP_PAINT(paint_restore_pending);
  SWAP_PAINT(vp_lv_owed);
  SWAP_PAINT(vp_lv_conflict);
  for (int32_t z = 0; z < GTAVI_PAINT_TRACKED_ZONES; ++z) {
    SWAP_PAINT(paint_orig[z]);
    SWAP_PAINT(paint_cur[z]);
    SWAP_PAINT(paint_orig_layer[z]);
    SWAP_PAINT(paint_cur_layer[z]);
    SWAP_PAINT(paint_orig_type[z]);
    SWAP_PAINT(paint_cur_type[z]);
    for (int32_t p = 0; p < 3; ++p) {
      SWAP_PAINT(paint_seen[z][p]);
    }
  }
#undef SWAP_PAINT
  if (!other->paint_ours) {
    other->paint_veh[0] = other->paint_veh[1] = 0;
  }
}

GTAVI_SHARED void gtavi_paint_recall(gtavi_worker_mem* m, const uint64_t veh[2], uint64_t ent,
                                      uint32_t id, uint64_t model) {
  const gtavi_paint_record* other = &m->paint_other;
  if (other->paint_ours && gtavi_same_veh(veh, other->paint_veh) &&
      ent == other->paint_veh_ent && id == other->paint_veh_id && model == other->paint_veh_model) {
    gtavi_paint_swap(m);
  }
}

// Only start a change or sample an idle car with a different record. Verification and
// follow-on coats must stay on the record where the change began.
GTAVI_SHARED void gtavi_paint_select(gtavi_worker_mem* m, const uint64_t veh[2], uint64_t ent) {
  if (m->paint_other.paint_ours) {
    const uint8_t* car = (const uint8_t*)(uintptr_t)ent;
    gtavi_paint_recall(m, veh, ent, *(const uint32_t*)(car + GTAVI_ENTITY_ID_OFFSET),
                       gtavi_entity_model_raw(car));
  }
}

uint32_t gtavi_paint_owed(const void* user) {
  const gtavi_worker_mem* m = (const gtavi_worker_mem*)user;
  uint32_t allowed = 0;
  for (int32_t z = 0; z < GTAVI_PAINT_TRACKED_ZONES; ++z) {
    if (m->paint_saved & (1u << z)) {
      allowed |= gtavi_paint_colour_bit(z) | gtavi_paint_finish_bit(z);
    }
  }
  return m->paint_ours & allowed;
}

GTAVI_SHARED void gtavi_paint_replace_record(gtavi_worker_mem* m, const uint64_t veh[2],
                                             uint64_t ent, uint32_t id, uint64_t model) {
  if (m->paint_ours) {
    gtavi_paint_swap(m);
  }
  // The car of the record given up here still wears our paint: its whole restore has to say so.
  for (uint32_t i = 0; m->paint_ours && i < GTAVI_VPARTS_STOCK_VEH; ++i) {
    gtavi_vparts_stock* r = &m->vp_stock[i];
    if (r->ent == m->paint_veh_ent && r->id == m->paint_veh_id && r->model == m->paint_veh_model &&
        gtavi_same_veh(r->veh, m->paint_veh)) {
      r->incomplete |= GTAVI_VPARTS_LACKS_PAINT;
    }
  }
  m->paint_veh[0] = veh[0];
  m->paint_veh[1] = veh[1];
  m->paint_veh_ent = ent;
  m->paint_veh_id = id;
  m->paint_veh_model = model;
  m->paint_saved = 0;
  m->paint_ours = 0;
  m->paint_restore_pending = 0;
  m->vp_lv_owed = 0;
  m->vp_lv_conflict = 0;
}

// Is the preview bound to the active record?
GTAVI_SHARED int gtavi_pv_record_ours(const gtavi_worker_mem* m) {
  return gtavi_same_veh(m->paint_veh, m->paint_pv_veh) && m->paint_veh_ent == m->paint_pv_ent &&
         m->paint_veh_id == m->paint_pv_id && m->paint_veh_model == m->paint_pv_model;
}

// Release only the preview's temporary claim, leaving other zones with their owner.
GTAVI_SHARED void gtavi_pv_restore_record(gtavi_worker_mem* m) {
  const int32_t z = m->paint_pv_zone;
  const uint32_t bit = 1u << z;
  if (!m->paint_pv_finish && !m->paint_pv_snap_ours && (m->paint_ours & bit) &&
      gtavi_pv_record_ours(m)) {
    m->paint_cur[z] = m->paint_pv_snap_cur;
    m->paint_cur_layer[z] = m->paint_pv_snap_layer;
    m->paint_ours &= ~bit;
  }
}

static void gtavi_pv_adopt(gtavi_worker_mem* m, int32_t z) {
  if (!gtavi_pv_record_ours(m)) {
    gtavi_paint_replace_record(m, m->paint_pv_veh, m->paint_pv_ent, m->paint_pv_id,
                               m->paint_pv_model);
  }
  if (!(m->paint_saved & (1u << z))) {
    m->paint_orig[z] = m->paint_pv_back_tok;
    m->paint_orig_layer[z] = m->paint_pv_back_layer;
    m->paint_saved |= 1u << z;
  }
}

// A partial Restore can leave either half at its original value, and a refused change at the one
// the car showed before.
GTAVI_SHARED int gtavi_paint_pair_matches(const gtavi_worker_mem* m, int32_t z, uint32_t base,
                                          uint32_t coat) {
  const uint32_t* const seen = m->paint_seen[z];
  return (base == m->paint_cur[z] || base == m->paint_orig[z] ||
          base == seen[GTAVI_PAINT_PART_COLOUR]) &&
         (coat == m->paint_cur_layer[z] || coat == m->paint_orig_layer[z] ||
          coat == seen[GTAVI_PAINT_PART_LAYER]);
}

GTAVI_SHARED void gtavi_pv_commit_colour(gtavi_worker_mem* m, int32_t z) {
  const uint32_t bit = gtavi_paint_colour_bit(z);
  gtavi_pv_adopt(m, z);
  if (!(m->paint_ours & bit) ||
      !gtavi_paint_pair_matches(m, z, m->paint_pv_back_tok, m->paint_pv_back_layer)) {
    m->paint_orig[z] = m->paint_pv_back_tok;
    m->paint_orig_layer[z] = m->paint_pv_back_layer;
  }
  m->paint_cur[z] = m->paint_pv_stuck;
  m->paint_cur_layer[z] = m->paint_pv_stuck_layer;
  gtavi_paint_fitted(m, z, bit);
}

GTAVI_SHARED void gtavi_pv_commit_finish(gtavi_worker_mem* m, int32_t z, uint32_t fitted) {
  const uint32_t bit = gtavi_paint_finish_bit(z);
  gtavi_pv_adopt(m, z);
  if (!(m->paint_ours & bit) ||
      (m->paint_cur_type[z] != m->paint_pv_back_type &&
       m->paint_seen[z][GTAVI_PAINT_PART_FINISH] != m->paint_pv_back_type)) {
    m->paint_orig_type[z] = m->paint_pv_back_type;
  }
  m->paint_cur_type[z] = fitted;
  gtavi_paint_fitted(m, z, bit);
}

// A preview owns its target even if it ends before dispatch. Leave no binding for a later batch.
static void gtavi_pv_consume_press(gtavi_worker_mem* m) {
  m->paint_request = GTAVI_PAINT_REQ_NONE;
  m->paint_req_veh[0] = m->paint_req_veh[1] = m->paint_restore_req_ent = 0;
}

// A press can precede the first hover. At service time take a fresh snapshot for Cross,
// only on the car shown at the press. The ordinary request still owns explicit-only materials.
GTAVI_SHARED void gtavi_pv_take_pick(gtavi_worker_mem* m, int32_t zone, int finish) {
  const int32_t request = finish ? GTAVI_PAINT_REQ_FINISH : GTAVI_PAINT_REQ_SET;
  if (zone < 0 || m->paint_request != request || m->paint_req_zone != zone || m->vpb_active) {
    return;
  }
  if (s_paint_req_model != s_paint_car_model ||
      !gtavi_same_veh(m->paint_req_veh, m->paint_ctx_veh) ||
      m->paint_restore_req_ent != m->paint_ctx_ent || m->paint_req_id != m->paint_ctx_id) {
    gtavi_paint_cancel(m, GTAVI_PAINT_R_OTHER_VEHICLE);
    return;
  }
  if (!finish && !gtavi_paint_current_sampled(m, zone)) {
    gtavi_paint_cancel(m, GTAVI_PAINT_R_READ_FAILED);
    return;
  }
  const int32_t why = gtavi_pv_open(m, zone, finish);
  if (why != GTAVI_PAINT_R_NONE) {
    gtavi_paint_cancel(m, why);
  } else if (gtavi_pv_ask(m, request, zone, m->paint_req_index)) {
    gtavi_pv_consume_press(m);
  }
}

GTAVI_SHARED void gtavi_pv_interrupt_finish(gtavi_worker_mem* m, int32_t why) {
  if (m->paint_pv_keep) {
    // Verification and rollback borrow the request fields. Return feedback to the row
    // Cross chose, which can differ from the hover still being verified.
    m->paint_pv_prev_kind = GTAVI_PAINT_KIND_FINISH + m->paint_pv_zone;
    m->paint_pv_prev_req[0] = m->paint_pv_zone;
    m->paint_pv_prev_req[1] = m->paint_pv_keep - 1;
    m->paint_result = why == GTAVI_PAINT_R_READ_FAILED ? why : GTAVI_PAINT_R_CANCELLED;
    m->paint_result_tick = m->tick_count;
    gtavi_worker_toast(m, GTAVI_TOAST_ERROR, "Finish not confirmed");
    m->paint_pv_keep = 0;
  }
  m->paint_pv_latch = 1;
  m->paint_pv_state = GTAVI_PPV_ENDING;
}

// A new choice while the old colour is still being put back must keep the opening pair.
// Leave it queued until this tick so cancellation and retirement can still drop the press.
GTAVI_SHARED void gtavi_pv_take_colour(gtavi_worker_mem* m) {
  if (m->paint_request != GTAVI_PAINT_REQ_SET || m->vpb_active || m->paint_pv_finish ||
      m->paint_req_zone != m->paint_pv_zone || !gtavi_same_veh(m->paint_req_veh, m->paint_pv_veh)) {
    return;
  }
  if (!gtavi_paint_preview_here(m) || m->paint_restore_req_ent != m->paint_pv_ent ||
      m->paint_req_id != m->paint_pv_id || s_paint_req_model != m->paint_pv_model ||
      m->paint_req_index < 0 || m->paint_req_index >= GTAVI_PAINT_COLOUR_COUNT) {
    gtavi_paint_cancel(m, GTAVI_PAINT_R_OTHER_VEHICLE);
    return;
  }
  gtavi_pv_consume_press(m);
  m->paint_pv_state = GTAVI_PPV_ENDING;
  m->paint_pv_on = -1;
  m->paint_pv_failed = -1;
  m->paint_pv_keep = m->paint_req_index + 1;
  m->paint_result = GTAVI_PAINT_R_NONE;
}

void gtavi_feature_paint_finish_primary(int row, int32_t value, void* user) {
  (void)row;
  gtavi_paint_ask(user, GTAVI_PAINT_REQ_FINISH, 0, value);
}

void gtavi_feature_paint_finish_secondary(int row, int32_t value, void* user) {
  (void)row;
  gtavi_paint_ask(user, GTAVI_PAINT_REQ_FINISH, 1, value);
}

void gtavi_feature_paint_finish_accent(int row, int32_t value, void* user) {
  (void)row;
  gtavi_paint_ask(user, GTAVI_PAINT_REQ_FINISH, 3, value);
}

void gtavi_feature_paint_primary(int row, int32_t value, void* user) {
  (void)row;
  gtavi_paint_ask(user, GTAVI_PAINT_REQ_SET, 0, value);
}

void gtavi_feature_paint_secondary(int row, int32_t value, void* user) {
  (void)row;
  gtavi_paint_ask(user, GTAVI_PAINT_REQ_SET, 1, value);
}

void gtavi_feature_paint_accent(int row, int32_t value, void* user) {
  (void)row;
  gtavi_paint_ask(user, GTAVI_PAINT_REQ_SET, 3, value);
}

static void gtavi_bundle_ask(void* user, int32_t req, int32_t value) {
  gtavi_worker_mem* m = (gtavi_worker_mem*)user;
  gtavi_paint_defer_recent();
  const int rim = req == GTAVI_PAINT_REQ_RIM_COLOUR || req == GTAVI_PAINT_REQ_RIM_FINISH;
  if (!m || m->release_all ||
      (rim ? gtavi_need_rim_respray(user) : gtavi_need_body_respray(user))) {
    return;
  }
  m->paint_bundle_veh[0] = m->cur_veh[0];
  m->paint_bundle_veh[1] = m->cur_veh[1];
  m->paint_bundle_ent = m->paint_ctx_ent;
  m->paint_bundle_id = m->paint_ctx_id;
  m->paint_bundle_ped = gtavi_player_ped_ptr(m);
  if (!gtavi_player_handle(m, m->paint_bundle_driver)) {
    m->paint_bundle_ped = 0;
  }
  m->paint_req_index = value;
  m->paint_request = req;
}

void gtavi_feature_paint_body(int row, int32_t value, void* user) {
  (void)row;
  gtavi_bundle_ask(user, GTAVI_PAINT_REQ_BODY_COLOUR, value);
}

void gtavi_feature_paint_finish_body(int row, int32_t value, void* user) {
  (void)row;
  gtavi_bundle_ask(user, GTAVI_PAINT_REQ_BODY_FINISH, value);
}

void gtavi_feature_paint_rim(int row, int32_t value, void* user) {
  (void)row;
  gtavi_bundle_ask(user, GTAVI_PAINT_REQ_RIM_COLOUR, value);
}

void gtavi_feature_paint_rim_finish(int row, int32_t value, void* user) {
  (void)row;
  gtavi_bundle_ask(user, GTAVI_PAINT_REQ_RIM_FINISH, value);
}

static const char* preview_restore_block(const gtavi_worker_mem* m) {
  return gtavi_same_veh(m->paint_pv_veh, m->cur_veh)
             ? gtavi_paint_preview_block(m, m->paint_pv_zone)
             : 0;
}

// A preview held on another car runs nothing between its retries, so it does not stop a Restore
// here.
static int gtavi_paint_restore_busy(const gtavi_worker_mem* m) {
  return gtavi_paint_running(m) || m->vpb_active ||
         (m->paint_pv_state != GTAVI_PPV_IDLE && m->paint_pv_state != GTAVI_PPV_UNRESOLVED);
}

static int gtavi_paint_retry_busy(const gtavi_worker_mem* m) {
  return gtavi_paint_running(m) || m->vpb_active || m->paint_pv_state != GTAVI_PPV_IDLE;
}

static int gtavi_paint_retry_advice(gtavi_worker_mem* m) {
  // The driver sample starts at one. It must be newer than the refusal it would replace.
  const uint32_t age = m->tick_count - m->paint_result_tick;
  return !m->release_all && m->paint_ctx_frames && m->paint_ctx_frames <= age &&
         m->paint_ctx_ent && gtavi_paint_ctx_here(m) &&
         gtavi_bundle_recovery_here(m) >= 0 && !gtavi_paint_retry_busy(m) && !gtavi_need_paint_restore(m);
}

static int gtavi_paint_other_here(const gtavi_worker_mem* m) {
  const gtavi_paint_record* other = &m->paint_other;
  return other->paint_ours && gtavi_same_veh(m->cur_veh, other->paint_veh) &&
         (!(m->paint_ctx_frames && gtavi_paint_ctx_here(m)) ||
          (m->paint_ctx_ent == other->paint_veh_ent && m->paint_ctx_id == other->paint_veh_id));
}

void gtavi_feature_paint_restore(int row, int32_t value, void* user) {
  (void)row;
  (void)value;
  gtavi_worker_mem* m = (gtavi_worker_mem*)user;
  if (!m || m->release_all) {
    return;
  }
  m->paint_restore_asks++;
  const char* blocked = preview_restore_block(m);
  if (blocked) {
    m->paint_restore_drops++;
    gtavi_worker_toast(m, GTAVI_TOAST_WARN, blocked);
    return;
  }
  const int32_t retry = gtavi_bundle_recovery_here(m);
  if (gtavi_paint_restore_busy(m)) {
    m->paint_restore_drops++;  // a press that does nothing says so
    gtavi_worker_toast(m, GTAVI_TOAST_WARN, "Another vehicle change is running: try again");
    return;
  }
  m->paint_req_veh[0] = m->cur_veh[0];
  m->paint_req_veh[1] = m->cur_veh[1];
  if (retry >= 0) {
    m->paint_restore_req_ent = m->paint_recovery[retry].entity;
    m->paint_req_id = m->paint_recovery[retry].entity_id;
  } else if (gtavi_paint_other_here(m)) {
    m->paint_restore_req_ent = m->paint_other.paint_veh_ent;
    m->paint_req_id = m->paint_other.paint_veh_id;
  } else {
    // A press off both cars cannot follow a switch to either. With no claim, report no work.
    const uint64_t unbound = (m->paint_ours || m->paint_other.paint_ours) ? 1u : 0u;
    m->paint_restore_req_ent = gtavi_same_veh(m->paint_veh, m->cur_veh) ? m->paint_veh_ent : unbound;
    m->paint_req_id = m->paint_veh_id;
  }
  m->paint_request = GTAVI_PAINT_REQ_RESTORE;
}

static int gtavi_paint_in_vehicle(const gtavi_worker_mem* m) {
  return m->cur_veh[0] || m->cur_veh[1];
}

// The availability both Paint and Remove Tracker share: the item natives' data lookup bound, in
// a vehicle, and (sampled for this vehicle) the driver of a vehicle that is not another script's.
static const char* gtavi_paint_ready(const gtavi_worker_mem* m, int need_catalog) {
  if (!m || !m->veh_data_lookup_fn || !m->entity_resolver ||
      (need_catalog && !gtavi_paint_catalog())) {
    return "Not in this build";
  }
  if (!gtavi_paint_in_vehicle(m)) {
    return gtavi_need_vehicle((void*)m);  // a wheel that has not read the player says so
  }
  if (gtavi_paint_ctx_here(m)) {  // sampled for this vehicle
    if (!m->paint_ctx_ent) {
      return "The vehicle could not be read";
    }
    if (!m->paint_ctx_driver) {
      return "Not the driver";
    }
  }
  return 0;
}

GTAVI_SHARED const char* gtavi_need_custom(const gtavi_worker_mem* m, int need_catalog) {
  const char* why = gtavi_paint_ready(m, need_catalog);
  return why ? why : gtavi_bundle_recovery_here(m) >= 0 ? k_respray_blocked : 0;
}

// A pending recovery blocks edits, but Restore Original Paint lives inside Respray.
const char* gtavi_need_respray_page(void* user) {
  return gtavi_paint_ready(user, 1);
}

const char* gtavi_need_paint(void* user) {
  return gtavi_need_custom((const gtavi_worker_mem*)user, 1);
}

const char* gtavi_need_body_respray(void* user) {
  const gtavi_worker_mem* m = (const gtavi_worker_mem*)user;
  const char* why = gtavi_need_paint(user);
  if (why) {
    return why;
  }
  if (!m->paint_ctx_frames || !m->paint_ctx_ent || !gtavi_paint_ctx_here(m)) {
    return "Reading the vehicle";
  }
  if (gtavi_bundle_recovery_free(m) < 0) {
    return k_respray_recovery_full;
  }
  const int preview = m->paint_pv_state != GTAVI_PPV_IDLE;
  if (gtavi_user_change_busy(m) || preview) {
    return "Another paint change is being installed. Wait for it to finish";
  }
  return 0;
}

// Rim paint is one of the car's parts too. Restore As Found has to record it before the menu
// paints, or it would keep the menu's color as the one the car came with. Without the parts list
// there is no such record.
const char* gtavi_need_rim_respray(void* user) {
  gtavi_worker_mem* m = (gtavi_worker_mem*)user;
  const char* why = gtavi_need_body_respray(user);
  return why || !gtavi_vp_bound(m) ? why : gtavi_vp_shop_unavailable(m);
}

int gtavi_veh_in_mission(void* user) {
  const gtavi_worker_mem* m = (const gtavi_worker_mem*)user;
  return m && gtavi_paint_ctx_here(m) && m->paint_ctx_mission &&
         !gtavi_spawn_is_ours(m, m->cur_veh);
}

// Remove Tracker: the shared guards, then the sampled readback of the tracker category for this
// vehicle (unknown until the first sample: the row stays usable and the worker decides).
const char* gtavi_need_tracker(void* user) {
  const gtavi_worker_mem* m = (const gtavi_worker_mem*)user;
  const char* why = gtavi_need_custom(m, 0);
  if (why) {
    return why;
  }
  if (gtavi_same_veh(m->tracker_ctx_veh, m->cur_veh)) {
    if (m->tracker_ctx_token == 0) {
      return "No tracker fitted";
    }
    if (m->tracker_ctx_token == -1) {
      return "The vehicle could not be read";
    }
  }
  return 0;
}

const char* gtavi_need_paint_restore(void* user) {
  const gtavi_worker_mem* m = (const gtavi_worker_mem*)user;
  const char* why = gtavi_need_respray_page(user);
  if (why) {
    return why;
  }
  why = preview_restore_block(m);
  if (why) {
    return why;
  }
  if (gtavi_bundle_recovery_here(m) >= 0 || gtavi_paint_other_here(m)) {
    return 0;
  }
  if (!m->paint_ours) {
    return "Nothing to restore";
  }
  if (!gtavi_same_veh(m->paint_veh, m->cur_veh) ||
      (m->paint_ctx_frames && gtavi_paint_ctx_here(m) &&
       (m->paint_ctx_ent != m->paint_veh_ent || m->paint_ctx_id != m->paint_veh_id))) {
    return "Not the painted vehicle";
  }
  return 0;
}

GTAVI_SHARED const char* const k_paint_why[] = {
    0,
    0,
    "The game did not apply it",
    "Not in a vehicle",
    "Not the driver",
    "Mission vehicle",
    "This vehicle cannot be painted",
    "Vehicle changed",
    "Not the painted vehicle",
    "Nothing to restore",
    "Canceled",
    "Unknown color",
    "The vehicle could not be read",
    "No tracker fitted",
    "Color set, second coat not applied",
    0,
    0,
    "Not in this build",
    "Waiting for your character",
    k_respray_blocked,
    [GTAVI_PAINT_R_RECOVERY_FULL] = k_respray_recovery_full,
    [GTAVI_PAINT_R_NO_FINISH] = "A body area has no finish. Choose a finish first.",
    [GTAVI_PAINT_R_COVERED] = "A material covers the color. Choose a finish first.",
};

GTAVI_SHARED const char* gtavi_paint_result_text(gtavi_worker_mem* m, int32_t kind, int32_t r) {
  // A refused Restore can still be on screen after returning to a car with its own recovery.
  if (kind == GTAVI_PAINT_KIND_RESTORE &&
      (r == GTAVI_PAINT_R_NO_PLAYER || r == GTAVI_PAINT_R_NO_VEHICLE ||
       r == GTAVI_PAINT_R_NOT_DRIVER || r == GTAVI_PAINT_R_OTHER_VEHICLE ||
       r == GTAVI_PAINT_R_NOTHING) &&
      gtavi_paint_retry_advice(m)) {
    return k_respray_blocked;
  }
  return r > 0 && r < (int32_t)(sizeof(k_paint_why) / sizeof(k_paint_why[0])) ? k_paint_why[r] : 0;
}

int32_t gtavi_finish_preview_state(const void* user, int32_t zone, int32_t* on) {
  const gtavi_worker_mem* m = user;
  if (!m || !m->paint_pv_finish || zone != m->paint_pv_zone ||
      !gtavi_same_veh(m->cur_veh, m->paint_pv_veh) ||
      (m->paint_pv_state == GTAVI_PPV_ON && !gtavi_paint_preview_here(m))) {
    return GTAVI_PPV_IDLE;
  }
  if (on) {
    *on = m->paint_pv_on;
  }
  return m->paint_pv_state;
}

GTAVI_SHARED int gtavi_paint_preview_here(const gtavi_worker_mem* m) {
  return gtavi_same_veh(m->cur_veh, m->paint_pv_veh) &&
         gtavi_same_veh(m->paint_ctx_veh, m->paint_pv_veh) && m->paint_ctx_ent == m->paint_pv_ent &&
         m->paint_ctx_id == m->paint_pv_id && s_paint_car_model == m->paint_pv_model;
}

int32_t gtavi_paint_preview_state(const void* user, int32_t zone, int32_t* on, int32_t* back,
                                  int32_t* result) {
  const gtavi_worker_mem* m = (const gtavi_worker_mem*)user;
  const int here =
      m && !m->paint_pv_finish && zone == m->paint_pv_zone && gtavi_paint_preview_here(m);
  const int mine = here && m->paint_pv_state != GTAVI_PPV_IDLE;
  if (on) {
    *on = mine ? m->paint_pv_on : -1;
  }
  if (back) {
    *back = mine ? m->paint_pv_shown : -1;
  }
  if (result) {
    *result = m &&
                      (here || (m->paint_pv_result == GTAVI_PPV_R_REFUSED && !m->paint_pv_finish &&
                                zone == m->paint_pv_zone)) &&
                      gtavi_recent(m, m->paint_pv_result_tick)
                  ? m->paint_pv_result
                  : GTAVI_PPV_R_NONE;
  }
  return mine ? m->paint_pv_state : GTAVI_PPV_IDLE;
}

uint32_t gtavi_paint_preview_enabled(const void* user) {
  const gtavi_worker_mem* m = (const gtavi_worker_mem*)user;
  return m && m->paint_pv_enabled ? 1u : 0u;
}

static int gtavi_pv_colour_here(const gtavi_worker_mem* m, int32_t zone) {
  return m && !m->paint_pv_finish && m->paint_pv_state != GTAVI_PPV_IDLE &&
         zone == m->paint_pv_zone && gtavi_paint_preview_here(m);
}

int32_t gtavi_paint_preview_sent(const void* user, int32_t zone) {
  const gtavi_worker_mem* m = (const gtavi_worker_mem*)user;
  return gtavi_pv_colour_here(m, zone) ? m->paint_pv_sent : -1;
}

int32_t gtavi_paint_preview_kept(const void* user, int32_t zone) {
  const gtavi_worker_mem* m = (const gtavi_worker_mem*)user;
  return gtavi_pv_colour_here(m, zone) ? m->paint_pv_keep - 1 : -1;
}

uint32_t gtavi_paint_preview_held(const void* user) {
  const gtavi_worker_mem* m = (const gtavi_worker_mem*)user;
  return m && m->paint_pv_state != GTAVI_PPV_IDLE ? 1u : 0u;
}

void gtavi_paint_preview_stop(void* user) {
  gtavi_worker_mem* m = (gtavi_worker_mem*)user;
  if (!m) {
    return;
  }
  m->paint_pv_latch = 1;  // not again until the picker's target goes away
  if (m->paint_pv_state == GTAVI_PPV_ON) {
    m->paint_pv_state = GTAVI_PPV_ENDING;  // a colour Cross kept still finishes
  }
}

static uint32_t s_paint_car_gen;

uint32_t gtavi_paint_car_generation(const void* user) {
  const gtavi_worker_mem* m = user;
  return m && m->paint_ctx_frames && m->paint_ctx_ent && gtavi_paint_ctx_here(m) ? s_paint_car_gen
                                                                                 : 0;
}

// What the paint rows need to know about the car, read while the menu, or a Quick Wheel with a
// paint slot, is open in a vehicle: the driver and mission flags. While a question is open or
// Remove Tracker's answer waits it is read every tick, so that another car behind the same handle
// changes the generation before the answer can act. Any open question will do, since only one is
// open at a time. Not inlined: in the tick it would cost more code than the call.
GTAVI_SHARED GTAVI_OUTLINE void gtavi_paint_context(gtavi_worker_mem* m) {
  const int asking = m->core.state.confirm != 0;
  const int open = m->core.state.open;
  const int wheel = m->menu_wheel && (gtavi_wheel_flags(&m->core.state) & GTAVI_ITEM_WHEEL_PAINT);
  if ((!open && !wheel) || !gtavi_paint_in_vehicle(m) || !GTAVI_NAT(m, GET_PED_IN_VEHICLE_SEAT) ||
      !GTAVI_NAT(m, IS_ENTITY_A_MISSION_ENTITY)) {
    m->paint_ctx_frames = 0;
    return;
  }
  const int same = gtavi_paint_ctx_here(m);
  if (same && m->paint_ctx_frames && !m->tracker_ask_gen && !asking && !m->paint_bundle_held &&
      (!m->paint_pv_enabled || s_paint_model_sampled) &&
      m->paint_ctx_frames++ % GTAVI_READINGS_PERIOD != 0) {
    return;
  }
  const uint8_t* ent = m->entity_resolver ? gtavi_entity_ptr(m, m->cur_veh) : 0;
  m->paint_ctx_veh[0] = m->cur_veh[0];
  m->paint_ctx_veh[1] = m->cur_veh[1];
  m->paint_ctx_frames = 1;
  uint64_t h[2];
  const int read = ent && ent[GTAVI_ENTITY_TYPE_OFFSET] == GTAVI_ENTITY_TYPE_VEHICLE &&
                   gtavi_player_ped_ptr(m) && gtavi_player_handle(m, h);
  const uint32_t id = read ? *(const uint32_t*)(ent + GTAVI_ENTITY_ID_OFFSET) : 0;
  const uint64_t model = read && m->paint_pv_enabled ? gtavi_entity_model_raw(ent) : 0;
  if (read && (!same || m->paint_ctx_ent != (uintptr_t)ent || m->paint_ctx_id != id ||
               (m->paint_pv_enabled && s_paint_model_sampled && s_paint_car_model != model))) {
    if (++s_paint_car_gen == 0) ++s_paint_car_gen;
    // A new vehicle can reuse both handle cells while the old shade is still cached.
    m->paint_now_veh[0] = m->paint_now_veh[1] = 0;
  }
  // The question binds this generation; another car before its answer spoils it (~0). An unread
  // car keeps the generation: its next read is a new one.
  const uint32_t ask = m->tracker_ask_gen;
  m->tracker_ask_gen = !asking && !m->tracker_request   ? 0u
                       : !ask || ask == s_paint_car_gen ? s_paint_car_gen
                                                        : ~0u;
  if (!read) {
    m->paint_ctx_ent = 0;
    m->paint_ctx_driver = m->paint_ctx_mission = 0;
    m->paint_ctx_flag = m->paint_ctx_script_ext = -1;
    m->tracker_ctx_token = -1;
    return;
  }
  s_paint_car_model = model;
  s_paint_model_sampled = m->paint_pv_enabled;
  m->paint_ctx_ent = (uintptr_t)ent;
  m->paint_ctx_id = id;
  m->paint_ctx_script_ext = gtavi_entity_script_ext(m, ent);
  uint64_t driver[2];
  gtavi_vehicle_driver(m, m->cur_veh, driver);
  m->paint_ctx_driver = gtavi_same_veh(driver, h);
  m->paint_ctx_flag =
      gtavi_ret_bool(GTAVI_ECALL0(m, IS_ENTITY_A_MISSION_ENTITY, m->cur_veh, GTAVI_PLAIN));
  // The vehicle rule's two readings; the row adds the spawn exemption.
  m->paint_ctx_mission = m->paint_ctx_flag && gtavi_player_in_mission_inventory(m);
  // Remove Tracker's row: the tracker category's readback (0 none, or no data object; -1 for a
  // handle that is not a vehicle). A read only: the readback never dereferences a null data object.
  if (GTAVI_NAT(m, VEH_ITEM_GET_INSTALLED)) {
    m->tracker_ctx_token = gtavi_item_read(m, m->cur_veh, GTAVI_VEH_TRACKER_CATEGORY, 0);
    m->tracker_ctx_veh[0] = m->cur_veh[0];
    m->tracker_ctx_veh[1] = m->cur_veh[1];
    // Once per car: say it has a tracker (a car taken off the street can raise the wanted level;
    // UI suggestion from the references). Not for a spawn whose Remove Tracker on Spawn is pending,
    // nor on the wheel: the open menu says it.
    if (open && m->tracker_ctx_token != 0 && m->tracker_ctx_token != -1 && m->paint_ctx_driver &&
        !gtavi_same_veh(m->cur_veh, m->tracker_note_veh) &&
        !(m->spawn_untrack_wait && gtavi_same_veh(m->cur_veh, m->spawn_untrack_veh))) {
      m->tracker_note_veh[0] = m->cur_veh[0];
      m->tracker_note_veh[1] = m->cur_veh[1];
      m->tracker_notes++;
      gtavi_worker_toast(m, GTAVI_TOAST_WARN, "This car has a tracker (Mod Shop)");
    }
  }
}

// Read-only cache of the whole-car (zones 0-2 agreed), roof & trim (zone 4), and rim colour/finish
// current indices from the latest gtavi_paint_now_tick sample. Bound to (owner, veh, ent, ticks).
static struct {
  const gtavi_worker_mem* owner;
  uint64_t veh[2];
  uint64_t ent;
  uint32_t tick;
  uint32_t result_tick;
  uint32_t colours_read;
  int32_t body_colour;
  int32_t body_finish;
  int32_t rim_colour;
  int32_t accent_colour;
  int32_t accent_finish;
  int32_t rim_finish;
} s_paint_now_extra = {
    .body_colour = -1,
    .body_finish = -1,
    .rim_colour = -1,
    .accent_colour = -1,
    .accent_finish = -1,
    .rim_finish = -1,
};

static int gtavi_paint_now_extra_valid(const gtavi_worker_mem* m) {
  return s_paint_now_extra.owner == m && gtavi_same_veh(s_paint_now_extra.veh, m->paint_now_veh) &&
         s_paint_now_extra.tick == m->paint_now_tick &&
         s_paint_now_extra.result_tick == m->paint_now_result_tick;
}

// 1 when the "Current" sample belongs to this car and no paint result came after it. An old one
// still counts (it stays on show) but asks to be read again: the car can change outside the menu.
static int gtavi_paint_now_fresh(gtavi_worker_mem* m) {
  const int ent_mismatch = gtavi_paint_now_extra_valid(m) && s_paint_now_extra.ent &&
                           m->paint_ctx_frames && gtavi_paint_ctx_here(m) &&
                           m->paint_ctx_ent != s_paint_now_extra.ent;
  if (!gtavi_same_veh(m->paint_now_veh, m->cur_veh) ||
      m->paint_now_result_tick != m->paint_result_tick || ent_mismatch) {
    m->paint_now_want = 1;
    return 0;
  }
  if (m->tick_count - m->paint_now_tick >= GTAVI_PAINT_NOW_AGE_TICKS) {
    m->paint_now_want = 1;
  }
  return 1;
}

int gtavi_paint_current_sampled(const void* user, int32_t zone) {
  const gtavi_worker_mem* m = user;
  return m && (uint32_t)zone < GTAVI_PAINT_ZONES &&
         (s_paint_now_extra.colours_read & (1u << zone)) && gtavi_paint_now_extra_valid(m) &&
         s_paint_now_extra.ent && s_paint_now_extra.ent == m->paint_ctx_ent &&
         gtavi_same_veh(m->paint_now_veh, m->cur_veh) &&
         m->paint_now_result_tick == m->paint_result_tick;
}

int32_t gtavi_paint_current_index(void* user, int32_t zone) {
  gtavi_worker_mem* m = (gtavi_worker_mem*)user;
  if (!m || zone < 0 || zone > 4) {
    return -1;
  }
  if (zone <= 1 && m->paint_pv_state != GTAVI_PPV_IDLE &&
      m->paint_pv_state != GTAVI_PPV_UNRESOLVED && zone == m->paint_pv_zone) {
    if (!gtavi_paint_preview_here(m)) {
      m->paint_now_want = 1;
      return -1;
    }
    return m->paint_pv_shown;  // the colour read at open: what stays if the player leaves
  }
  if (!gtavi_paint_now_fresh(m)) {
    return -1;
  }
  if (zone <= 1) {
    return m->paint_now_idx[zone];
  }
  if (!gtavi_paint_now_extra_valid(m)) {
    return -1;
  }
  return zone == 2   ? s_paint_now_extra.body_colour
         : zone == 3 ? s_paint_now_extra.rim_colour
                     : s_paint_now_extra.accent_colour;
}

GTAVI_SHARED int32_t gtavi_finish_index(int32_t zone, uint32_t token) {
  for (int32_t i = 0; token && token != UINT32_MAX && i < GTAVI_PAINT_TYPE_COUNT; ++i) {
    if (gtavi_paint_type_tokens[zone][i] == token) {
      return i;
    }
  }
  return -1;
}

int32_t gtavi_paint_finish_current_index(void* user, int32_t zone) {
  gtavi_worker_mem* m = (gtavi_worker_mem*)user;
  if (!m || zone < 0 || zone > 4) {
    return -1;
  }
  if (zone < GTAVI_PAINT_ZONES && m->paint_pv_state != GTAVI_PPV_IDLE &&
      m->paint_pv_state != GTAVI_PPV_UNRESOLVED && zone == m->paint_pv_zone) {
    if (m->paint_pv_finish) {
      if (!gtavi_paint_preview_here(m)) {
        m->paint_now_want = 1;
        return -1;
      }
      return m->paint_pv_back;
    }
    (void)gtavi_paint_current_index(user, zone);  // the preview's own rule, as before
    return m->paint_now_want ? -1 : m->paint_now_finish[zone];
  }
  if (!gtavi_paint_now_fresh(m)) {
    return -1;
  }
  if (zone < GTAVI_PAINT_ZONES) {
    return m->paint_now_finish[zone];
  }
  if (!gtavi_paint_now_extra_valid(m)) {
    return -1;
  }
  return zone == 2   ? s_paint_now_extra.body_finish
         : zone == 3 ? s_paint_now_extra.accent_finish
                     : s_paint_now_extra.rim_finish;
}

// The "Current" sample: both zones in one tick, only when asked and nothing is changing the car.
GTAVI_SHARED void gtavi_paint_now_tick(gtavi_worker_mem* m) {
  if (!m->paint_now_want || !m->core.state.open || gtavi_paint_busy(m) || gtavi_need_custom(m, 1)) {
    return;
  }
  m->paint_now_want = 0;
  uint64_t veh[2];
  uint64_t ent = 0;
  for (int32_t z = 0; z < GTAVI_PAINT_ZONES; ++z) {
    m->paint_now_idx[z] = -1;
    m->paint_now_finish[z] = -1;
  }
  int32_t body_colour = -1, body_finish = -1, rim_colour = -1;
  int32_t accent_colour = -1, accent_finish = -1, rim_finish = -1;
  uint32_t colours_read = 0;
  if (gtavi_paint_target(m, veh, &ent) == GTAVI_PAINT_R_NONE && gtavi_same_veh(veh, m->cur_veh)) {
    if (!m->vpb_active && m->paint_pv_state == GTAVI_PPV_IDLE) {
      gtavi_paint_select(m, veh, ent);
    }
    gtavi_paint_outside_check(m, veh, ent);
    for (int32_t z = 0; z < GTAVI_PAINT_ZONES; ++z) {
      const uint32_t colour = gtavi_paint_read(m, veh, z);
      if (colour != UINT32_MAX) {
        colours_read |= 1u << z;
        m->paint_now_idx[z] = gtavi_paint_palette_index(z, colour);
      }
      const uint32_t t = gtavi_paint_read_part(m, veh, z, GTAVI_PAINT_PART_FINISH);
      m->paint_now_finish[z] = gtavi_finish_index(z, t);
    }
    const volatile uintptr_t all_toks = (uintptr_t)gtavi_paint_all_tokens;
    if (all_toks && m->paint_now_idx[0] >= 0 && m->paint_now_idx[0] == m->paint_now_idx[1] &&
        gtavi_paint_read(m, veh, 2) == gtavi_paint_all_tokens[2][m->paint_now_idx[0]]) {
      body_colour = m->paint_now_idx[0];
    }
    if (m->paint_now_finish[0] >= 0 && m->paint_now_finish[0] == m->paint_now_finish[1] &&
        gtavi_paint_read_part(m, veh, 2, GTAVI_PAINT_PART_FINISH) ==
            gtavi_paint_type_tokens[2][m->paint_now_finish[0]]) {
      body_finish = m->paint_now_finish[0];
    }
    if (all_toks) {
      const uint32_t ac = gtavi_paint_read(m, veh, 3);
      for (int32_t i = 0; ac && ac != 0xffffffffu && i < GTAVI_PAINT_COLOUR_COUNT; ++i) {
        if (gtavi_paint_all_tokens[3][i] == ac) {
          accent_colour = i;
          break;
        }
      }
    }
    const uint32_t af = gtavi_paint_read_part(m, veh, 3, GTAVI_PAINT_PART_FINISH);
    accent_finish = gtavi_finish_index(3, af);
    rim_colour = gtavi_paint_rim_read_index(m, veh);
    rim_finish = gtavi_paint_rim_finish_read_index(m, veh);
  }
  m->paint_now_veh[0] = m->cur_veh[0];
  m->paint_now_veh[1] = m->cur_veh[1];
  m->paint_now_result_tick = m->paint_result_tick;
  m->paint_now_tick = m->tick_count;
  s_paint_now_extra.owner = m;
  s_paint_now_extra.veh[0] = m->cur_veh[0];
  s_paint_now_extra.veh[1] = m->cur_veh[1];
  s_paint_now_extra.ent = ent;
  s_paint_now_extra.tick = m->tick_count;
  s_paint_now_extra.result_tick = m->paint_result_tick;
  s_paint_now_extra.colours_read = colours_read;
  s_paint_now_extra.body_colour = body_colour;
  s_paint_now_extra.body_finish = body_finish;
  s_paint_now_extra.rim_colour = rim_colour;
  s_paint_now_extra.accent_colour = accent_colour;
  s_paint_now_extra.accent_finish = accent_finish;
  s_paint_now_extra.rim_finish = rim_finish;
}

void gtavi_feature_remove_tracker(int row, int32_t value, void* user) {
  (void)row;
  (void)value;
  gtavi_worker_mem* m = (gtavi_worker_mem*)user;
  if (m && !gtavi_user_change_busy(m) && !m->release_all) {
    m->tracker_from_spawn = 0;
    m->tracker_request = 1;
  }
}

static void gtavi_tracker_receipt(const gtavi_worker_mem* m, gtavi_op_state* out) {
  const int spawn = m->tracker_from_spawn;
  if (m->tracker_request || m->tracker_state != GTAVI_PAINT_IDLE) {
    out->status = spawn ? GTAVI_STATUS_WAITING : GTAVI_STATUS_PENDING;
    out->text = "Checking the tracker";
    return;
  }
  const int32_t r = m->tracker_result;
  if (r == GTAVI_PAINT_R_NONE || (spawn && r == GTAVI_PAINT_R_NO_TRACKER) ||
      !gtavi_recent(m, m->tracker_result_tick)) {
    return;
  }
  out->status = r == GTAVI_PAINT_R_DONE ? GTAVI_STATUS_DONE
                : r == GTAVI_PAINT_R_CANCELLED || r == GTAVI_PAINT_R_CHANGED
                    ? GTAVI_STATUS_CANCELLED
                    : GTAVI_STATUS_FAILED;
  out->text = r == GTAVI_PAINT_R_DONE      ? "Tracker removed"
              : r == GTAVI_PAINT_R_FAILED    ? "The tracker is still fitted"
              : r == GTAVI_PAINT_R_NO_DATA ? "This vehicle has no parts data"
              : r > 0 && r < (int32_t)(sizeof(k_paint_why) / sizeof(k_paint_why[0]))
                  ? k_paint_why[r]
                  : 0;
}

void gtavi_tracker_op(const gtavi_menu_item* it, gtavi_op_state* out, void* user) {
  (void)it;
  const gtavi_worker_mem* m = (const gtavi_worker_mem*)user;
  if (m && out && !m->tracker_from_spawn) gtavi_tracker_receipt(m, out);
}

void gtavi_spawn_untrack_op(const gtavi_menu_item* it, gtavi_op_state* out, void* user) {
  (void)it;
  const gtavi_worker_mem* m = (const gtavi_worker_mem*)user;
  if (!m) return;
  if (m->spawn_untrack_wait) {
    out->status = GTAVI_STATUS_WAITING;
    out->text = "Drive the new car soon to remove its tracker";
  } else if (m->spawn_untrack_result == GTAVI_SPAWN_PAINT_POSTED) {
    if (m->tracker_from_spawn) gtavi_tracker_receipt(m, out);
  } else if (!gtavi_recent(m, m->spawn_untrack_tick)) {
    return;
  } else if (m->spawn_untrack_result == GTAVI_SPAWN_PAINT_EXPIRED) {
    out->status = GTAVI_STATUS_FAILED;
    out->text = "Time ran out before tracker removal";
  } else if (m->spawn_untrack_result == GTAVI_SPAWN_PAINT_SKIPPED) {
    out->status = GTAVI_STATUS_CANCELLED;
    out->text = "Tracker removal canceled";
  }
}
