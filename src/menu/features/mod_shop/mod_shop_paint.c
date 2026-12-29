// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) RaringM
// Worker unit, Vehicle > Mod Shop, paint: one paint request on a car, from its guards and reads to
// the install, the readback and the restore or rollback, and Remove Tracker. The paint rows bind
// the vehicle and check availability in mod_shop_paint_requests.c, mod_shop_paint_tick.c runs this
// once a tick, and the picker's preview is mod_shop_paint_preview.c.
#include "menu/core/worker_internal.h"

#include "generated/catalog_paint.h"
#include "menu/features/mod_shop/mod_shop.h"
#include "menu/features/spawning/spawning.h"

// --- Vehicle > Paint ---
// A colour, coat or finish is an item with a token, installed, removed and read back with plain
// natives. One request at a time, and at most one install or remove per frame.
//
// Danger: the install natives dereference the car's customization data without a check. So every
// change first does, in the same frame, the lookup the game's own handlers do (veh_data_lookup_fn),
// and goes on only when it finds the data for this vehicle.
//
// A release drops queued paint. An unfinished change or preview stays held until putting it back is
// verified. A confirmed change stays on the car until the player restores it.

_Static_assert(GTAVI_PAINT_ZONES == GTAVI_PAINT_ZONE_COUNT, "paint zones match the catalog");

// The generated palette (catalog_paint.c) binds weakly, like the menu tables: a build or test
// without it links and paint stays unavailable.
#pragma weak gtavi_rim_paint_categories
#pragma weak gtavi_rim_paint_tokens
#pragma weak gtavi_rim_finish_categories
#pragma weak gtavi_rim_finish_tokens
#pragma weak gtavi_paint_body_colour_tokens
#pragma weak gtavi_paint_body_finish_tokens
#pragma weak gtavi_paint_all_tokens
#pragma weak gtavi_paint_tokens
#pragma weak gtavi_paint_categories
#pragma weak gtavi_paint_all_categories
#pragma weak gtavi_paint_layer_tokens
#pragma weak gtavi_paint_layer_categories
#pragma weak gtavi_paint_type_tokens
#pragma weak gtavi_paint_type_categories
#pragma weak gtavi_paint_type_kinds
GTAVI_SHARED int gtavi_paint_catalog(void) {
  const volatile uintptr_t t = (uintptr_t)gtavi_paint_tokens;  // volatile: no folded weak test
  const volatile uintptr_t c = (uintptr_t)gtavi_paint_categories;
  const volatile uintptr_t ac = (uintptr_t)gtavi_paint_all_categories;
  const volatile uintptr_t lt = (uintptr_t)gtavi_paint_layer_tokens;
  const volatile uintptr_t lc = (uintptr_t)gtavi_paint_layer_categories;
  const volatile uintptr_t tt = (uintptr_t)gtavi_paint_type_tokens;
  const volatile uintptr_t tc = (uintptr_t)gtavi_paint_type_categories;
  return t && c && ac && lt && lc && tt && tc;
}

// Only one item change per frame: exhausting the pending-node pool is fatal.
_Static_assert(GTAVI_PAINT_TYPE_COUNT <= 96, "paint_fin_ok/fail hold one bit per finish");

static int gtavi_bundle_kind(int32_t kind) {
  return (kind >= GTAVI_PAINT_KIND_BODY_COLOUR && kind <= GTAVI_PAINT_KIND_RIM_COLOUR) ||
         kind == GTAVI_PAINT_KIND_RIM_FINISH;
}

static int gtavi_paint_zone_or_restore(int32_t kind) {
  return kind == 0 || kind == 1 || kind == GTAVI_PAINT_KIND_RESTORE ||
         kind == GTAVI_PAINT_KIND_FINISH || kind == GTAVI_PAINT_KIND_FINISH + 1 ||
         kind == GTAVI_PAINT_KIND_ACCENT_COLOUR || kind == GTAVI_PAINT_KIND_ACCENT_FINISH;
}

// Only one change can run. Between bundles their target holds the last applied row's receipt.
// This is not paint_veh: keeping an already-fitted preview need not acquire Restore on that car.
GTAVI_SHARED void gtavi_paint_zone_receipt(gtavi_worker_mem* m, const uint64_t veh[2], uint64_t ent,
                                           uint32_t id) {
  if (m->paint_bundle_held || m->paint_request != GTAVI_PAINT_REQ_NONE) {
    return;
  }
  m->paint_bundle_veh[0] = veh[0];
  m->paint_bundle_veh[1] = veh[1];
  m->paint_bundle_ent = ent;
  m->paint_bundle_id = id;
}

static int gtavi_paint_bundle_here(const gtavi_worker_mem* m) {
  return m->paint_ctx_frames && m->paint_bundle_ent && m->paint_bundle_id == m->paint_ctx_id &&
         m->paint_bundle_ent == m->paint_ctx_ent &&
         gtavi_same_veh(m->paint_bundle_veh, m->cur_veh) &&
         gtavi_same_veh(m->paint_bundle_veh, m->paint_ctx_veh);
}

GTAVI_SHARED int gtavi_paint_receipt_current(const gtavi_worker_mem* m) {
  return !m->paint_request && gtavi_paint_bundle_here(m);
}

void gtavi_paint_op(void* user, int32_t kind, gtavi_op_state* out) {
  const gtavi_worker_mem* m = (const gtavi_worker_mem*)user;
  if (!m || !out) {
    return;
  }
  const int32_t req_kind = m->paint_request == GTAVI_PAINT_REQ_RIM_FINISH
                               ? GTAVI_PAINT_KIND_RIM_FINISH
                           : m->paint_request == GTAVI_PAINT_REQ_RIM_COLOUR
                               ? GTAVI_PAINT_KIND_RIM_COLOUR
                           : m->paint_request == GTAVI_PAINT_REQ_BODY_FINISH
                               ? GTAVI_PAINT_KIND_BODY_FINISH
                           : m->paint_request == GTAVI_PAINT_REQ_BODY_COLOUR
                               ? GTAVI_PAINT_KIND_BODY_COLOUR
                           : m->paint_request == GTAVI_PAINT_REQ_RESTORE ? GTAVI_PAINT_KIND_RESTORE
                           : m->paint_request == GTAVI_PAINT_REQ_FINISH
                               ? (m->paint_req_zone == 3 ? GTAVI_PAINT_KIND_ACCENT_FINISH
                                                         : GTAVI_PAINT_KIND_FINISH + m->paint_req_zone)
                           : m->paint_request == GTAVI_PAINT_REQ_SET
                               ? (m->paint_req_zone == 3 ? GTAVI_PAINT_KIND_ACCENT_COLOUR
                                                         : m->paint_req_zone)
                               : -1;
  if (req_kind == kind ||
      ((m->paint_state != GTAVI_PAINT_IDLE || m->paint_restore_mask || m->paint_bundle_held) &&
       (m->paint_bundle_retry ? kind == GTAVI_PAINT_KIND_RESTORE : m->paint_kind == kind))) {
    if (m->paint_bundle_retry && !gtavi_paint_receipt_current(m)) {
      return;
    }
    out->status = GTAVI_STATUS_PENDING;
    // Other finishes still need the busy status. Only the bound car gets progress text.
    if (kind == GTAVI_PAINT_KIND_RIM_FINISH && m->paint_bundle_held &&
        !gtavi_paint_bundle_here(m)) {
      return;
    }
    if (m->paint_bundle_held && m->paint_bundle_restore) {
      out->text = "Putting the paint back";
    } else if (kind == GTAVI_PAINT_KIND_RIM_FINISH && gtavi_paint_bundle_here(m) &&
               !gtavi_need_paint(user) && gtavi_bundle_recovery_free(m) >= 0 &&
               m->paint_pv_state == GTAVI_PPV_IDLE &&
               (!m->paint_bundle_held || !m->paint_bundle_cancelled)) {
      // Busy words replace the lock on the pressed row and opener. Cross stays blocked.
      out->text = "Applying paint";
    }
    return;
  }
  if (m->paint_kind != kind || m->paint_result == GTAVI_PAINT_R_NONE ||
      !gtavi_recent(m, m->paint_result_tick)) {
    return;
  }
  const int32_t r = m->paint_result;
  // A successful subset of a livery restore is not a whole-paint receipt.
  if (kind == GTAVI_PAINT_KIND_RESTORE && r == GTAVI_PAINT_R_DONE && m->vp_lv_notice.partial) return;
  const int applied = r == GTAVI_PAINT_R_DONE || r == GTAVI_PAINT_R_LAYER_FAILED;
  if ((r == GTAVI_PAINT_R_UNCONFIRMED ||
       (applied && (gtavi_bundle_kind(kind) || gtavi_paint_zone_or_restore(kind)))) &&
      !gtavi_paint_receipt_current(m)) {
    return;
  }
  out->status = r == GTAVI_PAINT_R_DONE        ? GTAVI_STATUS_DONE
                : r == GTAVI_PAINT_R_CANCELLED ? GTAVI_STATUS_CANCELLED
                                               : GTAVI_STATUS_FAILED;
  out->text = gtavi_paint_result_text(user, kind, r);
}

static void gtavi_paint_fin_colour_sample(gtavi_worker_mem* m, int32_t z, int32_t fi) {
  m->paint_fin_colour_tok[z] = gtavi_paint_read(m, m->paint_veh, z);
  m->paint_fin_colour_pal[z] = gtavi_paint_current(m, m->paint_veh, z);
  m->paint_fin_colour_for[z] = fi + 1;
}

GTAVI_SHARED int gtavi_pv_change(const gtavi_worker_mem* m) {
  return m->paint_kind >= GTAVI_PAINT_KIND_PREVIEW && m->paint_kind <= GTAVI_PAINT_KIND_PV_BACK + 1;
}

GTAVI_SHARED void gtavi_paint_report(gtavi_worker_mem* m, int32_t r) {
  m->paint_saved_step.active = 0;
  if (gtavi_pv_change(m)) {
    m->paint_state = GTAVI_PAINT_IDLE;
    m->paint_wait = 0;
    m->paint_restore_mask = 0;
    gtavi_pv_report(m, r);  // a preview's own change: never the last paint result or a notification
    return;
  }
  const int livery = m->vp_lv_notice.phase == GTAVI_LV_NOTICE_PAINT &&
                     m->paint_kind == GTAVI_PAINT_KIND_RESTORE;
  m->vp_lv_notice.partial = livery && r == GTAVI_PAINT_R_DONE && m->vp_lv_conflict;
  m->paint_result = r;
  m->paint_result_tick = m->tick_count;
  m->paint_state = GTAVI_PAINT_IDLE;
  m->paint_wait = 0;
  m->paint_restore_mask = 0;
  if (m->paint_kind == GTAVI_PAINT_KIND_RESTORE) {
    m->paint_restore_result = r;
  }
  // A retry already carries its own target, which may differ from the last painted car.
  if (!m->paint_bundle_retry && (r == GTAVI_PAINT_R_DONE || r == GTAVI_PAINT_R_LAYER_FAILED) &&
      gtavi_paint_zone_or_restore(m->paint_kind)) {
    gtavi_paint_zone_receipt(m, m->paint_veh, m->paint_veh_ent, m->paint_veh_id);
  }
  if (m->paint_pv_state == GTAVI_PPV_UNRESOLVED) {
    gtavi_pv_superseded(m, r);  // the player's own change of that zone ends an unresolved revert
  }
  const int32_t fi = m->paint_fin_index - 1;
  if ((m->paint_kind == GTAVI_PAINT_KIND_FINISH || m->paint_kind == GTAVI_PAINT_KIND_FINISH + 1) &&
      fi >= 0 && fi < GTAVI_PAINT_TYPE_COUNT &&
      (r == GTAVI_PAINT_R_DONE || r == GTAVI_PAINT_R_FAILED)) {
    uint32_t* const w = r == GTAVI_PAINT_R_DONE ? m->paint_fin_ok : m->paint_fin_fail;
    w[fi / 32] |= 1u << (fi % 32);
    const int32_t z = m->paint_kind - GTAVI_PAINT_KIND_FINISH;
    if (r == GTAVI_PAINT_R_DONE) {
      gtavi_paint_fin_colour_sample(m, z, fi);
    }
  }
  m->paint_fin_index = 0;
  // The paint slot is exclusive through readback. Complete its originating option exactly once.
  if (m->spawn_paint_result == GTAVI_SPAWN_PAINT_POSTED) {
    if (r == GTAVI_PAINT_R_LAYER_FAILED) {
      m->paint_layer_failures++;
    }
    gtavi_spawn_paint_reply(m, r);
    return;
  }
  if (m->vpb_active) {
    return;  // a saved-build apply reports once, at its end
  }
  const int finish = m->paint_kind == GTAVI_PAINT_KIND_BODY_FINISH ||
                     m->paint_kind == GTAVI_PAINT_KIND_RIM_FINISH ||
                     m->paint_kind == GTAVI_PAINT_KIND_ACCENT_FINISH ||
                     m->paint_kind == GTAVI_PAINT_KIND_FINISH ||
                     m->paint_kind == GTAVI_PAINT_KIND_FINISH + 1;
  // Once dispatched, a livery restore owns one result even if its parts list was dropped.
  if (livery) {
    m->vp_lv_notice.phase = GTAVI_LV_NOTICE_NONE;
    if (m->release_all || gtavi_all_off_selects(m, GTAVI_RELEASE_STOP) ||
        r == GTAVI_PAINT_R_CANCELLED) return;
  }
  if (r == GTAVI_PAINT_R_DONE && !m->vp_lv_notice.partial) {
    gtavi_worker_toast(m, GTAVI_TOAST_SUCCESS,
                       m->paint_bundle_retry                      ? "Interrupted respray put back"
                       : m->paint_kind == GTAVI_PAINT_KIND_RESTORE ? "Original paint restored"
                       : finish                                  ? "Finish applied"
                                                                 : "Paint applied");
  } else if (r == GTAVI_PAINT_R_COVERED || r == GTAVI_PAINT_R_NO_FINISH) {
    gtavi_worker_toast(m, GTAVI_TOAST_WARN, k_paint_why[r]);
  } else if (r == GTAVI_PAINT_R_UNCONFIRMED) {
    gtavi_worker_toast(m, GTAVI_TOAST_WARN, k_respray_blocked);
  } else if (r == GTAVI_PAINT_R_LAYER_FAILED) {
    m->paint_layer_failures++;
    gtavi_worker_toast(m, GTAVI_TOAST_WARN, "Color set, second coat not applied");
  } else if (r == GTAVI_PAINT_R_FAILED || r == GTAVI_PAINT_R_READ_FAILED) {
    gtavi_worker_toast(m, GTAVI_TOAST_ERROR,
                       m->paint_kind == GTAVI_PAINT_KIND_RESTORE ? "The paint was not restored"
                       : finish                                  ? "The finish was not applied"
                                                                 : "The paint was not applied");
  } else if (livery && (r != GTAVI_PAINT_R_NOTHING || m->vp_lv_conflict)) {
    m->vp_lv_notice.phase = GTAVI_LV_NOTICE_LOST;
  }
}

