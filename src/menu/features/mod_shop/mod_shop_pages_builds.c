// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) RaringM
// The Saved Builds page: the list, a build's page, comparing a build with the car, and
// what happened after an apply.

#include "mod_shop_pages_builds.h"
#include "menu/ui/menu_keyboard.h"

#include "generated/catalog_paint.h"     // GTAVI_PAINT_COLOUR_COUNT
#include "generated/catalog_vehicles.h"  // the vehicle picture keys
#include "menu/core/menu_prefs.h"
#include "menu/core/worker_access.h"
#include "menu/features/mod_shop/mod_shop.h"
#include "menu/features/spawning/spawning.h"
#include "menu/features/vehicle/vehicle.h"
#include "menu/ui/menu_detail.h"
#include "menu/ui/menu_format.h"
#include "menu/ui/menu_scene.h"
#include "mod_shop_pages_paint_palette.h"
#include "mod_shop_pages_parts.h"

// The count is written out in three texts so the Spanish table finds them as literals.
_Static_assert(GTAVI_PREFS_BUILDS == 8, "the build texts say 8");

// The Saved Builds page: the builds first, so it opens on one, then a "Manage" heading over Save
// Current Build; with no builds, Save alone. Do not put Save first: a Cross meant to open a build
// would then save a duplicate. Build rows have the id BLD_ROW_BUILD + index. Callbacks go by the
// id, never by position, and the selection stays on its row when a save adds a build above it.
#define BLD_ROW_SAVE 0x4601u
// The base + build index (0x4602 and 0x4630.. were the Delete Builds page)
#define BLD_ROW_BUILD GTAVI_ID_RANGE(0x4610u, 0x461fu, "a saved build, by index")
#define BLD_ROW_NONE 0x4640u
#define BLD_ROW_APPLY 0x4651u  // the build page (0x4650)
#define BLD_ROW_SPAWN 0x4652u
#define BLD_ROW_DELETE 0x4653u
#define BLD_ROW_RENAME 0x4654u     // the controller keyboard over the name draft
#define BLD_ROW_SAVE_NAME 0x4655u  // gtavi_build_rename
#define BLD_ROW_UNSAVED 0x4641u

// The writer tracks each reference through compaction. Check its content too; never search
// for a matching replacement when a record disappears, even if the two names and parts agree.
static uint32_t s_bld_fp[GTAVI_SB_REFS];

static gtavi_menu_item s_bld_ring[4];
static char s_bld_label[4][GTAVI_PREFS_NAME_MAX + 8];
static char s_bld_note[4][16];
// A full cached model name plus the longest fixed text around it (52 bytes).
static char s_bld_reason[4][GTAVI_TEXT_LEN + 52];
static uint32_t s_bld_next, s_bld_reason_next;
static char s_bld_save_text[GTAVI_PREFS_NAME_MAX + 48];
static char s_bld_apply_text[GTAVI_SCENE_DESC];

static gtavi_worker_mem* bld_mem(void* user) {
  return (gtavi_worker_mem*)user;
}
static uint32_t bld_build_count(void* user) {
  const gtavi_worker_mem* m = bld_mem(user);
  return (m && gtavi_prefs_of(m)->build_count <= GTAVI_PREFS_BUILDS)
             ? gtavi_prefs_of(m)->build_count
             : 0u;
}
static const gtavi_saved_build* bld_build_at(void* user, int32_t i) {
  return (i >= 0 && (uint32_t)i < bld_build_count(user)) ? &gtavi_prefs_of(user)->builds[i] : 0;
}
static int32_t bld_build_of(const gtavi_menu_item* it, uint32_t base) {
  return (it && it->id >= base && it->id < base + GTAVI_PREFS_BUILDS) ? (int32_t)(it->id - base)
                                                                      : -1;
}
static const char* bld_build_name(const gtavi_saved_build* b, int32_t i, char* buf, int cap) {
  if (b && b->name.text[0]) {
    return b->name.text;
  }
  gtavi_writer o;
  gtavi_writer_init(&o, buf, cap);
  gtavi_put_tr(&o, "Saved Build ");
  gtavi_put_uint(&o, (uint32_t)(i + 1), 0);
  return buf;
}
static uint32_t bld_fp_bytes(uint32_t h, const void* p, uint32_t n) {
  const uint8_t* b = (const uint8_t*)p;
  for (uint32_t i = 0; i < n; ++i) {
    h = (h ^ b[i]) * 16777619u;
  }
  return h;
}
static uint32_t bld_fp(const gtavi_prefs* p, const gtavi_saved_build* b) {
  const uint32_t n = b->part_count <= GTAVI_PREFS_BUILD_PARTS ? b->part_count : 0;
  uint32_t h = bld_fp_bytes(2166136261u, &b->model, sizeof(b->model));
  h = bld_fp_bytes(h, b->paint, sizeof(b->paint));
  h = bld_fp_bytes(h, &b->part_count, sizeof(b->part_count));
  for (uint32_t k = 0; k < n; ++k) {  // through the accessors: a pooled build hashes the same
    const uint32_t c = gtavi_prefs_build_cat(p, b, k);
    h = bld_fp_bytes(h, &c, 4u);
  }
  for (uint32_t k = 0; k < n; ++k) {
    const uint32_t t = gtavi_prefs_build_token(p, b, k);
    h = bld_fp_bytes(h, &t, 4u);
  }
  h = bld_fp_bytes(h, &b->slot_total, sizeof(b->slot_total));
  return bld_fp_bytes(h, b->name.text, sizeof(b->name.text));
}
static void bld_bind(unsigned ref, int32_t i, void* user) {
  const gtavi_saved_build* b = bld_build_at(user, i);
  gtavi_build_bind(ref, b ? i : -1);
  s_bld_fp[ref] = b ? bld_fp(gtavi_prefs_of(user), b) : 0;
}
static void bld_rename_settle(void* user);
static int32_t bld_resolve(unsigned ref, void* user) {
  bld_rename_settle(user);  // a served rename changed the fingerprint: re-bind first
  const int32_t i = gtavi_build_index(ref);
  const gtavi_saved_build* b = bld_build_at(user, i);
  return b && bld_fp(gtavi_prefs_of(user), b) == s_bld_fp[ref] ? i : -1;
}
static int bld_paint_known(int32_t p) {
  return p >= 0 && p < GTAVI_PAINT_COLOUR_COUNT;
}
static int bld_apply_running(void* user) {
  gtavi_vparts_summary s;
  gtavi_vparts_apply_summary(user, &s);
  return s.result == GTAVI_VPB_RUNNING;
}

// --- Save Current Build.

static void bld_save_fn(int row, int32_t value, void* user) {
  (void)row;
  (void)value;
  gtavi_build_save(user);
}

static const char* bld_save_unavailable(void* user) {
  gtavi_worker_mem* m = bld_mem(user);
  if (!m || gtavi_build_waiting(user, GTAVI_SB_WAIT_SAVE)) {
    return 0;  // the save in flight shows on the row
  }
  if (gtavi_build_waiting(user, GTAVI_SB_WAIT_DELETE | GTAVI_SB_WAIT_RENAME)) {
    return "Wait until the build list is written";
  }
  if (bld_build_count(user) >= GTAVI_PREFS_BUILDS) {
    return "All 8 builds are used. Delete one first";
  }
  if (bld_apply_running(user)) {
    return "A build is being applied";
  }
  return gtavi_vparts_unavailable(user);
}

static const char k_bld_too_many[] = "This car has too many parts and colors for one build.";

static void bld_save_op(const gtavi_menu_item* it, gtavi_op_state* out, void* user) {
  (void)it;
  const gtavi_worker_mem* m = bld_mem(user);
  if (!m) {
    return;
  }
  if (gtavi_build_waiting(user, GTAVI_SB_WAIT_SAVE)) {
    gtavi_vparts_slot probe[1];
    // no percentage: the walk over the parts has no known length
    out->status = GTAVI_STATUS_LOADING;
    out->text = gtavi_vparts_slots(user, probe, 1) >= 0 ? "Reading every slot"
                                                        : "Reading the vehicle's parts";
    return;
  }
  if (!gtavi_recent(m, gtavi_build_result_tick(user))) {
    return;
  }
  gtavi_writer o;
  gtavi_writer_init(&o, s_bld_save_text, (int)sizeof(s_bld_save_text));
  switch (gtavi_build_result(user)) {
    case GTAVI_SB_R_SAVED: {
      const gtavi_saved_build* b = bld_build_at(user, gtavi_build_result_index(user, 0));
      out->status = GTAVI_STATUS_DONE;
      const gtavi_arg a = b ? gtavi_arg_raw(b->name.text, GTAVI_RAW_DISPLAY_NAME)
                            : (gtavi_arg)GTAVI_ARG_WORD("a new build");
      if (gtavi_prefs_file_held(user, GTAVI_PREFS_FILE_BUILDS)) {
        gtavi_put_fmt(&o, "Kept this session only as {0}", &a, 1);
      } else {
        gtavi_put_fmt(&o, "Added: {0}", &a, 1);
      }
      out->text = s_bld_save_text;
      break;
    }
    case GTAVI_SB_R_UNREAD: {
      const uint32_t unread = (uint32_t)gtavi_build_unread(user);
      const gtavi_arg a = GTAVI_ARG_INT((int32_t)unread);
      out->status = GTAVI_STATUS_FAILED;
      gtavi_put_fmt(&o,
                    unread == 1 ? "Couldn't read {0} slot. Nothing saved."
                                : "Couldn't read {0} slots. Nothing saved.",
                    &a, 1);
      out->text = s_bld_save_text;
      break;
    }
    case GTAVI_SB_R_REFUSED:
      out->status = GTAVI_STATUS_FAILED;
      out->text =
          gtavi_build_reason(user) ? gtavi_build_reason(user) : "The parts could not be read";
      break;
    case GTAVI_SB_R_FULL:
      out->status = GTAVI_STATUS_FAILED;
      out->text = "All 8 builds are used";
      break;
    case GTAVI_SB_R_NO_ROOM: {  // the shared parts store is short: nothing saved, nothing truncated
      const uint32_t room = gtavi_build_room(user);
      const gtavi_arg a = GTAVI_ARG_INT((int32_t)room);
      out->status = GTAVI_STATUS_FAILED;
      gtavi_put_fmt(&o,
                    room == 1 ? "Not enough room for this build ({0} part free)"
                              : "Not enough room for this build ({0} parts free)",
                    &a, 1);
      out->text = s_bld_save_text;
      break;
    }
    case GTAVI_SB_R_TOO_MANY:
      out->status = GTAVI_STATUS_FAILED;
      out->text = k_bld_too_many;
      break;
    case GTAVI_SB_R_TIMEOUT:
      out->status = GTAVI_STATUS_FAILED;
      out->text = "Reading the parts timed out. Nothing saved.";
      break;
    case GTAVI_SB_R_NO_MODEL:
      out->status = GTAVI_STATUS_FAILED;
      out->text = "Couldn't read the vehicle's model";
      break;
    case GTAVI_SB_R_CHANGED:
      out->status = GTAVI_STATUS_CANCELLED;
      out->text = "The vehicle changed. Nothing saved.";
      break;
    case GTAVI_SB_R_CANCELLED:
      out->status = GTAVI_STATUS_CANCELLED;
      out->text = "The menu closed. Nothing saved.";
      break;
    default:
      break;
  }
}

