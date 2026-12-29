// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) RaringM
// What every page reads of the worker memory without knowing its layout: the menu core (the menu's
// own state: toasts, the menu state, the theme, the clock; writable, since it is the menu's), the
// preferences (read only; the worker is their only writer) and the worker's tick. A page names the
// worker memory only as an opaque pointer; a family's own state is read through its family header.
#ifndef GTAVI_WORKER_ACCESS_H
#define GTAVI_WORKER_ACCESS_H

#include "menu/core/blob_linkage.h"
#include "menu/core/menu_prefs.h"
#include "menu/core/menu_setting.h"

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef enum gtavi_job_phase {
  GTAVI_JOB_IDLE,
  GTAVI_JOB_WAITING,
  GTAVI_JOB_RUNNING,
  GTAVI_JOB_SETTLING,
} gtavi_job_phase;

typedef struct gtavi_worker_mem gtavi_worker_mem;
typedef struct gtavi_menu_core gtavi_menu_core;  // menu/ui/menu_core.h

struct gtavi_menu_item;
struct gtavi_op_state;

GTAVI_SHARED const char* gtavi_hold_wait_text(const gtavi_worker_mem* m, uint8_t holds,
                                             int requested);
GTAVI_SHARED void gtavi_hold_op(const struct gtavi_menu_item* it, struct gtavi_op_state* out,
                                void* user);

// The parameter is const only so that callbacks given either kind of `user` can call it; the
// pointer it returns is writable because the menu core is the menu's own. Do not copy the cast
// for a worker member: those are read through the family headers.
GTAVI_SHARED gtavi_menu_core* gtavi_core_of(const void* user);
GTAVI_SHARED const gtavi_prefs* gtavi_prefs_of(const void* user);
// Whether file `file` (GTAVI_PREFS_FILE_*) is held this session: what a page says it keeps lasts
// this session only, so its receipts and help say so instead of promising a save.
GTAVI_SHARED int gtavi_prefs_file_held(const void* user, int file);
GTAVI_SHARED uint32_t gtavi_tick_of(const void* user);
GTAVI_SHARED int gtavi_release_in_progress(const void* user);
GTAVI_SHARED void gtavi_restore_all_begin(void* user);
// Whether a background display lookup can still spend this tick's game-text budget.
GTAVI_SHARED int gtavi_text_budget_available(const void* user);
// Appearance > Behaviour > Units: 1 = imperial (feet, miles, mph), 0 = metric or no worker memory.
// Every page's distance and speed reads its units here.
GTAVI_SHARED int gtavi_units_imperial(const void* user);
// Table `i` of the settings tables this build has (menu_setting.h), NULL past the last: what Reset
// Menu Settings and the notes of prefs.ini walk.
GTAVI_SHARED const gtavi_setting_desc* gtavi_settings_table(unsigned i);

// A row bound to the worker field that holds its request, written by the menu core when the row
// changes (gtavi_item_fire, menu_item.h): the common toggle or stepper needs no setter. The field
// is an int32_t (GTAVI_SETTING_FIELD refuses another width) within the first 256 KiB and past the
// first word, since 0 means unbound. Read the request through gtavi_item_value.
#define GTAVI_BIND_AT(field)                                                     \
  ((uint16_t)(GTAVI_SETTING_FIELD(field) / 4u +                                  \
              0 * sizeof(char[offsetof(gtavi_worker_mem, field) / 4u < 65536u && \
                                      offsetof(gtavi_worker_mem, field) >= 4u    \
                                  ? 1                                            \
                                  : -1])))
#define GTAVI_BIND_BOOL(field) .bind = GTAVI_BIND_AT(field), .bind_form = GTAVI_BIND_FORM_BOOL
#define GTAVI_BIND_RANGE(field) .bind = GTAVI_BIND_AT(field), .bind_form = GTAVI_BIND_FORM_RANGE
// The host menu model uses the writable value slot to recognize editable rows. The worker field
// supplies the live value.
#define GTAVI_TOGGLE_BOUND_F(lbl, field) \
  GTAVI_TOGGLE_F(lbl, &(int32_t){0}, 0), GTAVI_BIND_BOOL(field)
#define GTAVI_STEPPER_BOUND_F(lbl, opts, cnt, field) \
  GTAVI_STEPPER_F(lbl, &(int32_t){0}, opts, cnt, 0), GTAVI_BIND_RANGE(field)

#ifdef __cplusplus
}
#endif

#endif