// The category that holds a zone's colour, second coat or finish.
GTAVI_SHARED uint32_t gtavi_paint_part_category(int32_t zone, int32_t part) {
  if (zone >= GTAVI_PAINT_RIM_FIRST && zone < GTAVI_PAINT_TRACKED_ZONES) {
    if (part == GTAVI_PAINT_PART_FINISH) {
      const volatile uintptr_t rim_fin = (uintptr_t)gtavi_rim_finish_categories;
      return rim_fin ? gtavi_rim_finish_categories[zone - GTAVI_PAINT_RIM_FIRST] : 0;
    }
    const volatile uintptr_t rims = (uintptr_t)gtavi_rim_paint_categories;
    return rims && part >= 0 && part <= GTAVI_PAINT_PART_LAYER
               ? gtavi_rim_paint_categories[zone - GTAVI_PAINT_RIM_FIRST][part]
               : 0;
  }
  return part == GTAVI_PAINT_PART_LAYER    ? gtavi_paint_layer_categories[zone]
         : part == GTAVI_PAINT_PART_FINISH ? gtavi_paint_type_categories[zone]
                                           : gtavi_paint_all_categories[zone];
}

// The zone and part a paint category holds (any of the five zones); 0 for any other category.
GTAVI_SHARED int gtavi_paint_cat_part(uint32_t cat, int32_t* zone, int32_t* part) {
  if (!gtavi_paint_catalog()) {
    return 0;  // a build without the palette has no paint categories
  }
  for (int32_t z = 0; cat && z < GTAVI_PAINT_ALL_ZONE_COUNT; ++z) {
    for (int32_t p = GTAVI_PAINT_PART_COLOUR; p <= GTAVI_PAINT_PART_FINISH; ++p) {
      if (gtavi_paint_part_category(z, p) == cat) {
        if (zone) {
          *zone = z;
        }
        if (part) {
          *part = p;
        }
        return 1;
      }
    }
  }
  return 0;
}

int gtavi_build_cat_is_paint(uint32_t cat) {
  return gtavi_paint_cat_part(cat, 0, 0);
}

int32_t gtavi_build_cat_colour_zone(uint32_t cat) {
  int32_t z = 0, p = 0;
  return gtavi_paint_cat_part(cat, &z, &p) && p == GTAVI_PAINT_PART_COLOUR ? z : -1;
}

// The item fitted in a category: its token, 0 for none, -1 when the car could not be read. The game
// can miss a reading and answer 0 for a fitted item, so 0 counts only when a second call agrees.
// `calls` counts the calls (0 = not counted).
GTAVI_SHARED GTAVI_OUTLINE int32_t gtavi_item_read(gtavi_worker_mem* m, const uint64_t veh[2],
                                                   uint32_t cat, uint32_t* calls) {
  int32_t v = 0;
  for (int n = 0; n < 2 && !v; ++n) {
    if (calls) ++*calls;
    const uint64_t t0 = gtavi_tsc();
    v = gtavi_ret_i32(GTAVI_ECALL1(m, VEH_ITEM_GET_INSTALLED, veh, GTAVI_PLAIN, cat));
    gtavi_perf_add(&m->vp_rb_perf, t0, gtavi_tsc());
  }
  return v;
}

GTAVI_SHARED GTAVI_OUTLINE uint32_t gtavi_paint_read_part(gtavi_worker_mem* m,
                                                          const uint64_t veh[2], int32_t zone,
                                                          int32_t part) {
  m->paint_last_read =
      gtavi_item_read(m, veh, gtavi_paint_part_category(zone, part), &m->paint_readbacks);
  return (uint32_t)m->paint_last_read;
}

GTAVI_SHARED uint32_t gtavi_paint_read(gtavi_worker_mem* m, const uint64_t veh[2], int32_t zone) {
  return gtavi_paint_read_part(m, veh, zone, GTAVI_PAINT_PART_COLOUR);
}

static GTAVI_OUTLINE const uint8_t* gtavi_paint_vehicle(gtavi_worker_mem* m,
                                                        const uint64_t veh[2]) {
  const uint8_t* ent = gtavi_entity_ptr(m, veh);
  return ent && ent[GTAVI_ENTITY_TYPE_OFFSET] == GTAVI_ENTITY_TYPE_VEHICLE ? ent : 0;
}

// The vehicle the player drives, when an item change (paint, Remove Tracker) may run on it now:
// GTAVI_PAINT_R_NONE and veh / ent filled, or the refusal. The data lookup comes last, in the frame
// of the change.
GTAVI_SHARED int32_t gtavi_custom_target(gtavi_worker_mem* m, uint64_t veh[2], uint64_t* ent_out) {
  uint64_t h[2];
  if (!GTAVI_NAT(m, VEH_ITEM_INSTALL) || !GTAVI_NAT(m, VEH_ITEM_REMOVE) ||
      !GTAVI_NAT(m, VEH_ITEM_GET_INSTALLED) || !GTAVI_NAT(m, GET_VEHICLE_PED_IS_USING) ||
      !GTAVI_NAT(m, GET_PED_IN_VEHICLE_SEAT) || !GTAVI_NAT(m, IS_ENTITY_A_MISSION_ENTITY) ||
      !GTAVI_NAT(m, IS_ENTITY_A_VEHICLE) || !GTAVI_NAT(m, IS_ENTITY_DEAD) || !m->entity_resolver ||
      !m->veh_data_lookup_fn) {
    return GTAVI_PAINT_R_UNBOUND;
  }
  if (!gtavi_player_ped_ptr(m) || !gtavi_player_handle(m, h)) {
    return GTAVI_PAINT_R_NO_PLAYER;
  }
  gtavi_ped_vehicle(m, h, veh);
  if (!veh[0] && !veh[1]) {
    return GTAVI_PAINT_R_NO_VEHICLE;
  }
  const uint8_t* ent = gtavi_paint_vehicle(m, veh);
  if (!ent) {
    return GTAVI_PAINT_R_READ_FAILED;
  }
  const uint32_t id = *(const uint32_t*)(ent + GTAVI_ENTITY_ID_OFFSET);
  uint64_t driver[2];
  gtavi_vehicle_driver(m, veh, driver);
  if (!gtavi_same_veh(driver, h)) {
    return GTAVI_PAINT_R_NOT_DRIVER;
  }
  if (!gtavi_ret_bool(GTAVI_ECALL0(m, IS_ENTITY_A_VEHICLE, veh, GTAVI_PLAIN)) ||
      gtavi_ret_bool(GTAVI_ECALL0(m, IS_ENTITY_DEAD, veh, GTAVI_PLAIN))) {
    return GTAVI_PAINT_R_NO_DATA;
  }
  // The seat and liveness reads must still belong to the same car.
  if (gtavi_paint_vehicle(m, veh) != ent ||
      *(const uint32_t*)(ent + GTAVI_ENTITY_ID_OFFSET) != id) {
    return GTAVI_PAINT_R_READ_FAILED;
  }
  if (!gtavi_game_lookup(m->veh_data_lookup_fn, id)) {
    return GTAVI_PAINT_R_NO_DATA;  // the null data object the install natives would dereference
  }
  *ent_out = (uint64_t)(uintptr_t)ent;
  return GTAVI_PAINT_R_NONE;
}

// The car a preview bound, for its revert: still that vehicle, alive, with its customization data.
// Whoever drives it: the driver check is for opening a preview, not for putting its colour back.
static int32_t gtavi_paint_bound_target(gtavi_worker_mem* m, const uint64_t veh[2],
                                        uint64_t bound_ent, uint32_t bound_id,
                                        uint64_t bound_model) {
  if (!GTAVI_NAT(m, VEH_ITEM_INSTALL) || !GTAVI_NAT(m, VEH_ITEM_REMOVE) ||
      !GTAVI_NAT(m, VEH_ITEM_GET_INSTALLED) || !GTAVI_NAT(m, IS_ENTITY_A_VEHICLE) ||
      !GTAVI_NAT(m, IS_ENTITY_DEAD) || !m->entity_resolver || !m->veh_data_lookup_fn) {
    return GTAVI_PAINT_R_UNBOUND;
  }
  if (!gtavi_ret_bool(GTAVI_ECALL0(m, IS_ENTITY_A_VEHICLE, veh, GTAVI_PLAIN)) ||
      gtavi_ret_bool(GTAVI_ECALL0(m, IS_ENTITY_DEAD, veh, GTAVI_PLAIN))) {
    return GTAVI_PAINT_R_NO_DATA;
  }
  const int32_t why =
      gtavi_paint_bound_entity(gtavi_entity_ptr(m, veh), bound_ent, bound_id, bound_model);
  if (why != GTAVI_PAINT_R_NONE) {
    return why;
  }
  return gtavi_game_lookup(m->veh_data_lookup_fn, bound_id) ? GTAVI_PAINT_R_NONE
                                                            : GTAVI_PAINT_R_READ_FAILED;
}

GTAVI_SHARED int32_t gtavi_pv_identity(const gtavi_worker_mem* m, const uint8_t* ent) {
  return gtavi_paint_bound_entity(ent, m->paint_pv_ent, m->paint_pv_id, m->paint_pv_model);
}

GTAVI_SHARED int32_t gtavi_pv_bound_target(gtavi_worker_mem* m, uint64_t veh[2],
                                           uint64_t* ent_out) {
  veh[0] = m->paint_pv_veh[0];
  veh[1] = m->paint_pv_veh[1];
  *ent_out = m->paint_pv_ent;
  const int32_t why = gtavi_paint_bound_target(m, veh, *ent_out, m->paint_pv_id,
                                               m->paint_pv_finish ? 0 : m->paint_pv_model);
  if (why != GTAVI_PAINT_R_NO_DATA) {
    return why;
  }
  // "Not a vehicle" or "dead" can be a passing answer. The preview is given up only when the handle
  // names another car or this one is gone; else the way back is tried again.
  const uint8_t* now = gtavi_entity_ptr(m, veh);
  const int over = now ? gtavi_pv_identity(m, now) == GTAVI_PAINT_R_NO_DATA
                       : gtavi_paint_car_gone(m, veh, m->paint_pv_ent, m->paint_pv_id);
  return over ? why : GTAVI_PAINT_R_READ_FAILED;
}