// What stops a save of this car, where the player decides to save: parts the walk could not list,
// or more parts and paint than a build holds or than are free. An option the game does not have is
// left out without refusing the save. Nothing to say for a car that fits.
static char s_bld_save_desc[GTAVI_SCENE_DESC];
static const char* bld_save_describe(const gtavi_menu_item* it, void* user) {
  (void)it;
  gtavi_vparts_coverage cov;
  const gtavi_worker_mem* m = bld_mem(user);
  const int room = m ? (int)gtavi_prefs_build_parts_room(gtavi_prefs_of(m), -1) : 0;
  const int cov_ok = gtavi_vparts_coverage_get(user, &cov);
  gtavi_writer o;
  gtavi_writer_init(&o, s_bld_save_desc, (int)sizeof(s_bld_save_desc));
  if (cov_ok && (cov.unresolved || cov.tokens_refused || cov.slots_refused)) {
    return "Some parts are not listed";
  }
  const int entries = gtavi_build_save_entries(user);
  if (entries > (int)GTAVI_PREFS_BUILD_PARTS) {
    return k_bld_too_many;
  }
  if (entries > room) {
    const gtavi_arg a[2] = {GTAVI_ARG_INT(room), GTAVI_ARG_INT(entries)};
    gtavi_put_fmt(&o, "Room for {0} more parts; this car needs {1}. Delete a build to make room.",
                  a, 2);
    return s_bld_save_desc;
  }
  const int left_out = cov_ok && cov.left_out;
  const int held = gtavi_prefs_file_held(user, GTAVI_PREFS_FILE_BUILDS);
  if (left_out) {
    gtavi_put_tr(&o, GTAVI_VPARTS_LEFT_OUT_TEXT);
    gtavi_put(&o, held ? " " : "");
  }
  if (held) {
    const gtavi_arg count = GTAVI_ARG_INT(GTAVI_PREFS_BUILDS);
    gtavi_put_fmt(&o,
                  "Adds a new build: the parts and paint of the vehicle you drive, named after its "
                  "model. Up to {0} builds, this session only.",
                  &count, 1);
  }
  return left_out || held ? s_bld_save_desc : 0;
}

// The preferences file could not be written (the daemon kept the previous file): a reading at the
// end of the list, so a save that appears here is not mistaken for one kept between sessions.
static const char* bld_unsaved_desc(const gtavi_menu_item* it, void* user) {
  (void)it;
  return gtavi_prefs_unsaved_reason(user);
}
static const gtavi_menu_item bld_k_unsaved = {
    .kind = GTAVI_ITEM_INFO,
    .label = "Not saved to the console yet",
    .flags = GTAVI_ITEM_SELECTABLE,
    .tone = GTAVI_TONE_WARN,
    .id = BLD_ROW_UNSAVED,
    .describe = bld_unsaved_desc,
    .desc =
        "The settings file keeps its earlier contents; the menu tries again. Changes since "
        "can be lost if the game closes first."};

static const gtavi_menu_item bld_k_save = {
    GTAVI_ACTION_F("Save Current Build", bld_save_fn),
    .id = BLD_ROW_SAVE,
    .verb = "Save",
    .unavailable = bld_save_unavailable,
    .describe = bld_save_describe,
    .op = bld_save_op,
    .desc =
        "Adds a new build: the parts and paint of the vehicle you drive, named after its model. "
        "Up to 8 builds, kept between sessions."};
static const gtavi_menu_item bld_k_heading = {GTAVI_SECTION_F("Manage")};

// --- A saved build's page: Apply to This Vehicle, Spawn This Build, Delete Build.
//
// All build rows open one shared page, bound to that build by on_open. Each action is a row with
// its own availability, state and Cross. The bound build is a reference to the record, which
// follows the build wherever a delete moves it.

static char s_bld_page_title[GTAVI_PREFS_NAME_MAX + 8];
static char s_bld_page_confirm[GTAVI_PREFS_NAME_MAX + 16];

// The build the shared page is bound to, wherever the list has moved it; -1 once it is deleted.
static int32_t bld_page_build(void* user) {
  return bld_resolve(GTAVI_SB_PAGE, user);
}

// The build a list row names (its id), or the page's build for the page's rows.
static int32_t bld_index_of(const gtavi_menu_item* it, void* user) {
  const int32_t i = bld_build_of(it, BLD_ROW_BUILD);
  return i >= 0 ? i : bld_page_build(user);
}

static int bld_started(unsigned ref, int32_t i, void* user) {
  return i >= 0 && gtavi_build_index(ref) == i && bld_resolve(ref, user) == i;
}

static void bld_apply_fn(int row, int32_t value, void* user) {
  (void)row;
  (void)value;
  const int32_t i = bld_page_build(user);
  const gtavi_saved_build* b = bld_build_at(user, i);
  if (!b || b->model != gtavi_vehicle_model(user)) {
    return;  // the row is locked for this; never apply to another model
  }
  if (gtavi_build_apply(user, i)) {
    bld_bind(GTAVI_SB_APPLY, i, user);
    gtavi_build_bind(GTAVI_SB_REFUSED, -1);
    gtavi_build_bind(GTAVI_SB_SPAWN, -1);
  } else {
    bld_bind(GTAVI_SB_REFUSED, i, user);
  }
}

static const char* bld_apply_reason(const gtavi_menu_item* it, void* user) {
  const int32_t i = bld_index_of(it, user);
  const gtavi_saved_build* b = bld_build_at(user, i);
  const gtavi_worker_mem* m = bld_mem(user);
  if (!b || !m) {
    return "This build is no longer saved";
  }
  if (gtavi_prefs_build_incomplete(b)) {
    return GTAVI_BUILD_INCOMPLETE_TEXT;
  }
  const int mine = bld_started(GTAVI_SB_APPLY, i, user);
  if (bld_apply_running(user)) {
    return mine ? 0 : "Another build is being applied";
  }
  if (gtavi_build_waiting(user, GTAVI_SB_WAIT_DELETE)) {
    return "Wait until the build list is written";
  }
  if (gtavi_build_waiting(user, GTAVI_SB_WAIT_SAVE)) {
    return "A build is being saved";
  }
  const char* why = gtavi_vparts_unavailable(user);
  if (why) {
    return why;
  }
  const uint64_t model = gtavi_vehicle_model(user);
  if (!model) {
    return "Reading the vehicle";
  }
  if (model != b->model) {
    char* r = s_bld_reason[s_bld_reason_next++ % 4];
    gtavi_writer o;
    gtavi_writer_init(&o, r, (int)sizeof(s_bld_reason[0]));
    const int spawned_here =
        bld_started(GTAVI_SB_SPAWN, i, user) && gtavi_build_spawn_unapplied(m);
    const char* name = gtavi_vehicle_model_name(user, b->model);
    if (spawned_here) {
      if (name) {
        const gtavi_arg a = gtavi_arg_raw(name, GTAVI_RAW_DISPLAY_NAME);
        gtavi_put_fmt(&o, "For {0}. The one you spawned is still there; get in it.", &a, 1);
      } else {
        gtavi_put_tr(&o, "For another model. The car you spawned is still there; get in it.");
      }
    } else if (name) {
      const gtavi_arg a = gtavi_arg_raw(name, GTAVI_RAW_DISPLAY_NAME);
      gtavi_put_fmt(&o, "For another model: {0}. Spawn This Build makes one.", &a, 1);
    } else {
      gtavi_put_tr(&o, "For another model. Spawn This Build makes one.");
    }
    return r;
  }
  if (!b->part_count && !bld_paint_known(b->paint[0]) && !bld_paint_known(b->paint[1])) {
    return "Nothing was saved in this build";
  }
  return 0;
}

// "7 parts" / "7 parts and paint" / "paint" for the outcome text.
static void bld_put_parts(gtavi_writer* o, uint32_t n) {
  const gtavi_arg a = GTAVI_ARG_INT((int32_t)n);
  gtavi_put_fmt(o, n == 1 ? "{0} part" : "{0} parts", &a, 1);
}

// A build keeps its paint as items beside the slots (gtavi_build_cat_is_paint): the slot counts
// leave them out, the paint page says what they keep.
static uint32_t bld_paint_items(const gtavi_prefs* p, const gtavi_saved_build* b) {
  uint32_t n = 0;
  for (uint32_t k = 0; k < b->part_count; ++k) {
    n += (uint32_t)gtavi_build_cat_is_paint(gtavi_prefs_build_cat(p, b, k));
  }
  return n;
}

static uint32_t bld_slot_count(const gtavi_prefs* p, const gtavi_saved_build* b) {
  return b->part_count - bld_paint_items(p, b);
}

static uint32_t bld_empty_count(const gtavi_prefs* p, const gtavi_saved_build* b) {
  uint32_t empty = 0;
  for (uint32_t k = 0; k < b->part_count; ++k) {
    empty += gtavi_prefs_build_token(p, b, k) == GTAVI_PREFS_TOKEN_EMPTY &&
             !gtavi_build_cat_is_paint(gtavi_prefs_build_cat(p, b, k));
  }
  return empty;
}

