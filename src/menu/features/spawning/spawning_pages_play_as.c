// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) RaringM
// The rows of People > Play As.

#include "menu/features/spawning/spawning_pages_play_as.h"
#include "menu/features/menu_pages.h"
#include "menu/features/spawning/spawning.h"

static int32_t g_play_as_zero;
static int play_as_text(int32_t value, char* buf, int cap, void* user) {
  (void)value;
  return gtavi_play_as_status(user, buf, cap);
}
static void play_as_take_press(int row, int32_t value, void* user) {
  (void)row;
  (void)value;
  gtavi_play_as_take_request(user);
}
static void pa_model_activate(const gtavi_dcat_entry* e, void* user) {
  (void)gtavi_play_as_model(user, e->id);  // the worker records which entry the result is for
}
// A creator that only observes (CREATE_PED_TASK with no pinned type hash:
// it records the token and creates nothing) can only fail, so say so instead of offering a take.
static const char* pa_model_creator_note(void* user) {
  const gtavi_worker_mem* m = (const gtavi_worker_mem*)user;
  return m && gtavi_psp_task(user) && !gtavi_psp_task_hash_expect(user)
             ? "Not available yet in this build"
             : 0;
}
static const char* pa_model_reason(const gtavi_dcat_entry* e, void* user) {
  (void)e;
  const char* why = pa_model_creator_note(user);
  return why ? why : gtavi_play_as_model_unavailable(user);
}
static const char* pa_model_row_unavailable(void* user) {
  const char* why = pa_model_creator_note(user);
  return why ? why : gtavi_play_as_unavailable(user);
}
static void pa_model_op(const gtavi_dcat_entry* e, gtavi_op_state* out, void* user) {
  gtavi_play_as_model_op(user, e->id, out);
}
static const char* pa_model_describe(const gtavi_dcat_entry* e, void* user) {
  (void)user;
  if (e->flags & GTAVI_DCAT_F_ANIMAL) {
    return "Play As does not support animals. Use Spawn Someone to create an animal.";
  }
  if (e->flags & GTAVI_DCAT_F_NEW) {
    return "New in this build's files and not tried yet. Creation may fail. Return tries to remove "
           "the copy.";
  }
  return (e->flags & GTAVI_DCAT_F_STORY)
             ? "Play as a new copy, not the story character. Return tries to remove the copy."
             : "Create and control a new copy of this person. Return tries to remove the copy.";
}
#define PA_MODEL_ROW_FLAGS 0u
GTAVI_SHARED const gtavi_dcat_view k_pa_model_view = {.catalog = GTAVI_DCAT_PEDS,
                                                      .page_id = 0x3860,
                                                      .title = "Play As a Model",
                                                      .verb = "Play As",
                                                      .activate = pa_model_activate,
                                                      .unavailable = pa_model_reason,
                                                      .op = pa_model_op,
                                                      .describe = pa_model_describe,
                                                      .row_flags = PA_MODEL_ROW_FLAGS,
                                                      .beta_flags = GTAVI_DCAT_F_NEW};
GTAVI_SHARED void play_as_return_press(int row, int32_t value, void* user) {
  (void)row;
  (void)value;
  gtavi_play_as_return_request(user);
}
static void play_as_take_op(const gtavi_menu_item* it, gtavi_op_state* out, void* user) {
  (void)it;
  gtavi_play_as_op(user, GTAVI_PA_REQ_TAKE, out);
}
GTAVI_SHARED void play_as_return_op(const gtavi_menu_item* it, gtavi_op_state* out, void* user) {
  (void)it;
  gtavi_play_as_op(user, GTAVI_PA_REQ_RETURN, out);
}
static const gtavi_menu_item k_play_as_items[] = {
    {GTAVI_INFO_F("Playing As", &g_play_as_zero, play_as_text), .id = 0x0b41,
     .flags = GTAVI_ITEM_SELECTABLE,
     .desc = "Who you control, as the game reports it after each change."},
    {GTAVI_ACTION_F("Take Control of Nearest Person", play_as_take_press), .id = 0x0b42,
     .verb = "Take", .op = play_as_take_op, .unavailable = gtavi_play_as_take_unavailable,
     .flags = GTAVI_ITEM_NO_PIN,
     .desc = "You become the nearest suitable person on foot (10 m). The game can move your "
             "character meanwhile. Not with a bodyguard or a look on or in a teleport. It may "
             "disturb a mission."},
    {GTAVI_SUBMENU_F("Play As a Model", &gtavi_browser_groups_page), .data = &k_pa_model_view,
     .id = 0x0b45, .needs = GTAVI_ARM_PEDTASK, .flags = PA_MODEL_ROW_FLAGS | GTAVI_ITEM_NO_PIN,
     .unavailable = pa_model_row_unavailable,
     .desc = "Play as a copy of a human model. Return tries to remove the copy. For animals, use "
             "Spawn Someone. During a mission it may disturb the mission."},
    {GTAVI_ACTION_F("Return to My Character", play_as_return_press), .id = 0x0b43, .verb = "Return",
     .op = play_as_return_op, .unavailable = gtavi_play_as_return_unavailable,
     .flags = GTAVI_ITEM_LOCK_RECEIPT | GTAVI_ITEM_NO_PIN,
     .desc = "Try to return to the character you left, where you left them. If the return does "
             "not show, the menu keeps offering it."},
};
GTAVI_SHARED const gtavi_menu_page g_play_as_page = {GTAVI_PAGE_F("Play As", k_play_as_items),
                                                     .id = 0x3840, .crumb = "Play As",
                                                     .hidden = gtavi_rows_hidden};