// Paint also needs its palette linked. A preview's revert takes the bound car instead.
GTAVI_SHARED int32_t gtavi_paint_target(gtavi_worker_mem* m, uint64_t veh[2], uint64_t* ent_out) {
  if (!gtavi_paint_catalog()) {
    return GTAVI_PAINT_R_UNBOUND;
  }
  return m->paint_pv_reverting ? gtavi_pv_bound_target(m, veh, ent_out)
                               : gtavi_custom_target(m, veh, ent_out);
}

// --- Installed-item scan (paintscan diagnostic build only; read only) ---
// The game's own paint shop changes a car's colour through slots of its own, so the categories the
// paint rows read can stay as they were. This reads what is installed in every category below, one
// pass at a time. Comparing a pass from before a respray with one from after shows which category
// the shop writes.
#define GTAVI_PSCAN_PERIOD 30u
#define GTAVI_PSCAN_MAX 32
static const uint32_t k_pscan_categories[] = {
    // The colour of paint zones 1 to 5 (gtavi_paint_all_categories).
    0xfdb508cbu,
    0x96853611u,
    0x5a3d8325u,
    0xe2a9482fu,
    0xca4430c4u,
    // Their second coat (gtavi_paint_layer_categories).
    0xace68306u,
    0x7f520968u,
    0x05271c29u,
    0x68dbe4f2u,
    0x69d2023bu,
    // Their finish (gtavi_paint_type_categories).
    0xc22b0bd3u,
    0x1fd596cbu,
    0xdd9e4400u,
    0x6791dbb5u,
    0xfd5446d9u,
    // The slot that pairs each zone's colour with its second coat.
    0x6111a819u,
    0x0ee0d415u,
    0xaf7c31ecu,
    0x6b7cd98du,
    0xfcc27e2bu,
    // The stock shop's own slots.
    0x45080836u,  // Respray
    0x1b060a0cu,  // Paint Type
    // Panel colours.
    0x138dff3fu,  // respray_ext_roof
    0x0c11ae5au,  // respray_ext_bumper_f
    0x18ec47fbu,  // respray_ext_bumper_r
    0xad04b881u,  // respray_ext_bonnet
    0x07fd5385u,  // respray_ext_bodyshell
    // Detail colours.
    0x2d2757fbu,  // respray_ext_trim1
    0x0d18aab9u,  // respray_ext_mirrors
    0x24ca341cu,  // respray_ext_grill
    0x341c88cau,  // respray_ext_badge
    0x35c7e31du,  // respray_ext_door_handle
};
#define GTAVI_PSCAN_COUNT ((int)(sizeof(k_pscan_categories) / sizeof(k_pscan_categories[0])))
_Static_assert(sizeof(k_pscan_categories) / sizeof(k_pscan_categories[0]) <= GTAVI_PSCAN_MAX,
               "the scan's list fits pscan_cat and pscan_tok");

GTAVI_SHARED void gtavi_worker_paint_scan(gtavi_worker_mem* m) {
  if (!m->pscan_enabled || m->release_all || m->tick_count % GTAVI_PSCAN_PERIOD != 0) {
    return;
  }
  uint64_t veh[2];
  uint64_t ent = 0;
  if (gtavi_paint_target(m, veh, &ent) != GTAVI_PAINT_R_NONE) {
    return;  // on foot, a passenger, a story vehicle, no item data: nothing is read
  }
  for (int i = 0; i < GTAVI_PSCAN_COUNT; ++i) {
    const uint32_t cat = k_pscan_categories[i];
    m->pscan_calls++;
    m->pscan_cat[i] = cat;
    m->pscan_tok[i] =
        (uint32_t)gtavi_ret_i32(GTAVI_ECALL1(m, VEH_ITEM_GET_INSTALLED, veh, GTAVI_PLAIN, cat));
  }
  m->pscan_n = (uint32_t)GTAVI_PSCAN_COUNT;
  m->pscan_veh[0] = veh[0];
  m->pscan_veh[1] = veh[1];
  m->pscan_tick = m->tick_count;
  m->pscan_gen++;
}

static int gtavi_paint_no_colour(int32_t z, uint32_t finish);

static void gtavi_paint_verify_begin(gtavi_worker_mem* m, int32_t zone, int32_t part,
                                     uint32_t expect) {
  m->paint_state = GTAVI_PAINT_VERIFY;
  m->paint_verify_zone = zone;
  m->paint_part = part;
  m->paint_expect = expect;
  m->paint_wait = GTAVI_PAINT_VERIFY_FRAMES;
}

// The one change of a frame: `want` goes on, or, when the part should be empty, what is fitted now
// comes off (`fitted` 0: nothing to do, and the readback confirms the empty category).
GTAVI_SHARED void gtavi_paint_put(gtavi_worker_mem* m, const uint64_t veh[2], int32_t zone,
                                  int32_t part, uint32_t want, uint32_t fitted) {
  const int remove = !want && fitted && fitted != UINT32_MAX;
  if (want) {
    GTAVI_ECALL1(m, VEH_ITEM_INSTALL, veh, GTAVI_PLAIN, want);
    m->paint_installs++;
  } else if (remove) {
    GTAVI_ECALL1(m, VEH_ITEM_REMOVE, veh, GTAVI_PLAIN, fitted);
    m->paint_removes++;
  }
  // A covering finish takes the coat off too, so it changes the coat's as-found place as well.
  const int coat = part == GTAVI_PAINT_PART_LAYER ||
                   (part == GTAVI_PAINT_PART_FINISH && gtavi_paint_no_colour(zone, want));
  if ((want || remove) && (zone >= GTAVI_PAINT_RIM_FIRST || coat)) {
    const int pv = gtavi_pv_change(m);
    gtavi_vp_stock_changed(m, veh, pv ? m->paint_pv_ent : m->paint_veh_ent,
                           pv ? m->paint_pv_id : m->paint_veh_id,
                           zone >= GTAVI_PAINT_RIM_FIRST ? 0 : gtavi_paint_layer_categories[zone]);
  }
  if (zone < GTAVI_PAINT_ZONES && m->paint_kind == GTAVI_PAINT_KIND_PREVIEW + zone) {
    if (part == GTAVI_PAINT_PART_FINISH) {
      m->paint_pv_posted_type = want;
    } else {
      m->paint_pv_posted[part] = want;
    }
    m->paint_pv_dirty = 1;
  }
  gtavi_saved_paint_step* step = &m->paint_saved_step;
  if (step->active) {
    step->posted |= 1u << part;
    step->want[part] = want;
  }
  gtavi_paint_verify_begin(m, zone, part, want);
}

// Compare only addresses freshly resolved by the caller, never a cached pointer alone.
GTAVI_SHARED int gtavi_paint_record_here(const gtavi_worker_mem* m, const uint64_t veh[2],
                                         uint64_t ent) {
  return gtavi_same_veh(veh, m->paint_veh) && ent && ent == m->paint_veh_ent &&
         *(const uint32_t*)(uintptr_t)(ent + GTAVI_ENTITY_ID_OFFSET) == m->paint_veh_id &&
         gtavi_entity_model_raw((const uint8_t*)(uintptr_t)ent) == m->paint_veh_model;
}

GTAVI_SHARED void gtavi_paint_player_choice(gtavi_worker_mem* m, uint32_t bit) {
  m->paint_restore_pending &= ~bit;
  m->vp_lv_owed &= ~bit;
  m->vp_lv_conflict &= ~bit;
}

// Recheck the driver and the original vehicle before the next write.
static int32_t gtavi_paint_same_target(gtavi_worker_mem* m, uint64_t veh[2]) {
  uint64_t ent = 0;
  const int32_t why = gtavi_paint_target(m, veh, &ent);
  if (why != GTAVI_PAINT_R_NONE) {
    return why;
  }
  if (gtavi_pv_change(m)) {
    return gtavi_same_veh(veh, m->paint_pv_veh) &&
                   gtavi_pv_identity(m, (const uint8_t*)(uintptr_t)ent) == GTAVI_PAINT_R_NONE
               ? GTAVI_PAINT_R_NONE
               : GTAVI_PAINT_R_OTHER_VEHICLE;
  }
  return gtavi_paint_record_here(m, veh, ent) ? GTAVI_PAINT_R_NONE : GTAVI_PAINT_R_OTHER_VEHICLE;
}

// The second half of a colour change, on the frame the colour read back: the colour's own second
// coat goes on (a colour without one takes the fitted coat off), or, in a restore, the original.
static void gtavi_paint_layer_step(gtavi_worker_mem* m, int32_t z, uint32_t want) {
  uint64_t veh[2];
  const int32_t why = gtavi_paint_same_target(m, veh);
  if (why != GTAVI_PAINT_R_NONE) {
    gtavi_paint_report(m, why);
    return;
  }
  const uint32_t coat = gtavi_paint_read_part(m, veh, z, GTAVI_PAINT_PART_LAYER);
  const int restore = m->paint_kind == GTAVI_PAINT_KIND_RESTORE;
  const int pv = gtavi_pv_change(m);
  const uint32_t before = pv ? m->paint_pv_stuck_layer : m->paint_cur_layer[z];
  const uint32_t seen = pv ? before : m->paint_seen[z][GTAVI_PAINT_PART_LAYER];
  if (coat == UINT32_MAX) {
    gtavi_paint_report(m, GTAVI_PAINT_R_READ_FAILED);
    return;
  }
  if (coat != before && coat != want && coat != seen) {
    if (m->paint_pv_reverting) {
      gtavi_pv_displaced(m);
    } else if (restore) {
      m->paint_orig_layer[z] = coat;
      m->paint_outside++;
      m->paint_ours &= ~(1u << m->paint_restore_bit);
      m->vp_lv_owed &= ~(1u << m->paint_restore_bit);
      m->paint_state = GTAVI_PAINT_IDLE;
      m->paint_wait = 0;
      if (!m->paint_restore_mask) {
        gtavi_paint_report(m, GTAVI_PAINT_R_DONE);
      }
    } else {
      gtavi_paint_report(m, GTAVI_PAINT_R_FAILED);
    }
    return;
  }
  if (!restore && !pv) {
    m->paint_cur_layer[z] = want;
  }
  gtavi_paint_put(m, veh, z, GTAVI_PAINT_PART_LAYER, want, want ? 0u : coat);
}

static void gtavi_paint_bit_decode(int32_t bit, int32_t* zone, int* is_finish) {
  if (bit == 14 || bit == 15) {
    *zone = 4;
    *is_finish = bit == 15;
  } else if (bit >= 11 && bit <= 13) {
    *zone = GTAVI_PAINT_RIM_FIRST + (bit - 11);
    *is_finish = 1;
  } else if (bit == 9 || bit == 10) {
    *zone = 3;
    *is_finish = bit == 10;
  } else if (bit >= 6 && bit <= 8) {
    *zone = GTAVI_PAINT_RIM_FIRST + (bit - 6);
    *is_finish = 0;
  } else if (bit == 4 || bit == 5) {
    *zone = 2;
    *is_finish = bit == 5;
  } else {
    *zone = bit & 1;
    *is_finish = bit >= 2;
  }
}

static int gtavi_saved_paint_ready(gtavi_worker_mem* m) {
  if (gtavi_bundle_recovery_free(m) < 0) {
    gtavi_paint_report(m, GTAVI_PAINT_R_RECOVERY_FULL);
    return 0;
  }
  return 1;
}

static void gtavi_saved_paint_capture(gtavi_worker_mem* m, int32_t z, int32_t part, uint32_t before,
                                      uint32_t coat) {
  gtavi_saved_paint_step* step = &m->paint_saved_step;
  m->paint_bundle_ped = gtavi_player_ped_ptr(m);
  step->zone = z;
  step->active = 1;
  step->posted = step->seen = 0;
  step->before[GTAVI_PAINT_PART_LAYER] = coat;
  step->before[part] = before;
  step->cur[GTAVI_PAINT_PART_COLOUR] = m->paint_cur[z];
  step->cur[GTAVI_PAINT_PART_LAYER] = m->paint_cur_layer[z];
  step->cur[GTAVI_PAINT_PART_FINISH] = m->paint_cur_type[z];
  step->ours = m->paint_ours & (gtavi_paint_colour_bit(z) | gtavi_paint_finish_bit(z));
}

static uint32_t gtavi_paint_outside_zone(gtavi_worker_mem* m, const uint64_t veh[2], int32_t z,
                                         uint32_t mask, uint32_t* fitted_base);

// A body zone without a finish, or with a finish that covers it, cannot take color.
static int gtavi_paint_no_colour(int32_t z, uint32_t finish) {
  if (z >= GTAVI_PAINT_ALL_ZONE_COUNT) {
    return 0;
  }
  if (!finish) {
    return 1;
  }
  const volatile uintptr_t kinds = (uintptr_t)gtavi_paint_type_kinds;
  const volatile uintptr_t tokens = (uintptr_t)gtavi_paint_type_tokens;
  if (!kinds || !tokens) {
    return 0;
  }
  const int32_t i = gtavi_finish_index(z, finish);
  return i >= 0 && (gtavi_paint_type_kinds[i] & GTAVI_PAINT_TYPE_F_NO_COLOUR);
}