// The row's note: the slots that hold a part ("45 fitted"), not the slots saved (which count
// empty ones too).
static void bld_put_fitted(gtavi_writer* o, const gtavi_prefs* p, const gtavi_saved_build* b) {
  const gtavi_arg a = GTAVI_ARG_INT((int32_t)(bld_slot_count(p, b) - bld_empty_count(p, b)));
  gtavi_put_fmt(o, "{0} fitted", &a, 1);
}

#define BLD_CAUSE_BYTES 32
#define BLD_CAUSES_BYTES (5 * BLD_CAUSE_BYTES + 4 * 2)
#define BLD_BATCH_TAIL_BYTES 191
#define BLD_BATCH_BODY_BYTES 288

typedef struct {
  uint32_t all[GTAVI_VPC_UNVERIFIED + 1];
  uint32_t paint[GTAVI_VPC_UNVERIFIED + 1];
  uint32_t n, paint_n;
} bld_counts;

// Raw paint keeps its original build index even when the worker reorders it. Palette
// requests have separate outcomes; a palette saved for the card alone is not a step.
static bld_counts bld_count_results(void* user, const gtavi_saved_build* b,
                                    const gtavi_vparts_summary* s) {
  bld_counts c = {
      .all = {s->not_run, s->applied, s->already, s->missing, s->refused, s->failed, s->unverified},
      .n = s->n};
  const gtavi_prefs* p = gtavi_prefs_of(user);
  for (uint32_t k = 0; k < s->n && k < b->part_count; ++k) {
    if (gtavi_build_cat_is_paint(gtavi_prefs_build_cat(p, b, k))) {
      ++c.paint[gtavi_vparts_apply_outcome(user, (int)k)];
      ++c.paint_n;
    }
  }
  for (int z = 0; z < 2; ++z) {
    const int code = s->paint_out[z];
    if (code >= 0) {
      ++c.all[code];
      ++c.paint[code];
      ++c.n;
      ++c.paint_n;
    }
  }
  return c;
}

static void bld_batch_tail(char tail[BLD_BATCH_TAIL_BYTES + 1], const bld_counts* c) {
  const uint32_t counts[] = {c->all[GTAVI_VPC_MISSING], c->all[GTAVI_VPC_REFUSED],
                             c->all[GTAVI_VPC_FAILED], c->all[GTAVI_VPC_UNVERIFIED],
                             c->all[GTAVI_VPC_NOT_RUN]};
  static const char* const k_cause[] = {
      GTAVI_COUNT_FORMAT("{0} not on this car"), GTAVI_COUNT_FORMAT("{0} refused"),
      GTAVI_COUNT_FORMAT("{0} failed"), GTAVI_COUNT_FORMAT("{0} not confirmed"),
      GTAVI_COUNT_FORMAT("{0} not tried"),
  };
  char list[BLD_CAUSES_BYTES + 1];
  gtavi_writer text;
  gtavi_writer_init(&text, list, sizeof(list));
  for (int i = 0; i < 5; ++i) {
    if (counts[i]) {
      char cause[BLD_CAUSE_BYTES + 1];
      gtavi_writer part;
      gtavi_writer_init(&part, cause, sizeof(cause));
      const gtavi_arg count = GTAVI_ARG_INT(counts[i]);
      gtavi_put_count_fmt(&part, k_cause[i], counts[i], &count, 1);
      gtavi_put(&text, text.len ? ", " : "");
      gtavi_put(&text, cause);
    }
  }
  const gtavi_arg causes = gtavi_arg_raw(list, GTAVI_RAW_RESOLVED_TEXT);
  gtavi_writer_init(&text, tail, BLD_BATCH_TAIL_BYTES + 1);
  if (list[0]) {
    gtavi_put_fmt(&text, "{0}.", &causes, 1);
  }
}

static void bld_put_checks(gtavi_writer* o, const bld_counts* c, int running) {
  for (int paint = 0; paint < 2; ++paint) {
    const uint32_t n = paint ? c->paint_n : c->n - c->paint_n;
    if (!n) {
      continue;
    }
    const uint32_t changed = paint ? c->paint[GTAVI_VPC_APPLIED]
                                   : c->all[GTAVI_VPC_APPLIED] - c->paint[GTAVI_VPC_APPLIED];
    const int code = running ? GTAVI_VPC_NOT_RUN : GTAVI_VPC_ALREADY;
    const uint32_t other = paint ? c->paint[code] : c->all[code] - c->paint[code];
    gtavi_put(o, o->len ? " " : "");
    if (running) {
      const gtavi_arg a[] = {GTAVI_ARG_INT(n - other), GTAVI_ARG_INT(n)};
      gtavi_put_fmt(
          o, paint ? "Paint checks: {0}/{1} processed." : "Part slots: {0}/{1} processed.", a, 2);
    } else {
      const gtavi_arg a[] = {GTAVI_ARG_INT(changed + other), GTAVI_ARG_INT(n),
                             GTAVI_ARG_INT(changed)};
      gtavi_put_fmt(o,
                    paint ? "Paint checks: {0}/{1} confirmed ({2} changed)."
                          : "Part slots: {0}/{1} confirmed ({2} changed).",
                    a, 3);
    }
  }
}

// Keep the batch's outcomes tied to the worker's per-step readback.
static void bld_batch_text(void* user, int32_t index, const gtavi_op_state* w, int spawned,
                           gtavi_op_state* out) {
  gtavi_vparts_summary s;
  gtavi_vparts_apply_summary(user, &s);
  const bld_counts c = bld_count_results(user, bld_build_at(user, index), &s);
  const uint32_t done = c.all[GTAVI_VPC_APPLIED] + c.all[GTAVI_VPC_ALREADY];
  *out = *w;
  gtavi_writer o;
  char body[BLD_BATCH_BODY_BYTES + 1];
  gtavi_writer_init(&o, spawned ? body : s_bld_apply_text,
                    spawned ? sizeof(body) : sizeof(s_bld_apply_text));
  if (s.result == GTAVI_VPB_RUNNING) {
    if (!c.all[GTAVI_VPC_NOT_RUN] || w->progress < 0) {
      return;  // keep the worker's verification or rollback phase
    }
    if (c.paint_n) {
      bld_put_checks(&o, &c, 1);
    } else {
      const gtavi_arg args[] = {GTAVI_ARG_INT(s.n - s.not_run + 1), GTAVI_ARG_INT(s.n)};
      gtavi_put_fmt(&o, s.n == 1 ? "Applying {0} of {1} part" : "Applying {0} of {1} parts", args,
                    2);
    }
  } else {
    out->count = (int32_t)done;
    out->total = (int32_t)c.n;
    out->status = s.result == GTAVI_VPB_DONE        ? GTAVI_STATUS_DONE
                  : s.result == GTAVI_VPB_CANCELLED ? GTAVI_STATUS_CANCELLED
                  : done                            ? GTAVI_STATUS_PARTIAL
                                                    : GTAVI_STATUS_FAILED;
    // A write can reach the car before a stop or failed readback. Report only what was confirmed.
    if (c.paint_n || s.result == GTAVI_VPB_CANCELLED || !done) {
      if (s.result == GTAVI_VPB_CANCELLED) {
        gtavi_put_tr(&o, "Stopped");
        gtavi_put(&o, ".");
      }
      bld_put_checks(&o, &c, 0);
      if (s.result != GTAVI_VPB_DONE) {
        char tail[BLD_BATCH_TAIL_BYTES + 1];
        bld_batch_tail(tail, &c);
        if (*tail) {
          gtavi_put(&o, " ");
          gtavi_put(&o, tail);
        }
      }
    } else if (s.result == GTAVI_VPB_DONE) {
      const gtavi_arg args[] = {GTAVI_ARG_INT(s.n), GTAVI_ARG_INT(s.applied)};
      if (s.already) {
        gtavi_put_fmt(&o,
                      s.n == 1 ? "All {0} part in place ({1} changed)"
                               : "All {0} parts in place ({1} changed)",
                      args, 2);
      } else {
        gtavi_put_fmt(&o, s.n == 1 ? "All {0} part applied" : "All {0} parts applied", args, 1);
      }
    } else {
      char tail[BLD_BATCH_TAIL_BYTES + 1];
      bld_batch_tail(tail, &c);
      const gtavi_arg causes = gtavi_arg_raw(tail, GTAVI_RAW_RESOLVED_TEXT);
      const gtavi_arg args[] = {GTAVI_ARG_INT(done), GTAVI_ARG_INT(s.n), GTAVI_ARG_INT(s.applied),
                                GTAVI_ARG_INT(s.already), causes};
      gtavi_put_fmt(&o,
                    s.n == 1 ? "{0} of {1} part in place ({2} changed, {3} already right). {4}"
                             : "{0} of {1} parts in place ({2} changed, {3} already right). {4}",
                    args, 5);
    }
  }
  if (spawned) {
    const gtavi_arg result = gtavi_arg_raw(body, GTAVI_RAW_RESOLVED_TEXT);
    gtavi_writer_init(&o, s_bld_apply_text, sizeof(s_bld_apply_text));
    gtavi_put_fmt(&o, "Spawned. {0}", &result, 1);
  }
  out->text = s_bld_apply_text;
}

static void bld_apply_state(int32_t i, gtavi_op_state* out, void* user) {
  const char* refused =
      bld_started(GTAVI_SB_REFUSED, i, user) ? gtavi_vparts_apply_refused(user) : 0;
  if (refused) {
    out->status = GTAVI_STATUS_FAILED;
    out->text = refused;
    return;
  }
  if (!bld_started(GTAVI_SB_APPLY, i, user)) {
    return;
  }
  gtavi_op_state w = {0, -1, 0, 0, 0, 0};
  gtavi_vparts_apply_op(user, &w);  // the worker's state: busy with progress, or a recent result
  if (w.status != GTAVI_STATUS_NONE) {
    bld_batch_text(user, i, &w, 0, out);
  }
}