// Refuse a colour the zone cannot take, before the write. The game drops it, and undoing a change
// waits until every token it sent has shown: that wait would never end and the car's paint would
// stay locked. A saved build may still try a zone without a finish; it counts and reports what did
// not go on.
static int gtavi_paint_colour_refused(gtavi_worker_mem* m, const uint64_t veh[2], int32_t z,
                                      int build) {
  const uint32_t t = gtavi_paint_read_part(m, veh, z, GTAVI_PAINT_PART_FINISH);
  if (t != UINT32_MAX && ((build && !t) || !gtavi_paint_no_colour(z, t))) {
    return 0;
  }
  gtavi_paint_report(m, t == UINT32_MAX ? GTAVI_PAINT_R_READ_FAILED
                        : t             ? GTAVI_PAINT_R_COVERED
                                        : GTAVI_PAINT_R_NO_FINISH);
  return 1;
}

// A covering finish can remove the color and coat. Record both before sending it.
static int32_t gtavi_paint_claim_covered(gtavi_worker_mem* m, const uint64_t veh[2], int32_t z) {
  const uint32_t bit = gtavi_paint_colour_bit(z);
  if (gtavi_paint_outside_zone(m, veh, z, bit, 0)) {
    return GTAVI_PAINT_R_READ_FAILED;
  }
  const int owned = (m->paint_ours & bit) != 0;
  uint32_t c = 0, l = 0;
  if (!owned) {
    c = gtavi_paint_read(m, veh, z);
    l = gtavi_paint_read_part(m, veh, z, GTAVI_PAINT_PART_LAYER);
    if (c == UINT32_MAX || l == UINT32_MAX) {
      return GTAVI_PAINT_R_READ_FAILED;
    }
  }
  uint64_t current[2];
  const int32_t why = gtavi_paint_same_target(m, current);
  if (why != GTAVI_PAINT_R_NONE || !gtavi_same_veh(current, veh)) {
    return why != GTAVI_PAINT_R_NONE ? why : GTAVI_PAINT_R_OTHER_VEHICLE;
  }
  if (!owned) {
    if (!c && !l) {
      return GTAVI_PAINT_R_NONE;
    }
    m->paint_orig[z] = c;
    m->paint_orig_layer[z] = l;
    gtavi_paint_claim(m, z, bit);
  }
  m->paint_cur[z] = m->paint_cur_layer[z] = 0;
  return GTAVI_PAINT_R_NONE;
}

// One step of a restore: the lowest bit left in paint_restore_mask, on the same vehicle only. The
// finish goes back first when the fitted one keeps the colour off. Each value is read again right
// before writing, so a change made outside the menu between two steps is never overwritten.
GTAVI_SHARED void gtavi_paint_restore_step(gtavi_worker_mem* m) {
  uint64_t veh[2];
  const int32_t why = gtavi_paint_same_target(m, veh);
  if (why != GTAVI_PAINT_R_NONE) {
    gtavi_paint_report(m, why);
    return;
  }
  while (m->paint_restore_mask) {
    int32_t b = 0;
    while (!(m->paint_restore_mask & (1u << b))) {
      ++b;
    }
    int32_t z = 0;
    int is_finish = 0;
    gtavi_paint_bit_decode(b, &z, &is_finish);
    const uint32_t finish = gtavi_paint_finish_bit(z);
    if (!is_finish && (m->paint_restore_mask & finish) &&
        gtavi_paint_no_colour(z, m->paint_seen[z][GTAVI_PAINT_PART_FINISH])) {
      b = __builtin_ctz(finish);
      is_finish = 1;
    }
    m->paint_restore_mask &= ~(1u << b);
    if (m->paint_restore_bit >= 0) {  // the first step was checked this frame, before the mask
      const uint32_t bit = 1u << b;
      if (gtavi_paint_outside_zone(m, veh, z, bit, 0)) {
        gtavi_paint_report(m, GTAVI_PAINT_R_READ_FAILED);
        return;
      }
      if (!(m->paint_ours & bit)) {
        continue;
      }
    }
    m->paint_restore_bit = b;
    m->paint_restore_steps++;
    if (is_finish) {
      gtavi_paint_put(m, veh, z, GTAVI_PAINT_PART_FINISH, m->paint_orig_type[z],
                      m->paint_seen[z][GTAVI_PAINT_PART_FINISH]);
    } else {
      gtavi_paint_put(m, veh, z, GTAVI_PAINT_PART_COLOUR, m->paint_orig[z],
                      m->paint_seen[z][GTAVI_PAINT_PART_COLOUR]);
    }
    return;
  }
  gtavi_paint_report(m, m->paint_restore_bit >= 0 ? GTAVI_PAINT_R_DONE : GTAVI_PAINT_R_NOTHING);
}

// The readback matched: the next half of the change, the next zone of a restore, or the result.
GTAVI_SHARED void gtavi_paint_verified(gtavi_worker_mem* m) {
  if (m->paint_saved_step.active) {
    m->paint_saved_step.seen |= 1u << m->paint_part;
  }
  const int32_t z = m->paint_verify_zone;
  const int restore = m->paint_kind == GTAVI_PAINT_KIND_RESTORE;
  if (z < GTAVI_PAINT_ZONES && m->paint_kind == GTAVI_PAINT_KIND_PREVIEW + z) {
    if (m->paint_part == GTAVI_PAINT_PART_FINISH) {
      m->paint_pv_fitted_type = m->paint_expect;
    } else if (m->paint_part == GTAVI_PAINT_PART_COLOUR) {
      m->paint_pv_stuck = m->paint_expect;
    } else {
      m->paint_pv_stuck_layer = m->paint_expect;
    }
  } else {
    m->paint_seen[z][m->paint_part] = m->paint_expect;
  }
  if (m->paint_part == GTAVI_PAINT_PART_COLOUR && m->paint_kind != GTAVI_PAINT_KIND_RAW) {
    const uint32_t want = restore ? m->paint_orig_layer[z]
                          : m->paint_pv_reverting ? m->paint_pv_back_layer
                                                 : gtavi_paint_layer_tokens[z][m->paint_req_index];
    gtavi_paint_layer_step(m, z, want);
    return;
  }
  m->paint_state = GTAVI_PAINT_IDLE;
  m->paint_wait = 0;
  if (m->paint_part == GTAVI_PAINT_PART_LAYER && m->paint_kind != GTAVI_PAINT_KIND_RAW) {
    const int pv = gtavi_pv_change(m);
    const uint32_t base = gtavi_paint_read(m, pv ? m->paint_pv_veh : m->paint_veh, z);
    const uint32_t expected = restore                 ? m->paint_orig[z]
                              : !pv                   ? m->paint_cur[z]
                              : m->paint_pv_reverting ? m->paint_pv_back_tok
                                                      : m->paint_pv_stuck;
    if (base != expected) {
      gtavi_paint_report(m, base == UINT32_MAX ? GTAVI_PAINT_R_READ_FAILED : GTAVI_PAINT_R_FAILED);
      return;
    }
  }
  if (restore) {
    const uint32_t bit = 1u << m->paint_restore_bit;
    m->paint_ours &= ~bit;
    if (m->vpb_active && m->vpb_origin == GTAVI_VPB_FROM_RESTORE_ALL) {
      // Keep the livery's claim until the final check: Stop can still re-arm this bit.
      m->vp_lv_conflict &= ~bit;
      m->paint_restore_pending |= bit;
    } else {
      gtavi_paint_player_choice(m, bit);
    }
    if (m->paint_restore_mask) {
      return;  // the next one on the next tick (one change per frame)
    }
  } else if (!gtavi_pv_change(m)) {
    gtavi_paint_player_choice(m, m->paint_part == GTAVI_PAINT_PART_FINISH
                                     ? gtavi_paint_finish_bit(z)
                                     : gtavi_paint_colour_bit(z));
  }
  gtavi_paint_report(m, GTAVI_PAINT_R_DONE);
}

// The painted vehicle becomes `veh` and zone `z`'s three originals are kept before its first change
// for every tracked zone. 0 after reporting a failed read.
static int gtavi_paint_bind(gtavi_worker_mem* m, const uint64_t veh[2], uint64_t ent, int32_t z) {
  const int other = !gtavi_paint_record_here(m, veh, ent);
  const int capture = other || !(m->paint_saved & (1u << z));
  if (capture) {
    const uint32_t orig = gtavi_paint_read(m, veh, z);
    const uint32_t layer = gtavi_paint_read_part(m, veh, z, GTAVI_PAINT_PART_LAYER);
    const uint32_t type =
        gtavi_paint_part_category(z, GTAVI_PAINT_PART_FINISH)
            ? gtavi_paint_read_part(m, veh, z, GTAVI_PAINT_PART_FINISH)
            : 0u;
    if (orig == 0xffffffffu || layer == 0xffffffffu || type == 0xffffffffu) {
      gtavi_paint_report(m, GTAVI_PAINT_R_READ_FAILED);
      return 0;
    }
    if (other) {
      const uint8_t* car = (const uint8_t*)(uintptr_t)ent;
      gtavi_paint_replace_record(m, veh, ent, *(const uint32_t*)(car + GTAVI_ENTITY_ID_OFFSET),
                                 gtavi_entity_model_raw(car));
    }
    m->paint_orig[z] = orig;
    m->paint_orig_layer[z] = layer;
    m->paint_orig_type[z] = type;
    m->paint_saved |= 1u << z;
  }
  return 1;
}