// Spawn This Build: first the worker's steps ("Spawning vehicle", "Reading parts"), then the
// progress and result of the apply in the same words as Apply, after "Spawned. ". A spawn whose
// build was not applied at all is never DONE.
static void bld_spawn_state(int32_t i, gtavi_op_state* out, void* user) {
  if (!bld_started(GTAVI_SB_SPAWN, i, user)) {
    return;
  }
  gtavi_op_state w = {0, -1, 0, 0, 0, 0};
  const int batch = gtavi_build_spawn_op(user, &w);
  if (batch && (w.status == GTAVI_STATUS_LOADING || w.status == GTAVI_STATUS_DONE ||
                w.status == GTAVI_STATUS_PARTIAL)) {
    gtavi_op_state keep = w;
    bld_batch_text(user, i, &w, 1, out);
    if (keep.status == GTAVI_STATUS_PARTIAL && out->status == GTAVI_STATUS_DONE) {
      *out = keep;  // the worker knows better (paint, or a step the summary does not count)
    }
    return;
  }
  *out = w;
}

// A list row's tag: whichever of its build's operations ran last.
static void bld_row_op(const gtavi_menu_item* it, gtavi_op_state* out, void* user) {
  const int32_t i = bld_index_of(it, user);
  bld_spawn_state(i, out, user);
  if (out->status == GTAVI_STATUS_NONE) {
    bld_apply_state(i, out, user);
  }
}
static void bld_apply_op(const gtavi_menu_item* it, gtavi_op_state* out, void* user) {
  bld_apply_state(bld_index_of(it, user), out, user);
}

static void bld_spawn_fn(int row, int32_t value, void* user) {
  (void)row;
  (void)value;
  const int32_t i = bld_page_build(user);
  const gtavi_saved_build* b = bld_build_at(user, i);
  if (b && !gtavi_build_waiting(user, GTAVI_SB_WAIT_DELETE) && gtavi_build_spawn(user, i)) {
    bld_bind(GTAVI_SB_SPAWN, i, user);
    gtavi_build_bind(GTAVI_SB_APPLY, -1);
  }
}
static const char* bld_spawn_reason(const gtavi_menu_item* it, void* user) {
  const int32_t i = bld_index_of(it, user);
  if (!bld_build_at(user, i)) {
    return "This build is no longer saved";
  }
  if (gtavi_build_waiting(user, GTAVI_SB_WAIT_DELETE)) {
    return "Wait until the build list is written";
  }
  gtavi_op_state w = {0, -1, 0, 0, 0, 0};
  bld_spawn_state(i, &w, user);
  if (gtavi_op_busy(w.status)) {
    return 0;  // this build's spawn in flight shows on the row
  }
  return gtavi_build_spawn_unavailable(user, i);
}
static void bld_spawn_op(const gtavi_menu_item* it, gtavi_op_state* out, void* user) {
  bld_spawn_state(bld_index_of(it, user), out, user);
}

static uint32_t bld_swatch(const gtavi_menu_item* it, void* user) {
  const gtavi_saved_build* b = bld_build_at(user, bld_index_of(it, user));
  if (!b || !bld_paint_known(b->paint[0])) {
    return GTAVI_COLOR_UNKNOWN;  // primary paint not saved: a slashed chip, never black
  }
  return gtavi_paint_palette_color(user, b->paint[0]);
}

static void bld_put_paint(gtavi_writer* o, int32_t p, void* user) {
  (void)user;
  if (bld_paint_known(p)) {
    char name[24];
    gtavi_paint_colour_text(p, name, (int)sizeof name, user);
    gtavi_put(o, name);  // the palette browser's label
  } else {
    gtavi_put_tr(o, "Not saved");
  }
}

// Comparison and What Happened use the driven car's last slot readbacks, not an offer to fit.
// One longer than the slots: a difference on no slot of the car keeps the index past the last one.
static uint32_t s_bld_fitted[GTAVI_VPARTS_MAX_SLOTS + 1u];

enum { BLD_CMP_DIFFER, BLD_CMP_ABSENT, BLD_CMP_UNKNOWN, BLD_CMP_CLASSES };

typedef struct {
  uint32_t cat;
  uint16_t part, ordinal, slot;  // ordinal 0: the build does not name it (part is unused)
} bld_difference;

typedef struct {
  int nslots;
  uint32_t equipment;
  uint32_t count[BLD_CMP_CLASSES];
  bld_difference first[BLD_CMP_CLASSES][GTAVI_DETAIL_FIELDS];
} bld_compare;

_Static_assert(GTAVI_PREFS_BUILD_PARTS <= UINT16_MAX && GTAVI_VPARTS_MAX_SLOTS <= UINT16_MAX,
               "build and slot indices fit the card samples");

static const char* bld_tr_fallback(uint32_t cat, const char* fb) {
  if (!fb || !fb[0]) {
    return 0;
  }
  return gtavi_vparts_category_is_baked(cat) ? fb : gtavi_tr(fb);
}

static const char* bld_slot_label(void* user, const gtavi_vparts_slot* slot) {
  const char* name =
      slot->label_hash ? gtavi_worker_label_text(bld_mem(user), slot->label_hash) : 0;
  if (name && name[0]) return name;
  return bld_tr_fallback(slot->cat_hash, slot->fallback);
}
static const char* bld_absent_slot_name(void* user, uint32_t cat);
static uint32_t bld_len(const char* s);

static void bld_add_difference(bld_compare* c, int cls, bld_difference row) {
  if (cls == BLD_CMP_DIFFER && s_bld_fitted[row.slot] == GTAVI_PREFS_TOKEN_BAD) {
    cls = BLD_CMP_UNKNOWN;
  }
  const uint32_t at = c->count[cls]++;
  if (at < GTAVI_DETAIL_FIELDS) {
    c->first[cls][at] = row;
  }
}

static int bld_names(const gtavi_prefs* p, const gtavi_saved_build* b, uint32_t cat) {
  uint32_t k = 0;
  while (k < b->part_count && gtavi_prefs_build_cat(p, b, k) != cat) {
    ++k;
  }
  return k < b->part_count;
}

// Count exactly once, retaining only as many examples of each kind as the card can show.
static int bld_eval_compare(void* user, const gtavi_saved_build* b, uint64_t now,
                            bld_compare* out) {
  out->equipment = 0;
  if (now != b->model || gtavi_prefs_build_incomplete(b)) {
    return 0;
  }
  const int n = gtavi_vparts_slots(user, gtavi_car_slots, GTAVI_VPARTS_MAX_SLOTS);
  if (n < 0 || gtavi_vparts_installed_tokens(user, s_bld_fitted, GTAVI_VPARTS_MAX_SLOTS) != n) {
    return 0;
  }
  out->nslots = n;
  gtavi_vparts_coverage coverage;
  const int complete = gtavi_vparts_coverage_get(user, &coverage) && !coverage.slots_refused &&
                       !coverage.tokens_refused && !coverage.unresolved && !coverage.left_out;
  for (int i = 0; i < BLD_CMP_CLASSES; ++i) {
    out->count[i] = 0;
  }
  const gtavi_prefs* p = gtavi_prefs_of(user);
  for (uint32_t k = 0; k < b->part_count; ++k) {
    const uint32_t cat = gtavi_prefs_build_cat(p, b, k);
    if (gtavi_build_cat_is_paint(cat)) {
      continue;
    }
    ++out->equipment;
    int sl = 0;
    while (sl < n && gtavi_car_slots[sl].cat_hash != cat) {
      ++sl;
    }
    const bld_difference row = {cat, (uint16_t)k, (uint16_t)out->equipment, (uint16_t)sl};
    if (sl == n) {
      bld_add_difference(out, complete ? BLD_CMP_ABSENT : BLD_CMP_UNKNOWN, row);
    } else if (s_bld_fitted[sl] != gtavi_prefs_build_token(p, b, k)) {
      bld_add_difference(out, BLD_CMP_DIFFER, row);
    }
  }
  if (!out->equipment) {
    return 0;
  }
  // The build has no step for a slot it does not name, so a part there is a difference.
  for (int sl = 0; sl < n; ++sl) {
    const uint32_t cat = gtavi_car_slots[sl].cat_hash;
    if (s_bld_fitted[sl] && !gtavi_build_cat_is_paint(cat) && !bld_names(p, b, cat)) {
      bld_add_difference(out, BLD_CMP_DIFFER, (bld_difference){cat, 0, 0, (uint16_t)sl});
    }
  }
  // The parts list has no reading of a category the car's lists stopped naming. It can still hold a
  // part, so no match is claimed.
  uint32_t cat = 0;
  for (uint32_t i = 0; gtavi_vparts_next_unlisted(user, &i, &cat); ++i) {
    if (!bld_names(p, b, cat)) {
      bld_add_difference(out, BLD_CMP_UNKNOWN, (bld_difference){cat, 0, 0, (uint16_t)n});
    }
  }
  return out->count[BLD_CMP_DIFFER] || out->count[BLD_CMP_ABSENT] || out->count[BLD_CMP_UNKNOWN];
}

static void bld_put_compare(gtavi_detail* d, const bld_compare* c) {
  if (!c->equipment) {
    return;
  }
  const uint32_t differ = c->count[BLD_CMP_DIFFER], absent = c->count[BLD_CMP_ABSENT],
                 unknown = c->count[BLD_CMP_UNKNOWN];
  char v[GTAVI_DETAIL_VALUE];
  gtavi_writer o;
  gtavi_writer_init(&o, v, (int)sizeof(v));
  if (!differ && !absent && !unknown) {
    gtavi_put_tr(&o, "Parts match your car");
  } else {
    const gtavi_arg a[3] = {GTAVI_ARG_INT((int32_t)differ), GTAVI_ARG_INT((int32_t)absent),
                            GTAVI_ARG_INT((int32_t)unknown)};
    if (differ && absent && unknown) {
      gtavi_put_fmt(&o, "{0} dif {1} miss {2} unread", a, 3);
    } else if (differ && absent) {
      gtavi_put_fmt(&o, differ == 1 ? "{0} differs, {1} not on car" : "{0} differ, {1} not on car",
                    a, 2);
    } else if (differ && unknown) {
      const gtavi_arg du[2] = {a[0], a[2]};
      gtavi_put_fmt(&o, differ == 1 ? "{0} differs, {1} not read" : "{0} differ, {1} not read", du,
                    2);
    } else if (absent && unknown) {
      gtavi_put_fmt(&o, "{0} absent, {1} not read", a + 1, 2);
    } else if (differ) {
      gtavi_put_fmt(&o, differ == 1 ? "{0} slot differs" : "{0} slots differ", a, 1);
    } else {
      gtavi_put_fmt(&o, absent ? "{0} not on car" : "{0} not read", a + (absent ? 1 : 2), 1);
    }
  }
  gtavi_detail_field_add(d, "Vs your car", v);
}