// A saved build's paint item, on the batch's vehicle only: its token goes on as saved, or, when the
// category held nothing, what is fitted comes off; the readback ends it (no second-coat step: the
// build carries the coat as its own item).
static void gtavi_paint_raw_service(gtavi_worker_mem* m) {
  m->paint_kind = GTAVI_PAINT_KIND_RAW;
  const int32_t z = m->paint_req_zone;
  const int32_t part = m->paint_raw_part;
  const uint64_t bound[2] = {m->paint_req_veh[0], m->paint_req_veh[1]};
  m->paint_req_veh[0] = 0;
  m->paint_req_veh[1] = 0;
  if (z < 0 || z >= GTAVI_PAINT_ALL_ZONE_COUNT || part < GTAVI_PAINT_PART_COLOUR ||
      part > GTAVI_PAINT_PART_FINISH) {
    gtavi_paint_report(m, GTAVI_PAINT_R_BAD_INDEX);
    return;
  }
  uint64_t veh[2];
  uint64_t ent = 0;
  const int32_t why = gtavi_paint_target(m, veh, &ent);
  if (why != GTAVI_PAINT_R_NONE) {
    gtavi_paint_report(m, why);
    return;
  }
  if (!gtavi_same_veh(veh, bound)) {
    gtavi_paint_report(m, GTAVI_PAINT_R_OTHER_VEHICLE);
    return;
  }
  gtavi_paint_select(m, veh, ent);
  const uint32_t want = m->paint_raw_token;
  const uint32_t fitted = gtavi_paint_read_part(m, veh, z, part);
  if (fitted == UINT32_MAX) {
    gtavi_paint_report(m, GTAVI_PAINT_R_READ_FAILED);
    return;
  }
  const uint32_t bit = part == GTAVI_PAINT_PART_FINISH ? gtavi_paint_finish_bit(z)
                                                       : gtavi_paint_colour_bit(z);
  if (fitted == want) {
    // A matching base acquires no ownership. Its explicit coat runs next, and
    // must not adopt a respray between those steps (or an unreadable baseline).
    if (part == GTAVI_PAINT_PART_COLOUR && gtavi_vpb_has_coat(m, z)) {
      m->vpb_matched_coat = gtavi_paint_read_part(m, veh, z, GTAVI_PAINT_PART_LAYER);
    }
    if (gtavi_paint_record_here(m, veh, ent)) {
      gtavi_paint_player_choice(m, bit);
    }
    m->paint_raw_noop = 1;  // already as saved: nothing changes, nothing becomes ours
    gtavi_paint_report(m, GTAVI_PAINT_R_DONE);
    return;
  }
  const int saved = m->vpb_active && m->vpb_posted && m->vpb_origin == GTAVI_VPB_FROM_BUILD;
  if (saved && (!gtavi_saved_paint_ready(m) || (part != GTAVI_PAINT_PART_FINISH && want &&
                                                gtavi_paint_colour_refused(m, veh, z, 1)))) {
    return;
  }
  const int here = gtavi_paint_record_here(m, veh, ent);
  const int owned = here && (m->paint_ours & bit);
  if (owned && gtavi_paint_outside_zone(m, veh, z, bit, 0)) {
    gtavi_paint_report(m, GTAVI_PAINT_R_READ_FAILED);
    return;
  }
  // A saved colour and coat can be separate items. After applying one half,
  // do not treat an intervening respray as the baseline for the other half.
  if (part != GTAVI_PAINT_PART_FINISH) {
    const int32_t other = part == GTAVI_PAINT_PART_LAYER ? GTAVI_PAINT_PART_COLOUR
                                                         : GTAVI_PAINT_PART_LAYER;
    const uint32_t cat = gtavi_paint_part_category(z, other);
    if (part == GTAVI_PAINT_PART_LAYER && z < GTAVI_PAINT_ZONES && m->vpb_paint[z] >= 0) {
      const int32_t result = m->vpb_paint_out[z];
      if ((owned && !(m->paint_ours & bit)) ||
          (result != GTAVI_VPC_APPLIED && result != GTAVI_VPC_ALREADY) ||
          (result == GTAVI_VPC_ALREADY && fitted != m->vpb_matched_coat) ||
          gtavi_paint_read(m, veh, z) != gtavi_paint_tokens[z][m->vpb_paint[z]]) {
        gtavi_paint_report(m, GTAVI_PAINT_R_FAILED);
        return;
      }
    }
    for (uint32_t i = 0; i < m->vpb_n; ++i) {
      if (i == m->vpb_post_step || m->vpb_cat[i] != cat || m->vpb_out[i] == GTAVI_VPC_NOT_RUN) {
        continue;
      }
      const uint32_t expected = m->vpb_kind[i] == GTAVI_VPARTS_FIT ? m->vpb_tok[i] : 0u;
      if ((owned && !(m->paint_ours & bit)) ||
          (m->vpb_out[i] != GTAVI_VPC_APPLIED && m->vpb_out[i] != GTAVI_VPC_ALREADY) ||
          (part == GTAVI_PAINT_PART_LAYER && m->vpb_out[i] == GTAVI_VPC_ALREADY &&
           fitted != m->vpb_matched_coat) ||
          gtavi_paint_read_part(m, veh, z, other) != expected) {
        gtavi_paint_report(m, GTAVI_PAINT_R_FAILED);
        return;
      }
    }
  }
  // Bind only after the pair and rollback checks. Refusing this car must
  // leave the other car's originals and its Restore action intact.
  const int fresh = !here || !(m->paint_saved & (1u << z));
  if (!gtavi_paint_bind(m, veh, ent, z)) {
    return;
  }
  if (!(m->paint_ours & bit)) {
    if (part == GTAVI_PAINT_PART_FINISH) {
      m->paint_orig_type[z] = fitted;
    } else {
      // Raw builds can change just one half of the pair. Keep the other half
      // as found, both for the receipt and for a later whole-car Restore.
      const uint32_t c = part == GTAVI_PAINT_PART_COLOUR ? fitted
                         : fresh                         ? m->paint_orig[z]
                                                         : gtavi_paint_read(m, veh, z);
      const uint32_t l = part == GTAVI_PAINT_PART_LAYER ? fitted
                         : fresh ? m->paint_orig_layer[z]
                                 : gtavi_paint_read_part(m, veh, z, GTAVI_PAINT_PART_LAYER);
      if (c == UINT32_MAX || l == UINT32_MAX) {
        gtavi_paint_report(m, GTAVI_PAINT_R_READ_FAILED);
        return;
      }
      m->paint_orig[z] = m->paint_cur[z] = c;
      m->paint_orig_layer[z] = m->paint_cur_layer[z] = l;
    }
  }
  if (saved) {
    gtavi_saved_paint_capture(m, z, part, fitted, 0);
  }
  gtavi_paint_claim(m, z, bit);
  if (part == GTAVI_PAINT_PART_FINISH) {
    m->paint_cur_type[z] = want;
  } else {
    (part == GTAVI_PAINT_PART_LAYER ? m->paint_cur_layer : m->paint_cur)[z] = want;
  }
  gtavi_paint_put(m, veh, z, part, want, want ? 0u : fitted);
}

// The stock respray parent has no useful installed-slot readback. Its exact colour and coat
// children are the receipt, and the pre-install children are the rollback for an incomplete job.
static uint32_t gtavi_bundle_child(const gtavi_worker_mem* m, int32_t zone, int32_t part) {
  if (m->paint_kind == GTAVI_PAINT_KIND_BUILD_ROLLBACK) {
    return m->paint_saved_step.want[part];
  }
  if (zone >= GTAVI_PAINT_RIM_FIRST) {
    if (part == GTAVI_PAINT_PART_FINISH) {
      return gtavi_rim_finish_tokens[m->paint_req_index].children[zone - GTAVI_PAINT_RIM_FIRST];
    }
    return gtavi_rim_paint_tokens[m->paint_req_index].children[zone - GTAVI_PAINT_RIM_FIRST][part];
  }
  if (part == GTAVI_PAINT_PART_FINISH) {
    return gtavi_paint_type_tokens[zone][m->paint_req_index];
  }
  return part == GTAVI_PAINT_PART_COLOUR ? gtavi_paint_all_tokens[zone][m->paint_req_index]
                                         : gtavi_paint_layer_tokens[zone][m->paint_req_index];
}

// One late reading of a previous swatch is not an outside edit. A zero already took two reads.
static uint32_t gtavi_paint_check_part(gtavi_worker_mem* m, const uint64_t veh[2], int32_t z,
                                       int32_t part) {
  const uint32_t first = gtavi_paint_read_part(m, veh, z, part);
  if (!first || first == UINT32_MAX || first == m->paint_seen[z][part]) {
    return first;
  }
  const uint32_t next = gtavi_paint_read_part(m, veh, z, part);
  return next == first || next == UINT32_MAX ? next : gtavi_paint_read_part(m, veh, z, part);
}

// The colour and its coat are one claim, the finish another. A partial restore may already
// have put back the base while the coat is still owed. An unreadable claim stays retryable.
static uint32_t gtavi_paint_outside_zone(gtavi_worker_mem* m, const uint64_t veh[2], int32_t z,
                                         uint32_t mask, uint32_t* fitted_base) {
  const uint32_t owned = m->paint_ours & mask;
  if (!owned || !(m->paint_saved & (1u << z))) {
    return 0u;
  }
  uint32_t unreadable = 0u;
  const uint32_t bit = gtavi_paint_colour_bit(z);
  if (owned & bit) {
    const uint32_t c = gtavi_paint_check_part(m, veh, z, GTAVI_PAINT_PART_COLOUR);
    const uint32_t l = gtavi_paint_check_part(m, veh, z, GTAVI_PAINT_PART_LAYER);
    if (fitted_base) {
      *fitted_base = c;
    }
    if (c == UINT32_MAX || l == UINT32_MAX) {
      unreadable |= bit;
    } else if ((m->paint_restore_pending & bit) && c == m->paint_orig[z] &&
               l == m->paint_orig_layer[z]) {
      m->paint_ours &= ~bit;  // interrupted after this pair had already settled
      m->vp_lv_owed &= ~bit;
    } else if (!gtavi_paint_pair_matches(m, z, c, l)) {
      m->paint_ours &= ~bit;
      m->vp_lv_owed &= ~bit;
      m->paint_orig[z] = c;
      m->paint_orig_layer[z] = l;
      m->paint_outside++;
    } else {
      m->paint_seen[z][GTAVI_PAINT_PART_COLOUR] = c;
      m->paint_seen[z][GTAVI_PAINT_PART_LAYER] = l;
    }
  }
  const uint32_t fbit = gtavi_paint_finish_bit(z);
  if (owned & fbit) {
    const uint32_t t = gtavi_paint_check_part(m, veh, z, GTAVI_PAINT_PART_FINISH);
    if (t == UINT32_MAX) {
      unreadable |= fbit;
    } else if ((m->paint_restore_pending & fbit) && t == m->paint_orig_type[z]) {
      m->paint_ours &= ~fbit;
      m->vp_lv_owed &= ~fbit;
    } else if (t != m->paint_cur_type[z] && t != m->paint_seen[z][GTAVI_PAINT_PART_FINISH] &&
               (z < GTAVI_PAINT_ZONES || t != m->paint_orig_type[z])) {
      m->paint_ours &= ~fbit;
      m->vp_lv_owed &= ~fbit;
      m->paint_orig_type[z] = t;
      m->paint_outside++;
    } else {
      m->paint_seen[z][GTAVI_PAINT_PART_FINISH] = t;
    }
  }
  m->paint_restore_pending &= ~(owned & (bit | fbit) & ~unreadable);
  return unreadable;
}

// A later fit can displace a previously verified restore. Only keep a retry claim for
// our own tokens or an unreadable result, never for a new outside colour or finish.
GTAVI_SHARED int32_t gtavi_paint_check_restored(gtavi_worker_mem* m, int32_t bit) {
  int32_t z;
  int finish;
  gtavi_paint_bit_decode(bit, &z, &finish);
  const uint32_t got = gtavi_paint_read_part(m, m->vpb_veh, z,
                                            finish ? GTAVI_PAINT_PART_FINISH : GTAVI_PAINT_PART_COLOUR);
  const uint32_t coat = finish ? 0u : gtavi_paint_read_part(m, m->vpb_veh, z, GTAVI_PAINT_PART_LAYER);
  const uint32_t orig = finish ? m->paint_orig_type[z] : m->paint_orig[z];
  const uint32_t cur = finish ? m->paint_cur_type[z] : m->paint_cur[z];
  if (got == orig && (finish || coat == m->paint_orig_layer[z])) {
    m->vp_lv_owed &= ~(1u << bit);
    return GTAVI_PAINT_R_DONE;
  }
  if ((got != UINT32_MAX && got != orig && got != cur) ||
      (!finish && coat != UINT32_MAX && coat != m->paint_orig_layer[z] && coat != m->paint_cur_layer[z])) {
    m->vp_lv_owed &= ~(1u << bit);
    m->paint_outside++;
  } else {
    m->paint_ours |= 1u << bit;
  }
  return got == UINT32_MAX || coat == UINT32_MAX ? GTAVI_PAINT_R_READ_FAILED : GTAVI_PAINT_R_FAILED;
}

// Don't interpret a preview or a batch's own writes as an outside respray. Restore As Found
// has not written paint before its restore step, so it can check ownership too.
GTAVI_SHARED uint32_t gtavi_paint_outside_check(gtavi_worker_mem* m, const uint64_t veh[2],
                                                uint64_t ent) {
  const int own_step = m->vpb_origin == GTAVI_VPB_FROM_RESTORE_ALL && m->vpb_posted &&
                       m->vpb_post_step == m->vpb_n + 2u;
  const int batch_paint = m->vpb_active && !own_step;
  if (batch_paint || !gtavi_paint_record_here(m, veh, ent) ||
      (m->paint_pv_state != GTAVI_PPV_IDLE && m->paint_pv_state != GTAVI_PPV_UNRESOLVED)) {
    return 0u;
  }
  // A rollback that stopped halfway can leave the base from the opening with a temporary coat.
  // Neither shows that somebody else changed the car. The retry checks the actual pair before
  // writing.
  const int recovering = m->paint_pv_state == GTAVI_PPV_UNRESOLVED && gtavi_pv_record_ours(m);
  if (recovering && m->paint_pv_finish) {
    return UINT32_MAX;
  }
  const uint32_t pending = recovering ? gtavi_paint_colour_bit(m->paint_pv_zone) : 0u;
  uint32_t unreadable = pending;
  for (int32_t z = 0; z < GTAVI_PAINT_TRACKED_ZONES; ++z) {
    unreadable |= gtavi_paint_outside_zone(m, veh, z, ~pending, 0);
  }
  return unreadable;
}

// This bound ends the wait. Only child readback establishes what the game actually settled.
#define GTAVI_PAINT_BUNDLE_SETTLE_FRAMES (GTAVI_PAINT_VERIFY_FRAMES + 10u)
#define GTAVI_PAINT_SETTLE_MAX_TICKS (GTAVI_PAINT_VERIFY_FRAMES * 2u)
#define GTAVI_PAINT_SETTLE_MAX_MS 2000u

GTAVI_SHARED void gtavi_bundle_begin(gtavi_worker_mem* m, uint32_t seen, uint32_t retry) {
  m->paint_bundle_held = 1;
  m->paint_bundle_cancelled = 0;
  m->paint_bundle_restore = retry ? GTAVI_PAINT_BUNDLE_REVERT : 0u;
  m->paint_bundle_seen = seen;
  m->paint_bundle_tick = m->tick_count;
  m->paint_bundle_start_tsc = gtavi_tsc();
  m->paint_bundle_retry = retry;
}

static int gtavi_bundle_driver(gtavi_worker_mem* m) {
  uint64_t h[2];
  return gtavi_player_handle(m, h) && gtavi_same_veh(h, m->paint_bundle_driver);
}

static void gtavi_bundle_service(gtavi_worker_mem* m, int32_t req) {
  const int rim_finish = req == GTAVI_PAINT_REQ_RIM_FINISH;
  const int finish = req == GTAVI_PAINT_REQ_BODY_FINISH || rim_finish;
  const int rim = req == GTAVI_PAINT_REQ_RIM_COLOUR || rim_finish;
  m->paint_kind = rim_finish ? GTAVI_PAINT_KIND_RIM_FINISH
                 : finish    ? GTAVI_PAINT_KIND_BODY_FINISH
                 : rim       ? GTAVI_PAINT_KIND_RIM_COLOUR
                             : GTAVI_PAINT_KIND_BODY_COLOUR;
  const int32_t i = m->paint_req_index;
  const uint32_t* table = finish ? gtavi_paint_body_finish_tokens : gtavi_paint_body_colour_tokens;
  const volatile uintptr_t parents = rim_finish ? (uintptr_t)gtavi_rim_finish_tokens
                                     : rim      ? (uintptr_t)gtavi_rim_paint_tokens
                                                : (uintptr_t)table;
  const volatile uintptr_t rim_categories =
      rim_finish ? (uintptr_t)gtavi_rim_finish_categories : (uintptr_t)gtavi_rim_paint_categories;
  const volatile uintptr_t colours = (uintptr_t)gtavi_paint_all_tokens;
  const uint64_t* bound = m->paint_bundle_veh;
  const uint64_t bound_ent = m->paint_bundle_ent;
  if (!parents || !colours || (rim && !rim_categories)) {
    gtavi_paint_report(m, GTAVI_PAINT_R_UNBOUND);
    return;
  }
  const int32_t limit = rim_finish ? GTAVI_PAINT_RIM_FINISH_COUNT
                        : finish   ? GTAVI_PAINT_TYPE_COUNT
                                   : GTAVI_PAINT_COLOUR_COUNT;
  if (i < 0 || i >= limit) {
    gtavi_paint_report(m, GTAVI_PAINT_R_BAD_INDEX);
    return;
  }
  const uint32_t parent = rim_finish ? gtavi_rim_finish_tokens[i].parent
                          : rim      ? gtavi_rim_paint_tokens[i].parent
                                     : table[i];
  if (!parent) {
    gtavi_paint_report(m, GTAVI_PAINT_R_BAD_INDEX);
    return;
  }
  uint64_t veh[2];
  uint64_t ent = 0;
  const int32_t why = gtavi_paint_target(m, veh, &ent);
  if (why != GTAVI_PAINT_R_NONE || !gtavi_same_veh(veh, bound) || ent != bound_ent ||
      *(const uint32_t*)(uintptr_t)(ent + GTAVI_ENTITY_ID_OFFSET) != m->paint_bundle_id) {
    gtavi_paint_report(m, why != GTAVI_PAINT_R_NONE ? why : GTAVI_PAINT_R_OTHER_VEHICLE);
    return;
  }
  gtavi_paint_select(m, veh, ent);
  const uint32_t unreadable = gtavi_paint_outside_check(m, veh, ent);
  const uint32_t target_bits = rim ? (finish ? 0x3800u : 0x1c0u) : (finish ? 0x2cu : 0x13u);
  if (unreadable & target_bits) {
    gtavi_paint_report(m, GTAVI_PAINT_R_READ_FAILED);
    return;
  }
  // A fitted rim supplies the paint channels that a rim swatch can use.
  if (rim) {
    const uint32_t fitted = (uint32_t)gtavi_item_read(m, veh, 0x5fbd8e4du, &m->paint_readbacks);
    if (!fitted || fitted == UINT32_MAX) {
      gtavi_paint_report(m, GTAVI_PAINT_R_NO_DATA);
      return;
    }
  }
  const int32_t zone0 = rim ? GTAVI_PAINT_RIM_FIRST : 0;
  for (int32_t z = 0; !rim && !finish && z < GTAVI_PAINT_BODY_ZONE_COUNT; ++z) {
    if (gtavi_paint_colour_refused(m, veh, z, 0)) {
      return;
    }
  }
  int changed = 0;
  for (int32_t k = 0; k < GTAVI_PAINT_BODY_ZONE_COUNT; ++k) {
    const int32_t z = zone0 + k;
    if (!gtavi_paint_bind(m, veh, ent, z)) {
      return;
    }
    const int32_t first = finish ? GTAVI_PAINT_PART_FINISH : GTAVI_PAINT_PART_COLOUR;
    const int32_t last = finish ? GTAVI_PAINT_PART_FINISH : GTAVI_PAINT_PART_LAYER;
    for (int32_t part = first; part <= last; ++part) {
      const uint32_t got = gtavi_paint_read_part(m, veh, z, part);
      if (got == UINT32_MAX) {
        gtavi_paint_report(m, GTAVI_PAINT_R_READ_FAILED);
        return;
      }
      m->paint_bundle_before[k][part] = got;
      changed |= got != gtavi_bundle_child(m, z, part);
    }
  }
  uint64_t now[2];
  const int32_t current = gtavi_paint_same_target(m, now);
  // Binding a new zone can have sampled a replacement. Match the press as well as the record.
  if (current != GTAVI_PAINT_R_NONE || !gtavi_same_veh(now, bound) ||
      m->paint_veh_ent != bound_ent || m->paint_veh_id != m->paint_bundle_id) {
    gtavi_paint_report(m, current != GTAVI_PAINT_R_NONE ? current : GTAVI_PAINT_R_OTHER_VEHICLE);
    return;
  }
  if (!gtavi_bundle_driver(m) || gtavi_player_ped_ptr(m) != m->paint_bundle_ped) {
    gtavi_paint_report(m, GTAVI_PAINT_R_CANCELLED);
    return;
  }
  if (!finish) {
    gtavi_paint_used(m, m->paint_kind, i);
  }
  if (!changed) {
    gtavi_paint_report(m, GTAVI_PAINT_R_DONE);
    return;
  }
  GTAVI_ECALL1(m, VEH_ITEM_INSTALL, veh, GTAVI_PLAIN, parent);
  m->paint_installs++;
  if (rim) {
    gtavi_vp_stock_changed(m, veh, ent, m->paint_bundle_id, 0);
  } else if (!finish) {
    for (int32_t z = 0; z < GTAVI_PAINT_BODY_ZONE_COUNT; ++z) {
      gtavi_vp_stock_changed(m, veh, ent, m->paint_bundle_id, gtavi_paint_layer_categories[z]);
    }
  }
  gtavi_bundle_begin(m, 0, 0);
}

static void gtavi_bundle_finish(gtavi_worker_mem* m, int32_t result) {
  const uint32_t retry = m->paint_bundle_retry;
  const int saved = m->paint_kind == GTAVI_PAINT_KIND_BUILD_ROLLBACK;
  if (result == GTAVI_PAINT_R_UNCONFIRMED) {
    const int32_t slot = retry ? (int32_t)(retry - 1u) : gtavi_bundle_recovery_free(m);
    if (slot >= 0) {
      gtavi_paint_recovery* r = &m->paint_recovery[slot];
      r->vehicle[0] = m->paint_bundle_veh[0];
      r->vehicle[1] = m->paint_bundle_veh[1];
      r->entity = m->paint_bundle_ent;
      r->entity_id = m->paint_bundle_id;
      r->kind = m->paint_kind;
      r->index = m->paint_req_index;
      r->seen = m->paint_bundle_seen;
      if (saved) {
        r->saved_step = m->paint_saved_step;
      }
      for (int32_t z = 0; z < GTAVI_PAINT_BODY_ZONE_COUNT; ++z) {
        for (int32_t p = 0; p < 3; ++p) {
          r->before[z][p] = m->paint_bundle_before[z][p];
        }
      }
    }
    m->paint_bundle_unconfirmed++;
    m->paint_bundle_unconfirmed_tick = m->tick_count;
  } else if (retry) {
    m->paint_recovery[retry - 1u].entity = 0;
  }
  if (saved && result != GTAVI_PAINT_R_UNCONFIRMED) {
    const gtavi_saved_paint_step* step = &m->paint_saved_step;
    const int32_t z = step->zone;
    if (m->paint_veh_ent == m->paint_bundle_ent && m->paint_veh_id == m->paint_bundle_id &&
        gtavi_same_veh(m->paint_veh, m->paint_bundle_veh)) {
      m->paint_cur[z] = step->cur[GTAVI_PAINT_PART_COLOUR];
      m->paint_cur_layer[z] = step->cur[GTAVI_PAINT_PART_LAYER];
      m->paint_cur_type[z] = step->cur[GTAVI_PAINT_PART_FINISH];
      m->paint_ours = (m->paint_ours & ~(gtavi_paint_colour_bit(z) | gtavi_paint_finish_bit(z))) |
                      step->ours;
      for (int32_t part = 0; part <= GTAVI_PAINT_PART_FINISH; ++part) {
        if (step->seen & (1u << part)) {
          m->paint_seen[z][part] = step->before[part];
        }
      }
    }
  }
  if (retry) {
    m->paint_kind = GTAVI_PAINT_KIND_RESTORE;
  }
  m->paint_bundle_held = m->paint_bundle_restore = 0;
  gtavi_paint_report(m, result);
  m->paint_bundle_retry = 0;
}

GTAVI_SHARED int gtavi_paint_settle_expired(const gtavi_worker_mem* m, uint32_t tick,
                                            uint64_t tsc) {
  if (m->tick_count - tick >= GTAVI_PAINT_SETTLE_MAX_TICKS) {
    return 1;
  }
  const uint64_t rate = m->ui_tsc_per_ms;
  const uint64_t now = gtavi_tsc();
  return rate && now >= tsc && (now - tsc) / rate >= GTAVI_PAINT_SETTLE_MAX_MS;
}

static int gtavi_bundle_current(gtavi_worker_mem* m, const uint64_t veh[2]) {
  const int saved = m->paint_kind == GTAVI_PAINT_KIND_BUILD_ROLLBACK;
  if (gtavi_player_ped_ptr(m) != m->paint_bundle_ped ||
      (!saved && !m->paint_bundle_retry && !gtavi_bundle_driver(m)) ||
      gtavi_paint_bound_target(m, veh, m->paint_bundle_ent, m->paint_bundle_id, 0) !=
          GTAVI_PAINT_R_NONE) {
    return 0;
  }
  return 1;
}