// Two different builds can each have just one omitted slot, with the same
// name and position. Use the category table, not the saved row, to tell them apart.
static void bld_compare_slot_label(void* user, const bld_compare* c, bld_difference row, char* buf,
                                   int cap) {
  const uint32_t cat = row.cat;
  const gtavi_vparts_slot* slot = row.slot < c->nslots ? &gtavi_car_slots[row.slot] : 0;
  const char* s = slot ? bld_slot_label(user, slot) : bld_absent_slot_name(user, cat);
  const uint32_t ref = gtavi_vparts_category_number(cat);
  gtavi_writer w;
  gtavi_writer_init(&w, buf, cap);
  if (!s || !s[0]) {
    if (ref) {
      gtavi_put_tr(&w, "Category ");
      gtavi_put_uint(&w, ref, 0);
      return;
    }
    if (!slot) {
      gtavi_put_tr(&w, "Unknown");
      return;
    }
    const gtavi_arg a = GTAVI_ARG_INT(row.slot + 1);
    gtavi_put_fmt(&w, "Slot {0}", &a, 1);
    return;
  }
  const uint32_t len = bld_len(s);
  const char* raw_fb = slot ? slot->fallback : gtavi_vparts_category_label(cat);
  const char* own = bld_tr_fallback(cat, raw_fb);
  const int from_menu_fb = own && s == own && !gtavi_vparts_category_is_baked(cat);
  int qualify = len >= (uint32_t)cap || (!slot && ref);
  if (slot && !qualify) {
    qualify = !own || s != own;
    for (int i = 0; !qualify && i < c->nslots; ++i) {
      const char* other = bld_tr_fallback(gtavi_car_slots[i].cat_hash, gtavi_car_slots[i].fallback);
      qualify = i != row.slot && other && gtavi_str_eq(s, other);
    }
  }
  if (!qualify) {
    gtavi_put(&w, s);
    return;
  }
  const uint32_t number = ref ? ref : slot ? row.slot + 1u : row.ordinal;
  const int suffix = number >= 100 ? 5 : number >= 10 ? 4 : 3;
  if (len + (uint32_t)suffix >= (uint32_t)cap && from_menu_fb) {
    const uint32_t raw_len = bld_len(raw_fb);
    if (raw_len >= 8u && gtavi_str_eq(raw_fb + raw_len - 8, " (Front)")) {
      gtavi_put_tr(&w, "Front");
      gtavi_put(&w, " ");
    } else if (raw_len >= 7u && gtavi_str_eq(raw_fb + raw_len - 7, " (Rear)")) {
      gtavi_put_tr(&w, "Rear");
      gtavi_put(&w, " ");
    }
  }
  char prefix[GTAVI_DETAIL_LABEL];
  int plen = gtavi_str_copy(prefix, cap - w.len - suffix, s);
  while (plen > 0 && prefix[plen - 1] == ' ') {
    prefix[--plen] = 0;
  }
  gtavi_put(&w, prefix);
  gtavi_put(&w, " #");
  gtavi_put_uint(&w, number, 0);
}

// List indices survive changes of installed parts but never a new walk. Resolve
// only visible choices, not every saved token on every draw.
static int bld_choice_number(void* user, uint32_t field, uint32_t slot, uint32_t token) {
  static struct {
    uint32_t generation, token;
    int slot, number;
  } cache[GTAVI_DETAIL_FIELDS];
  const uint32_t gen = gtavi_vparts_gen(user);
  if (cache[field].generation != gen || cache[field].token != token ||
      cache[field].slot != (int)slot) {
    cache[field].generation = gen;
    cache[field].token = token;
    cache[field].slot = (int)slot;
    cache[field].number = gtavi_vparts_choice_number(user, (int)slot, token);
  }
  return cache[field].number;
}

static const char* bld_compare_value(void* user, const gtavi_saved_build* b, bld_difference row,
                                     int cls, uint32_t field, char* value) {
  if (cls == BLD_CMP_ABSENT) return gtavi_tr("Not on this car");
  if (cls == BLD_CMP_UNKNOWN) return gtavi_tr("Not read");
  if (!row.ordinal) return gtavi_tr("Not saved");
  const uint32_t saved = gtavi_prefs_build_token(gtavi_prefs_of(user), b, row.part);
  if (!saved || gtavi_parts_is_removal_token(saved)) return gtavi_tr("Removes part");
  const char* stage = gtavi_parts_stage_name(saved);
  if (stage) return gtavi_tr(stage);
  const int number = bld_choice_number(user, field, row.slot, saved);
  const uint32_t fitted = s_bld_fitted[row.slot];
  const int replace = fitted && !gtavi_parts_is_removal_token(fitted);
  if (!number) return gtavi_tr(replace ? "Replaces part" : "Adds part");
  gtavi_writer w;
  gtavi_writer_init(&w, value, GTAVI_DETAIL_VALUE);
  const gtavi_arg a = GTAVI_ARG_INT(number);
  gtavi_put_fmt(&w, replace ? "Change to part {0}" : "Add part {0}", &a, 1);
  return value;
}

static void bld_put_compare_page(gtavi_detail* d, const gtavi_saved_build* b, const bld_compare* c,
                                 void* user) {
  uint32_t rem[BLD_CMP_CLASSES];
  for (int cls = 0; cls < BLD_CMP_CLASSES; ++cls) {
    // Leave room for one example of each remaining kind, even with many changes.
    uint32_t room = GTAVI_DETAIL_FIELDS - d->field_count;
    for (int later = cls + 1; later < BLD_CMP_CLASSES; ++later) {
      room -= c->count[later] != 0;
    }
    const uint32_t shown = c->count[cls] < room ? c->count[cls] : room;
    rem[cls] = c->count[cls] - shown;
    for (uint32_t i = 0; i < shown; ++i) {
      const bld_difference row = c->first[cls][i];
      char label[GTAVI_DETAIL_LABEL];
      bld_compare_slot_label(user, c, row, label, (int)sizeof(label));
      char value[GTAVI_DETAIL_VALUE];
      gtavi_detail_name_add(d, label, bld_compare_value(user, b, row, cls, i, value));
    }
  }
  gtavi_writer o;
  gtavi_writer_init(&o, d->body, GTAVI_DETAIL_BODY);
  if (rem[BLD_CMP_DIFFER] || rem[BLD_CMP_ABSENT] || rem[BLD_CMP_UNKNOWN]) {
    gtavi_put_tr(&o, "More:");
    gtavi_put(&o, " ");
    int any = 0;
    for (int cls = BLD_CMP_DIFFER; cls <= BLD_CMP_UNKNOWN; ++cls) {
      if (!rem[cls]) {
        continue;
      }
      if (any) {
        gtavi_put(&o, ", ");
      }
      const gtavi_arg a = GTAVI_ARG_INT((int32_t)rem[cls]);
      gtavi_put_fmt(&o,
                    cls == BLD_CMP_DIFFER
                        ? (rem[cls] == 1 ? "{0} slot differs" : "{0} slots differ")
                    : cls == BLD_CMP_ABSENT ? "{0} not on car"
                                            : "{0} not read",
                    &a, 1);
      any = 1;
    }
    gtavi_put(&o, ". ");
  }
  gtavi_put_tr(&o, "Saved equipment vs the last reading. Some parts may not fit.");
}

// Without paging, keep the overview and paint fields and put examples in the body.
static void bld_put_compare_body(gtavi_detail* d, const gtavi_saved_build* b, const bld_compare* c,
                                 void* user) {
  gtavi_writer o;
  gtavi_writer_init(&o, d->body, GTAVI_DETAIL_BODY);
  const char* const heads[] = {gtavi_tr("Differs:"), gtavi_tr("No such slot on this car: "),
                               gtavi_tr("Not read:")};
  const uint32_t* counts = c->count;
  for (int cls = BLD_CMP_DIFFER; cls <= BLD_CMP_UNKNOWN; ++cls) {
    if (!counts[cls]) {
      continue;
    }
    uint32_t later = 0;
    for (int nxt = cls + 1; nxt <= BLD_CMP_UNKNOWN; ++nxt) {
      if (counts[nxt]) {
        later += bld_len(heads[nxt]) + 14u;
      }
    }
    const uint32_t head_len = bld_len(heads[cls]);
    uint32_t named = 0;
    for (; named < counts[cls] && named < 3; ++named) {
      const bld_difference row = c->first[cls][named];
      char slot[GTAVI_DETAIL_LABEL];
      char item[GTAVI_DETAIL_LABEL + GTAVI_DETAIL_VALUE + 4];
      bld_compare_slot_label(user, c, row, slot, (int)sizeof(slot));
      gtavi_writer iw;
      gtavi_writer_init(&iw, item, (int)sizeof(item));
      gtavi_put(&iw, slot);
      if (cls == BLD_CMP_DIFFER) {
        gtavi_put(&iw, " (");
        char value[GTAVI_DETAIL_VALUE];
        gtavi_put(&iw, bld_compare_value(user, b, row, cls, named, value));
        gtavi_put(&iw, ")");
      }
      const uint32_t keep = later + 18u + (named ? 2u : head_len + 2u);
      const char* emit = item;
      if ((size_t)gtavi_writer_room(&o) < bld_len(emit) + keep) {
        emit = slot;  // try slot name alone before overflowing
      }
      if ((size_t)gtavi_writer_room(&o) < bld_len(emit) + keep) {
        break;
      }
      gtavi_put(&o, named ? ", " : heads[cls]);
      if (!named && cls != BLD_CMP_ABSENT) gtavi_put(&o, " ");
      gtavi_put(&o, emit);
    }
    const uint32_t more = counts[cls] - named;
    if (more) {
      const gtavi_arg a = GTAVI_ARG_INT((int32_t)more);
      if (named) {
        gtavi_put_fmt(&o, " and {0} more", &a, 1);
      } else {
        gtavi_put(&o, heads[cls]);
        if (cls != BLD_CMP_ABSENT) gtavi_put(&o, " ");
        gtavi_put_uint(&o, more, 0);
      }
    }
    gtavi_put(&o, later ? ". " : ".");
  }
}

static uint64_t bld_picture_key(uint64_t model) {
  for (uint32_t i = 0; model && i < GTAVI_VEHICLE_COUNT; ++i) {
    if (gtavi_vehicle_models[i] == model) {
      return gtavi_vehicle_picture_keys[i];
    }
  }
  return 0;
}

int gtavi_vehicle_card_pictured(void* user, uint64_t model) {
  const uint64_t key = bld_picture_key(model);
  return key && gtavi_preview_state(user, key) != GTAVI_PREVIEW_UNAVAILABLE;
}

void gtavi_vehicle_card_picture(gtavi_detail* d, uint64_t model, void* user) {
  const uint64_t key = bld_picture_key(model);
  const int32_t st = gtavi_preview_state(user, key);
  if (st == GTAVI_PREVIEW_UNAVAILABLE) {
    return;  // no draw route: the card is laid out as before, never "Loading" forever
  }
  if (key) {
    gtavi_preview_request(user, key);  // renewed every build while this page is shown
  }
  const uint8_t ps = (!key || st == GTAVI_PREVIEW_FAILED) ? GTAVI_PICTURE_FAILED
                     : st == GTAVI_PREVIEW_READY          ? GTAVI_PICTURE_READY
                                                          : GTAVI_PICTURE_LOADING;
  gtavi_detail_picture(d, key, 20, ps);
  gtavi_detail_text(d, 0, 0,
                    ps == GTAVI_PICTURE_READY     ? "The game's own picture of this model."
                    : ps == GTAVI_PICTURE_LOADING ? "Loading the game's picture of this model."
                                                  : "The game has no picture for this model, or "
                                                    "it could not be loaded.");
}

// What Happened: when this build's last apply or spawn did not end DONE, the card's last page
// counts each outcome the worker recorded and names the slots not in place. Problems come first,
// because the card has room for six fields and must drop good news, never bad. A slot the car does
// not have has no name there and is only counted. Outcome i is the build's part i: both actions
// send the parts in the build's order.
static const char* bld_slot_name(void* user, uint32_t cat, int n) {
  for (int k = 0; k < n; ++k) {
    if (gtavi_car_slots[k].cat_hash == cat) {
      return bld_slot_label(user, &gtavi_car_slots[k]);
    }
  }
  return 0;
}
// The slot's group on this car, -1 when the category is not a slot here.
static int32_t bld_slot_group(uint32_t cat, int n) {
  for (int k = 0; k < n; ++k) {
    if (gtavi_car_slots[k].cat_hash == cat) {
      return (int32_t)gtavi_car_slots[k].group;
    }
  }
  return -1;
}
// Name for a saved category this car has no slot for: game text if resolved, else verified fallback.
static const char* bld_absent_slot_name(void* user, uint32_t cat) {
  const uint32_t key = gtavi_vp_slot_label_key(cat);
  const char* t = key ? gtavi_worker_label_text(bld_mem(user), key) : 0;
  if (t && t[0]) {
    return t;
  }
  return bld_tr_fallback(cat, gtavi_vparts_category_label(cat));
}
static uint32_t bld_len(const char* s) {
  uint32_t n = 0;
  while (s && s[n]) {
    ++n;
  }
  return n;
}
static int bld_report_wanted(const gtavi_op_state* last) {
  return last->total > 0 &&
         (last->status == GTAVI_STATUS_PARTIAL || last->status == GTAVI_STATUS_FAILED ||
          last->status == GTAVI_STATUS_CANCELLED);
}
static void bld_put_report(gtavi_detail* d, const gtavi_saved_build* b, void* user) {
  gtavi_vparts_summary s;
  gtavi_vparts_apply_summary(user, &s);
  const bld_counts c = bld_count_results(user, b, &s);
  const struct {
    const char* label;
    int code;
  } rows[] = {{"Failed", GTAVI_VPC_FAILED},           {"Refused", GTAVI_VPC_REFUSED},
              {"Not on this car", GTAVI_VPC_MISSING}, {"Not confirmed", GTAVI_VPC_UNVERIFIED},
              {"Not tried", GTAVI_VPC_NOT_RUN},       {"Changed", GTAVI_VPC_APPLIED},
              {"Already in place", GTAVI_VPC_ALREADY}};
  char v[GTAVI_DETAIL_VALUE];
  for (unsigned r = 0; r < sizeof(rows) / sizeof(rows[0]); ++r) {
    const int code = rows[r].code;
    if (c.all[code]) {
      gtavi_writer o;
      gtavi_writer_init(&o, v, (int)sizeof(v));
      if (c.paint[code]) {
        const gtavi_arg a[] = {GTAVI_ARG_INT(c.all[code] - c.paint[code]),
                               GTAVI_ARG_INT(c.paint[code])};
        gtavi_put_fmt(&o, "Slots: {0}, paint: {1}", a, 2);
      } else {
        bld_put_parts(&o, c.all[code]);
      }
      gtavi_detail_field_add(d, rows[r].label, v);  // past the sixth field: dropped by the card
    }
  }
  // Slots to check, by name: those refused, failed or not confirmed (one not tried never
  // ran), then the slots this car has whose list does not offer the saved part, then any saved
  // categories this car has no slot for; an interior colour is said once, as a colour. Names go in
  // while the sentences after them still fit, so the retry hint is never cut off.
  char body[GTAVI_DETAIL_BODY];
  gtavi_writer o;
  gtavi_writer_init(&o, body, (int)sizeof(body));
  const int n = gtavi_vparts_slots(user, gtavi_car_slots, (int)GTAVI_VPARTS_MAX_SLOTS);
  int paint_item_bad = 0, interior_missing = 0, offered_any = 0, absent_any = 0;
  for (uint32_t k = 0; n > 0 && k < s.n && k < b->part_count; ++k) {
    const int out = gtavi_vparts_apply_outcome(user, (int)k);
    const uint32_t cat = gtavi_prefs_build_cat(gtavi_prefs_of(user), b, k);
    if (out == GTAVI_VPC_REFUSED || out == GTAVI_VPC_FAILED || out == GTAVI_VPC_UNVERIFIED ||
        out == GTAVI_VPC_MISSING) {
      if (gtavi_build_cat_is_paint(cat)) {
        paint_item_bad = 1;  // said once, as paint
      } else if (out == GTAVI_VPC_MISSING) {
        const int32_t g = bld_slot_group(cat, n);
        interior_missing |= g == GTAVI_VP_GROUP_INTERIOR_PAINT;
        offered_any |= g >= 0 && g != GTAVI_VP_GROUP_INTERIOR_PAINT;
        absent_any |= g < 0;
      }
    }
  }
  const int paint_bad =
      paint_item_bad || s.paint_out[0] > GTAVI_VPC_ALREADY || s.paint_out[1] > GTAVI_VPC_ALREADY;
  const char* const interior_msg = gtavi_tr("Interior color not offered on this car.");
  const char* const paint_msg = gtavi_tr("Check the paint.");
  const char* const hint_msg = gtavi_tr("Apply again to retry what is not in place.");
  const char* const offered_head = gtavi_tr("Not offered on this car: ");
  const char* const absent_head = gtavi_tr("No such slot on this car: ");
  const uint32_t fixed_tail = bld_len(hint_msg) +
                              (interior_missing ? bld_len(interior_msg) + 1u : 0u) +
                              (paint_bad ? bld_len(paint_msg) + 1u : 0u);
  const uint32_t tail = fixed_tail + 20u;  // room for a list's own " and N more. "
  const char* const parts_head = c.all[GTAVI_VPC_UNVERIFIED] > c.paint[GTAVI_VPC_UNVERIFIED]
                                     ? gtavi_tr("Check")
                                     : gtavi_tr("Not in place");
  for (int pass = 0; pass < 3; ++pass) {
    if (pass == 1 && !offered_any) {
      continue;
    }
    if (pass == 2 && !absent_any) {
      continue;
    }
    const char* head = pass == 0 ? parts_head : pass == 1 ? offered_head : absent_head;
    const uint32_t head_len = bld_len(head) + (pass == 0 ? 2u : 0u);
    const uint32_t later = (pass < 1 && offered_any ? bld_len(offered_head) + 16u : 0u) +
                           (pass < 2 && absent_any ? bld_len(absent_head) + 16u : 0u);
    uint32_t named = 0, more = 0;
    for (uint32_t k = 0; n > 0 && k < s.n && k < b->part_count; ++k) {
      const int out = gtavi_vparts_apply_outcome(user, (int)k);
      const uint32_t cat = gtavi_prefs_build_cat(gtavi_prefs_of(user), b, k);
      if (gtavi_build_cat_is_paint(cat)) {
        continue;
      }
      if (pass == 0 && out != GTAVI_VPC_REFUSED && out != GTAVI_VPC_FAILED &&
          out != GTAVI_VPC_UNVERIFIED) {
        continue;
      }
      if (pass == 1) {
        const int32_t g = bld_slot_group(cat, n);
        if (out != GTAVI_VPC_MISSING || g < 0 || g == GTAVI_VP_GROUP_INTERIOR_PAINT) {
          continue;
        }
      }
      if (pass == 2 && (out != GTAVI_VPC_MISSING || bld_slot_group(cat, n) >= 0)) {
        continue;
      }
      const char* name = pass == 2 ? bld_absent_slot_name(user, cat) : bld_slot_name(user, cat, n);
      const uint32_t len = bld_len(name);
      const uint32_t keep = tail + later + (named ? 2u : head_len + 2u);
      if (!name || named == 4 || (size_t)gtavi_writer_room(&o) < len + keep) {
        more++;
        continue;
      }
      gtavi_put(&o, named ? ", " : head);
      if (!named && pass == 0) gtavi_put(&o, ": ");
      gtavi_put(&o, name);
      named++;
    }
    if (more) {
      const gtavi_arg a = GTAVI_ARG_INT((int32_t)more);
      if (named) {
        gtavi_put_fmt(&o, " and {0} more", &a, 1);
      } else if ((size_t)gtavi_writer_room(&o) >= head_len + 16u + fixed_tail) {
        gtavi_put(&o, head);
        if (pass == 0) gtavi_put(&o, ": ");
        gtavi_put_fmt(&o, more == 1 ? "{0} slot" : "{0} slots", &a, 1);
      } else {
        continue;
      }
    }
    if (named || more) {
      gtavi_put(&o, ". ");
    }
  }
  if (interior_missing) {
    gtavi_put_tr(&o, "Interior color not offered on this car.");
    gtavi_put(&o, " ");
  }
  if (paint_bad) {
    gtavi_put(&o, paint_msg);
    gtavi_put(&o, " ");
  }
  if (c.all[GTAVI_VPC_APPLIED] + c.all[GTAVI_VPC_ALREADY] < c.n) {
    gtavi_put(&o, hint_msg);
  }
  gtavi_detail_text(d, 0, "What happened", body);
}