GTAVI_SHARED void gtavi_bundle_tick(gtavi_worker_mem* m, int stopping) {
  const int saved = m->paint_kind == GTAVI_PAINT_KIND_BUILD_ROLLBACK;
  const int finish = m->paint_kind == GTAVI_PAINT_KIND_BODY_FINISH ||
                     m->paint_kind == GTAVI_PAINT_KIND_RIM_FINISH;
  const int rim = m->paint_kind == GTAVI_PAINT_KIND_RIM_COLOUR ||
                  m->paint_kind == GTAVI_PAINT_KIND_RIM_FINISH;
  const int32_t zone0 = saved ? m->paint_saved_step.zone : rim ? GTAVI_PAINT_RIM_FIRST : 0;
  const int32_t zones = saved ? 1 : GTAVI_PAINT_BODY_ZONE_COUNT;
  const uint32_t parts = saved ? m->paint_saved_step.posted
                       : finish ? 1u << GTAVI_PAINT_PART_FINISH
                                : (1u << GTAVI_PAINT_PART_COLOUR) | (1u << GTAVI_PAINT_PART_LAYER);
  const uint64_t* veh = m->paint_bundle_veh;
  const uint32_t age = m->tick_count - m->paint_bundle_tick;
  if (gtavi_paint_settle_expired(m, m->paint_bundle_tick, m->paint_bundle_start_tsc)) {
    gtavi_bundle_finish(m, GTAVI_PAINT_R_UNCONFIRMED);
    return;
  }
  if (stopping || !gtavi_same_veh(veh, m->cur_veh)) {
    m->paint_bundle_cancelled = 1;
  }
  if (!gtavi_bundle_current(m, veh)) {
    return;  // expiry keeps the originals: Restore Original Paint puts them back for any driver
  }

  uint32_t needed = 0, undo = 0;
  int32_t undo_z = 0, undo_p = 0;
  int verified = 1, original = 1;
  for (int32_t z = zone0; z < zone0 + zones; ++z) {
    for (int32_t part = 0; part <= GTAVI_PAINT_PART_FINISH; ++part) {
      if (!(parts & (1u << part))) {
        continue;
      }
      const uint32_t id = 1u << ((z - zone0) * 3 + part);
      needed |= id;
      const uint32_t got = gtavi_paint_read_part(m, veh, z, part);
      const uint32_t before = m->paint_bundle_before[z - zone0][part];
      const uint32_t want = gtavi_bundle_child(m, z, part);
      verified &= got == want;
      original &= got == before;
      if (got == want) {
        m->paint_bundle_seen |= id;
        if (!undo && got != before && !(m->paint_bundle_restore & id)) {
          undo = id;
          undo_z = z;
          undo_p = part;
        }
      }
    }
  }
  if (verified && !m->paint_bundle_cancelled) {
    uint64_t driven[2];
    m->paint_bundle_cancelled = gtavi_paint_same_target(m, driven) != GTAVI_PAINT_R_NONE;
  }
  if ((verified && (m->paint_bundle_cancelled || age > GTAVI_PAINT_VERIFY_FRAMES)) ||
      age >= GTAVI_PAINT_BUNDLE_SETTLE_FRAMES) {
    m->paint_bundle_restore |= GTAVI_PAINT_BUNDLE_REVERT;
  }
  if (m->paint_bundle_restore) {
    if (undo) {
      if (!gtavi_bundle_current(m, veh)) {
        return;
      }
      const uint32_t before = m->paint_bundle_before[undo_z - zone0][undo_p];
      const uint32_t attempted = gtavi_bundle_child(m, undo_z, undo_p);
      if (before) {
        GTAVI_ECALL1(m, VEH_ITEM_INSTALL, veh, GTAVI_PLAIN, before);
        m->paint_installs++;
      } else if (attempted) {
        GTAVI_ECALL1(m, VEH_ITEM_REMOVE, veh, GTAVI_PLAIN, attempted);
        m->paint_removes++;
      }
      if (rim || undo_p == GTAVI_PAINT_PART_LAYER) {
        gtavi_vp_stock_changed(m, veh, m->paint_bundle_ent, m->paint_bundle_id,
                               rim ? 0 : gtavi_paint_layer_categories[undo_z]);
      }
      m->paint_bundle_restore |= undo;
    } else if (original && m->paint_bundle_seen == needed) {
      gtavi_bundle_finish(m, m->paint_bundle_retry       ? GTAVI_PAINT_R_DONE
                              : m->paint_bundle_cancelled ? GTAVI_PAINT_R_CANCELLED
                                                          : GTAVI_PAINT_R_FAILED);
    }
    return;
  }
  if (!verified) {
    return;
  }
  for (int32_t k = 0; k < GTAVI_PAINT_BODY_ZONE_COUNT; ++k) {
    const int32_t z = zone0 + k;
    gtavi_paint_player_choice(m, finish ? gtavi_paint_finish_bit(z) : gtavi_paint_colour_bit(z));
    if (finish) {
      const uint32_t t = gtavi_bundle_child(m, z, GTAVI_PAINT_PART_FINISH);
      const uint32_t before = m->paint_bundle_before[k][GTAVI_PAINT_PART_FINISH];
      if (t != before) {
        const uint32_t bit = gtavi_paint_finish_bit(z);
        if (!(m->paint_ours & bit)) {
          m->paint_orig_type[z] = before;
        }
        m->paint_cur_type[z] = t;
        gtavi_paint_fitted(m, z, bit);
      }
      continue;
    }
    const uint32_t c = gtavi_bundle_child(m, z, 0), l = gtavi_bundle_child(m, z, 1);
    if (c != m->paint_bundle_before[k][0] || l != m->paint_bundle_before[k][1]) {
      const uint32_t bit = gtavi_paint_colour_bit(z);
      if (!(m->paint_ours & bit)) {
        m->paint_orig[z] = m->paint_bundle_before[k][0];
        m->paint_orig_layer[z] = m->paint_bundle_before[k][1];
      }
      m->paint_cur[z] = c;
      m->paint_cur_layer[z] = l;
      gtavi_paint_fitted(m, z, bit);
    }
  }
  gtavi_bundle_finish(m, GTAVI_PAINT_R_DONE);
}

static int gtavi_bundle_retry_restore(gtavi_worker_mem* m, const uint64_t veh[2], uint64_t ent) {
  const int32_t i = gtavi_bundle_recovery_at(m, veh, ent, m->paint_req_id);
  if (i < 0) {
    return 0;
  }
  const gtavi_paint_recovery* r = &m->paint_recovery[i];
  m->paint_bundle_veh[0] = veh[0];
  m->paint_bundle_veh[1] = veh[1];
  m->paint_bundle_ent = ent;
  m->paint_bundle_id = r->entity_id;
  m->paint_bundle_ped = gtavi_player_ped_ptr(m);
  m->paint_kind = r->kind;
  m->paint_req_index = r->index;
  if (r->kind == GTAVI_PAINT_KIND_BUILD_ROLLBACK) {
    m->paint_saved_step = r->saved_step;
  }
  for (int32_t z = 0; z < GTAVI_PAINT_BODY_ZONE_COUNT; ++z) {
    for (int32_t p = 0; p < 3; ++p) {
      m->paint_bundle_before[z][p] = r->before[z][p];
    }
  }
  gtavi_bundle_begin(m, r->seen, (uint32_t)(i + 1));
  return 1;
}

// The preview owns only the finish. A missing coat could be an outside edit, not a side
// effect we may undo. Never reconstruct either sibling or send another write across drift.
GTAVI_SHARED int32_t gtavi_pv_finish_read(gtavi_worker_mem* m, uint32_t* type) {
  const int32_t z = m->paint_pv_zone;
  const uint64_t* v = m->paint_pv_veh;
  // Called only after resolving this handle, entity and id again.
  if (gtavi_entity_model_raw((const uint8_t*)(uintptr_t)m->paint_pv_ent) != m->paint_pv_model) {
    m->paint_pv_conflict = 1;
    return GTAVI_PAINT_R_OTHER_VEHICLE;
  }
  const uint32_t base = gtavi_paint_read(m, v, z);
  const uint32_t layer = gtavi_paint_read_part(m, v, z, GTAVI_PAINT_PART_LAYER);
  *type = gtavi_paint_read_part(m, v, z, GTAVI_PAINT_PART_FINISH);
  // One slot that could not be read does not hide that another one changed.
  if ((base != UINT32_MAX && base != m->paint_pv_back_tok) ||
      (layer != UINT32_MAX && layer != m->paint_pv_back_layer) ||
      (*type != UINT32_MAX && *type != m->paint_pv_fitted_type &&
       *type != m->paint_pv_posted_type &&
       !(m->paint_pv_reverting && *type == m->paint_pv_back_type))) {
    m->paint_pv_conflict = 1;
    return GTAVI_PAINT_R_FAILED;
  }
  if (base == UINT32_MAX || layer == UINT32_MAX || *type == UINT32_MAX) {
    return GTAVI_PAINT_R_READ_FAILED;
  }
  return GTAVI_PAINT_R_NONE;
}

GTAVI_SHARED int gtavi_pv_finish_allowed(const gtavi_worker_mem* m, int32_t index) {
  // Leaving can reinstall the opening finish. Both directions must preserve colour and coat.
  if (m->paint_pv_back_type && m->paint_pv_back < 0) {
    return 0;  // An unknown finish cannot be checked for reinstall. Zero reverts by removal.
  }
  uint8_t flags = gtavi_paint_type_kinds[index];
  if (m->paint_pv_back >= 0) {
    flags |= gtavi_paint_type_kinds[m->paint_pv_back];
  }
  return !((m->paint_pv_back_tok && (flags & GTAVI_PAINT_TYPE_F_NO_COLOUR)) ||
           (m->paint_pv_back_layer && (flags & GTAVI_PAINT_TYPE_F_NO_LAYER)));
}

GTAVI_SHARED int gtavi_pv_changed(const gtavi_worker_mem* m, uint32_t tok, uint32_t layer,
                                  int reverting) {
  return (tok != m->paint_pv_stuck && tok != m->paint_pv_posted[GTAVI_PAINT_PART_COLOUR] &&
          (!reverting || tok != m->paint_pv_back_tok)) ||
         (layer != m->paint_pv_stuck_layer && layer != m->paint_pv_posted[GTAVI_PAINT_PART_LAYER] &&
          (!reverting || layer != m->paint_pv_back_layer));
}

// A rested highlight is not permission to paint over a newer change.
static int gtavi_pv_before_send(gtavi_worker_mem* m, const uint64_t veh[2], int32_t z) {
  const uint32_t tok = gtavi_paint_read(m, veh, z);
  const uint32_t layer = gtavi_paint_read_part(m, veh, z, GTAVI_PAINT_PART_LAYER);
  if (tok == UINT32_MAX || layer == UINT32_MAX) {
    gtavi_paint_report(m, GTAVI_PAINT_R_READ_FAILED);
    return 0;
  }
  const int replacing =
      m->paint_pv_state == GTAVI_PPV_ENDING && m->paint_pv_result == GTAVI_PPV_R_STILL_ON;
  if (gtavi_pv_changed(m, tok, layer, replacing)) {
    gtavi_paint_report(m, GTAVI_PAINT_R_FAILED);
    m->paint_pv_latch = 1;
    gtavi_pv_displaced(m);
    return 0;
  }
  m->paint_pv_posted[GTAVI_PAINT_PART_COLOUR] = m->paint_pv_stuck = tok;
  m->paint_pv_posted[GTAVI_PAINT_PART_LAYER] = m->paint_pv_stuck_layer = layer;
  return 1;
}