static int bld_build_card(const gtavi_menu_item* it, gtavi_detail* d, void* user) {
  const int32_t i = bld_index_of(it, user);
  const gtavi_saved_build* b = bld_build_at(user, i);
  if (!b) {
    return 0;
  }
  char v[GTAVI_DETAIL_VALUE];
  char name[GTAVI_PREFS_NAME_MAX + 8];
  const char* model_name = gtavi_vehicle_model_name(user, b->model);
  // Titled with the build on its own page's rows too (the default would be "Apply to This
  // Vehicle").
  gtavi_detail_text(d, bld_build_name(b, i, name, (int)sizeof(name)),
                    model_name ? model_name : "A model this menu does not list", 0);
  // Picture first when available, then overview, equipment differences, paint and any report.
  const int pictured = gtavi_vehicle_card_pictured(user, b->model);
  // The last apply or spawn of this build, from the same state as its row: the card and the
  // row's tag never disagree.
  gtavi_op_state last = {GTAVI_STATUS_NONE, -1, 0, 0, 0, 0};
  bld_spawn_state(i, &last, user);
  if (last.status == GTAVI_STATUS_NONE) {
    bld_apply_state(i, &last, user);
  }
  const uint64_t now = gtavi_vehicle_model(user);
  bld_compare cmp;
  const int compare = bld_eval_compare(user, b, now, &cmp);
  const int report = bld_report_wanted(&last);
  int page = gtavi_detail_pages(d, 2 + pictured + compare + report);
  if (pictured && page == 0) {
    gtavi_vehicle_card_picture(d, b->model, user);
    return 1;
  }
  if (report && page == 2 + pictured + compare) {  // What Happened: always the last page
    bld_put_report(d, b, user);
    return 1;
  }
  if (page > 0) {
    page -= pictured;
  }
  if (compare && page == 1) {
    bld_put_compare_page(d, b, &cmp, user);
    return 1;
  }
  const int paint_page = 1 + compare;
  if (page != paint_page) {
    gtavi_detail_word_add(d, "Your vehicle",
                          !now              ? "None or not read"
                          : now == b->model ? "Same model"
                                            : "Another model");
    if (now == b->model) {
      bld_put_compare(d, &cmp);
    }
    if (last.status != GTAVI_STATUS_NONE) {
      gtavi_writer lo;
      gtavi_writer_init(&lo, v, (int)sizeof(v));
      if (gtavi_op_busy(last.status)) {
        gtavi_put_tr(&lo, "Running");
      } else if (last.total > 0 && last.status != GTAVI_STATUS_DONE) {
        const gtavi_arg a[2] = {GTAVI_ARG_INT(last.count), GTAVI_ARG_INT(last.total)};
        gtavi_put_fmt(&lo,
                      last.status == GTAVI_STATUS_CANCELLED ? "Stopped. {0}/{1} confirmed"
                                                            : "{0} of {1} in place",
                      a, 2);
      } else {
        gtavi_put_tr(&lo, last.status == GTAVI_STATUS_DONE      ? "All in place"
                          : last.status == GTAVI_STATUS_FAILED  ? "Nothing changed"
                          : last.status == GTAVI_STATUS_PARTIAL ? "Not applied"
                                                                : "Stopped");
      }
      gtavi_detail_field_add(d, "Last apply", v);
    }
    // Slots saved (every slot the car had, or the first part_count of slot_total), then what they
    // hold: a part (not necessarily a modification: the menu cannot tell factory parts apart) or
    // nothing.
    gtavi_writer so;
    gtavi_writer_init(&so, v, (int)sizeof(v));
    const gtavi_arg sa[2] = {GTAVI_ARG_INT((int32_t)bld_slot_count(gtavi_prefs_of(user), b)),
                             GTAVI_ARG_INT((int32_t)gtavi_prefs_build_slots(b))};
    gtavi_put_fmt(&so, gtavi_prefs_build_slots(b) ? "{0} of {1} saved" : "{0} saved", sa, 2);
    gtavi_detail_field_add(d, "Slots", v);
    const uint32_t empty = bld_empty_count(gtavi_prefs_of(user), b);
    gtavi_writer o;
    gtavi_writer_init(&o, v, (int)sizeof(v));
    const gtavi_arg pa[2] = {
        GTAVI_ARG_INT((int32_t)(bld_slot_count(gtavi_prefs_of(user), b) - empty)),
        GTAVI_ARG_INT((int32_t)empty)};
    gtavi_put_fmt(&o, empty ? "{0} fitted, {1} empty" : "{0} fitted", pa, 2);
    gtavi_detail_field_add(d, "Parts", v);
  }
  const gtavi_prefs* prefs = gtavi_prefs_of(user);
  const uint32_t items = bld_paint_items(prefs, b);
  for (int z = 0; page != 0 && z < 2; ++z) {
    gtavi_writer p;
    gtavi_writer_init(&p, v, (int)sizeof(v));
    int colour_item = 0;
    for (uint32_t k = 0; items && k < b->part_count && !colour_item; ++k) {
      colour_item = gtavi_build_cat_colour_zone(gtavi_prefs_build_cat(prefs, b, k)) == z;
    }
    if (!bld_paint_known(b->paint[z]) && colour_item) {
      gtavi_put_tr(&p, "As saved");  // kept as the car's own item: not a palette colour
    } else {
      bld_put_paint(&p, b->paint[z], user);
    }
    gtavi_detail_field_add(d, z ? "Secondary" : "Primary", v);
    if (bld_paint_known(b->paint[z])) {
      const uint32_t rgb = gtavi_paint_palette_color(user, b->paint[z]);
      if (rgb != GTAVI_COLOR_PENDING && rgb != GTAVI_COLOR_UNKNOWN) {
        gtavi_detail_swatch_add(d, rgb);
      }
    }
  }
  const uint32_t full_paint = GTAVI_PAINT_ALL_ZONE_COUNT * (GTAVI_PAINT_PART_FINISH + 1);
  if (page == -1 && compare) {
    bld_put_compare_body(d, b, &cmp, user);
    return 1;
  }
  gtavi_detail_text(
      d, 0, 0,
      gtavi_prefs_build_incomplete(b)
          ? "Its lines in the settings files could not all be read, so parts may be missing. It "
            "can't be applied or spawned."
      : page == paint_page && items == full_paint
          ? "The paint this build applies, with its second coats, finishes and "
            "materials in every paint zone, as the car had them."
      : page == paint_page && items
          ? "Only some paint details were saved. Check the color, second coat and "
            "finish."
      : page == paint_page   ? "The paint this build applies; a zone not saved is left as "
                               "it is on the car."
      : page == 0 && report  ? "The last page (R3) shows what happened."
      : b->slot_total        ? "Applies to the same model only. Slots past the saved ones "
                               "are left as they are; parts that car cannot take are "
                               "reported."
      : page == 0 && compare ? "Check the equipment differences and paint before applying."
      : page == 0            ? "Applies to the same model only. R3 shows its paint."
                             : "Applies to the same model only. Parts that car cannot "
                               "take are skipped and reported.");
  return 1;
}

static void bld_delete_fn(int row, int32_t value, void* user) {
  (void)row;
  (void)value;
  const int32_t i = bld_page_build(user);
  if (!bld_build_at(user, i) || bld_apply_running(user) ||
      gtavi_build_waiting(user, GTAVI_SB_WAIT_DELETE | GTAVI_SB_WAIT_RENAME)) {
    return;
  }
  gtavi_build_delete(user, i);
}
static const char* bld_delete_reason(const gtavi_menu_item* it, void* user) {
  (void)it;
  const gtavi_worker_mem* m = bld_mem(user);
  if (bld_page_build(user) < 0 || !m) {
    return "This build is no longer saved";
  }
  if (bld_apply_running(user)) {
    return "Wait until the build finishes applying";
  }
  if (gtavi_build_waiting(user, GTAVI_SB_WAIT_DELETE | GTAVI_SB_WAIT_RENAME)) {
    return "Wait until the build list is written";
  }
  return gtavi_build_waiting(user, GTAVI_SB_WAIT_SAVE) ? "A build is being saved" : 0;
}

// --- Rename (gtavi_build_rename) ---
// Rename opens the controller keyboard on a draft that starts as the build's name; Save Name sends
// it. A record reference includes the name, so once a rename is served every reference to the build
// is bound again (the page, its apply and spawn results) and the page gets its new title. A refused
// or failed rename changes none of them.
static char s_bld_draft[GTAVI_PREFS_NAME_MAX];
static uint32_t s_bld_draft_n;
static const gtavi_keyboard k_bld_kb = GTAVI_KEYBOARD_NAME(s_bld_draft, s_bld_draft_n);
static int32_t s_bld_ren_at = -1;   // the build a rename was sent for, until the worker serves it
static int32_t s_bld_renamed = -1;  // the build this page's last served rename named
static void bld_page_title(int32_t i, void* user);

static void bld_rename_settle(void* user) {
  const gtavi_worker_mem* m = bld_mem(user);
  if (s_bld_ren_at < 0 || !m || gtavi_build_waiting(user, GTAVI_SB_WAIT_RENAME)) {
    return;  // nothing sent, or not served yet
  }
  const int32_t i = s_bld_ren_at;
  s_bld_ren_at = -1;
  if (gtavi_build_result(user) != GTAVI_SB_R_RENAMED || gtavi_build_result_index(user, 1) != i) {
    return;
  }
  for (unsigned ref = 0; ref < GTAVI_SB_REFS; ++ref) {
    if (gtavi_build_index(ref) == i) {
      bld_bind(ref, i, user);
    }
  }
  if (gtavi_build_index(GTAVI_SB_PAGE) == i) {
    bld_page_title(i, user);
    gtavi_keyboard_set(&k_bld_kb, gtavi_prefs_of(m)->builds[i].name.text);
    s_bld_renamed = i;
  }
}
static void bld_save_name_fn(int row, int32_t value, void* user) {
  (void)row;
  (void)value;
  const int32_t i = bld_page_build(user);
  if (i < 0 || s_bld_ren_at >= 0 || gtavi_keyboard_blank(&k_bld_kb)) {
    return;
  }
  if (gtavi_build_rename(user, i, s_bld_draft)) {
    s_bld_ren_at = i;
    s_bld_renamed = -1;
  }
}
static int bld_renamed(int32_t i, void* user) {
  return s_bld_renamed == i && gtavi_recent(bld_mem(user), gtavi_build_result_tick(user)) &&
         gtavi_build_result(user) == GTAVI_SB_R_RENAMED;
}
static const char* bld_save_name_reason(const gtavi_menu_item* it, void* user) {
  (void)it;
  const gtavi_worker_mem* m = bld_mem(user);
  const int32_t i = bld_page_build(user);
  const gtavi_saved_build* b = bld_build_at(user, i);
  if (!b || !m) {
    return "This build is no longer saved";
  }
  if (s_bld_ren_at == i) {
    return 0;  // the rename in flight shows on the row
  }
  if (gtavi_build_waiting(user, GTAVI_SB_WAIT_SAVE | GTAVI_SB_WAIT_DELETE | GTAVI_SB_WAIT_RENAME)) {
    return "Wait until the build list is written";
  }
  return gtavi_keyboard_name_reason(&k_bld_kb, b->name.text, bld_renamed(i, user));
}
static void bld_save_name_op(const gtavi_menu_item* it, gtavi_op_state* out, void* user) {
  (void)it;
  const gtavi_worker_mem* m = bld_mem(user);
  const int32_t i = bld_page_build(user);  // settles a served rename first
  if (!m || i < 0) {
    return;
  }
  if (s_bld_ren_at == i) {
    out->status = GTAVI_STATUS_PENDING;
    out->text = "Writing the new name";
  } else if (bld_renamed(i, user) && !gtavi_keyboard_blank(&k_bld_kb) &&
             gtavi_keyboard_name_reason(&k_bld_kb, gtavi_prefs_of(m)->builds[i].name.text, 1)) {
    out->status = GTAVI_STATUS_DONE;
    out->text = "Renamed";
  }
}
static const char* bld_rename_reason(const gtavi_menu_item* it, void* user) {
  (void)it;
  if (bld_page_build(user) < 0) {
    return "This build is no longer saved";
  }
  return gtavi_build_waiting(user, GTAVI_SB_WAIT_DELETE | GTAVI_SB_WAIT_RENAME)
             ? "Wait until the build list is written"
             : 0;
}

static const gtavi_menu_item bld_k_page_items[] = {
    {GTAVI_ACTION_F("Apply to This Vehicle", bld_apply_fn), .id = BLD_ROW_APPLY, .verb = "Apply",
     .reason = bld_apply_reason, .op = bld_apply_op, .detail = bld_build_card,
     .flags = GTAVI_ITEM_NO_PIN,
     .desc = "Fits these parts and this paint on the vehicle you drive, if it is the same model. "
             "Parts it cannot take are reported."},
    {GTAVI_ACTION_F("Spawn This Build", bld_spawn_fn), .id = BLD_ROW_SPAWN, .verb = "Spawn",
     .reason = bld_spawn_reason, .op = bld_spawn_op, .detail = bld_build_card,
     .flags = GTAVI_ITEM_NO_PIN,
     .desc = "Spawns this model, seats you and applies the build. Keep the menu open until it "
             "finishes."},
    {GTAVI_KEYBOARD_ITEM_F("Rename", &k_bld_kb), .id = BLD_ROW_RENAME, .reason = bld_rename_reason,
     .detail = bld_build_card, .flags = GTAVI_ITEM_NO_PIN,
     .desc = "Type a new name. Save Name keeps it."},
    {GTAVI_ACTION_F("Save Name", bld_save_name_fn), .id = BLD_ROW_SAVE_NAME, .verb = "Save",
     .note = s_bld_draft, .reason = bld_save_name_reason, .op = bld_save_name_op,
     .detail = bld_build_card, .flags = GTAVI_ITEM_NO_PIN,
     .desc = "Keeps the name you typed for this build. Names may repeat."},
    {GTAVI_ACTION_F("Delete Build", bld_delete_fn), .id = BLD_ROW_DELETE, .verb = "Delete",
     .reason = bld_delete_reason, .detail = bld_build_card, .confirm = s_bld_page_confirm,
     .flags = GTAVI_ITEM_DESTRUCTIVE | GTAVI_ITEM_RETURN | GTAVI_ITEM_NO_PIN,
     .desc = "Deletes this saved build. This cannot be undone."},
};

static void bld_page_open(const gtavi_menu_item* from, void* user);
static gtavi_menu_page bld_k_build_page = {
    GTAVI_PAGE_F("Build", bld_k_page_items), .id = 0x4650,
    .flags = GTAVI_PAGE_VERBATIM_TITLE | GTAVI_PAGE_SAVED_IN(GTAVI_PREFS_FILE_BUILDS),
    .on_open = bld_page_open};

static void bld_page_open(const gtavi_menu_item* from, void* user) {
  bld_rename_settle(user);
  const int32_t i = bld_build_of(from, BLD_ROW_BUILD);
  const gtavi_saved_build* b = bld_build_at(user, i);
  if (b) {
    gtavi_menu_saved_focus(gtavi_core_of(user), from, BLD_ROW_DELETE,
                           gtavi_build_take_shift((uint32_t)i));
  }
  bld_bind(GTAVI_SB_PAGE, i, user);
  gtavi_keyboard_set(&k_bld_kb, b ? b->name.text : 0);
  s_bld_renamed = -1;
  bld_page_title(i, user);
}
static void bld_page_title(int32_t i, void* user) {
  const gtavi_saved_build* b = bld_build_at(user, i);
  const char* name = b ? bld_build_name(b, i, s_bld_label[0], (int)sizeof(s_bld_label[0])) : "";
  gtavi_writer t;
  gtavi_writer_init(&t, s_bld_page_title, (int)sizeof(s_bld_page_title));
  gtavi_put(&t, b ? name : gtavi_tr("Saved Build"));
  gtavi_writer c;
  gtavi_writer_init(&c, s_bld_page_confirm, (int)sizeof(s_bld_page_confirm));
  const gtavi_arg a = b ? gtavi_arg_raw(name, GTAVI_RAW_DISPLAY_NAME)
                        : (gtavi_arg)GTAVI_ARG_WORD("this build");
  gtavi_put_fmt(&c, "Delete {0}?", &a, 1);
  bld_k_build_page.title = s_bld_page_title;
  bld_k_build_page.crumb = s_bld_page_title;
}

// --- The list.

static int32_t bld_builds_count(void* user) {
  const int32_t n = (int32_t)bld_build_count(user);
  return (n ? n + 2 : 1) + (gtavi_prefs_unsaved_reason(user) != 0);  // builds, heading, Save
}

static const gtavi_menu_item bld_k_none = {.kind = GTAVI_ITEM_INFO,
                                           .label = "No saved builds",
                                           .flags = GTAVI_ITEM_SELECTABLE,
                                           .id = BLD_ROW_NONE,
                                           .desc = "Builds you save appear here."};

static const char* bld_row_reason(const gtavi_menu_item* it, void* user) {
  (void)it;
  return gtavi_build_waiting(user, GTAVI_SB_WAIT_DELETE) ? "Wait until the build list is written"
                                                         : 0;
}

static const gtavi_menu_item* bld_builds_row(int32_t i, void* user) {
  const int32_t n = (int32_t)bld_build_count(user);
  if (i == (n ? n + 2 : 1)) {
    return &bld_k_unsaved;  // only counted while the file is known to be behind
  }
  if (i == n) {
    return n ? &bld_k_heading : &bld_k_save;
  }
  if (i == n + 1) {
    return &bld_k_save;
  }
  const gtavi_saved_build* b = bld_build_at(user, i);
  if (!b) {
    return &bld_k_none;
  }
  const uint32_t k = s_bld_next++ % 4;
  const char* name = bld_build_name(b, i, s_bld_label[k], (int)sizeof(s_bld_label[k]));
  gtavi_writer o;
  gtavi_writer_init(&o, s_bld_note[k], (int)sizeof(s_bld_note[k]));
  if (gtavi_prefs_build_incomplete(b)) {
    gtavi_put_tr(&o, "Incomplete");
  } else {
    bld_put_fitted(&o, gtavi_prefs_of(user), b);
  }
  const gtavi_menu_item row = {
      GTAVI_SUBMENU_F(name, &bld_k_build_page),
      .id = BLD_ROW_BUILD + (uint32_t)i,
      .note = s_bld_note[k],
      .reason = bld_row_reason,
      .op = bld_row_op,
      .swatch = bld_swatch,
      .detail = bld_build_card,
      .flags = GTAVI_ITEM_NO_PIN | GTAVI_ITEM_VERBATIM,
      .desc = gtavi_prefs_build_incomplete(b)
                  ? "You can rename or delete it, but not apply or spawn it."
                  : "Apply it to your vehicle, spawn it, or delete it."};
  s_bld_ring[k] = row;
  return &s_bld_ring[k];
}

// The "n / total" counter skips the heading row.
static int32_t bld_builds_ordinal(int32_t row, int32_t* total, void* user) {
  const int32_t n = (int32_t)bld_build_count(user);
  *total = n ? n + 1 : 1;
  return row > n ? row : row + 1;
}

const gtavi_menu_page gtavi_builds_page = {.title = "Saved Builds",
                                           .id = 0x4600,
                                           .crumb = "Builds",
                                           .flags = GTAVI_PAGE_SAVED_IN(GTAVI_PREFS_FILE_BUILDS),
                                           .count = bld_builds_count,
                                           .row = bld_builds_row,
                                           .ordinal = bld_builds_ordinal};