GTAVI_SHARED void gtavi_paint_service(gtavi_worker_mem* m, int32_t req) {
  m->paint_raw_noop = 0;
  if (req == GTAVI_PAINT_REQ_BODY_COLOUR || req == GTAVI_PAINT_REQ_BODY_FINISH ||
      req == GTAVI_PAINT_REQ_RIM_COLOUR || req == GTAVI_PAINT_REQ_RIM_FINISH) {
    gtavi_bundle_service(m, req);
    return;
  }
  if (req == GTAVI_PAINT_REQ_RAW) {
    gtavi_paint_raw_service(m);
    return;
  }
  if (req == GTAVI_PAINT_REQ_PV_BACK) {
    gtavi_pv_back_service(m);
    return;
  }
  const int preview = req == GTAVI_PAINT_REQ_PV_SET;
  if (req == GTAVI_PAINT_REQ_RESTORE) {
    m->paint_kind = GTAVI_PAINT_KIND_RESTORE;
    if (m->paint_restore_only) m->vp_lv_notice.phase = GTAVI_LV_NOTICE_PAINT;
    // A press with no fresh sample (menu closed, a favourite, the press before the first sample)
    // still never puts the pre-menu colour over a respray made outside the menu.
    const uint64_t bound[2] = {m->paint_req_veh[0], m->paint_req_veh[1]};
    const uint64_t bound_ent = m->paint_restore_req_ent;
    m->paint_req_veh[0] = m->paint_req_veh[1] = m->paint_restore_req_ent = 0;
    uint64_t now_veh[2];
    uint64_t now_ent = 0;
    const int32_t why = gtavi_paint_target(m, now_veh, &now_ent);
    if (bound_ent && (why != GTAVI_PAINT_R_NONE || now_ent != bound_ent ||
                      *(const uint32_t*)(uintptr_t)(now_ent + GTAVI_ENTITY_ID_OFFSET) != m->paint_req_id ||
                      !gtavi_same_veh(now_veh, bound))) {
      gtavi_paint_report(m, why != GTAVI_PAINT_R_NONE ? why : GTAVI_PAINT_R_OTHER_VEHICLE);
      return;
    }
    uint32_t unreadable = 0u;
    if (why == GTAVI_PAINT_R_NONE) {
      if (bound_ent && !m->paint_restore_only && !m->vpb_active) {
        gtavi_paint_select(m, now_veh, now_ent);
        if (gtavi_bundle_retry_restore(m, now_veh, now_ent)) {
          return;
        }
      }
      if (m->paint_ours && !gtavi_paint_record_here(m, now_veh, now_ent)) {
        if (m->vp_lv_notice.phase == GTAVI_LV_NOTICE_PAINT) m->vp_lv_notice.phase = GTAVI_LV_NOTICE_PART;
        gtavi_paint_report(m, GTAVI_PAINT_R_OTHER_VEHICLE);
        return;
      }
      unreadable = gtavi_paint_outside_check(m, now_veh, now_ent);
    }
    m->paint_restore_mask = gtavi_paint_owed(m);
    if (m->paint_restore_only) {
      m->paint_restore_mask &= m->paint_restore_only;  // a livery restore's own bits only
      m->paint_restore_only = 0;
    }
    if (unreadable & m->paint_restore_mask) {
      gtavi_paint_report(m, GTAVI_PAINT_R_READ_FAILED);
      return;
    }
    m->paint_restore_from = m->paint_ours;
    m->paint_restore_bit = -1;
    if (!m->paint_restore_mask) {
      gtavi_paint_report(m, GTAVI_PAINT_R_NOTHING);
      return;
    }
    gtavi_paint_restore_step(m);
    return;
  }
  const uint64_t bound[2] = {m->paint_req_veh[0], m->paint_req_veh[1]};
  const uint64_t bound_ent = m->paint_restore_req_ent;
  m->paint_req_veh[0] = m->paint_req_veh[1] = m->paint_restore_req_ent = 0;
  const int finish = req == GTAVI_PAINT_REQ_FINISH;
  const int32_t z = m->paint_req_zone;
  if (preview) {
    m->paint_kind = GTAVI_PAINT_KIND_PREVIEW + (z == 1);  // a refusal below reaches the preview
  }
  const int valid_zone = preview ? (z >= 0 && z < GTAVI_PAINT_ZONES)
                                 : (z >= 0 && z < GTAVI_PAINT_ZONES) || z == 3;
  if (!valid_zone || m->paint_req_index < 0 ||
      m->paint_req_index >= ((finish || (preview && m->paint_pv_finish))
                                 ? GTAVI_PAINT_TYPE_COUNT
                                 : GTAVI_PAINT_COLOUR_COUNT)) {
    gtavi_paint_report(m, GTAVI_PAINT_R_BAD_INDEX);
    return;
  }
  const volatile uintptr_t all_toks = (uintptr_t)gtavi_paint_all_tokens;
  if (z == 3 && !finish && !all_toks) {
    gtavi_paint_report(m, GTAVI_PAINT_R_UNBOUND);
    return;
  }
  m->paint_kind = finish ? (z == 3 ? GTAVI_PAINT_KIND_ACCENT_FINISH : GTAVI_PAINT_KIND_FINISH + z)
                         : (z == 3 ? GTAVI_PAINT_KIND_ACCENT_COLOUR
                                   : (preview ? GTAVI_PAINT_KIND_PREVIEW + z : z));
  uint64_t veh[2];
  uint64_t ent = 0;
  const int32_t why = gtavi_paint_target(m, veh, &ent);
  if (why != GTAVI_PAINT_R_NONE) {
    gtavi_paint_report(m, why);
    return;
  }
  if ((!preview && !gtavi_paint_press_matches(m, (const uint8_t*)(uintptr_t)ent)) ||
      ((bound[0] || bound[1]) && !gtavi_same_veh(veh, bound)) ||
      (bound_ent &&
       (ent != bound_ent ||
        *(const uint32_t*)(uintptr_t)(ent + GTAVI_ENTITY_ID_OFFSET) != m->paint_req_id))) {
    gtavi_paint_report(m, GTAVI_PAINT_R_OTHER_VEHICLE);  // never on another vehicle than asked
    return;
  }
  if (preview && m->paint_pv_finish) {
    uint32_t fitted;
    const int32_t r = gtavi_pv_finish_read(m, &fitted);
    if (r != GTAVI_PAINT_R_NONE) {
      gtavi_paint_report(m, r);
      return;
    }
    m->paint_pv_fitted_type = fitted;
    gtavi_paint_put(m, veh, z, GTAVI_PAINT_PART_FINISH,
                    gtavi_paint_type_tokens[z][m->paint_req_index], 0);
    return;
  }
  if (preview) {
    if (gtavi_pv_identity(m, (const uint8_t*)(uintptr_t)ent) != GTAVI_PAINT_R_NONE) {
      gtavi_paint_report(m, GTAVI_PAINT_R_OTHER_VEHICLE);
    } else if (gtavi_pv_before_send(m, veh, z)) {
      if (m->paint_pv_keep - 1 == m->paint_req_index) {
        gtavi_paint_used(m, z, m->paint_req_index);
      }
      gtavi_paint_put(m, veh, z, GTAVI_PAINT_PART_COLOUR, gtavi_paint_tokens[z][m->paint_req_index],
                      0);
    }
    return;
  }
  gtavi_paint_select(m, veh, ent);
  const int saved = req == GTAVI_PAINT_REQ_SET && m->vpb_active && m->vpb_posted &&
                    m->vpb_origin == GTAVI_VPB_FROM_BUILD;
  if (saved && (!gtavi_saved_paint_ready(m) || gtavi_paint_colour_refused(m, veh, z, 1))) {
    return;
  }
  const int fresh_zone = !gtavi_paint_record_here(m, veh, ent) ||
                         !(m->paint_saved & (1u << z));
  if (!gtavi_paint_bind(m, veh, ent, z)) {
    return;
  }
  const uint32_t bit = finish ? gtavi_paint_finish_bit(z) : gtavi_paint_colour_bit(z);
  const int owned = (m->paint_ours & bit) != 0;
  uint32_t fitted_base = 0;
  if (owned && gtavi_paint_outside_zone(m, veh, z, bit, &fitted_base)) {
    gtavi_paint_report(m, GTAVI_PAINT_R_READ_FAILED);
    return;
  }
  if (finish) {
    if (!fresh_zone && !owned) {
      const uint32_t orig_t = gtavi_paint_read_part(m, veh, z, GTAVI_PAINT_PART_FINISH);
      if (orig_t == UINT32_MAX) {
        gtavi_paint_report(m, GTAVI_PAINT_R_READ_FAILED);
        return;
      }
      m->paint_orig_type[z] = orig_t;
    }
    const uint32_t token = gtavi_paint_type_tokens[z][m->paint_req_index];
    if (gtavi_paint_no_colour(z, token)) {
      const int32_t why = gtavi_paint_claim_covered(m, veh, z);
      if (why != GTAVI_PAINT_R_NONE) {
        gtavi_paint_report(m, why);
        return;
      }
    }
    m->paint_fin_index = m->paint_req_index + 1;
    gtavi_paint_claim(m, z, bit);
    m->paint_cur_type[z] = token;
    gtavi_paint_put(m, veh, z, GTAVI_PAINT_PART_FINISH, token, 0);
    return;
  }
  if (!fresh_zone && !owned) {
    const uint32_t orig_c = gtavi_paint_read(m, veh, z);
    const uint32_t orig_l = gtavi_paint_read_part(m, veh, z, GTAVI_PAINT_PART_LAYER);
    if (orig_c == UINT32_MAX || orig_l == UINT32_MAX) {
      gtavi_paint_report(m, GTAVI_PAINT_R_READ_FAILED);
      return;
    }
    m->paint_orig[z] = orig_c;
    m->paint_orig_layer[z] = orig_l;
  }
  if (req == GTAVI_PAINT_REQ_SET && m->vpb_active && m->vpb_posted &&
      m->vpb_origin == GTAVI_VPB_FROM_RANDOM_PAINT) {
    // The row sample may be stale even between zones. Use this step's ownership or baseline read.
    if (gtavi_paint_tokens[z][m->paint_req_index] == (owned ? fitted_base : m->paint_orig[z])) {
      m->paint_req_index = (m->paint_req_index + 1) % GTAVI_PAINT_COLOUR_COUNT;
      m->vpb_paint[z] = m->paint_req_index;
    }
  }
  const uint32_t token = z < GTAVI_PAINT_ZONES ? gtavi_paint_tokens[z][m->paint_req_index]
                                               : gtavi_paint_all_tokens[z][m->paint_req_index];
  // Keep the fitted coat until the base reads back. The next tick may no longer own it.
  const uint32_t before =
      owned ? gtavi_paint_read_part(m, veh, z, GTAVI_PAINT_PART_LAYER) : m->paint_orig_layer[z];
  if (before == UINT32_MAX) {
    gtavi_paint_report(m, GTAVI_PAINT_R_READ_FAILED);
    return;
  }
  if (saved) {
    gtavi_saved_paint_capture(m, z, GTAVI_PAINT_PART_COLOUR, owned ? fitted_base : m->paint_orig[z],
                              before);
  }
  gtavi_paint_used(m, m->paint_kind, m->paint_req_index);
  gtavi_paint_claim(m, z, bit);
  m->paint_cur[z] = token;
  m->paint_cur_layer[z] = before;
  gtavi_paint_put(m, veh, z, GTAVI_PAINT_PART_COLOUR, token, 0);
}

GTAVI_SHARED __attribute__((noinline)) void gtavi_tracker_report(gtavi_worker_mem* m, int32_t r) {
  if (m->tracker_req_veh[0] || m->tracker_req_veh[1]) {
    if (r == GTAVI_PAINT_R_OTHER_VEHICLE || r == GTAVI_PAINT_R_CANCELLED) {
      gtavi_spawn_untrack_end(m, GTAVI_SPAWN_PAINT_SKIPPED);
    }
    m->tracker_req_veh[0] = m->tracker_req_veh[1] = 0;
  }
  m->tracker_result = r;
  m->tracker_result_tick = m->tick_count;
  m->tracker_state = GTAVI_PAINT_IDLE;
  m->tracker_wait = 0;
  if (r == GTAVI_PAINT_R_DONE) {
    gtavi_worker_toast(m, GTAVI_TOAST_SUCCESS, "Tracker removed");
  } else if (r == GTAVI_PAINT_R_FAILED || r == GTAVI_PAINT_R_READ_FAILED) {
    gtavi_worker_toast(m, GTAVI_TOAST_ERROR, "The tracker was not removed");
  }
}

// Remove Tracker, the request: the shared guards and the data lookup in this frame, then the
// readback; nothing fitted (0) or an unreadable vehicle (-1) refuses before any remove.
GTAVI_SHARED void gtavi_tracker_service(gtavi_worker_mem* m) {
  uint64_t veh[2];
  uint64_t ent = 0;
  const uint64_t* bound = m->tracker_req_veh;
  if ((bound[0] || bound[1]) && !m->spawn_untrack) {
    gtavi_tracker_report(m, GTAVI_PAINT_R_CANCELLED);
    return;
  }
  const int32_t why = gtavi_custom_target(m, veh, &ent);
  if (why != GTAVI_PAINT_R_NONE) {
    gtavi_tracker_report(m, why);
    return;
  }
  if ((bound[0] || bound[1]) &&
      (m->spawn_untrack_result != GTAVI_SPAWN_PAINT_POSTED || !gtavi_same_veh(veh, bound) ||
       (uintptr_t)gtavi_spawn_option_entity(m, bound) != ent)) {
    gtavi_tracker_report(m, GTAVI_PAINT_R_OTHER_VEHICLE);  // never on another car than asked
    return;
  }
  // No question, or another car than its question was asked in. The generation follows the sampled
  // car, which can be some ticks old, so the car driven now has to be that one.
  if (!bound[0] && !bound[1] &&
      (m->tracker_ask_gen + 1u <= 1u || !gtavi_same_veh(veh, m->paint_ctx_veh))) {
    gtavi_tracker_report(m, GTAVI_PAINT_R_CHANGED);
    return;
  }
  const int32_t t = gtavi_item_read(m, veh, GTAVI_VEH_TRACKER_CATEGORY, 0);
  m->tracker_last_read = t;
  if (t == 0 || t == -1) {
    gtavi_tracker_report(m, t == 0 ? GTAVI_PAINT_R_NO_TRACKER : GTAVI_PAINT_R_READ_FAILED);
    return;
  }
  GTAVI_ECALL1(m, VEH_ITEM_REMOVE, veh, GTAVI_PLAIN, (uint32_t)t);
  m->tracker_removes++;
  m->tracker_token = (uint32_t)t;
  m->tracker_veh[0] = veh[0];
  m->tracker_veh[1] = veh[1];
  m->tracker_state = GTAVI_PAINT_VERIFY;
  m->tracker_wait = GTAVI_PAINT_VERIFY_FRAMES;
}

// The readback poll on the vehicle the remove ran on: DONE once the category reads 0.
GTAVI_SHARED void gtavi_tracker_verify(gtavi_worker_mem* m) {
  if ((m->tracker_req_veh[0] || m->tracker_req_veh[1]) &&
      (m->spawn_untrack_result != GTAVI_SPAWN_PAINT_POSTED ||
       !gtavi_spawn_option_entity(m, m->tracker_req_veh))) {
    gtavi_tracker_report(m, GTAVI_PAINT_R_OTHER_VEHICLE);
    return;
  }
  const int32_t t = gtavi_item_read(m, m->tracker_veh, GTAVI_VEH_TRACKER_CATEGORY, 0);
  m->tracker_last_read = t;
  if (t == 0) {
    gtavi_tracker_report(m, GTAVI_PAINT_R_DONE);
    m->tracker_ctx_veh[0] = 0;  // the row samples the vehicle again
    m->tracker_ctx_veh[1] = 0;
  } else if (--m->tracker_wait == 0) {
    gtavi_tracker_report(m, GTAVI_PAINT_R_FAILED);
  }
}
